# Programme guide: the epg module

- **From the broadcast**: now/next and the schedule of the live
  transponder and, through it, of other transponders (ARD, ZDF and Sky
  send their whole bouquet's).
- **Background pass**: a tuner live TV does not use visits the transponders
  of the channel list, most channels first, and repeats the pass every few
  hours. On the way it reads their services for the
  [channel upkeep](channels.md).
- **XMLTV** for IPTV channels: the playlists' guides (url-tvg) and own
  addresses (`.xml`, `.xml.gz`), matched by tvg-id or name.
- Texts in German first, genres, parental rating; character sets of the
  broadcasters decoded.
- Kept 1–14 days ahead (setting), cached on disc, read again at start.
- Settings → TV-Programm: sources, XMLTV addresses, days ahead, update
  interval, refresh now, time zone.
- Guide grid, now/next in the lists and the infobar, search, timers and
  reminders from the guide.
