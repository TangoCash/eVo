// Title normalisation and season/episode parsing for the metadata lookup;
// the cache: tidying up, moving, media for it.
#include "../modules/metadata/cache.h"
#include "../modules/metadata/match.h"
#include "../lib/storage.h"

#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

using namespace evo::meta;
using namespace evo::storage;

static int failed = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failed++; } } while (0)
#define CHECK_STR(a, b) do { std::string _a = (a), _b = (b); if (_a != _b) { fprintf(stderr, "%s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, _a.c_str(), _b.c_str()); failed++; } } while (0)

static void put(const std::string &path, const std::string &text, int64_t mtime)
{
	FILE *f = fopen(path.c_str(), "wb");
	if (!f)
		return;
	fwrite(text.data(), 1, text.size(), f);
	fclose(f);
	struct timespec t[2] = {};
	t[0].tv_sec = t[1].tv_sec = (time_t)mtime;
	utimensat(AT_FDCWD, path.c_str(), t, 0);
}

static void cache()
{
	char a[] = "/tmp/evo-meta-a-XXXXXX", b[] = "/tmp/evo-meta-b-XXXXXX";
	if (!mkdtemp(a) || !mkdtemp(b)) {
		CHECK(false);
		return;
	}
	const std::string A = a, B = b;
	const int64_t DAY = 86400, now = 2000000000, old = now - 40 * DAY;
	auto has = [](const std::string &p) { return access(p.c_str(), F_OK) == 0; };
	put(A + "/q-new.json", "{\"at\":" + std::to_string(now - 5 * DAY) + ",\"result\":{\"poster\":\"/api/meta/image/img-aa.jpg\",\"still\":\"/api/meta/image/img-bb.png\"}}", now - 5 * DAY);
	put(A + "/q-old.json", "{\"at\":" + std::to_string(old) + ",\"result\":{\"poster\":\"/api/meta/image/img-cc.jpg\",\"still\":\"/api/meta/image/img-aa.jpg\"}}", old);
	put(A + "/q-bad.json", "rubbish", old);
	for (const char *n : {"img-aa.jpg", "img-bb.png", "img-cc.jpg", "img-pin.jpg"})
		put(A + "/" + n, "12345", old);
	put(A + "/img-young.jpg", "12345", now - 3600); // its answer is not stored yet
	put(A + "/img-dd.jpg.tmp", "1", old);
	put(A + "/other.txt", "mine", old);

	mkdir((A + "/sub").c_str(), 0755);
	put(A + "/sub/q-in.json", "{}", old);
	std::string err;
	CHECK(copyTree(A, B, isCacheFile, err) && err.empty());
	CHECK(has(B + "/sub/q-in.json") && treeSize(B + "/sub") == 2);
	clearTree(A + "/sub", nullptr);
	CHECK(rmdir((A + "/sub").c_str()) == 0);
	CHECK(has(B + "/img-aa.jpg") && has(B + "/q-old.json") && !has(B + "/other.txt") && !has(B + "/img-dd.jpg.tmp"));
	struct stat st;
	CHECK(stat((B + "/img-aa.jpg").c_str(), &st) == 0 && st.st_mtime == old && st.st_size == 5);
	CHECK(!copyTree(A, B + "/missing", isCacheFile, err) && !err.empty());

	const Swept r = sweepCache(A, now, 30, "{\"rec:1\":{\"poster\":\"/api/meta/image/img-pin.jpg\"}}");
	CHECK(r.answers == 2 && r.images == 2 && r.bytes > 0);
	CHECK(has(A + "/q-new.json") && has(A + "/img-aa.jpg") && has(A + "/img-bb.png") && has(A + "/img-pin.jpg"));
	CHECK(has(A + "/img-young.jpg") && has(A + "/other.txt"));
	CHECK(!has(A + "/q-old.json") && !has(A + "/q-bad.json") && !has(A + "/img-cc.jpg") && !has(A + "/img-dd.jpg.tmp"));
	const Swept again = sweepCache(A, now, 30, "img-pin.jpg");
	CHECK(again.answers == 0 && again.images == 0);
	// a clock not set yet deletes nothing
	const Swept early = sweepCache(B, 1000, 30, "");
	CHECK(early.images == 0 && has(B + "/q-old.json"));
	clearTree(A, isCacheFile);
	clearTree(B, isCacheFile);
	CHECK(cacheFiles(A).empty() && has(A + "/other.txt"));
	unlink((A + "/other.txt").c_str());
	CHECK(rmdir(a) == 0 && rmdir(b) == 0);

	CHECK_STR(usable("", "/f"), "/f");
	CHECK(validDir("/media/sda1/evo") && validDir("/mnt/nas/a/evo"));
	for (const char *p : {"/media/sda1", "/media/sda1/", "/var/x/y", "/media/sda1/../x", "/media//a/b", "/media/a/b c", "x", "/media/sda1/evo/"})
		CHECK(!validDir(p));
	CHECK_STR(usable("/media/evo-not-there/evo/logos", "/f"), "/f");
	const auto d = parseDisks("/dev/root / ext4 rw 0 0\n/dev/sda1 /media/sda1 ext4 rw,relatime 0 0\n/dev/sdb1 /media/usb vfat ro,noatime 0 0\n"
				  "/dev/mmcblk0p5 /mnt/boot ext4 rw 0 0\nnas:/x /mnt/nas nfs rw 0 0\ntmpfs /media tmpfs rw 0 0\n/dev/sdc1 /media/My\\040Disk ext4 rw 0 0\n");
	CHECK(d.size() == 1);
	if (d.size() == 1) {
		CHECK_STR(d[0].mount, "/media/sda1");
		CHECK_STR(d[0].name, "sda1");
	}
}

int main()
{
	cache();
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
