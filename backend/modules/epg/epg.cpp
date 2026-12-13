// The epg module: the programme guide from the broadcast (EIT, PID 0x12),
// collected as neutrino's sectionsd and enigma2's epgcache do:
//
// - live: on the demux the dvb module tunes for live TV (event "tuned"),
//   present/following (0x4e/0x4f) and the schedule of this and the other
//   transport streams (0x50–0x5f, 0x60–0x6f)
// - background: tuners live TV does not use (service "tuners" of the dvb
//   module) visit the transponders of the channel list, most channels
//   first, each until nothing new comes (at most 90 s); a pass every
//   `updateHours`. Live TV takes a lent tuner back at any time.
// - a disc cache (<dataDir>/epg.cache, or `cacheDir`): read at start,
//   written after a background pass, every 2 hours when something changed
//   and on stop — not more often, the data directory is on flash.
// - a watchdog (every 10 min) drops what ended over an hour ago and what
//   lies beyond `days`; the next save writes the cache without it.
//
// Only channels of the channel list are kept, `days` ahead. Each section
// version is taken once. XMLTV (IPTV) comes later.
//
// API: GET /epg/now?channels=a,b  [{channelId, now, next}]
//      GET /epg/channel/{id}?from&to, GET /epg/grid?channels&from&to,
//      GET /epg/search?q, POST /epg/refresh, GET|PUT /settings/epg
// Event "epg" {channelIds} (at most every 2 s) when the guide changed.
#include "module.h"
#include "store.h"

#include "demux.h"
#include "eit.h"
#include "evo/services/channels.h"
#include "evo/services/epg.h"
#include "evo/services/tuners.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <functional>
#include <mutex>
#include <poll.h>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <sys/timex.h>
#include <set>
#include <sstream>
#include <thread>
#include <unistd.h>
#include <unordered_map>

namespace {

using evo::Request;
using evo::Response;
using evo::epg::Event;
using Clock = std::chrono::steady_clock;

std::string hex(unsigned v)
{
	char b[16];
	snprintf(b, sizeof(b), "%x", v);
	return b;
}

int64_t now()
{
	return (int64_t)time(nullptr);
}

int64_t monotonic()
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec;
}

/** the kernel clock is NTP-synchronised (adjtimex: STA_UNSYNC cleared) */
bool ntpSynced()
{
	struct timex tx;
	memset(&tx, 0, sizeof tx);
	int r = adjtimex(&tx);
	return r != -1 && r != TIME_ERROR && !(tx.status & STA_UNSYNC);
}

std::vector<std::string> split(const std::string &s)
{
	std::vector<std::string> r;
	std::stringstream ss(s);
	std::string p;
	while (std::getline(ss, p, ','))
		if (!p.empty())
			r.push_back(p);
	return r;
}

Json::Value eventJson(const Event &e)
{
	Json::Value j;
	j["id"] = e.channelId + ":" + hex(e.eventId);
	j["channelId"] = e.channelId;
	j["start"] = (Json::Int64)e.start;
	j["duration"] = e.duration;
	j["title"] = e.title;
	if (!e.subtitle.empty()) j["subtitle"] = e.subtitle;
	if (!e.description.empty()) j["description"] = e.description;
	if (const char *g = evo::dvb::genreName(e.genre); *g) j["genre"] = g;
	if (e.rating) j["rating"] = e.rating;
	return j;
}

int64_t num(const Request &r, const char *key, int64_t def)
{
	auto it = r.query.find(key);
	return it == r.query.end() || it->second.empty() ? def : strtoll(it->second.c_str(), nullptr, 10);
}

/** mkdir -p (cacheDir may point to a disc not prepared for evo) */
void mkdirs(const std::string &dir)
{
	for (size_t i = 1; i <= dir.size(); i++)
		if (i == dir.size() || dir[i] == '/')
			::mkdir(dir.substr(0, i).c_str(), 0755);
}

std::string tpText(const evo::services::Transponder &tp)
{
	return std::to_string(tp.frequency / 1000) + (tp.isSat() ? (tp.horizontal() ? " H" : " V") : "");
}

