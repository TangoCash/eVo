#include "ciplus.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <sys/stat.h>
#include <unistd.h>

#include <openssl/bn.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

namespace evo {
namespace ci {

namespace {

using Bytes = std::vector<uint8_t>;

// the Diffie-Hellman group of CI+
const uint8_t kDhP[256] = {
	0xd6, 0x27, 0x14, 0x7a, 0x7c, 0x0c, 0x26, 0x63, 0x9d, 0x82, 0xeb, 0x1f, 0x4a, 0x18, 0xff, 0x6c,
	0x34, 0xad, 0xea, 0xa6, 0xc0, 0x23, 0xe6, 0x65, 0xfc, 0x8e, 0x32, 0xc3, 0x33, 0xf4, 0x91, 0xa7,
	0xcc, 0x88, 0x58, 0xd7, 0xf3, 0xb3, 0x17, 0x5e, 0xb0, 0xa8, 0xeb, 0x5c, 0xd4, 0xd8, 0x3a, 0xae,
	0x8e, 0x75, 0xa1, 0x50, 0x5f, 0x5d, 0x67, 0xc5, 0x40, 0xf4, 0xb3, 0x68, 0x35, 0xd1, 0x3a, 0x4c,
	0x93, 0x7f, 0xca, 0xce, 0xdd, 0x83, 0x29, 0x01, 0xc8, 0x4b, 0x76, 0x81, 0x56, 0x34, 0x83, 0x31,
	0x92, 0x72, 0x65, 0x7b, 0xac, 0xd9, 0xda, 0xa9, 0xd1, 0xd3, 0xe5, 0x77, 0x58, 0x6f, 0x5b, 0x44,
	0x3e, 0xaf, 0x7f, 0x6d, 0xf5, 0xcf, 0x0a, 0x80, 0x0d, 0xa5, 0x56, 0x4f, 0x4b, 0x85, 0x41, 0x0f,
	0x13, 0x41, 0x06, 0x1f, 0xf3, 0xd9, 0x65, 0x36, 0xae, 0x47, 0x41, 0x1f, 0x1f, 0xe0, 0xde, 0x69,
	0xe5, 0x86, 0x2a, 0xa1, 0xf2, 0x48, 0x02, 0x92, 0x68, 0xa6, 0x37, 0x9f, 0x76, 0x4f, 0x7d, 0x94,
	0x5d, 0x10, 0xe5, 0xab, 0x5d, 0xb2, 0xf3, 0x12, 0x8c, 0x79, 0x03, 0x92, 0xa6, 0x7f, 0x8a, 0x78,
	0xb0, 0xba, 0xc5, 0xb5, 0x31, 0xc5, 0xc8, 0x22, 0x6e, 0x29, 0x02, 0x40, 0xab, 0xe7, 0x5c, 0x23,
	0x33, 0x7f, 0xcb, 0x86, 0xc7, 0xb4, 0xfd, 0xaa, 0x44, 0xcd, 0x9c, 0x9f, 0xba, 0xac, 0x3a, 0xcf,
	0x7e, 0x31, 0x5f, 0xa8, 0x47, 0xce, 0xca, 0x1c, 0xb4, 0x77, 0xa0, 0xec, 0x9a, 0x46, 0xd4, 0x79,
	0x7b, 0x64, 0xbb, 0x6c, 0x91, 0xb2, 0x38, 0x01, 0x65, 0x11, 0x45, 0x9f, 0x62, 0x08, 0x6f, 0x31,
	0xcf, 0xc4, 0xba, 0xdc, 0xd0, 0x03, 0x91, 0xf1, 0x18, 0x1f, 0xcb, 0x4d, 0xfc, 0x73, 0x5a, 0xa2,
	0x15, 0xb8, 0x3c, 0x8d, 0x80, 0x92, 0x1c, 0xa1, 0x03, 0xd0, 0x83, 0x2f, 0x5f, 0xe3, 0x07, 0x69};
const uint8_t kDhG[256] = {
	0x95, 0x7d, 0xd1, 0x49, 0x68, 0xc1, 0xa5, 0xf1, 0x48, 0xe6, 0x50, 0x4f, 0xa1, 0x10, 0x72, 0xc4,
	0xef, 0x12, 0xec, 0x2d, 0x94, 0xbe, 0xc7, 0x20, 0x2c, 0x94, 0xf9, 0x68, 0x67, 0x0e, 0x22, 0x17,
	0xb5, 0x5c, 0x0b, 0xca, 0xac, 0x9f, 0x25, 0x9c, 0xd2, 0xa6, 0x1a, 0x20, 0x10, 0x16, 0x6a, 0x42,
	0x27, 0x83, 0x47, 0x42, 0xa0, 0x07, 0x52, 0x09, 0x33, 0x97, 0x4e, 0x30, 0x57, 0xd8, 0xb7, 0x1e,
	0x46, 0xa6, 0xba, 0x4e, 0x40, 0x6a, 0xe9, 0x1a, 0x5a, 0xa0, 0x74, 0x56, 0x92, 0x55, 0xc2, 0xbd,
	0x44, 0xcd, 0xb3, 0x33, 0xf7, 0x35, 0x46, 0x25, 0xdf, 0x84, 0x19, 0xf3, 0xe2, 0x7a, 0xac, 0x4e,
	0xee, 0x1a, 0x86, 0x3b, 0xb3, 0x87, 0xa6, 0x66, 0xc1, 0x70, 0x21, 0x41, 0xd3, 0x58, 0x36, 0xb5,
	0x3b, 0x6e, 0xa1, 0x55, 0x60, 0x9a, 0x59, 0xd3, 0x85, 0xd8, 0xdc, 0x6a, 0xff, 0x41, 0xb6, 0xbf,
	0x42, 0xde, 0x64, 0x00, 0xd0, 0xee, 0x3a, 0xa1, 0x8a, 0xed, 0x12, 0xf9, 0xba, 0x54, 0x5c, 0xdb,
	0x06, 0x24, 0x49, 0xe8, 0x47, 0xcf, 0x5b, 0xe4, 0xbb, 0xc0, 0xaa, 0x8a, 0x8c, 0xbe, 0x73, 0xd9,
	0x02, 0xea, 0xee, 0x8d, 0x87, 0x5b, 0xbf, 0x78, 0x04, 0x41, 0x9e, 0xa8, 0x5c, 0x3c, 0x49, 0xde,
	0x88, 0x6d, 0x62, 0x21, 0x7f, 0xf0, 0x5e, 0x2d, 0x1d, 0xfc, 0x47, 0x0d, 0x1b, 0xaa, 0x4e, 0x0d,
	0x78, 0x20, 0xfe, 0x57, 0x0f, 0xca, 0xdf, 0xeb, 0x3c, 0x84, 0xa7, 0xe1, 0x61, 0xb2, 0x95, 0x98,
	0x07, 0x73, 0x8e, 0x51, 0xc6, 0x87, 0xe4, 0xcf, 0xf1, 0x5f, 0x86, 0x99, 0xec, 0x8d, 0x44, 0x92,
	0x2c, 0x99, 0xf6, 0xc0, 0xf4, 0x39, 0xe8, 0x05, 0xbf, 0xc1, 0x56, 0xde, 0xfe, 0x93, 0x75, 0x06,
	0x69, 0x87, 0x83, 0x06, 0x51, 0x80, 0xa5, 0x6e, 0xa6, 0x19, 0x7d, 0x3b, 0xef, 0xfb, 0xe0, 0x4a};
// the constants of the key derivations
const uint8_t kSacSeed[16] = {
	0xea, 0x74, 0xf4, 0x71, 0x99, 0xd7, 0x6f, 0x35, 0x89, 0xf0, 0xd1, 0xdf, 0x0f, 0xee, 0xe3, 0x00};
const uint8_t kSacIv[16] = {
	0xf7, 0x70, 0xb0, 0x36, 0x03, 0x61, 0xf7, 0x96, 0x65, 0x74, 0x8a, 0x26, 0xea, 0x4e, 0x85, 0x41};
const uint8_t kStreamSeed[16] = {
	0x3e, 0x20, 0x15, 0x84, 0x2c, 0x37, 0xce, 0xe3, 0xd6, 0x14, 0x57, 0x3e, 0x3a, 0xab, 0x91, 0xb6};

// APDU tags
constexpr uint32_t kOpenReq = 0x9F9001;
constexpr uint32_t kOpenCnf = 0x9F9002;
constexpr uint32_t kDataReq = 0x9F9003;
constexpr uint32_t kDataCnf = 0x9F9004;
constexpr uint32_t kSyncReq = 0x9F9005;
constexpr uint32_t kSyncCnf = 0x9F9006;
constexpr uint32_t kSacDataReq = 0x9F9007;
constexpr uint32_t kSacDataCnf = 0x9F9008;
constexpr uint32_t kSacSyncReq = 0x9F9009;
constexpr uint32_t kSacSyncCnf = 0x9F9010;

// datatype ids of the items both sides exchange
enum Item : uint8_t {
	HostId = 5,
	ModuleId = 6,
	HostBrandCert = 7,
	ModuleBrandCert = 8,
	KeyPrecursor = 12,
	HostDhKey = 13,
	ModuleDhKey = 14,
	HostDevCert = 15,
	ModuleDevCert = 16,
	SignatureA = 17,
	SignatureB = 18,
	AuthNonce = 19,
	NsHost = 20,
	NsModule = 21,
	AuthKey = 22,
	UriMessage = 25,
	ProgramNumber = 26,
	UriConfirm = 27,
	KeyRegister = 28,
	UriVersions = 29,
	Status = 30,
};

/** the length an item must have, 0: any */
size_t itemSize(uint8_t id)
{
	switch (id) {
	case 1: return 50;
	case HostId: case ModuleId: case NsHost: case NsModule: case UriMessage: return 8;
	case KeyPrecursor: case AuthNonce: case AuthKey: case 23: case UriConfirm: case UriVersions: case 32: return 32;
	case HostDhKey: case ModuleDhKey: case SignatureA: case SignatureB: return 256;
	case ProgramNumber: return 2;
	case KeyRegister: case Status: return 1;
	default: return 0;
	}
}
constexpr uint8_t kMaxItem = 32;

template <typename T, void (*F)(T *)> struct Free {
	void operator()(T *p) const { F(p); }
};
using X509Ptr = std::unique_ptr<X509, Free<X509, X509_free>>;
using StorePtr = std::unique_ptr<X509_STORE, Free<X509_STORE, X509_STORE_free>>;
using PkeyPtr = std::unique_ptr<EVP_PKEY, Free<EVP_PKEY, EVP_PKEY_free>>;
using BnPtr = std::unique_ptr<BIGNUM, Free<BIGNUM, BN_clear_free>>;

/** AES-128 without padding over whole blocks (iv null: ECB); in place too */
bool aes(const uint8_t *key, const uint8_t *iv, const uint8_t *in, uint8_t *out, size_t len, bool encrypt)
{
	std::unique_ptr<EVP_CIPHER_CTX, Free<EVP_CIPHER_CTX, EVP_CIPHER_CTX_free>> c(EVP_CIPHER_CTX_new());
	int n = 0;
	return c && len % 16 == 0 && EVP_CipherInit_ex(c.get(), iv ? EVP_aes_128_cbc() : EVP_aes_128_ecb(), nullptr, key, iv, encrypt) == 1 &&
	       EVP_CIPHER_CTX_set_padding(c.get(), 0) == 1 && EVP_CipherUpdate(c.get(), out, &n, in, (int)len) == 1 && n == (int)len;
}

/** AES-128-XCBC-MAC (RFC 3566) */
bool xcbcMac(const uint8_t *key, const Bytes &m, uint8_t out[16])
{
	uint8_t k[48], x[16] = {};
	for (int i = 0; i < 48; i++)
		k[i] = (uint8_t)(i / 16 + 1);
	if (!aes(key, nullptr, k, k, sizeof k, true))
		return false;
	size_t last = m.empty() ? 0 : (m.size() - 1) / 16 * 16; // the last block starts here
	for (size_t at = 0; at < last; at += 16) {
		for (int i = 0; i < 16; i++)
			x[i] ^= m[at + i];
		if (!aes(k, nullptr, x, x, 16, true))
			return false;
	}
	size_t rest = m.size() - last;
	for (size_t i = 0; i < rest; i++)
		x[i] ^= m[last + i];
	if (rest < 16)
		x[rest] ^= 0x80;
	const uint8_t *with = k + (rest == 16 ? 16 : 32);
	for (int i = 0; i < 16; i++)
		x[i] ^= with[i];
	return aes(k, nullptr, x, out, 16, true);
}

Bytes digest(const EVP_MD *type, std::initializer_list<Bytes> parts)
{
	Bytes all, out((size_t)EVP_MD_get_size(type));
	for (const auto &p : parts)
		all.insert(all.end(), p.begin(), p.end());
	if (EVP_Digest(all.data(), all.size(), out.data(), nullptr, type, nullptr) != 1)
		out.clear();
	return out;
}

Bytes bnBytes(const BIGNUM *n)
{
	Bytes v(256);
	if (BN_bn2binpad(n, v.data(), (int)v.size()) < 0)
		v.clear();
	return v;
}

/** base ^ exp mod p, 256 bytes; empty on an error */
Bytes dhPower(const uint8_t *base, const Bytes &exp)
{
	BnPtr b(BN_bin2bn(base, 256, nullptr)), e(BN_bin2bn(exp.data(), (int)exp.size(), nullptr)), p(BN_bin2bn(kDhP, 256, nullptr)), r(BN_new());
	std::unique_ptr<BN_CTX, Free<BN_CTX, BN_CTX_free>> c(BN_CTX_new());
	if (!b || !e || !p || !r || !c)
		return {};
	BN_set_flags(e.get(), BN_FLG_CONSTTIME);
	return BN_mod_exp(r.get(), b.get(), e.get(), p.get(), c.get()) == 1 ? bnBytes(r.get()) : Bytes();
}

/** a new private exponent: two bits fewer than p, the top one set, as
 *  OpenSSL's DH_generate_key makes it for a group without q */
Bytes dhExponent()
{
	BnPtr p(BN_bin2bn(kDhP, 256, nullptr)), n(BN_new());
	if (!p || !n || BN_priv_rand(n.get(), BN_num_bits(p.get()) - 2, BN_RAND_TOP_ONE, BN_RAND_BOTTOM_ANY) != 1)
		return {};
	return bnBytes(n.get());
}

/** RSASSA-PSS with SHA-1 and a salt of 20 bytes over what both sides sign:
 *  version 1, the label (2: the host, 3: the module), the nonce, the DH key */
Bytes signedMessage(uint8_t label, const Bytes &nonce, const Bytes &dhKey)
{
	Bytes m = {0x00, 0x00, 0x08, 0x01, 0x01, 0x00, 0x08, label, 0x02, 0x01, 0x00};
	m.insert(m.end(), nonce.begin(), nonce.end());
	m.insert(m.end(), {0x04, 0x08, 0x00});
	m.insert(m.end(), dhKey.begin(), dhKey.end());
	return digest(EVP_sha1(), {m});
}

Bytes sign(EVP_PKEY *key, const Bytes &hash)
{
	std::unique_ptr<EVP_PKEY_CTX, Free<EVP_PKEY_CTX, EVP_PKEY_CTX_free>> c(EVP_PKEY_CTX_new(key, nullptr));
	Bytes out(256);
	size_t n = out.size();
	if (!c || EVP_PKEY_sign_init(c.get()) != 1 || EVP_PKEY_CTX_set_rsa_padding(c.get(), RSA_PKCS1_PSS_PADDING) != 1 ||
	    EVP_PKEY_CTX_set_signature_md(c.get(), EVP_sha1()) != 1 || EVP_PKEY_CTX_set_rsa_pss_saltlen(c.get(), 20) != 1 ||
	    EVP_PKEY_sign(c.get(), out.data(), &n, hash.data(), hash.size()) != 1 || n != out.size())
		return {};
	return out;
}

/** dates do not count: the clock may not be set yet, and the certificates
 *  of older modules have run out */
int verifyDates(int ok, X509_STORE_CTX *c)
{
	int e = X509_STORE_CTX_get_error(c);
	return ok || e == X509_V_ERR_CERT_NOT_YET_VALID || e == X509_V_ERR_CERT_HAS_EXPIRED;
}

struct FileClose {
	void operator()(FILE *f) const { fclose(f); }
};
using FilePtr = std::unique_ptr<FILE, FileClose>;

X509Ptr readCert(const std::string &path)
{
	FilePtr f(fopen(path.c_str(), "re"));
	return X509Ptr(f ? PEM_read_X509(f.get(), nullptr, nullptr, nullptr) : nullptr);
}

Bytes der(X509 *c)
{
	uint8_t *p = nullptr;
	int n = i2d_X509(c, &p);
	Bytes v;
	if (n > 0)
		v.assign(p, p + n);
	OPENSSL_free(p);
	return v;
}

/** the id a device certificate carries as its common name: 16 hex digits */
Bytes certId(X509 *c)
{
	char s[20] = "";
	Bytes v;
	if (X509_NAME_get_text_by_NID(X509_get_subject_name(c), NID_commonName, s, sizeof s) != 16)
		return v;
	for (int i = 0; i < 16; i += 2) {
		unsigned x;
		if (!isxdigit((unsigned char)s[i]) || !isxdigit((unsigned char)s[i + 1]) || sscanf(s + i, "%2x", &x) != 1)
			return {};
		v.push_back((uint8_t)x);
	}
	return v;
}

/** one entry of the pairing file */
struct Pairing {
	Bytes host, dhsk, akh; // 8, 256, 32 bytes
};
constexpr size_t kPairing = 8 + 256 + 32, kPairings = 5;

std::vector<Pairing> loadPairings(const std::string &path)
{
	std::vector<Pairing> v;
	FilePtr f(fopen(path.c_str(), "re"));
	uint8_t b[kPairing];
	while (f && v.size() < kPairings && fread(b, 1, sizeof b, f.get()) == sizeof b)
		v.push_back({Bytes(b, b + 8), Bytes(b + 8, b + 264), Bytes(b + 264, b + 296)});
	return v;
}

/** the new one first; written beside and renamed: a power cut keeps the old */
bool storePairing(const std::string &path, const Pairing &p)
{
	std::vector<Pairing> all = {p};
	for (const auto &x : loadPairings(path)) {
		if (x.akh == p.akh)
			return true;
		if (all.size() < kPairings)
			all.push_back(x);
	}
	std::string tmp = path + ".new";
	bool ok;
	{
		mode_t before = umask(077);
		FilePtr f(fopen(tmp.c_str(), "we"));
		umask(before);
		ok = (bool)f;
		for (const auto &x : all)
			for (const Bytes *part : {&x.host, &x.dhsk, &x.akh})
				ok = ok && fwrite(part->data(), 1, part->size(), f.get()) == part->size();
		ok = ok && fflush(f.get()) == 0 && fsync(fileno(f.get())) == 0;
	}
	if (ok && rename(tmp.c_str(), path.c_str()) == 0)
		return true;
	unlink(tmp.c_str());
	return false;
}

void put32(Bytes &v, uint32_t x)
{
	for (int s = 24; s >= 0; s -= 8)
		v.push_back((uint8_t)(x >> s));
}

} // namespace

bool CiPlusFiles::complete() const
{
	for (const auto &f : {root, customer, device})
		if (access(f.c_str(), R_OK) != 0)
			return false;
	return true;
}

struct ContentControl::Impl {
	ContentControl &q;
	CiPlusFiles files;
	std::map<uint8_t, Bytes> items;

