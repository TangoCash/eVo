// Satellite equipment control — see sec.h for what and where from.
#include "sec.h"

#include <cmath>
#include <cstdlib>

namespace evo {
namespace sec {

/* Pauses, ms — enigma2's defaults (NimManager.py, config.sec.*), which
 * neutrino's values match closely. */
enum : int {
	kAfterToneOff = 25,          // continuous tone off → first DiSEqC
	kAfterVoltageChange = 75,    // 13↔18 V → switch command
	kAfterVoltageEnable = 200,   // from off → switch command (LNB boot)
	kAfterLastDiseqc = 100,
	kBetweenRepeats = 120,
	kAfterToneBurst = 50,
	kAfterFinalTone = 10,
	kAfterFinalVoltage = 10,
	kBeforeMotor = 500,          // voltage change → motor command
	kMotorFromOff = 900,
	// single cable (EN 50494 5.3 / EN 50607): 18 V for 4–22 ms before the
	// telegram, back to 13 V afterwards. The 4-byte telegram itself lasts
	// ~54 ms, and drivers return before it is out (the hd60's: after 50 ms
	// the JESS switch got a cut telegram and stayed on the last transponder,
	// the lock was the old one): 120 ms as neutrino's CMDTIMING
	kScrRaise = 20,
	kScrAfterCmd = 120,
	kScrIdleFromOff = 200,
};

void Lnb::normalize()
{
	switch (type) {
	case LnbType::Universal:
		lofLow = 9750000;
		lofHigh = 10600000;
		lofSwitch = 11700000;
		break;
	case LnbType::CBand:
		lofLow = lofHigh = 5150000;
		lofSwitch = 0;
		break;
	case LnbType::Single:
		lofHigh = lofLow;
		lofSwitch = 0;
		break;
	case LnbType::Custom:
		if (!lofHigh || !lofSwitch) {
			lofHigh = lofLow;
			lofSwitch = 0;
		}
		break;
	}
}

/* ------------------------------------------------------------- telegrams */

std::vector<uint8_t> committedCmd(int port, bool horizontal, bool highBand, bool repeated)
{
	// E0 10 38 Fx: x = port(2 bits) << 2 | polarisation << 1 | band
	return {uint8_t(repeated ? 0xE1 : 0xE0), 0x10, 0x38, uint8_t(0xF0 | ((port & 3) << 2) | (horizontal ? 2 : 0) | (highBand ? 1 : 0))};
}

std::vector<uint8_t> uncommittedCmd(int input, bool repeated)
{
	return {uint8_t(repeated ? 0xE1 : 0xE0), 0x10, 0x39, uint8_t(0xF0 | (input & 0x0F))};
}

std::vector<uint8_t> gotoStored(int index) { return {0xE0, 0x31, 0x6B, uint8_t(index & 0xFF)}; }
std::vector<uint8_t> gotoAngle(uint16_t w) { return {0xE0, 0x31, 0x6E, uint8_t(w >> 8), uint8_t(w & 0xFF)}; }
std::vector<uint8_t> stopMotor() { return {0xE0, 0x31, 0x60}; }

// enigma2 roundMulti(): nearest multiple of m
static long roundMulti(long v, long m) { return m * ((m + 2 * v) / (2 * m)); }

SingleCable en50494(int ub, uint32_t ubFreqMHz, uint32_t ifKHz, bool horizontal, bool highBand, int position, int pin)
{
	SingleCable r;
	if (ub < 0 || ub > 7) {
		r.error = "EN 50494 kennt nur die Teilnehmer 1–8";
		return r;
	}
	if (position < 0 || position > 1) {
		r.error = "EN 50494 kennt nur die Positionen A und B";
		return r;
	}
	// T = round((f_IF + f_UB) / 4 MHz) − 350; the LNB mixes to f_UB
	long vco = roundMulti(long(ubFreqMHz) * 1000 + ifKHz, 4000);
	long t = (vco - 1400000) / 4000;
	if (t < 0 || t >= 1024) {
		r.error = "Frequenz außerhalb des Unicable-Bereichs";
		return r;
	}
	uint16_t word = uint16_t(((ub & 7) << 13) | (position << 12) | (horizontal ? 0x800 : 0) | (highBand ? 0x400 : 0) | t);
	r.msg = {0xE0, 0x10, uint8_t(pin >= 0 ? 0x5C : 0x5A), uint8_t(word >> 8), uint8_t(word & 0xFF)};
	if (pin >= 0)
		r.msg.push_back(uint8_t(pin));
	r.tuneFrequency = uint32_t(std::labs(vco - long(ifKHz)));
	return r;
}

SingleCable en50607(int ub, uint32_t ubFreqMHz, uint32_t ifKHz, bool horizontal, bool highBand, int position, int pin)
{
	SingleCable r;
	if (ub < 0 || ub > 31) {
		r.error = "EN 50607 kennt nur die Teilnehmer 1–32";
		return r;
	}
	if (position < 0 || position > 63) {
		r.error = "EN 50607 kennt nur die Positionen 1–64";
		return r;
	}
	// T = f_IF − 100 MHz, 1 MHz steps (11 bits)
	long vco = roundMulti(long(ubFreqMHz) * 1000 + ifKHz, 1000);
	long t = roundMulti(vco - long(ubFreqMHz) * 1000 - 100000, 1000) / 1000;
	if (t < 0 || t >= 2048) {
		r.error = "Frequenz außerhalb des Unicable-II-Bereichs";
		return r;
	}
	r.msg = {uint8_t(pin >= 0 ? 0x71 : 0x70), uint8_t(((ub & 0x1F) << 3) | ((t >> 8) & 0x07)), uint8_t(t & 0xFF),
		 uint8_t(((position & 0x3F) << 2) | (horizontal ? 2 : 0) | (highBand ? 1 : 0))};
	if (pin >= 0)
		r.msg.push_back(uint8_t(pin));
	r.tuneFrequency = uint32_t(std::labs(vco - long(ifKHz)));
	return r;
}

std::vector<uint8_t> singleCableOff(Switch standard, int ub, int pin)
{
	if (standard == Switch::Jess) {
		std::vector<uint8_t> m = {uint8_t(pin >= 0 ? 0x71 : 0x70), uint8_t((ub & 0x1F) << 3), 0x00, 0x00};
		if (pin >= 0)
			m.push_back(uint8_t(pin));
		return m;
	}
	std::vector<uint8_t> m = {0xE0, 0x10, uint8_t(pin >= 0 ? 0x5C : 0x5A), uint8_t((ub & 7) << 5), 0x00};
	if (pin >= 0)
		m.push_back(uint8_t(pin));
	return m;
}

/* ----------------------------------------------------------------- USALS */

// enigma2 lib/dvb/rotor_calc.cpp (there with series expansions for boxes
// without FPU; the C library's functions give the same angles)
namespace {
constexpr double kFlattening = 1.0 / 298.257;
constexpr double kRSat = 42164.57; // km, earth centre → geostationary orbit
constexpr double kREq = 6378.14;   // km, earth radius at the equator
inline double rad(double d) { return d * M_PI / 180; }
inline double deg(double r) { return r * 180 / M_PI; }
inline double rev(double d) { return d - std::floor(d / 360.0) * 360; }

struct Geometry {
	double alfaRy, alfaRNorth, alfaRZenith;
};

Geometry geometry(double satLon, double siteLat, double siteLon)
{
	double s = std::sin(rad(siteLat)), c = std::cos(rad(siteLat));
	double rStation = kREq / std::sqrt(1 - kFlattening * (2 - kFlattening) * s * s);
	double ra = rStation * c;
	double rz = rStation * (1 - kFlattening) * (1 - kFlattening) * s;
	double rx = kRSat * std::cos(rad(satLon - siteLon)) - ra;
	double ry = kRSat * std::sin(rad(satLon - siteLon));
	return {ry, -rx * s - rz * c, rx * c - rz * s};
}

double elevation(double satLon, double siteLat, double siteLon)
{
	Geometry g = geometry(satLon, siteLat, siteLon);
	double den = g.alfaRNorth * g.alfaRNorth + g.alfaRy * g.alfaRy;
	double el = den > 0 ? deg(std::atan(g.alfaRZenith / std::sqrt(den))) : 90.0;
	// atmospheric refraction
	double x = std::fabs(el + 0.589);
	double refraction = std::fabs(0.58804392 + (-0.17941557 + (0.29906946E-1 + (-0.25187400E-2 + 0.82622101E-4 * x) * x) * x) * x);
	double observed = el > 10.2 ? el + 0.01617 * (std::cos(rad(std::fabs(el))) / std::sin(rad(std::fabs(el)))) : el + refraction;
	if (g.alfaRZenith < -3000)
		observed = -99;
	return observed;
}

double azimuth(double satLon, double siteLat, double siteLon)
{
	Geometry g = geometry(satLon, siteLat, siteLon);
	if (g.alfaRNorth < 0)
		return 180 + deg(std::atan(g.alfaRy / g.alfaRNorth));
	if (g.alfaRNorth > 0)
		return rev(360 + deg(std::atan(g.alfaRy / g.alfaRNorth)));
	return 0;
}

// sat longitude as rotor_calc expects it: 0–360 east
void site(int orbitalPosition, double lat, double lon, double &satLon, double &siteLat, double &siteLon)
{
	satLon = std::abs(orbitalPosition) / 10.0;
	if (orbitalPosition < 0)
		satLon = 360 - satLon;
	siteLat = lat;
	siteLon = lon < 0 ? 360 + lon : lon;
}
} // namespace

double usalsHourAngle(int orbitalPosition, double lat, double lon)
{
	double satLon, siteLat, siteLon;
	site(orbitalPosition, lat, lon, satLon, siteLat, siteLon);
	double az = azimuth(satLon, siteLat, siteLon);
	double el = elevation(satLon, siteLat, siteLon);
	double a = -std::cos(rad(el)) * std::sin(rad(az));
	double b = std::sin(rad(el)) * std::cos(rad(siteLat)) - std::cos(rad(el)) * std::sin(rad(siteLat)) * std::cos(rad(az));
	double h = 180 + deg(std::atan(a / b));
	if (az > 270) {
		h += 180;
		if (h > 360)
			h = 720 - h;
	}
	if (az < 90)
		h = 180 - h;
	return h;
}

uint16_t usalsWord(int orbitalPosition, double lat, double lon)
{
	static const int gotoXTable[10] = {0x00, 0x02, 0x03, 0x05, 0x06, 0x08, 0x0A, 0x0B, 0x0D, 0x0E};
	double h = usalsHourAngle(orbitalPosition, lat, lon);
	int cmd;
	if (lat >= 0) {
		int tmp = int(std::round(std::fabs(180 - h) * 10.0));
		cmd = (tmp / 10) * 0x10 + gotoXTable[tmp % 10];
		cmd |= h < 180 ? 0xE000 : 0xD000;
	} else if (h < 180) {
		int tmp = int(std::round(std::fabs(h) * 10.0));
		cmd = ((tmp / 10) * 0x10 + gotoXTable[tmp % 10]) | 0xD000;
	} else {
		int tmp = int(std::round(std::fabs(360 - h) * 10.0));
		cmd = ((tmp / 10) * 0x10 + gotoXTable[tmp % 10]) | 0xE000;
	}
	return uint16_t(cmd);
}

/* ------------------------------------------------------------------ plan */

namespace {

struct Builder {
	Plan &p;
	void voltage(State::Voltage v, int sleepMs)
	{
		p.steps.push_back({Step::Kind::Voltage, v == State::Voltage::V18 ? 18 : v == State::Voltage::V13 ? 13 : 0, {}, false});
		p.after.voltage = v;
		sleep(sleepMs);
	}
	void tone(bool on, int sleepMs)
	{
		p.steps.push_back({Step::Kind::Tone, on ? 1 : 0, {}, false});
		p.after.tone = on ? State::Tone::On : State::Tone::Off;
		sleep(sleepMs);
	}
	void diseqc(std::vector<uint8_t> msg, int sleepMs, bool rotor = false)
	{
		p.steps.push_back({Step::Kind::Diseqc, 0, std::move(msg), rotor});
		sleep(sleepMs);
	}
	void burst(int ab, int sleepMs)
	{
		p.steps.push_back({Step::Kind::Burst, ab & 1, {}, false});
		sleep(sleepMs);
	}
	void sleep(int ms)
	{
		if (ms > 0)
			p.steps.push_back({Step::Kind::Sleep, ms, {}, false});
	}
};

bool isSingleCable(Switch s) { return s == Switch::Unicable || s == Switch::Jess; }

} // namespace

Plan plan(const Config &c, const Target &target, const State &now)
{
	Plan p;
	p.after = now;
	Builder b{p};
	Lnb lnb = target.lnb;
	lnb.normalize();

	// band and intermediate frequency
	p.highBand = lnb.lofSwitch && target.frequency >= lnb.lofSwitch && lnb.lofHigh != lnb.lofLow;
	uint32_t lof = p.highBand ? lnb.lofHigh : lnb.lofLow;
	long ifk = long(target.frequency) - long(lof);
	p.inversion = ifk < 0;
	uint32_t ifKHz = uint32_t(std::labs(ifk));
	if (ifKHz < 950000 || ifKHz > 2150000) {
		p.error = "Frequenz liegt außerhalb des LNB-Bereichs (ZF " + std::to_string(ifKHz / 1000) + " MHz)";
		return p;
	}

	/* ---- single cable: one telegram per tune, voltage held at 13 V */
	if (isSingleCable(c.sw)) {
		SingleCable sc = c.sw == Switch::Jess ? en50607(c.userBand, c.ubFreqMHz, ifKHz, target.horizontal, p.highBand, target.position, c.pin)
						      : en50494(c.userBand, c.ubFreqMHz, ifKHz, target.horizontal, p.highBand, target.position, c.pin);
		if (!sc.error.empty()) {
			p.error = sc.error;
			return p;
		}
		if (now.tone != State::Tone::Off)
			b.tone(false, kAfterToneOff);
		if (now.voltage != State::Voltage::V13)
			b.voltage(State::Voltage::V13, now.voltage == State::Voltage::V18 ? kAfterVoltageChange : kScrIdleFromOff);
		// another user band (or standard, or PIN) than before: free the old one
		// first, so it does not stay occupied on the shared cable (enigma2)
		if (isSingleCable(now.singleCable) && now.userBand >= 0 &&
		    (now.userBand != c.userBand || now.singleCable != c.sw || now.pin != c.pin)) {
			b.voltage(State::Voltage::V18, kScrRaise);
			b.diseqc(singleCableOff(now.singleCable, now.userBand, now.pin), kScrAfterCmd);
			b.voltage(State::Voltage::V13, kAfterLastDiseqc);
		}
		b.voltage(State::Voltage::V18, kScrRaise);
		b.diseqc(sc.msg, kScrAfterCmd);
		b.voltage(State::Voltage::V13, kAfterFinalVoltage);
		p.tuneFrequency = sc.tuneFrequency;
		// the single-cable LNB mixes from above (f_LO = f_IF + f_UB): one more
		// spectrum inversion on top of the LNB's own (enigma2 heterodyne())
		p.inversion = !p.inversion;
		p.after.singleCable = c.sw;
		p.after.userBand = c.userBand;
		p.after.pin = c.pin;
		p.after.committedCmd = p.after.uncommittedCmd = -1;
		return p;
	}

	p.tuneFrequency = ifKHz;

	/* ---- voltage and tone the LNB wants */
	State::Voltage wantV;
	switch (lnb.power) {
	case Lnb::Power::V13: wantV = State::Voltage::V13; break;
	case Lnb::Power::V18: wantV = State::Voltage::V18; break;
	case Lnb::Power::Off: wantV = State::Voltage::Off; break;
	default: wantV = target.horizontal ? State::Voltage::V18 : State::Voltage::V13;
	}
	bool wantTone = lnb.tone == Lnb::Tone::On || (lnb.tone == Lnb::Tone::Auto && p.highBand);

	/* ---- which switch commands are due */
	bool committed = c.sw == Switch::Diseqc10 || c.sw == Switch::Diseqc11;
	bool uncommitted = c.sw == Switch::Diseqc11;
	bool burst = c.sw == Switch::ToneBurst || (committed && c.toneBurstAfter);
	bool rotor = c.sw == Switch::Diseqc12 || c.sw == Switch::Usals;

	int comByte = committed ? committedCmd(target.committed, target.horizontal, p.highBand)[3] : -1;
	int uncByte = uncommitted ? uncommittedCmd(target.uncommitted)[3] : -1;
	// a burst switch keeps its position; the committed byte also carries
	// polarisation and band, so it changes with them
	bool switchDue = (committed && comByte != now.committedCmd) || (uncommitted && uncByte != now.uncommittedCmd) ||
			 (burst && !committed && now.committedCmd != (target.committed & 1));
	bool rotorDue = rotor && now.rotorPosition != target.orbitalPosition;
	if (c.sw == Switch::Diseqc12 && rotorDue && (target.rotorIndex < 1 || target.rotorIndex > 255)) {
		p.error = "Für diesen Satelliten ist keine Motorposition gespeichert";
		return p;
	}

	if (switchDue || rotorDue) {
		if (now.tone != State::Tone::Off)
			b.tone(false, kAfterToneOff);
		bool fromOff = now.voltage == State::Voltage::Off || now.voltage == State::Voltage::Unknown;
		if (now.voltage != wantV && wantV != State::Voltage::Off)
			b.voltage(wantV, fromOff ? kAfterVoltageEnable : kAfterVoltageChange);

		if (switchDue && (committed || uncommitted)) {
			for (int r = 0; r <= c.repeats; r++) {
				bool rep = r > 0;
				auto com = committedCmd(target.committed, target.horizontal, p.highBand, rep);
				auto unc = uncommittedCmd(target.uncommitted, rep);
				if (uncommitted && c.order == Order::UncommittedFirst) {
					b.diseqc(unc, c.diseqcGapMs);
					b.diseqc(com, c.diseqcGapMs);
				} else if (uncommitted) {
					b.diseqc(com, c.diseqcGapMs);
					b.diseqc(unc, c.diseqcGapMs);
				} else
					b.diseqc(com, c.diseqcGapMs);
				if (r < c.repeats)
					b.sleep(kBetweenRepeats - c.diseqcGapMs);
			}
			p.after.committedCmd = comByte;
			p.after.uncommittedCmd = uncByte;
		}
		// tone burst after all DiSEqC, never repeated (neutrino setDiseqc)
		if (burst && switchDue) {
			b.burst(target.committed & 1, kAfterToneBurst);
			if (!committed)
				p.after.committedCmd = target.committed & 1;
		}

		if (rotorDue) {
			if (c.motorAt18V && p.after.voltage != State::Voltage::V18)
				b.voltage(State::Voltage::V18, fromOff ? kMotorFromOff : kBeforeMotor);
			if (c.sw == Switch::Diseqc12)
				b.diseqc(gotoStored(target.rotorIndex), kAfterLastDiseqc, true);
			else
				b.diseqc(gotoAngle(usalsWord(target.orbitalPosition, c.siteLatitude, c.siteLongitude)), kAfterLastDiseqc, true);
			p.moving = true;
			p.after.rotorPosition = target.orbitalPosition;
		}
	}

	if (p.after.voltage != wantV)
		b.voltage(wantV, kAfterFinalVoltage);
	if (p.after.tone != (wantTone ? State::Tone::On : State::Tone::Off))
		b.tone(wantTone, kAfterFinalTone);
	p.after.singleCable = Switch::None;
	p.after.userBand = -1;
	return p;
}

Plan standby(const Config &c, const State &now)
{
	Plan p;
	p.after = now;
	Builder b{p};
	if (isSingleCable(now.singleCable) && now.userBand >= 0) {
		if (now.voltage != State::Voltage::V13)
			b.voltage(State::Voltage::V13, kAfterVoltageChange);
		b.voltage(State::Voltage::V18, kScrRaise);
		b.diseqc(singleCableOff(now.singleCable, now.userBand, now.pin), kScrAfterCmd);
		b.voltage(State::Voltage::V13, kAfterLastDiseqc);
	}
	(void)c;
	if (now.tone != State::Tone::Off)
		b.tone(false, 0);
	b.voltage(State::Voltage::Off, 0);
	p.after = State();
	p.after.voltage = State::Voltage::Off;
	p.after.tone = State::Tone::Off;
	return p;
}

} // namespace sec
} // namespace evo
