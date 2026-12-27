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
// - a disc cache (epg.cache in <dataDir> or the storage module's epg/;
//   `cacheDir` until a directory is chosen there): read at start,
//   written after a background pass, every 2 hours when something changed
//   and on stop — not more often, the data directory is on flash.
// - a watchdog (every 10 min) drops what ended over an hour ago and what
//   lies beyond `days`; the next save writes the cache without it.
//
// - on the way the SDT of each transponder visited, and of the live one:
//   after a pass the channels module brings its lists up to date with them
//   (ChannelList::updateFromBroadcast). After the first pass and then
//   weekly the transponders satellites.xml names and the list has nothing
//   on are looked at too, for their SDT only: new ones carry new channels.
//
// Only channels of the channel list are kept, `days` ahead. Each section
// version is taken once.
//
// XMLTV (sources.xmltv): the guides the iptv module names for its
// playlists (event "iptv-epg", asked for with "iptv-epg-request" at start)
// and the addresses in `xmltvUrls`, matched to the IPTV channels by tvg-id,
// else by name. A guide is loaded as soon as it or its channels are new,
// then every `updateHours`, and on POST /epg/refresh.
//
// API: GET /epg/now?channels=a,b  [{channelId, now, next}]
//      GET /epg/channel/{id}?from&to, GET /epg/grid?channels&from&to,
//      GET /epg/search?q, POST /epg/refresh (EIT and XMLTV again),
//      GET|PUT /settings/epg
// Event "epg" {channelIds} (at most every 2 s) when the guide changed.
#include "module.h"
#include "store.h"
#include "xmltv.h"

#include "fetch.h"

#include "demux.h"
#include "eit.h"
#include "sdt.h"
#include "emptytp.h"
#include "evo/services/channels.h"
#include "evo/services/epg.h"
#include "evo/services/storage.h"
#include "storage.h"
#include "evo/services/tuners.h"

#include <fstream>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <functional>
#include <map>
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

std::string tpText(const evo::services::Transponder &tp)
{
	return std::to_string(tp.frequency / 1000) + (tp.isSat() ? (tp.horizontal() ? " H" : " V") : "");
}

