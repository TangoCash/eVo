// The cec module: HDMI-CEC with the television (and an AV receiver) over the
// kernel's CEC framework, /dev/cec0 (linux/cec.h), or, where the box has
// none (HiSilicon hd6x), its driver's /dev/hdmi_cec. Taken from libstb-hal's
// libarmbox/hdmi_cec.cpp (TangoCash, both paths) and adapted:
//
// - the box claims a playback address, named "evo" (osd name)
// - box on (event standby off): the television on and to the box's input
//   (Image View On, Active Source) — setting tvOn
// - box to standby: the television to standby, unless it shows another
//   source — setting tvOff
// - the television off (Standby from it), or switched to the box's input /
//   its power key while the box sleeps: the box follows (event
//   standby-request for the system module) — setting followTv
// - the television's remote keys (User Control Pressed / Released) are
//   written into the remote's input device as key presses, held keys with
//   auto-repeat, as the webif module does
// - volume: POST /api/cec/volume/{up,down,mute} sends the keys to the
//   television or the AV receiver (setting volume: box | tv | amp; the
//   interface sends its volume keys there when it is not "box")
//
// GET /api/cec (state), GET|PUT /api/settings/cec, POST /api/cec/tv/{on,standby}.
// Event "cec" on a change of the settings. Without either device it does not
// start.
//
// /dev/hdmi_cec (as enigma2 and libstb-hal drive it, also Vu+): the driver
// claims the logical address itself; ioctl 1 reads it with the physical one,
// ioctl 0 drops queued messages; a message is written and read as {address,
// length, data} (address: the destination when written, the initiator when
// read, data[0] the opcode); POLLPRI: the address changed.
#include "module.h"
#include "evo/services/volumekeys.h"

/* always the copy beside this file (libstb-hal's libarmbox), not the
 * toolchain's linux/cec.h: older kernel headers (hd6x: 4.4) have none,
 * others an older one; the same include guard as the kernel's */
#include "linux-uapi-cec.h"
#include <linux/input.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>