/* the EIT filters on one demux */
struct Filters {
	evo::dvb::DemuxFilter pf, sched, other;

	bool open(int adapter, int demux, bool otherSchedule, std::string &err)
	{
		close();
		// 0x4e/0x4f: present/following, this and other TS
		if (!pf.open(adapter, demux) || !pf.sections(0x12, 0x4e, 0xfe)) {
			err = "p/f: " + pf.error();
			return false;
		}
		// 0x50–0x5f: schedule of this TS
		if (!sched.open(adapter, demux) || !sched.sections(0x12, 0x50, 0xf0)) {
			err = "schedule: " + sched.error();
			return false;
		}
		// 0x60–0x6f: schedule of other TS (ARD, ZDF, Sky send the whole
		// bouquet's); bursts, so a larger buffer
		if (otherSchedule && (!other.open(adapter, demux) || !other.sections(0x12, 0x60, 0xf0, 1024 * 1024))) {
			err = "schedule other: " + other.error();
			return false;
		}
		return true;
	}

	void close()
	{
		pf.close();
		sched.close();
		other.close();
	}

	bool isOpen() const { return pf.isOpen(); }

	/** waits up to `ms` and hands each section read to `fn` */
	void read(int ms, const std::function<void(const uint8_t *, size_t)> &fn)
	{
		struct pollfd p[3];
		int n = 0;
		for (auto *f : {&pf, &sched, &other})
			if (f->isOpen())
				p[n++] = {f->fd(), POLLIN, 0};
		if (::poll(p, n, ms) <= 0)
			return;
		uint8_t buf[4096];
		for (int i = 0; i < n; i++) {
			if (!(p[i].revents & POLLIN))
				continue;
			// EOVERFLOW (a burst too big for the buffer): the next read goes on
			ssize_t len = ::read(p[i].fd, buf, sizeof buf);
			if (len > 0)
				fn(buf, (size_t)len);
		}
	}
};

class EpgModule : public evo::Module, public evo::services::Guide {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "epg";
		i.title = "TV-Programm (EIT)";
		i.version = "0.2";
		i.uses = {"channels"};
		i.features = {"epg"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		settings_ = ctx.settings().load();
		if (!settings_.isObject())
			settings_ = Json::Value(Json::objectValue);
		channels_ = ctx.services().get<evo::services::ChannelList>("channels");
		std::string dir = settings_.get("cacheDir", ctx.dataDir()).asString();
		mkdirs(dir);
		cachePath_ = dir + "/epg.cache";
		// the system module's word that the clock is right (set from or
		// matching the broadcast's TDT)
		timeToken_ = ctx.events().subscribe("time", [this](const Json::Value &e) {
			timeOffset_ = e.get("utc", 0).asInt64() - monotonic();
			timeOk_ = true;
		});
		tunedToken_ = ctx.events().subscribe("tuned", [this](const Json::Value &e) {
			std::lock_guard<std::mutex> l(m_);
			target_.adapter = e.get("adapter", -1).asInt();
			target_.demux = e.get("demux", 0).asInt();
			target_.prefix = e.get("idPrefix", "").asString();
			liveOnid_ = e.get("onid", 0).asUInt();
			liveTsid_ = e.get("tsid", 0).asUInt();
			int tuner = e.get("tuner", -1).asInt();
			if (tuner >= 0 && tuner == bgTuner_)
				preempted_ = true; // live TV took the lent tuner back
			gen_++;
			cv_.notify_all();
		});
		routes(ctx.http());
		ctx.services().provide<evo::services::Guide>("epg", this);
		running_ = true;
		live_ = std::thread([this] { runLive(); });
		bg_ = std::thread([this] { runBackground(); });
		wd_ = std::thread([this] { runWatchdog(); });
		return true;
	}

	void stop() override
	{
		{
			std::lock_guard<std::mutex> l(m_);
			running_ = false;
			cv_.notify_all();
		}
		if (live_.joinable())
			live_.join();
		if (bg_.joinable())
			bg_.join();
		if (wd_.joinable())
			wd_.join();
		if (ctx_) {
			ctx_->events().unsubscribe(tunedToken_);
			ctx_->events().unsubscribe(timeToken_);
			saveCache();
		}
		ctx_ = nullptr;
	}

