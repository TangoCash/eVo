// Service "av" (module player): the video and audio decoders. The dvb
// module hands it what a live channel needs (demux unit and PIDs); file and
// stream playback (libeplayer3) lives in the player module itself.
#pragma once
#include <cstdint>
#include <string>

namespace evo {
namespace services {

struct LiveStream {
	int adapter = 0;
	/** demux the tuner feeds (DMX_SET_SOURCE done by the dvb module) */
	int demux = 0;
	uint16_t videoPid = 0, audioPid = 0, pcrPid = 0;
	/** VIDEO_STREAMTYPE_*: 0 MPEG-2, 1 H.264, 7 HEVC */
	int videoType = 0;
	/** AUDIO_SET_BYPASS_MODE: 0 AC3, 1 MPEG, 8 AAC, 9 HE-AAC, 0x22 E-AC3 */
	int audioType = 1;
};

class AvOutput {
public:
	virtual ~AvOutput() = default;
	/** starts the decoders on a live stream; false + reason on failure */
	virtual bool playLive(const LiveStream &s, std::string &error) = 0;
	/** another audio track of the running stream */
	virtual bool switchAudio(uint16_t pid, int type) = 0;
	/** live TV off (a running file playback ends too, reason "dvb") */
	virtual void stopAv() = 0;
	/** picture size the decoder reports (0 while none) */
	virtual void videoInfo(int &width, int &height, int &fps) = 0;
};

} // namespace services
} // namespace evo
