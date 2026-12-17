#include "wire.h"

#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace evo {
namespace tunershare {

using services::Transponder;

Json::Value tpToJson(const Transponder &tp)
{
	static const char *const del[] = {"S", "S2", "C", "T", "T2"};
	static const char *const pol[] = {"H", "V", "L", "R"};
	Json::Value j;
	j["delivery"] = del[(int)tp.delivery];
	j["position"] = tp.orbitalPosition;
	j["frequency"] = tp.frequency;
	j["symbolRate"] = tp.symbolRate;
	j["polarization"] = pol[(int)tp.polarization];
	j["modulation"] = tp.modulation;
	j["fec"] = tp.fec;
	j["inversion"] = tp.inversion;
	j["bandwidth"] = tp.bandwidth;
	j["onid"] = tp.onid;
	j["tsid"] = tp.tsid;
	return j;
}

bool tpFromJson(const Json::Value &j, Transponder &tp)
{
	if (!j.isObject())
		return false;
	std::string d = j.get("delivery", "").asString(), p = j.get("polarization", "H").asString();
	if (d == "S")
		tp.delivery = Transponder::Delivery::DvbS;
	else if (d == "S2")
		tp.delivery = Transponder::Delivery::DvbS2;
	else if (d == "C")
		tp.delivery = Transponder::Delivery::DvbC;
	else if (d == "T")
		tp.delivery = Transponder::Delivery::DvbT;
	else if (d == "T2")
		tp.delivery = Transponder::Delivery::DvbT2;
	else
		return false;
	tp.polarization = p == "V" ? Transponder::Pol::V : p == "L" ? Transponder::Pol::L : p == "R" ? Transponder::Pol::R : Transponder::Pol::H;
	tp.orbitalPosition = j.get("position", 0).asInt();
	tp.frequency = j.get("frequency", 0).asUInt();
	tp.symbolRate = j.get("symbolRate", 0).asUInt();
	tp.modulation = j.get("modulation", -1).asInt();
	tp.fec = j.get("fec", -1).asInt();
	tp.inversion = j.get("inversion", 2).asInt();
	tp.bandwidth = j.get("bandwidth", 0).asUInt();
	tp.onid = (uint16_t)j.get("onid", 0).asUInt();
	tp.tsid = (uint16_t)j.get("tsid", 0).asUInt();
	return tp.frequency > 0;
}

std::string typeFor(const Transponder &tp)
{
	if (tp.isSat())
		return "DVB-S2";
	return tp.delivery == Transponder::Delivery::DvbC ? "DVB-C" : "DVB-T2";
}

bool privateIPv4(uint32_t a)
{
	return (a >> 24) == 10 || (a >> 20) == (172u << 4 | 1) || (a >> 16) == (192u << 8 | 168) || (a >> 16) == (169u << 8 | 254);
}

bool parseJson(const std::string &s, Json::Value &out)
{
	Json::CharReaderBuilder b;
	std::unique_ptr<Json::CharReader> r(b.newCharReader());
	std::string err;
	return r->parse(s.data(), s.data() + s.size(), &out, &err);
}

std::string compactJson(const Json::Value &v)
{
	Json::StreamWriterBuilder w;
	w["indentation"] = "";
	return Json::writeString(w, v);
}

int connectTo(const std::string &host, int port, int timeoutMs, std::string &error)
{
	sockaddr_in sa = {};
	sa.sin_family = AF_INET;
	sa.sin_port = htons((uint16_t)port);
	if (inet_pton(AF_INET, host.c_str(), &sa.sin_addr) != 1) {
		error = "keine IPv4-Adresse: " + host;
		return -1;
	}
	int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (fd < 0) {
		error = strerror(errno);
		return -1;
	}
	if (connect(fd, (sockaddr *)&sa, sizeof sa) < 0 && errno != EINPROGRESS) {
		error = strerror(errno);
		close(fd);
		return -1;
	}
	pollfd p = {fd, POLLOUT, 0};
	int soErr = 0;
	socklen_t l = sizeof soErr;
	if (poll(&p, 1, timeoutMs) <= 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &soErr, &l) < 0 || soErr) {
		error = soErr ? strerror(soErr) : "keine Verbindung (Zeitüberschreitung)";
		close(fd);
		return -1;
	}
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
	return fd;
}

bool sendAll(int fd, const std::string &s)
{
	size_t off = 0;
	while (off < s.size()) {
		ssize_t n = send(fd, s.data() + off, s.size() - off, MSG_NOSIGNAL);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return false;
		off += (size_t)n;
	}
	return true;
}

bool readLine(int fd, std::string &buf, std::string &line, int timeoutMs)
{
	auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
	for (;;) {
		size_t nl = buf.find('\n');
		if (nl != std::string::npos) {
			line = buf.substr(0, nl);
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			buf.erase(0, nl + 1);
			return true;
		}
		if (buf.size() > 65536)
			return false;
		int left = (int)std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()).count();
		if (left <= 0)
			return false;
		pollfd p = {fd, POLLIN, 0};
		int r = poll(&p, 1, left);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return false;
		char b[4096];
		ssize_t n = recv(fd, b, sizeof b, 0);
		if (n <= 0)
			return false;
		buf.append(b, (size_t)n);
	}
}

bool request(const std::string &host, int port, const std::string &line, Json::Value &answer, std::string &error, int timeoutMs)
{
	int fd = connectTo(host, port, 3000, error);
	if (fd < 0)
		return false;
	std::string buf, reply;
	bool ok = sendAll(fd, line + "\n") && readLine(fd, buf, reply, timeoutMs);
	close(fd);
	if (!ok) {
		error = "keine Antwort von " + host;
		return false;
	}
	answer = Json::Value();
	if (reply.compare(0, 2, "OK") == 0) {
		if (reply.size() > 3)
			parseJson(reply.substr(3), answer);
		return true;
	}
	Json::Value e;
	if (reply.compare(0, 4, "ERR ") == 0 && parseJson(reply.substr(4), e))
		error = e.get("message", "abgelehnt").asString();
	else
		error = "unerwartete Antwort";
	return false;
}

} // namespace tunershare
} // namespace evo
