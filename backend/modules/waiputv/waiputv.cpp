// The waiputv module: the channels of a waipu.tv account as channels of
// source "iptv" (ChannelList::setExternal: favourites, live TV, VoD).
//
// A channel has no fixed address: the dvb module asks for it at every zap
// (service "stream:waiputv", services/streamresolver.h). All are DASH with
// DRM: libeplayer3 gets the licence server and decrypts with Google's CDM
// (package widevine-cdm) or the user's Widevine device file (setting
// `wvDevice`); without both nothing is played. These channels are played
// only, never recorded.
//
// Login: with a code confirmed at waipu.tv (OAuth device flow, nothing
// typed on the box) or with user and password. Name, password, refresh
// token and device id are secrets (waiputv.secret.json) and never in an
// answer or the log; access and device token stay in memory.
//
// Guide (setting `epg`): an XMLTV built from waipu's grid once a day
// (waipu.xml.gz in the epg module's directory), handed to that module
// through the event "iptv-epg" (owner "waiputv").
//
// /var/tuxbox/evo/waiputv/: stations.json (the last list, read at start
// without the network). Logos: waiputv/ in the logos module's directory. All
// network work runs on the worker, except the zap's.
//
// API: GET|PUT /waiputv, POST|DELETE /waiputv/login,
// POST /waiputv/refresh {what: "channels" | "epg"}. Event "waiputv" when
// the status changed.
#include "module.h"
#include "waipu.h"
#include "evo/services/channels.h"
#include "evo/services/epg.h"
#include "evo/services/logos.h"
#include "storage.h"
#include "evo/services/streamresolver.h"

#include "fetch.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <zlib.h>

