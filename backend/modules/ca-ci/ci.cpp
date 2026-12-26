// The ca-ci module: the box's common interface slots (/dev/ci0, ci1, …)
// with the EN 50221 stack of en50221.cpp (taken from libstb-hal's libdvbci,
// enigma2's; CI+ in ciplus.cpp): the CAM's name, its CAIDs, its menus (MMI) and
// descrambling of live TV through it.
//
// A slot is found as libstb-hal's common/ca_ci.cpp does: reset it (ioctl
// 0), and a CAM that is there starts talking (POLLIN); POLLPRI says a
// module came or went, then the slot is reset and watched again. The
// driver does the link and transport layers (libstb-hal and enigma2 on
// these boxes): a read() is one SPDU, each write() one, sent when the
// device takes it (POLLOUT); the stack is polled every 100 ms.
//
// Descrambling (live TV only; recordings and picture in picture stay with
// the softcam): from the dvb module's "pmt" event, when the CAM is ready
// and `mode` says so — "auto": the service carries one of the CAM's CAIDs,
// "always": every scrambled service, "off": never — the tuner's transport
// stream is led through the slot (/proc/stb/tsmux: ci<n>_input = the
// tuner's letter, input<tuner> = CI<n>, as libstb-hal's setSource and
// setInputSource) and the CAM gets the service's CA PMT (lib/capmt without
// the softcam descriptors, ca_pmt_list_management only, ok_descrambling).
// Another service, live TV ending or the CAM going away puts the tuner's
// input back.
//
// A CI+ module (the host's certificates in /etc/ssl/certs, see ciplus.h)
// scrambles what it gives back; its keys go with the service's PIDs to the
// box's descrambler /dev/ciplus_ca0 (CA_SET_PID, CA_SET_DESCR_DATA), as
// libstb-hal's descrambler.cpp. Drivers without it (hd61) have a CI+ device
// per slot, /dev/ciplus<n>, that takes program number, key and IV in one
// request and finds the PIDs itself; there the key is taken off again when
// the usage rules say that the module sends in the clear (EMI 0).
//
// Another box's tuner (tunershare) is a vtuner to the driver:
// ci<n>_input = VTUNER<m>; the event "ci-pids" {frontend, caids, ecm} tells
// tunershare what the CAM needs of it, empty when it needs nothing more.
//
// The inputs are never set while a zap runs (from the event "zapping" to
// "zap"): the hd51 driver oopses when ci<n>_input is set to a vtuner whose
// service is being torn down. Those events are published by the zap itself,
// so its start waits here for a write under way. Nor without the frontend
// (another box's tuner that is gone): that write is an oops there too.
//
// Settings (ca-ci.json): mode "auto" | "always" | "off".
//
// API: GET /ca/ci → [{slot, present, ready, name?, caids?, routed?, mmi?}];
// POST /ca/ci/{slot}/menu (the CAM's main menu), /answer {choice} (0 =
// back), /enquiry {text} or {cancel: true}, /close, /reset;
// GET|PUT /settings/ci {mode}. Event "ci" {slots} on each change (a menu
// the CAM opens by itself, too).
#include "module.h"
#include "en50221.h"

#include "capmt.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <functional>
#include <deque>
#include <fcntl.h>
#include <linux/dvb/ca.h>
#include <memory>
#include <mutex>
#include <poll.h>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

using evo::Request;
using evo::Response;

std::string hex4(unsigned v)
{
	char b[8];
	snprintf(b, sizeof b, "%04X", v & 0xffff);
	return b;
}

std::vector<uint8_t> unhex(const std::string &s)
{
	std::vector<uint8_t> v;
	auto nib = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
	for (size_t i = 0; i + 1 < s.size(); i += 2)
		v.push_back((uint8_t)(nib(s[i]) << 4 | nib(s[i + 1])));
	return v;
}

bool writeProc(const std::string &path, const std::string &value)
{
	FILE *f = fopen(path.c_str(), "w");
	if (!f)
		return false;
	bool ok = fputs(value.c_str(), f) >= 0;
	return fclose(f) == 0 && ok;
}

