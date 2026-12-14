#include "scan.h"
#include "eit.h" // dvbText

#include <cstdio>
#include <linux/dvb/frontend.h>
#include <pugixml.hpp>

namespace evo {
namespace dvb {
namespace scan {

static unsigned bcd(const uint8_t *p, int digits)
{
	unsigned v = 0;
	for (int i = 0; i < digits; i++) {
		int nib = (p[i / 2] >> (i % 2 ? 0 : 4)) & 0x0f;
		v = v * 10 + (nib > 9 ? 0 : nib);
	}
	return v;
}

/** the common header: table id, section length within the buffer, CRC
 *  space left out of `end` */
static bool header(const std::vector<uint8_t> &s, size_t minLen, size_t &end)
{
	if (s.size() < minLen)
		return false;
	size_t len = 3 + (((s[1] & 0x0f) << 8) | s[2]);
	if (len > s.size() || len < minLen + 4)
		return false;
	end = len - 4;
	return true;
}

bool parseSdt(const std::vector<uint8_t> &s, SdtSection &out)
{
	size_t end;
	if (!header(s, 11, end) || (s[0] != 0x42 && s[0] != 0x46))
		return false;
	out = SdtSection();
	out.tsid = (uint16_t)(s[3] << 8 | s[4]);
	out.number = s[6];
	out.last = s[7];
	out.onid = (uint16_t)(s[8] << 8 | s[9]);
	size_t p = 11;
	while (p + 5 <= end) {
		SdtService sv;
		sv.sid = (uint16_t)(s[p] << 8 | s[p + 1]);
		sv.scrambled = (s[p + 3] & 0x10) != 0;
		size_t dl = ((s[p + 3] & 0x0f) << 8) | s[p + 4];
		size_t d = p + 5, dend = d + dl;
		if (dend > end)
			return false;
		while (d + 2 <= dend) {
			uint8_t tag = s[d], l = s[d + 1];
			if (d + 2 + l > dend)
				break;
			if (tag == 0x48 && l >= 3) {
				const uint8_t *q = &s[d + 2];
				sv.type = q[0];
				size_t pl = q[1];
				if (2 + pl < l) {
					sv.provider = evo::dvb::dvbText(q + 2, pl, evo::dvb::kLatin1);
					size_t nl = q[2 + pl];
					if (3 + pl + nl <= l)
						sv.name = evo::dvb::dvbText(q + 3 + pl, nl, evo::dvb::kLatin1);
				}
			}
			d += 2 + l;
		}
		out.services.push_back(sv);
		p = dend;
	}
	return true;
}

bool parseNit(const std::vector<uint8_t> &s, NitSection &out)
{
	size_t end;
	if (!header(s, 10, end) || (s[0] != 0x40 && s[0] != 0x41))
		return false;
	out = NitSection();
	out.networkId = (uint16_t)(s[3] << 8 | s[4]);
	out.number = s[6];
	out.last = s[7];
	size_t p = 10 + (((s[8] & 0x0f) << 8) | s[9]); // network descriptors
	if (p + 2 > end)
		return false;
	size_t tsEnd = p + 2 + (((s[p] & 0x0f) << 8) | s[p + 1]);
	if (tsEnd > end)
		return false;
	p += 2;
	while (p + 6 <= tsEnd) {
		uint16_t tsid = (uint16_t)(s[p] << 8 | s[p + 1]);
		uint16_t onid = (uint16_t)(s[p + 2] << 8 | s[p + 3]);
		size_t dl = ((s[p + 4] & 0x0f) << 8) | s[p + 5];
		size_t d = p + 6, dend = d + dl;
		if (dend > tsEnd)
			return false;
		while (d + 2 <= dend) {
			uint8_t tag = s[d], l = s[d + 1];
			if (d + 2 + l > dend)
				break;
			if (tag == 0x44 && l >= 11) { // cable
				const uint8_t *q = &s[d + 2];
				Transponder tp;
				tp.delivery = Transponder::Delivery::DvbC;
				tp.frequency = bcd(q, 8) / 10; // 100 Hz units
				tp.modulation = qamFrom(q[6]);
				tp.symbolRate = bcd(q + 7, 7) * 100;
				tp.fec = fecFrom(q[10] & 0x0f);
				tp.tsid = tsid;
				tp.onid = onid;
				if (tp.frequency && tp.symbolRate)
					out.transponders.push_back(tp);
			} else if (tag == 0x5a && l >= 11) { // terrestrial (DVB-T)
				const uint8_t *q = &s[d + 2];
				Transponder tp;
				tp.delivery = Transponder::Delivery::DvbT;
				uint32_t f = (uint32_t)q[0] << 24 | q[1] << 16 | q[2] << 8 | q[3]; // 10 Hz units
				tp.frequency = f / 100;
				tp.bandwidth = bandwidthFromNit(q[4] >> 5);
				int con = q[5] >> 6;
				tp.modulation = con == 0 ? QPSK : con == 1 ? QAM_16 : con == 2 ? QAM_64 : -1;
				tp.tsid = tsid;
				tp.onid = onid;
				if (tp.frequency)
					out.transponders.push_back(tp);
			} else if (tag == 0x43 && l >= 11) {
				const uint8_t *q = &s[d + 2];
				Transponder tp;
				tp.frequency = bcd(q, 8) * 10; // 10 kHz units
				int pos = (int)bcd(q + 4, 4);
				tp.orbitalPosition = (q[6] & 0x80) ? pos : -pos;
				int pol = (q[6] >> 5) & 3;
				tp.polarization = pol == 1 ? Transponder::Pol::V : pol == 2 ? Transponder::Pol::L : pol == 3 ? Transponder::Pol::R : Transponder::Pol::H;
				bool s2 = (q[6] & 0x04) != 0;
				tp.delivery = s2 ? Transponder::Delivery::DvbS2 : Transponder::Delivery::DvbS;
				tp.modulation = modulationFromNit(q[6] & 3);
				tp.symbolRate = bcd(q + 7, 7) * 100; // 100 symbol/s units
				tp.fec = fecFrom(q[10] & 0x0f);
				tp.tsid = tsid;
				tp.onid = onid;
				if (tp.frequency && tp.symbolRate)
					out.transponders.push_back(tp);
			}
			d += 2 + l;
		}
		p = dend;
	}
	return true;
}

std::vector<Transponder> satellitesXml(const std::string &path, int position)
{
	std::vector<Transponder> v;
	pugi::xml_document doc;
	if (!doc.load_file(path.c_str()))
		return v;
	for (auto sat : doc.child("satellites").children("sat")) {
		if (sat.attribute("position").as_int(-10000) != position)
			continue;
		for (auto t : sat.children("transponder")) {
			Transponder tp;
			tp.orbitalPosition = position;
			tp.frequency = t.attribute("frequency").as_uint();
			tp.symbolRate = t.attribute("symbol_rate").as_uint();
			int pol = t.attribute("polarization").as_int();
			tp.polarization = pol == 1 ? Transponder::Pol::V : pol == 2 ? Transponder::Pol::L : pol == 3 ? Transponder::Pol::R : Transponder::Pol::H;
			tp.delivery = t.attribute("system").as_int() == 1 ? Transponder::Delivery::DvbS2 : Transponder::Delivery::DvbS;
			tp.fec = fecFrom(t.attribute("fec_inner").as_int());
			tp.modulation = modulationFromE2(t.attribute("modulation").as_int());
			if (tp.frequency && tp.symbolRate)
				v.push_back(tp);
		}
		break;
	}
	return v;
}

std::vector<Region> regionsXml(const std::string &path, const std::string &kind)
{
	std::vector<Region> out;
	pugi::xml_document doc;
	if (!doc.load_file(path.c_str()))
		return out;
	const bool cable = kind == "cable";
	for (auto r : doc.child(cable ? "cables" : "locations").children(cable ? "cable" : "terrestrial")) {
		Region g;
		g.name = r.attribute("name").as_string();
		const int regionSys = r.attribute("system").as_int(-1);
		for (auto t : r.children("transponder")) {
			Transponder tp;
			if (cable) {
				tp.delivery = Transponder::Delivery::DvbC;
				tp.frequency = t.attribute("frequency").as_uint(); // kHz
				tp.symbolRate = t.attribute("symbol_rate").as_uint();
				tp.modulation = qamFrom(t.attribute("modulation").as_int());
				tp.fec = fecFrom(t.attribute("fec_inner").as_int());
				if (!tp.frequency || !tp.symbolRate)
					continue;
				g.bothSystems.push_back(false);
			} else {
				tp.frequency = t.attribute("centre_frequency").as_uint() / 1000; // Hz → kHz
				if (!tp.frequency)
					continue;
				tp.bandwidth = bandwidthFromE2(t.attribute("bandwidth").as_int(3));
				int con = t.attribute("constellation").as_int(3);
				tp.modulation = con == 0 ? QPSK : con == 1 ? QAM_16 : con == 2 ? QAM_64 : con == 4 ? QAM_256 : -1;
				int sys = t.attribute("system").as_int(regionSys);
				tp.delivery = sys == 0 ? Transponder::Delivery::DvbT : Transponder::Delivery::DvbT2;
				g.bothSystems.push_back(sys < 0);
			}
			tp.inversion = t.attribute("inversion").as_int(2);
			g.transponders.push_back(tp);
		}
		// terrestrial.xml also carries a list of cable frequencies
		if (!cable && g.name.find("DVB-C") != std::string::npos && g.name.find("DVB-T") == std::string::npos)
			continue;
		if (!g.name.empty() && !g.transponders.empty())
			out.push_back(std::move(g));
	}
	return out;
}

Region fullBand(const std::string &kind)
{
	Region g;
	g.name = "full";
	if (kind == "cable") {
		for (uint32_t f = 113000; f <= 858000; f += 8000) {
			Transponder tp;
			tp.delivery = Transponder::Delivery::DvbC;
			tp.frequency = f;
			tp.symbolRate = 6900000;
			g.transponders.push_back(tp);
			g.bothSystems.push_back(false);
		}
		return g;
	}
	auto add = [&](uint32_t khz, uint32_t bw) {
		Transponder tp;
		tp.delivery = Transponder::Delivery::DvbT2;
		tp.frequency = khz;
		tp.bandwidth = bw;
		g.transponders.push_back(tp);
		g.bothSystems.push_back(true);
	};
	for (int ch = 5; ch <= 12; ch++)
		add(177500 + (ch - 5) * 7000, 7000000);
	for (int ch = 21; ch <= 69; ch++)
		add(474000 + (ch - 21) * 8000, 8000000);
	return g;
}

int qamFrom(int m)
{
	switch (m) {
	case 1: return QAM_16;
	case 2: return QAM_32;
	case 3: return QAM_64;
	case 4: return QAM_128;
	case 5: return QAM_256;
	default: return -1;
	}
}

uint32_t bandwidthFromE2(int b)
{
	switch (b) {
	case 0: return 8000000;
	case 1: return 7000000;
	case 2: return 6000000;
	case 4: return 5000000;
	case 5: return 1712000;
	case 6: return 10000000;
	default: return 0;
	}
}

uint32_t bandwidthFromNit(int b)
{
	switch (b) {
	case 0: return 8000000;
	case 1: return 7000000;
	case 2: return 6000000;
	case 3: return 5000000;
	default: return 0;
	}
}

int fecFrom(int f)
{
	switch (f) {
	case 1: return FEC_1_2;
	case 2: return FEC_2_3;
	case 3: return FEC_3_4;
	case 4: return FEC_5_6;
	case 5: return FEC_7_8;
	case 6: return FEC_8_9;
	case 7: return FEC_3_5;
	case 8: return FEC_4_5;
	case 9: return FEC_9_10;
	default: return -1;
	}
}

int modulationFromE2(int m)
{
	switch (m) {
	case 1: return QPSK;
	case 2: return PSK_8;
	case 3: return QAM_16;
	case 4: return APSK_16;
	case 5: return APSK_32;
	default: return -1;
	}
}

int modulationFromNit(int m)
{
	switch (m) {
	case 1: return QPSK;
	case 2: return PSK_8;
	case 3: return QAM_16;
	default: return -1;
	}
}

bool isRadio(int st) { return st == 0x02 || st == 0x0a; }

bool isTvOrRadio(int st)
{
	switch (st) {
	case 0x01: case 0x02: case 0x0a: case 0x11: case 0x16: case 0x19: case 0x1f: case 0x20:
		return true;
	default:
		return false;
	}
}

std::string describe(const Transponder &tp)
{
	char b[64];
	if (tp.delivery == Transponder::Delivery::DvbC) {
		snprintf(b, sizeof b, "DVB-C %u.%u MHz %u", tp.frequency / 1000, tp.frequency % 1000 / 100, tp.symbolRate / 1000);
		return b;
	}
	if (!tp.isSat()) {
		// UHF/VHF channel numbers (Europe)
		int ch = 0;
		if (tp.frequency >= 474000 && tp.frequency <= 858000 && (tp.frequency - 474000) % 8000 == 0)
			ch = 21 + (int)(tp.frequency - 474000) / 8000;
		else if (tp.frequency >= 177500 && tp.frequency <= 226500 && (tp.frequency - 177500) % 7000 == 0)
			ch = 5 + (int)(tp.frequency - 177500) / 7000;
		const char *sys = tp.delivery == Transponder::Delivery::DvbT2 ? "DVB-T2" : "DVB-T";
		if (ch)
			snprintf(b, sizeof b, "%s %u.%u MHz (K%d)", sys, tp.frequency / 1000, tp.frequency % 1000 / 100, ch);
		else
			snprintf(b, sizeof b, "%s %u.%u MHz", sys, tp.frequency / 1000, tp.frequency % 1000 / 100);
		return b;
	}
	int pos = tp.orbitalPosition < 0 ? -tp.orbitalPosition : tp.orbitalPosition;
	snprintf(b, sizeof b, "%d.%d%c %u %s %u", pos / 10, pos % 10, tp.orbitalPosition < 0 ? 'W' : 'E', tp.frequency / 1000,
		 tp.polarization == Transponder::Pol::V ? "V" : tp.polarization == Transponder::Pol::L ? "L" : tp.polarization == Transponder::Pol::R ? "R" : "H",
		 tp.symbolRate / 1000);
	return b;
}

} // namespace scan
} // namespace dvb
} // namespace evo
