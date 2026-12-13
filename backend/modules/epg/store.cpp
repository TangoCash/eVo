#include "store.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace evo {
namespace epg {

Event fromEit(const std::string &channelId, const dvb::EitEvent &e)
{
	Event v;
	v.channelId = channelId;
	v.eventId = e.eventId;
	v.start = e.start;
	v.duration = e.duration;
	v.title = e.title;
	v.description = e.description;
	v.genre = e.genre;
	v.rating = e.rating;
	if (!e.shortText.empty() && e.shortText != e.title) {
		// a long short text is the description (news, many private channels)
		if (e.description.empty() && e.shortText.size() > 120)
			v.description = e.shortText;
		else
			v.subtitle = e.shortText;
	}
	return v;
}

void Store::add(const Event &e, bool present, int running)
{
	if (!e.start || e.title.empty())
		return;
	std::lock_guard<std::mutex> l(m_);
	Chan &c = chans_[e.channelId];
	if (present) {
		c.present = e;
		c.havePresent = true;
		c.presentRunning = running == 4;
	}
	auto &v = c.events;
	// the same event or ones it overlaps: replaced
	v.erase(std::remove_if(v.begin(), v.end(),
			       [&](const Event &o) { return o.eventId == e.eventId || (o.start < e.end() && e.start < o.end()); }),
		v.end());
	auto at = std::lower_bound(v.begin(), v.end(), e.start, [](const Event &o, int64_t s) { return o.start < s; });
	v.insert(at, e);
}

bool Store::nowNext(const std::string &id, int64_t t, Event *now, Event *next) const
{
	std::lock_guard<std::mutex> l(m_);
	auto it = chans_.find(id);
	if (it == chans_.end())
		return false;
	const Chan &c = it->second;
	const Event *n = nullptr;
	for (const auto &e : c.events)
		if (e.start <= t && t < e.end()) {
			n = &e;
			break;
		}
	// overrunning: present/following still says it runs
	if (!n && c.havePresent && c.presentRunning && c.present.start <= t && t < c.present.end() + 3 * 3600)
		n = &c.present;
	const Event *x = nullptr;
	int64_t after = n ? n->start + 1 : t;
	for (const auto &e : c.events)
		if (e.start >= after && (!n || e.eventId != n->eventId)) {
			x = &e;
			break;
		}
	if (n && now)
		*now = *n;
	if (x && next)
		*next = *x;
	return n || x;
}

std::vector<Event> Store::range(const std::string &id, int64_t from, int64_t to) const
{
	std::lock_guard<std::mutex> l(m_);
	std::vector<Event> r;
	auto it = chans_.find(id);
	if (it == chans_.end())
		return r;
	for (const auto &e : it->second.events)
		if (e.start < to && from < e.end())
			r.push_back(e);
	return r;
}

std::vector<Event> Store::search(const std::string &q, int64_t t, size_t limit) const
{
	auto lower = [](std::string s) {
		for (auto &ch : s)
			ch = (char)std::tolower((unsigned char)ch);
		return s;
	};
	const std::string lq = lower(q);
	std::vector<Event> r;
	if (lq.empty())
		return r;
	std::lock_guard<std::mutex> l(m_);
	for (const auto &c : chans_)
		for (const auto &e : c.second.events)
			if (e.end() > t && lower(e.title).find(lq) != std::string::npos)
				r.push_back(e);
	std::sort(r.begin(), r.end(), [](const Event &a, const Event &b) { return a.start < b.start; });
	if (r.size() > limit)
		r.resize(limit);
	return r;
}

size_t Store::prune(int64_t t, int64_t until)
{
	std::lock_guard<std::mutex> l(m_);
	size_t n = 0;
	for (auto it = chans_.begin(); it != chans_.end();) {
		auto &v = it->second.events;
		size_t before = v.size();
		v.erase(std::remove_if(v.begin(), v.end(), [&](const Event &e) { return e.end() < t || (until && e.start > until); }), v.end());
		n += before - v.size();
		if (it->second.havePresent && it->second.present.end() + 3 * 3600 < t)
			it->second.havePresent = false;
		if (v.empty() && !it->second.havePresent)
			it = chans_.erase(it);
		else
			++it;
	}
	return n;
}

/* The disc cache: "EVOEPG1\n", then per channel its id, the number of
 * events and the events (fields in a fixed order, numbers in host byte
 * order — the file is read on the box that wrote it). */
namespace {
const char kMagic[8] = {'E', 'V', 'O', 'E', 'P', 'G', '1', '\n'};

template <class T> bool wr(FILE *f, T v) { return fwrite(&v, sizeof v, 1, f) == 1; }
bool wrs(FILE *f, const std::string &s) { return wr(f, (uint32_t)s.size()) && (s.empty() || fwrite(s.data(), s.size(), 1, f) == 1); }
template <class T> bool rd(FILE *f, T &v) { return fread(&v, sizeof v, 1, f) == 1; }
bool rds(FILE *f, std::string &s)
{
	uint32_t n;
	if (!rd(f, n) || n > (1u << 20))
		return false;
	s.resize(n);
	return !n || fread(&s[0], n, 1, f) == 1;
}
} // namespace

bool Store::save(const std::string &path) const
{
	const std::string tmp = path + ".tmp";
	FILE *f = fopen(tmp.c_str(), "wb");
	if (!f)
		return false;
	bool ok = fwrite(kMagic, sizeof kMagic, 1, f) == 1;
	{
		std::lock_guard<std::mutex> l(m_);
		ok = ok && wr(f, (uint32_t)chans_.size());
		for (const auto &c : chans_) {
			ok = ok && wrs(f, c.first) && wr(f, (uint32_t)c.second.events.size());
			for (const auto &e : c.second.events)
				ok = ok && wr(f, e.eventId) && wr(f, (int64_t)e.start) && wr(f, (int32_t)e.duration) && wr(f, (uint8_t)e.genre) &&
				     wr(f, (uint8_t)e.rating) && wrs(f, e.title) && wrs(f, e.subtitle) && wrs(f, e.description);
			if (!ok)
				break;
		}
	}
	ok = fclose(f) == 0 && ok;
	if (!ok || rename(tmp.c_str(), path.c_str()) != 0) {
		remove(tmp.c_str());
		return false;
	}
	return true;
}

long Store::load(const std::string &path, int64_t t)
{
	FILE *f = fopen(path.c_str(), "rb");
	if (!f)
		return -1;
	char magic[8];
	uint32_t nchan;
	long n = 0;
	if (fread(magic, sizeof magic, 1, f) != 1 || memcmp(magic, kMagic, sizeof magic) || !rd(f, nchan)) {
		fclose(f);
		return -1;
	}
	std::map<std::string, Chan> loaded;
	bool ok = true;
	for (uint32_t i = 0; ok && i < nchan; i++) {
		std::string id;
		uint32_t nev;
		ok = rds(f, id) && rd(f, nev);
		Chan c;
		for (uint32_t k = 0; ok && k < nev; k++) {
			Event e;
			uint8_t g, r;
			ok = rd(f, e.eventId) && rd(f, e.start) && rd(f, e.duration) && rd(f, g) && rd(f, r) && rds(f, e.title) &&
			     rds(f, e.subtitle) && rds(f, e.description);
			e.genre = g;
			e.rating = r;
			e.channelId = id;
			if (ok && e.end() >= t)
				c.events.push_back(std::move(e));
		}
		if (ok && !c.events.empty()) {
			n += (long)c.events.size();
			loaded[id] = std::move(c);
		}
	}
	fclose(f);
	if (!ok)
		return -1;
	std::lock_guard<std::mutex> l(m_);
	// what came in meanwhile (live EIT) wins
	for (auto &kv : loaded)
		if (!chans_.count(kv.first))
			chans_[kv.first] = std::move(kv.second);
	return n;
}

size_t Store::channels() const
{
	std::lock_guard<std::mutex> l(m_);
	return chans_.size();
}

size_t Store::events() const
{
	std::lock_guard<std::mutex> l(m_);
	size_t n = 0;
	for (const auto &c : chans_)
		n += c.second.events.size();
	return n;
}

void Store::clear()
{
	std::lock_guard<std::mutex> l(m_);
	chans_.clear();
}

} // namespace epg
} // namespace evo
