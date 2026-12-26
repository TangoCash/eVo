#include "slots.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <regex>
#include <sstream>
#include <unistd.h>

namespace evo {
namespace multiboot {

namespace {

/** the value of the parameter `key` (a word of its own), "" without */
std::string param(const std::string &line, const std::string &key)
{
	for (size_t p = line.find(key + "="); p != std::string::npos; p = line.find(key + "=", p + 1)) {
		// hd6x: "bootargs=root=/dev/…"
		if (p && !strchr(" \t\n'\"=", line[p - 1]))
			continue;
		p += key.size() + 1;
		return line.substr(p, line.find_first_of(" \t\r\n'\"", p) - p);
	}
	return "";
}

const std::regex &boxmode()
{
	static const std::regex re("([A-Za-z0-9_-]+_4\\.boxmode=)([0-9]+)");
	return re;
}

std::string value(const std::string &text, const std::string &key)
{
	std::istringstream in(text);
	std::string l;
	while (std::getline(in, l)) {
		if (l.compare(0, key.size() + 1, key + "=") != 0)
			continue;
		l = l.substr(key.size() + 1);
		while (!l.empty() && (isspace((unsigned char)l.back()) || l.back() == '"' || l.back() == '\''))
			l.pop_back();
		while (!l.empty() && (l[0] == '"' || l[0] == '\''))
			l.erase(0, 1);
		return l;
	}
	return "";
}

/** "20261210…" → "2026-12-10" */
std::string date(const std::string &d)
{
	if (d.size() < 8 || d.compare(0, 2, "20") != 0 || !std::all_of(d.begin(), d.begin() + 8, [](unsigned char c) { return isdigit(c); }))
		return "";
	const int m = atoi(d.substr(4, 2).c_str()), t = atoi(d.substr(6, 2).c_str());
	return m >= 1 && m <= 12 && t >= 1 && t <= 31 ? d.substr(0, 4) + "-" + d.substr(4, 2) + "-" + d.substr(6, 2) : "";
}

} // namespace

Target target(const std::string &line)
{
	Target t;
	t.root = param(line, "root");
	t.subdir = param(line, "rootsubdir");
	std::smatch m;
	if (std::regex_search(line, m, boxmode()))
		t.mode = m[2];
	return t;
}

std::vector<Slot> slots(const std::map<std::string, std::string> &files)
{
	static const std::regex name("STARTUP_(?:LINUX_)?([0-9]{1,2})(?:_BOXMODE_([0-9]+))?");
	std::map<int, Slot> found;
	for (const auto &f : files) {
		std::smatch m;
		if (!std::regex_match(f.first, m, name))
			continue;
		const Target t = target(f.second);
		const int n = atoi(m[1].str().c_str());
		if (t.root.empty() || !n)
			continue;
		Slot &s = found[n];
		if (s.files.empty())
			s.target = t;
		else if (!(s.target == t))
			continue; // two files that contradict each other: the first counts
		s.number = n;
		s.files.emplace(t.mode, f.second);
	}
	std::vector<Slot> out;
	for (auto &s : found)
		out.push_back(std::move(s.second));
	return out;
}

int slotOf(const std::vector<Slot> &s, const Target &t)
{
	for (const auto &x : s)
		if (x.target == t)
			return x.number;
	return 0;
}

std::vector<std::string> Slot::modes() const
{
	// one of 1 and 12 can be made the other; anything else (e4hdultra,
	// protek4k: 5) is as it is
	if (files.count("1") || files.count("12"))
		return {"1", "12"};
	return {};
}

std::string Slot::startup(const std::string &mode) const
{
	auto f = files.find(mode);
	if (f != files.end())
		return f->second;
	const auto m = modes();
	f = files.count("1") ? files.find("1") : files.begin();
	return std::find(m.begin(), m.end(), mode) != m.end() ? withMode(f->second, mode) : f->second;
}

std::string withMode(const std::string &line, const std::string &mode)
{
	if ((mode != "1" && mode != "12") || !std::regex_search(line, boxmode()))
		return line;
	std::string s = std::regex_replace(line, std::regex("\\s*brcm_cma=[^\\s']+"), "");
	s = std::regex_replace(s, std::regex("'\\s+root="), "'root=");
	s = std::regex_replace(s, boxmode(), "$01" + mode);
	if (mode == "12")
		s = std::regex_replace(s, std::regex("'\\s*root="), "'brcm_cma=520M@248M brcm_cma=192M@768M root=", std::regex_constants::format_first_only);
	return s;
}

Image image(const std::function<std::string(const std::string &)> &read)
{
	Image i;
	// enigma2 images of today
	std::string t = read("usr/lib/enigma.info");
	i.name = value(t, "displaydistro");
	if (i.name.empty())
		i.name = value(t, "distro");
	if (!i.name.empty()) {
		i.version = value(t, "imgversion");
		if (i.version.empty())
			i.version = value(t, "imageversion");
		i.date = date(value(t, "compiledate"));
		return i;
	}
	// neutrino images, older enigma2 ones
	for (const char *f : {"etc/image-version", "var/etc/image-version", ".version", "var/etc/.version"}) {
		t = read(f);
		i.name = value(t, "distro");
		if (i.name.empty())
			i.name = value(t, "creator");
		if (i.name.empty())
			continue;
		i.version = value(t, "imageversion");
		// "9202612202612101941": type, version, then the time built
		const std::string v = value(t, "version");
		if (v.size() >= 12)
			i.date = date(v.substr(v.size() - 12));
		if (i.date.empty())
			i.date = date(value(t, "date"));
		return i;
	}
	t = read("etc/os-release");
	i.name = value(t, "NAME");
	i.version = value(t, "VERSION_ID");
	return i;
}

std::string within(const std::string &root, const std::string &path)
{
	std::vector<std::string> todo, done;
	auto push = [&todo](const std::string &p) { // in front, first part last
		std::vector<std::string> v;
		std::istringstream in(p);
		std::string x;
		while (std::getline(in, x, '/'))
			if (!x.empty() && x != ".")
				v.push_back(x);
		todo.insert(todo.end(), v.rbegin(), v.rend());
	};
	auto full = [&root, &done] {
		std::string s = root == "/" ? "" : root;
		for (const auto &d : done)
			s += "/" + d;
		return s.empty() ? std::string("/") : s;
	};
	push(path);
	for (int links = 0; !todo.empty();) {
		const std::string x = todo.back();
		todo.pop_back();
		if (x == "..") {
			if (!done.empty())
				done.pop_back();
			continue;
		}
		done.push_back(x);
		char b[1024];
		const ssize_t n = readlink(full().c_str(), b, sizeof b);
		if (n <= 0 || n >= (ssize_t)sizeof b)
			continue;
		if (++links > 20)
			return "";
		done.pop_back();
		if (b[0] == '/')
			done.clear();
		push(std::string(b, (size_t)n));
	}
	return full();
}

} // namespace multiboot
} // namespace evo
