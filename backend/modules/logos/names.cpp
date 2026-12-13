#include "names.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace evo {
namespace logos {

const char *const kTypes[] = {".svg", ".png", ".jpg", ".gif", ".webp"};
const size_t kTypeCount = sizeof kTypes / sizeof kTypes[0];

static void replaceAll(std::string &s, const std::string &from, const std::string &to)
{
	for (size_t p = s.find(from); p != std::string::npos; p = s.find(from, p + to.size()))
		s.replace(p, from.size(), to);
}

std::string specialName(std::string name)
{
	// as neutrino's GetSpecialName: tolower byte by byte (UTF-8 capitals
	// such as "Ä" stay), then the replacements in its order
	std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return c < 0x80 ? (char)std::tolower(c) : (char)c; });
	static const char *const pairs[][2] = {
		{" ", "-"}, {"ä", "ae"}, {"ö", "oe"}, {"ü", "ue"}, {"ß", "ss"}, {"ø", "o"}, {"+", "-"}, {"&", "-"},
		{"!", "-"}, {",", "-"}, {";", "-"}, {":", "-"}, {"*", "-"}, {"'", "-"}, {"?", "-"}, {"|", "-"},
		{"/", "-"}, {"\\", "-"},
	};
	for (const auto &p : pairs)
		replaceAll(name, p[0], p[1]);
	return name;
}

std::vector<std::string> fileNames(const Key &k)
{
	std::vector<std::string> v;
	auto add = [&](const std::string &s) {
		if (!s.empty() && std::find(v.begin(), v.end(), s) == v.end())
			v.push_back(s);
	};
	add(k.name);
	add(specialName(k.name));
	if (k.dvb) {
		char b[64];
		unsigned long long id = (unsigned long long)k.tsid << 32 | (unsigned long long)k.onid << 16 | k.sid;
		if (id) {
			snprintf(b, sizeof b, "%llx", id);
			add(b);
		}
		if (k.sat) {
			// enigma2's namespace: the position in tenths, west as 3600 - x
			unsigned pos = (unsigned)(k.position < 0 ? 3600 + k.position : k.position);
			for (int type : {k.serviceType, 1}) {
				snprintf(b, sizeof b, "1_0_%X_%X_%X_%X_%X0000_0_0_0", (unsigned)type, (unsigned)k.sid, (unsigned)k.tsid,
					 (unsigned)k.onid, pos);
				add(b);
			}
		}
	}
	return v;
}

} // namespace logos
} // namespace evo
