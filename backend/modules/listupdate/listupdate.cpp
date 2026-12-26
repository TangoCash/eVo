// The listupdate module: ready-made channel lists per satellite from the
// net, what neutrino's plugin "Settings Updater" loads
// (github.com/horsti58/lua-data: services.xml and bouquets.xml per orbital
// position, provider lists only). The chosen positions are fetched, put
// together to a pair of zapit files in /tmp and handed to the channels
// module (ChannelList::applyLists), which adds them to evo's lists or
// replaces those positions' channels. Its satellites.xml is not used: evo
// has its own.
//
// Nothing is installed by itself. The repository is looked at when the
// settings are opened (GET /listupdate, at most once an hour); a position's
// version is the hash of its files, so an update shows per position.
//
// Settings (listupdate.json): positions [id] (missing: the satellites evo
// has channels of), mode "merge" | "replace", installed {id: {version, at,
// date}}.
#include "module.h"
#include "lists.h"

#include "fetch.h"
#include "evo/services/channels.h"

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <unistd.h>

namespace {

using evo::Request;
using evo::Response;
using evo::lists::Region;

const char SOURCE[] = "horsti58/lua-data";
const char TREE_URL[] = "https://api.github.com/repos/horsti58/lua-data/git/trees/master?recursive=1";
const char RAW_URL[] = "https://raw.githubusercontent.com/horsti58/lua-data/master/";
constexpr int64_t CHECK_EVERY = 3600, RETRY = 60, FRESH = 300;

int64_t now() { return (int64_t)time(nullptr); }

bool writeFile(const std::string &path, const std::string &data)
{
	FILE *f = fopen(path.c_str(), "wb");
	bool ok = f && fwrite(data.data(), 1, data.size(), f) == data.size();
	if (f)
		ok = fclose(f) == 0 && ok;
	return ok;
}

class ListUpdateModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "listupdate";
		i.title = "Senderlisten aus dem Internet";
		i.version = "1.0";
		i.depends = {"channels"};
		i.features = {"list-update"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		channels_ = ctx.services().get<evo::services::ChannelList>("channels");
		if (!channels_)
			return false;
		settings_ = ctx.settings().load();
		if (!settings_.isObject())
			settings_ = Json::Value(Json::objectValue);
		running_ = true;
		worker_ = std::thread([this] { work(); });
		routes(ctx);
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
	}

private:
	/* ---------------------------------------------------------- settings */

	/** m_ held */
	std::string mode() const { return settings_.get("mode", "merge").asString() == "replace" ? "replace" : "merge"; }

	/** m_ held: the chosen positions; before the first choice those evo has
	 *  channels of */
	std::set<std::string> chosen() const
	{
		std::set<std::string> r;
		if (settings_["positions"].isArray()) {
			for (const auto &p : settings_["positions"])
				if (p.isString())
					r.insert(p.asString());
			return r;
		}
		std::set<int> have;
		for (const auto &t : channels_->transponders())
			if (t.tp.isSat())
				have.insert(t.tp.orbitalPosition);
		for (const auto &g : online_)
			if (g.sat && have.count(g.position))
				r.insert(g.id);
		return r;
	}

	Json::Value status()
	{
		std::lock_guard<std::mutex> l(m_);
		const Json::Value &s = settings_;
		Json::Value j;
		j["source"] = SOURCE;
		j["mode"] = mode();
		j["checked"] = (Json::Int64)checked_;
		j["busy"] = install_ ? "install" : busy_;
		if (!date_.empty())
			j["date"] = date_;
		if (!error_.empty())
			j["error"] = error_;
		if (!result_.isNull())
			j["result"] = result_;
		j["positions"] = Json::Value(Json::arrayValue);
		const auto want = chosen();
		for (const auto &g : online_) {
			Json::Value p;
			p["id"] = g.id;
			if (g.sat)
				p["position"] = g.position;
			p["selected"] = want.count(g.id) > 0;
			const Json::Value &in = s["installed"][g.id];
			if (in.isObject()) {
				p["installed"] = in["at"];
				p["date"] = in["date"];
			}
			p["update"] = in.isObject() && in["version"].asString() != g.version;
			j["positions"].append(p);
		}
		return j;
	}

