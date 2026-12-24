// The video and audio decoders on the Linux DVB API (no libstb-hal),
// as enigma2's lib/dvb/decoder.cpp drives them: each decoder gets its own
// demux fd with a PES filter to the decoder, then STREAMTYPE/BYPASS,
// FREEZE + PLAY, and CONTINUE once everything runs.
#pragma once
#include "demux.h"

#include <cstdint>
#include <string>

namespace evo {
namespace player {

class VideoDecoder {
public:
	explicit VideoDecoder(int adapter = 0, int dev = 0) : adapter_(adapter), dev_(dev) {}
	~VideoDecoder() { close(); }
	bool open(std::string &error);
	void close();
	/** PES filter on `demux`, stream type, freeze + play */
	bool start(int demux, uint16_t pid, int streamType, std::string &error);
	/** the box's HDMI input instead of a demux: runs at once */
	bool startHdmiIn(std::string &error);
	void unfreeze();
	void stop(bool blank = true);
	/** from /proc/stb/vmpeg/<dev>: 0 while nothing is decoded */
	void info(int &width, int &height, int &fps) const;
	/** the picture in a part of the screen (720x576 units), or full screen */
	void window(int x, int y, int w, int h);
	void fullscreen();

private:
	int adapter_, dev_;
	int fd_ = -1;
	dvb::DemuxFilter dmx_;
};

class AudioDecoder {
public:
	explicit AudioDecoder(int adapter = 0, int dev = 0) : adapter_(adapter), dev_(dev) {}
	~AudioDecoder() { close(); }
	bool open(std::string &error);
	void close();
	bool start(int demux, uint16_t pid, int bypass, std::string &error);
	bool startHdmiIn(std::string &error);
	void unfreeze();
	void stop();
	/** 0–100 */
	void setVolume(int v);
	void setMute(bool m);
	/** false while another (libeplayer3) owns the audio device: volume and
	 *  mute then only through /proc (mute = full attenuation) */
	void setDeviceAccess(bool on) { device_ = on; }

private:
	int adapter_, dev_;
	int fd_ = -1;
	bool device_ = true, muted_ = false;
	int volume_ = 50;
	dvb::DemuxFilter dmx_;
};

} // namespace player
} // namespace evo
