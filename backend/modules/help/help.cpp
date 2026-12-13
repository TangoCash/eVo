// Help for the HELP key: what can be done at the place the user is, and
// with which keys. The interface knows where that is (the focused element
// and the topmost layer carry a topic, ui/src/lib/help.tsx); this module
// has the texts, per interface language: built in (help.json next to this
// file: {"de": {"topics": …}, "en": {"topics": …}}, German the default);
// help.json in evo's data directory (settings of the module) may replace
// single topics in the same shape: {"de": {"topics": {"<id>": topic}}}.
//
// A topic: {title, text, keys: [{keys: ["ok", …], text}], see?: [<id>]}.
// Key names as the interface's actions (nav/keys.ts) plus "digits",
// "arrows", "updown", "leftright"; the interface draws them.
//
// API: GET /help?lang=<de|en> — {lang, topics: {<id>: topic}}; a topic
//      missing in the language comes in German
#include "module.h"

#include <memory>

namespace {

const char kTexts[] =
#include "texts.inc"
	;

const char *const kDefault = "de";

class HelpModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "help";
		i.title = "Hilfe";
		i.version = "1.0";
		i.features = {"help"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		Json::CharReaderBuilder rb;
		std::string err;
		std::unique_ptr<Json::CharReader> r(rb.newCharReader());
		if (!r->parse(kTexts, kTexts + sizeof kTexts - 1, &texts_, &err) || !texts_[kDefault]["topics"].isObject()) {
			ctx.log().error("Hilfetexte nicht lesbar: " + err);
			return false;
		}
		// the user's own texts replace whole topics
		Json::Value own = ctx.settings().load();
		int replaced = 0;
		if (own.isObject())
			for (const auto &lang : own.getMemberNames())
				if (own[lang]["topics"].isObject())
					for (const auto &id : own[lang]["topics"].getMemberNames())
						if (own[lang]["topics"][id].isObject()) {
							texts_[lang]["topics"][id] = own[lang]["topics"][id];
							replaced++;
						}
		ctx.http().add("GET", "/help", [this](const evo::Request &q) {
			auto it = q.query.find("lang");
			std::string lang = it != q.query.end() && texts_.isMember(it->second) ? it->second : kDefault;
			Json::Value body;
			body["lang"] = lang;
			body["topics"] = texts_[kDefault]["topics"];
			const Json::Value &t = texts_[lang]["topics"];
			if (lang != kDefault && t.isObject())
				for (const auto &id : t.getMemberNames())
					body["topics"][id] = t[id];
			return evo::Response::json(body);
		});
		ctx.log().info(std::to_string(texts_[kDefault]["topics"].size()) + " Hilfethemen" +
			       (replaced ? ", " + std::to_string(replaced) + " eigene" : std::string()));
		return true;
	}

	void stop() override {}

private:
	Json::Value texts_;
};

} // namespace

EVO_MODULE(HelpModule)
