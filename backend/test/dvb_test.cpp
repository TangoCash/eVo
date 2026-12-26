// Tuner configuration (neutrino import, JSON → sec) and PAT/PMT parsing.
#include "../modules/dvb/tunercfg.h"
#include "../lib/bitstream.h"
#include "../lib/psi.h"
#include "../modules/dvb/scan.h"

#include <linux/dvb/frontend.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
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

static void testBitstream()
{
	using namespace evo::player;
	std::map<std::string, std::string> f = {{"/proc/stb/audio/ac3", "passthrough"}, {"/proc/stb/audio/dts", "downmix"}};
	auto read = [&](const std::string &p) { return f.count(p) ? f[p] : std::string(); };
	CHECK(passedThrough(codedOf(0), read));
	CHECK(passedThrough(codedOf(0x22), read)); // no ac3plus: as ac3
	CHECK(!passedThrough(codedOf(1), read));   // MPEG is PCM on the way out
	CHECK(!passedThrough(codedOf(2), read));
	CHECK(passedThrough(codedOf(std::string("AC3")), read));
	CHECK(!passedThrough(codedOf(std::string("IPCM")), read));
	f["/proc/stb/audio/ac3plus"] = "downmix";
	CHECK(!passedThrough(codedOf(std::string("EAC3")), read));
	f["/proc/stb/audio/ac3plus"] = "force_ac3";
	CHECK(passedThrough(codedOf(0x22), read));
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
	// AC3 preferred: within the language only
	a = pmt.audio({"deu"}, true);
	CHECK(a && a->pid == 0x206 && a->decoderType == 0);
	a = pmt.audio({"eng"}, true); // no such language: the first one's
	CHECK(a && a->pid == 0x206);
	for (auto &s : pmt.streams)
		if (s.pid == 0x206)
			s.language = "eng";
	a = pmt.audio({"deu"}, true);
	CHECK(a && a->pid == 0x200);
	for (auto &s : pmt.streams)
		if (s.pid == 0x206) {
			s.language = "deu";
			s.audioDescription = true;
		}
	a = pmt.audio({"deu"}, true);
	CHECK(a && a->pid == 0x200);
}

/** a section with its length filled in and four bytes of (unchecked) CRC */
static std::vector<uint8_t> section(std::vector<uint8_t> v)
{
	v.insert(v.end(), {0, 0, 0, 0});
	size_t len = v.size() - 3;
	v[1] = (uint8_t)(0xb0 | (len >> 8));
	v[2] = (uint8_t)(len & 0xff);
	return v;
}

