# CafeGLSL (shader compiler used by the build)

The VDP2 shaders (`src/core/vdp2gpu`) are compiled to Wii U GPU programs by
`tools/build_vdp2_shaders.py` with the CafeGLSL `glslcompiler` (Mesa r600
backend, MIT): https://github.com/Exzap/CafeGLSL, commit
`ccf6e1dad2c8be51ea25f9fd4cef8e45221eb000`, with the two patches here:

- `0001-drmstub-debug-flags-prototype.patch`: makes that commit compile on
  Linux (a stub lacked a parameter of its prototype).
- `0002-optional-no-export-burst.patch`: with `CAFEGLSL_NO_EXPORT_BURST=1`
  (set by the build script) every vertex export is its own instruction.
  Bursts are valid on the console; Cemu 2.6 only reads the first element.

Build it (needs meson, ninja, mako, a host C/C++ compiler):

```sh
git clone https://github.com/Exzap/CafeGLSL && cd CafeGLSL
git checkout ccf6e1dad2c8be51ea25f9fd4cef8e45221eb000
git apply /path/to/MercuryGX2/tools/cafeglsl/*.patch
meson setup build -Db_sanitize=none -Dtools=glsl -Dvulkan-drivers= -Dgallium-drivers=r600 \
  -Db_lundef=false -Dglx=disabled -Degl=disabled -Dplatforms= -Dllvm=disabled --buildtype=release
ninja -C build cafecompiler/glslcompiler
```

Then `make release CAFEGLSL=/path/to/CafeGLSL/build/cafecompiler/glslcompiler`.
