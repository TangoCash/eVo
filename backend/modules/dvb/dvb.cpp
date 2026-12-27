// The dvb module: tuners (DVB API v5, frontend.cpp), satellite equipment
// control (sec.cpp), FBC tuner sets (fbc.cpp) and live TV: a zap tunes a
// frontend, points demux 0 at it, reads PAT and PMT and hands the PIDs to
// the player module's decoders (service "av"); the event "tuned" tells
// the epg module which demux to read EIT from.
//
// Channel scan: POST /scan {tuner, kind "sat"|"cable"|"terrestrial",
// satellites (sat), region (cable/terrestrial: a name of GET
// /scan/regions?kind, or "full"), network, freeOnly, clear} takes the tuner
// (from live TV or the epg module too; not from a recording), tunes every
// transponder satellites.xml lists for those satellites (evo's own, from
// OpenPLi, else neutrino's) — or
// the cable network of cables.xml / the region of terrestrial.xml (enigma2's
// files, read where they are; "full": every channel of the band) — and,
// with `network`, the ones the NIT names (satellite: on those satellites;
// cable, DVB-T: their delivery descriptors; DVB-T2 only from the lists).
// Terrestrial transponders without a system try DVB-T2, then DVB-T; the
// tuner's `antennaPower` puts 5 V on the antenna input. Per transponder the SDT (the
// services: name, provider, type, free_CA_mode) on a demux of its own
// (from the pool, freeDemux). TV and radio services go to the channels module
// (ChannelList::applyScan: added or brought up to date, provider lists;
// `clear` removes the scanned satellites' channels not found again). GET
// /scan, DELETE /scan (stops; nothing is written), GET /scan/regions?kind
// (the networks/regions, "full" first), event "scan" {status}
// = the interface's ScanStatus. Cable and terrestrial are untested on a
// box (the hd51 has DVB-S2 tuners only).
//
// Remote tuners (service "remote-tuners", module tunershare): other boxes'
// tuners, added behind the own ones while their box is there (event
// "remote-tuners"). Live TV, recordings and picture in picture take one only
// when no tuner of this box fits (recordings and picture in picture: no free
// one - a free remote tuner comes before taking picture in picture's or live
// TV's away); it is tuned on the other box, the TS comes
// through a virtual frontend, and it is freed there as soon as nothing here
// uses it. They are not lent on (epg, leaseShared), not scanned, not in GET
// /tuners (unless ?remote=true). leaseShared lends a tuner of this box to
// another box (state "shared"): live TV, a recording or picture in picture
// take it back ("share-lost").
//
// Settings (dvb.json): tuners keyed "a<adapter>f<frontend>" with the
// interface's TunerConfig, lastChannel. Tuners without a configuration are
// taken from neutrino's frontend.conf when there is one.
#include "module.h"
#include "devices.h"
#include "fbc.h"
#include "frontend.h"
#include "sec.h"
#include "tunercfg.h"
#include "scan.h"

#include "demux.h"
#include "psi.h"
#include "evo/services/av.h"
#include "evo/services/channels.h"
#include "evo/services/playback.h"
#include "evo/services/streamresolver.h"
#include "evo/services/remotetuners.h"
#include "evo/services/soundprefs.h"
#include "evo/services/tuners.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <functional>
#include <linux/dvb/frontend.h>
#include <map>
#include <memory>
#include <mutex>
#include <pugixml.hpp>
#include <random>
#include <set>
#include <string>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

using evo::Request;
using evo::Response;
using evo::services::Channel;
using evo::services::Transponder;

std::string hex4(unsigned v)
{
	char b[8];
	snprintf(b, sizeof(b), "0x%04X", v & 0xffff);
	return b;
}

std::string positionText(int pos)
{
	char b[16];
	snprintf(b, sizeof(b), "%d.%d°%c", std::abs(pos) / 10, std::abs(pos) % 10, pos < 0 ? 'W' : 'E');
	return b;
}

/** the same transponder (frequencies a few MHz apart are one: the lists
 *  of different sources round them differently) */
bool sameTp(const Transponder &a, const Transponder &b)
{
	if (a.isSat() != b.isSat() || (a.isSat() && (a.orbitalPosition != b.orbitalPosition || a.horizontal() != b.horizontal())))
		return false;
	if (a.onid && b.onid && a.tsid && b.tsid)
		return a.onid == b.onid && a.tsid == b.tsid;
	uint32_t d = a.frequency > b.frequency ? a.frequency - b.frequency : b.frequency - a.frequency;
	return d < 3000;
}

struct Tuner {
	evo::dvb::FrontendDev dev;
	std::unique_ptr<evo::dvb::Frontend> fe;
	Json::Value config;
	std::string state = "idle"; // idle | live | epg | recording | pip | scan | shared
	/** holds on this tuner (leaseRecording, leasePip) and their
	 *  transponder; `pips` of them are picture in picture */
	int recordings = 0;
	int pips = 0;
	Transponder recTp;
	bool fbc = false;
	int fbcSet = -1, fbcNumber = 0;
	bool fbcRoot = false;
	/** a remote tuner: its key (service "remote-tuners"), what it receives;
	 *  `gone` while its box is away (the slot is reused); `tuned` while it
	 *  is reserved on the other box */
	std::string remote;
	evo::services::RemoteTuner rinfo;
	bool gone = false, tuned = false;
	/** demuxes from the pool (freeDemux): the recordings' and PiP's while
	 *  `recordings` > 0, the epg's, the scan's or another box's while
	 *  `state` says so; stale values otherwise */
	int holdDemux = -1, auxDemux = -1;
	bool isRemote() const { return !remote.empty(); }
	std::string key() const { return "a" + std::to_string(dev.adapter) + "f" + std::to_string(dev.frontend); }
};

/** own and remote tuners together (the tuner letters go up to Z) */
constexpr size_t MAX_TUNERS = 26;

class DvbModule : public evo::Module, public evo::services::Tuners {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "dvb";
		i.title = "Live-TV (DVB-S/S2, DVB-C, DVB-T/T2)";
		i.version = "0.2";
		i.depends = {"player", "channels"};
		i.uses = {"epg"};
		i.features = {"live-tv", "tuners", "scan", "sat", "unicable", "positioner", "fbc"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		av_ = ctx.services().get<evo::services::AvOutput>("av");
		channels_ = ctx.services().get<evo::services::ChannelList>("channels");
		playback_ = ctx.services().get<evo::services::Playback>("playback");
		if (!av_ || !channels_) {
			ctx.log().warn("dvb braucht die Module player und channels");
			return false;
		}
		auto devs = evo::dvb::findFrontends();
		if (devs.empty()) {
			ctx.log().warn("Kein Tuner gefunden (/dev/dvb/adapter*/frontend*)");
			return false;
		}
		settings_ = ctx.settings().load();
		if (!settings_.isObject())
			settings_ = Json::Value(Json::objectValue);
		std::string feConf = settings_.get("neutrinoFrontendConf", "/var/tuxbox/config/zapit/frontend.conf").asString();
		auto neutrino = evo::dvb::readKeyValueFile(feConf);
		bool changed = false;
		// remote tuners come later (syncRemotes): no reallocation under the
		// threads that hold a Tuner& (the scan)
		tuners_.reserve(MAX_TUNERS);
		for (auto &d : devs) {
			auto t = std::make_unique<Tuner>();
			t->dev = d;
			t->fe.reset(new evo::dvb::Frontend(d.adapter, d.frontend));
			std::string err;
			if (!t->fe->open(err))
				ctx.log().warn("tuner " + std::to_string(d.index) + ": " + err);
			else if (t->fe->name().rfind("evo remote", 0) == 0)
				continue; // a virtual frontend of the tunershare module
			const Json::Value &saved = settings_["tuners"][t->key()];
			if (saved.isObject())
				t->config = saved;
			else {
				t->config = evo::dvb::importNeutrino(neutrino, d.adapter, d.frontend);
				if (!t->config.isNull())
					ctx.log().info("tuner " + std::to_string(d.index) + ": Einstellungen aus " + feConf);
				else
					t->config = evo::dvb::defaultConfig();
				settings_["tuners"][t->key()] = t->config;
				changed = true;
			}
			ctx.log().info("tuner " + std::to_string(d.index) + ": " + d.path + " " + t->fe->name() + " (" +
				       t->config.get("mode", "sat").asString() + ", " + t->config.get("switch", "none").asString() + ")");
			tuners_.push_back(std::move(t));
		}
		if (changed)
			ctx.settings().save(settings_);
		localTuners_ = (int)tuners_.size();
		for (int d = 0; d < 32; d++)
			if (access(evo::dvb::demuxPath(0, d).c_str(), F_OK) == 0)
				demuxCount_ = d + 1;
		probeFbc(ctx);
		routes(ctx);
		ctx.services().provide<evo::services::Tuners>("tuners", this);
		// standby (system module): live TV off and its tuner free (for the
		// EPG, the user band of a unicable tuner too); on waking the channel
		// again — on the worker, the event comes on an HTTP thread
		standbyToken_ = ctx.events().subscribe("standby", [this](const Json::Value &e) {
			std::lock_guard<std::mutex> l(wm_);
			standbyWanted_ = e.get("on", false).asBool() ? 1 : 0;
			wcv_.notify_all();
		});
		// a file or stream (player module) ended: the channel again, unless
		// live TV ended it itself (reason "dvb") — on the worker as well
		playbackToken_ = ctx.events().subscribe("playback", [this](const Json::Value &e) {
			if (e.get("active", false).asBool() || e.get("reason", "").asString() == "dvb")
				return;
			std::lock_guard<std::mutex> l(wm_);
			rezapWanted_ = true;
			wcv_.notify_all();
		});
		// another module wants a channel (a zap timer of the recordings module)
		zapRequestToken_ = ctx.events().subscribe("zap-request", [this](const Json::Value &e) {
			std::lock_guard<std::mutex> l(wm_);
			zapWanted_ = e.get("channel", "").asString();
			wcv_.notify_all();
		});

		// the tunershare module: other boxes' tuners came or went, or one
		// of them was taken back by its box
		remoteToken_ = ctx.events().subscribe("remote-tuners", [this](const Json::Value &) {
			std::lock_guard<std::mutex> l(wm_);
			remoteSync_ = true;
			wcv_.notify_all();
		});
		remoteLostToken_ = ctx.events().subscribe("remote-tuner-lost", [this](const Json::Value &e) {
			std::lock_guard<std::mutex> l(wm_);
			remoteLost_.push_back(e.get("key", "").asString());
			wcv_.notify_all();
		});

		soundToken_ = ctx.events().subscribe("sound-prefs", [this](const Json::Value &) {
			std::lock_guard<std::mutex> l(wm_);
			soundWanted_ = true;
			wcv_.notify_all();
		});

		worker_ = std::thread([this] { run(); });
		return true;
	}

