# evo-browser and evo-grab

## evo-browser

- WPE WebKit, rendered with the GPU straight on the graphics plane, at
  1280x720 or 1920x1080 after the video mode.
- Grabs every input device and hands the keys to the interface; devices
  plugged in later are picked up.
- Loads the interface, and again every 2 s while evod does not answer; the
  eVo splash stands while the interface starts: a face of solid letters, its
  nose, the V, turns once.
- Opens HbbTV applications in a second view (see [HbbTV](ait.md)).

## evo-grab

Screenshots of what the TV shows: the video picture (also picture in
picture), the framebuffer and the browsers' pages, layered and written as
PNG (`evo-grab -o file.png`). Works under evo and under neutrino; the web
interface's remote uses it.
