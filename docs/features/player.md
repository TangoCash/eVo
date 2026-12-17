# Decoders and playback: the player module

- Live TV on the box's video and audio decoders (Linux DVB API).
- Recordings, files and streams through libeplayer3 (neutrino's player):
  resume, seek, pause, audio tracks.
- Any URL can be played (`POST /api/playback/play`).
- Volume and mute; the video window for the home preview.
- On HiSilicon boxes software-decoded audio (FLAC, Vorbis, Opus, WAV) goes
  out through ALSA.
- Spectrum: while sound without video plays (files, radio streams) the
  interface shows 32 bands of what is heard.
- The media of HbbTV applications play on the video plane (`/api/hbbtv`).