	std::vector<Pairing> pairings; // tried one after the other as the module asks
	size_t tried = 0;
	bool paired = false;           // dhsk is this module's

	Bytes dhsk = Bytes(256), dhExp;
	Bytes sek, sak;                // the secured channel's keys
	StorePtr store;
	bool synced = false;

	Impl(ContentControl &o, const CiPlusFiles &f) : q(o), files(f) {}

	void info(const std::string &s)
	{
		if (q.log)
			q.log("CI+: " + s);
	}

	const Bytes &item(uint8_t id)
	{
		static const Bytes none;
		auto it = items.find(id);
		return it == items.end() ? none : it->second;
	}

	bool has(uint8_t id) { return items.count(id) != 0; }

	bool set(uint8_t id, const Bytes &v)
	{
		if (id < 1 || id > kMaxItem || (itemSize(id) && itemSize(id) != v.size())) {
			info("Element " + std::to_string(id) + " mit " + std::to_string(v.size()) + " Byte passt nicht");
			return false;
		}
		items[id] = v;
		return true;
	}

	void open()
	{
		items.clear();
		sek.clear();
		sak.clear();
		synced = paired = false;
		pairings = loadPairings(files.pairing);
		tried = 0;
		set(Status, {0});
		Bytes uri(32);
		uri[31] = 1;
		set(UriVersions, uri);
		q.send(kOpenCnf, {0x01});
	}

