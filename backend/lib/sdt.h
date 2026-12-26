// SDT (EN 300 468 5.2.3): the services of a transport stream with name,
// provider, type and free_CA_mode. Texts without a table selector are read as
// ISO 8859-1, as neutrino's convertDVBUTF8 does — broadcasters on Astra send
// Latin-1 there, not the standard's ISO 6937.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace evo {
namespace dvb {

struct SdtService {
	uint16_t sid = 0;
	int type = 0; // service_type of descriptor 0x48, 0 without one
	std::string name, provider;
	bool scrambled = false; // free_CA_mode
};

/** a section of an SDT (table 0x42 actual, 0x46 other) */
struct SdtSection {
	uint16_t tsid = 0, onid = 0;
	int number = 0, last = 0, version = 0;
	bool current = true; // current_next_indicator
	std::vector<SdtService> services;
};
bool parseSdt(const std::vector<uint8_t> &sec, SdtSection &out);

/** the SDT actual put together from its sections, in whatever order */
class SdtTable {
public:
	/** true when this section completed the table (once per version) */
	bool add(const uint8_t *s, size_t len);
	uint16_t tsid() const { return tsid_; }
	uint16_t onid() const { return onid_; }
	/** of a complete table */
	std::vector<SdtService> services() const;

private:
	bool complete_ = false;
	int version_ = -1;
	uint16_t tsid_ = 0, onid_ = 0;
	std::vector<bool> have_;
	std::vector<std::vector<SdtService>> parts_;
};

} // namespace dvb
} // namespace evo
