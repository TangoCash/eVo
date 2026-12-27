// The channels module: channel and bouquet lists, kept in evo's own
// directory like everything of evo (/var/tuxbox/evo/channels/: services.json
// — transponders and their channels — and bouquets.json — the lists; JSON,
// never a database). Until evo has its own scan they come from neutrino's
// zapit files (/var/tuxbox/config/zapit: services.xml, ubouquets.xml — the
// user's favourite lists, kind "user" — and bouquets.xml — the providers'
// lists, kind "provider"): read when evo has no lists of its own, and again
// on POST /channels/import {mode} — "overwrite" replaces evo's lists with
// neutrino's, "merge" adds neutrino's channels and lists to evo's (lists of
// the same name and kind get the channels they lack) and neutrino's
// favourites to evo's. Evo's favourites are its own (channels.json).
// Offers service "channels".
//
// Upkeep (updateFromBroadcast, from the epg module's background pass): names,
// new and moved channels follow the broadcast; what is missing for a week is
// marked and, with `autoRemove`, removed — never favourites or channels of
// the user's lists. GET|PUT /settings/channels {autoUpdate, autoRemove}.
//
// Other modules contribute channels and lists (setExternal: the iptv
// module's playlists). They are a mode of their own beside TV and radio:
// GET /bouquets?mode=tv|radio|iptv (radio=true still means radio) — TV and
// radio list the DVB lists and "all-tv"/"all-radio", IPTV the playlists'
// groups and "all-iptv" (TV and radio streams). The lists "src-sat",
// "src-cable", "src-terrestrial", "src-iptv" hold each source's TV
// channels. GET /channels/{id}/logo sends a channel's logo file (IPTV:
// cached by the iptv module; the others, and IPTV channels without one,
// from the logos module when it runs).
#include "module.h"
#include "evo/services/channels.h"
#include "evo/services/logos.h"

#include <pugixml.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <ctime>
#include <memory>
#include <set>
#include <sys/stat.h>
#include <unistd.h>

namespace {

using evo::Request;
using evo::Response;
using evo::services::Channel;
using evo::services::Transponder;

struct Bouquet {
	std::string id, name, kind, source;
	bool radio = false;
	std::vector<std::string> channels;
};

/** a list as stored: TV and radio together (shown as <id>-tv, <id>-radio) */
struct StoredList {
	std::string id, name, kind; // user | provider
	bool hidden = false;
	std::vector<std::string> channels;
};

/** what services.json and bouquets.json hold */
struct Stored {
	std::map<std::string, Channel> chans;
	std::vector<StoredList> lists;
	Json::Value meta = Json::Value(Json::objectValue); // imported, mode, from
};

const char *deliveryName(Transponder::Delivery d)
{
	switch (d) {
	case Transponder::Delivery::DvbS: return "dvb-s";
	case Transponder::Delivery::DvbS2: return "dvb-s2";
	case Transponder::Delivery::DvbC: return "dvb-c";
	case Transponder::Delivery::DvbT: return "dvb-t";
	case Transponder::Delivery::DvbT2: return "dvb-t2";
	}
	return "dvb-s";
}

Transponder::Delivery deliveryOf(const std::string &s)
{
	return s == "dvb-s2" ? Transponder::Delivery::DvbS2 : s == "dvb-c" ? Transponder::Delivery::DvbC : s == "dvb-t" ? Transponder::Delivery::DvbT
		: s == "dvb-t2" ? Transponder::Delivery::DvbT2 : Transponder::Delivery::DvbS;
}

const char *polName(Transponder::Pol p) { return p == Transponder::Pol::V ? "V" : p == Transponder::Pol::L ? "L" : p == Transponder::Pol::R ? "R" : "H"; }
Transponder::Pol polOf(const std::string &s)
{
	return s == "V" ? Transponder::Pol::V : s == "L" ? Transponder::Pol::L : s == "R" ? Transponder::Pol::R : Transponder::Pol::H;
}

/** the list a "Favorit…" bouquet of neutrino is (its favourites) */
bool isNeutrinoFavorites(const StoredList &l) { return l.kind == "user" && l.name.find("Favorit") != std::string::npos; }

bool readJsonFile(const std::string &path, Json::Value &v, std::string &err)
{
	FILE *f = fopen(path.c_str(), "rb");
	if (!f) {
		err = path + ": nicht lesbar";
		return false;
	}
	std::string data;
	char b[65536];
	size_t n;
	while ((n = fread(b, 1, sizeof b, f)) > 0)
		data.append(b, n);
	fclose(f);
	Json::CharReaderBuilder rb;
	std::unique_ptr<Json::CharReader> r(rb.newCharReader());
	std::string e;
	if (!r->parse(data.data(), data.data() + data.size(), &v, &e)) {
		err = path + ": " + e;
		return false;
	}
	return true;
}

/** written through a temporary file and rename: never half a list */
bool writeJsonFile(const std::string &path, const Json::Value &v, std::string &err)
{
	Json::StreamWriterBuilder wb;
	wb["indentation"] = "";
	std::string data = Json::writeString(wb, v);
	data += "\n";
	std::string tmp = path + ".tmp";
	FILE *f = fopen(tmp.c_str(), "wb");
	bool ok = f && fwrite(data.data(), 1, data.size(), f) == data.size();
	if (f)
		ok = fclose(f) == 0 && ok;
	if (!ok || rename(tmp.c_str(), path.c_str()) != 0) {
		unlink(tmp.c_str());
		err = "Kann " + path + " nicht schreiben";
		return false;
	}
	return true;
}

std::string hex(unsigned v)
{
	char b[16];
	snprintf(b, sizeof(b), "%x", v);
	return b;
}

std::string channelId(int pos, unsigned onid, unsigned tsid, unsigned sid)
{
	return "s" + std::to_string(pos) + "-" + hex(onid) + "-" + hex(tsid) + "-" + hex(sid);
}

std::string positionText(int pos)
{
	char b[16];
	snprintf(b, sizeof(b), "%.1f°%c", (pos < 0 ? -pos : pos) / 10.0, pos < 0 ? 'W' : 'E');
	return b;
}

bool isRadio(int st) { return st == 0x02 || st == 0x0a; }
bool isTvOrRadio(int st)
{
	switch (st) {
	case 0x01: case 0x02: case 0x0a: case 0x11: case 0x16: case 0x19: case 0x1f: case 0x20:
		return true;
	default:
		return false;
	}
}

class ChannelsModule : public evo::Module, public evo::services::ChannelList {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "channels";
		i.title = "Senderlisten";
		i.version = "0.1";
		i.features = {"channel-lists", "favorites"};
		i.uses = {"logos"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		logos_ = ctx.services().get<evo::services::Logos>("logos");
		Json::Value s = ctx.settings().load();
		dir_ = ctx.dataDir();
		// where the lists come from (zapitDir: the name of the setting when
		// evo read them there directly)
		importDir_ = s.get("importFrom", s.get("zapitDir", "/var/tuxbox/config/zapit")).asString();
		std::string err;
		Stored st;
		if (access((dir_ + "/services.json").c_str(), F_OK) == 0) {
			// evo's own lists; broken ones are not replaced behind the user's back
			if (!readStore(st, err)) {
				ctx.log().warn("Senderliste defekt: " + err);
				return false;
			}
		} else if (readZapit(importDir_, st, err)) {
			// evo has no lists yet: neutrino's
			st.meta["imported"] = (Json::Int64)time(nullptr);
			st.meta["mode"] = "first";
			st.meta["from"] = importDir_;
			if (writeStore(st, err))
				ctx.log().info("Senderlisten aus " + importDir_ + " übernommen: " + std::to_string(st.chans.size()) + " Sender");
			else
				ctx.log().warn(err);
			// copies of zapit's files from earlier versions of evo
			for (const char *f : {"services.xml", "bouquets.xml", "ubouquets.xml"})
				unlink((dir_ + "/" + f).c_str());
		} else
			ctx.log().warn(err + " — evo startet ohne Sender");
		apply(std::move(st));
		ctx.log().info(std::to_string(channels_.size()) + " Sender, " + std::to_string(bouquets_.size()) + " Listen aus " + dir_);
		ctx.services().provide<evo::services::ChannelList>("channels", this);
		routes(ctx);
		return true;
	}

