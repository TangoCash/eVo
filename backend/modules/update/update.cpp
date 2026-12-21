// The update module: evo's own updates, the way neutrino-images ships its
// addons. The lists named in /var/etc/update.urls (neutrino's) and in the
// setting "lists" hold lines
//   <address of the .bin> <version string> <md5> <description…>
// (make/flash-updates.mk, u-update-bin); an evo package is one whose file
// name has "-evo" (package/evo/backend/evo-update.mk: "<image>-evo.bin", type A,
// version string A<major><minor><YYYYMMDDHHMM>, the description "evo
// YY.MM.build [...] Addon"). Newer than the installed /usr/share/evo/version
// ("YY.MM.build YYYYMMDDHHMM": evo's version, the date of the build; an older
// one holds the date alone) by the date = available; shown is the version.
//
// Checked a minute after the start, then every 12 hours and on
// POST /update/check. Event "update" {available, version, description}
// (the system module shows it in /system). Installing — event
// "update-install" from POST /system/update, or POST /update/install —
// as neutrino installs a .bin: download, md5, unpack (temp_inst/, on the
// root filesystem), ctrl/preinstall.sh, each file of temp_inst/inst/
// renamed over the old one, ctrl/postinstall.sh; then evod and the
// browser restart (start_evo's exit action).
//
// GET /update → {available, version, description, state, error};
// state idle | checking | downloading | installing | failed | installed.
#include "module.h"
#include "fetch.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <sstream>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

using evo::Request;
using evo::Response;

const char *kVersionFile = "/usr/share/evo/version";
const char *kActionFile = "/tmp/evo.exit-action";

std::string readLine(const std::string &p)
{
	std::ifstream f(p);
	std::string l;
	std::getline(f, l);
	while (!l.empty() && (l.back() == '\r' || l.back() == ' '))
		l.pop_back();
	return l;
}

/** "A1234202612130300" → "202612130300" (the date at the end) */
std::string dateOf(const std::string &versionString)
{
	if (versionString.size() < 12)
		return "";
	std::string d = versionString.substr(versionString.size() - 12);
	for (char c : d)
		if (c < '0' || c > '9')
			return "";
	return d;
}

std::string pretty(const std::string &d)
{
	return d.size() == 12 ? d.substr(0, 4) + "-" + d.substr(4, 2) + "-" + d.substr(6, 2) + " " + d.substr(8, 2) + ":" + d.substr(10, 2) : d;
}

/** the first word that is a version "YY.MM.build" ("26.12.3"), or "" */
std::string versionIn(const std::string &text)
{
	std::istringstream in(text);
	for (std::string w; in >> w;) {
		size_t a = w.find('.'), b = w.find('.', a + 1);
		if (a != 2 || b != 5 || b + 1 >= w.size() || w.find('.', b + 1) != std::string::npos)
			continue;
		bool digits = true;
		for (size_t i = 0; i < w.size(); i++)
			if (i != a && i != b && !isdigit((unsigned char)w[i]))
				digits = false;
		if (digits)
			return w;
	}
	return "";
}

/** what to show of a version file's line or an offer: the version, else the date */
std::string shown(const std::string &version, const std::string &date)
{
	return !version.empty() ? version : pretty(date);
}

/** a shell argument in single quotes */
std::string q(const std::string &s)
{
	std::string o = "'";
	for (char c : s)
		o += c == '\'' ? std::string("'\\''") : std::string(1, c);
	return o + "'";
}

int run(const std::string &cmd) { return system(cmd.c_str()); }

std::string md5sum(const std::string &path)
{
	FILE *p = popen(("md5sum " + q(path) + " 2>/dev/null").c_str(), "r");
	if (!p)
		return "";
	char b[64] = "";
	if (!fgets(b, sizeof b, p))
		b[0] = 0;
	pclose(p);
	std::string s = b;
	return s.substr(0, s.find(' '));
}

/** http(s) through libcurl; "/path" or file:///path read directly (the
 *  image's libcurl has no file protocol): lists and packages on a stick */
bool get(const std::string &url, std::string &out, std::string &err, const evo::net::FetchOptions &o)
{
	std::string path = url.rfind("file://", 0) == 0 ? url.substr(7) : url[0] == '/' ? url : "";
	if (path.empty())
		return evo::net::fetch(url, out, err, o);
	std::ifstream f(path, std::ios::binary);
	if (!f) {
		err = path + ": nicht lesbar";
		return false;
	}
	std::stringstream s;
	s << f.rdbuf();
	out = s.str();
	return true;
}

