# evo — architecture

evo is a receiver software of its own for Linux set-top boxes. It runs on the
box **instead of** neutrino (or enigma2), not on top of it: its own backend
drives tuners, demux and decoders, its own user interface draws the screen.
First target: AX/Mut@nt HD51 (Broadcom BCM7251s, 2 × Cortex-A15, 1 GB RAM,
two DVB-S2 tuners, `/dev/dvb/adapter0`), built by ni-buildsystem.

```
 ┌───────────────────────────── box ───────────────────────────────┐
 │                                                                  │
 │  evo-browser (WPE WebKit 2.54, GPU, full screen, transparent)    │
 │    └─ ui/  React + TypeScript single page app  ──────┐           │
 │         remote control → raw key events 'evo-key'    │ HTTP/JSON │
 │                                                      │ + SSE     │
 │  evod (C++17 daemon, :8090; web interface :80) ◄─────┘           │
 │    api/      REST + Server-Sent Events (libmicrohttpd)           │
 │    dvb/      frontends (DVB API v5), DiSEqC/LNB, scan            │
 │    si/       PAT/PMT/SDT/NIT/EIT (libdvbsi++)                    │
 │    av/       live decoding (DVB API), files/streams (libeplayer3)│
 │    db/       channels, bouquets, favourites (XML/JSON), EPG cache │
 │    iptv/     M3U/M3U8 playlists, XMLTV                           │
 │    ca/       softcams (OSCam, NCam: DVBAPI v3), CI (libdvbci)    │
 │                                                                  │
 │  video plane (decoders)  ◄── below ──  OSD plane (evo-browser)   │
 └──────────────────────────────────────────────────────────────────┘
```

## Decisions

### Two processes: evod and evo-browser
The receiver logic (tuning, decoding, recording, EPG collection, timers) lives
in `evod`, a daemon that knows nothing about drawing. The interface is a web
application shown by `evo-browser`. They talk only through the HTTP API, so:

- the UI can be restarted or replaced without interrupting live TV or a
  recording;
- the UI runs unchanged in a desktop browser against a box on the network, or
  against the mock adapter without any box (development, screenshots, tests);
- a timer recording does not depend on the UI being alive.

### Modules
evod is a small core (HTTP/SSE, event bus, settings, service registry,
module host) and one module per feature — `player`, `channels`, `dvb`,
`iptv`, `waiputv`, `listupdate`, `multiboot`, `epg`, `ca-softcam`, `ca-ci`, `recordings`, `media`, `metadata`,
`weather`, `network`, `storage`, `update`. A module is a shared object in
`/usr/lib/evo/modules/` (or linked in with `STATIC=1`); adding or removing
it adds or removes the feature, `/var/tuxbox/evo/modules.json` switches one
off. Modules depend on each other only through declared dependencies,
services and events. The interface reads `GET /api/modules` and shows only
what the running modules offer. Details: [MODULES.md](MODULES.md).

### Interface: React + TypeScript, rendered by WPE WebKit
React 18 + TypeScript as asked, bundled by esbuild (no dev server on the box,
one `app.js` + `app.css`), icons from `lucide-react` (tree-shaken, only used
icons end up in the bundle).

The interface was written for Qt WebEngine 5.15 (chromium 87) first; the
browser is WPE WebKit 2.54 now (see "evo-browser: WPE WebKit" below), the
rules from then still hold:

- **No Tailwind.** Tailwind 4 needs Chrome 111 (`oklch()`, `color-mix()`,
  `@property`); Tailwind 3 would work but adds a node build step for little
  gain. The design system is plain CSS with custom properties
  (`ui/src/styles/tokens.css`), one stylesheet per component.
