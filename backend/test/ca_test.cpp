// CA PMT for softcams, DVBAPI v3 framing and OSCam's ecm.info: a PMT
// built here as a broadcaster sends it (two CA systems, one ES-level CA
// descriptor), checked against the layout enigma2 and OSCam use.
#include "../lib/capmt.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace evo::dvb;

static int failed = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failed++; } } while (0)
#define CHECK_EQ(a, b) do { auto _a = (a); auto _b = (b); if (!(_a == _b)) { fprintf(stderr, "%s:%d: %s == %s failed (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, (long long)_a, (long long)_b); failed++; } } while (0)

using Bytes = std::vector<uint8_t>;

/** a PMT: program 0x2b66, version 5, PCR 0x0100; program level CA
 *  0x1830/0x0657 and a language-less other descriptor; video 0x0100
 *  (H.264), audio 0x0101 with CA 0x09C4/0x0700 and an ISO 639 descriptor */
static Bytes pmt(int version = 5)
{
	Bytes prog = {0x09, 0x04, 0x18, 0x30, 0xe6, 0x57, // CA 0x1830 pid 0x0657
		      0x0e, 0x03, 0xc0, 0x00, 0x00};       // maximum bitrate: not CA
	Bytes es;
	es.insert(es.end(), {0x1b, 0xe1, 0x00, 0xf0, 0x00}); // H.264, no descriptors
	Bytes ad = {0x0a, 0x04, 'd', 'e', 'u', 0x00, 0x09, 0x04, 0x09, 0xc4, 0xe7, 0x00};
	es.insert(es.end(), {0x03, 0xe1, 0x01, 0xf0, (uint8_t)ad.size()});
	es.insert(es.end(), ad.begin(), ad.end());

	Bytes s = {0x02, 0, 0, 0x2b, 0x66, (uint8_t)(0xc1 | version << 1), 0x00, 0x00, 0xe1, 0x00, 0xf0, (uint8_t)prog.size()};
	s.insert(s.end(), prog.begin(), prog.end());
	s.insert(s.end(), es.begin(), es.end());
	s.insert(s.end(), {0xde, 0xad, 0xbe, 0xef}); // CRC (not checked here)
	size_t len = s.size() - 3;
	s[1] = 0xb0 | (uint8_t)(len >> 8);
	s[2] = (uint8_t)len;
	return s;
}

