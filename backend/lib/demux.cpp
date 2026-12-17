#include "demux.h"
#include "dvbapi.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

namespace evo {
namespace dvb {

std::string demuxPath(int adapter, int demux)
{
	return "/dev/dvb/adapter" + std::to_string(adapter) + "/demux" + std::to_string(demux);
}

bool setDemuxSource(int adapter, int demux, int frontend, std::string *error)
{
	int fd = ::open(demuxPath(adapter, demux).c_str(), O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		if (error)
			*error = demuxPath(adapter, demux) + ": " + strerror(errno);
		return false;
	}
	int n = frontend; // DMX_SOURCE_FRONT0 = 0
	int r = ::ioctl(fd, dvbapi::k_DMX_SET_SOURCE, &n);
	if (r < 0 && error)
		*error = std::string("DMX_SET_SOURCE: ") + strerror(errno);
	::close(fd);
	return r == 0;
}

bool DemuxFilter::open(int adapter, int demux)
{
	close();
	fd_ = ::open(demuxPath(adapter, demux).c_str(), O_RDWR | O_CLOEXEC | O_NONBLOCK);
	if (fd_ < 0)
		return fail(demuxPath(adapter, demux).c_str());
	return true;
}

void DemuxFilter::close()
{
	if (fd_ >= 0) {
		::ioctl(fd_, DMX_STOP);
		::close(fd_);
		fd_ = -1;
	}
}

bool DemuxFilter::fail(const char *what)
{
	error_ = std::string(what) + ": " + strerror(errno);
	return false;
}

bool DemuxFilter::decoder(uint16_t pid, Target t, int dec)
{
	dmx_pes_filter_params p = {};
	p.pid = pid;
	p.input = DMX_IN_FRONTEND;
	p.output = DMX_OUT_DECODER;
	static const dmx_pes_type_t video[] = {DMX_PES_VIDEO0, DMX_PES_VIDEO1, DMX_PES_VIDEO2, DMX_PES_VIDEO3};
	static const dmx_pes_type_t audio[] = {DMX_PES_AUDIO0, DMX_PES_AUDIO1, DMX_PES_AUDIO2, DMX_PES_AUDIO3};
	static const dmx_pes_type_t pcr[] = {DMX_PES_PCR0, DMX_PES_PCR1, DMX_PES_PCR2, DMX_PES_PCR3};
	dec &= 3;
	p.pes_type = t == Target::Video ? video[dec] : t == Target::Audio ? audio[dec] : t == Target::Pcr ? pcr[dec] : DMX_PES_OTHER;
	p.flags = 0;
	if (::ioctl(fd_, DMX_SET_PES_FILTER, &p) < 0)
		return fail("DMX_SET_PES_FILTER");
	if (::ioctl(fd_, DMX_START) < 0)
		return fail("DMX_START");
	return true;
}

bool DemuxFilter::section(uint16_t pid, uint8_t tableId, int tableIdExt, bool once, bool crc)
{
	dmx_sct_filter_params f = {};
	f.pid = pid;
	// the filter skips the section_length bytes: [0] table id, [1..2] extension
	f.filter.filter[0] = tableId;
	f.filter.mask[0] = 0xff;
	if (tableIdExt >= 0) {
		f.filter.filter[1] = (tableIdExt >> 8) & 0xff;
		f.filter.filter[2] = tableIdExt & 0xff;
		f.filter.mask[1] = f.filter.mask[2] = 0xff;
	}
	f.timeout = 0;
	f.flags = (crc ? DMX_CHECK_CRC : 0) | DMX_IMMEDIATE_START | (once ? DMX_ONESHOT : 0);
	if (::ioctl(fd_, DMX_SET_BUFFER_SIZE, 64 * 1024) < 0) {
		/* not fatal */
	}
	if (::ioctl(fd_, DMX_SET_FILTER, &f) < 0)
		return fail("DMX_SET_FILTER");
	return true;
}

bool DemuxFilter::sections(uint16_t pid, uint8_t tableId, uint8_t tableMask, size_t bufferSize)
{
	dmx_sct_filter_params f = {};
	f.pid = pid;
	f.filter.filter[0] = tableId;
	f.filter.mask[0] = tableMask;
	f.timeout = 0;
	f.flags = DMX_CHECK_CRC | DMX_IMMEDIATE_START;
	::ioctl(fd_, DMX_SET_BUFFER_SIZE, bufferSize); // not fatal
	if (::ioctl(fd_, DMX_SET_FILTER, &f) < 0)
		return fail("DMX_SET_FILTER");
	return true;
}

std::vector<uint8_t> DemuxFilter::readSection(int timeoutMs)
{
	std::vector<uint8_t> buf(4096);
	struct pollfd p = {fd_, POLLIN, 0};
	int r = ::poll(&p, 1, timeoutMs);
	if (r <= 0 || !(p.revents & POLLIN)) {
		error_ = r == 0 ? "timeout" : "poll";
		return {};
	}
	ssize_t n = ::read(fd_, buf.data(), buf.size());
	if (n < 3) {
		fail("read");
		return {};
	}
	buf.resize((size_t)n);
	return buf;
}

bool DemuxFilter::tsTap(const std::vector<uint16_t> &pids, size_t bufferSize)
{
	if (pids.empty())
		return false;
	::ioctl(fd_, DMX_SET_BUFFER_SIZE, bufferSize);
	dmx_pes_filter_params p = {};
	p.pid = pids[0];
	p.input = DMX_IN_FRONTEND;
	p.output = DMX_OUT_TSDEMUX_TAP;
	p.pes_type = DMX_PES_OTHER;
	p.flags = 0;
	if (::ioctl(fd_, DMX_SET_PES_FILTER, &p) < 0)
		return fail("DMX_SET_PES_FILTER (tap)");
	for (size_t i = 1; i < pids.size(); i++)
		if (!addPid(pids[i]))
			return false;
	if (::ioctl(fd_, DMX_START) < 0)
		return fail("DMX_START");
	return true;
}

bool DemuxFilter::addPid(uint16_t pid)
{
	if (::ioctl(fd_, DMX_ADD_PID, &pid) < 0)
		return fail("DMX_ADD_PID");
	return true;
}

bool DemuxFilter::removePid(uint16_t pid)
{
	if (::ioctl(fd_, DMX_REMOVE_PID, &pid) < 0)
		return fail("DMX_REMOVE_PID");
	return true;
}

bool DemuxFilter::stop()
{
	return fd_ >= 0 && ::ioctl(fd_, DMX_STOP) == 0;
}

} // namespace dvb
} // namespace evo
