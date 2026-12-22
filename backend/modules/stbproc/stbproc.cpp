// The stbproc module: picture and sound settings of the box's driver in
// /proc/stb, as neutrino and enigma2 offer them (enigma2's AVSwitch and
// VideoEnhancement for the formats).
//
// - only what the box has: an entry whose file is missing is left out;
//   choices come from <file>_choices where the driver lists them
// - at its start neutrino writes aspect, policy, zapmode, the HDMI
//   colorimetry, the four picture controls and the AC3/DTS pass-through
//   (coreapi runVideo/runPsi/runAudio through libstb-hal's libarmbox);
//   evo writes the same at every start: its own setting (stbproc.json),
//   else neutrino's default. Those defaults are these entries' defaults.
// - every other entry the user did not change is not written: its value
//   is what /proc/stb holds now ("aktuelle Einstellungen als Standard"). A
//   change keeps the value it replaced as the entry's default.
// - what the user changed is written again at every start; reset writes
//   the default back.
//
// GET /api/settings/stbproc → { items: [...] }, PUT /api/settings/stbproc
// { "<id>": value | null } (null: back to its default), { "reset": true }
// (all). Entry: { id, group: video | audio | enhance, label, kind: choice
// | range, value, default, changed, choices?: [{value, label}], min?,
// max?, step?, unit? }. Labels are German, the interface translates them.
#include "module.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

using evo::Request;
using evo::Response;

enum class Kind {
	Choice,  // the file's text
	Delay,   // ms; the file: hex of ms * 90 (enigma2 AVSwitch)
	Pep,     // 0..256; the file: %08x of value << 8, then pep_apply
	PepRaw,  // the file: %08x of value, then pep_apply
};

struct Entry {
	const char *id, *group, *path, *label;
	Kind kind;
	// Choice: the values when the driver has no _choices file; value=label pairs
	std::vector<std::pair<const char *, const char *>> choices;
	int min = 0, max = 0, step = 1;
	const char *unit = nullptr;
};

