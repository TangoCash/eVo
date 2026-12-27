// EIT parsing (sections built here as a broadcaster sends them), DVB texts,
// and the programme store.
#include "../lib/eit.h"
#include "../modules/epg/emptytp.h"
#include "../modules/epg/store.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace evo;

static int failed = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failed++; } } while (0)
#define CHECK_EQ(a, b) do { auto _a = (a); auto _b = (b); if (!(_a == _b)) { fprintf(stderr, "%s:%d: %s == %s failed\n", __FILE__, __LINE__, #a, #b); failed++; } } while (0)

using Bytes = std::vector<uint8_t>;

static void add(Bytes &b, std::initializer_list<int> l)
{
	for (int v : l)
		b.push_back((uint8_t)v);
}
static void add(Bytes &b, const std::string &s)
{
	b.insert(b.end(), s.begin(), s.end());
}

static Bytes shortEvent(const char *lang, const std::string &name, const std::string &text)
{
	Bytes d;
	add(d, lang);
	d.push_back((uint8_t)name.size());
	add(d, name);
	d.push_back((uint8_t)text.size());
	add(d, text);
	Bytes r = {0x4d, (uint8_t)d.size()};
	r.insert(r.end(), d.begin(), d.end());
	return r;
}

static Bytes extendedEvent(int number, int last, const char *lang, const std::string &text)
{
	Bytes d = {(uint8_t)(number << 4 | last)};
	add(d, lang);
	d.push_back(0); // no items
	d.push_back((uint8_t)text.size());
	add(d, text);
	Bytes r = {0x4e, (uint8_t)d.size()};
	r.insert(r.end(), d.begin(), d.end());
	return r;
}

// 2026-12-12 20:15:00 UTC: MJD 0xefca, BCD 20 15 00
static Bytes event(uint16_t id, int hh, int mm, int durMin, int running, const Bytes &descs)
{
	Bytes e;
	auto bcd = [](int v) { return (v / 10) << 4 | v % 10; };
	add(e, {id >> 8, id & 0xff, 0xef, 0xca, bcd(hh), bcd(mm), 0x00, bcd(durMin / 60), bcd(durMin % 60), 0x00});
	e.push_back((uint8_t)(running << 5 | (descs.size() >> 8)));
	e.push_back((uint8_t)(descs.size() & 0xff));
	e.insert(e.end(), descs.begin(), descs.end());
	return e;
}

static Bytes section(uint8_t tableId, uint16_t sid, uint8_t secNum, const std::vector<Bytes> &events)
{
	Bytes body;
	add(body, {sid >> 8, sid & 0xff, 0xc1 | (3 << 1), secNum, 1, 0x04, 0x01, 0x00, 0x01, 1, tableId});
	for (const auto &e : events)
		body.insert(body.end(), e.begin(), e.end());
	size_t len = body.size() + 4; // + CRC
	Bytes s = {tableId, (uint8_t)(0xb0 | (len >> 8)), (uint8_t)(len & 0xff)};
	s.insert(s.end(), body.begin(), body.end());
	add(s, {0, 0, 0, 0}); // CRC: checked by the demux, not here
	return s;
}

static void texts()
{
	// ISO 6937 (no selector): diaeresis prefix 0xc8 + letter, ß 0xfb
	const uint8_t t1[] = {'M', 0xc8, 'u', 'n', 'c', 'h', 'e', 'n', ' ', 'S', 't', 'r', 'a', 0xfb, 'e'};
	CHECK_EQ(dvb::dvbText(t1, sizeof(t1)), std::string("M\xc3\xbcnchen Stra\xc3\x9f" "e"));
	// ISO 8859-9 (selector 0x05), Latin-1 umlauts and Turkish ğ
	const uint8_t t2[] = {0x05, 'K', 0xf6, 'l', 'n', ' ', 0xf0};
	CHECK_EQ(dvb::dvbText(t2, sizeof(t2)), std::string("K\xc3\xb6ln \xc4\x9f"));
	// ISO 8859-15 via 0x10 0x00 0x0f: euro sign
	const uint8_t t3[] = {0x10, 0x00, 0x0f, '5', ' ', 0xa4};
	CHECK_EQ(dvb::dvbText(t3, sizeof(t3)), std::string("5 \xe2\x82\xac"));
	// ISO 8859-5 (selector 0x01): Cyrillic
	const uint8_t t4[] = {0x01, 0xbc, 0xd8, 0xe0};
	CHECK_EQ(dvb::dvbText(t4, sizeof(t4)), std::string("\xd0\x9c\xd0\xb8\xd1\x80"));
	// UTF-8 (0x15) with the CR/LF control U+E08A
	const uint8_t t5[] = {0x15, 'a', 0xee, 0x82, 0x8a, 'b'};
	CHECK_EQ(dvb::dvbText(t5, sizeof(t5)), std::string("a\nb"));
	// emphasis codes dropped, 0x8a line break (single byte tables)
	const uint8_t t6[] = {0x86, 'X', 0x87, 0x8a, 'Y'};
	CHECK_EQ(dvb::dvbText(t6, sizeof(t6)), std::string("X\nY"));
}

