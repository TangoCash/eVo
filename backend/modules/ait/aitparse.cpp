#include "aitparse.h"
#include "eit.h" // dvbText

namespace evo {
namespace ait {

namespace {

/** an URL base (or extension) of the HTTP transport selector bytes */
std::string str(const uint8_t *p, size_t n) { return std::string((const char *)p, n); }

struct Transport {
	bool have = false;
	std::string urlBase;
};

/** transport_protocol_descriptor (TS 102 809 5.3.6): protocol 3 = HTTP,
 *  selector: URL_base_length, URL_base, URL_extension_count, … */
void transport(const uint8_t *d, size_t l, Transport &t)
{
	if (l < 3)
		return;
	int protocol = d[0] << 8 | d[1];
	if (protocol != 3)
		return;
	size_t p = 3;
	if (p + 1 > l)
		return;
	size_t n = d[p++];
	if (p + n > l)
		return;
	t.urlBase = str(d + p, n);
	t.have = true;
}

/** the descriptors of an application (or the common loop) */
void descriptors(const uint8_t *p, size_t len, Application *app, Transport &tp)
{
	size_t i = 0;
	while (i + 2 <= len) {
		uint8_t tag = p[i], l = p[i + 1];
		const uint8_t *d = p + i + 2;
		if (i + 2 + l > len)
			break;
		switch (tag) {
		case 0x00: // application_descriptor
			if (app && l >= 1) {
				size_t pl = d[0];
				if (1 + pl <= l && pl >= 5) {
					app->profile = d[1] << 8 | d[2];
					app->version[0] = d[3];
					app->version[1] = d[4];
					app->version[2] = d[5];
				}
				if (1 + pl + 2 <= l) {
					app->serviceBound = (d[1 + pl] & 0x80) != 0;
					app->visibility = (d[1 + pl] >> 5) & 3;
					app->priority = d[2 + pl];
				}
			}
			break;
		case 0x01: // application_name_descriptor
			if (app) {
				size_t k = 0;
				while (k + 4 <= l) {
					std::string lang = str(d + k, 3);
					size_t n = d[k + 3];
					if (k + 4 + n > l)
						break;
					std::string name = evo::dvb::dvbText(d + k + 4, n);
					app->names.push_back({lang, name});
					if (app->name.empty())
						app->name = name;
					k += 4 + n;
				}
			}
			break;
		case 0x02: // transport_protocol_descriptor
			transport(d, l, tp);
			break;
		case 0x15: // simple_application_location_descriptor
			if (app)
				app->initialPath = str(d, l);
			break;
		case 0x17: // simple_application_boundary_descriptor
			if (app && l >= 1) {
				size_t k = 1;
				for (int n = d[0]; n > 0 && k < l; n--) {
					size_t bl = d[k++];
					if (k + bl > l)
						break;
					app->boundaries.push_back(str(d + k, bl));
					k += bl;
				}
			}
			break;
		default:
			break;
		}
		i += 2 + l;
	}
}

} // namespace

bool parse(const std::vector<uint8_t> &s, Section &out)
{
	if (s.size() < 14 || s[0] != 0x74)
		return false;
	size_t len = 3 + (((s[1] & 0x0f) << 8) | s[2]);
	if (len > s.size() || len < 14)
		return false;
	size_t end = len - 4; // CRC
	out = Section();
	out.test = (s[3] & 0x80) != 0;
	out.applicationType = (s[3] & 0x7f) << 8 | s[4];
	out.version = (s[5] >> 1) & 0x1f;
	out.number = s[6];
	out.last = s[7];
	size_t p = 8;
	size_t cl = ((s[p] & 0x0f) << 8) | s[p + 1];
	p += 2;
	if (p + cl + 2 > end)
		return false;
	Transport common;
	descriptors(&s[p], cl, nullptr, common);
	p += cl;
	size_t al = ((s[p] & 0x0f) << 8) | s[p + 1];
	p += 2;
	size_t aend = p + al;
	if (aend > end)
		return false;
	while (p + 9 <= aend) {
		Application a;
		a.orgId = (uint32_t)s[p] << 24 | (uint32_t)s[p + 1] << 16 | (uint32_t)s[p + 2] << 8 | s[p + 3];
		a.appId = (uint16_t)(s[p + 4] << 8 | s[p + 5]);
		a.controlCode = s[p + 6];
		size_t dl = ((s[p + 7] & 0x0f) << 8) | s[p + 8];
		p += 9;
		if (p + dl > aend)
			return false;
		Transport own;
		descriptors(&s[p], dl, &a, own);
		a.urlBase = own.have ? own.urlBase : common.urlBase;
		out.apps.push_back(a);
		p += dl;
	}
	return true;
}

const char *controlCodeName(int code)
{
	switch (code) {
	case Autostart: return "autostart";
	case Present: return "present";
	case Destroy: return "destroy";
	case Kill: return "kill";
	case Prefetch: return "prefetch";
	case Remote: return "remote";
	case Disabled: return "disabled";
	case PlaybackAutostart: return "playback-autostart";
	default: return "unknown";
	}
}

} // namespace ait
} // namespace evo