	void stop() override
	{
		scanStop_ = true;
		if (scanThread_.joinable())
			scanThread_.join();
		{
			std::lock_guard<std::mutex> l(wm_);
			quit_ = true;
		}
		wcv_.notify_all();
		if (worker_.joinable())
			worker_.join();
		ctx_->events().unsubscribe(standbyToken_);
		ctx_->events().unsubscribe(playbackToken_);
		ctx_->events().unsubscribe(zapRequestToken_);
		ctx_->events().unsubscribe(remoteToken_);
		ctx_->events().unsubscribe(remoteLostToken_);
		ctx_->events().unsubscribe(soundToken_);
		std::lock_guard<std::mutex> l(zap_);
		av_->stopAv();
		pmtFilter_.close();
		for (auto &t : tuners_)
			if (t->fe->isOpen()) {
				t->fe->standby(evo::dvb::secConfig(t->config)); // free the user band
				t->fe->close();
			}
	}

private:
	evo::Context *ctx_ = nullptr;
	// the scan: one at a time, its thread; status under scanM_
	std::mutex scanM_;
	Json::Value scanStatus_;
	std::thread scanThread_;
	std::mutex scanStartM_;
	std::atomic<bool> scanStop_{false};
	evo::services::AvOutput *av_ = nullptr;
	evo::services::ChannelList *channels_ = nullptr;
	evo::services::Playback *playback_ = nullptr; // optional
	Json::Value settings_;
	std::vector<std::unique_ptr<Tuner>> tuners_;
	evo::dvb::CFBCTunerManager fbc_;

	// zap state, under zap_
	std::mutex zap_;
	Channel current_;
	bool haveCurrent_ = false;
	// what event video said last (videoChange)
	std::string lastVideo_;
	int liveTuner_ = -1;
	std::string problem_;
	evo::dvb::Pmt pmt_;
	int audioIndex_ = 0;
	evo::dvb::DemuxFilter pmtFilter_;

	std::thread worker_;
	std::mutex wm_;
	std::condition_variable wcv_;
	bool quit_ = false;
	evo::Events::Token standbyToken_ = 0;
	int standbyWanted_ = -1; // under wm_: -1 nothing to do, 0 wake, 1 standby
	bool soundWanted_ = false; // under wm_: the audio track preference changed
	int soundToken_ = 0;
	bool rezapWanted_ = false; // under wm_: a playback ended
	evo::Events::Token playbackToken_ = 0;
	std::string zapWanted_; // under wm_: channel id (event zap-request)
	evo::Events::Token zapRequestToken_ = 0;
	bool remoteSync_ = false;              // under wm_: event remote-tuners
	std::vector<std::string> remoteLost_;  // under wm_: event remote-tuner-lost
	evo::Events::Token remoteToken_ = 0, remoteLostToken_ = 0;
	int localTuners_ = 0, demuxCount_ = 8;
	std::string tuneChannel_; // under zap_: the channel a zap tunes for (remote tuners)
	std::mutex infoM_;
	std::vector<evo::services::TunerInfo> lastInfo_; // under infoM_: tunerInfo() while zap_ is taken
	bool standby_ = false;   // under zap_
	std::chrono::steady_clock::time_point lastRetry_; // worker thread only
	std::chrono::steady_clock::time_point iptvStarted_; // under zap_

	/* ------------------------------------------------------------- FBC */

	// The built-in frontends in slot order, as neutrino's femanager does
	// it: the positions of an FBC set are counted by the slots met before.
	// Slots are frontend numbers on adapter0 (/proc/stb/frontend/<n>);
	// tuners on other adapters are never FBC.
	void probeFbc(evo::Context &ctx)
	{
		fbc_.log = [&ctx](const std::string &l) { ctx.log().info(l); };
		fbc_.Clear();
		for (auto &t : tuners_) {
			if (t->isRemote() || !evo::dvb::fbcCapable(t->dev))
				continue;
			if (fbc_.Init(t->dev.frontend, t->fe->canSat())) {
				t->fbc = true;
				t->fbcSet = fbc_.GetSetID(t->dev.frontend);
				t->fbcRoot = fbc_.IsRoot(t->dev.frontend);
				t->fbcNumber = fbc_.GetNumberInKind(t->dev.frontend);
			}
		}
	}

	/* ---------------------------------------------------------- worker */

	// zaps the last channel at start, then reports the signal of the live
	// tuner every second
	void run()
	{
		Channel c;
		std::string last = settings_.get("lastChannel", "").asString();
		if ((!last.empty() && channels_->find(last, c)) || channels_->first(c)) {
			std::string err;
			zapTo(c, err);
		}
		std::unique_lock<std::mutex> l(wm_);
		while (!quit_) {
			wcv_.wait_for(l, std::chrono::seconds(1));
			if (quit_)
				break;
			int sb = standbyWanted_;
			standbyWanted_ = -1;
			bool rezap = rezapWanted_;
			rezapWanted_ = false;
			std::string zapId;
			zapId.swap(zapWanted_);
			bool sound = soundWanted_;
			soundWanted_ = false;
			bool sync = remoteSync_;
			remoteSync_ = false;
			std::vector<std::string> lost;
			lost.swap(remoteLost_);
			l.unlock();
			bool rezapLost = false;
			for (const auto &k : lost)
				rezapLost |= remoteLost(k);
			if (sync)
				rezapLost |= syncRemotes();
			freeIdleRemotes();
			if (sb == 1)
				enterStandby();
			else if (sb == 0)
				leaveStandby();
			if (!zapId.empty()) {
				Channel zc;
				std::string err;
				if (channels_->find(zapId, zc))
					zapTo(zc, err);
			} else if (rezap || rezapLost || retryDue())
				zapAgain();
			if (sound)
				applySoundPrefs();
			Json::Value s, video;
			{
				std::lock_guard<std::mutex> z(zap_);
				if (liveTuner_ >= 0)
					s = signalJson(signalOf(*tuners_[liveTuner_]));
				video = videoChange();
			}
			if (!video.isNull())
				ctx_->events().publish("video", video);
			if (!s.isNull()) {
				Json::Value e;
				e["signal"] = s;
				ctx_->events().publish("signal", e);
			}
			l.lock();
		}
	}

	/* --------------------------------------------------------- standby */

	void enterStandby()
	{
		std::lock_guard<std::mutex> l(zap_);
		if (standby_)
			return;
		standby_ = true;
		publishZapping("");
		av_->stopAv();
		pmtFilter_.close();
		if (liveTuner_ >= 0) {
			Tuner &t = *tuners_[liveTuner_];
			if (t.recordings == 0)
				park(t); // unicable: the user band free
			leaveTuner(liveTuner_);
		}
		liveTuner_ = -1;
		// no live transponder: the epg module closes its filters
		Json::Value e;
		e["tuner"] = -1;
		e["adapter"] = -1;
		ctx_->events().publish("tuned", e);
		ctx_->log().info("Standby: Live-TV aus, Tuner frei");
	}

	void leaveStandby()
	{
		Channel c;
		{
			std::lock_guard<std::mutex> l(zap_);
			if (!standby_)
				return;
			standby_ = false;
			if (!haveCurrent_)
				return;
			c = current_;
		}
		std::string err;
		zapTo(c, err);
	}

	/** an IPTV channel: no tuner, the player module plays its address
	 *  (libeplayer3); live TV's tuner is left (zap_ held) */
	bool zapIptv(const Channel &c, std::string &err)
	{
		if (liveTuner_ >= 0) {
			Tuner &t = *tuners_[liveTuner_];
			if (t.recordings == 0)
				park(t); // unicable: the user band free
			leaveTuner(liveTuner_);
			liveTuner_ = -1;
		}
		pmtFilter_.close();
		publishTuned(nullptr, c); // no live transponder: epg and ca-softcam let go
		if (!playback_) {
			problem_ = "stream-error";
			err = "IPTV braucht die Wiedergabe des Moduls player";
			finishZap(err);
			return false;
		}
		evo::services::PlayRequest p;
		p.url = c.url;
		p.headers = c.headers;
		if (!c.resolver.empty()) {
			// its module gives the address now (started after this one: asked for by name each time)
			auto *res = ctx_->services().get<evo::services::StreamResolver>("stream:" + c.resolver);
			evo::services::StreamAddress a;
			if (!res)
				err = "Das Modul " + c.resolver + " läuft nicht";
			else if (res->resolve(c, a, err)) {
				p.url = a.url;
				p.headers = a.headers;
				p.drm = a.drm;
			}
			p.privateUrl = true;
		}
		p.kind = "iptv";
		p.title = c.name;
		p.channel = channelJson(c);
		p.ref = c.id;
		iptvStarted_ = std::chrono::steady_clock::now();
		if (p.url.empty() || !playback_->play(p, err)) {
			problem_ = "stream-error";
			if (err.empty())
				err = "Keine Adresse";
			finishZap(err);
			return false;
		}
		ctx_->log().info("zap " + c.name + " (IPTV)");
		finishZap("");
		return true;
	}

	/** the current channel again (after a file playback; an IPTV stream
	 *  that ended — not when it ended right after its start) */
	/** live TV without a tuner ("no-tuner") tries again every 5 s once one
	 *  receives its transponder (a recording ended, another box's tuner
	 *  free again) */
	bool retryDue()
	{
		auto now = std::chrono::steady_clock::now();
		if (now - lastRetry_ < std::chrono::seconds(5))
			return false;
		lastRetry_ = now;
		std::lock_guard<std::mutex> l(zap_);
		return haveCurrent_ && !standby_ && problem_ == "no-tuner" && liveTuner_ < 0 && current_.source != "iptv" &&
		       pickTuner(current_.tp) >= 0;
	}

	void zapAgain()
	{
		Channel c;
		{
			std::lock_guard<std::mutex> l(zap_);
			if (standby_ || !haveCurrent_)
				return;
			c = current_;
			if (c.source == "iptv" && std::chrono::steady_clock::now() - iptvStarted_ < std::chrono::seconds(10)) {
				problem_ = "stream-error";
				finishZap("Stream nach dem Start beendet");
				return;
			}
		}
		std::string err;
		zapTo(c, err, true);
	}

	/** a file or stream plays (player module) */
	bool playbackActive() { return playback_ && playback_->status().active; }

	/* ------------------------------------------------------------- zap */

