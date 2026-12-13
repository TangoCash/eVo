// The ca-softcam module: hands the live service to a softcam (OSCam, NCam,
// …) over DVBAPI, the way enigma2's lib/dvb/cahandler.cpp does it.
//
// From the dvb module's "pmt" event it builds the CA PMT (lib/capmt) and
// sends it over /tmp/camd.socket (OSCam pmt_mode 4, as for neutrino) on
// one connection kept open: protocol v3 (CLIENT_INFO → SERVER_INFO, then
// 0xa5 + message id before each CA PMT) with OSCam and its kin, the plain
// APDU with others. The same CA PMT is not sent twice; a new PMT version
// goes out as LIST_UPDATE (a filter on the PMT PID of its own), another
// service as LIST_ONLY. When live TV ends (standby: "tuned" without
// adapter) the service goes out once more with ca_pmt_cmd_id not_selected
// and OSCam stops descrambling it; the connection stays (OSCam mixes up
// the buffers of its v3 connections when clients come and go). When the
// softcam goes away (restart) it is connected again and the service sent
// anew.
//
// OSCam with a hardware boxtype (dreambox) writes the control words to the
// ca device itself and reports nothing over the socket; what it
// descrambles with comes from /tmp/ecm.info, as enigma2's infobar reads
// it (ECM_INFO over the socket is taken when a softcam sends it). Event
// "ca" {channelId, ca: {caids, via, state, ecm}} on each change.
//
// Keys over the socket: for what OSCam does not write to the ca device
// itself — CSA-ALT with extended_cw_api = 1 — it sends a socket client
// CA_SET_DESCR_MODE (algorithm), CA_SET_DESCR / CA_SET_DESCR_DATA (keys)
// and CA_SET_PID, each with the message id of the CA PMT it belongs to.
// They go to that service's ca device (/dev/dvb/adapter<a>/ca<demux>, the
// ca mask of its CA PMT) as the same ioctls, as a local CA client does; the
// dmxcsa kernel module takes CSA-ALT services from them (it descrambles in
// software and feeds the decoder through a shadow demux). OSCam sends no
// CA_SET_PID then: the service's stream PIDs are linked to the
// descrambler index here. A ca device opens only once (EBUSY): evo holds it
// only while such a service runs, and before the next CA PMT goes out its
// PIDs are unlinked and the device closed, so OSCam can write the keys of a
// plain CSA service itself again.
//
// Recordings and picture in picture: event "ca-service" {id, active,
// adapter, demux, pmtPid, sid, …, section} (modules recordings, pip) adds a
// service on a demux of its own as LIST_ADD and ends it with not_selected.
// While such services run, a new live service goes out as LIST_ADD too
// (LIST_ONLY would make OSCam drop them) after the old one is deselected.
//
// The softcams themselves: /var/bin/<id> (oscam, ncam, doscam, osmod),
// started and stopped through /etc/init.d/camd as neutrino does; the
// active one has the flag /var/etc/.<id> (started at boot).
//
// API: GET /ca/status, GET /ca/softcams, POST /ca/softcams/{id}/{action}
// (start, stop, restart, activate).
#include "module.h"

#include "capmt.h"
#include "psi.h"
#include "demux.h"

#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <map>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <set>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

namespace {

using evo::Request;
using evo::Response;
using Clock = std::chrono::steady_clock;

const char *kSocket = "/tmp/camd.socket";
const char *kEcmInfo = "/tmp/ecm.info";
const char *kCamd = "/etc/init.d/camd";
const char *kFlagDir = "/var/etc";

struct CamDef {
	const char *id, *name;
	bool v3; // speaks DVBAPI protocol v3
};
const CamDef kCams[] = {
	{"oscam", "OSCam", true},
	{"ncam", "NCam", true},
	{"doscam", "DOSCam", true},
	{"osmod", "OSmod", true},
};

std::string hex4(unsigned v)
{
	char b[8];
	snprintf(b, sizeof b, "0x%04X", v & 0xffff);
	return b;
}

bool exists(const std::string &p)
{
	return access(p.c_str(), F_OK) == 0;
}

std::string camBinary(const std::string &id)
{
	for (const char *dir : {"/var/bin/", "/usr/bin/"})
		if (access((dir + id).c_str(), X_OK) == 0)
			return dir + id;
	return "";
}

/** pid of a process of that name (/proc/<pid>/comm), 0 when none */
int processPid(const std::string &name)
{
	DIR *d = opendir("/proc");
	if (!d)
		return false;
	bool found = false;
	int pid = 0;
	while (dirent *e = readdir(d)) {
		if (e->d_name[0] < '0' || e->d_name[0] > '9')
			continue;
		char b[64] = "";
		std::string p = std::string("/proc/") + e->d_name + "/comm";
		if (FILE *f = fopen(p.c_str(), "r")) {
			if (fgets(b, sizeof b, f)) {
				std::string c(b);
				while (!c.empty() && c.back() == '\n')
					c.pop_back();
				found = c == name;
			}
			fclose(f);
		}
		if (found) {
			pid = atoi(e->d_name);
			break;
		}
	}
	closedir(d);
	return pid;
}

bool processRunning(const std::string &name)
{
	return processPid(name) > 0;
}

// the softcam process that has had a v3 handshake (see connectCam)
const char *kV3Mark = "/tmp/evo-softcam.v3";

std::string readFile(const std::string &path, size_t max = 64 * 1024)
{
	std::string s;
	if (FILE *f = fopen(path.c_str(), "r")) {
		char b[4096];
		size_t n;
		while (s.size() < max && (n = fread(b, 1, sizeof b, f)) > 0)
			s.append(b, n);
		fclose(f);
	}
	return s;
}

std::string run(const std::string &cmd)
{
	std::string out;
	if (FILE *p = popen(cmd.c_str(), "r")) {
		char b[512];
		while (fgets(b, sizeof b, p))
			out += b;
		pclose(p);
	}
	return out;
}

/** "Key:  value" from `-V` style output */
std::string field(const std::string &text, const std::string &key)
{
	size_t p = text.find(key + ":");
	if (p == std::string::npos)
		return "";
	p += key.size() + 1;
	size_t e = text.find('\n', p);
	std::string v = text.substr(p, e == std::string::npos ? std::string::npos : e - p);
	v.erase(0, v.find_first_not_of(" \t"));
	while (!v.empty() && (v.back() == ' ' || v.back() == '\r'))
		v.pop_back();
	return v;
}

/** the box's first IPv4 address that is not loopback */
std::string lanAddress()
{
	struct ifaddrs *list = nullptr;
	std::string ip;
	if (getifaddrs(&list) != 0)
		return ip;
	for (auto *i = list; i && ip.empty(); i = i->ifa_next) {
		if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET)
			continue;
		char b[INET_ADDRSTRLEN];
		auto *a = (struct sockaddr_in *)i->ifa_addr;
		inet_ntop(AF_INET, &a->sin_addr, b, sizeof b);
		if (strncmp(b, "127.", 4) != 0)
			ip = b;
	}
	freeifaddrs(list);
	return ip;
}

