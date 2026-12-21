#include "recorder.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace evo {
namespace rec {

bool readService(int adapter, int demux, uint16_t sid, uint16_t &pmtPid, dvb::Pmt &pmt, std::vector<uint8_t> &pmtSection,
		 std::string &error)
{
	dvb::DemuxFilter f;
	if (!f.open(adapter, demux) || !f.section(0, 0x00, -1, true)) {
		error = "PAT: " + f.error();
		return false;
	}
	auto pat = f.readSection(3000);
	pmtPid = pat.empty() ? 0 : dvb::patPmtPid(pat, sid);
	if (!pmtPid) {
		error = pat.empty() ? "keine PAT" : "Sender nicht in der PAT";
		return false;
	}
	if (!f.open(adapter, demux) || !f.section(pmtPid, 0x02, sid, true)) {
		error = "PMT: " + f.error();
		return false;
	}
	pmtSection = f.readSection(3000);
	if (pmtSection.empty() || !dvb::parsePmt(pmtSection, pmt)) {
		error = "keine PMT";
		return false;
	}
	return true;
}

std::vector<uint16_t> servicePids(uint16_t pmtPid, const dvb::Pmt &pmt)
{
	std::vector<uint16_t> p = {0x0000, pmtPid};
	auto add = [&p](uint16_t pid) {
		if (pid && pid < 0x1fff)
			for (uint16_t x : p)
				if (x == pid)
					return;
		if (pid && pid < 0x1fff)
			p.push_back(pid);
	};
	for (const auto &s : pmt.streams)
		add(s.pid);
	add(pmt.pcrPid);
	return p;
}

bool TsRecorder::start(int adapter, int demux, const std::vector<uint16_t> &pids, const std::string &path, std::string &error,
		       bool append)
{
	stop();
	file_ = ::open(path.c_str(), O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC) | O_CLOEXEC | O_LARGEFILE, 0644);
	if (file_ < 0) {
		error = path + ": " + strerror(errno);
		return false;
	}
	// a 4 MB buffer: the writer may stall a moment on a sleeping disc
	if (!dmx_.open(adapter, demux) || !dmx_.tsTap(pids, 4 << 20)) {
		error = "demux: " + dmx_.error();
		dmx_.close();
		::close(file_);
		file_ = -1;
		return false;
	}
	off_t had = append ? ::lseek(file_, 0, SEEK_END) : 0;
	bytes_ = had > 0 ? (uint64_t)had : 0;
	failure_.clear();
	quit_ = false;
	running_ = true;
	thread_ = std::thread([this] { run(); });
	return true;
}

void TsRecorder::stop()
{
	quit_ = true;
	if (thread_.joinable())
		thread_.join();
	dmx_.close();
	if (file_ >= 0) {
		::fsync(file_);
		::close(file_);
		file_ = -1;
	}
	running_ = false;
}

std::string TsRecorder::failure() const { return running_ ? std::string() : failure_; }

void TsRecorder::run()
{
	// whole TS packets, about 1 MB per write
	static const size_t kBlock = 188 * 5577;
	std::vector<uint8_t> buf(kBlock);
	size_t fill = 0;
	uint64_t dropped = 0; // written, not yet dropped from the page cache
	int checks = 0;
	auto flush = [&]() -> bool {
		size_t off = 0;
		while (off < fill) {
			ssize_t w = ::write(file_, buf.data() + off, fill - off);
			if (w < 0) {
				if (errno == EINTR)
					continue;
				failure_ = std::string("Schreibfehler: ") + strerror(errno);
				return false;
			}
			off += w;
		}
		bytes_ += fill;
		fill = 0;
		if (bytes_ - dropped >= (16u << 20)) {
			::fdatasync(file_);
			::posix_fadvise(file_, 0, 0, POSIX_FADV_DONTNEED);
			dropped = bytes_;
		}
		return true;
	};
	while (!quit_) {
		struct pollfd p = {dmx_.fd(), POLLIN, 0};
		int r = ::poll(&p, 1, 500);
		if (r > 0) {
			ssize_t n = ::read(dmx_.fd(), buf.data() + fill, kBlock - fill);
			if (n > 0) {
				fill += n;
				if (fill + 188 * 64 > kBlock && !flush())
					break;
			} else if (n < 0 && errno == EOVERFLOW) {
				// the buffer ran over: a gap in the recording, it goes on
				continue;
			}
		} else if (fill && !flush())
			break;
		// space left on the disc, about every 10 s of polling
		if (++checks >= 20) {
			checks = 0;
			struct statvfs v;
			if (::fstatvfs(file_, &v) == 0 && (uint64_t)v.f_bavail * v.f_frsize < (200ull << 20)) {
				failure_ = "Datenträger voll";
				flush();
				break;
			}
		}
	}
	if (fill)
		flush();
	running_ = false;
}

} // namespace rec
} // namespace evo
