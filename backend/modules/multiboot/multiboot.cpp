// The multiboot module: the images in the box's boot slots, and which one
// starts next. Rules and file format: slots.h.
//
// GET /multiboot reads the boot partition and each slot's image (partitions
// not mounted are mounted read-only for that moment), POST
// /multiboot/select writes STARTUP. The restart itself is the system
// module's POST /system/reboot.
//
// The feature "multiboot" is there on boxes with two slots or more. Not
// handled: Vu+ boxes booted by enigma2's kexec (their STARTUP files lie in
// the first image) and boxes with a dual boot flag.
#include "module.h"
#include "slots.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace {

using evo::Request;
using evo::Response;
namespace mb = evo::multiboot;

std::string readFile(const std::string &path, size_t max = 16384)
{
	struct stat st;
	if (path.empty() || stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
		return "";
	std::ifstream in(path, std::ios::binary);
	std::string s(max, '\0');
	in.read(&s[0], (std::streamsize)max);
	s.resize((size_t)in.gcount());
	return s;
}

bool isDir(const std::string &p)
{
	struct stat st;
	return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool isBlock(const std::string &p, dev_t &dev)
{
	struct stat st;
	if (stat(p.c_str(), &st) != 0 || !S_ISBLK(st.st_mode))
		return false;
	dev = st.st_rdev;
	return true;
}

/** a partition mounted in /tmp while this lives */
class TempMount {
public:
	TempMount(const std::string &dev, const char *type, unsigned long flags, const char *data)
	{
		char d[] = "/tmp/evo-mount-XXXXXX";
		if (!mkdtemp(d))
			return;
		dir_ = d;
		mounted_ = mount(dev.c_str(), d, type, flags | MS_NOATIME, data) == 0;
	}
	~TempMount()
	{
		if (mounted_)
			umount2(dir_.c_str(), MNT_DETACH);
		if (!dir_.empty())
			rmdir(dir_.c_str());
	}
	TempMount(const TempMount &) = delete;
	TempMount &operator=(const TempMount &) = delete;
	const std::string &dir() const { return dir_; }
	bool ok() const { return mounted_; }

private:
	std::string dir_;
	bool mounted_ = false;
};

/** the STARTUP files of a directory */
std::map<std::string, std::string> startupFiles(const std::string &dir)
{
	std::map<std::string, std::string> r;
	DIR *d = opendir(dir.c_str());
	if (!d)
		return r;
	while (dirent *e = readdir(d))
		if (!strncmp(e->d_name, "STARTUP", 7))
			r[e->d_name] = readFile(dir + "/" + e->d_name);
	closedir(d);
	return r;
}

/** calls `fn` with the boot partition's directory; false without one.
 *  /boot in the images of the hd5x and Vu+ boxes, else the partition by the
 *  names it has on hd6x ("bootoptions") and the others */
template <class F> bool withBoot(bool write, F fn)
{
	if (access("/boot/STARTUP", F_OK) == 0) {
		fn(std::string("/boot"));
		return true;
	}
	for (const char *dev : {"/dev/block/by-name/bootoptions", "/dev/block/by-name/boot", "/dev/block/by-name/startup", "/dev/block/by-name/others",
				"/dev/disk/by-partlabel/bootoptions", "/dev/disk/by-partlabel/boot", "/dev/mmcblk0p1", "/dev/mmcblk1p1"}) {
		dev_t id;
		if (!isBlock(dev, id))
			continue;
		TempMount m(dev, "vfat", write ? 0 : MS_RDONLY, nullptr);
		if (!m.ok() || access((m.dir() + "/STARTUP").c_str(), F_OK) != 0)
			continue;
		fn(m.dir());
		return true;
	}
	return false;
}

/** the mounted directory of `root`/`subdir`, "" when it is not mounted */
std::string mountedAt(dev_t dev, const std::string &subdir)
{
	std::ifstream in("/proc/self/mountinfo");
	std::string l;
	while (std::getline(in, l)) {
		// 36 35 98:0 /linuxrootfs2 /mnt/linuxrootfs2 rw …
		std::istringstream s(l);
		std::string id, parent, num, root, at;
		s >> id >> parent >> num >> root >> at;
		if (num != std::to_string(major(dev)) + ":" + std::to_string(minor(dev)))
			continue;
		if (root == "/" + subdir)
			return at;
		if (root == "/" && isDir(at + "/" + subdir))
			return (at == "/" ? "" : at) + "/" + subdir;
	}
	return "";
}

bool looksLikeImage(const std::string &root)
{
	for (const char *f : {"sbin/init", "bin/busybox", "bin/sh", "lib/systemd/systemd", "init"})
		if (access(mb::within(root, f).c_str(), F_OK) == 0)
			return true;
	return false;
}

class MultibootModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		static const bool there = available();
		evo::ModuleInfo i;
		i.name = "multiboot";
		i.title = "Multiboot (Image beim Start wählen)";
		i.version = "1.0";
		if (there)
			i.features = {"multiboot"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		ctx.http().add("GET", "/multiboot", [this](const Request &) {
			std::lock_guard<std::mutex> l(m_);
			return Response::json(status());
		});
		ctx.http().add("POST", "/multiboot/select", [this](const Request &r) { return select(r.body); });
		return true;
	}

	void stop() override {}

private:
	static bool available()
	{
		dev_t id;
		if (readFile("/proc/cmdline").find("kexec=1") != std::string::npos || isBlock("/dev/block/by-name/flag", id))
			return false;
		size_t n = 0;
		withBoot(false, [&n](const std::string &dir) { n = mb::slots(startupFiles(dir)).size(); });
		return n > 1;
	}

	/** the image of a slot; false: there is none */
	static bool look(const mb::Slot &s, bool current, mb::Image &img)
	{
		auto read = [&img](const std::string &root) {
			if (!looksLikeImage(root))
				return false;
			img = mb::image([&root](const std::string &f) { return readFile(mb::within(root, f)); });
			return true;
		};
		if (current)
			return read("/");
		dev_t dev;
		if (!isBlock(s.target.root, dev))
			return false;
		const std::string at = mountedAt(dev, s.target.subdir);
		if (!at.empty())
			return read(at);
		// noload: a journal is left alone, nothing is written
		TempMount m(s.target.root, "ext4", MS_RDONLY, "noload");
		if (!m.ok()) // mounted already, but without that directory; or no ext4
			return false;
		return read(s.target.subdir.empty() ? m.dir() : m.dir() + "/" + s.target.subdir);
	}

	/** m_ held */
	Json::Value status()
	{
		std::map<std::string, std::string> files;
		withBoot(false, [&files](const std::string &dir) { files = startupFiles(dir); });
		const auto all = mb::slots(files);
		const auto running = mb::target(readFile("/proc/cmdline")), next = mb::target(files["STARTUP"]);
		const int cur = mb::slotOf(all, running), nxt = mb::slotOf(all, next);
		Json::Value j;
		j["current"] = cur;
		j["next"] = nxt;
		if (!running.mode.empty())
			j["mode"] = running.mode;
		if (!next.mode.empty())
			j["nextMode"] = next.mode;
		j["slots"] = Json::Value(Json::arrayValue);
		for (const auto &s : all) {
			mb::Image img;
			Json::Value x;
			x["number"] = s.number;
			x["empty"] = !look(s, s.number == cur, img);
			x["name"] = img.name;
			x["version"] = img.version;
			if (!img.date.empty())
				x["date"] = img.date;
			x["modes"] = Json::Value(Json::arrayValue);
			for (const auto &m : s.modes())
				x["modes"].append(m);
			j["slots"].append(x);
		}
		return j;
	}

	Response select(const Json::Value &b)
	{
		if (!b["slot"].isInt() || (b.isMember("mode") && !b["mode"].isString()))
			return Response::error(400, "bad-value", "slot: Zahl; mode: \"1\" oder \"12\"");
		const int slot = b["slot"].asInt();
		std::string mode = b.get("mode", "").asString(), err;
		std::lock_guard<std::mutex> l(m_);
		const auto running = mb::target(readFile("/proc/cmdline"));
		int status = 404;
		const bool boot = withBoot(true, [&](const std::string &dir) {
			const auto all = mb::slots(startupFiles(dir));
			err = "Diesen Slot gibt es nicht";
			for (const auto &s : all) {
				if (s.number != slot)
					continue;
				const auto modes = s.modes();
				if (!mode.empty() && std::find(modes.begin(), modes.end(), mode) == modes.end()) {
					status = 400;
					err = "Diesen Boxmode gibt es hier nicht";
					return;
				}
				mb::Image img;
				if (!look(s, s.target == running, img)) {
					status = 409;
					err = "In diesem Slot ist kein Image";
					return;
				}
				const std::string text = s.startup(mode.empty() ? running.mode : mode);
				err.clear();
				if (!write(dir + "/STARTUP", text, err))
					status = 500;
				return;
			}
		});
		if (!boot)
			return Response::error(500, "no-boot-partition", "Boot-Partition nicht lesbar");
		if (!err.empty()) {
			ctx_->log().warn("Slot " + std::to_string(slot) + ": " + err);
			return Response::error(status, status == 404 ? "no-slot" : status == 409 ? "empty" : status == 400 ? "bad-value" : "io", err);
		}
		ctx_->log().info("Nächster Start: Slot " + std::to_string(slot));
		return Response::json(this->status());
	}

	/** in place, as enigma2 and neutrino do: the loader's own FAT reader is
	 *  known to cope with that. Read back; the old content when it failed */
	static bool write(const std::string &path, const std::string &text, std::string &err)
	{
		const std::string old = readFile(path);
		if (old == text)
			return true;
		if (put(path, text, err) && readFile(path) == text)
			return true;
		if (err.empty())
			err = "STARTUP nicht richtig geschrieben";
		std::string e;
		if (!old.empty())
			put(path, old, e);
		return false;
	}

	static bool put(const std::string &path, const std::string &text, std::string &err)
	{
		const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
		bool ok = fd >= 0 && ::write(fd, text.data(), text.size()) == (ssize_t)text.size() && fsync(fd) == 0;
		if (!ok)
			err = "STARTUP: " + std::string(strerror(errno));
		if (fd >= 0 && close(fd) != 0)
			ok = false;
		sync();
		return ok;
	}

	evo::Context *ctx_ = nullptr;
	std::mutex m_;
};

} // namespace

EVO_MODULE(MultibootModule)