namespace {

using evo::Request;
using evo::Response;

const char *kCecDevice = "/dev/cec0";
const char *kHdmiCecDevice = "/dev/hdmi_cec";

/* /dev/hdmi_cec's message and address (libstb-hal's cec_message_fb and
 * addressinfo, enigma2's eHdmiCEC) */
struct HdmiCecMsg {
	uint8_t address;
	uint8_t length;
	uint8_t data[256];
} __attribute__((packed));
struct HdmiCecAddress {
	uint8_t logical;
	uint8_t physical[2];
	uint8_t type;
};
enum : unsigned long { HDMI_CEC_FLUSH = 0, HDMI_CEC_GET_ADDRESS = 1 };
/* user control codes (CEC 1.4 table 27): our own names, linux-uapi-cec.h
 * has only some of them */
enum Ui : uint8_t {
	UI_SELECT = 0x00, UI_UP = 0x01, UI_DOWN = 0x02, UI_LEFT = 0x03, UI_RIGHT = 0x04,
	UI_ROOT_MENU = 0x09, UI_SETUP_MENU = 0x0a, UI_CONTENTS_MENU = 0x0b, UI_FAVORITE_MENU = 0x0c, UI_EXIT = 0x0d,
	UI_NUMBER_0 = 0x20, UI_NUMBER_1 = 0x21, UI_NUMBER_9 = 0x29,
	UI_CHANNEL_UP = 0x30, UI_CHANNEL_DOWN = 0x31, UI_DISPLAY_INFORMATION = 0x35,
	UI_POWER = 0x40, UI_VOLUME_UP = 0x41, UI_VOLUME_DOWN = 0x42, UI_MUTE = 0x43,
	UI_PLAY = 0x44, UI_STOP = 0x45, UI_PAUSE = 0x46, UI_RECORD = 0x47, UI_REWIND = 0x48, UI_FAST_FORWARD = 0x49,
	UI_EPG = 0x53,
	UI_PLAY_FUNCTION = 0x60, UI_PAUSE_PLAY_FUNCTION = 0x61, UI_RECORD_FUNCTION = 0x62, UI_STOP_FUNCTION = 0x64,
	UI_POWER_TOGGLE_FUNCTION = 0x6b, UI_POWER_ON_FUNCTION = 0x6d,
	UI_F1_BLUE = 0x71, UI_F2_RED = 0x72, UI_F3_GREEN = 0x73, UI_F4_YELLOW = 0x74,
};

const uint8_t kTv = CEC_LOG_ADDR_TV;              // 0
const uint8_t kAudio = CEC_LOG_ADDR_AUDIOSYSTEM;  // 5

/* CEC user control codes (CEC 1.4 table 27) → linux/input.h, as evo's
 * interface maps them (ui/src/nav/remote.ts) */
int keyOf(uint8_t c)
{
	if (c >= UI_NUMBER_0 && c <= UI_NUMBER_9)
		return c == UI_NUMBER_0 ? KEY_0 : KEY_1 + (c - UI_NUMBER_1);
	switch (c) {
	case UI_SELECT: return KEY_OK;
	case UI_UP: return KEY_UP;
	case UI_DOWN: return KEY_DOWN;
	case UI_LEFT: return KEY_LEFT;
	case UI_RIGHT: return KEY_RIGHT;
	case UI_ROOT_MENU:
	case UI_SETUP_MENU:
	case UI_CONTENTS_MENU: return KEY_MENU;
	case UI_FAVORITE_MENU: return KEY_FAVORITES;
	case UI_EXIT: return KEY_EXIT; // "exit" on most televisions
	case UI_CHANNEL_UP: return KEY_CHANNELUP;
	case UI_CHANNEL_DOWN: return KEY_CHANNELDOWN;
	case UI_DISPLAY_INFORMATION: return KEY_INFO;
	case UI_EPG: return KEY_EPG;
	case UI_PLAY:
	case UI_PAUSE:
	case UI_PLAY_FUNCTION:
	case UI_PAUSE_PLAY_FUNCTION: return KEY_PLAYPAUSE; // one key on the boxes
	case UI_STOP:
	case UI_STOP_FUNCTION: return KEY_STOP;
	case UI_RECORD:
	case UI_RECORD_FUNCTION: return KEY_RECORD;
	case UI_REWIND: return KEY_REWIND;
	case UI_FAST_FORWARD: return KEY_FASTFORWARD;
	case UI_F1_BLUE: return KEY_BLUE;
	case UI_F2_RED: return KEY_RED;
	case UI_F3_GREEN: return KEY_GREEN;
	case UI_F4_YELLOW: return KEY_YELLOW;
	case UI_POWER:
	case UI_POWER_TOGGLE_FUNCTION:
	case UI_POWER_ON_FUNCTION: return KEY_POWER;
	default: return 0;
	}
}

std::string addrText(uint16_t pa)
{
	if (pa == CEC_PHYS_ADDR_INVALID)
		return "";
	char b[16];
	snprintf(b, sizeof b, "%x.%x.%x.%x", pa >> 12, (pa >> 8) & 15, (pa >> 4) & 15, pa & 15);
	return b;
}

class CecModule : public evo::Module, public evo::services::VolumeKeys {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "cec";
		i.title = "HDMI-CEC";
		i.version = "0.1";
		i.uses = {"system"};
		i.features = {"cec"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		// blocking while the address is claimed, then non-blocking: a
		// transmit only queues, its result comes back through CEC_RECEIVE
		fd_ = open(kCecDevice, O_RDWR | O_CLOEXEC);
		if (fd_ < 0) {
			// the driver's own device (HiSilicon hd6x)
			fd_ = open(kHdmiCecDevice, O_RDWR | O_NONBLOCK | O_CLOEXEC);
			if (fd_ < 0) {
				ctx.log().info(std::string(kCecDevice) + " und " + kHdmiCecDevice + " fehlen: kein HDMI-CEC");
				return false;
			}
			hdmiCec_ = true;
			ioctl(fd_, HDMI_CEC_FLUSH); // old messages
		}
		ctx.log().info(std::string("HDMI-CEC über ") + device());
		settings_ = ctx.settings().load();
		if (!hdmiCec_) {
			uint32_t mode = CEC_MODE_INITIATOR | CEC_MODE_FOLLOWER;
			if (ioctl(fd_, CEC_S_MODE, &mode) < 0)
				ctx.log().warn(std::string("CEC_S_MODE: ") + strerror(errno));
		}
		claim(enabled());
		if (!hdmiCec_) {
			int fl = fcntl(fd_, F_GETFL);
			fcntl(fd_, F_SETFL, fl | O_NONBLOCK);
		}

		standbyToken_ = ctx.events().subscribe("standby", [this](const Json::Value &e) { boxStandby(e.get("on", false).asBool()); });
		routes(ctx.http());
		ctx.services().provide<evo::services::VolumeKeys>("volume-keys", this);

		running_ = true;
		thread_ = std::thread([this] { run(); });
		// the player module started before: its level again
		ctx.events().publish("cec", settingsJson());
		// evod starts with the box on: the television on and to the box
		if (enabled() && setting("tvOn"))
			wakeTv();
		return true;
	}