namespace {

using evo::Request;
using evo::Response;
using evo::services::Channel;
using evo::waipu::Login;
using evo::waipu::Station;

const char OWNER[] = "waiputv";
const char AGENT[] = "waipu/4.1.0-bf2db044d (TV; Amazon; AFTT; waipu; FireOS 5.1.1)";
// the public client id of waipu's own apps
const char CLIENT[] = "Authorization: Basic YW5kcm9pZENsaWVudDpzdXBlclNlY3JldA==";
const char TOKEN_URL[] = "https://auth.waipu.tv/oauth/token";
const char DEVICE_LOGIN_URL[] = "https://auth.waipu.tv/oauth/device_authorization";
const char DEVICE_URL[] = "https://device-capabilities.waipu.tv/api/device-capabilities";
const char STREAM_URL[] = "https://stream-url-provider.waipu.tv/api/stream-url";
const char STATIONS_URL[] = "https://user-stations.waipu.tv/api/stations?omitted=false";
const char CONFIG_URL[] = "https://web-proxy.waipu.tv/v2/station-config";
const char GRID_URL[] = "https://epg-cache.waipu.tv/api/grid/";
const char PROGRAM_URL[] = "https://epg-cache.waipu.tv/api/programs/";

const char DEVICE_CAPS[] =
	R"({"type": "receiver", "model": "Kodi 19", "manufacturer": "Team Kodi", "platform": "Kodi 19-pvr.waipu", "appVersion": "2024.2.0", )"
	R"("capabilities": {"audio": {"aac": true}, "video": {"sdpalp25": false, "sdpalp50": false, "hd720p25": true, "hd720p50": true, )"
	R"("hd1080p25": true, "hd1080p50": true, "hevc1080p50": true, "hevc2160p50": true}}})";

constexpr int64_t DAY = 86400;
constexpr int64_t RETRY = 1800;
constexpr int PARALLEL = 16;

int64_t now() { return (int64_t)time(nullptr); }

std::string readFile(const std::string &path)
{
	std::ifstream f(path, std::ios::binary);
	std::stringstream s;
	s << f.rdbuf();
	return s.str();
}

bool writeFile(const std::string &path, const std::string &data)
{
	const std::string tmp = path + ".tmp";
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

/** an answer that the server gave ("HTTP 401"), not a network failure */
bool isHttp(const std::string &err) { return err.rfind("HTTP ", 0) == 0; }
bool isDenied(const std::string &err) { return err == "HTTP 400" || err == "HTTP 401" || err == "HTTP 403"; }

class WaipuModule : public evo::Module, public evo::services::StreamResolver {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "waiputv";
		i.title = "waipu.tv";
		i.version = "0.1";
		i.depends = {"player", "channels"};
		i.uses = {"dvb", "epg", "logos"};
		i.features = {"waiputv"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		channels_ = ctx.services().get<evo::services::ChannelList>("channels");
		if (!channels_)
			return false;
		dir_ = ctx.dataDir();
		guide_ = ctx.services().get<evo::services::Guide>("epg");
		epgFile_ = (guide_ ? guide_->dir() : dir_) + "/waipu.xml.gz";
		logos_ = ctx.services().get<evo::services::Logos>("logos");
		logoDir_ = logos_ ? logos_->dir(OWNER) : dir_ + "/logos";
		evo::storage::mkdirs(logoDir_);
		if (logos_)
			evo::storage::adopt(dir_ + "/logos", logoDir_);
		settings_ = ctx.settings().load();
		if (!settings_.isObject())
			settings_ = Json::Value(Json::objectValue);
		user_ = ctx.settings().secret("user");
		password_ = ctx.settings().secret("password");
		refresh_ = ctx.settings().secret("refreshToken");
		deviceId_ = ctx.settings().secret("deviceId");
		if (deviceId_.empty()) {
			deviceId_ = evo::waipu::uuid();
			ctx.settings().setSecret("deviceId", deviceId_);
		}
		const Json::Value cache = evo::waipu::parseJson(readFile(dir_ + "/stations.json"));
		if (cache.isObject()) {
			updated_ = cache.get("updated", 0).asInt64();
			// the epg directory may have changed: no file, load it anew
			if (access(epgFile_.c_str(), R_OK) == 0)
				epgUpdated_ = cache.get("epgUpdated", 0).asInt64();
			subscription_ = cache.get("subscription", "").asString();
			for (const auto &s : cache["stations"])
				stations_.push_back(Station::fromJson(s));
		}
		ctx.services().provide<evo::services::StreamResolver>(std::string("stream:") + OWNER, this);
		epgAsk_ = ctx.events().subscribe("iptv-epg-request", [this](const Json::Value &) { publishEpg(); });
		if (guide_)
			storageMove_ = ctx.events().subscribe("storage", [this](const Json::Value &) {
				const std::string f = guide_->dir() + "/waipu.xml.gz";
				{
					std::lock_guard<std::mutex> l(m_);
					if (f == epgFile_)
						return;
					epgFile_ = f;
				}
				publishEpg();
			});
		if (logos_)
			logoMove_ = ctx.events().subscribe("logos-dir", [this](const Json::Value &) {
				const std::string d = logos_->dir(OWNER);
				{
					std::lock_guard<std::mutex> l(m_);
					logoDir_ = d;
				}
				publishChannels();
			});
		publishChannels();
		routes(ctx.http());
		running_ = true;
		worker_ = std::thread([this] { run(); });
		ctx.log().info(std::to_string(stations_.size()) + " Sender" + (hasLogin() ? "" : ", nicht angemeldet"));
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
		ctx_->events().unsubscribe(epgAsk_);
		if (guide_)
			ctx_->events().unsubscribe(storageMove_);
		if (logos_)
			ctx_->events().unsubscribe(logoMove_);
	}

	/* --------------------------------------------------- StreamResolver */

	bool resolve(const Channel &c, evo::services::StreamAddress &out, std::string &err) override
	{
		Station st;
		std::string wv;
		{
			std::lock_guard<std::mutex> l(m_);
			auto it = std::find_if(stations_.begin(), stations_.end(), [&](const Station &s) { return channelId(s) == c.id; });
			if (it == stations_.end()) {
				err = "Unbekannter Sender";
				return false;
			}
			st = *it;
			wv = settings_.get("wvDevice", "").asString();
		}
		if (!wv.empty() && access(wv.c_str(), R_OK) != 0) {
			if (!cdmPresent()) {
				err = "Die Widevine-Datei fehlt: " + wv;
				return false;
			}
			wv.clear();
		}
		if (wv.empty() && !cdmPresent()) {
			err = "Die Wiedergabe braucht das Widevine-Modul oder eine Widevine-Datei (Einstellungen → waipu.tv)";
			return false;
		}
		if (!address(st, out.url, err))
			return false;
		std::lock_guard<std::mutex> l(auth_);
		out.drm = evo::waipu::drmParameters(wv, login_.userHandle);
		return true;
	}

private:
	/* ------------------------------------------------------------- login */

	bool hasLogin()
	{
		std::lock_guard<std::mutex> l(m_);
		return !refresh_.empty() || (!user_.empty() && !password_.empty());
	}

	bool post(const std::string &url, const std::string &body, const std::vector<std::string> &headers, Json::Value &answer, std::string &err)
	{
		evo::net::FetchOptions o;
		o.timeoutSeconds = 10; // a zap waits for it
		o.maxBytes = 1 << 20;
		o.userAgent = AGENT;
		o.headers = headers;
		o.post = true;
		o.postBody = body;
		std::string out;
		const bool ok = evo::net::fetch(url, out, err, o);
		answer = evo::waipu::parseJson(out);
		return ok;
	}

	/** asks /oauth/token (auth_ held) */
	bool requestLogin(const std::string &grant, const std::string &deviceId, Json::Value &answer, std::string &err)
	{
		if (!post(TOKEN_URL, grant + "&waipu_device_id=" + evo::net::urlEncode(deviceId), {CLIENT, "Content-Type: application/x-www-form-urlencoded"}, answer, err))
			return false;
		Login l;
		if (!evo::waipu::parseLogin(answer, l)) {
			err = "Unerwartete Antwort beim Anmelden";
			return false;
		}
		std::lock_guard<std::mutex> g(m_);
		if (credentials_ != loginFor_) { // signed out meanwhile
			err = "Nicht bei waipu.tv angemeldet";
			return false;
		}
		login_ = l;
		deviceToken_.clear();
		subscription_ = l.subscription;
		if (!l.refresh.empty() && l.refresh != refresh_) {
			refresh_ = l.refresh;
			ctx_->settings().setSecret("refreshToken", refresh_);
		}
		return true;
	}

	/** a valid access token (auth_ held); `renew`: a new one anyway */
	bool ensureLogin(bool renew, std::string &err)
	{
		std::string user, password, refresh, device;
		{
			std::lock_guard<std::mutex> l(m_);
			user = user_;
			password = password_;
			refresh = refresh_;
			device = deviceId_;
			if (credentials_ != loginFor_) { // others entered, or signed out
				loginFor_ = credentials_;
				login_ = Login();
				deviceToken_.clear();
				denied_ = 0;
			}
		}
		if (!renew && !login_.access.empty() && login_.expires - 60 > now())
			return true;
		if (refresh.empty() && (user.empty() || password.empty())) {
			err = "Nicht bei waipu.tv angemeldet (Einstellungen → waipu.tv)";
			return false;
		}
		// refused: not again on every zap
		if (denied_ && now() - denied_ < 60) {
			err = deniedText_;
			return false;
		}
		Json::Value answer;
		bool ok = false;
		if (!refresh.empty()) {
			ok = requestLogin("grant_type=refresh_token&refresh_token=" + evo::net::urlEncode(refresh), device, answer, err);
			if (!ok && isDenied(err)) { // used up: only a new login helps
				std::lock_guard<std::mutex> l(m_);
				if (refresh_ == refresh) {
					refresh_.clear();
					ctx_->settings().setSecret("refreshToken", "");
				}
			} else if (!ok)
				return setLoginError(err);
		}
		if (!ok && !user.empty() && !password.empty())
			ok = requestLogin("grant_type=password&username=" + evo::net::urlEncode(user) + "&password=" + evo::net::urlEncode(password), device, answer, err);
		if (!ok) {
			if (isDenied(err)) {
				err = !user.empty() && !password.empty() ? "waipu.tv lehnt Benutzer oder Passwort ab" : "Die Anmeldung ist abgelaufen, bitte neu anmelden";
				denied_ = now();
				deniedText_ = err;
			}
			return setLoginError(err);
		}
		denied_ = 0;
		setLoginError("");
		return true;
	}

	bool setLoginError(const std::string &e)
	{
		std::lock_guard<std::mutex> l(m_);
		loginError_ = e;
		return e.empty();
	}

	/** the tokens for a request (network when they are used up) */
	bool tokens(bool renew, bool withDevice, std::string &access, std::string &device, std::string &err)
	{
		std::lock_guard<std::mutex> l(auth_);
		if (!ensureLogin(renew, err))
			return false;
		access = login_.access;
		if (!withDevice)
			return true;
		if (renew || deviceToken_.empty() || deviceTokenExpires_ - 60 <= now()) {
			Json::Value a;
			if (!post(DEVICE_URL, DEVICE_CAPS, {"Authorization: Bearer " + access, "X-USERCONTEXT-USERHANDLE: " + login_.userHandle, "Content-Type: application/vnd.dc.device-info-v1+json"}, a, err))
				return false;
			const std::string t = a.isObject() && a["token"].isString() ? a["token"].asString() : "";
			const Json::Value p = evo::waipu::jwtPayload(t);
			if (!p.isObject() || !p["exp"].isNumeric()) {
				err = "Kein Geräte-Token von waipu.tv";
				return false;
			}
			deviceToken_ = t;
			deviceTokenExpires_ = p["exp"].asInt64();
		}
		device = deviceToken_;
		return true;
	}

	/** the stream's address for one viewing */
	bool address(const Station &st, std::string &url, std::string &err)
	{
		Json::Value q;
		q["stream"]["station"] = st.id;
		q["stream"]["protocol"] = "dash";
		q["stream"]["requestMuxInstrumentation"] = false;
		const std::string body = evo::waipu::writeJson(q);
		for (int attempt = 0; attempt < 2; attempt++) {
			std::string access, device;
			err.clear();
			if (!tokens(attempt > 0, true, access, device, err))
				return false;
			Json::Value a;
			if (post(STREAM_URL, body, {"Authorization: Bearer " + access, "X-Device-Token: " + device, "Content-Type: application/vnd.streamurlprovider.stream-url-request-v1+json"}, a, err)) {
				if (a.isObject() && a["streamUrl"].isString() && !a["streamUrl"].asString().empty()) {
					url = a["streamUrl"].asString();
					return true;
				}
				err = "waipu.tv nennt keine Adresse";
				return false;
			}
			if (err == "HTTP 401")
				continue; // a token the server no longer takes
			const std::string detail = a.isObject() && a["detail"].isString() ? a["detail"].asString() : "";
			if (err == "HTTP 403" && detail == "User is not allowed to view this channel")
				err = "Nicht im waipu.tv-Abo enthalten";
			else if (!detail.empty())
				err = "waipu.tv: " + detail;
			else if (isHttp(err))
				err = "waipu.tv: " + err;
			return false;
		}
		return false;
	}

	/* ------------------------------------------------ login with a code */

	/** asks for a code; the worker then waits until it is confirmed */
	bool startDeviceLogin(std::string &err)
	{
		Json::Value q;
		q["client_id"] = "waipu";
		{
			std::lock_guard<std::mutex> l(m_);
			q["waipu_device_id"] = deviceId_;
		}
		Json::Value a;
		if (!post(DEVICE_LOGIN_URL, evo::waipu::writeJson(q), {CLIENT, "Content-Type: application/json"}, a, err))
			return false;
		auto s = [&](const char *k) { return a.isObject() && a[k].isString() ? a[k].asString() : std::string(); };
		auto n = [&](const char *k, int def) { return a.isObject() && a[k].isNumeric() ? a[k].asInt() : def; };
		Pairing p;
		p.code = s("user_code");
		p.deviceCode = s("device_code");
		p.url = s("verification_uri");
		p.link = s("verification_uri_complete"); // with the code, for the QR code
		if (p.link.compare(0, 8, "https://") != 0)
			p.link.clear();
		p.expires = now() + std::max(60, std::min(1800, n("expires_in", 300)));
		p.interval = std::max(3, std::min(30, n("interval", 3)));
		if (p.code.empty() || p.deviceCode.empty() || p.url.empty()) {
			err = "waipu.tv gibt keinen Code aus";
			return false;
		}
		std::lock_guard<std::mutex> l(m_);
		pairing_ = p;
		loginError_.clear();
		cv_.notify_all();
		return true;
	}

	/** has the code been confirmed (worker) */
	void pollDeviceLogin()
	{
		Pairing p;
		std::string device;
		{
			std::lock_guard<std::mutex> l(m_);
			if (pairing_.code.empty())
				return;
			p = pairing_;
			device = deviceId_;
		}
		std::string err = "expired";
		bool ok = false, over = now() >= p.expires;
		if (!over) {
			std::lock_guard<std::mutex> a(auth_);
			{
				std::lock_guard<std::mutex> l(m_);
				loginFor_ = credentials_;
			}
			Json::Value answer;
			ok = requestLogin("grant_type=urn:ietf:params:oauth:grant-type:device_code&device_code=" + evo::net::urlEncode(p.deviceCode), device, answer, err);
			const std::string e = answer.isObject() && answer["error"].isString() ? answer["error"].asString() : "";
			if (ok)
				denied_ = 0;
			else if (e == "slow_down")
				p.interval += 5;
			else if (e == "expired_token" || e == "access_denied")
				over = true;
		}
		{
			std::lock_guard<std::mutex> l(m_);
			if (pairing_.deviceCode != p.deviceCode)
				return; // cancelled or a new one meanwhile
			if (ok) {
				pairing_ = Pairing();
				loginError_.clear();
				wantChannels_ = true;
			} else if (over) {
				pairing_ = Pairing();
				loginError_ = "Der Code wurde nicht bestätigt";
			} else {
				pairing_.interval = p.interval;
				pairing_.next = now() + p.interval;
				return;
			}
		}
		ctx_->log().info(ok ? "angemeldet" : "Code nicht bestätigt");
		changed();
	}

	/* ---------------------------------------------------------- stations */

	static std::string channelId(const Station &s) { return "waipu-" + s.id; }

	std::string logoPath(const Station &s) const
	{
		// a new logo has a new address
		uint64_t h = 1469598103934665603ull;
		for (unsigned char c : s.logoUrl)
			h = (h ^ c) * 1099511628211ull;
		char b[12];
		snprintf(b, sizeof b, "-%08x", (unsigned)(h ^ (h >> 32)));
		std::string id;
		for (char c : s.id)
			id += isalnum((unsigned char)c) || c == '_' || c == '-' ? c : '_';
		return logoDir_ + "/" + id + b + ".png";
	}

	void saveStations()
	{
		Json::Value j;
		{
			std::lock_guard<std::mutex> l(m_);
			j["updated"] = (Json::Int64)updated_;
			j["epgUpdated"] = (Json::Int64)epgUpdated_;
			j["subscription"] = subscription_;
			j["stations"] = Json::arrayValue;
			for (const auto &s : stations_)
				j["stations"].append(s.toJson());
		}
		writeFile(dir_ + "/stations.json", evo::waipu::writeJson(j));
	}

	void publishChannels()
	{
		std::vector<Channel> all;
		std::vector<evo::services::ExternalBouquet> bqs(3);
		bqs[0].id = "waiputv-fav";
		bqs[0].name = "waipu.tv: Favoriten";
		bqs[1].id = "waiputv-live";
		bqs[1].name = "waipu.tv: Live-TV";
		bqs[2].id = "waiputv-vod";
		bqs[2].name = "waipu.tv: VoD";
		{
			std::lock_guard<std::mutex> l(m_);
			for (const auto &s : stations_) {
				Channel c;
				c.id = channelId(s);
				c.name = s.name;
				c.source = "iptv";
				c.provider = "waipu.tv";
				c.number = (int)all.size() + 1;
				c.hd = s.hd;
				c.uhd = s.uhd;
				c.group = s.vod ? "VoD" : "Live-TV";
				c.tvgId = s.id + ".waipu";
				c.resolver = OWNER;
				const std::string logo = logoPath(s);
				if (access(logo.c_str(), R_OK) == 0)
					c.logo = logo;
				all.push_back(c);
				if (s.favorite)
					bqs[0].channels.push_back(c.id);
				bqs[s.vod ? 2 : 1].channels.push_back(c.id);
			}
		}
		channels_->setExternal(OWNER, all, bqs);
		publishEpg();
	}

	bool refreshStations(std::string &err)
	{
		std::string token, device, own, config;
		for (int attempt = 0;; attempt++) {
			if (!tokens(attempt > 0, false, token, device, err))
				return false;
			evo::net::FetchOptions o;
			o.userAgent = AGENT;
			o.headers = {"Authorization: Bearer " + token};
			if (evo::net::fetch(STATIONS_URL, own, err, o))
				break;
			if (err != "HTTP 401" || attempt)
				return false;
		}
		evo::net::FetchOptions o;
		o.userAgent = AGENT;
		if (!evo::net::fetch(CONFIG_URL, config, err, o))
			return false;
		auto v = evo::waipu::parseStations(evo::waipu::parseJson(own), evo::waipu::parseJson(config));
		if (v.empty()) {
			err = "waipu.tv nennt keine Sender";
			return false;
		}
		{
			std::lock_guard<std::mutex> l(m_);
			if (refresh_.empty() && user_.empty())
				return true; // signed out meanwhile
			stations_ = std::move(v);
			updated_ = now();
		}
		saveStations();
		publishChannels();
		ctx_->log().info(std::to_string(stations_.size()) + " Sender geladen");
		changed();
		fetchLogos();
		return true;
	}

	void fetchLogos()
	{
		std::vector<std::string> urls, paths;
		std::set<std::string> wanted;
		std::string logos;
		{
			std::lock_guard<std::mutex> l(m_);
			logos = logoDir_;
			for (const auto &s : stations_) {
				if (s.logoUrl.rfind("https://", 0) != 0)
					continue;
				const std::string p = logoPath(s);
				wanted.insert(p);
				if (access(p.c_str(), F_OK) != 0) {
					urls.push_back(s.logoUrl);
					paths.push_back(p);
				}
			}
		}
		// logos of stations gone or changed
		if (DIR *d = opendir(logos.c_str())) {
			while (dirent *e = readdir(d)) {
				const std::string p = logos + "/" + e->d_name;
				if (e->d_name[0] != '.' && !wanted.count(p))
					unlink(p.c_str());
			}
			closedir(d);
		}
		int got = 0;
		evo::net::FetchOptions o;
		o.timeoutSeconds = 15;
		o.maxBytes = 1 << 20;
		o.userAgent = AGENT;
		evo::net::fetchMany(urls, 8, o, [&](size_t i, bool ok, std::string &body, const std::string &) {
			if (ok && body.size() > 64 && writeFile(paths[i], body))
				got++;
		}, [this] { return running_.load(); });
		if (got) {
			publishChannels();
			ctx_->log().info(std::to_string(got) + " Senderlogos geladen");
		}
	}

	/* ------------------------------------------------------------- guide */

	void publishEpg()
	{
		Json::Value e;
		e["owner"] = OWNER;
		e["sources"] = Json::arrayValue;
		{
			std::lock_guard<std::mutex> l(m_);
			if (epgOn() && epgUpdated_ && !stations_.empty() && access(epgFile_.c_str(), R_OK) == 0) {
				Json::Value src;
				src["url"] = epgFile_;
				src["stamp"] = std::to_string(epgUpdated_);
				src["channels"] = Json::arrayValue;
				for (const auto &s : stations_) {
					Json::Value x;
					x["id"] = channelId(s);
					x["tvgId"] = s.id + ".waipu";
					x["name"] = s.name;
					src["channels"].append(x);
				}
				e["sources"].append(src);
			}
		}
		ctx_->events().publish("iptv-epg", e);
	}

	/** waipu's grid as XMLTV: 8 days of the favourites or 4 of all */
	bool buildEpg(std::string &err)
	{
		std::vector<Station> list;
		bool fav, details;
		{
			std::lock_guard<std::mutex> l(m_);
			fav = favoritesOnly();
			details = settings_.get("epgDetails", false).asBool();
			for (const auto &s : stations_)
				if (!fav || s.favorite)
					list.push_back(s);
		}
		if (list.empty()) {
			err = fav ? "Keine Favoriten bei waipu.tv" : "Keine Sender";
			return false;
		}
		evo::net::FetchOptions o;
		o.timeoutSeconds = 30;
		o.maxBytes = 8 << 20;
		o.userAgent = AGENT;
		std::string text;
		if (!evo::net::fetch(std::string(GRID_URL) + "info", text, err, o))
			return false;
		const Json::Value info = evo::waipu::parseJson(text);
		std::vector<std::string> slots;
		if (info.isObject())
			for (const auto &s : info["timeSlots"])
				if (s.isString())
					slots.push_back(s.asString());
		if (slots.empty() || slots.size() > 48) {
			err = "waipu.tv nennt kein Programmraster";
			return false;
		}
		std::vector<std::string> days;
		for (int d = 0; d < (fav ? 8 : 4); d++) {
			const time_t t = (time_t)(now() + d * DAY);
			struct tm tm;
			gmtime_r(&t, &tm);
			char b[16];
			strftime(b, sizeof b, "%Y-%m-%d", &tm);
			days.push_back(b);
		}
		std::string file;
		{
			std::lock_guard<std::mutex> l(m_);
			file = epgFile_;
		}
		const std::string tmp = file + ".tmp";
		gzFile gz = gzopen(tmp.c_str(), "wb6");
		if (!gz) {
			err = "Kann " + tmp + " nicht schreiben";
			return false;
		}
		auto put = [&](const std::string &s) { return gzwrite(gz, s.data(), (unsigned)s.size()) == (int)s.size(); };
		auto go = [this] { return running_.load(); };
		bool ok = put("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<tv generator-info-name=\"evo\">\n");
		size_t programmes = 0, failed = 0, asked = 0;
		std::string lastError;
		constexpr size_t BATCH = 8; // stations at a time, for the memory
		for (size_t b = 0; ok && running_ && b < list.size(); b += BATCH) {
			setProgress("epg", (int)b, (int)list.size());
			const size_t n = std::min(BATCH, list.size() - b);
			const size_t per = days.size() * slots.size();
			std::vector<std::string> urls;
			for (size_t i = 0; i < n; i++)
				for (const auto &d : days)
					for (const auto &s : slots)
						urls.push_back(GRID_URL + evo::net::urlEncode(list[b + i].id) + "/" + d + "T" + s);
			std::vector<std::vector<evo::waipu::Programme>> got(n);
			evo::net::fetchMany(urls, PARALLEL, o, [&](size_t i, bool fine, std::string &body, const std::string &e) {
				if (!fine) {
					failed++;
					lastError = e;
					return;
				}
				auto v = evo::waipu::parseGrid(evo::waipu::parseJson(body));
				auto &to = got[i / per];
				to.insert(to.end(), std::make_move_iterator(v.begin()), std::make_move_iterator(v.end()));
			}, go);
			asked += urls.size();
			if (details && running_) {
				std::vector<std::string> ids;
				std::vector<evo::waipu::Programme *> of;
				std::set<std::string> seen;
				for (auto &v : got)
					for (auto &p : v)
						if (seen.insert(p.id).second) {
							ids.push_back(PROGRAM_URL + evo::net::urlEncode(p.id));
							of.push_back(&p);
						}
				evo::net::fetchMany(ids, PARALLEL, o, [&](size_t i, bool fine, std::string &body, const std::string &) {
					if (fine)
						evo::waipu::addDetails(*of[i], evo::waipu::parseJson(body));
				}, go);
			}
			for (size_t i = 0; i < n; i++) {
				programmes += got[i].size();
				ok = ok && put(evo::waipu::xmltvChannel(list[b + i], std::move(got[i])));
			}
		}
		ok = put("</tv>\n") && ok;
		ok = gzclose(gz) == Z_OK && ok;
		if (!ok)
			err = "Kein Platz für das TV-Programm";
		else if (!running_ || !programmes || failed * 2 > asked) {
			ok = false;
			err = lastError.empty() ? "Kein TV-Programm von waipu.tv" : lastError;
		}
		if (!ok || rename(tmp.c_str(), file.c_str()) != 0) {
			unlink(tmp.c_str());
			return false;
		}
		{
			std::lock_guard<std::mutex> l(m_);
			if (file != epgFile_) { // the directory moved meanwhile
				unlink(file.c_str());
				wantEpg_ = true;
				return true;
			}
			epgUpdated_ = now();
		}
		saveStations();
		publishEpg();
		ctx_->log().info("TV-Programm: " + std::to_string(list.size()) + " Sender, " + std::to_string(programmes) + " Sendungen" +
				 (failed ? ", " + std::to_string(failed) + " Abfragen ohne Antwort" : ""));
		return true;
	}

	/* ------------------------------------------------------------ worker */

	void setProgress(const std::string &what, int done, int total)
	{
		{
			std::lock_guard<std::mutex> l(m_);
			busy_ = what;
			done_ = done;
			total_ = total;
		}
		changed();
	}

	void run()
	{
		std::unique_lock<std::mutex> l(m_);
		// the network and the clock may come up only now
		cv_.wait_for(l, std::chrono::seconds(8), [this] { return !running_ || wantChannels_ || wantEpg_ || !pairing_.code.empty(); });
		while (running_) {
			const bool login = !refresh_.empty() || (!user_.empty() && !password_.empty());
			if (!pairing_.code.empty() && now() >= pairing_.next) {
				l.unlock();
				pollDeviceLogin();
				l.lock();
				continue;
			}
			const int64_t t = now();
			if (login && (wantChannels_ || (t - updated_ > DAY && t - channelsTried_ > RETRY))) {
				wantChannels_ = false;
				channelsTried_ = t;
				job(l, "channels", channelsError_, [this](std::string &e) { return refreshStations(e); });
				continue;
			}
			if (!stations_.empty() && epgOn() && (wantEpg_ || (t - epgUpdated_ > DAY && t - epgTried_ > RETRY))) {
				wantEpg_ = false;
				epgTried_ = t;
				job(l, "epg", epgError_, [this](std::string &e) { return buildEpg(e); });
				continue;
			}
			wantEpg_ = false;
			if (!login)
				wantChannels_ = false;
			const auto pause = pairing_.code.empty() ? std::chrono::seconds(300) : std::chrono::seconds(std::max<int64_t>(1, pairing_.next - t));
			cv_.wait_for(l, pause);
		}
	}

	/** runs `f` without m_, its state and error in the status */
	void job(std::unique_lock<std::mutex> &l, const char *what, std::string &error, const std::function<bool(std::string &)> &f)
	{
		l.unlock();
		setProgress(what, 0, 0);
		std::string err;
		const bool ok = f(err);
		if (!ok && running_)
			ctx_->log().warn(std::string(what) + ": " + err);
		l.lock();
		error = ok ? "" : err;
		busy_.clear();
		l.unlock();
		changed();
		l.lock();
	}

	void changed() { ctx_->events().publish("waiputv", Json::Value(Json::objectValue)); }

	/* ---------------------------------------------------------- settings */

	// m_ held
	bool epgOn() const { return settings_.get("epg", true).asBool(); }
	bool favoritesOnly() const { return settings_.get("favoritesOnly", true).asBool(); }

	/** Google's CDM, where libeplayer3 looks for it (container_drm_cdm.h) */
	static bool cdmPresent()
	{
		const char *dir = getenv("LIBEPLAYER3_WIDEVINE_DIR");
		const std::string d = dir && *dir ? dir : "/var/tuxbox/config/widevine";
		return access((d + "/libwidevinecdm.so").c_str(), R_OK) == 0;
	}

	/** Widevine device files in the module's directory and /var/keys */
	std::vector<std::string> wvFiles() const
	{
		std::vector<std::string> v;
		for (const std::string &d : {dir_, std::string("/var/keys")})
			if (DIR *p = opendir(d.c_str())) {
				while (dirent *e = readdir(p)) {
					const std::string n = e->d_name;
					if (n.size() > 4 && n.compare(n.size() - 4, 4, ".wvd") == 0)
						v.push_back(d + "/" + n);
				}
				closedir(p);
			}
		std::sort(v.begin(), v.end());
		return v;
	}

	Json::Value status()
	{
		Json::Value j;
		j["wvDevices"] = Json::arrayValue;
		for (const auto &f : wvFiles())
			j["wvDevices"].append(f);
		std::lock_guard<std::mutex> l(m_);
		j["hasUser"] = !user_.empty();
		j["hasPassword"] = !password_.empty();
		j["loggedIn"] = !refresh_.empty();
		j["subscription"] = subscription_;
		if (!loginError_.empty())
			j["loginError"] = loginError_;
		if (!pairing_.code.empty()) {
			j["pairing"]["code"] = pairing_.code;
			j["pairing"]["url"] = pairing_.url;
			if (!pairing_.link.empty())
				j["pairing"]["link"] = pairing_.link;
			j["pairing"]["expires"] = (Json::Int64)pairing_.expires;
		}
		const std::string wv = settings_.get("wvDevice", "").asString();
		j["wvDevice"] = wv;
		j["wvDeviceOk"] = !wv.empty() && access(wv.c_str(), R_OK) == 0;
		j["cdm"] = cdmPresent();
		j["favoritesOnly"] = favoritesOnly();
		j["epgDetails"] = settings_.get("epgDetails", false).asBool();
		j["epg"] = epgOn();
		j["channels"] = (Json::UInt)stations_.size();
		j["favorites"] = (Json::UInt)std::count_if(stations_.begin(), stations_.end(), [](const Station &s) { return s.favorite; });
		j["updated"] = (Json::Int64)updated_;
		j["epgUpdated"] = (Json::Int64)epgUpdated_;
		if (!channelsError_.empty())
			j["channelsError"] = channelsError_;
		if (!epgError_.empty())
			j["epgError"] = epgError_;
		if (!busy_.empty()) {
			j["busy"] = busy_;
			j["done"] = done_;
			j["total"] = total_;
		}
		return j;
	}

	Response put(const Json::Value &b)
	{
		for (const char *k : {"user", "password", "wvDevice"})
			if (b.isMember(k) && !b[k].isString())
				return Response::error(400, "bad-value", std::string(k) + ": Text erwartet");
		for (const char *k : {"epg", "favoritesOnly", "epgDetails"})
			if (b.isMember(k) && !b[k].isBool())
				return Response::error(400, "bad-value", std::string(k) + ": true oder false");
		const std::string wv = b.get("wvDevice", "").asString();
		if (!wv.empty() && (wv[0] != '/' || wv.size() < 6 || wv.compare(wv.size() - 4, 4, ".wvd") != 0))
			return Response::error(400, "bad-value", "wvDevice: absoluter Pfad einer .wvd-Datei");
		{
			std::lock_guard<std::mutex> l(m_);
			bool login = false, guide = false;
			for (const char *k : {"user", "password"})
				if (b.isMember(k)) {
					std::string &to = k[0] == 'u' ? user_ : password_;
					to = b[k].asString();
					ctx_->settings().setSecret(k, to);
					login = true;
				}
			for (const char *k : {"wvDevice", "epg", "favoritesOnly", "epgDetails"})
				if (b.isMember(k) && settings_[k] != b[k]) {
					settings_[k] = b[k];
					guide = guide || k[0] != 'w';
				}
			ctx_->settings().save(settings_);
			if (login) { // the old login is another account's
				refresh_.clear();
				ctx_->settings().setSecret("refreshToken", "");
				credentials_++;
				loginError_.clear();
				channelsTried_ = 0;
				wantChannels_ = !user_.empty() && !password_.empty();
			}
			if (guide)
				wantEpg_ = true;
		}
		cv_.notify_all();
		if (b.isMember("epg"))
			publishEpg();
		changed();
		return Response::json(status());
	}

	void signOut()
	{
		{
			std::lock_guard<std::mutex> l(m_);
			for (const char *k : {"user", "password", "refreshToken"})
				ctx_->settings().setSecret(k, "");
			user_.clear();
			password_.clear();
			refresh_.clear();
			subscription_.clear();
			loginError_.clear();
			channelsError_.clear();
			epgError_.clear();
			pairing_ = Pairing();
			credentials_++;
			stations_.clear();
			updated_ = epgUpdated_ = channelsTried_ = epgTried_ = 0;
		}
		unlink((dir_ + "/stations.json").c_str());
		unlink(epgFile_.c_str());
		publishChannels();
		changed();
	}

	void routes(evo::Router &h)
	{
		h.add("GET", "/waiputv", [this](const Request &) { return Response::json(status()); });
		h.add("PUT", "/waiputv", [this](const Request &r) {
			if (!r.body.isObject())
				return Response::error(400, "bad-value", "Einstellungen fehlen");
			return put(r.body);
		});
		h.add("POST", "/waiputv/login", [this](const Request &) {
			std::string err;
			if (!startDeviceLogin(err))
				return Response::error(502, "login-failed", err);
			changed();
			return Response::json(status());
		});
		h.add("DELETE", "/waiputv/login", [this](const Request &r) {
			auto q = r.query.find("pairing");
			if (q != r.query.end() && q->second == "true") {
				std::lock_guard<std::mutex> l(m_);
				pairing_ = Pairing();
			} else
				signOut();
			return Response::json(status());
		});
		h.add("POST", "/waiputv/refresh", [this](const Request &r) {
			const std::string what = r.body.isObject() && r.body["what"].isString() ? r.body["what"].asString() : "";
			if (what != "channels" && what != "epg")
				return Response::error(400, "bad-value", "what: channels oder epg");
			if (!hasLogin())
				return Response::error(409, "no-login", "Nicht bei waipu.tv angemeldet");
			{
				std::lock_guard<std::mutex> l(m_);
				if (what == "epg" && !epgOn())
					return Response::error(409, "epg-off", "Das TV-Programm von waipu.tv ist ausgeschaltet");
				(what == "epg" ? wantEpg_ : wantChannels_) = true;
			}
			cv_.notify_all();
			return Response::json(status());
		});
	}

	/** a code login waiting to be confirmed */
	struct Pairing {
		std::string code, deviceCode, url, link;
		int64_t expires = 0, next = 0;
		int interval = 3;
	};

	evo::Context *ctx_ = nullptr;
	evo::services::ChannelList *channels_ = nullptr;
	std::string dir_;
	std::string epgFile_; // under m_
	std::string logoDir_; // under m_
	evo::services::Logos *logos_ = nullptr; // optional
	evo::services::Guide *guide_ = nullptr; // optional
	evo::Events::Token logoMove_ = 0, storageMove_ = 0;
	evo::Events::Token epgAsk_ = 0;

	// the tokens, over the login's network requests (taken before m_)
	std::mutex auth_;
	Login login_;
	std::string deviceToken_, deniedText_;
	int64_t deviceTokenExpires_ = 0, denied_ = 0;
	int loginFor_ = 0; // the credentials_ login_ belongs to

	std::mutex m_; // all below, never over the network
	std::condition_variable cv_;
	Json::Value settings_;
	std::string user_, password_, refresh_, deviceId_, subscription_;
	std::string loginError_, channelsError_, epgError_, busy_;
	int credentials_ = 0, done_ = 0, total_ = 0;
	int64_t updated_ = 0, epgUpdated_ = 0, channelsTried_ = 0, epgTried_ = 0;
	bool wantChannels_ = false, wantEpg_ = false;
	Pairing pairing_;
	std::vector<Station> stations_;
	std::atomic<bool> running_{false};
	std::thread worker_;
};

} // namespace

EVO_MODULE(WaipuModule)
