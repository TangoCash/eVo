#include "core.h"

#include <chrono>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <dirent.h>
#include <dlfcn.h>
#include <fstream>
#include <sstream>
#include <cstring>
#include <thread>
#include <sys/stat.h>
#include <unistd.h>

namespace evo {

/* ---------------------------------------------------------------- Response */

Response Response::json(Json::Value v, int status)
{
	Response r;
	r.status = status;
	r.body = std::move(v);
	return r;
}

Response Response::noContent()
{
	Response r;
	r.status = 204;
	return r;
}

Response Response::error(int status, const std::string &code, const std::string &message)
{
	Json::Value v;
	v["error"] = code;
	v["message"] = message;
	return json(v, status);
}

/* -------------------------------------------------------------- RouteTable */

static std::vector<std::string> split(const std::string &path)
{
	std::vector<std::string> parts;
	std::string cur;
	for (char c : path) {
		if (c == '/') {
			if (!cur.empty())
				parts.push_back(cur);
			cur.clear();
		} else
			cur += c;
	}
	if (!cur.empty())
		parts.push_back(cur);
	return parts;
}

static bool placeholder(const std::string &p) { return p.size() > 2 && p.front() == '{' && p.back() == '}'; }

void RouteTable::add(const std::string &owner, const std::string &method, const std::string &path, Handler h)
{
	std::lock_guard<std::mutex> l(mtx_);
	routes_.push_back({owner, method, split(path), std::move(h)});
	// literal segments win over placeholders: /recordings/active before /recordings/{id}
	std::stable_sort(routes_.begin(), routes_.end(), [](const Route &a, const Route &b) {
		if (a.parts.size() != b.parts.size())
			return a.parts.size() < b.parts.size();
		for (size_t i = 0; i < a.parts.size(); i++) {
			bool pa = placeholder(a.parts[i]), pb = placeholder(b.parts[i]);
			if (pa != pb)
				return !pa;
		}
		return false;
	});
}

void RouteTable::removeOwner(const std::string &owner)
{
	std::lock_guard<std::mutex> l(mtx_);
	routes_.erase(std::remove_if(routes_.begin(), routes_.end(), [&](const Route &r) { return r.owner == owner; }), routes_.end());
}

std::vector<RouteTable::Entry> RouteTable::list() const
{
	std::lock_guard<std::mutex> l(mtx_);
	std::vector<Entry> out;
	for (const auto &r : routes_) {
		std::string p;
		for (const auto &s : r.parts)
			p += "/" + s;
		out.push_back({r.owner, r.method, p.empty() ? "/" : p});
	}
	return out;
}

size_t RouteTable::size() const
{
	std::lock_guard<std::mutex> l(mtx_);
	return routes_.size();
}

Response RouteTable::dispatch(Request req) const
{
	std::string path = req.path;
	if (path.compare(0, 4, "/api") == 0)
		path = path.substr(4);
	auto parts = split(path);
	Handler found;
	bool pathKnown = false;
	{
		std::lock_guard<std::mutex> l(mtx_);
		for (const auto &r : routes_) {
			if (r.parts.size() != parts.size())
				continue;
			std::map<std::string, std::string> params;
			bool match = true;
			for (size_t i = 0; i < parts.size() && match; i++) {
				if (placeholder(r.parts[i]))
					params[r.parts[i].substr(1, r.parts[i].size() - 2)] = parts[i];
				else
					match = r.parts[i] == parts[i];
			}
			if (!match)
				continue;
			pathKnown = true;
			if (r.method != req.method)
				continue;
			req.params = std::move(params);
			found = r.h;
			break;
		}
	}
	if (!found)
		return pathKnown ? Response::error(405, "method-not-allowed", req.method + " " + req.path)
				 : Response::error(404, "not-found", "Unbekannte Adresse: " + req.path);
	try {
		return found(req);
	} catch (const std::exception &e) {
		return Response::error(500, "internal", e.what());
	}
}

/* ---------------------------------------------------------------- EventBus */

void EventBus::publish(const std::string &type, const Json::Value &data)
{
	std::vector<std::function<void(const Json::Value &)>> targets, all;
	{
		std::lock_guard<std::mutex> l(mtx_);
		for (const auto &s : subs_) {
			if (s.type == type)
				targets.push_back(s.fn);
			else if (s.type == "*")
				all.push_back(s.fn);
		}
	}
	// outside the lock: a handler may publish or subscribe itself
	for (auto &f : targets)
		f(data);
	if (!all.empty()) {
		Json::Value e;
		e["type"] = type;
		e["data"] = data;
		for (auto &f : all)
			f(e);
	}
}

Events::Token EventBus::subscribe(const std::string &type, std::function<void(const Json::Value &)> fn)
{
	std::lock_guard<std::mutex> l(mtx_);
	subs_.push_back({next_, type, std::move(fn)});
	return next_++;
}

void EventBus::unsubscribe(Token t)
{
	std::lock_guard<std::mutex> l(mtx_);
	subs_.erase(std::remove_if(subs_.begin(), subs_.end(), [t](const Sub &s) { return s.t == t; }), subs_.end());
}

/* --------------------------------------------------------- ServiceRegistry */

void ServiceRegistry::putOwned(const std::string &owner, const std::string &name, void *impl)
{
	std::lock_guard<std::mutex> l(mtx_);
	map_[name] = {owner, impl};
}

void ServiceRegistry::removeOwner(const std::string &owner)
{
	std::lock_guard<std::mutex> l(mtx_);
	for (auto it = map_.begin(); it != map_.end();)
		it = it->second.first == owner ? map_.erase(it) : std::next(it);
}

void *ServiceRegistry::find(const std::string &name) const
{
	std::lock_guard<std::mutex> l(mtx_);
	auto it = map_.find(name);
	return it == map_.end() ? nullptr : it->second.second;
}

std::vector<std::string> ServiceRegistry::names() const
{
	std::lock_guard<std::mutex> l(mtx_);
	std::vector<std::string> n;
	for (const auto &e : map_)
		n.push_back(e.first);
	return n;
}

/* ------------------------------------------------------------ FileSettings */

static bool readJson(const std::string &file, Json::Value &out)
{
	std::ifstream in(file);
	if (!in)
		return false;
	Json::CharReaderBuilder b;
	std::string err;
	return Json::parseFromStream(b, in, &out, &err);
}

static bool writeJson(const std::string &file, const Json::Value &v, mode_t mode)
{
	// write next to it and rename: a power cut leaves the old file, not half a new one
	std::string tmp = file + ".tmp";
	{
		std::ofstream out(tmp, std::ios::trunc);
		if (!out)
			return false;
		Json::StreamWriterBuilder w;
		w["indentation"] = "\t";
		out << Json::writeString(w, v) << "\n";
		if (!out)
			return false;
	}
	chmod(tmp.c_str(), mode);
	return rename(tmp.c_str(), file.c_str()) == 0;
}

FileSettings::FileSettings(std::string dir, std::string module) : dir_(std::move(dir)), module_(std::move(module)) {}

Json::Value FileSettings::load()
{
	Json::Value v(Json::objectValue);
	readJson(dir_ + "/" + module_ + ".json", v);
	return v;
}

bool FileSettings::save(const Json::Value &v) { return writeJson(dir_ + "/" + module_ + ".json", v, 0644); }

std::string FileSettings::secret(const std::string &key)
{
	Json::Value v;
	if (!readJson(dir_ + "/" + module_ + ".secret.json", v))
		return "";
	return v.get(key, "").asString();
}

bool FileSettings::setSecret(const std::string &key, const std::string &value)
{
	Json::Value v(Json::objectValue);
	std::string f = dir_ + "/" + module_ + ".secret.json";
	readJson(f, v);
	if (value.empty())
		v.removeMember(key);
	else
		v[key] = value;
	return writeJson(f, v, 0600);
}

/* -------------------------------------------------------------- TokenStore */

static std::string randomHex(size_t bytes)
{
	std::vector<unsigned char> b(bytes);
	FILE *f = fopen("/dev/urandom", "rb");
	bool ok = f && fread(b.data(), 1, bytes, f) == bytes;
	if (f)
		fclose(f);
	if (!ok)
		return "";
	std::string hex;
	char x[3];
	for (unsigned char c : b) {
		snprintf(x, sizeof x, "%02x", c);
		hex += x;
	}
	return hex;
}

/* compares all of it: no early exit on the first wrong character */
static bool sameSecret(const char *given, const std::string &secret)
{
	if (!given || secret.empty())
		return false;
	size_t n = strlen(given);
	unsigned char d = n != secret.size();
	for (size_t i = 0; i < secret.size(); i++)
		d |= (unsigned char)(secret[i] ^ (i < n ? given[i] : 0));
	return d == 0;
}

Access::Access(std::string file) : file_(std::move(file))
{
	Json::Value v;
	if (readJson(file_, v) && v.isObject())
		data_ = v;
	if (!data_["tokens"].isArray())
		data_["tokens"] = Json::Value(Json::arrayValue);
}

bool Access::save() const { return writeJson(file_, data_, 0600); }

bool Access::validToken(const char *given, std::vector<std::string> *routes) const
{
	std::lock_guard<std::mutex> l(m_);
	bool found = false;
	for (const auto &t : data_["tokens"])
		if (sameSecret(given, t["token"].asString()) && !found) {
			found = true;
			if (routes) {
				routes->clear();
				for (const auto &r : t["routes"])
					routes->push_back(r.asString());
			}
		}
	return found;
}

Json::Value Access::tokens() const
{
	std::lock_guard<std::mutex> l(m_);
	Json::Value out(Json::arrayValue);
	for (const auto &t : data_["tokens"]) {
		Json::Value e;
		e["id"] = t["id"];
		e["name"] = t["name"];
		e["created"] = t["created"];
		// the last four digits, to tell them apart
		std::string tok = t["token"].asString();
		e["hint"] = tok.size() > 4 ? tok.substr(tok.size() - 4) : "";
		if (t.isMember("routes"))
			e["routes"] = t["routes"];
		out.append(e);
	}
	return out;
}

Json::Value Access::createToken(const std::string &name, const std::vector<std::string> &routes)
{
	Json::Value t;
	t["id"] = randomHex(4);
	t["token"] = randomHex(24);
	t["name"] = name;
	t["created"] = (Json::Int64)time(nullptr);
	for (const auto &r : routes)
		t["routes"].append(r);
	if (t["id"].asString().empty() || t["token"].asString().empty())
		return Json::Value();
	std::lock_guard<std::mutex> l(m_);
	data_["tokens"].append(t);
	if (!save()) {
		Json::Value removed;
		data_["tokens"].removeIndex(data_["tokens"].size() - 1, &removed);
		return Json::Value();
	}
	return t;
}

bool Access::removeToken(const std::string &id)
{
	std::lock_guard<std::mutex> l(m_);
	auto &ts = data_["tokens"];
	for (Json::ArrayIndex i = 0; i < ts.size(); i++)
		if (ts[i]["id"].asString() == id) {
			Json::Value removed;
			ts.removeIndex(i, &removed);
			return save();
		}
	return false;
}

std::string Access::login(const std::string &user, const std::string &password)
{
	std::string session;
	{
		std::lock_guard<std::mutex> l(m_);
		std::string u = data_.get("user", "root").asString();
		std::string p = data_.get("password", "evo").asString();
		// both compared, whatever the first gives
		bool ok = sameSecret(user.c_str(), u);
		ok &= sameSecret(password.c_str(), p);
		if (ok) {
			session = randomHex(24);
			if (!session.empty())
				sessions_[session] = u;
		}
	}
	if (session.empty()) // slows down guessing (a thread per connection)
		std::this_thread::sleep_for(std::chrono::seconds(1));
	return session;
}

void Access::logout(const char *session)
{
	if (!session)
		return;
	std::lock_guard<std::mutex> l(m_);
	sessions_.erase(session);
}

std::string Access::sessionUser(const char *session) const
{
	if (!session || !*session)
		return "";
	std::lock_guard<std::mutex> l(m_);
	auto it = sessions_.find(session);
	return it == sessions_.end() ? "" : it->second;
}

bool Access::setPassword(const std::string &password)
{
	std::lock_guard<std::mutex> l(m_);
	data_["password"] = password;
	if (!data_.isMember("user"))
		data_["user"] = "root";
	return save();
}

std::string Access::phoneKey(bool renew)
{
	std::lock_guard<std::mutex> l(m_);
	std::string key = data_.get("phoneKey", "").asString();
	if (!key.empty() && !renew)
		return key;
	key = randomHex(16);
	if (key.empty())
		return "";
	Json::Value old = data_.get("phoneKey", Json::Value());
	data_["phoneKey"] = key;
	if (!save()) {
		if (old.isNull())
			data_.removeMember("phoneKey");
		else
			data_["phoneKey"] = old;
		return "";
	}
	return key;
}

bool Access::validPhoneKey(const char *key) const
{
	std::lock_guard<std::mutex> l(m_);
	return sameSecret(key, data_.get("phoneKey", "").asString());
}

void Access::addRoutes(RouteTable &routes)
{
	routes.add("core", "GET", "/phone-remote", [this](const Request &) {
		Json::Value j;
		j["key"] = phoneKey(false);
		if (j["key"].asString().empty())
			return Response::error(500, "not-saved", "api.secret.json nicht geschrieben");
		return Response::json(j);
	});
	routes.add("core", "POST", "/phone-remote/renew", [this](const Request &) {
		Json::Value j;
		j["key"] = phoneKey(true);
		if (j["key"].asString().empty())
			return Response::error(500, "not-saved", "api.secret.json nicht geschrieben");
		return Response::json(j);
	});
	routes.add("core", "GET", "/tokens", [this](const Request &) { return Response::json(tokens()); });
	routes.add("core", "POST", "/tokens", [this](const Request &r) {
		std::string name = r.body.get("name", "").asString();
		if (name.empty() || name.size() > 60)
			return Response::error(400, "bad-name", "Name fehlt oder ist zu lang");
		// routes: only these calls ("POST /api/tunershare/lease", * for a segment)
		std::vector<std::string> routes;
		const Json::Value &rs = r.body["routes"];
		if (!rs.isNull() && (!rs.isArray() || rs.empty() || rs.size() > 20))
			return Response::error(400, "bad-routes", "routes: 1 bis 20 Einträge \"METHODE /api/…\"");
		for (const auto &e : rs) {
			std::string s = e.isString() ? e.asString() : "";
			size_t sp = s.find(' ');
			if (s.size() > 100 || sp == std::string::npos || s.compare(sp + 1, 5, "/api/") != 0)
				return Response::error(400, "bad-routes", "routes: \"METHODE /api/…\"");
			routes.push_back(s);
		}
		Json::Value t = createToken(name, routes);
		if (t.isNull())
			return Response::error(500, "not-saved", "api.secret.json nicht geschrieben");
		return Response::json(t, 201);
	});
	routes.add("core", "DELETE", "/tokens/{id}", [this](const Request &r) {
		if (!removeToken(r.params.at("id")))
			return Response::error(404, "no-such-token", r.params.at("id"));
		return Response::noContent();
	});
}

/* --------------------------------------------------------------- StderrLog */

LogLevel StderrLog::defaultLevel()
{
	static const LogLevel level = getenv("EVO_DEBUG") && *getenv("EVO_DEBUG") ? LogLevel::Debug : LogLevel::Info;
	return level;
}

void StderrLog::write(LogLevel l, const std::string &msg)
{
	if (l < min_)
		return;
	static const char *names[] = {"debug", "info", "warn", "error"};
	time_t t = time(nullptr);
	char ts[16];
	strftime(ts, sizeof(ts), "%H:%M:%S", localtime(&t));
	fprintf(stderr, "%s [%s] %s: %s\n", ts, names[int(l)], tag_.c_str(), msg.c_str());
}

/* -------------------------------------------------------------- ModuleHost */

const char *stateName(ModuleStatus::State s)
{
	switch (s) {
	case ModuleStatus::State::Running: return "running";
	case ModuleStatus::State::Disabled: return "disabled";
	case ModuleStatus::State::MissingDependency: return "missing-dependency";
	case ModuleStatus::State::Failed: return "failed";
	case ModuleStatus::State::Incompatible: return "incompatible";
	case ModuleStatus::State::Duplicate: return "duplicate";
	case ModuleStatus::State::Stopped: return "stopped";
	}
	return "?";
}

static std::vector<ModuleFactory> &staticFactories()
{
	static std::vector<ModuleFactory> f;
	return f;
}

void registerStaticModule(ModuleFactory f) { staticFactories().push_back(f); }

struct ModuleHost::Entry {
	std::unique_ptr<Module> module;
	ModuleStatus status;
	std::unique_ptr<ModuleContext> ctx;
};

/* what one module sees: everything it registers is recorded under its name,
 * so a failed start or a stop removes its routes and services again */
class ModuleHost::ModuleContext : public Context, public Router, public Services, public Events {
public:
	ModuleContext(ModuleHost &host, const std::string &name)
		: host_(host), name_(name), settings_(host.paths_.config, name), log_(name) {}
	Router &http() override { return *this; }
	Events &events() override { return *this; }
	Settings &settings() override { return settings_; }
	Services &services() override { return *this; }
	Log &log() override { return log_; }
	bool has(const std::string &m) const override { return host_.running(m); }
	std::string dataDir() override
	{
		std::string d = host_.paths_.data + "/" + name_;
		mkdir(d.c_str(), 0755);
		return d;
	}
	void add(const std::string &method, const std::string &path, Handler h) override { host_.routes_.add(name_, method, path, std::move(h)); }
	void publish(const std::string &type, const Json::Value &data) override { host_.events_.publish(type, data); }
	Token subscribe(const std::string &type, std::function<void(const Json::Value &)> fn) override
	{
		Token t = host_.events_.subscribe(type, std::move(fn));
		tokens_.push_back(t);
		return t;
	}
	void unsubscribe(Token t) override
	{
		host_.events_.unsubscribe(t);
		tokens_.erase(std::remove(tokens_.begin(), tokens_.end(), t), tokens_.end());
	}
	void dropAll()
	{
		host_.routes_.removeOwner(name_);
		host_.services_.removeOwner(name_);
		for (auto t : tokens_)
			host_.events_.unsubscribe(t);
		tokens_.clear();
	}

protected:
	void put(const std::string &n, void *impl) override { host_.services_.putOwned(name_, n, impl); }
	void *find(const std::string &n) const override { return host_.services_.get<void>(n); }

private:
	ModuleHost &host_;
	std::string name_;
	FileSettings settings_;
	/* the last warning or error is the reason shown when start() fails */
	struct ReasonLog : StderrLog {
		using StderrLog::StderrLog;
		std::string last;
		void write(LogLevel l, const std::string &msg) override
		{
			if (l >= LogLevel::Warn)
				last = msg;
			StderrLog::write(l, msg);
		}
	} log_;
	std::vector<Events::Token> tokens_;

public:
	const std::string &lastProblem() const { return log_.last; }
};

ModuleHost::ModuleHost(Paths p, RouteTable &routes, EventBus &events, ServiceRegistry &services)
	: paths_(std::move(p)), routes_(routes), events_(events), services_(services) {}

ModuleHost::~ModuleHost()
{
	stopAll();
	entries_.clear(); // module objects live in the .so: delete before dlclose
	for (auto h : handles_)
		dlclose(h);
}

void ModuleHost::add(std::unique_ptr<Module> m, const std::string &source)
{
	auto e = std::make_unique<Entry>();
	e->status.info = m->info();
	e->status.source = source;
	for (const auto &o : entries_)
		if (o->status.info.name == e->status.info.name) {
			e->status.state = ModuleStatus::State::Duplicate;
			e->status.reason = "Doppelt vorhanden (" + o->status.source + " wird verwendet)";
		}
	e->module = std::move(m);
	entries_.push_back(std::move(e));
}

void ModuleHost::addStatic()
{
	for (auto f : staticFactories())
		add(std::unique_ptr<Module>(f()), "built-in");
}

int ModuleHost::loadDirectory()
{
	DIR *d = opendir(paths_.modules.c_str());
	if (!d)
		return 0;
	std::vector<std::string> files;
	while (dirent *de = readdir(d)) {
		std::string n = de->d_name;
		if (n.size() > 3 && n.compare(n.size() - 3, 3, ".so") == 0)
			files.push_back(paths_.modules + "/" + n);
	}
	closedir(d);
	std::sort(files.begin(), files.end());
	int loaded = 0;
	for (const auto &f : files) {
		void *h = dlopen(f.c_str(), RTLD_NOW | RTLD_LOCAL);
		if (!h) {
			StderrLog("modules").error(std::string("cannot load ") + f + ": " + dlerror());
			continue;
		}
		auto abi = reinterpret_cast<int (*)()>(dlsym(h, "evo_module_abi"));
		auto create = reinterpret_cast<Module *(*)()>(dlsym(h, "evo_module_create"));
		if (!abi || !create || abi() != MODULE_ABI) {
			StderrLog("modules").error(f + ": not an evo module of ABI " + std::to_string(MODULE_ABI));
			dlclose(h);
			continue;
		}
		handles_.push_back(h);
		add(std::unique_ptr<Module>(create()), f);
		loaded++;
	}
	return loaded;
}

std::set<std::string> ModuleHost::disabled() const
{
	std::set<std::string> s;
	Json::Value v;
	if (readJson(paths_.config + "/modules.json", v))
		for (const auto &n : v["disabled"])
			s.insert(n.asString());
	return s;
}

bool ModuleHost::setEnabled(const std::string &name, bool on)
{
	auto s = disabled();
	if (on)
		s.erase(name);
	else
		s.insert(name);
	Json::Value v(Json::objectValue);
	v["disabled"] = Json::arrayValue;
	for (const auto &n : s)
		v["disabled"].append(n);
	if (!writeJson(paths_.config + "/modules.json", v, 0644))
		return false;
	pendingRestart_.insert(name);
	return true;
}

bool ModuleHost::running(const std::string &name) const
{
	for (const auto &e : entries_)
		if (e->status.info.name == name)
			return e->status.state == ModuleStatus::State::Running;
	return false;
}

void ModuleHost::startAll()
{
	auto off = disabled();
	std::map<std::string, Entry *> byName;
	for (auto &e : entries_) {
		if (e->status.state == ModuleStatus::State::Duplicate)
			continue;
		if (off.count(e->status.info.name)) {
			e->status.state = ModuleStatus::State::Disabled;
			e->status.reason = "In den Einstellungen ausgeschaltet";
			continue;
		}
		byName[e->status.info.name] = e.get();
	}

	// depth-first: dependencies (and present optional ones) start first
	std::map<std::string, int> mark; // 1 = visiting, 2 = done
	std::function<bool(Entry *)> visit = [&](Entry *e) -> bool {
		const auto &name = e->status.info.name;
		if (mark[name] == 2)
			return e->status.state == ModuleStatus::State::Running;
		if (mark[name] == 1) {
			e->status.state = ModuleStatus::State::Failed;
			e->status.reason = "Zyklische Abhängigkeit";
			return false;
		}
		mark[name] = 1;
		for (const auto &d : e->status.info.depends) {
			auto it = byName.find(d);
			if (it == byName.end() || !visit(it->second)) {
				if (e->status.state == ModuleStatus::State::Failed && !e->status.reason.empty()) {
					mark[name] = 2;
					return false;
				}
				e->status.state = ModuleStatus::State::MissingDependency;
				e->status.reason = "Braucht das Modul „" + d + "“" + (it == byName.end() ? (off.count(d) ? " (ausgeschaltet)" : " (nicht installiert)") : " (startet nicht)");
				mark[name] = 2;
				return false;
			}
		}
		for (const auto &u : e->status.info.uses) {
			auto it = byName.find(u);
			if (it != byName.end())
				visit(it->second); // its result does not matter
		}
		e->ctx = std::make_unique<ModuleContext>(*this, name);
		bool ok = false;
		try {
			ok = e->module->start(*e->ctx);
		} catch (const std::exception &ex) {
			e->status.reason = ex.what();
		}
		if (ok) {
			e->status.state = ModuleStatus::State::Running;
			e->status.reason.clear();
			started_.push_back(e);
		} else {
			e->ctx->dropAll();
			e->status.state = ModuleStatus::State::Failed;
			if (e->status.reason.empty())
				e->status.reason = e->ctx->lastProblem().empty() ? "Start fehlgeschlagen" : e->ctx->lastProblem();
		}
		mark[name] = 2;
		return ok;
	};
	for (auto &e : entries_)
		if (byName.count(e->status.info.name) && byName[e->status.info.name] == e.get())
			visit(e.get());
	events_.publish("modules", toJson());
}

void ModuleHost::stopAll()
{
	StderrLog log("core");
	for (auto it = started_.rbegin(); it != started_.rend(); ++it) {
		Entry *e = *it;
		auto t0 = std::chrono::steady_clock::now();
		try {
			e->module->stop();
		} catch (...) {
		}
		// a slow stop delays the next start (start_evo waits 15 s, then kills)
		auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
		if (ms >= 500)
			log.warn("Modul " + e->status.info.name + " brauchte " + std::to_string(ms) + " ms zum Beenden");
		e->ctx->dropAll();
		e->status.state = ModuleStatus::State::Stopped;
	}
	started_.clear();
}

std::vector<ModuleStatus> ModuleHost::status() const
{
	std::vector<ModuleStatus> v;
	for (const auto &e : entries_)
		v.push_back(e->status);
	return v;
}

Json::Value ModuleHost::toJson() const
{
	Json::Value out;
	out["modules"] = Json::arrayValue;
	std::set<std::string> features;
	for (const auto &e : entries_) {
		const auto &s = e->status;
		Json::Value m;
		m["name"] = s.info.name;
		m["title"] = s.info.title;
		m["version"] = s.info.version;
		m["state"] = stateName(s.state);
		if (!s.reason.empty())
			m["reason"] = s.reason;
		m["source"] = s.source;
		m["restartRequired"] = pendingRestart_.count(s.info.name) > 0;
		for (const char *k : {"depends", "uses", "features"}) {
			m[k] = Json::arrayValue;
			const auto &list = std::string(k) == "depends" ? s.info.depends : std::string(k) == "uses" ? s.info.uses : s.info.features;
			for (const auto &x : list)
				m[k].append(x);
		}
		if (s.state == ModuleStatus::State::Running)
			features.insert(s.info.features.begin(), s.info.features.end());
		out["modules"].append(m);
	}
	out["features"] = Json::arrayValue;
	for (const auto &f : features)
		out["features"].append(f);
	return out;
}

void ModuleHost::addCoreRoutes()
{
	routes_.add("core", "GET", "/modules", [this](const Request &) { return Response::json(toJson()); });
	// switching a module on or off takes effect when evod restarts
	routes_.add("core", "PUT", "/modules/{name}", [this](const Request &r) {
		const auto &name = r.params.at("name");
		bool known = false;
		for (const auto &e : entries_)
			known |= e->status.info.name == name;
		if (!known)
			return Response::error(404, "no-such-module", name);
		if (!r.body.isMember("enabled") || !r.body["enabled"].isBool())
			return Response::error(400, "bad-request", "enabled: true|false");
		if (!setEnabled(name, r.body["enabled"].asBool()))
			return Response::error(500, "not-saved", "modules.json nicht geschrieben");
		return Response::json(toJson());
	});
}

} // namespace evo
