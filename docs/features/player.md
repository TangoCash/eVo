# Decoders and playback: the player module

- Live TV on the box's video and audio decoders (Linux DVB API).
- Recordings, files and streams through libeplayer3 (neutrino's player):
  resume, seek, pause, audio tracks.
- Any URL can be played (`POST /api/playback/play`).
- The HDMI input of the Vu+ Duo 4K, Duo 4K SE, Uno 4K SE and Ultimo 4K as the
  picture: hold TV (or AV, where the remote sends it to the box), or yellow
  (reception); the same or BACK ends it.
- Volume and mute. AC3, E-AC3 or DTS passed through undecoded goes out at
  full level (its volume is the TV's or AV receiver's); with passthrough on
  and the volume keys sent there by HDMI-CEC, all sound does.
- Files and recordings start with the AC3 track of their language when
  "AC3 bevorzugen" is on.
- The video window for the home preview.
- On HiSilicon boxes software-decoded audio (FLAC, Vorbis, Opus, WAV) goes
  out through ALSA.
- Spectrum: while sound without video plays (files, radio streams) the
  interface shows 32 bands of what is heard.
- The media of HbbTV applications play on the video plane (`/api/hbbtv`).
