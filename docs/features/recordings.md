# Recordings and timers: the recordings module

- **Recordings** of DVB channels (all streams of the programme, scrambled
  ones descrambled by the softcam) and of IPTV channels (remuxed, a lost
  stream reopened). REC records to the end of the programme plus 10
  minutes.
- Files `<channel>_<title>_<date>.ts` with a `.json` and neutrino's
  `.xml`, so neutrino shows them too; neutrino's recordings appear in
  evo's list.
- Recording directory taken from neutrino, else `/media/hdd/movie`.
- **Playback** with resume, playback bar, audio tracks; played to the end
  counts as seen. Film and series info for recordings.
- **Timers**: record or zap, once, daily, weekdays, weekly; from the guide
  or by hand; missed ones are marked.
- **Timeshift**: PLAY/PAUSE on live TV stops the picture and records into
  a buffer; PLAY goes on delayed, the seek keys move within it, the bar
  says how far behind live. Ends with STOP, BACK or a zap; REC records the
  buffered channel.
- Shares tuners with live TV and picture in picture.
