// The system module: what belongs to the box rather than to a feature.
//
// - standby: POST /system/standby | /system/wakeup (or event standby-request
//   {on} from another module) publishes "standby"
// - sleep timer: GET|POST /system/sleep {at | minutes | off}: standby at a
//   time; event "sleep" {at} on a change, {at, warn: true} a minute before;
//   any standby ends it
//   {on}; the dvb module stops live TV and frees its tuner, the frontpanel
//   shows the clock, the interface a dark screen
// - power: POST /system/{restart-ui|reboot|shutdown|neutrino} writes the
//   exit action for /usr/bin/evo.sh (dist/), which stops evod and
//   evo-browser and acts — only when evod runs under it (EVO_SUPERVISED)
// - time from the broadcast: the TDT (PID 0x14, table 0x70) on the live
//   demux (event "tuned") sets the system clock and the front RTC while
//   the clock is not synchronised over the network (kernel STA_UNSYNC,
//   which chrony clears), as neutrino's sectionsd does
// - GET|PUT /settings/system (interface settings), GET /system (model,
//   uptime, load, memory, storage, standby)
// - the HDMI video mode from the setting "resolution" (videomode.cpp), at
//   start and on a change. A change has to be confirmed within 30 s
//   (POST /settings/system/resolution/confirm), else the mode before comes
//   back (a mode the TV cannot show leaves a black screen); .../revert goes
//   back at once. Event "videomode" {mode, pending: seconds left}. When the
//   interface's size changes with it (720 <-> 1080, evo-browser picks its
//   size from the mode), the browser is ended and evo.sh starts it anew.
//   Automatic frame rate (setting "autoFrameRate", off by default): while
//   the player plays (event "playback"), the decoder's frame rate
//   (/proc/stb/vmpeg/0/framerate) picks a mode of the TV at the same lines
//   (24 fps -> p24, 30/60 -> 60 Hz, 25/50 -> 50 Hz; videomode.cpp), without
//   asking; at the end of the playback the mode before comes back
//   GET /settings/system lists the modes to offer ("resolutions"), each
//   marked when the TV reports it (videomode_preferred, monitor_modes)
#include "module.h"
#include "evo/services/soundprefs.h"

#include "demux.h"
#include "eit.h"
#include "videomode.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <sys/timex.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

using evo::Request;
using evo::Response;

const char *kActionFile = "/tmp/evo.exit-action";

// the script that runs neutrino; its name in images from before start-app second
bool hasNeutrino()
{
	return access("/usr/bin/neutrino.sh", X_OK) == 0 || access("/etc/init.d/start_neutrino", X_OK) == 0;
}
const char *kModeFile = "/proc/stb/video/videomode";
const int kConfirmSeconds = 30;

std::string readLine(const std::string &path)
{
	char b[1024] = "";
	FILE *f = fopen(path.c_str(), "r");
	if (!f)
		return "";
	if (!fgets(b, sizeof b, f))
		b[0] = 0;
	fclose(f);
	std::string s(b);
	while (!s.empty() && (s.back() == '\n' || s.back() == ' '))
		s.pop_back();
	return s;
}

/** a whole file (monitor_modes has one line per mode) */
std::string readAll(const std::string &path)
{
	std::string s;
	FILE *f = fopen(path.c_str(), "r");
	if (!f)
		return s;
	char b[512];
	size_t n;
	while ((n = fread(b, 1, sizeof b, f)) > 0 && s.size() < 16384)
		s.append(b, n);
	fclose(f);
	return s;
}

/** the TV's modes from its EDID, as the driver reports them */
std::vector<std::string> tvModes()
{
	return evo::videomode::tvModes(readLine("/proc/stb/video/videomode_preferred"), readAll("/proc/stb/video/monitor_modes"));
}

/** is the clock synchronised (chrony/ntpd keep STA_UNSYNC cleared) */
bool clockSynced()
{
	struct timex tx;
	memset(&tx, 0, sizeof tx);
	int r = adjtimex(&tx);
	return r != -1 && r != TIME_ERROR && !(tx.status & STA_UNSYNC);
}