	/* ChannelList */
	bool find(const std::string &id, Channel &out) const override
	{
		std::lock_guard<std::mutex> l(m_);
		auto it = channels_.find(id);
		if (it == channels_.end())
			return false;
		out = it->second;
		out.logo = logoOf(it->second);
		return true;
	}

	bool neighbour(const std::string &id, int step, const std::string &bouquet, Channel &out) const override
	{
		std::lock_guard<std::mutex> l(m_);
		auto cur = channels_.find(id);
		const std::vector<std::string> *list = nullptr;
		auto b = findBouquet(bouquet);
		if (b && std::find(b->channels.begin(), b->channels.end(), id) != b->channels.end())
			list = &b->channels;
		else
			list = cur == channels_.end() ? &allTv_ : cur->second.source == "iptv" ? &allIptv_ : cur->second.radio ? &allRadio_ : &allTv_;
		if (list->empty())
			return false;
		auto pos = std::find(list->begin(), list->end(), id);
		long i = pos == list->end() ? 0 : (long)(pos - list->begin());
		long n = (long)list->size();
		i = ((i + step) % n + n) % n;
		out = channels_.at((*list)[i]);
		return true;
	}

	bool first(Channel &out) const override
	{
		std::lock_guard<std::mutex> l(m_);
		const auto *fav = findBouquet("fav");
		const auto &list = fav && !fav->channels.empty() ? fav->channels : !allTv_.empty() ? allTv_ : allIptv_;
		if (list.empty())
			return false;
		out = channels_.at(list[0]);
		return true;
	}

	bool has(const std::string &id) const override
	{
		std::lock_guard<std::mutex> l(m_);
		return channels_.count(id) > 0;
	}

	std::vector<evo::services::TransponderInfo> transponders() const override
	{
		std::lock_guard<std::mutex> l(m_);
		std::map<std::string, evo::services::TransponderInfo> by;
		for (const auto &kv : channels_) {
			const Channel &c = kv.second;
			if (c.source == "iptv" || !c.tp.frequency)
				continue;
			std::string prefix = c.id.substr(0, c.id.find('-'));
			std::string key = prefix + "/" + std::to_string(c.tp.onid) + "/" + std::to_string(c.tp.tsid) + "/" + std::to_string(c.tp.frequency);
			auto &t = by[key];
			if (!t.channels) {
				t.tp = c.tp;
				t.idPrefix = prefix;
			}
			t.channels++;
		}
		std::vector<evo::services::TransponderInfo> r;
		for (auto &kv : by)
			r.push_back(kv.second);
		std::stable_sort(r.begin(), r.end(), [](const auto &a, const auto &b) { return a.channels > b.channels; });
		return r;
	}

private:
	/* ------------------------------------------------------------ loading */

	/** neutrino's zapit lists (services.xml, ubouquets.xml, bouquets.xml) */
	static bool readZapit(const std::string &dir, Stored &out, std::string &err)
	{
		pugi::xml_document doc;
		std::string path = dir + "/services.xml";
		auto r = doc.load_file(path.c_str());
		if (!r) {
			err = "Keine Senderliste: " + path + " (" + r.description() + ")";
			return false;
		}
		std::map<std::string, Channel> &chans = out.chans;
		chans.clear();
		for (auto src : doc.child("zapit").children()) {
			std::string kind = src.name();
			std::string source = kind == "sat" ? "sat" : kind == "cable" ? "cable" : kind == "terrestrial" ? "terrestrial" : "";
			if (source.empty())
				continue;
			int pos = src.attribute("position").as_int();
			for (auto ts : src.children("TS")) {
				Transponder tp;
				tp.orbitalPosition = pos;
				tp.tsid = (uint16_t)strtoul(ts.attribute("id").value(), nullptr, 16);
				tp.onid = (uint16_t)strtoul(ts.attribute("on").value(), nullptr, 16);
				tp.frequency = ts.attribute("frq").as_uint();
				tp.symbolRate = ts.attribute("sr").as_uint();
				if (tp.symbolRate && tp.symbolRate < 50000)
					tp.symbolRate *= 1000;
				tp.inversion = ts.attribute("inv").as_int(2);
				int sys = ts.attribute("sys").as_int(-1);
				if (source == "sat") {
					tp.delivery = sys == 1 ? Transponder::Delivery::DvbS2 : Transponder::Delivery::DvbS;
					int pol = ts.attribute("pol").as_int();
					tp.polarization = pol == 1 ? Transponder::Pol::V : pol == 2 ? Transponder::Pol::L : pol == 3 ? Transponder::Pol::R : Transponder::Pol::H;
					if (tp.frequency < 100000) // MHz in old files
						tp.frequency *= 1000;
				} else if (source == "cable") {
					tp.delivery = Transponder::Delivery::DvbC;
				} else {
					tp.delivery = sys == 5 ? Transponder::Delivery::DvbT2 : Transponder::Delivery::DvbT;
					// zapit's fe_bandwidth_t: 0 8 MHz, 1 7, 2 6, 3 auto, 4 5 MHz
					int bw = ts.attribute("bw").as_int(3);
					tp.bandwidth = bw == 0 ? 8000000 : bw == 1 ? 7000000 : bw == 2 ? 6000000 : bw == 4 ? 5000000 : 0;
				}
				tp.modulation = ts.attribute("mod").as_int(-1);
				tp.fec = ts.attribute("fec").as_int(-1);
				for (auto sv : ts.children("S")) {
					Channel c;
					c.sid = (uint16_t)strtoul(sv.attribute("i").value(), nullptr, 16);
					c.serviceType = (int)strtoul(sv.attribute("t").value(), nullptr, 16);
					if (!isTvOrRadio(c.serviceType))
						continue;
					c.name = sv.attribute("n").value();
					c.number = sv.attribute("num").as_int();
					c.encrypted = sv.attribute("s").as_int() != 0;
					c.source = source;
					c.tp = tp;
					finish(c, pos);
					chans[c.id] = c;
				}
			}
		}
		out.lists.clear();
		auto readBouquets = [&](const std::string &file, const char *prefix, const char *kind) {
			pugi::xml_document d;
			if (!d.load_file((dir + "/" + file).c_str()))
				return;
			int n = 0;
			for (auto b : d.child("zapit").children("Bouquet")) {
				n++;
				StoredList l;
				l.id = std::string(prefix) + std::to_string(n);
				l.name = b.attribute("name").value();
				l.kind = kind;
				l.hidden = b.attribute("hidden").as_int() != 0;
				for (auto s : b.children("S")) {
					if (s.attribute("u")) // web TV: the iptv module's
						continue;
					std::string id = channelId(s.attribute("s").as_int(), (unsigned)strtoul(s.attribute("on").value(), nullptr, 16),
								   (unsigned)strtoul(s.attribute("t").value(), nullptr, 16),
								   (unsigned)strtoul(s.attribute("i").value(), nullptr, 16));
					if (chans.count(id))
						l.channels.push_back(id);
				}
				if (!l.channels.empty())
					out.lists.push_back(l);
			}
		};
		readBouquets("ubouquets.xml", "u", "user");
		readBouquets("bouquets.xml", "p", "provider");
		return true;
	}

	/** id and the flags that follow from the service type */
	static void finish(Channel &c, int pos)
	{
		c.radio = isRadio(c.serviceType);
		c.hd = c.serviceType == 0x19 || c.serviceType == 0x11;
		c.uhd = c.serviceType == 0x1f || c.serviceType == 0x20;
		c.id = channelId(pos, c.tp.onid, c.tp.tsid, c.sid);
	}

