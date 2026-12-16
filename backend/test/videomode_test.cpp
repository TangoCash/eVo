// The video mode from the setting "resolution" (modules/system/videomode.cpp).
#include "../modules/system/videomode.h"

#include <cstdio>
#include <string>
#include <vector>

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
	const auto tv = tvModes(pref, "");
	auto join = [](const std::vector<std::string> &v) {
		std::string s;
		for (const auto &x : v)
			s += (s.empty() ? "" : " ") + x;
		return s;
	};
	CHECK_STR(join(tv), "720p50 720p 1080i50 1080i 1080p50 1080p 2160p25 2160p30");

	// auto: the best the TV takes, at most 1080p, 50 Hz before 60 Hz
	CHECK_STR(resolve("auto", tv, choices), "1080p50");
	CHECK_STR(resolve("", tv, choices), "1080p50");
	CHECK_STR(resolve("auto", {"720p50"}, choices), "720p50");
	CHECK_STR(resolve("auto", {"1080i50", "720p50"}, choices), "1080i50");
	CHECK_STR(resolve("auto", {"720p", "1080p", "1080i"}, choices), "1080p");
	CHECK_STR(resolve("auto", {"720p", "1080p50"}, choices), "1080p50");
	// a TV that reports nothing usable: leave the mode
	CHECK_STR(resolve("auto", {}, choices), "");
	CHECK_STR(resolve("auto", {"2160p50"}, choices), "");

	// a chosen mode, if the driver has it, whether the TV reports it or not
	CHECK_STR(resolve("720p50", tv, choices), "720p50");
	CHECK_STR(resolve("2160p50", tv, choices), "2160p50");
	CHECK_STR(resolve("1080p24", tv, choices), "1080p24");
	CHECK_STR(resolve("4320p50", tv, choices), "");
	CHECK_STR(resolve("1080p50", tv, ""), "1080p50");

	// monitor_modes: hd51 (hex codes only), a UHD TV that runs 2160p50
	// although it reports 2160p up to 30 Hz, and 1080p100/120 (not offered)
	CHECK_STR(join(tvModes("", "5f\n10\n1f\n04\n13\n05\n14\n20\n21\n22\n5d\n5e\n07\n16\n03\n12\n3f\n40\n")),
		  "720p50 720p 1080i50 1080i 1080p24 1080p25 1080p30 1080p50 1080p 2160p24 2160p25 2160p30");
	// hd6x: code and name per line
	CHECK_STR(join(tvModes("", "02    480p\n13      720p50\n04      720p\n1f      1080p50\n10      1080p\n5d      2160p24\n")),
		  "720p50 720p 1080p50 1080p 2160p24");
	// both sources together, each mode once
	CHECK_STR(join(tvModes("1080p50 1080p24", "1f 60")), "1080p24 1080p50 2160p50");
	CHECK_STR(vicName(97), "2160p");
	CHECK_STR(vicName(2), "");

	// offers: the driver's modes, marked by the TV's
	auto o = offers(choices, tv);
	CHECK(o.size() == 14);
	CHECK(o.front().mode == "720p50" && o.front().tv);
	CHECK(o[4].mode == "1080p24" && !o[4].tv);
	CHECK(offers("720p50 1080p50 576i", {"1080p50"}).size() == 2);
	CHECK(offers("720p50 1080p50 576i", {"1080p50"})[1].tv);
	CHECK(offers("", {}).size() == 14);

	// automatic frame rate (the 1080p TV above, no 24 Hz: 1080p24 added)
	auto afr = tv;
	afr.push_back("1080p24");
	CHECK_STR(forFrameRate("1080p50", 23976, afr, choices), "1080p24");
	CHECK_STR(forFrameRate("1080p50", 24000, afr, choices), "1080p24");
	CHECK_STR(forFrameRate("1080p50", 25000, afr, choices), "1080p50");
	CHECK_STR(forFrameRate("1080p50", 50000, afr, choices), "1080p50");
	CHECK_STR(forFrameRate("1080p50", 29970, afr, choices), "1080p");
	CHECK_STR(forFrameRate("1080p50", 59940, afr, choices), "1080p");
	CHECK_STR(forFrameRate("1080i50", 60000, afr, choices), "1080i");
	CHECK_STR(forFrameRate("1080i50", 23976, afr, choices), "1080p24");
	CHECK_STR(forFrameRate("720p50", 59940, afr, choices), "720p");
	CHECK_STR(forFrameRate("1080p", 25000, afr, choices), "1080p50");
	CHECK_STR(forFrameRate("1080p", 60000, afr, choices), "1080p");
	// 24 fps: not on 720p (the interface would change size), not without the TV
	CHECK_STR(forFrameRate("720p50", 23976, afr, choices), "720p50");
	CHECK_STR(forFrameRate("1080p50", 23976, tv, choices), "1080p50");
	// a UHD TV with 2160p24 only (.221 without 1080p24): 1080p50 -> 2160p24
	CHECK_STR(forFrameRate("1080p50", 23976, {"1080p50", "2160p24"}, choices), "2160p24");
	CHECK_STR(forFrameRate("2160p50", 23976, {"2160p50", "2160p24", "1080p24"}, choices), "2160p24");
	// 2160p60 the TV does not report: stays
	CHECK_STR(forFrameRate("2160p50", 59940, {"2160p50", "2160p30"}, choices), "2160p50");
	// the driver lacks it, odd and unknown rates, unknown base
	CHECK_STR(forFrameRate("1080p50", 23976, afr, "1080p50"), "1080p50");
	CHECK_STR(forFrameRate("1080p50", 12500, afr, choices), "1080p50");
	CHECK_STR(forFrameRate("1080p50", 0, afr, choices), "1080p50");
	CHECK_STR(forFrameRate("pal", 23976, afr, choices), "pal");
	CHECK_STR(forFrameRate("", 23976, afr, choices), "");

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
