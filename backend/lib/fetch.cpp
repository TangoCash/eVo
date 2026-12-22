#include "fetch.h"

#include <curl/curl.h>

#include <algorithm>
#include <cctype>
#include <mutex>
#include <unistd.h>

namespace evo {
namespace net {

namespace {

struct Sink {
	std::string *out;
	size_t max;
};

size_t onData(char *p, size_t size, size_t n, void *ud)
{
	auto *s = static_cast<Sink *>(ud);
	if (s->out->size() + size * n > s->max)
		return 0;
	s->out->append(p, size * n);
	return size * n;
}

/** options every request shares; `sink` and `hl` must outlive the transfer */
void setup(CURL *c, const std::string &url, const FetchOptions &o, Sink *sink, struct curl_slist *hl)
{
	curl_easy_setopt(c, CURLOPT_URL, url.c_str());
	curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
	curl_easy_setopt(c, CURLOPT_TIMEOUT, o.timeoutSeconds);
	curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
	curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, ""); // gzip, deflate
	curl_easy_setopt(c, CURLOPT_USERAGENT, o.userAgent.c_str());
	// the buildsystem's libcurl looks in /etc/ssl/certs for hashed
	// certificates; the image has only the bundle there
	static const bool bundle = access("/etc/ssl/certs/ca-certificates.crt", R_OK) == 0;
	if (bundle)
		curl_easy_setopt(c, CURLOPT_CAINFO, "/etc/ssl/certs/ca-certificates.crt");
	if (hl)
		curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
	if (o.post) {
		curl_easy_setopt(c, CURLOPT_POST, 1L);
		curl_easy_setopt(c, CURLOPT_POSTFIELDS, o.postBody.c_str());
		curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)o.postBody.size());
	}
	if (!o.method.empty())
		curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, o.method.c_str());
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, onData);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, sink);
}

struct curl_slist *headerList(const FetchOptions &o)
{
	struct curl_slist *hl = nullptr;
	for (const auto &h : o.headers)
		hl = curl_slist_append(hl, h.c_str());
	return hl;
}

void init()
{
	static std::once_flag once;
	std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

/** the transfer's result; false + reason */
bool result(CURL *c, CURLcode r, std::string &error)
{
	if (r != CURLE_OK) {
		error = curl_easy_strerror(r);
		return false;
	}
	long code = 0;
	curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
	if (code >= 400) {
		error = "HTTP " + std::to_string(code);
		return false;
	}
	return true;
}

} // namespace

bool fetch(const std::string &url, std::string &out, std::string &error, const FetchOptions &o)
{
	init();
	CURL *c = curl_easy_init();
	if (!c) {
		error = "curl";
		return false;
	}
	out.clear();
	Sink sink{&out, o.maxBytes};
	struct curl_slist *hl = headerList(o);
	setup(c, url, o, &sink, hl);
	const bool ok = result(c, curl_easy_perform(c), error);
	curl_easy_cleanup(c);
	curl_slist_free_all(hl);
	return ok;
}

void fetchMany(const std::vector<std::string> &urls, int parallel, const FetchOptions &o,
	       const std::function<void(size_t, bool, std::string &, const std::string &)> &done,
	       const std::function<bool()> &keepGoing)
{
	init();
	struct Slot {
		CURL *c = nullptr;
		size_t index = 0;
		std::string body;
		Sink sink{};
	};
	CURLM *m = curl_multi_init();
	if (!m)
		return;
	struct curl_slist *hl = headerList(o);
	std::vector<Slot> slots(std::max<size_t>(1, std::min<size_t>(parallel, urls.size())));
	size_t next = 0;
	auto begin = [&](Slot &s) {
		if (next >= urls.size())
			return false;
		s.index = next++;
		s.body.clear();
		s.sink = Sink{&s.body, o.maxBytes};
		curl_easy_reset(s.c);
		setup(s.c, urls[s.index], o, &s.sink, hl);
		curl_easy_setopt(s.c, CURLOPT_PRIVATE, &s);
		curl_multi_add_handle(m, s.c);
		return true;
	};
	for (auto &s : slots) {
		s.c = curl_easy_init();
		if (s.c)
			begin(s);
	}
	int running = 0;
	do {
		if (curl_multi_perform(m, &running) != CURLM_OK)
			break;
		int left;
		while (CURLMsg *msg = curl_multi_info_read(m, &left)) {
			if (msg->msg != CURLMSG_DONE)
				continue;
			CURL *c = msg->easy_handle;
			const CURLcode code = msg->data.result; // gone with the handle's removal
			Slot *s = nullptr;
			curl_easy_getinfo(c, CURLINFO_PRIVATE, &s);
			std::string error;
			const bool ok = result(c, code, error);
			curl_multi_remove_handle(m, c);
			done(s->index, ok, s->body, error);
			if (begin(*s))
				running++; // counted by perform only next time
		}
		if (running)
			curl_multi_poll(m, nullptr, 0, 500, nullptr);
	} while (running && keepGoing());
	for (auto &s : slots)
		if (s.c) {
			curl_multi_remove_handle(m, s.c);
			curl_easy_cleanup(s.c);
		}
	curl_multi_cleanup(m);
	curl_slist_free_all(hl);
}

std::string urlEncode(const std::string &s)
{
	static const char *hx = "0123456789ABCDEF";
	std::string o;
	for (unsigned char c : s) {
		if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
			o += (char)c;
		else {
			o += '%';
			o += hx[c >> 4];
			o += hx[c & 15];
		}
	}
	return o;
}

} // namespace net
} // namespace evo
