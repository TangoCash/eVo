#include "m3u.h"

#include <cctype>
#include <cstdlib>
#include <sstream>

namespace evo {
namespace iptv {

namespace {

std::string trim(const std::string &s)
{
	size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
	return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

/** key="value" (or key=value) pairs of an #EXTINF / #EXTM3U line */
std::string attr(const std::string &line, const std::string &key)
{
	size_t p = 0;
	while ((p = line.find(key + "=", p)) != std::string::npos) {
		// a whole word: start of the line or after a space / comma / colon
		if (p > 0 && line[p - 1] != ' ' && line[p - 1] != ',' && line[p - 1] != ':' && line[p - 1] != '\t') {
			p += key.size();
			continue;
		}
		size_t v = p + key.size() + 1;
		if (v < line.size() && (line[v] == '"' || line[v] == '\'')) {
			char q = line[v];
			size_t e = line.find(q, v + 1);
			return line.substr(v + 1, e == std::string::npos ? std::string::npos : e - v - 1);
		}
		size_t e = line.find_first_of(" ,", v);
		return line.substr(v, e == std::string::npos ? std::string::npos : e - v);
	}
	return "";
}

/** the name after the attributes: after the first comma outside quotes */
std::string extinfName(const std::string &line)
{
	bool q = false;
	for (size_t i = 0; i < line.size(); i++) {
		if (line[i] == '"')
			q = !q;
		else if (line[i] == ',' && !q)
			return trim(line.substr(i + 1));
	}
	return "";
}

std::string urlDecode(const std::string &s)
{
	std::string o;
	for (size_t i = 0; i < s.size(); i++) {
		if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
			o += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16);
			i += 2;
		} else
			o += s[i] == '+' ? ' ' : s[i];
	}
	return o;
}

/** "User-Agent=x&Referer=y" → headers */
std::string kodiHeaders(const std::string &q)
{
	std::string h;
	std::stringstream ss(q);
	std::string kv;
	while (std::getline(ss, kv, '&')) {
		auto eq = kv.find('=');
		if (eq == std::string::npos)
			continue;
		h += urlDecode(kv.substr(0, eq)) + ": " + urlDecode(kv.substr(eq + 1)) + "\r\n";
	}
	return h;
}

} // namespace

bool parse(const std::string &text, Playlist &out)
{
	std::stringstream in(text);
	std::string line;
	bool any = false;
	Entry cur;
	bool haveInf = false;
	std::string grp;
	bool first = true;
	while (std::getline(in, line)) {
		if (first && line.size() >= 3 && (unsigned char)line[0] == 0xef && (unsigned char)line[1] == 0xbb && (unsigned char)line[2] == 0xbf)
			line = line.substr(3); // UTF-8 BOM
		first = false;
		line = trim(line);
		if (line.empty())
			continue;
		if (line.rfind("#EXTM3U", 0) == 0) {
			any = true;
			out.epgUrl = attr(line, "url-tvg");
			if (out.epgUrl.empty())
				out.epgUrl = attr(line, "x-tvg-url");
			auto c = out.epgUrl.find(','); // several: the first
			if (c != std::string::npos)
				out.epgUrl = out.epgUrl.substr(0, c);
		} else if (line.rfind("#EXTINF", 0) == 0) {
			any = true;
			cur = Entry();
			haveInf = true;
			cur.tvgId = attr(line, "tvg-id");
			cur.tvgName = attr(line, "tvg-name");
			cur.logo = attr(line, "tvg-logo");
			cur.group = attr(line, "group-title");
			std::string r = attr(line, "radio");
			cur.radio = r == "true" || r == "1";
			cur.name = extinfName(line);
			if (cur.name.empty())
				cur.name = cur.tvgName;
			if (cur.group.empty())
				cur.group = grp;
		} else if (line.rfind("#EXTGRP:", 0) == 0) {
			grp = trim(line.substr(8));
			if (haveInf && cur.group.empty())
				cur.group = grp;
		} else if (line.rfind("#EXTVLCOPT:", 0) == 0) {
			std::string o = line.substr(11);
			auto eq = o.find('=');
			if (eq == std::string::npos)
				continue;
			std::string k = o.substr(0, eq), v = o.substr(eq + 1);
			if (k == "http-user-agent")
				cur.headers += "User-Agent: " + v + "\r\n";
			else if (k == "http-referrer" || k == "http-referer")
				cur.headers += "Referer: " + v + "\r\n";
			else if (k == "http-origin")
				cur.headers += "Origin: " + v + "\r\n";
		} else if (line.rfind("#KODIPROP:", 0) == 0) {
			std::string o = line.substr(10);
			const std::string k = "inputstream.adaptive.stream_headers=";
			if (o.rfind(k, 0) == 0)
				cur.headers += kodiHeaders(o.substr(k.size()));
		} else if (line[0] == '#') {
			continue;
		} else {
			// the address
			Entry e = haveInf ? cur : Entry();
			std::string u = line;
			auto bar = u.find('|');
			if (bar != std::string::npos) {
				e.headers += kodiHeaders(u.substr(bar + 1));
				u = u.substr(0, bar);
			}
			e.url = u;
			if (e.name.empty())
				e.name = u.substr(u.rfind('/') + 1);
			out.entries.push_back(e);
			cur = Entry();
			haveInf = false;
		}
	}
	return any;
}

} // namespace iptv
} // namespace evo
