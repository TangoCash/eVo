# Channel lists: the channels module

- evo's lists as JSON in `/var/tuxbox/evo/channels/` (`services.json`,
  `bouquets.json`), favourites in `channels.json`.
- Taken from neutrino's `services.xml`, `bouquets.xml` and `ubouquets.xml`
  when evo has none, and again on the import: **merge** (neutrino's
  channels and lists added) or **overwrite** (replaced).
- Three modes, each with its own lists: TV, radio and IPTV.
- Two groups as in neutrino: **Favoriten** (evo's favourites, the user's
  lists, all channels) and **Anbieter** (provider lists of the scan).
- Senderverwaltung: rename, reorder and remove the user's lists, move and
  remove their channels; favourites added, removed and moved.
- [Ready-made lists](listupdate.md) per satellite from the internet, added
  or in place of the satellite's channels.
- A scan's channels are merged in (numbers kept), IPTV playlists add their
  groups as lists.
- Channel logos come from the [logos](logos.md) module.
