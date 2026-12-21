# Tuner sharing: the tunershare module

evo boxes in the home network lend each other their tuners.

- **Finding each other**: every box announces itself every 5 s by UDP
  broadcast (port 8095) with its name, model, evo version and the tuners it
  offers. A box that stays silent for 15 s is gone, and its tuners with it.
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
- **How it plays**: the other box tunes and sends the TS of the PIDs this
  box filters over TCP (port 8096); it enters a virtual frontend of the
  driver (`/dev/misc/vtunerN`), so decoders, recordings, picture in
  picture and the softcam treat it like an own tuner. The infobar names
  the box.
- **Settings**: share tuners on/off, which tuners, use other boxes'
  tuners on/off, the name in the network; per paired box: use it or not,
  unpair; boxes that use this one: revoke access.
- A box without virtual tuners in its driver lends its tuners but does
  not use others'.
- **Versions**: the heartbeat carries the protocol's version. A box with
  another one is listed with which box needs an update (this one or the
  other) and is neither used nor paired.
