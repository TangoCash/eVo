// The recordings module: records DVB services to .ts files, keeps the
// timers, lists and plays the recordings.
//
// Recording: a tuner from the dvb module (service "tuners",
// leaseRecording: the one already on the transponder or a free one, on a
// demux of its own), PAT/PMT read there, then a TS tap on the service's
// PIDs into "<dir>/<channel>_<title>_<YYYYMMDD_HHMMSS>.ts" (recorder.cpp).
// Beside it "<same>.json" (evo: title, channel, start, duration, resume
// position) and "<same>.xml" as neutrino writes it, so neutrino's movie
// browser knows the recording too. Recordings neutrino made (.ts + .xml)
// show up as well; positions go into the .json, the .xml stays as it is.
//
// Timers: /var/tuxbox/evo/recordings/timers.json; a scheduler thread starts
// and stops them each second. Repeating timers (daily, Mon–Fri, weekly)
// come back for their next day. A zap timer asks the dvb module for the
// channel (event "zap-request").
//
// Playing goes through the player module (service "playback"); where it
// stopped comes back with its "playback" event and is the resume position.
//
// Timeshift (POST /timeshift, PAUSE on live TV): the live channel is
// recorded like a recording (its tuner shared, the softcam on its demux)
// into "<timeshiftDir>/timeshift.ts" (default "<dir>/.timeshift") and
// played from there as it grows (kind "timeshift", libeplayer3's
// progressive mode), standing still on the first picture: live TV pauses.
// Play goes on delayed, the seek keys move within what is recorded. When
// that playback ends — STOP/BACK, a zap (live TV takes the decoders back)
// — the recording ends and the file is deleted. GET /timeshift {active,
// channelId, start, seconds}; DELETE /timeshift ends it.
//
// Locking: m_ guards the lists and is never held while calling another
// module (dvb, player), whose events may come back into this module.
#include "module.h"
#include "neutrino.h"
#include "recorder.h"
#include "streamrec.h"
#include "evo/services/channels.h"
#include "evo/services/epg.h"
#include "evo/services/playback.h"
#include "evo/services/tuners.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <dirent.h>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <pugixml.hpp>
#include <sstream>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <thread>
#include <unistd.h>

