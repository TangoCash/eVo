// CA PMT for softcams (OSCam, NCam, …) over /tmp/camd.socket, as enigma2's
// lib/dvb/cahandler.cpp builds it (EN 50221 ca_pmt in an APDU with tag
// 9F 80 32, only the CA descriptors of the PMT, plus the private
// descriptors OSCam's module-dvbapi.c reads: 0x81 namespace/tsid/onid,
// 0x82 ca mask + demux, 0x83 adapter, 0x84 PMT PID, 0x86 demux). DVBAPI
// protocol v3 framing (0xa5 + message id) and OSCam's /tmp/ecm.info.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace evo {
namespace dvb {

// ca_pmt_list_management
enum : uint8_t { CAPMT_MORE = 0, CAPMT_FIRST = 1, CAPMT_LAST = 2, CAPMT_ONLY = 3, CAPMT_ADD = 4, CAPMT_UPDATE = 5 };

struct CaPmtParams {
	uint8_t listManagement = CAPMT_ONLY;
	uint8_t cmdId = 0x01; // ok_descrambling
	int adapter = 0;
	int demux = 0;        // the demux the service runs on (ECMs are read there)
	uint16_t pmtPid = 0;
	uint32_t dvbNamespace = 0;
	uint16_t tsid = 0, onid = 0;
	/** for a CI module (EN 50221 as it is): without the private
	 *  descriptors 0x81–0x86, which only softcams read */
	bool ci = false;
};

/** the APDU (9F 80 32, length, ca_pmt) for a PMT section; empty when the
 *  section is no PMT */
std::vector<uint8_t> buildCaPmt(const std::vector<uint8_t> &pmtSection, const CaPmtParams &p);

/** enigma2's namespace: orbital position << 16 (west as 3600 - x); cable
 *  0xFFFF0000, terrestrial 0xEEEE0000 */
uint32_t dvbNamespace(bool sat, bool cable, int orbitalPosition);

struct EcmPid {
	uint16_t caid = 0, pid = 0;
};
/** the CA descriptors (0x09) of a PMT section, program and stream level */
std::vector<EcmPid> ecmPids(const std::vector<uint8_t> &pmtSection);

constexpr uint16_t CAT_PID = 1;

/** the EMM PIDs of some CA systems out of the CAT, read from a transport
 *  stream: a CI module on another box's tuner gets only what is asked for,
 *  and no demux names them */
class CatReader {
public:
	explicit CatReader(std::vector<uint16_t> caids) : caids_(std::move(caids)) {}
	/** whole TS packets of any PIDs; true when pids() changed */
	bool feed(const uint8_t *ts, size_t len);
	const std::vector<uint16_t> &pids() const { return pids_; } // sorted

private:
	bool section(const uint8_t *s, size_t len);

	std::vector<uint16_t> caids_, pids_;
	int version_ = -1, counter_ = 0;
	std::map<int, std::vector<uint16_t>> sections_; // of this version
	std::vector<uint8_t> buf_;
	bool collecting_ = false;
};

/** the CA system of a CAID by its range (as OSCam's cardsystem names);
 *  "" when unknown */
std::string caSystemName(uint16_t caid);

/** PMT version (0–31), -1 when no PMT */
int pmtVersion(const std::vector<uint8_t> &pmtSection);

/* DVBAPI protocol v3 */
constexpr uint32_t DVBAPI_CA_SET_PID = 0x40086f87;
constexpr uint32_t DVBAPI_CA_SET_DESCR = 0x40106f86;
constexpr uint32_t DVBAPI_CA_SET_DESCR_MODE = 0x400c6f88;
constexpr uint32_t DVBAPI_CA_SET_DESCR_DATA = 0x40186f89;
constexpr uint32_t DVBAPI_DMX_SET_FILTER = 0x403c6f2b;
constexpr uint32_t DVBAPI_DMX_STOP = 0x00006f2a;
constexpr uint32_t DVBAPI_CLIENT_INFO = 0xffff0001;
constexpr uint32_t DVBAPI_SERVER_INFO = 0xffff0002;
constexpr uint32_t DVBAPI_ECM_INFO = 0xffff0003;

/** CLIENT_INFO (no 0xa5 prefix: the handshake is not done yet) */
std::vector<uint8_t> dvbapiClientInfo(const std::string &name, uint16_t protocol = 3);
/** 0xa5 + message id + payload */
std::vector<uint8_t> dvbapiFrame(uint32_t msgid, const std::vector<uint8_t> &payload);

/** a message from the softcam (after the 0xa5 + msgid + opcode header) */
struct DvbapiMessage {
	uint32_t msgid = 0, opcode = 0;
	// SERVER_INFO
	uint16_t protocol = 0;
	std::string name;
	// ECM_INFO
	uint16_t sid = 0, caid = 0, pid = 0;
	uint32_t provider = 0, ecmTimeMs = 0;
	std::string cardsystem, reader, from, protocolName;
	uint8_t hops = 0;
	// everything else: the payload after the opcode, as sent
	std::vector<uint8_t> payload;
};
/** parses one message from the front of `buf`: >0 bytes used, 0 = not
 *  complete yet, -1 = unknown or malformed (the stream cannot be resynced) */
int parseDvbapiMessage(const uint8_t *buf, size_t len, DvbapiMessage &out);

/** OSCam's /tmp/ecm.info ("key: value" lines; cw0/cw1 are left out) */
std::map<std::string, std::string> parseEcmInfo(const std::string &text);

} // namespace dvb
} // namespace evo