	/** can tuner `i` receive `tp` (configuration, delivery system) */
	bool fits(int i, const Transponder &tp)
	{
		const Tuner &t = *tuners_[i];
		if (t.isRemote()) {
			// free on its box, or ours already
			if (t.gone || !(t.rinfo.free || t.tuned))
				return false;
			const std::string want = tp.isSat() ? "DVB-S2" : tp.delivery == Transponder::Delivery::DvbC ? "DVB-C" : "DVB-T2";
			const auto &ty = t.rinfo.types;
			if (std::find(ty.begin(), ty.end(), want) == ty.end())
				return false;
			const auto &sats = t.rinfo.satellites;
			return !tp.isSat() || std::find(sats.begin(), sats.end(), tp.orbitalPosition) != sats.end();
		}
		std::string mode = t.config.get("mode", "sat").asString();
		if (!t.fe->isOpen() || mode == "off" || mode == "loop" || t.state == "scan")
			return false;
		if (tp.isSat())
			return mode == "sat" && t.fe->canSat() && evo::dvb::lnbFor(t.config, tp.orbitalPosition);
		if (tp.delivery == Transponder::Delivery::DvbC)
			return mode == "cable" && t.fe->canCable();
		return mode == "terrestrial" && t.fe->canTerr();
	}

	/** a tuner that can receive `tp`: the box's own ones, a remote one only
	 *  when none of them fits */
	int pickTuner(const Transponder &tp)
	{
		int i = pickTunerOf(tp, false);
		return i >= 0 ? i : pickTunerOf(tp, true);
	}

	/** of the own (remote: the remote) tuners: the live one first, then
	 *  the idle ones, a lent one (epg, then another box's) last — live TV
	 *  takes it back */
	int pickTunerOf(const Transponder &tp, bool remote)
	{
		auto mine = [&](int i) { return tuners_[i]->isRemote() == remote; };
		// a recording's tuner on this transponder: shared, no retune
		for (int i = 0; i < (int)tuners_.size(); i++)
			if (mine(i) && tuners_[i]->recordings > 0 && sameTp(tuners_[i]->recTp, tp))
				return i;
		if (liveTuner_ >= 0 && mine(liveTuner_) && tuners_[liveTuner_]->recordings == 0 && fits(liveTuner_, tp))
			return liveTuner_;
		int lent = -1, shared = -1;
		for (int i = 0; i < (int)tuners_.size(); i++)
			if (mine(i) && tuners_[i]->recordings == 0 && fits(i, tp)) {
				if (tuners_[i]->state == "epg") {
					if (lent < 0)
						lent = i;
				} else if (tuners_[i]->state == "shared") {
					if (shared < 0)
						shared = i;
				} else
					return i;
			}
		if (lent >= 0)
			return lent;
		if (shared >= 0)
			return shared;
		// picture in picture gives its tuner up
		for (int i = 0; i < (int)tuners_.size(); i++)
			if (mine(i) && pipOnly(*tuners_[i]) && fits(i, tp)) {
				dropPip(i);
				return i;
			}
		return -1;
	}

	/** state of a tuner live TV leaves */
	void leaveTuner(int i)
	{
		Tuner &t = *tuners_[i];
		t.state = t.recordings > 0 ? heldState(t) : "idle";
		if (t.state == "idle" && t.isRemote())
			park(t); // free on the other box
	}

	/** a tuner nothing here uses any more: the user band of a unicable
	 *  tuner free; a remote one freed on its box */
	void park(Tuner &t)
	{
		if (t.isRemote()) {
			if (t.tuned)
				if (auto *r = remote())
					r->release(t.remote);
			t.tuned = false;
			return;
		}
		t.fe->standby(evo::dvb::secConfig(t.config));
	}

	evo::services::RemoteTuners *remote() { return ctx_->services().get<evo::services::RemoteTuners>("remote-tuners"); }

	evo::dvb::SignalInfo signalOf(const Tuner &t)
	{
		if (!t.isRemote())
			return t.fe->signal();
		evo::dvb::SignalInfo s;
		auto *r = remote();
		s.locked = t.tuned && r && r->active(t.remote);
		return s;
	}

	/* --------------------------------------------------- remote tuners */

	/** the remote tuners as the tunershare module lists them: new ones
	 *  added (into a gone one's slot), the ones gone marked; true when live
	 *  TV lost its tuner (zap again) */
	bool syncRemotes()
	{
		auto *r = remote();
		std::vector<evo::services::RemoteTuner> list;
		if (r)
			list = r->list();
		std::lock_guard<std::mutex> l(zap_);
		bool rezap = false;
		std::set<std::string> seen;
		for (const auto &rt : list) {
			seen.insert(rt.key);
			int slot = -1;
			for (int i = localTuners_; i < (int)tuners_.size() && slot < 0; i++)
				if (tuners_[i]->remote == rt.key)
					slot = i;
			for (int i = localTuners_; i < (int)tuners_.size() && slot < 0; i++)
				if (tuners_[i]->gone && tuners_[i]->state == "idle" && tuners_[i]->recordings == 0)
					slot = i;
			if (slot < 0 && tuners_.size() >= MAX_TUNERS)
				continue;
			if (slot < 0) {
				auto t = std::make_unique<Tuner>();
				t->dev.adapter = 0;
				t->dev.frontend = -1;
				t->dev.index = (int)tuners_.size();
				t->fe.reset(new evo::dvb::Frontend(0, -1)); // never opened
				tuners_.push_back(std::move(t));
				slot = (int)tuners_.size() - 1;
			}
			Tuner &t = *tuners_[slot];
			if (t.remote != rt.key || t.gone)
				ctx_->log().info("Tuner " + std::to_string(slot) + ": " + rt.boxName + " Tuner " + std::to_string(rt.tuner) + " (Netz)");
			t.remote = rt.key;
			t.rinfo = rt;
			t.gone = false;
		}
		for (int i = localTuners_; i < (int)tuners_.size(); i++) {
			Tuner &t = *tuners_[i];
			if (t.gone || seen.count(t.remote))
				continue;
			ctx_->log().info("Tuner " + std::to_string(i) + " (" + t.rinfo.boxName + ") nicht mehr im Netz");
			t.gone = true;
			rezap |= loseRemote(i);
		}
		return rezap;
	}

	/** the other box took remote tuner `key` back */
	bool remoteLost(const std::string &key)
	{
		std::lock_guard<std::mutex> l(zap_);
		for (int i = localTuners_; i < (int)tuners_.size(); i++)
			if (tuners_[i]->remote == key) {
				tuners_[i]->rinfo.free = false; // until its box says otherwise
				return loseRemote(i);
			}
		return false;
	}

	/** remote tuner `i` gives no TS any more (zap_ held): live TV stops on
	 *  it (true: zap again, to another tuner), picture in picture lets go */
	bool loseRemote(int i)
	{
		Tuner &t = *tuners_[i];
		bool live = i == liveTuner_;
		dropPip(i);
		if (t.recordings > 0) {
			// the recordings module moves them to another tuner
			ctx_->log().warn("Tuner " + std::to_string(i) + ": die Aufnahme darauf bekommt keine Daten mehr");
			Json::Value e;
			e["tuner"] = i;
			ctx_->events().publish("recording-tuner-lost", e);
		}
		if (live) {
			av_->stopAv();
			pmtFilter_.close();
			liveTuner_ = -1;
			problem_ = "no-tuner";
			publishTuned(nullptr, current_);
		}
		if (t.recordings == 0) {
			t.state = "idle";
			park(t);
		}
		return live && haveCurrent_ && !standby_;
	}

	/** remote tuners nothing here uses: free on their box */
	void freeIdleRemotes()
	{
		std::lock_guard<std::mutex> l(zap_);
		for (int i = localTuners_; i < (int)tuners_.size(); i++)
			if (tuners_[i]->tuned && tuners_[i]->state == "idle" && tuners_[i]->recordings == 0 && i != liveTuner_)
				park(*tuners_[i]);
	}

	/** a demux nobody reads (zap_ held): live TV has demux 0, every other
	 *  reader takes one from the rest while it reads (recordings and PiP
	 *  of a tuner share theirs) — no fixed layout, boxes have 5 (hd60) to
	 *  8 or more; -1 when all are taken */
	int freeDemux()
	{
		for (int d = 1; d < demuxCount_; d++) {
			bool taken = false;
			for (const auto &tp : tuners_) {
				const Tuner &k = *tp;
				taken |= k.recordings > 0 && k.holdDemux == d;
				taken |= k.auxDemux == d && (k.state == "epg" || k.state == "scan" || k.state == "shared");
			}
			if (!taken)
				return d;
		}
		return -1;
	}

	static const char *heldState(const Tuner &t) { return t.recordings > t.pips ? "recording" : "pip"; }

	/** a tuner only picture in picture holds */
	static bool pipOnly(const Tuner &t) { return t.pips > 0 && t.recordings == t.pips; }

	/** live TV or a recording takes a tuner from picture in picture: the
	 *  pip module stops on "pip-lost" (only takes the data: zap_ is held) */
	void dropPip(int i)
	{
		Tuner &t = *tuners_[i];
		if (!t.pips)
			return;
		t.recordings -= t.pips;
		t.pips = 0;
		if (i != liveTuner_)
			t.state = t.recordings > 0 ? heldState(t) : "idle";
		Json::Value e;
		e["tuner"] = i;
		ctx_->events().publish("pip-lost", e);
		ctx_->log().info("Tuner " + std::to_string(i) + " von Bild im Bild zurückgenommen");
	}

	/* ------------------------------------------------- lent tuners (epg) */

	// service "tuners": a tuner live TV does not use, tuned for someone
	// else on a demux of its own (freeDemux). Under zap_, so a zap waits for the tune (a lock takes
	// well under a second).
	bool lease(const Transponder &tp, evo::services::TunerLease &out, std::string &err) override
	{
		std::lock_guard<std::mutex> l(zap_);
		for (int i = 0; i < (int)tuners_.size(); i++) {
			Tuner &t = *tuners_[i];
			if (t.isRemote() || i == liveTuner_ || t.state != "idle" || !fits(i, tp))
				continue;
			if ((t.auxDemux = freeDemux()) < 0) {
				err = "kein Demux frei";
				return false;
			}
			if (!tune(t, tp, err, false))
				return false;
			out.tuner = i;
			out.adapter = t.dev.adapter;
			out.demux = t.auxDemux;
			if (!evo::dvb::setDemuxSource(t.dev.adapter, out.demux, t.dev.frontend, &err))
				return false;
			t.state = "epg";
			return true;
		}
		err = "kein freier Tuner";
		return false;
	}

	std::vector<Transponder> knownTransponders(int position) override
	{
		std::string path;
		{
			std::lock_guard<std::mutex> l(zap_);
			path = satellitesPath();
		}
		return evo::dvb::scan::satellitesXml(path, position);
	}

