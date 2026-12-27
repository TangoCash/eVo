// Host test of the channels module (build/modules/channels.so) against a
// small zapit directory: the import when evo has no lists (services.json,
// bouquets.json written, favourites from neutrino's "Favoriten"), then
// POST /channels/import with "merge" and "overwrite" after neutrino's lists
// changed.
//   build/test/channels_test <dir with channels.so>
#include "core.h"
#include "evo/services/channels.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <sys/stat.h>
#include <ctime>
#include <unistd.h>

static int failures = 0;
#define CHECK(c)                                                              \
	do {                                                                      \
		if (!(c)) {                                                           \
			std::cerr << __FILE__ << ":" << __LINE__ << ": FAILED: " #c "\n"; \
			failures++;                                                       \
		}                                                                     \
	} while (0)

using namespace evo;

/* the clock of this program and of the module, to be put forward */
static time_t ahead = 0;
extern "C" time_t time(time_t *t) noexcept
{
	struct timespec ts;
	clock_gettime(CLOCK_REALTIME, &ts);
	time_t now = ts.tv_sec + ahead;
	if (t)
		*t = now;
	return now;
}

static std::string tempDir()
{
	char tmpl[] = "/tmp/evo-channels-test-XXXXXX";
	return mkdtemp(tmpl);
}

static void write(const std::string &path, const std::string &text)
{
	std::ofstream(path) << text;
}

static bool exists(const std::string &p)
{
	struct stat st;
	return stat(p.c_str(), &st) == 0;
}

static Request req(const std::string &method, const std::string &path, Json::Value body = Json::Value())
{
	Request r;
	r.method = method;
	r.path = path.substr(0, path.find('?'));
	if (path.find('?') != std::string::npos) {
		std::string q = path.substr(path.find('?') + 1);
		r.query[q.substr(0, q.find('='))] = q.substr(q.find('=') + 1);
	}
	r.body = body;
	return r;
}

// Das Erste HD and arte HD on one transponder, ZDF HD on another, a radio
// channel; ids s192-1-3fb-283d, s192-1-3fb-283e, s192-1-3f3-2b66, s192-1-3fb-2feb
static const char *services1 = R"(<?xml version="1.0" encoding="UTF-8"?>
<zapit api="4">
	<sat name="Astra 19.2E" position="192" diseqc="-1" uncommited="-1">
		<TS id="03fb" on="0001" frq="11494000" inv="2" sr="22000000" fec="3" pol="0" mod="2" sys="1">
			<S i="283d" n="Das Erste HD" v="1601" a="1602" p="1601" pmt="1600" tx="1603" t="19" vt="1" s="0" num="1" f="0"/>
			<S i="283e" n="arte HD" v="1611" a="1612" p="1611" pmt="1610" t="19" vt="1" s="0" num="5" f="0"/>
			<S i="2feb" n="Bayern 3" a="1702" p="1702" pmt="1700" t="2" s="0" num="1" f="0"/>
		</TS>
		<TS id="03f3" on="0001" frq="11362000" inv="2" sr="22000000" fec="2" pol="0" mod="2" sys="1">
			<S i="2b66" n="ZDF HD" v="6110" a="6120" p="6110" pmt="6100" t="19" vt="1" s="0" num="2" f="0"/>
		</TS>
	</sat>
</zapit>
)";

static const char *ubouquets1 = R"(<?xml version="1.0" encoding="UTF-8"?>
<zapit>
	<Bouquet name="Favoriten" hidden="0" locked="0">
		<S i="2b66" t="3f3" on="1" s="192" frq="11362" n="ZDF HD"/>
	</Bouquet>
	<Bouquet name="Kultur" hidden="0" locked="0">
		<S i="283e" t="3fb" on="1" s="192" frq="11494" n="arte HD"/>
	</Bouquet>
	<Bouquet name="Versteckt" hidden="1" locked="0">
		<S i="283d" t="3fb" on="1" s="192" frq="11494" n="Das Erste HD"/>
	</Bouquet>
</zapit>
)";

static const char *bouquets1 = R"(<?xml version="1.0" encoding="UTF-8"?>
<zapit>
	<Bouquet type="0" bqID="0" name="ARD" hidden="0" locked="0">
		<S i="283d" t="3fb" on="1" s="192" frq="11494"/>
		<S i="2feb" t="3fb" on="1" s="192" frq="11494"/>
	</Bouquet>
