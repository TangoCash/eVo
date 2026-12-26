// The boot slots of a multiboot box from the files on its boot partition,
// by the rules enigma2 (Tools/MultiBoot.py) and neutrino's plugin
// stb-startup go by, so that all three can be used in turn:
//   STARTUP                      what the loader boots
//   STARTUP_<n>, STARTUP_LINUX_<n>[_BOXMODE_<m>]
//                                the slots; choosing one copies its file to
//                                STARTUP, they themselves are never changed
// Boxmode (hd51, h7, bre2ze4k: "<driver>_4.boxmode=1" or "=12" in the
// line): enigma2's images have a file for each, others one per slot, whose
// line is changed for the other mode as stb-startup does.
#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace evo {
namespace multiboot {

/** what a boot line or the kernel's command line starts */
struct Target {
	std::string root;   // "/dev/mmcblk0p8"
	std::string subdir; // "linuxrootfs3", "" = the partition's own root
	std::string mode;   // boxmode, "" without
	bool operator==(const Target &o) const { return root == o.root && subdir == o.subdir; }
};
Target target(const std::string &line);

struct Slot {
	int number = 0;
	Target target;
	/** boxmode → the file's content ("" = none in the line) */
	std::map<std::string, std::string> files;
	/** the modes to choose from, empty when there is no choice */
	std::vector<std::string> modes() const;
	/** what STARTUP gets; `mode` "" or not possible: the slot's own */
	std::string startup(const std::string &mode) const;
};

/** file name → content of the boot partition; by number. Android, recovery,
 *  USB and disabled entries are left out */
std::vector<Slot> slots(const std::map<std::string, std::string> &files);
/** the slot that starts, 0 = none of them */
int slotOf(const std::vector<Slot> &s, const Target &t);

/** `line` for another boxmode (1 or 12), as stb-startup writes it */
std::string withMode(const std::string &line, const std::string &mode);

struct Image {
	std::string name, version;
	std::string date; // "2026-12-10", "" unknown
};
/** an image by its own files; `read`: a file below its root, "" without */
Image image(const std::function<std::string(const std::string &)> &read);

/** `path` below `root`, links followed within it: an image's absolute links
 *  lead into that image, not into the running one */
std::string within(const std::string &root, const std::string &path);

} // namespace multiboot
} // namespace evo
