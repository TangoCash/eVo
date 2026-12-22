// The metadata module: posters, ratings, cast and episodes for programmes,
// recordings and files, from TMDB (API v3) and TheTVDB (API v4). The
// interface only talks to evod: the keys stay here, images are cached and
// served from here (GET /meta/image/<name>).
//
// Lookup: title normalised (match.cpp), year and season/episode from the
// title and subtitle; films always from TMDB, series from the provider the
// settings name first (TheTVDB needs its own key), the other as fallback.
// TMDB as neutrino's gui/moviedb/mdb-tmdb.cpp: search/multi, details with
// credits, a retry with the part before ":" / " - ". A result whose title
// does not compare equal is "fuzzy"; one the user picked is "pinned"
// (pins.json, per recording id or file path). Programmes shorter than
// 15 minutes are not looked up.
//
// Keys: the module's secrets (tmdbKey, tvdbKey, tvdbPin). neutrino's
// tmdb_api_key (with tmdb_enabled) is taken into tmdbKey once, when the
// module has none, and again on POST /meta/import {mode}: "overwrite"
// replaces evo's key, "merge" only sets a missing one. A limiter keeps TMDB below its
// 40 requests per 10 s.
//
// Cache (cache.cpp): answers as JSON files (no database) for cacheDays,
// images beside them, in /var/tuxbox/evo/metadata/cache or the storage
// module's directory (metadata/; `cacheDir` in metadata.json until one is
// chosen there). Once a day expired answers go, and the images no answer
// names any more.
//
// API: GET /meta, GET /meta/search, PUT /meta/pin, GET /meta/image/{name},
// GET/PUT /settings/meta, POST /meta/test/{provider}, DELETE /meta/cache.
#include "module.h"
#include "fetch.h"
#include "neutrino.h"
#include "match.h"
#include "cache.h"
#include "storage.h"
#include "evo/services/epg.h"
#include "evo/services/storage.h"

#include <chrono>
#include <cmath>
#include <condition_variable>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace {

using evo::Request;
using evo::Response;

int64_t now() { return (int64_t)time(nullptr); }

std::string fnv(const std::string &s)
{
	uint64_t h = 1469598103934665603ull;
	for (unsigned char c : s) {
		h ^= c;
		h *= 1099511628211ull;
	}
	char b[20];
	snprintf(b, sizeof b, "%016llx", (unsigned long long)h);
	return b;
}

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

std::string str(const Json::Value &v)
{
	Json::StreamWriterBuilder w;
	w["indentation"] = "";
	w["emitUTF8"] = true;
	return Json::writeString(w, v);
}

std::string readFile(const std::string &p)
{
	std::ifstream f(p, std::ios::binary);
	std::stringstream s;
	s << f.rdbuf();
	return s.str();
}

bool writeFile(const std::string &path, const std::string &data)
{
	std::string tmp = path + ".tmp";
	FILE *f = fopen(tmp.c_str(), "wb");
	if (!f)
		return false;
	bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
	ok = fclose(f) == 0 && ok;
	if (!ok || rename(tmp.c_str(), path.c_str()) != 0) {
		unlink(tmp.c_str());
		return false;
	}
	return true;
}

int yearOf(const std::string &date) { return date.size() >= 4 ? atoi(date.substr(0, 4).c_str()) : 0; }

struct Query {
	std::string title, subtitle, kind, eventId, channelId, recordingId, path;
	int year = 0;
	int season = 0, episode = 0;
	bool haveEpisode = false;
};

class MetadataModule : public evo::Module, public evo::services::StorageUser {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "metadata";
		i.title = "Film- & Serieninfos (TMDB, TheTVDB)";
		i.version = "0.1";
		i.uses = {"epg", "recordings", "media", "storage"};
		i.features = {"tmdb", "tvdb"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		guide_ = ctx.services().get<evo::services::Guide>("epg");
		Json::Value s = ctx.settings().load();
		storage_ = ctx.services().get<evo::services::Storage>("storage");
		cacheDir_ = storage_ ? storage_->join("metadata", "Film- & Serieninfos", flashDir(), this) : flashDir();
		if (s.isObject() && s.isMember("cacheDir"))
			cacheDir_ = evo::storage::usable(s["cacheDir"].asString(), flashDir());
		evo::storage::mkdirs(cacheDir_);
		pinsPath_ = ctx.dataDir() + "/pins.json";
		pins_ = parse(readFile(pinsPath_));
		if (!pins_.isObject())
			pins_ = Json::Value(Json::objectValue);
		// nothing of its own yet: neutrino's key
		if (!s.isObject() || !s.isMember("imported")) {
			if (importNeutrino("merge"))
				ctx.log().info("TMDB-Schlüssel aus neutrino.conf übernommen");
			Json::Value w = s.isObject() ? s : Json::Value(Json::objectValue);
			w["imported"] = (Json::Int64)time(nullptr);
			ctx.settings().save(w);
		}
		ctx.http().add("POST", "/meta/import", [this](const Request &r) {
			std::string mode = r.body.get("mode", "").asString();
			if (mode != "overwrite" && mode != "merge")
				return Response::error(400, "bad-mode", "mode: overwrite oder merge");
			Json::Value j;
			j["mode"] = mode;
			j["key"] = importNeutrino(mode);
			return Response::json(j);
		});
		routes(ctx.http());
		running_ = true;
		sweeper_ = std::thread([this] { runSweep(); });
		return true;
	}

