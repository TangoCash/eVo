# evo

[Deutsch](#deutsch) · [English](#english)

## Deutsch

evo ist eine Receiver-Software für Linux-Set-Top-Boxen (AX/Mut@nt HD51,
HiSilicon hd6x und weitere Boxen von ni-buildsystem). Sie läuft anstelle von
neutrino: Der Dienst `evod` steuert Tuner, Demux und Decoder, die
TV-Oberfläche ist eine Web-Anwendung, die `evo-browser` im Vollbild zeigt.
Jede Funktion ist ein Modul; die Oberfläche zeigt, was die installierten
Module anbieten.

### Funktionen

**Fernsehen**
- DVB-S/S2, DVB-C, DVB-T/T2; DiSEqC 1.0/1.1/1.2, USALS, Unicable, JESS, FBC-Tuner
- Sendersuchlauf (satellites.xml, NIT, Kabelnetze, terrestrische Regionen)
- fertige Senderlisten je Satellit aus dem Internet, ohne Suchlauf
- Sender bleiben von selbst aktuell: Namen, neue und umgezogene Sender
- TV-, Radio- und IPTV-Listen; Favoriten, eigene und Anbieterlisten
- Infoleiste mit jetzt/danach, Details und Film-/Serieninfos
- Bild im Bild, Timeshift, Sleep-Timer, Standby
- HDMI-Eingang (Vu+ Duo 4K, Duo 4K SE, Uno 4K SE, Ultimo 4K) mit langem Druck auf TV
- Tuner-Sharing: Tuner anderer evo-Boxen im Heimnetz nutzen

**TV-Programm**
- EPG aus dem Sendesignal (alle Transponder im Hintergrund) und XMLTV
- Programmübersicht, Suche, Timer aus dem Programm

**Aufnahmen und Medien**
- DVB- und IPTV-Aufnahmen, Timer (einmal, täglich, werktags, wöchentlich)
- neutrinos Aufnahmen in der Liste, Fortsetzen, Wiedergabeleiste
- Mediendateien auf den Laufwerken der Box, Spektrum bei Audio

**IPTV**
- M3U/M3U8-Playlists mit Logos, Gruppen und Stream-Headern, XMLTV
- waipu.tv: Sender und TV-Programm des eigenen Kontos, Anmeldung per QR-Code

**Entschlüsselung**
- Softcams über DVBAPI (OSCam u. a.), CSA-ALT über dmxcsa
- CI-Schächte mit CAM-Menüs, auch CI+ (HD+)

**Oberfläche**
- Fernbedienung und Tastatur, Hilfe an jeder Stelle (HELP)
- Deutsch und Englisch, sieben Farbschemata, Schriftgrößen
- HbbTV-Anwendungen auf ROT, Logins bleiben gespeichert, das TV-Bild im Fenster der Startseite
- Film- und Serieninfos von TMDB und TheTVDB, Senderlogos, Wetter

**Box**
- Bildformat bis 2160p, automatische Bildrate, Bild- und Toneinstellungen
- HDMI-CEC, Frontdisplay, Netzwerk, Updates
- TV-Programm, Logos und Filminfos auf Wunsch gemeinsam auf Festplatte oder USB
- Multiboot: anderes Image starten, Boxmode 1/12; Kachel »Ein/Aus« mit Standby, Neustart, Wechsel zu neutrino und Ausschalten
- übernimmt Sender und Einstellungen von neutrino, Wechsel zurück zu neutrino

**Weboberfläche**
- Fernbedienung mit Bildschirmfoto, Sender, Programm, Timer, Aufnahmen, Einstellungen
- Handy als Fernbedienung per QR-Code, API-Tokens, API-Hilfe

### Dokumentation

Die Einzelheiten stehen (auf Englisch) unter
[docs/features/](docs/features/README.md); dazu
[docs/MODULES.md](docs/MODULES.md) (Modulsystem) und
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) (Aufbau).

### Bauen

Aus ni-buildsystem: `make evo` (evod, Module, Oberfläche), `make evo-browser`,
`make evo-update` (Update-Paket, bringt evo in ein neutrino-Image),
`make evo image` (Image nur mit evo), `make neutrino evo-dual image` (beide). Die Oberfläche allein: `npm run build` in
`ui/`; mit den Mock-Daten läuft sie in jedem Browser.

## English

evo is a receiver software for Linux set-top boxes (AX/Mut@nt HD51,
HiSilicon hd6x and others built by ni-buildsystem). It runs instead of
neutrino: the daemon `evod` drives tuners, demux and decoders, the TV
interface is a web application shown full screen by `evo-browser`. Every
feature is a module; the interface shows what the installed modules offer.

### Features

**Live TV**
- DVB-S/S2, DVB-C, DVB-T/T2; DiSEqC 1.0/1.1/1.2, USALS, Unicable, JESS, FBC tuners
- channel scan (satellites.xml, NIT, cable networks, terrestrial regions)
- ready-made channel lists per satellite from the internet, without a scan
- channels stay current by themselves: names, new and moved channels
- TV, radio and IPTV lists; favourites, user and provider lists
- infobar with now/next, details and film/series info
- picture in picture, timeshift, sleep timer, standby
- HDMI input (Vu+ Duo 4K, Duo 4K SE, Uno 4K SE, Ultimo 4K) by holding TV
- tuner sharing: use the tuners of other evo boxes in the LAN

**Programme guide**
- EPG from the broadcast (all transponders in the background) and XMLTV
- guide grid, search, timers from the guide

**Recordings and media**
- DVB and IPTV recordings, timers (once, daily, weekdays, weekly)
- neutrino's recordings in the list, resume, playback bar
- media files on the box's drives, spectrum for audio

**IPTV**
- M3U/M3U8 playlists with logos, groups and stream headers, XMLTV guides
- waipu.tv: the channels and guide of your own account, login with a QR code

**Decryption**
- softcams over DVBAPI (OSCam and others), CSA-ALT through dmxcsa
- CI slots with CAM menus, CI+ (HD+) too

**Interface**
- remote control and keyboard, help on every screen (HELP)
- German and English, seven colour themes, text sizes
- HbbTV applications on RED, logins are kept, live TV in the start page's TV window
- film and series info from TMDB and TheTVDB, channel logos, weather

**Box**
- video mode up to 2160p, automatic frame rate, picture and sound settings
- HDMI-CEC, front display, network setup, updates
- guide, logos and film info together on a hard disk or USB stick if wanted
- multiboot: start another image, boxmode 1/12; a tile "Power" with standby, restart, switching to neutrino and off
- takes over neutrino's channels and settings, switches back to neutrino

**Web interface**
- remote with screenshot, channels, guide, timers, recordings, settings
- phone remote by QR code, API tokens, API help

### Documentation

- [docs/features/](docs/features/README.md): the features of each module
- [docs/MODULES.md](docs/MODULES.md): the module system
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): how it is built

### Build

From ni-buildsystem: `make evo` (evod, modules, interface), `make evo-browser`,
`make evo-update` (an update package that adds evo to a neutrino image),
`make evo image` (an image with evo alone), `make neutrino evo-dual image` (both). The interface on its own: `npm run build`
in `ui/`; against the mock data it runs in any browser.

## Layout

```
backend/   evod: core/, modules/<name>/, lib/, test/
browser/   evo-browser (WPE WebKit)
grab/      evo-grab (screenshots)
ui/        TV interface and web interface (React, TypeScript)
dist/      start_evo, neutrino plugin
docs/      documentation
```
