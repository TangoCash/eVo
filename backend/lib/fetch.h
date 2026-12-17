// HTTP(S) GET with libcurl for modules that read the network (iptv
// playlists and logos, weather, metadata): redirects, gzip, a size limit,
// the CA bundle the image has.
#pragma once
#include <string>
#include <vector>

namespace evo {
namespace net {

struct FetchOptions {
	long timeoutSeconds = 30;
	size_t maxBytes = 64u << 20;
	std::vector<std::string> headers; // "Name: value"
	std::string userAgent = "evo";
	/** POST this body instead of GET (with a Content-Type in headers) */
	std::string postBody;
	bool post = false;
	/** another method ("DELETE", "PUT"), with postBody when set */
	std::string method;
};

/** GET (or POST) `url` into `out`; false + reason (curl's, or "HTTP 404";
 *  the body of an error answer stays in `out`) */
bool fetch(const std::string &url, std::string &out, std::string &error, const FetchOptions &o = FetchOptions());

/** %-encodes a query value */
std::string urlEncode(const std::string &s);

} // namespace net
} // namespace evo
