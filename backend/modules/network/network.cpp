// The network module: the box's wired interface as neutrino configures it —
// /etc/network/interfaces (busybox ifupdown: "iface eth0 inet dhcp" or
// static with address, netmask, gateway), /etc/resolv.conf for static DNS,
// /etc/hostname. GET /network gives what is set and what runs (address
// from the interface, gateway from /proc/net/route, link from carrier);
// PUT /network writes the files and restarts the interface (ifdown/ifup in
// the background: the answer goes out first). Other stanzas of the file
// (lo, wlan0, …) stay as they are.
#include "module.h"

#include <arpa/inet.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sstream>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace {

using evo::Request;
using evo::Response;

const char *kInterfaces = "/etc/network/interfaces";

std::string readFile(const std::string &p)
{
	std::ifstream f(p);
	std::stringstream s;
	s << f.rdbuf();
	return s.str();
}

std::string trim(const std::string &s)
{
	size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
	return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

bool writeFile(const std::string &path, const std::string &data)
{
	std::string tmp = path + ".tmp";
	FILE *f = fopen(tmp.c_str(), "w");
	if (!f)
		return false;
	bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
	ok = fclose(f) == 0 && ok;
	if (!ok || rename(tmp.c_str(), path.c_str()) != 0) {
		unlink(tmp.c_str());
		return false;
	}
	return true;
}

bool isIpv4(const std::string &s)
{
	struct in_addr a;
	return inet_pton(AF_INET, s.c_str(), &a) == 1;
}

/** the interface: the one of the default route, else eth0 */
std::string defaultInterface()
{
	std::ifstream f("/proc/net/route");
	std::string line;
	std::getline(f, line);
	while (std::getline(f, line)) {
		std::istringstream l(line);
		std::string ifc, dest;
		if (l >> ifc >> dest && dest == "00000000")
			return ifc;
	}
	return "eth0";
}

std::string gatewayOf(const std::string &ifc)
{
	std::ifstream f("/proc/net/route");
	std::string line;
	std::getline(f, line);
	while (std::getline(f, line)) {
		std::istringstream l(line);
		std::string i, dest, gw;
		if (l >> i >> dest >> gw && i == ifc && dest == "00000000") {
			struct in_addr a;
			a.s_addr = (in_addr_t)strtoul(gw.c_str(), nullptr, 16);
			return inet_ntoa(a);
		}
	}
	return "";
}

void addressOf(const std::string &ifc, std::string &addr, std::string &mask)
{
	struct ifaddrs *list = nullptr;
	if (getifaddrs(&list) != 0)
		return;
	for (auto *i = list; i; i = i->ifa_next) {
		if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || ifc != i->ifa_name)
			continue;
		char b[INET_ADDRSTRLEN];
		inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_addr)->sin_addr, b, sizeof b);
		addr = b;
		if (i->ifa_netmask) {
			inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_netmask)->sin_addr, b, sizeof b);
			mask = b;
		}
		break;
	}
	freeifaddrs(list);
}

/** the "iface <ifc> inet …" stanza of the file: method and options */
struct Stanza {
	bool found = false;
	std::string method; // dhcp | static
	std::string address, netmask, gateway;
};

Stanza readStanza(const std::string &text, const std::string &ifc)
{
	Stanza s;
	std::istringstream in(text);
	std::string line;
	bool inside = false;
	while (std::getline(in, line)) {
		std::istringstream l(trim(line));
		std::string w;
		l >> w;
		if (w == "iface") {
			std::string name, fam, method;
			l >> name >> fam >> method;
			inside = name == ifc && fam == "inet";
			if (inside) {
				s.found = true;
				s.method = method;
			}
		} else if (w == "auto" || w == "allow-hotplug" || w == "mapping" || w == "source") {
			inside = false;
		} else if (inside) {
			std::string v;
			l >> v;
			if (w == "address")
				s.address = v;
			else if (w == "netmask")
				s.netmask = v;
			else if (w == "gateway")
				s.gateway = v;
		}
	}
	return s;
}

/** the file with `ifc`'s inet stanza replaced (added when missing) */
std::string writeStanza(const std::string &text, const std::string &ifc, const Json::Value &c)
{
	std::ostringstream st;
	if (c.get("dhcp", true).asBool())
		st << "iface " << ifc << " inet dhcp\n";
	else {
		st << "iface " << ifc << " inet static\n";
		st << "\taddress " << c["address"].asString() << "\n";
		st << "\tnetmask " << c["netmask"].asString() << "\n";
		if (!c.get("gateway", "").asString().empty())
			st << "\tgateway " << c["gateway"].asString() << "\n";
	}
	std::istringstream in(text);
	std::ostringstream out;
	std::string line;
	bool inside = false, written = false, haveAuto = false;
	while (std::getline(in, line)) {
		std::istringstream l(trim(line));
		std::string w;
		l >> w;
		if (w == "iface") {
			std::string name, fam;
			l >> name >> fam;
			inside = name == ifc && fam == "inet";
			if (inside) {
				out << st.str();
				written = true;
				continue;
			}
		} else if (w == "auto" || w == "allow-hotplug" || w == "mapping" || w == "source") {
			inside = false;
			std::string n;
			while (l >> n)
				if (n == ifc)
					haveAuto = true;
		} else if (inside)
			continue; // the old options
		out << line << "\n";
	}
	if (!written) {
		if (!haveAuto)
			out << "auto " << ifc << "\n";
		out << st.str();
	}
	return out.str();
}