	/** evo's own lists: services.json, bouquets.json */
	bool readStore(Stored &out, std::string &err)
	{
		Json::Value sv, bq;
		if (!readJsonFile(dir_ + "/services.json", sv, err))
			return false;
		if (access((dir_ + "/bouquets.json").c_str(), F_OK) == 0 && !readJsonFile(dir_ + "/bouquets.json", bq, err))
			return false;
		out.chans.clear();
		out.lists.clear();
		out.meta = sv.get("meta", Json::Value(Json::objectValue));
		for (const auto &t : sv["transponders"]) {
			Transponder tp;
			std::string source = t.get("source", "sat").asString();
			int pos = t.get("position", 0).asInt();
			tp.orbitalPosition = pos;
			tp.delivery = deliveryOf(t.get("delivery", "dvb-s").asString());
			tp.frequency = t.get("frequency", 0).asUInt();
			tp.symbolRate = t.get("symbolRate", 0).asUInt();
			tp.polarization = polOf(t.get("polarization", "H").asString());
			tp.modulation = t.get("modulation", -1).asInt();
			tp.fec = t.get("fec", -1).asInt();
			tp.inversion = t.get("inversion", 2).asInt();
			tp.bandwidth = t.get("bandwidth", 0).asUInt();
			tp.onid = (uint16_t)t.get("onid", 0).asUInt();
			tp.tsid = (uint16_t)t.get("tsid", 0).asUInt();
			for (const auto &j : t["channels"]) {
				Channel c;
				c.source = source;
				c.tp = tp;
				c.sid = (uint16_t)j.get("sid", 0).asUInt();
				c.serviceType = j.get("type", 1).asInt();
				c.name = j.get("name", "").asString();
				c.number = j.get("number", 0).asInt();
				c.encrypted = j.get("encrypted", false).asBool();
				c.provider = j.get("provider", "").asString();
				c.added = j.get("added", 0).asInt64();
				c.missingSince = j.get("missingSince", 0).asInt64();
				c.missed = j.get("missed", 0).asInt();
				finish(c, pos);
				out.chans[c.id] = c;
			}
		}
		for (const auto &j : bq["lists"]) {
			StoredList l;
			l.id = j.get("id", "").asString();
			l.name = j.get("name", "").asString();
			l.kind = j.get("kind", "user").asString();
			l.hidden = j.get("hidden", false).asBool();
			for (const auto &c : j["channels"])
				if (out.chans.count(c.asString()))
					l.channels.push_back(c.asString());
			if (!l.id.empty())
				out.lists.push_back(l);
		}
		return true;
	}

	bool writeStore(const Stored &st, std::string &err)
	{
		// channels grouped by transponder, as zapit's services.xml
		Json::Value sv;
		sv["version"] = 1;
		sv["meta"] = st.meta;
		sv["transponders"] = Json::Value(Json::arrayValue);
		std::map<std::string, Json::ArrayIndex> at;
		for (const auto &kv : st.chans) {
			const Channel &c = kv.second;
			const Transponder &tp = c.tp;
			std::string key = c.source + "/" + std::to_string(tp.orbitalPosition) + "/" + std::to_string(tp.onid) + "/" +
					  std::to_string(tp.tsid) + "/" + std::to_string(tp.frequency) + "/" + polName(tp.polarization);
			auto it = at.find(key);
			if (it == at.end()) {
				Json::Value t;
				t["source"] = c.source;
				t["position"] = tp.orbitalPosition;
				t["delivery"] = deliveryName(tp.delivery);
				t["frequency"] = tp.frequency;
				t["symbolRate"] = tp.symbolRate;
				if (tp.isSat())
					t["polarization"] = polName(tp.polarization);
				t["modulation"] = tp.modulation;
				t["fec"] = tp.fec;
				t["inversion"] = tp.inversion;
				if (tp.bandwidth)
					t["bandwidth"] = tp.bandwidth;
				t["onid"] = tp.onid;
				t["tsid"] = tp.tsid;
				t["channels"] = Json::Value(Json::arrayValue);
				it = at.emplace(key, sv["transponders"].size()).first;
				sv["transponders"].append(t);
			}
			Json::Value j;
			j["sid"] = c.sid;
			j["type"] = c.serviceType;
			j["name"] = c.name;
			if (c.number) j["number"] = c.number;
			if (c.encrypted) j["encrypted"] = true;
			if (!c.provider.empty()) j["provider"] = c.provider;
			if (c.added) j["added"] = (Json::Int64)c.added;
			if (c.missed) {
				j["missingSince"] = (Json::Int64)c.missingSince;
				j["missed"] = c.missed;
			}
			sv["transponders"][it->second]["channels"].append(j);
		}
		Json::Value bq;
		bq["version"] = 1;
		bq["lists"] = Json::Value(Json::arrayValue);
		for (const auto &l : st.lists) {
			Json::Value j;
			j["id"] = l.id;
			j["name"] = l.name;
			j["kind"] = l.kind;
			if (l.hidden) j["hidden"] = true;
			j["channels"] = Json::Value(Json::arrayValue);
			for (const auto &id : l.channels)
				j["channels"].append(id);
			bq["lists"].append(j);
		}
		return writeJsonFile(dir_ + "/bouquets.json", bq, err) && writeJsonFile(dir_ + "/services.json", sv, err);
	}

	/** the stored lists become what the module shows */
	void apply(Stored st)
	{
		std::vector<Bouquet> bqs;
		for (const auto &l : st.lists) {
			if (l.hidden)
				continue;
			Bouquet tv, radio;
			tv.name = radio.name = l.name;
			tv.kind = radio.kind = l.kind;
			tv.id = l.id + "-tv";
			radio.id = l.id + "-radio";
			radio.radio = true;
			for (const auto &id : l.channels)
				(st.chans.at(id).radio ? radio : tv).channels.push_back(id);
			if (!tv.channels.empty())
				bqs.push_back(tv);
			if (!radio.channels.empty())
				bqs.push_back(radio);
		}
		// all channels, by neutrino's number, then name
		std::vector<const Channel *> sorted;
		for (auto &kv : st.chans)
			sorted.push_back(&kv.second);
		std::sort(sorted.begin(), sorted.end(), [](const Channel *a, const Channel *b) {
			if ((a->number > 0) != (b->number > 0))
				return a->number > 0;
			return a->number != b->number ? a->number < b->number : a->name < b->name;
		});
		std::vector<std::string> tv, radio;
		for (auto *c : sorted)
			(c->radio ? radio : tv).push_back(c->id);
		// what the upkeep added lately, the newest first
		std::vector<std::string> fresh[2];
		const int64_t since = (int64_t)time(nullptr) - kNewFor;
		std::stable_sort(sorted.begin(), sorted.end(), [](const Channel *a, const Channel *b) { return a->added != b->added ? a->added > b->added : a->name < b->name; });
		for (auto *c : sorted)
			if (c->added && c->added > since)
				fresh[c->radio].push_back(c->id);

		std::lock_guard<std::mutex> l(m_);
		dvbChannels_ = st.chans;
		dvbBouquets_ = std::move(bqs);
		dvbTv_ = std::move(tv);
		dvbRadio_ = std::move(radio);
		for (int r = 0; r < 2; r++) {
			new_[r].id = r ? "new-radio" : "new-tv";
			new_[r].name = "Neue Sender";
			new_[r].kind = "all";
			new_[r].radio = r;
			new_[r].channels = std::move(fresh[r]);
		}
		stored_ = std::move(st);
		rebuildLocked();
		loadFavorites();
	}