namespace {

using evo::Request;
using evo::Response;
using evo::services::Channel;

int64_t now() { return (int64_t)time(nullptr); }

/** FNV-1a 64 of the file name: a recording's id, stable over restarts */
std::string idOf(const std::string &name)
{
	uint64_t h = 1469598103934665603ull;
	for (unsigned char c : name) {
		h ^= c;
		h *= 1099511628211ull;
	}
	char b[20];
	snprintf(b, sizeof b, "%016llx", (unsigned long long)h);
	return b;
}

std::string readFile(const std::string &path)
{
	std::ifstream f(path, std::ios::binary);
	std::stringstream s;
	s << f.rdbuf();
	return s.str();
}

bool writeFileAtomic(const std::string &path, const std::string &data)
{
	std::string tmp = path + ".tmp";
	FILE *f = fopen(tmp.c_str(), "wb");
	if (!f)
		return false;
	bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
	ok = fclose(f) == 0 && ok;
	if (!ok || rename(tmp.c_str(), path.c_str()) != 0) {
		unlink(tmp.c_str());
		return false;
	}
	return true;
}

Json::Value parseJson(const std::string &s)
{
	Json::Value v;
	Json::CharReaderBuilder b;
	std::string err;
	std::unique_ptr<Json::CharReader> r(b.newCharReader());
	if (s.empty() || !r->parse(s.data(), s.data() + s.size(), &v, &err))
		return Json::Value();
	return v;
}

std::string toJson(const Json::Value &v)
{
	Json::StreamWriterBuilder w;
	w["indentation"] = "\t";
	return Json::writeString(w, v);
}

/** a file name part: no path separators or characters other systems
 *  (SMB, FAT) refuse, spaces as '_', as neutrino names its recordings */
std::string fileSafe(const std::string &s, size_t max = 60)
{
	std::string o;
	for (unsigned char c : s) {
		if (c < 0x20 || std::string("/\\:*?\"<>|").find(c) != std::string::npos)
			continue;
		o += c == ' ' ? '_' : (char)c;
	}
	if (o.size() > max) {
		o.resize(max);
		while (!o.empty() && ((unsigned char)o.back() & 0xc0) == 0x80) // no half UTF-8 character
			o.pop_back();
		if (!o.empty() && ((unsigned char)o.back() & 0xc0) == 0xc0)
			o.pop_back();
	}
	return o;
}

std::string xmlEscape(const std::string &s)
{
	std::string o;
	for (char c : s) {
		switch (c) {
		case '&': o += "&amp;"; break;
		case '<': o += "&lt;"; break;
		case '>': o += "&gt;"; break;
		case '"': o += "&quot;"; break;
		case '\n': o += "&#x0a;"; break;
		default: o += c;
		}
	}
	return o;
}

struct Rec {
	std::string id, path; // path: the .ts
	std::string title, subtitle, description, channelName, channelId;
	int64_t start = 0, duration = 0, size = 0, position = 0;
	bool recording = false;
	Json::Value toJson() const
	{
		Json::Value j;
		j["id"] = id;
		j["title"] = title;
		if (!subtitle.empty()) j["subtitle"] = subtitle;
		if (!description.empty()) j["description"] = description;
		j["channelName"] = channelName;
		if (!channelId.empty()) j["channelId"] = channelId;
		j["start"] = (Json::Int64)start;
		j["duration"] = (Json::Int64)duration;
		j["size"] = (Json::Int64)size;
		j["position"] = (Json::Int64)position;
		if (recording) j["recording"] = true;
		return j;
	}
};

struct Timer {
	std::string id, type = "record", channelId, channelName, eventId, title, repeat = "once";
	std::string state = "scheduled"; // scheduled | running | done | failed
	std::string error;
	int64_t start = 0, end = 0;
	Json::Value toJson() const
	{
		Json::Value j;
		j["id"] = id;
		j["type"] = type;
		j["channelId"] = channelId;
		j["channelName"] = channelName;
		if (!eventId.empty()) j["eventId"] = eventId;
		j["title"] = title;
		j["start"] = (Json::Int64)start;
		j["end"] = (Json::Int64)end;
		j["repeat"] = repeat;
		j["state"] = state;
		if (!error.empty()) j["error"] = error;
		return j;
	}
	static Timer fromJson(const Json::Value &j)
	{
		Timer t;
		t.id = j.get("id", "").asString();
		t.type = j.get("type", "record").asString();
		t.channelId = j.get("channelId", "").asString();
		t.channelName = j.get("channelName", "").asString();
		t.eventId = j.get("eventId", "").asString();
		t.title = j.get("title", "").asString();
		t.start = j.get("start", 0).asInt64();
		t.end = j.get("end", 0).asInt64();
		t.repeat = j.get("repeat", "once").asString();
		t.state = j.get("state", "scheduled").asString();
		t.error = j.get("error", "").asString();
		return t;
	}
};

/** a running recording */
struct Active {
	std::string recId, timerId;
	int64_t end = 0; // stops at; 0 = until stopped
	evo::services::TunerLease lease;
	std::unique_ptr<evo::rec::Recorder> rec; // TsRecorder (DVB) or StreamRecorder (IPTV)
	evo::dvb::Pmt pmt;
	uint16_t pmtPid = 0;
	bool ca = false; // handed to the CA modules (event "ca-service")
	std::string channelId, path; // for a move to another tuner
	std::string lostError;       // its tuner went and no other took it
};

class RecordingsModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "recordings";
		i.title = "Aufnahmen und Timer";
		i.version = "0.1";
		i.depends = {"player", "channels"};
		i.uses = {"dvb", "epg"};
		i.features = {"recordings", "timers"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		playback_ = ctx.services().get<evo::services::Playback>("playback");
		channels_ = ctx.services().get<evo::services::ChannelList>("channels");
		tuners_ = ctx.services().get<evo::services::Tuners>("tuners");
		guide_ = ctx.services().get<evo::services::Guide>("epg");
		if (!playback_ || !channels_) {
			ctx.log().warn("recordings braucht die Module player und channels");
			return false;
		}
		settings_ = ctx.settings().load();
		if (!settings_.isObject())
			settings_ = Json::Value(Json::objectValue);
		dir_ = settings_.get("dir", "").asString();
		if (dir_.empty()) {
			// nothing of its own yet: neutrino's recording directory
			std::string from;
			dir_ = defaultDir(&from);
			settings_["dir"] = dir_;
			ctx.settings().save(settings_);
			ctx.log().info("Aufnahmeverzeichnis " + dir_ + (from.empty() ? "" : " (aus " + from + ")"));
		}
		timersPath_ = ctx.dataDir() + "/timers.json";
		loadTimers();
		scan();
		tokens_.push_back(ctx.events().subscribe("zap", [this](const Json::Value &e) {
			std::lock_guard<std::mutex> l(cm_);
			const Json::Value &c = e["current"];
			// live TV and IPTV channels: REC records what runs
			const std::string st = c.get("state", "").asString();
			liveChannel_ = (st == "live" || st == "iptv") && c["channel"].isObject() ? c["channel"].get("id", "").asString() : "";
		}));
		tokens_.push_back(ctx.events().subscribe("playback", [this](const Json::Value &e) { onPlayback(e); }));
		// a remote tuner (tuner sharing) under a recording went: the
		// scheduler moves it (not here: dvb publishes with its lock held)
		tokens_.push_back(ctx.events().subscribe("recording-tuner-lost", [this](const Json::Value &e) {
			{
				std::lock_guard<std::mutex> l(lostM_);
				lostTuners_.push_back(e.get("tuner", -1).asInt());
			}
			cv_.notify_all();
		}));
		routes(ctx.http());
		running_ = true;
		sched_ = std::thread([this] { schedule(); });
		ctx.log().info("Aufnahmen in " + dir_ + ", " + std::to_string(recs_.size()) + " vorhanden, " +
			       std::to_string(timers_.size()) + " Timer" + (tuners_ ? "" : " (ohne dvb: keine DVB-Aufnahmen)"));
		return true;
	}

	void stop() override
	{
		{
			std::lock_guard<std::mutex> l(m_);
			running_ = false;
		}
		cv_.notify_all();
		if (sched_.joinable())
			sched_.join();
		for (auto t : tokens_)
			ctx_->events().unsubscribe(t);
		tokens_.clear();
		// running recordings end with the module (evod stops): their timers
		// start again (a new part) when evod comes back in time
		std::vector<std::string> ids;
		{
			std::lock_guard<std::mutex> l(m_);
			for (auto &a : active_)
				ids.push_back(a.first);
		}
		for (auto &id : ids)
			stopRecording(id, "", false);
		stopTimeshift();
	}

private:
	/* ----------------------------------------------------------- places */

	static bool isDir(const std::string &p)
	{
		struct stat st;
		return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
	}

	/** neutrino's network_nfs_recordingdir, when it is a directory */
	std::string neutrinoDir()
	{
		auto n = evo::neutrino::readConf();
		std::string d = n["network_nfs_recordingdir"];
		while (d.size() > 1 && d.back() == '/')
			d.pop_back();
		return !d.empty() && isDir(d) ? d : std::string();
	}

	/** neutrino's recording directory (`from` names it), else the usual
	 *  places */
	std::string defaultDir(std::string *from = nullptr)
	{
		std::string d = neutrinoDir();
		if (!d.empty()) {
			if (from)
				*from = "neutrino.conf";
			return d;
		}
		for (const char *d : {"/media/hdd/movie", "/media/hdd/movies", "/media/sda1/movies", "/media/sda1/movie", "/media/usb/movie"})
			if (isDir(d))
				return d;
		return "/media/hdd/movie";
	}

	/* ---------------------------------------------------------- library */

