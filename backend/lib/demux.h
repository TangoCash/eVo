// evod's demux handling on the Linux DVB API (no libstb-hal): one file
// descriptor per filter, as enigma2's lib/dvb/demux.cpp and decoder.cpp
// do it — a PES filter to a decoder, a section filter for PSI, a TS tap
// for recordings.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace evo {
namespace dvb {

std::string demuxPath(int adapter, int demux);

/** which frontend feeds a demux (DMX_SET_SOURCE, DMX_SOURCE_FRONT0 + n) */
bool setDemuxSource(int adapter, int demux, int frontend, std::string *error = nullptr);

class DemuxFilter {
public:
	DemuxFilter() = default;
	~DemuxFilter() { close(); }
	DemuxFilter(const DemuxFilter &) = delete;
	DemuxFilter &operator=(const DemuxFilter &) = delete;

	bool open(int adapter, int demux);
	void close();
	bool isOpen() const { return fd_ >= 0; }
	int fd() const { return fd_; }

	enum class Target { Video, Audio, Pcr, Other };
	/** PES of `pid` straight to decoder `decoder` (DMX_OUT_DECODER), started */
	bool decoder(uint16_t pid, Target t, int decoder = 0);
	/** sections of `pid` with table id (and extension, -1 = any), CRC
	 *  checked (`crc` false for the TDT, which has none), started; read
	 *  them with readSection() */
	bool section(uint16_t pid, uint8_t tableId, int tableIdExt = -1, bool once = true, bool crc = true);
	/** all sections of `pid` whose table id matches `tableId` under
	 *  `tableMask` (EIT: 0x50/0xf0 = schedule 0x50–0x5f), CRC checked,
	 *  continuously, with a buffer for bursts */
	bool sections(uint16_t pid, uint8_t tableId, uint8_t tableMask, size_t bufferSize = 256 * 1024);
	/** a whole section, or empty after `timeoutMs` */
	std::vector<uint8_t> readSection(int timeoutMs);
	/** TS packets of `pids` (DMX_OUT_TSDEMUX_TAP), for recordings */
	bool tsTap(const std::vector<uint16_t> &pids, size_t bufferSize = 4 << 20);
	bool addPid(uint16_t pid);
	bool removePid(uint16_t pid);
	bool stop();

	const std::string &error() const { return error_; }

private:
	bool fail(const char *what);
	int fd_ = -1;
	std::string error_;
};

} // namespace dvb
} // namespace evo
