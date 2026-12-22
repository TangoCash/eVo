// Service "playback" (module player): files and streams with libeplayer3.
// Recordings, media and iptv hand it what to play; the player stops live
// TV's decoders for it and gives them back when it ends. Event "playback"
// {active, kind, title, ref, reason} on start and end (reason "ended",
// "stopped", "error", or "dvb" when live TV took the decoders back); the
// dvb module plays the live channel again after an end it did not cause
// itself. While a playback runs, GET /current answers with currentJson().
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include <json/json.h>

namespace evo {
namespace services {

struct PlayRequest {
	/** file path or http(s)/… address */
	std::string url;
	/** "recording" | "media" | "iptv" | "timeshift": what the interface shows */
	std::string kind = "media";
	std::string title;
	/** for kind "iptv": the channel (as GET /channels/{id} gives it) */
	Json::Value channel;
	/** http headers "Name: value\r\n…" */
	std::string headers;
	/** libeplayer3's DRM handler parameters (JSON), empty = no DRM; with
	 *  them or `privateUrl` the address stays out of the log */
	std::string drm;
	bool privateUrl = false;
	/** where to begin, seconds (resume) */
	int64_t startSeconds = 0;
	/** who asked (recording id, path): given back in the status */
	std::string ref;
	/** a file still being written (timeshift), since this Unix time:
	 *  libeplayer3 waits at its end for more, the duration is the time
	 *  since, the position counts from the first picture */
	int64_t growingSince = 0;
	/** pause once the first picture is there (timeshift: live TV stands still) */
	bool startPaused = false;
};

struct PlaybackStatus {
	bool active = false, paused = false;
	std::string kind, title, ref, url;
	Json::Value channel;
	int64_t positionMs = 0, durationMs = 0;
};

class Playback {
public:
	virtual ~Playback() = default;
	/** starts (stops what plays first); false + reason */
	virtual bool play(const PlayRequest &r, std::string &error) = 0;
	virtual void stopPlayback() = 0;
	virtual PlaybackStatus status() = 0;
	/** what plays, shaped like GET /current: state "recording" | "media" |
	 *  "iptv" | "timeshift", channel (iptv, timeshift) or null, audio tracks, playback {kind, title,
	 *  ref, paused, position, duration} in seconds */
	virtual Json::Value currentJson() = 0;
	/** audio track (index as in currentJson's audio.tracks) */
	virtual bool selectAudio(int track) = 0;
};

} // namespace services
} // namespace evo