	void stop() override
	{
		{
			std::lock_guard<std::mutex> l(sweepM_);
			running_ = false;
		}
		sweepCv_.notify_all();
		if (sweeper_.joinable())
			sweeper_.join();
		if (storage_)
			storage_->leave("metadata");
	}

private:
	/* --------------------------------------------------------- settings */

	Json::Value settings()
	{
		Json::Value s = ctx_->settings().load();
		return s.isObject() ? s : Json::Value(Json::objectValue);
	}

	std::string tmdbKey() { return ctx_->settings().secret("tmdbKey"); }

	/** neutrino's TMDB key into the module's secrets; true when taken */
	bool importNeutrino(const std::string &mode)
	{
		auto n = evo::neutrino::readConf();
		if (n["tmdb_enabled"] != "1" || n["tmdb_api_key"].empty())
			return false;
		if (mode != "overwrite" && !tmdbKey().empty())
			return false;
		ctx_->settings().setSecret("tmdbKey", n["tmdb_api_key"]);
		return true;
	}

	bool tmdbOn() { return settings().get("tmdbEnabled", true).asBool() && !tmdbKey().empty(); }
	bool tvdbOn() { return settings().get("tvdbEnabled", true).asBool() && !ctx_->settings().secret("tvdbKey").empty(); }

	std::string language() { return settings().get("language", "de").asString(); }

	Json::Value settingsJson()
	{
		Json::Value s = settings();
		Json::Value j;
		j["tmdb"]["enabled"] = s.get("tmdbEnabled", true).asBool();
		j["tmdb"]["hasKey"] = !tmdbKey().empty();
		if (s.isMember("tmdbStatus"))
			j["tmdb"]["status"] = s["tmdbStatus"];
		j["tvdb"]["enabled"] = s.get("tvdbEnabled", true).asBool();
		j["tvdb"]["hasKey"] = !ctx_->settings().secret("tvdbKey").empty();
		j["tvdb"]["hasPin"] = !ctx_->settings().secret("tvdbPin").empty();
		if (s.isMember("tvdbStatus"))
			j["tvdb"]["status"] = s["tvdbStatus"];
		j["language"] = language();
		j["seriesProvider"] = s.get("seriesProvider", "tvdb").asString();
		j["autoRecordings"] = s.get("autoRecordings", false).asBool();
		j["showInEpg"] = s.get("showInEpg", true).asBool();
		j["cacheDays"] = s.get("cacheDays", 30).asInt();
		j["cacheSize"] = (Json::Int64)cacheSize();
		return j;
	}

	/* ------------------------------------------------------------ cache */

	std::string cacheDir()
	{
		std::lock_guard<std::mutex> l(m_);
		return cacheDir_;
	}

	int64_t cacheSize()
	{
		int64_t n = 0;
		for (const auto &f : evo::meta::cacheFiles(cacheDir()))
			n += f.size;
		return n;
	}

	std::string flashDir() const { return ctx_->dataDir() + "/cache"; }

	/* StorageUser */
	std::string storageDir() override { return cacheDir(); }

	bool relocate(const std::string &dir, std::string &err) override
	{
		std::lock_guard<std::mutex> work(cacheM_);
		if (!evo::storage::moveTree(cacheDir(), dir, evo::meta::isCacheFile, [&] {
			    std::lock_guard<std::mutex> l(m_);
			    cacheDir_ = dir;
		    }, err))
			return false;
		// a directory of its own is over once there is a central one
		Json::Value s = settings();
		if (s.isMember("cacheDir")) {
			s.removeMember("cacheDir");
			ctx_->settings().save(s);
		}
		return true;
	}