- **No `backdrop-filter`.** The page is rasterised without the GPU on the
  Broadcom boxes (`--disable-gpu`, see the openhbbtvbrowser notes in
  ni-buildsystem's CLAUDE.md); blur behind panels costs a full software pass
  per frame. "Glass" panels are translucent fills plus a hairline border and
  shadow instead.
- **Animations only on `transform` and `opacity`**, 120–220 ms, so a frame
  is a composite and not a repaint. Long lists are virtualised (EPG grid,
  channel list).

### Resolution: one layout for 720p, 1080p and 2160p
All sizes are `rem`; the root font size follows the viewport
(`font-size: calc(100vw / 120)` → 16 px at 1920 px, 10.67 px at 1280 px,
32 px at 3840 px). The shell may render at 1280×720 and let the display
scaler stretch (cheapest), or at 1920×1080 for sharper text; the layout is
the same. Logos and icons are SVG or sized images, never bitmaps scaled up.

### Video: the decoders' plane, not `<video>`
Live TV, recordings, files and IPTV are decoded by the hardware: live TV
by the player module's own decoders on the Linux DVB API, everything else
by libeplayer3 (see "Playback" below). The picture is on the video plane
below the OSD; the page is transparent where the picture should show. The
live preview on the home screen is a transparent hole plus
`POST /api/video/window` (`/proc/stb/vmpeg/0/dst_*`) to scale the picture
into it.

A scaled picture is where `dst_*` says, scaled from 720x576 units to the
output: measured on the hd51 over HDMI at 720p50 and 1080p50 within 2-4
px (December 2026, WPE browser). Under the Qt WebEngine browser the
windowed planes sat inset in (56,38)-(1857,1040) of 1920x1080 and
`VideoDecoder::window` (lib/decoder) corrected for it per box model; with
the WPE browser the inset is gone and so is the correction.

### Remote control
`evo-browser` grabs every input device (`EVIOCGRAB`, as the HbbTV browser
does, so no other process acts on the keys; devices plugged in later are
picked up) and hands each key event on **raw** as the window event
`evo-key` — `{code, value, device, age}`: Linux key code, 0 release /
1 press / 2 auto-repeat, the device's name, ms since the kernel saw it.
It knows nothing about what a key means. The interface maps them in one
table (`ui/src/nav/remote.ts`), so a remote with other codes or another
behaviour is a UI change, not a browser build:

| remote (key code)                      | action                    | keyboard (desktop, keys.ts) |
|----------------------------------------|---------------------------|-----------------------------|
| arrows, OK                             | up/down/left/right, ok    | arrows, Enter               |
| EXIT / BACK / HOME, short              | back (one level)          | Backspace                   |
| EXIT / BACK / HOME, held 0.7 s         | exit (straight to TV)     | Esc                         |
| MENU                                   | menu                      | M                           |
| CH+ / CH− (also PAGE UP/DOWN)          | chUp / chDown             | PageUp / PageDown           |
| VOL+ / VOL− / MUTE                     | volUp / volDown / mute    | + / −                       |
| 0–9 (and keypad)                       | digit                     | same                        |
| red/green/yellow/blue                  | red … blue                | F1–F4                       |
| EPG, INFO, TV, RADIO, FAV              | guide, info, tv, radio, fav | G, I, T, R, F             |
| play/pause, stop, record               | playPause, stop, record   | Space                       |
| POWER                                  | power (standby)           |                             |
| HELP (138)                             | help                      | H                           |

Auto-repeat is dropped while the previous action is not painted yet, so
the focus does not run on after the key is let go when the box paints
slower than the remote repeats. `?keylog` in the URL logs key → screen
latency to evo-browser's output.

The UI's focus engine (`ui/src/nav/`) moves focus spatially between elements
marked `data-nav`, inside the topmost layer (page, overlay, dialog), and
remembers the last focus of every group. Focus is always drawn (ring + lift).

### Rendering on the box: the Qt WebEngine browser (until December 2026)
The measurements of this section and the next two were taken with the first
evo-browser, a Qt WebEngine 5.15 window (chromium); it has been replaced by
the WPE WebKit one (below), the UI work they led to stays.

Measured on the hd51 (`?keylog`, December 2026): a key reaches the page in
0–26 ms; what costs is painting. Chromium rasterises in software
(`--disable-gpu`); a move in the channel list took 800–1000 ms with its
shadows, full-screen gradient and transitions, 25–150 ms without them
(`?lite`, styles/base.css) — measured with the Qt build then on the box;
with the current one (`root/`) software and GPU settle at ~150 ms per move
after the first moves (below). The page has to be cheap for a CPU rasteriser:
large blurred shadows, full-screen gradients and per-row transitions are
what to avoid on the box.

`evo-browser --gpu` lets chromium composite and rasterise with GLES
(in-process GPU thread, contexts shared with Qt's). The Broadcom driver
(`libv3ddriver.so`, hd51 20250217) crashes in `glInvalidateFramebuffer`,
which chromium calls for `glDiscardFramebufferEXT` from its compositor
(`GLES2DecoderImpl::InvalidateFramebufferImpl`, found with a core dump and
a host cross gdb against `root/`); chromium's driver workaround
`--disable_discard_framebuffer` leaves the call out, `--gpu` passes it.
With it the GPU path runs stably (soak test: keys, list, zaps).

What it buys is limited: after a few moves the channel list costs about
150 ms per move in every mode (GPU, GPU compositing only, software), with
or without `?lite`. The time is on the main thread — the key handler
alone (React re-rendering the list) takes 45–105 ms, style and layout
come on top. The GPU mainly takes animations and transitions (composited
layers) off the CPU; the next gain is in the UI's render work per key.

That work was then cut down:
- **Re-render only what changed.** The channel list is split into memoised
  `BouquetRail`, `ChannelRow` and `ChannelPreview` (screens/ChannelList.tsx),
  so a move re-renders two rows and the preview instead of the rail and every
  visible row. `VirtualList` computes its scroll position during render (no
  second render from an effect) and caches the rem size. The EPG fetch for
  the visible rows waits 300 ms and only runs when the epg module is loaded.
- **Box profile.** `main.tsx` sets `body.evo-box` when the user agent
  carries `evo-browser/` (`?full` turns it off; desktop browsers get
  `evo-desktop`).
  styles/base.css gives the box small shadows, no row transitions or lift on
  the selected row, and no panel animations.

Measured with CDP counters in Chromium 87 at 4× CPU throttle (real channel
data, 2896 channels): a move went from 70–95 ms of main-thread work to
13–34 ms, opening the list from 723 ms to ~350 ms. On the hd51 (`?keylog`):
17–60 ms per move in software, 17–73 ms with `--gpu`; with full effects
(`?full`) 65–190 ms (software) and 60–95 ms (GPU).

Opening the list was then the slow part (~900 ms on the box): the rail put
all 228 bouquets, each with an SVG icon, into the DOM, and focusing it
restyled all of them. The rail is now a `VirtualList` as well (only the
entries in view exist; it keeps its own highlight, shows the chosen list
while unfocused, OK/right picks). At 4× throttle opening went from
420–440 ms to ~180 ms (first time) and 215 to ~105 ms (again), moving into
the rail from ~185 to ~26 ms. On the hd51 (`?keylog`, software): opening
150–210 ms, into the rail ~100 ms, moves in the rail 15–35 ms; with
`--gpu` opening 37–150 ms after the first (290 ms), into the rail ~85 ms.

### evo-browser: WPE WebKit instead of Qt WebEngine

`browser/` is evo-browser on WPE WebKit 2.54 (C)
(buildsystem: `wpewebkit` and `wpebackend-stb`, the libwpe backend of the
wpe-browser project: NXPL window on Broadcom boxes, Mali fbdev window on fb0
on the HiSilicon ones, where the view takes the framebuffer's size). It does
what the Qt browser did (input devices grabbed and handed on as `evo-key`,
`?keylog` console in the output, screenshot FIFO, `--url`, `--size auto`)
and sends `evo-browser/0.1` in its user agent, which `ui/src/main.tsx`
takes for the box. WebKit renders with the GPU straight into an NXPL window
on the graphics plane, at 1080p as well; there is no software fallback to
pick.

Compared on the hd51 at 1080p50 (cold start, Home, 10x RIGHT/LEFT;
Qt: software rendering): interactive after 3.0 s instead of 6.2 s, keys
35-50 ms (Qt 5-53 ms, a few over 120 ms), 98-100 MB PSS of the browser
processes against 107 MB; libWPEWebKit is 65 MB stripped, with ICU data
reduced to German and English (14 MB) and the other libraries 86 MB in
all. It replaced the Qt browser (and with it Qt 5 on the box) in December
2026; `--gpu` is accepted and ignored.

### Resolution: 1920x1080 with the video mode
The box drew the interface on a 1280x720 eglfs surface the nxpl backend
stretches to the HDMI mode (720p50 then, left by neutrino). evod's system
module now sets the mode from the setting "resolution" (Bild & Ton:
auto or one of 720p, 1080i at 50/60 Hz, 1080p and 2160p at 24/25/30/50/60
Hz, the drivers' names, "1080p" = 60 Hz; modules/system/videomode.cpp).
The TV's modes come from its EDID as the driver reports them:
`/proc/stb/video/videomode_preferred` (names) and `monitor_modes` (hex
CEA-861 codes; hd51 one per line, hd6x with the name after each). Raw
EDID is not to be had on either. The lists miss modes: two hd51 with UHD
TVs run 2160p50 while their TVs report 2160p up to 30 Hz (the HDMI 2.0
part of the EDID seems unread), so the TV's modes only mark the choices
(`resolutions` [{mode, tv}] in the settings, "vom Fernseher nicht
gemeldet") and limit nothing but "auto": the best of 1080p50, 1080i50,
720p50, then 1080p, 1080i, 720p the TV reports. A chosen mode is written if
the driver has it (`videomode_choices`).

Automatic frame rate (setting `autoFrameRate`, Bild & Ton "Bildrate
anpassen", off by default): while the player plays (event `playback`)
evod reads the decoder's rate every 2 s (`/proc/stb/vmpeg/0/framerate`,
mHz, the first look 1.5 s after the start, as the decoder still shows what
played before; a rate counts when two looks agree) and writes the mode
`videomode::forFrameRate` picks: 24 fps -> p24, 30/60 -> 60 Hz, 25/50 ->
50 Hz at the lines of the mode before (24 Hz: 1080 and 2160 stand in for
each other, 720 has none), only modes the TV reports, without the 30 s
question. The end of the playback, the setting switched off or a new
resolution bring the mode before back. The interface keeps its size. evo-browser's `--size auto` (the
default) picks its surface from the mode: 1920x1080 for 1080i/p and
2160p (UHD only scaled), else 1280x720. The UI is in rem of the viewport
width and the video window in page units, so nothing else depends on it.

At 1920x1080 the Broadcom driver's graphics memory did not suffice for
chromium's GLES rendering (hd51), so the Qt browser ignored `--gpu` above
720 lines and rendered in software (WPE WebKit renders 1080p with the GPU).
What was tried with Qt, December 2026:

- GPU rasterisation without a budget: `GL_OUT_OF_MEMORY` (glTexImage2D),
  `MakeCurrent failed`, the compositor stops — a black screen when Home
  opens.
- With `--force-gpu-mem-available-mb=64`: Home draws, but one more
  compositing layer (a `will-change`) runs out again, and gradient text
  (`background-clip: text`, Home's logo) is not drawn at all.
- CPU rasterisation with GLES compositing (`--disable-gpu-rasterization`,
  64 or 32 MB): hundreds of `GL_INVALID_FRAMEBUFFER_OPERATION … framebuffer
  incomplete`, and on screen stale 256x256 tiles while moving through Home
  (an old focused tile in another place, black around it).
- Software (`--disable-gpu`): no GL error, the logo drawn, a move in the
  channel list takes 6–30 ms (one 99 ms; `?keylog`), as fast as GLES at 720p.

The video planes need no change per mode: their window is set in the
decoder's 720x576 units, which both modes scale alike (see "Video" above).

A changed mode waits 30 s for a yes (`POST
/api/settings/system/resolution/confirm`, `.../revert`; settings carry
`videoMode` and `resolutionPending`, event `videomode` {mode, pending});
without one evod goes back to the mode and setting before — a mode the TV
cannot show would leave a black screen. When the interface's size class
changes (720 <-> 1080) evod ends evo-browser 1.5 s later and evo.sh
starts it with the new size (only under evo.sh); the dialog
"Bild in Ordnung?" lives in the app shell, so the new browser asks again.
At start the mode is set without asking; when that changes the size class
the browser that evo.sh started at the same time is restarted once.
Not measured: where the windowed video plane really lies at 1080p (the
hd51 plane map in lib/decoder.cpp was measured at 720p; evo-grab draws
where dst_* says, only the HDMI grabber shows the truth).

### EPG: the epg module
The guide comes from the broadcast (EIT, EN 300 468), collected as
neutrino's sectionsd and enigma2's epgcache do, from three places:
- **live:** the dvb module publishes `tuned` (tuner, adapter, demux, ID
  prefix) after each lock; the epg module reads PID 0x12 on that demux:
  present/following of this and other transport streams (0x4e/0x4f) and
  the schedule of this and the others (0x50–0x5f, 0x60–0x6f; ARD, ZDF and
  Sky send their whole bouquet's).
- **free tuners:** the dvb module lends tuners live TV does not use
  (service `tuners`, include/evo/services/tuners.h; a demux from the pool). The
  epg module visits the transponders of the channel list, most channels
  first (`ChannelList::transponders()`), each until no new section came for
  6 s (at least 10 s, at most 90 s), and repeats the pass every
  `updateHours`. Live TV takes a lent tuner back (`pickTuner` prefers idle
  ones; `tuned` names the tuner, the borrower stops).
- **disc cache:** `epg.cache` in the module's data directory (flash) or the
  storage module's `epg/`, read at start, written after a pass, every 2 hours
  when something changed and on stop.
- **watchdog:** every 10 minutes (with or without a tuner delivering) it
  drops programmes that ended over an hour ago and those beyond `days`,
  and channels left empty; the next save writes the cache without them.

Only channels of the channel list are kept, `days` (7) ahead; each section
version is taken once. lib/eit.cpp parses the events: short event (title,
short text in the preferred language), extended event (the pieces joined,
a piece without a character table selector continuing in the table of the
one before), content (genre) and parental rating; texts are decoded to
UTF-8 from ISO 6937, ISO 8859-1/5/7/9/15, UTF-8 and UCS-2.

The store (modules/epg/store.cpp) is in memory: per channel the events by
start; a new event replaces the one with its id and those it overlaps; a
programme that present/following still reports as running stays "now" past
its announced end. The routes are the ones the interface uses
(`/epg/now`, `/epg/channel/{id}`, `/epg/grid`, `/epg/search`,
`/epg/refresh`, `/settings/epg` with scan progress and cache state); the
event `epg` {channelIds} tells it what changed, at most every 2 s.

On the hd51 (two unicable tuners, Astra list of 184 transponders): live
EIT alone gave 1722 events for 44 channels; with the other schedule and
the second tuner 20,000 events for 628 channels after five minutes, evod
at 14.5 MB RSS, the cache 7 MB. A pass takes hours: transponders carrying
another TS's schedule keep the tuner for the full 90 s.

XMLTV (`epg/xmltv.cpp`) fills the guide of IPTV channels. The iptv module
publishes `iptv-epg` {sources: [{url, playlist, channels: [{id, tvgId,
name}]}]} — url-tvg/x-tvg-url of the M3U, or the playlist's own `epgUrl`,
comma-separated ones split — whenever its channels change; the epg module
asks for it again at start (`iptv-epg-request`, the modules start in any
order). Another module with IPTV channels publishes the same event with
its `owner`; each owner's sources replace only its own. A `url` may be a
file on the box, its `stamp` changes when it was written anew. The
addresses in the `xmltvUrls` setting are matched against all
IPTV channels. A guide is loaded at once when it is new or its channels
changed (a playlist added), then every `updateHours`, on `POST
/epg/refresh`, and a failed one again after 30 minutes. The file
(gzip-compressed or plain, up to 160 MB) is read element by element:
`<channel>` ids and display names are matched to tvg-id, else the channel
name (case-insensitive); a guide without `<channel>` elements goes by
tvg-id alone. A programme becomes an event with id `(start / 60) & 0xffff`
within `days`. `GET /settings/epg` lists each guide (`xmltv`: url, loaded,
channels, events, error). On the hd51: an ErsatzTV playlist's guide, 369
events for all 5 channels.

### Screenshots: evo-grab
The page is on an EGL plane no other process can read, so screenshots are
put together from three sources by `evo-grab` (source/evo/grab), standalone
— it works under evo and under neutrino:
- **video:** a `read()` of `/dev/dvb/adapter0/video0` gives the decoder's
  picture as 1920x1080 BGR24 (Broadcom, as libstb-hal's
  `cVideo::GetScreenImage`), placed where `/proc/stb/vmpeg/0/dst_*` puts the
  plane (720x576 units); `video1` (picture in picture) the same way on top
  while `/proc/stb/vmpeg/1/visible` is 1;
- **framebuffer:** `/dev/fb0`, the page on screen (neutrino's OSD);
- **browsers:** `screenshot` on `/tmp/evo-browser.cmd` (browser/screen.cpp)
  and `/tmp/openhbbtvbrowser.cmd`, each answering in `/tmp/<name>.screen`
  ("HBBS", width, height, BGRA rows, straight alpha).

Layered bottom up, scaled bilinearly, written as an RGB PNG with zlib:
`evo-grab [-o file|-] [-s WxH] [-V] [-F] [-B] [-q]` (default
`/tmp/screen.png`, 1280x720). On the hd51 about 450 ms, of which the browser
answer takes ~160 ms (GPU mode); the result matches the HDMI output.

### Backend code: reused where it fits
- Decoders and demux: the Linux DVB API directly, modelled on enigma2;
  file and stream playback: **libeplayer3** from libstb-hal (neutrino's
  player).
- Tuning, DiSEqC, LNB arithmetic, unicable, blind spots: modelled on
  **enigma2** `lib/dvb/frontend.cpp` / `sec.cpp` and neutrino's zapit
  `frontend.cpp`; scan on enigma2 `lib/dvb/scan.cpp`. A single-cable
  telegram (EN 50494/50607) gets 120 ms before the voltage drops back to
  13 V, as neutrino's CMDTIMING: the hd60's driver returns before the
  ~54 ms telegram is out, and with 50 ms the JESS switch got it cut and
  kept sending the last transponder — the demodulator locked on that one,
  the channel was missing from its PAT or, after a release of the user
  band (standby), nothing locked at all. Frontends are taken
  from every `/dev/dvb/adapterN` (USB sticks, second cards), as neutrino's
  femanager walks them.
- FBC tuners: neutrino's `zapit/fbc.{h,cpp}` (set/root/link from
  `/proc/stb/frontend`, link modes auto/loop/twin), see MODULES.md.
- SI tables: **libdvbsi++** (already used by both).
- Channel import: reads neutrino's `services.xml`/`bouquets.xml`/`ubouquets.xml`
  and enigma2's `lamedb`/`userbouquet.*.tv`, so a box switched to evo keeps
  its lists.

Each borrowed piece names its origin in a comment.

### Conditional access (softcams and CI)
Scrambled channels are part of live TV from the start, not an add-on:

- **Softcams** (OSCam, NCam, anything speaking the DVBAPI protocol): evod is
  the client on `/tmp/camd.socket`, protocol version 3 — `CLIENT_INFO`,
  `SERVER_INFO`, then one CA PMT (`0x9F803200`) per programme with the
  demux and CA device it plays on, list management for several programmes
  at once (live, PiP, recordings). The code is taken from neutrino's
  `zapit/dvbapi_client.cpp` and `capmt.cpp`, which follow enigma2's
  `eDVBCAHandler` / `cahandler.cpp`.
- **Descrambling:** on the Broadcom boxes the softcam writes the control
  words into the CA device (`/dev/dvb/adapter0/caN`, `CA_SET_DESCR`/`CA_SET_PID`);
  where that is not possible the keys come back over the socket
  (`CA_SET_DESCR`, `DMX_SET_FILTER` messages) and evod descrambles in
  software (libdvbcsa) or through the dmxcsa kernel module.
- **ECM info** (`ECM_INFO`: CAID, PID, provider, reader, hops, ECM time) is
  shown in the info banner, so a dark channel says why it is dark.
- **Softcam management:** which softcam runs (`/etc/init.d/softcam` style
  start/stop/restart), its status and its web interface address, in
  Settings → Entschlüsselung.
- **CI / CI+ modules** through libstb-hal's libdvbci (`cCA`), MMI menus of
  the module drawn by the interface.

### Metadata: TMDB and TheTVDB
Posters, backdrops, ratings, cast and episode data for programmes,
recordings and media files (module `metadata`). The interface only ever
talks to evod; evod holds the keys, asks the providers and caches the
answers.

- **Providers:** TMDB (API v3: `search/multi`, then `movie|tv/<id>` with
  `append_to_response=credits,external_ids`, `tv/<id>/season/<n>/episode/<m>`)
  for films and as the series fallback; TheTVDB (API v4: `POST /login` with
  key and optional subscriber PIN → bearer token, `GET /search?type=series`,
  `/series/<id>/extended`, `/translations/<lang>`,
  `/episodes/default/<lang>`) for series. Which one answers series first is
  a setting (TheTVDB only with its own key). The TMDB lookup follows
  neutrino's `gui/moviedb/mdb-tmdb.cpp` (search/multi, then details with
  credits, a retry with the part before ":" / " - "); an empty German
  overview is taken from the English one.
- **Matching** (`modules/metadata/match.cpp`, host test `test/meta_test.cpp`):
  title normalised ("(HD)", "[Wdh.]", "Folge 12", year in brackets → year),
  season/episode from the subtitle or title ("S03E05", "Staffel 3, Folge 5",
  "3x05", "Folge 5", "(5)" — an episode makes it a series). Results score by
  equal title (articles, "&"/"und", case and punctuation ignored), year ±1,
  kind; without an equal title the match is `fuzzy` (the interface says
  "unsicherer Treffer"). Matches the user picks (Aufnahmen → green) are
  `pinned`, stored in `pins.json` per recording id or file path.
- **What is not asked:** programmes under 15 minutes (by the EPG event).
- **Keys:** the module's secrets (`tmdbKey`, `tvdbKey`, `tvdbPin`; mode 600,
  never part of the settings); neutrino's `tmdb_api_key` is taken into
  `tmdbKey` once and on the import from neutrino (below). The API takes them on `PUT /api/settings/meta` and answers only
  `hasKey`/`status` (`POST /api/meta/test/{provider}`). Nothing is shipped
  with a key.
- **Cache:** answers as JSON files (`q-<hash>.json`, no database), images
  beside them (`img-<hash>.jpg`, served by `GET /api/meta/image/<name>`), in
  `/var/tuxbox/evo/metadata/cache` or the storage module's `metadata/`
  (see "Storage"). Entries expire after
  `cacheDays`; two minutes after the start and once a day `sweepCache`
  (`cache.cpp`) deletes them and the images no answer or pin names (younger
  than a day: kept, their answer may still be on its way).
  `DELETE /api/meta/cache` empties it.
  Sizes fetched: TMDB `w342` posters, `w780` backdrops, `w185` faces,
  `w300` stills; TheTVDB images as it has them (not scaled yet). A limiter
  keeps TMDB under its rate limit (one request per 260 ms). A failed lookup
  (network) is not cached.
- **Checked on the hd51** with TMDB: "Der Pate" (1972, exact), "Die Simpsons"
  S03E05 (series, episode with still), a recording's detail in Aufnahmen.
  TheTVDB is untested (no key on the test box).
- **Not yet:** `autoRecordings` (looking up new recordings in the
  background) is a setting only; year from the EIT extended text.
- **Attribution:** both providers require it — every place that shows
  their data names the source ("Daten: TMDB"), Settings → Info carries the
  notices and logos ("This product uses the TMDB API but is not endorsed or
  certified by TMDB"; TheTVDB's "Metadata provided by TheTVDB").

### Coexistence with neutrino
Three ways to a box with evo (ni-buildsystem): `make evo image`, evo alone
(no neutrino, no switch to it; `start-app` runs `evo.sh` without any setting),
`make neutrino evo-dual image`, both, and `make evo-update`, which adds evo to
a neutrino image. In the last two evo is installed beside neutrino. `/usr/bin/evo.sh` (dist/, installed
by package/evo) runs evod and evo-browser; which one the box boots is chosen
by the name in `/var/etc/.start-app` (`evo`; without the file neutrino).
inittab starts `/etc/init.d/start-app`, which runs `/usr/bin/<name>.sh` in the
foreground; with `/tmp/.start-app` there it reads the setting again when that
script ends, so both switch over without a reboot. Images from before
start-app: `/var/etc/.evo` (present → evo), looked for by `start_neutrino`
before each start of neutrino; the postinst of evo adds that check and the
link `/etc/init.d/start_evo` to evo.sh there. evo.sh starts evod or
the browser again whenever one ends, and reads an exit action from
`/tmp/evo.exit-action` as neutrino does: `poweroff`, `reboot`, `restart`, or
`neutrino` — that removes the setting and ends evo.sh, start-app runs neutrino.
Options in `/var/tuxbox/evo/start.conf` (`EVOD_ARGS`, `EVO_BROWSER_ARGS`,
default none; `EVO_LOG_MAX_KB`, default 1024; `EVO_DEBUG`, non-empty:
evod logs its debug messages too). evod and the browser log to
`/tmp/evod.log` (the last run's in `evod.log.old`) and
`/tmp/evo-browser.log`, not to the serial console; /tmp is RAM, so a log
over `EVO_LOG_MAX_KB` keeps its newer half (cut in place every 2 s, both
write with O_APPEND). Configuration lives in `/var/tuxbox/evo/`, never in
neutrino's files. Tested on the hd51: after `reboot -f` evod, its five
modules and the browser run 30 s after boot.

Everything evo keeps is in `/var/tuxbox/evo/`: the settings
(`<module>.json`, `modules.json`, `start.conf`; keys in
`<module>.secret.json`), the channel lists (`channels/services.json` —
transponders and their channels — and `channels/bouquets.json` — the lists
with their kind `user` or `provider`; JSON, never a database), the
favourites (`channels.json`), the tuners (`dvb.json`) and the EPG cache
(`epg/`, unless `cacheDir` puts it on a disk).

**Taken from neutrino:** each module takes what it needs from neutrino
into its own files when it has none of its own yet, and again on
`POST /api/<module>/import {mode}` — Empfang → "Von Neutrino übernehmen"
calls every installed one and asks first: **merge** (neutrino's channels
and lists added to evo's, lists of the same name and kind get what they
lack, neutrino's "Favoriten" list into evo's favourites, missing settings
filled in) or **overwrite** (neutrino's replace evo's; evo's favourites
stay as far as their channels are left).

| Module | From neutrino | Into |
|---|---|---|
| channels | `zapit/services.xml`, `ubouquets.xml`, `bouquets.xml` (hidden lists kept, not shown) | `channels/services.json`, `channels/bouquets.json`; favourites from a "Favorit…" list once |
| dvb | `zapit/frontend.conf` per tuner (merge: satellites the tuner lacks) | `dvb.json` |
| recordings | `network_nfs_recordingdir` | `recordings.json` `dir` |
| weather | `weather_location`, `weather_city`, `weather_api_key`, `weather_api_version` (when `weather_enabled`) | `weather.json`, `weather.secret.json` |
| metadata | `tmdb_api_key` (when `tmdb_enabled`) | `metadata.secret.json` |
| logos | `logo_hdd_dir` | `logos.json` `dirs` |

After that evo neither reads nor writes neutrino's files at run time — with
two exceptions: neutrino's `/var/tuxbox/config/satellites.xml` is read
(as it is) when evo's own `/usr/share/evo/satellites.xml` is missing (see
"Channel scan"), and the channel logos from neutrino's logo directories
(see "Channel logos"). `GET /api/channels/import` tells when evo last took the
lists and whether neutrino's are newer.

Live TV has three modes, each with its own lists (`GET
/api/bouquets?mode=tv|radio|iptv`): TV and radio (DVB, "all-tv",
"all-radio") and IPTV (the playlists' groups, kind `iptv`, and "all-iptv"
with TV and radio streams). The mode is the one of the channel that plays:
OK opens its list, CH±/up/down zap within it (dvb's neighbour falls back to
the mode's all list), digits look up the number there, the guide starts in
it. RADIO switches the list between TV and radio, TV between TV and IPTV;
the IPTV tile of the home screen opens the IPTV list (`toTv('iptv')`), the
playlists are managed under Einstellungen → Empfang.

The TV and radio lists come in two groups, as neutrino keeps them
(`ui/src/lib/bouquets.ts`): **Favoriten** — evo's favourites, the user's
lists from `ubouquets.xml` (neutrino's favourites, kind `user`) and all
channels — and **Anbieter** — the provider lists of the scan from
`bouquets.xml` (kind `provider`, 170 and more). IPTV's lists are one group. The
channel list opens on the favourites; yellow switches its rail to the other
group (each group remembers the list last shown). It opens where it was
left: the last list, and in it the channel the highlight was on (else the
one that plays). OK on a channel zaps and closes the list. The guide's list picker
has the provider lists behind one entry, Senderverwaltung only counts them.

The power actions come from the interface (Settings → System: restart,
reboot, power off, "Zu Neutrino wechseln"): the system module writes the
exit action, only when started by evo.sh (`EVO_SUPERVISED`, otherwise
409). The other way round, the neutrino plugin `evo.lua` (dist/, power
menu, "Zu evo wechseln") writes `evo` to `/var/etc/.start-app` and ends
neutrino.sh and neutrino (before start-app: `/var/etc/.evo` and
`/control/restart`).

### Standby and the time: the system module
`POST /api/system/standby|wakeup` publishes `standby` {on}: dvb stops live
TV and puts the frontend to sleep (frees the unicable user band, tuner
idle, `tuned` with adapter -1), frontpanel dims to `standbyBrightness` and
shows the clock, the interface covers everything with a dark screen and a
dim clock that takes every key. POWER on the remote asks first (a second
POWER confirms); in standby POWER wakes: dvb zaps to the last channel, the
interface is back in live TV and shows the infobar.

The time comes from the broadcast as with neutrino's sectionsd: one TDT
(table 0x70 on PID 0x14, no CRC — the filter must not check it) from the
live demux every 30 s, every 5 min once the clock is right. The TDT comes
at least every 30 s (ZDF's transponder: about that), so the read waits up
to 31 s, in steps of a second for a quick stop. The clock is set (plus
`/proc/stb/fp/rtc`) only when it is not NTP-synchronised (adjtimex
`STA_UNSYNC`) and off by more than 2 s; then event `time` {utc, source}.
Setting `timeFromBroadcast` (default on). Checked on the hd51: with chrony
stopped and the clock 12 days back it was set from the TDT within ~1.5 min.

The epg module only drops events (watchdog, save, the `days` limit, ended
events on loading the cache) when the clock is trustworthy: NTP-synced, or
still where the last `time` event put it (compared against
CLOCK_MONOTONIC). A clock set back by hand once threw the whole cache out
as "beyond `days`"; with the guard the same test kept all 19,585 events.


The sleep timer is the system module's too: `POST /api/system/sleep`
{at | minutes | off} puts the box to standby at a time (within 24 h),
`GET` gives it; event `sleep` {at} on a change and {at, warn: true} a
minute before (the interface shows a notice), any standby ends it. The
SLEEP key (KEY_SLEEP) opens components/SleepTimer.tsx: first the end of
the programme on air (in its last minute the next one's), then 15–120
minutes, off while it runs; the infobar shows a moon with the time. The
web interface has the key and the timer in its box tab. Checked on the
hd51: SLEEP, OK takes the end of the programme, the infobar shows it; a
timer 70 s ahead warned, then the box went to standby (and CEC the
television) and the timer was gone.
### Start: the eVo splash
The interface's index.html shows it while app.js loads (ui/public/splash.css):
the wordmark "eVo" (Inter 800, the V in the accent gradient) in solid letters
as a face: e and o the eyes, the V lower between them the nose, the progress
bar a smiling mouth with a light swinging in it; on a transparent screen (the video plane shows through:
boot picture, live TV or black) with a dark patch fading out at its edges only
around the logo; the interface (`#root`) stays hidden until the splash fades.
The V turns once: a stack of 17 layers in CSS 3D, turned as one by a transform
animation, which the browser's compositor runs on while app.js is parsed. e and
o stand still: one layer each, their side drawn as text shadows in the
direction the V's depth has at rest. The app fades the splash out once it
knows what plays, not before 2.5 s after the page began (else it only flashed
up), without an answer after 8 s; in any case the V finishes its turn first. Before the browser's first frame (~3 s after a
restart) the screen is still black; an MPEG-2 I-frame for `showiframe`, as
neutrino's bootlogo.mvi, could fill that — not done.

### Channel scan: the dvb module
`POST /api/scan {tuner, kind: "sat"|"cable"|"terrestrial", satellites |
region, network, freeOnly, clear}`, `GET /api/scan`, `DELETE /api/scan`,
`GET /api/scan/regions?kind`, event `scan` {status} — the interface's
ScanStatus; Empfang → Sendersuchlauf.
The tuner is taken as a recording takes it: from live TV (which zaps back
afterwards) or from the epg module, not from a recording or picture in
picture; its state is `scan` and nothing else picks it meanwhile.

- Transponders: the ones `satellites.xml` lists for the chosen
  satellites (enigma2's format, read where it is): setting `satellitesXml`,
  else `/usr/share/evo/satellites.xml`, which the evo package fetches anew
  on every build (OpenPLi's tuxbox-xml, regenerated daily; oe-alliance's
  tuxbox-common when that fails), else neutrino's
  `/var/tuxbox/config/satellites.xml`; and with `network` the
  ones the NIT's satellite delivery descriptors name on them — the NIT
  read once per original network. What is stored is what locked: the NIT
  only adds transponders (Astra's NIT still said DVB-S/QPSK for an 8PSK
  transponder the list tunes).
- Per transponder the SDT actual on a demux of its own (from the pool): TV and
  radio services (types 1, 2, 0x0a, 0x11, 0x16, 0x19, 0x1f, 0x20) with a
  name; `freeOnly` leaves out the ones with free_CA_mode set. Texts without
  a table selector are read as ISO 8859-1, as neutrino's convertDVBUTF8
  does (Spanish services on Astra send Latin-1 there; the standard's ISO
  6937 made "Español" of them "Espaæol"); the EPG keeps ISO 6937.
- The results go to the channels module (`ChannelList::applyScan`) through
  the import's merge: new channels added, known ones brought up to date
  (name, transponder, encrypted) with their numbers kept, provider lists
  named as neutrino names them (`[E019.2] ARD`), so neutrino's lists grow;
  `clear` removes the scanned satellites' channels that were not found
  again (never when nothing was found). Cancelled: nothing is written.
- **Upkeep without a scan** (`ChannelList::updateFromBroadcast`,
  `GET|PUT /settings/channels`): the epg module reads the SDT actual of
  every transponder its background pass visits and of the live one
  (`SdtTable`, only complete tables whose onid/tsid are the listed ones)
  and hands them over after the pass, or hourly while no tuner is free;
  not before the clock is set. A channel is judged only on the transponder
  it is listed on, frequency included (some providers reuse onid/tsid).
  Name, encrypted flag, type and provider follow the broadcast; a new
  service goes to its provider list and gets `added` (list "Neue Sender",
  30 days), encrypted ones only when the satellite's list has some. A new
  service with the kind and name of the one channel missing in the same
  pass is that channel moved: number, favourite and lists follow. Missing
  ones count `missed` and keep `missingSince` in services.json; three
  passes and seven days make them `gone`: marked, with `autoRemove`
  removed unless a favourite or in a user's list. After evod's first pass
  and then weekly the transponders satellites.xml names on the list's
  satellites and the list has nothing on (`emptytp.h`: 3 MHz apart are
  one) are tuned for their SDT, up to 8 s each; their services come in as
  new ones, or as moved. A transponder that changed its frequency and
  keeps its ids is not followed: that needs the scan.
- Cable and terrestrial (untested on a box: the hd51 has DVB-S2 tuners
  only; the parsing is host-tested in `dvb_test`): the tuner's mode must
  be `cable` / `terrestrial`. `region` is a cable network of neutrino's
  `cables.xml` or a region of `terrestrial.xml` (enigma2's format; found as
  `satellites.xml`: the setting `cablesXml`/`terrestrialXml`, evo's own in
  `/usr/share/evo`, neutrino's; on the hd51 38 networks and 105 regions), or "full":
  cable 113–858 MHz in 8 MHz steps at 6900 kS/s, terrestrial VHF 5–12
  and UHF 21–69. Terrestrial transponders without a system (region or
  transponder) are tuned as DVB-T2, then DVB-T; bandwidth as given, else
  8 MHz on UHF and 7 MHz on VHF; the tuner's `antennaPower` sets 13 V
  (the 5 V antenna feed, as enigma2). `network` adds the NIT's cable
  (0x44) and terrestrial (0x5a, DVB-T) delivery descriptors; DVB-T2
  transponders come from the lists only. The channels keep the
  `s0-<onid>-<tsid>-<sid>` ids of neutrino's import; `clear` removes the
  source's channels not found again. The bandwidth is stored with the
  transponder.

Checked on the hd51 (JESS, tuner B while live TV ran on tuner A): Astra
19.2E in 200 s, 86 of 112 transponders locked, 846 TV and 125 radio
services; against neutrino's lists 3 channels new, 117 updated — ORF's HD
transponder moved from 11288 V to 11273 H (locks there, neutrino's entry
was stale), Spanish services renamed by their broadcasters. ZDF HD, RTL HD
and Sky Sci-Fi play from the scanned data (Sky through dmxcsa). Cancel from
the dialog and a scan taking the tuner back from the EPG checked too.

### Descrambling: the ca-softcam module
modules/ca-softcam hands the live service to a softcam (OSCam, NCam, DOSCam,
OSmod) as enigma2's lib/dvb/cahandler.cpp does, on the OSCam setup the box
has for neutrino (`[dvbapi] pmt_mode = 4`, `boxtype = dreambox`):

- dvb publishes `pmt` (the PMT section in hex, adapter, demux, PMT PID,
  onid/tsid, position) after each zap. lib/capmt builds the CA PMT from it:
  APDU 9F 80 32, only the CA descriptors of the PMT, and the private
  descriptors OSCam reads (0x81 namespace/tsid/onid, 0x82 ca mask + demux,
  0x83 adapter, 0x84 PMT PID, 0x86 demux). The same CA PMT is not sent
  twice; a new PMT version (a filter on the PMT PID) goes out as
  `LIST_UPDATE`, another service as `LIST_ONLY`.
- One connection to `/tmp/camd.socket`, kept: DVBAPI protocol v3
  (CLIENT_INFO → SERVER_INFO, then 0xa5 + message id before each CA PMT).
  When live TV ends (standby) the service goes out with `ca_pmt_cmd_id`
  not_selected (0x04): OSCam stops it, the connection stays.
- OSCam's v3 server has a flaw with clients that come and go: after a v3
  client left it reads every new connection as v3 (the global protocol
  version is reset too late) and keeps read buffers per poll slot, so a
  plain CLIENT_INFO leaves bytes behind that shift the next messages
  ("Unknown socket command 0x65766FFF", "malformed (no start)"). Hence:
  CLIENT_INFO 300 ms after connect, framed as v3 first when it is the same
  OSCam process as at the last handshake (`/tmp/evo-softcam.v3`: pid),
  plain first for a new one, one try per connection, plain and framed by
  turns. Checked: after an evod restart connected at once, after an OSCam
  restart within 3 s.
- With a hardware boxtype OSCam writes the control words to the ca device
  itself and sends nothing back over the socket (ECM_INFO only for
  listen-port/pc clients) — except for what the hardware cannot do (see
  "dmxcsa" below). What descrambles comes from `/tmp/ecm.info`, as
  enigma2's infobar reads it: it counts when written after the CA PMT and
  naming one of the service's ECM PIDs (it has no service id). The system
  name, when the file has none, comes from the CAID range. Event `ca`
  {channelId, ca: {caids, via, state waiting|descrambling|failed, ecm}};
  `failed` after 10 s without a key or without a softcam. The interface
  shows "Sender verschlüsselt" only then — before, every encrypted channel
  got it, even with the picture there.
- The softcams: `/var/bin/<id>`, started and stopped through
  `/etc/init.d/camd` (as neutrino), the active one has the boot flag
  `/var/etc/.<id>`; version from `<cam> -V`, webif from `[webif] httpport`.
  API: `GET /ca/status`, `GET /ca/softcams`,
  `POST /ca/softcams/{id}/{start|stop|restart|activate}`.

Checked on the hd51: RTL HD (HD+, 11 CAIDs) descrambled by the reader of
the box's OSCam, about 350 ms per ECM; standby stops it, waking up sends
the service anew; the evod restart and the OSCam restart reconnect.

**dmxcsa (CSA-ALT).** Sky's Videoguard (098D) uses CSA-ALT, which the
Broadcom descrambler lacks; the dmxcsa kernel module
(oe-alliance-kernels/dmxcsa-modules, `/proc/dmxcsa`) does it in software on
the ca device's slots and moves the decoders' filters to a demux of its
own. OSCam (`extended_cw_api`) does not write those keys to the ca device
— that is the client's job, as enigma2 does — but sends them over the
socket: `CA_SET_DESCR_MODE` (index, algorithm 3 = CSA-ALT, cipher mode),
`CA_SET_DESCR` (index, parity, cw), `CA_SET_DESCR_DATA`, each with the
adapter and the CA PMT's msgid. evod turns each into the ioctl on
`/dev/dvb/adapter<a>/ca<demux>` (the ca mask of the CA PMT is 1 << demux)
and links the service's stream PIDs to the index with `CA_SET_PID` (OSCam
sends none); when the service ends the PIDs are unlinked and the device is
closed again — the ca devices are exclusive, and OSCam needs them for the
next plain CSA channel. Before this the services stayed scrambled
(`/proc/dmxcsa`: 0 services, then "table wait 0/0").

Three things in OSCam to live with, found with ZDF HD / RTL HD / Sky Sci-Fi
in all combinations of live TV, PIP and recordings:
- A key goes to every demuxer that shows the channel (same CAID, ECM PID,
  video PID), but always with the msgid of the demuxer that asked for it.
  So a key counts for every service on that channel (same sid/tsid/onid
  and an ECM PID in common), each on its own ca device and with the index
  linked there. Before: live Sky plus a Sky recording, and the recording
  got all keys, live TV none — and half the recording was null packets.
- OSCam tells programs apart by adapter, demux, PMT PID, sid, tsid, onid
  and namespace only. PIP and a recording of the same channel on the same
  tuner share a demux: a second CA PMT would be an update of the first and
  its end would stop both. They share one CA PMT (and msgid), which ends
  with the last of them.
- A CA PMT for a running program is an update: OSCam sends neither mode
  nor keys again. A zap to the channel that runs (the decoders start
  again) therefore ends the old CA PMT and sends a fresh one, as a zap to
  another channel does; before, the decoders got scrambled packets.

### Playback: the player module and libeplayer3
The player module owns the decoders. Live TV: `playLive` (service `av`,
called by dvb) puts PES filters on the demux, as enigma2's
`lib/dvb/decoder.cpp`. Recordings, files and streams (service `playback`,
for the recordings, media and iptv modules; any URL with
`POST /api/playback/play`): **libeplayer3** from libstb-hal's source tree
(`source/tc-libstb-hal/libeplayer3`), compiled with `-fPIC` into
`player.so` (libstb-hal's own archive is not PIC). The buildsystem hands
its path over (`EPLAYER3_DIR` in `package/evo/backend/evo.mk`); without it the
module builds without playback (host builds) and `play` says so.
`eplayer.cpp` makes the calls libstb-hal's `cPlayback`
(`libarmbox/playback_libeplayer3.cpp`) makes — OUTPUT_ADD, PLAYBACK_OPEN,
OUTPUT_OPEN, PLAYBACK_PLAY; PTS/LENGTH for the position, the audio manager
for the tracks — without its cVideo/cAudio globals: before a start the
module closes its own video0/audio0 (libeplayer3's writers open them
themselves) and opens them again after the stop. Volume and mute then go
through `/proc/stb/avs/0/volume` only.

**HDMI input** (`POST /api/playback/hdmi`, feature `hdmi-in`: Vu+ Duo 4K, Duo
4K SE, Uno 4K SE, Ultimo 4K, by `/proc/stb/info/vumodel`): the module's own
decoders take source 2 instead of the demux (`VIDEO_SELECT_SOURCE`,
`AUDIO_SELECT_SOURCE`, as libstb-hal and enigma2). For the other modules it is
a playback of kind `hdmi` without position, pause and tracks, so zapping,
standby and the way back to live TV need nothing of their own.

**Level** (`applyLevelLocked()`, lib/bitstream.h): a track /proc/stb/audio
hands on undecoded (ac3, ac3plus, dts on passthrough) goes out at level 100,
as its volume is set where it is decoded; so does all sound when ac3 is on
passthrough and the volume keys go to the television or AV receiver (service
`volume-keys` of the cec module). Else the box's own volume applies; muting
always does. The level is set again on the events `stbproc` and `cec`.

**Track** (service `sound-prefs` of the system module: audioLanguage,
preferAc3): the dvb module takes the language's track at a zap, with
preferAc3 its AC3 or E-AC3 one, and follows a change at once (event
`sound-prefs`); its own `audioLanguages` in dvb.json goes first. A playback
switches after its start to the AC3 track of the language libeplayer3 took.

A watcher thread (300 ms) notices the end of the file and applies the start
position (resume) once the playback runs, as cPlayback's `init_jump` does.
Event `playback` `{active, kind, title, ref, reason, position, duration}`
on start and end; reasons `ended`, `stopped`, `dvb` (live TV took the
decoders: a zap, standby). After an end that dvb did not cause, dvb tunes
its channel again (on its worker) — unless a new playback started
meanwhile (stop, then the next file at once): `zapTo(.., again)` looks
before it stops the decoders and before it starts them. While a playback runs, `GET /current`
answers with the playback (`state` `recording`/`media`/`iptv`,
`playback {title, paused, position, duration}`, its audio tracks, which
`PUT /current/audio` switches), so the interface treats it like a channel.
The interface's LiveTV shows a playback bar instead of the infobar:
LEFT/RIGHT −15/+30 s, UP/DOWN and CH± ±5 min, ⏪/⏩ ∓2 min, PLAY/PAUSE,
STOP or BACK end it. Checked on the hd51 with recordings (.ts, H.264 + AC3/
MP2): start with resume, seek, pause, audio track, end of file → live TV.

Audio on the hd60 (HiSilicon), December 2026: its DVB audio decoder takes
MP3, AAC, AC3 and the like, but gives no PTS for MP3, and takes no PCM
(software decoded audio, libeplayer3's `A_IPCM`: FLAC, Vorbis, Opus, WAV;
neither as WAV PCM nor as DVD LPCM — it stops taking data after about 5 s).
Two changes in libeplayer3 (libstb-hal, `output/linuxdvb_mipsel.c`):
- the position asks the audio decoder when the video decoder answers 0 (no
  video stream), and else counts itself: the first audio PTS written plus
  the time played (pauses and jumps kept), at most the last PTS written.
  libeplayer3 ends a file once its PTS stops moving after the last packet —
  without a PTS an MP3 that fits the decoder's buffer ended after 1 s;
- a PCM sink (`eplayer3_pcm_sink`, `include/output.h`): decoded PCM goes to
  it instead of the audio decoder; the position is the end of what was
  written less the sink's delay. evod sets it on HiSilicon boxes
  (`pcmsink.cpp`, ALSA `default`, 200 ms; `EVO_PCM_SINK=alsa|dvb` forces
  it either way). Checked on the hd60 with files played to their end:
  H.264+AAC, H.264 only (mp4, mkv), MPEG-2 only (ts), H.264+Vorbis (mkv),
  MP3, AAC, FLAC, WAV, Ogg Vorbis, Opus; pause, resume and jumps (which
  land on the file's seek points: key frames, FLAC's 10 s seek table).
  Not done: the volume of the ALSA path (`/proc/stb/avs/0/volume` may or
  may not reach it), lip sync of video files with software decoded audio
  (the video decoder runs on its own clock there).

Spectrum: libeplayer3 shows decoded PCM to a tap (`eplayer3_pcm_tap`,
`include/output.h`) with its PTS, on every box: the PCM it decodes itself
(FLAC, Vorbis, Opus, WAV ...) as it is written, to the sink or the audio
decoder alike; and, for playbacks without video, the packets it hands the
hardware decoder undecoded (MP3, AAC, AC3 ...) decoded a second time with
ffmpeg only for the tap (`pcmAnalysisFeed` in `container_ffmpeg.c`, mono;
nothing of it is played: the sound stays the hardware's). The decoders'
buffers run far ahead (a whole MP3 is read at once), so `spectrum.cpp`
analyses as it comes — a 2048-point FFT with a Hann window every 1024
samples, the peak per band of 32 log-spaced bands from 40 Hz to 16 kHz,
-72..0 dBFS as 0..100 — and keeps the spectra by PTS (180 s ahead, about
700 kB). Every 40 ms the player takes the playback's PTS (what is heard),
the spectrum within 50 ms of it, falling 4 per frame, and publishes event
`spectrum` {bands}. LiveTV shows the bars (`screens/Spectrum.tsx`,
transforms set straight from the event) while the events come. Checked on
the hd60 with a sweep in MP3, AAC (m4a), AC3 (.ac3, .mka) and FLAC — the
same band at the same position in all — and Deutschlandfunk's MP3 and AAC
streams; about 24 events/s, evod 2-5 % CPU for files, 7 % for a stream;
a video file shows none. libeplayer3 took no `.ac3`, `.eac3`, `.dts`,
`.mka`, `.oga` (its container list goes by extension): added.

### Recordings and timers: the recordings module
A recording takes a tuner from dvb (`Tuners::leaseRecording`): the one
already on the transponder (live TV's or another recording's) or a free
one, an EPG lease taken back if needed, a free tuner of another box
next, picture in picture's and then the live one only when nothing else
receives it (in standby the live one is free). It records from a demux of its
own (from the pool, shared by the tuner's recordings and PiP), so live TV moving demux 0 to another tuner does not touch
it. dvb keeps such a tuner on its transponder: live TV shares it when it
wants that transponder (no retune) and takes another tuner otherwise; in
`/api/tuners` its state is `recording`. PAT and PMT are read on that demux,
then a TS tap (`DMX_OUT_TSDEMUX_TAP` + `DMX_ADD_PID`, as enigma2's
eDVBTSRecorder) on PAT, PMT, all streams and the PCR feeds a writer thread
(1 MB writes, page cache dropped every 16 MB, stops below 200 MB free).

Files: `<dir>/<channel>_<title>_<YYYYMMDD_HHMMSS>.ts`, beside it
`<same>.json` (title, subtitle, description, channel, start, duration,
resume position) and `<same>.xml` in neutrino's format, so neutrino's movie
browser shows evo's recordings; neutrino's own recordings (.ts + .xml)
appear in evo's list (title, length, bookmark). `dir` is taken from
neutrino's `network_nfs_recordingdir` when the module has none, else
`/media/hdd/movie` and kin (`GET/PUT /api/settings/recordings`). The title comes from the EPG
(service `epg`, `Guide::at`); REC in live TV and `POST /recordings/now`
record to the end of the running programme + 10 min (else two hours).

IPTV channels need no tuner: `StreamRecorder` (`streamrec.cpp`, only in
the cross build, where FFmpeg is there) opens the channel's URL with
libavformat (its http headers, reconnect, 15 s read timeout, interrupted on
stop) and remuxes video, audio and subtitles into the same kind of `.ts`
(MPEG-TS muxer, no transcoding, DTS kept growing). A lost stream is opened
again and appended; a minute without data ends the recording as failed.
REC takes the IPTV channel that plays (the player's `zap` event, state
`iptv`). Checked on the hd51: ErsatzTV HLS channels recorded (REC and
`POST /recordings/now`), duration as the wall clock, played back.

Scrambled channels: the recordings module publishes `ca-service`
`{id, active, adapter, demux, pmtPid, sid, …, section}`; ca-softcam sends it
to OSCam as LIST_ADD on the recording's demux and ends it with
not_selected. While such services run, a new live service goes out as
LIST_ADD (after the old one is deselected): LIST_ONLY would make OSCam drop
the recordings. Checked on the hd51: RTL HD recorded on tuner 1 while live
TV showed ZDFinfo on tuner 0, then live zapped onto the recording's
transponder (VOX HD, shared tuner, descrambled) and back — the recording is
clear throughout.

Timers (`timers.json` in the module's data directory; `record` or `zap`,
`once`/`daily`/`weekdays`/`weekly`): a scheduler thread starts them each
second and stops recordings at their end; missed ones (box off) are
`failed` ("verpasst"), repeating ones come back for their next day. A zap
timer publishes `zap-request` {channel}, which dvb zaps on its worker.
Playing goes through service `playback` from the resume position; the
`playback` end event brings the position back (to the end = seen).

Timeshift (PLAY/PAUSE on live TV, `POST /api/timeshift`): the live
channel is recorded like a recording — `leaseRecording` shares the live
tuner, the softcam gets it on the recording's demux (`ca-service` id
"timeshift") — into `<timeshiftDir>/timeshift.ts` (setting, default
`<dir>/.timeshift`; 1 GB free needed), and once 512 KB are there the
player plays it with `growingSince`: libeplayer3's progressive mode
(`progressive_playback_set`, its read wrapper waits at the end of the file
instead of ending, as neutrino's timeshift), the position from the first
picture (a TS's PTS is absolute), the duration = the time since the buffer
began, `startPaused`: it stands still on the first picture. PLAY goes on
delayed, the seek keys move within the buffer, the bar says how far
behind live. The playback's end (STOP/BACK, a zap: live TV takes the
decoders back, an error) ends the recording, frees the tuner and deletes
the file; dvb plays live again. REC in timeshift records the buffered
channel.

Not yet: timeshift for IPTV and a buffer that
drops its oldest part (it grows until stopped), cutting, following a moved
programme by its event id.

### Picture in picture: the pip module
The hd51 has a second video decoder (`/dev/dvb/adapter0/video1`, no second
audio decoder); without it the module does not start. As neutrino's zapit
`StartPip` on the arm boxes: a tuner on the channel's transponder from dvb
(`Tuners::leasePip`), PAT/PMT on the PIP's demux (from the pool, the one
recordings use — a recording there shares it), a video PES filter
(`DMX_PES_VIDEO1`) to decoder 1, the window through
`/proc/stb/vmpeg/1/dst_*` (720x576 units) and `.../visible` (libstb-hal's
`cVideo::Pig`/`ShowPig`). The decoder code (`lib/decoder.cpp`) is the
player module's, shared.

Tuners, lowest priority of three: `leasePip` takes the tuner already on the
transponder (live TV's, a recording's) or a free or EPG one — never the
live tuner or a recording's on another transponder. dvb counts it with the
tuner's recordings (state `pip` while nothing else holds it). When live TV
or a recording needs a tuner and only the PIP's fits, dvb takes it back:
event `pip-lost` {tuner}, the PIP ends (`problem: tuner-taken`, a toast in
the interface). Standby ends it too. Scrambled channels go to ca-softcam as
recordings do (`ca-service`, id `pip`). Swap: the PIP takes live TV's
channel (sharing its tuner), then live TV zaps to the PIP's channel
(`zap-request`). Not for IPTV and radio channels.

dvb routes that demux (`DMX_SET_SOURCE`) with the first hold only: setting
it again while the PIP reads there stopped the section filters on it —
OSCam's ECM filter, so the PIP lost its keys when a recording joined.

Interface: PIP key (KEY_PREVIOUS, neutrino's `key_pip_close`) on/off with
the current channel, in the channel list with the focused one; KEY_NEXT
(`key_pip_swap`) swaps. The page draws a frame and the channel's name
around the window (no frame under the banner when the window is at the
bottom); position (corners) and size (small/medium/large) in Bild & Ton.
Checked on the hd51: Das Erste HD in the window over ZDFinfo HD (tuner 1,
720p in 1.1 s), swap, RTL HD descrambled in the window, a recording and a
live zap each taking the PIP's tuner, the PIP sharing live TV's tuner while
live TV zaps away.

### Tuner sharing: the tunershare module
evo boxes in the LAN lend each other their tuners. Protocol in
`backend/modules/tunershare/wire.h`:

- **Heartbeat**: UDP broadcast (255.255.255.255 and every interface's
  broadcast address) to port 8095 every 5 s and at once after a change
  (zap, lease): id (made once, `tunershare.json`), name, model, evo version,
  API and stream port, whether it shares, and the offered tuners with their
  delivery systems, satellites and whether they are free. A box is gone 15 s
  after its last heartbeat. Only from private IPv4 addresses; the address
  is the packet's source, not what it says. After three days of silence a
  box that is paired in neither direction is dropped (`forgetSilent`); only
  paired boxes are saved.
- **Pairing**: A sends `PAIR {id, name}` to B's stream port (TCP 8096); B
  shows a six-digit PIN on its TV (event `message`), two minutes, three
  tries; A sends `PIN {id, name, pin}`, B creates an API token "Tuner-Sharing:
  A" through the core's `POST /api/tokens` (loopback) with `routes` — only
  `POST /api/tunershare/lease` and `DELETE /api/tunershare/lease/*` — and
  answers it. A keeps
  it in `tunershare.secret.json`; B's token list shows it, revoking it there
  or under clients ends the pairing.
- **Lease**: A calls `POST /api/tunershare/lease` on B's port 8090 with the
  token (Bearer: the core checks it and its routes, 403 `token-scope` for
  anything else). B leases one
  of its offered tuners through the dvb module (`Tuners::leaseShared`: idle
  or EPG tuners only, a demux from the pool, state `shared`), tunes it — with its
  own tuning data when it knows the channel — and answers a lease id and a
  key. A opens the stream port with `STREAM {lease, key}` within 10 s,
  otherwise B frees it. B sends the TS (a TS tap on the lease's demux) of the
  PIDs A asks for in `PIDS` lines; the tuner is B's again when the
  connection closes. When B needs it itself (live TV, a recording, PiP take
  it, before the EPG's and after idle ones), dvb publishes `share-lost`, B
  closes the connection, A publishes `remote-tuner-lost`.
- **Using it**: A's TS goes into a virtual frontend of the STB driver
  (`/dev/misc/vtunerN`, as enigma2's `eDVBUsbAdapter` attaches USB tuners;
  `vtuner.cpp`): opened and described (name, type, delivery systems) it is
  one more frontend of adapter0, the demuxes routed to it get the written TS,
  and the driver reports the PIDs they filter (`MSG_PIDLIST`) — those go to
  B. So live TV (PAT/PMT, decoders), the EPG on the live transponder,
  recordings, PiP and the softcam work as on an own tuner. dvb adds the
  remote tuners (service `remote-tuners`) behind its own ones on event
  `remote-tuners` and marks them gone with their box; every pick (zap,
  recording, PiP) tries all own tuners first - a recording or PiP all
  free ones: a free remote tuner comes before taking PiP's or live TV's.
  A remote tuner's recording or PiP reads a demux from the pool like an
  own tuner's. A remote tuner is reserved
  only while something here uses it. Remote tuners are not lent on, not
  scanned and not in `GET /tuners` (unless `?remote=true`).

Checked on the hd51: a vtuner frontend appears (frontend2), TS written to
it reaches a section filter on a demux routed there, and `MSG_PIDLIST`
names the filtered PIDs. Between an hd51 (two tuners) and an hd60 (one
tuner, vtuner devices too): both find each other within one heartbeat; the
PIN stays on the TV while it is valid and goes on pairing; with its own
tuner recording, the hd60 zapped live to another transponder on the hd51's
free tuner in 2 s (picture decoded); the hd51 starting a recording of its
own took that tuner back at once (stream ended, the hd60 without a free
tuner: no-tuner); with its own tuner free again the hd60 zapped on it,
the hd51's free tuner left alone. Checked from a host
standing in for a second box: pairing (PIN on the TV, a second try refused),
a lease without the token refused (401), a lease tuned in 0.45 s, PAT and
SDT streamed and a PID change applied, the tuner idle again after the
connection closed, revoking the client deleting its token. Known: two boxes
that zap to each other's tuners at the same moment hold their zaps while the
other's lease waits: `leaseShared` gives up after 5 s ("busy"), and the
heartbeat takes the last tuner states meanwhile.

When a remote tuner goes (taken back: the stream ends; its box silent for
15 s), dvb's `loseRemote` stops live TV on it (zap again: another tuner,
else `no-tuner`, which the worker retries every 5 s once `pickTuner` finds
one) and publishes `recording-tuner-lost {tuner}` for recordings on it; the
recordings module's scheduler (not the publishing thread: dvb holds its
lock) leases a tuner anew and goes on in the same file
(`TsRecorder::start(..., append)`), else ends the recording as failed
("Tuner verloren"); event `message` says which. Timeshift on it ends.
Checked hd60 (evo) with the hd51 (neutrino's tuner sharing): the hd51
taking its tuner back moved the hd60's recording to its own tuner in
about 4 s (live TV gave way, came back 3 s after the recording ended).

Versions (`wire.h`): the heartbeat carries `v` (`ts::PROTOCOL`), `vmin`
(`ts::PROTOCOL_MIN`) and `features` (`ts::features()`); `Peer::common()`
is the version both speak (`commonProtocol`: the lower `v` while not below
either `vmin`), sent as `v` with each lease (kept on the lease, for
answers in that version), `Peer::has()` a feature both name. Without a
common version a box is listed (`compatible: false`, `update` "this" /
"other") and neither used nor paired. The wire protocol is written down in
docs/features/tunershare.md (also for neutrino's implementation).

### Media: the media module
`GET /api/media?path=` lists a directory (`{path, parent, entries: [{name,
path, kind, size, mtime}]}`, kind by extension: dir, video, audio, image,
other); without a path the mounted media — mount points under `/media` and
`/mnt` from `/proc/mounts`, without the box's own flash (`/dev/mmcblk*`,
the multiboot partitions). Only paths below one of them (after `realpath`)
are listed or played. `POST /api/media/play {path}` plays a video or audio
file through service `playback` (kind `media`) from where it was stopped
last (`positions.json`, the newest 300 files; played to the end = from the
start next time). Pictures are not shown yet.

### Boot slots: the multiboot module
A multiboot box boots what the file `STARTUP` on its boot partition says.
The slots are files next to it, one per image:

| Boxes | Boot partition | Files |
|---|---|---|
| hd51, h7, bre2ze4k, e4hdultra, protek4k | `boot` (`/boot`) | `STARTUP_<n>`; enigma2 also `STARTUP_LINUX_<n>_BOXMODE_<m>` |
| hd60, hd61, multibox, multiboxse | `bootoptions` | `STARTUP_LINUX_<n>` (two lines, `bootcmd` and `bootargs`) |
| osmini4k, osmio4k, osmio4kplus | `boot` | `STARTUP_<n>` |
| Vu+ 4K | first partition (`/boot`) | `STARTUP_<n>` |

`modules/multiboot/slots.cpp` reads them, on its own for the host test, by
the rules of enigma2 (`Tools/MultiBoot.py`) and of neutrino's plugin
stb-startup, so the three can be used in turn: choosing a slot copies its
file to `STARTUP`, in place, and the slots' files are never changed. The
running slot is the one whose `root=` and `rootsubdir=` are in
`/proc/cmdline`. Android, recovery and USB entries are left out.

Boxmode: a line with `<driver>_4.boxmode=1` or `=12` can be had in both. A
file made for the mode is copied as it is (enigma2); otherwise the line is
changed as stb-startup does: without `brcm_cma` for 1, with
`brcm_cma=520M@248M brcm_cma=192M@768M` for 12. Any other mode (5 on
e4hdultra and protek4k) stays. Not chosen, the running mode is kept.

An image is named by its `usr/lib/enigma.info`, `etc/image-version`,
`.version` or `etc/os-release`. Its partition is read where it is mounted, else mounted
read-only without its journal for that moment; its links are followed
within it. A slot without an image cannot be chosen. `STARTUP` is read back
after writing, and gets its old content when that failed. The restart is the
system module's.

### Ready-made channel lists: the listupdate module
What neutrino's plugin "Settings Updater" loads: github.com/horsti58/lua-data
has a directory per orbital position (`19.2E/`) with `services.xml` and
`bouquets.xml` in zapit's format, without the `<zapit>` element. One request
for the repository's tree gives the positions and the hashes of their files,
which are the version of a position's lists; it is made when the settings
are opened, at most once an hour. The date shown is the comment in
`start/services.xml`. Reading that is in `modules/listupdate/lists.cpp`, on its own for
the host test.

`POST /api/listupdate/install` loads the files of the chosen positions (all
or none), puts them together in a directory in `/tmp` and calls
`ChannelList::applyLists(dir, replace)`. The channels module reads them with
the code of the neutrino import and merges them: numbers stay, lists of the
same name grow — the names are those a scan gives its provider lists. With
`replace` the channels of the satellites in the new lists are taken out of
the provider lists first, and those not there any more are removed unless a
favourite or one of the user's lists has them. `satellites.xml` is not
taken, evo has its own (see "Channel scan").

### waipu.tv: the waiputv module
The stations of an account come from user-stations (what the account has,
favourites, hidden and locked ones) and station-config (names, logos,
VoD); they are external channels of source `iptv` without an address:
`Channel::resolver` names the service (`stream:waiputv`,
`services/streamresolver.h`) that dvb asks at every zap for address,
headers and DRM parameters. `PlayRequest::drm` goes to libeplayer3's DRM
handler as it is; such addresses are not logged. The recordings module
refuses channels with a resolver, their JSON has `recordable: false`.

A zap takes the access token (renewed a minute before its end with the
refresh token, else the password; refused logins once a minute at most),
the device token and asks stream-url-provider, always for DASH: waipu's HLS
of the protected stations carries FairPlay keys only. A 401 renews the
tokens once. The code login is OAuth's device
flow; the worker polls until the code is confirmed or has run out.

The guide: waipu's grid (4 h slots) with 16 requests at a time
(`net::fetchMany`), 8 stations per batch, written as `waipu.xml.gz` into
the epg module's directory (service `epg`, `Guide::dir()`) and handed to it. Data formats in `modules/waiputv/waipu.cpp`,
host test `test/waipu_test.cpp`.

### IPTV: the iptv module
M3U/M3U8 playlists, an address (http/https, gzip accepted) or a file on the
box; `#EXTM3U url-tvg`, `#EXTINF` with tvg-id, tvg-name, tvg-logo,
group-title, radio; `#EXTGRP`; `#EXTVLCOPT` http-user-agent / referrer /
origin and Kodi's `address|User-Agent=…` and `#KODIPROP` stream headers
become the stream's http headers (`modules/iptv/m3u.cpp`, host test
`test/iptv_test.cpp`). An error page (no `#EXTM3U`/`#EXTINF`) is no
playlist. Each playlist's groups become lists in the channels module
(`ChannelList::setExternal`, kind `iptv`), its channels source `iptv`
with ids from the playlist and tvg-id (or name), so favourites survive an
update; the lists `src-sat`/`src-cable`/`src-terrestrial`/`src-iptv`
(the source picker in live TV) hold each source's TV channels.

Zapping an IPTV channel: dvb leaves its tuner (standby, "tuned" without
a transponder for epg and ca-softcam) and hands address and headers to
service `playback` (kind `iptv`); `/current` then has state `iptv` and the
channel. Live TV keeps its zap keys and infobar for it (no playback bar).
When the stream ends, dvb starts it again — not when it ended within 10 s
of its start (`stream-error`).

Storage in `/var/tuxbox/evo/iptv/`: `playlists.json`, `<id>.m3u` (the last
copy, read at start without the network). The tvg-logo images are in `iptv/`
of the logo directory (fetched after an update, served by
`GET /api/channels/{id}/logo`; a failed one is tried again after a week). Updates on a worker thread: on request,
at start (`start`, or when no copy exists) or daily. Event `playlist`
`{playlist}` when one starts and ends. HTTPS: libcurl gets the bundle
`/etc/ssl/certs/ca-certificates.crt` explicitly — the buildsystem's libcurl
looks for hashed certificates in `/etc/ssl/certs`, which the image does not
have (the box's own `curl` fails on HTTPS for that reason). Checked on the
hd51: a file playlist with ARD's HLS streams and Apple's bipbop test
stream, zap between them and back to DVB, logos.

The playlists' XMLTV guides are loaded by the epg module (see the EPG
section); recording them: see the recordings module. Not yet: neutrino's
webtv XML lists.

### Network: the network module
The interface of the default route (else eth0) as neutrino sets it up:
`/etc/network/interfaces` (busybox ifupdown, `inet dhcp` or `static` with
address, netmask, gateway), `/etc/resolv.conf` (static DNS),
`/etc/hostname`. `GET /api/network` shows the setting and what runs
(address from the interface, gateway from `/proc/net/route`, link from
`carrier`, MAC); `PUT /api/network` checks the values, replaces only that
interface's stanza (lo, wlan0 … stay) and, when something changed,
restarts the interface in the background (`ifdown; ifup` a second after
the answer). Checked on the hd51: reading, refusing a bad address, saving
unchanged settings (no restart); a real change was not tried on the test
box (it would take it off the network).

### Storage: one directory for the bulky files
Guide, logos and film information grow to tens of MB. The storage module
keeps one setting for all (`storage.json` `dir`, e.g. `/media/sda1/evo`;
`""` = each module's own directory on the flash). Modules join with the name
of their subdirectory (`services/storage.h`: `epg`, `logos`, `metadata`) and
get the directory to use; at another one each takes its files along
(`lib/storage.cpp` `moveTree`: copy, switch, copy what came late, delete the
old; the EPG cache is written anew from memory). When one fails, those moved
go back and the setting stays. A medium not mounted at start: the flash
meanwhile, nothing goes into an empty mount point. `cacheDir` of `epg.json`
and `metadata.json` still counts until a directory is chosen.
`GET|PUT /api/settings/storage`, event `storage`; Settings → System →
Speicherort.

### Channel logos: the logos module
modules/logos finds a channel's logo as neutrino does
(`CPictureViewer::GetLogoName`, the rules in `modules/logos/names.cpp`):
the file names, in this order, are the channel's name, its "special" form
(lower case, umlauts spelled out, separators as `-`), the channel id as
neutrino writes it (`%llx` of tsid, onid, sid — ZDF HD `3f300012b66`) and
enigma2's picon names (`1_0_<type>_<sid>_<tsid>_<onid>_<namespace>_0_0_0`,
satellite channels only); the extensions `.svg .png .jpg .gif .webp` come
first, a `.svg` under any name wins. The directories, in this order:
evo's own `/var/tuxbox/evo/logos/` or the storage module's `logos/` (logos
put there win; the logos fetched by iptv and waiputv are in its `iptv/` and
`waiputv/`, `Logos::dir()`, event `logos-dir` when it moved), `logos.json`
`dirs` (neutrino's `logo_hdd_dir`, see "Taken from neutrino"),
`/usr/share/evo/logos` (the logos of an image with evo alone) and neutrino's `/var/tuxbox/icons/logo` and
`/usr/share/tuxbox/neutrino/icons/logo`, read where they are. Event logos
(neutrino's `events/`) are not used.

The directories are listed once into memory (no file access per channel;
results cached per channel) and listed again when one's time changes
(checked at most every 10 s) or on `POST /api/logos/rescan`;
`GET /api/logos` {dirs: [{path, kind own|user|image|neutrino, files}], logos},
event `logos` after a rescan or an import. The module offers service
`logos` (`include/evo/services/logos.h`); the channels module (`uses`)
asks it for every channel without a logo of its own (IPTV brings its
cached tvg-logo), so the lists carry `logo` and
`GET /api/channels/{id}/logo` sends the file. Without the module the
interface shows its monograms, as before. Checked on the hd51: neutrino's
3356 logos, 640 of the 2896 TV channels have one; the whole TV list in
0.26 s (0.13 s cached).

### Colour themes: the theme module
The interface's colours are tokens (ui/src/styles/tokens.css, the theme
"eVo"); ui/src/styles/themes.css overrides them per theme on
`html[data-theme=<id>]`: "Glut" (warm dark, amber and coral) and
"Nordlicht" (deep petrol, mint and sky blue), "Cupertino" (in the manner of
Apple's tvOS: black and system greys, system blue, white titles, Home's
tiles as app icons with the name under the focused one, the live banner as
a floating card; the font stays Inter, close to SF, which may not be
shipped) and "Borg" (below). Component CSS uses the tokens
only for what a theme changes (accent and its second colour, gradients,
the tint of backdrops, page backgrounds); the remote's colour keys and the
live/record reds stay the same in every theme. modules/theme knows the
themes (id, title, hint, swatch colours) and keeps the chosen one in
`theme.json`: `GET /api/settings/theme` {theme, themes}, `PUT` {theme},
event `theme`. The interface sets `data-theme` on the answer and on the
event (Settings → Darstellung switches at once) and keeps the id in
localStorage, so the next start paints in it before evod answers; without
the module it falls back to eVo.

Modifiers, per theme (its fonts differ): the size of the text (the small
steps of the type scale, `--f-xs`…`--f-md`: hints, descriptions, labels)
and of the titles (`--f-lg`…`--f-4xl`), 80–140 % in steps of 5. tokens.css
computes each step as base × modifier (`--f-*-base` × `--fs-text` /
`--fs-titles`); themes set only the bases, lib/theme.ts sets the factors on
html, so every screen follows. `GET /api/settings/theme` brings the chosen
theme's `text`, `titles` and `limits`; `PUT` {theme?, text?, titles?}
(sizes apply to the theme after the change; out of range: 400); event
`theme` {theme, text, titles}. Settings → Darstellung has a slider for
each: LEFT/RIGHT paints at once and saves after a short pause. INFO on a
slider is the preview: the page fades out (opacity, so the focus stays on
the slider), the real infobar shows what plays now over the picture with a
chip of the values; LEFT/RIGHT keep changing, UP/DOWN switch between the
two sizes, INFO again shows the TMDB stage, a third INFO or BACK/EXIT end
it.

"Borg" shows what a theme can do beyond colours, with CSS alone (the
structure of the screens stays React's): its own fonts, no rounded corners
(radius tokens 0), a grid and scanlines on the pages, angled corners
(clip-path; never on the Home preview, whose shadow is the page
background), and other layouts — on Home the tiles become a column on the
left (grid areas), the live TV banner and its details move to the top and
the clock to the bottom, Settings has its section list on the right, the
channel list docks right. Spatial navigation follows the geometry, so the
keys follow the new layout without code. Fonts (ui/fonts/README.md) from
TangoCash/fonts-startrek (GPL-3.0): "Slider" for text, "Trek TNG Monitors"
for large titles, the Borg script as ornament; declared in
public/theme-fonts.css (outside the bundle), loaded only while the theme is
on. Fonts the browser rejects silently (OTS "cmap: Failed to parse table",
seen with several of that collection) are repaired with fontTools (cmap
rebuilt), Slider among them.

"Steampunk" is Victorian engineering: brass, copper and verdigris on walnut
and leather, parchment text (the usual steampunk anchors: brass #b5a642 /
#c69c6d, copper #b87333, sepia, parchment #f5deb3, antique teal; no cold
blues). Ornaments are CSS only: a gear (an SVG data URI) before the logo, faint gears in the page background, the spinner as a
turning gear; brass bezels with four rivets (radial gradients) around the
Home tiles, dialogs, the channel list and the preview; a rule with a rivet
under section headings; gauges as brass in a dark groove. The focus is a polished
brass plate with ink instead of the white fill. Fonts from Google Fonts
(OFL, Special Elite Apache 2.0): Cinzel Decorative for large titles (in a
brass gradient), Cinzel for headings, labels and tiles, Libre Baskerville
for the text, Special Elite (typewriter) for the clock and numbers.
Its own layout on Home: the tiles' icons sit in brass portholes with the
label below, a copper steam pipe with flanges and a valve wheel runs
between the logo and the weather, the clock and the page titles are on
riveted nameplates, the favourites are riveted plates. Moving parts,
transforms only and only on a change of focus (the box paints without the
GPU): each tile has a gear train (::before, ::after) whose gears turn
against each other when it takes the focus while its porthole spins once
like a valve wheel; the pipe's valve wheel turns with the tiles; a rack under the tiles moves with the focused tile
and the gear before the logo turns with it (`.home:has(.tile:nth-child(n):focus)`,
WPE has :has()); the logo's gear winds up once when Home opens.

"Neutrino" makes evo look like the NI neutrino the box ran before
(source/tc-neutrino), in its default theme (CThemes::getTheme(); neutrino
gives colours in percent, 99/43/7 = #fc6e12): black window headers with
the title in orange, dark grey bodies (#212121, 10 % transparent over the
picture), the selected line orange with black text (no lift, no ring),
inactive text 62 % grey, group titles as neutrino's separators (the title
centred in orange on a line), black footers with the colour buttons as
bars, no rounded corners, a hard black shadow down and right, no
animations. Font: Roboto Regular, neutrino's own neutrino.ttf (Apache
2.0). Layout with CSS alone: full-screen pages are neutrino windows (the
page header is the black header bar with the clock, the body grey inside
the safe area, a dark screen around it); Settings is the main menu with its
submenu beside it (the section title as the submenu's header bar, a black
footer); Home is the main menu: the entries one line each in a menu column,
the picture and the programme beside it in the same window. The live TV
banner is the infobar of the box's neutrino (CInfoViewerEvo): logo, name,
icons and clock in its header line, the channel number large on the left of
now and next (start, title, rest; now in the event colour, a thin progress
bar between them, lines as neutrino's), the button bar black under it; the
second INFO puts the details in a box under it, TMDB the same. The channel
list is the list window (one line per channel: number, progress bar, name,
the event in orange) with the selected channel's programme as a window
beside it (channellist_additional), the button bar across both. Not with
CSS: neutrino's mini TV in the channel list, button hints in the footers
of windows that have no colour keys, neutrino's icons.

### Language of the interface
The interface speaks German (default) or English, after the system setting
`language` (Settings → System → Sprache / Language). Texts stay German in
the code and are translated where they are shown: `t('Sender suchen')`
(`ui/src/lib/i18n.ts`) looks the German text up in the language's
dictionary (`ui/src/i18n/en.ts`, one file per part of the interface in
`i18n/en/`) and falls back to it; placeholders as `t('noch {n} Min.', { n })`,
plurals as separate keys. t() runs while rendering only — module-level
constants stay German and go through t() where they are shown. Dates and
times follow `locale()` (lib/format.ts). evod's own list names
(Favoriten, Alle Sender) and the theme hints are translated in the
interface too; other texts from evod (error messages, module titles) stay
German. A change remounts the screens (`LangShell` in App.tsx; the screen
stack, and with it the open settings section, stays), nothing reloads;
localStorage keeps the language for the next start. The help texts come in
the same language (module help).

### Help: the help module
HELP explains the place the user is at: what can be done there and with
which keys; HELP again, BACK or EXIT close it (`ui/src/components/Help.tsx`).
The place is a topic id. Screens, overlays and dialogs carry it as
`data-help` (`Layer help=…`, `Dialog help=…`, a part of a screen on its own
element), set from their state: `tv`, `tv/banner`, `tv/playback`, `clist`,
`clist/rail`, `clist/edit`, `clist/move`, `guide/search`, `settings/<section>`,
`keyboard`, … The focused element's nearest `data-help` inside the topmost
layer wins, else the topmost layer's (live TV has nothing focused); ids are
paths, a topic the texts lack falls back to its parent, then to the
screen's name.

modules/help has the texts, per interface language (`help.json` next to
the module, built in as a raw string: `{"de": {"topics": …}, "en": …}`;
key names as the interface's actions plus `digits`, `arrows`, `updown`,
`leftright`, drawn as key caps and colour dots). `help.json` in the data
directory may replace topics in the same shape. `GET /api/help?lang=en`
returns German for topics the language lacks. Without the module HELP
only says that there is no help.

### HbbTV applications: the ait module
modules/ait reads the Application Information Table (ETSI TS 102 809) of
the live channel: on the dvb module's `pmt` event it takes the PID of the
first stream of type 0x05 and keeps a section filter for table 0x74 on the
live demux open (the `tuned` event of the live tuner, adapter < 0, or a
PMT without such a stream ends it). Only HbbTV AITs (application type
0x10) count; the sections of one version are gathered
(`modules/ait/aitparse.cpp`): per application the identifier (organisation,
application id), the control code, profile and version (descriptor 0x00),
the names per language (0x01), the HTTP transport protocol's base URL
(0x02, protocol 3; the common loop's for applications without their own),
the initial path (0x15) and the boundaries (0x17). URL = base + path, as in
neutrino's `zapit/scanait.cpp`. Applications that are neither autostart (1)
nor present (2) are left out.

`GET /api/ait` {channelId, name, pid, apps: [{orgId, appId, name, names,
url, control autostart|present, profile, version, visibility, priority,
boundaries}], autostart: URL|null}; event `ait` with the same, when the
applications change and empty after a zap. The interface puts an "HbbTV"
badge in the infobar and lists the applications in its details
(feature `hbbtv`). Checked on the hd51: Das Erste HD (8 apps,
start `http://itv.ard.de/ardstart/index.html`), ZDF HD (10), RTL HD (9),
ProSieben and arte HD (1 each), none on Sky.

### HbbTV applications: evo-browser's second view
RED in live TV starts the channel's start application (else the first one
offered): the interface posts `{action: "open", url, onid, tsid, sid, lang,
red}` to evo-browser's message handler `evoHbbtv` (the DVB triple from the
channel id `<source>-<onid>-<tsid>-<sid>`, hex) and hides itself (the root's
`visibility: hidden`, `hbbtv` in the store). evo-browser opens the
application in a view of its own, made by libwpe-hbbtv of wpe-browser
(`<wpe-hbbtv/hbbtv.h>`, the scripts in `/usr/share/wpe-browser`): the
polyfill's HbbTV/OIPF API, the XHTML type, the keys as HbbTV key events,
`<video>` on the box's player. The view has a web process and network
session of its own (a crashing application leaves the interface alone, no
cookies shared) and a window above the interface's: wpebackend-stb gives
each nxpl window the first free client ID, and with one in use nxpl gives
no surface at all. `red`: the start application shows itself on red only,
evo-browser hands it that key a second after it loaded.

While it is open the keys are the application's; MENU closes it (POWER
too, then on to the interface), volume and mute stay the interface's.
Closed, evo-browser fires `evo-hbbtv` {active: false}; the interface shows
itself again and posts `/api/hbbtv/stop`.

The video: the player module has neutrino's routes of `/api/v1/hbbtv` under
`/api/hbbtv` (`GET` {state idle|playing|paused|ended|error, position,
duration} in ms; `POST /play {url, start}`, `/pause`, `/resume`, `/seek
{position}`, `/stop`, `/window {x, y, width, height, page_width,
page_height}`; 204, nothing playing is not refused): a playback of kind
`hbbtv`, which `/stop` ends alone (the dvb module plays the channel again);
a window of none or (almost) the whole page is the whole screen.

evod's API has no login and the applications come from the internet:
libwpe-hbbtv's content filter keeps the view away from `file:`, localhost,
loopback, private and link-local addresses (checked: `fetch` to
127.0.0.1:8090 and the box's LAN address fail, the internet answers); the
player requests go through evo-browser, not the page. Checked on the hd51 at
1080p50: ZDFinfo's start application with its bar, the ZDF mediathek
(consent, navigation, a programme played on the video plane), MENU back to
live TV. Memory: the application's web process about 55 MB (PSS) on top.

### Weather: the weather module
The current weather for the home screen (`GET /api/weather`: `{location,
temperature, condition}` or null). The place: the module's settings
(neutrino's `weather_location`/`weather_city` taken into them, see "Taken
from neutrino"); without one nothing is fetched. With an API key (the
module's secret; `apiVersion` 3.0 = One Call) OpenWeatherMap, without one
Open-Meteo (no key). Every 20 minutes on its
own thread (5 after a failure). `GET/PUT /api/settings/weather`
(`{city}` looks the coordinates up with Open-Meteo's geocoding, `{}` goes
back to neutrino's place, `{disabled: true}` turns it off). HTTP(S) for
iptv, weather and metadata goes through `lib/fetch` (libcurl, gzip,
size limit, the image's CA bundle).

### CI slots: the ca-ci module
Finds the common interface slots (`/dev/ci0`…) and whether a CAM is in
them, as libstb-hal's `common/ca_ci.cpp` does: reset (`ioctl 0`), a CAM
starts talking (POLLIN); POLLPRI means a module came or went. The driver
does the link and transport layers: a `read()` is one SPDU, each `write()`
one (sent on POLLOUT).

`en50221.cpp` is the EN 50221 stack after libstb-hal's `libdvbci`
(enigma2's), host-tested in `ci_test` with a simulated CAM: session layer,
resource manager (offers resource manager, application information, CA
support, date-time, MMI), application info (the CAM's name, enter_menu),
CA support (ca_info → CAIDs, ca_pmt), date-time (the box's local offset)
and high-level MMI (menus, lists, enquiries, close).

CI+ (`ciplus.cpp`, after libdvbci's content control, on OpenSSL 3;
`ciplus_test` with certificates made there) is offered when `root.pem`,
`customer.pem` and `device.pem` are in `/etc/ssl/certs`: content control
(008C1001), host control (accepted, its requests ignored), the later
application information and the CAM upgrade (offered, refused when opened;
without it a HD+ module takes the box for unfit). An unknown module is
authenticated with the certificates (Diffie-Hellman, about 15 s) and the
pairing kept in `/etc/ci_auth_slot_<n>.bin`, libstb-hal's file; a known
one takes the pairing. Over the secured channel come the keys under which
the module scrambles its stream back to the box; they go with the
service's PIDs to `/dev/ciplus_ca0`, again after each new CA PMT. Drivers
without it (hd61) have a CI+ device per slot, `/dev/ciplus<n>`: one request
with program number, parity, key and IV, no PIDs, as libstb-hal's
descrambler.cpp; with EMI 0 in the usage rules (sent in the clear)
descrambling is stopped there. Not tried on such a box. Without
the certificates a CI+ CAM runs as plain CI or refuses.

Descrambling, live TV only: from the dvb module's `pmt` event, when the
CAM is ready and `mode` (ca-ci.json) allows it — `auto`: the service
carries one of the CAM's CAIDs, `always`: every scrambled service, `off` —
the tuner's transport stream is led through the slot
(`/proc/stb/tsmux/ci<n>_input` = the tuner's letter, `input<tuner>` =
`CI<n>`, as libstb-hal's setSource/setInputSource) and the CAM gets the
CA PMT (`lib/capmt` with `ci`: without the softcam descriptors 0x81–0x86;
ONLY, ok_descrambling). Another service, live TV ending or the CAM going
away puts the input back; inputs left on a CI are reset at start.
Recordings and picture in picture stay with the softcam.

Another box's tuner reaches the slot as `VTUNER<m>`, found by its name in
`/proc/bus/nim_sockets` (the hd51 driver does not let such a frontend be
opened). The inputs are set only while no zap runs: dvb publishes
`zapping` before it takes anything of the running service down, `zap`
when it is done. The hd51 driver oopses when `ci<n>_input` is set to a
vtuner whose service is just going.

The interface takes the slot's `routed` over the softcam's word on the
channel (`lib/store.tsx`): descrambled by the module, and only without a
picture after 10 s a notice.

API: `GET /api/ca/ci` → `[{slot, present, ready, name?, caids?, routed?,
mmi?}]`, `POST /api/ca/ci/{slot}/menu|answer|enquiry|close|reset`,
`GET|PUT /api/settings/ci` {mode}, event `ci` {slots} (also when the CAM
opens a menu by itself). The interface shows a menu over everything
(`components/CiMenu.tsx`; BACK a level up, EXIT closes), a question with
the on-screen keyboard; the web interface in Einstellungen →
Entschlüsselung.

### Updates: the update module
evo updates itself the way neutrino-images ships addons. The buildsystem
target `evo-update` (`package/evo/backend/evo-update.mk`) packs evod, the modules,
the interface, evo-browser, evo-grab, evo.sh and the neutrino plugin
into `<image>-evo.bin` (`u-update-bin`, type A; `temp_inst/inst` +
`ctrl/`) and adds its line to the box model's list
(`update-<boxtype>-<model>.txt`: address, version string
`A<major><minor><YYYYMMDDHHMM>`, md5, description "evo YY.MM.build
[...] Addon"); the package carries `/usr/share/evo/version` with the same
date. evo's version is YY.MM.build — the build counted per month by the
evo package (`local/evo-build` of the buildsystem, from 1 in a new month);
`/usr/share/evo/version` holds "YY.MM.build YYYYMMDDHHMM" (an older one
the date alone), `GET /api/system` shows "evo YY.MM.build" as `version`,
the update module the version of the installed and the offered package
(from the description; else the date). The module
reads the lists of neutrino's `/var/etc/update.urls` and its setting
`lists` (http(s), or a path / `file://` read directly — the image's
libcurl has no file protocol), takes the newest package with "-evo" in its
name and offers it when it is newer than the installed date: a minute
after the start, every 12 hours and on `POST /api/update/check`; event
`update` → the system module puts `update {available, version}` into
`/system`. `POST /api/system/update` (the interface's button) installs it
as neutrino installs a .bin: download, md5, unpack on the root filesystem
(`/.evo-update`), `ctrl/preinstall.sh`, every file renamed over the old
one (a running evod or module cannot be written into), `postinstall.sh`,
then the exit action `restart`. Checked on the hd51 with a package from
`make evo-update` in a local list: found, shown in `/system`, installed,
evo came back with the package's version and all modules.

### HDMI-CEC: the cec module
modules/cec talks to the television over the kernel's CEC framework
(`/dev/cec0`) or, where that is missing (HiSilicon hd6x), the driver's own
`/dev/hdmi_cec` (read/write of address, length, data; ioctl 1 the
addresses, ioctl 0 flushes, POLLPRI a new address; the driver claims the
logical address itself) — both taken from libstb-hal's
libarmbox/hdmi_cec.cpp, the CEC definitions always from its
linux-uapi-cec.h (the toolchains' headers are too old). On /dev/cec0 the box
claims a playback address named "evo". The
event `standby` drives the television (on and to the box's input: Image
View On, Active Source; off unless it shows another source); the
television drives the box through the event `standby-request`, which the
system module carries out (its Standby; Active Source / Set Stream Path /
Routing Change to the box, or its power key, while the box sleeps). A
Request Active Source is answered only while the box is awake and the
source shown (after it announced itself or the television switched to
it): the answer makes the television switch to the box, so it would take
the input from another device. The television's remote keys (User Control Pressed/Released) go into the
remote's input device like the webif's, held keys with auto-repeat, a
missing release after 600 ms. The settings (`/api/settings/cec`: enabled,
tvOn, tvOff, followTv, volume) are the module's own; Picture & sound shows
them while it runs, and the interface sends its volume keys to the
television or AV receiver (`POST /api/cec/volume/{up,down,mute}`) unless
volume is "box". `GET /api/cec` names the device in use. Checked on the
hd51 (/dev/cec0, HDMI to the USB grabber, no CEC television): address
1.0.0.0, logical 4; standby and wakeup send Standby / Image View On +
Active Source; with volume "tv" the box's volume stays. Checked on the
hd60 (/dev/hdmi_cec) with a Samsung television: address 1.0.0.0, logical
4; the television goes off and on with the box and reports its power
state; switched off, it takes the box to standby (followTv). Not checked:
the television's keys (its remote has none to pass on), volume to it.

### The box's picture and sound settings: the stbproc module
modules/stbproc offers the driver's settings in /proc/stb as neutrino and
enigma2 do (enigma2's AVSwitch and VideoEnhancement for the formats):
picture (aspect, policy, policy2, zapmode, the HDMI colorimetry /
colorspace / colordepth / HDR type, deinterlace, preemphasis), sound (ac3,
ac3plus, dts, aac, aac_transcode, the bitstream and PCM delays as ms × 90
in hex, 3D surround and its limiter, autovolumelevel) and the picture
enhancement of vmpeg/0 (pep_*, %08x, brightness and the like shifted by 8,
then pep_apply). Only entries whose file exists are offered; choices come
from `<file>_choices` where the driver has it. At every start the module
writes what neutrino writes at its start (coreapi runVideo / runPsi /
runAudio through libstb-hal's libarmbox): aspect, policy (libarmbox's
table, off by one against the enum: video_43mode 1 writes "panscan"),
zapmode, hdmi_colorimetry, pep brightness / contrast / saturation / hue
(value << 8) and ac3 / dts — evo's own setting, else neutrino's default
(neutrino.conf is not read); these are those entries' defaults. Not
taken over: libstb-hal's hal_api_init (fb/dst_*: the OSD plane, which evo
draws over NXPL), the SCART colorformat (no SCART on these boxes), the
volume (lib/decoder). Every other entry the user never changed is not
written: its value is what the box has now, and a change keeps the value
it replaced as its default. What the user changed is written again at
every start (stbproc.json: values, defaults); `null` or `{ "reset": true }`
writes the defaults back. Picture & sound shows the entries in a submenu ("Erweitert",
a dialog) while the module runs and
then hides the system module's aspect / aspectMode / audioDigital, which
nothing writes to the driver.

### Web interface and API access: the webif module
`http://<box>/` (port 80) is the web interface: `ui/src/webif`, a page of
its own in the interface's bundle (`build/webif/`), for a PC or phone —
remote with the screen (module webif: `POST /api/webif/key` writes the key
into the remote's input device, so evo-browser takes it like a real press;
`GET /api/webif/screenshot` is evo-grab's PNG), channels with EPG (zap,
record; TV, Radio or the provider lists), the programme guide (a grid of a
list's channels, 4 hours, starting with the list of the channel on air:
the first own list with it, else its provider's, else all), timers,
recordings, the box (status, tuners, a message to the TV, power), access
(tokens, password), the settings (`webif/Settings.tsx`, `webif/settings/`:
the TV interface's sections as forms, shown as the modules offer them —
reception with tuner setup, scan and IPTV playlists, channel lists,
programme guide, film & series info, decryption, picture & sound with the
box's /proc/stb settings and CEC, colour scheme, system with network,
updates and power, info with the modules) and the API help (every route from
`GET /api/routes`, described in `webif/apidoc.ts` — keep that in step
with the routes).

evod runs two HTTP servers (core/http.cpp, core/main.cpp):

- **8090** — the interface's: everything. From the box itself (loopback:
  evo-browser) free, from the network only with an API token:
  `Authorization: Bearer <token>`, `?token=` (event streams, images), or
  the cookie a valid `?token=` sets (`http://box:8090/?token=...` in a
  browser). Tokens are named, made in the web interface (shown once) and
  revoked there; no token, no access from the network. A token made with
  `routes` (`"METHOD /api/path"` patterns, as tuner sharing's) may make
  those calls only. `--listen
  127.0.0.1` keeps 8090 to the box.
- **80** — the web interface's: only `/webif/`, `/fonts/` and the API
  routes in `WEBIF_ROUTES` (main.cpp; what the page calls). GET is free;
  POST/PUT/DELETE need the login (`POST /api/login {user, password}` →
  session cookie, HttpOnly, SameSite=Strict; sessions in memory; default
  root / evo, changed with `PUT /api/login`). POST/PUT only with
  `Content-Type: application/json`: a page elsewhere cannot send that
  without a CORS preflight, which evod does not answer — no cross-site
  writes with the user's cookie. The phone key: Settings → System →
  "Handy als Fernbedienung" (and TEXT in the menu) shows a QR code of
  `http://<box>/webif/?remote=<key>` (`GET /api/phone-remote`, port 8090
  only); port 80 turns `?remote=` into the cookie `evo_remote` (a year,
  HttpOnly, SameSite=Strict) and sends the phone on to `/webif/#phone`,
  the remote alone over the whole screen (webif `PhoneRemote`);
  with it `POST /api/webif/key` needs no login, nothing else does ("Neuer
  Code", `POST /api/phone-remote/renew`, locks out every phone with the
  old key). The QR code is drawn by the interface (`ui/src/lib/qr.ts`,
  byte mode, level M, versions 1–10). Started only when the module webif runs;
  a taken port (neutrino's nhttpd) leaves it out. `--webif-port 0` turns it
  off.

Tokens, login and the phone key live in `/var/tuxbox/evo/api.secret.json` (mode 600; the
password as text, like the other secrets there). Checked on the hd51:
8090 without a token 401, with one 200, revoked 401; port 80 reads without
login, a key press without it 401, after the login 204; a POST with
`text/plain` 415; `/api/system/update` on port 80 403.

### Front display: the frontpanel module
modules/frontpanel drives the hd51's display as neutrino's
simple_display.cpp does: text on `/dev/dbox/oled0`, brightness 0–15 as `255/15 × n` in
`/proc/stb/lcd/oled_brightness`, symbols in `/proc/stb/lcd/symbol_*`. It
shows the channel name (or number, or the clock: `mode`), the volume for 3 s
and the clock in standby, and sets the TV, mute and scrambled symbols, from
the events `zap`, `volume`, `standby`. Without a display it does not start.

A name longer than the 16 characters of the hd51 runs to its end and back, a
character every 250 ms, a second's rest at both ends (`line.h`). The module
writes the part to be seen: the driver runs a text in one direction only, its
`scroll_repeats` is 0 meanwhile and put back on stop. hd60, hd61, h7,
bre2ze4k, osmini4k and osmio4k have four digits: the channel number, the
volume, the clock. The interface says when the clock takes the channel's place
(`ui/src/lib/frontClock.ts`: live TV without a menu, list or dialog, and no key,
zap or change of the volume for 5 s) and when the channel comes back (the next key): `POST /api/frontpanel/show`. evod
sees no keys itself, the browser grabs the input devices. A long name is shown
to its end before the clock comes; a zap or the volume ends the clock without
being told.

A colour display (`/proc/stb/lcd/xres`, `yres`,
`bpp` = 32, numbers in hex: Vu+ 4K) takes whole BGRA frames after the ioctl
LCD_MODE_BIN; lcd.cpp draws them with FreeType and libpng, only when
something shown changed. The display of the AXAS E4HD 4K Ultra and the Protek
4K (220x176) is a framebuffer, `/dev/fb1`: size and pixel format come from the
driver, the picture is written through mmap. Two layouts, both scaled: 800x480
(Ultimo 4K; Solo 4K, Duo 4K, Duo 4K SE 480x320; Uno 4K SE 400x240) and, below
320 pixels in width, 220x176. The Uno 4K and the Zero 4K have only an LED,
though an `oled0` that drops what is written: the module does not start there.
`GET /api/frontpanel/image` gives the frame as a PNG. On stop it leaves the
clock. Checked on the hd51 (channel name after a zap, volume) and the Ultimo
4K; the other sizes as drawn pictures, not on such a box.

## Layout of this repository

```
backend/   evod (C++17, plain Makefile for the buildsystem)
  core/           module API (module.h), module host, routes, events, settings
  modules/<name>/ one directory per feature module (module.mk + sources):
                  ca-ci, ca-softcam, channels, dvb, epg, frontpanel, iptv,
                  listupdate, media, metadata, multiboot, network, pip, player, recordings, system,
                  storage, update, waiputv, weather
  lib/            code modules share: demux, decoders, PSI (PAT/PMT), EIT, SDT,
                  CA PMT, HTTP(S) GET (fetch), media and moving files (storage)
  test/           host tests (make test)
browser/   evo-browser on WPE WebKit (C; package/evo/browser)
grab/      evo-grab, PNG screenshots of the box (C + zlib; package/evo/grab)
ui/        React + TypeScript app (esbuild)
  src/api/        client.ts (real HTTP), mock.ts (MOCK DATA), types.ts
  src/nav/        focus engine and key handling
  src/components/ reusable UI parts (Card, Button, ProgressBar, …)
  src/screens/    Home, LiveTV, EPG, Recordings, Favorites, IPTVManager, Settings
  src/screens/settings/  one file per Settings section (Reception + TunerSettings,
                  Channels, Epg, Metadata, Decryption, PictureSound, System, Info)
  src/styles/     design tokens, base styles
docs/      this file, DESIGN.md, API.md
dist/      evo.sh (run by start-app), evo.lua/.cfg (neutrino plugin "Zu evo wechseln")
```

## Milestones

1. **Interface complete against the mock adapter** — every screen, focus
   navigation, all states (loading, empty, error).
2. **evod live TV** — channel import, DVB-S/S2 tuning (DiSEqC 1.0, universal
   LNB), zap, now/next from EIT, video window, volume, SSE events.
3. **CA** — softcam client (DVBAPI v3, CA PMT, ECM info), softcam
   management; CI modules.
4. **evo-browser + packages** — own kiosk browser (Qt WebEngine first,
   replacing the HbbTV browser used for the first interface tests; WPE
   WebKit since December 2026), buildsystem packages,
   start script; evo boots on the hd51.
5. **IPTV** — M3U/M3U8 playlists (tvg-id, tvg-name, tvg-logo, group-title),
   playback via libeplayer3, XMLTV EPG.
6. **EPG store, timers, recordings** — including the TMDB/TheTVDB lookup
   and image cache.
7. **Scan and tuner setup** — DVB-S/S2 (DiSEqC 1.1/1.2, unicable), DVB-C,
   DVB-T/T2.
8. Standby, network and update settings.
