// evod module API.
//
// evod itself is a small core (HTTP/SSE server, event bus, settings,
// service registry, module loader). Every feature — live TV, CA, IPTV, EPG,
// recordings, metadata, … — is a module. A module is a shared object in
// /usr/lib/evo/modules/<name>.so (or linked into evod for a static build);
// installing or removing the file adds or removes the feature, and
// /var/tuxbox/evo/modules.conf can switch an installed one off. The
// interface asks GET /api/modules and only shows what is there.
//
// A module declares what it needs (depends: started before it, or it does
// not start; uses: used when present) and talks to other modules only
// through services (typed interfaces registered under a name) and events —
// never by linking against another module.
//
// docs/MODULES.md describes the rules; modules/example/ is a template.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <json/json.h>

// evod is built with -fvisibility=hidden; the API modules call into the core
// (Response helpers, registerStaticModule) has to stay visible for dlopen
#pragma GCC visibility push(default)

namespace evo {

/** bumped on every incompatible change of this header; a module built
 *  against another version is not loaded */
constexpr int MODULE_ABI = 1;

/* ------------------------------------------------------------------ HTTP */

struct Request {
	std::string method; // GET, POST, PUT, DELETE
	std::string path;   // /api/ca/softcams/oscam/start
	std::map<std::string, std::string> params; // from the route: {id} → oscam
	std::map<std::string, std::string> query;
	Json::Value body;   // parsed JSON body (null when none)
	/** the scopes of the token the request came with ("" = loopback UI) */
	std::string scope;
};

struct Response {
	int status = 200;
	Json::Value body;   // sent as JSON unless status is 204
	std::string contentType; // set for non-JSON bodies (images)
	std::string raw;         // non-JSON body
	std::string file;        // send this file (images from a cache)

	static Response json(Json::Value v, int status = 200);
	static Response noContent();
	/** {"error": code, "message": text} — the shape the UI's ApiError reads */
	static Response error(int status, const std::string &code, const std::string &message);
};

using Handler = std::function<Response(const Request &)>;

class Router {
public:
	virtual ~Router() = default;
	/** path below /api, with {name} placeholders: "/ca/softcams/{id}/{action}" */
	virtual void add(const std::string &method, const std::string &path, Handler h) = 0;
};

/* ---------------------------------------------------------------- events */

/** Server-sent events to the UI (named events on /api/events) and between
 *  modules. Handlers run on the publisher's thread: keep them short. */
class Events {
public:
	virtual ~Events() = default;
	virtual void publish(const std::string &type, const Json::Value &data) = 0;
	using Token = int;
	virtual Token subscribe(const std::string &type, std::function<void(const Json::Value &)> fn) = 0;
	virtual void unsubscribe(Token t) = 0;
};

/* -------------------------------------------------------------- settings */

/** One JSON document per module, /var/tuxbox/evo/<module>.json. */
class Settings {
public:
	virtual ~Settings() = default;
	virtual Json::Value load() = 0;
	virtual bool save(const Json::Value &v) = 0;
	/** secrets (API keys, PINs): stored with mode 600 in <module>.secret.json,
	 *  never part of load() */
	virtual std::string secret(const std::string &key) = 0;
	virtual bool setSecret(const std::string &key, const std::string &value) = 0;
};

/* -------------------------------------------------------------- services */

/** Interfaces modules offer each other: the dvb module registers "tuners",
 *  the epg module "epg", … A service is an abstract class in a header under
 *  backend/include/evo/services/ — that header is the whole contract. */
class Services {
public:
	virtual ~Services() = default;
	template <class T> void provide(const std::string &name, T *impl) { put(name, impl); }
	/** nullptr when no started module offers it (optional dependencies) */
	template <class T> T *get(const std::string &name) const { return static_cast<T *>(find(name)); }

protected:
	virtual void put(const std::string &name, void *impl) = 0;
	virtual void *find(const std::string &name) const = 0;
};

/* --------------------------------------------------------------- logging */

enum class LogLevel { Debug, Info, Warn, Error };
class Log {
public:
	virtual ~Log() = default;
	virtual void write(LogLevel l, const std::string &msg) = 0;
	void debug(const std::string &m) { write(LogLevel::Debug, m); }
	void info(const std::string &m) { write(LogLevel::Info, m); }
	void warn(const std::string &m) { write(LogLevel::Warn, m); }
	void error(const std::string &m) { write(LogLevel::Error, m); }
};

/* --------------------------------------------------------------- context */

/** What a module gets on start(); valid until stop() returned. */
class Context {
public:
	virtual ~Context() = default;
	virtual Router &http() = 0;
	virtual Events &events() = 0;
	virtual Settings &settings() = 0;
	virtual Services &services() = 0;
	virtual Log &log() = 0;
	/** is that module running (for optional dependencies) */
	virtual bool has(const std::string &module) const = 0;
	/** /var/tuxbox/evo/<module>/ for the module's own files (cache, db) */
	virtual std::string dataDir() = 0;
};

/* ---------------------------------------------------------------- module */

struct ModuleInfo {
	std::string name;    // short id: "dvb", "ca-softcam", "metadata"
	std::string title;   // shown in Settings → Info → Module
	std::string version;
	/** modules that must run first; without them this one does not start */
	std::vector<std::string> depends;
	/** used when present (started first if installed) */
	std::vector<std::string> uses;
	/** what the interface may offer when this module runs, e.g. "live-tv",
	 *  "scan", "softcam", "tmdb" (docs/MODULES.md lists them) */
	std::vector<std::string> features;
};

class Module {
public:
	virtual ~Module() = default;
	virtual ModuleInfo info() const = 0;
	/** register routes, services, subscriptions; return false (and log why)
	 *  when the module cannot work, e.g. no frontend device */
	virtual bool start(Context &ctx) = 0;
	/** called in reverse start order; stop threads, release devices */
	virtual void stop() {}
};

/* ---------------------------------------------------------- registration */

using ModuleFactory = Module *(*)();

/** static builds: modules linked into evod register here */
void registerStaticModule(ModuleFactory f);

} // namespace evo

#pragma GCC visibility pop

/* Each module's source declares itself once:
 *
 *     EVO_MODULE(SoftcamModule)
 *
 * In a shared object that exports the C entry points the loader looks for;
 * with -DEVO_STATIC_MODULES it registers the factory at start-up instead. */
#ifdef EVO_STATIC_MODULES
#define EVO_MODULE(Class)                                                     \
	namespace {                                                               \
	struct Class##Registrar {                                                 \
		Class##Registrar() { ::evo::registerStaticModule([]() -> ::evo::Module * { return new Class(); }); } \
	} Class##_registrar;                                                      \
	}
#else
#define EVO_MODULE(Class)                                                     \
	extern "C" __attribute__((visibility("default"))) int evo_module_abi() { return ::evo::MODULE_ABI; } \
	extern "C" __attribute__((visibility("default"))) ::evo::Module *evo_module_create() { return new Class(); }
#endif
