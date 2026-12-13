// The HDMI video mode (/proc/stb/video/videomode) from the setting
// "resolution": what to write, and the interface size that goes with it.
#pragma once

#include <string>

namespace evo::videomode {

/** the modes "auto" picks from, best first: what the TV reports
 *  (videomode_preferred), at most 1080p — UHD only when chosen */
extern const char *const kAutoOrder[];

/** the mode to write for a setting ("auto", "720p50", "1080p50", ...);
 *  preferred = videomode_preferred (the TV's modes, may be empty),
 *  choices = videomode_choices (the driver's). "" = leave it as it is */
std::string resolve(const std::string &setting, const std::string &preferred, const std::string &choices);

/** the interface's height for a mode: 1080 for 1080i/p and 2160p (the
 *  browser draws 1920x1080, the scaler does the rest), else 720 */
int uiHeight(const std::string &mode);

/** is word w in the space separated list */
bool listed(const std::string &list, const std::string &w);

} // namespace evo::videomode