	bool external() override { return enabled() && volumeTarget() != "box"; }

	void stop() override
	{
		running_ = false;
		if (thread_.joinable())
			thread_.join();
		if (ctx_)
			ctx_->events().unsubscribe(standbyToken_);
		if (fd_ >= 0)
			close(fd_);
		fd_ = -1;
	}

private:
	/* ------------------------------------------------------- settings */

	bool setting(const char *k)
	{
		std::lock_guard<std::mutex> l(m_);
		return settings_.get(k, true).asBool();
	}
	bool enabled() { return setting("enabled"); }
	std::string volumeTarget()
	{
		std::lock_guard<std::mutex> l(m_);
		return settings_.get("volume", "box").asString();
	}

	Json::Value settingsJson()
	{
		std::lock_guard<std::mutex> l(m_);
		Json::Value j;
		for (const char *k : {"enabled", "tvOn", "tvOff", "followTv"})
			j[k] = settings_.get(k, true).asBool();
		j["volume"] = settings_.get("volume", "box").asString();
		return j;
	}

	/* ------------------------------------------------------- the bus */

	const char *device() const { return hdmiCec_ ? kHdmiCecDevice : kCecDevice; }

	/** the logical address: a playback device named evo, or none (off);
	 *  /dev/hdmi_cec's driver claims its own, it is only read */
	void claim(bool on)
	{
		if (hdmiCec_) {
			readAddress();
			return;
		}
		struct cec_log_addrs la;
		memset(&la, 0, sizeof la);
		if (ioctl(fd_, CEC_ADAP_S_LOG_ADDRS, &la) < 0) // release the old one first
			ctx_->log().warn(std::string("CEC_ADAP_S_LOG_ADDRS: ") + strerror(errno));
		if (!on)
			return;
		memset(&la, 0, sizeof la);
		la.cec_version = CEC_OP_CEC_VERSION_1_4;
		la.vendor_id = CEC_VENDOR_ID_NONE;
		strncpy(la.osd_name, "evo", sizeof la.osd_name - 1);
		la.num_log_addrs = 1;
		la.log_addr_type[0] = CEC_LOG_ADDR_TYPE_PLAYBACK;
		la.primary_device_type[0] = CEC_OP_PRIM_DEVTYPE_PLAYBACK;
		la.all_device_types[0] = CEC_OP_ALL_DEVTYPE_PLAYBACK;
		if (ioctl(fd_, CEC_ADAP_S_LOG_ADDRS, &la) < 0)
			ctx_->log().warn(std::string("CEC: keine logische Adresse: ") + strerror(errno));
		readAddress();
	}

