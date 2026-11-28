# Portable Yabause core for MercuryGX2

Source: https://github.com/Yabause/yabause/tree/7e38821dbac265490f115e163c523a939acda759

## Optional VDP1 line counts (match test39)

`MERCURYGX2_VDP1_LINES` replaces callback-free bounded Bresenham walks with
their exact length formula: major-axis steps, plus minor-axis steps for greedy
coverage, plus the endpoint. Drawing callbacks and their pixel order, shading,
clipping, endcodes and framebuffer effects remain unchanged. The existing
999-step axis limit remains in force. Application-owned code and validation:
`src/core/integration/vdp1_lines.h`, `tests/graphics/run_vdp1_lines.py` and
`docs/evidence/vdp1-lines-20261109.md`. This opt-in change is included in
`patches.diff` and `UPSTREAM.json`; it does not add a GPU VDP1 renderer.

This is the pinned upstream also used to recover our diagnostic SH-2 handlers.
It is not Seta GX's Wii VM or its PPC recompiler. `UPSTREAM.json` records the
downloaded archive, original file hashes and hashes of locally patched files.
`sources.json` is the explicit portable C compilation list. Platform frontends,
JIT implementations, binaries and firmware are excluded. Retained conditional
branches for other platforms are upstream source, not enabled Wii U backends.

Yabause is GPL-2.0-or-later, compatible with this application's GPL version 2.
See `COPYING` and individual notices. Musashi retains Karl Stenerud's permissive
notice; Tsunami retains James McCombe's MIT notice. No author notices were removed.

`patches.diff` contains the reviewable source adaptations:

- External BIOS injection copies the frontend's already bounded/read/hashed bytes
  through `T2WriteByte`; no second file open, embedded BIOS, HLE or quickload.
- Deinitialization releases the otherwise leaked SH1 buffers and SCSP internal
  state, calls the selected M68K shutdown, and clears the SMPC register pointer.
- VIDSoft releases Titan and resets both VDP1 buffer pointers. Titan releases its
  backscreen and all partial allocations and resets its initialization flag.
- SCSP exposes a readiness query so failed video-format buffer reallocation
  cannot be followed by execution with missing sound buffers.
- `MERCURYGX2_NO_OSD` disables the upstream host overlay's per-frame messages.
  The native frontend supplies its own progress footer; Saturn video is unchanged.
- Opt-in `MERCURYGX2_PERF_ENABLED` hooks measure SH2Exec, M68K/SCSP, SCU/SMPC/CD,
  Vdp1Draw and VIDSoft/Titan using the allocation-free profiler in
  `src/core/integration/perf.*`. The hooks compile out for unprofiled builds.
  See `docs/bios_profile.md` for sampling and exclusive wall-time semantics.

- Opt-in `MERCURYGX2_MEMORY_OBSERVER` observes byte-source changes in T1/T2,
  cache mutation and bulk restore/copy paths. Original source semantics and
  guards remain intact; the default build contains no observer calls. The
  application-owned implementation and independent byte audits are described
  in `docs/memory_versions.md`. This is groundwork for the new architecture,
  not an enabled fast-memory/JIT implementation. No Ymir/Seta code was imported.

`tools/build_yabause_core.py` compiles the core using the chosen host/PPC compiler.
Musashi opcode generation always uses a host C compiler and writes only inside
the selected build directory. There are no generated binaries in this snapshot.
Upstream's C assumptions require `-fcommon -fwrapv -fno-strict-aliasing`.
`__BIG_ENDIAN__` selects the existing endian paths on Espresso. SDL, OpenGL,
GEKKO, upstream JIT/threading and network backends are not enabled.
Profile9 adds application-owned native opcode translations and an offscreen GX2
rasterizer, while retaining exact upstream fallbacks. See docs/bios_accelerated.md.

`src/core/integration/saturn_core.c` selects real SH-2 interpretation, Musashi,
VIDSoft/Titan, an empty physical disc backend, native Saturn pad packets and
discarded audio output. SCSP/M68K execution continues normally. Saves/RTC are
volatile in this test. Detailed scope: `docs/bios_integration.md`.

## Optional MercuryGX2 video workers (BIOS_PROBE8)

The portable scheduler still has UseThreads=0. MercuryGX2 adds a synchronous
native worker group around independent VDP2 scanline ranges and Titan output
ranges, plus normal sprite/solid primitive fast paths. Rotation, sprite-window
production and the NBG3 irregular-cycle pipeline retain serial behavior.
The original YabThread loops are not enabled. Changes are opt-in via
MERCURYGX2_PARALLEL_VIDEO / MERCURYGX2_FAST_SPRITES, fully included in
patches.diff and UPSTREAM.json. Native worker code lives in the application;
see docs/bios_parallel.md and its validation evidence. SH-2 JIT remains off.

## Optional native SH-2/PPC and GX2 paths (BIOS_PROBE9)