	void sweep()
	{
		std::lock_guard<std::mutex> work(cacheM_);
		std::string pins;
		{
			std::lock_guard<std::mutex> l(m_);
			pins = str(pins_);
		}
		const auto r = evo::meta::sweepCache(cacheDir(), now(), settings().get("cacheDays", 30).asInt(), pins);
		if (r.answers || r.images)
			ctx_->log().info("Zwischenspeicher aufgeräumt: " + std::to_string(r.answers) + " Antworten, " +
					 std::to_string(r.images) + " Bilder, " + std::to_string(r.bytes / 1024) + " KB");
	}

	/** tidies up two minutes after the start, then once a day */
	void runSweep()
	{
		std::unique_lock<std::mutex> l(sweepM_);
		auto wait = std::chrono::seconds(120);
		while (!sweepCv_.wait_for(l, wait, [this] { return !running_ || sweepNow_; }) || running_) {
			sweepNow_ = false;
			l.unlock();
			sweep();
			l.lock();
			wait = std::chrono::hours(24);
		}
	}

	/* ---------------------------------------------------------- network */

	/** TMDB: API v3 with the key as parameter, ~38 requests per 10 s */
	Json::Value tmdb(const std::string &path, const std::string &params, std::string &err)
	{
		std::string key = tmdbKey();
		if (key.empty()) {
			err = "kein TMDB-Schlüssel";
			return Json::Value();
		}
		{
			std::unique_lock<std::mutex> l(rateM_);
			auto wait = lastTmdb_ + std::chrono::milliseconds(260) - std::chrono::steady_clock::now();
			if (wait.count() > 0)
				std::this_thread::sleep_for(wait);
			lastTmdb_ = std::chrono::steady_clock::now();
		}
		std::string url = "https://api.themoviedb.org/3/" + path + "?api_key=" + evo::net::urlEncode(key) + params;
		std::string body;
		if (!evo::net::fetch(url, body, err)) {
			if (err == "HTTP 401")
				err = "invalid-key";
			return Json::Value();
		}
		return parse(body);
	}

	/** TheTVDB: API v4, a bearer token from /login (valid a month) */
	Json::Value tvdb(const std::string &path, std::string &err)
	{
		std::string token;
		{
			std::lock_guard<std::mutex> l(rateM_);
			token = tvdbToken_;
		}
		if (token.empty()) {
			std::string key = ctx_->settings().secret("tvdbKey"), pin = ctx_->settings().secret("tvdbPin");
			if (key.empty()) {
				err = "kein TheTVDB-Schlüssel";
				return Json::Value();
			}
			Json::Value b;
			b["apikey"] = key;
			if (!pin.empty())
				b["pin"] = pin;
			evo::net::FetchOptions o;
			o.post = true;
			o.postBody = str(b);
			o.headers = {"Content-Type: application/json", "Accept: application/json"};
			std::string body;
			if (!evo::net::fetch("https://api4.thetvdb.com/v4/login", body, err, o)) {
				if (err == "HTTP 401")
					err = "invalid-key";
				return Json::Value();
			}
			token = parse(body)["data"].get("token", "").asString();
			if (token.empty()) {
				err = "invalid-key";
				return Json::Value();
			}
			std::lock_guard<std::mutex> l(rateM_);
			tvdbToken_ = token;
		}
		evo::net::FetchOptions o;
		o.headers = {"Authorization: Bearer " + token, "Accept: application/json"};
		std::string body;
		if (!evo::net::fetch("https://api4.thetvdb.com/v4/" + path, body, err, o)) {
			if (err == "HTTP 401") {
				std::lock_guard<std::mutex> l(rateM_);
				tvdbToken_.clear(); // expired: a new one next time
			}
			return Json::Value();
		}
		return parse(body);
	}

	/** an image into the cache; its address at evod ("" when it fails) */
	std::string image(const std::string &url)
	{
		if (url.empty())
			return "";
		std::string ext = url.find(".png") != std::string::npos ? "png" : "jpg";
		std::string name = "img-" + fnv(url) + "." + ext;
		std::string path = cacheDir() + "/" + name;
		// used again: young for the clean-up until its answer is stored
		if (utimensat(AT_FDCWD, path.c_str(), nullptr, 0) != 0) {
			std::string data, err;
			evo::net::FetchOptions o;
			o.timeoutSeconds = 15;
			o.maxBytes = 4u << 20;
			if (!evo::net::fetch(url, data, err, o) || data.size() < 100)
				return "";
			writeFile(path, data);
		}
		return "/api/meta/image/" + name;
	}

	static std::string tmdbImg(const Json::Value &v, const char *size)
	{
		std::string p = v.isString() ? v.asString() : "";
		return p.empty() ? "" : std::string("https://image.tmdb.org/t/p/") + size + p;
	}