	void readAddress()
	{
		uint16_t pa = CEC_PHYS_ADDR_INVALID;
		uint8_t logical = CEC_LOG_ADDR_INVALID;
		if (hdmiCec_) {
			struct HdmiCecAddress a;
			memset(&a, 0, sizeof a);
			if (ioctl(fd_, HDMI_CEC_GET_ADDRESS, &a) >= 0) {
				pa = (uint16_t)(a.physical[0] << 8 | a.physical[1]);
				// 0.0.0.0 is the television itself, never the box (libstb-hal)
				if (pa == 0)
					pa = CEC_PHYS_ADDR_INVALID;
				logical = a.logical;
			}
		} else {
			ioctl(fd_, CEC_ADAP_G_PHYS_ADDR, &pa);
			struct cec_log_addrs la;
			memset(&la, 0, sizeof la);
			ioctl(fd_, CEC_ADAP_G_LOG_ADDRS, &la);
			logical = la.num_log_addrs ? la.log_addr[0] : CEC_LOG_ADDR_INVALID;
		}
		std::lock_guard<std::mutex> l(m_);
		if (pa != phys_)
			ctx_->log().info("CEC: physische Adresse " + (addrText(pa).empty() ? std::string("keine") : addrText(pa)));
		phys_ = pa;
		logical_ = logical;
	}

	bool send(uint8_t to, std::initializer_list<uint8_t> data)
	{
		uint8_t from;
		{
			std::lock_guard<std::mutex> l(m_);
			from = logical_;
		}
		if (fd_ < 0)
			return false;
		if (hdmiCec_) {
			// the driver adds the initiator
			struct HdmiCecMsg m;
			memset(&m, 0, sizeof m);
			m.address = to & 15;
			for (uint8_t b : data)
				if (m.length < CEC_MAX_MSG_SIZE - 1)
					m.data[m.length++] = b;
			if (write(fd_, &m, 2 + m.length) != (ssize_t)(2 + m.length)) {
				ctx_->log().debug("CEC: Senden an " + std::to_string(to) + " gescheitert: " + strerror(errno));
				return false;
			}
			return true;
		}
		if (from == CEC_LOG_ADDR_INVALID)
			return false;
		struct cec_msg msg;
		memset(&msg, 0, sizeof msg);
		msg.msg[0] = (uint8_t)(from << 4 | (to & 15));
		size_t n = 1;
		for (uint8_t b : data)
			if (n < CEC_MAX_MSG_SIZE)
				msg.msg[n++] = b;
		msg.len = (uint32_t)n;
		if (ioctl(fd_, CEC_TRANSMIT, &msg) < 0) {
			ctx_->log().debug("CEC: Senden an " + std::to_string(to) + " gescheitert: " + strerror(errno));
			return false;
		}
		return true;
	}

	uint16_t phys()
	{
		std::lock_guard<std::mutex> l(m_);
		return phys_;
	}

	void activeSource()
	{
		uint16_t pa = phys();
		if (pa == CEC_PHYS_ADDR_INVALID)
			return;
		send(CEC_LOG_ADDR_BROADCAST, {CEC_MSG_ACTIVE_SOURCE, (uint8_t)(pa >> 8), (uint8_t)pa});
		std::lock_guard<std::mutex> l(m_);
		active_ = true;
		otherSource_ = false;
	}

	void wakeTv()
	{
		readAddress();
		send(kTv, {CEC_MSG_IMAGE_VIEW_ON});
		activeSource();
		send(kTv, {CEC_MSG_GIVE_DEVICE_POWER_STATUS});
		ctx_->log().info("CEC: Fernseher an, Eingang der Box");
	}

	void sleepTv()
	{
		bool other;
		{
			std::lock_guard<std::mutex> l(m_);
			other = otherSource_;
			active_ = false;
		}
		if (other) {
			ctx_->log().info("CEC: der Fernseher zeigt eine andere Quelle, bleibt an");
			return;
		}
		send(kTv, {CEC_MSG_STANDBY});
		ctx_->log().info("CEC: Fernseher aus");
	}

	/* the box's standby (event standby) */
	void boxStandby(bool on)
	{
		{
			std::lock_guard<std::mutex> l(m_);
			if (standby_ == on)
				return;
			standby_ = on;
		}
		if (!enabled())
			return;
		if (on && setting("tvOff"))
			sleepTv();
		else if (!on && setting("tvOn"))
			wakeTv();
	}

