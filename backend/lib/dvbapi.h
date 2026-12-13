// The parts of the Linux DVB API evod uses that newer kernel headers no
// longer carry (the av7110-era video/audio API, DMX_SET_SOURCE), which the
// STB drivers (Broadcom, HiSilicon) still implement. Numbers as in the 4.10
// headers of the hd51 toolchain and enigma2's lib/dvb.
// Named k_<ioctl>: some STB kernel headers still define them as macros.
#pragma once
#include <linux/dvb/dmx.h>
#include <linux/dvb/frontend.h>
#include <sys/ioctl.h>

namespace evo {
namespace dvbapi {

// video
constexpr unsigned long k_VIDEO_STOP = _IO('o', 21);
constexpr unsigned long k_VIDEO_PLAY = _IO('o', 22);
constexpr unsigned long k_VIDEO_FREEZE = _IO('o', 23);
constexpr unsigned long k_VIDEO_CONTINUE = _IO('o', 24);
constexpr unsigned long k_VIDEO_SELECT_SOURCE = _IO('o', 25);
constexpr unsigned long k_VIDEO_SET_BLANK = _IO('o', 26);
constexpr unsigned long k_VIDEO_CLEAR_BUFFER = _IO('o', 34);
constexpr unsigned long k_VIDEO_SET_STREAMTYPE = _IO('o', 36);
constexpr int k_VIDEO_SOURCE_DEMUX = 0;
constexpr int k_VIDEO_SOURCE_MEMORY = 1;

struct video_size {
	int w, h;
	int aspect_ratio;
};
constexpr unsigned long k_VIDEO_GET_SIZE = _IOR('o', 55, video_size);
constexpr unsigned long k_VIDEO_GET_FRAME_RATE = _IOR('o', 56, unsigned int);

// audio
constexpr unsigned long k_AUDIO_STOP = _IO('o', 1);
constexpr unsigned long k_AUDIO_PLAY = _IO('o', 2);
constexpr unsigned long k_AUDIO_PAUSE = _IO('o', 3);
constexpr unsigned long k_AUDIO_CONTINUE = _IO('o', 4);
constexpr unsigned long k_AUDIO_SELECT_SOURCE = _IO('o', 5);
constexpr unsigned long k_AUDIO_SET_MUTE = _IO('o', 6);
constexpr unsigned long k_AUDIO_SET_AV_SYNC = _IO('o', 7);
constexpr unsigned long k_AUDIO_SET_BYPASS_MODE = _IO('o', 8);
constexpr unsigned long k_AUDIO_CLEAR_BUFFER = _IO('o', 12);
constexpr int k_AUDIO_SOURCE_DEMUX = 0;

// demux: which frontend feeds a demux (DMX_SOURCE_FRONT0 + n)
constexpr unsigned long k_DMX_SET_SOURCE = _IOW('o', 49, int);

} // namespace dvbapi
} // namespace evo