</zapit>
)";

// after a scan in neutrino: 3sat HD new on ZDF's transponder, ZDF HD renamed,
// arte HD gone from "Kultur" but 3sat HD there, a new list, 3sat in the favourites
static const char *services2 = R"(<?xml version="1.0" encoding="UTF-8"?>
<zapit api="4">
	<sat name="Astra 19.2E" position="192" diseqc="-1" uncommited="-1">
		<TS id="03fb" on="0001" frq="11494000" inv="2" sr="22000000" fec="3" pol="0" mod="2" sys="1">
			<S i="283d" n="Das Erste HD" t="19" s="0" num="1" f="0"/>
		</TS>
		<TS id="03f3" on="0001" frq="11362000" inv="2" sr="22000000" fec="2" pol="0" mod="2" sys="1">
			<S i="2b66" n="ZDF HD neu" t="19" s="0" num="2" f="0"/>
			<S i="2b8e" n="3sat HD" t="19" s="0" num="3" f="0"/>
		</TS>
	</sat>
</zapit>
)";

static const char *ubouquets2 = R"(<?xml version="1.0" encoding="UTF-8"?>
<zapit>
	<Bouquet name="Favoriten" hidden="0" locked="0">
		<S i="2b66" t="3f3" on="1" s="192" frq="11362"/>
		<S i="2b8e" t="3f3" on="1" s="192" frq="11362"/>
	</Bouquet>
	<Bouquet name="Kultur" hidden="0" locked="0">
		<S i="2b8e" t="3f3" on="1" s="192" frq="11362"/>
	</Bouquet>
	<Bouquet name="Neu" hidden="0" locked="0">
		<S i="283d" t="3fb" on="1" s="192" frq="11494"/>
	</Bouquet>
</zapit>
)";

