// The AIT parser (modules/ait/aitparse.cpp): applications with their
// descriptors, the HTTP URL from transport protocol + initial path, a
// transport protocol in the common loop for applications without one.
#include "../modules/ait/aitparse.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace evo::ait;

static int failed = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failed++; } } while (0)
#define CHECK_STR(a, b) do { std::string _a = (a), _b = (b); if (_a != _b) { fprintf(stderr, "%s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, _a.c_str(), _b.c_str()); failed++; } } while (0)

using Bytes = std::vector<uint8_t>;

static void add(Bytes &b, const Bytes &x) { b.insert(b.end(), x.begin(), x.end()); }
static void addStr(Bytes &b, const std::string &s) { b.insert(b.end(), s.begin(), s.end()); }

/** a descriptor: tag, length, body */
static Bytes desc(uint8_t tag, const Bytes &body)
{
	Bytes d = {tag, (uint8_t)body.size()};
	add(d, body);
	return d;
}

static Bytes http(const std::string &base)
{
	Bytes b = {0x00, 0x03, 0x01, (uint8_t)base.size()}; // protocol 3, label 1
	addStr(b, base);
	b.push_back(0); // no URL extensions
	return desc(0x02, b);
}

static Bytes app(uint32_t org, uint16_t id, uint8_t control, const Bytes &descs)
{
	Bytes a = {(uint8_t)(org >> 24), (uint8_t)(org >> 16), (uint8_t)(org >> 8), (uint8_t)org, (uint8_t)(id >> 8), (uint8_t)id, control,
		   (uint8_t)(0xf0 | descs.size() >> 8), (uint8_t)descs.size()};
	add(a, descs);
	return a;
}

int main()
{
	// the start application with its own transport, a second one using the
	// common loop's
	Bytes d1;
	add(d1, desc(0x00, {5, 0x00, 0x00, 1, 2, 1, 0x60 | 0x80, 3, 1})); // profile 0 v1.2.1, service bound, visible, priority 3
	Bytes name = {'d', 'e', 'u', 11};
	addStr(name, "ZDFmediathek");
	name[3] = 12;
	add(d1, desc(0x01, name));
	add(d1, http("http://hbbtv.zdf.de/zdfm3/"));
	Bytes loc;
	addStr(loc, "index.php");
	add(d1, desc(0x15, loc));
	Bytes bnd = {1, 19};
	addStr(bnd, "http://hbbtv.zdf.de");
	add(d1, desc(0x17, bnd));

	Bytes d2;
	Bytes loc2;
	addStr(loc2, "teletext/");
	add(d2, desc(0x15, loc2));

	Bytes common = http("http://common.example/");
	Bytes apps;
	add(apps, app(0x13, 1, 1, d1));
	add(apps, app(0x13, 2, 2, d2));

	Bytes s = {0x74, 0, 0, 0x00, 0x10, 0xc3, 0x00, 0x00, (uint8_t)(0xf0 | common.size() >> 8), (uint8_t)common.size()};
	add(s, common);
	s.push_back((uint8_t)(0xf0 | apps.size() >> 8));
	s.push_back((uint8_t)apps.size());
	add(s, apps);
	add(s, {0, 0, 0, 0}); // CRC
	size_t len = s.size() - 3;
	s[1] = (uint8_t)(0xb0 | len >> 8);
	s[2] = (uint8_t)len;

	Section sec;
	CHECK(parse(s, sec));
	CHECK(sec.applicationType == 0x10 && sec.version == 1 && sec.number == 0 && sec.last == 0 && !sec.test);
	CHECK(sec.apps.size() == 2);
	if (sec.apps.size() == 2) {
		const Application &a = sec.apps[0];
		CHECK(a.orgId == 0x13 && a.appId == 1 && a.controlCode == Autostart);
		CHECK(a.profile == 0 && a.version[0] == 1 && a.version[1] == 2 && a.version[2] == 1);
		CHECK(a.serviceBound && a.visibility == 3 && a.priority == 3);
		CHECK_STR(a.name, "ZDFmediathek");
		CHECK(a.names.size() == 1 && a.names[0].first == "deu");
		CHECK_STR(a.url(), "http://hbbtv.zdf.de/zdfm3/index.php");
		CHECK(a.boundaries.size() == 1 && a.boundaries[0] == "http://hbbtv.zdf.de");
		const Application &b = sec.apps[1];
		CHECK(b.controlCode == Present && b.name.empty());
		CHECK_STR(b.url(), "http://common.example/teletext/");
	}
	CHECK_STR(controlCodeName(Autostart), "autostart");

	// not an AIT, too short, a broken length
	CHECK(!parse({0x42, 0xb0, 0x0b, 0, 1, 0xc1, 0, 0, 0, 1, 0xff, 0, 0, 0}, sec));
	CHECK(!parse({0x74, 0xb0}, sec));
	Bytes broken = s;
	broken[9] = 0xff; // common descriptors longer than the section
	CHECK(!parse(broken, sec));

	if (!failed)
		printf("ait: all checks passed\n");
	return failed ? 1 : 0;
}
