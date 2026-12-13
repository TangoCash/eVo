// The player module: owns the video and audio decoders (decoder.cpp) and
// offers them as service "av" to the dvb module; volume, the video window
// and stopping playback for the UI. File and stream playback (libeplayer3)
// follows here.
#include "module.h"
#include "decoder.h"
#include "evo/services/av.h"

#include <mutex>

namespace {

using evo::Request;
using evo::Response;

class PlayerModule : public evo::Module, public evo::services::AvOutput {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "player";
		i.title = "Wiedergabe (Bild und Ton)";
		i.version = "0.1";
		i.features = {"player"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		std::string err;
		if (!video_.open(err) || !audio_.open(err)) {
			ctx.log().warn("Kein Decoder: " + err);
			return false;
		}
		Json::Value s = ctx.settings().load();
		volume_ = s.get("volume", 50).asInt();
		muted_ = s.get("muted", false).asBool();
		audio_.setVolume(volume_);
		audio_.setMute(muted_);
		video_.fullscreen();

		ctx.services().provide<evo::services::AvOutput>("av", this);

		ctx.http().add("GET", "/volume", [this](const Request &) { return Response::json(volumeJson()); });
		ctx.http().add("PUT", "/volume", [this](const Request &r) {
			{
				std::lock_guard<std::mutex> l(m_);
				if (r.body.isMember("volume"))
					volume_ = std::max(0, std::min(100, r.body["volume"].asInt()));
				if (r.body.isMember("muted"))
					muted_ = r.body["muted"].asBool();
				audio_.setVolume(volume_);
				audio_.setMute(muted_);
				Json::Value s = ctx_->settings().load();
				s["volume"] = volume_;
				s["muted"] = muted_;
				ctx_->settings().save(s);
			}
			Json::Value v = volumeJson();
			ctx_->events().publish("volume", v);
			return Response::json(v);
		});
		ctx.http().add("POST", "/video/window", [this](const Request &r) {
			std::lock_guard<std::mutex> l(m_);
			const Json::Value &b = r.body;
			if (b.get("full", false).asBool() || !b.isMember("width")) {
				video_.fullscreen();
				return Response::noContent();
			}
			double pw = b.get("page_width", 1280).asDouble(), ph = b.get("page_height", 720).asDouble();
			if (pw <= 0 || ph <= 0)
				return Response::error(400, "bad-window", "page_width/page_height fehlen");
			auto sx = [&](double v) { return (int)(v * 720.0 / pw + 0.5); };
			auto sy = [&](double v) { return (int)(v * 576.0 / ph + 0.5); };
			video_.window(sx(b["x"].asDouble()), sy(b["y"].asDouble()), sx(b["width"].asDouble()), sy(b["height"].asDouble()));
			return Response::noContent();
		});
		ctx.http().add("POST", "/playback/stop", [this](const Request &) {
			stop();
			return Response::noContent();
		});
		return true;
	}

	void stop() override
	{
		std::lock_guard<std::mutex> l(m_);
		video_.stop();
		audio_.stop();
	}

	/* AvOutput */
	bool playLive(const evo::services::LiveStream &s, std::string &error) override
	{
		std::lock_guard<std::mutex> l(m_);
		video_.stop(false);
		audio_.stop();
		pcr_.close();
		lastDemux_ = s.demux;
		// PCR, then audio and video, then continue (enigma2's order)
		if (s.pcrPid && s.pcrPid < 0x1fff) {
			if (!pcr_.open(s.adapter, s.demux) || !pcr_.decoder(s.pcrPid, evo::dvb::DemuxFilter::Target::Pcr, 0))
				ctx_->log().warn("PCR: " + pcr_.error());
		}
		bool ok = true;
		if (s.audioPid && !audio_.start(s.demux, s.audioPid, s.audioType, error))
			ok = false;
		if (s.videoPid && !video_.start(s.demux, s.videoPid, s.videoType, error))
			ok = false;
		video_.unfreeze();
		audio_.unfreeze();
		audio_.setVolume(volume_);
		audio_.setMute(muted_);
		return ok;
	}

	bool switchAudio(uint16_t pid, int type) override
	{
		std::lock_guard<std::mutex> l(m_);
		std::string err;
		audio_.stop();
		bool ok = audio_.start(lastDemux_, pid, type, err);
		audio_.unfreeze();
		return ok;
	}

	void videoInfo(int &w, int &h, int &fps) override { video_.info(w, h, fps); }

private:
	Json::Value volumeJson()
	{
		Json::Value v;
		v["volume"] = volume_;
		v["muted"] = muted_;
		return v;
	}

	evo::Context *ctx_ = nullptr;
	std::mutex m_;
	evo::player::VideoDecoder video_;
	evo::player::AudioDecoder audio_;
	evo::dvb::DemuxFilter pcr_;
	int volume_ = 50;
	bool muted_ = false;
	int lastDemux_ = 0;
};

} // namespace

EVO_MODULE(PlayerModule)
