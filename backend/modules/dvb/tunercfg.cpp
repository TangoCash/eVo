#include "tunercfg.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <vector>

namespace evo {
namespace dvb {

namespace {

sec::Switch switchFrom(const std::string &s)
{
	if (s == "toneburst") return sec::Switch::ToneBurst;
	if (s == "diseqc-1.0") return sec::Switch::Diseqc10;
	if (s == "diseqc-1.1") return sec::Switch::Diseqc11;
	if (s == "diseqc-1.2") return sec::Switch::Diseqc12;
	if (s == "usals") return sec::Switch::Usals;
	if (s == "unicable") return sec::Switch::Unicable;
	if (s == "jess") return sec::Switch::Jess;
	return sec::Switch::None;
}

std::vector<int> ints(const std::string &s)
{
	std::vector<int> v;
	std::stringstream ss(s);
	std::string item;
	while (std::getline(ss, item, ','))
		v.push_back(std::atoi(item.c_str()));
	return v;
}

} // namespace

sec::Config secConfig(const Json::Value &cfg)
{
	sec::Config c;
	c.sw = switchFrom(cfg.get("switch", "none").asString());
	c.repeats = cfg.get("repeats", 0).asInt();
	c.order = cfg.get("order", "uncommitted-first").asString() == "committed-first" ? sec::Order::CommittedFirst
											  : sec::Order::UncommittedFirst;
	c.toneBurstAfter = cfg.get("toneBurstAfter", false).asBool();
	const Json::Value &u = cfg["unicable"];
	if (u.isObject()) {
		c.userBand = u.get("userBand", 1).asInt() - 1; // the UI counts from 1
		c.ubFreqMHz = u.get("frequency", 0).asUInt();
		c.pin = u.isMember("pin") ? u["pin"].asInt() : -1;
	}
	const Json::Value &p = cfg["positioner"];
	if (p.isObject()) {
		c.siteLatitude = p.get("latitude", 0.0).asDouble();
		c.siteLongitude = p.get("longitude", 0.0).asDouble();
		c.motorAt18V = p.get("motorAt18V", true).asBool();
	}
	return c;
}

const Json::Value *lnbFor(const Json::Value &cfg, int orbitalPosition)
{
	const Json::Value &l = cfg["lnbs"];
	if (!l.isArray())
		return nullptr;
	for (const auto &e : l)
		if (e.get("satellite", -10000).asInt() == orbitalPosition)
			return &e;
	return nullptr;
}

sec::Target secTarget(const Json::Value &cfg, const Json::Value &lnb)
{
	sec::Target t;
	t.orbitalPosition = lnb.get("satellite", 0).asInt();
	std::string type = lnb.get("lnb", "universal").asString();
	t.lnb.type = type == "single" ? sec::LnbType::Single : type == "c-band" ? sec::LnbType::CBand
			 : type == "custom"   ? sec::LnbType::Custom
					      : sec::LnbType::Universal;
	if (lnb.isMember("lofLow")) t.lnb.lofLow = lnb["lofLow"].asUInt() * 1000;
	if (lnb.isMember("lofHigh")) t.lnb.lofHigh = lnb["lofHigh"].asUInt() * 1000;
	if (lnb.isMember("lofSwitch")) t.lnb.lofSwitch = lnb["lofSwitch"].asUInt() * 1000;
	std::string pw = lnb.get("power", "auto").asString();
	t.lnb.power = pw == "13v" ? sec::Lnb::Power::V13 : pw == "18v" ? sec::Lnb::Power::V18 : pw == "off" ? sec::Lnb::Power::Off : sec::Lnb::Power::Auto;
	std::string tn = lnb.get("tone", "auto").asString();
	t.lnb.tone = tn == "on" ? sec::Lnb::Tone::On : tn == "off" ? sec::Lnb::Tone::Off : sec::Lnb::Tone::Auto;
	t.lnb.normalize();

	int input = lnb.get("input", 0).asInt();
	switch (switchFrom(cfg.get("switch", "none").asString())) {
	case sec::Switch::Diseqc11:
		// input = cascade input × 4 + committed port
		t.uncommitted = input / 4;
		t.committed = input % 4;
		break;
	case sec::Switch::Unicable:
	case sec::Switch::Jess:
		t.position = input;
		break;
	default:
		t.committed = input;
		break;
	}
	t.rotorIndex = lnb.get("rotorIndex", 0).asInt();
	return t;
}

std::map<std::string, std::string> readKeyValueFile(const std::string &path)
{
	std::map<std::string, std::string> m;
	std::ifstream f(path);
	std::string line;
	while (std::getline(f, line)) {
		if (line.empty() || line[0] == '#')
			continue;
		auto eq = line.find('=');
		if (eq == std::string::npos)
			continue;
		std::string v = line.substr(eq + 1);
		while (!v.empty() && (v.back() == '\r' || v.back() == ' '))
			v.pop_back();
		m[line.substr(0, eq)] = v;
	}
	return m;
}

Json::Value importNeutrino(const std::map<std::string, std::string> &conf, int adapter, int frontend)
{
	std::string pre = "fe" + std::to_string(adapter) + "_" + std::to_string(frontend) + "_";
	if (!conf.count(pre + "mode")) {
		if (adapter != 0)
			return Json::Value();
		pre = "fe" + std::to_string(frontend) + "_"; // before adapters were counted
		if (!conf.count(pre + "mode"))
			return Json::Value();
	}
	auto get = [&](const std::string &k, int def) {
		auto it = conf.find(pre + k);
		return it == conf.end() || it->second.empty() ? def : std::atoi(it->second.c_str());
	};

	Json::Value c(Json::objectValue);
	// neutrino: 0 unused, 1 independent, 2 master, 3 link (loop), 4 link (twin)
	int mode = get("mode", 1);
	c["mode"] = mode == 0 ? "off" : mode >= 3 ? "loop" : "sat";
	if (mode >= 3) {
		c["loopFrom"] = get("master", 0);
		c["fbcLink"] = mode == 4 ? "twin" : "loop";
	}

	// neutrino diseqc_t: 0 none, 1 mini, 2 SMATV, 3 1.0, 4 1.1, 5 1.2,
	// 6 advanced, 7 unicable, 8 unicable 2 (JESS)
	int type = get("diseqcType", 0);
	bool usals = get("use_usals", 0) != 0;
	const char *sw = "none";
	switch (type) {
	case 1: sw = "toneburst"; break;
	case 3: sw = "diseqc-1.0"; break;
	case 4: case 6: sw = "diseqc-1.1"; break;
	case 5: sw = usals ? "usals" : "diseqc-1.2"; break;
	case 7: sw = "unicable"; break;
	case 8: sw = "jess"; break;
	default: break;
	}
	c["switch"] = sw;
	c["repeats"] = get("diseqcRepeats", 0);
	if (type == 4 || type == 6)
		c["order"] = get("diseqc_order", 0) == 0 ? "uncommitted-first" : "committed-first";
	if (type == 7 || type == 8) {
		Json::Value u;
		u["userBand"] = get("uni_scr", 0) + 1;
		u["frequency"] = get("uni_freq", 0);
		int pin = get("uni_pin", 0);
		if (pin > 0 && pin < 0x100) // neutrino sends a PIN only for 1–255
			u["pin"] = pin;
		u["positions"] = type == 7 ? 2 : 4;
		c["unicable"] = u;
	}
	if (type == 5 && usals) {
		// the site is in neutrino.conf (gotoXX…), not frontend.conf
		Json::Value p;
		p["latitude"] = 0.0;
		p["longitude"] = 0.0;
		p["motorAt18V"] = true;
		c["positioner"] = p;
	}

	// fe…_position_<pos> = position, diseqc, commited, uncommited, motor,
	// order, lofLow, lofHigh, lofSwitch, use_in_scan, usals, configured
	Json::Value lnbs(Json::arrayValue);
	std::string posKey = pre + "position_";
	int maxPositions = 1;
	for (const auto &kv : conf) {
		if (kv.first.compare(0, posKey.size(), posKey) != 0)
			continue;
		std::vector<int> v = ints(kv.second);
		if (v.size() < 9)
			continue;
		if (v.size() >= 12 && !v[11]) // not configured
			continue;
		Json::Value l;
		l["satellite"] = v[0];
		int diseqc = v[1], committed = v[2], uncommitted = v[3];
		int input = 0;
		if (type == 4 || type == 6)
			input = (uncommitted >= 0 ? uncommitted : 0) * 4 + (committed >= 0 ? committed : diseqc >= 0 ? diseqc : 0);
		else
			input = diseqc >= 0 ? diseqc : 0;
		l["input"] = input;
		maxPositions = std::max(maxPositions, input + 1);
		if (v[4] > 0)
			l["rotorIndex"] = v[4];
		int lo = v[6], hi = v[7], swf = v[8];
		if (lo == 9750 && hi == 10600 && swf == 11700)
			l["lnb"] = "universal";
		else if (lo == 5150 && hi == 5150)
			l["lnb"] = "c-band";
		else if (lo == hi) {
			l["lnb"] = "single";
			l["lofLow"] = lo;
		} else {
			l["lnb"] = "custom";
			l["lofLow"] = lo;
			l["lofHigh"] = hi;
			l["lofSwitch"] = swf;
		}
		lnbs.append(l);
	}
	c["lnbs"] = lnbs;
	if (c.isMember("unicable"))
		c["unicable"]["positions"] = std::max(c["unicable"]["positions"].asInt(), maxPositions);
	if (type == 4 || type == 6)
		c["inputs"] = std::max(4, ((maxPositions + 3) / 4) * 4);
	return c;
}

Json::Value defaultConfig()
{
	Json::Value c;
	c["mode"] = "sat";
	c["switch"] = "none";
	Json::Value l;
	l["input"] = 0;
	l["satellite"] = 192;
	l["lnb"] = "universal";
	c["lnbs"].append(l);
	return c;
}

} // namespace dvb
} // namespace evo