std::string readProc(const std::string &path)
{
	char b[64] = "";
	FILE *f = fopen(path.c_str(), "r");
	if (!f)
		return "";
	if (!fgets(b, sizeof b, f))
		b[0] = 0;
	fclose(f);
	std::string s = b;
	while (!s.empty() && (s.back() == '\n' || s.back() == ' '))
		s.pop_back();
	return s;
}

/** a tuner's input is only set while its frontend is there: with another
 *  box's tuner that is gone, the write is an oops in the hd51 driver */
bool frontendThere(int frontend)
{
	return access(("/dev/dvb/adapter0/frontend" + std::to_string(frontend)).c_str(), F_OK) == 0;
}

/** the tuner's own stream on its input again, when it is on a CI; for a
 *  vtuner that is gone tunershare does it */
void inputBack(int frontend)
{
	std::string in = "/proc/stb/tsmux/input" + std::to_string(frontend);
	if (readProc(in).rfind("CI", 0) == 0 && frontendThere(frontend))
		writeProc(in, std::string(1, (char)('A' + frontend)));
}

/** the vtuner behind a frontend that is another box's tuner, -1: an own one.
 *  By the NIM sockets, as libstb-hal: the hd51 driver does not let such a
 *  frontend be opened (ENODEV) */
int vtunerOf(int frontend)
{
	std::ifstream in("/proc/bus/nim_sockets");
	std::string line;
	int socket = -1, dev = -1, vtuner = -1;
	auto here = [&] { return vtuner >= 0 && (dev >= 0 ? dev : socket) == frontend; };
	while (std::getline(in, line)) {
		int n;
		if (sscanf(line.c_str(), "NIM Socket %d:", &n) == 1) {
			if (here())
				return vtuner;
			socket = n;
			dev = vtuner = -1;
		} else if (sscanf(line.c_str(), " Name: evo remote %d", &n) == 1)
			vtuner = n;
		else if (sscanf(line.c_str(), " Frontend_Device: %d", &n) == 1)
			dev = n;
	}
	return here() ? vtuner : -1;
}

/** the live service from the "pmt" event */
struct Service {
	bool valid = false;
	std::string channelId;
	int frontend = 0;
	std::vector<uint8_t> pmt;
	std::vector<uint16_t> caids; // of its ECM PIDs
	std::vector<evo::dvb::EcmPid> ecm;
	uint16_t pmtPid = 0, sid = 0;
};

/** the PIDs of the streams of a PMT section */
std::vector<uint16_t> streamPids(const std::vector<uint8_t> &s)
{
	std::vector<uint16_t> v;
	if (s.size() < 16)
		return v;
	size_t end = std::min<size_t>(s.size(), ((s[1] & 0x0f) << 8 | s[2]) + 3) - 4;
	for (size_t i = 12 + ((s[10] & 0x0f) << 8 | s[11]); i + 5 <= end; i += 5 + ((s[i + 3] & 0x0f) << 8 | s[i + 4]))
		v.push_back((uint16_t)((s[i + 1] & 0x1f) << 8 | s[i + 2]));
	return v;
}

