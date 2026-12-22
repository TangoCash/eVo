// Service "logos" (module logos): where a channel's logo is. The channels
// module asks it for each channel without a logo of its own (iptv and
// waiputv fetch theirs, into its directory) and sends the file on GET /channels/{id}/logo.
#pragma once
#include "evo/services/channels.h"

#include <string>

namespace evo {
namespace services {

class Logos {
public:
	virtual ~Logos() = default;
	/** a readable file with the channel's logo, "" when there is none */
	virtual std::string find(const Channel &c) = 0;
	/** the directory for the logos module `owner` fetches: a subdirectory
	 *  of evo's logo directory, made when missing. When that moves, event
	 *  "logos-dir": ask again */
	virtual std::string dir(const std::string &owner) = 0;
};

} // namespace services
} // namespace evo
