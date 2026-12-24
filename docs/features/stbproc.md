# Picture and sound settings: the stbproc module

The driver's settings in `/proc/stb`, as neutrino and enigma2 offer them,
under Bild & Ton → Erweitert:

- picture: aspect, policies, zap mode, HDMI colorimetry, colour space,
  colour depth, HDR type, deinterlace;
- sound: AC3, AC3+, DTS, AAC (bitstream or PCM), delays, 3D surround,
  automatic volume level; AC3 or DTS passed through goes out at full level;
- picture enhancement: brightness, contrast, saturation, hue and more.

Only what the box's driver has is offered. What the user changed is
written again at every start; reset restores the defaults.

The picture format key (V.FORMAT, VMODE) goes through the choices of
`policy` (4:3 programmes). The Vu+ Ultimo 4K's driver takes the value but
ignores it: MPEG-2 in 4:3 always has bars left and right there.
