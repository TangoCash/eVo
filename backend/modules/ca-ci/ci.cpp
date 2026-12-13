// The ca-ci module: the box's common interface slots (/dev/ci0, ci1, …).
// So far it only finds out whether a CAM is in a slot, the way libstb-hal's
// common/ca_ci.cpp does: reset the slot (ioctl 0), and a CAM that is there
// starts talking (the link layer's first TPDU arrives, POLLIN); POLLPRI
// says a module came or went, then the slot is reset and watched again.
// The EN 50221 stack (sessions, application info with the CAM's name, CA
// manager, MMI, CI+) is not there yet: a CAM shows as present, not ready,
// and nothing is descrambled through it. Without /dev/ci0 the module does
// not start.
//
// API: GET /ca/ci → [{slot, present, ready, name?}]; event "ci" with that
// list on each change.
#include "module.h"

#include <atomic>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

using evo::Request;
using evo::Response;

struct Slot {
	int index = 0;
	std::string dev;
	int fd = -1;
	bool present = false;
	int quiet = 0; // polls without a word since the last reset
};

class CiModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "ca-ci";
		i.title = "CI-Schächte";
		i.version = "0.1";
		i.depends = {"dvb"};
		i.features = {"ci"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		for (int i = 0; i < 4; i++) {
			std::string d = "/dev/ci" + std::to_string(i);
			if (access(d.c_str(), F_OK) != 0)
				break;
			Slot s;
			s.index = i;
			s.dev = d;
			slots_.push_back(s);
		}
		if (slots_.empty()) {
			ctx.log().info("kein CI-Schacht (/dev/ci0)");
			return false;
		}
		for (auto &s : slots_) {
			s.fd = ::open(s.dev.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
			if (s.fd < 0)
				ctx.log().warn(s.dev + " lässt sich nicht öffnen");
			else
				::ioctl(s.fd, 0); // reset: a CAM in the slot answers
		}
		ctx.http().add("GET", "/ca/ci", [this](const Request &) { return Response::json(slotsJson()); });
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
		for (auto &s : slots_)
			if (s.fd >= 0)
				::close(s.fd);
		slots_.clear();
	}

private:
	Json::Value slotsJson()
	{
		std::lock_guard<std::mutex> l(m_);
		Json::Value a(Json::arrayValue);
		for (const auto &s : slots_) {
			Json::Value j;
			j["slot"] = s.index;
			j["present"] = s.present;
			j["ready"] = false; // no EN 50221 stack yet
			a.append(j);
		}
		return a;
	}

	void run()
	{
		while (running_) {
			std::vector<struct pollfd> p;
			for (auto &s : slots_)
				p.push_back({s.fd, (short)(s.fd >= 0 ? POLLIN | POLLPRI : 0), 0});
			int r = ::poll(p.data(), p.size(), 500);
			bool changed = false;
			{
				std::lock_guard<std::mutex> l(m_);
				for (size_t i = 0; i < slots_.size(); i++) {
					Slot &s = slots_[i];
					if (s.fd < 0)
						continue;
					short ev = r > 0 ? p[i].revents : 0;
					if (ev & POLLIN) {
						unsigned char b[4096];
						if (::read(s.fd, b, sizeof b) > 0) {
							s.quiet = 0;
							if (!s.present) {
								s.present = true;
								changed = true;
								ctx_->log().info("CI " + std::to_string(s.index) + ": Modul gesteckt (noch ohne CI-Protokoll)");
							}
						}
					} else if (ev & POLLPRI) {
						// a module came or went: reset and listen again
						::ioctl(s.fd, 0);
						s.quiet = 0;
						if (s.present) {
							s.present = false;
							changed = true;
							ctx_->log().info("CI " + std::to_string(s.index) + ": Modul gezogen");
						}
					} else if (s.present && ++s.quiet > 60) {
						// half a minute without a word: reset and see whether
						// it answers (the module was pulled without POLLPRI)
						s.quiet = 0;
						s.present = false;
						::ioctl(s.fd, 0);
						changed = true;
					}
				}
			}
			if (changed) {
				Json::Value e;
				e["slots"] = slotsJson();
				ctx_->events().publish("ci", e);
			}
		}
	}

	evo::Context *ctx_ = nullptr;
	std::mutex m_;
	std::vector<Slot> slots_;
	std::atomic<bool> running_{false};
	std::thread thread_;
};

} // namespace

EVO_MODULE(CiModule)
