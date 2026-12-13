// The weather module: the current weather for the home screen.
//
// Where: the module's settings ({city, latitude, longitude}). Nowhere:
// GET /weather answers null and nothing goes out.
// From: OpenWeatherMap with an API key (the module's secret "apiKey";
// apiVersion 3.0: One Call, else 2.5 current weather), without a key
// Open-Meteo (no key needed).
// neutrino's weather settings (weather_enabled, weather_location "lat,lon",
// weather_city, weather_api_key, weather_api_version in neutrino.conf) are
// taken into these once, when the module has none yet, and again on
// POST /weather/import {mode}: "overwrite" takes neutrino's place and key,
// "merge" only what evo lacks. After that neutrino.conf is not read.
// Fetched at most every 20 minutes, on a thread of its own; GET /weather
// answers from what it has ({location, temperature, condition}).
//
// GET/PUT /settings/weather {city, latitude, longitude, apiKey (write
// only)}; PUT with a city and no coordinates looks them up (Open-Meteo
// geocoding), PUT without city and coordinates takes neutrino's place again.
#include "module.h"
#include "fetch.h"
#include "neutrino.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <ctime>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>

namespace {

using evo::Request;
using evo::Response;

Json::Value parse(const std::string &s)
{
	Json::Value v;
	Json::CharReaderBuilder b;
	std::string err;
	std::unique_ptr<Json::CharReader> r(b.newCharReader());
	if (s.empty() || !r->parse(s.data(), s.data() + s.size(), &v, &err))
		return Json::Value();
	return v;
}

/** OpenWeatherMap condition id → the interface's conditions */
const char *owmCondition(int id)
{
	if (id >= 200 && id < 300)
		return "storm";
	if (id >= 300 && id < 600)
		return "rain";
	if (id >= 600 && id < 700)
		return "snow";
	if (id >= 700 && id < 800)
		return "fog";
	if (id == 800 || id == 801)
		return "clear";
	return "cloudy";
}

/** WMO weather code (Open-Meteo) → the interface's conditions */
const char *wmoCondition(int c)
{
	if (c <= 1)
		return "clear";
	if (c <= 3)
		return "cloudy";
	if (c == 45 || c == 48)
		return "fog";
	if ((c >= 71 && c <= 77) || c == 85 || c == 86)
		return "snow";
	if (c >= 95)
		return "storm";
	return "rain";
}

class WeatherModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "weather";
		i.title = "Wetter";
		i.version = "0.1";
		i.features = {"weather"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		// nothing of its own yet: neutrino's
		Json::Value s = ctx.settings().load();
		if (!s.isObject() || !s.isMember("imported")) {
			Json::Value r = importNeutrino("merge");
			ctx.log().info(std::string("Wettereinstellungen aus neutrino.conf: ") + (r["place"].asBool() ? "Ort" : "kein Ort") +
				       (r["key"].asBool() ? ", API-Schlüssel" : ""));
		}
		ctx.http().add("POST", "/weather/import", [this](const Request &r) {
			std::string mode = r.body.get("mode", "").asString();
			if (mode != "overwrite" && mode != "merge")
				return Response::error(400, "bad-mode", "mode: overwrite oder merge");
			Json::Value j = importNeutrino(mode);
			j["mode"] = mode;
			{
				std::lock_guard<std::mutex> l(m_);
				have_ = false;
				due_ = true;
			}
			cv_.notify_all();
			return Response::json(j);
		});
		ctx.http().add("GET", "/weather", [this](const Request &) {
			std::lock_guard<std::mutex> l(m_);
			return Response::json(weatherJson());
		});
		ctx.http().add("GET", "/settings/weather", [this](const Request &) {
			Place p = place();
			Json::Value j;
			j["city"] = p.city;
			if (p.valid) {
				j["latitude"] = p.lat;
				j["longitude"] = p.lon;
			}
			j["from"] = p.from;
			j["provider"] = key().empty() ? "open-meteo" : "openweathermap";
			j["hasKey"] = !key().empty();
			return Response::json(j);
		});
		ctx.http().add("PUT", "/settings/weather", [this](const Request &r) { return setPlace(r.body); });
		running_ = true;
		thread_ = std::thread([this] { run(); });
		return true;
	}