class NetworkModule : public evo::Module {
public:
	evo::ModuleInfo info() const override
	{
		evo::ModuleInfo i;
		i.name = "network";
		i.title = "Netzwerk";
		i.version = "0.1";
		i.features = {"network"};
		return i;
	}

	bool start(evo::Context &ctx) override
	{
		ctx_ = &ctx;
		ctx.http().add("GET", "/network", [this](const Request &) { return Response::json(current()); });
		ctx.http().add("PUT", "/network", [this](const Request &r) { return apply(r.body); });
		return true;
	}

	void stop() override {}

private:
	Json::Value current()
	{
		std::string ifc = defaultInterface();
		Stanza s = readStanza(readFile(kInterfaces), ifc);
		Json::Value j;
		j["interface"] = ifc;
		j["dhcp"] = !s.found || s.method != "static";
		std::string addr, mask;
		addressOf(ifc, addr, mask);
		j["address"] = addr.empty() ? s.address : addr;
		j["netmask"] = mask.empty() ? s.netmask : mask;
		std::string gw = gatewayOf(ifc);
		j["gateway"] = gw.empty() ? s.gateway : gw;
		j["dns"] = Json::arrayValue;
		std::istringstream rc(readFile("/etc/resolv.conf"));
		std::string line;
		while (std::getline(rc, line)) {
			std::istringstream l(line);
			std::string w, v;
			if (l >> w >> v && w == "nameserver")
				j["dns"].append(v);
		}
		char host[256] = "";
		gethostname(host, sizeof host - 1);
		j["hostname"] = host;
		std::string mac = trim(readFile("/sys/class/net/" + ifc + "/address"));
		if (!mac.empty())
			j["mac"] = mac;
		j["connected"] = trim(readFile("/sys/class/net/" + ifc + "/carrier")) == "1";
		return j;
	}

	Response apply(const Json::Value &b)
	{
		std::string ifc = b.get("interface", defaultInterface()).asString();
		if (ifc.empty() || ifc.find_first_of("/ \t\n") != std::string::npos || access(("/sys/class/net/" + ifc).c_str(), F_OK) != 0)
			return Response::error(400, "bad-interface", "Unbekannte Schnittstelle " + ifc);
		// without dhcp the address stays as it is (a PUT of the hostname
		// alone must not turn a static address into DHCP)
		bool setAddr = b.isMember("dhcp");
		bool dhcp = setAddr && b["dhcp"].asBool();
		if (setAddr && !dhcp) {
			if (!isIpv4(b.get("address", "").asString()) || !isIpv4(b.get("netmask", "").asString()))
				return Response::error(400, "bad-address", "Adresse und Netzmaske im Format 192.168.1.10");
			std::string gw = b.get("gateway", "").asString();
			if (!gw.empty() && !isIpv4(gw))
				return Response::error(400, "bad-gateway", "Gateway im Format 192.168.1.1");
			for (const auto &d : b["dns"])
				if (!isIpv4(d.asString()))
					return Response::error(400, "bad-dns", "DNS-Server im Format 192.168.1.1");
		}
		std::string host = b.get("hostname", "").asString();
		for (char c : host)
			if (!isalnum((unsigned char)c) && c != '-' && c != '.')
				return Response::error(400, "bad-hostname", "Gerätename: Buchstaben, Ziffern, - und .");

		bool changed = false;
		if (setAddr) {
			std::string before = readFile(kInterfaces);
			std::string after = writeStanza(before, ifc, b);
			changed = after != before;
			if (changed && !writeFile(kInterfaces, after))
				return Response::error(500, "write-failed", std::string("Kann ") + kInterfaces + " nicht schreiben");
		}
		if (setAddr && !dhcp && b["dns"].size()) {
			std::string rc;
			for (const auto &d : b["dns"])
				rc += "nameserver " + d.asString() + "\n";
			if (rc != readFile("/etc/resolv.conf")) {
				writeFile("/etc/resolv.conf", rc);
				changed = true;
			}
		}
		if (!host.empty()) {
			char cur[256] = "";
			gethostname(cur, sizeof cur - 1);
			if (host != cur) {
				writeFile("/etc/hostname", host + "\n");
				sethostname(host.c_str(), host.size());
			}
		}
		if (changed) {
			ctx_->log().info("Netzwerk: " + ifc + (dhcp ? " per DHCP" : " " + b["address"].asString()) + ", wird neu gestartet");
			// after the answer: ifdown takes the address away
			std::string cmd = "(sleep 1; ifdown " + ifc + "; ifup " + ifc + ") >/dev/null 2>&1 &";
			if (system(cmd.c_str()) != 0)
				ctx_->log().warn("ifup " + ifc + " nicht gestartet");
		}
		Json::Value j = current();
		if (!setAddr)
			return Response::json(j);
		// the new settings, before ifup has them
		j["dhcp"] = dhcp;
		if (!dhcp) {
			j["address"] = b["address"];
			j["netmask"] = b["netmask"];
			j["gateway"] = b.get("gateway", "");
		}
		return Response::json(j);
	}

	evo::Context *ctx_ = nullptr;
};

} // namespace

EVO_MODULE(NetworkModule)