class SystemModule : public evo::Module, public evo::services::SoundPrefs {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "system";
		i.title = "System (Standby, Ein/Aus, Uhrzeit)";
		i.version = "0.1";
		i.features = {"standby", "power"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		settings_ = ctx.settings().load();
		if (!settings_.isObject())
			settings_ = Json::Value(Json::objectValue);
		supervised_ = getenv("EVO_SUPERVISED") != nullptr;
		// the update module's finding (shown in /system, installed on
		// POST /system/update)
		updateToken_ = ctx.events().subscribe("update", [this](const Json::Value &e) {
			std::lock_guard<std::mutex> l(m_);
			update_ = e;
		});
		// another module asks for standby or wakeup (cec: the television
		// went off, or switched to the box)
		standbyReq_ = ctx.events().subscribe("standby-request", [this](const Json::Value &e) { setStandby(e.get("on", false).asBool()); });
		// automatic frame rate: the player's playback starts and ends
		playback_ = ctx.events().subscribe("playback", [this](const Json::Value &e) {
			std::lock_guard<std::mutex> l(m_);
			afrPlaying_ = e.get("active", false).asBool();
			afrRate_ = afrSeen_ = 0;
			// the decoder still shows the rate of what played before
			afrNext_ = Clock::now() + std::chrono::milliseconds(1500);
			if (!afrPlaying_)
				afrRestoreLocked();
			modeCv_.notify_all();
		});
		tuned_ = ctx.events().subscribe("tuned", [this](const Json::Value &e) {
			std::lock_guard<std::mutex> l(m_);
			adapter_ = e.get("adapter", -1).asInt();
			demux_ = e.get("demux", 0).asInt();
			cv_.notify_all();
		});
		{
			// the chosen mode at start, without asking (it was confirmed)
			std::lock_guard<std::mutex> l(m_);
			std::string before, after;
			if (applyModeLocked(before, after))
				ctx.log().info("Videomodus " + before + " -> " + after);
		}
		routes(ctx.http());
		ctx.services().provide<evo::services::SoundPrefs>("sound-prefs", this);
		running_ = true;
		worker_ = std::thread([this] { runTime(); });
		modeWorker_ = std::thread([this] { runMode(); });
		sleepWorker_ = std::thread([this] { runSleep(); });
		return true;
	}

	std::vector<std::string> audioLanguages() override
	{
		std::string l;
		{
			std::lock_guard<std::mutex> g(m_);
			l = settings_.get("audioLanguage", "deu").asString();
		}
		// bibliographic and terminological codes; the original sound as the
		// broadcasters mark it
		if (l == "deu")
			return {"deu", "ger"};
		if (l == "fra")
			return {"fra", "fre"};
		if (l == "orig")
			return {"qaa", "ori", "org", "mul"};
		return {l};
	}

	bool preferAc3() override
	{
		std::lock_guard<std::mutex> g(m_);
		return settings_.get("preferAc3", false).asBool();
	}

	void stop() override
	{
		{
			std::lock_guard<std::mutex> l(m_);
			running_ = false;
			cv_.notify_all();
			modeCv_.notify_all();
			sleepCv_.notify_all();
		}
		if (sleepWorker_.joinable())
			sleepWorker_.join();
		if (worker_.joinable())
			worker_.join();
		if (modeWorker_.joinable())
			modeWorker_.join();
		ctx_->events().unsubscribe(playback_);
		ctx_->events().unsubscribe(tuned_);
		ctx_->events().unsubscribe(updateToken_);
		ctx_->events().unsubscribe(standbyReq_);
		ctx_ = nullptr;
	}

private:
	/* ----------------------------------------------------- video mode */

	using Clock = std::chrono::steady_clock;

	static bool writeLine(const char *path, const std::string &s)
	{
		FILE *f = fopen(path, "w");
		if (!f)
			return false;
		bool ok = fprintf(f, "%s\n", s.c_str()) >= 0;
		return fclose(f) == 0 && ok;
	}

	// writes the mode the setting asks for; true when the mode changed.
	// m_ held
	bool applyModeLocked(std::string &before, std::string &after)
	{
		before = after = readLine(kModeFile);
		afrBase_.clear(); // the setting's mode from here on
		afrRate_ = 0;
		std::string want = evo::videomode::resolve(settings_.get("resolution", "auto").asString(),
							   tvModes(), readLine("/proc/stb/video/videomode_choices"));
		if (want.empty() || want == before)
			return false;
		if (!writeLine(kModeFile, want)) {
			ctx_->log().warn(std::string("Videomodus ") + want + ": " + strerror(errno));
			return false;
		}
		after = want;
		restartIfResized(before, after);
		return true;
	}

