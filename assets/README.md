# MercuryGX2 assets

- `icon.png` (128×128, WUHB icon): the pixel-art moon with "GX2" chosen by
  the maintainer, reduced from the original 1254×1254 image by
  `python3 tools/make_icon.py ICON.png`, which also writes the menu's moon
  (`src/ui/moon_sprite.inc`, 79×79 art pixels).
- `tv.png` (1280×720) and `drc.png` (854×480, launch images): drawn by the
  menu's own code (`src/ui/logo.cpp`: night sky, the icon's moon, pixel-font
  wordmark) with `python3 tools/make_icon.py`. GPL-2.0-only like the rest of
  the new code.