	/** the recordings in dir_ (running ones keep their state) */
	void scan()
	{
		std::map<std::string, Rec> found;
		const std::string dir = this->dir();
		DIR *d = opendir(dir.c_str());
		if (d) {
			while (struct dirent *e = readdir(d)) {
				std::string n = e->d_name;
				if (n.size() < 4 || n.compare(n.size() - 3, 3, ".ts") != 0)
					continue;
				Rec r;
				r.path = dir + "/" + n;
				r.id = idOf(n);
				readInfo(r);
				found[r.id] = r;
			}
			closedir(d);
		}
		std::lock_guard<std::mutex> l(m_);
		for (auto &a : active_) {
			auto it = recs_.find(a.first);
			if (it != recs_.end())
				found[a.first] = it->second;
		}
		recs_.swap(found);
	}

	static std::string base(const std::string &ts) { return ts.substr(0, ts.size() - 3); }

	/** what is known about a recording: its .json, else neutrino's .xml,
	 *  else the file name and times */
	void readInfo(Rec &r)
	{
		struct stat st;
		if (stat(r.path.c_str(), &st) == 0) {
			r.size = st.st_size;
			r.start = st.st_mtime; // end of the recording, corrected below
		}
		std::string b = base(r.path);
		Json::Value j = parseJson(readFile(b + ".json"));
		if (j.isObject()) {
			r.title = j.get("title", "").asString();
			r.subtitle = j.get("subtitle", "").asString();
			r.description = j.get("description", "").asString();
			r.channelName = j.get("channelName", "").asString();
			r.channelId = j.get("channelId", "").asString();
			r.start = j.get("start", (Json::Int64)r.start).asInt64();
			r.duration = j.get("duration", 0).asInt64();
			r.position = j.get("position", 0).asInt64();
			if (!r.title.empty())
				return;
		}
		pugi::xml_document x;
		if (x.load_file((b + ".xml").c_str())) {
			pugi::xml_node rec = x.child("neutrino").child("record");
			r.channelName = rec.child_value("channelname");
			r.title = rec.child_value("epgtitle");
			r.subtitle = rec.child_value("info1");
			r.description = rec.child_value("info2");
			if (r.subtitle == r.title)
				r.subtitle.clear();
			int64_t len = atoll(rec.child_value("length")) * 60;
			if (!j.isObject() || !r.duration)
				r.duration = len;
			if (!j.isObject())
				r.position = atoll(rec.child("bookmark").child_value("bookmarklast"));
		}
		// neutrino: "<channel>_<title><YYYYMMDD_HHMMSS>.ts" — the start
		std::string n = b.substr(b.rfind('/') + 1);
		if (n.size() >= 15) {
			struct tm tm = {};
			std::string t = n.substr(n.size() - 15);
			if (strptime(t.c_str(), "%Y%m%d_%H%M%S", &tm) && (!j.isObject() || !j.isMember("start"))) {
				tm.tm_isdst = -1; // local time, summer or winter as it was then
				r.start = mktime(&tm);
			}
		}
		if (r.title.empty()) {
			r.title = n;
			std::replace(r.title.begin(), r.title.end(), '_', ' ');
		}
		if (!r.duration && r.size > 0 && st.st_mtime > r.start)
			r.duration = st.st_mtime - r.start;
	}

	void writeInfo(const Rec &r)
	{
		Json::Value j;
		j["title"] = r.title;
		j["subtitle"] = r.subtitle;
		j["description"] = r.description;
		j["channelName"] = r.channelName;
		j["channelId"] = r.channelId;
		j["start"] = (Json::Int64)r.start;
		j["duration"] = (Json::Int64)r.duration;
		j["position"] = (Json::Int64)r.position;
		writeFileAtomic(base(r.path) + ".json", toJson(j));
	}

	/** neutrino's sidecar (CMovieInfo), the part its movie browser reads */
	void writeNeutrinoXml(const Rec &r, const Active &a)
	{
		std::string x = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\n<neutrino commandversion=\"1\">\n\t<record command=\"record\">\n";
		x += "\t\t<channelname>" + xmlEscape(r.channelName) + "</channelname>\n";
		x += "\t\t<epgtitle>" + xmlEscape(r.title) + "</epgtitle>\n";
		x += "\t\t<info1>" + xmlEscape(r.subtitle) + "</info1>\n";
		x += "\t\t<info2>" + xmlEscape(r.description) + "</info2>\n";
		x += "\t\t<mode>1</mode>\n";
		if (const auto *v = a.pmt.video())
			x += "\t\t<videopid>" + std::to_string(v->pid) + "</videopid>\n\t\t<videotype>" + std::to_string(v->decoderType) +
			     "</videotype>\n";
		x += "\t\t<audiopids>\n";
		for (const auto &s : a.pmt.streams)
			if (s.kind == evo::dvb::PmtStream::Kind::Audio)
				x += "\t\t\t<audio pid=\"" + std::to_string(s.pid) + "\" audiotype=\"" + std::to_string(s.decoderType == 1 ? 1 : 0) +
				     "\" selected=\"0\" name=\"" + xmlEscape(s.language + " " + s.codec) + "\"/>\n";
		x += "\t\t</audiopids>\n";
		x += "\t\t<length>" + std::to_string((r.duration + 59) / 60) + "</length>\n";
		x += "\t</record>\n</neutrino>\n";
		writeFileAtomic(base(r.path) + ".xml", x);
	}

	/* ------------------------------------------------------- recording */