	/* the box should follow the television (system module) */
	void requestStandby(bool on, const char *why)
	{
		{
			std::lock_guard<std::mutex> l(m_);
			if (standby_ == on)
				return;
		}
		ctx_->log().info(std::string("CEC: ") + why + (on ? " – Box in Standby" : " – Box an"));
		Json::Value e;
		e["on"] = on;
		ctx_->events().publish("standby-request", e);
	}

	/* the television switched its input (active source, stream path,
	 * routing change): to the box wakes it (followTv) */
	void sourceChange(uint16_t path, const char *what)
	{
		uint16_t pa = phys();
		if (pa == CEC_PHYS_ADDR_INVALID)
			return;
		if (path == pa) {
			bool asleep;
			{
				std::lock_guard<std::mutex> l(m_);
				active_ = true;
				otherSource_ = false;
				asleep = standby_;
			}
			if (asleep && setting("followTv"))
				requestStandby(false, std::string(what).append(" zur Box").c_str());
			if (!asleep)
				activeSource();
		} else {
			std::lock_guard<std::mutex> l(m_);
			active_ = false;
			otherSource_ = true;
		}
	}

	/* ----------------------------------------------- the remote's keys */

	std::string inputDevice()
	{
		DIR *dir = opendir("/dev/input");
		std::string found;
		if (dir) {
			while (struct dirent *e = readdir(dir)) {
				if (strncmp(e->d_name, "event", 5) || !found.empty())
					continue;
				std::string p = std::string("/dev/input/") + e->d_name;
				int fd = open(p.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
				if (fd < 0)
					continue;
				char name[128] = "";
				ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
				close(fd);
				if (strcasestr(name, "remote"))
					found = p;
			}
			closedir(dir);
		}
		return found.empty() ? "/dev/input/event0" : found;
	}

	void key(int code, int value)
	{
		if (inputDev_.empty())
			inputDev_ = inputDevice();
		int fd = open(inputDev_.c_str(), O_WRONLY | O_CLOEXEC);
		if (fd < 0)
			return;
		struct input_event e[2];
		memset(e, 0, sizeof e);
		gettimeofday(&e[0].time, nullptr);
		e[1].time = e[0].time;
		e[0].type = EV_KEY;
		e[0].code = (uint16_t)code;
		e[0].value = value;
		e[1].type = EV_SYN;
		e[1].code = SYN_REPORT;
		if (write(fd, e, sizeof e) != (ssize_t)sizeof e)
			ctx_->log().debug(inputDev_ + ": " + strerror(errno));
		close(fd);
	}

	void keyPressed(uint8_t ui)
	{
		int code = keyOf(ui);
		if (code == KEY_POWER) {
			// the television's power key wakes the box, and does nothing while it is on
			bool asleep;
			{
				std::lock_guard<std::mutex> l(m_);
				asleep = standby_;
			}
			if (asleep && setting("followTv"))
				requestStandby(false, "Ein-Taste des Fernsehers");
			return;
		}
		if (!code)
			return;
		// held: the television repeats Pressed; the first is a press, the
		// others auto-repeat
		if (held_ == code)
			key(code, 2);
		else {
			keyReleased();
			key(code, 1);
			held_ = code;
		}
		heldAt_ = std::chrono::steady_clock::now();
	}

	void keyReleased()
	{
		if (held_)
			key(held_, 0);
		held_ = 0;
	}

	/* ------------------------------------------------------- receive */

	void run()
	{
		while (running_) {
			struct pollfd p = {fd_, POLLIN | POLLPRI, 0};
			int n = poll(&p, 1, 200);
			// a lost Released: CEC repeats Pressed at most every 450 ms
			if (held_ && std::chrono::steady_clock::now() - heldAt_ > std::chrono::milliseconds(600))
				keyReleased();
			if (n <= 0)
				continue;
			if (p.revents & POLLPRI)
				stateChange();
			if (p.revents & POLLIN)
				receive();
		}
		keyReleased();
	}

	void stateChange()
	{
		if (hdmiCec_) {
			readAddress();
			return;
		}
		for (int i = 0; i < 16; i++) {
			struct cec_event ev;
			memset(&ev, 0, sizeof ev);
			if (ioctl(fd_, CEC_DQEVENT, &ev) < 0)
				break;
			if (ev.event == CEC_EVENT_STATE_CHANGE)
				readAddress();
		}
	}

	void receive()
	{
		if (hdmiCec_) {
			struct HdmiCecMsg m;
			memset(&m, 0, sizeof m);
			if (read(fd_, &m, 2) != 2 || m.length < 1)
				return;
			if (read(fd_, m.data, m.length) != (ssize_t)m.length || !enabled())
				return;
			handle(m.address & 15, m.data[0], m.data + 1, m.length - 1u);
			return;
		}
		struct cec_msg msg;
		memset(&msg, 0, sizeof msg);
		if (ioctl(fd_, CEC_RECEIVE, &msg) < 0)
			return;
		if (msg.sequence && msg.tx_status) {
			// the result of one of our transmits
			if (!(msg.tx_status & CEC_TX_STATUS_OK))
				ctx_->log().debug("CEC: Opcode " + std::to_string(msg.len > 1 ? msg.msg[1] : 0) + " an " +
						  std::to_string(cec_msg_destination(&msg)) + " nicht bestätigt");
			return;
		}
		if (!(msg.rx_status & CEC_RX_STATUS_OK) || msg.len < 2 || !enabled())
			return;
		handle(cec_msg_initiator(&msg), msg.msg[1], msg.msg + 2, msg.len - 2);
	}

	/** a message from `from`: its opcode, the operands */
	void handle(uint8_t from, uint8_t op, const uint8_t *d, size_t len)
	{
		switch (op) {
		case CEC_MSG_GIVE_DEVICE_POWER_STATUS: {
			bool asleep;
			{
				std::lock_guard<std::mutex> l(m_);
				asleep = standby_;
			}
			send(from, {CEC_MSG_REPORT_POWER_STATUS, (uint8_t)(asleep ? CEC_OP_POWER_STATUS_STANDBY : CEC_OP_POWER_STATUS_ON)});
			break;
		}
		case CEC_MSG_REPORT_POWER_STATUS:
			if (from == kTv && len >= 1) {
				std::lock_guard<std::mutex> l(m_);
				tvPower_ = d[0] == CEC_OP_POWER_STATUS_ON || d[0] == CEC_OP_POWER_STATUS_TO_ON ? "on" : "standby";
			}
			break;
		case CEC_MSG_REQUEST_ACTIVE_SOURCE: {
			// only the source shown answers: the answer makes the
			// television switch to the box, so an awake box showing
			// nothing would take the input from another device, and an
			// asleep one claims no source (as libstb-hal's hdmi_cec
			// since "answer a request for the source only as the source
			// shown")
			bool answer;
			{
				std::lock_guard<std::mutex> l(m_);
				answer = !standby_ && active_;
			}
			if (answer)
				activeSource();
			break;
		}
		case CEC_MSG_ACTIVE_SOURCE:
		case CEC_MSG_SET_STREAM_PATH:
			if (len >= 2)
				sourceChange((uint16_t)(d[0] << 8 | d[1]), op == CEC_MSG_ACTIVE_SOURCE ? "Quelle" : "Eingang");
			break;
		case CEC_MSG_ROUTING_CHANGE:
			if (len >= 4)
				sourceChange((uint16_t)(d[2] << 8 | d[3]), "Umschaltung");
			break;
		case CEC_MSG_STANDBY:
			if (from == kTv) {
				{
					std::lock_guard<std::mutex> l(m_);
					tvPower_ = "standby";
				}
				if (setting("followTv"))
					requestStandby(true, "Fernseher aus");
			}
			break;
		case CEC_MSG_GIVE_DECK_STATUS:
			// asked by Samsung televisions; the box plays no tape
			send(from, {CEC_MSG_DECK_STATUS, CEC_OP_DECK_INFO_STOP});
			break;
		case CEC_MSG_USER_CONTROL_PRESSED:
			if (len >= 1)
				keyPressed(d[0]);
			break;
		case CEC_MSG_USER_CONTROL_RELEASED:
			keyReleased();
			break;
		case CEC_MSG_REPORT_AUDIO_STATUS:
			if (len >= 1) {
				std::lock_guard<std::mutex> l(m_);
				audio_ = d[0];
			}
			break;
		default:
			break;
		}
	}

	/* -------------------------------------------------------- routes */

	void routes(evo::Router &h)
	{
		h.add("GET", "/cec", [this](const Request &) {
			readAddress();
			Json::Value j;
			std::lock_guard<std::mutex> l(m_);
			j["enabled"] = settings_.get("enabled", true).asBool();
			j["device"] = device();
			j["physicalAddress"] = addrText(phys_);
			j["logicalAddress"] = logical_ == CEC_LOG_ADDR_INVALID ? Json::Value() : Json::Value(logical_);
			j["tv"] = tvPower_;
			j["activeSource"] = active_;
			if (audio_ != 0xff) {
				j["audio"]["volume"] = std::min(audio_ & 0x7f, 100); // 0x00–0x64
				j["audio"]["muted"] = (audio_ & 0x80) != 0;
			}
			return Response::json(j);
		});
		h.add("GET", "/settings/cec", [this](const Request &) { return Response::json(settingsJson()); });
		h.add("PUT", "/settings/cec", [this](const Request &r) {
			bool wasOn = enabled();
			{
				std::lock_guard<std::mutex> l(m_);
				for (const char *k : {"enabled", "tvOn", "tvOff", "followTv"})
					if (r.body.isMember(k) && r.body[k].isBool())
						settings_[k] = r.body[k];
				if (r.body.isMember("volume")) {
					std::string v = r.body["volume"].asString();
					if (v != "box" && v != "tv" && v != "amp")
						return Response::error(400, "bad-volume", "volume: box, tv oder amp");
					settings_["volume"] = v;
				}
				ctx_->settings().save(settings_);
			}
			if (enabled() != wasOn)
				claim(enabled());
			Json::Value j = settingsJson();
			ctx_->events().publish("cec", j);
			return Response::json(j);
		});
		h.add("POST", "/cec/tv/{action}", [this](const Request &r) {
			const std::string &a = r.params.at("action");
			if (!enabled())
				return Response::error(409, "cec-off", "HDMI-CEC ist ausgeschaltet");
			if (a == "on")
				wakeTv();
			else if (a == "standby")
				send(kTv, {CEC_MSG_STANDBY});
			else
				return Response::error(404, "unknown-action", "on oder standby");
			return Response::noContent();
		});
		h.add("POST", "/cec/volume/{action}", [this](const Request &r) {
			const std::string &a = r.params.at("action");
			uint8_t ui = a == "up" ? UI_VOLUME_UP : a == "down" ? UI_VOLUME_DOWN : a == "mute" ? UI_MUTE : 0;
			if (!ui)
				return Response::error(404, "unknown-action", "up, down oder mute");
			if (!enabled())
				return Response::error(409, "cec-off", "HDMI-CEC ist ausgeschaltet");
			uint8_t to = volumeTarget() == "amp" ? kAudio : kTv;
			send(to, {CEC_MSG_USER_CONTROL_PRESSED, ui});
			send(to, {CEC_MSG_USER_CONTROL_RELEASED});
			send(to, {CEC_MSG_GIVE_AUDIO_STATUS});
			return Response::noContent();
		});
	}

	evo::Context *ctx_ = nullptr;
	int fd_ = -1;
	bool hdmiCec_ = false; // /dev/hdmi_cec, not the kernel's CEC framework
	std::thread thread_;
	std::atomic<bool> running_{false};
	evo::Events::Token standbyToken_{};
	std::string inputDev_;
	int held_ = 0; // the television's key held, its thread only
	std::chrono::steady_clock::time_point heldAt_;

	std::mutex m_; // below
	Json::Value settings_;
	uint16_t phys_ = CEC_PHYS_ADDR_INVALID;
	uint8_t logical_ = CEC_LOG_ADDR_INVALID;
	bool standby_ = false, active_ = false, otherSource_ = false;
	std::string tvPower_ = "unknown";
	uint8_t audio_ = 0xff;
};

} // namespace

EVO_MODULE(CecModule)