	/** neutrino's channels and lists into evo's: channels added or brought
	 *  up to date, lists of the same name and kind get what they lack, the
	 *  others are added (ids after evo's) */
	static Json::Value merge(Stored &evo, const Stored &n)
	{
		int added = 0, updated = 0, listsAdded = 0, listsGrown = 0;
		for (const auto &kv : n.chans) {
			auto it = evo.chans.find(kv.first);
			if (it == evo.chans.end()) {
				evo.chans[kv.first] = kv.second;
				added++;
			} else {
				const Channel &a = it->second, &b = kv.second;
				if (a.name != b.name || a.number != b.number || a.encrypted != b.encrypted || a.tp.frequency != b.tp.frequency ||
				    a.tp.symbolRate != b.tp.symbolRate)
					updated++;
				Channel c = b;
				c.added = a.added;
				c.missingSince = a.missingSince;
				c.missed = a.missed;
				it->second = c;
			}
		}
		auto nextId = [&evo](const std::string &prefix) {
			int maxN = 0;
			for (const auto &l : evo.lists)
				if (l.id.rfind(prefix, 0) == 0)
					maxN = std::max(maxN, atoi(l.id.c_str() + prefix.size()));
			return prefix + std::to_string(maxN + 1);
		};
		for (const auto &nl : n.lists) {
			auto it = std::find_if(evo.lists.begin(), evo.lists.end(),
					       [&nl](const StoredList &l) { return l.kind == nl.kind && l.name == nl.name; });
			if (it == evo.lists.end()) {
				StoredList l = nl;
				l.id = nextId(nl.kind == "user" ? "u" : "p");
				evo.lists.push_back(l);
				listsAdded++;
				continue;
			}
			std::set<std::string> have(it->channels.begin(), it->channels.end());
			bool grown = false;
			for (const auto &id : nl.channels)
				if (have.insert(id).second) {
					it->channels.push_back(id);
					grown = true;
				}
			listsGrown += grown;
		}
		Json::Value r;
		r["channelsAdded"] = added;
		r["channelsUpdated"] = updated;
		r["listsAdded"] = listsAdded;
		r["listsGrown"] = listsGrown;
		return r;
	}

	/** POST /channels/import: neutrino's lists again */
	bool importNeutrino(const std::string &mode, Json::Value &result, std::string &err)
	{
		Stored n;
		if (!readZapit(importDir_, n, err))
			return false;
		Stored st;
		std::vector<std::string> favs;
		{
			std::lock_guard<std::mutex> l(m_);
			if (mode == "merge")
				st = stored_;
			favs = favorites_;
		}
		if (mode == "merge") {
			result = merge(st, n);
			// neutrino's favourites after evo's
			int favAdded = 0;
			for (const auto &l : n.lists)
				if (isNeutrinoFavorites(l))
					for (const auto &id : l.channels)
						if (!st.chans.at(id).radio && std::find(favs.begin(), favs.end(), id) == favs.end()) {
							favs.push_back(id);
							favAdded++;
						}
			result["favoritesAdded"] = favAdded;
			if (favAdded) {
				std::lock_guard<std::mutex> sl(settingsM_);
				Json::Value s = ctx_->settings().load();
				if (!s.isObject())
					s = Json::Value(Json::objectValue);
				s["favorites"] = Json::Value(Json::arrayValue);
				for (const auto &id : favs)
					s["favorites"].append(id);
				ctx_->settings().save(s);
			}
		} else {
			st = std::move(n);
			result = Json::Value(Json::objectValue);
		}
		st.meta["imported"] = (Json::Int64)time(nullptr);
		st.meta["mode"] = mode;
		st.meta["from"] = importDir_;
		if (!writeStore(st, err))
			return false;
		apply(std::move(st));
		std::lock_guard<std::mutex> l(m_);
		result["channels"] = (Json::UInt64)dvbChannels_.size();
		result["lists"] = (Json::UInt64)stored_.lists.size();
		result["favorites"] = (Json::UInt64)favorites_.size();
		return true;
	}

	/** the provider list of a scanned channel, named as neutrino names them
	 *  ("[E019.2] ARD"): a scan grows those instead of starting its own */
	static std::string providerList(const Channel &c)
	{
		std::string prov = c.provider.empty() ? "Unbekannter Anbieter" : c.provider;
		if (c.tp.isSat()) {
			int pos = c.tp.orbitalPosition;
			char b[24];
			snprintf(b, sizeof b, "[%c%03d.%d] ", pos < 0 ? 'W' : 'E', (pos < 0 ? -pos : pos) / 10, (pos < 0 ? -pos : pos) % 10);
			prov = b + prov;
		}
		return prov;
	}

	/** ChannelList::applyScan: a scan's channels merged as an import's are
	 *  (merge()), the channel numbers kept, provider lists by name */
	bool applyScan(const std::vector<Channel> &found, const std::vector<std::string> &replace, evo::services::ScanResult &res,
		       std::string &err) override
	{
		std::lock_guard<std::mutex> op(importM_);
		Stored st;
		{
			std::lock_guard<std::mutex> l(m_);
			st = stored_;
		}
		Stored n;
		std::map<std::string, size_t> byProvider;
		for (Channel c : found) {
			c.source = c.tp.isSat() ? "sat" : c.tp.delivery == Transponder::Delivery::DvbC ? "cable" : "terrestrial";
			finish(c, c.tp.isSat() ? c.tp.orbitalPosition : 0);
			auto old = st.chans.find(c.id);
			if (old != st.chans.end())
				c.number = old->second.number;
			n.chans[c.id] = c;
			std::string prov = providerList(c);
			auto it = byProvider.find(prov);
			if (it == byProvider.end()) {
				StoredList l;
				l.name = prov;
				l.kind = "provider";
				it = byProvider.emplace(prov, n.lists.size()).first;
				n.lists.push_back(l);
			}
			n.lists[it->second].channels.push_back(c.id);
		}
		// the scanned sources' channels not found again (never all of
		// them away when the scan found nothing)
		if (!replace.empty() && !n.chans.empty()) {
			for (auto it = st.chans.begin(); it != st.chans.end();) {
				std::string prefix = it->first.substr(0, it->first.find('-'));
				bool scanned = std::find(replace.begin(), replace.end(), prefix) != replace.end() ||
					       std::find(replace.begin(), replace.end(), it->second.source) != replace.end();
				if (scanned && !n.chans.count(it->first)) {
					it = st.chans.erase(it);
					res.removed++;
				} else
					++it;
			}
			for (auto &l : st.lists)
				l.channels.erase(std::remove_if(l.channels.begin(), l.channels.end(), [&st](const std::string &id) { return !st.chans.count(id); }),
						 l.channels.end());
			st.lists.erase(std::remove_if(st.lists.begin(), st.lists.end(), [](const StoredList &l) { return l.channels.empty(); }),
				       st.lists.end());
		}
		Json::Value r = merge(st, n);
		for (const auto &kv : n.chans) { // there after all
			Channel &c = st.chans.at(kv.first);
			c.missingSince = 0;
			c.missed = 0;
		}
		res.added = r["channelsAdded"].asInt();
		res.updated = r["channelsUpdated"].asInt();
		res.listsAdded = r["listsAdded"].asInt();
		st.meta["scanned"] = (Json::Int64)time(nullptr);
		if (!writeStore(st, err))
			return false;
		apply(std::move(st));
		Json::Value j;
		{
			std::lock_guard<std::mutex> l(m_);
			j["channels"] = (Json::UInt64)dvbChannels_.size();
			j["lists"] = (Json::UInt64)stored_.lists.size();
		}
		ctx_->log().info("Suchlauf: " + std::to_string(res.added) + " Sender neu, " + std::to_string(res.updated) + " geändert, " +
				 std::to_string(res.removed) + " entfernt");
		ctx_->events().publish("channels", j);
		return true;
	}

	/** "s192" of "s192-1-3fb-283d" (west: "s-300-…") */
	static std::string idPrefix(const std::string &id)
	{
		size_t n = id.size();
		for (int i = 0; i < 3 && n != std::string::npos && n; i++)
			n = id.rfind('-', n - 1);
		return n == std::string::npos ? "" : id.substr(0, n);
	}

