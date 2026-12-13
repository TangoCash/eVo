// Tuner configuration (neutrino import, JSON → sec) and PAT/PMT parsing.
#include "../modules/dvb/tunercfg.h"
#include "../lib/psi.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>

using namespace evo;

static int failed = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failed++; } } while (0)

// the test bench's frontend.conf (hd51, two tuners on a JESS multiswitch,
// Astra 19.2 on position A, Hot Bird 13.0 on B)
static const char *kConf =
	"fe0_0_diseqcRepeats=1\nfe0_0_diseqcType=8\nfe0_0_diseqc_order=0\nfe0_0_mode=1\nfe0_0_master=0\n"
	"fe0_0_position_130=130,1,-1,-1,0,0,9750,10600,11700,1,0,1\n"
	"fe0_0_position_192=192,0,-1,-1,0,0,9750,10600,11700,1,0,1\n"
	"fe0_0_satellites=130,192\nfe0_0_uni_freq=1056\nfe0_0_uni_pin=0\nfe0_0_uni_scr=6\nfe0_0_use_usals=0\n"
	"fe0_1_diseqcType=8\nfe0_1_mode=1\nfe0_1_uni_freq=1092\nfe0_1_uni_pin=0\nfe0_1_uni_scr=7\n"
	"fe0_1_position_192=192,0,-1,-1,0,0,9750,10600,11700,1,0,1\n"
	// an older file: keys without the adapter, DiSEqC 1.1 with a cascade
	"fe2_diseqcType=4\nfe2_mode=3\nfe2_master=0\nfe2_diseqc_order=1\n"
	"fe2_position_282=282,-1,2,1,0,0,9750,10600,11700,1,0,1\n"
	"fe2_position_235=235,-1,1,-1,0,0,10750,10750,11700,1,0,1\n";

static std::map<std::string, std::string> conf()
{
	char tmpl[] = "/tmp/evo-feconf-XXXXXX";
	int fd = mkstemp(tmpl);
	CHECK(fd >= 0);
	CHECK(write(fd, kConf, strlen(kConf)) == (ssize_t)strlen(kConf));
	close(fd);
	auto m = dvb::readKeyValueFile(tmpl);
	unlink(tmpl);
	return m;
}

static void testImport()
{
	auto m = conf();
	Json::Value c = dvb::importNeutrino(m, 0, 0);
	CHECK(c["mode"].asString() == "sat");
	CHECK(c["switch"].asString() == "jess");
	CHECK(c["unicable"]["userBand"].asInt() == 7);
	CHECK(c["unicable"]["frequency"].asInt() == 1056);
	CHECK(!c["unicable"].isMember("pin")); // 0 = no PIN for neutrino
	CHECK(c["lnbs"].size() == 2);
	const Json::Value *astra = dvb::lnbFor(c, 192), *hotbird = dvb::lnbFor(c, 130);
	CHECK(astra && (*astra)["input"].asInt() == 0 && (*astra)["lnb"].asString() == "universal");
	CHECK(hotbird && (*hotbird)["input"].asInt() == 1);
	CHECK(!dvb::lnbFor(c, 282));

	CHECK(dvb::importNeutrino(m, 0, 1)["unicable"]["userBand"].asInt() == 8);
	CHECK(dvb::importNeutrino(m, 0, 3).isNull());
	CHECK(dvb::importNeutrino(m, 1, 0).isNull());

	Json::Value old = dvb::importNeutrino(m, 0, 2);
	CHECK(old["mode"].asString() == "loop" && old["loopFrom"].asInt() == 0);
	CHECK(old["switch"].asString() == "diseqc-1.1");
	CHECK(old["order"].asString() == "committed-first");
	const Json::Value *e282 = dvb::lnbFor(old, 282), *e235 = dvb::lnbFor(old, 235);
	CHECK(e282 && (*e282)["input"].asInt() == 1 * 4 + 2);
	CHECK(e235 && (*e235)["input"].asInt() == 1 && (*e235)["lnb"].asString() == "single" && (*e235)["lofLow"].asInt() == 10750);
	sec::Target t = dvb::secTarget(old, *e282);
	CHECK(t.uncommitted == 1 && t.committed == 2);
}