struct Offer {
	std::string url, date, md5, desc, version;
};

class UpdateModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "update";
		i.title = "Software-Update";
		i.version = "0.1";
		i.uses = {"system"};
		i.features = {"update"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		readInstalled();
		token_ = ctx.events().subscribe("update-install", [this](const Json::Value &) { ask(true); });
		ctx.http().add("GET", "/update", [this](const Request &) { return Response::json(statusJson()); });
		ctx.http().add("POST", "/update/check", [this](const Request &) {
			ask(false);
			return Response::json(statusJson());
		});
		ctx.http().add("POST", "/update/install", [this](const Request &) {
			{
				std::lock_guard<std::mutex> l(m_);
				if (offer_.url.empty())
					return Response::error(409, "no-update", "Kein Update verfügbar");
			}
			ask(true);
			return Response::json(statusJson());
		});
		running_ = true;
		thread_ = std::thread([this] { loop(); });
		return true;
	}

	void stop() override
	{
		{
			std::lock_guard<std::mutex> l(m_);
			running_ = false;
		}
		cv_.notify_all();
		if (thread_.joinable())
			thread_.join();
		ctx_->events().unsubscribe(token_);
	}

private:
	void ask(bool install)
	{
		std::lock_guard<std::mutex> l(m_);
		(install ? installWanted_ : checkWanted_) = true;
		cv_.notify_all();
	}

	Json::Value statusJson()
	{
		std::lock_guard<std::mutex> l(m_);
		Json::Value j;
		j["available"] = !offer_.url.empty();
		if (!offer_.url.empty()) {
			j["version"] = shown(offer_.version, offer_.date);
			j["description"] = offer_.desc;
		}
		j["installed"] = installed_.empty() ? "unbekannt" : shown(installedVersion_, installed_);
		j["state"] = state_;
		if (!error_.empty())
			j["error"] = error_;
		return j;
	}

	void setState(const std::string &s, const std::string &err = "")
	{
		std::lock_guard<std::mutex> l(m_);
		state_ = s;
		error_ = err;
	}

	void publish()
	{
		Json::Value e = statusJson();
		ctx_->events().publish("update", e);
	}

	std::vector<std::string> lists()
	{
		std::vector<std::string> v;
		std::ifstream f("/var/etc/update.urls");
		std::string line;
		while (std::getline(f, line)) {
			while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
				line.pop_back();
			if (!line.empty() && line[0] != '#')
				v.push_back(line);
		}
		// a named copy: a range-for over load()["lists"] would walk a
		// member of a temporary that is already gone
		const Json::Value s = ctx_->settings().load();
		for (const auto &u : s["lists"])
			v.push_back(u.asString());
		return v;
	}

	/** the newest evo package of all lists */
	void check()
	{
		setState("checking");
		Offer best;
		std::string lastErr;
		for (const auto &list : lists()) {
			std::string body, err;
			evo::net::FetchOptions o;
			o.timeoutSeconds = 20;
			o.maxBytes = 1u << 20;
			if (!get(list, body, err, o)) {
				lastErr = list + ": " + err;
				continue;
			}
			std::istringstream in(body);
			std::string line;
			while (std::getline(in, line)) {
				std::istringstream l(line);
				Offer x;
				std::string vs;
				if (!(l >> x.url >> vs >> x.md5))
					continue;
				std::getline(l, x.desc);
				x.desc.erase(0, x.desc.find_first_not_of(' '));
				std::string file = x.url.substr(x.url.rfind('/') + 1);
				if (file.find("-evo") == std::string::npos || file.size() < 4 || file.compare(file.size() - 4, 4, ".bin") != 0)
					continue;
				x.date = dateOf(vs);
				x.version = versionIn(x.desc);
				if (!x.date.empty() && x.md5.size() == 32 && x.date > best.date)
					best = x;
			}
		}
		bool newer = !best.url.empty() && (installed_.empty() || best.date > installed_);
		ctx_->log().info("Update-Suche: " + std::to_string(lists().size()) + " Listen, neuestes evo-Paket " +
				  (best.url.empty() ? std::string("keins") : best.date) + (lastErr.empty() ? "" : ", " + lastErr));
		{
			std::lock_guard<std::mutex> l(m_);
			offer_ = newer ? best : Offer();
			state_ = "idle";
			error_ = best.url.empty() ? lastErr : "";
		}
		if (newer)
			ctx_->log().info("Update verfügbar: " + pretty(best.date) + " (" + best.desc + ")");
		publish();
	}

	void install()
	{
		Offer o;
		{
			std::lock_guard<std::mutex> l(m_);
			o = offer_;
		}
		if (o.url.empty())
			return;
		setState("downloading");
		publish();
		// unpacked on the root filesystem: files are renamed into place
		// (a running evod or module cannot be written into)
		const std::string bin = "/tmp/evo-update.bin", dir = "/.evo-update";
		std::string data, err;
		evo::net::FetchOptions fo;
		fo.timeoutSeconds = 600;
		fo.maxBytes = 256u << 20;
		if (!get(o.url, data, err, fo)) {
			fail("Download: " + err);
			return;
		}
		{
			FILE *f = fopen(bin.c_str(), "wb");
			bool ok = f && fwrite(data.data(), 1, data.size(), f) == data.size();
			if (f)
				ok = fclose(f) == 0 && ok;
			if (!ok) {
				fail("Kein Platz in /tmp");
				return;
			}
		}
		data.clear();
		if (md5sum(bin) != o.md5) {
			unlink(bin.c_str());
			fail("Prüfsumme stimmt nicht");
			return;
		}
		setState("installing");
		publish();
		ctx_->log().info("Update " + pretty(o.date) + " wird installiert");
		run("rm -rf " + q(dir));
		mkdir(dir.c_str(), 0755);
		if (run("tar -xzf " + q(bin) + " -C " + q(dir)) != 0 || access((dir + "/temp_inst/inst").c_str(), F_OK) != 0) {
			run("rm -rf " + q(dir) + " " + q(bin));
			fail("Paket lässt sich nicht entpacken");
			return;
		}
		std::string ctrl = dir + "/temp_inst/ctrl";
		if (access((ctrl + "/preinstall.sh").c_str(), F_OK) == 0)
			run("sh " + q(ctrl + "/preinstall.sh"));
		// directories first, then every file renamed over the old one
		int r = run("cd " + q(dir + "/temp_inst/inst") +
			    " && find . -type d | while read d; do mkdir -p \"/${d#./}\"; done"
			    " && find . ! -type d | while read f; do mv -f \"$f\" \"/${f#./}\" || exit 1; done");
		if (access((ctrl + "/postinstall.sh").c_str(), F_OK) == 0)
			run("sh " + q(ctrl + "/postinstall.sh"));
		run("rm -rf " + q(dir) + " " + q(bin) + "; sync");
		if (r != 0) {
			fail("Kopieren fehlgeschlagen");
			return;
		}
		{
			std::lock_guard<std::mutex> l(m_);
			readInstalled();
			if (installed_.empty()) {
				installed_ = o.date;
				installedVersion_ = o.version;
			}
			offer_ = Offer();
			state_ = "installed";
		}
		publish();
		ctx_->log().info("Update installiert, evo startet neu");
		if (getenv("EVO_SUPERVISED")) {
			if (FILE *f = fopen(kActionFile, "w")) {
				fputs("restart\n", f);
				fclose(f);
			}
		}
	}

	void fail(const std::string &why)
	{
		ctx_->log().warn("Update: " + why);
		setState("failed", why);
		publish();
	}

	void loop()
	{
		std::unique_lock<std::mutex> l(m_);
		auto next = std::chrono::steady_clock::now() + std::chrono::minutes(1);
		while (running_) {
			cv_.wait_until(l, next, [this] { return !running_ || checkWanted_ || installWanted_; });
			if (!running_)
				break;
			bool inst = installWanted_;
			checkWanted_ = installWanted_ = false;
			l.unlock();
			if (inst)
				install();
			else
				check();
			l.lock();
			if (!inst)
				next = std::chrono::steady_clock::now() + std::chrono::hours(12);
		}
	}

	evo::Context *ctx_ = nullptr;
	evo::Events::Token token_ = 0;
	std::mutex m_;
	std::condition_variable cv_;
	bool running_ = false, checkWanted_ = false, installWanted_ = false;
	std::thread thread_;
	Offer offer_;
	std::string installed_, installedVersion_, state_ = "idle", error_;

	void readInstalled()
	{
		std::string l = readLine(kVersionFile);
		installed_ = dateOf(l);
		installedVersion_ = versionIn(l);
	}
};

} // namespace

EVO_MODULE(UpdateModule)
