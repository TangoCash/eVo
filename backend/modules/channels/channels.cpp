// The channels module: channel and bouquet lists, kept in evo's own
// directory like everything of evo (/var/tuxbox/evo/channels/: services.xml,
// bouquets.xml, ubouquets.xml in zapit's XML format — lists are XML or JSON,
// never a database). Until evo has its own scan they come from neutrino:
// copied once from /var/tuxbox/config/zapit when evo has none yet, and
// again on POST /channels/import (after a scan in neutrino). Favourites in
// channels.json. Offers service "channels".
//
// Other modules contribute channels and lists (setExternal: the iptv
// module's playlists); they follow the DVB ones in "all", and the lists
// "src-sat", "src-cable", "src-terrestrial", "src-iptv" hold each source's
// TV channels. GET /channels/{id}/logo sends a channel's logo file (IPTV:
// cached by the iptv module).
#include "module.h"
#include "evo/services/channels.h"

#include <pugixml.hpp>

#include <algorithm>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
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
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		Json::Value s = ctx.settings().load();
		dir_ = ctx.dataDir();
		// where the lists come from (zapitDir: the name of the setting when
		// evo read them there directly)
		importDir_ = s.get("importFrom", s.get("zapitDir", "/var/tuxbox/config/zapit")).asString();
		std::string err;
		if (access((dir_ + "/services.xml").c_str(), F_OK) != 0) {
			if (importLists(err))
				ctx.log().info("Senderlisten aus " + importDir_ + " übernommen");
			else
				ctx.log().warn(err);
		}
		if (!load(err)) {
			ctx.log().warn(err);
			return false;
		}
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
			list = cur != channels_.end() && cur->second.radio ? &allRadio_ : &allTv_;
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
		const auto &list = fav && !fav->channels.empty() ? fav->channels : allTv_;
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
	bool load(std::string &err)
	{
		pugi::xml_document doc;
		std::string path = dir_ + "/services.xml";
		auto r = doc.load_file(path.c_str());
		if (!r) {
			err = "Keine Senderliste: " + path + " (" + r.description() + ")";
			return false;
		}
		std::map<std::string, Channel> chans;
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
					c.radio = isRadio(c.serviceType);
					c.hd = c.serviceType == 0x19 || c.serviceType == 0x11;
					c.uhd = c.serviceType == 0x1f || c.serviceType == 0x20;
					c.source = source;
					c.tp = tp;
					c.id = channelId(pos, tp.onid, tp.tsid, c.sid);
					chans[c.id] = c;
				}
			}
		}

		std::vector<Bouquet> bqs;
		auto readBouquets = [&](const std::string &file, const char *prefix, const char *kind) {
			pugi::xml_document d;
			if (!d.load_file((dir_ + "/" + file).c_str()))
				return;
			int n = 0;
			for (auto b : d.child("zapit").children("Bouquet")) {
				n++;
				if (b.attribute("hidden").as_int())
					continue;
				Bouquet tv, radio;
				tv.name = radio.name = b.attribute("name").value();
				tv.kind = radio.kind = kind;
				tv.id = std::string(prefix) + std::to_string(n) + "-tv";
				radio.id = std::string(prefix) + std::to_string(n) + "-radio";
				radio.radio = true;
				for (auto s : b.children("S")) {
					if (s.attribute("u")) // web TV: the iptv module's
						continue;
					std::string id = channelId(s.attribute("s").as_int(), (unsigned)strtoul(s.attribute("on").value(), nullptr, 16),
								   (unsigned)strtoul(s.attribute("t").value(), nullptr, 16),
								   (unsigned)strtoul(s.attribute("i").value(), nullptr, 16));
					auto c = chans.find(id);
					if (c == chans.end())
						continue;
					(c->second.radio ? radio : tv).channels.push_back(id);
				}
				if (!tv.channels.empty())
					bqs.push_back(tv);
				if (!radio.channels.empty())
					bqs.push_back(radio);
			}
		};
		readBouquets("ubouquets.xml", "u", "user");
		readBouquets("bouquets.xml", "p", "provider");

		// all channels, by neutrino's number, then name
		std::vector<const Channel *> sorted;
		for (auto &kv : chans)
			sorted.push_back(&kv.second);
		std::sort(sorted.begin(), sorted.end(), [](const Channel *a, const Channel *b) {
			if ((a->number > 0) != (b->number > 0))
				return a->number > 0;
			return a->number != b->number ? a->number < b->number : a->name < b->name;
		});
		std::vector<std::string> tv, radio;
		for (auto *c : sorted)
			(c->radio ? radio : tv).push_back(c->id);

		std::lock_guard<std::mutex> l(m_);
		dvbChannels_ = std::move(chans);
		dvbBouquets_ = std::move(bqs);
		dvbTv_ = std::move(tv);
		dvbRadio_ = std::move(radio);
		rebuildLocked();
		loadFavorites();
		return true;
	}

	/** the DVB lists and what other modules contribute, as one (m_ held) */
	void rebuildLocked()
	{
		channels_ = dvbChannels_;
		bouquets_ = dvbBouquets_;
		allTv_ = dvbTv_;
		allRadio_ = dvbRadio_;
		for (const auto &o : external_) {
			for (const auto &c : o.second.first) {
				if (channels_.count(c.id))
					continue;
				channels_[c.id] = c;
				(c.radio ? allRadio_ : allTv_).push_back(c.id);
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
			for (const auto &id : allTv_)
				if (channels_[id].source == s)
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

	/** copies neutrino's lists into evo's directory (each via a temporary
	 *  file and rename: a list is never half written) */
	bool importLists(std::string &err)
	{
		if (access((importDir_ + "/services.xml").c_str(), R_OK) != 0) {
			err = "Keine Senderliste zum Übernehmen: " + importDir_ + "/services.xml";
			return false;
		}
		for (const char *f : {"services.xml", "bouquets.xml", "ubouquets.xml"}) {
			std::string from = importDir_ + "/" + f, to = dir_ + "/" + f;
			if (access(from.c_str(), R_OK) != 0) {
				unlink(to.c_str()); // not in neutrino (any more): not ours either
				continue;
			}
			if (!copyFile(from, to)) {
				err = "Kann " + from + " nicht nach " + to + " kopieren";
				return false;
			}
		}
		return true;
	}

	static bool copyFile(const std::string &from, const std::string &to)
	{
		FILE *in = fopen(from.c_str(), "rb");
		if (!in)
			return false;
		std::string tmp = to + ".tmp";
		FILE *out = fopen(tmp.c_str(), "wb");
		bool ok = out != nullptr;
		char b[65536];
		size_t n;
		while (ok && (n = fread(b, 1, sizeof b, in)) > 0)
			ok = fwrite(b, 1, n, out) == n;
		ok = ok && !ferror(in);
		fclose(in);
		if (out)
			ok = (fclose(out) == 0) && ok;
		if (!ok || rename(tmp.c_str(), to.c_str()) != 0) {
			unlink(tmp.c_str());
			return false;
		}
		return true;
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
		if (c.source == "sat")
			j["position"] = positionText(c.tp.orbitalPosition);
		if (!c.logo.empty()) j["logo"] = c.logo;
		if (c.source == "iptv") {
			j["url"] = c.url;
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
			auto q = r.query.find("radio");
			bool radio = q != r.query.end() && q->second == "true";
			Json::Value a(Json::arrayValue);
			if (!radio)
				a.append(bouquetJson("fav", "Favoriten", "favorites", false, favorites_.size()));
			a.append(bouquetJson(radio ? "all-radio" : "all-tv", radio ? "Alle Radiosender" : "Alle Sender", "all", radio, radio ? allRadio_.size() : allTv_.size()));
			for (const auto &b : bouquets_)
				if (b.radio == radio)
					a.append(bouquetJson(b.id, b.name, b.kind, b.radio, b.channels.size(), b.source));
			return Response::json(a);
		});
		ctx.http().add("GET", "/bouquets/{id}/channels", [this](const Request &r) {
			std::lock_guard<std::mutex> l(m_);
			const std::string &id = r.params.at("id");
			if (id == "all-tv")
				return Response::json(listJson(allTv_));
			if (id == "all-radio")
				return Response::json(listJson(allRadio_));
			const Bouquet *b = findBouquet(id);
			if (!b)
				return Response::error(404, "no-such-bouquet", "Unbekannte Liste: " + id);
			return Response::json(listJson(b->channels));
		});
		ctx.http().add("GET", "/channels/{id}/logo", [this](const Request &r) {
			std::lock_guard<std::mutex> l(m_);
			auto it = channels_.find(r.params.at("id"));
			if (it == channels_.end() || it->second.logo.empty() || access(it->second.logo.c_str(), R_OK) != 0)
				return Response::error(404, "no-logo", "Kein Logo");
			Response res;
			res.file = it->second.logo;
			const std::string &f = it->second.logo;
			std::string ext = f.substr(f.rfind('.') + 1);
			res.contentType = ext == "svg" ? "image/svg+xml" : ext == "jpg" || ext == "jpeg" ? "image/jpeg" : ext == "webp" ? "image/webp" : "image/png";
			return res;
		});
		ctx.http().add("GET", "/channels/{id}", [this](const Request &r) {
			std::lock_guard<std::mutex> l(m_);
			auto it = channels_.find(r.params.at("id"));
			if (it == channels_.end())
				return Response::error(404, "no-such-channel", "Unbekannter Sender");
			return Response::json(channelJson(it->second, it->second.number));
		});
		// the lists from neutrino once more (after a scan there); evo's copy
		// is replaced, favourites stay as far as their channels are left
		ctx.http().add("POST", "/channels/import", [this](const Request &) {
			std::string err;
			if (!importLists(err) || !load(err))
				return Response::error(500, "import-failed", err);
			Json::Value j;
			{
				std::lock_guard<std::mutex> l(m_);
				j["channels"] = (Json::UInt64)channels_.size();
				j["bouquets"] = (Json::UInt64)bouquets_.size();
			}
			ctx_->log().info("Senderlisten neu aus " + importDir_ + ": " + j["channels"].asString() + " Sender");
			ctx_->events().publish("channels", j);
			return Response::json(j);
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
			Json::Value s = ctx_->settings().load();
			s["favorites"] = Json::Value(Json::arrayValue);
			for (const auto &id : ids)
				s["favorites"].append(id);
			ctx_->settings().save(s);
			return Response::noContent();
		});
	}

	evo::Context *ctx_ = nullptr;
	std::string dir_, importDir_;
	mutable std::mutex m_;
	// what the lists show: the DVB ones (from the files) and external_
	std::map<std::string, Channel> channels_;
	std::vector<Bouquet> bouquets_, srcBouquets_;
	std::vector<std::string> allTv_, allRadio_, favorites_;
	std::map<std::string, Channel> dvbChannels_;
	std::vector<Bouquet> dvbBouquets_;
	std::vector<std::string> dvbTv_, dvbRadio_;
	std::map<std::string, std::pair<std::vector<Channel>, std::vector<evo::services::ExternalBouquet>>> external_;
};

} // namespace

EVO_MODULE(ChannelsModule)