	/** starts recording `channelId` until `end` (0: until stopped) */
	bool startRecording(const std::string &channelId, int64_t end, const std::string &timerId, std::string title,
			    std::string &recId, std::string &err)
	{
		Channel c;
		if (!channels_->find(channelId, c)) {
			err = "Unbekannter Sender";
			return false;
		}
		const bool iptv = c.source == "iptv";
		if (!c.resolver.empty()) {
			err = "Dieser Sender lässt sich nicht aufnehmen";
			return false;
		}
		if (iptv && c.url.empty()) {
			err = "Sender ohne Adresse";
			return false;
		}
		if (!iptv && !tuners_) {
			err = "Ohne das Modul dvb keine Aufnahme";
			return false;
		}
		const std::string dir = this->dir();
		if (!isDir(dir) && mkdir(dir.c_str(), 0755) != 0) {
			err = "Aufnahmeverzeichnis " + dir + " fehlt";
			return false;
		}
		struct statvfs v;
		if (statvfs(dir.c_str(), &v) == 0 && (uint64_t)v.f_bavail * v.f_frsize < (500ull << 20)) {
			err = "Kein Platz auf " + dir;
			return false;
		}
		Rec r;
		r.channelName = c.name;
		r.channelId = c.id;
		r.start = now();
		evo::services::Programme p;
		if (guide_ && guide_->at(c.id, r.start + 60, p)) {
			if (title.empty())
				title = p.title;
			r.subtitle = p.subtitle;
			r.description = p.description;
		}
		r.title = title.empty() ? c.name : title;

		auto a = std::make_unique<Active>();
		std::vector<uint8_t> pmtSec;
		if (!iptv) {
			if (!tuners_->leaseRecording(c.tp, a->lease, err))
				return false;
			if (!evo::rec::readService(a->lease.adapter, a->lease.demux, c.sid, a->pmtPid, a->pmt, pmtSec, err)) {
				tuners_->releaseRecording(a->lease);
				return false;
			}
		}
		char ts[32];
		time_t t0 = (time_t)r.start;
		struct tm tm;
		localtime_r(&t0, &tm);
		strftime(ts, sizeof ts, "%Y%m%d_%H%M%S", &tm);
		std::string name = fileSafe(c.name, 40) + "_" + fileSafe(r.title) + "_" + ts + ".ts";
		r.path = dir + "/" + name;
		r.id = idOf(name);
		r.recording = true;
		if (iptv) {
			auto sr = std::make_unique<evo::rec::StreamRecorder>();
			if (!sr->start(c.url, c.headers, r.path, err))
				return false;
			a->rec = std::move(sr);
		} else {
			auto tr = std::make_unique<evo::rec::TsRecorder>();
			if (!tr->start(a->lease.adapter, a->lease.demux, evo::rec::servicePids(a->pmtPid, a->pmt), r.path, err)) {
				tuners_->releaseRecording(a->lease);
				return false;
			}
			a->rec = std::move(tr);
		}
		a->recId = r.id;
		a->timerId = timerId;
		a->end = end;
		a->channelId = c.id;
		a->path = r.path;
		// scrambled: the softcam descrambles it on the recording's demux
		if (!a->pmt.caids.empty()) {
			a->ca = true;
			publishCaService(r.id, c, *a, pmtSec, c.name + " (Aufnahme)");
		}
		writeInfo(r);
		writeNeutrinoXml(r, *a);
		ctx_->log().info("Aufnahme " + r.title + " (" + c.name + ") → " + r.path + (c.encrypted ? " (verschlüsselt)" : ""));
		{
			std::lock_guard<std::mutex> l(m_);
			recs_[r.id] = r;
			active_[r.id] = std::move(a);
		}
		recId = r.id;
		ctx_->events().publish("recordings", Json::Value(Json::objectValue));
		return true;
	}

	/* -------------------------------------------------------- timeshift */

	std::string timeshiftDir()
	{
		std::lock_guard<std::mutex> l(m_);
		std::string d = settings_.get("timeshiftDir", "").asString();
		return d.empty() ? dir_ + "/.timeshift" : d;
	}

	/** the live channel recorded into the buffer and played from there,
	 *  paused; false + reason */
	bool startTimeshift(std::string &err)
	{
		std::lock_guard<std::mutex> op(tsOp_);
		{
			std::lock_guard<std::mutex> l(tsm_);
			if (ts_)
				return true; // runs already
		}
		std::string ch;
		{
			std::lock_guard<std::mutex> l(cm_);
			ch = liveChannel_;
		}
		Channel c;
		if (ch.empty() || !channels_->find(ch, c)) {
			err = "Es läuft kein Sender";
			return false;
		}
		if (c.source == "iptv") {
			err = "Timeshift gibt es für IPTV-Sender noch nicht";
			return false;
		}
		if (!tuners_) {
			err = "Ohne das Modul dvb kein Timeshift";
			return false;
		}
		const std::string dir = timeshiftDir();
		if (!isDir(dir) && mkdir(dir.c_str(), 0755) != 0) {
			err = "Timeshift-Verzeichnis " + dir + " fehlt (Festplatte?)";
			return false;
		}
		struct statvfs v;
		if (statvfs(dir.c_str(), &v) == 0 && (uint64_t)v.f_bavail * v.f_frsize < (1ull << 30)) {
			err = "Kein Platz für Timeshift auf " + dir;
			return false;
		}
		auto a = std::make_unique<Active>();
		if (!tuners_->leaseRecording(c.tp, a->lease, err))
			return false;
		std::vector<uint8_t> pmtSec;
		if (!evo::rec::readService(a->lease.adapter, a->lease.demux, c.sid, a->pmtPid, a->pmt, pmtSec, err)) {
			tuners_->releaseRecording(a->lease);
			return false;
		}
		const std::string path = dir + "/timeshift.ts";
		unlink(path.c_str());
		auto tr = std::make_unique<evo::rec::TsRecorder>();
		if (!tr->start(a->lease.adapter, a->lease.demux, evo::rec::servicePids(a->pmtPid, a->pmt), path, err)) {
			tuners_->releaseRecording(a->lease);
			return false;
		}
		a->rec = std::move(tr);
		const int64_t since = now();
		a->recId = "timeshift";
		if (!a->pmt.caids.empty()) {
			a->ca = true;
			publishCaService("timeshift", c, *a, pmtSec, c.name + " (Timeshift)");
		}
		// some data first: libeplayer3 probes the file's start
		for (int i = 0; i < 40 && a->rec->running() && a->rec->bytes() < (512u << 10); i++)
			usleep(100000);
		evo::services::PlayRequest p;
		p.url = path;
		p.kind = "timeshift";
		p.title = c.name;
		p.ref = "timeshift";
		p.growingSince = since;
		p.startPaused = true;
		p.channel["id"] = c.id;
		p.channel["name"] = c.name;
		p.channel["source"] = c.source;
		p.channel["radio"] = c.radio;
		p.channel["number"] = c.number;
		{
			std::lock_guard<std::mutex> l(tsm_);
			ts_ = std::move(a);
			tsChannel_ = c.id;
			tsPath_ = path;
			tsSince_ = since;
		}
		if (!playback_->play(p, err)) {
			stopTimeshift();
			return false;
		}
		ctx_->log().info("Timeshift: " + c.name + " → " + path);
		return true;
	}

