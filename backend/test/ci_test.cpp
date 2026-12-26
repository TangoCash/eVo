// EN 50221 stack (modules/ca-ci/en50221): a simulated CAM talks to it
// SPDU by SPDU, as the /dev/ciN driver of the ARM boxes passes them.
#include "../modules/ca-ci/en50221.h"

#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace evo::ci;
using Bytes = std::vector<uint8_t>;

static int failed = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failed++; } } while (0)

static Bytes len(size_t n)
{
	uint8_t b[4];
	size_t l = buildLength(b, n);
	return Bytes(b, b + l);
}

static Bytes cat(std::initializer_list<Bytes> parts)
{
	Bytes v;
	for (const auto &p : parts)
		v.insert(v.end(), p.begin(), p.end());
	return v;
}

static Bytes apdu(uint32_t tag, const Bytes &body = {})
{
	return cat({{(uint8_t)(tag >> 16), (uint8_t)(tag >> 8), (uint8_t)tag}, len(body.size()), body});
}

static Bytes data(uint16_t nb, const Bytes &a)
{
	return cat({{0x90, 0x02, (uint8_t)(nb >> 8), (uint8_t)nb}, a});
}

static Bytes text(const std::string &s, uint32_t tag = 0x9F8803)
{
	return apdu(tag, Bytes(s.begin(), s.end()));
}

// the module's side: what the stack writes is collected
struct Cam {
	Stack st;
	std::vector<Bytes> out;
	int changes = 0;

	Cam()
	{
		st.write = [this](const Bytes &b) { out.push_back(b); };
		st.changed = [this] { changes++; };
		st.reset();
	}
	void send(const Bytes &b)
	{
		st.receive(b.data(), b.size());
	}
	Bytes take()
	{
		if (out.empty())
			return {};
		Bytes b = out.front();
		out.erase(out.begin());
		return b;
	}
	// open a session for a resource, check the response, return the number
	uint16_t open(uint32_t rid, uint8_t wantStatus = 0)
	{
		Bytes r = {(uint8_t)(rid >> 24), (uint8_t)(rid >> 16), (uint8_t)(rid >> 8), (uint8_t)rid};
		send(cat({{0x91, 0x04}, r}));
		Bytes b = take();
		CHECK(b.size() == 9);
		if (b.size() != 9)
			return 0;
		CHECK(b[0] == 0x92 && b[1] == 0x07 && b[2] == wantStatus);
		CHECK(Bytes(b.begin() + 3, b.begin() + 7) == r);
		return (uint16_t)(b[7] << 8 | b[8]);
	}
};

static void testLength()
{
	uint8_t b[4];
	size_t n;
	CHECK(buildLength(b, 5) == 1 && b[0] == 5);
	CHECK(buildLength(b, 127) == 1 && b[0] == 127);
	CHECK(buildLength(b, 128) == 2 && b[0] == 0x81 && b[1] == 0x80);
	CHECK(buildLength(b, 300) == 3 && b[0] == 0x82 && b[1] == 0x01 && b[2] == 0x2C);
	CHECK(parseLength(b, 3, n) == 3 && n == 300);
	CHECK(parseLength(b, 2, n) == 0); // cut short
	const uint8_t l81[] = {0x81, 0xC8};
	CHECK(parseLength(l81, 2, n) == 2 && n == 200);
	const uint8_t l1[] = {0x45};
	CHECK(parseLength(l1, 1, n) == 1 && n == 0x45);
}

static void testText()
{
	const uint8_t latin1[] = {'K', 0xE4, 's', 'e'};
	CHECK(dvbTextToUtf8(latin1, 4) == "K\xC3\xA4se");
	const uint8_t utf8[] = {0x15, 0xC3, 0xBC};
	CHECK(dvbTextToUtf8(utf8, 3) == "\xC3\xBC");
	const uint8_t latin9[] = {0x0B, 0xA4}; // ISO 8859-15: euro sign
	CHECK(dvbTextToUtf8(latin9, 2) == "\xE2\x82\xAC");
	const uint8_t sel10[] = {0x10, 0x00, 0x01, 0xF6};
	CHECK(dvbTextToUtf8(sel10, 4) == "\xC3\xB6");
	const uint8_t ucs2[] = {0x11, 0x00, 'A', 0x04, 0x10};
	CHECK(dvbTextToUtf8(ucs2, 5) == "A\xD0\x90");
	const uint8_t cyr[] = {0x01, 0xB0}; // ISO 8859-5
	CHECK(dvbTextToUtf8(cyr, 2) == "\xD0\x90");
	const uint8_t crlf[] = {'a', 0x8A, 'b', 0x86, 0x00};
	CHECK(dvbTextToUtf8(crlf, 5) == "a\nb");
}

