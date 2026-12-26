# Channel lists from the internet: the listupdate module

- Ready-made channel lists per satellite by horsti58
  (github.com/horsti58/lua-data, the source of neutrino's plugin Settings
  Updater), without a scan.
- Settings → Empfang → Senderlisten aus dem Internet, on the TV and in the
  web interface: choose the satellites, then load. Before the first choice
  the satellites evo already has channels of are chosen.
- The lists are **added** to evo's (new channels and provider lists, changed
  names and transponders, channel numbers kept) or **replace** the channels
  of the chosen satellites. Favourites and the user's own lists stay with
  their channels in both cases.
- Shows the date of the lists, what is loaded, and per satellite when there
  is a newer list. Nothing is loaded without being asked for.
- All chosen lists are loaded or none; a failed download changes nothing.
- Settings in `listupdate.json`.
