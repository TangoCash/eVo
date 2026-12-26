// Host test of the multiboot module's boot files (modules/multiboot/slots.cpp).
#include "../modules/multiboot/slots.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sys/stat.h>
#include <unistd.h>

static int failures = 0;
#define CHECK(c) \
	do { \
		if (!(c)) { \
			std::cerr << __FILE__ << ":" << __LINE__ << ": " #c "\n"; \
			failures++; \
		} \
	} while (0)

using namespace evo::multiboot;

int main()
{
	/* hd51 with our images: one file per slot, boxmode 1 */
	const std::string h1 = "boot emmcflash0.linuxkernel 'root=/dev/mmcblk0p3 rootsubdir=linuxrootfs1 kernel=/dev/mmcblk0p2 rw rootwait hd51_4.boxmode=1'\n";
	const std::string h3 = "boot emmcflash0.linuxkernel3 'root=/dev/mmcblk0p8 rootsubdir=linuxrootfs3 kernel=/dev/mmcblk0p5 rw rootwait hd51_4.boxmode=1'\n";
	const std::string h3m12 = "boot emmcflash0.linuxkernel3 'brcm_cma=520M@248M brcm_cma=192M@768M root=/dev/mmcblk0p8 rootsubdir=linuxrootfs3 kernel=/dev/mmcblk0p5 rw rootwait hd51_4.boxmode=12'\n";
	auto s = slots({{"STARTUP", h3m12}, {"STARTUP.bak", h1}, {"STARTUP_1", h1}, {"STARTUP_3", h3}});
	CHECK(s.size() == 2);
	if (s.size() == 2) {
		CHECK(s[0].number == 1 && s[1].number == 3);
		CHECK((s[1].modes() == std::vector<std::string>{"1", "12"}));
		CHECK(s[1].startup("1") == h3);
		CHECK(s[1].startup("12") == h3m12); // the line stb-startup writes
		CHECK(s[1].startup("") == h3 && s[1].startup("5") == h3);
		CHECK(slotOf(s, target(h3m12)) == 3);
		// the kernel's own command line
		CHECK(slotOf(s, target("brcm_cma=520M@248M root=/dev/mmcblk0p8 rootsubdir=linuxrootfs3 kernel=/dev/mmcblk0p5 rw hd51_4.boxmode=12 brcm_cma=440M@328M console=ttyS0,115200")) == 3);
		CHECK(slotOf(s, target("root=/dev/mmcblk0p8 rootsubdir=linuxrootfs4")) == 0);
	}
	CHECK(withMode(h3m12, "1") == h3 && withMode(h3m12, "12") == h3m12 && withMode(h3, "7") == h3);
	CHECK(target(h3m12).mode == "12");

	/* enigma2 on the hd51: a file per boxmode, copied as it is */
	const std::string e1 = "boot emmcflash0.linuxkernel 'brcm_cma=440M@328M brcm_cma=192M@768M root=/dev/mmcblk0p3 rootsubdir=linuxrootfs1 kernel=/dev/mmcblk0p2 rw rootwait hd51_4.boxmode=1'";
	const std::string e12 = "boot emmcflash0.linuxkernel 'brcm_cma=520M@248M brcm_cma=200M@768M root=/dev/mmcblk0p3 rootsubdir=linuxrootfs1 kernel=/dev/mmcblk0p2 rw rootwait hd51_4.boxmode=12'";
	s = slots({{"STARTUP_LINUX_1_BOXMODE_1", e1}, {"STARTUP_LINUX_1_BOXMODE_12", e12}});
	CHECK(s.size() == 1 && s[0].number == 1 && s[0].startup("1") == e1 && s[0].startup("12") == e12);

	/* hd6x: two lines, no boxmode; Android and recovery are no slots */
	const std::string x2 = "bootcmd=setenv bootargs $(bootargs) $(bootargs_common); mmc read 0 0x1000000 0x3C5000 0x8000; bootm 0x1000000; run bootcmd_fallback\n"
			       "bootargs=root=/dev/mmcblk0p23 rootsubdir=linuxrootfs2 rootfstype=ext4 kernel=/dev/mmcblk0p20\n";
	s = slots({{"STARTUP_LINUX_2", x2}, {"STARTUP_ANDROID", "bootcmd=run bootcmd_android\n"}, {"STARTUP_RECOVERY", "bootcmd=x"}, {"STARTUP_ANDROID_DISABLE_LINUXSE", "x"}, {"STARTUP_ONCE", "x"}});
	CHECK(s.size() == 1 && s[0].number == 2 && s[0].modes().empty() && s[0].startup("12") == x2);
	CHECK(target(x2).root == "/dev/mmcblk0p23" && target(x2).subdir == "linuxrootfs2");

	/* Vu+: a partition per slot; the USB entries are no slots */
	const std::string v4 = "boot emmcflash0.kernel_4 'root=/dev/mmcblk0p11 rootfstype=ext4 rootflags=data=journal rootwait rw coherent_pool=2M'\n";
	s = slots({{"STARTUP_4", v4}, {"STARTUP_USB_HDD", "boot -fatfs usbdisk0:zImage 'root=/dev/sdb2 rw'"}});
	CHECK(s.size() == 1 && s[0].number == 4 && s[0].modes().empty() && slotOf(s, target("root=/dev/mmcblk0p11 rootfstype=ext4")) == 4);

	/* edision; e4hdultra's boxmode 5 is no choice */
	s = slots({{"STARTUP_2", "setenv STARTUP \"boot emmcflash0.kernel2 'root=/dev/mmcblk1p5 rootfstype=ext4 rw rootwait'\"\n"},
		   {"STARTUP_3", "boot emmcflash0.kernel3 'brcm_cma=504M@264M root=/dev/mmcblk0p7 rw rootwait 8100s_4.boxmode=5'"}});
	CHECK(s.size() == 2 && s[0].target.root == "/dev/mmcblk1p5" && s[1].modes().empty() && s[1].startup("12").find("boxmode=5") != std::string::npos);

	/* images */
	auto img = image([](const std::string &f) { return f == "etc/image-version" ? "distro=NI\nimagename=x\nimageversion=2026.12.149\nversion=9202612202612101941\n" : ""; });
	CHECK(img.name == "NI" && img.version == "2026.12.149" && img.date == "2026-12-10");
	img = image([](const std::string &f) { return f == "usr/lib/enigma.info" ? "distro=openatv\ndisplaydistro='openATV'\nimgversion='7.6'\ncompiledate='20251130'\n" : ""; });
	CHECK(img.name == "openATV" && img.version == "7.6" && img.date == "2025-11-30");
	img = image([](const std::string &f) { return f == "etc/os-release" ? "PRETTY_NAME=\"RX-OS 0.1\"\nNAME=\"RX-OS\"\nVERSION_ID=\"0.1\"\n" : ""; });
	CHECK(img.name == "RX-OS" && img.version == "0.1" && img.date.empty());
	CHECK(image([](const std::string &) { return std::string(); }).name.empty());

	/* links of another image stay in it */
	char d[] = "/tmp/evo-mbtest-XXXXXX";
	CHECK(mkdtemp(d));
	const std::string r = d;
	mkdir((r + "/var").c_str(), 0755);
	mkdir((r + "/var/etc").c_str(), 0755);
	std::ofstream(r + "/var/etc/v") << "x";
	CHECK(symlink("/var/etc", (r + "/etc").c_str()) == 0 && symlink("../../../var/etc/v", (r + "/up").c_str()) == 0 && symlink("/loop", (r + "/loop").c_str()) == 0);
	CHECK(within(r, "etc/v") == r + "/var/etc/v" && within(r, "up") == r + "/var/etc/v" && within(r, "loop").empty() && within("/", "tmp") == "/tmp");
	for (const char *f : {"/etc", "/up", "/loop", "/var/etc/v"})
		unlink((r + f).c_str());
	for (const char *f : {"/var/etc", "/var", ""})
		rmdir((r + f).c_str());

	std::cerr << (failures ? std::to_string(failures) + " check(s) failed\n" : "multiboot: all checks passed\n");
	return failures ? 1 : 0;
}
