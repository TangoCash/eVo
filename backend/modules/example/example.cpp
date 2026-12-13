// Template module (not installed): shows the parts every module has.
// Copy modules/example to modules/<name>, rename the class, fill in info().
#include "module.h"

namespace {

class ExampleModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "example";
		i.title = "Beispielmodul";
		i.version = "1.0";
		i.depends = {};      // modules that must run first
		i.uses = {};         // modules used when present
		i.features = {"example"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		// routes are below /api; this one is GET /api/example/hello/{name}
		ctx.http().add("GET", "/example/hello/{name}", [this](const evo::Request &r) {
			Json::Value v;
			v["hello"] = r.params.at("name");
			v["count"] = ++count_;
			ctx_->events().publish("example", v);
			return evo::Response::json(v);
		});
		ctx.log().info("started");
		return true;
	}

	void stop() override { ctx_ = nullptr; }

private:
	evo::Context *ctx_ = nullptr;
	int count_ = 0;
};

} // namespace

EVO_MODULE(ExampleModule)
