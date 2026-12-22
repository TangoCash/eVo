// Service "stream:<name>": a module whose channels have no fixed address
// (Channel::resolver = <name>) gives it when the channel is played. The
// dvb module asks on every zap, so an address may be short-lived.
#pragma once
#include <string>

#include "evo/services/channels.h"

namespace evo {
namespace services {

struct StreamAddress {
	std::string url;
	/** http headers "Name: value\r\n…" */
	std::string headers;
	/** libeplayer3's DRM handler parameters (JSON), empty = no DRM */
	std::string drm;
};

class StreamResolver {
public:
	virtual ~StreamResolver() = default;
	/** may use the network (seconds); false + reason for the viewer */
	virtual bool resolve(const Channel &c, StreamAddress &out, std::string &error) = 0;
};

} // namespace services
} // namespace evo
