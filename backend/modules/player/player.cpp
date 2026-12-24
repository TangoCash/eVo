// The player module: owns the video and audio decoders (decoder.cpp) and
// offers them as service "av" to the dvb module; volume, the video window
// and stopping playback for the UI.
//
// Files and streams (service "playback", for recordings, media, iptv) play
// with libeplayer3 (eplayer.cpp): the module closes its decoders, hands the
// devices to libeplayer3 and opens them again when the playback ends — at
// the end of the file, POST /playback/stop, another playback, or live TV
// (playLive / stopAv: reason "dvb"). Event "playback" {active, kind,
// title, ref, reason} on start and end; the dvb module plays its channel
// again after an end it did not cause itself. On start event "zap" carries
// currentJson(), so the interface shows the playback like a channel.
//
// API: GET /playback, POST /playback/play {url, title, kind, start},
// POST /playback/{pause,resume,toggle,stop},
// POST /playback/seek {seconds, relative}, PUT /playback/audio {track}.
//
// The HDMI input (feature "hdmi-in", Vu+ 4K boxes that have one): POST
// /playback/hdmi. The decoders take it as their source, as libstb-hal and
// enigma2 (servicehdmi.cpp) do; for the other modules a playback of kind
// "hdmi" without position, pause or tracks. Stop goes back to live TV.
//
// The media of an HbbTV page (evo-browser's HbbTV view, the video script
// of wpe-browser's libwpe-hbbtv): the routes neutrino has for it under
// /api/v1/hbbtv, with its answers. GET /hbbtv {state, position, duration}
// (ms; idle, playing, paused, ended, error), POST /hbbtv/play {url, start
// ms}, /hbbtv/{pause,resume,stop}, /hbbtv/seek {position ms},
// /hbbtv/window {x, y, width, height, page_width, page_height}; 204, and
// nothing playing is not refused. A playback of kind "hbbtv"; stop ends
// only that one.
#include "module.h"
#include "bitstream.h"
#include "decoder.h"
#include "eplayer.h"
#include "pcmsink.h"
#include "spectrum.h"
#include "evo/services/av.h"
#include "evo/services/playback.h"
#include "evo/services/soundprefs.h"
#include "evo/services/volumekeys.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace {

using evo::Request;
using evo::Response;
using evo::services::PlaybackStatus;
using evo::services::PlayRequest;

/** the boxes with an HDMI input (libstb-hal's hardware_caps.c) */
bool hasHdmiIn()
{
	std::string model;
	std::ifstream("/proc/stb/info/vumodel") >> model;
	return model == "duo4k" || model == "duo4kse" || model == "uno4kse" || model == "ultimo4k";
}

class PlayerModule : public evo::Module, public evo::services::AvOutput, public evo::services::Playback {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "player";
		i.title = "Wiedergabe (Bild und Ton)";
		i.version = "0.2";
		i.features = {"player", "playback"};
		if (hasHdmiIn())
			i.features.push_back("hdmi-in");
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		std::string err;
		// a previous evod (restart) may still hold them for a moment
		for (int i = 0;; i++) {
			err.clear();
			if (video_.open(err) && audio_.open(err))
				break;
			if (i >= 50 || err.find("busy") == std::string::npos) {
				ctx.log().warn("Kein Decoder: " + err);
				return false;
			}
			if (i == 0)
				ctx.log().info("Decoder belegt, warte: " + err);
			std::this_thread::sleep_for(std::chrono::milliseconds(200));
		}
		evo::player::EPlayer::setLog([this](const std::string &l) { ctx_->log().info("eplayer3: " + l); });
		if (evo::player::installPcmSink())
			ctx.log().info("Dekodierter Ton (PCM) über ALSA");
		Json::Value s = ctx.settings().load();
		volume_ = s.get("volume", 50).asInt();
		muted_ = s.get("muted", false).asBool();
		applyLevelLocked();
		video_.fullscreen();

