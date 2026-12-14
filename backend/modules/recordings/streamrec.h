// Records an IPTV stream (HTTP, HLS, DASH, whatever libavformat opens) to
// an MPEG-TS file: its streams are remuxed, not transcoded. A lost
// connection is opened again; after a minute without data it gives up.
// Without FFmpeg (host builds) start() fails.
#pragma once
#include "recorder.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace evo {
namespace rec {

class StreamRecorder : public Recorder {
public:
	~StreamRecorder() override { stop(); }
	/** `headers`: "Name: value\r\n…" sent with every request */
	bool start(const std::string &url, const std::string &headers, const std::string &path, std::string &error);
	void stop() override;
	bool running() const override { return running_; }
	uint64_t bytes() const override { return bytes_; }
	std::string failure() const override;

	/** for the AVIO and interrupt callbacks */
	int write(const uint8_t *buf, int size);
	bool interrupted() const;

private:
	void run();
	bool fail(const std::string &why);
	bool failed() const;
	std::string url_, headers_;
	int file_ = -1;
	std::atomic<bool> running_{false}, quit_{false};
	std::atomic<uint64_t> bytes_{0};
	std::atomic<int64_t> deadline_{0}; // monotonic ms a blocking call gives up at, 0 = none
	uint64_t dropped_ = 0;		   // written, not yet dropped from the page cache
	std::thread thread_;
	mutable std::mutex m_;
	std::string failure_;
};

} // namespace rec
} // namespace evo
