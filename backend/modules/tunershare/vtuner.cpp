#include "vtuner.h"

#include <cctype>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <linux/dvb/frontend.h>
#include <mutex>
#include <sys/ioctl.h>
#include <unistd.h>

namespace evo {
namespace tunershare {

namespace {

// enigma2 lib/dvb/dvb.cpp: the numbers differ between MIPS and ARM drivers
#if _IOC_NONE > 0
constexpr unsigned long VTUNER_GET_MESSAGE = 1, VTUNER_SET_RESPONSE = 2, VTUNER_SET_NAME = 3, VTUNER_SET_TYPE = 4,
			VTUNER_SET_HAS_OUTPUTS = 5, VTUNER_SET_FE_INFO = 6;
#else
constexpr unsigned long VTUNER_GET_MESSAGE = 11, VTUNER_SET_RESPONSE = 12, VTUNER_SET_NAME = 13, VTUNER_SET_TYPE = 14,
			VTUNER_SET_HAS_OUTPUTS = 15, VTUNER_SET_FE_INFO = 16;
#endif
constexpr unsigned long VTUNER_SET_DELSYS = 32, VTUNER_SET_ADAPTER = 33;
constexpr int MSG_PIDLIST = 14;

struct Message {
	int type;
	uint16_t pidlist[30];
	uint8_t pad[64]; // the drivers copy more for other message types
};

std::string devicePath(int i) { return "/dev/misc/vtuner" + std::to_string(i); }

/** Does a program (this one too) have the device open? The hd51 driver opens
 *  a vtuner in use once more and then unregisters its frontend twice: a
 *  kernel oops at the second close. So this is asked before opening one. */
bool inUse(const std::string &path)
{
	DIR *proc = opendir("/proc");
	if (!proc)
		return false;
	bool used = false;
	while (dirent *p = used ? nullptr : readdir(proc)) {
		if (!isdigit((unsigned char)p->d_name[0]))
			continue;
		std::string dir = std::string("/proc/") + p->d_name + "/fd/";
		DIR *fds = opendir(dir.c_str());
		if (!fds)
			continue;
		while (dirent *f = used ? nullptr : readdir(fds)) {
			char target[64];
			ssize_t n = readlink((dir + f->d_name).c_str(), target, sizeof target);
			used = n == (ssize_t)path.size() && path.compare(0, path.size(), target, n) == 0;
		}
		closedir(fds);
	}
	closedir(proc);
	return used;
}

/** the NIM socket the driver made for `name`: its frontend device */
int frontendOf(const std::string &name)
{
	std::ifstream in("/proc/bus/nim_sockets");
	std::string line;
	int socket = -1, found = -1, dev = -1;
	while (std::getline(in, line)) {
		int n;
		if (sscanf(line.c_str(), "NIM Socket %d:", &n) == 1) {
			if (found >= 0)
				break;
			socket = n;
			dev = -1;
			continue;
		}
		if (line.find("Name:") != std::string::npos && line.substr(line.find("Name:") + 5).find(name) != std::string::npos)
			found = socket;
		int d;
		if (sscanf(line.c_str(), " Frontend_Device: %d", &d) == 1)
			dev = d;
	}
	if (found < 0)
		return -1;
	return dev >= 0 ? dev : found;
}

/** The vtuner off the CI modules (/proc/stb/tsmux, set by ca-ci), while it is
 *  there: the hd51 driver keeps a module's input on a vtuner that was closed,
 *  and the next write to that tuner's input is a kernel oops. */
void leaveCi(int frontend, int index)
{
	const std::string mux = "/proc/stb/tsmux/";
	auto read = [](const std::string &path) {
		std::string s;
		std::ifstream in(path);
		in >> s;
		return s;
	};
	std::string input = mux + "input" + std::to_string(frontend);
	if (read(input).compare(0, 2, "CI") == 0)
		std::ofstream(input) << (char)('A' + frontend);
	for (int i = 0; i < 4; i++) {
		std::string ci = mux + "ci" + std::to_string(i) + "_input";
		if (read(ci) == "VTUNER" + std::to_string(index))
			std::ofstream(ci) << 'A';
	}
}

} // namespace

bool haveVTuners() { return access(devicePath(0).c_str(), F_OK) == 0; }

bool VTuner::open(const std::string &type, std::string &error)
{
	close();
	static std::mutex openMutex; // one looks for a free one at a time
	std::lock_guard<std::mutex> lock(openMutex);
	for (int i = 0; i < 16 && fd_ < 0; i++) {
		if (access(devicePath(i).c_str(), F_OK) != 0)
			break;
		if (inUse(devicePath(i)))
			continue;
		fd_ = ::open(devicePath(i).c_str(), O_RDWR | O_CLOEXEC);
		if (fd_ >= 0)
			index_ = i;
	}
	if (fd_ < 0) {
		error = haveVTuners() ? "kein freier virtueller Tuner" : "der Treiber hat keine virtuellen Tuner (/dev/misc/vtuner*)";
		return false;
	}
	dvb_frontend_info fi;
	memset(&fi, 0, sizeof fi);
	uint8_t delsys[32] = {};
	if (type == "DVB-C") {
		fi.type = FE_QAM;
		fi.frequency_min = 47000000;
		fi.frequency_max = 862000000;
		fi.symbol_rate_min = 1000000;
		fi.symbol_rate_max = 7200000;
		fi.caps = (fe_caps)(FE_CAN_INVERSION_AUTO | FE_CAN_FEC_AUTO | FE_CAN_QAM_AUTO);
		delsys[0] = SYS_DVBC_ANNEX_A;
	} else if (type == "DVB-T2") {
		fi.type = FE_OFDM;
		fi.frequency_min = 47000000;
		fi.frequency_max = 862000000;
		fi.caps = (fe_caps)(FE_CAN_INVERSION_AUTO | FE_CAN_FEC_AUTO | FE_CAN_QAM_AUTO | FE_CAN_TRANSMISSION_MODE_AUTO |
				    FE_CAN_GUARD_INTERVAL_AUTO | FE_CAN_HIERARCHY_AUTO | FE_CAN_2G_MODULATION);
		delsys[0] = SYS_DVBT;
		delsys[1] = SYS_DVBT2;
	} else {
		fi.type = FE_QPSK;
		fi.frequency_min = 950000;
		fi.frequency_max = 2150000;
		fi.symbol_rate_min = 1000000;
		fi.symbol_rate_max = 45000000;
		fi.caps = (fe_caps)(FE_CAN_INVERSION_AUTO | FE_CAN_FEC_AUTO | FE_CAN_QPSK | FE_CAN_2G_MODULATION);
		delsys[0] = SYS_DVBS;
		delsys[1] = SYS_DVBS2;
	}
	// a name of its own: the NIM socket the driver makes is found by it
	std::string name = "evo remote " + std::to_string(index_);
	snprintf(fi.name, sizeof fi.name, "%s", name.c_str());
	char nameBuf[64] = {}, typeBuf[16] = {}, outputs[4] = "no";
	snprintf(nameBuf, sizeof nameBuf, "%s", name.c_str());
	snprintf(typeBuf, sizeof typeBuf, "%s", type == "DVB-C" || type == "DVB-T2" ? type.c_str() : "DVB-S2");
	if (::ioctl(fd_, VTUNER_SET_NAME, nameBuf) < 0 || ::ioctl(fd_, VTUNER_SET_TYPE, typeBuf) < 0 ||
	    ::ioctl(fd_, VTUNER_SET_FE_INFO, &fi) < 0) {
		error = std::string("vtuner: ") + strerror(errno);
		close();
		return false;
	}
	::ioctl(fd_, VTUNER_SET_DELSYS, delsys);
	::ioctl(fd_, VTUNER_SET_HAS_OUTPUTS, outputs);
	::ioctl(fd_, VTUNER_SET_ADAPTER, 0); // refused by some drivers, not needed
	frontend_ = frontendOf(name);
	if (frontend_ < 0 || access(("/dev/dvb/adapter0/frontend" + std::to_string(frontend_)).c_str(), F_OK) != 0) {
		error = "vtuner" + std::to_string(index_) + ": kein Frontend erschienen";
		close();
		return false;
	}
	leaveCi(frontend_, index_); // left by a program that was killed
	type_ = typeBuf;
	return true;
}

void VTuner::close()
{
	if (fd_ >= 0) {
		if (frontend_ >= 0)
			leaveCi(frontend_, index_);
		::close(fd_);
	}
	fd_ = index_ = frontend_ = -1;
	type_.clear();
}

bool VTuner::message(std::vector<uint16_t> &pids)
{
	Message m;
	memset(&m, 0, sizeof m);
	memset(m.pidlist, 0xff, sizeof m.pidlist);
	if (::ioctl(fd_, VTUNER_GET_MESSAGE, &m) < 0)
		return false;
	if (m.type == MSG_PIDLIST) {
		pids.clear();
		for (uint16_t p : m.pidlist)
			if (p != 0xffff)
				pids.push_back(p);
		return true; // enigma2 answers none
	}
	// tuning, voltage, status: the other box does that; answer so a caller
	// of the frontend does not wait
	::ioctl(fd_, VTUNER_SET_RESPONSE, &m);
	return false;
}

bool VTuner::write(const uint8_t *data, size_t len)
{
	// The HiSilicon driver (hd60) holds back the first packets until about
	// eight are there: with only the PAT asked for that takes longer than
	// its reader waits. Null packets fill a small write up.
	constexpr size_t MIN_WRITE = 16 * 188;
	std::vector<uint8_t> filled;
	if (len < MIN_WRITE) {
		filled.assign(data, data + len);
		while (filled.size() < MIN_WRITE) {
			size_t at = filled.size();
			filled.resize(at + 188, 0xff);
			const uint8_t null[4] = {0x47, 0x1f, 0xff, 0x10};
			memcpy(&filled[at], null, sizeof null);
		}
		data = filled.data();
		len = filled.size();
	}
	while (len > 0) {
		ssize_t n = ::write(fd_, data, len);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return false;
		data += n;
		len -= (size_t)n;
	}
	return true;
}

} // namespace tunershare
} // namespace evo
