#include "fetch.h"

#include <curl/curl.h>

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

} // namespace

bool fetch(const std::string &url, std::string &out, std::string &error, const FetchOptions &o)
{
	static std::once_flag once;
	std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
	CURL *c = curl_easy_init();
	if (!c) {
		error = "curl";
		return false;
	}
	out.clear();
	Sink sink{&out, o.maxBytes};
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
	struct curl_slist *hl = nullptr;
	for (const auto &h : o.headers)
		hl = curl_slist_append(hl, h.c_str());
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
	curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
	CURLcode r = curl_easy_perform(c);
	long code = 0;
	curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
	curl_easy_cleanup(c);
	curl_slist_free_all(hl);
	if (r != CURLE_OK) {
		error = curl_easy_strerror(r);
		return false;
	}
	if (code >= 400) {
		error = "HTTP " + std::to_string(code);
		return false;
	}
	return true;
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
