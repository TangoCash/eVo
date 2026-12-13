// The media module: the files on the box's media and network mounts,
// played through the player module (service "playback", libeplayer3).
//
// GET /media?path= lists a directory: {entries: [{name, path, kind, size,
// mtime}], parent}; without a path the mounted media (mount points under
// /media and /mnt, from /proc/mounts). Only paths below one of them are
// listed or played (realpath, so no "..", no symlinks out).
// POST /media/play {path} plays a video or audio file, from where it was
// stopped the last time (positions.json in the module's data directory,
// the last 300 files; the "playback" end event brings the position).
#include "module.h"
#include "evo/services/playback.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <vector>

namespace {

using evo::Request;
using evo::Response;

std::string lower(std::string s)
{
	for (auto &c : s)
		c = (char)tolower((unsigned char)c);
	return s;
}

std::string kindOf(const std::string &name)
{
	static const std::set<std::string> video = {"ts", "mkv", "mp4", "avi", "mov", "m2ts", "mts", "mpg", "mpeg", "webm",
						    "flv", "wmv", "m4v", "vob", "divx", "3gp", "trp", "iso"};
	static const std::set<std::string> audio = {"mp3", "flac", "ogg", "oga", "m4a", "aac", "wav", "opus", "wma", "ac3", "dts", "mka"};
	static const std::set<std::string> image = {"jpg", "jpeg", "png", "gif", "bmp", "webp"};
	auto dot = name.rfind('.');
	if (dot == std::string::npos)
		return "other";
	std::string e = lower(name.substr(dot + 1));
	if (video.count(e))
		return "video";
	if (audio.count(e))
		return "audio";
	if (image.count(e))
		return "image";
	return "other";
}

/** "\040" etc. in /proc/mounts */
std::string unescapeMount(const std::string &s)
{
	std::string o;
	for (size_t i = 0; i < s.size(); i++) {
		if (s[i] == '\\' && i + 3 < s.size() && isdigit((unsigned char)s[i + 1])) {
			o += (char)strtol(s.substr(i + 1, 3).c_str(), nullptr, 8);
			i += 3;
		} else
			o += s[i];
	}
	return o;
}

struct Root {
	std::string path, name;
};

std::vector<Root> roots()
{
	std::vector<Root> r;
	std::ifstream f("/proc/mounts");
	std::string dev, mp, type;
	std::string line;
	std::set<std::string> seen;
	while (std::getline(f, line)) {
		std::istringstream l(line);
		if (!(l >> dev >> mp >> type))
			continue;
		mp = unescapeMount(mp);
		if ((mp.rfind("/media/", 0) != 0 && mp.rfind("/mnt/", 0) != 0) || type == "tmpfs" || type == "autofs" || seen.count(mp))
			continue;
		// the box's own flash (multiboot partitions under /mnt) is no medium
		if (dev.rfind("/dev/mmcblk", 0) == 0 || dev.rfind("/dev/mtdblock", 0) == 0 || dev == "ubi0:rootfs")
			continue;
		seen.insert(mp);
		std::string base = mp.substr(mp.rfind('/') + 1);
		std::string name = base == "hdd" ? "Festplatte" : base == "usb" ? "USB-Speicher" : base;
		if (type == "nfs" || type == "nfs4" || type == "cifs" || type == "smb3")
			name += " (Netzwerk)";
		r.push_back({mp, name});
	}
	return r;
}

class MediaModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "media";
		i.title = "Mediathek (Dateien)";
		i.version = "0.1";
		i.depends = {"player"};
		i.features = {"media"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		playback_ = ctx.services().get<evo::services::Playback>("playback");
		if (!playback_)
			return false;
		posPath_ = ctx.dataDir() + "/positions.json";
		loadPositions();
		token_ = ctx.events().subscribe("playback", [this](const Json::Value &e) {
			if (e.get("active", false).asBool() || e.get("kind", "").asString() != "media")
				return;
			std::string p = e.get("ref", "").asString();
			int64_t pos = e.get("position", 0).asInt64(), dur = e.get("duration", 0).asInt64();
			// to the end (or nearly): next time from the start
			if (e.get("reason", "").asString() == "ended" || (dur && pos > dur - 30))
				pos = 0;
			std::lock_guard<std::mutex> l(m_);
			if (pos > 0)
				positions_[p] = {pos, (int64_t)time(nullptr)};
			else
				positions_.erase(p);
			savePositions();
		});
		routes(ctx.http());
		return true;
	}

	void stop() override
	{
		if (ctx_)
			ctx_->events().unsubscribe(token_);
		ctx_ = nullptr;
	}

private:
	/** `path` resolved and below a mounted medium, else "" */
	static std::string allowed(const std::string &path)
	{
		char buf[PATH_MAX];
		if (!realpath(path.c_str(), buf))
			return "";
		std::string p = buf;
		for (const auto &r : roots())
			if (p == r.path || p.rfind(r.path + "/", 0) == 0)
				return p;
		return "";
	}

