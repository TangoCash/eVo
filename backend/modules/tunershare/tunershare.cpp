// The tunershare module: evo boxes in the LAN share their tuners.
//
// Every box sends a heartbeat by UDP broadcast (wire.h): who it is and, when
// it shares, which of its tuners it offers and whether they are free. A box
// whose heartbeat stopped for 15 s is gone, and its tuners with it.
//
// Pairing: box A asks box B (PAIR); B shows a PIN on its TV; the PIN typed
// on A (PIN) gets A an API token of B ("Tuner-Sharing: <A>" in B's token
// list, revoked there or under Clients). A keeps it in
// tunershare.secret.json and calls B's API with it.
//
// Using a tuner of another box (service "remote-tuners", for the dvb
// module, which takes them only when none of its own fits): POST
// /api/tunershare/lease on B reserves and tunes one of B's offered tuners
// (B's service "tuners": leaseShared — below everything B does itself), A
// opens the stream port with the lease's key, B sends the TS of the PIDs
// A's demuxes filter, A writes it into a virtual frontend (vtuner.h). The
// tuner is B's again when the connection closes (release, or A gone), when
// a lease is not taken up within 10 s, or when B needs it itself ("share-
// lost": B closes the connection, A gets "remote-tuner-lost").
//
// Settings (tunershare.json): id (this box, made once), name, share, offer
// (tuner numbers; missing = all), use, boxes {id: {name, use}} (paired
// boxes this box uses), clients {id: {name, tokenId}} (boxes that use this
// one). Secrets: token.<box id>.
#include "module.h"
#include "vtuner.h"
#include "wire.h"

#include "capmt.h"
#include "demux.h"
#include "fetch.h"
#include "evo/services/channels.h"
#include "evo/services/remotetuners.h"
#include "evo/services/tuners.h"

#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fstream>
#include <ifaddrs.h>
#include <map>
#include <memory>
#include <mutex>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <set>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

using evo::Request;
using evo::Response;
using evo::services::RemoteTuner;
using evo::services::Transponder;
using evo::services::TunerLease;
using Clock = std::chrono::steady_clock;
namespace ts = evo::tunershare;

std::string randomHex(size_t bytes)
{
	std::vector<unsigned char> b(bytes);
	FILE *f = fopen("/dev/urandom", "rb");
	bool ok = f && fread(b.data(), 1, bytes, f) == bytes;
	if (f)
		fclose(f);
	if (!ok)
		return "";
	std::string hex;
	char x[3];
	for (unsigned char c : b) {
		snprintf(x, sizeof x, "%02x", c);
		hex += x;
	}
	return hex;
}

std::string firstLine(const std::string &path)
{
	std::ifstream in(path);
	std::string l;
	std::getline(in, l);
	while (!l.empty() && (l.back() == ' ' || l.back() == '\r'))
		l.pop_back();
	return l;
}

std::string ipText(uint32_t hostOrder)
{
	in_addr a;
	a.s_addr = htonl(hostOrder);
	char b[INET_ADDRSTRLEN];
	return inet_ntop(AF_INET, &a, b, sizeof b) ? b : "";
}

/** a box seen by its heartbeat */
struct Peer {
	std::string id, name, model, version, address;
	int api = 8090, stream = ts::STREAM_PORT;
	int protocol = ts::PROTOCOL, protocolMin = ts::PROTOCOL;
	std::vector<std::string> features;
	std::string system; // "evo", "neutrino"
	bool share = false;
	/** the version both speak, 0: none */
	int common() const { return ts::commonProtocol(protocol, protocolMin); }
	bool compatible() const { return common() > 0; }
	/** not compatible: "this" box needs an update (the other dropped what
	 *  this one speaks) or the "other" */
	const char *needsUpdate() const { return protocolMin > ts::PROTOCOL ? "this" : "other"; }
	bool has(const std::string &f) const
	{
		return std::find(features.begin(), features.end(), f) != features.end() &&
		       std::find(ts::features().begin(), ts::features().end(), f) != ts::features().end();
	}
	Json::Value tuners; // the heartbeat's
	Clock::time_point seen;
	bool online() const { return Clock::now() - seen < std::chrono::seconds(ts::GONE_SECONDS); }
};

/** a tuner of another box this box uses: its virtual frontend and the
 *  connection the TS comes over */
struct Session {
	std::string key, box;
	int tuner = -1;
	ts::VTuner vt;
	int sock = -1;
	std::thread pump;
	std::atomic<bool> stop{false}, active{false};
	std::mutex pidsM;
	std::vector<uint16_t> pids; // what the demuxes filter (last MSG_PIDLIST)
	// what a CI module routed to this tuner needs besides (event "ci-pids"):
	// its CA systems and their ECM PIDs; pump() adds the CAT and the EMMs
	std::vector<uint16_t> ciCaids, ciEcm;
	std::atomic<bool> ciChanged{false};
};

/** a tuner of this box another box uses */
struct Lease {
	std::string id, key, from, fromName;
	TunerLease tl;
	int v = 1; // the protocol version the lease and its stream talk in
	bool claimed = false;
	Clock::time_point created;
	std::atomic<bool> stop{false};
};

/** a box that asked to pair (this box shows the PIN) */
struct PairRequest {
	std::string name, pin;
	Clock::time_point expires;
	int tries = 0;
};

class TunershareModule : public evo::Module, public evo::services::RemoteTuners {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "tunershare";
		i.title = "Tuner-Sharing im Heimnetz";
		i.version = "0.1";
		i.depends = {"dvb"};
		i.uses = {"channels"};
		i.features = {"tunershare"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		tuners_ = ctx.services().get<evo::services::Tuners>("tuners");
		channels_ = ctx.services().get<evo::services::ChannelList>("channels");
		if (!tuners_) {
			ctx.log().warn("Tuner-Sharing braucht das Modul dvb");
			return false;
		}
		settings_ = ctx.settings().load();
		if (!settings_.isObject())
			settings_ = Json::Value(Json::objectValue);
		if (settings_.get("id", "").asString().empty()) {
			settings_["id"] = randomHex(8);
			ctx.settings().save(settings_);
		}
		selfId_ = settings_["id"].asString();
		for (const auto &id : settings_["boxes"].getMemberNames()) {
			std::string t = ctx.settings().secret("token." + id);
			if (!t.empty())
				tokens_[id] = t;
		}
		dropUnpaired();
		model_ = firstLine("/proc/stb/info/model");
		if (model_.empty())
			model_ = firstLine("/proc/stb/info/boxtype");
		std::string v = firstLine("/usr/share/evo/version");
		version_ = v.substr(0, v.find(' '));

		if (!openSockets())
			return false;
		routes(ctx);
		ctx.services().provide<evo::services::RemoteTuners>("remote-tuners", this);
		// this box's live TV, a recording or picture in picture took a lent tuner back
		lostToken_ = ctx.events().subscribe("share-lost", [this](const Json::Value &e) {
			int tuner = e.get("tuner", -1).asInt();
			std::lock_guard<std::mutex> l(m_);
			for (auto &kv : leases_)
				if (kv.second->tl.tuner == tuner)
					kv.second->stop = true;
			announceNow_ = true;
		});
		// a zap changes which tuners are free: tell the others soon
		tunedToken_ = ctx.events().subscribe("tuned", [this](const Json::Value &) { announceNow_ = true; });
		// A CI module reads the ECMs and EMMs itself; no demux names them.
		ciToken_ = ctx.events().subscribe("ci-pids", [this](const Json::Value &e) {
			int fe = e.get("frontend", -1).asInt();
			std::vector<uint16_t> caids, ecm;
			for (const auto &x : e["caids"])
				caids.push_back((uint16_t)x.asUInt());
			for (const auto &x : e["ecm"])
				ecm.push_back((uint16_t)x.asUInt());
			std::lock_guard<std::mutex> l(m_);
			for (auto &kv : sessions_) {
				Session &s = *kv.second;
				if (!s.active || s.vt.frontend() != fe)
					continue;
				std::lock_guard<std::mutex> pl(s.pidsM);
				if (s.ciCaids == caids && s.ciEcm == ecm)
					continue;
				s.ciCaids = caids;
				s.ciEcm = ecm;
				s.ciChanged = true;
			}
		});
		heartbeat_ = std::thread([this] { heartbeatLoop(); });
		acceptor_ = std::thread([this] { acceptLoop(); });
		ctx.log().info("Tuner-Sharing: Box " + selfId_ + (ts::haveVTuners() ? "" : ", keine virtuellen Tuner (nur Freigeben)"));
		return true;
	}

