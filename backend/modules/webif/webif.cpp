// The webif module: what the web interface (/webif/ of the interface's
// files, ui/src/webif) needs besides the API the other modules offer.
//
// POST /api/webif/key {code, hold}: a key of linux/input.h pressed on the
//   remote: written into the remote's input device (as the kernel's driver
//   would), so evo-browser, which grabbed it, takes it like a real press -
//   in the interface or an open HbbTV application alike. hold: ms held
//   (auto-repeat as the kernel sends it), default a short press. The
//   device: the setting "device", else the first /dev/input/event* whose
//   name has "remote", else event0.
// GET /api/webif/screenshot: the screen as PNG (evo-grab: video, OSD and
//   the browser's views), 1280x720.
// POST /api/webif/message {text}: event "message" {text}; the interface
//   shows it as a notice.
#include "module.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <linux/input.h>
#include <mutex>
#include <sstream>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>

namespace {

using evo::Request;
using evo::Response;

class WebifModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "webif";
		i.title = "Weboberfläche";
		i.version = "0.1";
		i.features = {"webif"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		auto &h = ctx.http();
		h.add("POST", "/webif/key", [this](const Request &r) {
			int code = r.body.get("code", -1).asInt();
			int hold = std::max(0, std::min(5000, r.body.get("hold", 0).asInt()));
			if (code <= 0 || code >= KEY_MAX)
				return Response::error(400, "bad-key", "code fehlt oder ist kein Tastencode");
			std::string err;
			if (!press(code, hold, err))
				return Response::error(500, "input", err);
			return Response::noContent();
		});
		h.add("GET", "/webif/screenshot", [this](const Request &) {
			std::lock_guard<std::mutex> l(grabM_);
			const char *file = "/tmp/webif-screen.png";
			unlink(file);
			if (system("evo-grab -q -o /tmp/webif-screen.png") != 0)
				return Response::error(500, "grab", "evo-grab ist gescheitert");
			std::ifstream f(file, std::ios::binary);
			if (!f)
				return Response::error(500, "grab", "kein Bild");
			std::ostringstream s;
			s << f.rdbuf();
			Response res;
			res.contentType = "image/png";
			res.raw = s.str();
			return res;
		});
		h.add("POST", "/webif/message", [this](const Request &r) {
			std::string text = r.body.get("text", "").asString();
			if (text.empty() || text.size() > 500)
				return Response::error(400, "bad-text", "text fehlt oder ist zu lang (500 Zeichen)");
			Json::Value e;
			e["text"] = text;
			ctx_->events().publish("message", e);
			ctx_->log().info("Nachricht: " + text);
			return Response::noContent();
		});
		return true;
	}

	void stop() override { ctx_ = nullptr; }

private:
	std::string device()
	{
		Json::Value s = ctx_->settings().load();
		std::string d = s.get("device", "").asString();
		if (!d.empty())
			return d;
		DIR *dir = opendir("/dev/input");
		std::string found;
		if (dir) {
			struct dirent *e;
			while (!found.size() && (e = readdir(dir))) {
				if (strncmp(e->d_name, "event", 5))
					continue;
				std::string p = std::string("/dev/input/") + e->d_name;
				int fd = open(p.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
				if (fd < 0)
					continue;
				char name[128] = "";
				ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
				close(fd);
				if (strcasestr(name, "remote"))
					found = p;
			}
			closedir(dir);
		}
		return found.empty() ? "/dev/input/event0" : found;
	}

	static bool event(int fd, int type, int code, int value)
	{
		struct input_event e;
		memset(&e, 0, sizeof(e));
		gettimeofday(&e.time, nullptr);
		e.type = type;
		e.code = code;
		e.value = value;
		return write(fd, &e, sizeof(e)) == (ssize_t)sizeof(e);
	}

	bool press(int code, int hold, std::string &err)
	{
		// one key at a time: a press and its release belong together
		std::lock_guard<std::mutex> l(keyM_);
		std::string dev = device();
		int fd = open(dev.c_str(), O_WRONLY | O_CLOEXEC);
		if (fd < 0) {
			err = dev + ": " + strerror(errno);
			return false;
		}
		bool ok = event(fd, EV_KEY, code, 1) && event(fd, EV_SYN, SYN_REPORT, 0);
		if (ok && hold > 250) {
			// auto-repeat as the kernel sends it: after 250 ms, every 100 ms
			std::this_thread::sleep_for(std::chrono::milliseconds(250));
			for (int t = 250; ok && t < hold; t += 100) {
				ok = event(fd, EV_KEY, code, 2) && event(fd, EV_SYN, SYN_REPORT, 0);
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
			}
		} else if (ok)
			std::this_thread::sleep_for(std::chrono::milliseconds(std::max(hold, 60)));
		ok = event(fd, EV_KEY, code, 0) && event(fd, EV_SYN, SYN_REPORT, 0) && ok;
		if (!ok)
			err = dev + ": " + strerror(errno);
		close(fd);
		return ok;
	}

	evo::Context *ctx_ = nullptr;
	std::mutex keyM_, grabM_;
};

} // namespace

EVO_MODULE(WebifModule)
