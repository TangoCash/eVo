// Colour themes of the interface. The interface owns the colours
// (ui/src/styles/themes.css, one block per id); this module knows the
// themes, keeps the chosen one in theme.json and tells the interface.
//
// API: GET /settings/theme — {theme, themes: [{id, title, hint, colors}]}
//      PUT /settings/theme {theme} — event theme {theme}
#include "module.h"

#include <mutex>

namespace {

struct Theme {
	const char *id, *title, *hint;
	// for the picker: background, surface, accent, second accent
	const char *colors[4];
};

// the first is the default; ids match html[data-theme] in themes.css
const Theme kThemes[] = {
	{"evo", "eVo", "Anthrazit und Eisblau", {"#0b0d10", "#191d23", "#7cc4ff", "#b49cff"}},
	{"glut", "Glut", "Warmes Dunkel, Bernstein und Koralle", {"#110c0a", "#221a16", "#ffb45e", "#ff7a6b"}},
	{"nordlicht", "Nordlicht", "Tiefes Petrol, Mint und Himmelblau", {"#081010", "#142121", "#5ee6c0", "#6fb8ff"}},
	// colours, fonts and layout: what a theme can change with CSS alone
	{"borg", "Borg", "Grün auf Schwarz, eigenes Layout und Schrift", {"#000000", "#061a0f", "#39ff6a", "#c2ff3d"}},
};

const Theme *findTheme(const std::string &id)
{
	for (const auto &t : kThemes)
		if (id == t.id)
			return &t;
	return nullptr;
}

class ThemeModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "theme";
		i.title = "Farbschemata";
		i.version = "1.0";
		i.features = {"themes"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		Json::Value s = ctx.settings().load();
		std::string id = s.get("theme", "").asString();
		theme_ = findTheme(id) ? id : kThemes[0].id;

		ctx.http().add("GET", "/settings/theme", [this](const evo::Request &) {
			std::lock_guard<std::mutex> l(m_);
			return evo::Response::json(stateJson());
		});
		ctx.http().add("PUT", "/settings/theme", [this](const evo::Request &r) {
			std::string id = r.body.get("theme", "").asString();
			if (!findTheme(id))
				return evo::Response::error(400, "unknown-theme", "Unbekanntes Farbschema: " + id);
			Json::Value state, e;
			{
				std::lock_guard<std::mutex> l(m_);
				theme_ = id;
				Json::Value s = ctx_->settings().load();
				s["theme"] = id;
				ctx_->settings().save(s);
				state = stateJson();
			}
			e["theme"] = id;
			ctx_->events().publish("theme", e);
			return evo::Response::json(state);
		});
		ctx.log().info("Farbschema " + theme_);
		return true;
	}

	void stop() override { ctx_ = nullptr; }

private:
	// m_ held
	Json::Value stateJson() const
	{
		Json::Value j;
		j["theme"] = theme_;
		Json::Value list(Json::arrayValue);
		for (const auto &t : kThemes) {
			Json::Value x;
			x["id"] = t.id;
			x["title"] = t.title;
			x["hint"] = t.hint;
			for (const char *c : t.colors)
				x["colors"].append(c);
			list.append(x);
		}
		j["themes"] = list;
		return j;
	}

	evo::Context *ctx_ = nullptr;
	std::mutex m_;
	std::string theme_;
};

} // namespace

EVO_MODULE(ThemeModule)