	/** ChannelList::applyLists (the listupdate module) */
	bool applyLists(const std::string &dir, bool replace, evo::services::ScanResult &res, std::string &err) override
	{
		std::lock_guard<std::mutex> op(importM_);
		Stored n;
		if (!readZapit(dir, n, err))
			return false;
		if (n.chans.empty() || n.lists.empty()) {
			err = "Die Senderlisten sind leer";
			return false;
		}
		Stored st;
		std::set<std::string> keep; // the user's own
		{
			std::lock_guard<std::mutex> l(m_);
			st = stored_;
			keep.insert(favorites_.begin(), favorites_.end());
		}
		for (auto &kv : n.chans) {
			auto old = st.chans.find(kv.first);
			if (old != st.chans.end() && !kv.second.number)
				kv.second.number = old->second.number;
		}
		if (replace) {
			std::set<std::string> prefixes;
			for (const auto &kv : n.chans)
				prefixes.insert(idPrefix(kv.first));
			for (auto &l : st.lists) {
				if (l.kind == "user") {
					keep.insert(l.channels.begin(), l.channels.end());
					continue;
				}
				// emptied here, filled by merge(): id and place stay
				l.channels.erase(std::remove_if(l.channels.begin(), l.channels.end(), [&](const std::string &id) { return prefixes.count(idPrefix(id)) > 0; }),
						 l.channels.end());
			}
			for (auto it = st.chans.begin(); it != st.chans.end();)
				if (prefixes.count(idPrefix(it->first)) && !n.chans.count(it->first) && !keep.count(it->first)) {
					it = st.chans.erase(it);
					res.removed++;
				} else
					++it;
		}
		Json::Value r = merge(st, n);
		st.lists.erase(std::remove_if(st.lists.begin(), st.lists.end(), [](const StoredList &l) { return l.channels.empty(); }), st.lists.end());
		res.added = r["channelsAdded"].asInt();
		res.updated = r["channelsUpdated"].asInt();
		res.listsAdded = r["listsAdded"].asInt();
		if (!writeStore(st, err))
			return false;
		apply(std::move(st));
		Json::Value j;
		{
			std::lock_guard<std::mutex> l(m_);
			j["channels"] = (Json::UInt64)dvbChannels_.size();
			j["lists"] = (Json::UInt64)stored_.lists.size();
		}
		ctx_->log().info("Fertige Listen: " + std::to_string(res.added) + " Sender neu, " + std::to_string(res.updated) + " geändert, " +
				 std::to_string(res.removed) + " entfernt");
		ctx_->events().publish("channels", j);
		return true;
	}

	/* ------------------------------------------------------------ upkeep */

	static constexpr int64_t kDay = 86400;
	/** "Neue Sender" shows a channel for so long */
	static constexpr int64_t kNewFor = 30 * kDay;
	/** missing for so long, and in so many passes in a row: gone. Some
	 *  services are on air only at times (regional windows, sports options) */
	static constexpr int64_t kGoneAfter = 7 * kDay;
	static constexpr int kGonePasses = 3;

	static bool gone(const Channel &c, int64_t now) { return c.missed >= kGonePasses && now - c.missingSince >= kGoneAfter; }

	/** a name to compare: lower case, single blanks */
	static std::string plain(const std::string &s)
	{
		std::string r;
		for (unsigned char c : s) {
			if (c <= ' ') {
				if (!r.empty() && r.back() != ' ')
					r += ' ';
			} else
				r += (char)(c < 0x80 ? tolower(c) : c);
		}
		while (!r.empty() && r.back() == ' ')
			r.pop_back();
		return r;
	}

	/** a broadcast name as shown: single blanks, none around it; "" for a
	 *  placeholder ("." or "No Name", sent while a service is unused) */
	static std::string tidy(const std::string &s)
	{
		std::string r;
		bool word = false;
		for (unsigned char c : s) {
			if (c <= ' ') {
				if (!r.empty() && r.back() != ' ')
					r += ' ';
				continue;
			}
			word |= c >= 0x80 || isalnum(c);
			r += (char)c;
		}
		if (!r.empty() && r.back() == ' ')
			r.pop_back();
		return word && plain(r) != "no name" ? r : "";
	}

	bool option(const char *key, bool def)
	{
		std::lock_guard<std::mutex> sl(settingsM_);
		Json::Value s = ctx_->settings().load();
		return s.isObject() && s[key].isBool() ? s[key].asBool() : def;
	}

	bool followsBroadcast() override { return option("autoUpdate", true); }

