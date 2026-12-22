// The storage module: one directory for the bulky files of all modules, set
// once (storage.json "dir", e.g. "/media/sda1/evo"; "" = each in its own
// directory on the box's flash). Modules join with the name of their
// subdirectory (services/storage.h): epg, logos, metadata.
//
// Another directory: every module takes its files along, one after the
// other; when one cannot, those moved go back and the setting stays. A
// medium missing at start: the flash meanwhile, never an empty mount point.
//
// API: GET /settings/storage {dir, available, options: [{path, name}],
// parts: [{name, title, path, size}]}, PUT /settings/storage {dir}; then
// event "storage" (as GET).
#include "module.h"
#include "storage.h"
#include "evo/services/storage.h"

#include <mutex>
#include <vector>

namespace {

using evo::Request;
using evo::Response;

/** evo's directory on a medium, as offered */
const char DISK_DIR[] = "evo";

class StorageModule : public evo::Module, public evo::services::Storage {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "storage";
		i.title = "Speicherort";
		i.version = "0.1";
		i.features = {"storage"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		dir_ = ctx.settings().load().get("dir", "").asString();
		available_ = dir_.empty() || !evo::storage::usable(dir_, "").empty();
		if (!available_)
			ctx.log().warn(dir_ + " nicht eingehängt, solange der interne Speicher");
		ctx.services().provide<evo::services::Storage>("storage", this);
		ctx.http().add("GET", "/settings/storage", [this](const Request &) {
			std::lock_guard<std::mutex> l(m_);
			return Response::json(stateJson());
		});
		ctx.http().add("PUT", "/settings/storage", [this](const Request &r) { return set(r); });
		return true;
	}

	void stop() override {}

	/* Storage */
	std::string join(const std::string &name, const std::string &title, const std::string &flash, evo::services::StorageUser *user) override
	{
		std::lock_guard<std::mutex> l(m_);
		drop(name);
		parts_.push_back({name, title, flash, user});
		return dir_.empty() || !available_ ? flash : dir_ + "/" + name;
	}

	void leave(const std::string &name) override
	{
		std::lock_guard<std::mutex> l(m_);
		drop(name);
	}

private:
	struct Part {
		std::string name, title, flash;
		evo::services::StorageUser *user;
	};

	void drop(const std::string &name)
	{
		for (size_t i = parts_.size(); i-- > 0;)
			if (parts_[i].name == name)
				parts_.erase(parts_.begin() + (long)i);
	}

	Json::Value stateJson()
	{
		Json::Value j;
		j["dir"] = dir_;
		j["available"] = available_;
		j["options"] = evo::storage::options(DISK_DIR);
		j["parts"] = Json::arrayValue;
		for (const auto &p : parts_) {
			Json::Value x;
			x["name"] = p.name;
			x["title"] = p.title;
			x["path"] = p.user->storageDir();
			x["size"] = (Json::Int64)evo::storage::treeSize(x["path"].asString());
			j["parts"].append(x);
		}
		return j;
	}

	Response set(const Request &r)
	{
		std::string dir = r.body["dir"].isString() ? r.body["dir"].asString() : "?";
		while (dir.size() > 1 && dir.back() == '/')
			dir.pop_back();
		if (!dir.empty() && !evo::storage::validDir(dir))
			return Response::error(400, "bad-value", "Ein Verzeichnis unter /media oder /mnt, z. B. /media/sda1/evo");
		if (!dir.empty() && evo::storage::usable(dir, "").empty())
			return Response::error(409, "not-mounted", "Kein Datenträger unter " + dir);
		Json::Value j;
		{
			std::lock_guard<std::mutex> l(m_);
			std::vector<std::pair<Part, std::string>> done; // with where it was
			for (const auto &p : parts_) {
				const std::string was = p.user->storageDir();
				std::string err;
				if (p.user->relocate(dir.empty() ? p.flash : dir + "/" + p.name, err)) {
					done.push_back({p, was});
					continue;
				}
				ctx_->log().warn(p.title + " nicht nach " + dir + " verlegt: " + err);
				for (auto &d : done) {
					std::string e;
					if (!d.first.user->relocate(d.second, e))
						ctx_->log().warn(d.first.title + " nicht zurück nach " + d.second + ": " + e);
				}
				return Response::error(500, "not-moved", p.title + ": " + err);
			}
			dir_ = dir;
			available_ = true;
			Json::Value s = ctx_->settings().load();
			if (!s.isObject())
				s = Json::Value(Json::objectValue);
			s["dir"] = dir_;
			ctx_->settings().save(s);
			j = stateJson();
		}
		ctx_->log().info("Speicherort: " + (dir.empty() ? std::string("interner Speicher") : dir));
		ctx_->events().publish("storage", j);
		return Response::json(j);
	}

	evo::Context *ctx_ = nullptr;
	std::mutex m_; // also through a move
	std::string dir_;
	bool available_ = true;
	std::vector<Part> parts_;
};

} // namespace

EVO_MODULE(StorageModule)