static void testCaPmt()
{
	Bytes s = pmt();
	CHECK_EQ(pmtVersion(s), 5);
	CHECK_EQ(pmtVersion(Bytes{0x00, 1, 2}), -1);

	auto e = ecmPids(s);
	CHECK_EQ(e.size(), (size_t)2);
	if (e.size() == 2) {
		CHECK_EQ(e[0].caid, 0x1830);
		CHECK_EQ(e[0].pid, 0x0657);
		CHECK_EQ(e[1].caid, 0x09c4);
		CHECK_EQ(e[1].pid, 0x0700);
	}

	CaPmtParams p;
	p.listManagement = CAPMT_ONLY;
	p.adapter = 0;
	p.demux = 0;
	p.pmtPid = 0x0064;
	p.dvbNamespace = dvbNamespace(true, false, 192);
	p.tsid = 0x0441;
	p.onid = 0x0001;
	Bytes a = buildCaPmt(s, p);
	CHECK(a.size() > 10);
	// APDU tag and the length of the rest
	CHECK_EQ(a[0], 0x9f);
	CHECK_EQ(a[1], 0x80);
	CHECK_EQ(a[2], 0x32);
	CHECK_EQ((size_t)a[3], a.size() - 4);
	const uint8_t *b = a.data() + 4;
	CHECK_EQ(b[0], CAPMT_ONLY);
	CHECK_EQ(b[1], 0x2b);
	CHECK_EQ(b[2], 0x66);
	CHECK_EQ(b[3], 0xcb); // 11, version 5, current
	size_t pil = (b[4] & 0x0f) << 8 | b[5];
	CHECK_EQ(b[4] & 0xf0, 0xf0);
	// cmd id, then 0x81 (10) 0x82 (4) 0x83 (3) 0x84 (4) 0x86 (3), then
	// only the CA descriptor (6) — the bitrate descriptor stays out
	CHECK_EQ(pil, (size_t)(1 + 10 + 4 + 3 + 4 + 3 + 6));
	CHECK_EQ(b[6], 0x01);
	const uint8_t *d = b + 7;
	CHECK_EQ(d[0], 0x81);
	CHECK_EQ(d[2], 0x00); // namespace 192 << 16
	CHECK_EQ(d[3], 0xc0);
	CHECK_EQ(d[6], 0x04); // tsid
	CHECK_EQ(d[7], 0x41);
	CHECK_EQ(d[9], 0x01); // onid
	d += 10;
	CHECK_EQ(d[0], 0x82);
	CHECK_EQ(d[2], 0x01); // ca mask: demux 0
	CHECK_EQ(d[3], 0x00);
	d += 4;
	CHECK_EQ(d[0], 0x83);
	d += 3;
	CHECK_EQ(d[0], 0x84);
	CHECK_EQ(d[3], 0x64);
	d += 4;
	CHECK_EQ(d[0], 0x86);
	d += 3;
	CHECK_EQ(d[0], 0x09);
	CHECK_EQ(d[2], 0x18);
	CHECK_EQ(d[3], 0x30);
	d += 6;
	// video without descriptors
	CHECK_EQ(d[0], 0x1b);
	CHECK_EQ((d[1] & 0x1f) << 8 | d[2], 0x0100);
	CHECK_EQ(d[3], 0xf0);
	CHECK_EQ(d[4], 0x00);
	d += 5;
	// audio: cmd id + only the CA descriptor
	CHECK_EQ(d[0], 0x03);
	CHECK_EQ(d[4], 7);
	CHECK_EQ(d[5], 0x01);
	CHECK_EQ(d[6], 0x09);
	CHECK_EQ(d[8], 0x09);
	CHECK_EQ(d[9], 0xc4);
	d += 5 + 7;
	CHECK_EQ((size_t)(d - a.data()), a.size());

	// west positions, cable, terrestrial
	CHECK_EQ(dvbNamespace(true, false, -50), 3550u << 16);
	CHECK_EQ(dvbNamespace(false, true, 0), 0xffff0000u);
	CHECK_EQ(dvbNamespace(false, false, 0), 0xeeee0000u);

	// demux 2: mask bit 2 in 0x82, 2 in 0x86
	p.demux = 2;
	a = buildCaPmt(s, p);
	CHECK_EQ(a[4 + 7 + 10 + 2], 0x04);
	CHECK_EQ(a[4 + 7 + 10 + 3], 0x02);

	CHECK(buildCaPmt(Bytes{0x00, 0xb0, 0x05}, p).empty());

	// for a CI module: cmd id and the CA descriptor only
	p.demux = 0;
	p.ci = true;
	a = buildCaPmt(s, p);
	CHECK_EQ((size_t)a[3], a.size() - 4);
	CHECK_EQ(((a[4 + 4] & 0x0f) << 8 | a[4 + 5]), 1 + 6);
	CHECK_EQ(a[4 + 6], 0x01);
	CHECK_EQ(a[4 + 7], 0x09);
	p.ci = false;

	CHECK(caSystemName(0x1830) == "Nagravision");
	CHECK(caSystemName(0x098c) == "Videoguard");
	CHECK(caSystemName(0x4b64).empty());
}

static void testLongLength()
{
	// a PMT with many streams: the ASN.1 length takes two bytes
	Bytes s = {0x02, 0, 0, 0x00, 0x01, 0xc1, 0, 0, 0xe1, 0, 0xf0, 0x00};
	for (int i = 0; i < 40; i++) {
		Bytes ca = {0x09, 0x04, 0x18, 0x30, (uint8_t)(0xe0 | (i >> 8)), (uint8_t)i};
		s.insert(s.end(), {0x03, (uint8_t)(0xe1), (uint8_t)i, 0xf0, (uint8_t)ca.size()});
		s.insert(s.end(), ca.begin(), ca.end());
	}
	s.insert(s.end(), {0, 0, 0, 0});
	size_t len = s.size() - 3;
	s[1] = 0xb0 | (uint8_t)(len >> 8);
	s[2] = (uint8_t)len;
	CaPmtParams p;
	Bytes a = buildCaPmt(s, p);
	CHECK_EQ(a[3], 0x82);
	CHECK_EQ((size_t)(a[4] << 8 | a[5]), a.size() - 6);
	CHECK_EQ(ecmPids(s).size(), (size_t)40);
}