static void testScan()
{
	using namespace evo::dvb::scan;
	// SDT actual: ZDF HD (tsid 0x3f3, onid 1, sid 0x2b66, HD, free) and a
	// scrambled radio service
	std::vector<uint8_t> sdt = {0x42, 0, 0, 0x03, 0xf3, 0xc1, 0x00, 0x00, 0x00, 0x01, 0xff,
				    0x2b, 0x66, 0xfc, 0x80, 14, 0x48, 12, 0x19, 3, 'Z', 'D', 'F', 6, 'Z', 'D', 'F', ' ', 'H', 'D',
				    0x00, 0x20, 0xfc, 0x90, 10, 0x48, 8, 0x02, 1, 'X', 4, 'R', 'a', 'd', 'i'};
	SdtSection sd;
	CHECK(parseSdt(section(sdt), sd));
	CHECK(sd.tsid == 0x3f3 && sd.onid == 1 && sd.number == 0 && sd.last == 0);
	CHECK(sd.services.size() == 2);
	if (sd.services.size() == 2) {
		CHECK(sd.services[0].sid == 0x2b66 && sd.services[0].type == 0x19 && !sd.services[0].scrambled);
		CHECK(sd.services[0].name == "ZDF HD" && sd.services[0].provider == "ZDF");
		CHECK(sd.services[1].sid == 0x20 && sd.services[1].scrambled && isRadio(sd.services[1].type));
		CHECK(sd.services[1].name == "Radi");
	}
	CHECK(isTvOrRadio(0x19) && !isTvOrRadio(0x0c));
	// no selector: Latin-1 as neutrino reads it ("Español", "TÉCNICO")
	std::vector<uint8_t> sdt2 = {0x42, 0, 0, 0x04, 0x22, 0xc1, 0x00, 0x00, 0x00, 0x01, 0xff,
				     0x75, 0x9b, 0xfc, 0x80, 17, 0x48, 15, 0x01, 0, 12, 'M', '+', 'C', 'i', 'n', 'e', ' ', 'E', 's', 'p', 'a', 0xf1};
	CHECK(parseSdt(section(sdt2), sd) && sd.services.size() == 1);
	if (sd.services.size() == 1)
		CHECK(sd.services[0].name == "M+Cine Espa\xc3\xb1");
	CHECK(!parseSdt(section({0x4e, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8}), sd)); // an EIT
	{ // a table of two sections, the second one first; then a new version
		auto part = [](uint8_t version, uint8_t number, uint8_t sid) {
			return section({0x42, 0, 0, 0x04, 0x22, (uint8_t)(0xc1 | version << 1), number, 1, 0x00, 0x01, 0xff, 0x00, sid, 0xfc, 0x80, 5, 0x48, 3, 0x01, 0, 0});
		};
		evo::dvb::SdtTable t;
		auto add = [&t](const std::vector<uint8_t> &s) { return t.add(s.data(), s.size()); };
		CHECK(!add(part(3, 1, 2)) && !add(part(3, 1, 2)));
		CHECK(add(part(3, 0, 1)) && t.tsid() == 0x422 && t.onid() == 1);
		CHECK(t.services().size() == 2 && t.services()[0].sid == 1 && t.services()[1].sid == 2);
		CHECK(!add(part(3, 0, 1))); // told once
		CHECK(!add(part(4, 0, 9)));
		CHECK(add(part(4, 1, 8)) && t.services()[0].sid == 9);
	}

	// NIT actual: a DVB-S2 transponder 11743 V 27500 3/4 8PSK at 19.2E
	std::vector<uint8_t> nit = {0x40, 0, 0, 0x00, 0x01, 0xc1, 0x00, 0x00, 0xf0, 0x00, 0xf0, 19,
				    0x04, 0x01, 0x00, 0x01, 0xf0, 13,
				    0x43, 11, 0x01, 0x17, 0x43, 0x00, 0x01, 0x92, 0xa6, 0x02, 0x75, 0x00, 0x03};
	NitSection ns;
	CHECK(parseNit(section(nit), ns));
	CHECK(ns.networkId == 1 && ns.transponders.size() == 1);
	if (ns.transponders.size() == 1) {
		const auto &tp = ns.transponders[0];
		CHECK(tp.frequency == 11743000 && tp.symbolRate == 27500000);
		CHECK(tp.orbitalPosition == 192 && tp.polarization == evo::services::Transponder::Pol::V);
		CHECK(tp.delivery == evo::services::Transponder::Delivery::DvbS2);
		CHECK(tp.modulation == PSK_8 && tp.fec == FEC_3_4);
		CHECK(tp.tsid == 0x401 && tp.onid == 1);
		CHECK(describe(tp) == "19.2E 11743 V 27500");
	}

	// satellites.xml (enigma2's format)
	char path[] = "/tmp/evo-sat-test-XXXXXX";
	int fd = mkstemp(path);
	const char *xml = "<?xml version=\"1.0\"?>\n<satellites>\n"
			  "<sat name=\"13.0E Hot Bird\" flags=\"1\" position=\"130\">\n"
			  "<transponder frequency=\"10719000\" symbol_rate=\"27500000\" polarization=\"1\" fec_inner=\"3\" system=\"0\" modulation=\"1\"/>\n</sat>\n"
			  "<sat name=\"19.2E Astra\" flags=\"1\" position=\"192\">\n"
			  "<transponder frequency=\"10714000\" symbol_rate=\"22000000\" polarization=\"0\" fec_inner=\"2\" system=\"1\" modulation=\"2\"/>\n"
			  "<transponder frequency=\"10744000\" symbol_rate=\"22000000\" polarization=\"0\" fec_inner=\"4\" system=\"0\" modulation=\"1\"/>\n"
			  "</sat>\n</satellites>\n";
	CHECK(write(fd, xml, strlen(xml)) == (ssize_t)strlen(xml));
	close(fd);
	auto v = satellitesXml(path, 192);
	CHECK(v.size() == 2);
	if (v.size() == 2) {
		CHECK(v[0].frequency == 10714000 && v[0].symbolRate == 22000000 && v[0].polarization == evo::services::Transponder::Pol::H);
		CHECK(v[0].delivery == evo::services::Transponder::Delivery::DvbS2 && v[0].modulation == PSK_8 && v[0].fec == FEC_2_3);
		CHECK(v[1].delivery == evo::services::Transponder::Delivery::DvbS && v[1].modulation == QPSK && v[1].fec == FEC_5_6);
		CHECK(v[0].orbitalPosition == 192);
	}
	CHECK(satellitesXml(path, 282).empty());
	unlink(path);

	// NIT with a cable (346 MHz, 6900 kS/s, QAM64, FEC auto) and a
	// terrestrial delivery descriptor (562 MHz, 8 MHz, 64-QAM)
	std::vector<uint8_t> nit2 = {0x40, 0, 0, 0x00, 0x02, 0xc1, 0x00, 0x00, 0xf0, 0x00, 0xf0, 38,
				     0x00, 0x05, 0x00, 0x85, 0xf0, 13,
				     0x44, 11, 0x03, 0x46, 0x00, 0x00, 0xff, 0xf2, 0x03, 0x00, 0x69, 0x00, 0x00,
				     0x00, 0x06, 0x22, 0x0a, 0xf0, 13,
				     0x5a, 11, 0x03, 0x59, 0x8b, 0x40, 0x1f, 0x80, 0x00, 0xff, 0xff, 0xff, 0xff};
	CHECK(parseNit(section(nit2), ns));
	CHECK(ns.transponders.size() == 2);
	if (ns.transponders.size() == 2) {
		const auto &c = ns.transponders[0];
		CHECK(c.delivery == evo::services::Transponder::Delivery::DvbC);
		CHECK(c.frequency == 346000 && c.symbolRate == 6900000 && c.modulation == QAM_64 && c.fec == -1);
		CHECK(c.tsid == 5 && c.onid == 0x85);
		CHECK(describe(c) == "DVB-C 346.0 MHz 6900");
		const auto &t = ns.transponders[1];
		CHECK(t.delivery == evo::services::Transponder::Delivery::DvbT);
		CHECK(t.frequency == 562000 && t.bandwidth == 8000000 && t.modulation == QAM_64);
		CHECK(t.tsid == 6 && t.onid == 0x220a);
		CHECK(describe(t) == "DVB-T 562.0 MHz (K32)");
	}

	// cables.xml and terrestrial.xml (enigma2's format)
	char cpath[] = "/tmp/evo-cab-test-XXXXXX";
	fd = mkstemp(cpath);
	const char *cx = "<?xml version=\"1.0\" encoding=\"iso-8859-1\"?>\n<cables>\n"
			 "<cable name=\"KMS Muenchen\" satfeed=\"true\" flags=\"9\">\n"
			 "<transponder frequency=\"113000\" symbol_rate=\"6900000\" fec_inner=\"0\" modulation=\"3\"/>\n"
			 "<transponder frequency=\"121000\" symbol_rate=\"6900000\" fec_inner=\"0\" modulation=\"5\"/>\n"
			 "</cable>\n<cable name=\"leer\"/>\n</cables>\n";
	CHECK(write(fd, cx, strlen(cx)) == (ssize_t)strlen(cx));
	close(fd);
	auto cr = regionsXml(cpath, "cable");
	CHECK(cr.size() == 1);
	if (cr.size() == 1) {
		CHECK(cr[0].name == "KMS Muenchen" && cr[0].transponders.size() == 2 && cr[0].bothSystems.size() == 2);
		CHECK(cr[0].transponders[0].frequency == 113000 && cr[0].transponders[0].modulation == QAM_64);
		CHECK(cr[0].transponders[1].modulation == QAM_256 && !cr[0].bothSystems[1]);
	}
	unlink(cpath);
	char tpath[] = "/tmp/evo-ter-test-XXXXXX";
	fd = mkstemp(tpath);
	const char *tx = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<locations>\n"
			 "<terrestrial name=\"Saarland: DVB-T2\" flags=\"1\" countrycode=\"DEU\" system=\"1\">\n"
			 "<transponder centre_frequency=\"562000000\" bandwidth=\"0\" constellation=\"2\" inversion=\"2\"/>\n</terrestrial>\n"
			 "<terrestrial name=\"Berlin: DVB-T/T2\" flags=\"1\">\n"
			 "<transponder centre_frequency=\"506000000\" system=\"0\" bandwidth=\"1\" constellation=\"1\"/>\n"
			 "<transponder centre_frequency=\"522000000\" bandwidth=\"3\" constellation=\"3\"/>\n</terrestrial>\n"
			 "</locations>\n";
	CHECK(write(fd, tx, strlen(tx)) == (ssize_t)strlen(tx));
	close(fd);
	auto tr = regionsXml(tpath, "terrestrial");
	CHECK(tr.size() == 2);
	if (tr.size() == 2) {
		const auto &a = tr[0].transponders[0];
		CHECK(a.frequency == 562000 && a.bandwidth == 8000000 && a.modulation == QAM_64);
		CHECK(a.delivery == evo::services::Transponder::Delivery::DvbT2 && !tr[0].bothSystems[0]);
		CHECK(tr[1].transponders.size() == 2);
		if (tr[1].transponders.size() == 2) {
			CHECK(tr[1].transponders[0].delivery == evo::services::Transponder::Delivery::DvbT && tr[1].transponders[0].bandwidth == 7000000);
			CHECK(tr[1].bothSystems[1] && tr[1].transponders[1].bandwidth == 0 && tr[1].transponders[1].modulation == -1);
		}
	}
	CHECK(regionsXml(tpath, "cable").empty());
	unlink(tpath);
	auto fc = fullBand("cable"), ft = fullBand("terrestrial");
	CHECK(fc.transponders.size() == 94 && fc.transponders.front().frequency == 113000 && fc.transponders.back().frequency == 857000);
	CHECK(ft.transponders.size() == 8 + 49 && ft.bothSystems.size() == ft.transponders.size() && ft.bothSystems[0]);
	CHECK(describe(ft.transponders[0]) == "DVB-T2 177.5 MHz (K5)" && describe(ft.transponders.back()) == "DVB-T2 858.0 MHz (K69)");
}

int main()
{
	testImport();
	testPlan();
	testBitstream();
	testPsi();
	testScan();
	if (failed) {
		fprintf(stderr, "dvb: %d checks failed\n", failed);
		return 1;
	}
	printf("dvb: all checks passed\n");
	return 0;
}
