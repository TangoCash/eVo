// The iptv module: M3U/M3U8 playlists (an address or a file on the box) as
// channels of source "iptv". Each playlist's groups become lists in the
// channels module (ChannelList::setExternal), so live TV zaps them like DVB
// channels; the dvb module hands their address to the player module
// (libeplayer3: HTTP, HLS, DASH).
//
// /var/tuxbox/evo/iptv/: playlists.json (the playlists), <id>.m3u (the
// last copy of each, read at start without the network), logos/ (tvg-logo
// images, fetched after an update). Updates run on a worker thread:
// on request, at start ("start") or once a day ("daily"); event
// "playlist" {playlist} when one starts and ends.
//
// The programme guide of the playlists (url-tvg of the M3U, or the epgUrl
// set for a playlist): event "iptv-epg" {sources: [{url, channels: [{id,
// tvgId, name}]}]} whenever the channels change and when the epg module
// asks ("iptv-epg-request"); the epg module loads the XMLTV.
//
// API: GET/POST /iptv/playlists, PUT/DELETE /iptv/playlists/{id},
// POST /iptv/playlists/{id}/refresh, GET /iptv/playlists/{id}/channels.
#include "module.h"
#include "m3u.h"
#include "evo/services/channels.h"
#include "evo/services/logos.h"
#include "storage.h"

#include "fetch.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace {

using evo::Request;
using evo::Response;
using evo::services::Channel;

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

