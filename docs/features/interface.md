# The TV interface

A web application (React, TypeScript) that evo-browser shows full screen
over the video plane. It talks to evod only through the API, so it can be
restarted without touching live TV or a recording.

## Screens

- **Home**: live preview, what runs now, tiles for Live-TV, IPTV,
  TV-Programm, Aufnahmen, Mediathek, Favoriten, Einstellungen (only those
  the modules offer) and Ein/Aus (standby, restarts, multiboot,
  switch to neutrino, off), favourites, weather.
- **Live TV**: the picture, with overlays that come and go: infobar,
  channel list, playback bar, quick menu, spectrum.
- **Channel list**: lists on the left, channels in the middle, the
  highlighted channel's programme on the right; favourites group and
  provider group (yellow); opens where it was left.
- **Programme guide**: channels down, time across, details, search.
- **Recordings**: recordings, timers and the media library.
- **Favourites**: a grid with what runs now; add, remove, move.
- **IPTV**: playlists and their channels.
- **Settings**: Empfang, Tuner-Sharing, waipu.tv, Senderverwaltung, TV-Programm,
  Film- & Serieninfos, Entschlüsselung, Bild & Ton, Darstellung, System,
  Info.

## Keys in live TV

| Key | Action |
|---|---|
| OK / LEFT | channel list |
| CH± / UP / DOWN | zap |
| 0–9 | zap by number |
| INFO | infobar; again: details; a third time: film/series info |
| BACK | previous channel |
| FAV (HD51: CONTEXT) / RADIO / TV | favourites / radio list / IPTV list |
| red | HbbTV application of the channel |
| green / AUDIO | audio track |
| yellow | source (satellite, cable, terrestrial, IPTV) |
| blue | quick menu (guide, recordings, media, IPTV, favourites, settings) |
| REC | record to the end of the programme |
| PLAY/PAUSE | timeshift |
| PIP (⏮) / PIP swap (⏭) | picture in picture on/off / swap |
| list key (≡ R, LIST, PVR) | recordings |
| clock key (TIMER) | timers |
| picture format (V.FORMAT, VMODE) | how 4:3 programmes fill the screen, the driver's next choice |
| SLEEP | sleep timer |
| POWER | standby (asks first) |
| HELP | help for the place |
| EXIT held | straight back to TV |

While a recording, file or stream plays: LEFT/RIGHT −15/+30 s, UP/DOWN and
CH± ±5 min, ⏪/⏩ ∓2 min, PLAY/PAUSE, STOP or BACK ends it; the track
keys go back to the beginning (KEY_PREVIOUSSONG) and on to the next file of
the folder or the next recording of the list (KEY_NEXTSONG).

## Guide keys

LEFT/RIGHT programme, UP/DOWN channel, CH± page, OK details or watch, red
record, green remind, yellow next day, blue search.

## Language

German or English (Settings → System → Sprache), switched at once; dates
and times follow the language. The help texts come in the same language.

## Remote

evo-browser hands every key on raw; the interface maps them in one table
(`ui/src/nav/remote.ts`). Focus moves spatially and is always drawn. On a
PC the keyboard works too (arrows, Enter, Backspace, Esc, M, G, I, T, R, F,
H, F1–F4, PageUp/PageDown).
