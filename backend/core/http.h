// evod's HTTP server (libmicrohttpd): /api/* from the route table,
// /api/events as server-sent events from the event bus, everything else
// from the interface's directory (index.html for "/").
#pragma once
#include "core.h"

#include <string>

struct MHD_Daemon;

namespace evo {

class HttpServer {
public:
	struct Options {
		/** 127.0.0.1 (the box's own browser) or 0.0.0.0 (development) */
		std::string address = "127.0.0.1";
		int port = 8090;
		/** the interface (ui/build); empty: API only */
		std::string uiDir;
	};
	HttpServer(RouteTable &routes, EventBus &events, Log &log);
	~HttpServer();
	bool start(const Options &o);
	void stop();

	// libmicrohttpd callbacks
	struct Conn;
	RouteTable &routes;
	EventBus &events;
	Log &log;
	Options opts;

private:
	MHD_Daemon *daemon_ = nullptr;
};

} // namespace evo
