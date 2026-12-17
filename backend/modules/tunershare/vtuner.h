// A virtual DVB frontend of the STB drivers (/dev/misc/vtunerN, Broadcom
// and HiSilicon drivers of oe-alliance boxes): opened and described (name,
// type, delivery systems) it shows up as one more frontend of adapter0;
// TS written to it reaches the demuxes routed to that frontend, and the
// driver tells which PIDs those demuxes filter (MSG_PIDLIST). enigma2 puts
// USB tuners behind it the same way (lib/dvb/dvb.cpp, eDVBUsbAdapter).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace evo {
namespace tunershare {

class VTuner {
public:
	VTuner() = default;
	~VTuner() { close(); }
	VTuner(const VTuner &) = delete;
	VTuner &operator=(const VTuner &) = delete;

	/** the first free /dev/misc/vtunerN as a frontend of `type` ("DVB-S2",
	 *  "DVB-C", "DVB-T2"); false + reason when the box has none free */
	bool open(const std::string &type, std::string &error);
	void close();
	bool isOpen() const { return fd_ >= 0; }
	int fd() const { return fd_; }
	const std::string &type() const { return type_; }
	/** adapter0's frontend number it got */
	int frontend() const { return frontend_; }

	/** a message of the driver waits (poll POLLPRI on fd()): reads it;
	 *  true + `pids` when it is a new PID list */
	bool message(std::vector<uint16_t> &pids);
	/** TS packets into the demuxes (whole packets, blocking) */
	bool write(const uint8_t *data, size_t len);

private:
	int fd_ = -1, index_ = -1, frontend_ = -1;
	std::string type_;
};

/** is there a vtuner device at all */
bool haveVTuners();

} // namespace tunershare
} // namespace evo
