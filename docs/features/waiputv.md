# waipu.tv: the waiputv module

- The channels of a waipu.tv account as IPTV channels, in the lists
  Favoriten, Live-TV and VoD; hidden and locked ones are left out,
  favourites are those chosen at waipu.tv. Loaded after the login and once
  a day, with their logos; the last list is there at start without the
  network.
- **Login with a code**: the TV shows a QR code for the phone's camera, and
  the address and code to enter on a phone or PC instead; nothing is typed
  on the box. User and password work too.
- The address of a stream is asked for at every zap. All channels play as
  DASH, most with Widevine: Google's module (CDM,
  `/var/tuxbox/config/widevine/libwidevinecdm.so`, fetched at boot by the
  image's `widevine-cdm` script) decrypts them. Without it the user's own
  Widevine device file (`.wvd`) in `/var/tuxbox/evo/waiputv/` or at another
  path is used. evo brings neither.
- The channels are for watching only: no recording, no timeshift.
- **Guide** once a day from waipu.tv into the [epg](epg.md) module: 8 days
  of the favourites or 4 days of all channels, on request with detailed
  texts (one request per programme).
- Settings → waipu.tv, on the TV and in the web interface; logging out
  deletes login, channels and guide.
- Files of its own only: `waiputv.json` (settings), `waiputv.secret.json`
  (login, mode 600), `waiputv/` (station list);
  the logos are in the logo directory, the guide is `waipu.xml.gz` in the
  epg directory. Name, password and tokens are neither in an API answer nor in the log.