	/** ends the buffer's recording and deletes it (the playback has ended
	 *  or is stopped here) */
	void stopTimeshift()
	{
		std::unique_ptr<Active> a;
		std::string path;
		{
			std::lock_guard<std::mutex> l(tsm_);
			a = std::move(ts_);
			path = tsPath_;
			tsChannel_.clear();
			tsSince_ = 0;
		}
		if (!a)
			return;
		auto st = playback_->status();
		if (st.active && st.kind == "timeshift")
			playback_->stopPlayback(); // its event comes back here: nothing left then
		a->rec->stop();
		if (a->ca) {
			Json::Value e;
			e["id"] = "timeshift";
			e["active"] = false;
			ctx_->events().publish("ca-service", e);
		}
		if (tuners_)
			tuners_->releaseRecording(a->lease);
		unlink(path.c_str());
		ctx_->log().info("Timeshift beendet (" + std::to_string(a->rec->bytes() >> 20) + " MB)");
	}

	Json::Value timeshiftJson()
	{
		std::lock_guard<std::mutex> l(tsm_);
		Json::Value j;
		j["active"] = ts_ != nullptr;
		if (ts_) {
			j["channelId"] = tsChannel_;
			j["start"] = (Json::Int64)tsSince_;
			j["seconds"] = (Json::Int64)(now() - tsSince_);
		}
		return j;
	}

	/** a service on a demux of its own to the CA modules (event "ca-service") */
	void publishCaService(const std::string &id, const Channel &c, const Active &a, const std::vector<uint8_t> &pmtSec, const std::string &name)
	{
		Json::Value e;
		e["id"] = id;
		e["active"] = true;
		e["channelId"] = c.id;
		e["name"] = name;
		e["adapter"] = a.lease.adapter;
		e["demux"] = a.lease.demux;
		e["pmtPid"] = a.pmtPid;
		e["sid"] = c.sid;
		e["onid"] = c.tp.onid;
		e["tsid"] = c.tp.tsid;
		e["sat"] = c.tp.isSat();
		e["cable"] = c.tp.delivery == evo::services::Transponder::Delivery::DvbC;
		e["orbitalPosition"] = c.tp.orbitalPosition;
		static const char *hx = "0123456789abcdef";
		std::string h;
		for (uint8_t b : pmtSec) {
			h += hx[b >> 4];
			h += hx[b & 15];
		}
		e["section"] = h;
		ctx_->events().publish("ca-service", e);
	}

	/** ends a running recording; `failure` when it ends by an error */
	void stopRecording(const std::string &recId, const std::string &failure, bool publish = true)
	{
		std::unique_ptr<Active> a;
		{
			std::lock_guard<std::mutex> l(m_);
			auto it = active_.find(recId);
			if (it == active_.end())
				return;
			a = std::move(it->second);
			active_.erase(it);
		}
		a->rec->stop();
		if (a->ca) {
			Json::Value e;
			e["id"] = recId;
			e["active"] = false;
			ctx_->events().publish("ca-service", e);
		}
		if (tuners_ && a->lease.tuner >= 0)
			tuners_->releaseRecording(a->lease);
		Rec r;
		{
			std::lock_guard<std::mutex> l(m_);
			auto it = recs_.find(recId);
			if (it == recs_.end())
				return;
			it->second.recording = false;
			it->second.duration = std::max<int64_t>(0, now() - it->second.start);
			it->second.size = (int64_t)a->rec->bytes();
			r = it->second;
		}
		writeInfo(r);
		writeNeutrinoXml(r, *a);
		ctx_->log().info("Aufnahme " + r.title + " beendet (" + std::to_string(r.duration / 60) + " min, " +
				 std::to_string(r.size >> 20) + " MB)" + (failure.empty() ? "" : ": " + failure));
		if (publish)
			ctx_->events().publish("recordings", Json::Value(Json::objectValue));
	}

	/* ---------------------------------------------------------- timers */

	void loadTimers()
	{
		Json::Value j = parseJson(readFile(timersPath_));
		timers_.clear();
		for (const auto &t : j)
			timers_.push_back(Timer::fromJson(t));
		// evod stopped while one ran: it is due again
		for (auto &t : timers_)
			if (t.state == "running")
				t.state = "scheduled";
	}

	// m_ held
	void saveTimersLocked()
	{
		Json::Value a(Json::arrayValue);
		for (const auto &t : timers_)
			a.append(t.toJson());
		writeFileAtomic(timersPath_, toJson(a));
	}

	/** the next time of a repeating timer after the one that ended */
	static bool nextRepeat(Timer &t)
	{
		int64_t step;
		if (t.repeat == "daily" || t.repeat == "weekdays")
			step = 86400;
		else if (t.repeat == "weekly")
			step = 7 * 86400;
		else
			return false;
		do {
			t.start += step;
			t.end += step;
			if (t.repeat != "weekdays")
				break;
			time_t s = (time_t)t.start;
			struct tm tm;
			localtime_r(&s, &tm);
			if (tm.tm_wday >= 1 && tm.tm_wday <= 5)
				break;
		} while (true);
		t.state = "scheduled";
		t.error.clear();
		t.eventId.clear(); // the next day's programme has another id
		return true;
	}

