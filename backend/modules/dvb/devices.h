// Which DVB frontends the box has: every /dev/dvb/adapterN/frontendM, on
// every adapter. Built-in tuners are on adapter0; USB sticks and further
// cards come as adapter1 and up. Numbers may have gaps (a frontend that
// failed to probe, a stick unplugged), so nothing stops at the first one
// missing — as neutrino's CFEManager::Init walks every adapter and frontend.
#pragma once

#include <string>
#include <vector>

namespace evo {
namespace dvb {

struct FrontendDev {
	int adapter = 0;
	int frontend = 0;
	/** 0-based over all adapters, in (adapter, frontend) order: the tuner
	 *  index the API and the settings use */
	int index = 0;
	std::string path;
};

/** sorted by adapter, then frontend; root is /dev/dvb except in tests */
std::vector<FrontendDev> findFrontends(const std::string &root = "/dev/dvb");

/** FBC slots: /proc/stb/frontend/<n> describes the built-in frontends,
 *  which are frontend<n> of adapter0 — never a tuner on another adapter */
inline bool fbcCapable(const FrontendDev &d) { return d.adapter == 0; }

} // namespace dvb
} // namespace evo
