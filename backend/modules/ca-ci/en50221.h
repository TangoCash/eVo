// EN 50221 (DVB Common Interface) session and application layer for one CI
// slot: resource manager, application information, CA support, date-time
// and MMI, the way enigma2 / libstb-hal (libdvbci, common/ca_ci.cpp) do it.
//
// On the ARM boxes (hd51 …) the kernel driver of /dev/ciN does the link and
// the transport layer: one read() is one SPDU from the module, one write()
// one SPDU to it — libstb-hal (HAVE_ARM_HARDWARE) hands what it reads to
// eDVBCISession::receiveData and writes the SPDUs sendSPDU builds, without
// any T_DATA/T_SB framing. This class does the same, so receive() and
// write carry bare SPDUs.
//
// CI+ (setCiPlus, ciplus.h) is offered when the host's certificates are
// there: content control, host control (a module's wish to tune is not
// followed) and the later application information. The CAM upgrade is
// offered and refused when opened, the operator profile is left out: a HD+
// module takes a box without the upgrade for one not fit for CI+. Without
// certificates a CI+ module runs as a plain CI module or refuses to
// descramble.
//
// Single-threaded: the owner calls receive/poll and the public calls from
// one thread (or under its own mutex); write/changed/log are called back
// synchronously from inside those calls.
#pragma once

#include "ciplus.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace evo {
namespace ci {

struct MmiMenu {           // menu (list=false) or list (list=true)
	bool list = false;
	std::string title, subtitle, bottom;
	std::vector<std::string> items;
};

struct MmiEnquiry {
	std::string text;
	bool blind = false;     // hide input (PIN)
	int length = 0;         // expected answer length, 0 = any
};

// DVB text (first byte < 0x20 selects the table) to UTF-8; Latin-1 when
// there is no selector. Exposed for the tests.
std::string dvbTextToUtf8(const uint8_t *p, size_t len);

// ASN.1 length field as EN 50221 uses it: bytes written / read, 0 on error
size_t buildLength(uint8_t *out, size_t len);
size_t parseLength(const uint8_t *p, size_t avail, size_t &len);

class Stack {
public:
	// set by the owner before use
	std::function<void(const std::vector<uint8_t> &)> write; // one SPDU to the device (as libstb-hal writes it on ARM boxes)
	std::function<void()> changed;                           // ready/name/caids/mmi changed (called from receive/poll)
	std::function<void(const std::string &)> log;            // optional, info text

	std::function<void(const CiPlusKey &)> streamKey;        // CI+: a new key for the box's descrambler
	std::function<void(int emi)> usageRules;                 // CI+: ContentControl::usage

	/** offer CI+ with these certificates, while they are complete */
	void setCiPlus(const CiPlusFiles &files) { plus_ = files; }

	void reset();                                   // CAM inserted or slot reset: forget the sessions and what the CAM said
	void receive(const uint8_t *data, size_t len);  // what one read() from /dev/ciN returned (one SPDU)
	void poll();                                    // every ~100 ms: timers (date-time interval)

	bool ready() const;                     // application info and CA support answered
	std::string name() const;               // application info menu string (CAM name)
	std::vector<uint16_t> caids() const;    // from CA_INFO

	// a complete ca_pmt APDU (9F 80 32 + length + body), sent over the CA
	// support session; kept (also across reset()) and sent again whenever CA
	// support becomes ready. An empty vector forgets the kept one.
	void sendCaPmt(const std::vector<uint8_t> &apdu);
	void enterMenu();                       // application info: enter_menu
	void answerMenu(int choice);            // menu_answ: 0 = back/cancel, 1..n = item
	void answerEnquiry(const std::string &text, bool cancel); // answ
	void closeMmi();                        // close_mmi (immediate)

	enum class Mmi { None, Menu, Enquiry };
	Mmi mmi() const;
	MmiMenu menu() const;
	MmiEnquiry enquiry() const;
	void setTime(int64_t utc, int utcOffsetMinutes); // for the date-time resource; default: time(nullptr) and 0

private:
	enum class Res { None, ResMgr, AppInfo, CaSupport, DateTime, Mmi, HostControl, ContentControl };
	enum class RmState { Started, FirstEnquiry, ProfileChange, Final };

	struct Session {
		Res res = Res::None;
		uint32_t id = 0;     // resource identifier the module opened
		RmState rm = RmState::Started;
		int dtInterval = 0;  // date-time: seconds between replies, 0 = once
		std::chrono::steady_clock::time_point dtNext;
	};

	static constexpr int kSessions = 32;

	void info(const std::string &s);
	void sendSpdu(uint8_t tag, const uint8_t *data, size_t len, uint16_t nb, const uint8_t *apdu = nullptr, size_t alen = 0);
	void sendApdu(uint16_t nb, uint32_t tag, const uint8_t *data = nullptr, size_t len = 0);
	uint16_t sessionOf(Res r) const;
	void openSession(const uint8_t *rid);
	void closeSession(uint16_t nb);
	void started(uint16_t nb);
	void apdu(uint16_t nb, uint32_t tag, const uint8_t *d, size_t len);
	void rmApdu(uint16_t nb, uint32_t tag);
	void mmiApdu(uint32_t tag, const uint8_t *d, size_t len);
	void sendDateTime(uint16_t nb);
	void sendPendingCaPmt();
	bool checkReady();
	void notify();

	std::array<Session, kSessions> sessions_{};
	bool appInfo_ = false, caInfo_ = false, ready_ = false;
	std::string name_;
	std::vector<uint16_t> caids_;
	std::vector<uint8_t> caPmt_;
	Mmi mmi_ = Mmi::None;
	MmiMenu menu_;
	MmiEnquiry enquiry_;
	CiPlusFiles plus_{"", "", "", ""};
	std::unique_ptr<ContentControl> cc_; // while its session is open
	bool timeSet_ = false;
	int64_t utc_ = 0;
	int offset_ = 0;
	std::chrono::steady_clock::time_point utcAt_;
};

} // namespace ci
} // namespace evo
