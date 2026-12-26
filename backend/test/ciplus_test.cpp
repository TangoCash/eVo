// CI+ content control (modules/ca-ci/ciplus) against a simulated module,
// with certificates made here. The source is included for its helpers.
#pragma GCC diagnostic ignored "-Wsubobject-linkage" // only because it is included
#include "../modules/ca-ci/ciplus.cpp"
#include "../modules/ca-ci/en50221.h"

#include <algorithm>
#include <cstdlib>

using namespace evo::ci;

static int failed = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failed++; } } while (0)

static const char *kHost = "0011223344556677", *kModule = "8899aabbccddeeff";

struct Cert {
	PkeyPtr key;
	X509Ptr x;
};

static Cert makeCert(const char *cn, const Cert *issuer, bool ca)
{
	static long serial = 1;
	Cert c{PkeyPtr(EVP_RSA_gen(2048)), X509Ptr(X509_new())};
	X509 *x = c.x.get();
	X509_set_version(x, 2);
	ASN1_INTEGER_set(X509_get_serialNumber(x), serial++);
	X509_gmtime_adj(X509_getm_notBefore(x), -7200);
	X509_gmtime_adj(X509_getm_notAfter(x), -3600); // run out: must not matter
	X509_set_pubkey(x, c.key.get());
	X509_NAME_add_entry_by_NID(X509_get_subject_name(x), NID_commonName, MBSTRING_ASC, (const uint8_t *)cn, -1, -1, 0);
	X509_set_issuer_name(x, X509_get_subject_name(issuer ? issuer->x.get() : x));
	X509_EXTENSION *e = X509V3_EXT_conf_nid(nullptr, nullptr, NID_basic_constraints, ca ? "critical,CA:TRUE" : "critical,CA:FALSE");
	X509_add_ext(x, e, -1);
	X509_EXTENSION_free(e);
	X509_sign(x, issuer ? issuer->key.get() : c.key.get(), EVP_sha256());
	return c;
}

static void writePem(const std::string &path, const Cert &c, bool key)
{
	FilePtr f(fopen(path.c_str(), "we"));
	PEM_write_X509(f.get(), c.x.get());
	if (key)
		PEM_write_PrivateKey(f.get(), c.key.get(), nullptr, nullptr, 0, nullptr, nullptr);
}

static Bytes unhex(const std::string &s)
{
	Bytes v;
	for (size_t i = 0; i + 1 < s.size(); i += 2)
		v.push_back((uint8_t)strtoul(s.substr(i, 2).c_str(), nullptr, 16));
	return v;
}

// RFC 3566, 4.
static void testMac()
{
	Bytes key = unhex("000102030405060708090a0b0c0d0e0f"), m;
	const std::pair<size_t, const char *> v[] = {{0, "75f0251d528ac01c4573dfd584d79f29"},
		{3, "5b376580ae2f19afe7219ceef172756f"}, {16, "d2a246fa349b68a79998a4394ff7a263"},
		{20, "47f51b4564966215b8985c63055ed308"}, {32, "f54f0ec8d2b9f3d36807734bd5283fd4"}};
	for (const auto &t : v) {
		m.clear();
		for (size_t i = 0; i < t.first; i++)
			m.push_back((uint8_t)i);
		uint8_t out[16];
		CHECK(xcbcMac(key.data(), m, out) && Bytes(out, out + 16) == unhex(t.second));
	}
}

using Items = std::map<uint8_t, Bytes>;

static Bytes request(const Items &give, const Bytes &want)
{
	Bytes b = {0x01, (uint8_t)give.size()};
	for (const auto &i : give) {
		b.insert(b.end(), {i.first, (uint8_t)(i.second.size() >> 8), (uint8_t)i.second.size()});
		b.insert(b.end(), i.second.begin(), i.second.end());
	}
	b.push_back((uint8_t)want.size());
	b.insert(b.end(), want.begin(), want.end());
	return b;
}

