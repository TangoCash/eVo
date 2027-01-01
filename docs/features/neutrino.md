# Living beside neutrino

- An image made with `make evo image` has evo alone, nothing of the below;
  one made with `make neutrino evo-dual image` has both, and
  `make evo-update` adds evo to a neutrino image.
- There evo is installed beside neutrino; `/var/etc/.start-app` decides which
  one runs (`evo`; without the file neutrino; `/var/etc/.evo` in images
  from before start-app). `evo.sh` starts evod and evo-browser and restarts them when one
  ends.
- In neutrino the plugin "Zu evo wechseln" (service menu) switches to evo;
  in evo Settings → System → "Zu Neutrino wechseln" switches back.
- Taken over from neutrino when evo has none, and again on Empfang →
  "Von Neutrino übernehmen" (merge or overwrite): channel lists and
  favourites, tuner settings, recording directory, weather place and key,
  TMDB key, logo directory.
- Recordings work both ways (neutrino's `.xml` beside each recording).
- Everything of evo's own lives in `/var/tuxbox/evo/`.
