// Service "logos" (module logos): where a channel's logo is. The channels
// module asks it for each channel without a logo of its own (IPTV brings
// its tvg-logo) and sends the file on GET /channels/{id}/logo.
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
};

} // namespace services
} // namespace evo
