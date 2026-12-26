// Host test of the front display's text line (modules/frontpanel/line.h).
#include "../modules/frontpanel/line.h"

#include <iostream>

static int failures = 0;
#define CHECK(c) \
	do { \
		if (!(c)) { \
			std::cerr << __FILE__ << ":" << __LINE__ << ": " #c "\n"; \
			failures++; \
		} \
	} while (0)

using namespace evo::frontpanel;

int main()
{
	// what fits stands still
	CHECK(window("Das Erste HD", 16, 0) == "Das Erste HD");
	CHECK(window("Das Erste HD", 16, 99999) == "Das Erste HD");
	CHECK(seenAfter("1234567890123456", 16) == 0);

	// to the end and back, a rest at both
	const std::string s = "abcdefg"; // 4 wide: 3 steps
	CHECK(window(s, 4, 0) == "abcd");
	CHECK(window(s, 4, 1000) == "abcd");
	CHECK(window(s, 4, 1250) == "bcde");
	CHECK(window(s, 4, 1500) == "cdef");
	CHECK(window(s, 4, 1750) == "defg");
	CHECK(window(s, 4, 2750) == "defg");
	CHECK(window(s, 4, 3000) == "cdef");
	CHECK(window(s, 4, 3250) == "bcde");
	CHECK(window(s, 4, 3500) == "abcd");
	CHECK(window(s, 4, 4500) == "abcd");
	CHECK(window(s, 4, 4750) == "bcde");
	CHECK(seenAfter(s, 4) == 2750);

	// never more than one character at a time, always full, umlauts whole
	const std::string u = "Österreichisches Fernsehen für Köln";
	std::string last = window(u, 16, 0);
	for (int64_t t = 0; t < 40000; t += 50) {
		const std::string w = window(u, 16, t);
		CHECK(characters(w).size() == 16);
		if (w != last) {
			auto a = characters(last), b = characters(w);
			CHECK(std::equal(a.begin() + 1, a.end(), b.begin()) || std::equal(b.begin() + 1, b.end(), a.begin()));
		}
		last = w;
	}
	CHECK(window(u, 16, 0) == "Österreichisches");
	CHECK(window(u, 16, 1000 + 19 * 250) == "rnsehen für Köln");

	CHECK(clockLine(7, 5, 16, true) == "     07:05");
	CHECK(clockLine(17, 45, 4, true) == "17:45");
	CHECK(clockLine(17, 45, 4, false) == "1745");
	CHECK(digits(7, 4) == "   7");
	CHECK(digits(12345, 4) == "12345");

	std::cout << (failures ? "frontpanel: FAILED\n" : "frontpanel: all ok\n");
	return failures ? 1 : 0;
}
