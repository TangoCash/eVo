#include "devices.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <dirent.h>

namespace evo {
namespace dvb {

// "<prefix><number>" -> number, -1 for anything else
static int numbered(const char *name, const char *prefix)
{
	size_t n = strlen(prefix);
	if (strncmp(name, prefix, n) != 0 || !name[n])
		return -1;
	char *end = nullptr;
	long v = strtol(name + n, &end, 10);
	return *end || v < 0 ? -1 : (int)v;
}

static std::vector<std::pair<int, std::string>> entries(const std::string &dir, const char *prefix)
{
	std::vector<std::pair<int, std::string>> out;
	DIR *d = opendir(dir.c_str());
	if (!d)
		return out;
	while (struct dirent *e = readdir(d)) {
		int n = numbered(e->d_name, prefix);
		if (n >= 0)
			out.emplace_back(n, dir + "/" + e->d_name);
	}
	closedir(d);
	std::sort(out.begin(), out.end());
	return out;
}

std::vector<FrontendDev> findFrontends(const std::string &root)
{
	std::vector<FrontendDev> out;
	for (auto &a : entries(root, "adapter"))
		for (auto &f : entries(a.second, "frontend")) {
			FrontendDev d;
			d.adapter = a.first;
			d.frontend = f.first;
			d.index = (int)out.size();
			d.path = f.second;
			out.push_back(d);
		}
	return out;
}

} // namespace dvb
} // namespace evo
