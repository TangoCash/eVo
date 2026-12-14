// evod's HTTP server (libmicrohttpd): /api/* from the route table,
// /api/events as server-sent events from the event bus, everything else
// from the interface's directory (index.html of a directory).
//
// evod runs two: the interface's on port 8090 (everything; the box's own
// browser on loopback, anyone else with an API token) and the web
// interface's on port 80 (the LAN), which serves only the files of /webif/
// (and the fonts) and the API routes of Options::allow — reading free,
// writing after the login.
#pragma once
#include "core.h"

#include <string>
#include <vector>

struct MHD_Daemon;

namespace evo {

class HttpServer {
public:
	struct Options {
		/** 0.0.0.0, or 127.0.0.1 for the box's own browser only */
		std::string address = "0.0.0.0";
		int port = 8090;
		/** the interface (ui/build); empty: API only */
		std::string uiDir;
		/** non-empty: only these API routes, "METHOD /api/path" with
		 *  fnmatch patterns ('*' within one path segment), only the files
		 *  below /webif/ and /fonts/ ("/" goes to /webif/), and POST/PUT
		 *  only with a JSON body (a page elsewhere can't send one without
		 *  a CORS preflight, which is not answered); /api/login and
		 *  /api/logout from access */
		std::vector<std::string> allow;
		/** tokens and the login (api.secret.json) */
		Access *access = nullptr;
		/** a client that is not on loopback needs a token, as
		 *  "Authorization: Bearer <token>", ?token=<token> (EventSource,
		 *  images) or the cookie evo_token, which a valid ?token= sets
		 *  (http://box:8090/?token=... in a browser) */
		bool tokenOffBox = false;
		/** with allow: POST/PUT/DELETE need the login's session cookie */
		bool loginToWrite = false;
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
