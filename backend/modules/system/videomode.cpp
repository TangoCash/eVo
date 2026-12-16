#include "videomode.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace evo::videomode {

const char *const kAutoOrder[] = {"1080p50", "1080i50", "720p50", "1080p", "1080i", "720p", nullptr};

const char *const kOffered[] = {"720p50",  "720p",    "1080i50", "1080i",   "1080p24", "1080p25", "1080p30",
				"1080p50", "1080p",   "2160p24", "2160p25", "2160p30", "2160p50", "2160p", nullptr};

namespace {

// CEA-861 video codes of the offered modes
const struct {
	int vic;
	const char *mode;
} kVics[] = {
	{4, "720p"},	 {5, "1080i"},	  {16, "1080p"},   {19, "720p50"},  {20, "1080i50"},
	{31, "1080p50"}, {32, "1080p24"}, {33, "1080p25"}, {34, "1080p30"}, {93, "2160p24"},
	{94, "2160p25"}, {95, "2160p30"}, {96, "2160p50"}, {97, "2160p"},
};

bool hexCode(const std::string &w)
{
	return !w.empty() && w.size() <= 2 && std::all_of(w.begin(), w.end(), [](unsigned char c) { return std::isxdigit(c); });
}

bool has(const std::vector<std::string> &v, const std::string &w)
{
	return std::find(v.begin(), v.end(), w) != v.end();
}

} // namespace

bool listed(const std::string &list, const std::string &w)
{
	std::istringstream in(list);
	std::string x;
	while (in >> x)
		if (x == w)
			return true;
	return false;
}

std::string vicName(int vic)
{
	for (const auto &v : kVics)
		if (v.vic == vic)
			return v.mode;
	return "";
}

std::vector<std::string> tvModes(const std::string &preferred, const std::string &monitorModes)
{
	std::vector<std::string> found;
	std::istringstream in(monitorModes);
	std::string w;
	while (in >> w)
		if (hexCode(w)) {
			std::string m = vicName((int)strtol(w.c_str(), nullptr, 16));
			if (!m.empty())
				found.push_back(m);
		}
	std::vector<std::string> out;
	for (int i = 0; kOffered[i]; ++i)
		if (listed(preferred, kOffered[i]) || has(found, kOffered[i]))
			out.push_back(kOffered[i]);
	return out;
}

std::vector<Offer> offers(const std::string &choices, const std::vector<std::string> &tv)
{
	std::vector<Offer> out;
	for (int i = 0; kOffered[i]; ++i)
		if (choices.empty() || listed(choices, kOffered[i]))
			out.push_back({kOffered[i], has(tv, kOffered[i])});
	return out;
}

std::string resolve(const std::string &setting, const std::vector<std::string> &tv, const std::string &choices)
{
	if (setting.empty() || setting == "auto") {
		for (int i = 0; kAutoOrder[i]; ++i)
			if (has(tv, kAutoOrder[i]) && (choices.empty() || listed(choices, kAutoOrder[i])))
				return kAutoOrder[i];
		return ""; // the TV says nothing usable: keep the mode
	}
	if (!choices.empty() && !listed(choices, setting))
		return "";
	return setting;
}

std::string forFrameRate(const std::string &base, int mHz, const std::vector<std::string> &tv, const std::string &choices)
{
	auto near = [mHz](int r) { return mHz >= r - 100 && mHz <= r + 100; };
	std::string hz;
	if (near(23976) || near(24000))
		hz = "24";
	else if (near(25000) || near(50000))
		hz = "50";
	else if (near(29970) || near(30000) || near(59940) || near(60000))
		hz = "60";
	else
		return base;
	size_t at = base.find_first_of("ip");
	if (at == std::string::npos || at == 0)
		return base;
	std::string lines = base.substr(0, at);
	char scan = base[at];
	std::string baseHz = base.substr(at + 1);
	if ((baseHz.empty() ? "60" : baseHz) == hz)
		return base;
	std::vector<std::string> want;
	auto add = [&](const std::string &l, char s) { want.push_back(l + s + (hz == "60" ? "" : hz)); };
	if (hz == "24") {
		// progressive only; the other UHD/HD lines keep the interface's size
		if (lines == "1080" || lines == "2160") {
			add(lines, 'p');
			add(lines == "1080" ? "2160" : "1080", 'p');
		}
	} else
		add(lines, scan);
	for (const auto &m : want)
		if (has(tv, m) && (choices.empty() || listed(choices, m)))
			return m;
	return base;
}

int uiHeight(const std::string &mode)
{
	return mode.rfind("1080", 0) == 0 || mode.rfind("2160", 0) == 0 ? 1080 : 720;
}

} // namespace evo::videomode