/** the drivers' descrambler for what a CI+ module gives back (AES) */
class Descrambler {
public:
	~Descrambler()
	{
		for (int i = 0; i < kSlots; i++)
			stop(i);
		if (fd_ >= 0)
			::close(fd_);
	}
	/** emi: the module's usage rules, -1: none yet */
	bool set(int slot, uint16_t sid, const std::vector<uint16_t> &pids, const evo::ci::CiPlusKey &k, int emi)
	{
		if (ownDevice(slot)) {
			SlotKey x;
			x.program = sid;
			x.clear = emi == 0;
			if (!x.clear) {
				x.parity = (uint32_t)k.parity;
				std::copy(k.data.begin(), k.data.end(), x.keyIv);
			}
			return ::ioctl(slotFd_[slot], kSetSlotKey, &x) >= 0;
		}
		// not in every linux/dvb/ca.h
		struct Pid { unsigned pid; int index; };
		struct Data { unsigned index; int parity, type; unsigned length; uint8_t *data; };
		constexpr unsigned long SET_PID = _IOW('o', 135, Pid), SET_DATA = _IOW('o', 137, Data);

		if (fd_ < 0)
			fd_ = ::open("/dev/ciplus_ca0", O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (fd_ < 0)
			return false;
		bool ok = true;
		for (uint16_t p : pids) {
			Pid x{p, 0x80 | (slot ? 0x40 : 0) | 0x20}; // 0x20: on
			ok = ::ioctl(fd_, SET_PID, &x) == 0 && ok;
		}
		uint8_t b[32];
		std::copy(k.data.begin(), k.data.end(), b);
		Data key{(unsigned)slot, k.parity, 1, 16, b}, iv{(unsigned)slot, k.parity, 0, 16, b + 16};
		ok = ::ioctl(fd_, SET_DATA, &key) == 0 && ok;
		return ::ioctl(fd_, SET_DATA, &iv) == 0 && ok;
	}

	/** the module is gone: the slot's own device stops descrambling */
	void stop(int slot)
	{
		if (slot < 0 || slot >= kSlots || slotFd_[slot] < 0)
			return;
		SlotKey x;
		x.clear = 1;
		::ioctl(slotFd_[slot], kSetSlotKey, &x);
		::close(slotFd_[slot]);
		slotFd_[slot] = -1;
	}

	/** the slot has a CI+ device of its own, and it is the one to use:
	 *  hd51 and its relatives have both, there the common one is right */
	bool ownDevice(int slot)
	{
		if (slot < 0 || slot >= kSlots)
			return false;
		if (slotFd_[slot] < 0 && access("/dev/ciplus_ca0", F_OK) != 0)
			slotFd_[slot] = ::open(("/dev/ciplus" + std::to_string(slot)).c_str(), O_RDWR | O_CLOEXEC);
		return slotFd_[slot] >= 0;
	}

private:
	static constexpr int kSlots = 2;
	/** the slot device's one request (libstb-hal's descrambler.cpp) */
	struct SlotKey {
		uint32_t program = 0;
		uint32_t clear = 0;  // 1: stop descrambling
		uint32_t parity = 0; // 0 even, 1 odd
		uint32_t cipher = 2; // AES
		uint8_t keyIv[32] = {};
	};
	static constexpr unsigned long kSetSlotKey = 0;

	int fd_ = -1;
	int slotFd_[kSlots] = {-1, -1};
};

struct Slot {
	int index = 0;
	std::string dev;
	int fd = -1;
	bool present = false;
	int quiet = 0; // polls without a word since the last reset (no CAM)
	evo::ci::Stack stack;
	std::deque<std::vector<uint8_t>> out; // TPDUs waiting for POLLOUT
	int routedFrontend = -1;              // the tuner led through this slot
	bool routedRemote = false;            // … which is another box's
	std::string routedChannel;
	std::vector<uint8_t> sentPmt;         // the CA PMT the CAM has
	std::vector<uint16_t> pids;           // of the routed service
	bool haveKey = false;                 // CI+: the module's last key
	evo::ci::CiPlusKey key;
	uint16_t sid = 0;                     // of the routed service
	int emi = -1;                         // CI+: the module's usage rules
};

class CiModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "ca-ci";
		i.title = "CI-Schächte";
		i.version = "0.2";
		i.depends = {"dvb"};
		i.features = {"ci"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		settings_ = ctx.settings().load();
		if (!settings_.isObject())
			settings_ = Json::Value(Json::objectValue);
		for (int i = 0; i < 4; i++) {
			std::string d = "/dev/ci" + std::to_string(i);
			if (access(d.c_str(), F_OK) != 0)
				break;
			auto s = std::make_unique<Slot>();
			s->index = i;
			s->dev = d;
			slots_.push_back(std::move(s));
		}
		if (slots_.empty()) {
			ctx.log().info("kein CI-Schacht (/dev/ci0)");
			return false;
		}
		// inputs left on a CI by an earlier run (a crash) go back to their tuners
		for (int n = 0; n < 8; n++)
			inputBack(n);
		for (auto &sp : slots_) {
			Slot &s = *sp;
			s.stack.write = [&s](const std::vector<uint8_t> &t) { s.out.push_back(t); };
			s.stack.changed = [this] { changed_ = true; };
			s.stack.log = [this, i = s.index](const std::string &m) { ctx_->log().info("CI " + std::to_string(i) + ": " + m); };
			evo::ci::CiPlusFiles plus;
			plus.pairing = "/etc/ci_auth_slot_" + std::to_string(s.index) + ".bin"; // libstb-hal's
			s.stack.setCiPlus(plus);
			s.stack.streamKey = [this, &s](const evo::ci::CiPlusKey &k) {
				s.key = k;
				s.haveKey = true;
				if (s.routedFrontend >= 0)
					descramble(s, s.pids);
			};
			s.stack.usageRules = [this, &s](int emi) {
				// they decide whether the slot's own device gets a key
				s.emi = emi;
				if (s.haveKey && s.routedFrontend >= 0 && descrambler_.ownDevice(s.index))
					descramble(s, s.pids);
			};
			s.fd = ::open(s.dev.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
			if (s.fd < 0)
				ctx.log().warn(s.dev + " lässt sich nicht öffnen");
			else
				::ioctl(s.fd, 0); // reset: a CAM in the slot answers
		}
		pmtToken_ = ctx.events().subscribe("pmt", [this](const Json::Value &e) {
			Service s;
			s.valid = true;
			s.channelId = e.get("channelId", "").asString();
			s.frontend = e.get("frontend", e.get("tuner", 0).asInt()).asInt();
			s.pmt = unhex(e.get("section", "").asString());
			s.pmtPid = (uint16_t)e.get("pmtPid", 0).asUInt();
			s.sid = (uint16_t)e.get("sid", 0).asUInt();
			s.ecm = evo::dvb::ecmPids(s.pmt);
			for (const auto &p : s.ecm)
				if (std::find(s.caids.begin(), s.caids.end(), p.caid) == s.caids.end())
					s.caids.push_back(p.caid);
			std::lock_guard<std::mutex> l(m_);
			live_ = std::move(s);
			liveChanged_ = true;
		});
		tunedToken_ = ctx.events().subscribe("tuned", [this](const Json::Value &e) {
			if (e.get("adapter", -1).asInt() >= 0)
				return;
			std::lock_guard<std::mutex> l(m_);
			live_ = Service(); // live TV ended
			zapping_ = zapping_ && e.get("tuner", -1).asInt() >= 0; // a zap that failed: its "zap" follows; standby: none
			liveChanged_ = true;
		});
		zappingToken_ = ctx.events().subscribe("zapping", [this](const Json::Value &) {
			std::lock_guard<std::mutex> l(m_);
			zapping_ = true;
			live_ = Service(); // "pmt" brings the new one, if it plays
		});
		zapToken_ = ctx.events().subscribe("zap", [this](const Json::Value &) {
			std::lock_guard<std::mutex> l(m_);
			if (!zapping_)
				return;
			zapping_ = false;
			liveChanged_ = true;
		});
		routes(ctx.http());
		running_ = true;
		thread_ = std::thread([this] { run(); });
		ctx.log().info(std::to_string(slots_.size()) + " CI-Schacht/Schächte");
		return true;
	}

	void stop() override
	{
		running_ = false;
		if (thread_.joinable())
			thread_.join();
		if (ctx_) {
			ctx_->events().unsubscribe(pmtToken_);
			ctx_->events().unsubscribe(tunedToken_);
			ctx_->events().unsubscribe(zappingToken_);
			ctx_->events().unsubscribe(zapToken_);
		}
		for (auto &s : slots_) {
			unroute(*s);
			if (s->fd >= 0)
				::close(s->fd);
		}
		slots_.clear();
	}

private:
	std::string mode()
	{
		std::string m = settings_.get("mode", "auto").asString();
		return m == "always" || m == "off" ? m : "auto";
	}

	/* ---------------------------------------------------------- routing */

	/** does the slot's CAM take the live service (m_ held) */
	bool wants(Slot &s, const Service &v)
	{
		if (!v.valid || v.caids.empty() || !s.present || !s.stack.ready())
			return false;
		std::string md = mode();
		if (md == "off")
			return false;
		if (md == "always")
			return true;
		for (uint16_t c : s.stack.caids())
			if (std::find(v.caids.begin(), v.caids.end(), c) != v.caids.end())
				return true;
		return false;
	}

	void route(Slot &s, const Service &v)
	{
		// tunershare takes the module off a vtuner it closes: then again
		if (s.routedFrontend != v.frontend ||
		    readProc("/proc/stb/tsmux/input" + std::to_string(v.frontend)) != "CI" + std::to_string(s.index)) {
			unroute(s);
			if (!frontendThere(v.frontend))
				return;
			int vt = vtunerOf(v.frontend);
			std::string from = vt >= 0 ? "VTUNER" + std::to_string(vt) : std::string(1, (char)('A' + v.frontend));
			bool ok = writeProc("/proc/stb/tsmux/ci" + std::to_string(s.index) + "_input", from) &&
				  writeProc("/proc/stb/tsmux/input" + std::to_string(v.frontend), "CI" + std::to_string(s.index));
			if (!ok)
				ctx_->log().warn("CI " + std::to_string(s.index) + ": /proc/stb/tsmux lässt sich nicht setzen");
			s.routedFrontend = v.frontend;
			s.routedRemote = vt >= 0;
		}
		// each time: a retune of the same tuner forgets them
		if (s.routedRemote)
			needPids(v.frontend, s.stack.caids(), v.ecm);
		evo::dvb::CaPmtParams p;
		p.listManagement = evo::dvb::CAPMT_ONLY;
		p.cmdId = 0x01; // ok_descrambling
		p.pmtPid = v.pmtPid;
		p.ci = true;
		auto apdu = evo::dvb::buildCaPmt(v.pmt, p);
		if (!apdu.empty() && apdu != s.sentPmt) {
			s.stack.sendCaPmt(apdu);
			s.sentPmt = apdu;
			s.pids = streamPids(v.pmt);
			s.sid = v.sid;
			// the module keeps its key over a change of the service
			if (s.haveKey)
				descramble(s, s.pids);
		}
		if (s.routedChannel != v.channelId) {
			s.routedChannel = v.channelId;
			ctx_->log().info("CI " + std::to_string(s.index) + ": entschlüsselt " + v.channelId);
			changed_ = true;
		}
	}

	/** CI+: the module's key (and the service's PIDs) to the descrambler */
	void descramble(Slot &s, const std::vector<uint16_t> &pids)
	{
		if (!descrambler_.set(s.index, s.sid, pids, s.key, s.emi))
			ctx_->log().warn("CI " + std::to_string(s.index) + ": " + (descrambler_.ownDevice(s.index) ? "/dev/ciplus" + std::to_string(s.index) : "/dev/ciplus_ca0") + " nimmt den Schlüssel nicht");
	}

	/** the module is gone or starts anew */
	void forgetKey(Slot &s)
	{
		s.haveKey = false;
		s.emi = -1;
		descrambler_.stop(s.index);
	}

	/** event "ci-pids", published by run() without m_ */
	void needPids(int frontend, const std::vector<uint16_t> &caids, const std::vector<evo::dvb::EcmPid> &ecm)
	{
		Json::Value e;
		e["frontend"] = frontend;
		e["caids"] = e["ecm"] = Json::Value(Json::arrayValue);
		for (uint16_t c : caids)
			e["caids"].append(c);
		for (const auto &p : ecm)
			if (std::find(caids.begin(), caids.end(), p.caid) != caids.end())
				e["ecm"].append(p.pid);
		pidEvents_.push_back(e);
	}

	void unroute(Slot &s)
	{
		if (s.routedFrontend < 0)
			return;
		inputBack(s.routedFrontend);
		if (s.routedRemote)
			needPids(s.routedFrontend, {}, {});
		s.routedRemote = false;
		s.routedFrontend = -1;
		s.routedChannel.clear();
		s.sentPmt.clear();
		changed_ = true;
	}

	/** the live service to the slot whose CAM takes it, the others free (m_ held) */
	void assign()
	{
		Slot *pick = nullptr;
		for (auto &sp : slots_)
			if (!pick && wants(*sp, live_))
				pick = sp.get();
		for (auto &sp : slots_) {
			if (sp.get() == pick)
				route(*sp, live_);
			else
				unroute(*sp);
		}
	}

	/* ----------------------------------------------------------- thread */

	void run()
	{
		auto lastPoll = std::chrono::steady_clock::now();
		while (running_) {
			std::vector<struct pollfd> p;
			{
				std::lock_guard<std::mutex> l(m_);
				for (auto &s : slots_)
					p.push_back({s->fd, (short)(s->fd >= 0 ? POLLIN | POLLPRI | (s->out.empty() ? 0 : POLLOUT) : 0), 0});
			}
			int r = ::poll(p.data(), p.size(), 100);
			{
				std::lock_guard<std::mutex> l(m_);
				for (size_t i = 0; i < slots_.size(); i++) {
					Slot &s = *slots_[i];
					if (s.fd < 0)
						continue;
					short ev = r > 0 ? p[i].revents : 0;
					if (ev & POLLPRI) {
						// a module came or went: reset and listen again
						::ioctl(s.fd, 0);
						s.quiet = 0;
						s.out.clear();
						if (s.present) {
							s.present = false;
							unroute(s);
							s.stack.reset();
							forgetKey(s);
							s.out.clear(); // nothing goes to an empty slot
							changed_ = true;
							ctx_->log().info("CI " + std::to_string(s.index) + ": Modul gezogen");
						}
						continue;
					}
					if (ev & POLLIN) {
						uint8_t b[4096];
						ssize_t n = ::read(s.fd, b, sizeof b);
						if (n > 0) {
							s.quiet = 0;
							if (!s.present) {
								s.present = true;
								changed_ = true;
								ctx_->log().info("CI " + std::to_string(s.index) + ": Modul gesteckt");
								s.stack.reset();
								// the date-time resource: the box's local offset, as libstb-hal
								time_t now = time(nullptr);
								struct tm lt;
								localtime_r(&now, &lt);
								s.stack.setTime((int64_t)now, (int)(lt.tm_gmtoff / 60));
							}
							s.stack.receive(b, (size_t)n);
						}
					}
					if ((ev & POLLOUT) && !s.out.empty()) {
						const auto &t = s.out.front();
						ssize_t n = ::write(s.fd, t.data(), t.size());
						if (n == (ssize_t)t.size())
							s.out.pop_front();
					}
					if (!s.present && ++s.quiet > 300) {
						// half a minute without a word: reset and see whether a
						// module answers (one put in without POLLPRI)
						s.quiet = 0;
						::ioctl(s.fd, 0);
					}
				}
				auto now = std::chrono::steady_clock::now();
				if (now - lastPoll >= std::chrono::milliseconds(100)) {
					lastPoll = now;
					for (auto &s : slots_)
						if (s->present)
							s->stack.poll();
				}
				// the CAM became ready, or the live service changed
				bool readyNow = false;
				for (auto &s : slots_)
					readyNow = readyNow || (s->present && s->stack.ready());
				if (!zapping_ && (liveChanged_ || changed_ || readyNow != wasReady_)) {
					liveChanged_ = false;
					wasReady_ = readyNow;
					assign();
				}
			}
			std::vector<Json::Value> pids;
			{
				std::lock_guard<std::mutex> l(m_);
				pids.swap(pidEvents_);
			}
			for (const auto &e : pids)
				ctx_->events().publish("ci-pids", e);
			if (changed_.exchange(false)) {
				Json::Value e;
				e["slots"] = slotsJson();
				ctx_->events().publish("ci", e);
			}
		}
	}

	/* ----------------------------------------------------------- routes */

	Json::Value slotsJson()
	{
		std::lock_guard<std::mutex> l(m_);
		Json::Value a(Json::arrayValue);
		for (const auto &sp : slots_) {
			const Slot &s = *sp;
			Json::Value j;
			j["slot"] = s.index;
			j["present"] = s.present;
			j["ready"] = s.present && s.stack.ready();
			if (s.present && !s.stack.name().empty())
				j["name"] = s.stack.name();
			if (s.present) {
				Json::Value c(Json::arrayValue);
				for (uint16_t x : s.stack.caids())
					c.append(hex4(x));
				if (c.size())
					j["caids"] = c;
			}
			if (!s.routedChannel.empty())
				j["routed"] = s.routedChannel;
			if (s.present && s.stack.mmi() != evo::ci::Stack::Mmi::None)
				j["mmi"] = mmiJson(s.stack);
			a.append(j);
		}
		return a;
	}

	static Json::Value mmiJson(const evo::ci::Stack &st)
	{
		Json::Value m;
		if (st.mmi() == evo::ci::Stack::Mmi::Enquiry) {
			auto q = st.enquiry();
			m["type"] = "enquiry";
			m["text"] = q.text;
			m["blind"] = q.blind;
			m["length"] = q.length;
			return m;
		}
		auto mn = st.menu();
		m["type"] = mn.list ? "list" : "menu";
		m["title"] = mn.title;
		m["subtitle"] = mn.subtitle;
		m["bottom"] = mn.bottom;
		m["items"] = Json::arrayValue;
		for (const auto &it : mn.items)
			m["items"].append(it);
		return m;
	}

	/** runs `fn` on a slot with a CAM (m_ held), then the slots */
	Response withSlot(const Request &r, const std::function<void(Slot &)> &fn)
	{
		int i = atoi(r.params.at("slot").c_str());
		{
			std::lock_guard<std::mutex> l(m_);
			if (i < 0 || i >= (int)slots_.size())
				return Response::error(404, "no-such-slot", "Unbekannter CI-Schacht");
			Slot &s = *slots_[i];
			if (!s.present || !s.stack.ready())
				return Response::error(409, "no-cam", "Kein bereites Modul im Schacht");
			fn(s);
		}
		changed_ = true;
		return Response::json(slotsJson());
	}

	void routes(evo::Router &http)
	{
		http.add("GET", "/ca/ci", [this](const Request &) { return Response::json(slotsJson()); });
		http.add("POST", "/ca/ci/{slot}/menu", [this](const Request &r) { return withSlot(r, [](Slot &s) { s.stack.enterMenu(); }); });
		http.add("POST", "/ca/ci/{slot}/answer", [this](const Request &r) {
			int choice = r.body.get("choice", 0).asInt();
			return withSlot(r, [choice](Slot &s) { s.stack.answerMenu(choice); });
		});
		http.add("POST", "/ca/ci/{slot}/enquiry", [this](const Request &r) {
			std::string text = r.body.get("text", "").asString();
			bool cancel = r.body.get("cancel", false).asBool();
			return withSlot(r, [text, cancel](Slot &s) { s.stack.answerEnquiry(text, cancel); });
		});
		http.add("POST", "/ca/ci/{slot}/close", [this](const Request &r) { return withSlot(r, [](Slot &s) { s.stack.closeMmi(); }); });
		http.add("POST", "/ca/ci/{slot}/reset", [this](const Request &r) {
			int i = atoi(r.params.at("slot").c_str());
			{
				std::lock_guard<std::mutex> l(m_);
				if (i < 0 || i >= (int)slots_.size())
					return Response::error(404, "no-such-slot", "Unbekannter CI-Schacht");
				Slot &s = *slots_[i];
				unroute(s);
				s.stack.reset();
				forgetKey(s);
				s.out.clear();
				s.present = false;
				s.quiet = 0;
				if (s.fd >= 0)
					::ioctl(s.fd, 0);
			}
			changed_ = true;
			return Response::json(slotsJson());
		});
		http.add("GET", "/settings/ci", [this](const Request &) { return Response::json(settingsJson()); });
		http.add("PUT", "/settings/ci", [this](const Request &r) {
			std::string m = r.body.get("mode", "").asString();
			if (!m.empty()) {
				if (m != "auto" && m != "always" && m != "off")
					return Response::error(400, "bad-mode", "mode: auto, always oder off");
				std::lock_guard<std::mutex> l(m_);
				settings_["mode"] = m;
				ctx_->settings().save(settings_);
				liveChanged_ = true; // routed again by the new rule
			}
			return Response::json(settingsJson());
		});
	}

	Json::Value settingsJson()
	{
		std::lock_guard<std::mutex> l(m_);
		Json::Value j;
		j["mode"] = mode();
		return j;
	}

	evo::Context *ctx_ = nullptr;
	evo::Events::Token pmtToken_ = 0, tunedToken_ = 0, zappingToken_ = 0, zapToken_ = 0;
	std::mutex m_;
	Json::Value settings_;
	std::vector<std::unique_ptr<Slot>> slots_;
	Service live_;
	Descrambler descrambler_;
	bool zapping_ = false; // the inputs are left alone
	bool liveChanged_ = false, wasReady_ = false;
	std::vector<Json::Value> pidEvents_; // "ci-pids" to publish
	std::atomic<bool> changed_{false};
	std::atomic<bool> running_{false};
	std::thread thread_;
};

} // namespace

EVO_MODULE(CiModule)