	void changed() { ctx_->events().publish("listupdate", Json::Value(Json::objectValue)); }

	/* ------------------------------------------------------------ worker */

	void work()
	{
		std::unique_lock<std::mutex> l(m_);
		while (running_) {
			if (!check_ && !install_) {
				cv_.wait(l);
				continue;
			}
			const bool install = install_;
			check_ = false;
			busy_ = install ? "install" : "check";
			l.unlock();
			changed();
			std::string err;
			Json::Value result;
			const bool ok = install ? runInstall(result, err) : runCheck(err);
			if (!ok)
				ctx_->log().warn(err);
			l.lock();
			error_ = ok ? "" : err;
			if (install) {
				install_ = false;
				result_ = result;
			}
			busy_.clear();
			l.unlock();
			changed();
			l.lock();
		}
	}

	/** what the repository has */
	bool runCheck(std::string &err)
	{
		{
			std::lock_guard<std::mutex> l(m_);
			tried_ = now();
		}
		evo::net::FetchOptions o;
		o.maxBytes = 4u << 20;
		std::string body, start, e;
		if (!evo::net::fetch(TREE_URL, body, e, o)) {
			err = "Senderlisten nicht erreichbar: " + e;
			return false;
		}
		Json::Value tree;
		std::string perr;
		std::unique_ptr<Json::CharReader> rd(Json::CharReaderBuilder().newCharReader());
		if (!rd->parse(body.data(), body.data() + body.size(), &tree, &perr)) {
			err = "Senderlisten: unerwartete Antwort";
			return false;
		}
		auto regions = evo::lists::regions(tree);
		if (regions.empty()) {
			err = "Keine Senderlisten gefunden";
			return false;
		}
		// only for the date shown
		evo::net::fetch(std::string(RAW_URL) + "start/services.xml", start, e, o);
		std::lock_guard<std::mutex> l(m_);
		online_ = std::move(regions);
		date_ = evo::lists::createdDate(start);
		checked_ = now();
		return true;
	}

	bool runInstall(Json::Value &result, std::string &err)
	{
		bool fresh;
		{
			std::lock_guard<std::mutex> l(m_);
			fresh = now() - checked_ < FRESH && now() >= checked_;
		}
		if (!fresh && !runCheck(err))
			return false;
		std::vector<Region> want;
		std::string how, date;
		{
			std::lock_guard<std::mutex> l(m_);
			const auto ids = chosen();
			for (const auto &g : online_)
				if (ids.count(g.id))
					want.push_back(g);
			how = mode();
			date = date_;
		}
		if (want.empty()) {
			err = "Kein Satellit ausgewählt";
			return false;
		}
		std::vector<std::string> urls;
		for (const auto &g : want)
			for (const char *f : {"/services.xml", "/bouquets.xml"})
				urls.push_back(RAW_URL + evo::net::urlEncode(g.id) + f);
		std::vector<std::string> bodies(urls.size());
		size_t got = 0;
		std::string fail;
		evo::net::FetchOptions o;
		o.maxBytes = 8u << 20;
		evo::net::fetchMany(urls, 4, o, [&](size_t i, bool fine, std::string &body, const std::string &e) {
			if (fine) {
				bodies[i] = std::move(body);
				got++;
			} else
				fail = e;
		}, [this] {
			std::lock_guard<std::mutex> l(m_);
			return running_;
		});
		if (got != urls.size()) { // all or nothing
			err = "Senderlisten nicht geladen: " + (fail.empty() ? std::string("abgebrochen") : fail);
			return false;
		}
		std::vector<std::string> services, bouquets;
		for (size_t i = 0; i < want.size(); i++) {
			services.push_back(std::move(bodies[2 * i]));
			bouquets.push_back(std::move(bodies[2 * i + 1]));
		}
		char dir[] = "/tmp/evo-lists-XXXXXX";
		if (!mkdtemp(dir)) {
			err = "Kein Verzeichnis in /tmp";
			return false;
		}
		const std::string d = dir;
		evo::services::ScanResult r;
		bool ok = writeFile(d + "/services.xml", evo::lists::document(services)) && writeFile(d + "/bouquets.xml", evo::lists::document(bouquets));
		if (!ok)
			err = "Kein Platz in /tmp";
		else
			ok = channels_->applyLists(d, how == "replace", r, err);
		unlink((d + "/services.xml").c_str());
		unlink((d + "/bouquets.xml").c_str());
		rmdir(dir);
		if (!ok)
			return false;
		result["added"] = r.added;
		result["updated"] = r.updated;
		result["removed"] = r.removed;
		result["listsAdded"] = r.listsAdded;
		std::lock_guard<std::mutex> l(m_);
		for (const auto &g : want) {
			Json::Value in;
			in["version"] = g.version;
			in["at"] = (Json::Int64)now();
			in["date"] = date;
			settings_["installed"][g.id] = in;
		}
		ctx_->settings().save(settings_);
		return true;
	}

