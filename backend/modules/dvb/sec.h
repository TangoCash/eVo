// Satellite equipment control: what has to go down the cable before a
// satellite tuner can lock — LNB voltage and 22 kHz tone, DiSEqC 1.0/1.1
// switches, tone burst, DiSEqC 1.2 / USALS positioners, and single-cable
// (Unicable I = EN 50494, Unicable II / JESS = EN 50607).
//
// Hardware independent: plan() turns a tuner configuration and a target
// transponder into a list of steps and the frequency the demodulator has to
// be tuned to. The frontend code executes the steps (FE_SET_TONE,
// FE_SET_VOLTAGE, FE_DISEQC_SEND_MASTER_CMD, FE_DISEQC_SEND_BURST, sleeps),
// so all of this is tested on the build host (backend/test/sec_test.cpp).
//
// Taken from:
//  - neutrino zapit/frontend.cpp: setDiseqc() (1.0/1.1, repeats, tone burst
//    last), sendEN50494TuningCommand(), sendEN50607TuningCommand(), the
//    unicable idle voltage, ODU power off on standby
//  - enigma2 lib/dvb/sec.cpp: tuning word and VCO rounding for both
//    single-cable standards (prepareSTelectronicSatCR / prepareRFmagicCSS),
//    EN 50607 with 64 positions, switching the previous user band off when
//    the user band changes, GotoXX table; lib/dvb/rotor_calc.cpp: USALS
//    hour angle.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace evo {
namespace sec {

/* ------------------------------------------------------------------ config */

enum class LnbType {
	Universal, // 9750/10600, switch 11700 (Ku band, two bands)
	Single,    // one LOF, no band switch (e.g. 10750 for 11.7–12.75 GHz)
	CBand,     // 5150, inverted spectrum
	Custom,    // lofLow/lofHigh/lofSwitch as given
};

struct Lnb {
	LnbType type = LnbType::Universal;
	// kHz; filled in by normalize() for the fixed types
	uint32_t lofLow = 9750000;
	uint32_t lofHigh = 10600000;
	uint32_t lofSwitch = 11700000;
	// Auto = 13 V vertical / 18 V horizontal, otherwise forced
	enum class Power { Auto, V13, V18, Off } power = Power::Auto;
	// Auto = 22 kHz in the high band
	enum class Tone { Auto, On, Off } tone = Tone::Auto;
	// 13/18 V raised by ~1 V for long cables (LNB_VOLTAGE_HIGH, where the
	// driver supports it)
	bool raisedVoltage = false;

	void normalize();
};

enum class Switch {
	None,       // LNB straight on the tuner
	ToneBurst,  // mini DiSEqC, position A/B
	Diseqc10,   // committed switch, 4 inputs
	Diseqc11,   // uncommitted (cascade) + committed, up to 64 inputs
	Diseqc12,   // positioner, stored positions (GotoNN)
	Usals,      // positioner, positions calculated from the site (GotoXX)
	Unicable,   // EN 50494: 8 user bands, positions A/B
	Jess,       // EN 50607: 32 user bands, 64 positions
};

enum class Order {
	CommittedFirst,   // 1.1: committed, then uncommitted
	UncommittedFirst, // 1.1: uncommitted, then committed (neutrino's default)
};

struct Config {
	Switch sw = Switch::None;
	// DiSEqC 1.1 / 1.0: how often the commands are repeated (0–3); repeats
	// go out with framing byte 0xE1 ("repeated transmission")
	int repeats = 0;
	Order order = Order::UncommittedFirst;
	// additional tone burst after the DiSEqC commands (1.0 + mini switch)
	bool toneBurstAfter = false;
	// wait after each DiSEqC command, ms (spec: > 15)
	int diseqcGapMs = 100;

	// single cable
	int userBand = 0;       // 0-based: UB1 = 0 (EN 50494: 0–7, EN 50607: 0–31)
	uint32_t ubFreqMHz = 0; // centre frequency of the user band
	int pin = -1;           // 0–255 for PIN-protected (MDU) installations

