# evod modules

evod is a small core plus modules. Every feature of the receiver is a
module: installing it adds the feature, removing it (or switching it off)
takes the feature away, and the interface follows on its own.

## The core

`backend/core/` — always there, no feature of its own:

- HTTP/SSE servers, route table (`/api/...`): port 8090 for the interface
  (everything; off the box only with an API token) and port 80 for the web
  interface (its page and an allowlist of routes; writing after the login)
- access (`api.secret.json`): API tokens, the web interface's login
  (default root / evo); `GET/POST /api/tokens`, `DELETE /api/tokens/{id}`,
  `GET /api/routes` (every route, for the API help)
- event bus (between modules, and to the interface as named SSE events)
- service registry (typed interfaces modules offer each other)
- settings: `/var/tuxbox/evo/<module>.json`, secrets (API keys, PINs) in
  `<module>.secret.json` with mode 600
- module host: finds, orders, starts and stops modules
- `GET /api/modules`, `PUT /api/modules/{name}` (`{"enabled": false}`)

## A module

`backend/modules/<name>/` with a `module.mk` and its sources; one class
derived from `evo::Module` (`backend/core/module.h`), declared with
`EVO_MODULE(Class)`. `modules/example/` is the template.

```cpp
evo::ModuleInfo info() const override {
	return {"ca-softcam", "Softcams (DVBAPI)", "1.0",
		/* depends */ {"dvb"}, /* uses */ {}, /* features */ {"softcam"}};
}
bool start(evo::Context &ctx) override;  // routes, services, subscriptions
void stop() override;                    // threads down, devices closed
```

Rules:

- **No linking between modules.** A module talks to another one through a
  *service* (an abstract class in `backend/include/evo/services/*.h`,
  registered with `ctx.services().provide<T>("name", this)`, looked up with
  `get<T>("name")` — `nullptr` when that module is not running) and through
  *events*.
- **depends** must be running first, otherwise the module does not start
  (and neither do the ones depending on it). **uses** are started first when
  installed and looked up at run time.
- **features** are the words the interface checks (table below). A module
  only lists features it really offers once started.
- **start() returns false** when the module cannot work (no device, no
  library). The last warning it logged before is shown to the user as the
  reason — write it in the interface's language.
- Everything a module registered (routes, services, subscriptions) is
  removed by the core when it fails or stops; a module does not clean up
  after the core.
- Routes live below the module's own prefix (`/api/ca/...`, `/api/iptv/...`).
- Own files only in `ctx.dataDir()` (`/var/tuxbox/evo/<module>/`).

## Shipping

- **Shared objects** (default): `/usr/lib/evo/modules/<name>.so`, one
  package per module. evod loads every `.so` there at start; a module built
  against another `MODULE_ABI` is refused.
- **Static** (`make STATIC=1`): all selected modules linked into evod, for
  small images.
- **Switched off** without removing: `/var/tuxbox/evo/modules.json`
  (`{"disabled": ["weather"]}`), from Settings → Info → Module. Takes effect
  when evod restarts.
- Buildsystem: `package/evo/backend/evo.mk` builds the core and the modules selected
  in menuconfig (one option per module, with its library dependencies).

## Modules and features