std::string readFile(const std::string &path)
{
	std::ifstream f(path, std::ios::binary);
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

/** GET `url` into `out`; false + reason */
bool fetch(const std::string &url, std::string &out, std::string &err, long timeout = 60)
{
	evo::net::FetchOptions o;
	o.timeoutSeconds = timeout;
	return evo::net::fetch(url, out, err, o);
}

struct Pl {
	std::string id, name, kind = "url", location, epgUrl, autoUpdate = "off";
	int64_t updated = 0;
	std::string status = "ok", error;
	// from the last parse
	std::vector<Channel> channels;
	std::vector<std::string> groups;
	std::string m3uEpgUrl;

	Json::Value toJson() const
	{
		Json::Value j;
		j["id"] = id;
		j["name"] = name;
		j["kind"] = kind;
		j["location"] = location;
		std::string epg = epgUrl.empty() ? m3uEpgUrl : epgUrl;
		if (!epg.empty())
			j["epgUrl"] = epg;
		j["autoUpdate"] = autoUpdate;
		if (updated)
			j["updated"] = (Json::Int64)updated;
		j["channelCount"] = (Json::UInt)channels.size();
		j["groups"] = Json::arrayValue;
		for (const auto &g : groups)
			j["groups"].append(g);
		j["status"] = status;
		if (!error.empty())
			j["error"] = error;
		return j;
	}
	Json::Value stored() const
	{
		Json::Value j;
		j["id"] = id;
		j["name"] = name;
		j["kind"] = kind;
		j["location"] = location;
		j["epgUrl"] = epgUrl;
		j["autoUpdate"] = autoUpdate;
		j["updated"] = (Json::Int64)updated;
		j["error"] = error;
		return j;
	}
};

class IptvModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "iptv";
		i.title = "IPTV (M3U-Playlists)";
		i.version = "0.1";
		i.depends = {"player", "channels"};
		i.uses = {"dvb", "logos"};
		i.features = {"iptv"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		channels_ = ctx.services().get<evo::services::ChannelList>("channels");
		if (!channels_)
			return false;
		dir_ = ctx.dataDir();
		logos_ = ctx.services().get<evo::services::Logos>("logos");
		logoDir_ = logos_ ? logos_->dir("iptv") : dir_ + "/logos";
		evo::storage::mkdirs(logoDir_);
		if (logos_)
			evo::storage::adopt(dir_ + "/logos", logoDir_);
		load();
		// what was there last time, at once (no network needed)
		for (auto &p : pls_) {
			std::string text = readFile(dir_ + "/" + p.id + ".m3u");
			if (!text.empty())
				apply(p, text);
		}
		epgAsk_ = ctx.events().subscribe("iptv-epg-request", [this](const Json::Value &) { publishEpg(); });
		if (logos_)
			logoMove_ = ctx.events().subscribe("logos-dir", [this](const Json::Value &) { logosMoved(); });
		publishChannels();
		routes(ctx.http());
		running_ = true;
		for (auto &p : pls_)
			if (p.autoUpdate == "start" || p.channels.empty() || (p.autoUpdate == "daily" && now() - p.updated > 86400))
				queue_.push_back(p.id);
		worker_ = std::thread([this] { run(); });
		size_t n = 0;
		for (auto &p : pls_)
			n += p.channels.size();
		ctx.log().info(std::to_string(pls_.size()) + " Playlists, " + std::to_string(n) + " Sender");
		return true;
	}

	void stop() override
	{
		{
			std::lock_guard<std::mutex> l(m_);
			running_ = false;
		}
		cv_.notify_all();
		if (worker_.joinable())
			worker_.join();
		ctx_->events().unsubscribe(epgAsk_);
		if (logos_)
			ctx_->events().unsubscribe(logoMove_);
	}

private:
	/* ---------------------------------------------------------- storage */

	void load()
	{
		Json::Value j;
		Json::CharReaderBuilder b;
		std::string err;
		std::ifstream f(dir_ + "/playlists.json");
		if (!f || !Json::parseFromStream(b, f, &j, &err))
			return;
		for (const auto &x : j) {
			Pl p;
			p.id = x.get("id", "").asString();
			p.name = x.get("name", "").asString();
			p.kind = x.get("kind", "url").asString();
			p.location = x.get("location", "").asString();
			p.epgUrl = x.get("epgUrl", "").asString();
			p.autoUpdate = x.get("autoUpdate", "off").asString();
			p.updated = x.get("updated", 0).asInt64();
			p.error = x.get("error", "").asString();
			p.status = p.error.empty() ? "ok" : "error";
			if (!p.id.empty())
				pls_.push_back(p);
		}
	}

	// m_ held
	void saveLocked()
	{
		Json::Value a(Json::arrayValue);
		for (const auto &p : pls_)
			a.append(p.stored());
		Json::StreamWriterBuilder w;
		w["indentation"] = "\t";
		writeFile(dir_ + "/playlists.json", Json::writeString(w, a));
	}

	Pl *find(const std::string &id)
	{
		for (auto &p : pls_)
			if (p.id == id)
				return &p;
		return nullptr;
	}

	/* ----------------------------------------------------------- import */

	std::string logoPath(const std::string &url) const
	{
		std::string ext = "png";
		auto q = url.find('?');
		std::string u = url.substr(0, q);
		auto dot = u.rfind('.');
		if (dot != std::string::npos && u.size() - dot <= 5) {
			std::string e = u.substr(dot + 1);
			std::transform(e.begin(), e.end(), e.begin(), ::tolower);
			if (e == "jpg" || e == "jpeg" || e == "svg" || e == "webp" || e == "gif")
				ext = e;
		}
		return logoDir_ + "/" + fnv(url) + "." + ext;
	}

	/** the logo directory is another one: the channels name their files anew */
	void logosMoved()
	{
		const std::string d = logos_->dir("iptv");
		{
			std::lock_guard<std::mutex> l(m_);
			logoDir_ = d;
			for (auto &p : pls_) {
				const std::string text = readFile(dir_ + "/" + p.id + ".m3u");
				if (!text.empty())
					apply(p, text);
			}
		}
		publishChannels();
	}

	/** a playlist's text → its channels (m_ held or before the worker runs) */
	bool apply(Pl &p, const std::string &text)
	{
		evo::iptv::Playlist m;
		if (!evo::iptv::parse(text, m))
			return false;
		p.m3uEpgUrl = m.epgUrl;
		p.channels.clear();
		p.groups.clear();
		std::set<std::string> ids, groups;
		for (const auto &e : m.entries) {
			Channel c;
			c.source = "iptv";
			c.name = e.name;
			c.url = e.url;
			c.headers = e.headers;
			c.group = e.group;
			c.tvgId = e.tvgId;
			c.radio = e.radio;
			c.playlistId = p.id;
			c.number = (int)p.channels.size() + 1; // its place in the playlist
			// stable while the playlist keeps the channel's tvg-id or name
			std::string key = p.id + "|" + (e.tvgId.empty() ? e.name : e.tvgId);
			c.id = "iptv-" + fnv(key).substr(0, 12);
			for (int n = 2; ids.count(c.id); n++)
				c.id = "iptv-" + fnv(key + "#" + std::to_string(n)).substr(0, 12);
			ids.insert(c.id);
			if (!e.logo.empty()) {
				std::string lp = logoPath(e.logo);
				if (access(lp.c_str(), R_OK) == 0)
					c.logo = lp;
			}
			if (!c.group.empty() && groups.insert(c.group).second)
				p.groups.push_back(c.group);
			p.channels.push_back(c);
		}
		return true;
	}

	/** every playlist's channels and groups to the channels module */
	void publishChannels()
	{
		std::vector<Channel> all;
		std::vector<evo::services::ExternalBouquet> bqs;
		{
			std::lock_guard<std::mutex> l(m_);
			for (const auto &p : pls_) {
				std::map<std::string, evo::services::ExternalBouquet> byGroup;
				std::vector<std::string> order;
				for (const auto &c : p.channels) {
					all.push_back(c);
					std::string g = c.group.empty() ? p.name : c.group;
					std::string key = g + (c.radio ? "#r" : "#t");
					if (!byGroup.count(key)) {
						auto &b = byGroup[key];
						b.id = "iptv-" + p.id + "-" + fnv(key).substr(0, 8);
						b.name = pls_.size() > 1 && !c.group.empty() ? p.name + ": " + g : g;
						b.radio = c.radio;
						order.push_back(key);
					}
					byGroup[key].channels.push_back(c.id);
				}
				for (const auto &k : order)
					bqs.push_back(byGroup[k]);
			}
		}
		channels_->setExternal("iptv", all, bqs);
		publishEpg();
	}

	/** the playlists' XMLTV addresses and their channels, for the epg module */
	void publishEpg()
	{
		Json::Value e;
		e["sources"] = Json::arrayValue;
		{
			std::lock_guard<std::mutex> l(m_);
			for (const auto &p : pls_) {
				std::string urls = p.epgUrl.empty() ? p.m3uEpgUrl : p.epgUrl;
				if (urls.empty() || p.channels.empty())
					continue;
				Json::Value chans(Json::arrayValue);
				for (const auto &c : p.channels) {
					Json::Value x;
					x["id"] = c.id;
					x["tvgId"] = c.tvgId;
					x["name"] = c.name;
					chans.append(x);
				}
				// url-tvg may name several, comma-separated
				std::stringstream ss(urls);
				for (std::string u; std::getline(ss, u, ',');) {
					u.erase(0, u.find_first_not_of(" \t"));
					u.erase(u.find_last_not_of(" \t") + 1);
					if (u.empty())
						continue;
					Json::Value src;
					src["url"] = u;
					src["playlist"] = p.id;
					src["channels"] = chans;
					e["sources"].append(src);
				}
			}
		}
		ctx_->events().publish("iptv-epg", e);
	}

	void publishPlaylist(const std::string &id)
	{
		Json::Value e;
		{
			std::lock_guard<std::mutex> l(m_);
			Pl *p = find(id);
			if (!p)
				return;
			e["playlist"] = p->toJson();
		}
		ctx_->events().publish("playlist", e);
	}

	/** downloads (or reads) and imports one playlist */
	void refresh(const std::string &id)
	{
		std::string kind, location, name;
		{
			std::lock_guard<std::mutex> l(m_);
			Pl *p = find(id);
			if (!p)
				return;
			p->status = "updating";
			p->error.clear();
			kind = p->kind;
			location = p->location;
			name = p->name;
		}
		publishPlaylist(id);
		std::string text, err;
		bool ok;
		if (kind == "file") {
			text = readFile(location);
			ok = !text.empty();
			if (!ok)
				err = access(location.c_str(), R_OK) == 0 ? "Datei ist leer" : "Datei nicht gefunden";
		} else
			ok = fetch(location, text, err);
		std::vector<std::string> logos;
		{
			std::lock_guard<std::mutex> l(m_);
			Pl *p = find(id);
			if (!p)
				return;
			if (ok && !apply(*p, text)) {
				ok = false;
				err = "Keine M3U-Playlist";
			}
			if (ok) {
				writeFile(dir_ + "/" + id + ".m3u", text);
				p->updated = now();
				p->status = "ok";
				p->error.clear();
			} else {
				p->status = "error";
				p->error = err;
			}
			saveLocked();
		}
		if (ok) {
			ctx_->log().info("Playlist " + name + ": aktualisiert");
			publishChannels();
		} else
			ctx_->log().warn("Playlist " + name + ": " + err);
		publishPlaylist(id);
		if (ok)
			fetchLogos(id, text);
	}

	/** the tvg-logo images not here yet (after an update, in the worker) */
	void fetchLogos(const std::string &id, const std::string &text)
	{
		evo::iptv::Playlist m;
		evo::iptv::parse(text, m);
		int got = 0;
		for (const auto &e : m.entries) {
			if (!running_ || got >= 3000)
				break;
			if (e.logo.empty() || e.logo.rfind("http", 0) != 0)
				continue;
			std::string lp;
			{
				std::lock_guard<std::mutex> l(m_);
				lp = logoPath(e.logo);
			}
			if (access(lp.c_str(), F_OK) == 0)
				continue;
			// failed before: again after a week
			struct stat st;
			if (stat((lp + ".none").c_str(), &st) == 0 && now() - st.st_mtime < 7 * 86400)
				continue;
			std::string data, err;
			if (fetch(e.logo, data, err, 10) && data.size() > 64 && data.size() < (2u << 20)) {
				writeFile(lp, data);
				unlink((lp + ".none").c_str());
				got++;
			} else
				writeFile(lp + ".none", ""); // tried; not again on every update
		}
		if (!got)
			return;
		{
			std::lock_guard<std::mutex> l(m_);
			Pl *p = find(id);
			if (p)
				apply(*p, readFile(dir_ + "/" + id + ".m3u"));
		}
		publishChannels();
		ctx_->log().info(std::to_string(got) + " Senderlogos geladen");
	}

	/* ----------------------------------------------------------- worker */

	void run()
	{
		std::unique_lock<std::mutex> l(m_);
		auto nextDaily = std::chrono::steady_clock::now() + std::chrono::minutes(10);
		while (running_) {
			if (queue_.empty())
				cv_.wait_for(l, std::chrono::seconds(30));
			if (!running_)
				break;
			if (std::chrono::steady_clock::now() >= nextDaily) {
				nextDaily = std::chrono::steady_clock::now() + std::chrono::minutes(10);
				for (auto &p : pls_)
					if (p.autoUpdate == "daily" && now() - p.updated > 86400 && p.status != "updating" &&
					    std::find(queue_.begin(), queue_.end(), p.id) == queue_.end())
						queue_.push_back(p.id);
			}
			if (queue_.empty())
				continue;
			std::string id = queue_.front();
			queue_.pop_front();
			l.unlock();
			refresh(id);
			l.lock();
		}
	}

	void enqueue(const std::string &id)
	{
		{
			std::lock_guard<std::mutex> l(m_);
			if (std::find(queue_.begin(), queue_.end(), id) == queue_.end())
				queue_.push_back(id);
			Pl *p = find(id);
			if (p)
				p->status = "updating";
		}
		cv_.notify_all();
	}

	/* ----------------------------------------------------------- routes */

	static bool validInput(const Json::Value &b, std::string &err)
	{
		std::string kind = b.get("kind", "url").asString(), loc = b.get("location", "").asString();
		std::string au = b.get("autoUpdate", "off").asString();
		if (kind != "url" && kind != "file")
			err = "kind: url oder file";
		else if (loc.empty())
			err = "Adresse oder Pfad fehlt";
		else if (kind == "url" && loc.rfind("http://", 0) != 0 && loc.rfind("https://", 0) != 0)
			err = "Die Adresse muss mit http:// oder https:// beginnen";
		else if (kind == "file" && loc[0] != '/')
			err = "Der Pfad muss absolut sein";
		else if (au != "off" && au != "start" && au != "daily")
			err = "autoUpdate: off, start oder daily";
		return err.empty();
	}

	Json::Value channelJson(const Channel &c, int number)
	{
		Json::Value j;
		j["id"] = c.id;
		j["number"] = number;
		j["name"] = c.name;
		j["source"] = "iptv";
		j["radio"] = c.radio;
		j["url"] = c.url;
		j["playlistId"] = c.playlistId;
		if (!c.group.empty()) j["group"] = c.group;
		if (!c.tvgId.empty()) j["tvgId"] = c.tvgId;
		if (!c.logo.empty()) j["logo"] = c.logo;
		return j;
	}

	void routes(evo::Router &h)
	{
		h.add("GET", "/iptv/playlists", [this](const Request &) {
			std::lock_guard<std::mutex> l(m_);
			Json::Value a(Json::arrayValue);
			for (const auto &p : pls_)
				a.append(p.toJson());
			return Response::json(a);
		});
		h.add("POST", "/iptv/playlists", [this](const Request &r) {
			std::string err;
			if (!validInput(r.body, err))
				return Response::error(400, "bad-playlist", err);
			Pl p;
			p.kind = r.body.get("kind", "url").asString();
			p.location = r.body["location"].asString();
			p.name = r.body.get("name", "").asString();
			if (p.name.empty())
				p.name = p.location.substr(p.location.rfind('/') + 1);
			p.epgUrl = r.body.get("epgUrl", "").asString();
			p.autoUpdate = r.body.get("autoUpdate", "off").asString();
			p.id = fnv(p.location + std::to_string(now())).substr(0, 8);
			p.status = "updating";
			Json::Value out;
			{
				std::lock_guard<std::mutex> l(m_);
				pls_.push_back(p);
				saveLocked();
				out = p.toJson();
			}
			enqueue(p.id);
			return Response::json(out);
		});
		h.add("PUT", "/iptv/playlists/{id}", [this](const Request &r) {
			std::string err;
			if (!validInput(r.body, err))
				return Response::error(400, "bad-playlist", err);
			bool reload = false;
			std::string id = r.params.at("id");
			Json::Value out;
			{
				std::lock_guard<std::mutex> l(m_);
				Pl *p = find(id);
				if (!p)
					return Response::error(404, "unknown-playlist", "Unbekannte Playlist");
				std::string kind = r.body.get("kind", p->kind).asString(), loc = r.body.get("location", p->location).asString();
				reload = kind != p->kind || loc != p->location;
				p->kind = kind;
				p->location = loc;
				p->name = r.body.get("name", p->name).asString();
				p->epgUrl = r.body.get("epgUrl", "").asString();
				p->autoUpdate = r.body.get("autoUpdate", p->autoUpdate).asString();
				saveLocked();
				out = p->toJson();
			}
			if (reload)
				enqueue(id);
			else
				publishChannels(); // the name may be in the lists' names
			return Response::json(out);
		});
		h.add("DELETE", "/iptv/playlists/{id}", [this](const Request &r) {
			std::string id = r.params.at("id");
			{
				std::lock_guard<std::mutex> l(m_);
				auto it = std::find_if(pls_.begin(), pls_.end(), [&](const Pl &p) { return p.id == id; });
				if (it == pls_.end())
					return Response::error(404, "unknown-playlist", "Unbekannte Playlist");
				pls_.erase(it);
				saveLocked();
			}
			unlink((dir_ + "/" + id + ".m3u").c_str());
			publishChannels();
			return Response::noContent();
		});
		h.add("POST", "/iptv/playlists/{id}/refresh", [this](const Request &r) {
			std::string id = r.params.at("id");
			{
				std::lock_guard<std::mutex> l(m_);
				if (!find(id))
					return Response::error(404, "unknown-playlist", "Unbekannte Playlist");
			}
			enqueue(id);
			std::lock_guard<std::mutex> l(m_);
			return Response::json(find(id)->toJson());
		});
		h.add("GET", "/iptv/playlists/{id}/channels", [this](const Request &r) {
			std::lock_guard<std::mutex> l(m_);
			Pl *p = find(r.params.at("id"));
			if (!p)
				return Response::error(404, "unknown-playlist", "Unbekannte Playlist");
			Json::Value a(Json::arrayValue);
			int n = 1;
			for (const auto &c : p->channels)
				a.append(channelJson(c, n++));
			return Response::json(a);
		});
	}

	evo::Context *ctx_ = nullptr;
	evo::services::ChannelList *channels_ = nullptr;
	std::string dir_, logoDir_;
	std::mutex m_;
	std::vector<Pl> pls_;
	std::deque<std::string> queue_;
	std::condition_variable cv_;
	std::atomic<bool> running_{false};
	std::thread worker_;
	evo::services::Logos *logos_ = nullptr; // optional
	evo::Events::Token epgAsk_ = 0, logoMove_ = 0;
};

} // namespace

EVO_MODULE(IptvModule)