	void release(const evo::services::TunerLease &lease) override
	{
		std::lock_guard<std::mutex> l(zap_);
		if (lease.tuner >= 0 && lease.tuner < (int)tuners_.size() && tuners_[lease.tuner]->state == "epg")
			tuners_[lease.tuner]->state = "idle";
	}

	// recordings: the tuner already on `tp` (live TV or another recording),
	// else a free one (an epg lease is taken back: "tuned" tells the epg
	// module); a demux of its own (freeDemux), shared by the tuner's
	// recordings and PiP, whatever live TV does on demux 0
	bool leaseRecording(const Transponder &tp, evo::services::TunerLease &out, std::string &err) override
	{
		return hold(tp, out, err, false);
	}

	void releaseRecording(const evo::services::TunerLease &lease) override { unhold(lease, false); }

	// picture in picture: as a recording, from the tuners nobody else needs
	bool leasePip(const Transponder &tp, evo::services::TunerLease &out, std::string &err) override
	{
		return hold(tp, out, err, true);
	}

	void releasePip(const evo::services::TunerLease &lease) override { unhold(lease, true); }

	// tuner sharing: a tuner of this box for another one, below everything
	// this box does (an epg lease is taken back for it)
	bool leaseShared(const Transponder &tp, const std::vector<int> &allowed, evo::services::TunerLease &out, std::string &err) override
	{
		// a zap here may be waiting for the asking box (it zaps to a tuner
		// of this one at the same moment): give up after a while rather
		// than wait for each other until the call times out
		std::unique_lock<std::mutex> l(zap_, std::defer_lock);
		for (int i = 0; !l.try_lock(); i++) {
			if (i >= 100) {
				err = "die Box ist gerade beschäftigt";
				return false;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
		}
		for (const char *want : {"idle", "epg"})
			for (int i : allowed) {
				if (i < 0 || i >= (int)tuners_.size())
					continue;
				Tuner &t = *tuners_[i];
				if (t.isRemote() || i == liveTuner_ || t.recordings > 0 || t.state != want || !fits(i, tp))
					continue;
				int d = freeDemux(); // not the epg's, should it still read
				if (d < 0) {
					err = "kein Demux frei";
					return false;
				}
				takeTuner(i);
				if (!tune(t, tp, err)) {
					t.state = "idle";
					return false;
				}
				t.auxDemux = d;
				out.tuner = i;
				out.adapter = t.dev.adapter;
				out.demux = d;
				if (!evo::dvb::setDemuxSource(t.dev.adapter, out.demux, t.dev.frontend, &err)) {
					t.state = "idle";
					return false;
				}
				t.state = "shared";
				t.recTp = tp; // for a retune after a change of its settings
				ctx_->log().info("Tuner " + std::to_string(i) + " an eine andere Box (demux " + std::to_string(out.demux) + ")");
				return true;
			}
		err = "kein freier Tuner für diesen Transponder";
		return false;
	}

	void releaseShared(const evo::services::TunerLease &lease) override
	{
		std::lock_guard<std::mutex> l(zap_);
		if (lease.tuner < 0 || lease.tuner >= (int)tuners_.size() || tuners_[lease.tuner]->state != "shared")
			return; // taken back
		Tuner &t = *tuners_[lease.tuner];
		t.state = "idle";
		park(t);
	}

	std::vector<evo::services::TunerInfo> tunerInfo() override
	{
		// the heartbeat asks: during a zap (which may wait for another box)
		// the last answer
		std::unique_lock<std::mutex> l(zap_, std::try_to_lock);
		if (!l) {
			std::lock_guard<std::mutex> c(infoM_);
			return lastInfo_;
		}
		std::vector<evo::services::TunerInfo> out;
		for (int i = 0; i < (int)tuners_.size(); i++) {
			const Tuner &t = *tuners_[i];
			if (t.gone)
				continue;
			evo::services::TunerInfo x;
			x.tuner = i;
			x.remote = t.isRemote();
			x.name = tunerName(i);
			if (t.isRemote()) {
				x.types = t.rinfo.types;
				x.satellites = t.rinfo.satellites;
			} else {
				std::string mode = t.config.get("mode", "sat").asString();
				if (t.fe->canSat() && mode == "sat")
					x.types.push_back("DVB-S2");
				if (t.fe->canCable() && mode == "cable")
					x.types.push_back("DVB-C");
				if (t.fe->canTerr() && mode == "terrestrial")
					x.types.push_back("DVB-T2");
				if (mode == "sat")
					for (const auto &lnb : t.config["lnbs"])
						if (lnb.isMember("satellite"))
							x.satellites.push_back(lnb["satellite"].asInt());
			}
			std::string mode = t.config.get("mode", "sat").asString();
			x.state = !t.isRemote() && (!t.fe->isOpen() || mode == "off" || mode == "loop") ? "off" : t.state;
			out.push_back(x);
		}
		std::lock_guard<std::mutex> c(infoM_);
		lastInfo_ = out;
		return out;
	}

	/** another box loses tuner `i` (zap_ held) */
	void shareLost(int i)
	{
		Json::Value e;
		e["tuner"] = i;
		ctx_->events().publish("share-lost", e);
		ctx_->log().info("Tuner " + std::to_string(i) + " von der anderen Box zurückgenommen");
	}

	bool hold(const Transponder &tp, evo::services::TunerLease &out, std::string &err, bool pip)
	{
		std::lock_guard<std::mutex> l(zap_);
		int pick = -1;
		for (int i = 0; i < (int)tuners_.size() && pick < 0; i++)
			if (tuners_[i]->recordings > 0 && sameTp(tuners_[i]->recTp, tp))
				pick = i;
		if (pick < 0 && liveTuner_ >= 0 && haveCurrent_ && !standby_ && tuners_[liveTuner_]->recordings == 0 &&
		    tuners_[liveTuner_]->state == "live" && sameTp(current_.tp, tp))
			pick = liveTuner_;
		bool retune = pick < 0;
		// A free tuner first, the own ones before the remote ones: free
		// ones, then a lent one (epg, another box). Only when none fits
		// does a recording take picture in picture's tuner, then live TV's
		// (in standby or when nothing else fits) - a free tuner of another
		// box comes before that, or live TV is left without one.
		for (int stage = 0; stage < 2 && pick < 0; stage++)
			for (bool rem : {false, true}) {
				if (pick >= 0)
					break;
				auto mine = [&](int i) { return tuners_[i]->isRemote() == rem; };
				if (stage == 0) {
					for (const char *want : {"idle", "epg", "shared"})
						for (int i = 0; i < (int)tuners_.size() && pick < 0; i++)
							if (mine(i) && i != liveTuner_ && tuners_[i]->recordings == 0 &&
							    tuners_[i]->state == want && fits(i, tp))
								pick = i;
					// in standby or without live TV its tuner is free too
					if (pick < 0 && !pip && (standby_ || !haveCurrent_) && liveTuner_ >= 0 && mine(liveTuner_) &&
					    tuners_[liveTuner_]->recordings == 0 && fits(liveTuner_, tp))
						pick = liveTuner_;
					continue;
				}
				for (int i = 0; i < (int)tuners_.size() && pick < 0 && !pip; i++)
					if (mine(i) && i != liveTuner_ && pipOnly(*tuners_[i]) && fits(i, tp))
						pick = i;
				if (pick < 0 && !pip && liveTuner_ >= 0 && mine(liveTuner_) &&
				    (tuners_[liveTuner_]->recordings == 0 || pipOnly(*tuners_[liveTuner_])) && fits(liveTuner_, tp))
					pick = liveTuner_;
			}
		if (pick < 0) {
			err = pip ? "kein freier Tuner für Bild im Bild" : "kein freier Tuner für die Aufnahme";
			return false;
		}
		if (retune && !pip)
			dropPip(pick);
		Tuner &t = *tuners_[pick];
		if (retune) {
			takeTuner(pick);
			if (!tune(t, tp, err))
				return false;
		}
		out.tuner = pick;
		out.adapter = t.dev.adapter;
		if (t.recordings == 0 && (t.holdDemux = freeDemux()) < 0) {
			err = "kein Demux frei";
			if (pick != liveTuner_) {
				t.state = "idle";
				park(t);
			}
			return false;
		}
		out.demux = t.holdDemux;
		// the first hold routes the demux; setting it again while picture
		// in picture or a recording reads there stops the section filters
		// running on it (the softcam's ECM filter)
		if (t.recordings == 0 && !evo::dvb::setDemuxSource(t.dev.adapter, out.demux, t.dev.frontend, &err))
			return false;
		if (t.recordings++ == 0)
			t.recTp = tp;
		if (pip)
			t.pips++;
		if (pick != liveTuner_)
			t.state = heldState(t);
		ctx_->log().info(std::string(pip ? "Bild im Bild" : "Aufnahme") + " auf Tuner " + std::to_string(pick) + " (demux " +
				 std::to_string(out.demux) + ")");
		return true;
	}

	void unhold(const evo::services::TunerLease &lease, bool pip)
	{
		std::lock_guard<std::mutex> l(zap_);
		if (lease.tuner < 0 || lease.tuner >= (int)tuners_.size())
			return;
		Tuner &t = *tuners_[lease.tuner];
		if (pip) {
			if (!t.pips)
				return; // taken back (dropPip)
			t.pips--;
		}
		if (t.recordings > 0 && --t.recordings == 0 && lease.tuner != liveTuner_) {
			t.state = "idle";
			park(t); // unicable: the user band free; a remote one freed
		} else if (t.recordings > 0 && lease.tuner != liveTuner_)
			t.state = heldState(t);
	}

	/** tuner `pick` for someone else (a recording, the scan; zap_ held):
	 *  live TV stops when it is the live one, the epg module's reading
	 *  stops when it is lent */
	void takeTuner(int pick)
	{
		const Tuner &t = *tuners_[pick];
		if (pick == liveTuner_) {
			// nothing else receives it: the recording (the scan) wins over live TV
			av_->stopAv();
			pmtFilter_.close();
			liveTuner_ = -1;
			problem_ = "no-tuner";
			publishTuned(nullptr, current_);
			finishZap("");
		} else if (t.state == "epg") {
			// take it back: "tuned" with its number stops the epg
			// module's reading there, the live target stays
			Json::Value e;
			const Tuner *lt = liveTuner_ >= 0 ? tuners_[liveTuner_].get() : nullptr;
			e["tuner"] = pick;
			e["adapter"] = lt && !standby_ ? lt->dev.adapter : -1;
			e["demux"] = 0;
			e["onid"] = current_.tp.onid;
			e["tsid"] = current_.tp.tsid;
			e["idPrefix"] = current_.id.substr(0, current_.id.find('-'));
			e["channelId"] = current_.id;
			ctx_->events().publish("tuned", e);
		} else if (t.state == "shared")
			shareLost(pick);
	}

	/** after a change of tuner i's settings (zap_ held): a tuner in use
	 *  tunes its transponder again with them (live TV, recordings and
	 *  picture in picture, lent to another box); the others on their next use */
	void retuneInUse(int i)
	{
		Tuner &t = *tuners_[i];
		const Transponder *tp = nullptr;
		if (t.recordings > 0 || t.state == "shared")
			tp = &t.recTp;
		else if (i == liveTuner_ && haveCurrent_ && !standby_ && t.state == "live")
			tp = &current_.tp;
		if (!tp)
			return;
		if (!fits(i, *tp)) {
			ctx_->log().warn("Tuner " + std::to_string(i) + " empfängt mit den neuen Einstellungen seinen Transponder nicht mehr");
			return;
		}
		std::string err;
		if (tune(t, *tp, err))
			ctx_->log().info("Tuner " + std::to_string(i) + " mit den neuen Einstellungen neu abgestimmt");
		else
			ctx_->log().warn("Tuner " + std::to_string(i) + " mit den neuen Einstellungen: " + err);
	}

	/** Unicable/JESS: every box on the cable sends its telegrams without
	 *  hearing the others. Two at the same moment (one remote control
	 *  zapping two boxes) are both lost: no signal, or still the old
	 *  transponder. */
	bool sharedCable(const Tuner &t, const Transponder &tp) const
	{
		if (t.isRemote() || !tp.isSat())
			return false;
		const auto sw = evo::dvb::secConfig(t.config).sw;
		return sw == evo::sec::Switch::Unicable || sw == evo::sec::Switch::Jess;
	}

	/** a pause of random length before a telegram is sent again (EN 50607),
	 *  so that the boxes do not meet again */
	static void cablePause(int maxMs)
	{
		static thread_local std::minstd_rand rng{std::random_device{}()};
		std::this_thread::sleep_for(std::chrono::milliseconds(std::uniform_int_distribution<int>(100, maxMs)(rng)));
	}

	/** `retry`: on a shared cable up to three telegrams; not for the scan and
	 *  the EPG pass, which meet dead transponders all the time */
	bool tune(Tuner &t, const Transponder &tp, std::string &err, bool retry = true)
	{
		if (!retry || !sharedCable(t, tp))
			return tuneOnce(t, tp, err, 3000);
		for (int maxMs : {800, 1200}) {
			if (tuneOnce(t, tp, err, 1200))
				return true;
			cablePause(maxMs);
		}
		if (!tuneOnce(t, tp, err, 3000))
			return false;
		ctx_->log().info("Unicable: erst im dritten Versuch Signal");
		return true;
	}

	bool tuneOnce(Tuner &t, const Transponder &tp, std::string &err, int timeoutMs)
	{
		if (t.isRemote()) {
			auto *r = remote();
			int adapter = 0, frontend = -1;
			if (!r || !r->tune(t.remote, tp, tuneChannel_, adapter, frontend, err)) {
				if (err.empty())
					err = "Tuner-Sharing läuft nicht";
				t.tuned = false;
				return false;
			}
			t.dev.adapter = adapter;
			t.dev.frontend = frontend;
			t.tuned = true;
			return true;
		}
		if (!tp.isSat())
			return t.fe->tuneTerrestrialOrCable(tp, 3000, err, t.config.get("antennaPower", false).asBool());
		const Json::Value *lnb = evo::dvb::lnbFor(t.config, tp.orbitalPosition);
		evo::sec::Config c = evo::dvb::secConfig(t.config);
		evo::sec::Target target = evo::dvb::secTarget(t.config, *lnb);
		target.frequency = tp.frequency;
		target.horizontal = tp.horizontal();
		evo::sec::Plan p = evo::sec::plan(c, target, t.fe->secState());
		ctx_->log().debug("tune " + std::to_string(tp.frequency) + (tp.horizontal() ? " H" : " V") + " sr " +
				  std::to_string(tp.symbolRate) + " -> " + std::to_string(p.tuneFrequency) + " kHz, " +
				  std::to_string(p.steps.size()) + " SEC steps");
		// a positioner needs its time
		return t.fe->tuneSat(p, tp, p.moving ? 30000 : timeoutMs, err);
	}

	/** reads one section of `pid`/`tableId` (`ext` = table id extension) */
	std::vector<uint8_t> readTable(int adapter, uint16_t pid, uint8_t tableId, int ext, int timeoutMs)
	{
		evo::dvb::DemuxFilter f;
		if (!f.open(adapter, 0) || !f.section(pid, tableId, ext, true))
			return {};
		return f.readSection(timeoutMs);
	}

	/** again: back to live TV after a playback, which a new playback started
	 *  meanwhile (stop, then the next file at once) must not end */
	bool zapTo(const Channel &c, std::string &err, bool again = false)
	{
		std::lock_guard<std::mutex> l(zap_);
		if (again && playbackActive())
			return true;
		auto t0 = std::chrono::steady_clock::now();
		publishZapping(c.id);
		av_->stopAv();
		current_ = c;
		haveCurrent_ = true;
		problem_.clear();
		pmt_ = evo::dvb::Pmt();
		audioIndex_ = 0;
		if (c.source == "iptv")
			return zapIptv(c, err);

		int ti = pickTuner(c.tp);
		if (ti < 0) {
			problem_ = "no-tuner";
			err = "Kein Tuner empfängt " + (c.tp.isSat() ? positionText(c.tp.orbitalPosition) : c.source);
			finishZap(err);
			return false;
		}
		if (liveTuner_ >= 0 && liveTuner_ != ti)
			leaveTuner(liveTuner_);
		liveTuner_ = ti;
		Tuner &t = *tuners_[ti];
		if (t.state == "shared")
			shareLost(ti); // this box needs it itself
		t.state = "live";

		// a recording holds the tuner on this transponder: no retune
		tuneChannel_ = c.id;
		bool tuned = (t.recordings > 0 && sameTp(t.recTp, c.tp)) || tune(t, c.tp, err);
		tuneChannel_.clear();
		if (!tuned) {
			problem_ = "no-signal";
			publishTuned(nullptr, c);
			finishZap(err);
			return false;
		}
		auto tLock = std::chrono::steady_clock::now();
		evo::dvb::setDemuxSource(t.dev.adapter, 0, t.dev.frontend, &err);
		publishTuned(&t, c);

		auto pat = readTable(t.dev.adapter, 0, 0x00, -1, 2000);
		uint16_t pmtPid = pat.empty() ? 0 : evo::dvb::patPmtPid(pat, c.sid);
		// a lost telegram leaves the lock on the old transponder: another
		// transport stream's PAT (with the right one the channel is gone)
		if (!pmtPid && t.recordings == 0 && sharedCable(t, c.tp)) {
			auto wrongTs = [&] { return pat.size() < 5 || !c.tp.tsid || (pat[3] << 8 | pat[4]) != c.tp.tsid; };
			for (int maxMs : {800, 1200, 1600}) {
				if (pmtPid || !wrongTs())
					break;
				cablePause(maxMs);
				std::string e;
				if (!tuneOnce(t, c.tp, e, 1200))
					continue;
				pat = readTable(t.dev.adapter, 0, 0x00, -1, 2000);
				pmtPid = pat.empty() ? 0 : evo::dvb::patPmtPid(pat, c.sid);
			}
		}
		if (!pmtPid) {
			problem_ = "stream-error";
			err = pat.empty() ? "Keine PAT" : "Sender nicht in der PAT";
			finishZap(err);
			return false;
		}
		auto pmtSec = readTable(t.dev.adapter, pmtPid, 0x02, c.sid, 2000);
		if (pmtSec.empty() || !evo::dvb::parsePmt(pmtSec, pmt_)) {
			problem_ = "stream-error";
			err = "Keine PMT";
			finishZap(err);
			return false;
		}
		evo::services::LiveStream s;
		s.adapter = t.dev.adapter;
		s.demux = 0;
		s.pcrPid = pmt_.pcrPid;
		if (const auto *v = pmt_.video()) {
			s.videoPid = v->pid;
			s.videoType = v->decoderType;
		}
		const auto *a = preferredAudio();
		if (a) {
			s.audioPid = a->pid;
			s.audioType = a->decoderType;
			audioIndex_ = audioIndexOf(a->pid);
		}
		if (again && playbackActive())
			return true; // the decoders belong to the new playback
		if (!av_->playLive(s, err))
			ctx_->log().warn("Decoder: " + err);
		publishPmt(t, c, pmtPid, pmtSec);
		if (!pmt_.caids.empty() && c.encrypted)
			problem_ = "scrambled";
		auto ms = [](std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b) {
			return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(b - a).count());
		};
		ctx_->log().info("zap " + c.name + ": tuner " + std::to_string(ti) + (t.isRemote() ? " (" + t.rinfo.boxName + ")" : "") + ", lock " + ms(t0, tLock) + " ms, ab Sendebeginn " +
				 ms(t0, std::chrono::steady_clock::now()) + " ms, v " + std::to_string(s.videoPid) + " a " +
				 std::to_string(s.audioPid) + " pcr " + std::to_string(s.pcrPid));
		err.clear();
		finishZap("");
		watchPmt(t.dev.adapter, pmtPid, c.sid);
		return true;
	}

