#include "storage.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace evo {
namespace storage {

namespace {

bool starts(const std::string &s, const char *p) { return s.rfind(p, 0) == 0; }
bool temporary(const std::string &s) { return s.size() > 4 && s.compare(s.size() - 4, 4, ".tmp") == 0; }
bool onMedia(const std::string &path) { return starts(path, "/media/") || starts(path, "/mnt/"); }

std::string procMounts()
{
	std::ifstream f("/proc/mounts");
	std::stringstream s;
	s << f.rdbuf();
	return s.str();
}

struct Entry {
	std::string name;
	bool dir = false, link = false;
	struct stat st;
};

/** files (links to files too) and real subdirectories */
std::vector<Entry> entries(const std::string &dir)
{
	std::vector<Entry> out;
	DIR *d = opendir(dir.c_str());
	if (!d)
		return out;
	while (struct dirent *e = readdir(d)) {
		Entry x;
		x.name = e->d_name;
		const std::string p = dir + "/" + x.name;
		if (x.name == "." || x.name == ".." || lstat(p.c_str(), &x.st) != 0)
			continue;
		x.link = S_ISLNK(x.st.st_mode);
		if (x.link && stat(p.c_str(), &x.st) != 0)
			continue;
		x.dir = S_ISDIR(x.st.st_mode);
		if ((x.dir && !x.link) || S_ISREG(x.st.st_mode))
			out.push_back(x);
	}
	closedir(d);
	return out;
}

bool copyFile(const std::string &from, const std::string &to, int64_t mtime)
{
	const std::string tmp = to + ".tmp";
	FILE *in = fopen(from.c_str(), "rb");
	if (!in)
		return errno == ENOENT; // deleted meanwhile
	FILE *out = fopen(tmp.c_str(), "wb");
	if (!out) {
		const int e = errno;
		fclose(in);
		errno = e;
		return false;
	}
	char b[65536];
	bool ok = true;
	int e = 0;
	for (size_t n; ok && (n = fread(b, 1, sizeof b, in)) > 0;)
		if (fwrite(b, 1, n, out) != n) {
			ok = false;
			e = errno;
		}
	if (ferror(in)) {
		ok = false;
		e = EIO;
	}
	fclose(in);
	if (fclose(out) != 0 && ok) {
		ok = false;
		e = errno;
	}
	if (ok) {
		struct timespec t[2] = {};
		t[0].tv_sec = t[1].tv_sec = (time_t)mtime;
		utimensat(AT_FDCWD, tmp.c_str(), t, 0);
		ok = rename(tmp.c_str(), to.c_str()) == 0;
		e = errno;
	}
	if (!ok)
		unlink(tmp.c_str());
	errno = e;
	return ok;
}

} // namespace

std::vector<Disk> parseDisks(const std::string &mounts)
{
	std::vector<Disk> out;
	std::set<std::string> seen;
	std::istringstream f(mounts);
	std::string line;
	while (std::getline(f, line)) {
		std::istringstream l(line);
		std::string dev, mp, type, opts;
		if (!(l >> dev >> mp >> type >> opts))
			continue;
		// a mount point with a blank (\040) is no place for evo's files
		if (!onMedia(mp) || mp.find('\\') != std::string::npos || !starts(dev, "/dev/") || !seen.insert(mp).second)
			continue;
		// the box's own flash (multiboot partitions under /mnt)
		if (starts(dev, "/dev/mmcblk") || starts(dev, "/dev/mtdblock"))
			continue;
		if (opts == "ro" || starts(opts, "ro,"))
			continue;
		out.push_back({mp, mp.substr(mp.rfind('/') + 1)});
	}
	return out;
}

std::vector<Disk> disks() { return parseDisks(procMounts()); }

Json::Value options(const std::string &sub)
{
	Json::Value a(Json::arrayValue);
	for (const auto &d : disks()) {
		Json::Value x;
		x["path"] = d.mount + "/" + sub;
		x["name"] = d.name;
		a.append(x);
	}
	return a;
}

bool validDir(const std::string &path)
{
	if (!onMedia(path) || path.size() > 200 || (path + "/").find("/../") != std::string::npos || (path + "/").find("/./") != std::string::npos ||
	    path.find("//") != std::string::npos || path.back() == '/')
		return false;
	for (unsigned char c : path)
		if (c < 0x21 || c == 0x7f || c == '\\' || c == '"')
			return false;
	return std::count(path.begin(), path.end(), '/') >= 3; // not the mount point itself
}

std::string usable(const std::string &want, const std::string &flash)
{
	if (want.empty())
		return flash;
	if (!onMedia(want))
		return want;
	// a link such as /media/hdd counts as what it points to
	std::string top = want.substr(0, want.find('/', want.find('/', 1) + 1));
	char real[PATH_MAX];
	if (realpath(top.c_str(), real))
		top = real;
	std::istringstream f(procMounts());
	std::string dev, mp, rest;
	while (f >> dev >> mp && std::getline(f, rest))
		if (mp == top)
			return want;
	return flash;
}

void mkdirs(const std::string &p)
{
	for (size_t i = 1; i <= p.size(); i++)
		if (i == p.size() || p[i] == '/')
			mkdir(p.substr(0, i).c_str(), 0755);
}

int64_t treeSize(const std::string &dir)
{
	int64_t n = 0;
	for (const auto &e : entries(dir))
		n += e.dir ? treeSize(dir + "/" + e.name) : (int64_t)e.st.st_size;
	return n;
}

bool copyTree(const std::string &from, const std::string &to, const Accept &accept, std::string &err)
{
	for (const auto &e : entries(from)) {
		const std::string src = from + "/" + e.name, dst = to + "/" + e.name;
		if (e.dir) {
			mkdir(dst.c_str(), 0755);
			if (!copyTree(src, dst, accept, err))
				return false;
			continue;
		}
		struct stat have;
		if (temporary(e.name) || (accept && !accept(e.name)) || (stat(dst.c_str(), &have) == 0 && have.st_mtime >= e.st.st_mtime))
			continue;
		if (!copyFile(src, dst, e.st.st_mtime)) {
			err = dst + ": " + strerror(errno);
			return false;
		}
	}
	return true;
}

bool moveTree(const std::string &from, const std::string &to, const Accept &accept, const std::function<void()> &commit, std::string &err)
{
	if (from == to)
		return true;
	mkdirs(to);
	if (access(to.c_str(), W_OK) != 0) {
		err = to + ": " + strerror(errno);
		return false;
	}
	if (!copyTree(from, to, accept, err))
		return false;
	commit();
	std::string late;
	copyTree(from, to, accept, late);
	clearTree(from, accept);
	return true;
}

void adopt(const std::string &old, const std::string &now)
{
	std::string err;
	if (old != now && access(old.c_str(), F_OK) == 0 && copyTree(old, now, nullptr, err)) {
		clearTree(old, nullptr);
		rmdir(old.c_str());
	}
}

void clearTree(const std::string &dir, const Accept &accept)
{
	for (const auto &e : entries(dir)) {
		const std::string p = dir + "/" + e.name;
		if (e.dir) {
			clearTree(p, accept);
			rmdir(p.c_str()); // only when empty
		} else if (!accept || accept(e.name))
			unlink(p.c_str());
	}
}

} // namespace storage
} // namespace evo