static Items parse(const uint8_t *p, size_t len)
{
	Items r;
	size_t at = 2;
	for (int n = len > 1 ? p[1] : 0; n > 0 && at + 3 <= len; n--) {
		size_t l = (size_t)p[at + 1] << 8 | p[at + 2];
		if (at + 3 + l > len)
			break;
		r[p[at]] = Bytes(p + at + 3, p + at + 3 + l);
		at += 3 + l;
	}
	return r;
}

/** the module's end of the session */
struct Module {
	ContentControl cc;
	std::vector<std::pair<uint32_t, Bytes>> out;
	std::vector<CiPlusKey> keys;
	std::vector<int> emi;
	Bytes sek, sak;

	explicit Module(const CiPlusFiles &f) : cc(f)
	{
		cc.send = [this](uint32_t t, const Bytes &b) { out.emplace_back(t, b); };
		cc.key = [this](const CiPlusKey &k) { keys.push_back(k); };
		cc.usage = [this](int e) { emi.push_back(e); };
		apdu(kOpenReq, {});
		CHECK(out.size() == 1 && out[0].first == kOpenCnf && out[0].second == Bytes{1});
		out.clear();
	}
	void apdu(uint32_t t, const Bytes &b) { cc.apdu(t, b.data(), b.size()); }
	Bytes take(uint32_t tag)
	{
		if (out.empty())
			return {};
		CHECK(out.size() == 1 && out[0].first == tag);
		Bytes b = out[0].second;
		out.clear();
		return b;
	}
	Items ask(const Items &give, const Bytes &want)
	{
		apdu(kDataReq, request(give, want));
		Bytes b = take(kDataCnf);
		return parse(b.data(), b.size());
	}
	/** the channel's keys from its own nonce and the host's */
	void channel(const Bytes &dhsk, const Bytes &akh)
	{
		Bytes mine(8, 0x5a);
		Items r = ask({{NsModule, mine}}, {HostId, NsHost});
		CHECK(r[NsHost].size() == 8);
		Bytes ks = digest(EVP_sha256(), {Bytes(dhsk.end() - 16, dhsk.end()), akh, r[NsHost], mine}), d(32);
		aes(kSacSeed, nullptr, ks.data(), d.data(), 32, true);
		for (int i = 0; i < 32; i++)
			d[i] ^= ks[i];
		sek.assign(d.begin(), d.begin() + 16);
		sak.assign(d.begin() + 16, d.end());
	}
	Bytes seal(uint32_t number, Bytes body)
	{
		if (body.size() % 16) {
			body.push_back(0x80);
			body.resize((body.size() + 15) / 16 * 16);
		}
		Bytes m;
		put32(m, number);
		put32(m, 0x01000000 | (uint32_t)body.size());
		m.insert(m.end(), body.begin(), body.end());
		Bytes in = {4};
		in.insert(in.end(), m.begin(), m.end());
		uint8_t mac[16];
		xcbcMac(sak.data(), in, mac);
		m.insert(m.end(), mac, mac + 16);
		aes(sek.data(), kSacIv, &m[8], &m[8], m.size() - 8, true);
		return m;
	}
	Bytes unseal(Bytes m)
	{
		if (m.size() < 40)
			return {};
		aes(sek.data(), kSacIv, &m[8], &m[8], m.size() - 8, false);
		Bytes in = {4};
		in.insert(in.end(), m.begin(), m.end() - 16);
		uint8_t mac[16];
		xcbcMac(sak.data(), in, mac);
		CHECK(std::equal(mac, mac + 16, m.end() - 16));
		return Bytes(m.begin() + 8, m.end() - 16);
	}
	Items askSealed(uint32_t number, const Items &give, const Bytes &want)
	{
		apdu(kSacDataReq, seal(number, request(give, want)));
		Bytes b = unseal(take(kSacDataCnf));
		return parse(b.data(), b.size());
	}
	void sync()
	{
		CHECK(!cc.ready());
		apdu(kSacSyncReq, seal(1, {1}));
		Bytes b = unseal(take(kSacSyncCnf));
		CHECK(!b.empty() && b[0] == 0);
		CHECK(cc.ready());
	}
};