	// positioner
	double siteLatitude = 0;  // degrees, north positive
	double siteLongitude = 0; // degrees, east positive
	bool motorAt18V = true;   // drive the motor with 18 V (faster)
};

/* ------------------------------------------------------------------ target */

struct Target {
	int orbitalPosition = 0;  // tenths of a degree, east positive (192 = 19.2°E)
	uint32_t frequency = 0;   // kHz, as broadcast (e.g. 11836000)
	bool horizontal = false;  // horizontal / circular left
	Lnb lnb;

	// switch input for this satellite
	int committed = 0;   // 1.0: port 0–3 (A–D); tone burst: 0 = A, 1 = B
	int uncommitted = 0; // 1.1: input 0–15 of the cascade
	int position = 0;    // single cable: 0 = A / first position (EN 50607: 0–63)
	int rotorIndex = 0;  // DiSEqC 1.2: stored position 1–255
};

/* ------------------------------------------------------------------- state */

/** What the frontend has already sent — plan() leaves out what is set. */
struct State {
	enum class Voltage { Unknown, Off, V13, V18 } voltage = Voltage::Unknown;
	enum class Tone { Unknown, Off, On } tone = Tone::Unknown;
	// last switch command, so a zap on the same input skips the DiSEqC
	// (-1 = unknown)
	int committedCmd = -1;
	int uncommittedCmd = -1;
	// single cable: the user band in use, to switch it off when it changes
	int userBand = -1;
	Switch singleCable = Switch::None;
	int pin = -1;
	// positioner: where the dish points (tenths of a degree), INT32_MIN = unknown
	int rotorPosition = INT32_MIN;
};

/* ------------------------------------------------------------------- steps */

struct Step {
	enum class Kind { Voltage, Tone, Diseqc, Burst, Sleep } kind;
	int value = 0;            // Voltage: 0 off/13/18; Tone: 0/1; Burst: 0 A/1 B; Sleep: ms
	std::vector<uint8_t> msg; // Diseqc
	bool rotor = false;       // Diseqc: a positioner command (moving takes seconds)
};

struct Plan {
	std::vector<Step> steps;
	uint32_t tuneFrequency = 0; // kHz for the demodulator (IF, or the user band)
	bool inversion = false;     // spectrum inverted (C band)
	bool highBand = false;
	bool moving = false;        // a positioner was told to move
	State after;                // state after the steps
	std::string error;          // set when the target cannot be reached
	bool ok() const { return error.empty(); }
};

Plan plan(const Config &c, const Target &t, const State &now = State());

/** Leaving a single-cable installation (standby, tuner off): the user band
 *  is switched off, so other receivers on the cable can use it. */
Plan standby(const Config &c, const State &now);

/* ------------------------------------------------ the telegrams themselves */

std::vector<uint8_t> committedCmd(int port, bool horizontal, bool highBand, bool repeated = false);
std::vector<uint8_t> uncommittedCmd(int input, bool repeated = false);
std::vector<uint8_t> gotoStored(int index);              // E0 31 6B nn
std::vector<uint8_t> gotoAngle(uint16_t usalsWord);      // E0 31 6E hh ll
std::vector<uint8_t> stopMotor();                        // E0 31 60

struct SingleCable {
	std::vector<uint8_t> msg;
	uint32_t tuneFrequency = 0; // kHz
	std::string error;
};
/** EN 50494 ODU_ChannelChange (0x5A) / ODU_ChannelChange_PIN (0x5C). */
SingleCable en50494(int userBand, uint32_t ubFreqMHz, uint32_t ifKHz, bool horizontal, bool highBand, int position, int pin);
/** EN 50607 ODU_Channel_change (0x70) / _PIN (0x71). */
SingleCable en50607(int userBand, uint32_t ubFreqMHz, uint32_t ifKHz, bool horizontal, bool highBand, int position, int pin);
/** ODU power off for one user band (both standards). */
std::vector<uint8_t> singleCableOff(Switch standard, int userBand, int pin);

/** USALS: the GotoXX word for a satellite seen from the site (bits 15–12:
 *  0xE east / 0xD west, then the angle in BCD-like 1/16 steps). */
uint16_t usalsWord(int orbitalPosition, double siteLatitude, double siteLongitude);
/** the polar-mount hour angle behind it, degrees (for the UI) */
double usalsHourAngle(int orbitalPosition, double siteLatitude, double siteLongitude);

} // namespace sec
} // namespace evo
