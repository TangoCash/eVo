// XMLTV (http://wiki.xmltv.org/index.php/XMLTVFormat), the programme guide
// of IPTV playlists: <channel id> with <display-name>s, <programme channel
// start stop> with <title>, <sub-title>, <desc>, <category>, <rating>.
// Read element by element from the (gzip-compressed or plain) file, so a
// large guide never sits in memory as a whole.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace evo {
namespace epg {

struct XmltvProgramme {
	std::string channel; // the <channel id> it belongs to
	int64_t start = 0, stop = 0;
	std::string title, subtitle, description, category;
	int rating = 0;
};

struct XmltvHandler {
	/** a <channel>: its id and display names */
	std::function<void(const std::string &id, const std::vector<std::string> &names)> channel;
	std::function<void(const XmltvProgramme &p)> programme;
};

/** reads `data` (gzip or plain XML; moved in, a guide can be large); false + reason when it is neither
 *  or the gzip stream breaks off */
bool readXmltv(std::string data, const XmltvHandler &h, std::string &error);

/** "20261214180000 +0100" → Unix time; 0 when it is not one */
int64_t xmltvTime(const std::string &s);

} // namespace epg
} // namespace evo
