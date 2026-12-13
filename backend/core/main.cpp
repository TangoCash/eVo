// evod: starts the core, its modules and the HTTP/SSE server (libmicrohttpd,
// 127.0.0.1:8090: /api/* from the route table, /api/events, the interface's
// files from --ui).
#include "core.h"
#include "http.h"

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <unistd.h>

static volatile sig_atomic_t quit = 0;
static void onSignal(int) { quit = 1; }

int main(int argc, char **argv)
{
	evo::ModuleHost::Paths paths;
	bool list = false;
	evo::HttpServer::Options http;
	http.uiDir = "/usr/share/evo/ui";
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
		else {
			std::cerr << "usage: evod [--modules DIR] [--config DIR] [--list]\n"
				     "            [--listen ADDR] [--port N] [--ui DIR]\n";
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
	evo::HttpServer server(routes, events, httpLog);
	if (!server.start(http))
		return 1;

	signal(SIGINT, onSignal);
	signal(SIGTERM, onSignal);
	signal(SIGPIPE, SIG_IGN);
	while (!quit)
		pause();
	auto t0 = std::chrono::steady_clock::now();
	server.stop();
	auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
	if (ms >= 500)
		httpLog.warn("HTTP-Server brauchte " + std::to_string(ms) + " ms zum Beenden");
	host.stopAll();
	return 0;
}