static void eit()
{
	CHECK_EQ(dvb::dvbTime((const uint8_t *)"\xef\xca\x20\x15\x00"), (int64_t)1797106500);
	CHECK_EQ(dvb::dvbTime((const uint8_t *)"\xff\xff\xff\xff\xff"), (int64_t)0);
	CHECK_EQ(dvb::dvbDuration((const uint8_t *)"\x01\x30\x00"), 5400);

	// present: Tatort, German and English titles, description in two
	// extended descriptors (the second without a selector), content film,
	// rating 12 (0x09 + 3)
	Bytes d;
	auto en = shortEvent("eng", "Crime scene", "");
	auto de = shortEvent("deu", "Tatort", "Borowski und der gute Mensch");
	d.insert(d.end(), en.begin(), en.end());
	d.insert(d.end(), de.begin(), de.end());
	auto x1 = extendedEvent(0, 1, "deu", std::string("\x05") + "Kommissar Borowski erh\xe4lt ");
	auto x2 = extendedEvent(1, 1, "deu", "einen Anruf.");
	d.insert(d.end(), x1.begin(), x1.end());
	d.insert(d.end(), x2.begin(), x2.end());
	add(d, {0x54, 2, 0x10, 0x00});
	add(d, {0x55, 4, 'D', 'E', 'U', 0x09});
	// following: news, with a long short text and no extended one
	std::string longText(130, 'x');
	auto nd = shortEvent("deu", "Tagesthemen", longText);

	Bytes sec = section(0x4e, 0x283d, 0, {event(0x1234, 20, 15, 90, 4, d), event(0x1235, 21, 45, 30, 1, nd)});
	dvb::EitSection s;
	CHECK(dvb::parseEit(sec.data(), sec.size(), s));
	CHECK_EQ((int)s.tableId, 0x4e);
	CHECK(s.presentFollowing() && s.actual());
	CHECK_EQ(s.sid, 0x283d);
	CHECK_EQ(s.tsid, 0x0401);
	CHECK_EQ(s.onid, 0x0001);
	CHECK_EQ((int)s.version, 3);
	CHECK_EQ(s.events.size(), (size_t)2);
	if (s.events.size() == 2) {
		const auto &e = s.events[0];
		CHECK_EQ(e.eventId, 0x1234);
		CHECK_EQ(e.start, (int64_t)1797106500);
		CHECK_EQ(e.duration, 5400);
		CHECK_EQ(e.running, 4);
		CHECK_EQ(e.title, std::string("Tatort"));
		CHECK_EQ(e.shortText, std::string("Borowski und der gute Mensch"));
		CHECK_EQ(e.description, std::string("Kommissar Borowski erh\xc3\xa4lt einen Anruf."));
		CHECK_EQ(e.genre, 1);
		CHECK_EQ(e.rating, 12);
		CHECK_EQ(std::string(dvb::genreName(e.genre)), std::string("Film"));

		auto ev = epg::fromEit("s192-1-401-283d", e);
		CHECK_EQ(ev.subtitle, std::string("Borowski und der gute Mensch"));
		auto nx = epg::fromEit("s192-1-401-283d", s.events[1]);
		CHECK(nx.subtitle.empty());
		CHECK_EQ(nx.description, longText);
	}
	// truncated: not an EIT
	CHECK(!dvb::parseEit(sec.data(), 10, s));
	Bytes pat = {0x00, 0xb0, 0x0d, 0, 1, 0xc1, 0, 0, 0, 1, 0xe0, 0x10, 0, 0, 0, 0};
	CHECK(!dvb::parseEit(pat.data(), pat.size(), s));
}

static epg::Event ev(uint16_t id, int64_t start, int32_t dur, const char *title)
{
	epg::Event e;
	e.channelId = "c";
	e.eventId = id;
	e.start = start;
	e.duration = dur;
	e.title = title;
	return e;
}