	static bool isRoot(const std::string &p)
	{
		for (const auto &r : roots())
			if (p == r.path)
				return true;
		return false;
	}

	Json::Value list(const std::string &path, std::string &err)
	{
		Json::Value out;
		Json::Value entries(Json::arrayValue);
		if (path.empty()) {
			for (const auto &r : roots()) {
				Json::Value e;
				e["name"] = r.name;
				e["path"] = r.path;
				e["kind"] = "dir";
				struct statvfs v;
				if (statvfs(r.path.c_str(), &v) == 0)
					e["size"] = (Json::Int64)((uint64_t)v.f_blocks * v.f_frsize);
				entries.append(e);
			}
			out["path"] = "";
			out["entries"] = entries;
			return out;
		}
		std::string p = allowed(path);
		if (p.empty()) {
			err = "Kein Pfad auf einem Datenträger";
			return Json::Value();
		}
		DIR *d = opendir(p.c_str());
		if (!d) {
			err = p + ": " + strerror(errno);
			return Json::Value();
		}
		while (struct dirent *de = readdir(d)) {
			std::string n = de->d_name;
			if (n.empty() || n[0] == '.' || n == "lost+found")
				continue;
			std::string fp = p + "/" + n;
			struct stat st;
			if (stat(fp.c_str(), &st) != 0)
				continue;
			Json::Value e;
			e["name"] = n;
			e["path"] = fp;
			if (S_ISDIR(st.st_mode))
				e["kind"] = "dir";
			else {
				e["kind"] = kindOf(n);
				e["size"] = (Json::Int64)st.st_size;
			}
			e["mtime"] = (Json::Int64)st.st_mtime;
			entries.append(e);
		}
		closedir(d);
		out["path"] = p;
		out["entries"] = entries;
		out["parent"] = isRoot(p) ? "" : p.substr(0, p.rfind('/'));
		return out;
	}

	void loadPositions()
	{
		std::ifstream f(posPath_);
		Json::Value j;
		Json::CharReaderBuilder b;
		std::string err;
		if (!f || !Json::parseFromStream(b, f, &j, &err))
			return;
		for (const auto &k : j.getMemberNames())
			positions_[k] = {j[k].get("position", 0).asInt64(), j[k].get("at", 0).asInt64()};
	}

	// m_ held; the newest 300
	void savePositions()
	{
		if (positions_.size() > 300) {
			std::vector<std::pair<int64_t, std::string>> by;
			for (auto &p : positions_)
				by.push_back({p.second.second, p.first});
			std::sort(by.begin(), by.end());
			for (size_t i = 0; i + 300 < by.size(); i++)
				positions_.erase(by[i].second);
		}
		Json::Value j(Json::objectValue);
		for (auto &p : positions_) {
			j[p.first]["position"] = (Json::Int64)p.second.first;
			j[p.first]["at"] = (Json::Int64)p.second.second;
		}
		Json::StreamWriterBuilder w;
		std::string tmp = posPath_ + ".tmp";
		std::ofstream(tmp) << Json::writeString(w, j);
		rename(tmp.c_str(), posPath_.c_str());
	}

	void routes(evo::Router &h)
	{
		h.add("GET", "/media", [this](const Request &r) {
			auto it = r.query.find("path");
			std::string err;
			Json::Value v = list(it == r.query.end() ? "" : it->second, err);
			if (v.isNull())
				return Response::error(404, "no-dir", err);
			return Response::json(v);
		});
		h.add("POST", "/media/play", [this](const Request &r) {
			std::string p = allowed(r.body.get("path", "").asString());
			struct stat st;
			if (p.empty() || stat(p.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
				return Response::error(404, "no-file", "Datei nicht gefunden");
			std::string kind = kindOf(p);
			if (kind != "video" && kind != "audio")
				return Response::error(415, "not-playable", "Dieser Dateityp wird nicht abgespielt");
			evo::services::PlayRequest q;
			q.url = p;
			q.kind = "media";
			q.ref = p;
			std::string name = p.substr(p.rfind('/') + 1);
			q.title = name.substr(0, name.rfind('.'));
			{
				std::lock_guard<std::mutex> l(m_);
				auto it = positions_.find(p);
				if (it != positions_.end())
					q.startSeconds = it->second.first;
			}
			if (r.body.isMember("start"))
				q.startSeconds = r.body["start"].asInt64();
			std::string err;
			if (!playback_->play(q, err))
				return Response::error(500, "playback", err);
			return Response::noContent();
		});
	}

	evo::Context *ctx_ = nullptr;
	evo::services::Playback *playback_ = nullptr;
	evo::Events::Token token_ = 0;
	std::string posPath_;
	std::mutex m_;
	std::map<std::string, std::pair<int64_t, int64_t>> positions_; // path → position, when
};

} // namespace

EVO_MODULE(MediaModule)
