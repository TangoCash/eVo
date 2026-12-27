// Which transponders of satellites.xml carry no channel of the list.
#pragma once
#include "evo/services/channels.h"

#include <vector>

namespace evo {
namespace epg {

/** those of `known` (one satellite's) on which `listed` has nothing, each
 *  once; sources round frequencies differently, so 3 MHz apart are one */
inline std::vector<services::Transponder> emptyTransponders(const std::vector<services::Transponder> &known, const std::vector<services::TransponderInfo> &listed)
{
	auto same = [](const services::Transponder &a, const services::Transponder &b) {
		uint32_t d = a.frequency > b.frequency ? a.frequency - b.frequency : b.frequency - a.frequency;
		return a.isSat() && b.isSat() && a.orbitalPosition == b.orbitalPosition && a.polarization == b.polarization && d <= 3000;
	};
	std::vector<services::Transponder> r;
	for (const auto &tp : known) {
		bool have = false;
		for (const auto &x : listed)
			have = have || same(tp, x.tp);
		for (const auto &x : r)
			have = have || same(tp, x);
		if (!have)
			r.push_back(tp);
	}
	return r;
}

} // namespace epg
} // namespace evo