	// the browser picks its size from the mode: a new size needs a new
	// browser (evo.sh starts it again). A moment later, so the answer
	// to the request still arrives. m_ held
	void restartIfResized(const std::string &before, const std::string &after)
	{
		if (!supervised_ || evo::videomode::uiHeight(before) == evo::videomode::uiHeight(after))
			return;
		restartBrowser_ = true;
		restartAt_ = Clock::now() + std::chrono::milliseconds(1500);
		modeCv_.notify_all();
	}

	// m_ held
	int pendingSeconds() const
	{
		if (!pending_)
			return 0;
		auto left = std::chrono::duration_cast<std::chrono::seconds>(pendingUntil_ - Clock::now()).count();
		return left > 0 ? (int)left : 0;
	}

	// m_ held
	Json::Value modeEventLocked()
	{
		Json::Value e;
		e["mode"] = readLine(kModeFile);
		e["pending"] = pendingSeconds();
		return e;
	}

	// a changed setting "resolution": the new mode, to be confirmed. m_ held
	bool changeModeLocked(const std::string &previousSetting)
	{
		std::string before, after;
		if (!applyModeLocked(before, after))
			return false;
		ctx_->log().info("Videomodus " + before + " -> " + after + ", Bestätigung offen");
		// changed again before confirming: back to the first one
		if (!pending_) {
			pendingSetting_ = previousSetting;
			pendingMode_ = before;
		}
		pending_ = true;
		pendingUntil_ = Clock::now() + std::chrono::seconds(kConfirmSeconds);
		modeCv_.notify_all();
		return true;
	}

	// back to the mode before the unconfirmed change. m_ held
	void revertLocked()
	{
		pending_ = false;
		settings_["resolution"] = pendingSetting_;
		ctx_->settings().save(settings_);
		std::string before = readLine(kModeFile);
		if (!pendingMode_.empty() && pendingMode_ != before && writeLine(kModeFile, pendingMode_))
			restartIfResized(before, pendingMode_);
		ctx_->log().info("Videomodus zurück auf " + pendingMode_);
	}

	/* ------------------------------------------- automatic frame rate */

	// the mode before an automatic switch, back. m_ held
	void afrRestoreLocked()
	{
		if (afrBase_.empty())
			return;
		std::string now = readLine(kModeFile), back = afrBase_;
		afrBase_.clear();
		if (now != back && writeLine(kModeFile, back))
			ctx_->log().info("Bildrate: Videomodus zurück auf " + back);
	}

	// during a playback: the decoder's rate, twice the same in a row, picks
	// the mode. m_ held
	void afrCheckLocked()
	{
		afrNext_ = Clock::now() + std::chrono::seconds(2);
		if (!settings_.get("autoFrameRate", false).asBool() || pending_) {
			afrRestoreLocked();
			return;
		}
		int mHz = 0;
		{
			std::string r = readLine("/proc/stb/vmpeg/0/framerate");
			mHz = atoi(r.c_str());
		}
		if (mHz <= 0 || mHz != afrSeen_) {
			afrSeen_ = mHz;
			return;
		}
		if (mHz == afrRate_)
			return;
		afrRate_ = mHz;
		std::string now = readLine(kModeFile);
		std::string base = afrBase_.empty() ? now : afrBase_;
		std::string want = evo::videomode::forFrameRate(base, mHz, tvModes(), readLine("/proc/stb/video/videomode_choices"));
		if (want == now)
			return;
		if (!writeLine(kModeFile, want)) {
			ctx_->log().warn("Bildrate: Videomodus " + want + ": " + strerror(errno));
			return;
		}
		afrBase_ = want == base ? "" : base;
		ctx_->log().info("Bildrate " + std::to_string(mHz) + " mHz: Videomodus " + now + " -> " + want);
	}