static void testSession()
{
	Cam c;
	CHECK(!c.st.ready());

	// resource manager: profile enquiry right after the session opens
	uint16_t rm = c.open(0x00010041);
	CHECK(rm == 1);
	CHECK(c.take() == data(rm, apdu(0x9F8010)));
	// the module's profile → profile_change, then its enquiry → our profile
	c.send(data(rm, apdu(0x9F8011, {0x00, 0x01, 0x00, 0x41})));
	CHECK(c.take() == data(rm, apdu(0x9F8012)));
	c.send(data(rm, apdu(0x9F8010)));
	CHECK(c.take() == data(rm, apdu(0x9F8011, {0x00, 0x01, 0x00, 0x41, 0x00, 0x02, 0x00, 0x41, 0x00, 0x03, 0x00, 0x41,
		0x00, 0x24, 0x00, 0x41, 0x00, 0x40, 0x00, 0x41})));
	CHECK(c.out.empty());

	// a resource not offered (host control, CI+ content control): refused
	CHECK(c.open(0x00200041, 0xF0) == 0);
	CHECK(c.open(0x008C1001, 0xF0) == 0);

	// a ca_pmt before CA support is ready is kept
	Bytes pmt = apdu(0x9F8032, {0x03, 0x00, 0x2A, 0x01, 0x00, 0x00, 0x00, 0x00});
	c.st.sendCaPmt(pmt);
	CHECK(c.out.empty());

	// application information (version 3 opened, accepted as v1)
	uint16_t am = c.open(0x00020043);
	CHECK(am == 2);
	CHECK(c.take() == data(am, apdu(0x9F8020)));
	std::string nm = "AlphaCrypt \xE4";
	Bytes ai = {0x01, 0x17, 0x02, 0x01, 0x23, (uint8_t)nm.size()};
	ai.insert(ai.end(), nm.begin(), nm.end());
	int ch = c.changes;
	c.send(data(am, apdu(0x9F8021, ai)));
	CHECK(c.st.name() == "AlphaCrypt \xC3\xA4");
	CHECK(c.changes > ch);
	CHECK(!c.st.ready());

	// CA support: ca_info_enq; ca_info makes it ready, the kept ca_pmt follows
	uint16_t ca = c.open(0x00030041);
	CHECK(ca == 3);
	CHECK(c.take() == data(ca, apdu(0x9F8030)));
	c.send(data(ca, apdu(0x9F8031, {0x17, 0x02, 0x05, 0x00})));
	CHECK(c.st.ready());
	CHECK((c.st.caids() == std::vector<uint16_t>{0x0500, 0x1702}));
	CHECK(c.take() == data(ca, pmt));
	CHECK(c.out.empty());

	// once ready a ca_pmt goes out unchanged at once, also a long one (>127)
	Bytes body = {0x03, 0x00, 0x2B, 0x01, 0x00, 0x00};
	body.push_back(0x00);
	body.push_back(0xC8); // program_info_length 200
	for (int i = 0; i < 200; i++)
		body.push_back((uint8_t)i);
	Bytes big = apdu(0x9F8032, body);
	CHECK(big[3] == 0x81 && big[4] == 208);
	c.st.sendCaPmt(big);
	Bytes w = c.take();
	CHECK(w == data(ca, big));
	CHECK(w.size() == 4 + 3 + 2 + 208);

	// date-time: enquiry with interval 0 → one reply in the set time
	c.st.setTime(1765720800, 60); // 2025-12-14 14:00:00 UTC, CET
	uint16_t dt = c.open(0x00240041);
	CHECK(c.out.empty());
	c.send(data(dt, apdu(0x9F8440, {0x00})));
	// MJD 61023 = 0xEE5F, 14:00:00, +60 min
	CHECK(c.take() == data(dt, apdu(0x9F8441, {0xEE, 0x5F, 0x14, 0x00, 0x00, 0x00, 0x3C})));
	c.st.poll();
	CHECK(c.out.empty());
	// interval 1 s: poll sends it again after a second
	c.send(data(dt, apdu(0x9F8440, {0x01})));
	CHECK(c.take().size() == 4 + 3 + 1 + 7);
	c.st.poll();
	CHECK(c.out.empty());
	std::this_thread::sleep_for(std::chrono::milliseconds(1100));
	c.st.poll();
	w = c.take();
	CHECK(w.size() == 4 + 3 + 1 + 7 && w[4] == 0x9F && w[6] == 0x41);

	// MMI: display control → display reply (mmi_mode_ack, high level)
	uint16_t mmi = c.open(0x00400041);
	CHECK(c.out.empty());
	c.send(data(mmi, apdu(0x9F8801, {0x01, 0x01})));
	CHECK(c.take() == data(mmi, apdu(0x9F8802, {0x01, 0x01})));

	// enter_menu over application information
	c.st.enterMenu();
	CHECK(c.take() == data(am, apdu(0x9F8022)));

	// menu_last: title, subtitle, bottom, 3 items (one Latin-1 ä)
	Bytes menu = cat({{0x03}, text("Hauptmen\xFC"), text("Sub"), text("Ende"), text("Info"), text("Gr\xE4" "fin"), text("Abo")});
	ch = c.changes;
	c.send(data(mmi, apdu(0x9F8809, menu)));
	CHECK(c.changes > ch);
	CHECK(c.st.mmi() == Stack::Mmi::Menu);
	MmiMenu m = c.st.menu();
	CHECK(!m.list);
	CHECK(m.title == "Hauptmen\xC3\xBC" && m.subtitle == "Sub" && m.bottom == "Ende");
	CHECK(m.items.size() == 3 && m.items[0] == "Info" && m.items[1] == "Gr\xC3\xA4" "fin" && m.items[2] == "Abo");
	c.st.answerMenu(2);
	CHECK(c.take() == data(mmi, apdu(0x9F880B, {0x02})));
	CHECK(c.st.mmi() == Stack::Mmi::None);

	// list_last with an item longer than 127 bytes
	std::string longItem(150, 'x');
	c.send(data(mmi, apdu(0x9F880C, cat({{0xFF}, text("L"), text(""), text(""), text(longItem)}))));
	CHECK(c.st.mmi() == Stack::Mmi::Menu && c.st.menu().list);
	CHECK(c.st.menu().items.size() == 1 && c.st.menu().items[0] == longItem);
	c.st.answerMenu(0);
	CHECK(c.take() == data(mmi, apdu(0x9F880B, {0x00})));

	// enq: blind PIN of 4 digits
	Bytes enq = {0x01, 0x04};
	std::string q = "PIN eingeben";
	enq.insert(enq.end(), q.begin(), q.end());
	c.send(data(mmi, apdu(0x9F8807, enq)));
	CHECK(c.st.mmi() == Stack::Mmi::Enquiry);
	CHECK(c.st.enquiry().blind && c.st.enquiry().length == 4 && c.st.enquiry().text == q);
	c.st.answerEnquiry("1234", false);
	CHECK(c.take() == data(mmi, apdu(0x9F8808, {0x01, '1', '2', '3', '4'})));
	c.send(data(mmi, apdu(0x9F8807, enq)));
	c.st.answerEnquiry("", true);
	CHECK(c.take() == data(mmi, apdu(0x9F8808, {0x00})));

	// close_mmi from the module: confirmed as libstb-hal does
	c.send(data(mmi, apdu(0x9F8809, menu)));
	CHECK(c.st.mmi() == Stack::Mmi::Menu);
	c.send(data(mmi, apdu(0x9F8800, {0x00})));
	CHECK(c.st.mmi() == Stack::Mmi::None);
	CHECK(c.take() == data(mmi, apdu(0x9F8800, {0x00})));
	c.st.closeMmi();
	CHECK(c.take() == data(mmi, apdu(0x9F8800, {0x00})));

	// the module closes the MMI session: close_session_response
	c.send({0x95, 0x02, 0x00, (uint8_t)mmi});
	CHECK(c.take() == Bytes({0x96, 0x03, 0x00, 0x00, (uint8_t)mmi}));
	c.st.answerMenu(1); // no MMI session: nothing written
	CHECK(c.out.empty());

	// closing CA support: not ready; reopened, the ca_pmt goes out again
	c.send({0x95, 0x02, 0x00, (uint8_t)ca});
	CHECK(c.take() == Bytes({0x96, 0x03, 0x00, 0x00, (uint8_t)ca}));
	CHECK(!c.st.ready());
	uint16_t ca2 = c.open(0x00030041);
	CHECK(c.take() == data(ca2, apdu(0x9F8030)));
	c.send(data(ca2, apdu(0x9F8031, {0x18, 0x30})));
	CHECK(c.st.ready());
	CHECK((c.st.caids() == std::vector<uint16_t>{0x1830, 0x186A, 0x186D}));
	CHECK(c.take() == data(ca2, big));

	// data for a session that is not open is dropped
	c.send(data(30, apdu(0x9F8031, {0x05, 0x00})));
	CHECK(c.out.empty());

	// reset: everything about the module is gone, the ca_pmt stays
	c.st.reset();
	CHECK(!c.st.ready() && c.st.name().empty() && c.st.caids().empty() && c.st.mmi() == Stack::Mmi::None);
	CHECK(c.open(0x00010041) == 1);
	c.take();
}

