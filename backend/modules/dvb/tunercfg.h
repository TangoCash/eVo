// Tuner configuration: the JSON the interface edits (ui/src/api/types.ts,
// TunerConfig) to the sec.h model, and the import of neutrino's
// zapit/frontend.conf, so a box switched from neutrino tunes at once.
#pragma once
#include "sec.h"

#include <json/json.h>
#include <map>
#include <string>

namespace evo {
namespace dvb {

/** the switch configuration of a sat tuner */
sec::Config secConfig(const Json::Value &cfg);
/** the LNB entry of `cfg` for `orbitalPosition`; null when the tuner does
 *  not receive that satellite */
const Json::Value *lnbFor(const Json::Value &cfg, int orbitalPosition);
/** what plan() needs for that satellite (frequency/polarisation set by the caller) */
sec::Target secTarget(const Json::Value &cfg, const Json::Value &lnb);

/** neutrino key=value files */
std::map<std::string, std::string> readKeyValueFile(const std::string &path);
/** TunerConfig for /dev/dvb/adapter<a>/frontend<f> from frontend.conf
 *  (keys fe<a>_<f>_…, the older fe<n>_… for adapter 0); null when the
 *  file has nothing for it. loopFrom (neutrino's master) is taken as an
 *  evod tuner index — the same on single-adapter boxes. */
Json::Value importNeutrino(const std::map<std::string, std::string> &conf, int adapter, int frontend);

/** a configuration nobody has touched yet: sat, one universal LNB on 19.2°E */
Json::Value defaultConfig();

} // namespace dvb
} // namespace evo
