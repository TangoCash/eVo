#include "http.h"

#include <microhttpd.h>

#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <fnmatch.h>
#include <mutex>
#include <netinet/in.h>
#include <set>
#include <sys/stat.h>
#include <unistd.h>

#if MHD_VERSION < 0x00097002
typedef int MHD_Result;
#else
typedef enum MHD_Result MHD_Result;
#endif

namespace evo {

/* one request: the body arrives in pieces before the last call */
struct HttpServer::Conn {
	std::string body;
	bool sse = false;
};

namespace {

const char *mimeOf(const std::string &path)
{
	auto dot = path.rfind('.');
	std::string ext = dot == std::string::npos ? "" : path.substr(dot + 1);
	if (ext == "html") return "text/html; charset=utf-8";
	if (ext == "js") return "text/javascript; charset=utf-8";
	if (ext == "css") return "text/css; charset=utf-8";
	if (ext == "json") return "application/json";
	if (ext == "svg") return "image/svg+xml";
	if (ext == "png") return "image/png";
	if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
	if (ext == "webp") return "image/webp";
	if (ext == "woff2") return "font/woff2";
	if (ext == "txt") return "text/plain; charset=utf-8";
	return "application/octet-stream";
}

MHD_Result queue(MHD_Connection *c, int status, MHD_Response *r, const char *type)
{
	if (type)
		MHD_add_response_header(r, "Content-Type", type);
	MHD_add_response_header(r, "Cache-Control", "no-store");
	MHD_Result ret = MHD_queue_response(c, status, r);
	MHD_destroy_response(r);
	return ret;
}

MHD_Result sendJson(MHD_Connection *c, int status, const Json::Value &v, const std::string &cookie = "")
{
	Json::StreamWriterBuilder w;
	w["indentation"] = "";
	w["emitUTF8"] = true;
	std::string s = Json::writeString(w, v);
	MHD_Response *r = MHD_create_response_from_buffer(s.size(), (void *)s.data(), MHD_RESPMEM_MUST_COPY);
	if (!cookie.empty())
		MHD_add_response_header(r, "Set-Cookie", cookie.c_str());
	return queue(c, status, r, "application/json; charset=utf-8");
}

MHD_Result sendFile(MHD_Connection *c, const std::string &path, const char *type)
{
	int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
	struct stat st;
	if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
		if (fd >= 0)
			close(fd);
		return sendJson(c, 404, Response::error(404, "not-found", "Datei nicht gefunden").body);
	}
	MHD_Response *r = MHD_create_response_from_fd((uint64_t)st.st_size, fd);
	return queue(c, 200, r, type ? type : mimeOf(path));
}

/* --------------------------------------------------------------- SSE */

/* one /api/events stream: a queue fed by the bus ("*" gets every event),
 * read by libmicrohttpd's content callback on the connection's thread */
struct SseStream {
	EventBus *bus;
	Events::Token token = 0;
	std::mutex m;
	std::condition_variable cv;
	std::deque<std::string> q;
	std::string pending; // part of a message not yet taken
	bool first = true;
};

/* the open streams: stop() ends them at once — MHD_stop_daemon waits for
 * every connection thread, and a stream waits up to 15 s for its next
 * event (evod's restart took that long) */
std::mutex g_streamsM;
std::set<SseStream *> g_streams;
std::atomic<bool> g_closing{false};

ssize_t sseRead(void *cls, uint64_t, char *buf, size_t max)
{
	auto *s = static_cast<SseStream *>(cls);
	std::unique_lock<std::mutex> l(s->m);
	if (s->pending.empty()) {
		if (s->first) {
			// opens the stream at once (EventSource waits for the first bytes)
			s->pending = "retry: 2000\n: evod\n\n";
			s->first = false;
		} else if (s->cv.wait_for(l, std::chrono::seconds(15), [s] { return !s->q.empty() || g_closing; })) {
			if (g_closing)
				return MHD_CONTENT_READER_END_OF_STREAM;
			s->pending = std::move(s->q.front());
			s->q.pop_front();
		} else {
			s->pending = ": keepalive\n\n"; // notices a closed connection
		}
	}
	size_t n = std::min(max, s->pending.size());
	memcpy(buf, s->pending.data(), n);
	s->pending.erase(0, n);
	return (ssize_t)n;
}

void sseFree(void *cls)
{
	auto *s = static_cast<SseStream *>(cls);
	s->bus->unsubscribe(s->token);
	{
		std::lock_guard<std::mutex> l(g_streamsM);
		g_streams.erase(s);
	}
	delete s;
}

MHD_Result startSse(MHD_Connection *c, EventBus &bus)
{
	auto *s = new SseStream;
	s->bus = &bus;
	{
		std::lock_guard<std::mutex> l(g_streamsM);
		g_streams.insert(s);
	}
	s->token = bus.subscribe("*", [s](const Json::Value &e) {
		Json::StreamWriterBuilder w;
		w["indentation"] = "";
		w["emitUTF8"] = true;
		std::string msg = "event: " + e["type"].asString() + "\ndata: " + Json::writeString(w, e["data"]) + "\n\n";
		std::lock_guard<std::mutex> l(s->m);
		if (s->q.size() < 256) // a stalled reader loses the oldest
			s->q.push_back(std::move(msg));
		else {
			s->q.pop_front();
			s->q.push_back(std::move(msg));
		}
		s->cv.notify_one();
	});
	MHD_Response *r = MHD_create_response_from_callback(MHD_SIZE_UNKNOWN, 4096, sseRead, s, sseFree);
	MHD_add_response_header(r, "Content-Type", "text/event-stream");
	MHD_add_response_header(r, "Cache-Control", "no-cache");
	MHD_add_response_header(r, "X-Accel-Buffering", "no");
	MHD_Result ret = MHD_queue_response(c, 200, r);
	MHD_destroy_response(r);
	return ret;
}

bool fromLoopback(MHD_Connection *c)
{
	const MHD_ConnectionInfo *ci = MHD_get_connection_info(c, MHD_CONNECTION_INFO_CLIENT_ADDRESS);
	if (!ci || !ci->client_addr)
		return false;
	const sockaddr *sa = ci->client_addr;
	if (sa->sa_family == AF_INET)
		return (ntohl(((const sockaddr_in *)sa)->sin_addr.s_addr) >> 24) == 127;
	if (sa->sa_family == AF_INET6) {
		const in6_addr &a = ((const sockaddr_in6 *)sa)->sin6_addr;
		return IN6_IS_ADDR_LOOPBACK(&a) || (IN6_IS_ADDR_V4MAPPED(&a) && a.s6_addr[12] == 127);
	}
	return false;
}

/* 0: allowed; 1: allowed through ?token= (set the cookie); -1: refused;
 * routes: what the token may call (empty: everything) */
int checkToken(MHD_Connection *c, const Access &access, std::vector<std::string> &routes)
{
	routes.clear();
	if (fromLoopback(c))
		return 0;
	const char *auth = MHD_lookup_connection_value(c, MHD_HEADER_KIND, MHD_HTTP_HEADER_AUTHORIZATION);
	if (auth && !strncmp(auth, "Bearer ", 7) && access.validToken(auth + 7, &routes))
		return 0;
	if (access.validToken(MHD_lookup_connection_value(c, MHD_COOKIE_KIND, "evo_token"), &routes))
		return 0;
	if (access.validToken(MHD_lookup_connection_value(c, MHD_GET_ARGUMENT_KIND, "token"), &routes))
		return 1;
	return -1;
}

const char *SESSION = "evo_session";
// the phone key's cookie (Access::phoneKey): a year, the QR code need not be
// scanned again
const char *PHONE = "evo_remote";
// what the phone key allows on port 80 besides reading
const char *const PHONE_ROUTES[] = {"POST /api/webif/key"};

std::string sessionCookie(const std::string &id)
{
	// no Max-Age: gone with the browser, as the session with evod
	return std::string(SESSION) + "=" + id + "; Path=/; HttpOnly; SameSite=Strict";
}

Json::Value parseBody(const std::string &body, std::string &err)
{
	Json::Value v;
	if (body.empty())
		return v;
	Json::CharReaderBuilder rb;
	std::unique_ptr<Json::CharReader> rd(rb.newCharReader());
	if (!rd->parse(body.data(), body.data() + body.size(), &v, &err))
		err = err.empty() ? "bad json" : err;
	return v;
}

/* the web interface's login: GET (who), POST {user, password}, PUT
 * {password} (logged in), and POST /api/logout */
MHD_Result loginRoute(MHD_Connection *c, Access &access, const std::string &m, const std::string &path,
		      const Json::Value &body, const std::string &user)
{
	const char *session = MHD_lookup_connection_value(c, MHD_COOKIE_KIND, SESSION);
	Json::Value who(Json::objectValue);
	if ((path == "/api/logout" && m != "POST") || (path == "/api/login" && m != "GET" && m != "POST" && m != "PUT"))
		return sendJson(c, 405, Response::error(405, "method", "Methode nicht erlaubt").body);
	if (path == "/api/logout") {
		access.logout(session);
		return sendJson(c, 200, who, std::string(SESSION) + "=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict");
	}
	if (m == "GET") {
		who["user"] = user.empty() ? Json::Value() : Json::Value(user);
		// the remote's keys without the login (the QR code of the TV)
		who["phone"] = access.validPhoneKey(MHD_lookup_connection_value(c, MHD_COOKIE_KIND, PHONE));
		return sendJson(c, 200, who);
	}
	if (m == "POST") {
		std::string id = access.login(body.get("user", "").asString(), body.get("password", "").asString());
		if (id.empty())
			return sendJson(c, 401, Response::error(401, "login", "Benutzer oder Passwort falsch").body);
		who["user"] = body.get("user", "").asString();
		return sendJson(c, 200, who, sessionCookie(id));
	}
	// PUT: a new password
	if (user.empty())
		return sendJson(c, 401, Response::error(401, "login", "Anmeldung nötig").body);
	std::string pw = body.get("password", "").asString();
	if (pw.size() < 3 || pw.size() > 100)
		return sendJson(c, 400, Response::error(400, "bad-password", "Passwort: 3 bis 100 Zeichen").body);
	if (!access.setPassword(pw))
		return sendJson(c, 500, Response::error(500, "not-saved", "api.secret.json nicht geschrieben").body);
	who["user"] = user;
	return sendJson(c, 200, who);
}

MHD_Result collectQuery(void *cls, MHD_ValueKind, const char *key, const char *value)
{
	auto *q = static_cast<std::map<std::string, std::string> *>(cls);
	(*q)[key] = value ? value : "";
	return MHD_YES;
}

MHD_Result onRequest(void *cls, MHD_Connection *c, const char *url, const char *method, const char *,
		     const char *upload, size_t *uploadSize, void **conCls)
{
	auto *srv = static_cast<HttpServer *>(cls);
	auto *conn = static_cast<HttpServer::Conn *>(*conCls);
	if (!conn) {
		*conCls = new HttpServer::Conn;
		return MHD_YES;
	}
	if (*uploadSize) {
		if (conn->body.size() + *uploadSize > (1 << 20))
			return MHD_NO; // 1 MB is far beyond any setting
		conn->body.append(upload, *uploadSize);
		*uploadSize = 0;
		return MHD_YES;
	}

	std::string path = url;
	std::string m = method;
	const auto &o = srv->opts;
	bool api = path.compare(0, 5, "/api/") == 0 || path == "/api";

	// port 8090: off the box only with a token
	if (o.access && o.tokenOffBox) {
		std::vector<std::string> routes;
		int tok = checkToken(c, *o.access, routes);
		if (tok < 0)
			return sendJson(c, 401, Response::error(401, "token", "Zugang nur mit Token").body);
		// a token for some calls only (another box's tuner sharing)
		std::string want = m + " " + path;
		if (!routes.empty() && !std::any_of(routes.begin(), routes.end(), [&](const std::string &a) {
			    return fnmatch(a.c_str(), want.c_str(), FNM_PATHNAME) == 0;
		    }))
			return sendJson(c, 403, Response::error(403, "token-scope", "Dieses Token erlaubt das nicht").body);
		if (tok == 1 && !api) {
			// a page opened with ?token=: its files, images and calls go on with the cookie
			const char *t = MHD_lookup_connection_value(c, MHD_GET_ARGUMENT_KIND, "token");
			MHD_Response *r = MHD_create_response_from_buffer(0, (void *)"", MHD_RESPMEM_PERSISTENT);
			MHD_add_response_header(r, "Set-Cookie", ("evo_token=" + std::string(t) + "; Path=/; HttpOnly; SameSite=Strict").c_str());
			MHD_add_response_header(r, "Location", path.c_str());
			return queue(c, 302, r, nullptr);
		}
	}

	// port 80: the web interface's page and its routes only
	if (!o.allow.empty()) {
		if (!api) {
			// the TV's QR code: http://box/webif/?remote=<phone key> — the key
			// goes into a cookie, the address without it to the remote
			const char *key = MHD_lookup_connection_value(c, MHD_GET_ARGUMENT_KIND, "remote");
			if (key && o.access) {
				MHD_Response *r = MHD_create_response_from_buffer(0, (void *)"", MHD_RESPMEM_PERSISTENT);
				if (o.access->validPhoneKey(key))
					MHD_add_response_header(r, "Set-Cookie",
								(std::string(PHONE) + "=" + key + "; Path=/; Max-Age=31536000; HttpOnly; SameSite=Strict").c_str());
				MHD_add_response_header(r, "Location", "/webif/#phone");
				return queue(c, 302, r, nullptr);
			}
			if (path == "/" || path == "/webif") {
				MHD_Response *r = MHD_create_response_from_buffer(0, (void *)"", MHD_RESPMEM_PERSISTENT);
				MHD_add_response_header(r, "Location", "/webif/");
				return queue(c, 302, r, nullptr);
			}
			if (path.compare(0, 7, "/webif/") != 0 && path.compare(0, 7, "/fonts/") != 0)
				return sendJson(c, 404, Response::error(404, "not-found", "unbekannte Adresse").body);
		} else {
			bool write = m != "GET" && m != "HEAD";
			// POST/PUT only with a JSON body: a page elsewhere can't send one
			// without a CORS preflight, which is not answered
			if (m == "POST" || m == "PUT") {
				const char *type = MHD_lookup_connection_value(c, MHD_HEADER_KIND, MHD_HTTP_HEADER_CONTENT_TYPE);
				if (!type || strncmp(type, "application/json", 16) != 0)
					return sendJson(c, 415, Response::error(415, "json-only", "nur application/json").body);
			}
			std::string user;
			if (o.access)
				user = o.access->sessionUser(MHD_lookup_connection_value(c, MHD_COOKIE_KIND, SESSION));
			if (o.access && (path == "/api/login" || path == "/api/logout")) {
				std::string err;
				Json::Value body = parseBody(conn->body, err);
				if (!err.empty())
					return sendJson(c, 400, Response::error(400, "bad-json", err).body);
				return loginRoute(c, *o.access, m, path, body, user);
			}
			std::string want = m + " " + path;
			bool ok = std::any_of(o.allow.begin(), o.allow.end(), [&](const std::string &a) {
				return fnmatch(a.c_str(), want.c_str(), FNM_PATHNAME) == 0;
			});
			if (!ok)
				return sendJson(c, 403, Response::error(403, "forbidden", "nicht über die Weboberfläche").body);
			// reading is free, writing needs the login — the remote's keys
			// the phone key too
			bool phone = write && user.empty() && o.access &&
				     std::any_of(std::begin(PHONE_ROUTES), std::end(PHONE_ROUTES), [&](const char *a) { return want == a; }) &&
				     o.access->validPhoneKey(MHD_lookup_connection_value(c, MHD_COOKIE_KIND, PHONE));
			if (write && o.loginToWrite && user.empty() && !phone)
				return sendJson(c, 401, Response::error(401, "login", "Anmeldung nötig").body);
		}
	}

	if (api) {
		if (path == "/api/events" && m == "GET")
			return startSse(c, srv->events);
		Request req;
		req.method = m;
		req.path = path;
		MHD_get_connection_values(c, MHD_GET_ARGUMENT_KIND, collectQuery, &req.query);
		std::string err;
		req.body = parseBody(conn->body, err);
		if (!err.empty())
			return sendJson(c, 400, Response::error(400, "bad-json", err).body);
		Response res = srv->routes.dispatch(std::move(req));
		if (!res.file.empty())
			return sendFile(c, res.file, res.contentType.empty() ? nullptr : res.contentType.c_str());
		if (res.status == 204) {
			MHD_Response *r = MHD_create_response_from_buffer(0, (void *)"", MHD_RESPMEM_PERSISTENT);
			return queue(c, 204, r, nullptr);
		}
		if (!res.contentType.empty()) {
			MHD_Response *r = MHD_create_response_from_buffer(res.raw.size(), (void *)res.raw.data(), MHD_RESPMEM_MUST_COPY);
			return queue(c, res.status, r, res.contentType.c_str());
		}
		return sendJson(c, res.status, res.body);
	}

	// the interface
	if (srv->opts.uiDir.empty() || (m != "GET" && m != "HEAD"))
		return sendJson(c, 404, Response::error(404, "not-found", "unbekannte Adresse").body);
	if (path.find("..") != std::string::npos)
		return sendJson(c, 400, Response::error(400, "bad-path", "ungültiger Pfad").body);
	// a directory's index.html: / and /webif/
	if (path.empty())
		path = "/";
	if (path.back() == '/')
		path += "index.html";
	return sendFile(c, srv->opts.uiDir + path, nullptr);
}

void onDone(void *, MHD_Connection *, void **conCls, MHD_RequestTerminationCode)
{
	delete static_cast<HttpServer::Conn *>(*conCls);
	*conCls = nullptr;
}

} // namespace

