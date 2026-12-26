// evod: starts the core, its modules and the HTTP/SSE servers (libmicrohttpd):
// port 8090 for the interface (/api/* from the route table, /api/events, the
// interface's files from --ui; from elsewhere than loopback only with an API
// token) and port 80 for the web interface (its page and the routes in
// WEBIF_ROUTES only, writing after the login; http.h, core.h Access).
#include "core.h"
#include "http.h"

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <algorithm>
#include <cstdio>
#include <fnmatch.h>
#include <cstring>
#include <iostream>
#include <unistd.h>
#include <vector>

// what the web interface (ui/src/webif) calls: keep in step with it
static const std::vector<std::string> WEBIF_ROUTES = {
	"GET /api/events",
	"GET /api/current",
	"GET /api/settings/system",
	"POST /api/webif/key",
	"POST /api/webif/message",
	"GET /api/webif/screenshot",
	"GET /api/bouquets",
	"GET /api/bouquets/*/channels",
	"GET /api/epg/now",
	"GET /api/epg/channel/*",
	"GET /api/epg/grid",
	"POST /api/zap",
	"GET /api/timers",
	"POST /api/timers",
	"DELETE /api/timers/*",
	"GET /api/recordings",
	"DELETE /api/recordings/*",
	"POST /api/recordings/*/play",
	"GET /api/tuners",
	"GET /api/settings/theme",
	"PUT /api/settings/theme",
	"GET /api/system",
	"POST /api/system/standby",
	"POST /api/system/wakeup",
	"POST /api/system/restart-ui",
	"POST /api/system/reboot",
	"POST /api/system/shutdown",
	"GET /api/system/sleep",
	"POST /api/system/sleep",
	"GET /api/tokens",
	"POST /api/tokens",
	"DELETE /api/tokens/*",
	"GET /api/routes",
	// the settings tab (webif/Settings.tsx, webif/settings/)
	"GET /api/modules",
	"PUT /api/modules/*",
	"PUT /api/settings/system",
	"POST /api/settings/system/resolution/*",
	"GET /api/settings/stbproc",
	"PUT /api/settings/stbproc",
	"GET /api/settings/cec",
	"PUT /api/settings/cec",
	"GET /api/pip",
	"GET /api/tunershare",
	"PUT /api/tunershare",
	"POST /api/tunershare/boxes/*/pair",
	"POST /api/tunershare/boxes/*/pin",
	"PUT /api/tunershare/boxes/*",
	"DELETE /api/tunershare/boxes/*",
	"DELETE /api/tunershare/clients/*",
	"PUT /api/pip",
	"GET /api/settings/epg",
	"PUT /api/settings/epg",
	"POST /api/epg/refresh",
	"GET /api/settings/meta",
	"PUT /api/settings/meta",
	"POST /api/meta/test/*",
	"DELETE /api/meta/cache",
	"GET /api/settings/storage",
	"PUT /api/settings/storage",
	"GET /api/ca/softcams",
	"POST /api/ca/softcams/*/*",
	"GET /api/ca/ci",
	"POST /api/ca/ci/*/*",
	"GET /api/settings/ci",
	"PUT /api/settings/ci",
	"GET /api/network",
	"PUT /api/network",
	"POST /api/system/update",
	"POST /api/system/neutrino",
	"GET /api/multiboot",
	"POST /api/multiboot/select",
	"PUT /api/tuners/*",
	"GET /api/satellites",
	"GET /api/scan",
	"GET /api/scan/regions",
	"POST /api/scan",
	"DELETE /api/scan",
	"GET /api/settings/channels",
	"PUT /api/settings/channels",
	"GET /api/channels/import",
	"POST /api/*/import",
	"GET /api/listupdate",
	"PUT /api/listupdate",
	"POST /api/listupdate/check",
	"POST /api/listupdate/install",
	"GET /api/waiputv",
	"PUT /api/waiputv",
	"POST /api/waiputv/login",
	"DELETE /api/waiputv/login",
	"POST /api/waiputv/refresh",
	"GET /api/iptv/playlists",
	"POST /api/iptv/playlists",
	"PUT /api/iptv/playlists/*",
	"DELETE /api/iptv/playlists/*",
	"POST /api/iptv/playlists/*/refresh",
	"PUT /api/bouquets/order",
	"PUT /api/bouquets/*/name",
	"PUT /api/favorites",
	"POST /api/bouquets/*/move",
	"DELETE /api/bouquets/*/channels/*",
};

static volatile sig_atomic_t quit = 0;
static void onSignal(int) { quit = 1; }

