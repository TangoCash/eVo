// The ait module: the interactive (HbbTV) applications of the live
// channel, as neutrino's zapit/scanait.cpp finds them. The dvb module's
// "pmt" event names the service; its PMT signals the AIT on a stream of
// type 0x05. A section filter on that PID (table 0x74, live TV's demux)
// stays open while the channel runs, so a broadcaster changing its
// applications (a new version) comes through too. Detection only: starting
// an application needs an HbbTV runtime evo does not have yet.
//
// API: GET /ait — {channelId, name, pid, apps: [{orgId, appId, name, names,
// url, control, profile, version, visibility, priority}], autostart}
// (autostart: the URL of the broadcaster's start application, or null).
// Event "ait" = GET /ait whenever that changes (also to no applications).
#include "module.h"
#include "aitparse.h"
#include "demux.h"
#include "psi.h"

#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace {

using evo::Request;
using evo::Response;

std::vector<uint8_t> unhex(const std::string &h)
{
	std::vector<uint8_t> v;
	for (size_t i = 0; i + 1 < h.size(); i += 2)
		v.push_back((uint8_t)strtoul(h.substr(i, 2).c_str(), nullptr, 16));
	return v;
}

std::string hex(uint32_t v, int digits)
{
	char b[16];
	snprintf(b, sizeof b, "0x%0*x", digits, v);
	return b;
}

/** what the worker reads: the live service */
struct Target {
	bool valid = false;
	std::string channelId, name;
	int adapter = -1, demux = 0;
	uint16_t aitPid = 0;
};

class AitModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "ait";
		i.title = "HbbTV-Anwendungen (AIT)";
		i.version = "0.1";
		i.uses = {"dvb"};
		i.features = {"hbbtv"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		state_ = stateJson(Target(), {});
		// both events come under the dvb module's zap lock: only take the data
		tokens_[0] = ctx.events().subscribe("pmt", [this](const Json::Value &e) {
			Target t;
			t.channelId = e.get("channelId", "").asString();
			t.name = e.get("name", "").asString();
			t.adapter = e.get("adapter", -1).asInt();
			t.demux = e.get("demux", 0).asInt();
			evo::dvb::Pmt pmt;
			if (evo::dvb::parsePmt(unhex(e.get("section", "").asString()), pmt))
				for (const auto &s : pmt.streams)
					if (s.streamType == 0x05) {
						t.aitPid = s.pid;
						break;
					}
			t.valid = t.adapter >= 0;
			std::lock_guard<std::mutex> l(m_);
			target_ = t;
			gen_++;
			cv_.notify_all();
		});
		// "tuned" without an adapter: live TV ended (standby, a recording took the tuner)
		tokens_[1] = ctx.events().subscribe("tuned", [this](const Json::Value &e) {
			if (e.get("adapter", -1).asInt() >= 0)
				return;
			std::lock_guard<std::mutex> l(m_);
			target_ = Target();
			gen_++;
			cv_.notify_all();
		});
		ctx.http().add("GET", "/ait", [this](const Request &) {
			std::lock_guard<std::mutex> l(sm_);
			return Response::json(state_);
		});
		running_ = true;
		worker_ = std::thread([this] { run(); });
		return true;
	}

	void stop() override
	{
		{
			std::lock_guard<std::mutex> l(m_);
			running_ = false;
		}
		cv_.notify_all();
		if (worker_.joinable())
			worker_.join();
		for (auto t : tokens_)
			ctx_->events().unsubscribe(t);
		ctx_ = nullptr;
	}

