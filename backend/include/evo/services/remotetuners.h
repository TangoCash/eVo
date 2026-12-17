// Service "remote-tuners" (module tunershare): the tuners other evo boxes in
// the LAN share, for the dvb module. They come and go with the boxes'
// heartbeat: event "remote-tuners" when the list changed — the dvb module
// adds them behind its own tuners (which always come first) and drops the
// ones gone.
//
// tune() reserves the tuner on the other box, which tunes it and streams the
// TS of the PIDs this box's demux filters ask for into a virtual frontend
// (/dev/misc/vtunerN, as enigma2 attaches USB tuners): the demuxes read it
// like a local frontend's (adapter, frontend), so live TV, recordings,
// picture in picture and the softcam work unchanged. release() frees it on
// the other box. When the other box takes its tuner back or goes away:
// event "remote-tuner-lost" {key}.
#pragma once
#include "evo/services/channels.h"

#include <string>
#include <vector>

namespace evo {
namespace services {

struct RemoteTuner {
	/** "<box id>/<tuner>": stays the same while the box is there */
	std::string key;
	std::string box, boxName;
	int tuner = -1;
	std::vector<std::string> types;   // "DVB-S2", "DVB-C", "DVB-T2"
	std::vector<int> satellites;      // tenths of a degree, east positive
	/** not used on its box (by the box itself or by another one) */
	bool free = false;
};

class RemoteTuners {
public:
	virtual ~RemoteTuners() = default;
	/** the tuners of the boxes this box uses that are online now */
	virtual std::vector<RemoteTuner> list() = 0;
	/** reserves and tunes `key` to `tp` (the channel id, when there is one,
	 *  lets the other box take its own tuning data); `adapter`/`frontend`:
	 *  where the TS arrives. Again on a tuned key: retunes it */
	virtual bool tune(const std::string &key, const Transponder &tp, const std::string &channel, int &adapter, int &frontend,
			  std::string &error) = 0;
	/** frees it on the other box (a no-op when not tuned) */
	virtual void release(const std::string &key) = 0;
	/** TS arrives from the other box */
	virtual bool active(const std::string &key) = 0;
};

} // namespace services
} // namespace evo
