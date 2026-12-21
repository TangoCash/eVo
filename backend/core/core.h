// The core's own implementations of the module API: route table, event bus,
// service registry, settings files, logging — and the module host that
// finds, orders, starts and stops modules.
#pragma once

#include "module.h"

#include <mutex>
#include <set>

namespace evo {

/* ------------------------------------------------------------ route table */

class RouteTable {
public:
	void add(const std::string &owner, const std::string &method, const std::string &path, Handler h);
	void removeOwner(const std::string &owner);
	/** finds the handler for METHOD /api/... and fills req.params;
	 *  404 when the path is unknown, 405 when only the method is wrong */
	Response dispatch(Request req) const;
	size_t size() const;
	struct Entry {
		std::string owner, method, path; // path below /api, "{id}" placeholders
	};
	std::vector<Entry> list() const;

private:
	struct Route {
		std::string owner, method;
		std::vector<std::string> parts; // "{id}" = placeholder
		Handler h;
	};
	mutable std::mutex mtx_;
	std::vector<Route> routes_;
};

/* -------------------------------------------------------------- event bus */

class EventBus : public Events {
public:
	void publish(const std::string &type, const Json::Value &data) override;
	Token subscribe(const std::string &type, std::function<void(const Json::Value &)> fn) override;
	void unsubscribe(Token t) override;
	/** "*" subscribers get every event with {"type": ..., "data": ...} (the SSE stream) */

private:
	struct Sub {
		Token t;
		std::string type;
		std::function<void(const Json::Value &)> fn;
	};
	std::mutex mtx_;
	std::vector<Sub> subs_;
	Token next_ = 1;
};

/* -------------------------------------------------------------- services */

class ServiceRegistry : public Services {
public:
	void putOwned(const std::string &owner, const std::string &name, void *impl);
	void removeOwner(const std::string &owner);
	std::vector<std::string> names() const;

protected:
	void put(const std::string &name, void *impl) override { putOwned("", name, impl); }
	void *find(const std::string &name) const override;

private:
	mutable std::mutex mtx_;
	std::map<std::string, std::pair<std::string, void *>> map_; // name → owner, impl
};

/* -------------------------------------------------------- settings files */

class FileSettings : public Settings {
public:
	FileSettings(std::string dir, std::string module);
	Json::Value load() override;
	bool save(const Json::Value &v) override;
	std::string secret(const std::string &key) override;
	bool setSecret(const std::string &key, const std::string &value) override;

private:
	std::string dir_, module_;
};

/* ---------------------------------------------------------------- access */

/* Who may do what over HTTP (http.h), kept in <config>/api.secret.json
 * (mode 600):
 * - API tokens for clients off the box on port 8090 (an MCP server, a
 *   script, a desktop browser): named, made and revoked in the web
 *   interface; a token is shown once, when made.
 * - the web interface's login (port 80: reading is free, writing needs
 *   it): user and password, default root / evo; sessions live in memory
 *   (an evod restart logs everyone out).
 * - the phone key: the TV shows it as a QR code (http://box/webif/?remote=
 *   key); a phone that opened it keeps it as a cookie and may press the
 *   remote's keys on port 80 without the login, nothing else. A new key
 *   locks out every phone that had the old one. */
class Access {
public:
	explicit Access(std::string file);
	/** true when it is one of the tokens (no early exit on a mismatch);
	 *  `routes`: what it may call ("METHOD /api/path" patterns, * for a
	 *  segment), empty for everything */
	bool validToken(const char *token, std::vector<std::string> *routes = nullptr) const;
	/** [{id, name, created, hint, routes?}] — never the tokens themselves */
	Json::Value tokens() const;
	/** a new token; null on failure; {id, name, created, token, routes?};
	 *  `routes` (patterns as above) limits it to those calls */
	Json::Value createToken(const std::string &name, const std::vector<std::string> &routes = {});
	bool removeToken(const std::string &id);

	/** a session id for the right user and password, else "" */
	std::string login(const std::string &user, const std::string &password);
	void logout(const char *session);
	/** the user of a session, "" when there is none */
	std::string sessionUser(const char *session) const;
	bool setPassword(const std::string &password);

	/** the phone key, made when there is none (or `renew`); "" on failure */
	std::string phoneKey(bool renew);
	/** true when it is the phone key */
	bool validPhoneKey(const char *key) const;

	/** GET/POST /api/tokens, DELETE /api/tokens/{id}; GET /api/phone-remote,
	 *  POST /api/phone-remote/renew (not on port 80: the key stays off the
	 *  web interface) */
	void addRoutes(RouteTable &routes);

private:
	bool save() const;
	std::string file_;
	mutable std::mutex m_;
	Json::Value data_{Json::objectValue}; // tokens [{id, name, created, token}], user, password, phoneKey
	std::map<std::string, std::string> sessions_; // id -> user
};

/* ---------------------------------------------------------------- logging */

class StderrLog : public Log {
public:
	explicit StderrLog(std::string tag, LogLevel min = defaultLevel()) : tag_(std::move(tag)), min_(min) {}
	/** Info, or Debug with EVO_DEBUG set in the environment (start_evo
	 * passes it on) */
	static LogLevel defaultLevel();
	void write(LogLevel l, const std::string &msg) override;

private:
	std::string tag_;
	LogLevel min_;
};

/* ------------------------------------------------------------ module host */

struct ModuleStatus {
	ModuleInfo info;
	enum class State { Running, Disabled, MissingDependency, Failed, Incompatible, Duplicate, Stopped } state = State::Stopped;
	std::string reason; // why it is not running, in the UI's language
	std::string source; // "built-in" or the .so path
};

const char *stateName(ModuleStatus::State s);

class ModuleHost {
public:
	struct Paths {
		std::string modules = "/usr/lib/evo/modules"; // *.so
		std::string config = "/var/tuxbox/evo";       // modules.json, <module>.json
		std::string data = "/var/tuxbox/evo";         // <module>/ data dirs
	};

	ModuleHost(Paths p, RouteTable &routes, EventBus &events, ServiceRegistry &services);
	~ModuleHost();

	/** add a module instance (static registry, tests) */
	void add(std::unique_ptr<Module> m, const std::string &source = "built-in");
	/** the modules linked into evod (EVO_MODULE with EVO_STATIC_MODULES) */
	void addStatic();
	/** dlopen every *.so in paths.modules; returns how many were loaded */
	int loadDirectory();

	/** names switched off in modules.json; read by startAll() */
	std::set<std::string> disabled() const;
	bool setEnabled(const std::string &name, bool on);

	/** starts in dependency order; a module whose dependency is missing,
	 *  disabled or failed does not start, nor do the ones depending on it */
	void startAll();
	void stopAll();

	bool running(const std::string &name) const;
	std::vector<ModuleStatus> status() const;
	/** GET /api/modules: {"modules": [...], "features": [...]} */
	Json::Value toJson() const;
	/** the routes the core itself answers: /modules, /modules/{name} */
	void addCoreRoutes();

private:
	struct Entry;
	class ModuleContext;
	Paths paths_;
	RouteTable &routes_;
	EventBus &events_;
	ServiceRegistry &services_;
	std::vector<std::unique_ptr<Entry>> entries_;
	std::vector<Entry *> started_; // start order
	std::vector<void *> handles_;  // dlopen handles, closed last
	std::set<std::string> pendingRestart_;
};

} // namespace evo