	/* service "epg" */
	bool at(const std::string &channelId, int64_t t, evo::services::Programme &out) override
	{
		Event n;
		if (!store_.nowNext(channelId, t, &n, nullptr) || n.title.empty() || n.start > t || n.end() <= t)
			return false;
		out = programme(n);
		return true;
	}

	bool byId(const std::string &id, evo::services::Programme &out) override
	{
		auto colon = id.rfind(':');
		if (colon == std::string::npos)
			return false;
		std::string ch = id.substr(0, colon);
		unsigned long ev = strtoul(id.c_str() + colon + 1, nullptr, 16);
		const int64_t t = now();
		for (const auto &e : store_.range(ch, t - 86400, t + 21 * 86400))
			if (e.eventId == ev) {
				out = programme(e);
				return true;
			}
		return false;
	}

private:
	static evo::services::Programme programme(const Event &e)
	{
		evo::services::Programme p;
		p.id = eventJson(e)["id"].asString();
		p.start = e.start;
		p.duration = e.duration;
		p.title = e.title;
		p.subtitle = e.subtitle;
		p.description = e.description;
		return p;
	}

	struct Target {
		int adapter = -1, demux = 0;
		std::string prefix;
	};

	bool setting(const char *key, bool def) { std::lock_guard<std::mutex> l(sm_); return settings_.get(key, def).asBool(); }
	int setting(const char *key, int def) { std::lock_guard<std::mutex> l(sm_); return settings_.get(key, def).asInt(); }

	/** sleeps `d` or until stop; false when stopping */
	bool sleepFor(std::chrono::seconds d)
	{
		std::unique_lock<std::mutex> l(m_);
		cv_.wait_for(l, d, [this] { return !running_; });
		return running_;
	}

	/* ------------------------------------------------------------- live */

	void runLive()
	{
		// a wrong clock must not throw out the cache: with an unchecked
		// clock everything is loaded, the watchdog sorts it out later
		long n = store_.load(cachePath_, clockOk() ? now() : 0);
		if (n >= 0)
			ctx_->log().info("Cache: " + std::to_string(n) + " Sendungen aus " + cachePath_);
		Filters f;
		Target cur;
		unsigned seen = 0;
		auto lastFlush = Clock::now(), lastSave = lastFlush;
		for (;;) {
			{
				std::unique_lock<std::mutex> l(m_);
				if (!running_)
					break;
				if (gen_ != seen) {
					seen = gen_;
					cur = target_;
					f.close();
					std::string err;
					if (cur.adapter >= 0 && !cur.prefix.empty() && !f.open(cur.adapter, cur.demux, setting("otherSchedule", true), err))
						ctx_->log().warn("EIT " + err);
				}
				if (!f.isOpen()) {
					cv_.wait_for(l, std::chrono::seconds(2));
					continue;
				}
			}
			f.read(500, [&](const uint8_t *s, size_t len) { section(s, len, cur.prefix); });
			auto t = Clock::now();
			if (t - lastFlush >= std::chrono::seconds(2)) {
				lastFlush = t;
				flush();
			}
			if (t - lastSave >= std::chrono::hours(2)) {
				lastSave = t;
				if (dirty_)
					saveCache();
			}
		}
	}

	/* ------------------------------------------------------- background */

