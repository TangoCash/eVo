// The routes against their users, read from the sources (no evod runs):
// every API call of the interface (ui/src/api/client.ts, the web
// interface's own calls in ui/src/webif) has a route in evod, every entry of
// port 80's WEBIF_ROUTES (core/main.cpp) names one, and the API help
// (ui/src/webif/apidoc.ts) documents each route and nothing else.
// Usage: routes_test <evo source root>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static int failed = 0;

struct Route {
	std::string method, path; // path with {param} as registered, /api in front
	bool operator<(const Route &o) const { return method != o.method ? method < o.method : path < o.path; }
};

static std::string readFile(const fs::path &p)
{
	std::ifstream f(p);
	std::stringstream s;
	s << f.rdbuf();
	return s.str();
}

static std::vector<std::string> segments(const std::string &p)
{
	std::vector<std::string> v;
	std::string cur;
	for (char c : p) {
		if (c == '/') {
			if (!cur.empty())
				v.push_back(cur);
			cur.clear();
		} else {
			cur += c;
		}
	}
	if (!cur.empty())
		v.push_back(cur);
	return v;
}

static bool param(const std::string &s) { return !s.empty() && s[0] == '{'; }

/* `path` (a use: {} or * for a variable segment) reaches `route` */
static bool reaches(const std::string &method, const std::string &path, const Route &route)
{
	if (method != route.method)
		return false;
	auto a = segments(path), b = segments(route.path);
	if (a.size() != b.size())
		return false;
	for (size_t i = 0; i < a.size(); i++)
		if (a[i] != b[i] && !param(a[i]) && a[i] != "*" && !param(b[i]))
			return false;
	return true;
}

static bool reachesAny(const std::string &method, const std::string &path, const std::set<Route> &routes)
{
	for (const auto &r : routes)
		if (reaches(method, path, r))
			return true;
	return false;
}

