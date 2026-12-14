// Themes of the interface. The interface owns the colours, fonts and layout
// (ui/src/styles/themes.css, one block per id); this module knows the
// themes, keeps the chosen one and its modifiers in theme.json and tells
// the interface.
//
// Modifiers, per theme (the fonts differ): the sizes of the text (the small
// steps of the type scale: hints, descriptions, labels) and of the titles
// (the large steps), in percent of the theme's own sizes.
//
// API: GET /settings/theme — {theme, text, titles, limits {min, max, step},
//          themes: [{id, title, hint, colors}]}; text and titles are the
//          chosen theme's
//      PUT /settings/theme {theme?, text?, titles?} — text and titles apply
//          to the theme after the change; event theme {theme, text, titles}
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
	// in the manner of Apple's tvOS: app icons on Home, focus as a lift
	{"cupertino", "Cupertino", "Schwarz und Systemblau, App-Kacheln wie auf dem Apple TV", {"#000000", "#1c1c1e", "#0a84ff", "#5e5ce6"}},
	// colours, fonts and layout: what a theme can change with CSS alone
	{"borg", "Borg", "Grün auf Schwarz, eigenes Layout und Schrift", {"#000000", "#061a0f", "#39ff6a", "#c2ff3d"}},
	// Victorian engineering: brass, copper, leather, engraved type, gears
	{"steampunk", "Steampunk", "Messing, Kupfer und Leder, gravierte Schrift und Zahnräder", {"#130d09", "#251a12", "#d6aa60", "#c0703f"}},
	// after the NI neutrino the box ran before: its default theme, menu
	// windows, infobar and channel list
	{"neutrino", "Neutrino", "Wie das Neutrino der Box: Schwarz, Grau und Orange, Menüfenster und Infobar", {"#000000", "#212121", "#fc6e12", "#9e9e9e"}},
};

// size modifiers in percent
const int kScaleMin = 80, kScaleMax = 140, kScaleStep = 5, kScaleDefault = 100;

const Theme *findTheme(const std::string &id)
{
	for (const auto &t : kThemes)
		if (id == t.id)
			return &t;
	return nullptr;
}

bool validScale(const Json::Value &v)
{
	if (!v.isInt())
		return false;
	int n = v.asInt();
	return n >= kScaleMin && n <= kScaleMax && n % kScaleStep == 0;
}

class ThemeModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "theme";
		i.title = "Farbschemata";
		i.version = "1.1";
		i.features = {"themes"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		settings_ = ctx.settings().load();
		if (!settings_.isObject())
			settings_ = Json::Value(Json::objectValue);
		std::string id = settings_.get("theme", "").asString();
		theme_ = findTheme(id) ? id : kThemes[0].id;

		ctx.http().add("GET", "/settings/theme", [this](const evo::Request &) {
			std::lock_guard<std::mutex> l(m_);
			return evo::Response::json(stateJson());
		});
		ctx.http().add("PUT", "/settings/theme", [this](const evo::Request &r) { return put(r.body); });
		ctx.log().info("Farbschema " + theme_ + ", Text " + std::to_string(scale("text")) + " %, Titel " +
			       std::to_string(scale("titles")) + " %");
		return true;
	}

	void stop() override { ctx_ = nullptr; }

private:
	evo::Response put(const Json::Value &b)
	{
		if (!b.isObject())
			return evo::Response::error(400, "bad-body", "JSON-Objekt erwartet");
		std::string id = b.get("theme", "").asString();
		if (b.isMember("theme") && !findTheme(id))
			return evo::Response::error(400, "unknown-theme", "Unbekanntes Farbschema: " + id);
		for (const char *k : {"text", "titles"})
			if (b.isMember(k) && !validScale(b[k]))
				return evo::Response::error(400, "bad-scale",
							    std::string(k) + ": " + std::to_string(kScaleMin) + " bis " + std::to_string(kScaleMax) +
								    " in Schritten von " + std::to_string(kScaleStep));
		Json::Value state, e;
		{
			std::lock_guard<std::mutex> l(m_);
			if (b.isMember("theme"))
				theme_ = id;
			settings_["theme"] = theme_;
			for (const char *k : {"text", "titles"})
				if (b.isMember(k))
					settings_["modifiers"][theme_][k] = b[k].asInt();
			ctx_->settings().save(settings_);
			state = stateJson();
			e["theme"] = theme_;
			e["text"] = scale("text");
			e["titles"] = scale("titles");
		}
		ctx_->events().publish("theme", e);
		return evo::Response::json(state);
	}

	// the chosen theme's modifier; m_ held (or at start)
	int scale(const char *k) const
	{
		const Json::Value &v = settings_["modifiers"][theme_][k];
		return validScale(v) ? v.asInt() : kScaleDefault;
	}

	// m_ held
	Json::Value stateJson() const
	{
		Json::Value j;
		j["theme"] = theme_;
		j["text"] = scale("text");
		j["titles"] = scale("titles");
		j["limits"]["min"] = kScaleMin;
		j["limits"]["max"] = kScaleMax;
		j["limits"]["step"] = kScaleStep;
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
	Json::Value settings_;
	std::string theme_;
};

} // namespace

EVO_MODULE(ThemeModule)
