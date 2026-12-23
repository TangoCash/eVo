// waipu.tv's data formats, without network or files (host test
// test/waipu_test.cpp): tokens, the station lists, the guide's grid, the
// DRM parameters.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include <json/json.h>

namespace evo {
namespace waipu {

std::string base64(const std::string &data);
/** standard and URL alphabet, padding optional */
std::string unbase64(const std::string &text);
/** null when `text` is no JSON */
Json::Value parseJson(const std::string &text);
/** compact, UTF-8 as it is */
std::string writeJson(const Json::Value &v);
/** a random version 4 UUID */
std::string uuid();

/** the payload of a JSON web token; null when it is none */
Json::Value jwtPayload(const std::string &token);

struct Login {
	std::string access, refresh, userHandle, subscription;
	int64_t expires = 0;
};
/** an answer of /oauth/token; false when it holds no login */
bool parseLogin(const Json::Value &answer, Login &out);

/** libeplayer3's DRM handler parameters; without a device file ("") only its CDM can play */
std::string drmParameters(const std::string &wvDevice, const std::string &userHandle);

struct Station {
	std::string id, name, logoUrl;
	bool favorite = false, hd = false, uhd = false;
	/** a pay-per-request/"new TV" station, listed under VoD */
	bool vod = false;

	Json::Value toJson() const;
	static Station fromJson(const Json::Value &j);
};
/** the account's stations (user-stations) with what station-config says,
 *  without locked and hidden ones, in the account's order */
std::vector<Station> parseStations(const Json::Value &user, const Json::Value &config);

struct Programme {
	std::string id, title, subtitle, description, genre;
	/** UTC, "2026-12-22T19:15:00Z" as waipu gives it */
	std::string start, stop;
};
/** a grid slot's programmes, without fillers */
std::vector<Programme> parseGrid(const Json::Value &grid);
/** season, episode and the long text of /api/programs/<id> */
void addDetails(Programme &p, const Json::Value &details);
/** "2026-12-22T19:15:00Z" → "20261222191500 +0000"; "" when it is none */
std::string xmltvTime(const std::string &t);

std::string xmlEscape(const std::string &s);
/** the <channel> and <programme>s of a station, sorted, each id once */
std::string xmltvChannel(const Station &s, std::vector<Programme> programmes);

} // namespace waipu
} // namespace evo
