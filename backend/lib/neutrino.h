// neutrino's settings file (/var/tuxbox/config/neutrino.conf, key=value per
// line), for the modules that take values from it into their own settings:
// once when they have none, and again on their POST …/import.
#pragma once
#include <map>
#include <string>

namespace evo {
namespace neutrino {

/** empty when the file is missing */
std::map<std::string, std::string> readConf(const std::string &path = "/var/tuxbox/config/neutrino.conf");

} // namespace neutrino
} // namespace evo
