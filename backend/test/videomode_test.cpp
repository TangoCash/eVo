// The video mode from the setting "resolution" (modules/system/videomode.cpp).
#include "../modules/system/videomode.h"

#include <cstdio>
#include <string>

using namespace evo::videomode;

static int failed = 0;
#define CHECK_STR(a, b) do { std::string _a = (a), _b = (b); if (_a != _b) { fprintf(stderr, "%s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, _a.c_str(), _b.c_str()); failed++; } } while (0)
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failed++; } } while (0)

int main()
{
	// the hd51 with a 1080p TV (videomode_preferred / _choices as on the box)
	const std::string pref = "480p 576p 720p50 720p 1080p50 1080p 480p 576p 480i 576i 480i 576i 1080i 1080i50 2160p25 2160p30";
	const std::string choices = "pal ntsc 720p 720p24 720p25 720p30 720p50 3d720p 3d720p50 1080i 1080i50 1080p24 1080p25 1080p30 1080p50 1080p "
				    "3d1080p24 2160p24 2160p25 2160p30 2160p50 2160p 576i 576p 480i 480p";

	// auto: the best the TV takes, at most 1080p
	CHECK_STR(resolve("auto", pref, choices), "1080p50");
	CHECK_STR(resolve("", pref, choices), "1080p50");
	CHECK_STR(resolve("auto", "720p50 576i", choices), "720p50");
	CHECK_STR(resolve("auto", "1080i50 720p50", choices), "1080i50");
	// a TV that reports nothing usable: leave the mode
	CHECK_STR(resolve("auto", "", choices), "");
	CHECK_STR(resolve("auto", "2160p50", choices), "");

	// a chosen mode, if the driver has it
	CHECK_STR(resolve("720p50", pref, choices), "720p50");
	CHECK_STR(resolve("2160p50", pref, choices), "2160p50");
	CHECK_STR(resolve("4320p50", pref, choices), "");
	CHECK_STR(resolve("1080p50", pref, ""), "1080p50");

	// the interface's size
	CHECK(uiHeight("720p50") == 720);
	CHECK(uiHeight("576i") == 720);
	CHECK(uiHeight("1080i50") == 1080);
	CHECK(uiHeight("1080p50") == 1080);
	CHECK(uiHeight("2160p50") == 1080);
	CHECK(uiHeight("") == 720);

	CHECK(listed("a bb c", "bb") && !listed("a bb c", "b"));

	if (!failed)
		printf("videomode: all checks passed\n");
	return failed ? 1 : 0;
}