HttpServer::HttpServer(RouteTable &r, EventBus &e, Log &l) : routes(r), events(e), log(l) {}

HttpServer::~HttpServer() { stop(); }

// libmicrohttpd's messages (MHD_USE_ERROR_LOG) went to stderr; most are a
// client that went away (an event stream closed by a reload): debug
static void mhdLog(void *cls, const char *fmt, va_list ap)
{
	char buf[512];
	vsnprintf(buf, sizeof(buf), fmt, ap);
	std::string m(buf);
	while (!m.empty() && (m.back() == '\n' || m.back() == '\r'))
		m.pop_back();
	static_cast<HttpServer *>(cls)->log.debug("HTTP: " + m);
}

bool HttpServer::start(const Options &o)
{
	opts = o;
	struct sockaddr_in sa = {};
	sa.sin_family = AF_INET;
	sa.sin_port = htons((uint16_t)o.port);
	if (inet_pton(AF_INET, o.address.c_str(), &sa.sin_addr) != 1) {
		log.error("HTTP: ungültige Adresse " + o.address);
		return false;
	}
	// a thread per connection: the event streams block in their callback
	daemon_ = MHD_start_daemon(MHD_USE_THREAD_PER_CONNECTION | MHD_USE_INTERNAL_POLLING_THREAD | MHD_USE_ERROR_LOG,
				   (uint16_t)o.port, nullptr, nullptr, onRequest, this,
				   MHD_OPTION_SOCK_ADDR, &sa,
				   MHD_OPTION_NOTIFY_COMPLETED, onDone, this,
				   MHD_OPTION_CONNECTION_TIMEOUT, (unsigned)0,
				   MHD_OPTION_EXTERNAL_LOGGER, mhdLog, this,
				   MHD_OPTION_END);
	if (!daemon_) {
		log.error("HTTP: Port " + std::to_string(o.port) + " nicht verfügbar");
		return false;
	}
	log.info("HTTP on " + o.address + ":" + std::to_string(o.port) + (o.uiDir.empty() ? "" : ", UI " + o.uiDir));
	return true;
}

void HttpServer::stop()
{
	if (daemon_) {
		g_closing = true;
		{
			std::lock_guard<std::mutex> l(g_streamsM);
			for (auto *s : g_streams) {
				std::lock_guard<std::mutex> sl(s->m);
				s->cv.notify_all();
			}
		}
		MHD_stop_daemon(daemon_);
		daemon_ = nullptr;
	}
}

} // namespace evo
