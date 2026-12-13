// Logo file names as neutrino looks for them (modules/logos/names.cpp):
// name, special name, channel id, enigma2 picon names, in neutrino's order.
#include "../modules/logos/names.h"

#include <cstdio>
#include <string>

using namespace evo::logos;

static int failed = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failed++; } } while (0)
#define CHECK_STR(a, b) do { std::string _a = (a), _b = (b); if (_a != _b) { fprintf(stderr, "%s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, _a.c_str(), _b.c_str()); failed++; } } while (0)

int main()
{
	// ZDF HD on Astra 19.2E: s192-1-3f3-2b66, the box's logo is 3f300012b66.png
	Key k;
	k.name = "ZDF HD";
	k.dvb = true;
	k.sid = 0x2b66;
	k.tsid = 0x3f3;
	k.onid = 1;
	k.serviceType = 0x19;
	k.sat = true;
	k.position = 192;
	auto v = fileNames(k);
	CHECK(v.size() == 5);
	if (v.size() == 5) {
		CHECK_STR(v[0], "ZDF HD");
		CHECK_STR(v[1], "zdf-hd");
		CHECK_STR(v[2], "3f300012b66");
		CHECK_STR(v[3], "1_0_19_2B66_3F3_1_C00000_0_0_0");
		CHECK_STR(v[4], "1_0_1_2B66_3F3_1_C00000_0_0_0");
	}

	// west of Greenwich: enigma2's namespace counts 3600 - x
	k.position = -300;
	k.serviceType = 1;
	v = fileNames(k);
	CHECK(v.size() == 4); // type 1 twice: once
	if (v.size() == 4)
		CHECK_STR(v[3], "1_0_1_2B66_3F3_1_CE40000_0_0_0");

	// neutrino's GetSpecialName: ASCII lower case only, umlauts spelled out
	CHECK_STR(specialName("Sky Cinema Premiere+24 Ä öß & Co/HD"), "sky-cinema-premiere-24-Ä-oess---co-hd");
	CHECK_STR(specialName("Das Erste"), "das-erste");

	// IPTV and cable: names only, no enigma2 names off satellite
	Key i;
	i.name = "arte";
	v = fileNames(i);
	CHECK(v.size() == 1);
	Key c = k;
	c.sat = false;
	v = fileNames(c);
	CHECK(v.size() == 3);

	CHECK(kTypeCount == 5);
	CHECK_STR(kTypes[0], ".svg");
	CHECK_STR(kTypes[1], ".png");

	if (!failed)
		printf("logos: all checks passed\n");
	return failed ? 1 : 0;
}
