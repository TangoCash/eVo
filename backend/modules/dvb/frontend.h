// One DVB frontend on the Linux DVB API v5: the SEC steps from sec.cpp
// (voltage, tone, DiSEqC, burst), the tuning properties as enigma2's
// lib/dvb/frontend.cpp sets them, lock and signal.
#pragma once
#include "evo/services/channels.h"
#include "sec.h"

#include <cstdint>
#include <string>

namespace evo {
namespace dvb {

struct SignalInfo {
	bool locked = false;
	int strength = 0; // %
	int snr = 0;      // %
	uint32_t ber = 0;
};

class Frontend {
public:
	Frontend(int adapter, int frontend);
	~Frontend() { close(); }
	bool open(std::string &error);
	void close();
	bool isOpen() const { return fd_ >= 0; }

	std::string name() const { return name_; }
	bool canSat() const { return sat_; }
	bool canCable() const { return cable_; }
	bool canTerr() const { return terr_; }
	int adapter() const { return adapter_; }
	int number() const { return frontend_; }

	/** runs the SEC steps, then tunes `tuneKHz` (IF or user band) with the
	 *  transponder's modulation; waits up to timeoutMs for a lock */
	bool tuneSat(const sec::Plan &plan, const services::Transponder &tp, int timeoutMs, std::string &error);
	/** `antennaPower`: 5 V on the antenna input (active terrestrial
	 *  antennas; enigma2 sets voltage 13 for it), else off */
	bool tuneTerrestrialOrCable(const services::Transponder &tp, int timeoutMs, std::string &error, bool antennaPower = false);
	SignalInfo signal() const;
	/** what the SEC already sent (plan() leaves out what is set) */
	sec::State &secState() { return state_; }
	/** single cable: switch the user band off, then 0 V */
	void standby(const sec::Config &c);

private:
	bool runSteps(const std::vector<sec::Step> &steps, std::string &error);
	bool waitLock(int timeoutMs);
	int adapter_, frontend_;
	int fd_ = -1;
	std::string name_;
	bool sat_ = false, cable_ = false, terr_ = false;
	sec::State state_;
};

} // namespace dvb
} // namespace evo
