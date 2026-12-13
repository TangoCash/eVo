# evod modules

evod is a small core plus modules. Every feature of the receiver is a
module: installing it adds the feature, removing it (or switching it off)
takes the feature away, and the interface follows on its own.

## The core

`backend/core/` — always there, no feature of its own:

- HTTP/SSE server on 127.0.0.1:8090, route table (`/api/...`)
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
- Buildsystem: `package/evo/evo.mk` builds the core and the modules selected
  in menuconfig (one option per module, with its library dependencies).

## Modules and features

| Module | depends | uses | Features | Libraries |
|---|---|---|---|---|
| `player` | – | – | `player`, `playback` | libeplayer3 (from libstb-hal's tree; FFmpeg, libcurl, OpenSSL) |
| `logos` | – | – | `channel-logos` | – (neutrino's logo directories, read where they are) |
| `channels` | – | logos | `channel-lists`, `favorites` | pugixml (reads neutrino's zapit XML; evo's lists are JSON — never sqlite) |
| `dvb` | player, channels | epg | `live-tv`, `tuners`, `scan`, `sat`, `cable`, `terrestrial`, `unicable`, `positioner`, `fbc` | libdvbsi++ |
| `iptv` | player, channels | dvb | `iptv` | libcurl |
| `epg` | – | channels (dvb: tuners) | `epg`, `xmltv` | own cache file; XMLTV later: libcurl, zlib |
| `ca-softcam` | dvb | – | `softcam` | – (CA PMT over /tmp/camd.socket, DVBAPI v3; /tmp/ecm.info) |
| `ca-ci` | dvb | – | `ci` | – (slot detection only; EN 50221 stack not yet) |
| `frontpanel` | – | – | `frontpanel` | – (/dev/dbox/oled0, /proc/stb/lcd) |
| `system` | – | – | `system` | – (standby, power actions, TDT time, /system, /settings/system) |
| `recordings` | player, channels | dvb, epg | `recordings`, `timers` | pugixml (neutrino's .xml) |
| `media` | player | – | `media` | – (/proc/mounts) |
| `pip` | dvb, channels | ca-softcam | `pip` | – (second video decoder, /proc/stb/vmpeg/1) |
| `metadata` | – | epg, recordings, media | `tmdb`, `tvdb` | libcurl, jsoncpp (cache as JSON files) |
| `weather` | – | – | `weather` | libcurl (OpenWeatherMap / Open-Meteo) |
| `network` | – | – | `network` | – (ifupdown files) |
| `update` | – | system | `update` | libcurl (neutrino's update lists, evo-update .bin) |

`dvb` exists today with
- the satellite equipment control (`sec.cpp`: DiSEqC 1.0/1.1/1.2, USALS,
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
  `twin` (single cable on a root's input with its own user band).

The others follow with their milestones. `make test` runs `core_test`,
`sec_test`, `fbc_test` and `devices_test` on the host.

## What the interface does with it

`GET /api/modules` → `{"modules": [...], "features": [...]}`; the interface
asks once at start and again on the `modules` event:

| Feature missing | Interface |
|---|---|
| `live-tv` and `iptv` | no TV picture, Home starts on the media/recordings tiles |
| `iptv` | no IPTV tile, no IPTV row in Settings → Empfang |
| `epg` | no TV-Programm tile, no programme in banner/lists, section hidden |
| `recordings` / `timers` | no Aufnahmen tile/tab, no record buttons and keys |
| `media` | no Mediathek tile/tab |
| `pip` | PIP keys say "nicht verfügbar", no "Bild im Bild" group in Bild & Ton |
| `tmdb` and `tvdb` | no artwork, section "Film- & Serieninfos" hidden |
| `softcam` and `ci` | section "Entschlüsselung" hidden |
| `tuners` | no tuner rows (`scan`: no scan row); with `iptv` also missing, "Empfang" is hidden |
| `channel-lists` | section "Senderverwaltung" hidden |
| `player` | section "Bild & Ton" hidden |
| `network` / `update` | no network / update rows in System |
| `weather` | no weather on Home |

Settings → Info → Module lists every module with its state and reason and
switches them on and off.