private:
	/** the worker: one filter per channel, the sections of the current
	 *  version collected, published when complete */
	void run()
	{
		uint64_t seen = 0;
		Target t;
		evo::dvb::DemuxFilter f;
		int version = -1;
		std::map<int, evo::ait::Section> sections;
		std::string lastKey;
		while (true) {
			{
				std::unique_lock<std::mutex> l(m_);
				if (!running_)
					break;
				if (gen_ == seen && !f.isOpen())
					cv_.wait_for(l, std::chrono::seconds(1), [&] { return gen_ != seen || !running_; });
				if (!running_)
					break;
				if (gen_ != seen) {
					seen = gen_;
					t = target_;
					f.close();
					version = -1;
					sections.clear();
					lastKey.clear();
					publish(t, {}); // a new channel: nothing known yet
					if (t.valid && t.aitPid) {
						if (!f.open(t.adapter, t.demux) || !f.section(t.aitPid, 0x74, -1, false)) {
							ctx_->log().warn("AIT " + t.name + ": " + f.error());
							f.close();
						}
					}
				}
			}
			if (!f.isOpen())
				continue;
			auto sec = f.readSection(500);
			if (sec.empty())
				continue;
			evo::ait::Section s;
			if (!evo::ait::parse(sec, s) || s.applicationType != 0x10)
				continue; // HbbTV only (MHP, OIPF other types)
			if (s.version != version) {
				version = s.version;
				sections.clear();
			}
			sections[s.number] = s;
			if ((int)sections.size() < s.last + 1)
				continue;
			std::vector<evo::ait::Application> apps;
			for (const auto &kv : sections)
				apps.insert(apps.end(), kv.second.apps.begin(), kv.second.apps.end());
			// published again only when something changed
			std::string key = std::to_string(version);
			for (const auto &a : apps)
				key += "|" + std::to_string(a.orgId) + "." + std::to_string(a.appId) + "." + std::to_string(a.controlCode) + a.url();
			if (key == lastKey)
				continue;
			lastKey = key;
			std::string log;
			for (const auto &a : apps)
				log += std::string(log.empty() ? "" : ", ") + (a.name.empty() ? "?" : a.name) + " (" + evo::ait::controlCodeName(a.controlCode) + ")";
			ctx_->log().info("HbbTV " + t.name + ": " + log);
			publish(t, apps);
		}
		f.close();
	}

	Json::Value stateJson(const Target &t, const std::vector<evo::ait::Application> &apps)
	{
		Json::Value j;
		j["channelId"] = t.valid ? Json::Value(t.channelId) : Json::Value();
		j["name"] = t.name;
		j["pid"] = t.aitPid;
		j["apps"] = Json::Value(Json::arrayValue);
		j["autostart"] = Json::Value();
		for (const auto &a : apps) {
			// what neutrino's scanait lists: started by the broadcaster or offered
			if (a.controlCode != evo::ait::Autostart && a.controlCode != evo::ait::Present)
				continue;
			Json::Value x;
			x["orgId"] = hex(a.orgId, 1);
			x["appId"] = a.appId;
			x["name"] = a.name;
			Json::Value names(Json::objectValue);
			for (const auto &n : a.names)
				names[n.first] = n.second;
			x["names"] = names;
			x["url"] = a.url();
			x["control"] = evo::ait::controlCodeName(a.controlCode);
			if (a.profile >= 0) {
				x["profile"] = a.profile;
				x["version"] = std::to_string(a.version[0]) + "." + std::to_string(a.version[1]) + "." + std::to_string(a.version[2]);
			}
			x["visibility"] = a.visibility;
			x["priority"] = a.priority;
			if (!a.boundaries.empty()) {
				x["boundaries"] = Json::Value(Json::arrayValue);
				for (const auto &b : a.boundaries)
					x["boundaries"].append(b);
			}
			if (a.controlCode == evo::ait::Autostart && j["autostart"].isNull() && !a.url().empty())
				j["autostart"] = a.url();
			j["apps"].append(x);
		}
		return j;
	}

	/** state and event (on the worker: no lock held) */
	void publish(const Target &t, const std::vector<evo::ait::Application> &apps)
	{
		Json::Value j = stateJson(t, apps);
		{
			std::lock_guard<std::mutex> l(sm_);
			if (j == state_)
				return;
			state_ = j;
		}
		ctx_->events().publish("ait", j);
	}

	evo::Context *ctx_ = nullptr;
	evo::Events::Token tokens_[2] = {0, 0};
	std::mutex m_; // target_, gen_, running_
	std::condition_variable cv_;
	Target target_;
	uint64_t gen_ = 0;
	bool running_ = false;
	std::thread worker_;
	std::mutex sm_; // state_
	Json::Value state_;
};

} // namespace

EVO_MODULE(AitModule)
