# Fonts of the theme "Borg"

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

build.mjs copies this directory to build/fonts/; public/theme-fonts.css
declares them. The browser downloads a font only when an element uses it,
so the other themes never load them.
