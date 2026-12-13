// M3U / M3U8 playlists as IPTV services carry them: #EXTM3U (url-tvg),
// #EXTINF with tvg-id, tvg-name, tvg-logo, group-title, radio; #EXTGRP;
// #EXTVLCOPT http-user-agent / http-referrer / http-origin; Kodi's
// "address|User-Agent=…&Referer=…" and #KODIPROP stream_headers.
#pragma once
#include <string>
#include <vector>

namespace evo {
namespace iptv {

struct Entry {
	std::string name, url, tvgId, tvgName, logo, group;
	/** http headers "Name: value\r\n…" */
	std::string headers;
	bool radio = false;
};

struct Playlist {
	/** url-tvg / x-tvg-url of #EXTM3U */
	std::string epgUrl;
	std::vector<Entry> entries;
};

/** false when it is no M3U (neither #EXTM3U nor #EXTINF: an error page) */
bool parse(const std::string &text, Playlist &out);

} // namespace iptv
} // namespace evo
