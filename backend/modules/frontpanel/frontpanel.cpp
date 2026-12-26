// The frontpanel module: the box's front display, one of two kinds:
//   text    hd51: /dev/dbox/oled0, a line of 16 characters, a longer text
//           runs to its end and back (line.h); hd60, hd61, h7, bre2ze4k and
//           the small Edision boxes: four digits. /proc/stb/lcd: brightness
//           and symbols, as neutrino's simple_display.cpp drives it
//   colour  Vu+ 4K, AXAS E4HD 4K Ultra, Protek 4K: a picture of its own
//           (lcd.h): logo, clock, channel, the programme with its progress
//           and the next one
//
// Text: shows the channel (name or number; digits: the number) after a zap,
// the clock when the interface says so (no key for 5 seconds: POST
// /frontpanel/show), in standby or when set so, the volume for a few seconds.
// The keys go to the browser alone (it grabs the input devices). Sets the TV, mute and
// scrambled symbols; a brightness for operation and one for standby (0–15,
// as neutrino: 255/15 per step). Listens to the events "zap", "volume",
// "standby" and "playback"; the colour display asks the services "epg" and
// "playback" too, when they are there.
//
// Settings (frontpanel.json): mode "name" | "number" | "clock",
// brightness, standbyBrightness. API: GET|PUT /settings/frontpanel,
// POST /frontpanel/show {what}, GET /frontpanel/image (colour: what it shows, PNG).
#include "module.h"
#include "evo/services/epg.h"
#include "evo/services/playback.h"
#include "lcd.h"
#include "line.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>