static void testDvbapi()
{
	Bytes ci = dvbapiClientInfo("evo");
	Bytes want = {0xff, 0xff, 0x00, 0x01, 0x00, 0x03, 0x03, 'e', 'v', 'o'};
	CHECK(ci == want);

	Bytes f = dvbapiFrame(0x01020304, Bytes{0x9f, 0x80, 0x32, 0x00});
	Bytes fw = {0xa5, 0x01, 0x02, 0x03, 0x04, 0x9f, 0x80, 0x32, 0x00};
	CHECK(f == fw);

	// SERVER_INFO as OSCam sends it, then a second message behind it
	std::string name = "OSCam 2.26 (arm); e1mk";
	Bytes si = {0xa5, 0, 0, 0, 0, 0xff, 0xff, 0x00, 0x02, 0x00, 0x03, (uint8_t)name.size()};
	si.insert(si.end(), name.begin(), name.end());
	size_t first = si.size();
	si.insert(si.end(), {0xa5, 0, 0, 0, 7, 0x40, 0x10, 0x6f, 0x86});
	si.insert(si.end(), 17, 0);
	DvbapiMessage m;
	CHECK_EQ(parseDvbapiMessage(si.data(), 5, m), 0); // not complete
	CHECK_EQ(parseDvbapiMessage(si.data(), si.size(), m), (int)first);
	CHECK_EQ(m.opcode, DVBAPI_SERVER_INFO);
	CHECK_EQ(m.protocol, 3);
	CHECK(m.name == name);
	CHECK_EQ(parseDvbapiMessage(si.data() + first, si.size() - first, m), (int)(si.size() - first));
	CHECK_EQ(m.msgid, 7u);
	CHECK_EQ(m.opcode, DVBAPI_CA_SET_DESCR);

	// ECM_INFO
	Bytes ei = {0xa5, 0, 0, 0, 9, 0xff, 0xff, 0x00, 0x03, 0x00, 0x2b, 0x66, 0x18, 0x30, 0x06, 0x57, 0, 0, 0, 0, 0, 0, 0x01, 0x38};
	for (std::string str : {"Nagra", "card", "local", "internal"}) {
		ei.push_back((uint8_t)str.size());
		ei.insert(ei.end(), str.begin(), str.end());
	}
	ei.push_back(1);
	CHECK_EQ(parseDvbapiMessage(ei.data(), ei.size() - 1, m), 0);
	CHECK_EQ(parseDvbapiMessage(ei.data(), ei.size(), m), (int)ei.size());
	CHECK_EQ(m.sid, 0x2b66);
	CHECK_EQ(m.caid, 0x1830);
	CHECK_EQ(m.pid, 0x0657);
	CHECK_EQ(m.ecmTimeMs, 312u);
	CHECK(m.cardsystem == "Nagra" && m.reader == "card" && m.from == "local" && m.protocolName == "internal");
	CHECK_EQ(m.hops, 1);

	Bytes junk = {0x12, 0x34};
	CHECK_EQ(parseDvbapiMessage(junk.data(), junk.size(), m), -1);
	Bytes unknown = {0xa5, 0, 0, 0, 0, 0x12, 0x34, 0x56, 0x78};
	CHECK_EQ(parseDvbapiMessage(unknown.data(), unknown.size(), m), -1);
}

static void testEcmInfo()
{
	auto m = parseEcmInfo("system: Nagravision\ncaid: 0x1830\npid: 0x0657\nprov: 000000\nchid: 0x0000\n"
			      "reader: sky\nfrom: /dev/sci0\nprotocol: internal\nhops: 0\necm time: 0.312\n"
			      "cw0: 11 22 33 44 55 66 77 88\ncw1: 11 22 33 44 55 66 77 88\n");
	CHECK(m["system"] == "Nagravision");
	CHECK(m["pid"] == "0x0657");
	CHECK(m["ecm time"] == "0.312");
	CHECK(m["from"] == "/dev/sci0");
	CHECK(!m.count("cw0") && !m.count("cw1"));
}

/* ------------------------------------------- the EMM PIDs out of the CAT */

static Bytes caDesc(uint16_t caid, uint16_t pid)
{
	return {0x09, 4, (uint8_t)(caid >> 8), (uint8_t)caid, (uint8_t)(0xe0 | pid >> 8), (uint8_t)pid};
}

