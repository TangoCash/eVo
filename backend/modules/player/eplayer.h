// File and stream playback with libeplayer3 (source/tc-libstb-hal/
// libeplayer3, built into the player module when the buildsystem hands its
// path over): FFmpeg demuxes, libeplayer3's writers feed /dev/dvb/adapter0/
// video0 and audio0 themselves. The calls as libstb-hal's cPlayback
// (libarmbox/playback_libeplayer3.cpp) makes them, without its cVideo and
// cAudio globals: the player module closes its own decoders before a start
// and opens them again after the stop. libeplayer3 has one global context,
// so there is one EPlayer.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace evo {
namespace player {

struct Track {
	int id = 0;
	std::string language; // ISO 639-2 or "und"
	std::string codec;    // "AAC", "AC3", …
};

class EPlayer {
public:
	/** built with libeplayer3 (else every start fails with a reason) */
	static bool available();
	/** where libeplayer3's log lines go (info; debug only with
	 *  EVO_EPLAYER_DEBUG in the environment) */
	static void setLog(std::function<void(const std::string &)> fn);

	/** opens and starts `url` (file path or http(s)/… address); headers
	 *  "Name: value\r\n…" for http; `growing`: a file still being written
	 *  (timeshift) — libeplayer3's progressive mode waits at its end;
	 *  `drm`: its DRM handler's parameters (JSON), empty = none */
	bool start(const std::string &url, const std::string &headers, const std::string &drm, bool growing, std::string &error);
	void stop();
	bool active() const { return active_; }
	/** ended by itself (end of file, stream gone) */
	bool ended() const;
	bool pause();
	bool resume();
	bool paused() const;
	/** seconds, relative to the position or absolute */
	bool seek(int64_t seconds, bool absolute);
	/** milliseconds; duration 0 when unknown (live streams) */
	bool position(int64_t &posMs, int64_t &durMs) const;
	std::vector<Track> audioTracks(int &current) const;
	bool selectAudio(int id);

private:
	bool active_ = false;
	int audio_ = 0;
};

} // namespace player
} // namespace evo