namespace {

using evo::Request;
using evo::Response;

const char *const kDisplays[] = {"/dev/dbox/lcd0", "/dev/dbox/oled0"};
/** the colour display of the E4HD and the Protek 4K */
const char *const kFramebuffer = "/dev/fb1";

/** where things are on the colour display, in pixels of a w x h one; others
 *  are scaled from it. Texts: size and baseline. */
struct Layout {
	int w, h, margin, radius, gap;
	int plateY, plateW, plateH, padX, padY;
	int clock, clockY, name, nameY, title, titleY, titleStep;
	int bar, barY, times, timesY, next, nextY;
	int state, stateY; // 0: too narrow beside the name, in place of the next programme
	int volume, volumeY, level, levelY, volumeBarY;
	int idle, idleY, date, dateY; // from the middle
};
constexpr Layout kLarge = {800, 480, 28, 14, 18, 24, 220, 120, 14, 10, 104, 118, 50, 212, 42, 272, 50, 12, 346, 30, 394, 32, 450,
			   28, 210, 50, 330, 80, 334, 370, 230, 50, 42, 130};
constexpr Layout kSmall = {220, 176, 7, 5, 6, 6, 84, 46, 5, 4, 42, 44, 19, 73, 16, 94, 18, 5, 119, 13, 139, 14, 164,
			   0, 0, 18, 118, 28, 119, 132, 76, 16, 16, 46};

bool exists(const std::string &p)
{
	return access(p.c_str(), F_OK) == 0;
}

void procPut(const std::string &path, const std::string &v)
{
	FILE *f = fopen(path.c_str(), "w");
	if (!f)
		return;
	fputs(v.c_str(), f);
	fclose(f);
}

std::string readLine(const std::string &path)
{
	char b[64] = "";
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

class FrontpanelModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "frontpanel";
		i.title = "Display am Gerät";
		i.version = "0.1";
		i.uses = {"epg", "player"};
		i.features = {"frontpanel"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		// Vu+ boxes call themselves dm8000 or the like in "model"
		model_ = readLine("/proc/stb/info/vumodel");
		if (model_.empty())
			model_ = readLine("/proc/stb/info/model");
		// only an LED, though their driver has an oled0 (it drops what is written)
		if (model_ == "uno4k" || model_ == "zero4k") {
			ctx.log().info("kein Display (" + model_ + ")");
			return false;
		}
		if ((model_ == "e4hd" || model_ == "e4hdultra" || model_ == "protek4k") && lcd_.openFramebuffer(kFramebuffer)) {
			device_ = kFramebuffer;
			color_ = true;
		}
		for (const char *d : kDisplays)
			if (device_.empty() && exists(d))
				device_ = d;
		if (device_.empty()) {
			ctx.log().info("kein Display (/dev/dbox/lcd0, oled0, /dev/fb1)");
			return false;
		}
		ctx_ = &ctx;
		brightnessPath_ = exists("/proc/stb/lcd/oled_brightness") ? "/proc/stb/lcd/oled_brightness"
				  : exists("/proc/stb/fp/oled_brightness") ? "/proc/stb/fp/oled_brightness"
									   : "";
		settings_ = ctx.settings().load();
		if (!settings_.isObject())
			settings_ = Json::Value(Json::objectValue);

		tokens_[0] = ctx.events().subscribe("zap", [this](const Json::Value &e) {
			const Json::Value &c = e["current"]["channel"];
			std::lock_guard<std::mutex> l(m_);
			// "zap" also tells of a change on the same channel (scrambled)
			if (channelId_ != c.get("id", "").asString())
				clockWanted_ = false;
			channelId_ = c.get("id", "").asString();
			channelLogo_ = c.get("logo", "").asString();
			channelName_ = c.get("name", "").asString();
			channelNumber_ = c.get("number", 0).asInt();
			radio_ = c.get("radio", false).asBool();
			scrambled_ = e["current"].get("problem", "").asString() == "scrambled";
			temp_.clear();
			changed_ = true;
			cv_.notify_all();
		});
		tokens_[1] = ctx.events().subscribe("volume", [this](const Json::Value &e) {
			std::lock_guard<std::mutex> l(m_);
			muted_ = e.get("muted", false).asBool();
			volume_ = e.get("volume", 0).asInt();
			if (width_ < 8)
				temp_ = muted_ ? "mute" : evo::frontpanel::digits(volume_, width_);
			else
				temp_ = muted_ ? "Ton aus" : "Lautst. " + std::to_string(volume_);
			clockWanted_ = false;
			tempUntil_ = Clock::now() + std::chrono::seconds(3);
			changed_ = true;
			cv_.notify_all();
		});
		tokens_[2] = ctx.events().subscribe("standby", [this](const Json::Value &e) {
			std::lock_guard<std::mutex> l(m_);
			standby_ = e.get("on", false).asBool(); // the system module: {on}
			clockWanted_ = false;
			temp_.clear();
			changed_ = true;
			cv_.notify_all();
		});

		tokens_[3] = ctx.events().subscribe("playback", [this](const Json::Value &) {
			std::lock_guard<std::mutex> l(m_);
			changed_ = true;
			cv_.notify_all();
		});

		color_ = color_ || lcd_.open(device_);
		if (!color_) {
			for (const char *m : {"hd60", "hd61", "h7", "bre2ze4k", "osmini4k", "osmio4k"})
				if (model_ == m)
					width_ = 4;
			colon_ = model_ != "hd61";
			// the driver runs a text in one direction only: the module does it
			driverScroll_ = readLine(kDriverScroll);
			if (!driverScroll_.empty())
				procPut(kDriverScroll, "0");
		}
		guide_ = ctx.services().get<evo::services::Guide>("epg");
		playback_ = ctx.services().get<evo::services::Playback>("playback");
		routes(ctx.http());
		procPut("/proc/stb/power/vfd", "1");
		procPut("/proc/stb/lcd/show_symbols", "1");
		if (color_)
			drawIdle(clock(), false);
		else
			write("evo");
		running_ = true;
		worker_ = std::thread([this] { run(); });
		ctx.log().info("Display " + (model_.empty() ? std::string("?") : model_) + ", " +
			       (color_ ? std::to_string(lcd_.width()) + "x" + std::to_string(lcd_.height()) : std::to_string(width_) + " Zeichen"));
		return true;
	}

	void stop() override
	{
		{
			std::lock_guard<std::mutex> l(m_);
			running_ = false;
			cv_.notify_all();
		}
		if (worker_.joinable())
			worker_.join();
		for (auto t : tokens_)
			ctx_->events().unsubscribe(t);
		// evod ends (deep standby, restart): the clock, symbols off
		for (const char *s : {"tv", "mute", "scrambled", "recording"})
			symbol(s, false);
		if (color_)
			drawIdle(clock(), true);
		else {
			write(clockLine());
			if (!driverScroll_.empty())
				procPut(kDriverScroll, driverScroll_);
		}
		ctx_ = nullptr;
	}

private:
	using Clock = std::chrono::steady_clock;
	static constexpr const char *kDriverScroll = "/proc/stb/lcd/scroll_repeats";

	int setting(const char *key, int def)
	{
		std::lock_guard<std::mutex> l(sm_);
		return settings_.get(key, def).asInt();
	}
	std::string setting(const char *key, const char *def)
	{
		std::lock_guard<std::mutex> l(sm_);
		return settings_.get(key, def).asString();
	}

	static std::string clock()
	{
		time_t t = time(nullptr);
		struct tm tm;
		localtime_r(&t, &tm);
		char b[8];
		snprintf(b, sizeof b, "%02d:%02d", tm.tm_hour, tm.tm_min);
		return b;
	}

	/** the clock as the text display shows it */
	std::string clockLine() const
	{
		const std::string t = clock();
		return evo::frontpanel::clockLine(atoi(t.c_str()), atoi(t.c_str() + 3), width_, colon_);
	}

	/** the text to show now (under m_) */
	std::string text()
	{
		const Clock::time_point now = Clock::now();
		if (!temp_.empty()) {
			if (now < tempUntil_)
				return temp_;
			temp_.clear();
		}
		if (color_) // draws a picture of its own
			return "";
		const std::string mode = setting("mode", "name");
		std::string label = channelName_;
		if (width_ < 8)
			label = channelNumber_ > 0 ? evo::frontpanel::digits(channelNumber_, width_) : "";
		else if (mode == "number" && channelNumber_ > 0)
			label = std::to_string(channelNumber_);
		if (standby_ || mode == "clock" || label.empty()) {
			clockOn_ = true;
			return clockLine();
		}
		if (clockWanted_ && clockOn_)
			return clockLine();
		if (clockOn_ || label != label_) {
			clockOn_ = false;
			label_ = label;
			labelSince_ = now;
		}
		const int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - labelSince_).count();
		// a long name is shown to its end first
		if (clockWanted_ && ms >= evo::frontpanel::seenAfter(label, width_)) {
			clockOn_ = true;
			return clockLine();
		}
		return evo::frontpanel::window(label, width_, ms);
	}

