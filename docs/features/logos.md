# Channel logos: the logos module

- Finds logos as neutrino does: by the channel's name, its simplified
  name, the channel id and enigma2's picon names; SVG, PNG, JPG, GIF, WebP.
- Directories: evo's own (wins; `/var/tuxbox/evo/logos/`, or where the
  [storage](storage.md) module keeps it), neutrino's
  `logo_hdd_dir`, the image's in `/usr/share/evo/logos` (an image with evo
  alone) and neutrino's logo directories, read where they are.
- Rescanned when a directory changes; IPTV and waipu.tv channels bring
  their own logos, kept in the same directory.