std::vector<uint8_t> unhex(const std::string &h)
{
	std::vector<uint8_t> v;
	for (size_t i = 0; i + 1 < h.size(); i += 2)
		v.push_back((uint8_t)strtoul(h.substr(i, 2).c_str(), nullptr, 16));
	return v;
}

/** the live service as the dvb module reported it */
struct Service {
	bool valid = false;
	std::string channelId, name;
	int adapter = -1, demux = 0;
	uint16_t pmtPid = 0, sid = 0, onid = 0, tsid = 0;
	uint32_t ns = 0;
	std::vector<uint8_t> pmt;
	std::vector<evo::dvb::EcmPid> ecm;
};

class SoftcamModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "ca-softcam";
		i.title = "Softcams (DVBAPI)";
		i.version = "0.1";
		i.depends = {"dvb"};
		i.features = {"softcam"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		tokens_[0] = ctx.events().subscribe("pmt", [this](const Json::Value &e) {
			Service s = serviceOf(e);
			std::lock_guard<std::mutex> l(m_);
			target_ = std::move(s);
			targetGen_++;
			zapGen_++;
			cv_.notify_all();
		});
		// recordings, picture in picture: services on demuxes of their own
		tokens_[2] = ctx.events().subscribe("ca-service", [this](const Json::Value &e) {
			std::string id = e.get("id", "").asString();
			if (id.empty())
				return;
			std::lock_guard<std::mutex> l(m_);
			if (e.get("active", false).asBool())
				extraTarget_[id] = serviceOf(e);
			else
				extraTarget_.erase(id);
			targetGen_++;
			cv_.notify_all();
		});
		// "tuned" without an adapter: live TV ended (standby, no signal)
		tokens_[1] = ctx.events().subscribe("tuned", [this](const Json::Value &e) {
			if (e.get("adapter", -1).asInt() >= 0)
				return;
			std::lock_guard<std::mutex> l(m_);
			target_ = Service();
			targetGen_++;
			cv_.notify_all();
		});
		routes(ctx.http());
		running_ = true;
		worker_ = std::thread([this] { loop(); });
		return true;
	}

	void stop() override
	{
		{
			std::lock_guard<std::mutex> l(m_);
			running_ = false;
			cv_.notify_all();
		}
		if (worker_.joinable())
			worker_.join();
		for (auto t : tokens_)
			ctx_->events().unsubscribe(t);
		deselect(); // OSCam stops it while the connection is still there
		disconnect();
		ctx_ = nullptr;
	}

