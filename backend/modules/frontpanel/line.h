// The text line of the frontpanel module: what of a text longer than the
// display is to be seen at a moment. It runs to its end and back again.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace evo::frontpanel {

constexpr int64_t kStepMs = 250; // a character on
constexpr int64_t kRestMs = 1000; // at either end

/** the UTF-8 characters of a text */
inline std::vector<std::string> characters(const std::string &s)
{
	std::vector<std::string> r;
	for (char c : s) {
		if (r.empty() || (c & 0xc0) != 0x80)
			r.emplace_back();
		r.back() += c;
	}
	return r;
}

inline int hidden(const std::string &s, int width)
{
	return std::max(0, (int)characters(s).size() - width);
}

/** the part to show `ms` after the text appeared */
inline std::string window(const std::string &s, int width, int64_t ms)
{
	const std::vector<std::string> c = characters(s);
	const int more = (int)c.size() - width;
	if (more <= 0)
		return s;
	const int64_t way = more * kStepMs, at = std::max<int64_t>(ms, 0) % (2 * (kRestMs + way));
	int64_t from;
	if (at < kRestMs + way) // rest at the start, then to the end
		from = std::max<int64_t>(0, at - kRestMs + kStepMs - 1) / kStepMs;
	else // rest at the end, then back
		from = more - std::max<int64_t>(0, at - 2 * kRestMs - way + kStepMs - 1) / kStepMs;
	std::string r;
	for (int i = 0; i < width; i++)
		r += c[(size_t)(std::min<int64_t>(std::max<int64_t>(from, 0), more) + i)];
	return r;
}

/** how long until all of it has been seen */
inline int64_t seenAfter(const std::string &s, int width)
{
	const int more = hidden(s, width);
	return more ? 2 * kRestMs + more * kStepMs : 0;
}

/** hours and minutes in the middle; four digits: with the colon if it has one */
inline std::string clockLine(int hour, int minute, int width, bool colon)
{
	char b[16];
	snprintf(b, sizeof b, colon ? "%02d:%02d" : "%02d%02d", hour % 100, minute % 100);
	return std::string((size_t)std::max(0, (width - 5) / 2), ' ') + b;
}

/** a number at the right edge of a display of digits */
inline std::string digits(int n, int width)
{
	std::string s = std::to_string(n);
	return std::string((size_t)std::max(0, width - (int)s.size()), ' ') + s;
}

} // namespace evo::frontpanel