	/** the scheduler: timers due start, running ones end, each second */
	void schedule()
	{
		std::unique_lock<std::mutex> l(m_);
		while (running_) {
			cv_.wait_for(l, std::chrono::seconds(1));
			if (!running_)
				break;
			const int64_t t = now();
			std::vector<Timer> due;
			std::vector<std::string> ending;
			bool changed = false;
			for (auto &tm : timers_) {
				if (tm.state == "scheduled" && tm.start <= t && t < tm.end) {
					tm.state = "running";
					due.push_back(tm);
					changed = true;
				} else if (tm.state == "scheduled" && tm.end <= t) {
					// missed (box off): done, or the next day
					tm.state = "failed";
					tm.error = "verpasst";
					nextRepeat(tm);
					changed = true;
				}
			}
			for (auto &a : active_) {
				if ((a.second->end && a.second->end <= t) || !a.second->rec->running())
					ending.push_back(a.first);
			}
			if (changed)
				saveTimersLocked();
			l.unlock();
			std::vector<int> lost;
			{
				std::lock_guard<std::mutex> g(lostM_);
				lost.swap(lostTuners_);
			}
			if (!lost.empty())
				tunersLost(lost);
			for (const auto &tm : due)
				fire(tm);
			for (const auto &id : ending)
				finish(id);
			if (changed || !due.empty() || !ending.empty())
				ctx_->events().publish("timers", Json::Value(Json::objectValue));
			l.lock();
		}
	}

	/** remote tuners under recordings went (event "recording-tuner-lost"):
	 *  each moves to another tuner, on into the same file; with none free
	 *  it ends as failed. Timeshift just ends. */
	void tunersLost(const std::vector<int> &lost)
	{
		auto onLost = [&](int tuner) { return std::find(lost.begin(), lost.end(), tuner) != lost.end(); };
		{
			std::unique_lock<std::mutex> l(tsm_);
			bool ts = ts_ && onLost(ts_->lease.tuner);
			l.unlock();
			if (ts)
				stopTimeshift();
		}
		std::vector<std::string> ids;
		{
			std::lock_guard<std::mutex> l(m_);
			for (auto &a : active_)
				if (a.second->lease.tuner >= 0 && !a.second->channelId.empty() && onLost(a.second->lease.tuner))
					ids.push_back(a.first);
		}
		for (const auto &id : ids)
			moveRecording(id);
	}

	void moveRecording(const std::string &recId)
	{
		std::unique_ptr<Active> a;
		std::string title;
		{
			std::lock_guard<std::mutex> l(m_);
			auto it = active_.find(recId);
			if (it == active_.end())
				return;
			a = std::move(it->second);
			active_.erase(it);
			auto r = recs_.find(recId);
			title = r == recs_.end() ? recId : r->second.title;
		}
		a->rec->stop();
		if (a->ca) {
			Json::Value e;
			e["id"] = recId;
			e["active"] = false;
			ctx_->events().publish("ca-service", e);
		}
		int from = a->lease.tuner;
		tuners_->releaseRecording(a->lease);
		a->lease = evo::services::TunerLease();
		std::string err;
		Channel c;
		std::vector<uint8_t> pmtSec;
		bool ok = channels_->find(a->channelId, c) && tuners_->leaseRecording(c.tp, a->lease, err);
		if (ok && !evo::rec::readService(a->lease.adapter, a->lease.demux, c.sid, a->pmtPid, a->pmt, pmtSec, err)) {
			tuners_->releaseRecording(a->lease);
			a->lease = evo::services::TunerLease();
			ok = false;
		}
		if (ok) {
			auto tr = std::make_unique<evo::rec::TsRecorder>();
			if (tr->start(a->lease.adapter, a->lease.demux, evo::rec::servicePids(a->pmtPid, a->pmt), a->path, err, true)) {
				a->rec = std::move(tr);
				a->ca = !a->pmt.caids.empty();
				if (a->ca)
					publishCaService(recId, c, *a, pmtSec, c.name + " (Aufnahme)");
			} else {
				tuners_->releaseRecording(a->lease);
				a->lease = evo::services::TunerLease();
				ok = false;
			}
		}
		std::string text;
		if (ok) {
			text = "Aufnahme " + title + ": Tuner der anderen Box weg, weiter auf Tuner " + std::string(1, char('A' + a->lease.tuner));
			ctx_->log().info("Aufnahme " + title + ": von Tuner " + std::to_string(from) + " auf Tuner " + std::to_string(a->lease.tuner));
		} else {
			a->ca = false;
			a->lostError = "Tuner verloren" + (err.empty() ? std::string() : ": " + err);
			text = "Aufnahme " + title + " abgebrochen: Tuner der anderen Box weg, kein anderer frei";
			ctx_->log().warn("Aufnahme " + title + ": " + a->lostError);
		}
		{
			std::lock_guard<std::mutex> l(m_);
			active_[recId] = std::move(a); // a stopped one ends in the next round (finish)
		}
		Json::Value e;
		e["text"] = text;
		e["source"] = "recordings";
		e["seconds"] = 10;
		ctx_->events().publish("message", e);
		ctx_->events().publish("recordings", Json::Value(Json::objectValue));
	}

	/** a timer is due */
	void fire(const Timer &tm)
	{
		std::string err, recId;
		bool ok = true;
		if (tm.type == "zap") {
			Json::Value e;
			e["channel"] = tm.channelId;
			ctx_->events().publish("zap-request", e);
		} else
			ok = startRecording(tm.channelId, tm.end, tm.id, tm.title, recId, err);
		if (!ok)
			ctx_->log().warn("Timer " + tm.title + ": " + err);
		std::lock_guard<std::mutex> l(m_);
		for (auto &t : timers_)
			if (t.id == tm.id) {
				if (tm.type == "zap" || !ok) {
					t.state = ok ? "done" : "failed";
					t.error = err;
					nextRepeat(t);
				}
				break;
			}
		saveTimersLocked();
	}

	/** a recording reached its end or failed: its timer is done */
	void finish(const std::string &recId)
	{
		std::string timerId, failure;
		{
			std::lock_guard<std::mutex> l(m_);
			auto it = active_.find(recId);
			if (it == active_.end())
				return;
			timerId = it->second->timerId;
			failure = it->second->lostError.empty() ? it->second->rec->failure() : it->second->lostError;
		}
		stopRecording(recId, failure);
		std::lock_guard<std::mutex> l(m_);
		for (auto &t : timers_)
			if (t.id == timerId) {
				t.state = failure.empty() ? "done" : "failed";
				t.error = failure;
				nextRepeat(t);
				saveTimersLocked();
				break;
			}
	}

