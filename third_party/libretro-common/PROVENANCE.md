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

MercuryGX2 change (0.4.1): `formats/chd/rchd.c`, PGTYPE reading. chdman
(MAME) writes a pregap type beginning with `V` when the pregap frames are
stored in the image (a CUE track with `INDEX 00` in its file:
`PGTYPE:VAUDIO`, `FRAMES` includes the pregap). The file read it the other
way round, so every audio track after such a pregap was placed its length
too late (Rayman: 7,534 frames by the last track). Now `V` = stored; no `V`
or no PGTYPE = not stored, as in MAME's `cdrom_file`.

MercuryGX2 change (0.4.1): `formats/chd/rchd.c`, cdfl (CD FLAC) hunks.
The FLAC decoder writes host-order 16-bit samples and the file swapped
their bytes to reach the CHD's most-significant-first order on every host.
On a big-endian host (the Wii U) the samples are already in that order, so
the swap corrupted every CD audio hunk (Rayman: 25,612 of 25,613 cdfl
hunks; found on Linux/PPC, invisible on x86). The swap now runs on
little-endian hosts only.

MercuryGX2 addition: `mgx_cpu_features.c` (GPL-2.0-only), a
`cpu_features_get()` that reports no SIMD, instead of libretro-common's
platform CPU detection.