	/** ChannelList::updateFromBroadcast (the epg module's background pass).
	 *  A channel is judged only by the transponder it is listed on: some
	 *  providers use the same onid/tsid on several frequencies. */
	bool updateFromBroadcast(const std::vector<evo::services::SeenTransponder> &seen, evo::services::ScanResult &res, std::string &err) override
	{
		if (seen.empty() || !followsBroadcast())
			return true;
		const bool remove = option("autoRemove", false);
		const int64_t now = time(nullptr);
		std::lock_guard<std::mutex> op(importM_);
		Stored st;
		std::vector<std::string> favs;
		{
			std::lock_guard<std::mutex> l(m_);
			st = stored_;
			favs = favorites_;
		}
		std::set<std::string> own(favs.begin(), favs.end()); // never removed
		for (const auto &l : st.lists)
			if (l.kind == "user")
				own.insert(l.channels.begin(), l.channels.end());
		// lists without a single encrypted channel are meant so
		std::set<std::string> payToo;
		std::map<std::string, std::vector<std::string>> on; // transponder → its channels
		auto place = [](const std::string &prefix, const Transponder &tp) {
			return prefix + "/" + hex(tp.onid) + "/" + hex(tp.tsid) + "/" + std::to_string(tp.frequency) + "/" + polName(tp.polarization);
		};
		for (const auto &kv : st.chans) {
			const std::string prefix = idPrefix(kv.first);
			if (kv.second.encrypted)
				payToo.insert(prefix);
			on[place(prefix, kv.second.tp)].push_back(kv.first);
		}

		bool changed = false, shown = false; // to be written; to be told
		std::vector<Channel> fresh;
		std::set<std::string> lost, freshIds;
		for (const auto &t : seen) {
			auto here = on.find(place(t.idPrefix, t.tp));
			if (here == on.end() && !t.unlisted)
				continue; // changed meanwhile
			Channel like;
			if (here != on.end())
				like = st.chans.at(here->second.front());
			else {
				like.source = "sat";
				like.tp = t.tp;
			}
			std::set<std::string> there;
			for (const auto &sv : t.services) {
				const std::string id = t.idPrefix + "-" + hex(t.tp.onid) + "-" + hex(t.tp.tsid) + "-" + hex(sv.sid);
				there.insert(id);
				const std::string name = tidy(sv.name);
				const bool usable = isTvOrRadio(sv.type) && !name.empty();
				auto it = st.chans.find(id);
				if (it != st.chans.end()) {
					Channel &c = it->second;
					if (c.tp.frequency != t.tp.frequency || c.tp.polarization != t.tp.polarization)
						continue;
					if (c.missed) {
						shown |= gone(c, now);
						c.missed = 0;
						c.missingSince = 0;
						changed = true;
					}
					if (!usable)
						continue;
					if (c.name != name || c.encrypted != sv.encrypted || c.serviceType != sv.type) {
						c.name = name;
						c.encrypted = sv.encrypted;
						c.serviceType = sv.type;
						finish(c, c.tp.orbitalPosition);
						res.updated++;
					}
					if (!sv.provider.empty() && c.provider != sv.provider) {
						c.provider = sv.provider;
						changed = true;
					}
					continue;
				}
				if (!usable || (sv.encrypted && !payToo.count(t.idPrefix)))
					continue;
				Channel c;
				c.source = like.source;
				c.tp = like.tp;
				c.sid = sv.sid;
				c.serviceType = sv.type;
				c.name = name;
				c.provider = sv.provider;
				c.encrypted = sv.encrypted;
				c.added = now;
				finish(c, c.tp.orbitalPosition);
				if (c.id == id && freshIds.insert(id).second)
					fresh.push_back(c);
			}
			if (here == on.end())
				continue;
			for (const auto &id : here->second) {
				if (there.count(id) || !lost.insert(id).second)
					continue;
				Channel &c = st.chans.at(id);
				const bool was = gone(c, now);
				if (!c.missed++)
					c.missingSince = now;
				shown |= gone(c, now) != was;
				changed = true;
			}
		}

		// moved to another transponder: the one missing channel of the same
		// kind and name; its number, lists and favourite go along
		auto kindAndName = [](const Channel &c) {
			return idPrefix(c.id) + (c.radio ? "/r" : c.uhd ? "/u" : c.hd ? "/h" : "/s") + "/" + plain(c.name);
		};
		std::map<std::string, std::vector<std::string>> missing;
		std::map<std::string, int> comers;
		for (const auto &id : lost)
			missing[kindAndName(st.chans.at(id))].push_back(id);
		for (const auto &c : fresh)
			comers[kindAndName(c)]++;
		std::map<std::string, std::string> moved; // old id → new id
		for (Channel &c : fresh) {
			auto m = missing.find(kindAndName(c));
			if (m == missing.end() || m->second.size() != 1 || comers[m->first] != 1)
				continue;
			const std::string &old = m->second.front();
			c.number = st.chans.at(old).number;
			c.added = 0;
			moved[old] = c.id;
		}
		for (const auto &kv : moved) {
			st.chans.erase(kv.first);
			lost.erase(kv.first);
		}
		auto follow = [&moved](std::vector<std::string> &v) {
			bool any = false;
			for (auto &id : v) {
				auto m = moved.find(id);
				if (m != moved.end()) {
					id = m->second;
					any = true;
				}
			}
			return any;
		};
		for (auto &l : st.lists)
			follow(l.channels);
		res.moved = (int)moved.size();

		if (remove)
			for (const auto &id : lost)
				if (gone(st.chans.at(id), now) && !own.count(id)) {
					st.chans.erase(id);
					res.removed++;
				}
		if (res.removed) {
			for (auto &l : st.lists)
				l.channels.erase(std::remove_if(l.channels.begin(), l.channels.end(), [&](const std::string &id) { return lost.count(id) && !st.chans.count(id); }),
						 l.channels.end());
			st.lists.erase(std::remove_if(st.lists.begin(), st.lists.end(), [](const StoredList &l) { return l.kind == "provider" && l.channels.empty(); }),
				       st.lists.end());
		}

		if (!fresh.empty()) {
			Stored n;
			for (const Channel &c : fresh) {
				n.chans[c.id] = c;
				// moved: it kept its provider list, if it was in one
				if (!c.added && std::any_of(st.lists.begin(), st.lists.end(), [&c](const StoredList &l) {
					    return l.kind == "provider" && std::find(l.channels.begin(), l.channels.end(), c.id) != l.channels.end();
				    }))
					continue;
				const std::string prov = providerList(c);
				auto it = std::find_if(n.lists.begin(), n.lists.end(), [&prov](const StoredList &l) { return l.name == prov; });
				if (it == n.lists.end()) {
					StoredList l;
					l.name = prov;
					l.kind = "provider";
					it = n.lists.insert(n.lists.end(), l);
				}
				it->channels.push_back(c.id);
			}
			res.listsAdded = merge(st, n)["listsAdded"].asInt();
			res.added = (int)fresh.size() - res.moved;
		}
		shown |= res.added || res.updated || res.removed || res.moved;

		Json::Value j;
		j["at"] = (Json::Int64)now;
		j["transponders"] = (Json::UInt64)seen.size();
		j["added"] = res.added;
		j["updated"] = res.updated;
		j["moved"] = res.moved;
		j["removed"] = res.removed;
		if (changed || shown) {
			if (!writeStore(st, err))
				return false;
			if (!moved.empty() && follow(favs))
				editFavorites([&favs](std::vector<std::string> &f) { f = favs; });
			apply(std::move(st));
		}
		{
			std::lock_guard<std::mutex> l(m_);
			upkeep_ = j;
		}
		if (shown) {
			ctx_->log().info("Senderpflege: " + std::to_string(seen.size()) + " Transponder, " + std::to_string(res.added) + " Sender neu, " +
					 std::to_string(res.updated) + " geändert, " + std::to_string(res.moved) + " umgezogen, " + std::to_string(res.removed) +
					 " entfernt");
			ctx_->events().publish("channels", j);
		}
		return true;
	}

	Json::Value settingsJson()
	{
		Json::Value j;
		j["autoUpdate"] = option("autoUpdate", true);
		j["autoRemove"] = option("autoRemove", false);
		const int64_t now = time(nullptr);
		int n = 0;
		std::lock_guard<std::mutex> l(m_);
		for (const auto &kv : dvbChannels_)
			n += gone(kv.second, now);
		j["gone"] = n;
		if (!upkeep_.isNull())
			j["last"] = upkeep_;
		return j;
	}

	/** the DVB lists and what other modules contribute, as one (m_ held) */
	void rebuildLocked()
	{
		channels_ = dvbChannels_;
		bouquets_ = dvbBouquets_;
		allTv_ = dvbTv_;
		allRadio_ = dvbRadio_;
		allIptv_.clear();
		for (const auto &o : external_) {
			for (const auto &c : o.second.first) {
				if (channels_.count(c.id))
					continue;
				channels_[c.id] = c;
				allIptv_.push_back(c.id);
			}
			for (const auto &eb : o.second.second) {
				Bouquet b;
				b.id = eb.id;
				b.name = eb.name;
				b.kind = "iptv";
				b.source = "iptv";
				b.radio = eb.radio;
				for (const auto &id : eb.channels)
					if (channels_.count(id))
						b.channels.push_back(id);
				if (!b.channels.empty())
					bouquets_.push_back(b);
			}
		}
		// one list per source (the source picker in live TV)
		srcBouquets_.clear();
		for (const char *s : {"sat", "cable", "terrestrial", "iptv"}) {
			Bouquet b;
			b.id = std::string("src-") + s;
			b.name = s == std::string("sat") ? "Satellit" : s == std::string("cable") ? "Kabel" : s == std::string("terrestrial") ? "DVB-T2" : "IPTV";
			b.kind = "all";
			b.source = s;
			for (const auto &id : s == std::string("iptv") ? allIptv_ : allTv_)
				if (channels_[id].source == s && !channels_[id].radio)
					b.channels.push_back(id);
			srcBouquets_.push_back(b);
		}
	}

	void setExternal(const std::string &owner, const std::vector<Channel> &channels,
			 const std::vector<evo::services::ExternalBouquet> &bouquets) override
	{
		Json::Value j;
		{
			std::lock_guard<std::mutex> l(m_);
			if (channels.empty() && bouquets.empty())
				external_.erase(owner);
			else
				external_[owner] = {channels, bouquets};
			rebuildLocked();
			j["channels"] = (Json::UInt64)channels_.size();
			j["bouquets"] = (Json::UInt64)bouquets_.size();
		}
		ctx_->events().publish("channels", j);
	}

	void loadFavorites()
	{
		Json::Value s = ctx_->settings().load();
		favorites_.clear();
		if (s.isMember("favorites")) {
			for (const auto &v : s["favorites"])
				if (channels_.count(v.asString()))
					favorites_.push_back(v.asString());
			return;
		}
		// first start: neutrino's favourites bouquet, if there is one
		for (const auto &b : bouquets_)
			if (b.kind == "user" && !b.radio && b.name.find("Favorit") != std::string::npos) {
				favorites_ = b.channels;
				return;
			}
	}