	/* ------------------------------------------------- authentication */

	bool verified(X509 *c)
	{
		std::unique_ptr<X509_STORE_CTX, Free<X509_STORE_CTX, X509_STORE_CTX_free>> v(X509_STORE_CTX_new());
		if (!v || X509_STORE_CTX_init(v.get(), store.get(), c, nullptr) != 1)
			return false;
		X509_STORE_CTX_set_flags(v.get(), X509_V_FLAG_IGNORE_CRITICAL);
		X509_STORE_CTX_set_verify_cb(v.get(), verifyDates);
		if (X509_verify_cert(v.get()) == 1)
			return true;
		info(std::string("Zertifikat ungültig: ") + X509_verify_cert_error_string(X509_STORE_CTX_get_error(v.get())));
		return false;
	}

	/** the module's nonce: a new Diffie-Hellman exchange */
	void challenge()
	{
		for (uint8_t id : {ModuleId, HostDhKey, ModuleDhKey, SignatureA, SignatureB, AuthKey})
			items.erase(id); // without AuthKey an unknown module gets no answer
		paired = false;
		info("Anmeldung mit den Zertifikaten");
		X509Ptr root = readCert(files.root), brand = readCert(files.customer), device = readCert(files.device);
		PkeyPtr key;
		{
			FilePtr f(fopen(files.device.c_str(), "re"));
			if (f)
				key.reset(PEM_read_PrivateKey(f.get(), nullptr, nullptr, nullptr));
		}
		if (!root || !brand || !device || !key || EVP_PKEY_get_base_id(key.get()) != EVP_PKEY_RSA) {
			info("Zertifikate oder Schlüssel nicht lesbar");
			return;
		}
		// the root alone is trusted; each one that passed helps with the next
		store.reset(X509_STORE_new());
		if (!store || X509_STORE_add_cert(store.get(), root.get()) != 1 || !verified(brand.get()) ||
		    X509_STORE_add_cert(store.get(), brand.get()) != 1 || !verified(device.get()))
			return;
		Bytes id = certId(device.get());
		dhExp = dhExponent();
		Bytes pub = dhExp.empty() ? Bytes() : dhPower(kDhG, dhExp);
		Bytes sig = pub.empty() ? Bytes() : sign(key.get(), signedMessage(2, item(AuthNonce), pub));
		if (id.empty() || sig.empty()) {
			info("Signatur nicht möglich");
			return;
		}
		set(HostBrandCert, der(brand.get()));
		set(HostDevCert, der(device.get()));
		set(HostId, id);
		set(HostDhKey, pub);
		set(SignatureA, sig);
	}