	void runBackground()
	{
		// live TV first: the first zap, its own EIT
		if (!sleepFor(std::chrono::seconds(30)))
			return;
		while (running_) {
			auto *tuners = ctx_->services().get<evo::services::Tuners>("tuners");
			if (!setting("background", true) || !tuners || !channels_) {
				if (!sleepFor(std::chrono::seconds(60)))
					return;
				continue;
			}
			auto list = channels_->transponders();
			int visited = 0, lent = 0;
			setStatus(0, (int)list.size(), "");
			for (const auto &ti : list) {
				if (!running_)
					return;
				{
					std::lock_guard<std::mutex> l(m_);
					if (ti.tp.onid == liveOnid_ && ti.tp.tsid == liveTsid_) {
						visited++;
						continue; // the live tuner reads it
					}
				}
				setStatus(visited, (int)list.size(), tpText(ti.tp));
				evo::services::TunerLease lease;
				std::string err;
				if (!tuners->lease(ti.tp, lease, err)) {
					visited++;
					continue; // none free, or no lock
				}
				lent++;
				int got = visit(lease, ti);
				tuners->release(lease);
				visited++;
				ctx_->log().debug("EIT " + tpText(ti.tp) + " (" + std::to_string(ti.channels) + " Sender): " + std::to_string(got) + " Abschnitte");
			}
			setStatus(visited, (int)list.size(), "");
			if (lent) {
				{
					std::lock_guard<std::mutex> l(sm_);
					lastPass_ = now();
				}
				ctx_->log().info("EIT-Durchlauf: " + std::to_string(lent) + " Transponder, " + std::to_string(store_.events()) + " Sendungen, " +
						 std::to_string(store_.channels()) + " Sender");
				saveCache();
				if (!sleepFor(std::chrono::hours(std::max(1, setting("updateHours", 24)))))
					return;
			} else if (!sleepFor(std::chrono::minutes(10))) // no tuner free: later again
				return;
		}
	}

	/** reads one transponder on a lent tuner until nothing new comes
	 *  (6 s, after at least 10 s) or 90 s; the number of new sections */
	int visit(const evo::services::TunerLease &lease, const evo::services::TransponderInfo &ti)
	{
		{
			std::lock_guard<std::mutex> l(m_);
			bgTuner_ = lease.tuner;
			preempted_ = false;
		}
		Filters f;
		std::string err;
		int got = 0;
		if (!f.open(lease.adapter, lease.demux, setting("otherSchedule", true), err))
			ctx_->log().warn("EIT " + tpText(ti.tp) + ": " + err);
		else {
			auto start = Clock::now(), lastNew = start;
			for (;;) {
				{
					std::lock_guard<std::mutex> l(m_);
					if (!running_ || preempted_)
						break;
				}
				f.read(500, [&](const uint8_t *s, size_t len) {
					if (section(s, len, ti.idPrefix)) {
						got++;
						lastNew = Clock::now();
					}
				});
				auto t = Clock::now();
				if ((t - lastNew > std::chrono::seconds(6) && t - start > std::chrono::seconds(10)) || t - start > std::chrono::seconds(90))
					break;
			}
		}
		f.close();
		std::lock_guard<std::mutex> l(m_);
		bgTuner_ = -1;
		return got;
	}

	void setStatus(int visited, int total, const std::string &tp)
	{
		std::lock_guard<std::mutex> l(sm_);
		bgVisited_ = visited;
		bgTotal_ = total;
		bgTransponder_ = tp;
	}

	/* --------------------------------------------------------- watchdog */

	// every 10 minutes, whether a tuner delivers or not (standby): what
	// ended over an hour ago goes, and what lies beyond `days` (the
	// setting may have been lowered), channels left empty too. The cache
	// is written again at the next save without them. The table of seen
	// section versions is emptied when it grows large — sections then come
	// in once more, harmlessly.
	void runWatchdog()
	{
		while (sleepFor(std::chrono::minutes(10)))
			prune();
	}

	/** the clock can be trusted for dropping events: NTP or the TDT said
	 *  so. Before that (RTC at 0 after boot, a clock set by hand) a prune
	 *  against `now` could empty the store and the cache with it. */
	bool clockOk() const
	{
		if (ntpSynced()) // settimeofday (date -s) sets STA_UNSYNC again
			return true;
		// still where the broadcast put it (a clock changed by hand since
		// would wipe the store just as well)
		return timeOk_ && std::llabs(now() - (monotonic() + timeOffset_)) < 60;
	}

	size_t prune()
	{
		if (!clockOk())
			return 0;
		const int64_t t = now();
		size_t n = store_.prune(t - 3600, t + (int64_t)std::max(1, setting("days", 7)) * 86400 + 86400);
		if (n) {
			dirty_ = true;
			ctx_->log().info("Aufgeräumt: " + std::to_string(n) + " alte Sendungen, " + std::to_string(store_.events()) + " bleiben");
		}
		std::lock_guard<std::mutex> l(seenM_);
		if (seenVersions_.size() > 200000)
			seenVersions_.clear();
		return n;
	}

