// The HDMI video mode (/proc/stb/video/videomode) from the setting
// "resolution": what to write, the modes to offer, what the TV reports,
// and the interface size that goes with a mode.
//
// Mode names are the drivers' (hd51, hd6x alike): "<lines><i|p><Hz>", with
// no Hz meaning 60 ("1080p" = 1080p60, "720p" = 720p60).
#pragma once

#include <string>
#include <vector>

namespace evo::videomode {

/** the modes "auto" picks from, best first: what the TV reports, at most
 *  1080p — 50 Hz first, 60 Hz when the TV has no 50 Hz mode; UHD only
 *  when chosen */
extern const char *const kAutoOrder[];

/** the modes evo offers, in the order shown (720p up to 2160p, 24 to
 *  60 Hz); the list a box shows is this one less what its driver lacks */
extern const char *const kOffered[];

/** the driver's name for an HDMI video code (CEA-861 VIC) of an offered
 *  mode, "" for others (SD, 3D, 100/120 Hz) */
std::string vicName(int vic);

/** the TV's modes from its EDID as the driver reports them, in kOffered
 *  order: videomode_preferred (names) and monitor_modes (hex VICs, one or
 *  more per line, hd6x adds the name after each code). Some drivers miss
 *  modes the TV has (hd51: 2160p50 shown but not listed), so this marks
 *  the safe ones but limits nothing */
std::vector<std::string> tvModes(const std::string &preferred, const std::string &monitorModes);

struct Offer {
	std::string mode;
	bool tv = false; // the TV reports it
};

/** kOffered less what the driver lacks (choices = videomode_choices,
 *  empty: all), each marked when the TV reports it */
std::vector<Offer> offers(const std::string &choices, const std::vector<std::string> &tv);

/** the mode to write for a setting ("auto", "720p50", "1080p", ...);
 *  tv = the TV's modes (tvModes, may be empty), choices = videomode_choices
 *  (the driver's). "" = leave it as it is */
std::string resolve(const std::string &setting, const std::vector<std::string> &tv, const std::string &choices);

/** automatic frame rate: the mode for a video of mHz (decoder framerate,
 *  23976, 25000, ...) when base is the mode without it. 24 fps -> p24,
 *  25/50 -> 50 Hz, 30/60 -> 60 Hz, at base's lines (1080 and 2160 may stand
 *  in for each other: the interface keeps its size). Only modes the TV
 *  reports and the driver has; else, and for other rates, base */
std::string forFrameRate(const std::string &base, int mHz, const std::vector<std::string> &tv, const std::string &choices);

/** the interface's height for a mode: 1080 for 1080i/p and 2160p (the
 *  browser draws 1920x1080, the scaler does the rest), else 720 */
int uiHeight(const std::string &mode);

/** is word w in the space separated list */
bool listed(const std::string &list, const std::string &w);

} // namespace evo::videomode
