// Media for a module's bulky files, and moving the files there (the
// storage module and those that join it).
#pragma once
#include <json/json.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace evo {
namespace storage {

struct Disk {
	std::string mount, name;
};
/** writable media below /media and /mnt, without the box's flash and network
 *  shares; `mounts`: /proc/mounts */
std::vector<Disk> parseDisks(const std::string &mounts);
std::vector<Disk> disks();
/** [{path, name}]: the directory `sub` of each medium */
Json::Value options(const std::string &sub);
/** a plain absolute path below a directory of /media or /mnt */
bool validDir(const std::string &path);

/** `want`, or `flash` when that is empty or its medium not mounted: nothing
 *  goes into an empty mount point */
std::string usable(const std::string &want, const std::string &flash);

void mkdirs(const std::string &path);
/** bytes of all files below `dir` */
int64_t treeSize(const std::string &dir);

/** by a file's name: whether it belongs to what is moved (none: all) */
using Accept = std::function<bool(const std::string &)>;
/** copies the files `to` lacks or has older, with subdirectories and times; unfinished
 *  ".tmp" ones not. False with `err` when one fails */
bool copyTree(const std::string &from, const std::string &to, const Accept &accept, std::string &err);
/** all of a module's files to `to`: made when missing, then copied, then
 *  `commit` (from now on `to` is used), what came late, and the old ones
 *  deleted. False with `err`: nothing changed */
bool moveTree(const std::string &from, const std::string &to, const Accept &accept, const std::function<void()> &commit, std::string &err);
/** the files of a directory used before; it goes then */
void adopt(const std::string &old, const std::string &now);
/** deletes the files, and subdirectories left empty; `dir` stays */
void clearTree(const std::string &dir, const Accept &accept);

} // namespace storage
} // namespace evo
