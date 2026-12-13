// Frontend enumeration over several adapters, with gaps, on a fake /dev/dvb.
#include "../modules/dvb/devices.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

using evo::dvb::findFrontends;

static int failed = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failed++; } } while (0)

static void touch(const std::string &p)
{
	FILE *f = fopen(p.c_str(), "w");
	if (f)
		fclose(f);
}

int main()
{
	char tmpl[] = "/tmp/evo-devices-XXXXXX";
	std::string root = mkdtemp(tmpl);

	CHECK(findFrontends(root + "/none").empty());
	CHECK(findFrontends(root).empty());

	// adapter0: four built-in frontends, frontend2 missing; adapter2 a USB
	// stick (adapter1 missing); adapter10 sorts after adapter2; noise around
	mkdir((root + "/adapter0").c_str(), 0755);
	mkdir((root + "/adapter2").c_str(), 0755);
	mkdir((root + "/adapter10").c_str(), 0755);
	mkdir((root + "/adapterX").c_str(), 0755);
	for (const char *f : {"frontend0", "frontend1", "frontend3", "demux0", "dvr0", "frontendX"})
		touch(root + "/adapter0/" + f);
	touch(root + "/adapter2/frontend0");
	touch(root + "/adapter10/frontend1");
	touch(root + "/adapterX/frontend0");

	auto fe = findFrontends(root);
	CHECK(fe.size() == 5);
	if (fe.size() == 5) {
		int want[][3] = {{0, 0, 0}, {0, 1, 1}, {0, 3, 2}, {2, 0, 3}, {10, 1, 4}};
		for (int i = 0; i < 5; i++) {
			CHECK(fe[i].adapter == want[i][0]);
			CHECK(fe[i].frontend == want[i][1]);
			CHECK(fe[i].index == want[i][2]);
		}
		CHECK(fe[2].path == root + "/adapter0/frontend3");
		CHECK(evo::dvb::fbcCapable(fe[2]));
		CHECK(!evo::dvb::fbcCapable(fe[3]));
	}

	std::string rm = "rm -rf '" + root + "'";
	if (system(rm.c_str()) != 0)
		failed++;
	if (failed)
		return 1;
	printf("devices: all checks passed\n");
	return 0;
}
