# Web interface and API: the webif module

## Web interface

`http://<box>/` on a PC or phone:

- **Remote** with the screen (screenshot), keys sent as from the real
  remote.
- **Channels** with EPG: zap, record; TV, radio, provider lists.
- **Guide**: a grid of four hours for a list's channels.
- **Timers** and **recordings**.
- **Box**: status, tuners, a message to the TV, standby, power.
- **Access**: API tokens, the login password.
- **Settings**: the TV interface's sections as forms (reception, tuner
  sharing, channel lists, guide, film & series info, decryption, picture &
  sound, colour scheme, system, info).
- **API help**: every route with its parameters.

Reading needs no login, every change does (default root / evo).

## Phone remote

Settings → System → "Handy als Fernbedienung" (or TEXT in the menu) shows
a QR code; the phone opens the remote alone and may press keys without a
login. "Neuer Code" locks out every phone with the old code.

## API

- Port 8090: the whole API (`/api/...`, events as Server-Sent Events);
  from the network only with an API token (`Authorization: Bearer`,
  `?token=`).
- Port 80: the web interface's routes only.
- Tokens are named, shown once and revoked in the web interface.