	/** once the module's certificates, DH key and signature are there: the
	 *  common key, and with it the pairing */
	void finishAuth()
	{
		if (paired || !store || dhExp.empty() || !has(AuthNonce))
			return;
		for (uint8_t id : {ModuleBrandCert, ModuleDevCert, ModuleDhKey, SignatureB})
			if (!has(id))
				return;
		auto import = [this](uint8_t id) {
			const uint8_t *p = item(id).data();
			X509Ptr c(d2i_X509(nullptr, &p, (long)item(id).size()));
			if (!c || !verified(c.get()))
				c.reset();
			return c;
		};
		X509Ptr brand = import(ModuleBrandCert);
		if (!brand || X509_STORE_add_cert(store.get(), brand.get()) != 1)
			return;
		X509Ptr device = import(ModuleDevCert);
		Bytes id = device ? certId(device.get()) : Bytes();
		if (id.empty()) {
			info("Zertifikat des Moduls nicht brauchbar");
			return;
		}
		Bytes common = dhPower(item(ModuleDhKey).data(), dhExp);
		if (common.empty())
			return;
		set(ModuleId, id);
		dhsk = common;
		set(AuthKey, digest(EVP_sha256(), {id, item(HostId), dhsk}));
		paired = true;
		tried = pairings.size(); // the stored ones are out of the game
		info(storePairing(files.pairing, {item(HostId), dhsk, item(AuthKey)}) ? "Modul gekoppelt" : "Modul gekoppelt, aber " + files.pairing + " lässt sich nicht schreiben");
	}