/* the EIT filters on one demux */
struct Filters {
	evo::dvb::DemuxFilter pf, sched, other, sdt;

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
		// 0x42: the services of this TS; the guide works without it
		if (sdt.open(adapter, demux) && !sdt.sections(0x11, 0x42, 0xff))
			sdt.close();
		return true;
	}

	void close()
	{
		pf.close();
		sched.close();
		other.close();
		sdt.close();
	}

	bool isOpen() const { return pf.isOpen(); }

	/** waits up to `ms` and hands each section read to `fn` */
	void read(int ms, const std::function<void(const uint8_t *, size_t)> &fn)
	{
		struct pollfd p[4];
		int n = 0;
		for (auto *f : {&pf, &sched, &other, &sdt})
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

class EpgModule : public evo::Module, public evo::services::Guide, public evo::services::StorageUser {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "epg";
		i.title = "TV-Programm (EIT, XMLTV)";
		i.version = "0.3";
		i.uses = {"channels", "storage"};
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
		storage_ = ctx.services().get<evo::services::Storage>("storage");
		dir_ = storage_ ? storage_->join("epg", "TV-Programm", ctx.dataDir(), this) : ctx.dataDir();
		if (settings_.isMember("cacheDir"))
			dir_ = evo::storage::usable(settings_["cacheDir"].asString(), ctx.dataDir());
		evo::storage::mkdirs(dir_);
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
			target_.channel = e.get("channelId", "").asString();
			liveOnid_ = e.get("onid", 0).asUInt();
			liveTsid_ = e.get("tsid", 0).asUInt();
			int tuner = e.get("tuner", -1).asInt();
			if (tuner >= 0 && tuner == bgTuner_)
				preempted_ = true; // live TV took the lent tuner back
			gen_++;
			cv_.notify_all();
		});
		iptvToken_ = ctx.events().subscribe("iptv-epg", [this](const Json::Value &e) { iptvSources(e); });
		routes(ctx.http());
		ctx.services().provide<evo::services::Guide>("epg", this);
		running_ = true;
		live_ = std::thread([this] { runLive(); });
		bg_ = std::thread([this] { runBackground(); });
		wd_ = std::thread([this] { runWatchdog(); });
		xt_ = std::thread([this] { runXmltv(); });
		// the iptv module may have started first: its sources once more
		ctx.events().publish("iptv-epg-request", Json::Value(Json::objectValue));
		return true;
	}

	void stop() override
	{
		if (storage_)
			storage_->leave("epg");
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
		if (xt_.joinable())
			xt_.join();
		if (ctx_) {
			ctx_->events().unsubscribe(iptvToken_);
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

	std::string dir() const override
	{
		std::lock_guard<std::mutex> l(dirM_);
		return dir_;
	}

	/* StorageUser */
	std::string storageDir() override { return dir(); }

	bool relocate(const std::string &to, std::string &err) override
	{
		// the cache still being read must not be replaced by half of it
		for (int i = 0; i < 300 && !loaded_ && running_; i++)
			usleep(100000);
		const std::string from = dir();
		auto set = [this](const std::string &d) {
			std::lock_guard<std::mutex> l(dirM_);
			dir_ = d;
		};
		if (from != to) {
			// guides of other modules (waipu.xml.gz); the cache is
			// written anew from memory
			auto guides = [](const std::string &n) { return n.size() > 7 && n.compare(n.size() - 7, 7, ".xml.gz") == 0; };
			evo::storage::mkdirs(to);
			if (!loaded_ || !evo::storage::copyTree(from, to, guides, err)) {
				if (err.empty())
					err = "Das TV-Programm wird noch gelesen";
				return false;
			}
			set(to);
			if (!saveCache()) {
				set(from);
				err = to + " ist nicht beschreibbar oder voll";
				return false;
			}
			evo::storage::clearTree(from, [&](const std::string &n) { return n == "epg.cache" || guides(n); });
		}
		// a directory of its own is over once there is a central one
		std::lock_guard<std::mutex> l(sm_);
		if (settings_.isMember("cacheDir")) {
			settings_.removeMember("cacheDir");
			ctx_->settings().save(settings_);
		}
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
		std::string prefix, channel;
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
		long n = store_.load(cachePath(), clockOk() ? now() : 0);
		loaded_ = true;
		if (n >= 0)
			ctx_->log().info("Cache: " + std::to_string(n) + " Sendungen aus " + cachePath());
		Filters f;
		Target cur;
		evo::dvb::SdtTable services;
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
					services = evo::dvb::SdtTable();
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
			f.read(500, [&](const uint8_t *s, size_t len) {
				evo::services::Channel c;
				if (s[0] != 0x42)
					section(s, len, cur.prefix);
				else if (services.add(s, len) && channels_ && channels_->find(cur.channel, c))
					noteServices(cur.prefix, c.tp, services);
			});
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
				lookAtEmpty(*tuners, list);
				if (!running_)
					return;
				updateChannels();
				if (!sleepFor(std::chrono::hours(std::max(1, setting("updateHours", 24)))))
					return;
			} else {
				// no tuner free: later again; what live TV saw meanwhile
				if (Clock::now() - lastUpkeep_ >= std::chrono::hours(1))
					updateChannels();
				if (!sleepFor(std::chrono::minutes(10)))
					return;
			}
		}
	}

	/** the transponders of the list's satellites without a channel of the
	 *  list: what they carry, once a week */
	void lookAtEmpty(evo::services::Tuners &tuners, const std::vector<evo::services::TransponderInfo> &list)
	{
		if ((emptyChecked_ && Clock::now() - emptyAt_ < std::chrono::hours(7 * 24 - 1)) || !channels_->followsBroadcast())
			return;
		std::map<int, std::string> sats; // position → prefix of its ids
		for (const auto &ti : list)
			if (ti.tp.isSat())
				sats.emplace(ti.tp.orbitalPosition, ti.idPrefix);
		std::vector<evo::services::TransponderInfo> empty;
		for (const auto &s : sats)
			for (const auto &tp : evo::epg::emptyTransponders(tuners.knownTransponders(s.first), list)) {
				evo::services::TransponderInfo ti;
				ti.idPrefix = s.second;
				ti.tp = tp;
				empty.push_back(ti);
			}
		int locked = 0, carrying = 0, n = 0;
		bool cut = false; // live TV took the tuner
		for (const auto &ti : empty) {
			setStatus((int)list.size() + n++, (int)(list.size() + empty.size()), tpText(ti.tp));
			evo::services::TunerLease lease;
			std::string err;
			if (!running_)
				return;
			if (!tuners.lease(ti.tp, lease, err))
				continue; // no lock: nothing there (any more), or no tuner
			locked++;
			carrying += visitEmpty(lease, ti);
			tuners.release(lease);
			std::lock_guard<std::mutex> l(m_);
			cut = cut || preempted_;
		}
		setStatus((int)(list.size() + empty.size()), (int)(list.size() + empty.size()), "");
		if (!empty.empty())
			ctx_->log().info("Transponder ohne Sender: " + std::to_string(empty.size()) + " geprüft, " + std::to_string(locked) + " mit Signal, " +
					 std::to_string(carrying) + " mit Kennungen");
		// cut short, or none with a signal (no tuner free?): again after the next pass
		emptyChecked_ = empty.empty() || (locked && !cut);
		emptyAt_ = Clock::now();
	}

	/** the SDT of one transponder (sent every 2 s), at most 8 s */
	bool visitEmpty(const evo::services::TunerLease &lease, const evo::services::TransponderInfo &ti)
	{
		{
			std::lock_guard<std::mutex> l(m_);
			bgTuner_ = lease.tuner;
			preempted_ = false;
		}
		evo::dvb::DemuxFilter f;
		evo::dvb::SdtTable t;
		bool done = false;
		if (f.open(lease.adapter, lease.demux) && f.sections(0x11, 0x42, 0xff)) {
			auto end = Clock::now() + std::chrono::seconds(8);
			while (!done && Clock::now() < end) {
				{
					std::lock_guard<std::mutex> l(m_);
					if (!running_ || preempted_)
						break;
				}
				struct pollfd p = {f.fd(), POLLIN, 0};
				if (::poll(&p, 1, 500) <= 0)
					continue;
				uint8_t buf[4096];
				ssize_t n = ::read(f.fd(), buf, sizeof buf);
				done = n > 0 && t.add(buf, (size_t)n);
			}
		}
		f.close();
		if (done) {
			auto tp = ti.tp;
			tp.onid = t.onid();
			tp.tsid = t.tsid();
			noteServices(ti.idPrefix, tp, t, true);
		}
		std::lock_guard<std::mutex> l(m_);
		bgTuner_ = -1;
		return done;
	}

	/** the services a transponder carries, kept for updateChannels() */
	void noteServices(const std::string &prefix, const evo::services::Transponder &tp, const evo::dvb::SdtTable &t, bool unlisted = false)
	{
		// another transponder than tuned (switch, wrong list): no word on this one
		if (t.onid() != tp.onid || t.tsid() != tp.tsid)
			return;
		evo::services::SeenTransponder s;
		s.idPrefix = prefix;
		s.tp = tp;
		s.unlisted = unlisted;
		for (const auto &x : t.services()) {
			evo::services::SeenService v;
			v.sid = x.sid;
			v.type = x.type;
			v.name = x.name;
			v.provider = x.provider;
			v.encrypted = x.scrambled;
			s.services.push_back(v);
		}
		std::lock_guard<std::mutex> l(servicesM_);
		services_[prefix + "/" + tpText(tp)] = std::move(s);
	}

	/** the channel lists brought up to date with what was read since the last
	 *  time; not before the clock is right (channels go after days) */
	void updateChannels()
	{
		if (!clockOk())
			return;
		std::vector<evo::services::SeenTransponder> seen;
		{
			std::lock_guard<std::mutex> l(servicesM_);
			for (auto &kv : services_)
				seen.push_back(std::move(kv.second));
			services_.clear();
		}
		if (seen.empty())
			return;
		lastUpkeep_ = Clock::now();
		evo::services::ScanResult r;
		std::string err;
		if (!channels_->updateFromBroadcast(seen, r, err))
			ctx_->log().warn("Senderpflege: " + err);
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
		evo::dvb::SdtTable services;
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
					if (s[0] == 0x42) {
						if (services.add(s, len))
							noteServices(ti.idPrefix, ti.tp, services);
					} else if (section(s, len, ti.idPrefix)) {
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

	std::string cachePath() const { return dir() + "/epg.cache"; }

	bool saveCache()
	{
		std::lock_guard<std::mutex> l(saveM_);
		prune();
		auto t0 = Clock::now();
		dirty_ = false;
		const std::string path = cachePath();
		if (!store_.save(path)) {
			ctx_->log().warn("Cache: " + path + " nicht geschrieben");
			return false;
		}
		std::lock_guard<std::mutex> s(sm_);
		lastSave_ = now();
		ctx_->log().info("Cache: " + std::to_string(store_.events()) + " Sendungen in " + path + " (" +
				 std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count()) + " ms)");
		return true;
	}

	/* ------------------------------------------------------------ xmltv */

	struct XmlChannel {
		std::string id, tvgId, name;
	};
	struct XmlState {
		int64_t at = 0;    // last load (0 = never)
		std::string sig;   // the channel set it was matched against
		int channels = 0, events = 0;
		std::string error;
	};

	static std::string lower(std::string s)
	{
		for (auto &c : s)
			c = (char)tolower((unsigned char)c);
		return s;
	}

	/** event "iptv-epg" of the iptv module and others with IPTV channels
	 *  (`owner`, default "iptv": replaces what that module named before);
	 *  on their thread: only noted here */
	void iptvSources(const Json::Value &e)
	{
		std::map<std::string, std::vector<XmlChannel>> m;
		std::map<std::string, std::string> stamps;
		for (const auto &s : e["sources"]) {
			auto &v = m[s.get("url", "").asString()];
			if (s.isMember("stamp"))
				stamps[s.get("url", "").asString()] = s["stamp"].asString();
			for (const auto &c : s["channels"])
				v.push_back({c.get("id", "").asString(), c.get("tvgId", "").asString(), c.get("name", "").asString()});
		}
		m.erase("");
		{
			std::lock_guard<std::mutex> l(xm_);
			const std::string owner = e.get("owner", "iptv").asString();
			for (const auto &kv : xmlSources_[owner])
				xmlStamps_.erase(kv.first);
			xmlStamps_.insert(stamps.begin(), stamps.end());
			xmlSources_[owner] = std::move(m);
		}
		std::lock_guard<std::mutex> l(m_);
		xmlWake_ = true;
		cv_.notify_all();
	}

	/** what to load: url → channels; the playlists' guides and `xmltvUrls`
	 *  (those matched against every IPTV channel) */
	std::map<std::string, std::vector<XmlChannel>> xmlWanted()
	{
		std::map<std::string, std::vector<XmlChannel>> m;
		{
			std::lock_guard<std::mutex> l(sm_);
			if (!settings_.get("sources", Json::Value()).get("xmltv", true).asBool())
				return m;
		}
		std::vector<XmlChannel> all;
		{
			std::lock_guard<std::mutex> l(xm_);
			std::set<std::string> seen;
			for (const auto &o : xmlSources_)
				for (const auto &kv : o.second) {
					auto &v = m[kv.first];
					v.insert(v.end(), kv.second.begin(), kv.second.end());
					for (const auto &c : kv.second)
						if (seen.insert(c.id).second)
							all.push_back(c);
				}
		}
		std::lock_guard<std::mutex> l(sm_);
		const Json::Value urls = settings_.get("xmltvUrls", Json::Value(Json::arrayValue));
		for (const auto &u : urls)
			if (u.isString() && !u.asString().empty()) {
				auto &v = m[u.asString()];
				std::set<std::string> have;
				for (const auto &c : v)
					have.insert(c.id);
				for (const auto &c : all)
					if (!have.count(c.id))
						v.push_back(c);
			}
		return m;
	}

	static std::string signature(const std::vector<XmlChannel> &v)
	{
		uint64_t h = 1469598103934665603ull;
		for (const auto &c : v)
			for (const std::string *s : {&c.id, &c.tvgId, &c.name}) {
				for (unsigned char ch : *s)
					h = (h ^ ch) * 1099511628211ull;
				h = (h ^ 0xff) * 1099511628211ull;
			}
		return hex((unsigned)(h >> 32)) + hex((unsigned)h) + "/" + std::to_string(v.size());
	}

	void runXmltv()
	{
		// the channel list and the iptv module first
		if (!sleepFor(std::chrono::seconds(5)))
			return;
		for (;;) {
			bool force;
			{
				std::lock_guard<std::mutex> l(m_);
				if (!running_)
					return;
				force = xmlForce_;
				xmlForce_ = false;
			}
			const int64_t t = now();
			const int64_t every = (int64_t)std::max(1, setting("updateHours", 24)) * 3600;
			bool any = false;
			const auto wanted = xmlWanted();
			{
				// guides no longer wanted (an address removed, a playlist gone) leave the state
				std::lock_guard<std::mutex> l(xm_);
				for (auto it = xmlLoaded_.begin(); it != xmlLoaded_.end();)
					it = wanted.count(it->first) ? std::next(it) : xmlLoaded_.erase(it);
			}
			for (const auto &kv : wanted) {
				if (!running_)
					return;
				std::string sig = signature(kv.second);
				XmlState st;
				{
					std::lock_guard<std::mutex> l(xm_);
					// a file its module wrote anew
					auto sp = xmlStamps_.find(kv.first);
					if (sp != xmlStamps_.end())
						sig += "@" + sp->second;
					st = xmlLoaded_[kv.first];
				}
				// a failed load again after 30 minutes, not on every wake-up
				const int64_t due = st.error.empty() ? every : std::min<int64_t>(every, 1800);
				if (!force && st.sig == sig && st.at && t - st.at < due)
					continue;
				loadXmltv(kv.first, kv.second, sig);
				any = true;
			}
			if (any)
				saveCache();
			// woken by new sources, a setting, a refresh; else a look every 10 min
			std::unique_lock<std::mutex> l(m_);
			cv_.wait_for(l, std::chrono::minutes(10), [this] { return !running_ || xmlForce_ || xmlWake_; });
			xmlWake_ = false;
		}
	}

	void loadXmltv(const std::string &url, const std::vector<XmlChannel> &chans, const std::string &sig)
	{
		auto t0 = Clock::now();
		XmlState st;
		st.sig = sig;
		st.at = now();
		std::string data, err;
		evo::net::FetchOptions o;
		o.timeoutSeconds = 300;
		o.maxBytes = 160u << 20;
		bool loaded = false;
		if (url[0] == '/') { // a file on the box
			std::ifstream f(url, std::ios::binary);
			std::stringstream ss;
			ss << f.rdbuf();
			data = ss.str();
			loaded = !data.empty();
			if (!loaded)
				err = "Datei fehlt oder ist leer";
		} else
			loaded = evo::net::fetch(url, data, err, o);
		if (!loaded) {
			st.error = err;
			ctx_->log().warn("XMLTV " + url + ": " + err);
			std::lock_guard<std::mutex> l(xm_);
			xmlLoaded_[url] = st;
			return;
		}
		// our channels by tvg-id and by name (lower case)
		std::unordered_map<std::string, std::vector<std::string>> byTvg, byName;
		for (const auto &c : chans) {
			if (!c.tvgId.empty())
				byTvg[lower(c.tvgId)].push_back(c.id);
			if (!c.name.empty())
				byName[lower(c.name)].push_back(c.id);
		}
		// XMLTV channel id → ours
		std::unordered_map<std::string, std::vector<std::string>> map;
		auto match = [&](const std::string &xmlId, const std::vector<std::string> &names) {
			std::set<std::string> ids;
			auto add = [&](const std::unordered_map<std::string, std::vector<std::string>> &m, const std::string &k) {
				auto it = m.find(lower(k));
				if (it != m.end())
					ids.insert(it->second.begin(), it->second.end());
			};
			add(byTvg, xmlId);
			for (const auto &n : names) {
				add(byName, n);
				add(byTvg, n); // tvg-id holding the display name
			}
			return std::vector<std::string>(ids.begin(), ids.end());
		};
		const bool clock = clockOk();
		const int64_t t = now();
		const int64_t until = clock ? t + (int64_t)std::max(1, setting("days", 7)) * 86400 : INT64_MAX;
		std::set<std::string> got;
		int events = 0;
		evo::epg::XmltvHandler h;
		h.channel = [&](const std::string &id, const std::vector<std::string> &names) {
			auto v = match(id, names);
			if (!v.empty())
				map[id] = std::move(v);
		};
		h.programme = [&](const evo::epg::XmltvProgramme &p) {
			if (!running_)
				return;
			auto it = map.find(p.channel);
			if (it == map.end()) {
				// a guide without <channel> elements
				auto v = match(p.channel, {});
				if (v.empty())
					return;
				it = map.emplace(p.channel, std::move(v)).first;
			}
			const int64_t stop = p.stop > p.start ? p.stop : p.start + 60;
			if ((clock && stop < t - 3600) || p.start > until)
				return;
			Event e;
			e.eventId = (uint16_t)((p.start / 60) & 0xffff); // unique within 45 days
			e.start = p.start;
			e.duration = (int32_t)(stop - p.start);
			e.title = p.title;
			e.subtitle = p.subtitle;
			e.description = p.description;
			e.rating = p.rating;
			for (const auto &id : it->second) {
				e.channelId = id;
				store_.add(e);
				got.insert(id);
				events++;
			}
		};
		evo::epg::readXmltv(std::move(data), h, err);
		st.channels = (int)got.size();
		st.events = events;
		if (!err.empty())
			st.error = err;
		else if (got.empty())
			st.error = "keine Sender zugeordnet";
		if (events) {
			dirty_ = true;
			{
				std::lock_guard<std::mutex> l(changedM_);
				changed_.insert(got.begin(), got.end());
			}
			flush(); // the live loop flushes only while EIT filters are open
		}
		ctx_->log().info("XMLTV " + url + ": " + std::to_string(events) + " Sendungen für " + std::to_string(got.size()) + " von " +
				 std::to_string(chans.size()) + " Sendern (" +
				 std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count()) + " ms)" +
				 (st.error.empty() ? "" : ": " + st.error));
		std::lock_guard<std::mutex> l(xm_);
		xmlLoaded_[url] = st;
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
			xmlForce_ = true; // and the XMLTV guides loaded again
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
			{
				// a guide switched on or added: load it now
				std::lock_guard<std::mutex> l(m_);
				xmlWake_ = true;
				cv_.notify_all();
			}
			return Response::json(settingsJson());
		});
	}

	Json::Value settingsJson()
	{
		std::lock_guard<std::mutex> l(sm_);
		Json::Value j;
		j["sources"]["dvb"] = settings_.get("sources", Json::Value()).get("dvb", true).asBool();
		j["sources"]["xmltv"] = settings_.get("sources", Json::Value()).get("xmltv", true).asBool();
		j["xmltvUrls"] = settings_.get("xmltvUrls", Json::Value()).isArray() ? settings_["xmltvUrls"] : Json::Value(Json::arrayValue);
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
		j["cache"]["path"] = cachePath();
		if (lastSave_) j["cache"]["saved"] = (Json::Int64)lastSave_;
		j["xmltv"] = Json::arrayValue;
		std::lock_guard<std::mutex> x(xm_);
		for (const auto &kv : xmlLoaded_) {
			Json::Value s;
			s["url"] = kv.first;
			if (kv.second.at) s["loaded"] = (Json::Int64)kv.second.at;
			s["channels"] = kv.second.channels;
			s["events"] = kv.second.events;
			if (!kv.second.error.empty()) s["error"] = kv.second.error;
			j["xmltv"].append(s);
		}
		return j;
	}

	evo::Context *ctx_ = nullptr;
	evo::services::ChannelList *channels_ = nullptr;
	evo::Events::Token tunedToken_ = 0;
	evo::Events::Token timeToken_ = 0;
	std::atomic<bool> timeOk_{false};
	std::atomic<int64_t> timeOffset_{0}; // TDT UTC - CLOCK_MONOTONIC
	evo::epg::Store store_;
	evo::services::Storage *storage_ = nullptr; // optional
	mutable std::mutex dirM_;
	std::string dir_;
	std::atomic<bool> loaded_{false};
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

	std::mutex servicesM_;
	std::map<std::string, evo::services::SeenTransponder> services_;
	Clock::time_point lastUpkeep_ = Clock::now(); // background thread only
	bool emptyChecked_ = false;                   // … as are these
	Clock::time_point emptyAt_;
	unsigned gen_ = 0;
	int bgTuner_ = -1;
	bool preempted_ = false;
	std::thread live_, bg_, wd_;

	std::mutex saveM_;
	std::mutex seenM_;
	std::unordered_map<uint64_t, uint8_t> seenVersions_;
	std::mutex changedM_;
	std::set<std::string> changed_;

	// XMLTV: the sources (under xm_), the thread (woken through m_/cv_)
	evo::Events::Token iptvToken_ = 0;
	std::mutex xm_;
	/** owner → url → channels */
	std::map<std::string, std::map<std::string, std::vector<XmlChannel>>> xmlSources_;
	/** url → the version of a file (event's `stamp`) */
	std::map<std::string, std::string> xmlStamps_;
	std::map<std::string, XmlState> xmlLoaded_;
	bool xmlForce_ = false, xmlWake_ = false;
	std::thread xt_;
};

} // namespace

EVO_MODULE(EpgModule)