static void testContentControl(const CiPlusFiles &files, const Cert &root, const Cert &hostDevice)
{
	Cert brand = makeCert("Module brand", &root, true), device = makeCert(kModule, &brand, false);
	Cert stranger = makeCert("Stranger", nullptr, true), fake = makeCert(kModule, &stranger, false);
	Bytes nonce(32, 0x11), exp = dhExponent(), pub = dhPower(kDhG, exp), dhsk, akh;

	{ // a module not known here: the whole authentication
		Module m(files);
		CHECK(m.ask({}, {AuthKey})[AuthKey] == Bytes(32));
		Items r = m.ask({{AuthNonce, nonce}}, {HostBrandCert, HostDevCert, HostDhKey, SignatureA});
		CHECK(r[HostDevCert] == der(hostDevice.x.get()) && r[HostDhKey].size() == 256);
		// the host's signature
		std::unique_ptr<EVP_PKEY_CTX, Free<EVP_PKEY_CTX, EVP_PKEY_CTX_free>> v(EVP_PKEY_CTX_new(hostDevice.key.get(), nullptr));
		Bytes h = signedMessage(2, nonce, r[HostDhKey]);
		EVP_PKEY_verify_init(v.get());
		EVP_PKEY_CTX_set_rsa_padding(v.get(), RSA_PKCS1_PSS_PADDING);
		EVP_PKEY_CTX_set_signature_md(v.get(), EVP_sha1());
		EVP_PKEY_CTX_set_rsa_pss_saltlen(v.get(), 20);
		CHECK(EVP_PKEY_verify(v.get(), r[SignatureA].data(), r[SignatureA].size(), h.data(), h.size()) == 1);
		if (r[HostDhKey].size() != 256)
			return;

		dhsk = dhPower(r[HostDhKey].data(), exp);
		akh = digest(EVP_sha256(), {unhex(kModule), unhex(kHost), dhsk});
		m.ask({{ModuleBrandCert, der(brand.x.get())}, {ModuleDevCert, der(device.x.get())}, {ModuleDhKey, pub},
			{SignatureB, sign(device.key.get(), signedMessage(3, nonce, pub))}}, {Status});
		CHECK(m.ask({}, {AuthKey})[AuthKey] == akh);
		CHECK(loadPairings(files.pairing).size() == 1);

		// nothing sealed before the channel stands
		m.apdu(kSacDataReq, Bytes(40));
		CHECK(m.out.empty());
		m.channel(dhsk, akh);
		m.sync();

		// the stream key: precursor and register, in one message
		Bytes kp(32);
		for (int i = 0; i < 32; i++)
			kp[i] = (uint8_t)(i * 7);
		Items s = m.askSealed(2, {{KeyPrecursor, kp}, {KeyRegister, {1}}}, {Status});
		CHECK(s[Status] == Bytes{0});
		Bytes want(32);
		aes(kStreamSeed, nullptr, kp.data(), want.data(), 32, true);
		for (int i = 0; i < 32; i++)
			want[i] ^= kp[i];
		CHECK(m.keys.size() == 1 && m.keys[0].parity == 1 && std::equal(want.begin(), want.end(), m.keys[0].data.begin()));

		// usage rules are confirmed
		Bytes uri(8, 0x22);
		s = m.askSealed(3, {{UriMessage, uri}, {ProgramNumber, {0, 1}}}, {UriConfirm});
		CHECK(s[UriConfirm] == digest(EVP_sha256(), {uri, digest(EVP_sha256(), {m.sak})}));
		CHECK(m.emi == std::vector<int>{2});
		m.askSealed(5, {{UriMessage, Bytes(8)}}, {UriConfirm});
		CHECK(m.emi == (std::vector<int>{2, 0}));

		// one bit wrong: no answer, no key
		Bytes bad = m.seal(4, request({{KeyPrecursor, kp}, {KeyRegister, {0}}}, {Status}));
		bad[20] ^= 1;
		m.apdu(kSacDataReq, bad);
		CHECK(m.out.empty() && m.keys.size() == 1);
	}
	{ // it comes again: the pairing from the file
		Module m(files);
		CHECK(m.ask({}, {AuthKey})[AuthKey] == akh);
		m.channel(dhsk, akh);
		m.sync();
	}
	{ // a module whose certificate is not from the root
		CiPlusFiles f = files;
		f.pairing += ".other";
		Module m(f);
		m.ask({{AuthNonce, nonce}}, {HostDhKey});
		m.ask({{ModuleBrandCert, der(brand.x.get())}, {ModuleDevCert, der(fake.x.get())}, {ModuleDhKey, pub},
			{SignatureB, Bytes(256)}}, {Status});
		CHECK(m.ask({}, {AuthKey}).empty());
		CHECK(loadPairings(f.pairing).empty());
	}
	{ // cut short, wrong lengths, noise
		Module m(files);
		Bytes q = request({{AuthNonce, nonce}, {ModuleDevCert, Bytes(300, 0x30)}}, {Status});
		for (size_t n = 0; n < q.size(); n += 7)
			m.cc.apdu(kDataReq, q.data(), n);
		m.out.clear();
		m.ask({{KeyRegister, {}}, {KeyPrecursor, Bytes(5)}, {77, Bytes(3)}}, {Status});
		m.apdu(kSacSyncReq, {});
		CHECK(m.out.empty() && m.keys.empty());
	}
}