const std::vector<Entry> &entries()
{
	static const std::vector<Entry> e = {
		// picture
		{"aspect", "video", "/proc/stb/video/aspect", "Bildformat des Fernsehers", Kind::Choice, {{"16:9", "16:9"}, {"4:3", "4:3"}}},
		{"policy", "video", "/proc/stb/video/policy", "4:3-Sendungen", Kind::Choice,
		 {{"letterbox", "Balken links und rechts"}, {"panscan", "Pan & Scan (oben/unten beschnitten)"}, {"bestfit", "Auf ganze Fläche strecken"}, {"nonlinear", "Nichtlinear strecken"}, {"auto", "Automatisch"}}},
		{"policy2", "video", "/proc/stb/video/policy2", "16:9-Sendungen auf 4:3", Kind::Choice,
		 {{"letterbox", "Balken oben und unten"}, {"panscan", "Pan & Scan (seitlich beschnitten)"}, {"bestfit", "Auf ganze Fläche strecken"}, {"nonlinear", "Nichtlinear strecken"}, {"auto", "Automatisch"}, {"policy", "Wie 4:3-Sendungen"}}},
		{"zapmode", "video", "/proc/stb/video/zapmode", "Bild beim Umschalten", Kind::Choice,
		 {{"mute", "Schwarz"}, {"hold", "Letztes Bild halten"}, {"mutetilllock", "Schwarz bis zum Empfang"}, {"holdtilllock", "Letztes Bild bis zum Empfang"}}},
		{"colorimetry", "video", "/proc/stb/video/hdmi_colorimetry", "HDMI-Farbraum", Kind::Choice,
		 {{"auto", "Automatisch"}, {"bt709", "BT.709"}, {"bt2020ncl", "BT.2020 NCL"}, {"bt2020cl", "BT.2020 CL"}}},
		{"colorspace", "video", "/proc/stb/video/hdmi_colorspace", "HDMI-Farbformat", Kind::Choice,
		 {{"auto", "Automatisch"}, {"rgb", "RGB"}, {"444", "YCbCr 4:4:4"}, {"422", "YCbCr 4:2:2"}, {"420", "YCbCr 4:2:0"}}},
		{"colordepth", "video", "/proc/stb/video/hdmi_colordepth", "HDMI-Farbtiefe", Kind::Choice,
		 {{"auto", "Automatisch"}, {"8bit", "8 Bit"}, {"10bit", "10 Bit"}, {"12bit", "12 Bit"}}},
		{"hdrtype", "video", "/proc/stb/video/hdmi_hdrtype", "HDR", Kind::Choice,
		 {{"auto", "Automatisch"}, {"none", "Aus"}, {"hdr10", "HDR10"}, {"hlg", "HLG"}, {"dolby", "Dolby Vision"}}},
		{"deinterlace", "video", "/proc/stb/vmpeg/deinterlace", "Deinterlacing", Kind::Choice,
		 {{"auto", "Automatisch"}, {"on", "An"}, {"off", "Aus"}, {"bob", "Bob"}}},
		{"preemphasis", "video", "/proc/stb/hdmi/preemphasis", "HDMI-Signalverstärkung", Kind::Choice, {{"off", "Aus"}, {"on", "An"}}},
		// sound
		{"ac3", "audio", "/proc/stb/audio/ac3", "Dolby Digital (AC3)", Kind::Choice, {{"downmix", "Stereo-Downmix"}, {"passthrough", "Durchreichen (Bitstream)"}}},
		{"ac3plus", "audio", "/proc/stb/audio/ac3plus", "Dolby Digital Plus", Kind::Choice,
		 {{"use_hdmi_caps", "Nach Fernseher"}, {"force_ac3", "Als AC3"}, {"multichannel", "Mehrkanal-PCM"}, {"downmix", "Stereo-Downmix"}, {"passthrough", "Durchreichen"}}},
		{"dts", "audio", "/proc/stb/audio/dts", "DTS", Kind::Choice, {{"downmix", "Stereo-Downmix"}, {"passthrough", "Durchreichen (Bitstream)"}}},
		{"aac", "audio", "/proc/stb/audio/aac", "AAC", Kind::Choice, {{"downmix", "Stereo-Downmix"}, {"passthrough", "Durchreichen"}}},
		{"aac_transcode", "audio", "/proc/stb/audio/aac_transcode", "AAC umwandeln", Kind::Choice, {{"off", "Aus"}, {"ac3", "In AC3"}, {"dts", "In DTS"}}},
		{"delay_bitstream", "audio", "/proc/stb/audio/audio_delay_bitstream", "Tonverzögerung Bitstream", Kind::Delay, {}, 0, 1000, 25, "ms"},
		{"delay_pcm", "audio", "/proc/stb/audio/audio_delay_pcm", "Tonverzögerung PCM", Kind::Delay, {}, 0, 1000, 25, "ms"},
		{"surround", "audio", "/proc/stb/audio/3dsurround", "3D-Surround", Kind::Choice,
		 {{"disabled", "Aus"}, {"center", "Mitte"}, {"wide", "Breit"}, {"extrawide", "Extra breit"}}},
		{"surround_limiter", "audio", "/proc/stb/audio/3dsurround_softlimiter", "3D-Surround-Begrenzer", Kind::Choice, {{"disabled", "Aus"}, {"enabled", "An"}}},
		{"avl", "audio", "/proc/stb/audio/autovolumelevel", "Automatische Lautstärke (AVL)", Kind::Choice, {{"disabled", "Aus"}, {"enabled", "An"}}},
		// picture enhancement (enigma2 VideoEnhancement)
		{"brightness", "enhance", "/proc/stb/vmpeg/0/pep_brightness", "Helligkeit", Kind::Pep, {}, 0, 256, 8},
		{"contrast", "enhance", "/proc/stb/vmpeg/0/pep_contrast", "Kontrast", Kind::Pep, {}, 0, 256, 8},
		{"saturation", "enhance", "/proc/stb/vmpeg/0/pep_saturation", "Farbsättigung", Kind::Pep, {}, 0, 256, 8},
		{"hue", "enhance", "/proc/stb/vmpeg/0/pep_hue", "Farbton", Kind::Pep, {}, 0, 256, 8},
		{"sharpness", "enhance", "/proc/stb/vmpeg/0/pep_sharpness", "Schärfe", Kind::Pep, {}, 0, 256, 8},
		{"scaler_sharpness", "enhance", "/proc/stb/vmpeg/0/pep_scaler_sharpness", "Skalierer-Schärfe", Kind::PepRaw, {}, 0, 26, 1},
		{"dynamic_contrast", "enhance", "/proc/stb/vmpeg/0/pep_dynamic_contrast", "Dynamischer Kontrast", Kind::Pep, {}, 0, 256, 8},
		{"block_noise", "enhance", "/proc/stb/vmpeg/0/pep_block_noise_reduction", "Blockrauschen mindern", Kind::PepRaw, {}, 0, 5, 1},
		{"mosquito_noise", "enhance", "/proc/stb/vmpeg/0/pep_mosquito_noise_reduction", "Moskitorauschen mindern", Kind::PepRaw, {}, 0, 5, 1},
		{"contour_removal", "enhance", "/proc/stb/vmpeg/0/pep_digital_contour_removal", "Konturen glätten", Kind::PepRaw, {}, 0, 5, 1},
		{"auto_flesh", "enhance", "/proc/stb/vmpeg/0/pep_auto_flesh", "Hauttöne", Kind::PepRaw, {}, 0, 4, 1},
		{"green_boost", "enhance", "/proc/stb/vmpeg/0/pep_green_boost", "Grün verstärken", Kind::PepRaw, {}, 0, 4, 1},
		{"blue_boost", "enhance", "/proc/stb/vmpeg/0/pep_blue_boost", "Blau verstärken", Kind::PepRaw, {}, 0, 4, 1},
	};
	return e;
}