	/* ------------------------------------------------- colour display */

	/** what the colour display is to show (taken under m_) */
	struct Scene {
		bool idle = false, dark = false, volumeShown = false, muted = false, scrambled = false;
		int volume = 0, number = 0;
		std::string id, name, logo;
	};

	static std::string hhmm(int64_t t)
	{
		time_t tt = (time_t)t;
		struct tm tm;
		localtime_r(&tt, &tm);
		char b[8];
		snprintf(b, sizeof b, "%02d:%02d", tm.tm_hour, tm.tm_min);
		return b;
	}

	static std::string hms(int64_t s)
	{
		char b[24];
		if (s >= 3600)
			snprintf(b, sizeof b, "%d:%02d:%02d", (int)(s / 3600), (int)(s / 60 % 60), (int)(s % 60));
		else
			snprintf(b, sizeof b, "%d:%02d", (int)(s / 60), (int)(s % 60));
		return b;
	}

	static std::string date()
	{
		static const char *const days[] = {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"};
		static const char *const months[] = {"Januar", "Februar", "März", "April", "Mai", "Juni", "Juli",
						     "August", "September", "Oktober", "November", "Dezember"};
		time_t t = time(nullptr);
		struct tm tm;
		localtime_r(&t, &tm);
		return std::string(days[tm.tm_wday]) + ", " + std::to_string(tm.tm_mday) + ". " + months[tm.tm_mon];
	}

	const Layout &layout() const { return lcd_.width() < 320 ? kSmall : kLarge; }
	/** a length or text size of the layout */
	int u(int v) const { return std::max(1, (int)(v * std::min(lcd_.width() / (double)layout().w, lcd_.height() / (double)layout().h))); }
	/** a height in the layout: 480x320 is taller than 800x480 scaled down */
	int v(int y) const { return y * lcd_.height() / layout().h; }

	void drawIdle(const std::string &time, bool dark)
	{
		std::lock_guard<std::mutex> l(lcdM_);
		const Layout &a = layout();
		const uint32_t front = dark ? 0xff9aa3b2 : kWhite;
		const std::string d = date();
		const int w = lcd_.width(), mid = lcd_.height() / 2;
		lcd_.clear(kBack);
		lcd_.text((w - lcd_.textWidth(u(a.idle), time)) / 2, mid + u(a.idleY), u(a.idle), front, time);
		lcd_.text((w - lcd_.textWidth(u(a.date), d)) / 2, mid + u(a.dateY), u(a.date), kGrey, d);
		lcd_.show();
	}

	void progress(int y, int64_t at, int64_t of)
	{
		const int x = u(layout().margin), w = lcd_.width() - 2 * x, h = u(layout().bar);
		lcd_.rect(x, y, w, h, kLine, h / 2);
		if (of > 0)
			lcd_.rect(x, y, std::max<int>(h, (int)(w * std::min(std::max<int64_t>(at, 0), of) / of)), h, kAccent, h / 2);
	}

	void draw(const Scene &s)
	{
		if (s.idle) {
			const std::string t = clock(), key = "idle " + t + date() + (s.dark ? "d" : "");
			if (key != drawn_)
				drawIdle(t, s.dark);
			drawn_ = key;
			return;
		}

		// the programme, or what plays from a file
		std::string title, left, right, after, name = s.name;
		int64_t at = 0, of = 0;
		const int64_t now = time(nullptr);
		evo::services::PlaybackStatus p;
		if (playback_)
			p = playback_->status();
		if (p.active && p.kind != "iptv") {
			title = p.kind == "hdmi" ? "" : p.title;
			at = p.positionMs / 1000;
			of = p.durationMs / 1000;
			left = of > 0 ? hms(at) : "";
			right = p.paused ? "Pause" : of > 0 ? hms(of) : "";
			if (name.empty())
				name = p.kind == "recording" ? "Aufnahme" : p.kind == "hdmi" ? p.title : "Mediathek";
		} else if (guide_ && !s.id.empty()) {
			evo::services::Programme e, n;
			if (guide_->at(s.id, now, e)) {
				const int64_t end = e.start + e.duration;
				title = e.title;
				at = now - e.start;
				of = e.duration;
				left = hhmm(e.start) + " – " + hhmm(end);
				right = "noch " + std::to_string((end - now + 59) / 60) + " Min.";
				if (guide_->at(s.id, end + 1, n))
					after = hhmm(n.start) + "  " + n.title;
			}
		}
		const int steps = lcd_.width() / 2;
		std::string key = clock() + "|" + std::to_string(s.number) + "|" + name + "|" + s.logo + "|" + title + "|" + left + "|" + right + "|" + after + "|" +
				  std::to_string(of > 0 ? at * steps / of : 0) + (s.scrambled ? "|x" : "|") + (s.muted ? "|m" : "|") +
				  (s.volumeShown ? std::to_string(s.volume) : "");
		if (key == drawn_)
			return;
		drawn_ = key;

		if (s.logo != logoFile_) {
			logoFile_ = s.logo;
			logo_ = evo::lcd::Image();
			if (!s.logo.empty() && !evo::lcd::Lcd::loadPng(s.logo, logo_))
				logo_ = evo::lcd::Image();
		}

		std::lock_guard<std::mutex> l(lcdM_);
		const Layout &a = layout();
		const int m = u(a.margin), w = lcd_.width() - 2 * m;
		lcd_.clear(kBack);
		if (logo_.width > 0) {
			// a plate as in the interface: many logos are dark
			lcd_.rect(m, v(a.plateY), u(a.plateW), u(a.plateH), kPlate, u(a.radius));
			lcd_.image(logo_, m + u(a.padX), v(a.plateY) + u(a.padY), u(a.plateW - 2 * a.padX), u(a.plateH - 2 * a.padY));
		}
		const std::string t = clock();
		lcd_.text(m + w - lcd_.textWidth(u(a.clock), t), v(a.clockY), u(a.clock), kWhite, t);

		const std::string number = s.number > 0 ? std::to_string(s.number) : "";
		int x = m;
		if (!number.empty())
			x += lcd_.text(x, v(a.nameY), u(a.name), kAccent, number, true) + u(a.gap);
		const std::string state = s.scrambled ? "verschlüsselt" : s.muted ? "Ton aus" : "";
		const bool beside = a.state > 0 && !state.empty();
		const int stateW = beside ? lcd_.textWidth(u(a.state), state) + u(a.gap) : 0;
		lcd_.text(x, v(a.nameY), u(a.name), kWhite, lcd_.fit(u(a.name), name, m + w - x - stateW, true), true);
		if (beside)
			lcd_.text(m + w - stateW + u(a.gap), v(a.stateY), u(a.state), kWarn, state);

		if (s.volumeShown) {
			const std::string level = s.muted ? "Ton aus" : std::to_string(s.volume);
			lcd_.text(m, v(a.volumeY), u(a.volume), kGrey, "Lautstärke");
			lcd_.text(m + w - lcd_.textWidth(u(a.level), level, true), v(a.levelY), u(a.level), kWhite, level, true);
			progress(v(a.volumeBarY), s.muted ? 0 : s.volume, 100);
			lcd_.show();
			return;
		}
		int y = v(a.titleY);
		for (const std::string &line : lcd_.wrap(u(a.title), title, w, 2)) {
			lcd_.text(m, y, u(a.title), kText, line);
			y += v(a.titleStep);
		}
		if (of > 0) {
			progress(v(a.barY), at, of);
			lcd_.text(m, v(a.timesY), u(a.times), kGrey, left);
			lcd_.text(m + w - lcd_.textWidth(u(a.times), right), v(a.timesY), u(a.times), kGrey, right);
		}
		if (!state.empty() && !beside)
			lcd_.text(m, v(a.nextY), u(a.next), kWarn, state);
		else if (!after.empty())
			lcd_.text(m, v(a.nextY), u(a.next), kGrey, lcd_.fit(u(a.next), after, w));
		lcd_.show();
	}

	void run()
	{
		int lastBrightness = -1;
		std::unique_lock<std::mutex> l(m_);
		while (running_) {
			// a running text: a look at every step
			const bool runs = !color_ && !clockOn_ && evo::frontpanel::hidden(label_, width_) > 0;
			cv_.wait_for(l, std::chrono::milliseconds(runs ? evo::frontpanel::kStepMs / 2 : 1000), [this] { return changed_ || !running_; });
			if (!running_)
				break;
			std::string t = text();
			bool tv = !standby_ && !channelName_.empty() && !radio_;
			bool mute = muted_ && !standby_, scr = scrambled_ && !standby_;
			int b = setting(standby_ ? "standbyBrightness" : "brightness", standby_ ? 3 : 10);
			Scene s;
			s.dark = standby_;
			s.idle = standby_ || setting("mode", "name") == "clock";
			s.volumeShown = !temp_.empty();
			s.volume = volume_;
			s.muted = mute;
			s.scrambled = scr;
			s.id = channelId_;
			s.name = channelName_;
			s.number = channelNumber_;
			s.logo = channelLogo_;
			changed_ = false;
			l.unlock();
			// only when it changed
			if (color_)
				draw(s);
			else if (t != shown_)
				write(t);
			symbol("tv", tv);
			symbol("mute", mute);
			symbol("scrambled", scr);
			if (b != lastBrightness) {
				brightness(b);
				lastBrightness = b;
			}
			l.lock();
		}
	}

	void write(const std::string &t)
	{
		int fd = ::open(device_.c_str(), O_WRONLY | O_CLOEXEC);
		if (fd < 0)
			return;
		ssize_t n = ::write(fd, t.data(), t.size());
		(void)n;
		::close(fd);
		std::lock_guard<std::mutex> l(shownM_);
		shown_ = t;
	}

	void symbol(const std::string &name, bool on)
	{
		auto it = symbols_.find(name);
		if (it != symbols_.end() && it->second == on)
			return;
		symbols_[name] = on;
		procPut("/proc/stb/lcd/symbol_" + name, on ? "1" : "0");
	}

	void brightness(int level)
	{
		if (level < 0)
			level = 0;
		if (level > 15)
			level = 15;
		if (!brightnessPath_.empty())
			procPut(brightnessPath_, std::to_string(255 / 15 * level));
	}

	void routes(evo::Router &http)
	{
		http.add("GET", "/frontpanel/image", [this](const Request &) {
			std::lock_guard<std::mutex> l(lcdM_);
			Response r;
			r.contentType = "image/png";
			if (color_)
				r.raw = lcd_.png();
			return r.raw.empty() ? Response::error(404, "no-image", "Das Display zeigt nur Text") : r;
		});
		http.add("POST", "/frontpanel/show", [this](const Request &r) {
			const std::string what = r.body.isObject() && r.body["what"].isString() ? r.body["what"].asString() : "";
			if (what != "clock" && what != "channel")
				return Response::error(400, "bad-value", "what: clock | channel");
			std::lock_guard<std::mutex> l(m_);
			clockWanted_ = what == "clock";
			changed_ = true;
			cv_.notify_all();
			return Response::json(Json::Value(Json::objectValue));
		});
		http.add("GET", "/settings/frontpanel", [this](const Request &) { return Response::json(settingsJson()); });
		http.add("PUT", "/settings/frontpanel", [this](const Request &r) {
			{
				std::lock_guard<std::mutex> l(sm_);
				if (r.body.isMember("mode") && r.body["mode"].isString()) {
					std::string m = r.body["mode"].asString();
					if (m == "name" || m == "number" || m == "clock")
						settings_["mode"] = m;
				}
				for (const char *k : {"brightness", "standbyBrightness"})
					if (r.body.isMember(k) && r.body[k].isInt())
						settings_[k] = std::max(0, std::min(15, r.body[k].asInt()));
				ctx_->settings().save(settings_);
			}
			std::lock_guard<std::mutex> l(m_);
			changed_ = true;
			cv_.notify_all();
			return Response::json(settingsJson());
		});
	}

	Json::Value settingsJson()
	{
		std::lock_guard<std::mutex> l(sm_);
		Json::Value j;
		j["model"] = model_;
		j["kind"] = color_ ? "color" : "text";
		j["width"] = color_ ? lcd_.width() : width_;
		if (color_)
			j["height"] = lcd_.height();
		else {
			std::lock_guard<std::mutex> t(shownM_);
			j["text"] = shown_;
		}
		j["mode"] = settings_.get("mode", "name").asString();
		j["brightness"] = settings_.get("brightness", 10).asInt();
		j["standbyBrightness"] = settings_.get("standbyBrightness", 3).asInt();
		return j;
	}

	evo::Context *ctx_ = nullptr;
	std::string device_, model_, brightnessPath_;
	evo::Events::Token tokens_[4] = {0, 0, 0, 0};
	evo::services::Guide *guide_ = nullptr;
	evo::services::Playback *playback_ = nullptr;

	static constexpr uint32_t kBack = 0xff07090d, kPlate = 0xff232a36, kLine = 0xff2a303b, kWhite = 0xffffffff, kText = 0xffdfe4ec,
				  kGrey = 0xff939cab, kAccent = 0xff7cc4ff, kWarn = 0xffffb454;
	bool color_ = false;
	std::mutex lcdM_; // the canvas: worker, GET /frontpanel/image
	evo::lcd::Lcd lcd_;
	// worker thread only
	std::string drawn_, logoFile_;
	evo::lcd::Image logo_;

	std::mutex sm_;
	Json::Value settings_;

	// state, under m_
	std::mutex m_;
	std::condition_variable cv_;
	bool running_ = false, changed_ = false;
	std::string channelId_, channelName_, channelLogo_;
	int channelNumber_ = 0, volume_ = 0;
	bool radio_ = false, scrambled_ = false, muted_ = false, standby_ = false;
	std::string temp_;
	std::chrono::steady_clock::time_point tempUntil_;
	/** the interface asked for the clock; until a zap, the volume or its next word */
	bool clockWanted_ = false;
	/** text: the name or number shown, since when, or the clock in its place */
	std::string label_;
	Clock::time_point labelSince_;
	bool clockOn_ = false;
	std::thread worker_;

	// text display, set at the start
	int width_ = 16;
	bool colon_ = true;
	std::string driverScroll_;

	// the display as written: by the worker, read by it and GET /settings/frontpanel
	std::mutex shownM_;
	std::string shown_;
	std::map<std::string, bool> symbols_;
};

} // namespace

EVO_MODULE(FrontpanelModule)
