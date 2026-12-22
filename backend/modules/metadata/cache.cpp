#include "cache.h"

#include <json/json.h>

#include <cctype>
#include <dirent.h>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace evo {
namespace meta {

namespace {

bool starts(const std::string &s, const char *p) { return s.rfind(p, 0) == 0; }
bool temporary(const std::string &s) { return s.size() > 4 && s.compare(s.size() - 4, 4, ".tmp") == 0; }

std::string slurp(const std::string &p)
{
	std::ifstream f(p, std::ios::binary);
	std::stringstream s;
	s << f.rdbuf();
	return s.str();
}

/** an answer's time; 0 when it is none */
int64_t answerTime(const std::string &text)
{
	Json::Value v;
	std::string err;
	std::unique_ptr<Json::CharReader> r(Json::CharReaderBuilder().newCharReader());
	if (!r->parse(text.data(), text.data() + text.size(), &v, &err) || !v.isObject() || !v["at"].isIntegral())
		return 0;
	return v["at"].asInt64();
}

/** the names img-... in a text */
void imagesOf(const std::string &text, std::set<std::string> &out)
{
	for (size_t p = text.find("img-"); p != std::string::npos; p = text.find("img-", p + 4)) {
		size_t e = p + 4;
		while (e < text.size() && (isalnum((unsigned char)text[e]) || text[e] == '.'))
			e++;
		out.insert(text.substr(p, e - p));
	}
}

} // namespace

std::vector<CacheFile> cacheFiles(const std::string &dir)
{
	std::vector<CacheFile> out;
	DIR *d = opendir(dir.c_str());
	if (!d)
		return out;
	while (struct dirent *e = readdir(d)) {
		CacheFile f;
		f.name = e->d_name;
		struct stat st;
		if (!isCacheFile(f.name) || stat((dir + "/" + f.name).c_str(), &st) != 0 || !S_ISREG(st.st_mode))
			continue;
		f.size = st.st_size;
		f.mtime = st.st_mtime;
		out.push_back(f);
	}
	closedir(d);
	return out;
}

Swept sweepCache(const std::string &dir, int64_t now, int days, const std::string &keep)
{
	constexpr int64_t DAY = 86400;
	Swept r;
	std::set<std::string> used;
	imagesOf(keep, used);
	const auto files = cacheFiles(dir);
	auto drop = [&](const CacheFile &f, int &count) {
		if (unlink((dir + "/" + f.name).c_str()) == 0) {
			count++;
			r.bytes += f.size;
		}
	};
	for (const auto &f : files) {
		if (!starts(f.name, "q-") || temporary(f.name))
			continue;
		const std::string text = slurp(dir + "/" + f.name);
		if (now - answerTime(text) >= days * DAY)
			drop(f, r.answers);
		else
			imagesOf(text, used);
	}
	for (const auto &f : files) {
		if (now - f.mtime < DAY)
			continue;
		if (temporary(f.name))
			drop(f, starts(f.name, "q-") ? r.answers : r.images);
		else if (starts(f.name, "img-") && !used.count(f.name))
			drop(f, r.images);
	}
	return r;
}

bool isCacheFile(const std::string &name) { return starts(name, "q-") || starts(name, "img-"); }

} // namespace meta
} // namespace evo