	/* ------------------------------------------------------------- TMDB */

	/** search/multi: films and series, best first */
	Json::Value tmdbSearch(const std::string &title, std::string &err)
	{
		std::string lang = language();
		Json::Value r = tmdb("search/multi", "&include_adult=false&language=" + lang + "&query=" + evo::net::urlEncode(title), err);
		Json::Value out(Json::arrayValue);
		for (const auto &x : r["results"])
			if (x.get("media_type", "").asString() == "movie" || x.get("media_type", "").asString() == "tv")
				out.append(x);
		return out;
	}

	/** picks from search results: same title (and year) first */
	static const Json::Value *pick(const Json::Value &results, const Query &q, bool &exact)
	{
		std::string want = evo::meta::compareKey(evo::meta::searchTitle(q.title));
		const Json::Value *best = nullptr;
		int bestScore = -1;
		for (const auto &x : results) {
			bool tv = x.get("media_type", "").asString() == "tv" || x.isMember("first_air_date") || x.isMember("seriesName") ||
				  x.get("type", "").asString() == "series";
			std::string t = x.get(tv ? "name" : "title", x.get("name", "").asString()).asString();
			std::string ot = x.get(tv ? "original_name" : "original_title", "").asString();
			int score = 0;
			if (evo::meta::compareKey(t) == want || (!ot.empty() && evo::meta::compareKey(ot) == want))
				score += 10;
			int y = yearOf(x.get(tv ? "first_air_date" : "release_date", x.get("year", "").asString()).asString());
			if (q.year && y && std::abs(y - q.year) <= 1)
				score += 5;
			if (!q.kind.empty() && (q.kind == "series") == tv)
				score += 3;
			if (q.haveEpisode && tv)
				score += 2;
			if (score > bestScore) {
				bestScore = score;
				best = &x;
			}
		}
		exact = bestScore >= 10;
		return best;
	}

	Json::Value tmdbDetails(const std::string &id, const Query &q, std::string &err)
	{
		// id: "movie/603" | "tv/1399"
		bool tv = id.rfind("tv/", 0) == 0;
		std::string lang = language();
		Json::Value d = tmdb(id, "&language=" + lang + "&append_to_response=credits,external_ids", err);
		if (d.isNull())
			return Json::Value();
		Json::Value m;
		m["provider"] = "tmdb";
		m["id"] = id;
		m["kind"] = tv ? "series" : "movie";
		m["title"] = d.get(tv ? "name" : "title", "").asString();
		std::string ot = d.get(tv ? "original_name" : "original_title", "").asString();
		if (!ot.empty() && ot != m["title"].asString())
			m["originalTitle"] = ot;
		int y = yearOf(d.get(tv ? "first_air_date" : "release_date", "").asString());
		if (y)
			m["year"] = y;
		std::string ov = d.get("overview", "").asString();
		if (ov.empty() && lang != "en") {
			std::string e2;
			Json::Value en = tmdb(id, "&language=en-US", e2);
			ov = en.get("overview", "").asString();
		}
		if (!ov.empty())
			m["overview"] = ov;
		m["genres"] = Json::arrayValue;
		for (const auto &g : d["genres"])
			m["genres"].append(g.get("name", "").asString());
		if (d.get("vote_count", 0).asInt() > 0) {
			m["rating"] = std::round(d.get("vote_average", 0).asDouble() * 10) / 10;
			m["votes"] = d["vote_count"].asInt();
		}
		int rt = tv ? (d["episode_run_time"].size() ? d["episode_run_time"][0].asInt() : 0) : d.get("runtime", 0).asInt();
		if (rt)
			m["runtime"] = rt;
		std::string poster = image(tmdbImg(d["poster_path"], "w342"));
		if (!poster.empty())
			m["poster"] = poster;
		std::string backdrop = image(tmdbImg(d["backdrop_path"], "w780"));
		if (!backdrop.empty())
			m["backdrop"] = backdrop;
		if (tv && d["networks"].size())
			m["network"] = d["networks"][0].get("name", "").asString();
		Json::Value dirs(Json::arrayValue);
		if (tv)
			for (const auto &c : d["created_by"])
				dirs.append(c.get("name", "").asString());
		else
			for (const auto &c : d["credits"]["crew"])
				if (c.get("job", "").asString() == "Director")
					dirs.append(c.get("name", "").asString());
		if (dirs.size())
			m["directors"] = dirs;
		m["cast"] = Json::arrayValue;
		int n = 0;
		for (const auto &c : d["credits"]["cast"]) {
			if (n++ >= 10)
				break;
			Json::Value p;
			p["name"] = c.get("name", "").asString();
			if (!c.get("character", "").asString().empty())
				p["role"] = c["character"].asString();
			std::string ph = image(tmdbImg(c["profile_path"], "w185"));
			if (!ph.empty())
				p["photo"] = ph;
			m["cast"].append(p);
		}
		std::string imdb = d["external_ids"].get("imdb_id", d.get("imdb_id", "").asString()).asString();
		if (!imdb.empty())
			m["imdbId"] = imdb;
		if (tv && q.haveEpisode) {
			int season = q.season ? q.season : 1;
			std::string e2;
			Json::Value e = tmdb(id + "/season/" + std::to_string(season) + "/episode/" + std::to_string(q.episode), "&language=" + lang, e2);
			if (!e.isNull() && e.isMember("episode_number")) {
				Json::Value ep;
				ep["season"] = e.get("season_number", season).asInt();
				ep["number"] = e.get("episode_number", q.episode).asInt();
				if (!e.get("name", "").asString().empty())
					ep["title"] = e["name"].asString();
				if (!e.get("overview", "").asString().empty())
					ep["overview"] = e["overview"].asString();
				std::string still = image(tmdbImg(e["still_path"], "w300"));
				if (!still.empty())
					ep["still"] = still;
				if (!e.get("air_date", "").asString().empty())
					ep["aired"] = e["air_date"].asString();
				m["episode"] = ep;
			}
		}
		return m;
	}