/** What neutrino writes at its start with its defaults (neutrino.cpp
 *  loadSetup), by entry. The strings are libarmbox's tables (video.cpp setAspectRatio, SetControl,
 *  SetHDMIColorimetry; audio.cpp SetHdmiDD, SetSpdifDD); its policy table
 *  is off by one against the enum, so video_43mode 1 (letterbox) writes
 *  "panscan" — the same here. Brightness and the like go as value << 8. */
std::map<std::string, Json::Value> neutrinoStartup()
{
	return {
		{"aspect", "16:9"},         // video_Format DISPLAY_AR_16_9
		{"policy", "panscan"},      // video_43mode DISPLAY_AR_MODE_LETTERBOX (1)
		{"zapmode", "mute"},        // zappingmode 0
		{"colorimetry", "auto"},    // hdmi_colorimetry HDMI_COLORIMETRY_AUTO
		{"brightness", 128},        // video_psi_brightness
		{"contrast", 128},          // video_psi_contrast
		{"saturation", 128},        // video_psi_saturation
		{"hue", 128},               // video_psi_tint
		{"ac3", "downmix"},         // ac3_pass 0
		{"dts", "downmix"},         // dts_pass 0
	};
}

std::string readFile(const std::string &p)
{
	std::ifstream f(p);
	std::stringstream s;
	s << f.rdbuf();
	std::string v = s.str();
	while (!v.empty() && (v.back() == '\n' || v.back() == ' ' || v.back() == '\0'))
		v.pop_back();
	return v;
}

bool writeFile(const std::string &p, const std::string &v)
{
	FILE *f = fopen(p.c_str(), "w");
	if (!f)
		return false;
	bool ok = fputs(v.c_str(), f) >= 0;
	return fclose(f) == 0 && ok;
}

class StbProcModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "stbproc";
		i.title = "Bild & Ton der Box (/proc/stb)";
		i.version = "0.1";
		i.features = {"stbproc"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		for (const auto &e : entries())
			if (access(e.path, F_OK) == 0)
				present_.push_back(&e);
		if (present_.empty()) {
			ctx.log().info("/proc/stb: keine Bild- und Toneinstellungen");
			return false;
		}
		settings_ = ctx.settings().load();
		startup_ = neutrinoStartup();
		// what the user changed, else what neutrino writes at its start
		int n = 0;
		for (const auto *e : present_) {
			if (settings_["values"].isMember(e->id)) {
				if (put(*e, settings_["values"][e->id]))
					n++;
			} else if (startup_.count(e->id) && !put(*e, startup_[e->id]))
				ctx.log().warn(std::string("/proc/stb: ") + e->id + " nicht gesetzt");
		}
		ctx.log().info(std::to_string(present_.size()) + " Einstellungen in /proc/stb, " + std::to_string(n) + " geändert");
		auto &h = ctx.http();
		h.add("GET", "/settings/stbproc", [this](const Request &) {
			std::lock_guard<std::mutex> l(m_);
			return Response::json(json());
		});
		h.add("PUT", "/settings/stbproc", [this](const Request &r) {
			Response res = change(r.body);
			// the player: passthrough on or off changes its level
			ctx_->events().publish("stbproc", Json::Value(Json::objectValue));
			return res;
		});
		return true;
	}

