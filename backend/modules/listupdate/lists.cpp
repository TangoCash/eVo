#include "lists.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>

namespace evo {
namespace lists {

bool positionOf(const std::string &id, int &position)
{
	char *end = nullptr;
	if (id.empty() || !isdigit((unsigned char)id[0]))
		return false;
	const double deg = strtod(id.c_str(), &end);
	if (deg > 180 || !((*end == 'E' || *end == 'W') && !end[1]))
		return false;
	position = int(deg * 10 + 0.5) * (*end == 'W' ? -1 : 1);
	return true;
}

bool validId(const std::string &id)
{
	return !id.empty() && id.size() <= 40 && id[0] != '.' &&
	       std::all_of(id.begin(), id.end(), [](unsigned char c) { return isalnum(c) || c == '.' || c == '-' || c == '_'; });
}

std::vector<Region> regions(const Json::Value &tree)
{
	std::map<std::string, std::string> services, bouquets;
	if (tree.isObject() && tree["tree"].isArray())
		for (const auto &t : tree["tree"]) {
			if (!t.isObject() || !t["path"].isString() || !t["sha"].isString())
				continue;
			const std::string path = t["path"].asString();
			const size_t slash = path.find('/');
			if (slash == std::string::npos)
				continue;
			const std::string dir = path.substr(0, slash), file = path.substr(slash + 1);
			if (dir == "start" || dir == "end" || !validId(dir))
				continue;
			if (file == "services.xml")
				services[dir] = t["sha"].asString();
			else if (file == "bouquets.xml")
				bouquets[dir] = t["sha"].asString();
		}
	std::vector<Region> out;
	for (const auto &s : services) {
		auto b = bouquets.find(s.first);
		if (b == bouquets.end())
			continue;
		Region r;
		r.id = s.first;
		r.version = s.second.substr(0, 12) + "-" + b->second.substr(0, 12);
		r.sat = positionOf(r.id, r.position);
		out.push_back(r);
	}
	std::stable_sort(out.begin(), out.end(), [](const Region &a, const Region &b) { return a.sat != b.sat ? a.sat : a.position < b.position; });
	return out;
}

std::string createdDate(const std::string &xml)
{
	// dd.mm.yyyy within the first comment
	const std::string s = xml.substr(0, xml.find("-->"));
	for (size_t i = 0; i + 10 <= s.size(); i++) {
		bool ok = true;
		for (size_t k = 0; k < 10 && ok; k++)
			ok = k == 2 || k == 5 ? s[i + k] == '.' : isdigit((unsigned char)s[i + k]) != 0;
		if (ok)
			return s.substr(i + 6, 4) + "-" + s.substr(i + 3, 2) + "-" + s.substr(i, 2);
	}
	return "";
}

std::string document(const std::vector<std::string> &parts)
{
	std::string s = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<zapit api=\"4\">\n";
	for (const auto &p : parts)
		s += p + "\n";
	return s + "</zapit>\n";
}

} // namespace lists
} // namespace evo
