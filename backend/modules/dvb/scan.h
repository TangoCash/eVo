// What the channel scan reads, without the devices (host-tested in
// dvb_test): the SDT (EN 300 468 5.2.3: the services of a transport stream
// with name, provider, type, free_CA_mode; texts without a table selector
// as ISO 8859-1, as neutrino's convertDVBUTF8 reads them — broadcasters on
// Astra send Latin-1 there, not the standard's ISO 6937), the NIT's
// satellite, cable and terrestrial delivery descriptors (6.2.13.2, 6.2.13.1,
// 6.2.13.4: further transponders) and the transponders of neutrino's
// satellites.xml, cables.xml and terrestrial.xml (enigma2's format, read
// where they are).
#pragma once
#include "evo/services/channels.h"

#include <cstdint>
#include <string>
#include <vector>

namespace evo {
namespace dvb {
namespace scan {

using evo::services::Transponder;

struct SdtService {
	uint16_t sid = 0;
	int type = 0; // service_type of descriptor 0x48, 0 without one
	std::string name, provider;
	bool scrambled = false; // free_CA_mode
};

/** a section of an SDT (table 0x42 actual, 0x46 other) */
struct SdtSection {
	uint16_t tsid = 0, onid = 0;
	int number = 0, last = 0;
	std::vector<SdtService> services;
};
bool parseSdt(const std::vector<uint8_t> &sec, SdtSection &out);

/** a section of a NIT (table 0x40 actual, 0x41 other): the transport
 *  streams with a satellite, cable or terrestrial delivery descriptor */
struct NitSection {
	uint16_t networkId = 0;
	int number = 0, last = 0;
	std::vector<Transponder> transponders; // with tsid/onid
};
bool parseNit(const std::vector<uint8_t> &sec, NitSection &out);

/** the transponders satellites.xml lists for `position` (tenths, east
 *  positive); empty when the file or the satellite is missing */
std::vector<Transponder> satellitesXml(const std::string &path, int position);

/** a cable network of cables.xml or a region of terrestrial.xml */
struct Region {
	std::string name;
	std::vector<Transponder> transponders;
	/** terrestrial: no system given (neither the region nor the
	 *  transponder): DVB-T2 is tried first, then DVB-T (per transponder) */
	std::vector<bool> bothSystems;
};

/** the networks / regions of cables.xml (kind "cable") or terrestrial.xml
 *  ("terrestrial"), in the file's order; empty without the file */
std::vector<Region> regionsXml(const std::string &path, const std::string &kind);

/** every channel: cable 113–858 MHz in 8 MHz steps (6900 kS/s, QAM
 *  auto), terrestrial VHF 5–12 (7 MHz) and UHF 21–69 (8 MHz), DVB-T2 then
 *  DVB-T */
Region fullBand(const std::string &kind);

/** enigma2's and the NIT's FEC numbers (1 = 1/2 … 9 = 9/10) and
 *  modulation (enigma2: 1 QPSK, 2 8PSK, 3 QAM16, 4 16APSK, 5 32APSK;
 *  NIT: 1 QPSK, 2 8PSK, 3 16QAM) as linux fe_code_rate_t /
 *  fe_modulation_t; -1 = auto */
int fecFrom(int dvbFec);
int modulationFromE2(int m);
int modulationFromNit(int m);
/** enigma2's cable modulation (1 QAM16 … 5 QAM256) and the cable
 *  delivery descriptor's (the same numbers) */
int qamFrom(int m);
/** enigma2's terrestrial bandwidth (0 8 MHz, 1 7, 2 6, 4 5, 5 1.712,
 *  6 10; 3 auto) in Hz, 0 = auto; the descriptor's (0 8 … 3 5 MHz) */
uint32_t bandwidthFromE2(int b);
uint32_t bandwidthFromNit(int b);

/** TV and radio services (types a receiver shows) */
bool isTvOrRadio(int serviceType);
bool isRadio(int serviceType);

/** "19.2E 10714 H 22000", "DVB-C 346 MHz 6900", "DVB-T2 562 MHz (K32)" */
std::string describe(const Transponder &tp);

} // namespace scan
} // namespace dvb
} // namespace evo