	const Bouquet *findBouquet(const std::string &id) const
	{
		static Bouquet fav;
		if (id == "fav") {
			fav.id = "fav";
			fav.name = "Favoriten";
			fav.kind = "favorites";
			fav.channels = favorites_;
			return &fav;
		}
		for (const auto &b : new_)
			if (b.id == id)
				return &b;
		for (const auto &b : bouquets_)
			if (b.id == id)
				return &b;
		for (const auto &b : srcBouquets_)
			if (b.id == id)
				return &b;
		return nullptr;
	}

	/* --------------------------------------------------------------- JSON */
	Json::Value channelJson(const Channel &c, int number) const
	{
		Json::Value j;
		j["id"] = c.id;
		j["number"] = number;
		j["name"] = c.name;
		j["source"] = c.source;
		j["radio"] = c.radio;
		if (c.hd) j["hd"] = true;
		if (c.uhd) j["uhd"] = true;
		if (c.encrypted) j["encrypted"] = true;
		if (gone(c, time(nullptr))) j["gone"] = true;
		if (c.source == "sat")
			j["position"] = positionText(c.tp.orbitalPosition);
		std::string logo = logoOf(c);
		if (!logo.empty()) j["logo"] = logo;
		if (c.source == "iptv") {
			if (!c.url.empty()) j["url"] = c.url;
			if (!c.resolver.empty()) j["recordable"] = false;
			if (!c.playlistId.empty()) j["playlistId"] = c.playlistId;
			if (!c.group.empty()) j["group"] = c.group;
			if (!c.tvgId.empty()) j["tvgId"] = c.tvgId;
		}
		return j;
	}

	Json::Value listJson(const std::vector<std::string> &ids) const
	{
		Json::Value a(Json::arrayValue);
		int n = 1;
		for (const auto &id : ids) {
			auto it = channels_.find(id);
			if (it != channels_.end())
				a.append(channelJson(it->second, n++));
		}
		return a;
	}

	Json::Value bouquetJson(const std::string &id, const std::string &name, const std::string &kind, bool radio, size_t count, const std::string &source = "") const
	{
		Json::Value j;
		j["id"] = id;
		j["name"] = name;
		j["kind"] = kind;
		j["radio"] = radio;
		j["count"] = (Json::UInt)count;
		if (!source.empty())
			j["source"] = source;
		return j;
	}

	void routes(evo::Context &ctx)
	{
		ctx.http().add("GET", "/settings/channels", [this](const Request &) { return Response::json(settingsJson()); });
		ctx.http().add("PUT", "/settings/channels", [this](const Request &r) {
			{
				std::lock_guard<std::mutex> sl(settingsM_);
				Json::Value s = ctx_->settings().load();
				if (!s.isObject())
					s = Json::Value(Json::objectValue);
				for (const char *k : {"autoUpdate", "autoRemove"})
					if (r.body.isObject() && r.body[k].isBool())
						s[k] = r.body[k];
				ctx_->settings().save(s);
			}
			return Response::json(settingsJson());
		});
		ctx.http().add("GET", "/sources", [this](const Request &) {
			std::lock_guard<std::mutex> l(m_);
			std::map<std::string, int> n;
			for (const auto &kv : channels_)
				if (!kv.second.radio)
					n[kv.second.source]++;
			Json::Value a(Json::arrayValue);
			for (const char *s : {"sat", "cable", "terrestrial", "iptv"}) {
				Json::Value j;
				j["source"] = s;
				j["channels"] = n[s];
				j["available"] = n[s] > 0;
				a.append(j);
			}
			return Response::json(a);
		});
		ctx.http().add("GET", "/bouquets", [this](const Request &r) {
			std::lock_guard<std::mutex> l(m_);
			auto q = r.query.find("radio"), m = r.query.find("mode");
			const std::string mode = m != r.query.end() ? m->second : q != r.query.end() && q->second == "true" ? "radio" : "tv";
			Json::Value a(Json::arrayValue);
			if (mode == "iptv") {
				for (const auto &b : bouquets_)
					if (b.kind == "iptv")
						a.append(bouquetJson(b.id, b.name, b.kind, b.radio, b.channels.size(), b.source));
				a.append(bouquetJson("all-iptv", "Alle IPTV-Sender", "all", false, allIptv_.size(), "iptv"));
				return Response::json(a);
			}
			const bool radio = mode == "radio";
			if (!radio)
				a.append(bouquetJson("fav", "Favoriten", "favorites", false, favorites_.size()));
			for (const auto &b : bouquets_)
				if (b.radio == radio && b.kind != "iptv")
					a.append(bouquetJson(b.id, b.name, b.kind, b.radio, b.channels.size(), b.source));
			// "all" last: the long list below the own ones (interface and web interface)
			a.append(bouquetJson(radio ? "all-radio" : "all-tv", radio ? "Alle Radiosender" : "Alle Sender", "all", radio, radio ? allRadio_.size() : allTv_.size()));
			// after it: "all" stays the first of its kind
			if (!new_[radio].channels.empty())
				a.append(bouquetJson(new_[radio].id, new_[radio].name, "all", radio, new_[radio].channels.size()));
			return Response::json(a);
		});
		ctx.http().add("GET", "/bouquets/{id}/channels", [this](const Request &r) {
			std::lock_guard<std::mutex> l(m_);
			const std::string &id = r.params.at("id");
			if (id == "all-tv")
				return Response::json(listJson(allTv_));
			if (id == "all-radio")
				return Response::json(listJson(allRadio_));
			if (id == "all-iptv")
				return Response::json(listJson(allIptv_));
			const Bouquet *b = findBouquet(id);
			if (!b)
				return Response::error(404, "no-such-bouquet", "Unbekannte Liste: " + id);
			return Response::json(listJson(b->channels));
		});
		ctx.http().add("GET", "/channels/{id}/logo", [this](const Request &r) {
			std::lock_guard<std::mutex> l(m_);
			auto it = channels_.find(r.params.at("id"));
			std::string f = it == channels_.end() ? "" : logoOf(it->second);
			if (f.empty() || access(f.c_str(), R_OK) != 0)
				return Response::error(404, "no-logo", "Kein Logo");
			Response res;
			res.file = f;
			std::string ext = f.substr(f.rfind('.') + 1);
			res.contentType = ext == "svg" ? "image/svg+xml" : ext == "jpg" || ext == "jpeg" ? "image/jpeg"
					: ext == "webp" ? "image/webp" : ext == "gif" ? "image/gif" : "image/png";
			return res;
		});
		ctx.http().add("GET", "/channels/{id}", [this](const Request &r) {
			std::lock_guard<std::mutex> l(m_);
			auto it = channels_.find(r.params.at("id"));
			if (it == channels_.end())
				return Response::error(404, "no-such-channel", "Unbekannter Sender");
			return Response::json(channelJson(it->second, it->second.number));
		});
		// neutrino's lists once more (after a scan in neutrino): "overwrite"
		// or "merge" (header comment); favourites stay as far as their
		// channels are left
		ctx.http().add("GET", "/channels/import", [this](const Request &) {
			Json::Value j;
			struct stat st;
			std::string f = importDir_ + "/services.xml";
			j["from"] = importDir_;
			j["available"] = stat(f.c_str(), &st) == 0;
			if (j["available"].asBool())
				j["modified"] = (Json::Int64)st.st_mtime;
			std::lock_guard<std::mutex> l(m_);
			j["imported"] = stored_.meta.get("imported", 0);
			j["mode"] = stored_.meta.get("mode", "");
			j["channels"] = (Json::UInt64)dvbChannels_.size();
			j["lists"] = (Json::UInt64)stored_.lists.size();
			return Response::json(j);
		});
		ctx.http().add("POST", "/channels/import", [this](const Request &r) {
			std::string mode = r.body.get("mode", "").asString();
			if (mode != "overwrite" && mode != "merge")
				return Response::error(400, "bad-mode", "mode: overwrite oder merge");
			std::lock_guard<std::mutex> op(importM_);
			Json::Value j;
			std::string err;
			if (!importNeutrino(mode, j, err))
				return Response::error(500, "import-failed", err);
			j["mode"] = mode;
			ctx_->log().info("Senderlisten aus " + importDir_ + " (" + mode + "): " + j["channels"].asString() + " Sender, " +
					 j["lists"].asString() + " Listen");
			ctx_->events().publish("channels", j);
			return Response::json(j);
		});

		// the user's own lists (kind user; "fav" for channels): order of the
		// lists, their names, their channels' order, a channel out
		ctx.http().add("PUT", "/bouquets/order", [this](const Request &r) {
			std::vector<std::string> want;
			for (const auto &v : r.body["ids"])
				want.push_back(storedId(v.asString()));
			return edit([&](Stored &st) -> std::string {
				std::vector<StoredList> own;
				for (const auto &l : st.lists)
					if (l.kind == "user")
						own.push_back(l);
				// the named ones first, as given; the others keep their order
				std::stable_sort(own.begin(), own.end(), [&](const StoredList &a, const StoredList &b) {
					auto rank = [&](const StoredList &l) {
						auto it = std::find(want.begin(), want.end(), l.id);
						return it == want.end() ? want.size() : (size_t)(it - want.begin());
					};
					return rank(a) < rank(b);
				});
				// back into the places the user's lists had (provider lists stay)
				size_t k = 0;
				for (auto &l : st.lists)
					if (l.kind == "user")
						l = own[k++];
				return "";
			});
		});
		ctx.http().add("PUT", "/bouquets/{id}/name", [this](const Request &r) {
			std::string name = r.body.get("name", "").asString();
			if (name.empty() || name.size() > 80)
				return Response::error(400, "bad-name", "Name fehlt oder ist zu lang");
			std::string id = storedId(r.params.at("id"));
			return edit([&](Stored &st) -> std::string {
				StoredList *l = ownList(st, id);
				if (!l)
					return "Diese Liste kann nicht umbenannt werden";
				l->name = name;
				return "";
			});
		});
		ctx.http().add("POST", "/bouquets/{id}/move", [this](const Request &r) {
			const std::string &bq = r.params.at("id");
			std::string ch = r.body.get("channel", "").asString();
			int to = r.body.get("index", -1).asInt();
			if (bq == "fav")
				return editFavorites([&](std::vector<std::string> &f) { moveIn(f, ch, to); });
			const bool radio = bq.size() > 6 && bq.compare(bq.size() - 6, 6, "-radio") == 0;
			std::string id = storedId(bq);
			return edit([&](Stored &st) -> std::string {
				StoredList *l = ownList(st, id);
				if (!l)
					return "Diese Liste kann nicht sortiert werden";
				// the list as shown (TV or radio part), moved, put back in their places
				std::vector<std::string> part;
				for (const auto &c : l->channels)
					if (st.chans.count(c) && st.chans.at(c).radio == radio)
						part.push_back(c);
				moveIn(part, ch, to);
				size_t k = 0;
				for (auto &c : l->channels)
					if (st.chans.count(c) && st.chans.at(c).radio == radio)
						c = part[k++];
				return "";
			});
		});
		ctx.http().add("DELETE", "/bouquets/{id}/channels/{ch}", [this](const Request &r) {
			const std::string &bq = r.params.at("id"), &ch = r.params.at("ch");
			if (bq == "fav")
				return editFavorites([&](std::vector<std::string> &f) { f.erase(std::remove(f.begin(), f.end(), ch), f.end()); });
			std::string id = storedId(bq);
			return edit([&](Stored &st) -> std::string {
				StoredList *l = ownList(st, id);
				if (!l)
					return "Aus dieser Liste kann nichts gelöscht werden";
				l->channels.erase(std::remove(l->channels.begin(), l->channels.end(), ch), l->channels.end());
				return "";
			});
		});

		ctx.http().add("PUT", "/favorites", [this](const Request &r) {
			std::vector<std::string> ids;
			{
				std::lock_guard<std::mutex> l(m_);
				for (const auto &v : r.body["channels"])
					if (channels_.count(v.asString()))
						ids.push_back(v.asString());
				favorites_ = ids;
			}
			std::lock_guard<std::mutex> sl(settingsM_);
			Json::Value s = ctx_->settings().load();
			s["favorites"] = Json::Value(Json::arrayValue);
			for (const auto &id : ids)
				s["favorites"].append(id);
			ctx_->settings().save(s);
			return Response::noContent();
		});
	}

