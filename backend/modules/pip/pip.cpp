// Picture in picture: a second channel in a window over live TV, on the
// box's second video decoder (/dev/dvb/adapter0/video1), as neutrino's
// zapit StartPip/StopPip does it on the arm boxes: a tuner on the
// channel's transponder (service "tuners": leasePip — the live one when it
// is already there, else a free one), the PIP's own demux (from dvb's pool, the
// one the tuner's recordings use), a video PES filter to decoder 1 and its window
// through /proc/stb/vmpeg/1/dst_* (720x576 units) and .../visible
// (libstb-hal's cVideo::Pig/ShowPig). No sound: the box has one audio
// decoder.
//
// Live TV and recordings come first: when they need the PIP's tuner the dvb
// module takes it back ("pip-lost") and the PIP ends. Standby ends it too.
// Scrambled channels go to the softcam as recordings do (event
// "ca-service", id "pip"). IPTV and radio channels have no PIP.
//
// Swap: live TV zaps to the PIP's channel (event "zap-request"), the PIP
// shows the channel live TV had.
//
// Settings (/var/tuxbox/evo/pip.json): position top-left | top-right |
// bottom-left | bottom-right, size small | medium | large.
//
// The window goes to dst_* as it is (VideoDecoder::window, lib/decoder.cpp):
// the picture lands where the interface frames it.
//
// API: GET /pip, POST /pip {channel} (start or change), DELETE /pip,
// POST /pip/swap, PUT /pip {position, size}. Event "pip" = GET /pip.
#include "module.h"

#include "decoder.h"
#include "demux.h"
#include "psi.h"
#include "evo/services/channels.h"
#include "evo/services/tuners.h"

#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>
#include <unistd.h>

namespace {

using evo::Request;
using evo::Response;
using evo::services::Channel;

const char *kDecoder = "/dev/dvb/adapter0/video1";

void procWrite(const std::string &path, const std::string &v)
{
	FILE *f = fopen(path.c_str(), "w");
	if (f) {
		fputs(v.c_str(), f);
		fclose(f);
	}
}

/* decoder n's plane off the screen. HiSilicon (hd6x) ignores visible and
 * keeps the last picture of a stopped decoder on screen, and a reset to
 * 0,0,0,0 does not take either: the window goes past the plane's right
 * edge (720 in its 720x576 units). Not past its bottom right corner, as
 * libstb-hal's cVideo::ShowPig(0) does: the driver keeps a window of
 * 720x576 there, and below the plane it cuts a green stripe into the
 * bottom of the picture (hd60, on the TV). Elsewhere visible hides it
 * already; a start sets the window anew. */
void hidePlane(int n)
{
	std::string base = "/proc/stb/vmpeg/" + std::to_string(n) + "/";
	if (access((base + "dst_apply").c_str(), W_OK) != 0)
		return;
	procWrite(base + "visible", "0");
	procWrite(base + "dst_left", "2d0");
	procWrite(base + "dst_top", "0");
	procWrite(base + "dst_width", "0");
	procWrite(base + "dst_height", "0");
	procWrite(base + "dst_apply", "1");
}

struct Geometry {
	int x, y, w, h;
};

/** the window in the decoder's 720x576 plane; 16:9 pictures in a 5:4 plane
 *  give 4:3-looking numbers, the decoder scales the picture into them */
Geometry geometry(const std::string &position, const std::string &size)
{
	int w = 240, h = 192; // medium: a third of the screen
	if (size == "small")
		w = 180, h = 144;
	else if (size == "large")
		w = 300, h = 240;
	const int mx = 36, my = 32; // 5 % margins, clear of the TV's overscan
	Geometry g{720 - mx - w, my, w, h};
	if (position == "top-left" || position == "bottom-left")
		g.x = mx;
	if (position == "bottom-left" || position == "bottom-right")
		g.y = 576 - my - h;
	return g;
}

bool validPosition(const std::string &p)
{
	return p == "top-left" || p == "top-right" || p == "bottom-left" || p == "bottom-right";
}

bool validSize(const std::string &s) { return s == "small" || s == "medium" || s == "large"; }

class PipModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "pip";
		i.title = "Bild im Bild";
		i.version = "0.1";
		i.depends = {"dvb", "channels"};
		i.uses = {"ca-softcam"};
		i.features = {"pip"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		// what a run before (evod, neutrino) left on the PiP planes goes,
		// a stopped decoder's last picture with it (HiSilicon)
		for (int n = 1; n <= 3; n++)
			hidePlane(n);
		if (access(kDecoder, F_OK) != 0) {
			ctx.log().warn("Kein zweiter Videodecoder für Bild im Bild (" + std::string(kDecoder) + ")");
			return false;
		}
		tuners_ = ctx.services().get<evo::services::Tuners>("tuners");
		channels_ = ctx.services().get<evo::services::ChannelList>("channels");
		if (!tuners_ || !channels_) {
			ctx.log().warn("Bild im Bild braucht die Module dvb und channels");
			return false;
		}
		Json::Value s = ctx.settings().load();
		position_ = s.get("position", "top-right").asString();
		size_ = s.get("size", "medium").asString();
		if (!validPosition(position_))
			position_ = "top-right";
		if (!validSize(size_))
			size_ = "medium";

		// handlers only take the data: "pip-lost" comes while the dvb
		// module holds its zap lock, the worker does the rest
		tokens_[0] = ctx.events().subscribe("pip-lost", [this](const Json::Value &e) {
			std::lock_guard<std::mutex> l(m_);
			if (active_ && e.get("tuner", -1).asInt() == lease_.tuner) {
				lost_ = true;
				cv_.notify_all();
			}
		});
		tokens_[1] = ctx.events().subscribe("standby", [this](const Json::Value &e) {
			if (!e.get("on", false).asBool())
				return;
			std::lock_guard<std::mutex> l(m_);
			if (active_) {
				standby_ = true;
				cv_.notify_all();
			}
		});
		// the live channel, for swap
		tokens_[2] = ctx.events().subscribe("zap", [this](const Json::Value &e) {
			const Json::Value &c = e["current"];
			std::lock_guard<std::mutex> l(m_);
			liveId_ = c.get("state", "").asString() == "live" ? c["channel"].get("id", "").asString() : "";
		});
		routes(ctx.http());
		worker_ = std::thread([this] { run(); });
		return true;
	}