	/** the module asks for the authentication key: the stored pairings in
	 *  turn, then zeros, on which it starts the authentication */
	void nextPairing()
	{
		if (paired || dhAuthRunning())
			return;
		if (tried < pairings.size()) {
			const Pairing &p = pairings[tried++];
			dhsk = p.dhsk;
			set(HostId, p.host);
			set(AuthKey, p.akh);
			return;
		}
		if (!has(HostId))
			set(HostId, Bytes(8));
		set(AuthKey, Bytes(32));
	}

	bool dhAuthRunning() { return has(AuthNonce); }

	/** the module's nonce for the secured channel: its keys */
	void channelKeys()
	{
		Bytes ns(8), dec(32);
		if (RAND_bytes(ns.data(), (int)ns.size()) != 1)
			return;
		set(NsHost, ns);
		Bytes ks = digest(EVP_sha256(), {Bytes(dhsk.end() - 16, dhsk.end()), item(AuthKey), ns, item(NsModule)});
		if (ks.empty() || !aes(kSacSeed, nullptr, ks.data(), dec.data(), 32, true))
			return;
		for (int i = 0; i < 32; i++)
			dec[i] ^= ks[i];
		sek.assign(dec.begin(), dec.begin() + 16);
		sak.assign(dec.begin() + 16, dec.end());
	}

