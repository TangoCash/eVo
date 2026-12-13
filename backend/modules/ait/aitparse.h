// The AIT (Application Information Table, ETSI TS 102 809 5.3.4, table
// 0x74 on the PID the PMT signals with stream type 0x05): the interactive
// applications a service offers — HbbTV's are application type 0x0010.
// What neutrino's zapit/scanait.cpp takes from it, without libdvbsi++:
// per application the identifier (organisation, application id), the
// control code, the HbbTV profile and version (application descriptor
// 0x00), the names (0x01), the URL — the base of the HTTP transport
// protocol (0x02, protocol 3) followed by the initial path of the simple
// application location (0x15) — and the boundaries (0x17). A transport
// protocol in the common loop counts for the applications without one.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace evo {
namespace ait {

enum ControlCode {
	Autostart = 1,
	Present = 2,
	Destroy = 3,
	Kill = 4,
	Prefetch = 5,
	Remote = 6,
	Disabled = 7,
	PlaybackAutostart = 8,
};

struct Application {
	uint32_t orgId = 0;
	uint16_t appId = 0;
	int controlCode = 0;
	int profile = -1;                  // application_profile, -1 without
	int version[3] = {0, 0, 0};        // major, minor, micro
	bool serviceBound = false;
	int visibility = 3;                // 0 not visible, 1 to apps only, 3 all
	int priority = 0;
	std::string name;                  // the first name
	std::vector<std::pair<std::string, std::string>> names; // language, name
	std::string urlBase, initialPath;  // url = base + initial path
	std::vector<std::string> boundaries;
	std::string url() const { return urlBase + initialPath; }
};

struct Section {
	int applicationType = 0; // 0x10 HbbTV
	bool test = false;
	int version = 0, number = 0, last = 0;
	std::vector<Application> apps;
};

/** one section (CRC not checked: the demux filter does that) */
bool parse(const std::vector<uint8_t> &sec, Section &out);

const char *controlCodeName(int code);

} // namespace ait
} // namespace evo
