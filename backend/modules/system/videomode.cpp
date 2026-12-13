#include "videomode.h"

#include <sstream>

namespace evo::videomode {

const char *const kAutoOrder[] = {"1080p50", "1080i50", "720p50", nullptr};

bool listed(const std::string &list, const std::string &w)
{
	std::istringstream in(list);
	std::string x;
	while (in >> x)
		if (x == w)
			return true;
	return false;
}

std::string resolve(const std::string &setting, const std::string &preferred, const std::string &choices)
{
	if (setting.empty() || setting == "auto") {
		for (int i = 0; kAutoOrder[i]; ++i)
			if (listed(preferred, kAutoOrder[i]) && (choices.empty() || listed(choices, kAutoOrder[i])))
				return kAutoOrder[i];
		return ""; // the TV says nothing usable: keep the mode
	}
	if (!choices.empty() && !listed(choices, setting))
		return "";
	return setting;
}

int uiHeight(const std::string &mode)
{
	return mode.rfind("1080", 0) == 0 || mode.rfind("2160", 0) == 0 ? 1080 : 720;
}

} // namespace evo::videomode