	void stop() override
	{
		{
			std::lock_guard<std::mutex> l(m_);
			quit_ = true;
		}
		cv_.notify_all();
		if (worker_.joinable())
			worker_.join();
		for (auto t : tokens_)
			ctx_->events().unsubscribe(t);
		std::lock_guard<std::mutex> op(op_);
		stopPip("", false);
	}

private:
	evo::Context *ctx_ = nullptr;
	evo::services::Tuners *tuners_ = nullptr;
	evo::services::ChannelList *channels_ = nullptr;
	evo::Events::Token tokens_[3] = {0, 0, 0};

	// op_ serialises start/stop/swap (held while the dvb module tunes);
	// m_ guards the fields the event handlers and GET read
	std::mutex op_, m_;
	std::condition_variable cv_;
	std::thread worker_;
	bool quit_ = false, lost_ = false, standby_ = false;

	bool active_ = false;
	Channel channel_;
	evo::services::TunerLease lease_;
	bool ca_ = false;
	std::string liveId_, problem_;
	std::string position_, size_;
	evo::player::VideoDecoder video_{0, 1};

	void run()
	{
		std::unique_lock<std::mutex> l(m_);
		while (!quit_) {
			cv_.wait(l, [this] { return quit_ || lost_ || standby_; });
			if (quit_)
				break;
			bool lost = lost_, sb = standby_;
			lost_ = standby_ = false;
			l.unlock();
			{
				std::lock_guard<std::mutex> op(op_);
				stopPip(lost ? "tuner-taken" : sb ? "standby" : "", true);
			}
			l.lock();
		}
	}

	/* ------------------------------------------------------------ PIP */