static Bytes many(int n, uint16_t caid)
{
	Bytes d;
	for (int i = 0; i < n; i++)
		for (uint8_t b : caDesc(caid, (uint16_t)(0x200 + i)))
			d.push_back(b);
	return d;
}

static Bytes catSection(int version, int number, int last, const Bytes &descriptors, bool current = true)
{
	Bytes s = {0x01, 0, 0, 0xff, 0xff, (uint8_t)(0xc0 | version << 1 | (current ? 1 : 0)), (uint8_t)number, (uint8_t)last};
	s.insert(s.end(), descriptors.begin(), descriptors.end());
	size_t l = s.size() + 1;
	s[1] = (uint8_t)(0xb0 | l >> 8);
	s[2] = (uint8_t)l;
	uint32_t crc = 0xffffffff;
	for (uint8_t x : s)
		for (int b = 7; b >= 0; b--)
			crc = crc << 1 ^ ((crc >> 31 ^ (x >> b & 1)) ? 0x04c11db7u : 0u);
	for (int i = 24; i >= 0; i -= 8)
		s.push_back((uint8_t)(crc >> i));
	return s;
}

static Bytes tsOf(const Bytes &section, int cc, uint16_t pid = 1)
{
	Bytes out, data(1, 0);
	data.insert(data.end(), section.begin(), section.end());
	for (size_t at = 0; at < data.size(); at += 184, cc++) {
		Bytes p = {0x47, (uint8_t)((at ? 0 : 0x40) | pid >> 8), (uint8_t)pid, (uint8_t)(0x10 | (cc & 15))};
		for (size_t i = at; i < at + 184 && i < data.size(); i++)
			p.push_back(data[i]);
		p.resize(188, 0xff);
		out.insert(out.end(), p.begin(), p.end());
	}
	return out;
}

static void testCat()
{
	typedef std::vector<uint16_t> Pids;
	auto feed = [](CatReader &r, const Bytes &ts) { return r.feed(ts.data(), ts.size()); };
	{
		CatReader r({0x1843, 0x1860});
		Bytes d = caDesc(0x1843, 0x1b0);
		for (uint8_t b : caDesc(0x0500, 0x1b1))
			d.push_back(b);
		CHECK(!feed(r, tsOf(catSection(3, 0, 0, d), 5, 0x100))); // another PID
		CHECK(feed(r, tsOf(catSection(3, 0, 0, d), 5)));
		CHECK(r.pids() == Pids({0x1b0}));
		CHECK(!feed(r, tsOf(catSection(3, 0, 0, d), 6))); // told once
		CHECK(feed(r, tsOf(catSection(4, 0, 0, caDesc(0x1860, 0x1b2)), 7)));
		CHECK(r.pids() == Pids({0x1b2}));
	}
	{
		// over several packets, one at a time, and two sections
		CatReader r({0x1843});
		Bytes ts = tsOf(catSection(1, 0, 1, many(70, 0x0500)), 14);
		CHECK_EQ(ts.size(), (size_t)3 * 188);
		for (size_t i = 0; i < ts.size(); i += 188)
			CHECK(!r.feed(&ts[i], 188));
		CHECK(feed(r, tsOf(catSection(1, 1, 1, caDesc(0x1843, 0x1b3)), 1)));
		CHECK(r.pids() == Pids({0x1b3}));
	}
	{
		// damaged, a packet lost, not in force yet: not taken
		CatReader r({0x1843});
		Bytes s = catSection(1, 0, 0, caDesc(0x1843, 0x1b0));
		s[13] ^= 1;
		CHECK(!feed(r, tsOf(s, 0)));
		Bytes ts = tsOf(catSection(1, 0, 0, many(70, 0x1843)), 0);
		ts.erase(ts.begin() + 188, ts.begin() + 376);
		CHECK(!feed(r, ts));
		CHECK(!feed(r, tsOf(catSection(1, 0, 0, caDesc(0x1843, 0x1b0), false), 0)));
		CHECK(r.pids().empty());
	}
}

int main()
{
	testCaPmt();
	testLongLength();
	testDvbapi();
	testEcmInfo();
	testCat();
	if (failed) {
		fprintf(stderr, "ca: %d checks failed\n", failed);
		return 1;
	}
	printf("ca: ok\n");
	return 0;
}