private:
	static Service serviceOf(const Json::Value &e)
	{
		Service s;
		s.valid = true;
		s.channelId = e.get("channelId", "").asString();
		s.name = e.get("name", "").asString();
		s.adapter = e.get("adapter", 0).asInt();
		s.demux = e.get("demux", 0).asInt();
		s.pmtPid = (uint16_t)e.get("pmtPid", 0).asUInt();
		s.sid = (uint16_t)e.get("sid", 0).asUInt();
		s.onid = (uint16_t)e.get("onid", 0).asUInt();
		s.tsid = (uint16_t)e.get("tsid", 0).asUInt();
		s.ns = evo::dvb::dvbNamespace(e.get("sat", true).asBool(), e.get("cable", false).asBool(), e.get("orbitalPosition", 0).asInt());
		s.pmt = unhex(e.get("section", "").asString());
		s.ecm = evo::dvb::ecmPids(s.pmt);
		return s;
	}

	struct Extra {
		Service s;
		bool sent = false;
		uint32_t msgid = 0;
	};

	evo::dvb::CaPmtParams paramsOf(const Service &s, uint8_t listManagement, uint8_t cmdId = 0x01)
	{
		evo::dvb::CaPmtParams p;
		p.listManagement = listManagement;
		p.cmdId = cmdId;
		p.adapter = s.adapter;
		p.demux = s.demux;
		p.pmtPid = s.pmtPid;
		p.dvbNamespace = s.ns;
		p.tsid = s.tsid;
		p.onid = s.onid;
		return p;
	}

	/** the same program for OSCam: it tells programs apart by these
	 *  only, a second CA PMT for one counts as its update */
	static bool sameProgram(const Service &a, const Service &b)
	{
		return a.adapter == b.adapter && a.demux == b.demux && a.pmtPid == b.pmtPid && a.sid == b.sid && a.tsid == b.tsid &&
		       a.onid == b.onid && a.ns == b.ns;
	}

	/** the recordings' services: removed ones deselected, new ones added.
	 *  Picture in picture and a recording of the same channel on the same
	 *  tuner share one demux: they share the CA PMT (and its msgid), which
	 *  ends with the last of them */
	void syncExtras(std::map<std::string, Extra> &extras, uint32_t &msgid)
	{
		std::map<std::string, Service> want;
		{
			std::lock_guard<std::mutex> l(m_);
			want = extraTarget_;
		}
		for (auto it = extras.begin(); it != extras.end();) {
			if (want.count(it->first)) {
				++it;
				continue;
			}
			// another one that stays has its CA PMT: nothing ends
			bool shared = false;
			for (const auto &x : extras)
				shared |= x.first != it->first && want.count(x.first) && x.second.sent && it->second.sent &&
					  x.second.msgid == it->second.msgid;
			if (shared) {
				it = extras.erase(it);
				continue;
			}
			if (it->second.sent)
				releaseCa(it->second.msgid);
			if (it->second.sent && fd_ >= 0) {
				auto apdu = evo::dvb::buildCaPmt(it->second.s.pmt, paramsOf(it->second.s, evo::dvb::CAPMT_UPDATE, 0x04));
				if (!apdu.empty() && send(proto_ >= 3 ? evo::dvb::dvbapiFrame(it->second.msgid, apdu) : apdu))
					ctx_->log().info("CA PMT (Ende, zusätzlich) " + it->second.s.name);
			}
			it = extras.erase(it);
		}
		for (auto &w : want)
			if (!extras.count(w.first))
				extras[w.first].s = w.second;
		if (fd_ < 0)
			return;
		for (auto &x : extras) {
			if (x.second.sent)
				continue;
			const Extra *same = nullptr;
			for (const auto &y : extras)
				if (!same && y.second.sent && sameProgram(y.second.s, x.second.s))
					same = &y.second;
			if (same) {
				x.second.msgid = same->msgid;
				x.second.sent = true;
				ctx_->log().info("CA PMT (zusätzlich) " + x.second.s.name + ": wie " + same->s.name);
				continue;
			}
			auto apdu = evo::dvb::buildCaPmt(x.second.s.pmt, paramsOf(x.second.s, evo::dvb::CAPMT_ADD));
			x.second.msgid = ++msgid;
			if (apdu.empty() || send(proto_ >= 3 ? evo::dvb::dvbapiFrame(x.second.msgid, apdu) : apdu)) {
				x.second.sent = true;
				if (!apdu.empty())
					ctx_->log().info("CA PMT (zusätzlich) " + x.second.s.name + " demux " + std::to_string(x.second.s.demux) + " an " + server_);
			}
		}
	}

	static bool anySent(const std::map<std::string, Extra> &extras)
	{
		for (const auto &x : extras)
			if (x.second.sent)
				return true;
		return false;
	}

	/* ------------------------------------------------------- the worker */

	void loop()
	{
		uint64_t gen = 0;
		Service cur;
		std::vector<uint8_t> sentPmt; // what the softcam has
		Clock::time_point retryAt{}, sentAt{}, ecmCheckAt{};
		time_t sentWall = 0;
		uint32_t msgid = 0;
		std::map<std::string, Extra> extras; // recordings
		bool extrasChanged = false;
		uint64_t zap = 0;

		while (running_) {
			{
				std::unique_lock<std::mutex> l(m_);
				if (targetGen_ != gen) {
					gen = targetGen_;
					extrasChanged = true;
					bool sameService = cur.valid && target_.valid && cur.channelId == target_.channelId;
					// a zap to the channel that runs: the decoders started
					// again, the softcam has to start over as well (OSCam
					// takes a CA PMT for a running program as an update and
					// sends neither mode nor keys again; with dmxcsa the
					// restarted decoders then get scrambled packets)
					bool rezap = sameService && zap != zapGen_;
					zap = zapGen_;
					cur = target_;
					if (!sameService || rezap) {
						pmtWatch_.close();
						sentPmt.clear();
						if ((anySent(extras) || rezap) && sent_.valid) {
							// ended first: LIST_ADD (or a fresh program) follows
							l.unlock();
							deselect();
							l.lock();
						}
						if (cur.valid && !cur.ecm.empty())
							setStatus(cur, "waiting", {});
						else
							setStatus(cur, "", {});
					}
					if (!cur.valid) {
						// live TV ended: the softcam stops descrambling; the
						// connection stays (OSCam mixes up the buffers of
						// its v3 connections when clients come and go)
						l.unlock();
						deselect();
						continue;
					}
					if (cur.valid && !pmtWatch_.isOpen() && cur.pmtPid) {
						if (pmtWatch_.open(cur.adapter, cur.demux))
							pmtWatch_.section(cur.pmtPid, 0x02, cur.sid, false, true);
					}
				}
			}
			auto now = Clock::now();

			// recordings' services (after a reconnect: all again)
			bool extrasPending = false;
			for (const auto &x : extras)
				extrasPending |= !x.second.sent;
			if (extrasChanged || (extrasPending && fd_ >= 0)) {
				extrasChanged = false;
				if (fd_ < 0 && !extras.empty() && now >= retryAt && !cur.valid) {
					if (!connectCam(connectAttempt_++))
						retryAt = Clock::now() + std::chrono::seconds(1);
				}
				syncExtras(extras, msgid);
			}

			// (re)connect and send what the softcam does not have yet
			if (cur.valid && sentPmt != cur.pmt && now >= retryAt) {
				if (fd_ < 0 && !connectCam(connectAttempt_++)) {
					retryAt = Clock::now() + std::chrono::seconds(1);
					if (!cur.ecm.empty())
						setStatus(cur, "failed", {});
				} else if (fd_ >= 0) {
					bool update = !sentPmt.empty();
					evo::dvb::CaPmtParams p;
					// LIST_ONLY would end the recordings' services
					p.listManagement = update ? evo::dvb::CAPMT_UPDATE : anySent(extras) ? evo::dvb::CAPMT_ADD : evo::dvb::CAPMT_ONLY;
					p.adapter = cur.adapter;
					p.demux = cur.demux;
					p.pmtPid = cur.pmtPid;
					p.dvbNamespace = cur.ns;
					p.tsid = cur.tsid;
					p.onid = cur.onid;
					auto apdu = evo::dvb::buildCaPmt(cur.pmt, p);
					if (!update) {
						if (sent_.valid)
							releaseCa(sentMsgid_);
						msgid++;
					}
					if (apdu.empty())
						sentPmt = cur.pmt; // no PMT: nothing to hand over
					else if (send(proto_ >= 3 ? evo::dvb::dvbapiFrame(msgid, apdu) : apdu)) {
						sentPmt = cur.pmt;
						sent_ = cur;
						sentMsgid_ = msgid;
						sentAt = now;
						sentWall = time(nullptr);
						if (!update && !cur.ecm.empty())
							setStatus(cur, "waiting", {});
						ctx_->log().info(std::string(update ? "CA PMT (Update) " : "CA PMT ") + cur.name + " an " + server_ + ", " +
								 std::to_string(cur.ecm.size()) + " ECM-PIDs");
					} else {
						disconnect();
						retryAt = now + std::chrono::seconds(1);
					}
				}
			}

			// wait for the socket, the PMT filter or a change
			struct pollfd pf[2];
			int n = 0, sockAt = -1, pmtAt = -1;
			if (fd_ >= 0) {
				pf[n] = {fd_, POLLIN, 0};
				sockAt = n++;
			}
			if (pmtWatch_.isOpen()) {
				pf[n] = {pmtWatch_.fd(), POLLIN, 0};
				pmtAt = n++;
			}
			int r = n ? ::poll(pf, n, 250) : 0;
			if (!n) {
				std::unique_lock<std::mutex> l(m_);
				cv_.wait_for(l, std::chrono::milliseconds(250), [&] { return targetGen_ != gen || !running_; });
			}
			if (r > 0 && sockAt >= 0 && pf[sockAt].revents) {
				if (!readCam(cur, extras)) {
					ctx_->log().warn("Softcam-Verbindung beendet (" + server_ + ")");
					disconnect();
					sentPmt.clear(); // the softcam forgot the service: send again
					sent_ = Service();
					for (auto &x : extras)
						x.second.sent = false;
					retryAt = Clock::now() + std::chrono::seconds(2);
				}
			}
			if (r > 0 && pmtAt >= 0 && (pf[pmtAt].revents & POLLIN)) {
				auto sec = pmtWatch_.readSection(0);
				int v = evo::dvb::pmtVersion(sec);
				if (v >= 0 && v != evo::dvb::pmtVersion(cur.pmt)) {
					ctx_->log().info("PMT-Version " + std::to_string(v) + " für " + cur.name);
					cur.pmt = sec;
					cur.ecm = evo::dvb::ecmPids(sec);
					std::lock_guard<std::mutex> l(m_);
					if (target_.channelId == cur.channelId)
						target_.pmt = cur.pmt, target_.ecm = cur.ecm;
				}
			}

			// what descrambles: /tmp/ecm.info, once a second
			now = Clock::now();
			if (cur.valid && !cur.ecm.empty() && now >= ecmCheckAt) {
				ecmCheckAt = now + std::chrono::seconds(1);
				checkEcmInfo(cur, sentWall, sentAt);
			}
		}
		pmtWatch_.close();
	}

	/* ----------------------------------------------------- the softcam */

	/** connects to /tmp/camd.socket; v3 handshake with OSCam and its kin */
	bool connectCam(unsigned attempt)
	{
		if (!exists(kSocket))
			return false;
		int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
		if (fd < 0)
			return false;
		struct sockaddr_un a = {};
		a.sun_family = AF_UNIX;
		strncpy(a.sun_path, kSocket, sizeof a.sun_path - 1);
		if (::connect(fd, (struct sockaddr *)&a, sizeof a) < 0) {
			::close(fd);
			return false;
		}
		const CamDef *cam = runningCam();
		std::string name = cam ? cam->name : "Softcam";
		int proto = 0;
		if (cam && cam->v3) {
			// OSCam keeps the protocol version per poll slot and mixes up the
			// read buffers of its v3 connections when clients come and go:
			// after a reconnect the first CLIENT_INFOs may be read framed
			// wrongly ("malformed (no start)", unknown commands). Each try
			// on a fresh connection, 300 ms after connect (so that the
			// accept finds nothing to read yet), plain and framed by turns,
			// 1.5 s for the answer; the worker tries again a second later.
			// Once a v3 client was there, OSCam reads every new connection as
			// v3 (a global it resets too late): with the same OSCam process
			// as at our last handshake (/tmp/evo-softcam.v3, survives a
			// restart of evod) the framed CLIENT_INFO goes first.
			usleep(300 * 1000);
			int camPid = processPid(cam->id);
			bool v3First = camPid > 0 && atoi(readFile(kV3Mark).c_str()) == camPid;
			auto ci = evo::dvb::dvbapiClientInfo("evo");
			auto out = (attempt % 2 == 0) == v3First ? evo::dvb::dvbapiFrame(0, ci) : ci;
			std::vector<uint8_t> buf;
			evo::dvb::DvbapiMessage m;
			int used = 0;
			bool ok = ::write(fd, out.data(), out.size()) == (ssize_t)out.size();
			auto t0 = Clock::now();
			while (ok && used == 0 && running_ && Clock::now() - t0 < std::chrono::milliseconds(1500)) {
				struct pollfd p = {fd, POLLIN, 0};
				if (::poll(&p, 1, 100) <= 0)
					continue;
				uint8_t b[512];
				ssize_t k = ::read(fd, b, sizeof b);
				if (k <= 0)
					break;
				buf.insert(buf.end(), b, b + k);
				used = evo::dvb::parseDvbapiMessage(buf.data(), buf.size(), m);
			}
			if (used <= 0 || m.opcode != evo::dvb::DVBAPI_SERVER_INFO) {
				if (attempt % 10 == 1) // not on every try
					ctx_->log().warn("Softcam: keine Antwort auf CLIENT_INFO (Versuch " + std::to_string(attempt + 1) + ")");
				::close(fd);
				return false;
			}
			proto = m.protocol;
			name = m.name;
			if (FILE *f = fopen(kV3Mark, "w")) {
				fprintf(f, "%d\n", camPid);
				fclose(f);
			}
			buf.erase(buf.begin(), buf.begin() + used);
			rbuf_ = buf;
		}
		{
			std::lock_guard<std::mutex> l(cm_);
			fd_ = fd;
			proto_ = proto;
			server_ = name;
			via_ = name.substr(0, name.find(' '));
		}
		connectAttempt_ = 0;
		ctx_->log().info("verbunden mit " + name + (proto ? " (DVBAPI v" + std::to_string(proto) + ")" : ""));
		return true;
	}

	/** CA PMT with ca_pmt_cmd_id not_selected for what the softcam has:
	 *  OSCam stops descrambling it */
	void deselect()
	{
		if (sent_.valid)
			releaseCa(sentMsgid_);
		if (!sent_.valid || fd_ < 0) {
			sent_ = Service();
			return;
		}
		evo::dvb::CaPmtParams p;
		p.listManagement = evo::dvb::CAPMT_UPDATE;
		p.cmdId = 0x04;
		p.adapter = sent_.adapter;
		p.demux = sent_.demux;
		p.pmtPid = sent_.pmtPid;
		p.dvbNamespace = sent_.ns;
		p.tsid = sent_.tsid;
		p.onid = sent_.onid;
		auto apdu = evo::dvb::buildCaPmt(sent_.pmt, p);
		if (!apdu.empty() && send(proto_ >= 3 ? evo::dvb::dvbapiFrame(sentMsgid_, apdu) : apdu))
			ctx_->log().info("CA PMT (Ende) " + sent_.name);
		sent_ = Service();
	}

	void disconnect()
	{
		std::lock_guard<std::mutex> l(cm_);
		if (fd_ >= 0)
			::close(fd_);
		fd_ = -1;
		proto_ = 0;
		rbuf_.clear();
		closeCaDevices();
	}

	/* ------------------------------------------ keys to the ca device */

	static uint32_t be32(const std::vector<uint8_t> &p, size_t i)
	{
		return (uint32_t)p[i] << 24 | (uint32_t)p[i + 1] << 16 | (uint32_t)p[i + 2] << 8 | p[i + 3];
	}

	/** /dev/dvb/adapter<a>/ca<n>, kept open while the connection lasts */
	int caDevice(int adapter, int n)
	{
		int key = adapter * 64 + n;
		auto it = caFds_.find(key);
		if (it != caFds_.end())
			return it->second;
		std::string path = "/dev/dvb/adapter" + std::to_string(adapter) + "/ca" + std::to_string(n);
		int fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
		if (fd < 0)
			ctx_->log().warn(path + ": " + strerror(errno));
		else
			ctx_->log().info("Schlüssel vom Softcam an " + path);
		caFds_[key] = fd;
		return fd;
	}

	/** the service's stream PIDs to descrambler `index`: OSCam sends no
	 *  CA_SET_PID when it hands the keys to the client, the client links
	 *  them (once per service and index; again when the PMT changes) */
	void linkPids(int fd, const Service &svc, uint32_t msgid, uint32_t index)
	{
		std::string key = std::to_string(msgid) + "/" + std::to_string(index) + "/" + std::to_string(svc.pmt.size()) + "/" +
				  std::to_string(std::hash<std::string>()(std::string(svc.pmt.begin(), svc.pmt.end())));
		if (linked_.count(msgid) && linked_[msgid] == key)
			return;
		linked_[msgid] = key;
		evo::dvb::Pmt pmt;
		if (svc.pmt.empty() || !evo::dvb::parsePmt(svc.pmt, pmt))
			return;
		std::string pids;
		auto &l = linkedPids_[msgid];
		l.first = index;
		l.second.clear();
		for (const auto &st : pmt.streams) {
			struct {
				uint32_t pid;
				int32_t index;
			} d = {st.pid, (int32_t)index};
			if (::ioctl(fd, _IOW('o', 135, decltype(d)), &d) < 0) {
				ctx_->log().warn("CA_SET_PID " + std::to_string(st.pid) + ": " + strerror(errno));
				continue;
			}
			pids += (pids.empty() ? "" : " ") + std::to_string(st.pid);
			l.second.push_back(st.pid);
		}
		ctx_->log().info("Softcam: PIDs " + pids + " von " + svc.name + " an Index " + std::to_string(index));
	}

	/** a service that got its keys over the socket ended: its PIDs off
	 *  the descrambler, the ca device closed when no other service uses it */
	void releaseCa(uint32_t msgid)
	{
		auto u = caUser_.find(msgid);
		if (u == caUser_.end())
			return;
		int key = u->second;
		caUser_.erase(u);
		auto f = caFds_.find(key);
		auto l = linkedPids_.find(msgid);
		if (l != linkedPids_.end()) {
			if (f != caFds_.end() && f->second >= 0)
				for (uint16_t pid : l->second.second) {
					struct {
						uint32_t pid;
						int32_t index;
					} d = {pid, -1};
					::ioctl(f->second, _IOW('o', 135, decltype(d)), &d);
				}
			linkedPids_.erase(l);
		}
		linked_.erase(msgid);
		for (const auto &x : caUser_)
			if (x.second == key)
				return;
		if (f != caFds_.end()) {
			if (f->second >= 0) {
				::close(f->second);
				ctx_->log().info("ca" + std::to_string(key % 64) + " wieder frei für den Softcam");
			}
			caFds_.erase(f);
		}
	}

	void closeCaDevices()
	{
		for (auto &kv : caFds_)
			if (kv.second >= 0)
				::close(kv.second);
		caFds_.clear();
		caLogged_.clear();
		linked_.clear();
		linkedPids_.clear();
		caUser_.clear();
	}

	/** the same channel: OSCam answers an ECM to every demuxer that has
	 *  it (same service, ECM PID and video PID) with one control word */
	static bool sameChannel(const Service &a, const Service &b)
	{
		if (a.sid != b.sid || a.tsid != b.tsid || a.onid != b.onid)
			return false;
		for (const auto &x : a.ecm)
			for (const auto &y : b.ecm)
				if (x.pid == y.pid)
					return true;
		return false;
	}

	/** a descrambler message of the softcam as the ioctl it stands for
	 *  (linux/dvb/ca.h; the payload: adapter, then the struct big-endian),
	 *  for the service `svc` with CA PMT `msgid`. `own`: the message names
	 *  that msgid; otherwise it is the key of another service on the same
	 *  channel, which goes to the descrambler index linked for `svc` */
	void toCaDevice(const evo::dvb::DvbapiMessage &m, const Service *svc, uint32_t msgid, bool own)
	{
		const auto &p = m.payload;
		if (p.size() < 9)
			return;
		if (!svc) {
			if (caLogged_.insert(msgid | 0x80000000u).second)
				ctx_->log().warn("Softcam-Schlüssel für unbekannten Dienst (msgid " + std::to_string(msgid) + ")");
			return;
		}
		if (!own && m.opcode == evo::dvb::DVBAPI_CA_SET_PID)
			return;
		uint32_t index = be32(p, 1);
		if (!own) {
			auto l = linkedPids_.find(msgid);
			if (l != linkedPids_.end())
				index = l->second.first;
		}
		int fd = caDevice(p[0], svc->demux);
		if (fd < 0)
			return;
		caUser_[msgid] = p[0] * 64 + svc->demux;
		int r = 0;
		const char *what = "";
		switch (m.opcode) {
		case evo::dvb::DVBAPI_CA_SET_DESCR_MODE: {
			if (p.size() < 13)
				return;
			struct {
				uint32_t index, algo, cipherMode;
			} d = {index, be32(p, 5), be32(p, 9)};
			r = ::ioctl(fd, _IOW('o', 136, decltype(d)), &d);
			what = "CA_SET_DESCR_MODE";
			linkPids(fd, *svc, msgid, d.index);
			// once per service and algorithm: what the softcam asked for
			if (caLogged_.insert(msgid << 4 | (d.algo & 15)).second)
				ctx_->log().info(std::string("Softcam: ") + svc->name + " mit " +
						 (d.algo == 3 ? "CSA-ALT" : d.algo == 2 ? "AES-128" : d.algo == 1 ? "DES" : "CSA") + " (Index " +
						 std::to_string(d.index) + ", ca" + std::to_string(svc->demux) + ")");
			break;
		}
		case evo::dvb::DVBAPI_CA_SET_DESCR: {
			if (p.size() < 17)
				return;
			struct {
				uint32_t index, parity;
				uint8_t cw[8];
			} d;
			d.index = index;
			d.parity = be32(p, 5);
			memcpy(d.cw, p.data() + 9, 8);
			r = ::ioctl(fd, _IOW('o', 134, decltype(d)), &d);
			what = "CA_SET_DESCR";
			break;
		}
		case evo::dvb::DVBAPI_CA_SET_PID: {
			struct {
				uint32_t pid;
				int32_t index;
			} d = {be32(p, 1), (int32_t)be32(p, 5)};
			r = ::ioctl(fd, _IOW('o', 135, decltype(d)), &d);
			what = "CA_SET_PID";
			break;
		}
		case evo::dvb::DVBAPI_CA_SET_DESCR_DATA: {
			// index, parity, data type, length, then the data (AES keys, IVs)
			if (p.size() < 17)
				return;
			uint32_t len = be32(p, 13);
			if (p.size() < 17 + len)
				return;
			std::vector<uint8_t> data(p.begin() + 17, p.begin() + 17 + len);
			struct {
				uint32_t index, parity, dataType, length;
				uint8_t *data;
			} d = {index, be32(p, 5), be32(p, 9), len, data.data()};
			r = ::ioctl(fd, _IOW('o', 137, decltype(d)), &d);
			what = "CA_SET_DESCR_DATA";
			break;
		}
		default:
			return; // DMX_SET_FILTER, DMX_STOP: the softcam reads ECMs itself
		}
		if (r < 0 && caLogged_.insert(0x40000000u | m.opcode >> 8).second)
			ctx_->log().warn(std::string(what) + " an ca" + std::to_string(svc->demux) + ": " + strerror(errno));
	}

	bool send(const std::vector<uint8_t> &data)
	{
		size_t off = 0;
		while (off < data.size()) {
			ssize_t k = ::send(fd_, data.data() + off, data.size() - off, MSG_NOSIGNAL);
			if (k < 0 && errno == EINTR)
				continue;
			if (k <= 0)
				return false;
			off += (size_t)k;
		}
		return true;
	}

	/** what the softcam says; false when the connection is gone */
	bool readCam(const Service &cur, const std::map<std::string, Extra> &extras)
	{
		uint8_t b[1024];
		ssize_t k = ::read(fd_, b, sizeof b);
		if (k <= 0)
			return k < 0 && (errno == EINTR || errno == EAGAIN);
		rbuf_.insert(rbuf_.end(), b, b + k);
		if (proto_ < 3) {
			rbuf_.clear(); // replies of old softcams are not used
			return true;
		}
		while (!rbuf_.empty()) {
			evo::dvb::DvbapiMessage m;
			int used = evo::dvb::parseDvbapiMessage(rbuf_.data(), rbuf_.size(), m);
			if (used == 0)
				break;
			if (used < 0) {
				ctx_->log().warn("Softcam: unbekannte Nachricht, Verbindung wird neu aufgebaut");
				return false;
			}
			rbuf_.erase(rbuf_.begin(), rbuf_.begin() + used);
			if (m.opcode == evo::dvb::DVBAPI_ECM_INFO && cur.valid && m.sid == cur.sid) {
				Json::Value ecm;
				ecm["caid"] = hex4(m.caid);
				ecm["pid"] = hex4(m.pid);
				char prov[16];
				snprintf(prov, sizeof prov, "%06X", m.provider);
				ecm["provider"] = prov;
				ecm["system"] = m.cardsystem;
				ecm["reader"] = m.reader;
				ecm["from"] = m.from;
				ecm["hops"] = m.hops;
				ecm["ms"] = m.ecmTimeMs;
				setStatus(cur, "descrambling", ecm);
			} else if (m.opcode == evo::dvb::DVBAPI_SERVER_INFO) {
				std::lock_guard<std::mutex> l(cm_);
				server_ = m.name;
			} else {
				// keys, algorithm, PIDs: to the service's ca device. OSCam
				// sends the key of an ECM once per demuxer that shows the
				// channel, but always with the msgid of the one that asked
				// for it: every service on that channel gets it
				std::vector<std::pair<const Service *, uint32_t>> all;
				if (sent_.valid)
					all.push_back({&sent_, sentMsgid_});
				for (const auto &x : extras)
					if (x.second.sent)
						all.push_back({&x.second.s, x.second.msgid});
				const Service *svc = nullptr;
				for (const auto &a : all)
					if (a.second == m.msgid)
						svc = a.first;
				toCaDevice(m, svc, m.msgid, true);
				if (svc)
					for (const auto &a : all)
						if (a.second != m.msgid && sameChannel(*svc, *a.first))
							toCaDevice(m, a.first, a.second, false);
			}
		}
		return true;
	}

	/** OSCam's /tmp/ecm.info, written for each control word it found; it
	 *  belongs to our service when written after the CA PMT went out and
	 *  names one of its ECM PIDs */
	void checkEcmInfo(const Service &cur, time_t sentWall, Clock::time_point sentAt)
	{
		struct stat st;
		bool fresh = sentWall && stat(kEcmInfo, &st) == 0 && st.st_mtime + 1 >= sentWall;
		if (fresh) {
			auto m = evo::dvb::parseEcmInfo(readFile(kEcmInfo));
			unsigned pid = (unsigned)strtoul(m["pid"].c_str(), nullptr, 0);
			unsigned caid = (unsigned)strtoul(m["caid"].c_str(), nullptr, 0);
			bool ours = false;
			for (const auto &e : cur.ecm)
				ours = ours || e.pid == pid;
			if (ours) {
				Json::Value ecm;
				ecm["caid"] = hex4(caid);
				ecm["pid"] = hex4(pid);
				std::string prov = m.count("prov") ? m["prov"] : m["provid"];
				if (!prov.empty())
					ecm["provider"] = prov;
				std::string sys = m["system"].empty() ? evo::dvb::caSystemName((uint16_t)caid) : m["system"];
				if (!sys.empty())
					ecm["system"] = sys;
				if (!m["reader"].empty())
					ecm["reader"] = m["reader"];
				if (!m["from"].empty())
					ecm["from"] = m["from"];
				if (!m["hops"].empty())
					ecm["hops"] = atoi(m["hops"].c_str());
				if (!m["ecm time"].empty())
					ecm["ms"] = (int)(atof(m["ecm time"].c_str()) * 1000 + 0.5);
				setStatus(cur, "descrambling", ecm);
				return;
			}
		}
		// nothing within 10 s of the CA PMT: no key
		bool timedOut;
		{
			std::lock_guard<std::mutex> l(sm_);
			timedOut = status_ == "waiting" && sentAt != Clock::time_point{} && Clock::now() - sentAt > std::chrono::seconds(10);
		}
		if (timedOut)
			setStatus(cur, "failed", {});
	}

	/* ------------------------------------------------------- the status */

	void setStatus(const Service &cur, const std::string &state, const Json::Value &ecm)
	{
		Json::Value e;
		{
			std::lock_guard<std::mutex> l(sm_);
			if (state == status_ && ecm == ecm_ && cur.channelId == statusChannel_)
				return;
			status_ = state;
			ecm_ = ecm;
			statusChannel_ = cur.channelId;
			caids_.clear();
			for (const auto &x : cur.ecm) {
				std::string c = hex4(x.caid);
				if (std::find(caids_.begin(), caids_.end(), c) == caids_.end())
					caids_.push_back(c);
			}
			e = statusJsonLocked();
		}
		ctx_->events().publish("ca", e);
	}

	Json::Value statusJsonLocked()
	{
		Json::Value j;
		j["channelId"] = statusChannel_;
		if (status_.empty()) {
			j["ca"] = Json::nullValue;
			return j;
		}
		Json::Value ca;
		ca["caids"] = Json::arrayValue;
		for (const auto &c : caids_)
			ca["caids"].append(c);
		ca["state"] = status_;
		{
			std::lock_guard<std::mutex> l(cm_);
			if (fd_ >= 0 && !via_.empty())
				ca["via"] = via_;
		}
		if (!ecm_.isNull())
			ca["ecm"] = ecm_;
		j["ca"] = ca;
		return j;
	}

	/* ---------------------------------------------------- the softcams */

	const CamDef *runningCam()
	{
		for (const auto &c : kCams)
			if (processRunning(c.id))
				return &c;
		return nullptr;
	}

	Json::Value camsJson()
	{
		bool connected;
		std::string via;
		{
			std::lock_guard<std::mutex> l(cm_);
			connected = fd_ >= 0;
			via = server_;
		}
		Json::Value list(Json::arrayValue);
		for (const auto &c : kCams) {
			std::string bin = camBinary(c.id);
			if (bin.empty())
				continue;
			Json::Value j;
			j["id"] = c.id;
			j["name"] = c.name;
			bool running = processRunning(c.id);
			j["running"] = running;
			j["active"] = exists(std::string(kFlagDir) + "/." + c.id);
			std::string lower = via;
			std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
			j["connected"] = running && connected && lower.rfind(c.id, 0) == 0;
			const CamInfo &ci = camInfo(c.id, bin);
			if (!ci.version.empty())
				j["version"] = ci.version;
			if (ci.webifPort > 0) {
				std::string ip = lanAddress();
				if (!ip.empty())
					j["webif"] = std::string(ci.webifSsl ? "https://" : "http://") + ip + ":" + std::to_string(ci.webifPort);
			}
			list.append(j);
		}
		return list;
	}

	struct CamInfo {
		time_t mtime = 0;
		std::string version;
		int webifPort = 0;
		bool webifSsl = false;
	};

	/** version and webif port: `<cam> -V` (once per binary) and the
	 *  [webif] httpport of its config */
	const CamInfo &camInfo(const std::string &id, const std::string &bin)
	{
		std::lock_guard<std::mutex> l(im_);
		CamInfo &ci = info_[id];
		struct stat st;
		if (stat(bin.c_str(), &st) == 0 && st.st_mtime != ci.mtime) {
			ci = CamInfo();
			ci.mtime = st.st_mtime;
			std::string v = run(bin + " -V 2>/dev/null");
			ci.version = field(v, "Version");
			configDir_[id] = field(v, "ConfigDir");
		}
		std::string dir = configDir_[id];
		if (dir.empty())
			dir = "/var/keys/";
		std::string conf = readFile(dir + (dir.back() == '/' ? "" : "/") + id + ".conf");
		size_t w = conf.find("[webif]");
		ci.webifPort = 0;
		if (w != std::string::npos) {
			size_t end = conf.find("\n[", w + 1);
			std::string sec = conf.substr(w, end == std::string::npos ? std::string::npos : end - w);
			size_t p = sec.find("httpport");
			if (p != std::string::npos) {
				p = sec.find('=', p);
				std::string v = p == std::string::npos ? "" : sec.substr(p + 1, sec.find('\n', p) - p - 1);
				v.erase(0, v.find_first_not_of(" \t"));
				ci.webifSsl = !v.empty() && v[0] == '+';
				ci.webifPort = atoi(v.c_str() + (ci.webifSsl ? 1 : 0));
			}
		}
		return ci;
	}

	Response camAction(const std::string &id, const std::string &action)
	{
		const CamDef *cam = nullptr;
		for (const auto &c : kCams)
			if (id == c.id)
				cam = &c;
		if (!cam || camBinary(id).empty())
			return Response::error(404, "not-found", "Softcam " + id + " ist nicht installiert");
		if (!exists(kCamd))
			return Response::error(500, "no-camd", std::string(kCamd) + " fehlt");
		std::lock_guard<std::mutex> l(actionM_); // one at a time
		auto camd = [&](const char *what, const std::string &which) {
			ctx_->log().info(std::string("camd ") + what + " " + which);
			run(std::string(kCamd) + " " + what + " " + which + " >/dev/null 2>&1");
		};
		if (action == "start")
			camd("start", id);
		else if (action == "stop")
			camd("stop", id);
		else if (action == "restart")
			camd("restart", id);
		else if (action == "activate") {
			// the only one with a boot flag, the others stopped
			for (const auto &c : kCams) {
				if (c.id == id)
					continue;
				unlink((std::string(kFlagDir) + "/." + c.id).c_str());
				if (processRunning(c.id))
					camd("stop", c.id);
			}
			if (FILE *f = fopen((std::string(kFlagDir) + "/." + id).c_str(), "w"))
				fclose(f);
			if (!processRunning(id))
				camd("start", id);
		} else
			return Response::error(400, "bad-action", "unbekannte Aktion " + action);
		// the worker connects again and sends the service anew
		{
			std::lock_guard<std::mutex> g(m_);
			cv_.notify_all();
		}
		return Response::json(camsJson());
	}

	void routes(evo::Router &r)
	{
		r.add("GET", "/ca/status", [this](const Request &) {
			std::lock_guard<std::mutex> l(sm_);
			return Response::json(statusJsonLocked());
		});
		r.add("GET", "/ca/softcams", [this](const Request &) { return Response::json(camsJson()); });
		r.add("POST", "/ca/softcams/{id}/{action}", [this](const Request &q) {
			return camAction(q.params.at("id"), q.params.at("action"));
		});
	}

	evo::Context *ctx_ = nullptr;
	evo::Events::Token tokens_[3] = {0, 0, 0};
	std::thread worker_;
	std::atomic<bool> running_{false};

	// the service to hand over, under m_
	std::mutex m_;
	std::condition_variable cv_;
	Service target_;
	std::map<std::string, Service> extraTarget_; // under m_: recordings
	uint64_t targetGen_ = 0;
	uint64_t zapGen_ = 0; // "pmt" events: one per zap

	// the connection: written by the worker, read by routes under cm_
	std::mutex cm_;
	int fd_ = -1, proto_ = 0;
	std::string server_, via_;
	std::vector<uint8_t> rbuf_; // worker only
	Service sent_;              // what the softcam has, worker only
	uint32_t sentMsgid_ = 0;
	std::map<int, int> caFds_;   // worker only: open ca devices
	std::set<uint32_t> caLogged_; // worker only: what was logged once
	std::map<uint32_t, std::string> linked_; // worker only: msgid → PIDs linked
	std::map<uint32_t, std::pair<uint32_t, std::vector<uint16_t>>> linkedPids_; // msgid → index, PIDs
	std::map<uint32_t, int> caUser_; // worker only: msgid → ca device key
	unsigned connectAttempt_ = 0;
	evo::dvb::DemuxFilter pmtWatch_; // worker only

	// the status, under sm_
	std::mutex sm_;
	std::string status_, statusChannel_;
	std::vector<std::string> caids_;
	Json::Value ecm_;

	std::mutex im_, actionM_;
	std::map<std::string, CamInfo> info_;
	std::map<std::string, std::string> configDir_;
};

} // namespace

EVO_MODULE(SoftcamModule)
