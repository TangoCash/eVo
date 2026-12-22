#include "psi.h"

#include <algorithm>

namespace evo {
namespace dvb {

uint16_t patPmtPid(const std::vector<uint8_t> &s, uint16_t sid)
{
	if (s.size() < 12 || s[0] != 0x00)
		return 0;
	size_t len = std::min<size_t>(s.size(), 3 + (((s[1] & 0x0f) << 8) | s[2]));
	// programs from byte 8 to the CRC
	for (size_t i = 8; i + 4 <= len - 4; i += 4) {
		uint16_t prog = (s[i] << 8) | s[i + 1];
		uint16_t pid = ((s[i + 2] & 0x1f) << 8) | s[i + 3];
		if (prog == sid)
			return pid;
	}
	return 0;
}

const PmtStream *Pmt::video() const
{
	for (const auto &s : streams)
		if (s.kind == PmtStream::Kind::Video)
			return &s;
	return nullptr;
}

const PmtStream *Pmt::audio(const std::vector<std::string> &languages, bool preferAc3) const
{
	auto dolby = [](const PmtStream &s) { return s.decoderType == 0 || s.decoderType == 0x22; };
	auto main = [](const PmtStream &s) { return s.kind == PmtStream::Kind::Audio && !s.audioDescription; };
	auto best = [&](const PmtStream &found) {
		if (preferAc3 && !dolby(found))
			for (const auto &s : streams)
				if (main(s) && dolby(s) && s.language == found.language)
					return &s;
		return &found;
	};
	for (const auto &lang : languages)
		for (const auto &s : streams)
			if (main(s) && s.language == lang)
				return best(s);
	for (const auto &s : streams)
		if (main(s))
			return best(s);
	for (const auto &s : streams)
		if (s.kind == PmtStream::Kind::Audio)
			return &s;
	return nullptr;
}

namespace {

void video(PmtStream &st, int type, const char *codec)
{
	st.kind = PmtStream::Kind::Video;
	st.decoderType = type;
	st.codec = codec;
}

void audio(PmtStream &st, int bypass, const char *codec)
{
	st.kind = PmtStream::Kind::Audio;
	st.decoderType = bypass;
	st.codec = codec;
}

} // namespace

bool parsePmt(const std::vector<uint8_t> &s, Pmt &out)
{
	if (s.size() < 16 || s[0] != 0x02)
		return false;
	size_t len = std::min<size_t>(s.size(), 3 + (((s[1] & 0x0f) << 8) | s[2]));
	if (len < 16)
		return false;
	size_t end = len - 4; // CRC
	out = Pmt();
	out.sid = (s[3] << 8) | s[4];
	out.pcrPid = ((s[8] & 0x1f) << 8) | s[9];
	size_t progInfo = ((s[10] & 0x0f) << 8) | s[11];
	size_t i = 12;
	auto caFrom = [&](size_t a, size_t b) {
		while (a + 2 <= b) {
			uint8_t tag = s[a], l = s[a + 1];
			if (a + 2 + l > b)
				break;
			if (tag == 0x09 && l >= 2) {
				uint16_t caid = (s[a + 2] << 8) | s[a + 3];
				if (std::find(out.caids.begin(), out.caids.end(), caid) == out.caids.end())
					out.caids.push_back(caid);
			}
			a += 2 + l;
		}
	};
	caFrom(i, std::min(end, i + progInfo));
	i += progInfo;

	while (i + 5 <= end) {
		PmtStream st;
		st.streamType = s[i];
		st.pid = ((s[i + 1] & 0x1f) << 8) | s[i + 2];
		size_t esLen = ((s[i + 3] & 0x0f) << 8) | s[i + 4];
		size_t d = i + 5, dEnd = std::min(end, d + esLen);

		switch (st.streamType) {
		case 0x01: video(st, 6, "MPEG-1"); break;
		case 0x02: video(st, 0, "MPEG-2"); break;
		case 0x10: video(st, 4, "MPEG-4"); break;
		case 0x1b: video(st, 1, "H.264"); break;
		case 0x24: video(st, 7, "HEVC"); break;
		case 0x42: video(st, 16, "AVS"); break;
		case 0xea: video(st, 3, "VC-1"); break;
		case 0x03:
		case 0x04: audio(st, 1, "MPEG"); break;
		case 0x0f: audio(st, 8, "AAC"); break;
		case 0x11: audio(st, 9, "HE-AAC"); break;
		case 0x81: audio(st, 0, "AC3"); break;
		case 0x87: audio(st, 0x22, "E-AC3"); break;
		default: break;
		}

		// descriptors: language, private-stream audio, teletext, subtitles, CA
		for (size_t a = d; a + 2 <= dEnd;) {
			uint8_t tag = s[a], l = s[a + 1];
			if (a + 2 + l > dEnd)
				break;
			const uint8_t *p = &s[a + 2];
			switch (tag) {
			case 0x0a: // ISO 639 language
				if (l >= 3) // 4 per entry: language, audio type (some muxes leave the type out)
					st.language.assign((const char *)p, 3);
				if (l >= 4)
					st.audioDescription = p[3] == 0x03; // visual impaired commentary
				break;
			case 0x6a: if (st.streamType == 0x06) audio(st, 0, "AC3"); break;
			case 0x7a: if (st.streamType == 0x06) audio(st, 0x22, "E-AC3"); break;
			case 0x7b: if (st.streamType == 0x06) audio(st, 2, "DTS"); break;
			case 0x7c: if (st.streamType == 0x06) audio(st, 8, "AAC"); break;
			case 0x56:
				st.kind = PmtStream::Kind::Teletext;
				st.codec = "Teletext";
				break;
			case 0x59:
				st.kind = PmtStream::Kind::Subtitle;
				st.codec = "DVB-Untertitel";
				if (l >= 3)
					st.language.assign((const char *)p, 3);
				break;
			case 0x09:
				if (l >= 2) {
					uint16_t caid = (p[0] << 8) | p[1];
					if (std::find(out.caids.begin(), out.caids.end(), caid) == out.caids.end())
						out.caids.push_back(caid);
				}
				break;
			default:
				break;
			}
			a += 2 + l;
		}
		out.streams.push_back(st);
		i = d + esLen;
	}
	return true;
}

} // namespace dvb
} // namespace evo
