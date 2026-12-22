#include "capmt.h"

#include <algorithm>
#include <cstring>

namespace evo {
namespace dvb {

namespace {

uint16_t u16(const uint8_t *p)
{
	return (uint16_t)(p[0] << 8 | p[1]);
}

uint32_t u32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

void put16(std::vector<uint8_t> &v, uint16_t x)
{
	v.push_back(x >> 8);
	v.push_back(x & 0xff);
}

void put32(std::vector<uint8_t> &v, uint32_t x)
{
	put16(v, x >> 16);
	put16(v, x & 0xffff);
}

/** section bounds of a PMT: false when it is none */
bool pmtBounds(const std::vector<uint8_t> &s, size_t &end)
{
	if (s.size() < 16 || s[0] != 0x02)
		return false;
	size_t len = 3 + (((s[1] & 0x0f) << 8) | s[2]);
	if (len > s.size() || len < 16)
		return false;
	end = len - 4; // without the CRC
	return true;
}

/** the CA descriptors (tag 0x09) among `len` bytes of descriptors */
void caDescriptors(const uint8_t *p, size_t len, std::vector<uint8_t> &out)
{
	size_t i = 0;
	while (i + 2 <= len) {
		uint8_t tag = p[i], l = p[i + 1];
		if (i + 2 + l > len)
			break;
		if (tag == 0x09 && l >= 4)
			out.insert(out.end(), p + i, p + i + 2 + l);
		i += 2 + l;
	}
}

void asnLength(std::vector<uint8_t> &v, size_t n)
{
	if (n < 0x80)
		v.push_back((uint8_t)n);
	else if (n < 0x100) {
		v.push_back(0x81);
		v.push_back((uint8_t)n);
	} else {
		v.push_back(0x82);
		put16(v, (uint16_t)n);
	}
}

} // namespace

uint32_t dvbNamespace(bool sat, bool cable, int orbitalPosition)
{
	if (sat) {
		int pos = orbitalPosition < 0 ? 3600 + orbitalPosition : orbitalPosition;
		return (uint32_t)(pos & 0xffff) << 16;
	}
	return cable ? 0xffff0000u : 0xeeee0000u;
}

std::string caSystemName(uint16_t caid)
{
	switch (caid >> 8) {
	case 0x01: return "Seca";
	case 0x05: return "Viaccess";
	case 0x06: return "Irdeto";
	case 0x07: return "DigiCipher 2";
	case 0x09: return "Videoguard";
	case 0x0b: return "Conax";
	case 0x0d: return "Cryptoworks";
	case 0x0e: return "PowerVu";
	case 0x10: return "Tandberg";
	case 0x17: return "BetaCrypt";
	case 0x18: return "Nagravision";
	case 0x26: return "BISS";
	case 0x4a:
		if (caid == 0x4ae0 || caid == 0x4ae1)
			return "DRE-Crypt";
		return "";
	case 0x56: return "Verimatrix";
	default: return "";
	}
}

int pmtVersion(const std::vector<uint8_t> &s)
{
	size_t end;
	if (!pmtBounds(s, end))
		return -1;
	return (s[5] >> 1) & 0x1f;
}

std::vector<uint8_t> buildCaPmt(const std::vector<uint8_t> &s, const CaPmtParams &p)
{
	size_t end;
	if (!pmtBounds(s, end))
		return {};

	// program level: our private descriptors (as enigma2) and the PMT's CA
	// descriptors behind the ca_pmt_cmd_id
	std::vector<uint8_t> prog;
	prog.push_back(p.cmdId);
	if (!p.ci) {
		prog.insert(prog.end(), {0x81, 0x08});
		put32(prog, p.dvbNamespace);
		put16(prog, p.tsid);
		put16(prog, p.onid);
		prog.insert(prog.end(), {0x82, 0x02, (uint8_t)(1u << (p.demux & 7)), (uint8_t)p.demux});
		prog.insert(prog.end(), {0x83, 0x01, (uint8_t)p.adapter});
		prog.insert(prog.end(), {0x84, 0x02, (uint8_t)(p.pmtPid >> 8), (uint8_t)(p.pmtPid & 0xff)});
		prog.insert(prog.end(), {0x86, 0x01, (uint8_t)p.demux});
	}
	size_t pil = ((s[10] & 0x0f) << 8) | s[11];
	if (12 + pil > end)
		return {};
	caDescriptors(s.data() + 12, pil, prog);

	std::vector<uint8_t> body;
	body.push_back(p.listManagement);
	body.push_back(s[3]); // program_number
	body.push_back(s[4]);
	body.push_back(s[5] | 0xc0); // reserved, version, current_next
	put16(body, (uint16_t)(0xf000 | prog.size()));
	body.insert(body.end(), prog.begin(), prog.end());

	// every stream, with its CA descriptors (if any) behind a cmd id
	size_t i = 12 + pil;
	while (i + 5 <= end) {
		uint8_t type = s[i];
		uint16_t pid = u16(s.data() + i + 1) & 0x1fff;
		size_t esl = u16(s.data() + i + 3) & 0x0fff;
		if (i + 5 + esl > end)
			break;
		std::vector<uint8_t> ca;
		caDescriptors(s.data() + i + 5, esl, ca);
		body.push_back(type);
		put16(body, (uint16_t)(0xe000 | pid));
		if (ca.empty())
			put16(body, 0xf000);
		else {
			put16(body, (uint16_t)(0xf000 | (ca.size() + 1)));
			body.push_back(p.cmdId);
			body.insert(body.end(), ca.begin(), ca.end());
		}
		i += 5 + esl;
	}

	std::vector<uint8_t> apdu = {0x9f, 0x80, 0x32};
	asnLength(apdu, body.size());
	apdu.insert(apdu.end(), body.begin(), body.end());
	return apdu;
}

std::vector<EcmPid> ecmPids(const std::vector<uint8_t> &s)
{
	std::vector<EcmPid> out;
	size_t end;
	if (!pmtBounds(s, end))
		return out;
	auto add = [&out](const uint8_t *p, size_t len) {
		std::vector<uint8_t> d;
		caDescriptors(p, len, d);
		for (size_t i = 0; i + 6 <= d.size(); i += 2 + d[i + 1]) {
			EcmPid e{u16(d.data() + i + 2), (uint16_t)(u16(d.data() + i + 4) & 0x1fff)};
			bool dup = false;
			for (const auto &x : out)
				dup = dup || (x.caid == e.caid && x.pid == e.pid);
			if (!dup)
				out.push_back(e);
		}
	};
	size_t pil = ((s[10] & 0x0f) << 8) | s[11];
	if (12 + pil > end)
		return out;
	add(s.data() + 12, pil);
	size_t i = 12 + pil;
	while (i + 5 <= end) {
		size_t esl = u16(s.data() + i + 3) & 0x0fff;
		if (i + 5 + esl > end)
			break;
		add(s.data() + i + 5, esl);
		i += 5 + esl;
	}
	return out;
}

bool CatReader::section(const uint8_t *s, size_t len)
{
	// current_next_indicator 0: the next one, not in force yet
	if (len < 12 || s[0] != 0x01 || !(s[5] & 1))
		return false;
	uint32_t crc = 0xffffffff; // 0 over a whole section
	for (size_t i = 0; i < len; i++) {
		crc ^= (uint32_t)s[i] << 24;
		for (int b = 0; b < 8; b++)
			crc = crc & 0x80000000 ? crc << 1 ^ 0x04c11db7 : crc << 1;
	}
	if (crc)
		return false;
	int v = s[5] >> 1 & 0x1f;
	if (v != version_) {
		version_ = v;
		sections_.clear();
	}
	if (sections_.count(s[6]))
		return false;
	auto &mine = sections_[s[6]];
	for (size_t i = 8; i + 2 <= len - 4 && i + 2 + s[i + 1] <= len - 4; i += 2 + s[i + 1]) {
		if (s[i] != 0x09 || s[i + 1] < 4)
			continue;
		uint16_t pid = u16(s + i + 4) & 0x1fff;
		if (pid > CAT_PID && pid < 0x1fff && std::find(caids_.begin(), caids_.end(), u16(s + i + 2)) != caids_.end())
			mine.push_back(pid);
	}
	// the last version's stay until all of this one is there
	if (sections_.size() <= s[7])
		return false;
	std::vector<uint16_t> all;
	for (const auto &x : sections_)
		all.insert(all.end(), x.second.begin(), x.second.end());
	std::sort(all.begin(), all.end());
	all.erase(std::unique(all.begin(), all.end()), all.end());
	if (all == pids_)
		return false;
	pids_ = all;
	return true;
}

bool CatReader::feed(const uint8_t *ts, size_t len)
{
	bool changed = false;
	for (; len >= 188; ts += 188, len -= 188) {
		if (ts[0] != 0x47 || (u16(ts + 1) & 0x9fff) != CAT_PID || ts[3] & 0xc0 || !(ts[3] & 0x10))
			continue;
		size_t at = 4;
		if (ts[3] & 0x20)
			at += 1 + ts[4];
		if (at >= 188)
			continue;
		int cc = ts[3] & 0x0f;
		bool next = collecting_ && cc == ((counter_ + 1) & 0x0f);
		if (ts[1] & 0x40) {
			// what comes before the pointer's target ends the last section
			size_t start = at + 1 + ts[at];
			if (start >= 188) {
				collecting_ = false;
				continue;
			}
			if (next) {
				buf_.insert(buf_.end(), ts + at + 1, ts + start);
				if (buf_.size() >= 3) {
					size_t l = (u16(&buf_[1]) & 0x0fff) + 3;
					if (buf_.size() >= l)
						changed |= section(buf_.data(), l);
				}
			}
			buf_.assign(ts + start, ts + 188);
			collecting_ = true;
		} else {
			if (!next) {
				collecting_ = false;
				continue;
			}
			buf_.insert(buf_.end(), ts + at, ts + 188);
		}
		counter_ = cc;
		while (buf_.size() >= 3 && buf_[0] != 0xff) {
			size_t l = (u16(&buf_[1]) & 0x0fff) + 3;
			if (buf_.size() < l)
				break;
			changed |= section(buf_.data(), l);
			buf_.erase(buf_.begin(), buf_.begin() + l);
		}
		if (!buf_.empty() && buf_[0] == 0xff)
			collecting_ = false;
	}
	return changed;
}

std::vector<uint8_t> dvbapiClientInfo(const std::string &name, uint16_t protocol)
{
	std::vector<uint8_t> v;
	put32(v, DVBAPI_CLIENT_INFO);
	put16(v, protocol);
	std::string n = name.substr(0, 255);
	v.push_back((uint8_t)n.size());
	v.insert(v.end(), n.begin(), n.end());
	return v;
}

std::vector<uint8_t> dvbapiFrame(uint32_t msgid, const std::vector<uint8_t> &payload)
{
	std::vector<uint8_t> v;
	v.push_back(0xa5);
	put32(v, msgid);
	v.insert(v.end(), payload.begin(), payload.end());
	return v;
}

int parseDvbapiMessage(const uint8_t *b, size_t len, DvbapiMessage &m)
{
	if (len < 1)
		return 0;
	if (b[0] != 0xa5)
		return -1;
	if (len < 9)
		return 0;
	m = DvbapiMessage();
	m.msgid = u32(b + 1);
	m.opcode = u32(b + 5);
	size_t i = 9;
	auto fixed = [&](size_t n) -> int {
		if (len < i + n)
			return 0;
		m.payload.assign(b + i, b + i + n);
		return (int)(i + n);
	};
	switch (m.opcode) {
	case DVBAPI_SERVER_INFO: {
		if (len < i + 3)
			return 0;
		m.protocol = u16(b + i);
		size_t n = b[i + 2];
		if (len < i + 3 + n)
			return 0;
		m.name.assign((const char *)b + i + 3, n);
		return (int)(i + 3 + n);
	}
	case DVBAPI_ECM_INFO: {
		// adapter, sid, caid, pid, provider, ecm time, then cardsystem,
		// reader, from, protocol (length-prefixed) and hops
		if (len < i + 15)
			return 0;
		m.sid = u16(b + i + 1);
		m.caid = u16(b + i + 3);
		m.pid = u16(b + i + 5);
		m.provider = u32(b + i + 7);
		m.ecmTimeMs = u32(b + i + 11);
		i += 15;
		std::string *strs[] = {&m.cardsystem, &m.reader, &m.from, &m.protocolName};
		for (auto *s : strs) {
			if (len < i + 1)
				return 0;
			size_t n = b[i];
			if (len < i + 1 + n)
				return 0;
			s->assign((const char *)b + i + 1, n);
			i += 1 + n;
		}
		if (len < i + 1)
			return 0;
		m.hops = b[i];
		return (int)(i + 1);
	}
	// what OSCam sends PC-type clients that descramble themselves: not us
	// (boxtype dreambox writes to the ca device), consumed and ignored
	case DVBAPI_CA_SET_DESCR:
		return fixed(17);
	case DVBAPI_CA_SET_PID:
		return fixed(9);
	case DVBAPI_CA_SET_DESCR_MODE:
		return fixed(13);
	case DVBAPI_CA_SET_DESCR_DATA:
		if (len < i + 17)
			return 0;
		return fixed(17 + u32(b + i + 13));
	case DVBAPI_DMX_SET_FILTER:
		return fixed(61);
	case DVBAPI_DMX_STOP:
		return fixed(5);
	default:
		return -1;
	}
}

std::map<std::string, std::string> parseEcmInfo(const std::string &text)
{
	std::map<std::string, std::string> m;
	size_t pos = 0;
	while (pos < text.size()) {
		size_t nl = text.find('\n', pos);
		std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
		pos = nl == std::string::npos ? text.size() : nl + 1;
		size_t c = line.find(':');
		if (c == std::string::npos)
			continue;
		std::string k = line.substr(0, c), v = line.substr(c + 1);
		while (!v.empty() && (v[0] == ' ' || v[0] == '\t'))
			v.erase(0, 1);
		while (!v.empty() && (v.back() == '\r' || v.back() == ' '))
			v.pop_back();
		if (k == "cw0" || k == "cw1" || k.empty())
			continue; // the keys themselves stay out
		m[k] = v;
	}
	return m;
}

} // namespace dvb
} // namespace evo
