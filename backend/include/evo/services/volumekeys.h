// Service "volume-keys" (module cec): who gets the volume keys. The player
// module asks it for the level it outputs; event "cec" when it changed.
#pragma once

namespace evo {
namespace services {

class VolumeKeys {
public:
	virtual ~VolumeKeys() = default;
	/** true: the television or AV receiver, the box's own volume stays */
	virtual bool external() = 0;
};

} // namespace services
} // namespace evo