int main(int argc, char **argv)
{
	std::string from = argc > 1 ? argv[1] : "build/modules";
	std::string mods = tempDir(), conf = tempDir(), zapit = tempDir();
	// only the channels module: the others would look for devices
	{
		std::ifstream in(from + "/channels.so", std::ios::binary);
		std::ofstream out(mods + "/channels.so", std::ios::binary);
		out << in.rdbuf();
	}
	write(zapit + "/services.xml", services1);
	write(zapit + "/ubouquets.xml", ubouquets1);
	write(zapit + "/bouquets.xml", bouquets1);
	Json::Value settings;
	settings["importFrom"] = zapit;
	{
		Json::StreamWriterBuilder wb;
		std::ofstream(conf + "/channels.json") << Json::writeString(wb, settings);
	}
	std::string data = conf + "/channels";
	mkdir(data.c_str(), 0755);
	// an earlier evo's copy of zapit's files: removed with the import
	write(data + "/services.xml", services1);

	RouteTable routes;
	EventBus events;
	ServiceRegistry services;
	ModuleHost::Paths p;
	p.modules = mods;
	p.config = p.data = conf;
	ModuleHost host(p, routes, events, services);
	CHECK(host.loadDirectory() == 1);
	host.startAll();
	CHECK(host.running("channels"));

	/* ---- evo had no lists: neutrino's */
	CHECK(exists(data + "/services.json"));
	CHECK(exists(data + "/bouquets.json"));
	CHECK(!exists(data + "/services.xml"));
	Response r = routes.dispatch(req("GET", "/api/bouquets"));
	CHECK(r.status == 200);
	// fav, u1 (Favoriten), u2 (Kultur), p1 (ARD), all-tv last; the hidden list not
	std::vector<std::string> ids;
	for (const auto &b : r.body)
		ids.push_back(b["id"].asString());
	CHECK((ids == std::vector<std::string>{"fav", "u1-tv", "u2-tv", "p1-tv", "all-tv"}));
	CHECK(r.body[2]["kind"].asString() == "user" && r.body[3]["kind"].asString() == "provider");
	r = routes.dispatch(req("GET", "/api/bouquets/fav/channels"));
	CHECK(r.body.size() == 1 && r.body[0]["name"].asString() == "ZDF HD");
	r = routes.dispatch(req("GET", "/api/bouquets/all-tv/channels"));
	CHECK(r.body.size() == 3 && r.body[0]["name"].asString() == "Das Erste HD");
	r = routes.dispatch(req("GET", "/api/bouquets?radio=true"));
	CHECK(r.body.size() == 2 && r.body[0]["id"].asString() == "p1-radio" && r.body[1]["id"].asString() == "all-radio");
	r = routes.dispatch(req("GET", "/api/bouquets?mode=radio"));
	CHECK(r.body.size() == 2 && r.body[0]["id"].asString() == "p1-radio");
	// no playlists: the IPTV mode has its (empty) all list only
	r = routes.dispatch(req("GET", "/api/bouquets?mode=iptv"));
	CHECK(r.body.size() == 1 && r.body[0]["id"].asString() == "all-iptv" && r.body[0]["count"].asInt() == 0);
	r = routes.dispatch(req("GET", "/api/channels/import"));
	CHECK(r.body["mode"].asString() == "first" && r.body["channels"].asInt() == 4 && r.body["available"].asBool());

	/* ---- the lists from evo's own files after a restart */
	host.stopAll();
	host.startAll();
	CHECK(host.running("channels"));
	r = routes.dispatch(req("GET", "/api/bouquets/u2-tv/channels"));
	CHECK(r.body.size() == 1 && r.body[0]["name"].asString() == "arte HD");
	r = routes.dispatch(req("GET", "/api/channels/s192-1-3fb-283d"));
	CHECK(r.status == 200 && r.body["position"].asString() == "19.2°E");

	/* ---- a scan in neutrino, then merge */
	write(zapit + "/services.xml", services2);
	write(zapit + "/ubouquets.xml", ubouquets2);
	unlink((zapit + "/bouquets.xml").c_str());
	Json::Value b;
	b["mode"] = "sideways";
	CHECK(routes.dispatch(req("POST", "/api/channels/import", b)).status == 400);
	b["mode"] = "merge";
	r = routes.dispatch(req("POST", "/api/channels/import", b));
	CHECK(r.status == 200);
	CHECK(r.body["channelsAdded"].asInt() == 1);   // 3sat HD
	CHECK(r.body["channelsUpdated"].asInt() == 1); // ZDF HD renamed
	CHECK(r.body["listsAdded"].asInt() == 1);      // Neu
	CHECK(r.body["listsGrown"].asInt() == 2);      // Favoriten, Kultur
	CHECK(r.body["favoritesAdded"].asInt() == 1);  // 3sat HD
	CHECK(r.body["channels"].asInt() == 5);        // arte HD and Bayern 3 stay
	r = routes.dispatch(req("GET", "/api/bouquets/u2-tv/channels"));
	CHECK(r.body.size() == 2 && r.body[0]["name"].asString() == "arte HD" && r.body[1]["name"].asString() == "3sat HD");
	r = routes.dispatch(req("GET", "/api/bouquets/fav/channels"));
	CHECK(r.body.size() == 2 && r.body[0]["name"].asString() == "ZDF HD neu");
	r = routes.dispatch(req("GET", "/api/bouquets"));
	ids.clear();
	for (const auto &x : r.body)
		ids.push_back(x["id"].asString());
	// the hidden list keeps its id (u3), the new one follows it
	CHECK((ids == std::vector<std::string>{"fav", "u1-tv", "u2-tv", "p1-tv", "u4-tv", "all-tv"}));

	/* ---- overwrite: neutrino's lists only, evo's favourites as far as left */
	b["mode"] = "overwrite";
	r = routes.dispatch(req("POST", "/api/channels/import", b));
	CHECK(r.status == 200 && r.body["channels"].asInt() == 3 && r.body["lists"].asInt() == 3);
	r = routes.dispatch(req("GET", "/api/bouquets/u2-tv/channels"));
	CHECK(r.body.size() == 1 && r.body[0]["name"].asString() == "3sat HD");
	CHECK(routes.dispatch(req("GET", "/api/channels/s192-1-3fb-283e")).status == 404); // arte HD gone
	r = routes.dispatch(req("GET", "/api/bouquets/fav/channels"));
	CHECK(r.body.size() == 2);
	r = routes.dispatch(req("GET", "/api/channels/import"));
	CHECK(r.body["mode"].asString() == "overwrite");

	/* ---- a channel scan (dvb: ChannelList::applyScan) */
	auto *list = services.get<evo::services::ChannelList>("channels");
	CHECK(list);
	if (list) {
		r = routes.dispatch(req("GET", "/api/channels/s192-1-3f3-2b66"));
		int zdfNumber = r.body["number"].asInt();
		evo::services::Transponder tp;
		tp.delivery = evo::services::Transponder::Delivery::DvbS2;
		tp.orbitalPosition = 192;
		tp.frequency = 11362000;
		tp.symbolRate = 22000000;
		tp.tsid = 0x3f3;
		tp.onid = 1;
		auto chan = [&tp](uint16_t sid, const char *name) {
			evo::services::Channel c;
			c.tp = tp;
			c.sid = sid;
			c.serviceType = 0x19;
			c.name = name;
			c.provider = "ZDFvision";
			return c;
		};
		std::vector<evo::services::Channel> found = {chan(0x2b66, "ZDF HD"), chan(0x2b7a, "ZDFinfo HD")};
		evo::services::ScanResult sr;
		std::string err;
		CHECK(list->applyScan(found, {}, sr, err));
		CHECK(sr.added == 1 && sr.updated == 1 && sr.removed == 0 && sr.listsAdded == 1);
		r = routes.dispatch(req("GET", "/api/channels/s192-1-3f3-2b66"));
		CHECK(r.body["name"].asString() == "ZDF HD" && r.body["number"].asInt() == zdfNumber); // number kept
		CHECK(routes.dispatch(req("GET", "/api/channels/s192-1-3f3-2b7a")).status == 200);
		r = routes.dispatch(req("GET", "/api/bouquets"));
		bool provider = false;
		for (const auto &x : r.body)
			provider |= x["name"].asString() == "[E019.2] ZDFvision" && x["kind"].asString() == "provider";
		CHECK(provider);
		// nothing found: nothing removed, whatever `replace` says
		sr = evo::services::ScanResult();
		CHECK(list->applyScan({}, {"s192"}, sr, err) && sr.removed == 0);
		CHECK(routes.dispatch(req("GET", "/api/channels/s192-1-3f3-2b66")).status == 200);
		// replace: 19.2E's channels not found again go
		sr = evo::services::ScanResult();
		CHECK(list->applyScan({chan(0x2b7a, "ZDFinfo HD")}, {"s192"}, sr, err));
		CHECK(sr.removed == 3 && sr.added == 0);
		CHECK(routes.dispatch(req("GET", "/api/channels/s192-1-3f3-2b66")).status == 404);
		CHECK(routes.dispatch(req("GET", "/api/channels/s192-1-3f3-2b7a")).status == 200);
		CHECK(exists(data + "/services.json"));

		/* ---- ready-made lists (listupdate: ChannelList::applyLists) */
		const std::string dir = data + "/ready";
		mkdir(dir.c_str(), 0755);
		auto lists = [&dir](const std::string &services, const std::string &bouquets) {
			std::ofstream(dir + "/services.xml") << "<zapit api=\"4\"><sat name=\"19.2E Astra\" position=\"192\"><TS id=\"03f3\" on=\"0001\" frq=\"11362\" inv=\"2\" sr=\"22000\" fec=\"3\" pol=\"0\" mod=\"2\" sys=\"1\">"
							     << services << "</TS></sat></zapit>";
			std::ofstream(dir + "/bouquets.xml") << "<zapit api=\"4\">" << bouquets << "</zapit>";
		};
		auto listed = [&routes](const std::string &name) {
			for (const auto &x : routes.dispatch(req("GET", "/api/bouquets")).body)
				if (x["name"].asString() == name)
					return true;
			return false;
		};
		const int number = routes.dispatch(req("GET", "/api/channels/s192-1-3f3-2b7a")).body["number"].asInt();
		lists("<S i=\"2b66\" n=\"ZDF HD\" t=\"19\"/><S i=\"2b7a\" n=\"ZDFinfo neu\" t=\"19\"/>",
		      "<Bouquet name=\"[E019.2] Neu\"><S i=\"2b66\" t=\"3f3\" on=\"1\" s=\"192\" frq=\"11362\" n=\"ZDF HD\"/><S i=\"2b7a\" t=\"3f3\" on=\"1\" s=\"192\" frq=\"11362\" n=\"ZDFinfo neu\"/></Bouquet>");
		sr = evo::services::ScanResult();
		CHECK(list->applyLists(dir, false, sr, err) && sr.added == 1 && sr.updated == 1 && sr.removed == 0 && sr.listsAdded == 1);
		r = routes.dispatch(req("GET", "/api/channels/s192-1-3f3-2b7a"));
		CHECK(r.body["name"].asString() == "ZDFinfo neu" && r.body["number"].asInt() == number);
		CHECK(listed("[E019.2] Neu") && listed("[E019.2] ZDFvision"));
		// replace: what the new lists lack goes, with the lists it empties
		lists("<S i=\"2b66\" n=\"ZDF HD\" t=\"19\"/>", "<Bouquet name=\"[E019.2] Neu\"><S i=\"2b66\" t=\"3f3\" on=\"1\" s=\"192\" frq=\"11362\" n=\"ZDF HD\"/></Bouquet>");
		sr = evo::services::ScanResult();
		CHECK(list->applyLists(dir, true, sr, err) && sr.removed == 1 && sr.added == 0 && sr.listsAdded == 0);
		CHECK(routes.dispatch(req("GET", "/api/channels/s192-1-3f3-2b7a")).status == 404);
		CHECK(listed("[E019.2] Neu") && !listed("[E019.2] ZDFvision"));
		// nothing in them: nothing changes
		lists("", "");
		CHECK(!list->applyLists(dir, true, sr, err) && !err.empty());
		CHECK(routes.dispatch(req("GET", "/api/channels/s192-1-3f3-2b66")).status == 200);
	}

	/* ---- the upkeep (epg: ChannelList::updateFromBroadcast) */
	if (list) {
		using evo::services::SeenService;
		using evo::services::SeenTransponder;
		auto tp = [](uint16_t tsid, uint32_t f) {
			evo::services::Transponder t;
			t.delivery = evo::services::Transponder::Delivery::DvbS2;
			t.orbitalPosition = 192;
			t.frequency = f;
			t.symbolRate = 22000000;
			t.tsid = tsid;
			t.onid = 1;
			return t;
		};
		const auto A = tp(0x500, 11000000), B = tp(0x501, 11100000);
		std::vector<evo::services::Channel> all;
		auto put = [&all](const evo::services::Transponder &t, uint16_t sid, const char *name) {
			evo::services::Channel c;
			c.tp = t;
			c.sid = sid;
			c.serviceType = 0x19;
			c.name = name;
			c.provider = "P";
			all.push_back(c);
		};
		put(A, 1, "Eins");
		put(A, 2, "Zwei");
		put(A, 3, "Drei");
		put(B, 9, "Neun");
		evo::services::ScanResult sr;
		std::string err;
		CHECK(list->applyScan(all, {}, sr, err) && sr.added == 4);
		auto sv = [](uint16_t sid, const char *name, bool enc = false, int type = 0x19) {
			SeenService s;
			s.sid = sid;
			s.type = type;
			s.name = name;
			s.provider = "P";
			s.encrypted = enc;
			return s;
		};
		auto pass = [&](std::vector<SeenTransponder> seen) {
			sr = evo::services::ScanResult();
			err.clear();
			CHECK(list->updateFromBroadcast(seen, sr, err));
		};
		auto get = [&routes](const std::string &id) { return routes.dispatch(req("GET", "/api/channels/s192-1-" + id)); };
		auto names = [&routes](const std::string &list) {
			std::string s;
			for (const auto &c : routes.dispatch(req("GET", "/api/bouquets/" + list + "/channels")).body)
				s += c["name"].asString() + ",";
			return s;
		};
		auto put_ = [&routes](const char *key, bool on) {
			Json::Value v;
			v[key] = on;
			return routes.dispatch(req("PUT", "/api/settings/channels", v)).body;
		};
		r = routes.dispatch(req("GET", "/api/settings/channels"));
		CHECK(r.body["autoUpdate"].asBool() && !r.body["autoRemove"].asBool() && r.body["gone"].asInt() == 0 && !r.body.isMember("last"));
		const int two = get("500-2").body["number"].asInt();

		// off: nothing
		put_("autoUpdate", false);
		pass({{"s192", A, {sv(1, "Eins neu"), sv(2, "Zwei"), sv(3, "Drei")}}});
		CHECK(get("500-1").body["name"].asString() == "Eins");
		put_("autoUpdate", true);

		// a name, a new channel; not the encrypted one (the list has none), no data service
		pass({{"s192", A, {sv(1, "Eins neu"), sv(2, "Zwei"), sv(3, "Drei"), sv(4, "Vier"), sv(5, "Pay", true), sv(6, "Daten", false, 0x0c)}}});
		CHECK(sr.updated == 1 && sr.added == 1 && sr.moved == 0 && sr.removed == 0);
		CHECK(get("500-1").body["name"].asString() == "Eins neu" && get("500-4").status == 200 && get("500-5").status == 404 && get("500-6").status == 404);
		CHECK(names("new-tv") == "Vier,");
		CHECK(routes.dispatch(req("GET", "/api/settings/channels")).body["last"]["added"].asInt() == 1);
		// blanks are tidied, a placeholder is no name
		pass({{"s192", A, {sv(1, " Eins  neu "), sv(2, "."), sv(3, "No Name"), sv(4, "Vier"), sv(7, ".")}}});
		CHECK(sr.updated == 0 && sr.added == 0 && get("500-2").body["name"].asString() == "Zwei" && get("500-3").body["name"].asString() == "Drei");
		// the same onid/tsid on another frequency says nothing about these
		auto twin = A;
		twin.frequency = 12000000;
		pass({{"s192", twin, {sv(77, "X")}}});
		CHECK(sr.added == 0 && get("500-4d").status == 404);

		// a transponder without a listed channel counts only when marked so
		const auto C = tp(0x502, 11200000);
		pass({{"s192", C, {sv(1, "Fünf")}}});
		CHECK(sr.added == 0 && get("502-1").status == 404);
		pass({{"s192", C, {sv(1, "Fünf"), sv(2, "Pay", true)}, true}});
		CHECK(sr.added == 1 && get("502-1").body["position"].asString() == "19.2°E" && get("502-2").status == 404);
		CHECK(names("new-tv") == "Fünf,Vier,");

		// Zwei moves to B, as a favourite and with its number
		Json::Value fav;
		fav["channels"].append("s192-1-500-2");
		fav["channels"].append("s192-1-500-3");
		CHECK(routes.dispatch(req("PUT", "/api/favorites", fav)).status < 300);
		CHECK(names("fav") == "Zwei,Drei,");
		pass({{"s192", A, {sv(1, "Eins neu"), sv(3, "Drei"), sv(4, "Vier")}}, {"s192", B, {sv(9, "Neun"), sv(12, "ZWEI ")}}});
		CHECK(sr.moved == 1 && sr.added == 0 && sr.removed == 0);
		CHECK(get("500-2").status == 404 && get("501-c").body["number"].asInt() == two);
		CHECK(names("fav") == "ZWEI,Drei," && names("new-tv") == "Fünf,Vier,");

		// Eins and Drei (a favourite) are missing: gone after three passes and seven days
		const std::vector<SeenTransponder> without = {{"s192", A, {sv(4, "Vier")}}};
		put_("autoRemove", true);
		for (int i = 0; i < 4; i++) {
			pass(without);
			CHECK(sr.removed == 0 && !get("500-1").body.isMember("gone"));
			ahead += 86400;
		}
		// there again: counted anew
		pass({{"s192", A, {sv(1, "Eins neu"), sv(4, "Vier")}}});
		ahead += 4 * 86400;
		// a pass that did not see the transponder counts nothing
		pass({{"s192", B, {sv(9, "Neun"), sv(12, "ZWEI ")}}});
		CHECK(sr.removed == 0 && get("500-1").status == 200);
		put_("autoRemove", false);
		pass(without);
		CHECK(get("500-3").body["gone"].asBool() && !get("500-1").body.isMember("gone"));
		ahead += 8 * 86400;
		pass(without);
		CHECK(!get("500-1").body.isMember("gone")); // long enough, but two passes only
		pass(without);
		CHECK(sr.removed == 0 && get("500-1").body["gone"].asBool());
		CHECK(routes.dispatch(req("GET", "/api/settings/channels")).body["gone"].asInt() == 2);
		// the marks are in the file
		host.stopAll();
		host.startAll();
		list = services.get<evo::services::ChannelList>("channels");
		CHECK(list && get("500-1").body["gone"].asBool());
		if (list) {
			put_("autoRemove", true);
			pass(without);
			CHECK(sr.removed == 1 && get("500-1").status == 404 && get("500-3").body["gone"].asBool()); // the favourite stays
			ahead += 31 * 86400;
			pass({{"s192", A, {sv(3, "Drei"), sv(4, "Vier")}}});
			CHECK(!get("500-3").body.isMember("gone"));
			CHECK(names("new-tv").empty()); // 30 days
		}
	}

	host.stopAll();
	std::cerr << (failures ? std::to_string(failures) + " check(s) failed\n" : "channels: all checks passed\n");
	return failures ? 1 : 0;
}
