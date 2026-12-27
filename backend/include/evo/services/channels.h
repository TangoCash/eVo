// Service "channels" (module channels): the channel and bouquet lists.
// The dvb module asks it where a channel is broadcast; the UI reads the
// lists over /api/sources, /api/bouquets, /api/channels.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace evo {
namespace services {

/** where a channel is broadcast */
struct Transponder {
	enum class Delivery { DvbS, DvbS2, DvbC, DvbT, DvbT2 } delivery = Delivery::DvbS;
	int orbitalPosition = 0;   // tenths of a degree, east positive (sat)
	uint32_t frequency = 0;    // kHz
	uint32_t symbolRate = 0;   // symbols/s
	enum class Pol { H, V, L, R } polarization = Pol::H;
	int modulation = -1;       // linux fe_modulation_t, -1 = auto
	int fec = -1;              // linux fe_code_rate_t, -1 = auto
	int inversion = 2;         // INVERSION_AUTO
	uint32_t bandwidth = 0;    // Hz (terrestrial), 0 = auto
	uint16_t tsid = 0, onid = 0;
	bool isSat() const { return delivery == Delivery::DvbS || delivery == Delivery::DvbS2; }
	bool horizontal() const { return polarization == Pol::H || polarization == Pol::L; }
};

struct Channel {
	/** stable id: "s<pos>-<onid>-<tsid>-<sid>" (hex) for DVB */
	std::string id;
	std::string name;
	std::string provider;
	/** sat | cable | terrestrial | iptv */
	std::string source;
	int number = 0;
	bool radio = false, hd = false, uhd = false, encrypted = false;
	uint16_t sid = 0;
	/** DVB service_type (1 TV, 2 radio, 0x19 HD, 0x1f UHD, …) */
	int serviceType = 0;
	Transponder tp;
	/** IPTV: address, http headers ("Name: value\r\n…"), playlist,
	 *  group-title, tvg-id; logo: a local file (cached) */
	std::string url, headers, playlistId, group, tvgId, logo;
	/** IPTV without a fixed address: service "stream:<resolver>" gives it
	 *  when the channel is played (services/streamresolver.h); url is
	 *  empty then, and the channel is not recorded */
	std::string resolver;
	/** the upkeep (updateFromBroadcast): when it added the channel; since
	 *  when its transponder no longer carries it and in how many passes in a
	 *  row, 0 = it is there */
	int64_t added = 0, missingSince = 0;
	int missed = 0;
};

/** a list another module contributes (iptv: one per group of a playlist) */
struct ExternalBouquet {
	std::string id, name;
	bool radio = false;
	std::vector<std::string> channels;
};

/** a transponder of the list, with how its channels' ids start (the part
 *  before "-<onid>-<tsid>-<sid>") and how many channels it carries */
struct TransponderInfo {
	Transponder tp;
	std::string idPrefix;
	int channels = 0;
};

/** what applyScan, applyLists and updateFromBroadcast changed (moved: only
 *  the last) */
struct ScanResult {
	int added = 0, updated = 0, removed = 0, listsAdded = 0, moved = 0;
};

/** a service of an SDT */
struct SeenService {
	uint16_t sid = 0;
	int type = 0;
	std::string name, provider;
	bool encrypted = false;
};

/** a transponder of the list whose SDT was read completely: tp as listed,
 *  its onid and tsid the SDT's own */
struct SeenTransponder {
	std::string idPrefix;
	Transponder tp;
	std::vector<SeenService> services;
	/** no channel of the list is on it: its tp is satellites.xml's */
	bool unlisted = false;
};

class ChannelList {
public:
	virtual ~ChannelList() = default;
	/** false when the id is unknown */
	virtual bool find(const std::string &id, Channel &out) const = 0;
	/** the channel `step` places away in the same list as `id` (bouquet
	 *  `bouquet`, or all TV/radio channels), wrapping around */
	virtual bool neighbour(const std::string &id, int step, const std::string &bouquet, Channel &out) const = 0;
	/** the first TV channel (start-up without a last channel) */
	virtual bool first(Channel &out) const = 0;
	/** is `id` in the list (cheaper than find) */
	virtual bool has(const std::string &id) const = 0;
	/** the transponders of the DVB channels, the ones carrying most first */
	virtual std::vector<TransponderInfo> transponders() const = 0;
	/** the channels and lists module `owner` contributes (replaces what it
	 *  gave before; empty = none); event "channels" follows */
	virtual void setExternal(const std::string &owner, const std::vector<Channel> &channels,
				 const std::vector<ExternalBouquet> &bouquets) = 0;
	/** what a channel scan found (DVB; source, tp with onid/tsid, sid,
	 *  serviceType, name, provider, encrypted — the ids are made here):
	 *  added or brought up to date (numbers stay), into provider lists by
	 *  provider name. `replace`: id prefixes ("s192") or sources ("cable",
	 *  "terrestrial") whose channels not found again are removed, from the
	 *  lists too. Written to evo's files; false with `err` when that fails */
	virtual bool applyScan(const std::vector<Channel> &found, const std::vector<std::string> &replace, ScanResult &result,
			       std::string &err) = 0;
	/** ready-made lists: zapit's services.xml and bouquets.xml in `dir`,
	 *  added to evo's (numbers stay, lists of the same name grow). `replace`:
	 *  the provider lists hold only the new channels of the satellites and
	 *  networks in there, their other channels go — except those in the
	 *  user's own lists or favourites */
	virtual bool applyLists(const std::string &dir, bool replace, ScanResult &result, std::string &err) = 0;
	/** updateFromBroadcast is wanted (setting autoUpdate) */
	virtual bool followsBroadcast() = 0;
	/** what the epg module's background pass read on the way: names brought
	 *  up to date, new channels added, moved ones followed, those gone for
	 *  long marked or removed — as the settings say. One call per pass */
	virtual bool updateFromBroadcast(const std::vector<SeenTransponder> &seen, ScanResult &result, std::string &err) = 0;
};

} // namespace services
} // namespace evo