	// confirm deadline and the browser restart
	void runMode()
	{
		std::unique_lock<std::mutex> l(m_);
		while (running_) {
			auto now = Clock::now();
			if (restartBrowser_ && now >= restartAt_) {
				restartBrowser_ = false;
				l.unlock();
				ctx_->log().info("Oberfläche startet für die neue Bildgröße neu");
				if (std::system("killall evo-browser 2>/dev/null") != 0)
					ctx_->log().warn("evo-browser läuft nicht");
				l.lock();
				continue;
			}
			if (pending_ && now >= pendingUntil_) {
				revertLocked();
				Json::Value e = modeEventLocked();
				l.unlock();
				ctx_->events().publish("videomode", e);
				l.lock();
				continue;
			}
			if (afrPlaying_ && now >= afrNext_) {
				afrCheckLocked();
				continue;
			}
			auto until = now + std::chrono::hours(1);
			if (afrPlaying_ && afrNext_ < until)
				until = afrNext_;
			if (restartBrowser_ && restartAt_ < until)
				until = restartAt_;
			if (pending_ && pendingUntil_ < until)
				until = pendingUntil_;
			modeCv_.wait_until(l, until);
		}
	}

	/* ------------------------------------------------------- TDT time */

	// every 30 s (5 min once set) one TDT from the live demux; the clock is
	// set when it is not synchronised and off by more than 2 s. Event
	// "time" {utc, source} once the clock agrees with the broadcast: the
	// epg module drops old events only after that (or with NTP).
	void runTime()
	{
		bool set = false;
		std::unique_lock<std::mutex> l(m_);
		while (running_) {
			int adapter = adapter_, demux = demux_;
			if (adapter < 0 || !settings_.get("timeFromBroadcast", true).asBool()) {
				cv_.wait_for(l, std::chrono::seconds(5));
				continue;
			}
			l.unlock();
			int64_t tdt = readTdt(adapter, demux);
			if (tdt <= 0 && !tdtWarned_) {
				ctx_->log().warn("keine TDT auf demux " + std::to_string(demux));
				tdtWarned_ = true;
			}
			if (tdt > 0 && !clockSynced()) {
				int64_t diff = tdt - (int64_t)time(nullptr);
				bool ok = diff <= 2 && diff >= -2;
				if (!ok) {
					struct timeval tv = {(time_t)tdt, 0};
					if (settimeofday(&tv, nullptr) == 0) {
						ok = true;
						ctx_->log().info("Uhrzeit aus dem Sendesignal (TDT) gestellt, " + std::to_string(diff) + " s");
						// the front RTC, for the next start (/proc/stb/fp/rtc: unix time)
						if (FILE *f = fopen("/proc/stb/fp/rtc", "w")) {
							fprintf(f, "%lld", (long long)tdt);
							fclose(f);
						}
					} else
						ctx_->log().warn(std::string("settimeofday: ") + strerror(errno));
				}
				if (ok) {
					Json::Value e;
					e["utc"] = (Json::Int64)tdt;
					e["source"] = "tdt";
					ctx_->events().publish("time", e);
				}
				set = ok;
			}
			l.lock();
			cv_.wait_for(l, std::chrono::seconds(set ? 300 : 30));
		}
	}

	/** UTC from the TDT (table 0x70: id, length, MJD + BCD time) */
	int64_t readTdt(int adapter, int demux)
	{
		evo::dvb::DemuxFilter f;
		// the TDT has no CRC: a CRC-checking filter drops it
		if (!f.open(adapter, demux) || !f.section(0x14, 0x70, -1, true, false))
			return 0;
		// at least every 30 s (EN 300 468; libstb-hal waits 30 s too), in
		// steps of a second so that stop() is not held up
		std::vector<uint8_t> s;
		for (int i = 0; i < 31 && running_ && s.empty(); i++)
			s = f.readSection(1000);
		if (s.size() < 8 || s[0] != 0x70)
			return 0;
		return evo::dvb::dvbTime(s.data() + 3);
	}

	/* ----------------------------------------------------- standby, power */

	void setStandby(bool on)
	{
		bool hadSleep;
		{
			std::lock_guard<std::mutex> l(m_);
			if (standby_ == on)
				return;
			standby_ = on;
			// the sleep timer ends with any standby
			hadSleep = on && sleepAt_;
			if (hadSleep)
				sleepAt_ = 0;
		}
		if (hadSleep)
			publishSleep(0, false);
		ctx_->log().info(on ? "Standby" : "Standby aus");
		Json::Value e;
		e["on"] = on;
		ctx_->events().publish("standby", e);
	}

