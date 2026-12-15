// Host test of the satellite equipment control (modules/dvb/sec.cpp).
// Telegram vectors worked out from EN 50494 / EN 50607 and checked against
// neutrino's formulas; USALS words computed with enigma2's own rotor_calc.cpp.
#include "../modules/dvb/sec.h"

#include <cstdio>
#include <iostream>
#include <sstream>

using namespace evo::sec;

static int failures = 0;
#define CHECK(c)                                                                         \
	do {                                                                                 \
		if (!(c)) {                                                                      \
			std::cerr << __FILE__ << ":" << __LINE__ << ": FAILED: " #c "\n";            \
			failures++;                                                                  \
		}                                                                                \
	} while (0)

static std::string hex(const std::vector<uint8_t> &m)
{
	std::string s;
	char b[4];
	for (auto x : m) {
		snprintf(b, sizeof(b), "%s%02X", s.empty() ? "" : " ", x);
		s += b;
	}
	return s;
}
#define CHECK_MSG(m, want)                                                               \
	do {                                                                                 \
		std::string got_ = hex(m);                                                       \
		if (got_ != want) {                                                              \
			std::cerr << __FILE__ << ":" << __LINE__ << ": FAILED: " << got_ << " != " << want << "\n"; \
			failures++;                                                                  \
		}                                                                                \
	} while (0)

/* the plan as one line: V18 S20 D[E0 10 38 F7] B0 T1 … */
static std::string trace(const Plan &p)
{
	std::ostringstream o;
	for (const auto &s : p.steps) {
		if (o.tellp() > 0)
			o << ' ';
		switch (s.kind) {
		case Step::Kind::Voltage: o << 'V' << s.value; break;
		case Step::Kind::Tone: o << 'T' << s.value; break;
		case Step::Kind::Burst: o << 'B' << s.value; break;
		case Step::Kind::Sleep: o << 'S' << s.value; break;
		case Step::Kind::Diseqc: o << (s.rotor ? "M[" : "D[") << hex(s.msg) << ']'; break;
		}
	}
	return o.str();
}

static Target tp(uint32_t mhz, bool h, int orbital = 192)
{
	Target t;
	t.frequency = mhz * 1000;
	t.horizontal = h;
	t.orbitalPosition = orbital;
	return t;
}