	/* --------------------------------------------------------- sections */

	/** true when the section was new (not seen in this version) */
	bool section(const uint8_t *sec, size_t len, const std::string &prefix)
	{
		evo::dvb::EitSection s;
		if (!evo::dvb::parseEit(sec, len, s))
			return false;
		// each version of a section once: they come round every few seconds
		uint64_t key = (uint64_t)s.tableId << 56 | (uint64_t)s.onid << 40 | (uint64_t)s.tsid << 24 | (uint64_t)s.sid << 8 | s.sectionNumber;
		{
			std::lock_guard<std::mutex> l(seenM_);
			auto it = seenVersions_.find(key);
			if (it != seenVersions_.end() && it->second == s.version)
				return false;
			seenVersions_[key] = s.version;
		}
		const std::string id = prefix + "-" + hex(s.onid) + "-" + hex(s.tsid) + "-" + hex(s.sid);
		// the other TS's tables carry channels the list does not have
		if (channels_ && !channels_->has(id))
			return true;
		const int64_t until = clockOk() ? now() + (int64_t)std::max(1, setting("days", 7)) * 86400 : INT64_MAX;
		bool any = false;
		for (const auto &e : s.events) {
			if (!e.start || e.title.empty() || e.start > until)
				continue;
			store_.add(evo::epg::fromEit(id, e), s.presentFollowing() && s.sectionNumber == 0, e.running);
			any = true;
		}
		if (any) {
			dirty_ = true;
			std::lock_guard<std::mutex> l(changedM_);
			changed_.insert(id);
		}
		return true;
	}

	void flush()
	{
		Json::Value e;
		{
			std::lock_guard<std::mutex> l(changedM_);
			if (changed_.empty())
				return;
			e["channelIds"] = Json::arrayValue;
			for (const auto &id : changed_)
				e["channelIds"].append(id);
			changed_.clear();
		}
		ctx_->events().publish("epg", e);
	}

