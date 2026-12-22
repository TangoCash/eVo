// Service "sound-prefs" (module system): which audio track the user wants
// (Picture & sound). The dvb module asks it at every zap, the player module
// at the start of a playback. Event "sound-prefs" when it changed.
#pragma once
#include <string>
#include <vector>

namespace evo {
namespace services {

class SoundPrefs {
public:
	virtual ~SoundPrefs() = default;
	/** ISO 639-2 codes, both forms where there are two ("deu", "ger") */
	virtual std::vector<std::string> audioLanguages() = 0;
	/** the AC3 or E-AC3 track before the others of the same language */
	virtual bool preferAc3() = 0;
};

} // namespace services
} // namespace evo