	/* -------------------------------------------------------- the items */

	void streamKey()
	{
		if (!has(KeyPrecursor) || !has(KeyRegister))
			return;
		CiPlusKey k;
		const Bytes &kp = item(KeyPrecursor);
		if (aes(kStreamSeed, nullptr, kp.data(), k.data.data(), 32, true)) {
			for (int i = 0; i < 32; i++)
				k.data[i] ^= kp[i];
			k.parity = item(KeyRegister)[0] & 1;
			if (q.key)
				q.key(k);
		}
		items.erase(KeyPrecursor);
		items.erase(KeyRegister);
	}

	void received(uint8_t id)
	{
		switch (id) {
		case ModuleBrandCert:
		case ModuleDevCert:
		case ModuleDhKey:
		case SignatureB:
			finishAuth();
			break;
		case AuthNonce:
			challenge();
			break;
		case NsModule:
			channelKeys();
			break;
		case KeyPrecursor:
		case KeyRegister:
			streamKey();
			break;
		case UriMessage:
		case ProgramNumber:
			if (has(UriMessage) && !sak.empty())
				set(UriConfirm, digest(EVP_sha256(), {item(UriMessage), digest(EVP_sha256(), {sak})}));
			if (id == UriMessage && q.usage)
				q.usage(item(UriMessage)[1] >> 4 & 3);
			break;
		default:
			break;
		}
	}