	Response power(const std::string &action)
	{
		if (action == "standby") {
			setStandby(true);
			return Response::noContent();
		}
		if (action == "wakeup") {
			setStandby(false);
			return Response::noContent();
		}
		if (action == "update") {
			{
				std::lock_guard<std::mutex> l(m_);
				if (!update_.get("available", false).asBool())
					return Response::error(409, "no-update", "Kein Update verfügbar");
			}
			ctx_->events().publish("update-install", Json::Value(Json::objectValue));
			return Response::noContent();
		}
		static const struct { const char *ui, *exit; } map[] = {
			{"restart-ui", "restart"}, {"reboot", "reboot"}, {"shutdown", "poweroff"}, {"neutrino", "neutrino"},
		};
		for (const auto &m : map) {
			if (action != m.ui)
				continue;
			if (!supervised_)
				return Response::error(409, "not-supervised", "evod läuft nicht unter /usr/bin/evo.sh – Ein/Aus geht nur von dort");
			if (action == "neutrino" && !hasNeutrino())
				return Response::error(409, "no-neutrino", "In diesem Image gibt es kein neutrino");
			FILE *f = fopen(kActionFile, "w");
			if (!f || fprintf(f, "%s\n", m.exit) < 0 || fclose(f) != 0)
				return Response::error(500, "io", std::string(kActionFile) + ": " + strerror(errno));
			ctx_->log().info(std::string("Aktion für evo.sh: ") + m.exit);
			return Response::noContent();
		}
		return Response::error(404, "unknown-action", "Unbekannte Aktion: " + action);
	}

	/* ------------------------------------------------------ sleep timer */

	void publishSleep(time_t at, bool warn)
	{
		Json::Value e;
		e["at"] = at ? Json::Value((Json::Int64)at) : Json::Value();
		if (warn)
			e["warn"] = true;
		ctx_->events().publish("sleep", e);
	}

	Json::Value sleepJson()
	{
		std::lock_guard<std::mutex> l(m_);
		Json::Value j;
		j["at"] = sleepAt_ ? Json::Value((Json::Int64)sleepAt_) : Json::Value();
		return j;
	}

	Response setSleep(const Json::Value &b)
	{
		time_t now = time(nullptr), at = 0;
		if (b.get("off", false).asBool())
			at = 0;
		else if (b.isMember("at") && b["at"].isNumeric())
			at = (time_t)b["at"].asInt64();
		else if (b.isMember("minutes") && b["minutes"].isNumeric())
			at = now + (time_t)b["minutes"].asInt() * 60;
		else
			return Response::error(400, "bad-request", "at, minutes oder off fehlt");
		if (at && (at <= now || at > now + 24 * 3600))
			return Response::error(400, "bad-time", "Die Zeit liegt nicht in den nächsten 24 Stunden");
		{
			std::lock_guard<std::mutex> l(m_);
			if (standby_ && at)
				return Response::error(409, "standby", "Die Box ist schon im Standby");
			sleepAt_ = at;
			sleepWarned_ = false;
			sleepCv_.notify_all();
		}
		char t[16] = "";
		if (at) {
			struct tm tm;
			localtime_r(&at, &tm);
			strftime(t, sizeof t, "%H:%M", &tm);
		}
		ctx_->log().info(at ? std::string("Sleeptimer: Standby um ") + t : std::string("Sleeptimer aus"));
		publishSleep(at, false);
		return Response::json(sleepJson());
	}

	void runSleep()
	{
		std::unique_lock<std::mutex> l(m_);
		while (running_) {
			if (!sleepAt_) {
				sleepCv_.wait(l);
				continue;
			}
			time_t now = time(nullptr), at = sleepAt_;
			if (now >= at) {
				sleepAt_ = 0;
				l.unlock();
				ctx_->log().info("Sleeptimer abgelaufen");
				publishSleep(0, false);
				setStandby(true);
				l.lock();
				continue;
			}
			if (!sleepWarned_ && at - now <= 60) {
				// a minute before: the interface says so
				sleepWarned_ = true;
				l.unlock();
				publishSleep(at, true);
				l.lock();
				continue;
			}
			sleepCv_.wait_for(l, std::chrono::seconds(1));
		}
	}

	/* --------------------------------------------------------- routes */

