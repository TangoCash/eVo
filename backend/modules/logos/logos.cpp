// The logos module: channel logos, found as neutrino finds them (names.h)
// in these directories, in this order:
//   evo's own (logos put there win): /var/tuxbox/evo/logos/, or
//                                          logos/ of the storage module; the
//                                          iptv and waiputv modules keep
//                                          theirs in its iptv/ and waiputv/
//   the directories of logos.json "dirs"   neutrino's logo_hdd_dir, taken
//                                          from neutrino.conf when evo has
//                                          none and on POST /logos/import
//   /usr/share/evo/logos                   the image's, where evo runs alone
//   /var/tuxbox/icons/logo, /usr/share/tuxbox/neutrino/icons/logo
//                                          neutrino's, read where they are
// The directories are listed once (a name lookup in memory, no file access
// per channel) and listed again when their time changes (checked at most
// every 10 s) or on POST /logos/rescan. Offers service "logos"; the
// channels module puts the file into its channels ("logo") and sends it on
// GET /channels/{id}/logo.
//
// API: GET /logos {dirs: [{path, kind own|user|image|neutrino, files}], logos},
// POST /logos/rescan, POST /logos/import {mode: overwrite|merge}; after
// both event "logos" (as GET /logos).
#include "module.h"
#include "evo/services/logos.h"
#include "evo/services/storage.h"
#include "names.h"
#include "neutrino.h"
#include "storage.h"

#include <chrono>
#include <dirent.h>
#include <map>
#include <mutex>
#include <set>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

using evo::Request;
using evo::Response;
using Clock = std::chrono::steady_clock;

const char *const kImageDir = "/usr/share/evo/logos";
const char *const kNeutrinoDirs[] = {"/var/tuxbox/icons/logo", "/usr/share/tuxbox/neutrino/icons/logo"};

class LogosModule : public evo::Module, public evo::services::Logos, public evo::services::StorageUser {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "logos";
		i.title = "Senderlogos";
		i.version = "0.1";
		i.uses = {"storage"};
		i.features = {"channel-logos"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		storage_ = ctx.services().get<evo::services::Storage>("storage");
		own_ = storage_ ? storage_->join("logos", "Senderlogos", ctx.dataDir(), this) : ctx.dataDir();
		evo::storage::mkdirs(own_);
		Json::Value s = ctx.settings().load();
		if (!s.isObject() || !s.isMember("imported")) {
			Json::Value r = importNeutrino("merge");
			ctx.log().info("Logo-Verzeichnis aus neutrino.conf: " + (r["dir"].asString().empty() ? std::string("keins") : r["dir"].asString()));
		}
		{
			std::lock_guard<std::mutex> l(m_);
			setDirs();
		}
		ctx.services().provide<evo::services::Logos>("logos", this);
		routes(ctx.http());
		return true;
	}

	void stop() override
	{
		if (storage_)
			storage_->leave("logos");
		ctx_ = nullptr;
	}

	/* Logos */
	std::string find(const evo::services::Channel &c) override
	{
		std::lock_guard<std::mutex> l(m_);
		checkDirs();
		auto hit = cache_.find(c.id);
		if (hit != cache_.end())
			return hit->second;
		evo::logos::Key k;
		k.name = c.name;
		k.dvb = c.source != "iptv" && c.sid;
		k.sid = c.sid;
		k.tsid = c.tp.tsid;
		k.onid = c.tp.onid;
		k.serviceType = c.serviceType;
		k.sat = c.source == "sat";
		k.position = c.tp.orbitalPosition;
		std::string found;
		auto names = evo::logos::fileNames(k);
		for (size_t t = 0; t < evo::logos::kTypeCount && found.empty(); t++)
			for (size_t n = 0; n < names.size() && found.empty(); n++) {
				std::string f = names[n] + evo::logos::kTypes[t];
				for (const auto &d : dirs_)
					if (d.files.count(f)) {
						found = d.path + "/" + f;
						break;
					}
			}
		cache_[c.id] = found;
		return found;
	}

	std::string dir(const std::string &owner) override
	{
		std::string d;
		{
			std::lock_guard<std::mutex> l(m_);
			d = own_ + "/" + owner;
		}
		evo::storage::mkdirs(d);
		return d;
	}

private:
	struct Dir {
		std::string path, kind;
		time_t mtime = -1;
		std::unordered_set<std::string> files;
	};

	/** own, the settings' and neutrino's, each once; under m_ */
	void setDirs()
	{
		std::vector<std::pair<std::string, std::string>> want = {{own_, "own"}};
		Json::Value s = ctx_->settings().load();
		for (const auto &d : s["dirs"])
			if (d.isString() && !d.asString().empty())
				want.push_back({d.asString(), "user"});
		want.push_back({kImageDir, "image"});
		for (const char *d : kNeutrinoDirs)
			want.push_back({d, "neutrino"});
		std::vector<Dir> dirs;
		std::set<std::string> seen;
		for (auto &w : want) {
			std::string p = w.first;
			while (p.size() > 1 && p.back() == '/')
				p.pop_back();
			if (!seen.insert(p).second)
				continue;
			Dir d;
			d.path = p;
			d.kind = w.second;
			dirs.push_back(std::move(d));
		}
		dirs_ = std::move(dirs);
		checkAt_ = {};
		checkDirs();
	}