	void stop() override
	{
		{
			std::lock_guard<std::mutex> l(m_);
			running_ = false;
		}
		cv_.notify_all();
		if (thread_.joinable())
			thread_.join();
	}

private:
	struct Place {
		bool valid = false;
		double lat = 0, lon = 0;
		std::string city, from; // from: "evo" | "neutrino" | ""
	};

	Place place()
	{
		Place p;
		Json::Value s = ctx_->settings().load();
		if (s.isMember("latitude") && s.isMember("longitude") && !s.get("disabled", false).asBool()) {
			p.valid = true;
			p.lat = s["latitude"].asDouble();
			p.lon = s["longitude"].asDouble();
			p.city = s.get("city", "").asString();
			p.from = s.get("placeFrom", "evo").asString();
		}
		return p;
	}

	std::string key() { return ctx_->settings().secret("apiKey"); }

	std::string apiVersion() { return ctx_->settings().load().get("apiVersion", "").asString(); }

	/** neutrino's place into `s` ({latitude, longitude, city}); false when
	 *  neutrino has none */
	static bool neutrinoPlace(const std::map<std::string, std::string> &n, Json::Value &s)
	{
		auto get = [&n](const char *k) {
			auto it = n.find(k);
			return it == n.end() ? std::string() : it->second;
		};
		if (get("weather_enabled") != "1")
			return false;
		std::string loc = get("weather_location");
		auto comma = loc.find(',');
		if (comma == std::string::npos)
			return false;
		double lat = atof(loc.substr(0, comma).c_str()), lon = atof(loc.substr(comma + 1).c_str());
		if (lat == 0 && lon == 0)
			return false;
		s["latitude"] = lat;
		s["longitude"] = lon;
		s["city"] = get("weather_city");
		s["placeFrom"] = "neutrino";
		s.removeMember("disabled");
		return true;
	}

	/** neutrino's weather settings into the module's ("merge": only what
	 *  it lacks) */
	Json::Value importNeutrino(const std::string &mode)
	{
		auto n = evo::neutrino::readConf();
		Json::Value s = ctx_->settings().load();
		if (!s.isObject())
			s = Json::Value(Json::objectValue);
		bool over = mode == "overwrite";
		Json::Value r;
		r["place"] = false;
		r["key"] = false;
		// a place switched off stays off unless overwritten
		if ((over || (!s.isMember("latitude") && !s.get("disabled", false).asBool())) && neutrinoPlace(n, s))
			r["place"] = true;
		bool enabled = n["weather_enabled"] == "1";
		if (enabled && !n["weather_api_key"].empty() && (over || key().empty())) {
			ctx_->settings().setSecret("apiKey", n["weather_api_key"]);
			r["key"] = true;
		}
		if (enabled && !n["weather_api_version"].empty() && (over || !s.isMember("apiVersion")))
			s["apiVersion"] = n["weather_api_version"];
		s["imported"] = (Json::Int64)time(nullptr);
		ctx_->settings().save(s);
		return r;
	}

	Response setPlace(const Json::Value &b)
	{
		Json::Value s = ctx_->settings().load();
		if (!s.isObject())
			s = Json::Value(Json::objectValue);
		if (b.isMember("apiKey"))
			ctx_->settings().setSecret("apiKey", b["apiKey"].asString());
		std::string city = b.get("city", "").asString();
		if (b.get("disabled", false).asBool()) {
			s.removeMember("latitude");
			s.removeMember("longitude");
			s["disabled"] = true;
		} else if (b.isMember("latitude") && b.isMember("longitude")) {
			s["latitude"] = b["latitude"].asDouble();
			s["longitude"] = b["longitude"].asDouble();
			s["city"] = city;
			s["placeFrom"] = "evo";
			s.removeMember("disabled");
		} else if (!city.empty()) {
			// the coordinates of the place (Open-Meteo's geocoding)
			std::string body, err;
			if (!evo::net::fetch("https://geocoding-api.open-meteo.com/v1/search?count=1&language=de&name=" + evo::net::urlEncode(city), body, err))
				return Response::error(502, "geocoding", "Ort nicht gefunden: " + err);
			Json::Value g = parse(body);
			if (!g["results"].isArray() || g["results"].empty())
				return Response::error(404, "unknown-place", "Ort nicht gefunden: " + city);
			const Json::Value &r = g["results"][0];
			s["latitude"] = r["latitude"].asDouble();
			s["longitude"] = r["longitude"].asDouble();
			s["city"] = r.get("name", city).asString();
			s["placeFrom"] = "evo";
			s.removeMember("disabled");
		} else {
			// back to neutrino's place (none: no place)
			s.removeMember("latitude");
			s.removeMember("longitude");
			s.removeMember("city");
			s.removeMember("disabled");
			neutrinoPlace(evo::neutrino::readConf(), s);
		}
		ctx_->settings().save(s);
		{
			std::lock_guard<std::mutex> l(m_);
			have_ = false;
			due_ = true;
		}
		cv_.notify_all();
		Json::Value j;
		j["city"] = s.get("city", "");
		return Response::json(j);
	}

