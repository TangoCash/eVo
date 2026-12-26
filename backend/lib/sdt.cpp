#include "sdt.h"
#include "eit.h" // dvbText

namespace evo {
namespace dvb {

/** the common header: table id, section length within the buffer, CRC
 *  space left out of `end` */
static bool header(const std::vector<uint8_t> &s, size_t minLen, size_t &end)
{
	if (s.size() < minLen)
		return false;
	size_t len = 3 + (((s[1] & 0x0f) << 8) | s[2]);
	if (len > s.size() || len < minLen + 4)
		return false;
	end = len - 4;
	return true;
}

bool parseSdt(const std::vector<uint8_t> &s, SdtSection &out)
{
	size_t end;
	if (!header(s, 11, end) || (s[0] != 0x42 && s[0] != 0x46))
		return false;
	out = SdtSection();
	out.tsid = (uint16_t)(s[3] << 8 | s[4]);
	out.version = s[5] >> 1 & 0x1f;
	out.current = s[5] & 1;
	out.number = s[6];
	out.last = s[7];
	out.onid = (uint16_t)(s[8] << 8 | s[9]);
	size_t p = 11;
	while (p + 5 <= end) {
		SdtService sv;
		sv.sid = (uint16_t)(s[p] << 8 | s[p + 1]);
		sv.scrambled = (s[p + 3] & 0x10) != 0;
		size_t dl = ((s[p + 3] & 0x0f) << 8) | s[p + 4];
		size_t d = p + 5, dend = d + dl;
		if (dend > end)
			return false;
		while (d + 2 <= dend) {
			uint8_t tag = s[d], l = s[d + 1];
			if (d + 2 + l > dend)
				break;
			if (tag == 0x48 && l >= 3) {
				const uint8_t *q = &s[d + 2];
				sv.type = q[0];
				size_t pl = q[1];
				if (2 + pl < l) {
					sv.provider = evo::dvb::dvbText(q + 2, pl, evo::dvb::kLatin1);
					size_t nl = q[2 + pl];
					if (3 + pl + nl <= l)
						sv.name = evo::dvb::dvbText(q + 3 + pl, nl, evo::dvb::kLatin1);
				}
			}
			d += 2 + l;
		}
		out.services.push_back(sv);
		p = dend;
	}
	return true;
}

bool SdtTable::add(const uint8_t *s, size_t len)
{
	if (len < 12 || s[0] != 0x42)
		return false;
	// sent every two seconds: what is known is not taken apart again
	if (complete_ && version_ == (s[5] >> 1 & 0x1f) && tsid_ == (s[3] << 8 | s[4]) && onid_ == (s[8] << 8 | s[9]))
		return false;
	SdtSection x;
	if (!parseSdt(std::vector<uint8_t>(s, s + len), x) || !x.current || x.number > x.last)
		return false;
	if (x.version != version_ || x.tsid != tsid_ || x.onid != onid_ || (int)have_.size() != x.last + 1) {
		complete_ = false;
		version_ = x.version;
		tsid_ = x.tsid;
		onid_ = x.onid;
		have_.assign(x.last + 1, false);
		parts_.assign(x.last + 1, {});
	}
	have_[x.number] = true;
	parts_[x.number] = std::move(x.services);
	for (bool h : have_)
		if (!h)
			return false;
	return complete_ = true;
}

std::vector<SdtService> SdtTable::services() const
{
	std::vector<SdtService> r;
	for (const auto &p : parts_)
		r.insert(r.end(), p.begin(), p.end());
	return r;
}

} // namespace dvb
} // namespace evo