	/* -------------------------------------------------------- playback */

	void onPlayback(const Json::Value &e)
	{
		// the timeshift's playback ended (stop, zap, error): its recording too
		if (!e.get("active", false).asBool() && e.get("kind", "").asString() == "timeshift") {
			stopTimeshift();
			return;
		}
		if (e.get("active", false).asBool() || e.get("kind", "").asString() != "recording")
			return;
		std::string id = e.get("ref", "").asString();
		int64_t pos = e.get("position", 0).asInt64();
		Rec r;
		{
			std::lock_guard<std::mutex> l(m_);
			auto it = recs_.find(id);
			if (it == recs_.end())
				return;
			// to the end: seen (position = duration)
			if (e.get("reason", "").asString() == "ended" || (it->second.duration && pos >= it->second.duration - 10))
				pos = it->second.duration;
			it->second.position = pos;
			r = it->second;
		}
		writeInfo(r);
		ctx_->events().publish("recordings", Json::Value(Json::objectValue));
	}

	/* ---------------------------------------------------------- routes */

	Json::Value listJson()
	{
		std::lock_guard<std::mutex> l(m_);
		Json::Value a(Json::arrayValue);
		for (auto &p : recs_) {
			Rec r = p.second;
			auto it = active_.find(p.first);
			if (it != active_.end()) {
				r.duration = now() - r.start;
				r.size = (int64_t)it->second->rec->bytes();
			}
			a.append(r.toJson());
		}
		return a;
	}

	Json::Value timersJson()
	{
		std::lock_guard<std::mutex> l(m_);
		Json::Value a(Json::arrayValue);
		std::vector<Timer> s = timers_;
		std::sort(s.begin(), s.end(), [](const Timer &x, const Timer &y) { return x.start < y.start; });
		for (const auto &t : s)
			a.append(t.toJson());
		return a;
	}

