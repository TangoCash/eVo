// PAT and PMT: what a service is made of. Stream types and descriptors as
// enigma2's lib/dvb/pmt.cpp maps them to decoder types.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace evo {
namespace dvb {

struct PmtStream {
	enum class Kind { Video, Audio, Teletext, Subtitle, Other } kind = Kind::Other;
	uint16_t pid = 0;
	uint8_t streamType = 0;
	/** video: VIDEO_STREAMTYPE_* (0 MPEG-2, 1 H.264, 7 HEVC, …);
	 *  audio: AUDIO_SET_BYPASS_MODE (1 MPEG, 0 AC3, 8 AAC, 9 HE-AAC, 0x22 E-AC3, 2 DTS) */
	int decoderType = 0;
	/** "MPEG", "AC3", "E-AC3", "AAC", "HE-AAC", "DTS", "H.264", … */
	std::string codec;
	std::string language; // ISO 639-2, from descriptor 0x0a
	bool audioDescription = false;
};

struct Pmt {
	uint16_t sid = 0;
	uint16_t pcrPid = 0x1fff;
	std::vector<uint16_t> caids;
	std::vector<PmtStream> streams;
	/** first video stream, or nullptr (radio) */
	const PmtStream *video() const;
	/** preferred audio: first in `languages` (ISO 639-2), else the first;
	 *  with `preferAc3` the AC3 or E-AC3 stream of that language, if any */
	const PmtStream *audio(const std::vector<std::string> &languages = {}, bool preferAc3 = false) const;
};

/** PMT PID of `sid` from a PAT section; 0 when not listed */
uint16_t patPmtPid(const std::vector<uint8_t> &pat, uint16_t sid);
/** false when the section is no PMT */
bool parsePmt(const std::vector<uint8_t> &sec, Pmt &out);

} // namespace dvb
} // namespace evo