int main()
{
	/* ---- DiSEqC telegrams */
	CHECK_MSG(committedCmd(1, true, true), "E0 10 38 F7");   // port B, H, high band
	CHECK_MSG(committedCmd(3, false, false), "E0 10 38 FC"); // port D, V, low band
	CHECK_MSG(committedCmd(0, false, false, true), "E1 10 38 F0");
	CHECK_MSG(uncommittedCmd(5), "E0 10 39 F5");
	CHECK_MSG(gotoStored(12), "E0 31 6B 0C");
	CHECK_MSG(stopMotor(), "E0 31 60");

	/* ---- EN 50494 */
	{
		// 11836 H (high band, IF 1236), UB1 @ 1210 MHz: T = (1236+1210)/4 - 350 = 262
		SingleCable r = en50494(0, 1210, 1236000, true, true, 0, -1);
		CHECK(r.error.empty());
		CHECK_MSG(r.msg, "E0 10 5A 0D 06");
		CHECK(r.tuneFrequency == 1212000); // 4 MHz raster: the LNB lands 2 MHz off the UB centre
		// 11494 V (low band, IF 1744), UB4 @ 1680, position B: T = 856 - 350 = 506
		r = en50494(3, 1680, 1744000, false, false, 1, -1);
		CHECK_MSG(r.msg, "E0 10 5A 71 FA");
		CHECK(r.tuneFrequency == 1680000);
		// with PIN
		r = en50494(3, 1680, 1744000, false, false, 1, 0x42);
		CHECK_MSG(r.msg, "E0 10 5C 71 FA 42");
		CHECK(!en50494(8, 1210, 1236000, true, true, 0, -1).error.empty()); // only 8 UBs
		CHECK(!en50494(0, 1210, 1236000, true, true, 2, -1).error.empty()); // only A/B
		CHECK_MSG(singleCableOff(Switch::Unicable, 3, -1), "E0 10 5A 60 00");
	}

	/* ---- EN 50607 (JESS) */
	{
		// 11836 H high band, IF 1236: T = 1136 = 0x470; UB6, position 3 (index 2)
		SingleCable r = en50607(5, 1420, 1236000, true, true, 2, -1);
		CHECK(r.error.empty());
		CHECK_MSG(r.msg, "70 2C 70 0B");
		CHECK(r.tuneFrequency == 1420000);
		r = en50607(5, 1420, 1236000, true, true, 2, 0x42);
		CHECK_MSG(r.msg, "71 2C 70 0B 42");
		// 64 positions, 32 user bands
		r = en50607(31, 1420, 1236000, false, false, 63, -1);
		CHECK_MSG(r.msg, "70 FC 70 FC");
		CHECK(!en50607(32, 1420, 1236000, true, true, 0, -1).error.empty());
		CHECK(!en50607(0, 1420, 1236000, true, true, 64, -1).error.empty());
		CHECK_MSG(singleCableOff(Switch::Jess, 5, -1), "70 28 00 00");
	}

	/* ---- USALS against enigma2's rotor_calc.cpp */
	{
		struct {
			int orb;
			double lat, lon;
			uint16_t word;
		} ref[] = {
			{192, 52.52, 13.40, 0xE066}, {130, 52.52, 13.40, 0xD006}, {282, 52.52, 13.40, 0xE105},
			{-300, 52.52, 13.40, 0xD2F5}, {-50, 52.52, 13.40, 0xD143}, {4, 48.14, 11.58, 0xD0C6},
			{235, 47.37, 8.54, 0xE10A}, {-610, 40.42, -3.70, 0xD3F3}, {1560, -33.87, 151.21, 0xD058},
			{1600, -33.87, 151.21, 0xD0A0}, {1520, -33.87, 151.21, 0xD00E},
		};
		for (const auto &r : ref) {
			uint16_t w = usalsWord(r.orb, r.lat, r.lon);
			if (w != r.word) {
				fprintf(stderr, "USALS %d from %.2f/%.2f: %04X, enigma2 %04X (hour angle %.4f)\n", r.orb, r.lat, r.lon, w, r.word, usalsHourAngle(r.orb, r.lat, r.lon));
				failures++;
			}
		}
		CHECK_MSG(gotoAngle(0xE066), "E0 31 6E E0 66");
	}

	/* ---- plans */
	{
		// LNB alone: voltage and tone only; a second zap on the same settings sends nothing
		Config c;
		Plan p = plan(c, tp(11836, true));
		CHECK(p.ok() && p.highBand && p.tuneFrequency == 1236000 && !p.inversion);
		CHECK(trace(p) == "V18 S10 T1 S10");
		CHECK(plan(c, tp(11837, true), p.after).steps.empty());
		CHECK(trace(plan(c, tp(11494, false), p.after)) == "V13 S10 T0 S10");

		// out of range
		CHECK(!plan(c, tp(13000, true)).ok());

		// DiSEqC 1.0, from power-on: tone off, voltage, command, final tone
		c.sw = Switch::Diseqc10;
		Target t = tp(11836, true);
		t.committed = 1;
		p = plan(c, t);
		CHECK(trace(p) == "T0 S25 V18 S200 D[E0 10 38 F7] S100 T1 S10");
		// same input, same band and polarisation: nothing to send
		CHECK(plan(c, t, p.after).steps.empty());
		// polarisation change: the committed byte changes, so it is sent again
		Target tv = tp(11494, false);
		tv.committed = 1;
		CHECK(trace(plan(c, tv, p.after)) == "T0 S25 V13 S75 D[E0 10 38 F4] S100");

		// repeats with E1 framing
		c.repeats = 1;
		CHECK(trace(plan(c, t)) == "T0 S25 V18 S200 D[E0 10 38 F7] S100 S20 D[E1 10 38 F7] S100 T1 S10");
		c.repeats = 0;

		// 1.0 plus tone burst after it
		c.toneBurstAfter = true;
		CHECK(trace(plan(c, t)) == "T0 S25 V18 S200 D[E0 10 38 F7] S100 B1 S50 T1 S10");
		c.toneBurstAfter = false;

		// DiSEqC 1.1 cascade, both orders
		c.sw = Switch::Diseqc11;
		t.uncommitted = 6;
		CHECK(trace(plan(c, t)) == "T0 S25 V18 S200 D[E0 10 39 F6] S100 D[E0 10 38 F7] S100 T1 S10");
		c.order = Order::CommittedFirst;
		CHECK(trace(plan(c, t)) == "T0 S25 V18 S200 D[E0 10 38 F7] S100 D[E0 10 39 F6] S100 T1 S10");

		// tone burst only
		Config tb;
		tb.sw = Switch::ToneBurst;
		Target tB = tp(11494, false);
		tB.committed = 1;
		p = plan(tb, tB);
		CHECK(trace(p) == "T0 S25 V13 S200 B1 S50");
		CHECK(plan(tb, tB, p.after).steps.empty());

		// DiSEqC 1.2: stored position, motor driven at 18 V, then back to 13 V
		Config m;
		m.sw = Switch::Diseqc12;
		Target tm = tp(11494, false, 130);
		tm.rotorIndex = 3;
		p = plan(m, tm);
		CHECK(p.moving);
		CHECK(trace(p) == "T0 S25 V13 S200 V18 S900 M[E0 31 6B 03] S100 V13 S10");
		CHECK(!plan(m, tm, p.after).moving); // already there
		tm.rotorIndex = 0;
		tm.orbitalPosition = 192;
		CHECK(!plan(m, tm, p.after).ok()); // no stored position

		// USALS
		m.sw = Switch::Usals;
		m.siteLatitude = 52.52;
		m.siteLongitude = 13.40;
		p = plan(m, tp(11836, true, 192));
		CHECK(trace(p) == "T0 S25 V18 S200 M[E0 31 6E E0 66] S100 T1 S10");

		// C band: inverted spectrum, one LOF
		Target cb = tp(3840, true);
		cb.lnb.type = LnbType::CBand;
		p = plan(Config(), cb);
		CHECK(p.ok() && p.inversion && p.tuneFrequency == 1310000 && !p.highBand);
	}

	/* ---- single-cable plans */
	{
		Config u;
		u.sw = Switch::Unicable;
		u.userBand = 0;
		u.ubFreqMHz = 1210;
		Plan p = plan(u, tp(11836, true));
		CHECK(p.ok() && p.tuneFrequency == 1212000 && p.inversion);
		CHECK(trace(p) == "T0 S25 V13 S200 V18 S20 D[E0 10 5A 0D 06] S120 V13 S10");
		// next zap: no idle setup, just the telegram
		Plan p2 = plan(u, tp(11494, false), p.after);
		// T = (1744 + 1210 + 2) / 4 - 350 = 389 = 0x185 (neutrino sendEN50494TuningCommand)
		CHECK(trace(p2) == "V18 S20 D[E0 10 5A 01 85] S120 V13 S10");
		// another user band: the old one is switched off first
		Config u2 = u;
		u2.userBand = 2;
		u2.ubFreqMHz = 1680;
		Plan p3 = plan(u2, tp(11494, false), p2.after);
		CHECK(trace(p3).rfind("V18 S20 D[E0 10 5A 00 00] S120 V13 S100 V18 S20 D[E0 10 5A ", 0) == 0);
		// standby frees the user band
		Plan s = standby(u2, p3.after);
		CHECK(trace(s) == "V18 S20 D[E0 10 5A 40 00] S120 V13 S100 V0");

		Config j;
		j.sw = Switch::Jess;
		j.userBand = 5;
		j.ubFreqMHz = 1420;
		Target t = tp(11836, true);
		t.position = 2;
		p = plan(j, t);
		CHECK(trace(p) == "T0 S25 V13 S200 V18 S20 D[70 2C 70 0B] S120 V13 S10");
		CHECK(p.tuneFrequency == 1420000);
	}

	std::cerr << (failures ? std::to_string(failures) + " check(s) failed\n" : "sec: all checks passed\n");
	return failures ? 1 : 0;
}
