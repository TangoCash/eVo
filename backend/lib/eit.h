// EIT (ETSI EN 300 468, 5.2.4): the programme guide the broadcasters send
// on PID 0x12 — present/following (table 0x4e this transport stream, 0x4f
// others) and schedule (0x50–0x5f this, 0x60–0x6f others). Descriptors as
// enigma2's lib/dvb/epgcache.cpp and neutrino's sectionsd read them: short
// event (title, short text), extended event (description), content
// (genre), parental rating. Texts are decoded to UTF-8 (dvbText).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace evo {
namespace dvb {

struct EitEvent {
	uint16_t eventId = 0;
	/** unix time (UTC); 0 when the broadcaster left it undefined */
	int64_t start = 0;
	/** seconds */
	int32_t duration = 0;
	/** running_status: 1 not running, 2 starts in a few seconds,
	 *  3 pausing, 4 running */
	int running = 0;
	bool scrambled = false;
	std::string title;
	/** short event text: usually a subtitle or episode, sometimes the
	 *  whole description */
	std::string shortText;
	/** extended event descriptors, in order, joined */
	std::string description;
	/** content descriptor, level 1 nibble (0x1 film … 0xb special), 0 = none */
	int genre = 0;
	/** minimum age in years, 0 = none */
	int rating = 0;
};

struct EitSection {
	uint8_t tableId = 0;
	uint16_t sid = 0, tsid = 0, onid = 0;
	uint8_t version = 0;
	uint8_t sectionNumber = 0, lastSectionNumber = 0;
	std::vector<EitEvent> events;
	bool presentFollowing() const { return tableId == 0x4e || tableId == 0x4f; }
	bool actual() const { return tableId == 0x4e || (tableId >= 0x50 && tableId <= 0x5f); }
};

/** false when `sec` is no EIT section (CRC is checked by the demux);
 *  `lang` picks among descriptors in several languages (ISO 639-2) */
bool parseEit(const uint8_t *sec, size_t len, EitSection &out, const std::vector<std::string> &lang = {"deu", "ger"});

/** a DVB text (EN 300 468 Annex A: character table selector in the first
 *  byte, default ISO 6937) as UTF-8; control codes 0x86/0x87 (emphasis)
 *  dropped, 0x8a (CR/LF) as newline. `defaultTable` for texts without a
 *  selector, in selector terms (0 ISO 6937, kLatin1 ISO 8859-1) */
const int kLatin1 = 0x101;
std::string dvbText(const uint8_t *p, size_t len, int defaultTable = 0);

/** MJD + BCD time of the EIT as unix time; 0 when undefined (all 1 bits) */
int64_t dvbTime(const uint8_t *p);
/** BCD hh mm ss as seconds */
int32_t dvbDuration(const uint8_t *p);

/** German name of a content nibble ("Film", "Nachrichten", …), "" for 0 */
const char *genreName(int nibble);

} // namespace dvb
} // namespace evo