/* a path written in the interface: ${...} -> {}, query cut off */
static std::string uiPath(std::string p)
{
	p = std::regex_replace(p, std::regex(R"(\$\{[^}]*\})"), "{}");
	auto q = p.find('?');
	if (q != std::string::npos)
		p.erase(q);
	while (p.size() > 1 && p.back() == '/')
		p.pop_back();
	return p;
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: routes_test <evo source root>\n");
		return 2;
	}
	const fs::path root = argv[1];

	/* evod's routes: add([owner,] "METHOD", "/path", ...) in core and the
	 * modules, below /api; login, logout and the event stream the HTTP
	 * server answers itself (core/http.cpp) */
	std::set<Route> routes = {
		{"GET", "/api/login"}, {"POST", "/api/login"}, {"PUT", "/api/login"},
		{"POST", "/api/logout"}, {"GET", "/api/events"},
	};
	std::set<Route> example; // the example module's: not in the images
	const std::regex add(R"re(add\(\s*(?:"[a-z-]+"\s*,\s*)?"(GET|POST|PUT|DELETE)"\s*,\s*"(/[^"]*)")re");
	for (const auto &e : fs::recursive_directory_iterator(root / "backend")) {
		const auto &p = e.path();
		if (p.extension() != ".cpp" || p.string().find("/test/") != std::string::npos)
			continue;
		std::string s = readFile(p);
		for (std::sregex_iterator i(s.begin(), s.end(), add), end; i != end; ++i) {
			Route r{(*i)[1], "/api" + (*i)[2].str()};
			routes.insert(r);
			if (p.string().find("/modules/example/") != std::string::npos)
				example.insert(r);
		}
	}
	if (routes.size() < 50) {
		fprintf(stderr, "only %zu routes found below %s/backend\n", routes.size(), root.c_str());
		return 1;
	}

	/* the interface's calls: get/post/put/del(b('/api/...')) in client.ts,
	 * call(base, 'METHOD', '/api/...') in the web interface */
	std::map<Route, std::string> calls;
	const std::regex verb(R"re(\b(get|post|put|del)\s*(?:<[^()]*?>)?\(\s*b\(\s*([`'"])(/api[^`'"]*)\2)re");
	const std::regex call(R"re(\bcall\s*(?:<[^()]*?>)?\(\s*base\s*,\s*'(GET|POST|PUT|DELETE)'\s*,\s*([`'"])(/api[^`'"]*)\2)re");
	const std::map<std::string, std::string> methods = {{"get", "GET"}, {"post", "POST"}, {"put", "PUT"}, {"del", "DELETE"}};
	for (const auto &e : fs::recursive_directory_iterator(root / "ui" / "src")) {
		const auto &p = e.path();
		std::string name = p.filename().string();
		if ((p.extension() != ".ts" && p.extension() != ".tsx") || name == "mock.ts" || name == "apidoc.ts")
			continue;
		std::string s = readFile(p), where = fs::relative(p, root).string();
		for (std::sregex_iterator i(s.begin(), s.end(), verb), end; i != end; ++i)
			calls.emplace(Route{methods.at((*i)[1]), uiPath((*i)[3])}, where);
		for (std::sregex_iterator i(s.begin(), s.end(), call), end; i != end; ++i)
			calls.emplace(Route{(*i)[1], uiPath((*i)[3])}, where);
	}
	if (calls.size() < 50) {
		fprintf(stderr, "only %zu API calls found in ui/src\n", calls.size());
		return 1;
	}
	for (const auto &c : calls)
		if (!reachesAny(c.first.method, c.first.path, routes)) {
			fprintf(stderr, "%s: %s %s has no route in evod\n", c.second.c_str(), c.first.method.c_str(), c.first.path.c_str());
			failed++;
		}

	/* port 80's list: "METHOD /api/path" with * for a segment */
	std::string mainCpp = readFile(root / "backend" / "core" / "main.cpp");
	size_t from = mainCpp.find("WEBIF_ROUTES");
	size_t to = from == std::string::npos ? from : mainCpp.find("};", from);
	if (to == std::string::npos) {
		fprintf(stderr, "core/main.cpp: no WEBIF_ROUTES\n");
		return 1;
	}
	std::string list = mainCpp.substr(from, to - from);
	const std::regex entry(R"re("(GET|POST|PUT|DELETE) (/api[^"]*)")re");
	size_t entries = 0;
	for (std::sregex_iterator i(list.begin(), list.end(), entry), end; i != end; ++i) {
		entries++;
		if (!reachesAny((*i)[1], (*i)[2], routes)) {
			fprintf(stderr, "core/main.cpp: WEBIF_ROUTES \"%s %s\" names no route\n", (*i)[1].str().c_str(), (*i)[2].str().c_str());
			failed++;
		}
	}
	if (!entries) {
		fprintf(stderr, "core/main.cpp: WEBIF_ROUTES is empty\n");
		failed++;
	}

	/* the API help: keys "METHOD /api/path/{param}" as GET /api/routes gives
	 * them, so with the routes' own parameter names */
	std::string doc = readFile(root / "ui" / "src" / "webif" / "apidoc.ts");
	const std::regex key(R"re('(GET|POST|PUT|DELETE) (/api[^']*)'\s*:)re");
	std::set<Route> documented;
	for (std::sregex_iterator i(doc.begin(), doc.end(), key), end; i != end; ++i)
		documented.insert({(*i)[1], (*i)[2]});
	for (const auto &d : documented)
		if (!routes.count(d)) {
			fprintf(stderr, "ui/src/webif/apidoc.ts: %s %s is no route of evod\n", d.method.c_str(), d.path.c_str());
			failed++;
		}
	for (const auto &r : routes)
		if (!documented.count(r) && !example.count(r)) {
			fprintf(stderr, "ui/src/webif/apidoc.ts: %s %s is not documented\n", r.method.c_str(), r.path.c_str());
			failed++;
		}

	if (failed) {
		fprintf(stderr, "%d check(s) failed\n", failed);
		return 1;
	}
	printf("routes: %zu routes, %zu interface calls, %zu web interface entries, %zu documented: all checks passed\n",
	       routes.size(), calls.size(), entries, documented.size());
	return 0;
}
