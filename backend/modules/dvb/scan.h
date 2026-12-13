// What the channel scan reads, without the devices (host-tested in
// dvb_test): the SDT (EN 300 468 5.2.3: the services of a transport stream
// with name, provider, type, free_CA_mode; texts without a table selector
// as ISO 8859-1, as neutrino's convertDVBUTF8 reads them — broadcasters on
// Astra send Latin-1 there, not the standard's ISO 6937), the NIT's
// satellite delivery descriptors (6.2.13.2: further transponders) and the
// transponders of neutrino's satellites.xml (enigma2's format, read where
// it is).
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
 *  streams with a satellite delivery descriptor */
struct NitSection {
	uint16_t networkId = 0;
	int number = 0, last = 0;
	std::vector<Transponder> transponders; // with tsid/onid
};
bool parseNit(const std::vector<uint8_t> &sec, NitSection &out);

/** the transponders satellites.xml lists for `position` (tenths, east
 *  positive); empty when the file or the satellite is missing */
std::vector<Transponder> satellitesXml(const std::string &path, int position);

/** enigma2's and the NIT's FEC numbers (1 = 1/2 … 9 = 9/10) and
 *  modulation (enigma2: 1 QPSK, 2 8PSK, 3 QAM16, 4 16APSK, 5 32APSK;
 *  NIT: 1 QPSK, 2 8PSK, 3 16QAM) as linux fe_code_rate_t /
 *  fe_modulation_t; -1 = auto */
int fecFrom(int dvbFec);
int modulationFromE2(int m);
int modulationFromNit(int m);

/** TV and radio services (types a receiver shows) */
bool isTvOrRadio(int serviceType);
bool isRadio(int serviceType);

/** "19.2E 10714 H 22000" */
std::string describe(const Transponder &tp);

} // namespace scan
} // namespace dvb
} // namespace evo