static void testPlan()
{
	auto m = conf();
	Json::Value c = dvb::importNeutrino(m, 0, 0);
	sec::Config sc = dvb::secConfig(c);
	CHECK(sc.sw == sec::Switch::Jess && sc.userBand == 6 && sc.ubFreqMHz == 1056 && sc.pin == -1);

	// Das Erste HD: 11494 H on Astra (low band), position A;
	// Hot Bird 11034 V (low band), position B
	sec::Target t = dvb::secTarget(c, *dvb::lnbFor(c, 192));
	t.frequency = 11494000;
	t.horizontal = true;
	sec::Plan p = sec::plan(sc, t);
	CHECK(p.ok());
	CHECK(p.tuneFrequency == 1056000); // the user band
	bool found = false;
	for (auto &s : p.steps)
		if (s.kind == sec::Step::Kind::Diseqc && s.msg.size() == 4 && s.msg[0] == 0x70) {
			// T = 11494 − 9750 − 100 = 1644 = 0x66c; UB 7 (6), position A, H, low
			CHECK(s.msg[1] == ((6 << 3) | 0x6));
			CHECK(s.msg[2] == 0x6c);
			CHECK(s.msg[3] == 0x02);
			found = true;
		}
	CHECK(found);

	sec::Target hb = dvb::secTarget(c, *dvb::lnbFor(c, 130));
	hb.frequency = 11034000;
	hb.horizontal = false;
	sec::Plan p2 = sec::plan(sc, hb, p.after);
	CHECK(p2.ok());
	for (auto &s : p2.steps)
		if (s.kind == sec::Step::Kind::Diseqc && s.msg.size() == 4 && s.msg[0] == 0x70) {
			// T = 11034 − 9750 − 100 = 1184 = 0x4a0; position B, V, low
			CHECK(s.msg[1] == ((6 << 3) | 0x4));
			CHECK(s.msg[2] == 0xa0);
			CHECK(s.msg[3] == (1 << 2));
		}
}

static void testPsi()
{
	// PAT: TS 0x0401, programs 0x6dca → 0x0064, 0x6dcb → 0x00c8 (CRC not checked here)
	std::vector<uint8_t> pat = {0x00, 0xb0, 0x11, 0x04, 0x01, 0xc1, 0x00, 0x00,
				    0x6d, 0xca, 0xe0, 0x64, 0x6d, 0xcb, 0xe0, 0xc8, 0, 0, 0, 0};
	CHECK(dvb::patPmtPid(pat, 0x6dca) == 0x64);
	CHECK(dvb::patPmtPid(pat, 0x6dcb) == 0xc8);
	CHECK(dvb::patPmtPid(pat, 0x1234) == 0);

	// PMT of sid 0x283d: PCR 0x1ff, CA 0x1830 in the program info,
	// H.264 0x1ff, MPEG audio 0x200 "deu", AC3 (0x06 + 0x6a) 0x206 "deu",
	// teletext 0x20c
	std::vector<uint8_t> b = {0x02, 0xb0, 0x00, 0x28, 0x3d, 0xc1, 0x00, 0x00, 0xe1, 0xff, 0xf0, 0x06,
				  0x09, 0x04, 0x18, 0x30, 0xe6, 0x00,
				  0x1b, 0xe1, 0xff, 0xf0, 0x00,
				  0x04, 0xe2, 0x00, 0xf0, 0x05, 0x0a, 0x03, 'd', 'e', 'u',
				  0x06, 0xe2, 0x06, 0xf0, 0x07, 0x6a, 0x00, 0x0a, 0x03, 'd', 'e', 'u',
				  0x06, 0xe2, 0x0c, 0xf0, 0x02, 0x56, 0x00};
	b.insert(b.end(), {0, 0, 0, 0});
	b[2] = uint8_t(b.size() - 3);
	dvb::Pmt pmt;
	CHECK(dvb::parsePmt(b, pmt));
	CHECK(pmt.sid == 0x283d && pmt.pcrPid == 0x1ff);
	CHECK(pmt.caids.size() == 1 && pmt.caids[0] == 0x1830);
	CHECK(pmt.video() && pmt.video()->pid == 0x1ff && pmt.video()->decoderType == 1);
	const dvb::PmtStream *a = pmt.audio({"deu"});
	CHECK(a && a->pid == 0x200 && a->decoderType == 1 && a->language == "deu");
	int ac3 = 0, ttx = 0;
	for (auto &s : pmt.streams) {
		if (s.pid == 0x206 && s.kind == dvb::PmtStream::Kind::Audio && s.decoderType == 0) ac3++;
		if (s.pid == 0x20c && s.kind == dvb::PmtStream::Kind::Teletext) ttx++;
	}
	CHECK(ac3 == 1 && ttx == 1);
}

int main()
{
	testImport();
	testPlan();
	testPsi();
	if (failed) {
		fprintf(stderr, "dvb: %d checks failed\n", failed);
		return 1;
	}
	printf("dvb: all checks passed\n");
	return 0;
}