	/** "u1-tv" / "u1-radio" (as shown) → "u1" (as stored) */
	static std::string storedId(const std::string &id)
	{
		for (const char *suf : {"-tv", "-radio"}) {
			size_t n = strlen(suf);
			if (id.size() > n && id.compare(id.size() - n, n, suf) == 0)
				return id.substr(0, id.size() - n);
		}
		return id;
	}

	static StoredList *ownList(Stored &st, const std::string &id)
	{
		for (auto &l : st.lists)
			if (l.id == id && l.kind == "user")
				return &l;
		return nullptr;
	}

	/** `id` to place `to` of `v` (clamped); nothing when it is not in it */
	static void moveIn(std::vector<std::string> &v, const std::string &id, int to)
	{
		auto it = std::find(v.begin(), v.end(), id);
		if (it == v.end())
			return;
		v.erase(it);
		v.insert(v.begin() + std::max(0, std::min(to, (int)v.size())), id);
	}

	/** the stored lists changed by `fn` (an error text refuses with 409),
	 *  written and shown; event "channels" */
	Response edit(const std::function<std::string(Stored &)> &fn)
	{
		std::lock_guard<std::mutex> op(importM_); // the upkeep comes by itself
		Stored st;
		{
			std::lock_guard<std::mutex> l(m_);
			st = stored_;
		}
		std::string refused = fn(st);
		if (!refused.empty())
			return Response::error(409, "read-only", refused);
		std::string err;
		if (!writeStore(st, err))
			return Response::error(500, "not-saved", err);
		apply(std::move(st));
		Json::Value e;
		e["edited"] = true;
		ctx_->events().publish("channels", e);
		return Response::noContent();
	}

	/** the favourites changed by `fn`, saved (channels.json) */
	Response editFavorites(const std::function<void(std::vector<std::string> &)> &fn)
	{
		std::vector<std::string> f;
		{
			std::lock_guard<std::mutex> l(m_);
			fn(favorites_);
			f = favorites_;
		}
		std::lock_guard<std::mutex> sl(settingsM_);
		Json::Value s = ctx_->settings().load();
		if (!s.isObject())
			s = Json::Value(Json::objectValue);
		s["favorites"] = Json::Value(Json::arrayValue);
		for (const auto &id : f)
			s["favorites"].append(id);
		ctx_->settings().save(s);
		return Response::noContent();
	}

	evo::Context *ctx_ = nullptr;
	evo::services::Logos *logos_ = nullptr; // optional

	/** the channel's own logo (IPTV), else what the logos module finds */
	std::string logoOf(const Channel &c) const
	{
		if (!c.logo.empty())
			return c.logo;
		return logos_ ? logos_->find(c) : std::string();
	}
	std::string dir_, importDir_;
	mutable std::mutex m_;
	// what the lists show: the DVB ones (from the files) and external_
	std::map<std::string, Channel> channels_;
	std::vector<Bouquet> bouquets_, srcBouquets_;
	std::vector<std::string> allTv_, allRadio_, allIptv_, favorites_;
	std::map<std::string, Channel> dvbChannels_;
	std::vector<Bouquet> dvbBouquets_;
	std::vector<std::string> dvbTv_, dvbRadio_;
	Bouquet new_[2]; // TV, radio
	Stored stored_;           // under m_: what the files hold
	std::mutex importM_;      // one change of the stored lists at a time
	std::mutex settingsM_;    // channels.json read, changed and saved
	Json::Value upkeep_;      // under m_: the last pass (GET /settings/channels)
	std::map<std::string, std::pair<std::vector<Channel>, std::vector<evo::services::ExternalBouquet>>> external_;
};

} // namespace

EVO_MODULE(ChannelsModule)
