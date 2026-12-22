// Service "storage" (module storage): one directory for the bulky files of
// all modules (guide, logos, film information), on the box's flash or on a
// medium: "/media/sda1/evo" holds epg/, logos/ and metadata/.
#pragma once
#include <string>

namespace evo {
namespace services {

class StorageUser {
public:
	virtual ~StorageUser() = default;
	/** where the files are now */
	virtual std::string storageDir() = 0;
	/** takes them to `dir`. False with `err`: nothing changed */
	virtual bool relocate(const std::string &dir, std::string &err) = 0;
};

class Storage {
public:
	virtual ~Storage() = default;
	/** `name`: the subdirectory; `title` for the settings; `flash`: the
	 *  module's own directory without a central one. Gives the directory to
	 *  use from now on; relocate() when the user chooses another. */
	virtual std::string join(const std::string &name, const std::string &title, const std::string &flash, StorageUser *user) = 0;
	virtual void leave(const std::string &name) = 0;
};

} // namespace services
} // namespace evo