		ctx.services().provide<evo::services::AvOutput>("av", this);
		ctx.services().provide<evo::services::Playback>("playback", this);
		routes(ctx.http());
		if (!evo::player::EPlayer::available())
			ctx.log().info("ohne libeplayer3 gebaut: keine Datei- und Stream-Wiedergabe");
		// passthrough switched, or the volume keys given to another device
		for (const char *e : {"stbproc", "cec"})
			levelTokens_.push_back(ctx.events().subscribe(e, [this](const Json::Value &) {
				std::lock_guard<std::mutex> l(m_);
				applyLevelLocked();
			}));
		running_ = true;
		watcher_ = std::thread([this] { watch(); });
		// the spectrum of the PCM libeplayer3 decodes itself
		spectrumOf_ = &spectrum_;
		evo::player::setPcmTap([](const unsigned char *d, unsigned len, long long pts, int rate, int ch) {
			if (evo::player::Spectrum *s = spectrumOf_)
				s->push((const int16_t *)d, len / (2 * ch), ch, rate, pts);
		});
		spectrumWorker_ = std::thread([this] { runSpectrum(); });
		return true;
	}

	void stop() override
	{
		for (int t : levelTokens_)
			ctx_->events().unsubscribe(t);
		levelTokens_.clear();
		{
			std::lock_guard<std::mutex> l(wm_);
			running_ = false;
		}
		wcv_.notify_all();
		if (watcher_.joinable())
			watcher_.join();
		if (spectrumWorker_.joinable())
			spectrumWorker_.join();
		evo::player::setPcmTap(nullptr);
		spectrumOf_ = nullptr;
		endPlayback("stopped");
		std::lock_guard<std::mutex> l(m_);
		video_.stop();
		audio_.stop();
		evo::player::EPlayer::setLog(nullptr);
	}

	/* ------------------------------------------------------------ AvOutput */

	bool playLive(const evo::services::LiveStream &s, std::string &error) override
	{
		endPlayback("dvb"); // live TV takes the decoders back
		std::lock_guard<std::mutex> l(m_);
		video_.stop(false);
		audio_.stop();
		pcr_.close();
		lastDemux_ = s.demux;
		// PCR, then audio and video, then continue (enigma2's order)
		if (s.pcrPid && s.pcrPid < 0x1fff) {
			if (!pcr_.open(s.adapter, s.demux) || !pcr_.decoder(s.pcrPid, evo::dvb::DemuxFilter::Target::Pcr, 0))
				ctx_->log().warn("PCR: " + pcr_.error());
		}
		bool ok = true;
		if (s.audioPid && !audio_.start(s.demux, s.audioPid, s.audioType, error))
			ok = false;
		if (s.videoPid && !video_.start(s.demux, s.videoPid, s.videoType, error))
			ok = false;
		video_.unfreeze();
		audio_.unfreeze();
		coded_ = s.audioPid ? evo::player::codedOf(s.audioType) : evo::player::Coded::None;
		applyLevelLocked();
		return ok;
	}

	bool switchAudio(uint16_t pid, int type) override
	{
		std::lock_guard<std::mutex> l(m_);
		if (playing_)
			return false;
		std::string err;
		audio_.stop();
		bool ok = audio_.start(lastDemux_, pid, type, err);
		audio_.unfreeze();
		coded_ = evo::player::codedOf(type);
		applyLevelLocked();
		return ok;
	}

	void stopAv() override
	{
		endPlayback("dvb");
		std::lock_guard<std::mutex> l(m_);
		video_.stop();
		audio_.stop();
		pcr_.close();
	}

	void videoInfo(int &w, int &h, int &fps) override { video_.info(w, h, fps); }

	/* ------------------------------------------------------------ Playback */

	bool play(const PlayRequest &r, std::string &error) override
	{
		if (!evo::player::EPlayer::available()) {
			error = "Ohne libeplayer3 gebaut: keine Datei- und Stream-Wiedergabe";
			return false;
		}
		// "dvb": one playback follows the other, live TV is not to come back
		// in between and take the decoders from it
		bool replaced = endPlayback("dvb");
		bool ok;
		{
			std::lock_guard<std::mutex> l(m_);
			// the devices to libeplayer3, as cPlayback does with cVideo/cAudio
			pcr_.close();
			video_.stop();
			audio_.stop();
			video_.close();
			audio_.close();
			audio_.setDeviceAccess(false);
			spectrum_.reset();
			ok = ep_.start(r.url, r.headers, r.drm, r.growingSince > 0, error);
			if (ok) {
				playing_ = true;
				req_ = r;
				ptsBase_ = -1;
				pausedOnce_ = false;
				pendingSeek_ = std::max<int64_t>(0, r.startSeconds);
				pausedSeek_ = -1;
				startedAt_ = std::chrono::steady_clock::now();
				preferAc3Locked();
				codedOfPlaybackLocked();
				applyLevelLocked();
			} else
				reopenLocked();
		}
		if (!ok) {
			ctx_->log().warn("Wiedergabe " + (r.privateUrl || !r.drm.empty() ? r.title : r.url) + ": " + error);
			// neither the old one nor the new one: now live TV may
			if (replaced)
				ctx_->events().publish("playback", eventJson(PlayRequest(), false, "error"));
			return false;
		}
		ctx_->log().info("Wiedergabe: " + (r.title.empty() && !r.privateUrl ? r.url : r.title));
		ctx_->events().publish("playback", eventJson(r, true, ""));
		Json::Value z;
		z["current"] = currentJson();
		ctx_->events().publish("zap", z);
		return true;
	}

	/** the HDMI input: the module's own decoders stay open for it */
	bool playHdmiIn(std::string &error)
	{
		{
			std::lock_guard<std::mutex> l(m_);
			if (playing_ && !fileLocked())
				return true; // shown already
		}
		// "dvb": live TV is not to come back in between
		endPlayback("dvb");
		PlayRequest r;
		r.kind = "hdmi";
		r.title = "HDMI-IN";
		{
			std::lock_guard<std::mutex> l(m_);
			pcr_.close();
			video_.stop();
			audio_.stop();
			if (!video_.startHdmiIn(error) || !audio_.startHdmiIn(error)) {
				video_.stop();
				audio_.stop();
				ctx_->log().warn("HDMI-IN: " + error);
				return false;
			}
			playing_ = true;
			req_ = r;
			pendingSeek_ = 0;
			pausedSeek_ = -1;
			coded_ = evo::player::Coded::None;
			applyLevelLocked();
		}
		ctx_->log().info("Wiedergabe: HDMI-IN");
		ctx_->events().publish("playback", eventJson(r, true, ""));
		Json::Value z;
		z["current"] = currentJson();
		ctx_->events().publish("zap", z);
		return true;
	}

	void stopPlayback() override { endPlayback("stopped"); }

	PlaybackStatus status() override
	{
		std::lock_guard<std::mutex> l(m_);
		return statusLocked();
	}

	Json::Value currentJson() override
	{
		std::lock_guard<std::mutex> l(m_);
		Json::Value j;
		if (!playing_) {
			j["state"] = "none";
			j["channel"] = Json::nullValue;
			return j;
		}
		PlaybackStatus s = statusLocked();
		j["state"] = s.kind == "iptv" || s.kind == "recording" || s.kind == "timeshift" ? s.kind : "media";
		j["channel"] = s.channel.isObject() ? s.channel : Json::Value(Json::nullValue);
		int cur = 0;
		auto tracks = fileLocked() ? ep_.audioTracks(cur) : std::vector<evo::player::Track>();
		if (!tracks.empty()) {
			Json::Value a(Json::arrayValue);
			int sel = 0;
			for (size_t i = 0; i < tracks.size(); i++) {
				Json::Value t;
				t["id"] = (int)i;
				t["language"] = tracks[i].language.empty() ? "und" : tracks[i].language;
				t["codec"] = tracks[i].codec;
				a.append(t);
				if (tracks[i].id == cur)
					sel = (int)i;
			}
			j["audio"]["tracks"] = a;
			j["audio"]["selected"] = sel;
		}
		int w = 0, h = 0, fps = 0;
		video_.info(w, h, fps);
		if (w > 0) {
			j["video"]["width"] = w;
			j["video"]["height"] = h;
			if (fps > 0)
				j["video"]["fps"] = fps;
		}
		j["playback"] = playbackJson(s);
		return j;
	}

	bool selectAudio(int track) override
	{
		std::lock_guard<std::mutex> l(m_);
		if (!fileLocked())
			return false;
		int cur = 0;
		auto tracks = ep_.audioTracks(cur);
		if (track < 0 || track >= (int)tracks.size())
			return false;
		if (!ep_.selectAudio(tracks[track].id))
			return false;
		coded_ = evo::player::codedOf(tracks[track].codec);
		applyLevelLocked();
		return true;
	}

