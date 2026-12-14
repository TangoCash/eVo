// The ca-ci module: the box's common interface slots (/dev/ci0, ci1, …)
// with the EN 50221 stack of en50221.cpp (taken from libstb-hal's libdvbci,
// enigma2's; without CI+): the CAM's name, its CAIDs, its menus (MMI) and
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
// input back. Untested with a CAM (none at hand on the hd51).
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
#include <functional>
#include <deque>
#include <fcntl.h>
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

/** the live service from the "pmt" event */
struct Service {
	bool valid = false;
	std::string channelId;
	int frontend = 0;
	std::vector<uint8_t> pmt;
	std::vector<uint16_t> caids; // of its ECM PIDs
	uint16_t pmtPid = 0, sid = 0;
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
	std::string routedChannel;
	std::vector<uint8_t> sentPmt;         // the CA PMT the CAM has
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
		for (int n = 0; n < 8; n++) {
			std::string in = "/proc/stb/tsmux/input" + std::to_string(n);
			if (readProc(in).rfind("CI", 0) == 0)
				writeProc(in, std::string(1, (char)('A' + n)));
		}
		for (auto &sp : slots_) {
			Slot &s = *sp;
			s.stack.write = [&s](const std::vector<uint8_t> &t) { s.out.push_back(t); };
			s.stack.changed = [this] { changed_ = true; };
			s.stack.log = [this, i = s.index](const std::string &m) { ctx_->log().info("CI " + std::to_string(i) + ": " + m); };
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
			for (const auto &p : evo::dvb::ecmPids(s.pmt))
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
		if (s.routedFrontend != v.frontend) {
			unroute(s);
			std::string letter(1, (char)('A' + v.frontend));
			bool ok = writeProc("/proc/stb/tsmux/ci" + std::to_string(s.index) + "_input", letter) &&
				  writeProc("/proc/stb/tsmux/input" + std::to_string(v.frontend), "CI" + std::to_string(s.index));
			if (!ok)
				ctx_->log().warn("CI " + std::to_string(s.index) + ": /proc/stb/tsmux lässt sich nicht setzen");
			s.routedFrontend = v.frontend;
		}
		evo::dvb::CaPmtParams p;
		p.listManagement = evo::dvb::CAPMT_ONLY;
		p.cmdId = 0x01; // ok_descrambling
		p.pmtPid = v.pmtPid;
		p.ci = true;
		auto apdu = evo::dvb::buildCaPmt(v.pmt, p);
		if (!apdu.empty() && apdu != s.sentPmt) {
			s.stack.sendCaPmt(apdu);
			s.sentPmt = apdu;
		}
		if (s.routedChannel != v.channelId) {
			s.routedChannel = v.channelId;
			ctx_->log().info("CI " + std::to_string(s.index) + ": entschlüsselt " + v.channelId);
			changed_ = true;
		}
	}

	void unroute(Slot &s)
	{
		if (s.routedFrontend < 0)
			return;
		writeProc("/proc/stb/tsmux/input" + std::to_string(s.routedFrontend), std::string(1, (char)('A' + s.routedFrontend)));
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
				if (liveChanged_ || changed_ || readyNow != wasReady_) {
					liveChanged_ = false;
					wasReady_ = readyNow;
					assign();
				}
			}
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
	evo::Events::Token pmtToken_ = 0, tunedToken_ = 0;
	std::mutex m_;
	Json::Value settings_;
	std::vector<std::unique_ptr<Slot>> slots_;
	Service live_;
	bool liveChanged_ = false, wasReady_ = false;
	std::atomic<bool> changed_{false};
	std::atomic<bool> running_{false};
	std::thread thread_;
};

} // namespace

EVO_MODULE(CiModule)