| Module | depends | uses | Features | Libraries, shared code |
|---|---|---|---|---|
| `player` | – | – | `player`, `playback`, `hdmi-in` (boxes that have one) | libeplayer3 (built from libstb-hal's tree; FFmpeg, libcurl, OpenSSL); lib decoder, demux |
| `storage` | – | – | `storage` | – (/proc/mounts); lib storage |
| `logos` | – | storage | `channel-logos` | – (neutrino's logo directories, read where they are); lib neutrino, storage |
| `channels` | – | logos | `channel-lists`, `favorites` | pugixml (neutrino's zapit XML, for the import; evo's lists are JSON — never sqlite) |
| `dvb` | player, channels | epg | `live-tv`, `tuners`, `scan`, `sat`, `unicable`, `positioner`, `fbc` | pugixml (frontend.conf, satellites.xml); lib demux, psi, eit (SDT texts) |
| `iptv` | player, channels | dvb, logos | `iptv` | libcurl; lib fetch, storage |
| `waiputv` | player, channels | dvb, epg, logos | `waiputv` | libcurl, zlib; lib fetch, storage; libeplayer3's DRM handler |
| `listupdate` | channels | – | `list-update` | libcurl (channel lists on GitHub); lib fetch |
| `epg` | – | channels, storage | `epg` | own cache file; lib demux, eit, storage |
| `ca-softcam` | dvb | – | `softcam` | – (CA PMT over /tmp/camd.socket, DVBAPI v3; /tmp/ecm.info; keys to the ca devices for dmxcsa); lib capmt, demux, psi |
| `ca-ci` | dvb | – | `ci` | – (EN 50221 stack after libstb-hal's libdvbci, /proc/stb/tsmux routing); lib capmt |
| `frontpanel` | – | epg, player | `frontpanel` | freetype2, libpng (/dev/dbox/lcd0, oled0, /dev/fb1, /proc/stb/lcd) |
| `system` | – | – | `standby`, `power` | – (standby, power actions, time from the TDT); lib demux, eit |
| `recordings` | player, channels | dvb, epg | `recordings`, `timers` | pugixml (neutrino's .xml); lib demux, psi, neutrino |
| `media` | player | – | `media` | – (/proc/mounts) |
| `pip` | dvb, channels | ca-softcam | `pip` | – (second video decoder, /proc/stb/vmpeg/1); lib decoder, demux, psi |
| `tunershare` | dvb | channels | `tunershare` | libcurl (lease and pairing calls); lib demux, fetch; the drivers' virtual frontends (/dev/misc/vtunerN) |
| `theme` | – | – | `themes` | – (theme.json) |
| `help` | – | – | `help` | – (texts built in from help.json) |
| `ait` | – | dvb | `hbbtv` | – (AIT section filter on the live demux); lib demux, psi, eit |
| `metadata` | – | epg, recordings, media, storage | `tmdb`, `tvdb` | libcurl, jsoncpp (cache as JSON files); lib fetch, neutrino, storage |
| `weather` | – | – | `weather` | libcurl (OpenWeatherMap / Open-Meteo); lib fetch, neutrino |
| `multiboot` | – | – | `multiboot` (boxes with two boot slots or more) | – (STARTUP files on the boot partition) |
| `network` | – | – | `network` | – (ifupdown files) |
| `update` | – | system | `update` | libcurl (neutrino's update lists, evo-update .bin); lib fetch |
| `cec` | – | system | `cec` | – (/dev/cec0, the kernel's CEC framework, else the HiSilicon driver's /dev/hdmi_cec; from libstb-hal's hdmi_cec.cpp, linux-uapi-cec.h) |
| `stbproc` | – | – | `stbproc` | – (/proc/stb of the box's driver) |
| `webif` | – | – | `webif` | – (keys into the remote's input device, evo-grab for the screenshot); the page is `ui/src/webif` |

`modules/example/` is the template and is not installed.

### Shared code: backend/lib

Code more than one module needs is not a module: `<module>_SHARED` in a
`module.mk` names the `lib/` objects linked into that module's `.so` (each
module carries its own copy, so modules still do not link against each
other).

| lib | What |
|---|---|
| `demux` | demux filters on the Linux DVB API: PES to a decoder, sections, TS tap; `DMX_SET_SOURCE` |
| `dvbapi` | the parts of the DVB API newer kernel headers dropped (av7110 video/audio, `DMX_SET_SOURCE`) |
| `psi` | PAT and PMT, stream types to decoder types |
| `eit` | EIT present/following and schedule (the system module reads the TDT itself) |
| `decoder` | video and audio decoders; the video window, corrected per box (hd51: where a scaled plane really appears) |
| `capmt` | CA PMT and the DVBAPI v3 messages (`ca-softcam`) |
| `storage` | media for bulky files, moving a module's files there |
| `fetch` | HTTP(S) GET with libcurl: redirects, gzip, size limit, the image's CA bundle |
| `neutrino` | `neutrino.conf`, for the modules that take settings from it |

## State

What each module does today, checked on the hd51 (two unicable tuners,
Astra 19.2E, OSCam), and what is still missing.

| Module | Works | Not yet |
|---|---|---|
| `player` | live decoding on the box's decoders, volume, video window (home preview), files, IPTV and recordings through libeplayer3 (video and/or audio; on HiSilicon decoded PCM through ALSA), a spectrum of sound without video, files and streams (event `spectrum`), the media of HbbTV applications (`/api/hbbtv`) | volume and lip sync of the ALSA path (hd6x) unverified |
| `storage` | one directory for guide, logos and film information, moved with its files | – |
| `logos` | neutrino's logos by its rules (name, special name, channel id, enigma2 picon names), evo's own directory first; 640 of 2896 TV channels on the test box | a settings page for the directories; neutrino's event logos; downloading logos |
| `channels` | evo's lists as JSON, taken from neutrino's zapit files when evo has none and on import (overwrite/merge); favourites; favourite and provider lists; upkeep from the EPG pass's SDTs (names, new, moved and vanished channels); a scan's channels merged in (`applyScan`: numbers kept, neutrino's provider lists grown); the user's own lists renamed, reordered (TV: yellow in Senderverwaltung, web interface: drag and drop), their channels moved and removed | – |
| `dvb` | DVB-S/S2 tuning: DiSEqC 1.0/1.1/1.2, USALS, tone burst, Unicable (EN 50494), JESS (EN 50607), FBC sets; tuner settings (neutrino's frontend.conf taken over); zap; tuners lent to recordings, PIP and the EPG; satellite channel scan (satellites.xml of OpenPLi, fetched on every build, + NIT, SDT): Astra 19.2E with one tuner in 200 s, 86 of 112 transponders, 846 TV and 125 radio services, live TV on the other tuner untouched; cable and terrestrial scan (cables.xml / terrestrial.xml networks and regions or the whole band, NIT, DVB-T2 then DVB-T, antenna power) | cable and terrestrial scan untested on a box; neutrino's `encoding.conf` exceptions for SDT texts; DVB-C/T/T2 frontends are known to the tuning code but untested and not announced |
| `iptv` | M3U/M3U8 playlists (tvg-id, tvg-name, tvg-logo, group-title, VLC/Kodi options), logos cached, playback, zap between IPTV and DVB, XMLTV addresses to the epg module | neutrino's webtv XML lists |
| `waiputv` | waipu.tv account: login with a code or password, stations, logos, stream addresses at zap time (service `stream:waiputv`), DASH with Google's CDM or the user's `.wvd`, guide from waipu's grid | – |
| `listupdate` | ready-made channel lists per satellite (horsti58/lua-data), chosen in Settings → Empfang, added to evo's lists or in place of those satellites' channels (`applyLists`), newer lists shown per satellite | installing by itself |
| `epg` | EIT now/next and schedule, background pass over the transponders with a free tuner, own cache, XMLTV (gzip, tvg-id/name matching) | |
| `ca-softcam` | OSCam (DVBAPI v3), CA PMT for live TV, PIP and recordings, ECM info, softcam start/stop; CSA-ALT (Sky) through dmxcsa: the keys from the socket to the ca devices — ZDF HD, RTL HD, Sky Sci-Fi in all combinations of live TV, PIP, swap and recordings | NCam/DOSCam untested |
| `ca-ci` | CI slots, the EN 50221 stack (CAM name, CAIDs, menus and questions), live TV descrambled through the CAM (auto/always/off), CI+ with the host's certificates — hd51 with a HD+ module: RTL HD, SAT.1 HD, on its own and on a lent tuner | recordings and PIP through the CAM |
| `frontpanel` | hd51 text (long names run to and fro, clock after 5 s of TV without a key) and brightness, four-digit displays, the colour display of the Vu+ 4K | other boxes' displays |
| `system` | standby, reboot/shutdown, time from the TDT, the HDMI video mode (720p to 2160p at 24 to 60 Hz, those the TV reports marked; auto from the TV; optional automatic frame rate during playback, 30 s to confirm a change; evo-browser follows with 1920x1080 at 1080i/p) | the plane map at 1080p unmeasured |
| `recordings` | DVB and IPTV recordings (IPTV remuxed with libavformat) and timers (also from EPG entries), neutrino's recordings with their .xml, playback with resume, recordings sharing tuners with live TV and PIP; timeshift (PLAY/PAUSE: live TV paused into a buffer on the disk, played delayed) | timeshift for IPTV, a buffer that drops its oldest part (it grows until stopped); cutting; following a moved programme by its event id |
| `media` | files on the mounted drives, playback | – |
| `pip` | second video decoder: start, change, swap, positions and sizes, tuner sharing, scrambled channels; window matched to the interface's frame | IPTV and radio channels |
| `tunershare` | boxes find each other (UDP broadcast heartbeat, 5 s, gone after 15 s), pairing by PIN (an API token of the other box), lending tuners (TS of the PIDs asked for over TCP, below everything the lending box does itself), using them through a virtual frontend behind the own tuners (live TV, recordings, PiP, softcam); vtuner data path checked on the hd51 | a test between two boxes; a box without virtual tuners (/dev/misc/vtuner*) only lends; recordings on a remote tuner end without data when its box takes it back; channel lists of the other box |
| `theme` | seven themes (eVo, Glut, Nordlicht; Cupertino, Borg and Neutrino also with their own layout, Borg, Steampunk and Neutrino with their own fonts, Borg and Steampunk with ornaments; Neutrino after the box's NI neutrino), switched at once, kept for the next start; text and title sizes per theme (80–140 %) with a live preview (INFO) | layouts that need other components (only CSS; Neutrino: no footer button hints in settings, no mini TV in the channel list) |
| `help` | HELP explains the place the user is at (43 topics: live TV and its overlays, channel list and its modes, every screen, settings sections, dialogs, keyboard), German and English, own texts per topic | – |
| `ait` | HbbTV applications of the live channel from its AIT (names, URLs, autostart/present), event and infobar badge | DSMCC object carousels (the applications run in evo-browser's HbbTV view, ARCHITECTURE.md) |
| `metadata` | TMDB: posters, backdrops, cast, episode stills | TheTVDB untested (no key); `autoRecordings` is a setting only |
| `weather` | OpenWeatherMap with a key, Open-Meteo without; place from neutrino.conf or set | – |
| `multiboot` | the images in the boot slots (names, versions, dates), starting another one, boxmode 1/12 on hd51, h7, bre2ze4k; rules and files as enigma2's MultiBoot.py and neutrino's plugin stb-startup | Vu+ boxes multibooting with enigma2's kexec; flashing or emptying a slot |
| `network` | DHCP or static (ifupdown) | WLAN |
| `update` | neutrino's update lists, the evo addon (`make evo-update`; on images from before start-app also adds the evo check to `start_neutrino` when missing), installs and restarts | – |

### dvb in detail

- satellite equipment control (`sec.cpp`: DiSEqC 1.0/1.1/1.2, USALS,
  tone burst, Unicable EN 50494, JESS EN 50607),
- the frontends of every adapter (`devices.cpp`): `/dev/dvb/adapterN/frontendM`
  in (adapter, frontend) order, gaps allowed; built-in tuners are on
  adapter 0, USB sticks and further cards on 1 and up. The position in that
  order is the tuner index of the API (`Tuner.index`, with `adapter` and
  `frontend` alongside),
- FBC tuner sets (`fbc.cpp`, neutrino's `zapit/fbc.{h,cpp}` without the
  singleton, its Catch test as `test/fbc_test.cpp`): `/proc/stb/frontend/<n>`
  names the set of the built-in frontend `n`, so only adapter 0 is probed.
  Roots own an input; links have none and run in one of three modes —
  `auto` (tied at zap time to a root already carrying the same
  satellite/polarisation/band), `loop` (fixed to one root, LNB left to it),
  `twin` (single cable on a root's input with its own user band),
- demuxes: 0 live TV; every other reader takes a free one from the pool
  while it reads (no fixed layout, boxes have 5 to 8 or more): a tuner's
  recordings and PIP share one (the first hold sets the source), the EPG,
  the channel scan and a tuner lent to another box (tunershare) one each,
- remote tuners (module tunershare, service `remote-tuners`): behind the
  own ones, added and dropped as their boxes come and go; every choice of a
  tuner (live TV, recordings, PIP) goes over the own ones first,
- the channel scan (`scan.cpp`: SDT, NIT satellite delivery descriptors,
  satellites.xml; run and API in `dvb.cpp`), see ARCHITECTURE "Channel scan".

`make test` (backend/) runs on the host: `core_test` (module host),
`sec_test`, `fbc_test`, `devices_test`, `dvb_test` (tuner settings, PSI),
`epg_test`, `ca_test` (CA PMT), `iptv_test` (M3U), `waipu_test` (tokens, stations, grid),
`lists_test` (the repository of the ready-made lists),
`multiboot_test` (STARTUP files of the box families, boxmode, image names),
`frontpanel_test` (the running text of the front display), `meta_test` (title
matching), `logos_test` (logo names), `ait_test` (AIT sections), `videomode_test` (the video mode from the setting), `spectrum_test` (the bands of the decoded PCM) and `channels_test` (the channels
module with a zapit directory: first import, merge, overwrite, a scan's
channels, ready-made lists) and `routes_test` (from the sources: every API call of the
interface has a route in evod, every `WEBIF_ROUTES` entry names one, and
`ui/src/webif/apidoc.ts` documents each route with its parameter names and
nothing else; the example module's routes are left out). `dvb_test` also covers the scan's SDT, NIT and satellites.xml
reading.

## What the interface does with it

`GET /api/modules` → `{"modules": [...], "features": [...]}`; the interface
asks once at start and again on the `modules` event:

| Feature missing | Interface |
|---|---|
| `live-tv`, `iptv` and `waiputv` | no TV picture, Home starts on the media/recordings tiles |
| `iptv` | no IPTV row in Settings → Empfang; with `waiputv` also missing no IPTV tile |
| `waiputv` | section "waipu.tv" hidden |
| `list-update` | no "Senderlisten aus dem Internet" row in Settings → Empfang |
| `epg` | no TV-Programm tile, no programme in banner/lists, section hidden |
| `recordings` / `timers` | no Aufnahmen tile/tab, no record buttons and keys |
| `media` | no Mediathek tile/tab |
| `pip` | PIP keys say "nicht verfügbar", no "Bild im Bild" group in Bild & Ton |
| `tunershare` | section "Tuner-Sharing" hidden |
| `tmdb` and `tvdb` | no artwork, section "Film- & Serieninfos" hidden |
| `softcam` and `ci` | section "Entschlüsselung" hidden |
| `tuners` | no tuner rows (`scan`: no scan row); with `iptv` also missing, "Empfang" is hidden |
| `channel-lists` | section "Senderverwaltung" hidden |
| `player` | section "Bild & Ton" hidden |
| `multiboot` | no Multiboot row in System and in the restart menu |
| `network` / `update` | no network / update rows in System |
| `weather` | no weather on Home |
| `favorites` | no Favoriten tile, no favourites row on Home |
| `themes` | no section "Darstellung", the default colours (eVo) |
| `hbbtv` | no HbbTV badge and application line in the infobar |
| `storage` | no group "Speicherort"; the files stay on the flash |
| `channel-logos` | monograms instead of logos (IPTV channels keep their playlist logos) |

Settings → Info → Module lists every module with its state and reason and
switches them on and off.