private:
	/** m_ held: libeplayer3 plays something, not the HDMI input */
	bool fileLocked() const { return playing_ && req_.kind != "hdmi"; }

	// m_ held
	PlaybackStatus statusLocked()
	{
		PlaybackStatus s;
		if (!playing_)
			return s;
		s.active = true;
		s.paused = fileLocked() && ep_.paused();
		s.kind = req_.kind;
		s.title = req_.title;
		s.ref = req_.ref;
		s.url = req_.url;
		s.channel = req_.channel;
		positionLocked(s.positionMs, s.durationMs);
		return s;
	}

	/** libeplayer3's position; for a growing file from its first picture
	 *  (the PTS of a TS is absolute) and the time it has been written (m_ held) */
	void positionLocked(int64_t &posMs, int64_t &durMs)
	{
		if (!fileLocked())
			return;
		ep_.position(posMs, durMs);
		if (req_.growingSince <= 0)
			return;
		if (ptsBase_ < 0 && posMs > 0)
			ptsBase_ = posMs;
		posMs = ptsBase_ < 0 ? 0 : std::max<int64_t>(0, posMs - ptsBase_);
		durMs = std::max<int64_t>(posMs, ((int64_t)time(nullptr) - req_.growingSince) * 1000);
	}

	static Json::Value playbackJson(const PlaybackStatus &s)
	{
		Json::Value j;
		j["active"] = s.active;
		if (!s.active)
			return j;
		j["kind"] = s.kind;
		j["title"] = s.title;
		j["ref"] = s.ref;
		j["paused"] = s.paused;
		j["position"] = (Json::Int64)(s.positionMs / 1000);
		j["duration"] = (Json::Int64)(s.durationMs / 1000);
		return j;
	}

	static Json::Value eventJson(const PlayRequest &r, bool active, const std::string &reason)
	{
		Json::Value e;
		e["active"] = active;
		e["kind"] = r.kind;
		e["title"] = r.title;
		e["ref"] = r.ref;
		if (!reason.empty())
			e["reason"] = reason;
		return e;
	}

	// m_ held: the devices back to the module's decoders
	void reopenLocked()
	{
		std::string err;
		audio_.setDeviceAccess(true);
		if (!video_.open(err) || !audio_.open(err))
			ctx_->log().warn("Decoder nach der Wiedergabe: " + err);
		video_.fullscreen();
		coded_ = evo::player::Coded::None;
		applyLevelLocked();
	}

	/** m_ held: the box's level. A stream handed on undecoded goes out at
	 *  full level, its volume is set where it is decoded; with passthrough
	 *  on and the volume keys at the television or AV receiver (HDMI-CEC)
	 *  decoded sound too, else it would stay behind by what the box takes
	 *  off. Muting works in every case. */
	void applyLevelLocked()
	{
		auto read = [](const char *p) {
			std::string v;
			std::ifstream(p) >> v;
			return v;
		};
		bool full = evo::player::passedThrough(coded_, read);
		if (!full) {
			auto *k = ctx_->services().get<evo::services::VolumeKeys>("volume-keys");
			full = k && k->external() && evo::player::passedThrough(evo::player::Coded::Ac3, read);
		}
		audio_.setVolume(full ? 100 : volume_);
		audio_.setMute(muted_);
	}

	/** m_ held: the track libeplayer3 plays */
	void codedOfPlaybackLocked()
	{
		coded_ = evo::player::Coded::None;
		int cur = 0;
		for (const auto &t : ep_.audioTracks(cur))
			if (t.id == cur)
				coded_ = evo::player::codedOf(t.codec);
	}

	/** m_ held: at the start, the AC3 or E-AC3 track of the same language
	 *  as the one libeplayer3 took, if the user prefers it */
	void preferAc3Locked()
	{
		using evo::player::Coded;
		auto *p = ctx_->services().get<evo::services::SoundPrefs>("sound-prefs");
		if (!p || !p->preferAc3())
			return;
		auto dolby = [](const evo::player::Track &t) {
			Coded c = evo::player::codedOf(t.codec);
			return c == Coded::Ac3 || c == Coded::Ac3Plus;
		};
		int cur = 0;
		auto tracks = ep_.audioTracks(cur);
		for (const auto &now : tracks) {
			if (now.id != cur)
				continue;
			// DTS stays: it is no lesser track
			if (evo::player::codedOf(now.codec) != Coded::None)
				return;
			for (const auto &t : tracks)
				if (dolby(t) && t.language == now.language) {
					ep_.selectAudio(t.id);
					return;
				}
		}
	}

	/** ends a running playback; event "playback" (outside m_). false: none ran */
	bool endPlayback(const std::string &reason)
	{
		PlayRequest r;
		int64_t posMs = 0, durMs = 0;
		{
			std::lock_guard<std::mutex> l(m_);
			if (!playing_)
				return false;
			r = req_;
			positionLocked(posMs, durMs);
			if (fileLocked())
				ep_.stop();
			else {
				// closed and opened again below: back to the demux as source
				video_.close();
				audio_.close();
			}
			playing_ = false;
			if (r.kind == "hbbtv")
				hbbtvEnd_ = reason == "ended" ? "ended" : "";
			reopenLocked();
		}
		ctx_->log().info("Wiedergabe beendet (" + reason + ")");
		Json::Value e = eventJson(r, false, reason);
		// where it stopped (the recordings module keeps it for resume)
		e["position"] = (Json::Int64)(posMs / 1000);
		e["duration"] = (Json::Int64)(durMs / 1000);
		ctx_->events().publish("playback", e);
		return true;
	}

	/** event "spectrum" {bands: 32 × 0..100, low to high} every 40 ms while
	 *  a playback without video plays, for the moment heard (its PTS);
	 *  nothing when paused */
	void runSpectrum()
	{
		while (true) {
			std::this_thread::sleep_for(std::chrono::milliseconds(40));
			{
				std::lock_guard<std::mutex> l(wm_);
				if (!running_)
					break;
			}
			int64_t posMs = -1, durMs = 0;
			{
				std::lock_guard<std::mutex> l(m_);
				if (fileLocked() && !ep_.paused())
					ep_.position(posMs, durMs);
			}
			std::vector<int> b;
			if (posMs <= 0 || !spectrum_.bands(posMs * 90, b))
				continue;
			Json::Value e;
			e["bands"] = Json::arrayValue;
			for (int v : b)
				e["bands"].append(v);
			ctx_->events().publish("spectrum", e);
		}
	}

	/** end of the file; the resume position once it plays */
	void watch()
	{
		std::unique_lock<std::mutex> wl(wm_);
		while (running_) {
			wcv_.wait_for(wl, std::chrono::milliseconds(300));
			if (!running_)
				break;
			wl.unlock();
			bool ended = false;
			{
				std::lock_guard<std::mutex> l(m_);
				if (fileLocked()) {
					// libeplayer3 takes a seek only once it plays (cPlayback's init_jump)
					if (pendingSeek_ > 0 && !ep_.paused() && std::chrono::steady_clock::now() - startedAt_ > std::chrono::milliseconds(1000)) {
						ep_.seek(pendingSeek_, true);
						pendingSeek_ = 0;
					}
					// timeshift: stand still on the first picture
					if (req_.startPaused && !pausedOnce_) {
						int64_t pos = 0, dur = 0;
						ep_.position(pos, dur);
						if (pos > 0 || std::chrono::steady_clock::now() - startedAt_ > std::chrono::seconds(3)) {
							ep_.pause();
							pausedOnce_ = true;
						}
					}
					ended = ep_.ended();
				}
			}
			if (ended)
				endPlayback("ended");
			wl.lock();
		}
	}

	Json::Value volumeJson()
	{
		Json::Value v;
		v["volume"] = volume_;
		v["muted"] = muted_;
		return v;
	}

	void routes(evo::Router &h)
	{
		h.add("GET", "/volume", [this](const Request &) { return Response::json(volumeJson()); });
		h.add("PUT", "/volume", [this](const Request &r) {
			{
				std::lock_guard<std::mutex> l(m_);
				if (r.body.isMember("volume"))
					volume_ = std::max(0, std::min(100, r.body["volume"].asInt()));
				if (r.body.isMember("muted"))
					muted_ = r.body["muted"].asBool();
				applyLevelLocked();
				Json::Value s = ctx_->settings().load();
				s["volume"] = volume_;
				s["muted"] = muted_;
				ctx_->settings().save(s);
			}
			Json::Value v = volumeJson();
			ctx_->events().publish("volume", v);
			return Response::json(v);
		});
		h.add("POST", "/video/window", [this](const Request &r) {
			std::lock_guard<std::mutex> l(m_);
			const Json::Value &b = r.body;
			if (b.get("full", false).asBool() || !b.isMember("width")) {
				video_.fullscreen();
				return Response::noContent();
			}
			double pw = b.get("page_width", 1280).asDouble(), ph = b.get("page_height", 720).asDouble();
			if (pw <= 0 || ph <= 0)
				return Response::error(400, "bad-window", "page_width/page_height fehlen");
			auto sx = [&](double v) { return (int)(v * 720.0 / pw + 0.5); };
			auto sy = [&](double v) { return (int)(v * 576.0 / ph + 0.5); };
			video_.window(sx(b["x"].asDouble()), sy(b["y"].asDouble()), sx(b["width"].asDouble()), sy(b["height"].asDouble()));
			return Response::noContent();
		});
		h.add("GET", "/playback", [this](const Request &) { return Response::json(playbackJson(status())); });
		h.add("POST", "/playback/{action}", [this](const Request &r) {
			const std::string a = r.params.at("action");
			if (a == "play") {
				// any file or address {url, title, kind, start}; recordings,
				// media and iptv call the service with what they know
				PlayRequest p;
				p.url = r.body.get("url", "").asString();
				if (p.url.empty())
					return Response::error(400, "bad-request", "url fehlt");
				p.title = r.body.get("title", "").asString();
				p.kind = r.body.get("kind", "media").asString();
				p.startSeconds = r.body.get("start", 0).asInt64();
				std::string err;
				if (!play(p, err))
					return Response::error(500, "playback", err);
				return Response::json(currentJson());
			}
			if (a == "hdmi") {
				if (!hasHdmiIn())
					return Response::error(404, "no-hdmi-in", "Diese Box hat keinen HDMI-Eingang");
				std::string err;
				if (!playHdmiIn(err)) {
					// live TV was stopped for it: an ended playback brings it back
					PlayRequest none;
					none.kind = "hdmi";
					ctx_->events().publish("playback", eventJson(none, false, "error"));
					return Response::error(500, "playback", err);
				}
				return Response::json(currentJson());
			}
			if (a == "stop") {
				// a file: it ends (dvb plays the channel again); live TV: off
				bool playing;
				{
					std::lock_guard<std::mutex> l(m_);
					playing = playing_;
				}
				if (playing)
					endPlayback("stopped");
				else {
					std::lock_guard<std::mutex> l(m_);
					video_.stop();
					audio_.stop();
				}
				return Response::noContent();
			}
			bool ok = false;
			{
				std::lock_guard<std::mutex> l(m_);
				if (!fileLocked())
					return Response::error(409, "not-playing", "Es läuft keine Wiedergabe");
				if (a == "pause")
					ok = ep_.pause();
				else if (a == "resume")
					ok = ep_.resume();
				else if (a == "toggle")
					ok = ep_.paused() ? ep_.resume() : ep_.pause();
				else if (a == "seek") {
					int64_t sec = r.body.get("seconds", 0).asInt64();
					bool absolute = !r.body.get("relative", true).asBool();
					if (ep_.paused())
						ep_.resume();
					pendingSeek_ = 0;
					pausedSeek_ = -1;
					ok = ep_.seek(sec, absolute);
				} else
					return Response::error(404, "unknown-action", "Unbekannte Aktion " + a);
			}
			if (!ok)
				return Response::error(500, "playback", "Die Wiedergabe nimmt " + a + " nicht an");
			return Response::json(playbackJson(status()));
		});
		hbbtvRoutes(h);
		h.add("PUT", "/playback/audio", [this](const Request &r) {
			if (!selectAudio(r.body.get("track", 0).asInt()))
				return Response::error(409, "audio", "Tonspur nicht umschaltbar");
			return Response::noContent();
		});
	}

	// m_ held
	bool hbbtvPlayingLocked() const { return playing_ && req_.kind == "hbbtv"; }

	void hbbtvRoutes(evo::Router &h)
	{
		h.add("GET", "/hbbtv", [this](const Request &) {
			std::lock_guard<std::mutex> l(m_);
			Json::Value j;
			int64_t pos = 0, dur = 0;
			if (hbbtvPlayingLocked()) {
				j["state"] = ep_.paused() ? "paused" : "playing";
				ep_.position(pos, dur);
				if (ep_.paused() && pausedSeek_ >= 0)
					pos = pausedSeek_ * 1000;
			} else {
				j["state"] = hbbtvEnd_.empty() ? "idle" : hbbtvEnd_;
				if (hbbtvEnd_ == "error")
					j["error"] = hbbtvError_;
			}
			j["position"] = (Json::Int64)pos;
			j["duration"] = (Json::Int64)dur;
			return Response::json(j);
		});
		h.add("POST", "/hbbtv/{action}", [this](const Request &r) {
			const std::string a = r.params.at("action");
			const Json::Value &b = r.body;
			if (a == "play") {
				PlayRequest p;
				p.url = b.get("url", "").asString();
				if (p.url.compare(0, 7, "http://") != 0 && p.url.compare(0, 8, "https://") != 0)
					return Response::error(400, "bad-request", "url ist keine http- oder https-Adresse");
				p.title = "HbbTV";
				p.kind = "hbbtv";
				p.startSeconds = std::max<int64_t>(0, b.get("start", 0).asInt64() / 1000);
				{
					std::lock_guard<std::mutex> l(m_);
					hbbtvEnd_.clear();
				}
				std::string err;
				if (!play(p, err)) {
					std::lock_guard<std::mutex> l(m_);
					hbbtvEnd_ = "error";
					hbbtvError_ = err;
					return Response::error(500, "playback", err);
				}
				return Response::noContent();
			}
			if (a == "stop") {
				bool mine;
				{
					std::lock_guard<std::mutex> l(m_);
					mine = hbbtvPlayingLocked();
					hbbtvEnd_.clear();
				}
				// the live picture whole again (endPlayback does it too)
				if (mine)
					endPlayback("stopped");
				std::lock_guard<std::mutex> l(m_);
				video_.fullscreen();
				return Response::noContent();
			}
			std::lock_guard<std::mutex> l(m_);
			if (a == "window") {
				double pw = b.get("page_width", 1280).asDouble(), ph = b.get("page_height", 720).asDouble();
				double x = b.get("x", 0).asDouble(), y = b.get("y", 0).asDouble();
				double w = b.get("width", 0).asDouble(), hh = b.get("height", 0).asDouble();
				// none, or (almost) the whole page: the whole screen
				if (pw <= 0 || ph <= 0 || w <= 0 || hh <= 0 || (w >= pw * 0.95 && hh >= ph * 0.95))
					video_.fullscreen();
				else
					video_.window((int)(x * 720.0 / pw + 0.5), (int)(y * 576.0 / ph + 0.5), (int)(w * 720.0 / pw + 0.5),
						      (int)(hh * 576.0 / ph + 0.5));
				return Response::noContent();
			}
			if (a != "pause" && a != "resume" && a != "seek")
				return Response::error(404, "unknown-action", "Unbekannte Aktion " + a);
			if (!hbbtvPlayingLocked())
				return Response::noContent();
			if (a == "pause")
				ep_.pause();
			else if (a == "resume") {
				ep_.resume();
				if (pausedSeek_ >= 0) {
					pendingSeek_ = 0;
					ep_.seek(pausedSeek_, true);
				}
				pausedSeek_ = -1;
			} else {
				int64_t sec = std::max<int64_t>(0, b.get("position", 0).asInt64() / 1000);
				// libeplayer3 takes no seek in pause, and applications
				// pause, seek and play: done when it goes on
				if (ep_.paused())
					pausedSeek_ = sec;
				// nor before it plays (watch())
				else if (std::chrono::steady_clock::now() - startedAt_ < std::chrono::milliseconds(1000))
					pendingSeek_ = sec;
				else
					ep_.seek(sec, true);
			}
			return Response::noContent();
		});
	}

	evo::Context *ctx_ = nullptr;
	std::mutex m_;
	evo::player::VideoDecoder video_;
	evo::player::AudioDecoder audio_;
	evo::dvb::DemuxFilter pcr_;
	evo::player::EPlayer ep_;
	int volume_ = 50;
	bool muted_ = false;
	evo::player::Coded coded_ = evo::player::Coded::None; // the track playing
	std::vector<int> levelTokens_;
	int lastDemux_ = 0;

	// the file or stream playing, under m_
	bool playing_ = false;
	PlayRequest req_;
	int64_t pendingSeek_ = 0;
	int64_t pausedSeek_ = -1; // asked for by an HbbTV application in pause, -1: none
	int64_t ptsBase_ = -1;    // growing file: the first picture's position
	bool pausedOnce_ = false; // startPaused done
	std::chrono::steady_clock::time_point startedAt_;
	// how the last HbbTV playback ended: "" (stopped, never), ended, error
	std::string hbbtvEnd_, hbbtvError_;

	// watcher thread
	std::mutex wm_;
	std::condition_variable wcv_;
	bool running_ = false;
	std::thread watcher_;
	evo::player::Spectrum spectrum_;
	std::thread spectrumWorker_;
	static inline evo::player::Spectrum *spectrumOf_ = nullptr; // for the tap
};

} // namespace

EVO_MODULE(PlayerModule)