	/* "zapping": before anything of the running service goes; "zap" (or, for
	 * standby, "tuned" without a transponder) ends it. ca-ci keeps its hands
	 * off /proc/stb/tsmux in between. */
	void publishZapping(const std::string &channelId)
	{
		Json::Value e;
		e["channelId"] = channelId;
		ctx_->events().publish("zapping", e);
	}

	/* "tuned": which demux carries the live transponder, for modules that
	 * read tables of their own from it (epg: EIT on PID 0x12). `t` null =
	 * no transponder (tuning failed). idPrefix + "-<onid>-<tsid>-<sid>"
	 * (hex) names a channel of this source, as the channels module does. */
	void publishTuned(const Tuner *t, const Channel &c)
	{
		Json::Value e;
		e["tuner"] = liveTuner_;
		e["adapter"] = t ? t->dev.adapter : -1;
		e["demux"] = 0;
		e["onid"] = c.tp.onid;
		e["tsid"] = c.tp.tsid;
		e["idPrefix"] = c.id.substr(0, c.id.find('-'));
		e["channelId"] = c.id;
		ctx_->events().publish("tuned", e);
	}

	/* "pmt": the live service's PMT section (hex) and where it runs, for
	 * the CA modules (ca-softcam builds the CA PMT from it, as enigma2's
	 * cahandler). Published while the zap lock is held: handlers only
	 * take the data and return. */
	void publishPmt(const Tuner &t, const Channel &c, uint16_t pmtPid, const std::vector<uint8_t> &sec)
	{
		static const char *hx = "0123456789abcdef";
		std::string h;
		h.reserve(sec.size() * 2);
		for (uint8_t b : sec) {
			h += hx[b >> 4];
			h += hx[b & 15];
		}
		Json::Value e;
		e["channelId"] = c.id;
		e["name"] = c.name;
		e["tuner"] = liveTuner_;
		e["adapter"] = t.dev.adapter;
		e["frontend"] = t.dev.frontend; // the tsmux input (A = 0) a CI module routes
		e["demux"] = 0;
		e["pmtPid"] = pmtPid;
		e["sid"] = c.sid;
		e["onid"] = c.tp.onid;
		e["tsid"] = c.tp.tsid;
		e["sat"] = c.tp.isSat();
		e["cable"] = c.tp.delivery == evo::services::Transponder::Delivery::DvbC;
		e["orbitalPosition"] = c.tp.orbitalPosition;
		e["encrypted"] = c.encrypted;
		e["section"] = h;
		ctx_->events().publish("pmt", e);
	}

