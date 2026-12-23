// waipu.tv's formats: tokens, station lists, the grid as XMLTV.
#include "../modules/waiputv/waipu.h"

#include <cstdio>
#include <string>

using namespace evo::waipu;

static int failed = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failed++; } } while (0)
#define CHECK_STR(a, b) do { std::string _a = (a), _b = (b); if (_a != _b) { fprintf(stderr, "%s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, _a.c_str(), _b.c_str()); failed++; } } while (0)

int main()
{
	CHECK_STR(base64("a"), "YQ==");
	CHECK_STR(base64("ab"), "YWI=");
	CHECK_STR(base64("abc"), "YWJj");
	for (const std::string &s : {std::string("\xff\xfe\xfd\0x", 5), std::string("abcd")})
		CHECK_STR(unbase64(base64(s)), s);
	CHECK_STR(unbase64("__79"), "\xff\xfe\xfd"); // URL alphabet, no padding
	const std::string u = uuid();
	CHECK(u.size() == 36 && u[14] == '4' && (u[19] == '8' || u[19] == '9' || u[19] == 'a' || u[19] == 'b'));
	CHECK(uuid() != u);

	Login l;
	Json::Value a;
	a["access_token"] = "x." + base64(R"({"userHandle":"h-1","exp":1800000000,"userAssets":{"account":{"free":false,"subscription":"Perfect Plus"}}})") + ".sig";
	a["refresh_token"] = "r";
	CHECK(parseLogin(a, l));
	CHECK_STR(l.userHandle, "h-1");
	CHECK_STR(l.subscription, "Perfect Plus");
	CHECK_STR(l.refresh, "r");
	CHECK(l.expires == 1800000000);
	CHECK(!parseLogin(parseJson(R"({"error":"invalid_grant"})"), l));
	CHECK(!parseLogin(parseJson(R"({"access_token":"rubbish"})"), l));
	CHECK(!parseLogin(parseJson("<html>"), l));

	const Json::Value drm = parseJson(drmParameters("/var/a.wvd", "h-1"));
	CHECK_STR(drm["wv_device"].asString(), "/var/a.wvd");
	CHECK(drm["license_headers"].size() == 4);
	CHECK(!parseJson(drmParameters("", "h-1")).isMember("wv_device"));
	CHECK_STR(unbase64(drm["license_headers"][3]["dt-custom-data"].asString()), R"({"merchant" : "exaring", "sessionId" : "default", "userId" : "h-1"})");

	const Json::Value user = parseJson(R"([
		{"stationId":"rtl","displayName":"RTL","streamQuality":"hd","userSettings":{"favorite":true,"visible":true}},
		{"stationId":"ard","displayName":"Das Erste","streamQuality":null,"userSettings":null},
		{"stationId":"hidden","userSettings":{"visible":false}},
		{"stationId":"pay","locked":true},
		{"stationId":"gone"},
		{"stationId":"clip","displayName":"Clips"},
		{"stationId":"rtl"}, 7])");
	const Json::Value cfg = parseJson(R"({"stations":[
		{"id":"ard","feeds":[],"newTv":false,"logoTemplateUrl":null},
		{"id":"rtl","logoTemplateUrl":"https://i/rtl/${streamQuality}/${shape}?res=${resolution}"},
		{"id":"hidden"},{"id":"pay"},{"id":"clip","newTv":true,"feeds":["google_vod"]}]})");
	const auto st = parseStations(user, cfg);
	CHECK(st.size() == 3);
	if (st.size() == 3) {
		CHECK_STR(st[0].id, "rtl");
		CHECK_STR(st[0].logoUrl, "https://i/rtl/hd/small?res=216x162");
		CHECK(st[0].favorite && st[0].hd && !st[0].vod);
		CHECK(!st[1].favorite && st[1].logoUrl.empty());
		CHECK(st[2].vod);
		const Station back = Station::fromJson(st[0].toJson());
		CHECK(back.id == "rtl" && back.favorite && back.hd && back.logoUrl == st[0].logoUrl);
	}
	CHECK(parseStations(Json::Value(), cfg).empty());
	CHECK(parseStations(user, parseJson("[]")).empty());

	auto g = parseGrid(parseJson(R"([
		{"id":"2","startTime":"2026-12-22T20:00:00Z","stopTime":"2026-12-22T20:45:00Z","title":"B & C","episodeTitle":null},
		{"id":"1","startTime":"2026-12-22T19:15:00Z","stopTime":"2026-12-22T20:00:00Z","title":"A","episodeTitle":"Teil <1>","genre":"Serien"},
		{"id":"1","startTime":"2026-12-22T19:15:00Z","stopTime":"2026-12-22T20:00:00Z","title":"A"},
		{"id":"3","startTime":"2026-12-22T21:00:00Z","stopTime":"2026-12-22T22:00:00Z","title":"-","filler":true},
		{"id":"4","title":"no time"}])"));
	CHECK(g.size() == 3);
	if (g.size() == 3)
		addDetails(g[0], parseJson(R"({"series":{"seasonNumber":"5","episodeNumber":1,"episodeTitle":"E"},"textContent":{"descLong":"Text"},"contentMeta":{"mainGenre":"Film"}})"));
	CHECK_STR(xmltvChannel(st.empty() ? Station() : st[0], g),
		  "<channel id=\"rtl.waipu\"><display-name>RTL</display-name></channel>\n"
		  "<programme channel=\"rtl.waipu\" start=\"20261222191500 +0000\" stop=\"20261222200000 +0000\"><title>A</title><sub-title>Teil &lt;1&gt;</sub-title><category>Serien</category></programme>\n"
		  "<programme channel=\"rtl.waipu\" start=\"20261222200000 +0000\" stop=\"20261222204500 +0000\"><title>B &amp; C</title><sub-title>E</sub-title><desc>S5E1 – Text</desc><category>Film</category></programme>\n");

	if (failed)
		return 1;
	printf("waipu: all checks passed\n");
	return 0;
}
