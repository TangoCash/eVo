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
- **Upkeep**: the [epg](epg.md) module's background pass reads the services
  of every transponder it visits; names, provider and the encrypted flag are
  brought up to date, new channels added to their provider list and for 30
  days to **Neue Sender** (encrypted ones only when the satellite's list has
  some already). Placeholders such as "." or "No Name" are no names: the
  known one stays, a new service waits for its own. A channel that moved to another transponder keeps its
  number, its favourite and its place in the lists.
- A channel missing in three passes and for seven days is marked "nicht mehr
  gefunden"; it is removed only when the setting says so, and never from the
  favourites or the user's own lists. A transponder without reception
  counts for nothing.
- Settings → Empfang: Sender automatisch aktualisieren (on), Verschwundene
  Sender entfernen (off).
- New transponders: once a week the pass also looks at those `satellites.xml`
  names on the list's satellites that carry no listed channel yet.