static void store()
{
	epg::Store st;
	st.add(ev(1, 1000, 100, "A"));
	st.add(ev(2, 1100, 100, "B"));
	st.add(ev(3, 1200, 100, "C"));
	epg::Event n, x;
	CHECK(st.nowNext("c", 1150, &n, &x));
	CHECK_EQ(n.title, std::string("B"));
	CHECK_EQ(x.title, std::string("C"));
	CHECK(!st.nowNext("other", 1150, &n, &x));

	// moved: B now 1100–1250 replaces C (overlap); same id replaces itself
	st.add(ev(2, 1100, 150, "B2"));
	CHECK_EQ(st.range("c", 0, 5000).size(), (size_t)2);
	st.add(ev(4, 1250, 50, "D"));
	auto r = st.range("c", 1120, 1260);
	CHECK_EQ(r.size(), (size_t)2);
	if (r.size() == 2) {
		CHECK_EQ(r[0].title, std::string("B2"));
		CHECK_EQ(r[1].title, std::string("D"));
	}

	// overrun: D announced to end at 1300, present/following says running
	st.add(ev(4, 1250, 50, "D"), true, 4);
	n = x = epg::Event();
	CHECK(st.nowNext("c", 1320, &n, &x));
	CHECK_EQ(n.title, std::string("D"));

	auto found = st.search("b2", 0, 10);
	CHECK_EQ(found.size(), (size_t)1);
	CHECK_EQ(st.prune(1290), (size_t)2); // A and B2 ended
	CHECK_EQ(st.range("c", 0, 5000).size(), (size_t)1);
	CHECK_EQ(st.channels(), (size_t)1);
	// beyond `until`: D starts at 1250
	st.add(ev(5, 1400, 100, "E"));
	CHECK_EQ(st.prune(0, 1300), (size_t)1);
	CHECK_EQ(st.range("c", 0, 5000).size(), (size_t)1);
	// long over, present too: the channel goes
	CHECK_EQ(st.prune(1300 + 4 * 3600), (size_t)1);
	CHECK_EQ(st.channels(), (size_t)0);
}

static void cache()
{
	epg::Store a;
	auto e1 = ev(7, 5000, 600, "M\xc3\xbcnchen");
	e1.subtitle = "Teil 1";
	e1.description = std::string("Zeile 1\nZeile 2");
	e1.genre = 4;
	e1.rating = 16;
	a.add(e1);
	a.add(ev(8, 100, 50, "vorbei"));
	const std::string path = "/tmp/evo-epg-test.cache";
	CHECK(a.save(path));
	epg::Store b;
	// what ended before t is left out
	CHECK_EQ(b.load(path, 1000), 1L);
	auto r = b.range("c", 0, 10000);
	CHECK_EQ(r.size(), (size_t)1);
	if (r.size() == 1) {
		CHECK_EQ(r[0].title, e1.title);
		CHECK_EQ(r[0].subtitle, e1.subtitle);
		CHECK_EQ(r[0].description, e1.description);
		CHECK_EQ(r[0].genre, 4);
		CHECK_EQ(r[0].rating, 16);
		CHECK_EQ(r[0].start, (int64_t)5000);
		CHECK_EQ(r[0].channelId, std::string("c"));
	}
	// newer data in memory wins over the file
	epg::Store c;
	c.add(ev(9, 5000, 600, "live"));
	CHECK_EQ(c.load(path, 1000), 1L);
	CHECK_EQ(c.range("c", 0, 10000)[0].title, std::string("live"));
	// broken or missing files
	FILE *f = fopen(path.c_str(), "wb");
	fwrite("EVOEPG1\n\x05", 9, 1, f);
	fclose(f);
	CHECK_EQ(b.load(path, 0), -1L);
	remove(path.c_str());
	CHECK_EQ(b.load(path, 0), -1L);
}

static void empty()
{
	auto tp = [](int pos, uint32_t mhz, bool v) {
		evo::services::Transponder t;
		t.orbitalPosition = pos;
		t.frequency = mhz * 1000;
		t.polarization = v ? evo::services::Transponder::Pol::V : evo::services::Transponder::Pol::H;
		return t;
	};
	auto on = [&tp](int pos, uint32_t mhz, bool v) {
		evo::services::TransponderInfo i;
		i.tp = tp(pos, mhz, v);
		return i;
	};
	// 11362 H is listed as 11361; 11494 only with the other polarisation and on
	// another satellite; 11694 and 11695 are one
	auto r = evo::epg::emptyTransponders({tp(192, 11362, false), tp(192, 11494, false), tp(192, 11694, true), tp(192, 11695, true)},
					     {on(192, 11361, false), on(192, 11494, true), on(130, 11494, false)});
	CHECK_EQ(r.size(), (size_t)2);
	CHECK(r.size() == 2 && r[0].frequency == 11494000 && r[1].frequency == 11694000);
}

int main()
{
	texts();
	eit();
	store();
	cache();
	empty();
	if (failed)
		fprintf(stderr, "%d failed\n", failed);
	else
		printf("epg: ok\n");
	return failed ? 1 : 0;
}