	// PMT version changes (new audio PIDs, …) are left for later; keep the
	// filter so the section is known to the demux like enigma2 does
	void watchPmt(int adapter, uint16_t pid, uint16_t sid)
	{
		pmtFilter_.close();
		if (pmtFilter_.open(adapter, 0))
			pmtFilter_.section(pid, 0x02, sid, false);
	}

	void finishZap(const std::string &err)
	{
		if (!err.empty())
			ctx_->log().warn("zap " + current_.name + ": " + err);
		if (settings_.get("lastChannel", "").asString() != current_.id) {
			settings_["lastChannel"] = current_.id;
			ctx_->settings().save(settings_);
		}
		Json::Value e;
		e["current"] = currentJson();
		ctx_->events().publish("zap", e);
	}

	evo::services::SoundPrefs *soundPrefs() { return ctx_->services().get<evo::services::SoundPrefs>("sound-prefs"); }

	/** the track of the running service the user wants (Picture & sound) */
	const evo::dvb::PmtStream *preferredAudio()
	{
		auto *p = soundPrefs();
		return pmt_.audio(languages(), p && p->preferAc3());
	}

	/** the preference changed: live TV follows at once */
	void applySoundPrefs()
	{
		std::lock_guard<std::mutex> l(zap_);
		if (standby_ || liveTuner_ < 0 || playbackActive())
			return;
		const auto *a = preferredAudio();
		int i = a ? audioIndexOf(a->pid) : audioIndex_;
		if (i == audioIndex_)
			return;
		if (av_->switchAudio(a->pid, a->decoderType))
			audioIndex_ = i;
	}

	std::vector<std::string> languages()
	{
		std::vector<std::string> l;
		for (const auto &v : settings_["audioLanguages"])
			l.push_back(v.asString());
		if (l.empty())
			if (auto *p = soundPrefs())
				l = p->audioLanguages();
		if (l.empty())
			l = {"deu", "ger"};
		return l;
	}

	int audioIndexOf(uint16_t pid)
	{
		int n = 0;
		for (const auto &st : pmt_.streams) {
			if (st.kind != evo::dvb::PmtStream::Kind::Audio)
				continue;
			if (st.pid == pid)
				return n;
			n++;
		}
		return 0;
	}

	/* ------------------------------------------------------------ JSON */

	Json::Value channelJson(const Channel &c)
	{
		Json::Value j;
		j["id"] = c.id;
		j["number"] = c.number;
		j["name"] = c.name;
		j["source"] = c.source;
		j["radio"] = c.radio;
		if (!c.provider.empty()) j["provider"] = c.provider;
		if (c.hd) j["hd"] = true;
		if (c.uhd) j["uhd"] = true;
		if (c.encrypted) j["encrypted"] = true;
		if (c.source == "sat")
			j["position"] = positionText(c.tp.orbitalPosition);
		if (!c.logo.empty()) j["logo"] = c.logo;
		if (!c.group.empty()) j["group"] = c.group;
		return j;
	}

	/* The decoder knows the picture size only a moment after the zap (the
	 * zap event has none yet) and it changes within a channel (SD
	 * adverts): event "video" {channelId, video} once it differs from the
	 * last one sent. zap_ held. */
	Json::Value videoChange()
	{
		if (!haveCurrent_ || standby_ || playbackActive()) {
			lastVideo_.clear();
			return Json::Value();
		}
		int w = 0, h = 0, fps = 0;
		av_->videoInfo(w, h, fps);
		if (w <= 0)
			return Json::Value();
		const auto *v = pmt_.video();
		std::string key = current_.id + "|" + std::to_string(w) + "x" + std::to_string(h) + "@" + std::to_string(fps) + (v ? v->codec : "");
		if (key == lastVideo_)
			return Json::Value();
		lastVideo_ = key;
		Json::Value e;
		e["channelId"] = current_.id;
		e["video"]["width"] = w;
		e["video"]["height"] = h;
		if (fps > 0)
			e["video"]["fps"] = fps;
		if (v)
			e["video"]["codec"] = v->codec;
		return e;
	}

	// zap_ held
	/** the list the interface zapped from (POST /zap bouquet): CH +/- step
	 *  in it, the web interface opens it; "" = none (zap_ held) */
	std::string lastBouquet() const { return settings_.get("lastBouquet", "").asString(); }

	Json::Value currentJson()
	{
		Json::Value j = currentJsonOf();
		if (!lastBouquet().empty())
			j["bouquet"] = lastBouquet();
		return j;
	}

	Json::Value currentJsonOf()
	{
		if (playbackActive())
			return playback_->currentJson();
		Json::Value j;
		j["channel"] = haveCurrent_ ? channelJson(current_) : Json::Value();
		j["state"] = haveCurrent_ ? "live" : "none";
		if (!problem_.empty())
			j["problem"] = problem_;
		if (liveTuner_ >= 0) {
			j["tuner"] = liveTuner_;
			const Tuner &lt = *tuners_[liveTuner_];
			if (lt.isRemote()) {
				j["remoteTuner"]["box"] = lt.rinfo.boxName;
				j["remoteTuner"]["tuner"] = lt.rinfo.tuner;
			}
		}
		int w = 0, h = 0, fps = 0;
		av_->videoInfo(w, h, fps);
		const auto *v = pmt_.video();
		if (w > 0 || v) {
			Json::Value vj;
			// no size before the decoder has a picture (event video follows)
			if (w > 0) {
				vj["width"] = w;
				vj["height"] = h;
			}
			if (fps > 0) vj["fps"] = fps;
			if (v) vj["codec"] = v->codec;
			j["video"] = vj;
		}
		Json::Value tracks(Json::arrayValue);
		int n = 0;
		for (const auto &st : pmt_.streams) {
			if (st.kind != evo::dvb::PmtStream::Kind::Audio)
				continue;
			Json::Value a;
			a["id"] = n++;
			a["language"] = st.language.empty() ? "und" : st.language;
			a["codec"] = st.codec + (st.audioDescription ? " (AD)" : "");
			tracks.append(a);
		}
		if (n) {
			j["audio"]["tracks"] = tracks;
			j["audio"]["selected"] = audioIndex_;
		}
		if (!pmt_.caids.empty()) {
			Json::Value ca;
			for (auto id : pmt_.caids)
				ca["caids"].append(hex4(id));
			ca["state"] = "waiting";
			j["ca"] = ca;
		}
		return j;
	}

	static Json::Value signalJson(const evo::dvb::SignalInfo &s)
	{
		Json::Value j;
		j["locked"] = s.locked;
		j["strength"] = s.strength;
		j["snr"] = s.snr;
		j["ber"] = s.ber;
		return j;
	}

	// zap_ held
	Json::Value tunerJson(int i)
	{
		const Tuner &t = *tuners_[i];
		Json::Value j;
		j["index"] = t.dev.index;
		j["adapter"] = t.dev.adapter;
		j["frontend"] = t.dev.frontend;
		j["name"] = tunerName(i);
		if (t.isRemote()) {
			Json::Value types(Json::arrayValue);
			for (const auto &x : t.rinfo.types)
				types.append(x);
			j["types"] = types;
			j["state"] = t.state;
			j["remote"]["box"] = t.rinfo.box;
			j["remote"]["boxName"] = t.rinfo.boxName;
			j["remote"]["tuner"] = t.rinfo.tuner;
			j["remote"]["free"] = t.rinfo.free;
			if (i == liveTuner_)
				j["signal"] = signalJson(signalOf(t));
			return j;
		}
		Json::Value types(Json::arrayValue);
		if (t.fe->canSat()) types.append("DVB-S2");
		if (t.fe->canCable()) types.append("DVB-C");
		if (t.fe->canTerr()) types.append("DVB-T2");
		j["types"] = types;
		j["state"] = t.config.get("mode", "sat").asString() == "off" ? "off" : t.state;
		j["config"] = t.config;
		if (i == liveTuner_)
			j["signal"] = signalJson(t.fe->signal());
		if (t.fbc) {
			j["fbc"]["setId"] = t.fbcSet;
			j["fbc"]["root"] = t.fbcRoot;
			j["fbc"]["number"] = t.fbcNumber;
		}
		return j;
	}

	std::string tunerName(int i) const
	{
		const Tuner &t = *tuners_[i];
		std::string name = std::string("Tuner ") + char('A' + i);
		if (t.isRemote())
			return name + " · " + t.rinfo.boxName + " (Tuner " + std::string(1, char('A' + t.rinfo.tuner)) + ")";
		if (!t.fe->name().empty())
			name += " · " + t.fe->name();
		return name;
	}

	Json::Value satellitesJson()
	{
		Json::Value a(Json::arrayValue);
		pugi::xml_document doc;
		std::string path = satellitesPath();
		std::set<int> seen;
		if (doc.load_file(path.c_str())) {
			for (auto s : doc.child("satellites").children("sat")) {
				int pos = s.attribute("position").as_int(-10000);
				if (pos == -10000 || !seen.insert(pos).second)
					continue;
				Json::Value j;
				j["position"] = pos;
				j["name"] = s.attribute("name").as_string();
				a.append(j);
			}
		}
		// what the tuners are set up for, when the file lacks it
		for (auto &t : tuners_)
			for (const auto &l : t->config["lnbs"]) {
				int pos = l.get("satellite", 0).asInt();
				if (!seen.insert(pos).second)
					continue;
				Json::Value j;
				j["position"] = pos;
				j["name"] = positionText(pos);
				a.append(j);
			}
		return a;
	}

	/* ------------------------------------------------------------ scan */

	/** the interface's ScanStatus */
	Json::Value scanJson()
	{
		std::lock_guard<std::mutex> l(scanM_);
		return scanStatus_;
	}