/** what the stack offers, and that the session reaches the content control */
static void testStack(const CiPlusFiles &files)
{
	Stack st;
	std::vector<Bytes> out;
	st.write = [&](const Bytes &b) { out.push_back(b); };
	st.setCiPlus(files);
	st.reset();
	auto send = [&](const Bytes &b) { st.receive(b.data(), b.size()); };
	send({0x91, 4, 0x00, 0x01, 0x00, 0x41});
	out.clear();
	send({0x90, 2, 0, 1, 0x9F, 0x80, 0x11, 0});
	send({0x90, 2, 0, 1, 0x9F, 0x80, 0x10, 0});
	CHECK(!out.empty());
	if (!out.empty()) {
		const Bytes id = {0x00, 0x8C, 0x10, 0x01};
		CHECK(std::search(out.back().begin(), out.back().end(), id.begin(), id.end()) != out.back().end());
		CHECK(out.back().size() == 4 + 4 + 11 * 4);
	}
	out.clear();
	send({0x91, 4, 0x00, 0x8E, 0x10, 0x01}); // the CAM upgrade: refused
	CHECK(out.size() == 1 && out[0][2] == 0xF0);
	out.clear();
	send({0x91, 4, 0x00, 0x20, 0x00, 0x41}); // host control
	CHECK(out.size() == 2 && out[0][2] == 0x00);
	out.clear();
	send({0x91, 4, 0x00, 0x8C, 0x10, 0x01});
	CHECK(out.size() == 1 && out[0][2] == 0x00 && out[0][8] == 3);
	out.clear();
	send({0x90, 2, 0, 3, 0x9F, 0x90, 0x01, 0});
	CHECK(out.size() == 1 && out[0] == (Bytes{0x90, 2, 0, 3, 0x9F, 0x90, 0x02, 1, 1}));
	send({0x95, 2, 0, 3});
	out.clear();
	send({0x90, 2, 0, 3, 0x9F, 0x90, 0x01, 0});
	CHECK(out.empty());
}

int main()
{
	char dir[] = "/tmp/ciplus_test.XXXXXX";
	if (!mkdtemp(dir))
		return 1;
	std::string d = dir;
	CiPlusFiles files{d + "/root.pem", d + "/customer.pem", d + "/device.pem", d + "/pairing.bin"};
	CHECK(!files.complete());
	Cert root = makeCert("Root", nullptr, true), brand = makeCert("Customer", &root, true), device = makeCert(kHost, &brand, false);
	writePem(files.root, root, false);
	writePem(files.customer, brand, false);
	writePem(files.device, device, true);
	CHECK(files.complete());

	testMac();
	testContentControl(files, root, device);
	testStack(files);

	for (const auto &f : {files.root, files.customer, files.device, files.pairing, files.pairing + ".other"})
		unlink(f.c_str());
	rmdir(dir);
	if (failed) {
		fprintf(stderr, "%d check(s) failed\n", failed);
		return 1;
	}
	printf("ciplus: all ok\n");
	return 0;
}