	void routes(evo::Router &h)
	{
		h.add("GET", "/recordings", [this](const Request &) { return Response::json(listJson()); });
		h.add("GET", "/timeshift", [this](const Request &) { return Response::json(timeshiftJson()); });
		h.add("POST", "/timeshift", [this](const Request &) {
			std::string err;
			if (!startTimeshift(err))
				return Response::error(409, "timeshift", err);
			return Response::json(timeshiftJson());
		});
		h.add("DELETE", "/timeshift", [this](const Request &) {
			stopTimeshift();
			return Response::noContent();
		});
		h.add("POST", "/recordings/rescan", [this](const Request &) {
			scan();
			ctx_->events().publish("recordings", Json::Value(Json::objectValue));
			return Response::json(listJson());
		});
		h.add("POST", "/recordings/now", [this](const Request &r) {
			std::string ch = r.body.get("channel", "").asString();
			if (ch.empty()) {
				std::lock_guard<std::mutex> l(cm_);
				ch = liveChannel_;
			}
			if (ch.empty()) {
				// in timeshift: the channel it buffers
				std::lock_guard<std::mutex> l(tsm_);
				ch = tsChannel_;
			}
			if (ch.empty())
				return Response::error(409, "no-channel", "Es läuft kein Sender");
			{
				std::lock_guard<std::mutex> l(m_);
				for (auto &a : active_)
					if (recs_[a.first].channelId == ch)
						return Response::error(409, "already", "Der Sender wird schon aufgenommen");
			}
			// to the end of the programme (+10 min), else two hours
			int64_t end = now() + 2 * 3600;
			std::string title;
			evo::services::Programme p;
			if (guide_ && guide_->at(ch, now(), p)) {
				end = p.start + p.duration + 600;
				title = p.title;
			}
			if (r.body.isMember("minutes"))
				end = now() + r.body["minutes"].asInt64() * 60;
			std::string err, id;
			if (!startRecording(ch, end, "", title, id, err))
				return Response::error(500, "record", err);
			std::lock_guard<std::mutex> l(m_);
			return Response::json(recs_[id].toJson());
		});
		h.add("POST", "/recordings/{id}/play", [this](const Request &r) {
			evo::services::PlayRequest p;
			{
				std::lock_guard<std::mutex> l(m_);
				auto it = recs_.find(r.params.at("id"));
				if (it == recs_.end())
					return Response::error(404, "unknown-recording", "Unbekannte Aufnahme");
				const Rec &x = it->second;
				p.url = x.path;
				p.title = x.title;
				p.kind = "recording";
				p.ref = x.id;
				// from where it stopped, unless seen to the end
				if (x.position > 0 && (!x.duration || x.position < x.duration - 30))
					p.startSeconds = x.position;
				if (r.body.isMember("start"))
					p.startSeconds = r.body["start"].asInt64();
			}
			std::string err;
			if (!playback_->play(p, err))
				return Response::error(500, "playback", err);
			return Response::noContent();
		});
		h.add("POST", "/recordings/{id}/stop", [this](const Request &r) {
			std::string id = r.params.at("id");
			{
				std::lock_guard<std::mutex> l(m_);
				if (!active_.count(id))
					return Response::error(409, "not-recording", "Die Aufnahme läuft nicht");
			}
			finish(id);
			ctx_->events().publish("timers", Json::Value(Json::objectValue));
			return Response::noContent();
		});
		h.add("DELETE", "/recordings/{id}", [this](const Request &r) {
			std::string id = r.params.at("id");
			bool running;
			{
				std::lock_guard<std::mutex> l(m_);
				if (!recs_.count(id))
					return Response::error(404, "unknown-recording", "Unbekannte Aufnahme");
				running = active_.count(id) > 0;
			}
			if (running)
				finish(id);
			auto st = playback_->status();
			if (st.active && st.kind == "recording" && st.ref == id)
				playback_->stopPlayback();
			std::string path;
			{
				std::lock_guard<std::mutex> l(m_);
				path = recs_[id].path;
				recs_.erase(id);
			}
			std::string b = base(path);
			// with what neutrino and enigma2 put beside it
			for (const char *ext : {".ts", ".json", ".xml", ".jpg", ".ts.meta", ".ts.ap", ".ts.sc", ".ts.cuts", ".eit"})
				unlink((b + ext).c_str());
			unlink((path + ".meta").c_str());
			ctx_->log().info("Aufnahme gelöscht: " + path);
			ctx_->events().publish("recordings", Json::Value(Json::objectValue));
			return Response::noContent();
		});

		h.add("GET", "/timers", [this](const Request &) { return Response::json(timersJson()); });
		h.add("POST", "/timers", [this](const Request &r) {
			Timer t = Timer::fromJson(r.body);
			Channel c;
			if (t.channelId.empty() || !channels_->find(t.channelId, c))
				return Response::error(404, "unknown-channel", "Unbekannter Sender");
			if (t.type != "record" && t.type != "zap")
				return Response::error(400, "bad-type", "type: record oder zap");
			if (t.type == "record" && !c.resolver.empty())
				return Response::error(409, "not-recordable", "Dieser Sender lässt sich nicht aufnehmen");
			if (t.repeat != "once" && t.repeat != "daily" && t.repeat != "weekdays" && t.repeat != "weekly")
				return Response::error(400, "bad-repeat", "repeat: once, daily, weekdays, weekly");
			if (t.end <= t.start)
				t.end = t.start + (t.type == "zap" ? 60 : 3600);
			if (t.end <= now())
				return Response::error(400, "past", "Die Sendung ist schon vorbei");
			if (t.title.empty())
				t.title = c.name;
			t.channelName = c.name;
			t.state = "scheduled";
			t.error.clear();
			{
				std::lock_guard<std::mutex> l(m_);
				for (const auto &x : timers_)
					if (x.channelId == t.channelId && x.type == t.type && x.state == "scheduled" && x.start < t.end && t.start < x.end)
						return Response::error(409, "duplicate", "Für diese Zeit gibt es schon einen Timer");
				t.id = idOf(t.channelId + std::to_string(t.start) + t.type + std::to_string(now()) + std::to_string(timers_.size()));
				timers_.push_back(t);
				saveTimersLocked();
			}
			cv_.notify_all();
			ctx_->events().publish("timers", Json::Value(Json::objectValue));
			return Response::json(t.toJson());
		});
		h.add("DELETE", "/timers/{id}", [this](const Request &r) {
			std::string id = r.params.at("id"), recId;
			{
				std::lock_guard<std::mutex> l(m_);
				auto it = std::find_if(timers_.begin(), timers_.end(), [&](const Timer &t) { return t.id == id; });
				if (it == timers_.end())
					return Response::error(404, "unknown-timer", "Unbekannter Timer");
				timers_.erase(it);
				saveTimersLocked();
				for (auto &a : active_)
					if (a.second->timerId == id)
						recId = a.first;
			}
			// a running one stops; what it recorded stays
			if (!recId.empty())
				stopRecording(recId, "");
			ctx_->events().publish("timers", Json::Value(Json::objectValue));
			return Response::noContent();
		});

		// neutrino's recording directory again ("merge": only when evo's is
		// gone)
		h.add("POST", "/recordings/import", [this](const Request &r) {
			std::string mode = r.body.get("mode", "").asString();
			if (mode != "overwrite" && mode != "merge")
				return Response::error(400, "bad-mode", "mode: overwrite oder merge");
			std::string d = neutrinoDir();
			Json::Value j;
			j["mode"] = mode;
			j["dir"] = false;
			std::string cur = dir();
			if (!d.empty() && d != cur && (mode == "overwrite" || !isDir(cur))) {
				setDir(d);
				j["dir"] = d;
			}
			return Response::json(j);
		});
		h.add("GET", "/settings/recordings", [this](const Request &) {
			Json::Value j;
			std::string d = dir();
			j["dir"] = d;
			struct statvfs v;
			if (statvfs(d.c_str(), &v) == 0) {
				j["free"] = (Json::Int64)((uint64_t)v.f_bavail * v.f_frsize);
				j["total"] = (Json::Int64)((uint64_t)v.f_blocks * v.f_frsize);
			}
			return Response::json(j);
		});
		h.add("PUT", "/settings/recordings", [this](const Request &r) {
			std::string d = r.body.get("dir", dir()).asString();
			while (d.size() > 1 && d.back() == '/')
				d.pop_back();
			if (!isDir(d))
				return Response::error(400, "no-dir", d + " ist kein Verzeichnis");
			setDir(d);
			return Response::noContent();
		});
	}

	/* dir_ changes from HTTP threads while the timer thread records: read
	 * and set it through these */
	std::string dir() const
	{
		std::lock_guard<std::mutex> l(dirM_);
		return dir_;
	}
	void setDir(const std::string &d)
	{
		{
			std::lock_guard<std::mutex> l(dirM_);
			dir_ = d;
			settings_["dir"] = d;
			ctx_->settings().save(settings_);
		}
		scan();
		ctx_->events().publish("recordings", Json::Value(Json::objectValue));
	}

	evo::Context *ctx_ = nullptr;
	evo::services::Playback *playback_ = nullptr;
	evo::services::ChannelList *channels_ = nullptr;
	evo::services::Tuners *tuners_ = nullptr;
	evo::services::Guide *guide_ = nullptr;
	Json::Value settings_;
	std::string dir_, timersPath_;
	mutable std::mutex dirM_;
	std::vector<evo::Events::Token> tokens_;

	std::mutex m_; // recs_, active_, timers_
	std::map<std::string, Rec> recs_;
	std::map<std::string, std::unique_ptr<Active>> active_;
	std::vector<Timer> timers_;
	std::condition_variable cv_;
	std::mutex lostM_;
	std::vector<int> lostTuners_; // under lostM_: event "recording-tuner-lost"
	bool running_ = false;
	std::thread sched_;

	std::mutex cm_;
	std::string liveChannel_;
	// timeshift: its recording and channel (under tsm_), one start at a time (tsOp_)
	std::mutex tsm_, tsOp_;
	std::unique_ptr<Active> ts_;
	std::string tsChannel_, tsPath_;
	int64_t tsSince_ = 0;
};

} // namespace

EVO_MODULE(RecordingsModule)