	Json::Value tmdbLookup(const Query &q, std::string &err)
	{
		std::string t = evo::meta::searchTitle(q.title);
		Json::Value res = tmdbSearch(t, err);
		// "Title: Subtitle" / "Title - Part": the part before
		for (const char *sep : {":", " - "}) {
			if (res.size() || !err.empty())
				break;
			auto p = t.find(sep);
			if (p != std::string::npos && p > 2)
				res = tmdbSearch(t.substr(0, p), err);
		}
		if (!res.size())
			return Json::Value();
		bool exact = false;
		const Json::Value *b = pick(res, q, exact);
		if (!b)
			return Json::Value();
		std::string id = b->get("media_type", "").asString() + "/" + std::to_string(b->get("id", 0).asInt64());
		Json::Value m = tmdbDetails(id, q, err);
		if (!m.isNull())
			m["match"] = exact ? "exact" : "fuzzy";
		return m;
	}

	/* ---------------------------------------------------------- TheTVDB */

	Json::Value tvdbDetails(const std::string &id, const Query &q, std::string &err)
	{
		// id: "series/81189"
		Json::Value d = tvdb(id + "/extended?short=true", err)["data"];
		if (d.isNull())
			return Json::Value();
		std::string lang3 = language() == "de" ? "deu" : language() == "en" ? "eng" : language();
		Json::Value tr = tvdb(id + "/translations/" + lang3, err)["data"];
		err.clear();
		Json::Value m;
		m["provider"] = "tvdb";
		m["id"] = id;
		m["kind"] = "series";
		m["title"] = tr.get("name", d.get("name", "").asString()).asString();
		if (d.get("name", "").asString() != m["title"].asString())
			m["originalTitle"] = d["name"].asString();
		int y = atoi(d.get("year", "").asString().c_str());
		if (y)
			m["year"] = y;
		std::string ov = tr.get("overview", d.get("overview", "").asString()).asString();
		if (!ov.empty())
			m["overview"] = ov;
		m["genres"] = Json::arrayValue;
		for (const auto &g : d["genres"])
			m["genres"].append(g.get("name", "").asString());
		if (d.get("averageRuntime", 0).asInt())
			m["runtime"] = d["averageRuntime"].asInt();
		std::string poster = image(d.get("image", "").asString());
		if (!poster.empty())
			m["poster"] = poster;
		for (const auto &a : d["artworks"])
			if (a.get("type", 0).asInt() == 3) { // background
				std::string bd = image(a.get("thumbnail", a.get("image", "").asString()).asString());
				if (!bd.empty()) {
					m["backdrop"] = bd;
					break;
				}
			}
		if (d["originalNetwork"].isObject())
			m["network"] = d["originalNetwork"].get("name", "").asString();
		m["cast"] = Json::arrayValue;
		int n = 0;
		for (const auto &c : d["characters"]) {
			if (c.get("peopleType", "").asString() != "Actor" || n++ >= 10)
				continue;
			Json::Value p;
			p["name"] = c.get("personName", "").asString();
			if (!c.get("name", "").asString().empty())
				p["role"] = c["name"].asString();
			std::string ph = image(c.get("personImgURL", c.get("image", "").asString()).asString());
			if (!ph.empty())
				p["photo"] = ph;
			m["cast"].append(p);
		}
		for (const auto &r : d["remoteIds"])
			if (r.get("sourceName", "").asString() == "IMDB")
				m["imdbId"] = r.get("id", "").asString();
		if (q.haveEpisode) {
			std::string e2;
			std::string path = id + "/episodes/default/" + lang3 + "?page=0&episodeNumber=" + std::to_string(q.episode) +
					   (q.season ? "&season=" + std::to_string(q.season) : "");
			Json::Value eps = tvdb(path, e2)["data"]["episodes"];
			if (eps.size()) {
				const Json::Value &e = eps[0];
				Json::Value ep;
				ep["season"] = e.get("seasonNumber", q.season).asInt();
				ep["number"] = e.get("number", q.episode).asInt();
				if (!e.get("name", "").asString().empty())
					ep["title"] = e["name"].asString();
				if (!e.get("overview", "").asString().empty())
					ep["overview"] = e["overview"].asString();
				std::string still = image(e.get("image", "").asString());
				if (!still.empty())
					ep["still"] = still;
				if (!e.get("aired", "").asString().empty())
					ep["aired"] = e["aired"].asString();
				m["episode"] = ep;
			}
		}
		return m;
	}

