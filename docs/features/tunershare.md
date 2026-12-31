# Tuner sharing: the tunershare module

evo boxes in the home network lend each other their tuners.

- **Finding each other**: every box announces itself every 5 s by UDP
  broadcast (port 8095) with its name, model, evo version and the tuners it
  offers. A box that stays silent for 15 s is gone, and its tuners with it.
  It stays listed as offline for three days, then an unpaired box leaves
  the list (also at a restart); paired ones stay until they are unpaired.
  Only boxes in the local network (private addresses) count.
- **Pairing, once**: choose a box under Settings → Tuner-Sharing (or in
  the web interface); it shows a six-digit PIN on its TV for two minutes
  (until it is entered), which is entered on this box; three wrong PINs
  discard the request. The other box then hands out an API token ("Tuner-Sharing:
  <name>" in its token list) that stays valid until the pairing is
  undone. That token may lease and free tuners, nothing else: every other
  call with it is refused (403).
- **Own tuners first**: another box's tuner is only used for live TV, a
  recording or picture in picture when none of this box receives the
  channel or all are busy; a recording takes it before it would take
  live TV's or picture in picture's tuner away. It is freed on the other
  box as soon as it is not needed here. When the other box needs its tuner itself, it takes it
  back.
- **When the other box takes it back** (or goes away): live TV moves to
  another free tuner, else it shows "no tuner" and tries again by itself
  every 5 s once a tuner receives the channel. A recording moves to another
  tuner and goes on in the same file (a few seconds are missing); with no
  tuner free it ends as failed. The TV says which of the two happened.
- **Changing channels** on another box's tuner: when that box has not yet
  seen the old stream end and calls the tuner taken, it is asked again for
  up to two seconds.
- **How it plays**: the other box tunes and sends the TS of the PIDs this
  box filters over TCP (port 8096); it enters a virtual frontend of the
  driver (`/dev/misc/vtunerN`), so decoders, recordings, picture in
  picture and the softcam treat it like an own tuner. The infobar names
  the box. For a CI module on such a tuner the ECMs of its CA systems, the
  CAT and the EMMs are asked for too. Small writes are filled up with null
  packets: the HiSilicon driver (hd60) holds back the first packets until
  about eight are there.
  A virtual tuner some program has open is never opened again: the hd51
  driver allows it, and closing both is a kernel oops.
- **Settings**: the boxes are listed as "name", those with neutrino as
  "name (neutrino)" (in neutrino's menu the evo ones are marked);
  share tuners on/off, which tuners, use other boxes'
  tuners on/off, the name in the network; per paired box: use it or not,
  unpair, revoke its access to this box's tuners. A pairing has a direction,
  the arrow is the way the tuners go: "paired <-" is a box this one may
  borrow from, "paired ->" one that may borrow here, "paired <->" both; the
  tuners lent at the moment have a list of their own. Name, address and system of a paired box follow its
  announcements and stay while it is off.
- **One box, two entries**: evo and neutrino on the same box have an id
  each, as has a box after a reset; each is paired on its own. The one that
  is not running shows "now runs evo" (or neutrino, or a new ID) while the
  other is heard at its address (`running` in the API). An entry
  that is never in the network any more can be revoked.
- A box without virtual tuners in its driver lends its tuners but does
  not use others'.
- **Versions**: boxes of different versions work together as long as
  their protocol versions overlap (see below); new abilities are used
  between two boxes only when both have them. Only a box with no common
  version is listed with which box needs an update (this one or the
  other), neither used nor paired.

## Protocol

Every implementation (evo, neutrino) follows this; it is the reference.
JSON is compact UTF-8; lines end with `\n`. A reader ignores fields it
does not know and takes defaults for missing ones.

### Versions and features

- `v`: the version a box speaks best, `vmin`: the oldest it still speaks
  (a heartbeat without `vmin` counts as `vmin = v`). Two boxes A, B talk
  in `min(vA, vB)` when it is at least `max(vminA, vminB)`; otherwise they
  are not compatible: the one whose `v` is below the other's `vmin` needs
  an update.
- `features`: names of abilities beyond the base. One is used between two
  boxes only when both list it; without it both stay on the base.
- Additions never raise `v`: new optional fields, new features, new
  commands (an unknown command is answered with `ERR`, so a sender can
  fall back). `v` goes up only for a change older boxes cannot follow (a
  field's meaning, the TS or PIDS framing, the transport); `vmin` goes up
  when the code for an old version is dropped.
- Now: `v` 1, `vmin` 1, no features.

### Heartbeat (UDP 8095, every 5 s)

Broadcast to 255.255.255.255 and each interface's broadcast address; only
packets from private IPv4 addresses count, the address is the packet's
source. A box silent for 15 s is gone.

```json
{"evo":"tunershare","v":1,"vmin":1,"features":[],"system":"evo","id":"<16 hex>","name":"hd51",
 "model":"hd51","version":"26.12.91","api":8090,"stream":8096,"share":true,
 "tuners":[{"tuner":1,"name":"Tuner B · DVB-S2","types":["DVB-S2"],"satellites":[192,130],"free":true}]}
```

`system`: the receiver software, `"evo"` or `"neutrino"` (optional; a
reader without it takes neutrino when `version` starts with "neutrino",
else evo). `id` stays the same for a box; `api` is the port of the lease call,
`stream` the TCP port below; `tuners` lists only offered tuners (empty
when `share` is false); `free`: not in use by the box itself.

### Pairing (TCP `stream` port)

One line each way:

- `PAIR {"id","name"}` → `OK`; the box shows a six-digit PIN on its TV
  for 2 minutes.
- `PIN {"id","name","pin"}` → `OK {"token","name"}` (three wrong PINs
  discard the request).
- Errors: `ERR {"error","message"}` (e.g. `share-off`, `busy`,
  `no-request`, `wrong-pin`).

The token may only call the lease below (evo: a token limited to
`POST /api/tunershare/lease`, `DELETE /api/tunershare/lease/*`).

### Lease (HTTP on the `api` port)

`POST /api/tunershare/lease` with `Authorization: Bearer <token>`:

```json
{"from":"<own id>","name":"hd60","v":1,"tuner":1,"channel":"<channel id, optional>",
 "tp":{"delivery":"S2","position":192,"frequency":11953000,"symbolRate":27500000,
       "polarization":"H","modulation":-1,"fec":-1,"inversion":2,"bandwidth":0,"onid":1,"tsid":1011}}
```

`v`: the common version (missing: 1; outside the box's range: 409
`incompatible`). `delivery` S, S2, C, T, T2; `position` tenths of a
degree east; `frequency` kHz; `polarization` H, V, L, R. The box takes
`tuner` if it can, else another offered one, tunes, and answers `201
{"lease","key","tuner","stream"}`; 401 bad token, 403 sharing off or not
paired, 409 no tuner free or no lock. An unclaimed lease ends after 10 s.

### Stream (TCP `stream` port)

`STREAM {"lease","key"}` → `OK`, then the box sends whole 188-byte TS
packets of the PIDs asked for. The client sends `PIDS <pid> <pid> …` lines
(decimal, up to 64) whenever its filters change; `PIDS` alone stops the
data. Closing the connection ends the lease; the lending box closes it
when it takes its tuner back.