	void routes(evo::Router &http)
	{
		http.add("GET", "/system/sleep", [this](const Request &) { return Response::json(sleepJson()); });
		http.add("POST", "/system/sleep", [this](const Request &r) { return setSleep(r.body); });
		http.add("POST", "/system/{action}", [this](const Request &r) { return power(r.params.at("action")); });
		http.add("GET", "/system", [this](const Request &) { return Response::json(infoJson()); });
		http.add("GET", "/settings/system", [this](const Request &) { return Response::json(settingsJson()); });
		http.add("POST", "/settings/system/resolution/{action}", [this](const Request &r) {
			const std::string &a = r.params.at("action");
			if (a != "confirm" && a != "revert")
				return Response::error(404, "unknown-action", "confirm oder revert");
			Json::Value e;
			{
				std::lock_guard<std::mutex> l(m_);
				if (!pending_)
					return Response::error(409, "nothing-pending", "Kein Videomodus wartet auf Bestätigung");
				if (a == "confirm") {
					pending_ = false;
					ctx_->log().info("Videomodus " + readLine(kModeFile) + " bestätigt");
				} else
					revertLocked();
				modeCv_.notify_all();
				e = modeEventLocked();
			}
			ctx_->events().publish("videomode", e);
			return Response::json(settingsJson());
		});
		http.add("PUT", "/settings/system", [this](const Request &r) {
			Json::Value modeEvent;
			{
				std::lock_guard<std::mutex> l(m_);
				std::string previousResolution = settings_.get("resolution", "auto").asString();
				for (const char *k : {"language", "timezone", "resolution", "aspect", "aspectMode", "audioDigital", "audioLanguage", "subtitleLanguage"})
					if (r.body.isMember(k) && r.body[k].isString())
						settings_[k] = r.body[k];
				for (const char *k : {"infobarSeconds", "zapDigitsSeconds"})
					if (r.body.isMember(k) && r.body[k].isInt())
						settings_[k] = r.body[k];
				for (const char *k : {"timeFromBroadcast", "autoFrameRate", "preferAc3"})
					if (r.body.isMember(k) && r.body[k].isBool())
						settings_[k] = r.body[k];
				ctx_->settings().save(settings_);
				if (!settings_.get("autoFrameRate", false).asBool())
					afrRestoreLocked();
				else
					afrRate_ = 0, modeCv_.notify_all(); // look again
				if (settings_.get("resolution", "auto").asString() != previousResolution && changeModeLocked(previousResolution))
					modeEvent = modeEventLocked();
			}
			if (!modeEvent.isNull())
				ctx_->events().publish("videomode", modeEvent);
			if (r.body.isMember("audioLanguage") || r.body.isMember("preferAc3"))
				ctx_->events().publish("sound-prefs", Json::Value(Json::objectValue));
			return Response::json(settingsJson());
		});
	}

	Json::Value settingsJson()
	{
		std::lock_guard<std::mutex> l(m_);
		Json::Value j;
		j["language"] = settings_.get("language", "de");
		j["timezone"] = settings_.get("timezone", "Europe/Berlin");
		j["resolution"] = settings_.get("resolution", "auto");
		j["aspect"] = settings_.get("aspect", "16:9");
		j["aspectMode"] = settings_.get("aspectMode", "letterbox");
		j["audioDigital"] = settings_.get("audioDigital", "passthrough");
		j["audioLanguage"] = settings_.get("audioLanguage", "deu");
		j["preferAc3"] = settings_.get("preferAc3", false);
		j["subtitleLanguage"] = settings_.get("subtitleLanguage", "off");
		j["infobarSeconds"] = settings_.get("infobarSeconds", 5);
		j["zapDigitsSeconds"] = settings_.get("zapDigitsSeconds", 2);
		j["timeFromBroadcast"] = settings_.get("timeFromBroadcast", true);
		j["autoFrameRate"] = settings_.get("autoFrameRate", false);
		// what the box outputs, and seconds left to confirm a change (0: none)
		j["videoMode"] = readLine(kModeFile);
		j["resolutionPending"] = pendingSeconds();
		// the modes to offer, marked when the TV reports them (its EDID)
		j["resolutions"] = Json::arrayValue;
		for (const auto &o : evo::videomode::offers(readLine("/proc/stb/video/videomode_choices"), tvModes())) {
			Json::Value r;
			r["mode"] = o.mode;
			r["tv"] = o.tv;
			j["resolutions"].append(r);
		}
		return j;
	}