	bool update(std::string &err)
	{
		Place p = place();
		if (!p.valid) {
			std::lock_guard<std::mutex> l(m_);
			have_ = false;
			return true;
		}
		char ll[64];
		snprintf(ll, sizeof ll, "lat=%.4f&lon=%.4f", p.lat, p.lon);
		std::string k = key(), body;
		double temp = 0;
		std::string cond;
		if (!k.empty()) {
			bool v3 = apiVersion() == "3.0";
			std::string url = v3 ? std::string("https://api.openweathermap.org/data/3.0/onecall?") + ll +
						       "&exclude=minutely,hourly,daily,alerts&units=metric&appid=" + evo::net::urlEncode(k)
					     : std::string("https://api.openweathermap.org/data/2.5/weather?") + ll +
						       "&units=metric&appid=" + evo::net::urlEncode(k);
			if (!evo::net::fetch(url, body, err))
				return false;
			Json::Value j = parse(body);
			const Json::Value &cur = v3 ? j["current"] : j["main"];
			const Json::Value &w = v3 ? j["current"]["weather"] : j["weather"];
			if (!cur.isMember("temp") || !w.isArray() || w.empty()) {
				err = "unerwartete Antwort";
				return false;
			}
			temp = cur["temp"].asDouble();
			cond = owmCondition(w[0].get("id", 800).asInt());
		} else {
			char url[256];
			snprintf(url, sizeof url, "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f&current=temperature_2m,weather_code",
				 p.lat, p.lon);
			if (!evo::net::fetch(url, body, err))
				return false;
			Json::Value j = parse(body);
			if (!j["current"].isMember("temperature_2m")) {
				err = "unerwartete Antwort";
				return false;
			}
			temp = j["current"]["temperature_2m"].asDouble();
			cond = wmoCondition(j["current"].get("weather_code", 0).asInt());
		}
		std::lock_guard<std::mutex> l(m_);
		have_ = true;
		temp_ = temp;
		condition_ = cond;
		city_ = p.city;
		return true;
	}

	// null before the first answer; m_ held
	Json::Value weatherJson()
	{
		if (!have_)
			return Json::Value();
		Json::Value j;
		j["location"] = city_;
		j["temperature"] = std::round(temp_ * 10) / 10;
		j["condition"] = condition_;
		return j;
	}

	void run()
	{
		std::unique_lock<std::mutex> l(m_);
		while (running_) {
			l.unlock();
			std::string err;
			bool ok = update(err);
			if (!ok)
				ctx_->log().warn("Wetter: " + err);
			l.lock();
			// the interface asks once when Home opens: tell it about new data
			if (ok) {
				Json::Value e = weatherJson();
				l.unlock();
				ctx_->events().publish("weather", e);
				l.lock();
			}
			due_ = false;
			// every 20 minutes; after a failure in 5, in 1 while there is no
			// answer yet (at boot the network may come up late)
			auto wait = ok ? std::chrono::minutes(20) : std::chrono::minutes(have_ ? 5 : 1);
			cv_.wait_for(l, wait, [this] { return !running_ || due_; });
		}
	}

	evo::Context *ctx_ = nullptr;
	std::mutex m_;
	std::condition_variable cv_;
	bool running_ = false, due_ = false;
	std::thread thread_;
	bool have_ = false;
	double temp_ = 0;
	std::string condition_, city_;
};

} // namespace

EVO_MODULE(WeatherModule)