	// op_ held
	bool startPip(const std::string &id, std::string &code, std::string &err)
	{
		Channel c;
		if (!channels_->find(id, c)) {
			code = "not-found";
			err = "Sender nicht gefunden";
			return false;
		}
		if (c.source == "iptv" || c.radio) {
			code = "unsupported";
			err = c.radio ? "Radiosender haben kein Bild" : "IPTV-Sender gehen nicht als Bild im Bild";
			return false;
		}
		stopPip("", false);
		evo::services::TunerLease lease;
		if (!tuners_->leasePip(c.tp, lease, err)) {
			code = "no-tuner";
			fail(c, "no-tuner", err);
			return false;
		}
		// the channel's video PID from its PMT, read on the PIP's demux
		evo::dvb::Pmt pmt;
		uint16_t pmtPid = 0;
		std::vector<uint8_t> pmtSec;
		if (!readService(lease.adapter, lease.demux, c.sid, pmtPid, pmt, pmtSec, err) || !pmt.video()) {
			tuners_->releasePip(lease);
			if (err.empty())
				err = "Sender ohne Bild";
			code = "stream-error";
			fail(c, "stream-error", err);
			return false;
		}
		Geometry g = geometry(position_, size_);
		video_.window(g.x, g.y, g.w, g.h);
		if (!video_.start(lease.demux, pmt.video()->pid, pmt.video()->decoderType, err)) {
			video_.close();
			tuners_->releasePip(lease);
			code = "decoder";
			fail(c, "decoder", err);
			return false;
		}
		video_.unfreeze();
		procWrite("/proc/stb/vmpeg/1/visible", "1");
		bool ca = !pmt.caids.empty();
		if (ca)
			publishCa(c, lease, pmtPid, pmtSec);
		{
			std::lock_guard<std::mutex> l(m_);
			active_ = true;
			channel_ = c;
			lease_ = lease;
			ca_ = ca;
			problem_.clear();
		}
		ctx_->log().info("Bild im Bild: " + c.name + " (Tuner " + std::to_string(lease.tuner) + ", demux " +
				 std::to_string(lease.demux) + ", v " + std::to_string(pmt.video()->pid) + (ca ? ", verschlüsselt" : "") + ")");
		publish();
		return true;
	}

	/** a failed start: the interface says why */
	void fail(const Channel &c, const std::string &problem, const std::string &err)
	{
		ctx_->log().warn("Bild im Bild " + c.name + ": " + err);
		{
			std::lock_guard<std::mutex> l(m_);
			problem_ = problem;
		}
		Json::Value e = stateJson();
		e["error"] = err;
		e["failed"] = c.name;
		ctx_->events().publish("pip", e);
	}

	// op_ held; `reason` for the interface ("" = asked for)
	void stopPip(const std::string &reason, bool publishIt)
	{
		evo::services::TunerLease lease;
		bool ca;
		std::string name;
		{
			std::lock_guard<std::mutex> l(m_);
			if (!active_)
				return;
			active_ = false;
			lease = lease_;
			ca = ca_;
			name = channel_.name;
			problem_ = reason;
		}
		hidePlane(1);
		video_.close(); // stop with blank, demux filter closed
		if (ca) {
			Json::Value e;
			e["id"] = "pip";
			e["active"] = false;
			ctx_->events().publish("ca-service", e);
		}
		tuners_->releasePip(lease);
		ctx_->log().info("Bild im Bild aus: " + name + (reason.empty() ? "" : " (" + reason + ")"));
		if (publishIt)
			publish();
	}

	void publishCa(const Channel &c, const evo::services::TunerLease &lease, uint16_t pmtPid, const std::vector<uint8_t> &sec)
	{
		static const char *hx = "0123456789abcdef";
		std::string h;
		for (uint8_t b : sec) {
			h += hx[b >> 4];
			h += hx[b & 15];
		}
		Json::Value e;
		e["id"] = "pip";
		e["active"] = true;
		e["channelId"] = c.id;
		e["name"] = c.name + " (Bild im Bild)";
		e["adapter"] = lease.adapter;
		e["demux"] = lease.demux;
		e["pmtPid"] = pmtPid;
		e["sid"] = c.sid;
		e["onid"] = c.tp.onid;
		e["tsid"] = c.tp.tsid;
		e["sat"] = c.tp.isSat();
		e["cable"] = c.tp.delivery == evo::services::Transponder::Delivery::DvbC;
		e["orbitalPosition"] = c.tp.orbitalPosition;
		e["section"] = h;
		ctx_->events().publish("ca-service", e);
	}

