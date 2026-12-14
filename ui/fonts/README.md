# Fonts of the themes "Borg", "Steampunk" and "Neutrino"

From https://github.com/TangoCash/fonts-startrek (GPL-3.0, see
LICENSE-fonts-startrek.txt), as TrueType:

- `slider.ttf` — "Slider Regular": the theme's text, labels and numbers
  (mixed case, readable small, äöüß). Repaired: the original's cmap is
  rejected by Chromium's font sanitizer (OTS "cmap: Failed to parse
  table", the font is silently dropped); fontTools rebuilt it as one
  Unicode table (format 4, platforms 0/3 and 3/1), glyphs unchanged.
- `trek-tng-monitors.ttf` — "Trek TNG Monitors": large titles only
  (condensed capitals; odd at small sizes). As it is.
- `borg-glyphs.ttf` — "Borg": the Borg script, not readable as Latin text;
  decoration only (glyph strips next to titles). As it is.

## Steampunk

From Google Fonts (https://github.com/google/fonts), as TrueType:

- `cinzel-decorative-bold.ttf` — "Cinzel Decorative" Bold (SIL OFL 1.1,
  OFL-cinzeldecorative.txt): large titles, engraved capitals with swashes.
- `cinzel.ttf` — "Cinzel" (variable weight; OFL, OFL-cinzel.txt): headings,
  labels, tiles (capitals and small capitals).
- `libre-baskerville.ttf` — "Libre Baskerville" (variable weight; OFL,
  OFL-librebaskerville.txt): the text.
- `special-elite.ttf` — "Special Elite" (Apache 2.0,
  LICENSE-specialelite.txt): typewriter for the clock, times and numbers.

All as published there.

## Neutrino

- `roboto-regular.ttf` — "Roboto" Regular (Apache 2.0, LICENSE-roboto.txt):
  the font of NI neutrino (its `neutrino.ttf`), copied as it is from
  source/tc-neutrino/data/fonts/Roboto-Regular.ttf. One face; bold is
  synthesised by the browser, as neutrino emboldens it itself.

build.mjs copies this directory to build/fonts/; public/theme-fonts.css
declares them. The browser downloads a font only when an element uses it,
so the other themes never load them.
