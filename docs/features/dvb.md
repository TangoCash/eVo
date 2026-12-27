# Tuners, zap and scan: the dvb module

## Tuners

- Every frontend of every adapter (built-in tuners, USB sticks, further
  cards), DVB-S/S2, DVB-C, DVB-T/T2.
- Satellite equipment: universal and other LNBs, DiSEqC 1.0/1.1/1.2,
  USALS, tone burst, Unicable (EN 50494), JESS (EN 50607), positioners.
- Unicable/JESS with several boxes on one cable: telegrams
  sent at the same moment are lost. A zap or recording without signal
  sends its telegram again after pauses of random length, and so does a
  zap that finds the tuner still on the old transponder.
- FBC tuner sets: roots and links, links in mode auto, loop or twin.
- Tuner settings taken from neutrino's `frontend.conf` when evo has none,
  and again on the import (overwrite or merge). Changed settings apply at
  once: a tuner in use tunes its transponder again with them.
- Settings → Empfang lists the tuners with their state (free, live TV,
  recording, picture in picture, EPG, scan, lent to another box) and
  signal; OK opens the tuner setup.

## Zap

- A zap tunes a tuner, reads PAT and PMT and starts the decoders; the
  infobar shows the tuner and the signal.
- Tuner choice: the live tuner first, then free ones, then one the EPG
  reads with or another box borrowed; a recording on the same transponder
  is shared without a retune. Picture in picture gives its tuner up.
  Tuners of other boxes come last (see [tuner sharing](tunershare.md)).
- IPTV channels need no tuner: the stream plays through the player module.
- The last channel and list are kept; after a playback live TV comes back.

## Lending tuners

Tuners live TV does not use are lent to recordings, picture in picture,
the EPG's background reading and other boxes; live TV and recordings take
them back by priority.

## Channel scan

Empfang → Sendersuchlauf, on one tuner (taken from live TV or the EPG if
needed):

- **Satellite**: the transponders of `satellites.xml` (evo's own, fetched
  with every build, else neutrino's) for the chosen satellites, plus those
  the NIT names.
- **Cable**: a network of `cables.xml` (as `satellites.xml` evo's own, else
  neutrino's) or the whole band.
- **Terrestrial**: a region of `terrestrial.xml` (likewise) or the whole band; DVB-T2
  then DVB-T; antenna power.
- Options: network search, free channels only, remove channels not found
  again. New channels are added, known ones brought up to date with their
  numbers kept, provider lists named as neutrino names them.
