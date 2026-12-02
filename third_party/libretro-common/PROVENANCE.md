# libretro-common subset (CHD reader)

Files copied unchanged from beetle-saturn-libretro, commit
`7126d65b83b65b4316736434ecca2f5ff4f1a3dd` (libretro-common/), for MercuryGX2's
CHD disc images (`DISC_CHD`, `src/core/integration/disc_image.c`):

- `formats/chd/rchd.c`, `include/formats/rchd.h` — CHD container reader.
- `encodings/encoding_deflate.c`, `encoding_huffman.c`, `encoding_rzstd.c`,
  `encoding_crc32.c` (+ `encoding_crc32_tables.h`), `encoding_xxh64.c` and
  their headers — deflate, Huffman, zstd, CRC32 and XXH64.
- `formats/7z/r7z_lzma.c`, `include/7z/r7z_lzma.h` — LZMA decoder.
- `formats/flac/rflac.c`, `rflac_internal.h`, `include/formats/rflac.h` — FLAC
  decoder (public domain or MIT-0, see the file).
- `include/` support headers (`retro_inline.h`, `retro_common_api.h`,
  `boolean.h`, `retro_endianness.h`, `retro_atomic.h`, `libretro.h`,
  `compat/intrinsics.h`, `features/features_cpu.h`).

Licence: each file carries its own statement; the RetroArch team files are
MIT ("Permission is hereby granted, free of charge, ..."), `libretro.h` is MIT,
`rflac.c` is public domain or MIT-0. All are compatible with GPL-2.0.

MercuryGX2 addition: `mgx_cpu_features.c` (GPL-2.0-only), a
`cpu_features_get()` that reports no SIMD, instead of libretro-common's
platform CPU detection.