	Json::Value tvdbSearch(const std::string &title, std::string &err)
	{
		Json::Value r = tvdb("search?type=series&query=" + evo::net::urlEncode(title), err);
		return r["data"].isArray() ? r["data"] : Json::Value(Json::arrayValue);
	}

	Json::Value tvdbLookup(const Query &q, std::string &err)
	{
		Json::Value res = tvdbSearch(evo::meta::searchTitle(q.title), err);
		if (!res.size())
			return Json::Value();
		bool exact = false;
		const Json::Value *b = pick(res, q, exact);
		if (!b)
			return Json::Value();
		std::string tid = b->get("tvdb_id", "").asString();
		if (tid.empty())
			return Json::Value();
		Json::Value m = tvdbDetails("series/" + tid, q, err);
		if (!m.isNull())
			m["match"] = exact ? "exact" : "fuzzy";
		return m;
	}

	/* ----------------------------------------------------------- lookup */

	Query queryOf(const Request &r)
	{
		auto g = [&](const char *k) {
			auto it = r.query.find(k);
			return it == r.query.end() ? std::string() : it->second;
		};
		Query q;
		q.title = g("title");
		q.subtitle = g("subtitle");
		q.kind = g("kind");
		q.eventId = g("eventId");
		q.channelId = g("channelId");
		q.recordingId = g("recordingId");
		q.path = g("path");
		q.year = atoi(g("year").c_str());
		int y = 0;
		evo::meta::searchTitle(q.title, &y);
		if (!q.year && y)
			q.year = y;
		q.haveEpisode = evo::meta::seasonEpisode(q.subtitle, q.season, q.episode) ||
				evo::meta::seasonEpisode(q.title, q.season, q.episode);
		if (q.haveEpisode && q.kind.empty())
			q.kind = "series";
		return q;
	}

	std::string pinKey(const Query &q)
	{
		if (!q.recordingId.empty())
			return "rec:" + q.recordingId;
		if (!q.path.empty())
			return "path:" + q.path;
		return "";
	}

	Json::Value details(const std::string &provider, const std::string &id, const Query &q, std::string &err)
	{
		return provider == "tvdb" ? tvdbDetails(id, q, err) : tmdbDetails(id, q, err);
	}

	/** what the providers say about `q` (cached); null when nothing fits */
	Json::Value lookup(const Query &q, std::string &err)
	{
		if (q.title.empty())
			return Json::Value();
		// short formats (news, weather) are not asked
		if (guide_ && !q.eventId.empty()) {
			evo::services::Programme p;
			if (guide_->byId(q.eventId, p) && p.duration > 0 && p.duration < 15 * 60)
				return Json::Value();
		}
		std::string pk = pinKey(q);
		Json::Value pin;
		{
			std::lock_guard<std::mutex> l(m_);
			if (!pk.empty() && pins_.isMember(pk))
				pin = pins_[pk];
		}
		std::string key = pin.isObject() ? "pin|" + pin["provider"].asString() + "|" + pin["id"].asString() + "|" + q.subtitle
						 : q.title + "|" + q.subtitle + "|" + q.kind + "|" + std::to_string(q.year);
		const std::string file = "/q-" + fnv(key + "|" + language()) + ".json";
		Json::Value cached = parse(readFile(cacheDir() + file));
		int days = settings().get("cacheDays", 30).asInt();
		if (cached.isObject() && now() - cached.get("at", 0).asInt64() < (int64_t)days * 86400)
			return cached["result"];

		Json::Value m;
		if (pin.isObject()) {
			m = details(pin["provider"].asString(), pin["id"].asString(), q, err);
			if (!m.isNull())
				m["match"] = "pinned";
		} else {
			bool series = q.kind == "series";
			bool tvdbFirst = series && settings().get("seriesProvider", "tvdb").asString() == "tvdb" && tvdbOn();
			if (tvdbFirst)
				m = tvdbLookup(q, err);
			if (m.isNull() && tmdbOn())
				m = tmdbLookup(q, err);
			if (m.isNull() && series && !tvdbFirst && tvdbOn())
				m = tvdbLookup(q, err);
		}
		if (!err.empty() && m.isNull())
			return Json::Value(); // not cached: the network may be back next time
		Json::Value c;
		c["at"] = (Json::Int64)now();
		c["result"] = m;
		writeFile(cacheDir() + file, str(c));
		return m;
	}

