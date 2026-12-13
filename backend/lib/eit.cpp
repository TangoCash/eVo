#include "eit.h"

#include <cstring>

namespace evo {
namespace dvb {

namespace {

void put(std::string &o, uint32_t c)
{
	if (c < 0x80)
		o += (char)c;
	else if (c < 0x800) {
		o += (char)(0xc0 | (c >> 6));
		o += (char)(0x80 | (c & 0x3f));
	} else if (c < 0x10000) {
		o += (char)(0xe0 | (c >> 12));
		o += (char)(0x80 | ((c >> 6) & 0x3f));
		o += (char)(0x80 | (c & 0x3f));
	} else {
		o += (char)(0xf0 | (c >> 18));
		o += (char)(0x80 | ((c >> 12) & 0x3f));
		o += (char)(0x80 | ((c >> 6) & 0x3f));
		o += (char)(0x80 | (c & 0x3f));
	}
}

/* control codes of the single byte tables (EN 300 468 A.1): 0x8a line
 * break, the rest (emphasis on/off, …) carries nothing to show. Returns
 * true when `c` was one. */
bool control(std::string &o, uint32_t c)
{
	if (c < 0x80 || c > 0x9f)
		return false;
	if (c == 0x8a)
		o += '\n';
	return true;
}

/* ISO 6937 0xa0–0xff without the diacritic prefixes 0xc1–0xcf */
const uint16_t k6937[96] = {
	0x00a0, 0x00a1, 0x00a2, 0x00a3, 0x0024, 0x00a5, 0x0023, 0x00a7, 0x00a4, 0x2018, 0x201c, 0x00ab, 0x2190, 0x2191, 0x2192, 0x2193,
	0x00b0, 0x00b1, 0x00b2, 0x00b3, 0x00d7, 0x00b5, 0x00b6, 0x00b7, 0x00f7, 0x2019, 0x201d, 0x00bb, 0x00bc, 0x00bd, 0x00be, 0x00bf,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0x2015, 0x00b9, 0x00ae, 0x00a9, 0x2122, 0x266a, 0x00ac, 0x00a6, 0, 0, 0, 0, 0x215b, 0x215c, 0x215d, 0x215e,
	0x2126, 0x00c6, 0x0110, 0x00aa, 0x0126, 0, 0x0132, 0x013f, 0x0141, 0x00d8, 0x0152, 0x00ba, 0x00de, 0x0166, 0x014a, 0x0149,
	0x0138, 0x00e6, 0x0111, 0x00f0, 0x0127, 0x0131, 0x0133, 0x0140, 0x0142, 0x00f8, 0x0153, 0x00df, 0x00fe, 0x0167, 0x014b, 0x00ad,
};

/* a diacritic prefix (0xc1–0xcf) and its letter as one precomposed
 * character where Latin-1 has it, else letter + combining mark */
void diacritic(std::string &o, uint8_t mark, uint8_t base)
{
	struct Comp { uint8_t mark; char base; uint16_t c; };
	static const Comp comps[] = {
		{0xc1, 'A', 0xc0}, {0xc1, 'E', 0xc8}, {0xc1, 'I', 0xcc}, {0xc1, 'O', 0xd2}, {0xc1, 'U', 0xd9},
		{0xc1, 'a', 0xe0}, {0xc1, 'e', 0xe8}, {0xc1, 'i', 0xec}, {0xc1, 'o', 0xf2}, {0xc1, 'u', 0xf9},
		{0xc2, 'A', 0xc1}, {0xc2, 'E', 0xc9}, {0xc2, 'I', 0xcd}, {0xc2, 'O', 0xd3}, {0xc2, 'U', 0xda}, {0xc2, 'Y', 0xdd},
		{0xc2, 'a', 0xe1}, {0xc2, 'e', 0xe9}, {0xc2, 'i', 0xed}, {0xc2, 'o', 0xf3}, {0xc2, 'u', 0xfa}, {0xc2, 'y', 0xfd},
		{0xc3, 'A', 0xc2}, {0xc3, 'E', 0xca}, {0xc3, 'I', 0xce}, {0xc3, 'O', 0xd4}, {0xc3, 'U', 0xdb},
		{0xc3, 'a', 0xe2}, {0xc3, 'e', 0xea}, {0xc3, 'i', 0xee}, {0xc3, 'o', 0xf4}, {0xc3, 'u', 0xfb},
		{0xc4, 'A', 0xc3}, {0xc4, 'N', 0xd1}, {0xc4, 'O', 0xd5}, {0xc4, 'a', 0xe3}, {0xc4, 'n', 0xf1}, {0xc4, 'o', 0xf5},
		{0xc8, 'A', 0xc4}, {0xc8, 'E', 0xcb}, {0xc8, 'I', 0xcf}, {0xc8, 'O', 0xd6}, {0xc8, 'U', 0xdc},
		{0xc8, 'a', 0xe4}, {0xc8, 'e', 0xeb}, {0xc8, 'i', 0xef}, {0xc8, 'o', 0xf6}, {0xc8, 'u', 0xfc}, {0xc8, 'y', 0xff},
		{0xca, 'A', 0xc5}, {0xca, 'a', 0xe5}, {0xcb, 'C', 0xc7}, {0xcb, 'c', 0xe7},
	};
	for (const auto &c : comps)
		if (c.mark == mark && c.base == (char)base) {
			put(o, c.c);
			return;
		}
	static const uint16_t marks[15] = {0x0300, 0x0301, 0x0302, 0x0303, 0x0304, 0x0306, 0x0307, 0x0308, 0, 0x030a, 0x0327, 0, 0x030b, 0x0328, 0x030c};
	put(o, base);
	if (uint16_t m = marks[mark - 0xc1])
		put(o, m);
}

void iso6937(std::string &o, const uint8_t *p, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		uint8_t c = p[i];
		if (c < 0x80)
			o += (char)c;
		else if (control(o, c))
			continue;
		else if (c >= 0xc1 && c <= 0xcf) {
			if (i + 1 < len && p[i + 1] >= 0x20 && p[i + 1] < 0x80)
				diacritic(o, c, p[++i]);
		} else if (c >= 0xa0 && k6937[c - 0xa0])
			put(o, k6937[c - 0xa0]);
	}
}

/* ISO 8859-n, n as in the table selector; the parts that differ from
 * Latin-1 for the tables heard on the test bench's satellites, Latin-1
 * for the others */
uint32_t iso8859(int n, uint8_t c)
{
	if (c < 0xa0)
		return c;
	switch (n) {
	case 5: // Cyrillic
		if (c == 0xa0 || c == 0xad)
			return c;
		if (c == 0xf0)
			return 0x2116;
		if (c == 0xfd)
			return 0xa7;
		return 0x0400 + (c - 0xa0);
	case 7: // Greek
		if (c >= 0xb4 && c != 0xb7 && c != 0xbb && c != 0xbd)
			return 0x0384 + (c - 0xb4);
		return c;
	case 9: // Turkish
		switch (c) {
		case 0xd0: return 0x011e;
		case 0xdd: return 0x0130;
		case 0xde: return 0x015e;
		case 0xf0: return 0x011f;
		case 0xfd: return 0x0131;
		case 0xfe: return 0x015f;
		}
		return c;
	case 15:
		switch (c) {
		case 0xa4: return 0x20ac;
		case 0xa6: return 0x0160;
		case 0xa8: return 0x0161;
		case 0xb4: return 0x017d;
		case 0xb8: return 0x017e;
		case 0xbc: return 0x0152;
		case 0xbd: return 0x0153;
		case 0xbe: return 0x0178;
		}
		return c;
	}
	return c;
}

/* UTF-8 as sent, with the control codes of EN 300 468 (U+E080–U+E09F) */
void utf8(std::string &o, const uint8_t *p, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		if (p[i] == 0xee && i + 2 < len && p[i + 1] == 0x82 && p[i + 2] >= 0x80 && p[i + 2] <= 0x9f) {
			if (p[i + 2] == 0x8a)
				o += '\n';
			i += 2;
			continue;
		}
		o += (char)p[i];
	}
}

void ucs2(std::string &o, const uint8_t *p, size_t len)
{
	for (size_t i = 0; i + 1 < len; i += 2) {
		uint32_t c = (uint32_t)p[i] << 8 | p[i + 1];
		if (c >= 0xe080 && c <= 0xe09f) {
			if (c == 0xe08a)
				o += '\n';
			continue;
		}
		if (!control(o, c))
			put(o, c);
	}
}

/* decodes with table `table` (selector byte semantics; 0 = ISO 6937) */
void decode(std::string &o, int table, const uint8_t *p, size_t len)
{
	if (table == 0) {
		iso6937(o, p, len);
		return;
	}
	if (table == 0x15) {
		utf8(o, p, len);
		return;
	}
	if (table == 0x11) {
		ucs2(o, p, len);
		return;
	}
	int n = table >= 0x100 ? table - 0x100 : table <= 0x0b ? table + 4 : 1;
	for (size_t i = 0; i < len; i++) {
		if (p[i] < 0x80)
			o += (char)p[i];
		else if (!control(o, p[i]))
			put(o, iso8859(n, p[i]));
	}
}

/* the table a text selects and how many bytes the selector takes;
 * `table` keeps its value when there is no selector */
size_t selector(const uint8_t *p, size_t len, int &table)
{
	if (!len || p[0] >= 0x20)
		return 0;
	if (p[0] == 0x10) {
		if (len < 3)
			return len;
		table = 0x100 + p[2]; // ISO 8859-n
		return 3;
	}
	if (p[0] == 0x1f)
		return len < 2 ? len : 2; // compressed (EN 300 468 A.2): not supported, shown raw
	table = p[0];
	return 1;
}

std::string trim(std::string s)
{
	size_t b = s.find_first_not_of(" \n\t");
	if (b == std::string::npos)
		return {};
	size_t e = s.find_last_not_of(" \n\t");
	return s.substr(b, e - b + 1);
}

std::string lang3(const uint8_t *p)
{
	std::string l((const char *)p, 3);
	for (auto &c : l)
		c = (char)(c | 0x20);
	return l;
}

int rank(const std::string &l, const std::vector<std::string> &pref)
{
	for (size_t i = 0; i < pref.size(); i++)
		if (pref[i] == l)
			return (int)i;
	return (int)pref.size();
}

} // namespace

