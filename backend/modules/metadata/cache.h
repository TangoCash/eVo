// The metadata cache on disc: answers (q-<hash>.json, {at, result}) and the
// images they name (img-<hash>.jpg|png). Other files are left alone.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace evo {
namespace meta {

struct CacheFile {
	std::string name;
	int64_t size = 0, mtime = 0;
};
/** the cache's files in `dir`, ".tmp" ones of a broken write included */
std::vector<CacheFile> cacheFiles(const std::string &dir);

struct Swept {
	int answers = 0, images = 0;
	int64_t bytes = 0;
};
/** deletes answers older than `days`, then the images neither an answer
 *  left nor `keep` (any text) names. Images of the last day stay: a lookup
 *  under way stores its answer last. */
Swept sweepCache(const std::string &dir, int64_t now, int days, const std::string &keep);

/** by its name: an answer or an image (for lib/storage) */
bool isCacheFile(const std::string &name);

} // namespace meta
} // namespace evo
