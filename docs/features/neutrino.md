# Living beside neutrino

- evo is installed beside neutrino; `/var/etc/.evo` decides which one
  runs. `start_evo` starts evod and evo-browser and restarts them when one
  ends.
- In neutrino the plugin "Zu evo wechseln" (service menu) switches to evo;
  in evo Settings → System → "Zu Neutrino wechseln" switches back.
- Taken over from neutrino when evo has none, and again on Empfang →
  "Von Neutrino übernehmen" (merge or overwrite): channel lists and
  favourites, tuner settings, recording directory, weather place and key,
  TMDB key, logo directory.
- Recordings work both ways (neutrino's `.xml` beside each recording).
- Everything of evo's own lives in `/var/tuxbox/evo/`.