	/** id_bitmask, the items the module sends, the ids it wants; the answer
	 *  (id_bitmask, count, items) behind `out`; false: none */
	bool exchange(const uint8_t *p, size_t len, Bytes &out)
	{
		const uint8_t *end = p + len;
		if (len < 3)
			return false;
		uint8_t mask = *p++;
		for (int n = *p++; n > 0; n--) {
			if (end - p < 3)
				return false;
			uint8_t id = p[0];
			size_t l = (size_t)p[1] << 8 | p[2];
			p += 3;
			if ((size_t)(end - p) < l)
				return false;
			if (set(id, Bytes(p, p + l)))
				received(id);
			p += l;
		}
		if (p == end)
			return false;
		uint8_t n = *p++;
		if (n == 0 || end - p < n)
			return false;
		out.push_back(mask);
		out.push_back(n);
		for (; n > 0; n--) {
			uint8_t id = *p++;
			if (id == AuthKey)
				nextPairing();
			const Bytes &v = item(id);
			if (v.empty()) {
				info("Element " + std::to_string(id) + " verlangt, nicht vorhanden");
				return false;
			}
			out.push_back(id);
			out.push_back((uint8_t)(v.size() >> 8));
			out.push_back((uint8_t)v.size());
			out.insert(out.end(), v.begin(), v.end());
			if (out.size() > 4000) // what a module takes in one APDU
				return false;
		}
		return true;
	}