	void scanUpdate(const std::function<void(Json::Value &)> &f)
	{
		Json::Value e;
		{
			std::lock_guard<std::mutex> l(scanM_);
			f(scanStatus_);
			e["status"] = scanStatus_;
		}
		ctx_->events().publish("scan", e);
	}

	/** POST /scan: checks, takes the tuner, starts the thread */
	Response scanStart(const Json::Value &b)
	{
		// one start at a time: between the running check and the new
		// thread nobody else may join or start
		std::lock_guard<std::mutex> starting(scanStartM_);
		{
			std::lock_guard<std::mutex> l(scanM_);
			if (scanStatus_.get("running", false).asBool())
				return Response::error(409, "scan-running", "Ein Suchlauf läuft schon");
		}
		if (scanThread_.joinable())
			scanThread_.join();
		const std::string kind = b.get("kind", "sat").asString();
		if (kind != "sat" && kind != "cable" && kind != "terrestrial")
			return Response::error(400, "bad-kind", "Unbekannte Empfangsart: " + kind);
		int i = b.get("tuner", -1).asInt();
		std::vector<int> positions;
		evo::dvb::scan::Region region;
		if (kind != "sat") {
			std::string want = b.get("region", "full").asString();
			if (want.empty() || want == "full")
				region = evo::dvb::scan::fullBand(kind);
			else {
				for (auto &r : evo::dvb::scan::regionsXml(regionsPath(kind), kind))
					if (r.name == want) {
						region = std::move(r);
						break;
					}
				if (region.transponders.empty())
					return Response::error(400, "no-region", "Unbekannter Bereich: " + want);
			}
		}
		bool tookLive = false;
		{
			std::lock_guard<std::mutex> l(zap_);
			if (i < 0 || i >= (int)tuners_.size())
				return Response::error(400, "no-such-tuner", "Unbekannter Tuner");
			Tuner &t = *tuners_[i];
			const std::string mode = t.config.get("mode", "sat").asString();
			if (kind == "sat" && (!t.fe->isOpen() || mode != "sat" || !t.fe->canSat()))
				return Response::error(400, "tuner-not-sat", "Der Tuner ist nicht für Satellit eingerichtet");
			if (kind == "cable" && (!t.fe->isOpen() || mode != "cable" || !t.fe->canCable()))
				return Response::error(400, "tuner-not-cable", "Der Tuner ist nicht für Kabel eingerichtet");
			if (kind == "terrestrial" && (!t.fe->isOpen() || mode != "terrestrial" || !t.fe->canTerr()))
				return Response::error(400, "tuner-not-terrestrial", "Der Tuner ist nicht für Antenne eingerichtet");
			if (t.recordings > 0)
				return Response::error(409, "tuner-busy",
						       t.pips == t.recordings ? "Der Tuner zeigt Bild im Bild" : "Der Tuner nimmt gerade auf");
			if (kind == "sat") {
				for (const auto &p : b["satellites"])
					if (p.isInt() && evo::dvb::lnbFor(t.config, p.asInt()) &&
					    std::find(positions.begin(), positions.end(), p.asInt()) == positions.end())
						positions.push_back(p.asInt());
				if (positions.empty())
					return Response::error(400, "no-satellite", "Kein Satellit gewählt, den der Tuner empfängt");
			}
			int d = freeDemux();
			if (d < 0)
				return Response::error(409, "no-demux", "Kein Demux frei für den Suchlauf");
			tookLive = i == liveTuner_;
			takeTuner(i);
			t.auxDemux = d;
			t.state = "scan";
		}
		scanStop_ = false;
		{
			std::lock_guard<std::mutex> l(scanM_);
			scanStatus_ = Json::Value(Json::objectValue);
			scanStatus_["running"] = true;
			scanStatus_["progress"] = 0.0;
			scanStatus_["tv"] = 0;
			scanStatus_["radio"] = 0;
			scanStatus_["found"] = Json::Value(Json::arrayValue);
		}
		bool network = b.get("network", true).asBool(), freeOnly = b.get("freeOnly", false).asBool(), clear = b.get("clear", false).asBool();
		ctx_->log().info("Suchlauf (" + kind + (kind == "sat" ? "" : ", " + region.name) + ") auf Tuner " + std::to_string(i) +
				 (tookLive ? " (statt Live-TV)" : ""));
		scanThread_ = std::thread([=] { scanRun(i, kind, positions, region, network, freeOnly, clear, tookLive); });
		return Response::json(scanJson());
	}