	void stop() override
	{
		quit_ = true;
		if (heartbeat_.joinable())
			heartbeat_.join();
		if (listenFd_ >= 0)
			shutdown(listenFd_, SHUT_RDWR);
		if (acceptor_.joinable())
			acceptor_.join();
		ctx_->events().unsubscribe(lostToken_);
		ctx_->events().unsubscribe(tunedToken_);
		ctx_->events().unsubscribe(ciToken_);
		std::vector<std::shared_ptr<Session>> ss;
		{
			std::lock_guard<std::mutex> l(m_);
			for (auto &kv : sessions_)
				ss.push_back(kv.second);
			sessions_.clear();
			for (auto &kv : leases_)
				kv.second->stop = true;
		}
		for (auto &s : ss) {
			stopStream(*s);
			s->vt.close();
		}
		joinConnections(true);
		// leases nobody took up
		std::vector<std::shared_ptr<Lease>> left;
		{
			std::lock_guard<std::mutex> l(m_);
			for (auto &kv : leases_)
				left.push_back(kv.second);
			leases_.clear();
		}
		for (auto &le : left)
			tuners_->releaseShared(le->tl);
		if (udpFd_ >= 0)
			close(udpFd_);
		if (listenFd_ >= 0)
			close(listenFd_);
		udpFd_ = listenFd_ = -1;
	}

	/* ------------------------------------------- service remote-tuners */

	std::vector<RemoteTuner> list() override
	{
		std::lock_guard<std::mutex> l(m_);
		return listLocked();
	}

	bool tune(const std::string &key, const Transponder &tp, const std::string &channel, int &adapter, int &frontend,
		  std::string &err) override
	{
		size_t slash = key.find('/');
		if (slash == std::string::npos) {
			err = "unbekannter Tuner " + key;
			return false;
		}
		std::string box = key.substr(0, slash);
		int tuner = std::atoi(key.c_str() + slash + 1);
		Peer peer;
		std::string token;
		std::shared_ptr<Session> s;
		{
			std::lock_guard<std::mutex> l(m_);
			auto p = peers_.find(box);
			auto t = tokens_.find(box);
			if (p == peers_.end() || !p->second.online() || t == tokens_.end()) {
				err = "Box nicht erreichbar";
				return false;
			}
			peer = p->second;
			token = t->second;
			auto &slot = sessions_[key];
			if (!slot) {
				slot = std::make_shared<Session>();
				slot->key = key;
				slot->box = box;
				slot->tuner = tuner;
			}
			s = slot;
		}
		// a retune: the old lease goes with its connection
		const bool retune = s->sock >= 0;
		stopStream(*s);
		std::string type = ts::typeFor(tp);
		if (!s->vt.isOpen() || s->vt.type() != type) {
			if (!s->vt.open(type, err)) {
				dropSession(key);
				return false;
			}
			std::lock_guard<std::mutex> pl(s->pidsM);
			s->pids.clear();
		}
		{
			// the last channel's; the module asks again with the new PMT
			std::lock_guard<std::mutex> pl(s->pidsM);
			s->ciCaids.clear();
			s->ciEcm.clear();
		}
		// the lease: B reserves and tunes
		Json::Value req;
		req["from"] = selfId_;
		req["name"] = selfName();
		req["v"] = peer.common(); // the version the other box answers in
		req["tuner"] = tuner;
		req["tp"] = ts::tpToJson(tp);
		if (!channel.empty())
			req["channel"] = channel;
		evo::net::FetchOptions o;
		o.post = true;
		o.postBody = ts::compactJson(req);
		o.headers = {"Content-Type: application/json", "Authorization: Bearer " + token};
		o.timeoutSeconds = 40; // a positioner turns (the other box tunes before it answers)
		o.maxBytes = 64 << 10;
		std::string out, ferr;
		std::string url = "http://" + peer.address + ":" + std::to_string(peer.api) + "/api/tunershare/lease";
		Json::Value ans;
		bool ok = evo::net::fetch(url, out, ferr, o);
		// a retune: the other box may not have seen the old stream end yet and
		// calls its tuner taken
		for (int i = 0; !ok && retune && ferr == "HTTP 409" && i < 8; i++) {
			std::this_thread::sleep_for(std::chrono::milliseconds(250));
			out.clear();
			ok = evo::net::fetch(url, out, ferr, o);
		}
		if (!ok) {
			Json::Value e;
			if (ferr == "HTTP 401")
				err = peer.name + ": Kopplung ungültig, bitte neu koppeln";
			else
				err = peer.name + ": " + (ts::parseJson(out, e) && e.isMember("message") ? e["message"].asString() : ferr);
			markLost(key);
			dropSession(key);
			return false;
		}
		if (!ts::parseJson(out, ans) || ans.get("lease", "").asString().empty()) {
			err = peer.name + ": unerwartete Antwort";
			dropSession(key);
			return false;
		}
		// the stream
		int fd = ts::connectTo(peer.address, ans.get("stream", peer.stream).asInt(), 3000, err);
		if (fd < 0) {
			dropSession(key);
			return false;
		}
		Json::Value st;
		st["lease"] = ans["lease"];
		st["key"] = ans["key"];
		std::string buf, line;
		if (!ts::sendAll(fd, "STREAM " + ts::compactJson(st) + "\n") || !ts::readLine(fd, buf, line, 5000) || line.compare(0, 2, "OK") != 0) {
			close(fd);
			err = peer.name + ": Stream abgelehnt";
			dropSession(key);
			return false;
		}
		int rcv = 4 << 20;
		setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcv, sizeof rcv);
		s->sock = fd;
		s->stop = false;
		s->active = true;
		s->pump = std::thread([this, s, buf] { pump(s, buf); });
		adapter = 0;
		frontend = s->vt.frontend();
		ctx_->log().info("Tuner " + std::to_string(ans.get("tuner", tuner).asInt()) + " von " + peer.name + " (" + peer.address +
				 ") auf Frontend " + std::to_string(frontend));
		ping();
		return true;
	}

	void release(const std::string &key) override
	{
		if (dropSession(key)) {
			ctx_->log().info("Remote-Tuner " + key + " frei");
			ping();
		}
	}

	bool active(const std::string &key) override
	{
		std::lock_guard<std::mutex> l(m_);
		auto it = sessions_.find(key);
		return it != sessions_.end() && it->second->active;
	}

