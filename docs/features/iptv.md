# IPTV: the iptv module

- M3U/M3U8 playlists from an address or a file on the box.
- tvg-id, tvg-name, tvg-logo, group-title, radio; stream headers from
  `#EXTVLCOPT`, Kodi's `|User-Agent=…` and `#KODIPROP`.
- Each playlist's groups become lists in IPTV mode; favourites survive
  an update.
- Logos are cached; the last copy of a playlist is read at start without
  the network; updates on request, at start or daily.
- Zapping between IPTV and DVB channels with the same keys and infobar;
  a stream that ends is started again.
- XMLTV guides of the playlists go to the [epg](epg.md) module;
  recording through the [recordings](recordings.md) module.
- Managed under Settings → Empfang → IPTV-Playlists (red deletes, green
  reloads, yellow edits, blue searches).