	/** PAT → PMT of `sid` on `demux` (the recordings module does the same) */
	static bool readService(int adapter, int demux, uint16_t sid, uint16_t &pmtPid, evo::dvb::Pmt &pmt,
				std::vector<uint8_t> &sec, std::string &err)
	{
		evo::dvb::DemuxFilter f;
		if (!f.open(adapter, demux) || !f.section(0, 0x00, -1, true)) {
			err = "PAT: " + f.error();
			return false;
		}
		auto pat = f.readSection(3000);
		pmtPid = pat.empty() ? 0 : evo::dvb::patPmtPid(pat, sid);
		if (!pmtPid) {
			err = pat.empty() ? "keine PAT" : "Sender nicht in der PAT";
			return false;
		}
		if (!f.open(adapter, demux) || !f.section(pmtPid, 0x02, sid, true)) {
			err = "PMT: " + f.error();
			return false;
		}
		sec = f.readSection(3000);
		if (sec.empty() || !evo::dvb::parsePmt(sec, pmt)) {
			err = "keine PMT";
			return false;
		}
		return true;
	}

	/* ------------------------------------------------------------ API */

	Json::Value stateJson()
	{
		std::lock_guard<std::mutex> l(m_);
		Json::Value j;
		j["active"] = active_;
		if (active_) {
			Json::Value c;
			c["id"] = channel_.id;
			c["name"] = channel_.name;
			c["number"] = channel_.number;
			if (channel_.encrypted)
				c["encrypted"] = true;
			j["channel"] = c;
			j["tuner"] = lease_.tuner;
		}
		if (!problem_.empty())
			j["problem"] = problem_;
		j["position"] = position_;
		j["size"] = size_;
		Geometry g = geometry(position_, size_);
		Json::Value w;
		w["x"] = g.x;
		w["y"] = g.y;
		w["width"] = g.w;
		w["height"] = g.h;
		w["planeWidth"] = 720;
		w["planeHeight"] = 576;
		j["window"] = w;
		return j;
	}

	void publish() { ctx_->events().publish("pip", stateJson()); }

	void routes(evo::Router &http)
	{
		http.add("GET", "/pip", [this](const Request &) { return Response::json(stateJson()); });

		http.add("POST", "/pip", [this](const Request &r) {
			std::string id = r.body.get("channel", "").asString();
			if (id.empty()) {
				std::lock_guard<std::mutex> l(m_);
				id = liveId_;
			}
			if (id.empty())
				return Response::error(400, "no-channel", "Kein Sender");
			std::lock_guard<std::mutex> op(op_);
			std::string code, err;
			if (!startPip(id, code, err))
				return Response::error(code == "not-found" ? 404 : code == "unsupported" ? 400 : 409, code, err);
			return Response::json(stateJson());
		});

		http.add("DELETE", "/pip", [this](const Request &) {
			std::lock_guard<std::mutex> op(op_);
			stopPip("", true);
			return Response::json(stateJson());
		});

		// live TV to the PIP's channel, the PIP to live TV's
		http.add("POST", "/pip/swap", [this](const Request &) {
			std::lock_guard<std::mutex> op(op_);
			std::string pipId, liveId;
			{
				std::lock_guard<std::mutex> l(m_);
				if (!active_)
					return Response::error(409, "inactive", "Bild im Bild ist aus");
				pipId = channel_.id;
				liveId = liveId_;
			}
			std::string code, err;
			// the PIP first: it takes the tuner live TV is on (shared), live
			// TV then moves to the one the PIP had
			if (!liveId.empty() && liveId != pipId && !startPip(liveId, code, err))
				stopPip("", true);
			Json::Value z;
			z["channel"] = pipId;
			ctx_->events().publish("zap-request", z);
			return Response::json(stateJson());
		});

		http.add("PUT", "/pip", [this](const Request &r) {
			std::string pos, size;
			{
				std::lock_guard<std::mutex> l(m_);
				pos = r.body.get("position", position_).asString();
				size = r.body.get("size", size_).asString();
			}
			if (!validPosition(pos) || !validSize(size))
				return Response::error(400, "invalid", "position oder size ungültig");
			std::lock_guard<std::mutex> op(op_);
			bool active;
			{
				std::lock_guard<std::mutex> l(m_);
				position_ = pos;
				size_ = size;
				active = active_;
			}
			Json::Value s = ctx_->settings().load();
			if (!s.isObject())
				s = Json::Value(Json::objectValue);
			s["position"] = pos;
			s["size"] = size;
			ctx_->settings().save(s);
			if (active) {
				Geometry g = geometry(pos, size);
				video_.window(g.x, g.y, g.w, g.h);
			}
			publish();
			return Response::json(stateJson());
		});
	}
};

} // namespace

EVO_MODULE(PipModule)
