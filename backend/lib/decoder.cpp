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

// the third source of both decoders, after demux and memory (Vu+ 4K)
constexpr int kSourceHdmi = 2;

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

bool VideoDecoder::startHdmiIn(std::string &error)
{
	if (!open(error))
		return false;
	dmx_.close();
	if (::ioctl(fd_, k_VIDEO_SELECT_SOURCE, kSourceHdmi) < 0) {
		error = std::string("VIDEO_SELECT_SOURCE: ") + strerror(errno);
		return false;
	}
	::ioctl(fd_, k_VIDEO_SET_STREAMTYPE, 0);
	if (::ioctl(fd_, k_VIDEO_PLAY) < 0) {
		error = std::string("VIDEO_PLAY: ") + strerror(errno);
		return false;
	}
	::ioctl(fd_, k_VIDEO_CONTINUE);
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

/* dst_* in the decoder's 720x576 units, scaled to the output as they are:
 * measured on the hd51's HDMI output at 720p50 and 1080p50 (grabbed at
 * 1920x1080) within 2-4 px. Under the Qt WebEngine browser the windowed
 * planes sat inset in (56,38)-(1857,1040) and this corrected for it; with
 * the WPE browser that is gone. */
void VideoDecoder::window(int x, int y, int w, int h)
{
	int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
	int x1 = x + w > 720 ? 720 : x + w, y1 = y + h > 576 ? 576 : y + h;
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

bool AudioDecoder::startHdmiIn(std::string &error)
{
	if (!open(error))
		return false;
	dmx_.close();
	if (::ioctl(fd_, k_AUDIO_SELECT_SOURCE, kSourceHdmi) < 0) {
		error = std::string("AUDIO_SELECT_SOURCE: ") + strerror(errno);
		return false;
	}
	::ioctl(fd_, k_AUDIO_SET_BYPASS_MODE, 1);
	if (::ioctl(fd_, k_AUDIO_PLAY) < 0) {
		error = std::string("AUDIO_PLAY: ") + strerror(errno);
		return false;
	}
	::ioctl(fd_, k_AUDIO_CONTINUE);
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