	/* ---------------------------------------------- the secured channel */

	/** header (message number, version, length) and body: padded, signed,
	 *  encrypted */
	void sacSend(uint32_t tag, uint32_t number, Bytes body)
	{
		if (sak.empty())
			return;
		if (body.size() % 16) {
			body.push_back(0x80);
			body.resize((body.size() + 15) / 16 * 16);
		}
		Bytes m;
		put32(m, number);
		put32(m, 0x01000000 | (uint32_t)body.size());
		m.insert(m.end(), body.begin(), body.end());
		uint8_t mac[16];
		Bytes in = {0x04};
		in.insert(in.end(), m.begin(), m.end());
		if (!xcbcMac(sak.data(), in, mac))
			return;
		m.insert(m.end(), mac, mac + 16);
		if (aes(sek.data(), kSacIv, &m[8], &m[8], m.size() - 8, true))
			q.send(tag, m);
	}

	/** decrypted and its signature checked: header and body, without the MAC */
	bool sacReceive(const uint8_t *p, size_t len, Bytes &out)
	{
		if (sak.empty() || len < 8 + 16 || (len - 8) % 16)
			return false;
		out.assign(p, p + len);
		uint8_t mac[16];
		if (!aes(sek.data(), kSacIv, &out[8], &out[8], len - 8, false))
			return false;
		Bytes in = {0x04};
		in.insert(in.end(), out.begin(), out.end() - 16);
		if (!xcbcMac(sak.data(), in, mac) || CRYPTO_memcmp(mac, &out[len - 16], 16) != 0) {
			info("gesicherte Nachricht mit falscher Signatur");
			return false;
		}
		out.resize(len - 16);
		return true;
	}

	static uint32_t number(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

	void apdu(uint32_t tag, const uint8_t *p, size_t len)
	{
		Bytes out, in;
		switch (tag) {
		case kOpenReq:
			open();
			break;
		case kDataReq:
			if (exchange(p, len, out))
				q.send(kDataCnf, out);
			break;
		case kSyncReq:
			q.send(kSyncCnf, {0x00});
			break;
		case kSacDataReq:
			if (sacReceive(p, len, in) && exchange(&in[8], in.size() - 8, out))
				sacSend(kSacDataCnf, number(in.data()), out);
			break;
		case kSacSyncReq:
			if (len < 4 || sak.empty())
				break;
			sacSend(kSacSyncCnf, number(p), {0x00});
			if (!synced)
				info("angemeldet");
			synced = true;
			break;
		default:
			info("APDU nicht behandelt");
			break;
		}
	}
};

ContentControl::ContentControl(const CiPlusFiles &files) : d_(new Impl(*this, files)) {}
ContentControl::~ContentControl() = default;

void ContentControl::apdu(uint32_t tag, const uint8_t *data, size_t len)
{
	d_->apdu(tag, data, len);
}

bool ContentControl::ready() const
{
	return d_->synced;
}

} // namespace ci
} // namespace evo
