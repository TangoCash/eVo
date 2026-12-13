#include "decoder.h"
#include "dvbapi.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace evo {
namespace player {

using namespace evo::dvbapi;

namespace {

std::string dev(const char *kind, int adapter, int n)
{
	return "/dev/dvb/adapter" + std::to_string(adapter) + "/" + kind + std::to_string(n);
}

void procWrite(const std::string &path, const std::string &v)
{
	FILE *f = fopen(path.c_str(), "w");
	if (f) {
		fputs(v.c_str(), f);
		fclose(f);
	}
}

int procRead(const std::string &path, const char *fmt)
{
	FILE *f = fopen(path.c_str(), "r");
	if (!f)
		return -1;
	int v = -1;
	if (fscanf(f, fmt, &v) != 1)
		v = -1;
	fclose(f);
	return v;
}

int procReadHex(const std::string &path) { return procRead(path, "%x"); }

std::string hex(int v)
{
	char b[16];
	snprintf(b, sizeof(b), "%x", v);
	return b;
}

} // namespace

/* --------------------------------------------------------------- video */

bool VideoDecoder::open(std::string &error)
{
	if (fd_ >= 0)
		return true;
	std::string p = dev("video", adapter_, dev_);
	fd_ = ::open(p.c_str(), O_RDWR | O_CLOEXEC);
	if (fd_ < 0) {
		error = p + ": " + strerror(errno);
		return false;
	}
	::ioctl(fd_, k_VIDEO_SELECT_SOURCE, k_VIDEO_SOURCE_DEMUX);
	return true;
}

void VideoDecoder::close()
{
	dmx_.close();
	if (fd_ >= 0) {
		::ioctl(fd_, k_VIDEO_STOP, 1);
		::close(fd_);
		fd_ = -1;
	}
}

bool VideoDecoder::start(int demux, uint16_t pid, int streamType, std::string &error)
{
	if (!open(error))
		return false;
	::ioctl(fd_, k_VIDEO_SELECT_SOURCE, k_VIDEO_SOURCE_DEMUX);
	if (::ioctl(fd_, k_VIDEO_SET_STREAMTYPE, streamType) < 0) {
		error = std::string("VIDEO_SET_STREAMTYPE: ") + strerror(errno);
		return false;
	}
	if (!dmx_.open(adapter_, demux) || !dmx_.decoder(pid, dvb::DemuxFilter::Target::Video, dev_)) {
		error = "video: " + dmx_.error();
		return false;
	}
	::ioctl(fd_, k_VIDEO_FREEZE);
	if (::ioctl(fd_, k_VIDEO_PLAY) < 0) {
		error = std::string("VIDEO_PLAY: ") + strerror(errno);
		return false;
	}
	return true;
}

void VideoDecoder::unfreeze()
{
	if (fd_ >= 0)
		::ioctl(fd_, k_VIDEO_CONTINUE);
}

void VideoDecoder::stop(bool blank)
{
	dmx_.close();
	if (fd_ >= 0)
		::ioctl(fd_, k_VIDEO_STOP, blank ? 1 : 0);
}

void VideoDecoder::info(int &width, int &height, int &fps) const
{
	std::string base = "/proc/stb/vmpeg/" + std::to_string(dev_) + "/";
	width = procReadHex(base + "xres");
	height = procReadHex(base + "yres");
	int fr = procRead(base + "framerate", "%d"); // mHz, decimal (xres/yres are hex)
	fps = fr > 0 ? (fr + 500) / 1000 : 0;
	if (width < 0) width = 0;
	if (height < 0) height = 0;
}

namespace {

/* Where a windowed video plane really appears, in the 720x576 units of
 * dst_*: screen edge = a * dst edge + b. Measured on the hd51's HDMI output
 * (720p, grabbed at 1920x1080) with eight windows on both decoders: the
 * plane fills (56,38)-(1857,1040) of 1920x1080 instead of the whole screen,
 * the scaler leaves ~10 px off the right edge; full screen (0,0,720,576)
 * does fill it. Other boxes: not measured, taken as exact. */
struct PlaneMap {
	double ax0 = 1, bx0 = 0, ax1 = 1, bx1 = 0, ay = 1, by = 0;
};

const PlaneMap &planeMap()
{
	static PlaneMap m = [] {
		PlaneMap p;
		char model[64] = "";
		FILE *f = fopen("/proc/stb/info/model", "r");
		if (f) {
			if (!fgets(model, sizeof model, f))
				model[0] = 0;
			fclose(f);
		}
		if (!strncmp(model, "hd51", 4)) {
			// 1920 px = 720 units, 1080 px = 576 units
			p.ax0 = 2.528 * 720 / 1920, p.bx0 = 56.0 * 720 / 1920;
			p.ax1 = 2.517 * 720 / 1920, p.bx1 = 45.0 * 720 / 1920;
			p.ay = 1.740 * 576 / 1080, p.by = 38.0 * 576 / 1080;
		}
		return p;
	}();
	return m;
}

} // namespace

void VideoDecoder::window(int x, int y, int w, int h)
{
	// the dst_* rectangle that puts the picture at (x, y, w, h)
	const PlaneMap &m = planeMap();
	int x0 = (int)((x - m.bx0) / m.ax0 + 0.5), x1 = (int)((x + w - m.bx1) / m.ax1 + 0.5);
	int y0 = (int)((y - m.by) / m.ay + 0.5), y1 = (int)((y + h - m.by) / m.ay + 0.5);
	x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
	x1 = x1 > 720 ? 720 : x1, y1 = y1 > 576 ? 576 : y1;
	if (x >= 0 && y >= 0 && w >= 720 && h >= 576)
		x0 = y0 = 0, x1 = 720, y1 = 576; // full screen is exact
	x = x0, y = y0, w = x1 - x0, h = y1 - y0;
	std::string base = "/proc/stb/vmpeg/" + std::to_string(dev_) + "/";
	procWrite(base + "dst_left", hex(x));
	procWrite(base + "dst_top", hex(y));
	procWrite(base + "dst_width", hex(w));
	procWrite(base + "dst_height", hex(h));
	procWrite(base + "dst_apply", "1");
}

void VideoDecoder::fullscreen()
{
	window(0, 0, 720, 576);
}

/* --------------------------------------------------------------- audio */

bool AudioDecoder::open(std::string &error)
{
	if (fd_ >= 0)
		return true;
	std::string p = dev("audio", adapter_, dev_);
	fd_ = ::open(p.c_str(), O_RDWR | O_CLOEXEC);
	if (fd_ < 0) {
		error = p + ": " + strerror(errno);
		return false;
	}
	::ioctl(fd_, k_AUDIO_SELECT_SOURCE, k_AUDIO_SOURCE_DEMUX);
	return true;
}

void AudioDecoder::close()
{
	dmx_.close();
	if (fd_ >= 0) {
		::ioctl(fd_, k_AUDIO_STOP);
		::close(fd_);
		fd_ = -1;
	}
}

bool AudioDecoder::start(int demux, uint16_t pid, int bypass, std::string &error)
{
	if (!open(error))
		return false;
	::ioctl(fd_, k_AUDIO_SELECT_SOURCE, k_AUDIO_SOURCE_DEMUX);
	if (!dmx_.open(adapter_, demux) || !dmx_.decoder(pid, dvb::DemuxFilter::Target::Audio, dev_)) {
		error = "audio: " + dmx_.error();
		return false;
	}
	if (::ioctl(fd_, k_AUDIO_SET_BYPASS_MODE, bypass) < 0) {
		error = std::string("AUDIO_SET_BYPASS_MODE: ") + strerror(errno);
		return false;
	}
	::ioctl(fd_, k_AUDIO_SET_AV_SYNC, 1);
	::ioctl(fd_, k_AUDIO_PAUSE);
	if (::ioctl(fd_, k_AUDIO_PLAY) < 0) {
		error = std::string("AUDIO_PLAY: ") + strerror(errno);
		return false;
	}
	return true;
}

void AudioDecoder::unfreeze()
{
	if (fd_ >= 0)
		::ioctl(fd_, k_AUDIO_CONTINUE);
}

void AudioDecoder::stop()
{
	if (fd_ >= 0)
		::ioctl(fd_, k_AUDIO_STOP);
	dmx_.close();
}

void AudioDecoder::setVolume(int v)
{
	if (v < 0) v = 0;
	if (v > 100) v = 100;
	volume_ = v;
	int att = 63 - v * 63 / 100; // -1 dB steps, 0 = loudest
	if (!device_ && muted_)
		att = 63;
	struct {
		unsigned int left, right;
	} mixer = {(unsigned)att, (unsigned)att};
	std::string err;
	if (device_ && open(err))
		::ioctl(fd_, _IOW('o', 14, decltype(mixer)), &mixer); // AUDIO_SET_MIXER
	procWrite("/proc/stb/avs/0/volume", std::to_string(att));
}

void AudioDecoder::setMute(bool m)
{
	muted_ = m;
	std::string err;
	if (device_) {
		if (open(err))
			::ioctl(fd_, k_AUDIO_SET_MUTE, m ? 1 : 0);
	} else
		setVolume(volume_); // the attenuation carries the mute
}

} // namespace player
} // namespace evo
