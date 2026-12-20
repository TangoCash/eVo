# HbbTV: the ait module and evo-browser

- Reads the HbbTV applications of the live channel (AIT): names, start
  address, autostart or present.
- The infobar shows an HbbTV badge and lists the applications in its
  details.
- RED starts the channel's start application in a view of its own over
  the interface; its videos play on the video plane. MENU closes it and
  live TV comes back; volume and mute stay the box's.
- The application's view has its own web process and no access to the
  box's API or the home network.
- Applications keep their cookies, local storage and IndexedDB in
  `/var/tuxbox/evo/hbbtv` (logins stay across starts); the interface's
  session stays separate and keeps nothing.
