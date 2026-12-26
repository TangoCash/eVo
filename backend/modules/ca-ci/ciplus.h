// CI+ content control (resource 008C1001) for one module: the
// authentication with the host's certificates (root.pem, customer.pem,
// device.pem with its private key), the secured channel (SAC) and the keys
// under which the module scrambles its stream on the way back to the box.
// From libstb-hal's libdvbci (dvbci_ccmgr.cpp, dh_rsa_misc.cpp,
// aes_xcbc_mac.cpp, themselves from enigma2's CI+ patches); on OpenSSL 3's
// EVP calls.
//
// The pairing is kept in the file libstb-hal uses too (up to five entries
// of host id, DH key and authentication key), so a module paired under
// neutrino is not paired anew here.
//
// Single-threaded, as Stack: `send` and `key` are called back from apdu().
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace evo {
namespace ci {

struct CiPlusFiles {
	std::string root = "/etc/ssl/certs/root.pem";
	std::string customer = "/etc/ssl/certs/customer.pem";
	std::string device = "/etc/ssl/certs/device.pem"; // with the private key
	std::string pairing;                              // /etc/ci_auth_slot_<n>.bin

	/** the certificates are there: CI+ can be offered */
	bool complete() const;
};

/** the key for the box's descrambler: AES-128 key, then the IV */
struct CiPlusKey {
	std::array<uint8_t, 32> data{};
	int parity = 0; // 0 even, 1 odd
};

class ContentControl {
public:
	explicit ContentControl(const CiPlusFiles &files);
	~ContentControl();

	std::function<void(uint32_t tag, const std::vector<uint8_t> &body)> send; // an APDU to the module
	std::function<void(const CiPlusKey &)> key;                               // a new key
	std::function<void(int emi)> usage;                                       // the usage rules came; EMI 0: copy freely, the module sends in the clear
	std::function<void(const std::string &)> log;                             // optional

	/** an APDU of the session */
	void apdu(uint32_t tag, const uint8_t *data, size_t len);
	/** authenticated, and the secured channel stands */
	bool ready() const;

private:
	struct Impl;
	std::unique_ptr<Impl> d_;
};

} // namespace ci
} // namespace evo
