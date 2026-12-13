#include "http.h"

#include <microhttpd.h>

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fcntl.h>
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

MHD_Result sendJson(MHD_Connection *c, int status, const Json::Value &v)
{
	Json::StreamWriterBuilder w;
	w["indentation"] = "";
	w["emitUTF8"] = true;
	std::string s = Json::writeString(w, v);
	MHD_Response *r = MHD_create_response_from_buffer(s.size(), (void *)s.data(), MHD_RESPMEM_MUST_COPY);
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
	if (path.compare(0, 5, "/api/") == 0 || path == "/api") {
		if (path == "/api/events" && m == "GET")
			return startSse(c, srv->events);
		Request req;
		req.method = m;
		req.path = path;
		MHD_get_connection_values(c, MHD_GET_ARGUMENT_KIND, collectQuery, &req.query);
		if (!conn->body.empty()) {
			Json::CharReaderBuilder rb;
			std::string err;
			std::unique_ptr<Json::CharReader> rd(rb.newCharReader());
			if (!rd->parse(conn->body.data(), conn->body.data() + conn->body.size(), &req.body, &err))
				return sendJson(c, 400, Response::error(400, "bad-json", err).body);
		}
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
	if (path == "/" || path.empty())
		path = "/index.html";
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