	/** the sections of one table on the scan's demux (each number once),
	 *  until 0..last are there or after `ms`; none when the first does not
	 *  come within `firstMs` */
	std::vector<std::vector<uint8_t>> readSections(int adapter, int demux, uint16_t pid, uint8_t table, int firstMs, int ms)
	{
		std::vector<std::vector<uint8_t>> out;
		evo::dvb::DemuxFilter f;
		if (!f.open(adapter, demux) || !f.section(pid, table, -1, false))
			return out;
		auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
		std::set<int> have;
		int last = -1;
		bool first = true;
		while (!scanStop_) {
			int left = (int)std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()).count();
			if (left <= 0)
				break;
			auto sec = f.readSection(first ? std::min(left, firstMs) : left);
			if (sec.empty()) {
				if (first)
					break; // nothing at all: no such table here
				continue;
			}
			first = false;
			if (sec.size() < 8)
				continue;
			last = sec[7];
			if (have.insert(sec[6]).second)
				out.push_back(std::move(sec));
			if ((int)have.size() >= last + 1)
				break;
		}
		return out;
	}

	/** satellites.xml: dvb.json's satellitesXml, else the one the evo package
	 *  installs (fetched from OpenPLi's tuxbox-xml on every build), else
	 *  neutrino's; only read */
	std::string satellitesPath()
	{
		if (settings_.isMember("satellitesXml"))
			return settings_["satellitesXml"].asString();
		static const char *const paths[] = {"/usr/share/evo/satellites.xml", "/var/tuxbox/config/satellites.xml"};
		for (const char *p : paths)
			if (access(p, R_OK) == 0)
				return p;
		return paths[1];
	}

	/** cables.xml / terrestrial.xml: dvb.json's cablesXml, terrestrialXml,
	 *  else as satellites.xml evo's own, else neutrino's */
	std::string regionsPath(const std::string &kind)
	{
		const std::string key = kind == "cable" ? "cablesXml" : "terrestrialXml";
		const std::string file = kind == "cable" ? "cables.xml" : "terrestrial.xml";
		if (settings_.isMember(key))
			return settings_[key].asString();
		const std::string own = "/usr/share/evo/" + file;
		return access(own.c_str(), R_OK) == 0 ? own : "/var/tuxbox/config/" + file;
	}

	void scanRun(int i, std::string kind, std::vector<int> positions, evo::dvb::scan::Region region, bool network, bool freeOnly, bool clear,
		     bool tookLive)
	{
		Tuner &t = *tuners_[i];
		const int demux = t.auxDemux; // set with state "scan", fixed while it runs
		std::string err;
		evo::dvb::setDemuxSource(t.dev.adapter, demux, t.dev.frontend, &err);
		std::string xml = satellitesPath();
		std::vector<Transponder> queue;
		std::vector<bool> both; // terrestrial: DVB-T2, then DVB-T
		auto queued = [&queue](const Transponder &tp) {
			for (const auto &q : queue) {
				uint32_t df = q.frequency > tp.frequency ? q.frequency - tp.frequency : tp.frequency - q.frequency;
				if (tp.isSat() ? q.isSat() && q.orbitalPosition == tp.orbitalPosition && q.polarization == tp.polarization && df < 3000
					       : !q.isSat() && (q.delivery == Transponder::Delivery::DvbC) == (tp.delivery == Transponder::Delivery::DvbC) && df < 2000)
					return true;
			}
			return false;
		};
		auto enqueue = [&](const Transponder &tp, bool b) {
			if (!queued(tp)) {
				queue.push_back(tp);
				both.push_back(b);
			}
		};
		for (int pos : positions)
			for (const auto &tp : evo::dvb::scan::satellitesXml(xml, pos))
				enqueue(tp, false);
		for (size_t k = 0; k < region.transponders.size(); k++)
			enqueue(region.transponders[k], k < region.bothSystems.size() && region.bothSystems[k]);
		std::set<uint32_t> doneTs; // onid << 16 | tsid
		std::set<uint16_t> nitOnids;
		std::set<std::string> seen; // onid/tsid/sid
		std::vector<Channel> found;
		int tv = 0, radio = 0, locked = 0;
		for (size_t n = 0; n < queue.size() && !scanStop_; n++) {
			Transponder tp = queue[n];
			if (tp.tsid && doneTs.count((uint32_t)tp.onid << 16 | tp.tsid))
				continue;
			std::string what = evo::dvb::scan::describe(tp);
			scanUpdate([&](Json::Value &s) {
				s["transponder"] = what;
				s["progress"] = (double)n / queue.size();
			});
			bool ok;
			{
				std::lock_guard<std::mutex> l(zap_);
				ok = tune(t, tp, err, false);
				if (!ok && both[n] && !scanStop_) {
					tp.delivery = Transponder::Delivery::DvbT; // no DVB-T2 here: DVB-T?
					ok = tune(t, tp, err, false);
				}
			}
			if (!ok)
				continue;
			locked++;
			auto sdts = readSections(t.dev.adapter, demux, 0x11, 0x42, 2500, 6000);
			std::vector<std::string> names;
			for (const auto &sec : sdts) {
				evo::dvb::scan::SdtSection sdt;
				if (!evo::dvb::scan::parseSdt(sec, sdt))
					continue;
				tp.tsid = sdt.tsid;
				tp.onid = sdt.onid;
				for (const auto &sv : sdt.services) {
					if (!evo::dvb::scan::isTvOrRadio(sv.type) || sv.name.empty() || (freeOnly && sv.scrambled))
						continue;
					if (!seen.insert(std::to_string(sdt.onid) + "/" + std::to_string(sdt.tsid) + "/" + std::to_string(sv.sid)).second)
						continue;
					Channel c;
					c.tp = tp;
					c.tp.tsid = sdt.tsid;
					c.tp.onid = sdt.onid;
					c.sid = sv.sid;
					c.serviceType = sv.type;
					c.name = sv.name;
					c.provider = sv.provider;
					c.encrypted = sv.scrambled;
					c.radio = evo::dvb::scan::isRadio(sv.type);
					(c.radio ? radio : tv)++;
					names.push_back(c.name);
					found.push_back(c);
				}
			}
			if (tp.tsid)
				doneTs.insert((uint32_t)tp.onid << 16 | tp.tsid);
			// further transponders of these satellites from the NIT: once
			// per original network (its transponders carry the same NIT)
			if (network && !scanStop_ && tp.tsid && nitOnids.insert(tp.onid).second) {
				for (const auto &sec : readSections(t.dev.adapter, demux, 0x10, 0x40, 4000, 12000)) {
					evo::dvb::scan::NitSection nit;
					if (!evo::dvb::scan::parseNit(sec, nit))
						continue;
					// stored is what locked: a NIT can be older than the
					// list (Astra's said DVB-S/QPSK for an 8PSK transponder)
					for (const auto &x : nit.transponders) {
						bool mine = kind == "sat" ? x.isSat() && std::find(positions.begin(), positions.end(), x.orbitalPosition) != positions.end()
							  : kind == "cable" ? x.delivery == Transponder::Delivery::DvbC
									    : !x.isSat() && x.delivery != Transponder::Delivery::DvbC;
						if (mine && !doneTs.count((uint32_t)x.onid << 16 | x.tsid))
							enqueue(x, false);
					}
				}
			}
			scanUpdate([&](Json::Value &s) {
				s["tv"] = tv;
				s["radio"] = radio;
				for (const auto &nm : names)
					s["found"].append(nm);
				while (s["found"].size() > 50) {
					Json::Value rest(Json::arrayValue);
					for (Json::ArrayIndex k = s["found"].size() - 50; k < s["found"].size(); k++)
						rest.append(s["found"][k]);
					s["found"] = rest;
				}
			});
		}
		{
			std::lock_guard<std::mutex> l(zap_);
			t.state = "idle";
			t.fe->standby(evo::dvb::secConfig(t.config)); // unicable: the user band free
		}
		std::string result;
		if (scanStop_) {
			result = "Abgebrochen, nichts übernommen";
		} else if (!locked) {
			result = "Kein Transponder empfangen";
		} else {
			evo::services::ScanResult r;
			std::vector<std::string> replace;
			if (clear) {
				for (int pos : positions)
					replace.push_back("s" + std::to_string(pos));
				if (kind != "sat")
					replace.push_back(kind); // the source's channels
			}
			if (!channels_->applyScan(found, replace, r, err))
				result = err;
			else
				ctx_->log().info("Suchlauf fertig: " + std::to_string(locked) + " von " + std::to_string(queue.size()) +
						 " Transpondern, " + std::to_string(tv) + " TV, " + std::to_string(radio) + " Radio");
		}
		if (tookLive) {
			{
				std::lock_guard<std::mutex> l(wm_);
				rezapWanted_ = true;
			}
			wcv_.notify_all();
		}
		bool stopped = scanStop_;
		scanUpdate([&](Json::Value &s) {
			s["running"] = false;
			if (!stopped)
				s["progress"] = 1.0;
			s.removeMember("transponder");
			if (!result.empty())
				s["error"] = result;
		});
	}

	/* ---------------------------------------------------------- routes */

	void routes(evo::Context &ctx)
	{
		ctx.http().add("GET", "/current", [this](const Request &) {
			if (playbackActive()) {
				Json::Value j = playback_->currentJson();
				std::lock_guard<std::mutex> l(zap_);
				if (!lastBouquet().empty())
					j["bouquet"] = lastBouquet();
				return Response::json(j);
			}
			std::lock_guard<std::mutex> l(zap_);
			return Response::json(currentJson());
		});
		ctx.http().add("POST", "/zap", [this](const Request &r) {
			Channel c;
			if (r.body.isMember("channel")) {
				if (!channels_->find(r.body["channel"].asString(), c))
					return Response::error(404, "unknown-channel", "Unbekannter Sender");
				// the list it was picked from: kept (dvb.json) for CH +/- and
				// the web interface
				std::string b = r.body.get("bouquet", "").asString();
				std::lock_guard<std::mutex> l(zap_);
				if (!b.empty() && b != lastBouquet()) {
					settings_["lastBouquet"] = b;
					ctx_->settings().save(settings_);
				}
			} else if (r.body.isMember("step")) {
				std::string cur;
				{
					std::lock_guard<std::mutex> l(zap_);
					cur = haveCurrent_ ? current_.id : "";
				}
				std::string bouquet;
				{
					std::lock_guard<std::mutex> l(zap_);
					bouquet = r.body.get("bouquet", lastBouquet()).asString();
				}
				if (cur.empty() ? !channels_->first(c) : !channels_->neighbour(cur, r.body["step"].asInt(), bouquet, c))
					return Response::error(404, "no-channel", "Kein Sender");
			} else
				return Response::error(400, "bad-request", "channel oder step fehlt");
			// a channel that does not play is still the current one: 200 with
			// its problem (the interface shows it), and why as message
			std::string err;
			bool ok = zapTo(c, err);
			std::lock_guard<std::mutex> l(zap_);
			Json::Value j = currentJson();
			if (!ok && !err.empty())
				j["message"] = err;
			return Response::json(j);
		});
		ctx.http().add("PUT", "/current/audio", [this](const Request &r) {
			if (playbackActive()) {
				if (!playback_->selectAudio(r.body.get("track", 0).asInt()))
					return Response::error(404, "unknown-track", "Unbekannte Tonspur");
				return Response::noContent();
			}
			std::lock_guard<std::mutex> l(zap_);
			int want = r.body.get("track", 0).asInt(), n = 0;
			for (const auto &st : pmt_.streams) {
				if (st.kind != evo::dvb::PmtStream::Kind::Audio)
					continue;
				if (n++ == want) {
					av_->switchAudio(st.pid, st.decoderType);
					audioIndex_ = want;
					return Response::noContent();
				}
			}
			return Response::error(404, "unknown-track", "Unbekannte Tonspur");
		});
		ctx.http().add("GET", "/tuners", [this](const Request &r) {
			auto q = r.query.find("remote");
			bool withRemote = q != r.query.end() && q->second == "true";
			std::lock_guard<std::mutex> l(zap_);
			Json::Value a(Json::arrayValue);
			for (int i = 0; i < (int)tuners_.size(); i++)
				if (!tuners_[i]->isRemote() || (withRemote && !tuners_[i]->gone))
					a.append(tunerJson(i));
			return Response::json(a);
		});
		ctx.http().add("PUT", "/tuners/{i}", [this](const Request &r) {
			int i = std::atoi(r.params.at("i").c_str());
			if (i < 0 || i >= localTuners_)
				return Response::error(404, "unknown-tuner", "Unbekannter Tuner");
			if (!r.body.isObject() || !r.body.isMember("mode"))
				return Response::error(400, "bad-request", "Ungültige Einstellungen");
			std::lock_guard<std::mutex> l(zap_);
			Tuner &t = *tuners_[i];
			t.config = r.body;
			t.fe->secState() = evo::sec::State(); // everything goes out again
			settings_["tuners"][t.key()] = t.config;
			ctx_->settings().save(settings_);
			retuneInUse(i);
			return Response::json(tunerJson(i));
		});
		// neutrino's tuner settings again: "overwrite" takes them for every
		// tuner neutrino has settings for, "merge" only adds the satellites
		// (LNB entries) evo's settings lack
		ctx.http().add("POST", "/tuners/import", [this](const Request &r) {
			std::string mode = r.body.get("mode", "").asString();
			if (mode != "overwrite" && mode != "merge")
				return Response::error(400, "bad-mode", "mode: overwrite oder merge");
			std::string feConf = settings_.get("neutrinoFrontendConf", "/var/tuxbox/config/zapit/frontend.conf").asString();
			auto neutrino = evo::dvb::readKeyValueFile(feConf);
			if (neutrino.empty())
				return Response::error(404, "no-settings", "Keine Tunereinstellungen in " + feConf);
			std::lock_guard<std::mutex> l(zap_);
			int changed = 0, lnbsAdded = 0;
			for (auto &tp : tuners_) {
				Tuner &t = *tp;
				if (t.isRemote())
					continue;
				Json::Value n = evo::dvb::importNeutrino(neutrino, t.dev.adapter, t.dev.frontend);
				if (n.isNull())
					continue;
				Json::Value c = t.config;
				if (mode == "overwrite")
					c = n;
				else {
					std::set<int> have;
					for (const auto &e : c["lnbs"])
						have.insert(e.get("satellite", -10000).asInt());
					for (const auto &e : n["lnbs"])
						if (have.insert(e.get("satellite", -10000).asInt()).second) {
							c["lnbs"].append(e);
							lnbsAdded++;
						}
				}
				if (c == t.config)
					continue;
				t.config = c;
				t.fe->secState() = evo::sec::State(); // everything goes out again
				settings_["tuners"][t.key()] = c;
				retuneInUse(int(&tp - tuners_.data()));
				changed++;
			}
			if (changed)
				ctx_->settings().save(settings_);
			ctx_->log().info("Tunereinstellungen aus " + feConf + " (" + mode + "): " + std::to_string(changed) + " Tuner geändert");
			Json::Value j;
			j["mode"] = mode;
			j["tunersChanged"] = changed;
			j["lnbsAdded"] = lnbsAdded;
			return Response::json(j);
		});
		ctx.http().add("GET", "/satellites", [this](const Request &) { return Response::json(satellitesJson()); });
		ctx.http().add("POST", "/scan", [this](const Request &r) { return scanStart(r.body); });
		// the cable networks / terrestrial regions to scan, "full" first
		ctx.http().add("GET", "/scan/regions", [this](const Request &r) {
			auto k = r.query.find("kind");
			std::string kind = k == r.query.end() ? "" : k->second;
			if (kind != "cable" && kind != "terrestrial")
				return Response::error(400, "bad-kind", "kind=cable oder kind=terrestrial");
			Json::Value a(Json::arrayValue);
			Json::Value full;
			full["id"] = "full";
			full["name"] = "Alle Kanäle";
			full["transponders"] = (Json::UInt)evo::dvb::scan::fullBand(kind).transponders.size();
			a.append(full);
			for (const auto &g : evo::dvb::scan::regionsXml(regionsPath(kind), kind)) {
				Json::Value j;
				j["id"] = g.name;
				j["name"] = g.name;
				j["transponders"] = (Json::UInt)g.transponders.size();
				a.append(j);
			}
			return Response::json(a);
		});
		ctx.http().add("GET", "/scan", [this](const Request &) {
			Json::Value s = scanJson();
			if (s.isNull()) {
				s["running"] = false;
				s["progress"] = 0.0;
				s["tv"] = 0;
				s["radio"] = 0;
				s["found"] = Json::Value(Json::arrayValue);
			}
			return Response::json(s);
		});
		ctx.http().add("DELETE", "/scan", [this](const Request &) {
			scanStop_ = true;
			return Response::noContent();
		});
	}
};

} // namespace

EVO_MODULE(DvbModule)
