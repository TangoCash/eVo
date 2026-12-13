// Host test of the evod core: module ordering, dependencies, disabled and
// failing modules, cleanup of routes/services/events, dlopen of a real .so,
// and the route table.
//   build/test/core_test <dir with example.so>
#include "core.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sys/stat.h>
#include <unistd.h>

static int failures = 0;
#define CHECK(c)                                                                         \
	do {                                                                                 \
		if (!(c)) {                                                                      \
			std::cerr << __FILE__ << ":" << __LINE__ << ": FAILED: " #c "\n";            \
			failures++;                                                                  \
		}                                                                                \
	} while (0)

using namespace evo;

static std::vector<std::string> trace;

struct Greeter {
	virtual ~Greeter() = default;
	virtual std::string greet() = 0;
};

class Fake : public Module, public Greeter {
public:
	Fake(std::string name, std::vector<std::string> depends = {}, std::vector<std::string> uses = {}, bool ok = true)
		: name_(std::move(name)), depends_(std::move(depends)), uses_(std::move(uses)), ok_(ok) {}
	ModuleInfo info() const override
	{
		ModuleInfo i;
		i.name = name_;
		i.title = name_;
		i.version = "1";
		i.depends = depends_;
		i.uses = uses_;
		i.features = {"f-" + name_};
		return i;
	}
	bool start(Context &ctx) override
	{
		trace.push_back("start " + name_);
		ctx.http().add("GET", "/" + name_ + "/ping", [this](const Request &) {
			Json::Value v;
			v["pong"] = name_;
			return Response::json(v);
		});
		ctx.services().provide<Greeter>("greeter-" + name_, this);
		ctx.events().subscribe("tick", [this](const Json::Value &) { ticks++; });
		for (const auto &u : uses_)
			if (auto *g = ctx.services().get<Greeter>("greeter-" + u))
				seen.push_back(g->greet());
		return ok_;
	}
	void stop() override { trace.push_back("stop " + name_); }
	std::string greet() override { return "hi from " + name_; }

	int ticks = 0;
	std::vector<std::string> seen;

private:
	std::string name_;
	std::vector<std::string> depends_, uses_;
	bool ok_;
};

static std::string tempDir()
{
	char tmpl[] = "/tmp/evod-test-XXXXXX";
	return mkdtemp(tmpl);
}

static ModuleStatus statusOf(const ModuleHost &h, const std::string &name)
{
	for (const auto &s : h.status())
		if (s.info.name == name)
			return s;
	return {};
}

static Request get(const std::string &path)
{
	Request r;
	r.method = "GET";
	r.path = path;
	return r;
}

