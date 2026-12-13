// The programme guide in memory: per channel the events sorted by start.
// A new event replaces the one with its id and those it overlaps (the
// broadcaster moved the schedule); present/following keeps the running
// programme also when it overruns its announced end.
#pragma once
#include "eit.h"

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace evo {
namespace epg {

struct Event {
	std::string channelId;
	uint16_t eventId = 0;
	int64_t start = 0;
	int32_t duration = 0;
	std::string title, subtitle, description;
	int genre = 0, rating = 0;
	int64_t end() const { return start + (duration > 0 ? duration : 1); }
};

/** an EIT event as the interface shows it: the short text becomes the
 *  subtitle, or the description when it is long and nothing else is */
Event fromEit(const std::string &channelId, const dvb::EitEvent &e);

class Store {
public:
	/** `present`: the event came as present of present/following */
	void add(const Event &e, bool present = false, int running = 0);
	/** the running programme at `t` and the one after it */
	bool nowNext(const std::string &channelId, int64_t t, Event *now, Event *next) const;
	/** events overlapping [from, to) */
	std::vector<Event> range(const std::string &channelId, int64_t from, int64_t to) const;
	/** titles containing `q` (ASCII case-insensitive), not over before `t` */
	std::vector<Event> search(const std::string &q, int64_t t, size_t limit) const;
	/** drops what ended before `t` and what starts after `until` (0 = no
	 *  limit), and channels left without events; the number dropped */
	size_t prune(int64_t t, int64_t until = 0);
	/** writes everything to `path` (via a temporary file); false on error */
	bool save(const std::string &path) const;
	/** reads a file save() wrote, leaving out what ended before `t`;
	 *  the number of events, -1 when there is no usable file */
	long load(const std::string &path, int64_t t);
	size_t channels() const;
	size_t events() const;
	void clear();

private:
	struct Chan {
		std::vector<Event> events;
		Event present;
		bool havePresent = false;
		bool presentRunning = false;
	};
	mutable std::mutex m_;
	std::map<std::string, Chan> chans_;
};

} // namespace epg
} // namespace evo
