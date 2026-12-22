// Service "epg" (module epg): the programme guide for other modules —
// the recordings module names a recording after the programme and follows
// a timer's programme when the broadcaster moves it.
#pragma once
#include <cstdint>
#include <string>

namespace evo {
namespace services {

struct Programme {
	/** "<channelId>:<event id hex>", as GET /epg/... gives it */
	std::string id;
	int64_t start = 0;
	int32_t duration = 0;
	std::string title, subtitle, description;
};

class Guide {
public:
	virtual ~Guide() = default;
	/** the programme running on `channelId` at `t` (UTC seconds) */
	virtual bool at(const std::string &channelId, int64_t t, Programme &out) = 0;
	/** a programme by its id, wherever it moved to */
	virtual bool byId(const std::string &id, Programme &out) = 0;
	/** the directory of the guide's files; event "storage" when it moved */
	virtual std::string dir() const = 0;
};

} // namespace services
} // namespace evo
