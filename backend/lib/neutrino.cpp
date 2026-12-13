#include "neutrino.h"

#include <fstream>

namespace evo {
namespace neutrino {

std::map<std::string, std::string> readConf(const std::string &path)
{
	std::map<std::string, std::string> m;
	std::ifstream f(path);
	std::string line;
	while (std::getline(f, line)) {
		while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
			line.pop_back();
		auto eq = line.find('=');
		if (eq != std::string::npos)
			m[line.substr(0, eq)] = line.substr(eq + 1);
	}
	return m;
}

} // namespace neutrino
} // namespace evo
