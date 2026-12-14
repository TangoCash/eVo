#include "frontend.h"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <linux/dvb/frontend.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>

#ifndef NO_STREAM_ID_FILTER
#define NO_STREAM_ID_FILTER (~0U)
#endif

namespace evo {
namespace dvb {

Frontend::Frontend(int adapter, int frontend) : adapter_(adapter), frontend_(frontend) {}

bool Frontend::open(std::string &error)
{
	if (fd_ >= 0)
		return true;
	std::string p = "/dev/dvb/adapter" + std::to_string(adapter_) + "/frontend" + std::to_string(frontend_);
	fd_ = ::open(p.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (fd_ < 0) {
		error = p + ": " + strerror(errno);
		return false;
	}
	struct dvb_frontend_info fi = {};
	if (::ioctl(fd_, FE_GET_INFO, &fi) == 0)
		name_ = fi.name;
	// delivery systems the frontend knows (multi-standard tuners)
	struct dtv_property p1 = {};
	p1.cmd = DTV_ENUM_DELSYS;
	struct dtv_properties ps = {1, &p1};
	if (::ioctl(fd_, FE_GET_PROPERTY, &ps) == 0) {
		for (unsigned i = 0; i < p1.u.buffer.len; i++) {
			switch (p1.u.buffer.data[i]) {
			case SYS_DVBS: case SYS_DVBS2: sat_ = true; break;
			case SYS_DVBC_ANNEX_A: case SYS_DVBC_ANNEX_C: cable_ = true; break;
			case SYS_DVBT: case SYS_DVBT2: terr_ = true; break;
			default: break;
			}
		}
	} else {
		sat_ = fi.type == FE_QPSK;
		cable_ = fi.type == FE_QAM;
		terr_ = fi.type == FE_OFDM;
	}
	state_ = sec::State();
	return true;
}

void Frontend::close()
{
	if (fd_ >= 0) {
		::close(fd_);
		fd_ = -1;
	}
}

bool Frontend::runSteps(const std::vector<sec::Step> &steps, std::string &error)
{
	for (const auto &s : steps) {
		switch (s.kind) {
		case sec::Step::Kind::Voltage: {
			fe_sec_voltage_t v = s.value == 18 ? SEC_VOLTAGE_18 : s.value == 13 ? SEC_VOLTAGE_13 : SEC_VOLTAGE_OFF;
			if (::ioctl(fd_, FE_SET_VOLTAGE, v) < 0) {
				error = std::string("FE_SET_VOLTAGE: ") + strerror(errno);
				return false;
			}
			break;
		}
		case sec::Step::Kind::Tone:
			if (::ioctl(fd_, FE_SET_TONE, s.value ? SEC_TONE_ON : SEC_TONE_OFF) < 0) {
				error = std::string("FE_SET_TONE: ") + strerror(errno);
				return false;
			}
			break;
		case sec::Step::Kind::Diseqc: {
			struct dvb_diseqc_master_cmd cmd = {};
			cmd.msg_len = (uint8_t)std::min<size_t>(s.msg.size(), sizeof(cmd.msg));
			memcpy(cmd.msg, s.msg.data(), cmd.msg_len);
			if (::ioctl(fd_, FE_DISEQC_SEND_MASTER_CMD, &cmd) < 0) {
				error = std::string("FE_DISEQC_SEND_MASTER_CMD: ") + strerror(errno);
				return false;
			}
			break;
		}
		case sec::Step::Kind::Burst:
			if (::ioctl(fd_, FE_DISEQC_SEND_BURST, s.value ? SEC_MINI_B : SEC_MINI_A) < 0) {
				error = std::string("FE_DISEQC_SEND_BURST: ") + strerror(errno);
				return false;
			}
			break;
		case sec::Step::Kind::Sleep:
			std::this_thread::sleep_for(std::chrono::milliseconds(s.value));
			break;
		}
	}
	return true;
}

bool Frontend::waitLock(int timeoutMs)
{
	auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
	while (std::chrono::steady_clock::now() < end) {
		fe_status_t st = {};
		if (::ioctl(fd_, FE_READ_STATUS, &st) == 0 && (st & FE_HAS_LOCK))
			return true;
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
	}
	return false;
}

bool Frontend::tuneSat(const sec::Plan &plan, const services::Transponder &tp, int timeoutMs, std::string &error)
{
	if (!open(error))
		return false;
	if (!plan.ok()) {
		error = plan.error;
		return false;
	}
	// drain old events, as enigma2's feEvent(-1)
	struct dvb_frontend_event ev;
	while (::ioctl(fd_, FE_GET_EVENT, &ev) == 0) {
	}
	if (!runSteps(plan.steps, error)) {
		state_ = sec::State(); // unknown now: the next plan sends everything
		return false;
	}
	state_ = plan.after;

	bool s2 = tp.delivery == services::Transponder::Delivery::DvbS2;
	struct dtv_property p[12] = {};
	unsigned n = 0;
	p[n++].cmd = DTV_CLEAR;
	p[n].cmd = DTV_INVERSION, p[n++].u.data = INVERSION_AUTO;
	p[n].cmd = DTV_FREQUENCY, p[n++].u.data = plan.tuneFrequency;
	p[n].cmd = DTV_DELIVERY_SYSTEM, p[n++].u.data = s2 ? SYS_DVBS2 : SYS_DVBS;
	p[n].cmd = DTV_MODULATION, p[n++].u.data = tp.modulation >= 0 ? (unsigned)tp.modulation : (unsigned)(s2 ? PSK_8 : QPSK);
	p[n].cmd = DTV_SYMBOL_RATE, p[n++].u.data = tp.symbolRate;
	p[n].cmd = DTV_INNER_FEC, p[n++].u.data = tp.fec >= 0 ? (unsigned)tp.fec : (unsigned)FEC_AUTO;
	if (s2) {
		p[n].cmd = DTV_ROLLOFF, p[n++].u.data = ROLLOFF_AUTO;
		p[n].cmd = DTV_PILOT, p[n++].u.data = PILOT_AUTO;
		p[n].cmd = DTV_STREAM_ID, p[n++].u.data = NO_STREAM_ID_FILTER;
	}
	p[n++].cmd = DTV_TUNE;
	struct dtv_properties cmd = {n, p};
	if (::ioctl(fd_, FE_SET_PROPERTY, &cmd) < 0) {
		error = std::string("FE_SET_PROPERTY: ") + strerror(errno);
		return false;
	}
	if (!waitLock(timeoutMs)) {
		error = "kein Signal";
		return false;
	}
	return true;
}

bool Frontend::tuneTerrestrialOrCable(const services::Transponder &tp, int timeoutMs, std::string &error, bool antennaPower)
{
	if (!open(error))
		return false;
	bool cable = tp.delivery == services::Transponder::Delivery::DvbC;
	bool t2 = tp.delivery == services::Transponder::Delivery::DvbT2;
	if (!cable)
		::ioctl(fd_, FE_SET_VOLTAGE, antennaPower ? SEC_VOLTAGE_13 : SEC_VOLTAGE_OFF);
	// drain old events (a lock of the last tune must not count)
	struct dvb_frontend_event ev;
	while (::ioctl(fd_, FE_GET_EVENT, &ev) == 0) {
	}
	struct dtv_property p[16] = {};
	unsigned n = 0;
	p[n++].cmd = DTV_CLEAR;
	p[n].cmd = DTV_DELIVERY_SYSTEM;
	p[n++].u.data = cable ? SYS_DVBC_ANNEX_A : tp.delivery == services::Transponder::Delivery::DvbT2 ? SYS_DVBT2 : SYS_DVBT;
	p[n].cmd = DTV_FREQUENCY, p[n++].u.data = tp.frequency * 1000; // Hz
	p[n].cmd = DTV_INVERSION, p[n++].u.data = INVERSION_AUTO;
	if (cable) {
		p[n].cmd = DTV_SYMBOL_RATE, p[n++].u.data = tp.symbolRate;
		p[n].cmd = DTV_MODULATION, p[n++].u.data = tp.modulation >= 0 ? (unsigned)tp.modulation : (unsigned)QAM_AUTO;
		p[n].cmd = DTV_INNER_FEC, p[n++].u.data = tp.fec >= 0 ? (unsigned)tp.fec : (unsigned)FEC_AUTO;
	} else {
		// as enigma2: the bandwidth given, else 8 MHz on UHF, 7 MHz on VHF
		p[n].cmd = DTV_BANDWIDTH_HZ, p[n++].u.data = tp.bandwidth ? tp.bandwidth : tp.frequency >= 470000 ? 8000000 : 7000000;
		p[n].cmd = DTV_MODULATION, p[n++].u.data = tp.modulation >= 0 ? (unsigned)tp.modulation : (unsigned)QAM_AUTO;
		p[n].cmd = DTV_CODE_RATE_HP, p[n++].u.data = FEC_AUTO;
		p[n].cmd = DTV_CODE_RATE_LP, p[n++].u.data = FEC_AUTO;
		p[n].cmd = DTV_TRANSMISSION_MODE, p[n++].u.data = TRANSMISSION_MODE_AUTO;
		p[n].cmd = DTV_GUARD_INTERVAL, p[n++].u.data = GUARD_INTERVAL_AUTO;
		p[n].cmd = DTV_HIERARCHY, p[n++].u.data = HIERARCHY_AUTO;
		if (t2)
			p[n].cmd = DTV_STREAM_ID, p[n++].u.data = NO_STREAM_ID_FILTER;
	}
	p[n++].cmd = DTV_TUNE;
	struct dtv_properties cmd = {n, p};
	if (::ioctl(fd_, FE_SET_PROPERTY, &cmd) < 0) {
		error = std::string("FE_SET_PROPERTY: ") + strerror(errno);
		return false;
	}
	if (!waitLock(timeoutMs)) {
		error = "kein Signal";
		return false;
	}
	return true;
}

SignalInfo Frontend::signal() const
{
	SignalInfo s;
	if (fd_ < 0)
		return s;
	fe_status_t st = {};
	if (::ioctl(fd_, FE_READ_STATUS, &st) == 0)
		s.locked = st & FE_HAS_LOCK;
	// v5 statistics first, the legacy 16 bit values otherwise (enigma2 does the same)
	struct dtv_property p[2] = {};
	p[0].cmd = DTV_STAT_SIGNAL_STRENGTH;
	p[1].cmd = DTV_STAT_CNR;
	struct dtv_properties ps = {2, p};
	bool v5 = false;
	if (::ioctl(fd_, FE_GET_PROPERTY, &ps) == 0) {
		for (int i = 0; i < 2; i++) {
			if (!p[i].u.st.len)
				continue;
			const auto &v = p[i].u.st.stat[0];
			int pct = -1;
			if (v.scale == FE_SCALE_RELATIVE)
				pct = (int)(v.uvalue * 100 / 65535);
			else if (v.scale == FE_SCALE_DECIBEL)
				pct = i == 0 ? (int)((v.svalue + 90000) / 600) /* -90 … -30 dBm */ : (int)(v.svalue / 150); /* 0 … 15 dB */
			if (pct < 0)
				continue;
			pct = std::max(0, std::min(100, pct));
			(i == 0 ? s.strength : s.snr) = pct;
			v5 = true;
		}
	}
	if (!v5) {
		uint16_t str = 0, snr = 0;
		if (::ioctl(fd_, FE_READ_SIGNAL_STRENGTH, &str) == 0)
			s.strength = str * 100 / 65535;
		if (::ioctl(fd_, FE_READ_SNR, &snr) == 0)
			s.snr = snr * 100 / 65535;
	}
	uint32_t ber = 0;
	if (::ioctl(fd_, FE_READ_BER, &ber) == 0)
		s.ber = ber;
	return s;
}

void Frontend::standby(const sec::Config &c)
{
	if (fd_ < 0)
		return;
	std::string err;
	sec::Plan p = sec::standby(c, state_);
	runSteps(p.steps, err);
	::ioctl(fd_, FE_SET_VOLTAGE, SEC_VOLTAGE_OFF);
	state_ = sec::State();
}

} // namespace dvb
} // namespace evo
