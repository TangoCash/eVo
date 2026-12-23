#include "waipu.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <memory>
#include <random>
#include <set>
#include <unordered_map>

namespace evo {
namespace waipu {

namespace {

const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

const char LICENSE_URL[] = "https://drm.wpstr.tv/license-proxy-widevine/cenc/?specConform=true";
const char PLAYER_AGENT[] = "waipu/4.1.0-bf2db044d (TV; Amazon; AFTT; waipu; FireOS 5.1.1)";

// jsoncpp throws on a wrong type: these give the default instead
std::string str(const Json::Value &o, const char *key)
{
	if (!o.isObject())
		return "";
	const Json::Value &v = o[key];
	return v.isString() || v.isNumeric() ? v.asString() : "";
}

bool flag(const Json::Value &o, const char *key, bool def)
{
	if (!o.isObject())
		return def;
	const Json::Value &v = o[key];
	return v.isBool() ? v.asBool() : def;
}

const Json::Value &child(const Json::Value &o, const char *key)
{
	static const Json::Value none;
	return o.isObject() ? o[key] : none;
}

void replaceAll(std::string &s, const std::string &from, const std::string &to)
{
	for (size_t p = 0; (p = s.find(from, p)) != std::string::npos; p += to.size())
		s.replace(p, from.size(), to);
}

} // namespace

std::string base64(const std::string &d)
{
	std::string o;
	for (size_t i = 0; i < d.size(); i += 3) {
		uint32_t v = (uint8_t)d[i] << 16;
		if (i + 1 < d.size())
			v |= (uint8_t)d[i + 1] << 8;
		if (i + 2 < d.size())
			v |= (uint8_t)d[i + 2];
		o += B64[v >> 18];
		o += B64[(v >> 12) & 63];
		o += i + 1 < d.size() ? B64[(v >> 6) & 63] : '=';
		o += i + 2 < d.size() ? B64[v & 63] : '=';
	}
	return o;
}

std::string unbase64(const std::string &t)
{
	std::string o;
	uint32_t v = 0;
	int bits = 0;
	for (char c : t) {
		if (c == '-')
			c = '+';
		else if (c == '_')
			c = '/';
		if (c == '=')
			break;
		const char *p = std::find(B64, B64 + 64, c);
		if (p == B64 + 64)
			continue;
		v = (v << 6) | (uint32_t)(p - B64);
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			o += (char)((v >> bits) & 0xff);
		}
	}
	return o;
}

Json::Value parseJson(const std::string &text)
{
	Json::Value v;
	Json::CharReaderBuilder b;
	std::unique_ptr<Json::CharReader> r(b.newCharReader());
	std::string err;
	if (text.empty() || !r->parse(text.data(), text.data() + text.size(), &v, &err))
		return Json::Value();
	return v;
}

std::string writeJson(const Json::Value &v)
{
	Json::StreamWriterBuilder w;
	w["indentation"] = "";
	w["emitUTF8"] = true;
	return Json::writeString(w, v);
}

std::string uuid()
{
	std::random_device rd;
	uint8_t b[16];
	for (auto &x : b)
		x = (uint8_t)rd();
	b[6] = (b[6] & 0x0f) | 0x40;
	b[8] = (b[8] & 0x3f) | 0x80;
	std::string o;
	for (int i = 0; i < 16; i++) {
		char h[3];
		snprintf(h, sizeof h, "%02x", b[i]);
		if (i == 4 || i == 6 || i == 8 || i == 10)
			o += '-';
		o += h;
	}
	return o;
}

Json::Value jwtPayload(const std::string &token)
{
	const size_t a = token.find('.');
	if (a == std::string::npos)
		return Json::Value();
	const size_t b = token.find('.', a + 1);
	return parseJson(unbase64(token.substr(a + 1, b == std::string::npos ? b : b - a - 1)));
}

bool parseLogin(const Json::Value &answer, Login &out)
{
	Login l;
	l.access = str(answer, "access_token");
	if (l.access.empty())
		return false;
	const Json::Value p = jwtPayload(l.access);
	l.userHandle = str(p, "userHandle");
	const Json::Value &exp = child(p, "exp");
	if (l.userHandle.empty() || !exp.isNumeric())
		return false;
	l.expires = exp.asInt64();
	l.refresh = str(answer, "refresh_token");
	const Json::Value &account = child(child(p, "userAssets"), "account");
	if (!flag(account, "free", false))
		l.subscription = str(account, "subscription");
	out = l;
	return true;
}

std::string drmParameters(const std::string &wvDevice, const std::string &userHandle)
{
	Json::Value j;
	if (!wvDevice.empty())
		j["wv_device"] = wvDevice;
	j["license_url"] = LICENSE_URL;
	Json::Value h(Json::arrayValue);
	auto add = [&](const char *name, const std::string &value) {
		Json::Value x;
		x[name] = value;
		h.append(x);
	};
	add("User-Agent", PLAYER_AGENT);
	add("Referer", "https://play.waipu.tv/");
	add("Origin", "https://play.waipu.tv");
	// spelled as waipu's own players send it
	add("dt-custom-data", base64("{\"merchant\" : \"exaring\", \"sessionId\" : \"default\", \"userId\" : \"" + userHandle + "\"}"));
	j["license_headers"] = h;
	return writeJson(j);
}

/* -------------------------------------------------------------- stations */

Json::Value Station::toJson() const
{
	Json::Value j;
	j["id"] = id;
	j["name"] = name;
	j["logoUrl"] = logoUrl;
	j["favorite"] = favorite;
	j["hd"] = hd;
	j["uhd"] = uhd;
	j["vod"] = vod;
	return j;
}

Station Station::fromJson(const Json::Value &j)
{
	Station s;
	s.id = str(j, "id");
	s.name = str(j, "name");
	s.logoUrl = str(j, "logoUrl");
	s.favorite = flag(j, "favorite", false);
	s.hd = flag(j, "hd", false);
	s.uhd = flag(j, "uhd", false);
	s.vod = flag(j, "vod", false);
	return s;
}

std::vector<Station> parseStations(const Json::Value &user, const Json::Value &config)
{
	std::vector<Station> out;
	const Json::Value &stations = child(config, "stations");
	if (!user.isArray() || !stations.isArray())
		return out;
	std::unordered_map<std::string, const Json::Value *> byId;
	for (const auto &s : stations)
		byId[str(s, "id")] = &s;
	std::set<std::string> seen;
	for (const auto &u : user) {
		Station s;
		s.id = str(u, "stationId");
		auto it = byId.find(s.id);
		const Json::Value &own = child(u, "userSettings");
		if (s.id.empty() || it == byId.end() || flag(u, "locked", false) || !flag(own, "visible", true) || !seen.insert(s.id).second)
			continue;
		const Json::Value &c = *it->second;
		s.name = str(u, "displayName");
		if (s.name.empty())
			s.name = str(c, "displayName");
		if (s.name.empty())
			s.name = s.id;
		s.favorite = flag(own, "favorite", false);
		std::string quality = str(u, "streamQuality");
		s.logoUrl = str(c, "logoTemplateUrl");
		replaceAll(s.logoUrl, "${streamQuality}", quality);
		replaceAll(s.logoUrl, "${shape}", "small");
		replaceAll(s.logoUrl, "${resolution}", "216x162");
		std::transform(quality.begin(), quality.end(), quality.begin(), ::tolower);
		s.uhd = quality == "uhd" || quality == "4k";
		s.hd = quality == "hd" || quality == "fhd";
		s.vod = flag(c, "newTv", false);
		out.push_back(s);
	}
	return out;
}

/* ----------------------------------------------------------------- guide */

std::vector<Programme> parseGrid(const Json::Value &grid)
{
	std::vector<Programme> out;
	if (!grid.isArray())
		return out;
	for (const auto &e : grid) {
		Programme p;
		p.id = str(e, "id");
		p.start = str(e, "startTime");
		p.stop = str(e, "stopTime");
		if (p.id.empty() || flag(e, "filler", false) || xmltvTime(p.start).empty() || xmltvTime(p.stop).empty())
			continue;
		p.title = str(e, "title");
		p.subtitle = str(e, "episodeTitle");
		p.genre = str(e, "genre");
		out.push_back(p);
	}
	return out;
}

void addDetails(Programme &p, const Json::Value &d)
{
	const Json::Value &series = child(d, "series");
	std::string number;
	const std::string season = str(series, "seasonNumber"), episode = str(series, "episodeNumber");
	if (!season.empty())
		number = "S" + season;
	if (!episode.empty())
		number += "E" + episode;
	if (p.subtitle.empty())
		p.subtitle = str(series, "episodeTitle");
	p.description = str(child(d, "textContent"), "descLong");
	if (!number.empty())
		p.description = number + (p.description.empty() ? "" : " – " + p.description);
	if (p.genre.empty())
		p.genre = str(child(d, "contentMeta"), "mainGenre");
}

std::string xmltvTime(const std::string &t)
{
	int y, mo, d, h, mi, s = 0;
	if (sscanf(t.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &s) < 5)
		return "";
	char b[80];
	snprintf(b, sizeof b, "%04d%02d%02d%02d%02d%02d +0000", y, mo, d, h, mi, s);
	return b;
}

std::string xmlEscape(const std::string &s)
{
	std::string o;
	for (char c : s) {
		switch (c) {
		case '&': o += "&amp;"; break;
		case '<': o += "&lt;"; break;
		case '>': o += "&gt;"; break;
		case '"': o += "&quot;"; break;
		default:
			if ((unsigned char)c >= 0x20 || c == '\n' || c == '\t')
				o += c;
		}
	}
	return o;
}

std::string xmltvChannel(const Station &s, std::vector<Programme> v)
{
	std::sort(v.begin(), v.end(), [](const Programme &a, const Programme &b) { return a.start < b.start; });
	const std::string id = xmlEscape(s.id) + ".waipu";
	std::string o = "<channel id=\"" + id + "\"><display-name>" + xmlEscape(s.name) + "</display-name></channel>\n";
	std::set<std::string> seen; // one across a slot's border is in both slots
	for (const auto &p : v) {
		if (!seen.insert(p.id).second)
			continue;
		o += "<programme channel=\"" + id + "\" start=\"" + xmltvTime(p.start) + "\" stop=\"" + xmltvTime(p.stop) + "\"><title>" + xmlEscape(p.title) + "</title>";
		if (!p.subtitle.empty())
			o += "<sub-title>" + xmlEscape(p.subtitle) + "</sub-title>";
		if (!p.description.empty())
			o += "<desc>" + xmlEscape(p.description) + "</desc>";
		if (!p.genre.empty())
			o += "<category>" + xmlEscape(p.genre) + "</category>";
		o += "</programme>\n";
	}
	return o;
}

} // namespace waipu
} // namespace evo