std::string dvbText(const uint8_t *p, size_t len, int defaultTable)
{
	int table = defaultTable;
	size_t s = selector(p, len, table);
	std::string o;
	decode(o, table, p + s, len - s);
	return o;
}

int64_t dvbTime(const uint8_t *p)
{
	if (p[0] == 0xff && p[1] == 0xff && p[2] == 0xff && p[3] == 0xff && p[4] == 0xff)
		return 0;
	int mjd = p[0] << 8 | p[1];
	auto bcd = [](uint8_t b) { return (b >> 4) * 10 + (b & 15); };
	return ((int64_t)mjd - 40587) * 86400 + bcd(p[2]) * 3600 + bcd(p[3]) * 60 + bcd(p[4]);
}

int32_t dvbDuration(const uint8_t *p)
{
	auto bcd = [](uint8_t b) { return (b >> 4) * 10 + (b & 15); };
	return bcd(p[0]) * 3600 + bcd(p[1]) * 60 + bcd(p[2]);
}

const char *genreName(int n)
{
	static const char *names[16] = {"", "Film", "Nachrichten", "Show", "Sport", "Kinder", "Musik", "Kultur",
					"Gesellschaft", "Bildung", "Freizeit", "", "", "", "", ""};
	return names[n & 15];
}

bool parseEit(const uint8_t *sec, size_t len, EitSection &out, const std::vector<std::string> &lang)
{
	if (len < 18 || sec[0] < 0x4e || sec[0] > 0x6f)
		return false;
	size_t sectionLength = (size_t)(sec[1] & 0x0f) << 8 | sec[2];
	if (sectionLength + 3 > len || sectionLength < 15)
		return false;
	size_t end = 3 + sectionLength - 4; // without the CRC
	out = EitSection();
	out.tableId = sec[0];
	out.sid = (uint16_t)(sec[3] << 8 | sec[4]);
	out.version = (sec[5] >> 1) & 0x1f;
	out.sectionNumber = sec[6];
	out.lastSectionNumber = sec[7];
	out.tsid = (uint16_t)(sec[8] << 8 | sec[9]);
	out.onid = (uint16_t)(sec[10] << 8 | sec[11]);

	size_t i = 14;
	while (i + 12 <= end) {
		const uint8_t *e = sec + i;
		size_t loop = (size_t)(e[10] & 0x0f) << 8 | e[11];
		if (i + 12 + loop > end)
			break;
		EitEvent ev;
		ev.eventId = (uint16_t)(e[0] << 8 | e[1]);
		ev.start = dvbTime(e + 2);
		ev.duration = dvbDuration(e + 7);
		ev.running = e[10] >> 5;
		ev.scrambled = (e[10] >> 4) & 1;

		int titleRank = 1 << 30, descRank = 1 << 30;
		std::string descLang;
		int descTable = 0;
		const uint8_t *d = e + 12, *dend = e + 12 + loop;
		while (d + 2 <= dend && d + 2 + d[1] <= dend) {
			uint8_t tag = d[0], dl = d[1];
			const uint8_t *b = d + 2;
			if (tag == 0x4d && dl >= 5) { // short event
				int r = rank(lang3(b), lang);
				size_t nl = b[3];
				if (4 + nl + 1 <= dl && r < titleRank) {
					size_t tl = b[4 + nl];
					if (5 + nl + tl <= dl) {
						titleRank = r;
						ev.title = trim(dvbText(b + 4, nl));
						ev.shortText = trim(dvbText(b + 5 + nl, tl));
					}
				}
			} else if (tag == 0x4e && dl >= 6) { // extended event, one piece of the text
				std::string l = lang3(b + 1);
				int r = rank(l, lang);
				size_t items = b[4];
				if (5 + items + 1 <= dl) {
					size_t tl = b[5 + items];
					const uint8_t *t = b + 6 + items;
					if (6 + items + tl <= dl) {
						if (r < descRank) { // a better language: start over
							descRank = r;
							descLang = l;
							ev.description.clear();
							descTable = 0;
						}
						if (l == descLang) {
							// a piece without its own selector goes on in the table
							// of the one before
							size_t s = selector(t, tl, descTable);
							decode(ev.description, descTable, t + s, tl - s);
						}
					}
				}
			} else if (tag == 0x54 && dl >= 2 && !ev.genre) { // content
				ev.genre = b[0] >> 4;
			} else if (tag == 0x55 && dl >= 4) { // parental rating
				for (size_t k = 0; k + 4 <= dl; k += 4) {
					int age = b[k + 3] >= 1 && b[k + 3] <= 0x0f ? b[k + 3] + 3 : 0;
					if (age && (!ev.rating || lang3(b + k) == "deu"))
						ev.rating = age;
				}
			}
			d += 2 + dl;
		}
		ev.description = trim(ev.description);
		out.events.push_back(std::move(ev));
		i += 12 + loop;
	}
	return true;
}

} // namespace dvb
} // namespace evo
