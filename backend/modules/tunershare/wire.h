// What two evo boxes say to each other for tuner sharing.
//
// Heartbeat: UDP broadcast to port 8095 every 5 s (and at once on a
// change), one JSON object:
//   {"evo":"tunershare","v":1,"id","name","model","version","api","stream",
//    "share", "tuners":[{"tuner","types","satellites","free"}]}
// A box is gone when three heartbeats did not come. Only from private
// IPv4 addresses (LAN): 10/8, 172.16/12, 192.168/16, 169.254/16.
//
// TCP (stream port 8096), one command line, the answer "OK [json]" or
// "ERR json" ({"error","message"}):
//   PAIR {"id","name"}            the other box shows a PIN on its TV
//   PIN {"id","name","pin"}       OK {"token"}: an API token of that box
//   STREAM {"lease","key"}        OK, then TS; this side sends
//                                 "PIDS <pid> <pid> …" lines
// The lease comes from POST /api/tunershare/lease on the other box's API
// port, with that token (Bearer) — the API token scheme of evod.
#pragma once
#include "evo/services/channels.h"

#include <json/json.h>
#include <string>

namespace evo {
namespace tunershare {

/** the protocol's version ("v" of the heartbeat): boxes with another one
 *  are listed, but neither used nor paired */
constexpr int PROTOCOL = 1;
constexpr int HEARTBEAT_PORT = 8095;
constexpr int STREAM_PORT = 8096;
constexpr int HEARTBEAT_SECONDS = 5;
constexpr int GONE_SECONDS = 3 * HEARTBEAT_SECONDS;

Json::Value tpToJson(const services::Transponder &tp);
bool tpFromJson(const Json::Value &j, services::Transponder &tp);
/** "DVB-S2", "DVB-C", "DVB-T2": what a frontend needs for `tp` */
std::string typeFor(const services::Transponder &tp);

/** 10/8, 172.16/12, 192.168/16, 169.254/16 (host byte order) */
bool privateIPv4(uint32_t addr);

bool parseJson(const std::string &s, Json::Value &out);
std::string compactJson(const Json::Value &v);

/** blocking connect with a timeout; -1 + reason */
int connectTo(const std::string &host, int port, int timeoutMs, std::string &error);
bool sendAll(int fd, const std::string &s);
/** one line (without "\n"), at most 64 KB; false on timeout or EOF.
 *  `buf` keeps what came after it */
bool readLine(int fd, std::string &buf, std::string &line, int timeoutMs);
/** one command and its answer line: "OK …" → true, `answer` the JSON (or
 *  null); "ERR …" → false with its message in `error` */
bool request(const std::string &host, int port, const std::string &line, Json::Value &answer, std::string &error,
	     int timeoutMs = 10000);

} // namespace tunershare
} // namespace evo
