// What the repository of the channel lists holds: one directory per
// satellite ("19.2E") or network with services.xml and bouquets.xml, both
// without the <zapit> element around them; start/ and end/ have that.
#pragma once
#include <json/json.h>

#include <string>
#include <vector>

namespace evo {
namespace lists {

struct Region {
	std::string id; // the directory
	/** from the two files' hashes: another one = other lists */
	std::string version;
	/** tenths of a degree, east positive; only when `sat` */
	int position = 0;
	bool sat = false;
};

/** "19.2E" → 192, "30.0W" → -300 */
bool positionOf(const std::string &id, int &position);
/** a directory name that may go into an address and a setting */
bool validId(const std::string &id);
/** GitHub's answer to git/trees/<branch>?recursive=1; satellites from west
 *  to east, then the others */
std::vector<Region> regions(const Json::Value &tree);
/** the date in "Datei erstellt am Dienstag, den 01.12.2026 …" as
 *  "2026-12-01", "" without one */
std::string createdDate(const std::string &xml);
/** the directories' files as one zapit file */
std::string document(const std::vector<std::string> &parts);

} // namespace lists
} // namespace evo