int main(int argc, char **argv)
{
	std::string moduleDir = argc > 1 ? argv[1] : "build/modules";

	/* ---- order, uses, services, events, cleanup */
	{
		trace.clear();
		RouteTable routes;
		EventBus events;
		ServiceRegistry services;
		ModuleHost::Paths p;
		p.modules = "/nonexistent";
		p.config = p.data = tempDir();
		ModuleHost host(p, routes, events, services);
		auto *a = new Fake("a", {"b"});
		auto *b = new Fake("b", {}, {"c"});
		auto *c = new Fake("c");
		host.add(std::unique_ptr<Module>(a));
		host.add(std::unique_ptr<Module>(b));
		host.add(std::unique_ptr<Module>(c));
		host.startAll();
		CHECK((trace == std::vector<std::string>{"start c", "start b", "start a"}));
		CHECK(host.running("a") && host.running("b") && host.running("c"));
		CHECK(b->seen.size() == 1 && b->seen[0] == "hi from c"); // optional service found
		CHECK(routes.dispatch(get("/api/a/ping")).body["pong"].asString() == "a");
		events.publish("tick", Json::Value());
		CHECK(a->ticks == 1 && c->ticks == 1);
		Json::Value j = host.toJson();
		CHECK(j["features"].size() == 3);

		host.stopAll();
		CHECK((std::vector<std::string>(trace.end() - 3, trace.end()) == std::vector<std::string>{"stop a", "stop b", "stop c"}));
		CHECK(routes.size() == 0);
		CHECK(services.get<Greeter>("greeter-a") == nullptr);
		events.publish("tick", Json::Value());
		CHECK(a->ticks == 1); // unsubscribed on stop
	}

	/* ---- missing, disabled, failing, cycle, duplicate */
	{
		trace.clear();
		RouteTable routes;
		EventBus events;
		ServiceRegistry services;
		ModuleHost::Paths p;
		p.modules = "/nonexistent";
		p.config = p.data = tempDir();
		std::ofstream(p.config + "/modules.json") << R"({"disabled": ["off"]})";
		ModuleHost host(p, routes, events, services);
		host.add(std::make_unique<Fake>("needs-nothing-there", std::vector<std::string>{"nope"}));
		host.add(std::make_unique<Fake>("chain", std::vector<std::string>{"needs-nothing-there"}));
		host.add(std::make_unique<Fake>("off"));
		host.add(std::make_unique<Fake>("needs-off", std::vector<std::string>{"off"}));
		host.add(std::make_unique<Fake>("uses-off", std::vector<std::string>{}, std::vector<std::string>{"off"}));
		host.add(std::make_unique<Fake>("broken", std::vector<std::string>{}, std::vector<std::string>{}, false));
		host.add(std::make_unique<Fake>("needs-broken", std::vector<std::string>{"broken"}));
		host.add(std::make_unique<Fake>("x", std::vector<std::string>{"y"}));
		host.add(std::make_unique<Fake>("y", std::vector<std::string>{"x"}));
		host.add(std::make_unique<Fake>("uses-off")); // duplicate name
		host.startAll();

		using S = ModuleStatus::State;
		CHECK(statusOf(host, "needs-nothing-there").state == S::MissingDependency);
		CHECK(statusOf(host, "needs-nothing-there").reason.find("nope") != std::string::npos);
		CHECK(statusOf(host, "chain").state == S::MissingDependency);
		CHECK(statusOf(host, "off").state == S::Disabled);
		CHECK(statusOf(host, "needs-off").state == S::MissingDependency);
		CHECK(statusOf(host, "needs-off").reason.find("ausgeschaltet") != std::string::npos);
		CHECK(host.running("uses-off")); // optional only
		CHECK(statusOf(host, "broken").state == S::Failed);
		CHECK(routes.dispatch(get("/api/broken/ping")).status == 404); // route removed again
		CHECK(services.get<Greeter>("greeter-broken") == nullptr);
		CHECK(statusOf(host, "needs-broken").state == S::MissingDependency);
		CHECK(!host.running("x") && !host.running("y"));
		int dups = 0;
		for (const auto &s : host.status())
			dups += s.state == S::Duplicate;
		CHECK(dups == 1);
		for (const auto &s : host.status())
			if (s.state != S::Running)
				std::cerr << "   " << s.info.name << ": " << stateName(s.state) << " — " << s.reason << "\n";

		// switching on/off is stored and flagged for the next start
		host.addCoreRoutes();
		Request put;
		put.method = "PUT";
		put.path = "/api/modules/off";
		put.body["enabled"] = true;
		Response r = routes.dispatch(put);
		CHECK(r.status == 200);
		CHECK(host.disabled().empty());
		bool flagged = false;
		for (const auto &m : r.body["modules"])
			if (m["name"].asString() == "off")
				flagged = m["restartRequired"].asBool();
		CHECK(flagged);
		put.path = "/api/modules/unknown";
		CHECK(routes.dispatch(put).status == 404);
	}

	/* ---- route table */
	{
		RouteTable routes;
		routes.add("t", "GET", "/recordings/{id}", [](const Request &r) { return Response::json(r.params.at("id")); });
		routes.add("t", "GET", "/recordings/active", [](const Request &) { return Response::json("active"); });
		routes.add("t", "POST", "/ca/softcams/{id}/{action}", [](const Request &r) { return Response::json(r.params.at("id") + ":" + r.params.at("action")); });
		CHECK(routes.dispatch(get("/api/recordings/active")).body.asString() == "active");
		CHECK(routes.dispatch(get("/api/recordings/r1")).body.asString() == "r1");
		Request p = get("/api/ca/softcams/oscam/restart");
		CHECK(routes.dispatch(p).status == 405);
		p.method = "POST";
		CHECK(routes.dispatch(p).body.asString() == "oscam:restart");
		CHECK(routes.dispatch(get("/api/nothing")).status == 404);
		routes.add("t", "GET", "/boom", [](const Request &) -> Response { throw std::runtime_error("boom"); });
		CHECK(routes.dispatch(get("/api/boom")).status == 500);
	}

	/* ---- a real module from a shared object */
	{
		RouteTable routes;
		EventBus events;
		ServiceRegistry services;
		ModuleHost::Paths p;
		p.modules = moduleDir;
		p.config = p.data = tempDir();
		ModuleHost host(p, routes, events, services);
		int n = host.loadDirectory();
		CHECK(n >= 1);
		host.startAll();
		CHECK(host.running("example"));
		int seen = 0;
		events.subscribe("example", [&](const Json::Value &) { seen++; });
		Response r = routes.dispatch(get("/api/example/hello/evo"));
		CHECK(r.status == 200 && r.body["hello"].asString() == "evo" && r.body["count"].asInt() == 1);
		CHECK(seen == 1);
		for (const auto &s : host.status())
			std::cerr << "   loaded " << s.info.name << " from " << s.source << ": " << stateName(s.state) << (s.reason.empty() ? "" : " — " + s.reason) << "\n";
	}

	/* ---- settings and secrets */
	{
		std::string d = tempDir();
		FileSettings s(d, "metadata");
		Json::Value v;
		v["language"] = "de";
		CHECK(s.save(v));
		CHECK(s.load()["language"].asString() == "de");
		CHECK(s.setSecret("tmdbKey", "abc"));
		CHECK(s.secret("tmdbKey") == "abc");
		CHECK(!s.load().isMember("tmdbKey"));
		struct stat st;
		CHECK(stat((d + "/metadata.secret.json").c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);
		CHECK(s.setSecret("tmdbKey", ""));
		CHECK(s.secret("tmdbKey").empty());
	}

	std::cerr << (failures ? std::to_string(failures) + " check(s) failed\n" : "core: all checks passed\n");
	return failures ? 1 : 0;
}