int main(int argc, char **argv)
{
	evo::ModuleHost::Paths paths;
	bool list = false;
	evo::HttpServer::Options http;
	http.uiDir = "/usr/share/evo/ui";
	evo::HttpServer::Options webif;
	webif.address = "0.0.0.0";
	webif.port = 80;
	webif.allow = WEBIF_ROUTES;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--modules") && i + 1 < argc)
			paths.modules = argv[++i];
		else if (!strcmp(argv[i], "--config") && i + 1 < argc)
			paths.config = paths.data = argv[++i];
		else if (!strcmp(argv[i], "--list"))
			list = true;
		else if (!strcmp(argv[i], "--listen") && i + 1 < argc)
			http.address = argv[++i];
		else if (!strcmp(argv[i], "--port") && i + 1 < argc)
			http.port = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--ui") && i + 1 < argc)
			http.uiDir = argv[++i];
		else if (!strcmp(argv[i], "--webif-listen") && i + 1 < argc)
			webif.address = argv[++i];
		else if (!strcmp(argv[i], "--webif-port") && i + 1 < argc)
			webif.port = atoi(argv[++i]);
		else {
			std::cerr << "usage: evod [--modules DIR] [--config DIR] [--list]\n"
				     "            [--listen ADDR] [--port N] [--ui DIR]\n"
				     "            [--webif-listen ADDR] [--webif-port N (0: off)]\n";
			return 2;
		}
	}

	evo::RouteTable routes;
	evo::EventBus events;
	evo::ServiceRegistry services;
	evo::ModuleHost host(paths, routes, events, services);
	host.addCoreRoutes();
	host.addStatic();
	host.loadDirectory();
	host.startAll();

	for (const auto &s : host.status())
		std::cerr << "module " << s.info.name << ": " << evo::stateName(s.state) << (s.reason.empty() ? "" : " — " + s.reason) << "\n";
	if (list) {
		Json::StreamWriterBuilder w;
		std::cout << Json::writeString(w, host.toJson()) << "\n";
		return 0;
	}

	evo::StderrLog httpLog("http");
	evo::Access access(paths.config + "/api.secret.json");
	access.addRoutes(routes);
	http.access = webif.access = &access;
	// the API's routes for the web interface's API help: method, path,
	// module and what port 80 allows (null: 8090 only, "read", "login")
	routes.add("core", "GET", "/routes", [&routes](const evo::Request &) {
		Json::Value out(Json::arrayValue);
		for (const auto &e : routes.list()) {
			Json::Value r;
			r["method"] = e.method;
			r["path"] = "/api" + e.path;
			r["module"] = e.owner;
			// the route with its placeholders filled (want) and as a pattern
			std::string want = e.method + " /api", pattern = want, seg;
			for (size_t i = 1; i <= e.path.size(); i++) {
				if (i == e.path.size() || e.path[i] == '/') {
					bool ph = seg.size() > 1 && seg[0] == '{';
					want += "/" + (ph ? std::string("x") : seg);
					pattern += "/" + (ph ? std::string("*") : seg);
					seg.clear();
				} else
					seg += e.path[i];
			}
			bool open = false, some = false;
			for (const auto &a : WEBIF_ROUTES) {
				open |= fnmatch(a.c_str(), want.c_str(), FNM_PATHNAME) == 0;
				// some of its values only: POST /api/system/{action}
				some |= fnmatch(pattern.c_str(), a.c_str(), FNM_PATHNAME) == 0;
			}
			r["webif"] = !open && !some ? Json::Value() : Json::Value(e.method == "GET" ? "read" : "login");
			if (!open && some) {
				Json::Value which(Json::arrayValue);
				for (const auto &a : WEBIF_ROUTES)
					if (fnmatch(pattern.c_str(), a.c_str(), FNM_PATHNAME) == 0)
						which.append(a.substr(a.find(' ') + 1));
				r["webifOnly"] = which;
			}
			out.append(r);
		}
		return evo::Response::json(out);
	});
	http.tokenOffBox = true;
	webif.loginToWrite = true;
	evo::HttpServer server(routes, events, httpLog);
	if (!server.start(http))
		return 1;
	// the web interface, when its module runs (a module switched off at
	// runtime takes its routes along, the page stays); a taken port
	// (neutrino's nhttpd) leaves it out, evod goes on without it
	webif.uiDir = http.uiDir;
	bool webifRuns = false;
	for (const auto &s : host.status())
		if (s.info.name == "webif" && s.state == evo::ModuleStatus::State::Running)
			webifRuns = true;
	evo::StderrLog webifLog("webif-http");
	evo::HttpServer webifServer(routes, events, webifLog);
	if (webifRuns && webif.port > 0 && !webifServer.start(webif))
		webifLog.warn("Weboberfläche nicht verfügbar");

	signal(SIGINT, onSignal);
	signal(SIGTERM, onSignal);
	signal(SIGPIPE, SIG_IGN);
	while (!quit)
		pause();
	auto t0 = std::chrono::steady_clock::now();
	webifServer.stop();
	server.stop();
	auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
	if (ms >= 500)
		httpLog.warn("HTTP-Server brauchte " + std::to_string(ms) + " ms zum Beenden");
	host.stopAll();
	return 0;
}
