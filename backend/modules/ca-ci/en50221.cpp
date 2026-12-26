#include "en50221.h"

#include <algorithm>
#include <ctime>

namespace evo {
namespace ci {

namespace {

// resource identifiers (EN 50221 8.8, type 1 version 1 unless noted)
constexpr uint32_t kResMgr = 0x00010041;
constexpr uint32_t kAppInfo = 0x00020041;
constexpr uint32_t kCaSupport = 0x00030041;
constexpr uint32_t kDateTime = 0x00240041;
constexpr uint32_t kMmi = 0x00400041;

constexpr uint32_t kHostControl = 0x00200041;
constexpr uint32_t kContentControl = 0x008C1001;
constexpr uint32_t kCamUpgrade = 0x008E1001;

// what the profile reply offers: exactly the resources handled here, with
// CI+ (see the header) the CAM upgrade too
const std::vector<uint32_t> kOffered = {kResMgr, kAppInfo, kCaSupport, kDateTime, kMmi};
const std::vector<uint32_t> kOfferedPlus = {kResMgr, kAppInfo, 0x00020042, 0x00020043, 0x00020045, kCaSupport,
					    kHostControl, kDateTime, kMmi, kContentControl, kCamUpgrade};

// SPDU tags (EN 50221 7.2.7)
constexpr uint8_t kSessionNumber = 0x90;
constexpr uint8_t kOpenSessionRequest = 0x91;
constexpr uint8_t kOpenSessionResponse = 0x92;
constexpr uint8_t kCreateSessionResponse = 0x94;
constexpr uint8_t kCloseSessionRequest = 0x95;
constexpr uint8_t kCloseSessionResponse = 0x96;

// APDU tags
constexpr uint32_t kProfileEnq = 0x9F8010;
constexpr uint32_t kProfile = 0x9F8011;
constexpr uint32_t kProfileChange = 0x9F8012;
constexpr uint32_t kAppInfoEnq = 0x9F8020;
constexpr uint32_t kAppInfoReply = 0x9F8021;
constexpr uint32_t kEnterMenu = 0x9F8022;
constexpr uint32_t kCaInfoEnq = 0x9F8030;
constexpr uint32_t kCaInfo = 0x9F8031;
constexpr uint32_t kDateTimeEnq = 0x9F8440;
constexpr uint32_t kDateTimeReply = 0x9F8441;
constexpr uint32_t kCloseMmi = 0x9F8800;
constexpr uint32_t kDisplayControl = 0x9F8801;
constexpr uint32_t kDisplayReply = 0x9F8802;
constexpr uint32_t kEnq = 0x9F8807;
constexpr uint32_t kAnsw = 0x9F8808;
constexpr uint32_t kMenuLast = 0x9F8809;
constexpr uint32_t kMenuAnsw = 0x9F880B;
constexpr uint32_t kListLast = 0x9F880C;

uint32_t u24(const uint8_t *p)
{
	return (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
}

uint32_t u32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | u24(p + 1);
}

std::string hex(uint32_t v, int digits)
{
	static const char h[] = "0123456789abcdef";
	std::string s(digits, '0');
	for (int i = digits - 1; i >= 0; i--, v >>= 4)
		s[i] = h[v & 15];
	return s;
}

void putUtf8(std::string &s, uint32_t c)
{
	if (c < 0x80) {
		s += (char)c;
	} else if (c < 0x800) {
		s += (char)(0xC0 | c >> 6);
		s += (char)(0x80 | (c & 0x3F));
	} else if (c < 0x10000) {
		s += (char)(0xE0 | c >> 12);
		s += (char)(0x80 | (c >> 6 & 0x3F));
		s += (char)(0x80 | (c & 0x3F));
	} else {
		s += (char)(0xF0 | c >> 18);
		s += (char)(0x80 | (c >> 12 & 0x3F));
		s += (char)(0x80 | (c >> 6 & 0x3F));
		s += (char)(0x80 | (c & 0x3F));
	}
}

// one character of an ISO 8859 table; tables not known here are read as
// Latin-1, which keeps ASCII right and the rest at least printable
uint32_t iso8859(int table, uint8_t c)
{
	if (c < 0xA0)
		return c;
	if (table == 5) { // Cyrillic
		if (c == 0xA0 || c == 0xAD)
			return c;
		if (c == 0xF0)
			return 0x2116;
		if (c == 0xFD)
			return 0xA7;
		return c + 0x360;
	}
	if (table == 15) { // Latin-9: Latin-1 with eight characters swapped
		switch (c) {
		case 0xA4: return 0x20AC;
		case 0xA6: return 0x160;
		case 0xA8: return 0x161;
		case 0xB4: return 0x17D;
		case 0xB8: return 0x17E;
		case 0xBC: return 0x152;
		case 0xBD: return 0x153;
		case 0xBE: return 0x178;
		}
	}
	return c;
}

// DVB control codes (EN 300 468 annex A.1): 0x8A is a line break, the
// others (emphasis on/off …) carry no text
bool control(uint32_t c, std::string &s)
{
	if (c == 0x8A || c == 0xE08A) {
		s += '\n';
		return true;
	}
	return (c >= 0x80 && c <= 0x9F) || (c >= 0xE080 && c <= 0xE09F) || c == 0;
}

uint8_t bcd(int v)
{
	return (uint8_t)((v / 10) << 4 | v % 10);
}

} // namespace

std::string dvbTextToUtf8(const uint8_t *p, size_t len)
{
	std::string s;
	if (!len)
		return s;
	int table = 1; // no selector: Latin-1 (EN 300 468 says ISO 6937, CAMs send Latin-1)
	size_t i = 0;
	uint8_t sel = p[0];
	if (sel >= 0x01 && sel <= 0x0B) {
		table = sel + 4;
		i = 1;
	} else if (sel == 0x10) {
		if (len < 3)
			return s;
		table = p[1] << 8 | p[2];
		i = 3;
	} else if (sel == 0x11) { // UCS-2 / UTF-16, big endian
		for (i = 1; i + 1 < len; i += 2) {
			uint32_t c = (uint32_t)p[i] << 8 | p[i + 1];
			if (c >= 0xD800 && c < 0xDC00 && i + 3 < len) {
				uint32_t lo = (uint32_t)p[i + 2] << 8 | p[i + 3];
				if (lo >= 0xDC00 && lo < 0xE000) {
					c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
					i += 2;
				}
			}
			if (!control(c, s))
				putUtf8(s, c);
		}
		return s;
	} else if (sel == 0x15) { // already UTF-8
		for (i = 1; i < len; i++)
			if (p[i])
				s += (char)p[i];
		return s;
	} else if (sel < 0x20) {
		i = 1; // reserved or tables not handled (KSC 5601, GB 2312, Big5): skip the selector
	}
	for (; i < len; i++) {
		uint32_t c = iso8859(table, p[i]);
		if (!control(c, s))
			putUtf8(s, c);
	}
	return s;
}

size_t buildLength(uint8_t *out, size_t len)
{
	if (len < 0x80) {
		out[0] = (uint8_t)len;
		return 1;
	}
	if (len < 0x100) {
		out[0] = 0x81;
		out[1] = (uint8_t)len;
		return 2;
	}
	if (len < 0x10000) {
		out[0] = 0x82;
		out[1] = (uint8_t)(len >> 8);
		out[2] = (uint8_t)len;
		return 3;
	}
	out[0] = 0x83;
	out[1] = (uint8_t)(len >> 16);
	out[2] = (uint8_t)(len >> 8);
	out[3] = (uint8_t)len;
	return 4;
}

size_t parseLength(const uint8_t *p, size_t avail, size_t &len)
{
	len = 0;
	if (!avail)
		return 0;
	if (!(p[0] & 0x80)) {
		len = p[0];
		return 1;
	}
	size_t n = p[0] & 0x7F;
	if (!n || n > 4 || avail < n + 1)
		return 0;
	for (size_t i = 1; i <= n; i++)
		len = len << 8 | p[i];
	return n + 1;
}

// ---------------------------------------------------------------- Stack

void Stack::info(const std::string &s)
{
	if (log)
		log(s);
}

void Stack::notify()
{
	if (changed)
		changed();
}

void Stack::reset()
{
	// the kept ca_pmt and the time stay: they belong to the receiver, not to
	// the module, and a module put in while a channel runs needs the ca_pmt
	sessions_ = {};
	cc_.reset();
	appInfo_ = caInfo_ = ready_ = false;
	name_.clear();
	caids_.clear();
	mmi_ = Mmi::None;
	menu_ = MmiMenu();
	enquiry_ = MmiEnquiry();
}

void Stack::sendSpdu(uint8_t tag, const uint8_t *data, size_t len, uint16_t nb, const uint8_t *apdu, size_t alen)
{
	// the length field covers the SPDU body (data + session number); the
	// APDU of a session_number SPDU follows outside of it
	std::vector<uint8_t> v;
	v.reserve(len + alen + 8);
	uint8_t l[4];
	v.push_back(tag);
	v.insert(v.end(), l, l + buildLength(l, len + 2));
	if (len)
		v.insert(v.end(), data, data + len);
	v.push_back(nb >> 8);
	v.push_back(nb & 0xFF);
	if (alen)
		v.insert(v.end(), apdu, apdu + alen);
	if (write)
		write(v);
}

void Stack::sendApdu(uint16_t nb, uint32_t tag, const uint8_t *data, size_t len)
{
	std::vector<uint8_t> a = {(uint8_t)(tag >> 16), (uint8_t)(tag >> 8), (uint8_t)tag};
	uint8_t l[4];
	a.insert(a.end(), l, l + buildLength(l, len));
	if (len)
		a.insert(a.end(), data, data + len);
	sendSpdu(kSessionNumber, nullptr, 0, nb, a.data(), a.size());
}

uint16_t Stack::sessionOf(Res r) const
{
	for (int i = 0; i < kSessions; i++)
		if (sessions_[i].res == r)
			return (uint16_t)(i + 1);
	return 0;
}

void Stack::receive(const uint8_t *data, size_t len)
{
	if (len < 2)
		return;
	uint8_t tag = data[0];
	size_t hlen;
	size_t ll = parseLength(data + 1, len - 1, hlen);
	if (!ll || hlen > len - 1 - ll) { // not a sum: hlen may be 0xffffffff, size_t has 32 bits
		info("CI: SPDU " + hex(tag, 2) + " mit ungültiger Länge");
		return;
	}
	const uint8_t *body = data + 1 + ll;

	if (tag == kOpenSessionRequest) {
		if (hlen >= 4)
			openSession(body);
		return;
	}

	// all other SPDUs end their body with the session number
	if (hlen < 2)
		return;
	uint16_t nb = (uint16_t)(body[hlen - 2] << 8 | body[hlen - 1]);
	if (!nb || nb > kSessions || sessions_[nb - 1].res == Res::None) {
		info("CI: SPDU " + hex(tag, 2) + " für unbekannte Sitzung " + std::to_string(nb));
		return;
	}
	switch (tag) {
	case kSessionNumber:
		break;
	case kCloseSessionRequest:
		closeSession(nb);
		return;
	case kCreateSessionResponse: // the host never creates sessions
	default:
		info("CI: SPDU " + hex(tag, 2) + " nicht behandelt");
		return;
	}

	// the APDUs of the session_number SPDU
	const uint8_t *p = body + hlen;
	size_t left = len - (1 + ll + hlen);
	while (left >= 4 && sessions_[nb - 1].res != Res::None) {
		uint32_t at = u24(p);
		size_t alen;
		size_t l = parseLength(p + 3, left - 3, alen);
		if (!l)
			break;
		p += 3 + l;
		left -= 3 + l;
		// enigma2's MagicAPDULength work-around: some modules give a length
		// one or two bytes short of what they send
		if (left > alen && left - alen < 3)
			alen = left;
		if (alen > left) {
			info("CI: APDU " + hex(at, 6) + " abgeschnitten");
			alen = left;
		}
		apdu(nb, at, p, alen);
		p += alen;
		left -= alen;
	}
	if (left)
		info("CI: " + std::to_string(left) + " Byte Rest im SPDU");
}

void Stack::openSession(const uint8_t *rid)
{
	uint32_t id = u32(rid);
	Res r = Res::None;
	switch (id) {
	case kResMgr:
		r = Res::ResMgr;
		break;
	case kAppInfo:
	case 0x00020042: // later versions of application information: the
	case 0x00020043: // module may open them although only version 1 is
	case 0x00020045: // offered; libstb-hal accepts them the same way
		r = Res::AppInfo;
		break;
	case kCaSupport:
		r = Res::CaSupport;
		break;
	case kDateTime:
		r = Res::DateTime;
		break;
	case kMmi:
		r = Res::Mmi;
		break;
	case kHostControl:
		if (plus_.complete())
			r = Res::HostControl;
		break;
	case kContentControl:
		if (plus_.complete() && !cc_)
			r = Res::ContentControl;
		break;
	default:
		break;
	}

	uint8_t status = 0xF0; // resource does not exist
	uint16_t nb = 0;
	if (r != Res::None) {
		for (int i = 0; i < kSessions; i++)
			if (sessions_[i].res == Res::None) {
				nb = (uint16_t)(i + 1);
				break;
			}
		status = nb ? 0x00 : 0xF3; // 0xF3 as libstb-hal does when all are taken
	}
	info("CI: Sitzung für Ressource " + hex(id, 8) + (nb ? " → " + std::to_string(nb) : " abgelehnt"));

	uint8_t d[5] = {status, rid[0], rid[1], rid[2], rid[3]};
	sendSpdu(kOpenSessionResponse, d, sizeof d, nb);
	if (!nb)
		return;
	Session &s = sessions_[nb - 1];
	s = Session();
	s.res = r;
	s.id = id;
	started(nb);
}

void Stack::started(uint16_t nb)
{
	Session &s = sessions_[nb - 1];
	switch (s.res) {
	case Res::ResMgr:
		sendApdu(nb, kProfileEnq);
		s.rm = RmState::FirstEnquiry;
		break;
	case Res::AppInfo:
		sendApdu(nb, kAppInfoEnq);
		break;
	case Res::CaSupport:
		sendApdu(nb, kCaInfoEnq);
		break;
	case Res::ContentControl:
		cc_ = std::make_unique<ContentControl>(plus_);
		cc_->send = [this, nb](uint32_t tag, const std::vector<uint8_t> &b) { sendApdu(nb, tag, b.data(), b.size()); };
		cc_->key = [this](const CiPlusKey &k) {
			if (streamKey)
				streamKey(k);
		};
		cc_->usage = [this](int emi) {
			if (usageRules)
				usageRules(emi);
		};
		cc_->log = [this](const std::string &m) { info(m); };
		break;
	case Res::HostControl:
		sendApdu(nb, kAppInfoEnq); // as libstb-hal; what the module asks for is ignored
		break;
	default: // date-time and MMI wait for the module
		break;
	}
}

void Stack::closeSession(uint16_t nb)
{
	uint8_t ok = 0x00;
	sendSpdu(kCloseSessionResponse, &ok, 1, nb);
	Res r = sessions_[nb - 1].res;
	sessions_[nb - 1] = Session();
	info("CI: Sitzung " + std::to_string(nb) + " geschlossen");
	bool c = false;
	if (r == Res::ContentControl)
		cc_.reset();
	if (r == Res::AppInfo && !sessionOf(Res::AppInfo))
		appInfo_ = false;
	if (r == Res::CaSupport && !sessionOf(Res::CaSupport))
		caInfo_ = false;
	if (r == Res::Mmi && mmi_ != Mmi::None) {
		mmi_ = Mmi::None;
		c = true;
	}
	if (checkReady() || c)
		notify();
}

bool Stack::checkReady()
{
	bool r = appInfo_ && caInfo_ && sessionOf(Res::AppInfo) && sessionOf(Res::CaSupport);
	if (r == ready_)
		return false;
	ready_ = r;
	if (r) {
		info("CI: Modul bereit (" + name_ + ")");
		sendPendingCaPmt();
	}
	return true;
}

void Stack::sendPendingCaPmt()
{
	uint16_t nb = sessionOf(Res::CaSupport);
	if (nb && !caPmt_.empty())
		sendSpdu(kSessionNumber, nullptr, 0, nb, caPmt_.data(), caPmt_.size());
}

void Stack::apdu(uint16_t nb, uint32_t tag, const uint8_t *d, size_t len)
{
	switch (sessions_[nb - 1].res) {
	case Res::ResMgr:
		rmApdu(nb, tag);
		break;
	case Res::AppInfo:
		if (tag == kAppInfoReply && len >= 6) {
			// type, manufacturer, manufacturer code, menu string
			size_t dl = std::min<size_t>(d[5], len - 6);
			name_ = dvbTextToUtf8(d + 6, dl);
			appInfo_ = true;
			info("CI: Modul \"" + name_ + "\"");
			checkReady();
			notify();
		}
		break;
	case Res::CaSupport:
		if (tag == kCaInfo) {
			std::vector<uint16_t> ids;
			for (size_t i = 0; i + 1 < len; i += 2)
				ids.push_back((uint16_t)(d[i] << 8 | d[i + 1]));
			// from libstb-hal's CA manager: these modules announce one
			// CA system id but descramble the related ones as well
			for (uint16_t id : std::vector<uint16_t>(ids)) {
				if (id == 0x1830) {
					ids.push_back(0x186A);
					ids.push_back(0x186D);
				} else if (id == 0x0648) {
					ids.push_back(0x0650);
				}
			}
			std::sort(ids.begin(), ids.end());
			ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
			caids_ = ids;
			caInfo_ = true;
			std::string l;
			for (uint16_t id : caids_)
				l += " " + hex(id, 4);
			info("CI: CAIDs" + l);
			checkReady();
			notify();
		}
		break;
	case Res::DateTime:
		if (tag == kDateTimeEnq) {
			Session &s = sessions_[nb - 1];
			s.dtInterval = len ? d[0] : 0;
			sendDateTime(nb);
			s.dtNext = std::chrono::steady_clock::now() + std::chrono::seconds(s.dtInterval);
		}
		break;
	case Res::Mmi:
		mmiApdu(tag, d, len);
		break;
	case Res::ContentControl:
		cc_->apdu(tag, d, len);
		break;
	default:
		break;
	}
}

void Stack::rmApdu(uint16_t nb, uint32_t tag)
{
	Session &s = sessions_[nb - 1];
	if (tag == kProfileEnq) {
		std::vector<uint8_t> d;
		for (uint32_t r : plus_.complete() ? kOfferedPlus : kOffered)
			for (int s = 24; s >= 0; s -= 8)
				d.push_back((uint8_t)(r >> s));
		sendApdu(nb, kProfile, d.data(), d.size());
		s.rm = RmState::Final;
	} else if (tag == kProfile) {
		// the module's answer to our first enquiry: tell it our profile
		// changed, it then asks for it (enigma2's resource manager dance)
		if (s.rm == RmState::FirstEnquiry) {
			sendApdu(nb, kProfileChange);
			s.rm = RmState::ProfileChange;
		} else {
			s.rm = RmState::Final;
		}
	}
}

void Stack::mmiApdu(uint32_t tag, const uint8_t *d, size_t len)
{
	switch (tag) {
	case kCloseMmi:
		// libstb-hal confirms with a close_mmi of its own
		closeMmi();
		notify();
		break;
	case kDisplayControl: {
		// set_mmi_mode: acknowledge high level MMI, whatever was asked
		uint8_t r[2] = {0x01, 0x01};
		uint16_t nb = sessionOf(Res::Mmi);
		if (nb)
			sendApdu(nb, kDisplayReply, r, 2);
		break;
	}
	case kEnq:
		if (len >= 2) {
			enquiry_ = MmiEnquiry();
			enquiry_.blind = d[0] & 1;
			enquiry_.length = d[1] == 0xFF ? 0 : d[1];
			enquiry_.text = dvbTextToUtf8(d + 2, len - 2);
			mmi_ = Mmi::Enquiry;
			notify();
		}
		break;
	case kMenuLast:
	case kListLast: {
		if (len < 1)
			break;
		// choice_nb (0xFF: not given), then text objects: title, subtitle,
		// bottom and the items; take what is there
		MmiMenu m;
		m.list = tag == kListLast;
		size_t i = 1;
		int pos = 0;
		while (i + 4 <= len) {
			size_t tl;
			size_t l = parseLength(d + i + 3, len - i - 3, tl);
			if (!l)
				break;
			i += 3 + l;
			if (tl > len - i)
				tl = len - i;
			std::string t = dvbTextToUtf8(d + i, tl);
			i += tl;
			switch (pos++) {
			case 0: m.title = t; break;
			case 1: m.subtitle = t; break;
			case 2: m.bottom = t; break;
			default: m.items.push_back(t); break;
			}
		}
		menu_ = m;
		mmi_ = Mmi::Menu;
		notify();
		break;
	}
	default:
		info("CI: MMI-APDU " + hex(tag, 6) + " nicht behandelt");
		break;
	}
}

void Stack::sendDateTime(uint16_t nb)
{
	int64_t utc;
	int off = 0;
	if (timeSet_) {
		utc = utc_ + std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - utcAt_).count();
		off = offset_;
	} else {
		utc = (int64_t)time(nullptr);
	}
	int64_t days = utc / 86400, sod = utc % 86400;
	if (sod < 0) {
		sod += 86400;
		days--;
	}
	// UTC_time: MJD (16 bit) + BCD hh mm ss, then the local offset in minutes
	uint16_t mjd = (uint16_t)(40587 + days);
	uint16_t o = (uint16_t)(int16_t)off;
	uint8_t m[7] = {(uint8_t)(mjd >> 8), (uint8_t)mjd, bcd((int)(sod / 3600)), bcd((int)(sod / 60 % 60)), bcd((int)(sod % 60)), (uint8_t)(o >> 8), (uint8_t)o};
	sendApdu(nb, kDateTimeReply, m, sizeof m);
}

void Stack::poll()
{
	auto now = std::chrono::steady_clock::now();
	for (int i = 0; i < kSessions; i++) {
		Session &s = sessions_[i];
		if (s.res == Res::DateTime && s.dtInterval > 0 && now >= s.dtNext) {
			sendDateTime((uint16_t)(i + 1));
			s.dtNext = now + std::chrono::seconds(s.dtInterval);
		}
	}
}

bool Stack::ready() const
{
	return ready_;
}

std::string Stack::name() const
{
	return name_;
}

std::vector<uint16_t> Stack::caids() const
{
	return caids_;
}

void Stack::sendCaPmt(const std::vector<uint8_t> &apdu)
{
	caPmt_ = apdu;
	if (ready_)
		sendPendingCaPmt();
}

void Stack::enterMenu()
{
	uint16_t nb = sessionOf(Res::AppInfo);
	if (nb)
		sendApdu(nb, kEnterMenu);
	else
		info("CI: kein Menü (keine Sitzung für Application Information)");
}

void Stack::answerMenu(int choice)
{
	// the module answers with the next menu or a close_mmi
	uint16_t nb = sessionOf(Res::Mmi);
	mmi_ = Mmi::None;
	if (!nb)
		return;
	uint8_t c = (uint8_t)choice;
	sendApdu(nb, kMenuAnsw, &c, 1);
}

void Stack::answerEnquiry(const std::string &text, bool cancel)
{
	uint16_t nb = sessionOf(Res::Mmi);
	mmi_ = Mmi::None;
	if (!nb)
		return;
	std::vector<uint8_t> d;
	d.push_back(cancel ? 0x00 : 0x01); // answ_id: cancel / answer
	if (!cancel)
		d.insert(d.end(), text.begin(), text.end());
	sendApdu(nb, kAnsw, d.data(), d.size());
}

void Stack::closeMmi()
{
	uint16_t nb = sessionOf(Res::Mmi);
	mmi_ = Mmi::None;
	if (!nb)
		return;
	uint8_t immediate = 0x00;
	sendApdu(nb, kCloseMmi, &immediate, 1);
}

Stack::Mmi Stack::mmi() const
{
	return mmi_;
}

MmiMenu Stack::menu() const
{
	return menu_;
}

MmiEnquiry Stack::enquiry() const
{
	return enquiry_;
}

void Stack::setTime(int64_t utc, int utcOffsetMinutes)
{
	timeSet_ = true;
	utc_ = utc;
	offset_ = utcOffsetMinutes;
	utcAt_ = std::chrono::steady_clock::now();
}

} // namespace ci
} // namespace evo
