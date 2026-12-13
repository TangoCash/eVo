// The frontpanel module: the box's front display. For now the hd51 and its
// kin (/dev/dbox/oled0: a line of 16 characters the driver scrolls when
// longer, /proc/stb/lcd: brightness and symbols), as neutrino's
// simple_display.cpp drives it on these boxes.
//
// Shows the channel (name or number) after a zap, the volume for a few
// seconds, the clock in standby or when set so; sets the TV, mute and
// scrambled symbols; a brightness for operation and one for standby (0–15,
// as neutrino: 255/15 per step). Listens to the events "zap", "volume"
// and "standby" — nothing else of the other modules.
//
// Settings (frontpanel.json): mode "name" | "number" | "clock",
// brightness, standbyBrightness. API: GET|PUT /settings/frontpanel.
#include "module.h"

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

const char *kDisplay = "/dev/dbox/oled0";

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
		i.features = {"frontpanel"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		if (!exists(kDisplay)) {
			ctx.log().info(std::string("kein Display (") + kDisplay + ")");
			return false;
		}
		ctx_ = &ctx;
		model_ = readLine("/proc/stb/info/model");
		brightnessPath_ = exists("/proc/stb/lcd/oled_brightness") ? "/proc/stb/lcd/oled_brightness"
				  : exists("/proc/stb/fp/oled_brightness") ? "/proc/stb/fp/oled_brightness"
									   : "";
		settings_ = ctx.settings().load();
		if (!settings_.isObject())
			settings_ = Json::Value(Json::objectValue);

		tokens_[0] = ctx.events().subscribe("zap", [this](const Json::Value &e) {
			const Json::Value &c = e["current"]["channel"];
			std::lock_guard<std::mutex> l(m_);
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
			temp_ = muted_ ? "Ton aus" : "Lautst. " + std::to_string(e.get("volume", 0).asInt());
			tempUntil_ = std::chrono::steady_clock::now() + std::chrono::seconds(3);
			changed_ = true;
			cv_.notify_all();
		});
		tokens_[2] = ctx.events().subscribe("standby", [this](const Json::Value &e) {
			std::lock_guard<std::mutex> l(m_);
			standby_ = e.get("on", false).asBool(); // the system module: {on}
			temp_.clear();
			changed_ = true;
			cv_.notify_all();
		});

		routes(ctx.http());
		procPut("/proc/stb/power/vfd", "1");
		procPut("/proc/stb/lcd/show_symbols", "1");
		write("evo");
		running_ = true;
		worker_ = std::thread([this] { run(); });
		ctx.log().info("Display " + (model_.empty() ? std::string("?") : model_) + ", " + std::to_string(width()) + " Zeichen");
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
		write(clock());
		ctx_ = nullptr;
	}

private:
	/** characters of the display: the hd51 family shows 16 */
	int width() const { return 16; }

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

	/** the text to show now (under m_) */
	std::string text()
	{
		if (!temp_.empty()) {
			if (std::chrono::steady_clock::now() < tempUntil_)
				return temp_;
			temp_.clear();
		}
		std::string mode = setting("mode", "name");
		if (standby_ || mode == "clock" || channelName_.empty())
			return clock();
		if (mode == "number" && channelNumber_ > 0)
			return std::to_string(channelNumber_);
		return channelName_;
	}

	void run()
	{
		int lastBrightness = -1;
		std::unique_lock<std::mutex> l(m_);
		while (running_) {
			cv_.wait_for(l, std::chrono::seconds(1));
			if (!running_)
				break;
			std::string t = text();
			bool tv = !standby_ && !channelName_.empty() && !radio_;
			bool mute = muted_ && !standby_, scr = scrambled_ && !standby_;
			int b = setting(standby_ ? "standbyBrightness" : "brightness", standby_ ? 3 : 10);
			changed_ = false;
			l.unlock();
			// only when it changed: writing again starts the scrolling anew
			if (t != shown_)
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
		int fd = ::open(kDisplay, O_WRONLY | O_CLOEXEC);
		if (fd < 0)
			return;
		ssize_t n = ::write(fd, t.data(), t.size());
		(void)n;
		::close(fd);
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
		j["width"] = width();
		j["mode"] = settings_.get("mode", "name").asString();
		j["brightness"] = settings_.get("brightness", 10).asInt();
		j["standbyBrightness"] = settings_.get("standbyBrightness", 3).asInt();
		return j;
	}

	evo::Context *ctx_ = nullptr;
	std::string model_, brightnessPath_;
	evo::Events::Token tokens_[3] = {0, 0, 0};

	std::mutex sm_;
	Json::Value settings_;

	// state, under m_
	std::mutex m_;
	std::condition_variable cv_;
	bool running_ = false, changed_ = false;
	std::string channelName_;
	int channelNumber_ = 0;
	bool radio_ = false, scrambled_ = false, muted_ = false, standby_ = false;
	std::string temp_;
	std::chrono::steady_clock::time_point tempUntil_;
	std::thread worker_;

	// the display as written, worker thread only
	std::string shown_;
	std::map<std::string, bool> symbols_;
};

} // namespace

EVO_MODULE(FrontpanelModule)