	/** lists the directories whose time changed (all with force); under m_.
	 *  Publishes nothing: find() runs under the channels module's lock */
	bool checkDirs(bool force = false)
	{
		auto now = Clock::now();
		if (!force && now < checkAt_)
			return false;
		checkAt_ = now + std::chrono::seconds(10);
		bool changed = false;
		for (auto &d : dirs_) {
			struct stat st;
			time_t mt = stat(d.path.c_str(), &st) == 0 && S_ISDIR(st.st_mode) ? st.st_mtime : 0;
			if (!force && mt == d.mtime)
				continue;
			d.mtime = mt;
			d.files.clear();
			if (DIR *dp = mt ? opendir(d.path.c_str()) : nullptr) {
				while (struct dirent *e = readdir(dp)) {
					std::string n = e->d_name;
					size_t dot = n.rfind('.');
					if (n[0] == '.' || dot == std::string::npos)
						continue;
					std::string ext = n.substr(dot);
					for (size_t t = 0; t < evo::logos::kTypeCount; t++)
						if (ext == evo::logos::kTypes[t])
							d.files.insert(n);
				}
				closedir(dp);
			}
			changed = true;
		}
		if (changed) {
			cache_.clear();
			size_t n = 0;
			for (const auto &d : dirs_)
				n += d.files.size();
			if (ctx_)
				ctx_->log().info(std::to_string(n) + " Logodateien in " + std::to_string(dirs_.size()) + " Verzeichnissen");
		}
		return changed;
	}

	/* StorageUser: evo's logos, those put there and the other modules' */
	std::string storageDir() override
	{
		std::lock_guard<std::mutex> l(m_);
		return own_;
	}

	bool relocate(const std::string &dir, std::string &err) override
	{
		return evo::storage::moveTree(storageDir(), dir, nullptr, [&] {
			{
				std::lock_guard<std::mutex> l(m_);
				own_ = dir;
				setDirs();
			}
			// the modules with logos there name them anew
			ctx_->events().publish("logos-dir", Json::Value(Json::objectValue));
		}, err);
	}

	/** event "logos" {logos} = the number of files (outside m_) */
	void published(const Json::Value &state) { ctx_->events().publish("logos", state); }

	Json::Value stateJson()
	{
		std::lock_guard<std::mutex> l(m_);
		checkDirs();
		Json::Value j;
		j["dirs"] = Json::arrayValue;
		size_t n = 0;
		for (const auto &d : dirs_) {
			Json::Value x;
			x["path"] = d.path;
			x["kind"] = d.kind;
			x["files"] = (Json::UInt64)d.files.size();
			j["dirs"].append(x);
			n += d.files.size();
		}
		j["logos"] = (Json::UInt64)n;
		return j;
	}

	/** neutrino's logo_hdd_dir into the settings' dirs: merge adds it,
	 *  overwrite makes it the only one */
	Json::Value importNeutrino(const std::string &mode)
	{
		auto n = evo::neutrino::readConf();
		Json::Value s = ctx_->settings().load();
		if (!s.isObject())
			s = Json::Value(Json::objectValue);
		std::string dir = n.count("logo_hdd_dir") ? n["logo_hdd_dir"] : "";
		Json::Value dirs = mode == "overwrite" || !s["dirs"].isArray() ? Json::Value(Json::arrayValue) : s["dirs"];
		bool have = false;
		for (const auto &d : dirs)
			have |= d.asString() == dir;
		Json::Value r;
		r["dir"] = dir;
		r["added"] = !dir.empty() && !have;
		if (!dir.empty() && !have)
			dirs.append(dir);
		s["dirs"] = dirs;
		s["imported"] = true;
		ctx_->settings().save(s);
		r["dirs"] = dirs;
		return r;
	}

	void routes(evo::Router &http)
	{
		http.add("GET", "/logos", [this](const Request &) { return Response::json(stateJson()); });
		http.add("POST", "/logos/rescan", [this](const Request &) {
			{
				std::lock_guard<std::mutex> l(m_);
				checkDirs(true);
			}
			Json::Value j = stateJson();
			published(j);
			return Response::json(j);
		});
		http.add("POST", "/logos/import", [this](const Request &r) {
			std::string mode = r.body.get("mode", "").asString();
			if (mode != "overwrite" && mode != "merge")
				return Response::error(400, "bad-mode", "mode: overwrite oder merge");
			Json::Value j = importNeutrino(mode);
			j["mode"] = mode;
			{
				std::lock_guard<std::mutex> l(m_);
				setDirs();
			}
			published(stateJson());
			return Response::json(j);
		});
	}

	evo::Context *ctx_ = nullptr;
	std::string own_;
	evo::services::Storage *storage_ = nullptr; // optional
	std::mutex m_;
	std::vector<Dir> dirs_;
	Clock::time_point checkAt_{};
	std::unordered_map<std::string, std::string> cache_; // channel id → file ("" none)
};

} // namespace

EVO_MODULE(LogosModule)