MERCURYGX2_ACCELERATED adds sampled accounting around both regular and delayed
opcode dispatch, and hooks to application-owned code in src/core/integration.
The SH2 interface installs native leaf functions for supported opcode values;
fetch/cache/interrupt/memory/delay/unsupported handlers remain upstream. It is
an initial opcode tier, not a PC block recompiler. The native arena uses wut
OSCodegen, checked RW/RX publication/cache maintenance and original-byte restore.

The renderer adds source tile decoding/caching and actual GX2 rasterization of
eligible NBG planes, normal sprites and solid spans. Exact CPU coverage/endcodes
and Titan composition remain. Unsupported effects retain CPU drawing; write-only
CPU effects are uploaded as ordered masked overlays, while framebuffer reads and
read/modify/write effects force a GPU join. All GPU calls stay on the owner thread.
Rotation, zoom, mosaic, windows, interlace and irregular cycles keep reference paths.
Application .inc files are part of the corresponding source snapshot, not upstream
files; patches.diff/UPSTREAM.json cover every change to these imported sources.

## Optional batched video (BIOS_PROBE10)

MERCURYGX2_GPU_BATCHED restores profile8's CPU VDP1 paths and turns their
GPU mirror/overlay hooks into no-ops. Eligible VDP2 planes retain GX2 but emit
up to eight scanlines per source-tile band. Bands split at every saved VDP2
register change and source tile boundary, retaining BGON row packing and flips.
The opcode JIT and emulated clocks are unchanged. Atlas flushes cover only
occupied rows; GPU upload/join/cache timings use detailed samples only.
See docs/bios_batched.md. Full PC block JIT/Titan GPU composition remain future work.

## Optional persistent decoded tiles (BIOS_PROBE11)

MERCURYGX2_TILE_CACHE keeps a 4096-entry, four-way CPU cache in application
code (vdp_tile_cache.inc). A reuse requires exact comparison of all encoded
VRAM bytes, matching every pixel-decoder parameter and an unchanged complete
CRAM snapshot/generation for paletted pixels. No write/DMA hook is relied on.
TitanPutLayerRGBA commits the completed eligible GPU plane with the same native
PixelData/transparent-hole/priority/shadow metadata contract as TitanPutPixel.
It does not move Titan blending to GX2 or change the SH-2 JIT.
The imported Titan header/implementation and VIDSoft reset hook are covered by
patches.diff/UPSTREAM.json. See docs/bios_tiles.md and physical-test limits.

## Optional PC line-block JIT (BIOS_PROBE12)

MERCURYGX2_BLOCK_JIT adds application-owned source peeking and an inlined block
cache dispatcher to the regular SH2 interpreter loop, after the first real
fetch. The delay helper is unchanged. RAM/ROM callback identities in memory.c
exclude device/debug/foreign mappings. A peek stays within one16-byte line;
cache hits use the already-filled cache data, while bypassed RAM reads retain
all future fetch waits. No speculative fetch or cache-fill is introduced.

sh2_blocks.inc/sh2_block_source.inc/sh2_block_memory.inc and sh2_ppc_block.c are
MercuryGX2 source, included in the corresponding source snapshot. The code emits
bounded fused ALU/BT/BF blocks with volatile PPC register forwarding and checked
runtime W^X publication. Unsupported operations keep original handlers; this
profile does not install the older opcode-value functions. See docs/bios_blocks.md.

## Optional VDP2 priority/window renderer (BIOS_PROBE17)

`MERCURYGX2_VDP2_PRIORITY` selects application-owned tagged GX2 scroll and
composition helpers. Titan restores captured priority/RGB without redrawing;
line eligibility checks supported opaque metadata,not all register bytes.
Uniform/per-pixel priority and backscreen conventions match the selected CPU
renderer. Existing paths compile unchanged without the macro. See
`docs/renderer_integration.md`;full SH2/VDP1 backends remain pending.

## Optional versioned executable sources (candidate29)

`MERCURYGX2_SOURCE_CACHE` connects the opt-in observer to instruction-source
descriptors in FetchBios/FetchHWram/FetchLWram, and page-wise retained VDP2
snapshots. Per-CPU set stamps preserve first-matching-way precedence, LRU,
cache-through/miss timing and non-snooping RAM/cache separation. No opcode
handler, bus deadline, generated-code emitter or prefetch semantics changed.
Application code lives in src/core/integration; see docs/source_cache.md.

## SMPC38 input compatibility

Opt-in `MERCURYGX2_SMPC38` replaces the peripheral INTBACK 16000-us/scanline207
gate with a bounded272-us estimate based on Seta GX peripheral-only timing
(`facc5fca0f9eb5e456ca8b2c4289cf56523b9d26`, `src/smpc.c`). Status retains250us;
continuations use272us too. Lightweight counters expose reports and emulated
latency. This is high-level compatibility timing, not firmware-level SMPC
emulation. See `docs/smpc38.md` and its local regression evidence.