private:
	evo::Context *ctx_ = nullptr;
	evo::services::Tuners *tuners_ = nullptr;
	evo::services::ChannelList *channels_ = nullptr; // optional
	std::string selfId_, model_, version_;

	std::mutex m_; // everything below; never held while calling the dvb module
	Json::Value settings_;
	std::map<std::string, std::string> tokens_; // box id → its token
	std::map<std::string, Peer> peers_;
	std::map<std::string, std::shared_ptr<Session>> sessions_;
	std::map<std::string, std::shared_ptr<Lease>> leases_;
	std::map<std::string, PairRequest> pairs_;
	std::set<std::string> pairing_; // boxes that show a PIN for this one
	std::map<std::string, Clock::time_point> lost_; // keys not to offer until the next heartbeat

	int udpFd_ = -1, listenFd_ = -1;
	std::atomic<bool> quit_{false}, announceNow_{true};
	bool savedOld_ = false; // news of the paired boxes that is not saved yet
	std::thread heartbeat_, acceptor_;
	evo::Events::Token lostToken_ = 0, tunedToken_ = 0, ciToken_ = 0;
	std::mutex connM_;
	std::vector<std::pair<std::thread, std::shared_ptr<std::atomic<bool>>>> conns_;

	std::string selfName()
	{
		std::string n = settings_.get("name", "").asString();
		if (!n.empty())
			return n;
		char h[64] = {};
		gethostname(h, sizeof h - 1);
		return h[0] ? h : model_;
	}

	bool shareOn() const { return settings_.get("share", true).asBool(); }
	bool useOn() const { return settings_.get("use", true).asBool(); }
	bool offered(int tuner) const
	{
		const Json::Value &o = settings_["offer"];
		if (!o.isArray())
			return true;
		for (const auto &x : o)
			if (x.asInt() == tuner)
				return true;
		return false;
	}

	/** the event the interface reloads on */
	void ping() { ctx_->events().publish("tunershare", Json::Value(Json::objectValue)); }

	/* ---------------------------------------------------------- sockets */

	bool openSockets()
	{
		udpFd_ = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
		int one = 1;
		setsockopt(udpFd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
		setsockopt(udpFd_, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
		sockaddr_in sa = {};
		sa.sin_family = AF_INET;
		sa.sin_addr.s_addr = htonl(INADDR_ANY);
		sa.sin_port = htons(ts::HEARTBEAT_PORT);
		if (udpFd_ < 0 || bind(udpFd_, (sockaddr *)&sa, sizeof sa) < 0) {
			ctx_->log().warn("Tuner-Sharing: UDP-Port " + std::to_string(ts::HEARTBEAT_PORT) + " belegt (" + strerror(errno) + ")");
			return false;
		}
		listenFd_ = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
		setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
		sa.sin_port = htons(ts::STREAM_PORT);
		if (listenFd_ < 0 || bind(listenFd_, (sockaddr *)&sa, sizeof sa) < 0 || listen(listenFd_, 8) < 0) {
			ctx_->log().warn("Tuner-Sharing: TCP-Port " + std::to_string(ts::STREAM_PORT) + " belegt (" + strerror(errno) + ")");
			close(udpFd_);
			udpFd_ = -1;
			return false;
		}
		return true;
	}

	/** m_ held (or not started yet): paired in either direction, this box
	 *  uses its tuners or it uses this box's */
	bool pairedLocked(const std::string &id) const
	{
		const Json::Value &s = settings_;
		return tokens_.count(id) > 0 || s["clients"][id].isObject();
	}

	/** what is saved of a box; const, so looking does not add an entry */
	const Json::Value &savedBox(const std::string &id) const
	{
		const Json::Value &s = settings_;
		return s["boxes"][id];
	}

	/** at the start: saved boxes that are not paired go; those in the LAN
	 *  are listed by their heartbeat */
	void dropUnpaired()
	{
		size_t n = 0;
		for (const auto &id : settings_["boxes"].getMemberNames())
			if (!pairedLocked(id)) {
				settings_["boxes"].removeMember(id);
				n++;
			}
		if (n) {
			ctx_->settings().save(settings_);
			ctx_->log().info(std::to_string(n) + " nicht gekoppelte Boxen aus den Einstellungen entfernt");
		}
	}

	/** m_ held: boxes silent for FORGET_DAYS leave the list, unless paired */
	void forgetSilent()
	{
		for (auto it = peers_.begin(); it != peers_.end();) {
			if (Clock::now() - it->second.seen < std::chrono::hours(24 * ts::FORGET_DAYS) || pairedLocked(it->first)) {
				++it;
				continue;
			}
			ctx_->log().info("Box " + it->second.name + " seit " + std::to_string(ts::FORGET_DAYS) + " Tagen still, entfernt");
			pairing_.erase(it->first);
			it = peers_.erase(it);
		}
	}

	/* -------------------------------------------------------- heartbeat */

	void heartbeatLoop()
	{
		auto next = Clock::now();
		std::string lastList;
		while (!quit_) {
			pollfd p = {udpFd_, POLLIN, 0};
			if (poll(&p, 1, 500) > 0 && (p.revents & POLLIN)) {
				char b[8192];
				sockaddr_in from = {};
				socklen_t fl = sizeof from;
				ssize_t n = recvfrom(udpFd_, b, sizeof b - 1, 0, (sockaddr *)&from, &fl);
				if (n > 0)
					heard(std::string(b, (size_t)n), ntohl(from.sin_addr.s_addr));
			}
			if (Clock::now() >= next || announceNow_) {
				announceNow_ = false;
				announce();
				next = Clock::now() + std::chrono::seconds(ts::HEARTBEAT_SECONDS);
			}
			std::vector<std::shared_ptr<Lease>> expired;
			std::string sig;
			bool changed = false;
			{
				std::lock_guard<std::mutex> l(m_);
				auto now = Clock::now();
				for (auto it = leases_.begin(); it != leases_.end();)
					if (!it->second->claimed && now - it->second->created > std::chrono::seconds(10)) {
						expired.push_back(it->second);
						it = leases_.erase(it);
					} else
						++it;
				for (auto it = pairs_.begin(); it != pairs_.end();)
					it = now > it->second.expires ? (changed = true, pairs_.erase(it)) : std::next(it);
				forgetSilent();
				for (auto &r : listLocked())
					sig += r.key + (r.free ? "+" : "-");
				for (auto &kv : peers_)
					sig += kv.first + (kv.second.online() ? "1" : "0");
			}
			for (auto &le : expired) {
				ctx_->log().info("Leihe " + le->id + " nicht abgeholt, Tuner " + std::to_string(le->tl.tuner) + " frei");
				tuners_->releaseShared(le->tl);
				changed = true;
			}
			joinConnections(false);
			if (sig != lastList) {
				lastList = sig;
				ctx_->events().publish("remote-tuners", Json::Value(Json::objectValue));
				changed = true;
			}
			if (changed)
				ping();
		}
	}

	void announce()
	{
		Json::Value j;
		j["evo"] = "tunershare";
		j["v"] = ts::PROTOCOL;
		j["vmin"] = ts::PROTOCOL_MIN;
		j["system"] = "evo";
		j["features"] = Json::Value(Json::arrayValue);
		for (const auto &f : ts::features())
			j["features"].append(f);
		Json::Value tuners(Json::arrayValue);
		std::vector<evo::services::TunerInfo> info = tuners_->tunerInfo(); // dvb: not under m_
		{
			std::lock_guard<std::mutex> l(m_);
			j["id"] = selfId_;
			j["name"] = selfName();
			j["model"] = model_;
			j["version"] = version_;
			j["api"] = settings_.get("apiPort", 8090).asInt();
			j["stream"] = ts::STREAM_PORT;
			j["share"] = shareOn();
			if (shareOn())
				for (const auto &t : info) {
					if (t.remote || t.state == "off" || !offered(t.tuner))
						continue;
					Json::Value x;
					x["tuner"] = t.tuner;
					x["name"] = t.name;
					for (const auto &ty : t.types)
						x["types"].append(ty);
					x["satellites"] = Json::Value(Json::arrayValue);
					for (int s : t.satellites)
						x["satellites"].append(s);
					x["free"] = t.state == "idle" || t.state == "epg";
					tuners.append(x);
				}
		}
		j["tuners"] = tuners;
		std::string msg = ts::compactJson(j);
		// the limited broadcast and every interface's own one (a box with
		// two networks)
		std::set<uint32_t> to = {INADDR_BROADCAST};
		ifaddrs *ifs = nullptr;
		if (getifaddrs(&ifs) == 0) {
			for (ifaddrs *i = ifs; i; i = i->ifa_next)
				if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_BROADCAST) &&
				    !(i->ifa_flags & IFF_LOOPBACK) && i->ifa_broadaddr)
					to.insert(ntohl(((sockaddr_in *)i->ifa_broadaddr)->sin_addr.s_addr));
			freeifaddrs(ifs);
		}
		for (uint32_t a : to) {
			sockaddr_in sa = {};
			sa.sin_family = AF_INET;
			sa.sin_port = htons(ts::HEARTBEAT_PORT);
			sa.sin_addr.s_addr = htonl(a);
			sendto(udpFd_, msg.data(), msg.size(), 0, (sockaddr *)&sa, sizeof sa);
		}
	}

	/** m_ held; what is saved of a paired box (in "boxes" or "clients") as
	 *  its heartbeat has it now: pairing saw it once, name and address
	 *  change. True: something changed */
	bool refreshSaved(const char *list, const Peer &p)
	{
		const Json::Value &s = settings_;
		if (!s[list].isMember(p.id))
			return false;
		Json::Value &c = settings_[list][p.id];
		const Json::Value was = c;
		if (!p.name.empty())
			c["name"] = p.name;
		c["address"] = p.address;
		c["system"] = p.system;
		return c != was;
	}

	/** m_ held; the system that answers at the address of a box that is not
	 *  heard: evo and neutrino on one box have an id each, as has a box
	 *  after a reset. Empty: nobody is there */
	std::string runningAt(const std::string &id, const std::string &address) const
	{
		for (const auto &kv : peers_)
			if (kv.first != id && kv.second.online() && !address.empty() && kv.second.address == address)
				return kv.second.system;
		return "";
	}

	void heard(const std::string &msg, uint32_t from)
	{
		if (!ts::privateIPv4(from))
			return;
		Json::Value j;
		if (!ts::parseJson(msg, j) || !j.isObject() || j.get("evo", "").asString() != "tunershare" || !j["v"].isInt())
			return;
		std::string id = j.get("id", "").asString();
		if (id.empty() || id == selfId_ || id.size() > 32)
			return;
		std::lock_guard<std::mutex> l(m_);
		Peer &p = peers_[id];
		bool fresh = p.id.empty() || !p.online();
		p.id = id;
		p.name = j.get("name", "").asString().substr(0, 60);
		p.model = j.get("model", "").asString().substr(0, 30);
		p.version = j.get("version", "").asString().substr(0, 30);
		p.protocol = j["v"].asInt();
		// without vmin (the first boxes): only its v
		p.protocolMin = j["vmin"].isInt() ? j["vmin"].asInt() : p.protocol;
		// the receiver's software; without the field (older boxes) from the
		// version string: neutrino sends "neutrino <version>"
		p.system = j["system"].isString() ? j["system"].asString().substr(0, 20)
						  : j.get("version", "").asString().compare(0, 8, "neutrino") == 0 ? "neutrino" : "evo";
		p.features.clear();
		for (const auto &f : j["features"])
			if (f.isString() && p.features.size() < 64)
				p.features.push_back(f.asString().substr(0, 40));
		p.address = ipText(from); // where it came from, not what it says
		p.api = j.get("api", 8090).asInt();
		p.stream = j.get("stream", ts::STREAM_PORT).asInt();
		p.share = j.get("share", false).asBool();
		p.tuners = j["tuners"].isArray() ? j["tuners"] : Json::Value(Json::arrayValue);
		p.seen = Clock::now();
		if (refreshSaved("boxes", p))
			savedOld_ = true;
		if (refreshSaved("clients", p))
			savedOld_ = true;
		// written when a box comes only: two boxes with the same id (a
		// copied configuration) would write the flash every 5 s
		if (fresh && savedOld_) {
			savedOld_ = false;
			ctx_->settings().save(settings_);
		}
		for (auto it = lost_.begin(); it != lost_.end();)
			it = it->first.compare(0, id.size() + 1, id + "/") == 0 ? lost_.erase(it) : std::next(it);
		if (fresh) {
			ctx_->log().info("Box " + p.name + " (" + p.model + ", " + p.address + ") im Netz");
			announceNow_ = true; // so it knows this one at once
		}
	}

	/** m_ held */
	std::vector<RemoteTuner> listLocked()
	{
		std::vector<RemoteTuner> out;
		if (!useOn())
			return out;
		for (const auto &kv : peers_) {
			const Peer &p = kv.second;
			if (!p.online() || !p.compatible() || !p.share || !tokens_.count(p.id) || !savedBox(p.id).get("use", true).asBool())
				continue;
			for (const auto &t : p.tuners) {
				RemoteTuner r;
				r.box = p.id;
				r.boxName = p.name;
				r.tuner = t.get("tuner", -1).asInt();
				r.key = p.id + "/" + std::to_string(r.tuner);
				for (const auto &x : t["types"])
					r.types.push_back(x.asString());
				for (const auto &x : t["satellites"])
					r.satellites.push_back(x.asInt());
				r.free = t.get("free", false).asBool() && !lost_.count(r.key);
				out.push_back(r);
			}
		}
		return out;
	}

	void markLost(const std::string &key)
	{
		std::lock_guard<std::mutex> l(m_);
		lost_[key] = Clock::now();
	}

	/* --------------------------------------------- client: the TS pump */

	void pump(std::shared_ptr<Session> s, std::string pending)
	{
		evo::dvb::CatReader cat({});
		std::vector<uint16_t> ecm;
		auto sendPids = [&] {
			std::vector<uint16_t> pids;
			{
				std::lock_guard<std::mutex> l(s->pidsM);
				pids = s->pids;
			}
			// the demuxes' first: the other box takes 64
			if (!pids.empty() && !ecm.empty()) {
				auto add = [&pids](uint16_t p) {
					if (std::find(pids.begin(), pids.end(), p) == pids.end())
						pids.push_back(p);
				};
				for (auto p : ecm)
					add(p);
				add(evo::dvb::CAT_PID);
				for (auto p : cat.pids())
					add(p);
			}
			std::string line = "PIDS";
			for (auto p : pids)
				line += " " + std::to_string(p);
			return ts::sendAll(s->sock, line + "\n");
		};
		s->ciChanged = false;
		if (!sendPids())
			s->stop = true;
		std::vector<uint8_t> buf(pending.begin(), pending.end());
		std::vector<uint8_t> rx(128 * 1024);
		while (!s->stop) {
			pollfd p[2] = {{s->vt.fd(), POLLPRI, 0}, {s->sock, POLLIN, 0}};
			int r = poll(p, 2, 500);
			if (r < 0 && errno == EINTR)
				continue;
			if (r < 0)
				break;
			bool send = false;
			if (p[0].revents & POLLPRI) {
				std::vector<uint16_t> pids;
				if (s->vt.message(pids)) {
					std::lock_guard<std::mutex> l(s->pidsM);
					s->pids = pids;
					send = true;
				}
			}
			if (s->ciChanged.exchange(false)) {
				std::lock_guard<std::mutex> l(s->pidsM);
				cat = evo::dvb::CatReader(s->ciCaids);
				ecm = s->ciEcm;
				send = true;
			}
			if (send && !sendPids())
				break;
			if (p[1].revents & (POLLIN | POLLHUP | POLLERR)) {
				ssize_t n = recv(s->sock, rx.data(), rx.size(), 0);
				if (n <= 0)
					break;
				buf.insert(buf.end(), rx.begin(), rx.begin() + n);
				// whole packets, from a sync byte on
				size_t start = 0;
				while (start < buf.size() && buf[start] != 0x47)
					start++;
				size_t whole = (buf.size() - start) / 188 * 188;
				if (!ecm.empty() && cat.feed(buf.data() + start, whole) && !sendPids())
					break;
				if (whole && !s->vt.write(buf.data() + start, whole))
					break;
				buf.erase(buf.begin(), buf.begin() + start + whole);
			}
		}
		s->active = false;
		if (!s->stop) {
			// the other box ended it (took its tuner back, went away)
			ctx_->log().info("Remote-Tuner " + s->key + ": Stream beendet");
			markLost(s->key);
			Json::Value e;
			e["key"] = s->key;
			ctx_->events().publish("remote-tuner-lost", e);
			ping();
		}
	}

	void stopStream(Session &s)
	{
		s.stop = true;
		if (s.sock >= 0)
			shutdown(s.sock, SHUT_RDWR);
		if (s.pump.joinable())
			s.pump.join();
		if (s.sock >= 0)
			close(s.sock);
		s.sock = -1;
		s.active = false;
	}

	/** stream off, virtual frontend closed; false when there was none */
	bool dropSession(const std::string &key)
	{
		std::shared_ptr<Session> s;
		{
			std::lock_guard<std::mutex> l(m_);
			auto it = sessions_.find(key);
			if (it == sessions_.end())
				return false;
			s = it->second;
			sessions_.erase(it);
		}
		stopStream(*s);
		s->vt.close();
		return true;
	}

	/* ------------------------------------------- server: connections */

	void acceptLoop()
	{
		while (!quit_) {
			pollfd p = {listenFd_, POLLIN, 0};
			if (poll(&p, 1, 500) <= 0)
				continue;
			sockaddr_in from = {};
			socklen_t fl = sizeof from;
			int fd = accept4(listenFd_, (sockaddr *)&from, &fl, SOCK_CLOEXEC);
			if (fd < 0)
				continue;
			uint32_t addr = ntohl(from.sin_addr.s_addr);
			if (!ts::privateIPv4(addr)) {
				close(fd);
				continue;
			}
			std::lock_guard<std::mutex> l(connM_);
			if (conns_.size() > 16) {
				close(fd);
				continue;
			}
			auto done = std::make_shared<std::atomic<bool>>(false);
			conns_.emplace_back(std::thread([this, fd, addr, done] {
						    connection(fd, addr);
						    close(fd);
						    *done = true;
					    }),
					    done);
		}
	}

	void joinConnections(bool all)
	{
		std::lock_guard<std::mutex> l(connM_);
		for (auto it = conns_.begin(); it != conns_.end();)
			if (all || *it->second) {
				it->first.join();
				it = conns_.erase(it);
			} else
				++it;
	}

	static std::string errLine(const std::string &code, const std::string &message)
	{
		Json::Value e;
		e["error"] = code;
		e["message"] = message;
		return "ERR " + ts::compactJson(e) + "\n";
	}

	void connection(int fd, uint32_t addr)
	{
		timeval tv = {3, 0};
		setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
		std::string buf, line;
		if (!ts::readLine(fd, buf, line, 5000))
			return;
		size_t sp = line.find(' ');
		std::string cmd = line.substr(0, sp);
		Json::Value j;
		if (sp == std::string::npos || !ts::parseJson(line.substr(sp + 1), j) || !j.isObject()) {
			ts::sendAll(fd, errLine("bad-request", "unverständlich"));
			return;
		}
		if (cmd == "PAIR")
			ts::sendAll(fd, pairRequest(j));
		else if (cmd == "PIN")
			ts::sendAll(fd, pinCheck(j, addr));
		else if (cmd == "STREAM")
			stream(fd, j, buf);
		else
			ts::sendAll(fd, errLine("bad-request", "unbekannt: " + cmd));
	}

	std::string pairRequest(const Json::Value &j)
	{
		std::string id = j.get("id", "").asString(), name = j.get("name", "").asString().substr(0, 40);
		std::string text;
		{
			std::lock_guard<std::mutex> l(m_);
			if (!shareOn())
				return errLine("share-off", selfName() + " gibt keine Tuner frei");
			if (id.empty() || id.size() > 32)
				return errLine("bad-request", "id fehlt");
			if (pairs_.size() >= 4 && !pairs_.count(id))
				return errLine("busy", "zu viele Anfragen");
			std::string r = randomHex(4);
			PairRequest &p = pairs_[id];
			p.name = name.empty() ? id : name;
			p.pin = std::to_string(std::stoul(r, nullptr, 16) % 900000 + 100000);
			p.expires = Clock::now() + std::chrono::minutes(2);
			p.tries = 0;
			text = "Tuner-Sharing: " + p.name + " möchte die Tuner dieser Box nutzen. PIN: " + p.pin;
		}
		// the TV shows it while the PIN is valid; pinCheck replaces it
		pinMessage(id, text, 120);
		ctx_->log().info("Kopplungsanfrage von " + name);
		ping();
		return "OK\n";
	}

	/** event "message" of a pairing (key per box: a later one replaces it on the TV); seconds 0: the usual time */
	void pinMessage(const std::string &id, const std::string &text, int seconds)
	{
		Json::Value e;
		e["text"] = text;
		e["source"] = "tunershare";
		e["key"] = "tunershare-pin-" + id;
		if (seconds > 0)
			e["seconds"] = seconds;
		ctx_->events().publish("message", e);
	}

	std::string pinCheck(const Json::Value &j, uint32_t addr)
	{
		std::string id = j.get("id", "").asString(), pin = j.get("pin", "").asString(), name, oldToken;
		{
			std::lock_guard<std::mutex> l(m_);
			auto it = pairs_.find(id);
			if (it == pairs_.end() || Clock::now() > it->second.expires)
				return errLine("no-request", "keine Kopplungsanfrage (abgelaufen?)");
			if (it->second.pin != pin) {
				if (++it->second.tries >= 3) {
					std::string who = it->second.name;
					pairs_.erase(it);
					pinMessage(id, "Tuner-Sharing: Kopplung mit " + who + " verworfen (falsche PIN)", 0);
					return errLine("wrong-pin", "falsche PIN, Anfrage verworfen");
				}
				return errLine("wrong-pin", "falsche PIN");
			}
			name = it->second.name;
			pairs_.erase(it);
			oldToken = settings_["clients"][id].get("tokenId", "").asString();
		}
		// an API token of this box, through the core's own route (loopback)
		std::string api = "http://127.0.0.1:" + std::to_string(settings_.get("apiPort", 8090).asInt()) + "/api/tokens";
		if (!oldToken.empty())
			deleteToken(oldToken);
		Json::Value body;
		body["name"] = ("Tuner-Sharing: " + name).substr(0, 60);
		// the other box may lease tuners with it, nothing else
		body["routes"].append("POST /api/tunershare/lease");
		body["routes"].append("DELETE /api/tunershare/lease/*");
		evo::net::FetchOptions o;
		o.post = true;
		o.postBody = ts::compactJson(body);
		o.headers = {"Content-Type: application/json"};
		o.timeoutSeconds = 5;
		std::string out, err;
		Json::Value t;
		if (!evo::net::fetch(api, out, err, o) || !ts::parseJson(out, t) || t.get("token", "").asString().empty())
			return errLine("no-token", "kein Token angelegt: " + err);
		{
			std::lock_guard<std::mutex> l(m_);
			Json::Value &c = settings_["clients"][id];
			c["name"] = name;
			c["tokenId"] = t["id"];
			c["address"] = ipText(addr);
			auto p = peers_.find(id);
			if (p != peers_.end())
				refreshSaved("clients", p->second);
			ctx_->settings().save(settings_);
		}
		ctx_->log().info("Gekoppelt mit " + name + " (" + ipText(addr) + ")");
		pinMessage(id, "Tuner-Sharing: gekoppelt mit " + name, 0);
		ping();
		Json::Value a;
		a["token"] = t["token"];
		a["name"] = selfName();
		return "OK " + ts::compactJson(a) + "\n";
	}

	void deleteToken(const std::string &tokenId)
	{
		evo::net::FetchOptions o;
		o.method = "DELETE";
		o.timeoutSeconds = 5;
		std::string out, err;
		evo::net::fetch("http://127.0.0.1:" + std::to_string(settings_.get("apiPort", 8090).asInt()) + "/api/tokens/" + tokenId, out,
				err, o);
	}

	/** STREAM: the lease's TS until the other box closes, this box takes
	 *  the tuner back or the lease is ended */
	void stream(int fd, const Json::Value &j, std::string buf)
	{
		std::shared_ptr<Lease> le;
		{
			std::lock_guard<std::mutex> l(m_);
			auto it = leases_.find(j.get("lease", "").asString());
			if (it != leases_.end() && !it->second->claimed && it->second->key == j.get("key", "").asString()) {
				le = it->second;
				le->claimed = true;
			}
		}
		if (!le) {
			ts::sendAll(fd, errLine("no-lease", "unbekannte Leihe"));
			return;
		}
		ctx_->log().info("Tuner " + std::to_string(le->tl.tuner) + " an " + le->fromName + " (demux " + std::to_string(le->tl.demux) + ")");
		int snd = 2 << 20;
		setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &snd, sizeof snd);
		if (ts::sendAll(fd, "OK\n"))
			streamLoop(fd, *le, buf);
		{
			std::lock_guard<std::mutex> l(m_);
			leases_.erase(le->id);
		}
		tuners_->releaseShared(le->tl);
		ctx_->log().info("Tuner " + std::to_string(le->tl.tuner) + " von " + le->fromName + " zurück");
		announceNow_ = true;
		ping();
	}

	void streamLoop(int fd, Lease &le, std::string &buf)
	{
		evo::dvb::DemuxFilter f;
		std::set<uint16_t> cur;
		std::vector<uint8_t> data(188 * 512);
		auto setPids = [&](const std::set<uint16_t> &want) {
			if (want.empty()) {
				f.close();
			} else if (cur.empty() || !f.isOpen()) {
				std::vector<uint16_t> v(want.begin(), want.end());
				if (!f.open(le.tl.adapter, le.tl.demux) || !f.tsTap(v))
					ctx_->log().warn("Tuner-Sharing: " + f.error());
			} else {
				for (auto p : cur)
					if (!want.count(p))
						f.removePid(p);
				for (auto p : want)
					if (!cur.count(p))
						f.addPid(p);
			}
			cur = want;
		};
		while (!quit_ && !le.stop) {
			std::string line;
			while (buf.find('\n') != std::string::npos && ts::readLine(fd, buf, line, 0)) {
				if (line.compare(0, 4, "PIDS") != 0)
					continue;
				std::set<uint16_t> want;
				const char *s = line.c_str() + 4;
				char *e;
				for (long v; (v = strtol(s, &e, 10)), e != s; s = e)
					if (v >= 0 && v < 0x2000 && want.size() < 64)
						want.insert((uint16_t)v);
				setPids(want);
			}
			pollfd p[2] = {{fd, POLLIN, 0}, {f.isOpen() ? f.fd() : -1, POLLIN, 0}};
			int r = poll(p, 2, 500);
			if (r < 0 && errno == EINTR)
				continue;
			if (r < 0)
				break;
			if (p[0].revents & (POLLIN | POLLHUP | POLLERR)) {
				char b[2048];
				ssize_t n = recv(fd, b, sizeof b, 0);
				if (n <= 0)
					break; // the other box closed
				buf.append(b, (size_t)n);
				if (buf.size() > 65536)
					break;
			}
			if (f.isOpen() && (p[1].revents & POLLIN)) {
				ssize_t n = read(f.fd(), data.data(), data.size());
				if (n < 0 && (errno == EOVERFLOW || errno == EAGAIN || errno == EINTR))
					continue; // a burst lost: go on
				if (n <= 0)
					continue;
				if (!ts::sendAll(fd, std::string((const char *)data.data(), (size_t)n)))
					break; // too slow or gone
			}
		}
	}

	/* ------------------------------------------------------------ routes */

	Json::Value statusJson()
	{
		std::vector<evo::services::TunerInfo> info = tuners_->tunerInfo(); // not under m_
		std::lock_guard<std::mutex> l(m_);
		Json::Value j;
		j["id"] = selfId_;
		j["name"] = selfName();
		j["model"] = model_;
		j["version"] = version_;
		j["share"] = shareOn();
		j["use"] = useOn();
		j["vtuner"] = ts::haveVTuners();
		j["tuners"] = Json::Value(Json::arrayValue);
		for (const auto &t : info) {
			if (t.remote)
				continue;
			Json::Value x;
			x["tuner"] = t.tuner;
			x["name"] = t.name;
			x["state"] = t.state;
			x["offered"] = offered(t.tuner);
			for (const auto &ty : t.types)
				x["types"].append(ty);
			x["satellites"] = Json::Value(Json::arrayValue);
			for (int s : t.satellites)
				x["satellites"].append(s);
			j["tuners"].append(x);
		}
		j["boxes"] = Json::Value(Json::arrayValue);
		std::set<std::string> listed;
		auto boxJson = [&](const std::string &id) {
			Json::Value b;
			b["id"] = id;
			auto p = peers_.find(id);
			const Json::Value &s = settings_;
			const Json::Value &saved = savedBox(id), &client = s["clients"][id];
			b["name"] = p != peers_.end() ? p->second.name : saved.get("name", client.get("name", id)).asString();
			b["online"] = p != peers_.end() && p->second.online();
			b["paired"] = tokens_.count(id) > 0;
			b["client"] = client.isObject(); // it may use this box's tuners
			b["use"] = saved.get("use", true).asBool();
			b["pinWanted"] = pairing_.count(id) > 0;
			if (p != peers_.end()) {
				b["model"] = p->second.model;
				b["version"] = p->second.version;
				b["compatible"] = p->second.compatible();
				b["protocol"] = p->second.common(); // 0: none
				b["system"] = p->second.system;
				b["features"] = Json::Value(Json::arrayValue);
				for (const auto &f : p->second.features)
					b["features"].append(f);
				// which one needs an update: "this" or "other"
				if (!p->second.compatible())
					b["update"] = p->second.needsUpdate();
				b["address"] = p->second.address;
				b["share"] = p->second.share;
				b["lastSeen"] = (Json::Int64)std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - p->second.seen).count();
				Json::Value tl(Json::arrayValue);
				for (const auto &t : p->second.tuners) {
					Json::Value x = t;
					std::string key = id + "/" + std::to_string(t.get("tuner", -1).asInt());
					auto s = sessions_.find(key);
					x["inUse"] = s != sessions_.end() && s->second->active;
					tl.append(x);
				}
				b["tuners"] = tl;
			} else { // as last heard
				for (const char *k : {"address", "system"})
					if (saved[k].isString())
						b[k] = saved[k];
					else if (client[k].isString())
						b[k] = client[k];
			}
			if (!b["online"].asBool() && (b["paired"].asBool() || b["client"].asBool())) {
				std::string running = runningAt(id, b.get("address", "").asString());
				if (!running.empty())
					b["running"] = running;
			}
			return b;
		};
		for (const auto &kv : peers_)
			if (listed.insert(kv.first).second)
				j["boxes"].append(boxJson(kv.first));
		for (const auto &id : settings_["boxes"].getMemberNames())
			if (listed.insert(id).second)
				j["boxes"].append(boxJson(id));
		for (const auto &id : settings_["clients"].getMemberNames())
			if (listed.insert(id).second)
				j["boxes"].append(boxJson(id));
		j["clients"] = Json::Value(Json::arrayValue);
		for (const auto &id : settings_["clients"].getMemberNames()) {
			Json::Value c;
			c["id"] = id;
			c["name"] = settings_["clients"][id].get("name", id).asString();
			auto p = peers_.find(id);
			c["online"] = p != peers_.end() && p->second.online();
			// as last heard, or from pairing
			const Json::Value &saved = settings_["clients"][id];
			for (const char *k : {"address", "system"})
				if (saved[k].isString())
					c[k] = saved[k];
			if (!c["online"].asBool()) {
				std::string running = runningAt(id, c.get("address", "").asString());
				if (!running.empty())
					c["running"] = running;
			}
			Json::Value used(Json::arrayValue);
			for (const auto &kv : leases_)
				if (kv.second->from == id)
					used.append(kv.second->tl.tuner);
			c["tuners"] = used;
			j["clients"].append(c);
		}
		// who asked to pair: the PIN is on the TV only
		j["pairRequests"] = Json::Value(Json::arrayValue);
		for (const auto &kv : pairs_) {
			Json::Value r;
			r["id"] = kv.first;
			r["name"] = kv.second.name;
			r["expires"] = (Json::Int64)std::chrono::duration_cast<std::chrono::seconds>(kv.second.expires - Clock::now()).count();
			j["pairRequests"].append(r);
		}
		return j;
	}

	void routes(evo::Context &ctx)
	{
		auto &h = ctx.http();
		h.add("GET", "/tunershare", [this](const Request &) { return Response::json(statusJson()); });
		h.add("PUT", "/tunershare", [this](const Request &r) {
			if (!r.body.isObject())
				return Response::error(400, "bad-request", "Ungültige Einstellungen");
			{
				std::lock_guard<std::mutex> l(m_);
				for (const char *k : {"share", "use"})
					if (r.body.isMember(k))
						settings_[k] = r.body[k].asBool();
				if (r.body.isMember("offer")) {
					if (!r.body["offer"].isArray())
						return Response::error(400, "bad-offer", "offer: Liste der Tunernummern");
					Json::Value o(Json::arrayValue);
					for (const auto &x : r.body["offer"])
						if (x.isInt())
							o.append(x.asInt());
					settings_["offer"] = o;
				}
				if (r.body.isMember("name"))
					settings_["name"] = r.body["name"].asString().substr(0, 40);
				ctx_->settings().save(settings_);
			}
			announceNow_ = true;
			ctx_->events().publish("remote-tuners", Json::Value(Json::objectValue));
			ping();
			return Response::json(statusJson());
		});
		// pairing, on the box that wants to use the other one's tuners
		h.add("POST", "/tunershare/boxes/{id}/pair", [this](const Request &r) {
			Peer p;
			if (!peerOf(r.params.at("id"), p))
				return Response::error(404, "no-such-box", "Box nicht im Netz");
			if (!p.compatible())
				return Response::error(409, "incompatible", p.protocolMin > ts::PROTOCOL
										    ? "Diese Box braucht ein Update, um die Tuner von " + p.name + " zu nutzen"
										    : p.name + " braucht ein Update für das Tuner-Sharing mit dieser Box");
			Json::Value q, a;
			q["id"] = selfId_;
			q["name"] = selfName();
			std::string err;
			if (!ts::request(p.address, p.stream, "PAIR " + ts::compactJson(q), a, err))
				return Response::error(409, "pair-refused", p.name + ": " + err);
			{
				std::lock_guard<std::mutex> l(m_);
				pairing_.insert(p.id);
			}
			ping();
			return Response::json(statusJson());
		});
		h.add("POST", "/tunershare/boxes/{id}/pin", [this](const Request &r) {
			Peer p;
			if (!peerOf(r.params.at("id"), p))
				return Response::error(404, "no-such-box", "Box nicht im Netz");
			std::string pin = r.body.get("pin", "").asString();
			if (pin.size() != 6 || pin.find_first_not_of("0123456789") != std::string::npos)
				return Response::error(400, "bad-pin", "Die PIN hat sechs Ziffern");
			Json::Value q, a;
			q["id"] = selfId_;
			q["name"] = selfName();
			q["pin"] = pin;
			std::string err;
			if (!ts::request(p.address, p.stream, "PIN " + ts::compactJson(q), a, err) || a.get("token", "").asString().empty())
				return Response::error(403, "pin-refused", p.name + ": " + (err.empty() ? "kein Token" : err));
			ctx_->settings().setSecret("token." + p.id, a["token"].asString());
			{
				std::lock_guard<std::mutex> l(m_);
				tokens_[p.id] = a["token"].asString();
				pairing_.erase(p.id);
				settings_["boxes"][p.id]["name"] = a.get("name", p.name).asString();
				settings_["boxes"][p.id]["use"] = true;
				refreshSaved("boxes", p);
				ctx_->settings().save(settings_);
			}
			ctx_->log().info("Gekoppelt mit " + p.name);
			ctx_->events().publish("remote-tuners", Json::Value(Json::objectValue));
			ping();
			return Response::json(statusJson());
		});
		h.add("PUT", "/tunershare/boxes/{id}", [this](const Request &r) {
			const std::string &id = r.params.at("id");
			{
				std::lock_guard<std::mutex> l(m_);
				if (!tokens_.count(id))
					return Response::error(404, "not-paired", "Box nicht gekoppelt");
				if (r.body.isMember("use"))
					settings_["boxes"][id]["use"] = r.body["use"].asBool();
				ctx_->settings().save(settings_);
			}
			ctx_->events().publish("remote-tuners", Json::Value(Json::objectValue));
			ping();
			return Response::json(statusJson());
		});
		// forget a paired box (its token of the other box goes)
		h.add("DELETE", "/tunershare/boxes/{id}", [this](const Request &r) {
			const std::string id = r.params.at("id");
			{
				std::lock_guard<std::mutex> l(m_);
				if (!tokens_.count(id) && !settings_["boxes"].isMember(id))
					return Response::error(404, "not-paired", "Box nicht gekoppelt");
				tokens_.erase(id);
				settings_["boxes"].removeMember(id);
				pairing_.erase(id);
				ctx_->settings().save(settings_);
			}
			ctx_->settings().setSecret("token." + id, "");
			ctx_->events().publish("remote-tuners", Json::Value(Json::objectValue));
			ping();
			return Response::noContent();
		});
		// a box that uses this one: its token revoked, its streams end
		h.add("DELETE", "/tunershare/clients/{id}", [this](const Request &r) {
			const std::string id = r.params.at("id");
			std::string tokenId;
			{
				std::lock_guard<std::mutex> l(m_);
				if (!settings_["clients"].isMember(id))
					return Response::error(404, "no-such-client", "Unbekannte Box");
				tokenId = settings_["clients"][id].get("tokenId", "").asString();
				settings_["clients"].removeMember(id);
				ctx_->settings().save(settings_);
				for (auto &kv : leases_)
					if (kv.second->from == id)
						kv.second->stop = true;
			}
			if (!tokenId.empty())
				deleteToken(tokenId);
			ping();
			return Response::noContent();
		});
		// on the box that lends: called by the other box with its token
		h.add("POST", "/tunershare/lease", [this](const Request &r) { return leaseRequest(r.body); });
		h.add("DELETE", "/tunershare/lease/{id}", [this](const Request &r) {
			std::shared_ptr<Lease> le;
			{
				std::lock_guard<std::mutex> l(m_);
				auto it = leases_.find(r.params.at("id"));
				if (it == leases_.end())
					return Response::error(404, "no-lease", "Unbekannte Leihe");
				le = it->second;
				le->stop = true;
				if (!le->claimed)
					leases_.erase(it);
				else
					le = nullptr; // the stream's thread gives it back
			}
			if (le)
				tuners_->releaseShared(le->tl);
			return Response::noContent();
		});
	}

	bool peerOf(const std::string &id, Peer &out)
	{
		std::lock_guard<std::mutex> l(m_);
		auto it = peers_.find(id);
		if (it == peers_.end() || !it->second.online())
			return false;
		out = it->second;
		return true;
	}

	Response leaseRequest(const Json::Value &b)
	{
		std::string from = b.get("from", "").asString(), fromName;
		// the version the asking box talks in (without one: 1, the first boxes)
		int v = b.get("v", 1).asInt();
		if (v < ts::PROTOCOL_MIN || v > ts::PROTOCOL)
			return Response::error(409, "incompatible", "Protokollversion " + std::to_string(v) + " nicht unterstützt (" +
								 std::to_string(ts::PROTOCOL_MIN) + "–" + std::to_string(ts::PROTOCOL) + ")");
		std::vector<int> allowed;
		std::vector<evo::services::TunerInfo> info = tuners_->tunerInfo();
		{
			std::lock_guard<std::mutex> l(m_);
			if (!shareOn())
				return Response::error(403, "share-off", selfName() + " gibt keine Tuner frei");
			if (!settings_["clients"].isMember(from))
				return Response::error(403, "not-paired", "Box nicht gekoppelt");
			fromName = settings_["clients"][from].get("name", from).asString();
			int want = b.get("tuner", -1).asInt();
			if (want >= 0 && offered(want))
				allowed.push_back(want);
			for (const auto &t : info)
				if (!t.remote && t.tuner != want && offered(t.tuner))
					allowed.push_back(t.tuner);
		}
		Transponder tp;
		if (!ts::tpFromJson(b["tp"], tp))
			return Response::error(400, "bad-tp", "Transponder fehlt");
		// the channel as this box knows it: its own tuning data
		evo::services::Channel c;
		if (channels_ && b.isMember("channel") && channels_->find(b["channel"].asString(), c) && c.source != "iptv" && c.tp.frequency)
			tp = c.tp;
		auto le = std::make_shared<Lease>();
		std::string err;
		if (allowed.empty() || !tuners_->leaseShared(tp, allowed, le->tl, err))
			return Response::error(409, "no-tuner", allowed.empty() ? "kein Tuner freigegeben" : err);
		le->v = v;
		le->id = randomHex(8);
		le->key = randomHex(16);
		le->from = from;
		le->fromName = fromName;
		le->created = Clock::now();
		{
			std::lock_guard<std::mutex> l(m_);
			leases_[le->id] = le;
		}
		announceNow_ = true;
		Json::Value j;
		j["lease"] = le->id;
		j["key"] = le->key;
		j["tuner"] = le->tl.tuner;
		j["stream"] = ts::STREAM_PORT;
		return Response::json(j, 201);
	}
};

} // namespace

EVO_MODULE(TunershareModule)
