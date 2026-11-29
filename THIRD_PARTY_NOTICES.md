# Third-party notices

MercuryGX2's own code is licensed under the GNU General Public License
version 2 only (`LICENSE`). The components below keep their own licenses and
notices, which stay in their files.

| Component | Where | Source | License |
| --- | --- | --- | --- |
| Yabause (Saturn core, Musashi 68000, Tsunami) | `third_party/yabause-core` | https://github.com/Yabause/yabause, commit `7e38821dbac265490f115e163c523a939acda759` | GPL-2.0-or-later (used under GPL-2.0); Musashi and Tsunami keep their permissive notices |
| Seta GX SH-2 recompiler, ported to the Wii U | `src/core/seta` | https://github.com/fadedled/seta-gx, commit `facc5fca0f9eb5e456ca8b2c4289cf56523b9d26` | GPL-2.0-only |
| Mbed TLS 3.6.8 | `third_party/mbedtls` | https://github.com/Mbed-TLS/mbedtls (release tarball) | Apache-2.0 OR GPL-2.0-or-later (used under GPL-2.0-or-later) |
| Mozilla root certificates (`cacert.pem`, as published by curl) | `third_party/cacert` | https://curl.se/ca/cacert.pem | MPL-2.0 |
| stb_truetype 1.28, stb_image 2.34 | `third_party/stb` | https://github.com/nothings/stb, commit `6b5799bae8a1fe3792691ef4b72ae26434c3e799` | Public domain or MIT |
| SDL GX2 texture shader | `third_party/sdl-gx2-shader` | https://github.com/devkitPro/SDL, commit `a8f1e43a4a9d70cbae397433e1a3dd40113679aa` | Zlib |
| CafeGLSL patches (build tool only) | `tools/cafeglsl` | https://github.com/Exzap/CafeGLSL, commit `ccf6e1dad2c8be51ea25f9fd4cef8e45221eb000` | MIT (Mesa) |

Each directory has its provenance (`UPSTREAM.json`, `SOURCE.txt`, `COMMIT`)
and, where the code was changed, the changes (`patches.diff`, `port.diff`).

Notes:

- The menu text uses the Wii U's own system font, read at run time; no font
  is distributed. The "MercuryGX2" wordmark, the clock and the region badges
  use MercuryGX2's own pixel font (`src/ui/logo.cpp`).
- The icon artwork (`assets/icon.png`, the pixel-art moon with "GX2") was
  provided by the project's maintainer. The menu's moon
  (`src/ui/moon_sprite.inc`) is taken from that image by
  `tools/make_icon.py`.
- The launch images (`assets/tv.png`, `assets/drc.png`) and the rest of the
  menu artwork are drawn by MercuryGX2's own code (`src/ui/logo.cpp`,
  `tools/make_icon.cpp`), under GPL-2.0-only.
- The menu's look was inspired by WiiUStation by cassiojsl
  (https://github.com/cassiojsl/WiiUStation). MercuryGX2's menu is a new
  implementation: no WiiUStation code, images or text were copied.
- Game covers are downloaded at the user's request from the
  libretro-thumbnails project (https://github.com/libretro-thumbnails); they
  are not part of MercuryGX2.
- The build uses devkitPro (devkitPPC, wut, wuhbtool), which is not
  distributed with MercuryGX2.
- MercuryGX2 includes no BIOS, games or other copyrighted Sega material.