private:
	/* ------------------------------------------------------ the files */

	Json::Value get(const Entry &e)
	{
		std::string v = readFile(e.path);
		switch (e.kind) {
		case Kind::Choice:
			return v;
		case Kind::Delay:
			return (Json::Int)(strtol(v.c_str(), nullptr, 16) / 90);
		case Kind::Pep:
			return (Json::Int)(strtol(v.c_str(), nullptr, 16) >> 8);
		case Kind::PepRaw:
			return (Json::Int)strtol(v.c_str(), nullptr, 16);
		}
		return Json::Value();
	}

	std::vector<std::string> choicesOf(const Entry &e)
	{
		std::vector<std::string> out;
		std::istringstream s(readFile(std::string(e.path) + "_choices"));
		std::string w;
		while (s >> w)
			out.push_back(w);
		if (out.empty())
			for (const auto &c : e.choices)
				out.push_back(c.first);
		return out;
	}

	/** false: not a value of the entry, or the driver refused it */
	bool put(const Entry &e, const Json::Value &v)
	{
		char b[32];
		switch (e.kind) {
		case Kind::Choice: {
			std::string s = v.asString();
			auto c = choicesOf(e);
			if (std::find(c.begin(), c.end(), s) == c.end())
				return false;
			return writeFile(e.path, s);
		}
		case Kind::Delay:
			if (!v.isInt() || v.asInt() < e.min || v.asInt() > e.max)
				return false;
			snprintf(b, sizeof b, "%x", v.asInt() * 90);
			return writeFile(e.path, b);
		case Kind::Pep:
		case Kind::PepRaw: {
			if (!v.isInt() || v.asInt() < e.min || v.asInt() > e.max)
				return false;
			unsigned x = (unsigned)v.asInt() << (e.kind == Kind::Pep ? 8 : 0);
			snprintf(b, sizeof b, "%08x", x);
			bool ok = writeFile(e.path, b);
			writeFile("/proc/stb/vmpeg/0/pep_apply", "1");
			return ok;
		}
		}
		return false;
	}

	/* ------------------------------------------------------ the routes */

	Json::Value json()
	{
		Json::Value items(Json::arrayValue);
		for (const auto *e : present_) {
			Json::Value j;
			j["id"] = e->id;
			j["group"] = e->group;
			j["label"] = e->label;
			Json::Value v = get(*e);
			j["value"] = v;
			bool changed = settings_["values"].isMember(e->id);
			j["changed"] = changed;
			j["default"] = startup_.count(e->id) ? startup_[e->id] : changed ? settings_["defaults"].get(e->id, v) : v;
			if (e->kind == Kind::Choice) {
				j["kind"] = "choice";
				j["choices"] = Json::arrayValue;
				for (const auto &c : choicesOf(*e)) {
					Json::Value o;
					o["value"] = c;
					o["label"] = c;
					for (const auto &k : e->choices)
						if (c == k.first)
							o["label"] = k.second;
					j["choices"].append(o);
				}
			} else {
				j["kind"] = "range";
				j["min"] = e->min;
				j["max"] = e->max;
				j["step"] = e->step;
				if (e->unit)
					j["unit"] = e->unit;
			}
			items.append(j);
		}
		Json::Value out;
		out["items"] = items;
		return out;
	}

	Response change(const Json::Value &b)
	{
		std::lock_guard<std::mutex> l(m_);
		std::vector<std::string> ids;
		if (b.get("reset", false).asBool()) {
			for (const auto *e : present_)
				if (settings_["values"].isMember(e->id))
					ids.push_back(e->id);
		} else
			ids = b.getMemberNames();
		for (const auto &id : ids) {
			const Entry *e = nullptr;
			for (const auto *x : present_)
				if (id == x->id)
					e = x;
			if (!e)
				return Response::error(404, "unknown", "Unbekannte Einstellung: " + id);
			bool reset = b.get("reset", false).asBool() || b[id].isNull();
			if (reset) {
				if (!settings_["values"].isMember(id))
					continue;
				put(*e, startup_.count(id) ? startup_[id] : settings_["defaults"][id]);
				settings_["values"].removeMember(id);
				settings_["defaults"].removeMember(id);
				continue;
			}
			// the value it replaces, the first time: what reset goes back to
			Json::Value before = get(*e);
			if (!put(*e, b[id]))
				return Response::error(400, "bad-value", id + ": ungültiger Wert");
			if (!startup_.count(id) && !settings_["defaults"].isMember(id))
				settings_["defaults"][id] = before;
			settings_["values"][id] = b[id];
			ctx_->log().info("/proc/stb: " + id + " = " + b[id].toStyledString().substr(0, 40));
		}
		ctx_->settings().save(settings_);
		return Response::json(json());
	}

	evo::Context *ctx_ = nullptr;
	std::vector<const Entry *> present_;
	std::mutex m_;
	Json::Value settings_; // values: what the user set; defaults: what each replaced
	std::map<std::string, Json::Value> startup_; // what neutrino writes at its start
};

} // namespace

EVO_MODULE(StbProcModule)
