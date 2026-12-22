// Coded sound the driver may hand on undecoded (/proc/stb/audio/*). The
// level of such a stream is the AV receiver's business: the box must not
// attenuate it.
#pragma once
#include <string>

namespace evo {
namespace player {

enum class Coded { None, Ac3, Ac3Plus, Dts };

/** of a live track, by AUDIO_SET_BYPASS_MODE */
inline Coded codedOf(int decoderType)
{
	return decoderType == 0 ? Coded::Ac3 : decoderType == 0x22 ? Coded::Ac3Plus : decoderType == 2 ? Coded::Dts : Coded::None;
}

/** of a file's track, by libeplayer3's name without "A_" */
inline Coded codedOf(const std::string &codec)
{
	if (codec == "AC3")
		return Coded::Ac3;
	if (codec == "EAC3" || codec == "E-AC3")
		return Coded::Ac3Plus;
	return codec.rfind("DTS", 0) == 0 ? Coded::Dts : Coded::None;
}

/** `read` gives a file's text, "" when it is missing. A driver without
 *  ac3plus treats E-AC3 as its ac3 says. */
template <class Read> bool passedThrough(Coded c, Read read)
{
	std::string v;
	if (c == Coded::None)
		return false;
	if (c == Coded::Dts)
		v = read("/proc/stb/audio/dts");
	else {
		if (c == Coded::Ac3Plus)
			v = read("/proc/stb/audio/ac3plus");
		if (v.empty())
			v = read("/proc/stb/audio/ac3");
	}
	return v == "passthrough" || v == "force_ac3" || v == "force_ddp";
}

} // namespace player
} // namespace evo
