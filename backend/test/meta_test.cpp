// Title normalisation and season/episode parsing for the metadata lookup.
#include "../modules/metadata/match.h"

#include <cstdio>
#include <string>

using namespace evo::meta;

static int failed = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failed++; } } while (0)
#define CHECK_STR(a, b) do { std::string _a = (a), _b = (b); if (_a != _b) { fprintf(stderr, "%s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, _a.c_str(), _b.c_str()); failed++; } } while (0)

int main()
{
	int y = 0;
	CHECK_STR(searchTitle("Der Pate (1972)", &y), "Der Pate");
	CHECK(y == 1972);
	CHECK_STR(searchTitle("Tatort (HD)"), "Tatort");
	CHECK_STR(searchTitle("Die Simpsons - Folge 12"), "Die Simpsons");
	CHECK_STR(searchTitle("Navy CIS [Wdh.]"), "Navy CIS");
	CHECK_STR(searchTitle("Mythos Normannen"), "Mythos Normannen");
	CHECK_STR(compareKey("The Big Bang Theory"), "bigbangtheory");
	CHECK_STR(compareKey("Big Bang Theory"), "bigbangtheory");
	CHECK_STR(compareKey("Rizzoli & Isles"), "rizzoliundisles");
	CHECK(compareKey("Die Höhle der Löwen") == compareKey("Höhle der Löwen"));
	CHECK(compareKey("Dieter") == "dieter"); // no article inside a word
	int s = -1, e = -1;
	CHECK(seasonEpisode("S03E05 Der Plan", s, e) && s == 3 && e == 5);
	CHECK(seasonEpisode("Staffel 2, Folge 11", s, e) && s == 2 && e == 11);
	CHECK(seasonEpisode("Der Fall 4x07", s, e) && s == 4 && e == 7);
	CHECK(seasonEpisode("Folge 128: Im Netz", s, e) && s == 0 && e == 128);
	CHECK(seasonEpisode("Verloren (23)", s, e) && s == 0 && e == 23);
	CHECK(!seasonEpisode("Von Troja nach Ithaka", s, e));
	CHECK(!seasonEpisode("Deutschland 2022", s, e));
	if (failed) {
		fprintf(stderr, "meta: %d checks failed\n", failed);
		return 1;
	}
	printf("meta: ok\n");
	return 0;
}