	Json::Value infoJson()
	{
		Json::Value j;
		std::string model = readLine("/proc/stb/info/model");
		j["model"] = model.empty() ? "unbekannt" : model;
		// "YY.MM.build YYYYMMDDHHMM" (the version, the date of the build); an
		// older build has the date alone
		std::string v = readLine("/usr/share/evo/version");
		std::string first = v.substr(0, v.find(' '));
		if (first.size() >= 7 && first[2] == '.' && first[5] == '.')
			j["version"] = "evo " + first;
		else
			j["version"] = v.size() >= 12 ? "evo " + v.substr(0, 4) + "-" + v.substr(4, 2) + "-" + v.substr(6, 2) + " " + v.substr(8, 2) + ":" + v.substr(10, 2)
						      : "evo 0.1";
		j["uptime"] = (Json::Int64)atof(readLine("/proc/uptime").c_str());
		j["cpuLoad"] = atof(readLine("/proc/loadavg").c_str());
		long total = 0, avail = 0;
		if (FILE *f = fopen("/proc/meminfo", "r")) {
			char line[128];
			while (fgets(line, sizeof line, f)) {
				sscanf(line, "MemTotal: %ld", &total);
				sscanf(line, "MemAvailable: %ld", &avail);
			}
			fclose(f);
		}
		j["memTotal"] = (Json::Int64)total * 1024;
		j["memFree"] = (Json::Int64)avail * 1024;
		j["storage"] = Json::arrayValue;
		if (FILE *f = fopen("/proc/mounts", "r")) {
			char dev[256], dir[256], type[64];
			while (fscanf(f, "%255s %255s %63s %*[^\n]", dev, dir, type) == 3) {
				std::string d(dir);
				if (d != "/" && d.rfind("/media/", 0) != 0)
					continue;
				struct statvfs st;
				if (statvfs(dir, &st) != 0 || !st.f_blocks)
					continue;
				Json::Value s;
				s["path"] = d;
				s["total"] = (Json::Int64)st.f_blocks * st.f_frsize;
				s["free"] = (Json::Int64)st.f_bavail * st.f_frsize;
				j["storage"].append(s);
			}
			fclose(f);
		}
		std::lock_guard<std::mutex> l(m_);
		if (update_.isObject()) {
			j["update"]["available"] = update_.get("available", false).asBool();
			if (update_.isMember("version"))
				j["update"]["version"] = update_["version"];
		}
		j["standby"] = standby_;
		if (sleepAt_)
			j["sleepAt"] = (Json::Int64)sleepAt_;
		j["canSwitch"] = supervised_ && hasNeutrino();
		j["supervised"] = supervised_;
		j["clockSynced"] = clockSynced();
		return j;
	}

	evo::Context *ctx_ = nullptr;
	evo::Events::Token tuned_ = 0, updateToken_ = 0, standbyReq_ = 0;
	Json::Value update_; // under m_
	bool supervised_ = false;

	std::mutex m_;
	std::condition_variable cv_;
	Json::Value settings_;
	std::atomic<bool> running_{false};
	bool standby_ = false;
	int adapter_ = -1, demux_ = 0;
	bool tdtWarned_ = false;
	std::thread worker_;

	// sleep timer, under m_
	time_t sleepAt_ = 0; // 0: none
	bool sleepWarned_ = false;
	std::condition_variable sleepCv_;
	std::thread sleepWorker_;

	// video mode, under m_
	std::condition_variable modeCv_;
	std::thread modeWorker_;
	bool pending_ = false;            // a changed mode waits for confirmation
	// automatic frame rate
	evo::Events::Token playback_ = 0;
	bool afrPlaying_ = false;   // the player plays
	int afrSeen_ = 0;           // the decoder's rate at the last look (mHz)
	int afrRate_ = 0;           // the rate the mode was chosen for
	std::string afrBase_;       // the mode before a switch, "" = not switched
	Clock::time_point afrNext_;
	Clock::time_point pendingUntil_;
	std::string pendingSetting_;      // the setting and mode to go back to
	std::string pendingMode_;
	bool restartBrowser_ = false;
	Clock::time_point restartAt_;
};

} // namespace

EVO_MODULE(SystemModule)
