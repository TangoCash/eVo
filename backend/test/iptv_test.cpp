// M3U playlists as IPTV services write them: attributes, groups, VLC and
// Kodi header options, BOM and CRLF.
#include "../modules/iptv/m3u.h"

#include <cstdio>
#include <string>

using namespace evo::iptv;

static int failed = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failed++; } } while (0)
#define CHECK_STR(a, b) do { std::string _a = (a), _b = (b); if (_a != _b) { fprintf(stderr, "%s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, _a.c_str(), _b.c_str()); failed++; } } while (0)

int main()
{
	std::string text = "\xef\xbb\xbf#EXTM3U url-tvg=\"http://epg.example/guide.xml.gz,http://other\" x-tvg-url=\"ignored\"\r\n"
			   "#EXTINF:-1 tvg-id=\"DasErste.de\" tvg-name=\"Das Erste\" tvg-logo=\"http://logo/ard.png\" group-title=\"Vollprogramm, ÖR\",Das Erste HD\r\n"
			   "https://example.com/ard/master.m3u8\r\n"
			   "\r\n"
			   "#EXTINF:0 radio=\"true\",Radio Eins\n"
			   "#EXTGRP:Radio\n"
			   "#EXTVLCOPT:http-user-agent=Mozilla/5.0\n"
			   "#EXTVLCOPT:http-referrer=https://ref.example/\n"
			   "http://radio.example/stream.mp3\n"
			   "#EXTINF:-1 group-title=\"Kodi\",Kodi Kanal\n"
			   "https://kodi.example/a.m3u8|User-Agent=Kodi%2F20&Referer=https%3A%2F%2Fk.example\n"
			   "http://bare.example/live/stream.ts\n";
	Playlist p;
	CHECK(parse(text, p));
	CHECK_STR(p.epgUrl, "http://epg.example/guide.xml.gz");
	CHECK(p.entries.size() == 4);
	if (p.entries.size() == 4) {
		const Entry &a = p.entries[0];
		CHECK_STR(a.name, "Das Erste HD");
		CHECK_STR(a.tvgId, "DasErste.de");
		CHECK_STR(a.tvgName, "Das Erste");
		CHECK_STR(a.logo, "http://logo/ard.png");
		CHECK_STR(a.group, "Vollprogramm, ÖR"); // comma inside quotes
		CHECK_STR(a.url, "https://example.com/ard/master.m3u8");
		CHECK(!a.radio);
		const Entry &b = p.entries[1];
		CHECK_STR(b.name, "Radio Eins");
		CHECK(b.radio);
		CHECK_STR(b.group, "Radio");
		CHECK_STR(b.headers, "User-Agent: Mozilla/5.0\r\nReferer: https://ref.example/\r\n");
		const Entry &c = p.entries[2];
		CHECK_STR(c.url, "https://kodi.example/a.m3u8");
		CHECK_STR(c.headers, "User-Agent: Kodi/20\r\nReferer: https://k.example\r\n");
		const Entry &d = p.entries[3];
		CHECK_STR(d.name, "stream.ts");
		CHECK_STR(d.url, "http://bare.example/live/stream.ts");
		CHECK_STR(d.headers, "");
	}
	Playlist html, empty;
	CHECK(!parse("<html>not a playlist</html>\n", html));
	CHECK(!parse("", empty));
	if (failed) {
		fprintf(stderr, "iptv: %d checks failed\n", failed);
		return 1;
	}
	printf("iptv: ok\n");
	return 0;
}