// two APDUs in one SPDU, a length one byte short (MagicAPDULength) and
// a long application_info (name > 127 bytes → 0x81 length)
static void testApduParsing()
{
	Cam c;
	uint16_t am = c.open(0x00020041);
	c.take();
	uint16_t ca = c.open(0x00030041);
	c.take();

	std::string nm(140, 'N');
	Bytes ai = {0x01, 0x00, 0x00, 0x00, 0x00, (uint8_t)nm.size()};
	ai.insert(ai.end(), nm.begin(), nm.end());
	Bytes a = apdu(0x9F8021, ai);
	CHECK(a[3] == 0x81 && a[4] == 146);
	c.send(data(am, a));
	CHECK(c.st.name() == nm);

	// ca_info that claims 2 bytes but carries 4
	c.send(data(ca, {0x9F, 0x80, 0x31, 0x02, 0x05, 0x00, 0x17, 0x02}));
	CHECK((c.st.caids() == std::vector<uint16_t>{0x0500, 0x1702}));
	CHECK(c.st.ready());

	// two APDUs in one SPDU (unknown one first)
	Cam d;
	uint16_t rm = d.open(0x00010041);
	d.take();
	d.send(data(rm, cat({apdu(0x9F8099, {1, 2, 3}), apdu(0x9F8010)})));
	Bytes w = d.take();
	CHECK(w.size() == 4 + 4 + 20 && w[4] == 0x9F && w[6] == 0x11);

	// garbage does not crash
	const uint8_t junk[] = {0x90, 0x85, 0xFF};
	d.st.receive(junk, sizeof junk);
	d.st.receive(junk, 1);
	const uint8_t trunc[] = {0x90, 0x02, 0x00, 0x01, 0x9F, 0x80, 0x31, 0x82, 0xFF};
	d.st.receive(trunc, sizeof trunc);
	const uint8_t huge[] = {0x90, 0x84, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x01}; // wraps around in 32 bits
	d.st.receive(huge, sizeof huge);
	CHECK(d.take().empty());
}

int main()
{
	testLength();
	testText();
	testSession();
	testApduParsing();
	if (failed) {
		fprintf(stderr, "%d check(s) failed\n", failed);
		return 1;
	}
	printf("ci: all ok\n");
	return 0;
}
