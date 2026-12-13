// The file names a channel's logo may have, as neutrino looks for them
// (CPictureViewer::GetLogoName): the channel's name, its "special" form
// (GetSpecialName: lower case, umlauts spelled out, separators as '-'),
// the channel id as neutrino writes it (tsid, onid, sid: "%llx" of the
// lower 48 bits of its channel_id) and enigma2's picon names
// (1_0_<type>_<sid>_<tsid>_<onid>_<namespace>_0_0_0, with the service type
// and with 1). Each with the extensions of kTypes, which come first: a
// .svg under any name wins over a .png.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace evo {
namespace logos {

struct Key {
	std::string name;
	bool dvb = false; // ids below only then
	uint16_t sid = 0, tsid = 0, onid = 0;
	int serviceType = 0;
	bool sat = false;     // enigma2 names only for satellite channels
	int position = 0;     // tenths of a degree, east positive
};

extern const char *const kTypes[];
extern const size_t kTypeCount;

std::string specialName(std::string name);
/** without extension, in the order neutrino tries them */
std::vector<std::string> fileNames(const Key &k);

} // namespace logos
} // namespace evo