	void saveCache()
	{
		std::lock_guard<std::mutex> l(saveM_);
		prune();
		auto t0 = Clock::now();
		dirty_ = false;
		if (!store_.save(cachePath_)) {
			ctx_->log().warn("Cache: " + cachePath_ + " nicht geschrieben");
			return;
		}
		std::lock_guard<std::mutex> s(sm_);
		lastSave_ = now();
		ctx_->log().info("Cache: " + std::to_string(store_.events()) + " Sendungen in " + cachePath_ + " (" +
				 std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count()) + " ms)");
	}

	/* ----------------------------------------------------------- routes */

	void routes(evo::Router &http)
	{
		http.add("GET", "/epg/now", [this](const Request &r) {
			Json::Value out = Json::arrayValue;
			const int64_t t = now();
			auto it = r.query.find("channels");
			for (const auto &id : split(it == r.query.end() ? "" : it->second)) {
				Event n, x;
				if (!store_.nowNext(id, t, &n, &x))
					continue;
				Json::Value j;
				j["channelId"] = id;
				if (!n.title.empty()) j["now"] = eventJson(n);
				if (!x.title.empty()) j["next"] = eventJson(x);
				out.append(j);
			}
			return Response::json(out);
		});
		http.add("GET", "/epg/channel/{id}", [this](const Request &r) {
			const int64_t t = now();
			Json::Value out = Json::arrayValue;
			for (const auto &e : store_.range(r.params.at("id"), num(r, "from", t - 3600), num(r, "to", t + 7 * 86400)))
				out.append(eventJson(e));
			return Response::json(out);
		});
		http.add("GET", "/epg/grid", [this](const Request &r) {
			const int64_t t = now();
			const int64_t from = num(r, "from", t), to = num(r, "to", t + 4 * 3600);
			Json::Value out = Json::objectValue;
			auto it = r.query.find("channels");
			for (const auto &id : split(it == r.query.end() ? "" : it->second)) {
				Json::Value l = Json::arrayValue;
				for (const auto &e : store_.range(id, from, to))
					l.append(eventJson(e));
				out[id] = l;
			}
			return Response::json(out);
		});
		http.add("GET", "/epg/search", [this](const Request &r) {
			auto it = r.query.find("q");
			Json::Value out = Json::arrayValue;
			for (const auto &e : store_.search(it == r.query.end() ? "" : it->second, now(), 100))
				out.append(eventJson(e));
			return Response::json(out);
		});
		http.add("POST", "/epg/refresh", [this](const Request &) {
			{
				std::lock_guard<std::mutex> l(seenM_);
				seenVersions_.clear();
			}
			std::lock_guard<std::mutex> l(m_);
			gen_++; // filters opened again
			cv_.notify_all();
			return Response::noContent();
		});
		http.add("GET", "/settings/epg", [this](const Request &) { return Response::json(settingsJson()); });
		http.add("PUT", "/settings/epg", [this](const Request &r) {
			{
				std::lock_guard<std::mutex> l(sm_);
				for (const char *k : {"days", "updateHours"})
					if (r.body.isMember(k) && r.body[k].isInt())
						settings_[k] = r.body[k];
				for (const char *k : {"background", "otherSchedule"})
					if (r.body.isMember(k) && r.body[k].isBool())
						settings_[k] = r.body[k];
				if (r.body.isMember("sources"))
					settings_["sources"] = r.body["sources"];
				if (r.body.isMember("xmltvUrls"))
					settings_["xmltvUrls"] = r.body["xmltvUrls"];
				ctx_->settings().save(settings_);
			}
			return Response::json(settingsJson());
		});
	}

	Json::Value settingsJson()
	{
		std::lock_guard<std::mutex> l(sm_);
		Json::Value j;
		j["sources"]["dvb"] = settings_.get("sources", Json::Value()).get("dvb", true).asBool();
		j["sources"]["xmltv"] = settings_.get("sources", Json::Value()).get("xmltv", false).asBool();
		j["xmltvUrls"] = settings_.isMember("xmltvUrls") ? settings_["xmltvUrls"] : Json::Value(Json::arrayValue);
		j["days"] = settings_.get("days", 7).asInt();
		j["updateHours"] = settings_.get("updateHours", 24).asInt();
		j["background"] = settings_.get("background", true).asBool();
		j["otherSchedule"] = settings_.get("otherSchedule", true).asBool();
		if (lastPass_) j["updated"] = (Json::Int64)lastPass_;
		j["channels"] = (Json::UInt64)store_.channels();
		j["events"] = (Json::UInt64)store_.events();
		j["scan"]["visited"] = bgVisited_;
		j["scan"]["total"] = bgTotal_;
		if (!bgTransponder_.empty()) j["scan"]["transponder"] = bgTransponder_;
		j["cache"]["path"] = cachePath_;
		if (lastSave_) j["cache"]["saved"] = (Json::Int64)lastSave_;
		return j;
	}

	evo::Context *ctx_ = nullptr;
	evo::services::ChannelList *channels_ = nullptr;
	evo::Events::Token tunedToken_ = 0;
	evo::Events::Token timeToken_ = 0;
	std::atomic<bool> timeOk_{false};
	std::atomic<int64_t> timeOffset_{0}; // TDT UTC - CLOCK_MONOTONIC
	evo::epg::Store store_;
	std::string cachePath_;
	std::atomic<bool> dirty_{false};

	// settings and status, under sm_
	std::mutex sm_;
	Json::Value settings_;
	int64_t lastPass_ = 0, lastSave_ = 0;
	int bgVisited_ = 0, bgTotal_ = 0;
	std::string bgTransponder_;

	// threads and the live target, under m_
	std::mutex m_;
	std::condition_variable cv_;
	std::atomic<bool> running_{false};
	Target target_;
	unsigned liveOnid_ = 0, liveTsid_ = 0;
	unsigned gen_ = 0;
	int bgTuner_ = -1;
	bool preempted_ = false;
	std::thread live_, bg_, wd_;

	std::mutex saveM_;
	std::mutex seenM_;
	std::unordered_map<uint64_t, uint8_t> seenVersions_;
	std::mutex changedM_;
	std::set<std::string> changed_;
};

} // namespace

EVO_MODULE(EpgModule)