	/* ------------------------------------------------------------ routes */

	void routes(evo::Context &ctx)
	{
		auto &h = ctx.http();
		h.add("GET", "/listupdate", [this](const Request &) {
			{
				std::lock_guard<std::mutex> l(m_);
				const int64_t t = now();
				if (busy_.empty() && !install_ && (t - checked_ > CHECK_EVERY || t < checked_) && (t - tried_ > RETRY || t < tried_)) {
					check_ = true;
					busy_ = "check";
					cv_.notify_all();
				}
			}
			return Response::json(status());
		});
		h.add("PUT", "/listupdate", [this](const Request &r) {
			{
				std::lock_guard<std::mutex> l(m_);
				Json::Value s = settings_;
				if (r.body.isMember("positions")) {
					if (!r.body["positions"].isArray() || r.body["positions"].size() > 100)
						return Response::error(400, "bad-value", "positions: Liste von Kennungen");
					s["positions"] = Json::Value(Json::arrayValue);
					for (const auto &p : r.body["positions"]) {
						if (!p.isString() || !evo::lists::validId(p.asString()))
							return Response::error(400, "bad-value", "positions: Liste von Kennungen");
						s["positions"].append(p);
					}
				}
				if (r.body.isMember("mode")) {
					const std::string m = r.body["mode"].isString() ? r.body["mode"].asString() : "";
					if (m != "merge" && m != "replace")
						return Response::error(400, "bad-value", "mode: merge oder replace");
					s["mode"] = m;
				}
				settings_ = s;
				ctx_->settings().save(settings_);
			}
			changed();
			return Response::json(status());
		});
		h.add("POST", "/listupdate/check", [this](const Request &) {
			{
				std::lock_guard<std::mutex> l(m_);
				if (busy_.empty() && !install_) {
					check_ = true;
					busy_ = "check";
					cv_.notify_all();
				}
			}
			return Response::json(status());
		});
		h.add("POST", "/listupdate/install", [this](const Request &) {
			{
				std::lock_guard<std::mutex> l(m_);
				if (install_)
					return Response::error(409, "busy", "Die Senderlisten werden gerade geladen");
				if (!online_.empty() && chosen().empty())
					return Response::error(400, "nothing-chosen", "Kein Satellit ausgewählt");
				install_ = true;
				result_ = Json::Value();
				error_.clear();
				cv_.notify_all();
			}
			return Response::json(status());
		});
	}

	evo::Context *ctx_ = nullptr;
	evo::services::ChannelList *channels_ = nullptr;
	std::mutex m_; // everything below
	std::condition_variable cv_;
	std::thread worker_;
	bool running_ = false, check_ = false, install_ = false;
	Json::Value settings_, result_;
	std::vector<Region> online_;
	std::string date_, error_, busy_;
	int64_t checked_ = 0, tried_ = 0;
};

} // namespace

EVO_MODULE(ListUpdateModule)
