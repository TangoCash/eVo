// Writes a service's TS packets to a file: a demux TS tap
// (DMX_OUT_TSDEMUX_TAP, enigma2's eDVBTSRecorder) on PAT, PMT, the
// elementary streams and the PCR; a thread reads it and writes in large
// blocks, telling the kernel to drop what was written from the page cache
// (a box has little RAM, a recording is gigabytes).
#pragma once
#include "demux.h"
#include "psi.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

namespace evo {
namespace rec {

/** the service's PIDs from its demux: PAT → PMT PID, PMT; false + reason */
bool readService(int adapter, int demux, uint16_t sid, uint16_t &pmtPid, dvb::Pmt &pmt, std::vector<uint8_t> &pmtSection,
		 std::string &error);

/** what to record of a service: PAT, PMT, every stream, PCR */
std::vector<uint16_t> servicePids(uint16_t pmtPid, const dvb::Pmt &pmt);

/** what a recording writes with: a demux tap or a stream remuxer */
class Recorder {
public:
	virtual ~Recorder() = default;
	virtual void stop() = 0;
	virtual bool running() const = 0;
	/** bytes written so far */
	virtual uint64_t bytes() const = 0;
	/** the writer stopped by itself (disk full, write error): why */
	virtual std::string failure() const = 0;
};

class TsRecorder : public Recorder {
public:
	~TsRecorder() override { stop(); }
	/** append: on at the file's end (the recording moved to another tuner) */
	bool start(int adapter, int demux, const std::vector<uint16_t> &pids, const std::string &path, std::string &error,
		   bool append = false);
	void stop() override;
	bool running() const override { return running_; }
	uint64_t bytes() const override { return bytes_; }
	std::string failure() const override;

private:
	void run();
	dvb::DemuxFilter dmx_;
	int file_ = -1;
	std::atomic<bool> running_{false}, quit_{false};
	std::atomic<uint64_t> bytes_{0};
	std::thread thread_;
	std::string failure_; // set by the thread before running_ goes false
};

} // namespace rec
} // namespace evo