	/** candidates for the user to pick (Aufnahmen → green) */
	Json::Value search(const Query &q, std::string &err)
	{
		Json::Value out(Json::arrayValue);
		std::string t = evo::meta::searchTitle(q.title);
		if (tmdbOn())
			for (const auto &x : tmdbSearch(t, err)) {
				if (out.size() >= 12)
					break;
				bool tv = x["media_type"].asString() == "tv";
				Json::Value m;
				m["provider"] = "tmdb";
				m["id"] = x["media_type"].asString() + "/" + std::to_string(x.get("id", 0).asInt64());
				m["kind"] = tv ? "series" : "movie";
				m["title"] = x.get(tv ? "name" : "title", "").asString();
				int y = yearOf(x.get(tv ? "first_air_date" : "release_date", "").asString());
				if (y)
					m["year"] = y;
				if (!x.get("overview", "").asString().empty())
					m["overview"] = x["overview"].asString();
				std::string p = image(tmdbImg(x["poster_path"], "w342"));
				if (!p.empty())
					m["poster"] = p;
				m["genres"] = Json::arrayValue;
				m["cast"] = Json::arrayValue;
				m["match"] = "fuzzy";
				out.append(m);
			}
		if (tvdbOn())
			for (const auto &x : tvdbSearch(t, err)) {
				if (out.size() >= 20)
					break;
				Json::Value m;
				m["provider"] = "tvdb";
				m["id"] = "series/" + x.get("tvdb_id", "").asString();
				m["kind"] = "series";
				m["title"] = x.get("name", "").asString();
				int y = atoi(x.get("year", "").asString().c_str());
				if (y)
					m["year"] = y;
				if (!x.get("overview", "").asString().empty())
					m["overview"] = x["overview"].asString();
				std::string p = image(x.get("image_url", "").asString());
				if (!p.empty())
					m["poster"] = p;
				m["genres"] = Json::arrayValue;
				m["cast"] = Json::arrayValue;
				m["match"] = "fuzzy";
				out.append(m);
			}
		return out;
	}

	/* ----------------------------------------------------------- routes */

