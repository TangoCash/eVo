#include "xmltv.h"

#include <pugixml.hpp>
#include <zlib.h>

#include <cstdlib>
#include <cstring>
#include <ctime>

namespace evo {
namespace epg {

int64_t xmltvTime(const std::string &s)
{
	if (s.size() < 12)
		return 0;
	for (int i = 0; i < 12; i++)
		if (s[i] < '0' || s[i] > '9')
			return 0;
	auto n = [&](int at, int len) { return atoi(s.substr(at, len).c_str()); };
	struct tm tm;
	memset(&tm, 0, sizeof tm);
	tm.tm_year = n(0, 4) - 1900;
	tm.tm_mon = n(4, 2) - 1;
	tm.tm_mday = n(6, 2);
	tm.tm_hour = n(8, 2);
	tm.tm_min = n(10, 2);
	tm.tm_sec = s.size() >= 14 && isdigit((unsigned char)s[12]) ? n(12, 2) : 0;
	int64_t t = (int64_t)timegm(&tm);
	// the offset to UTC: "+0100", "-0500"; none = UTC
	size_t sign = s.find_first_of("+-", 12);
	if (sign != std::string::npos && sign + 5 <= s.size()) {
		int hh = atoi(s.substr(sign + 1, 2).c_str()), mm = atoi(s.substr(sign + 3, 2).c_str());
		int off = (hh * 60 + mm) * 60;
		t += s[sign] == '+' ? -off : off;
	}
	return t;
}

namespace {

std::string text(const pugi::xml_node &n)
{
	std::string s = n.child_value();
	size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
	return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

/** one complete element, "<channel …>…</channel>" or "<programme …/>" */
void element(const char *p, size_t len, const XmltvHandler &h)
{
	pugi::xml_document doc;
	if (!doc.load_buffer(p, len, pugi::parse_default | pugi::parse_fragment, pugi::encoding_utf8))
		return;
	pugi::xml_node n = doc.first_child();
	if (!strcmp(n.name(), "channel")) {
		if (!h.channel)
			return;
		std::vector<std::string> names;
		for (auto d : n.children("display-name")) {
			std::string t = text(d);
			if (!t.empty())
				names.push_back(t);
		}
		h.channel(n.attribute("id").as_string(), names);
	} else if (!strcmp(n.name(), "programme")) {
		if (!h.programme)
			return;
		XmltvProgramme pr;
		pr.channel = n.attribute("channel").as_string();
		pr.start = xmltvTime(n.attribute("start").as_string());
		pr.stop = xmltvTime(n.attribute("stop").as_string());
		pr.title = text(n.child("title"));
		pr.subtitle = text(n.child("sub-title"));
		pr.description = text(n.child("desc"));
		pr.category = text(n.child("category"));
		// <rating><value>12</value></rating> (FSK and the like)
		std::string r = text(n.child("rating").child("value"));
		if (!r.empty() && isdigit((unsigned char)r[0]))
			pr.rating = atoi(r.c_str());
		if (pr.start && !pr.channel.empty() && !pr.title.empty())
			h.programme(pr);
	}
}

/** hands each complete <channel>/<programme> at the front of `buf` to the
 *  handler and drops what is done; keeps an unfinished one */
void drain(std::string &buf, const XmltvHandler &h, bool last)
{
	size_t pos = 0;
	for (;;) {
		size_t a = buf.find('<', pos);
		if (a == std::string::npos) {
			pos = buf.size();
			break;
		}
		const char *tag = nullptr;
		if (!buf.compare(a, 9, "<channel ") || !buf.compare(a, 9, "<channel>"))
			tag = "channel";
		else if (!buf.compare(a, 11, "<programme ") || !buf.compare(a, 11, "<programme>"))
			tag = "programme";
		if (!tag) {
			// an element we skip (<tv>, comments …), or a start cut off at
			// the end of the buffer: keep that for the next chunk
			if (!last && buf.size() - a < 12) {
				pos = a;
				break;
			}
			pos = a + 1;
			continue;
		}
		std::string end = std::string("</") + tag + ">";
		size_t e = buf.find(end, a);
		size_t gt = buf.find('>', a);
		// "<programme … />": empty, nothing in it worth having
		if (gt != std::string::npos && gt > a && buf[gt - 1] == '/' && (e == std::string::npos || gt < e)) {
			pos = gt + 1;
			continue;
		}
		if (e == std::string::npos) {
			pos = a; // not complete yet
			break;
		}
		e += end.size();
		element(buf.data() + a, e - a, h);
		pos = e;
	}
	buf.erase(0, pos);
}

} // namespace

bool readXmltv(std::string data, const XmltvHandler &h, std::string &error)
{
	const bool gz = data.size() > 2 && (uint8_t)data[0] == 0x1f && (uint8_t)data[1] == 0x8b;
	if (!gz) {
		if (data.find("<tv") == std::string::npos) {
			error = "kein XMLTV";
			return false;
		}
		drain(data, h, true);
		return true;
	}
	z_stream z;
	memset(&z, 0, sizeof z);
	if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK) {
		error = "zlib";
		return false;
	}
	z.next_in = (Bytef *)data.data();
	z.avail_in = (uInt)data.size();
	std::string buf;
	char out[1 << 16];
	int ret = Z_OK;
	bool sawTv = false;
	while (ret != Z_STREAM_END) {
		z.next_out = (Bytef *)out;
		z.avail_out = sizeof out;
		ret = inflate(&z, Z_NO_FLUSH);
		if (ret != Z_OK && ret != Z_STREAM_END) {
			// a concatenated gzip member ends one stream: go on with the next
			if (ret == Z_BUF_ERROR && z.avail_in == 0)
				break;
			error = std::string("gzip: ") + (z.msg ? z.msg : "kaputt");
			inflateEnd(&z);
			return false;
		}
		buf.append(out, sizeof out - z.avail_out);
		if (!sawTv && buf.find("<tv") != std::string::npos)
			sawTv = true;
		drain(buf, h, false);
		if (ret == Z_STREAM_END && z.avail_in > 0) {
			inflateReset(&z);
			ret = Z_OK;
		}
	}
	inflateEnd(&z);
	drain(buf, h, true);
	if (!sawTv) {
		error = "kein XMLTV";
		return false;
	}
	return true;
}

} // namespace epg
} // namespace evo