	void routes(evo::Router &h)
	{
		h.add("GET", "/meta", [this](const Request &r) {
			if (!tmdbOn() && !tvdbOn())
				return Response::json(Json::Value());
			std::string err;
			Json::Value m = lookup(queryOf(r), err);
			if (m.isNull() && !err.empty())
				ctx_->log().warn("Metadaten: " + err);
			return Response::json(m);
		});
		h.add("GET", "/meta/search", [this](const Request &r) {
			std::string err;
			Json::Value l = search(queryOf(r), err);
			if (!l.size() && !err.empty())
				return Response::error(502, "provider", err);
			return Response::json(l);
		});
		h.add("PUT", "/meta/pin", [this](const Request &r) {
			Query q;
			q.recordingId = r.body.get("recordingId", "").asString();
			q.path = r.body.get("path", "").asString();
			std::string pk = pinKey(q);
			if (pk.empty())
				return Response::error(400, "no-target", "recordingId oder path fehlt");
			const Json::Value &match = r.body["match"];
			{
				std::lock_guard<std::mutex> l(m_);
				if (match.isObject())
					pins_[pk] = match;
				else
					pins_.removeMember(pk);
				writeFile(pinsPath_, str(pins_));
			}
			if (!match.isObject())
				return Response::json(Json::Value());
			std::string err;
			q.subtitle = r.body.get("subtitle", "").asString();
			q.haveEpisode = evo::meta::seasonEpisode(q.subtitle, q.season, q.episode);
			Json::Value m = details(match.get("provider", "tmdb").asString(), match.get("id", "").asString(), q, err);
			if (m.isNull())
				return Response::error(502, "provider", err.empty() ? "Nicht gefunden" : err);
			m["match"] = "pinned";
			return Response::json(m);
		});
		h.add("GET", "/meta/image/{name}", [this](const Request &r) {
			std::string n = r.params.at("name");
			if (n.find('/') != std::string::npos || n.rfind("img-", 0) != 0)
				return Response::error(404, "no-image", "Kein Bild");
			Response res;
			res.file = cacheDir() + "/" + n;
			if (access(res.file.c_str(), R_OK) != 0)
				return Response::error(404, "no-image", "Kein Bild");
			res.contentType = n.size() > 4 && n.compare(n.size() - 4, 4, ".png") == 0 ? "image/png" : "image/jpeg";
			return res;
		});
		h.add("GET", "/settings/meta", [this](const Request &) { return Response::json(settingsJson()); });
		h.add("PUT", "/settings/meta", [this](const Request &r) {
			const Json::Value &b = r.body;
			if (b.isMember("cacheDays") && (!b["cacheDays"].isInt() || b["cacheDays"].asInt() < 1 || b["cacheDays"].asInt() > 3650))
				return Response::error(400, "bad-value", "cacheDays: 1 bis 3650");
			Json::Value s = settings();
			if (b["tmdb"].isMember("enabled"))
				s["tmdbEnabled"] = b["tmdb"]["enabled"].asBool();
			if (b["tmdb"].isMember("apiKey")) {
				ctx_->settings().setSecret("tmdbKey", b["tmdb"]["apiKey"].asString());
				s.removeMember("tmdbStatus");
			}
			if (b["tvdb"].isMember("enabled"))
				s["tvdbEnabled"] = b["tvdb"]["enabled"].asBool();
			if (b["tvdb"].isMember("apiKey") || b["tvdb"].isMember("pin")) {
				if (b["tvdb"].isMember("apiKey"))
					ctx_->settings().setSecret("tvdbKey", b["tvdb"]["apiKey"].asString());
				if (b["tvdb"].isMember("pin"))
					ctx_->settings().setSecret("tvdbPin", b["tvdb"]["pin"].asString());
				s.removeMember("tvdbStatus");
				std::lock_guard<std::mutex> l(rateM_);
				tvdbToken_.clear();
			}
			for (const char *k : {"language", "seriesProvider", "autoRecordings", "showInEpg", "cacheDays"})
				if (b.isMember(k))
					s[k] = b[k];
			ctx_->settings().save(s);
			if (b.isMember("cacheDays")) {
				std::lock_guard<std::mutex> l(sweepM_);
				sweepNow_ = true;
				sweepCv_.notify_all();
			}
			return Response::json(settingsJson());
		});
		h.add("POST", "/meta/test/{provider}", [this](const Request &r) {
			std::string p = r.params.at("provider"), err;
			if (p != "tmdb" && p != "tvdb")
				return Response::error(404, "unknown-provider", "tmdb oder tvdb");
			if (p == "tmdb")
				tmdb("configuration", "", err);
			else {
				{
					std::lock_guard<std::mutex> l(rateM_);
					tvdbToken_.clear();
				}
				tvdb("languages", err);
			}
			std::string status = err.empty() ? "ok" : err == "invalid-key" || err.rfind("kein", 0) == 0 ? "invalid-key" : "unreachable";
			Json::Value s = settings();
			s[p + "Status"] = status;
			ctx_->settings().save(s);
			return Response::json(settingsJson()[p]);
		});
		h.add("DELETE", "/meta/cache", [this](const Request &) {
			std::lock_guard<std::mutex> work(cacheM_);
			evo::storage::clearTree(cacheDir(), evo::meta::isCacheFile);
			return Response::noContent();
		});
	}

	evo::Context *ctx_ = nullptr;
	evo::services::Guide *guide_ = nullptr;
	evo::services::Storage *storage_ = nullptr; // optional
	std::string cacheDir_, pinsPath_;
	/** pins_ and cacheDir_ */
	std::mutex m_;
	Json::Value pins_;
	/** one at a time: moving, tidying up and clearing the cache */
	std::mutex cacheM_;
	std::mutex sweepM_;
	std::condition_variable sweepCv_;
	bool running_ = false, sweepNow_ = false;
	std::thread sweeper_;
	std::mutex rateM_;
	std::chrono::steady_clock::time_point lastTmdb_;
	std::string tvdbToken_;
};

} // namespace

EVO_MODULE(MetadataModule)
