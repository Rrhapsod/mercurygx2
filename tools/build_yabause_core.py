#!/usr/bin/env python3
"""Build the pinned portable core; Musashi's generator always runs on the host."""
import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import subprocess

p = argparse.ArgumentParser()
p.add_argument("build", type=Path)
p.add_argument("--cc", default="gcc")
p.add_argument("--ar", default="ar")
p.add_argument("--host-cc", default="cc")
p.add_argument("--target", choices=("host", "wiiu"), default="host")
p.add_argument("--sanitize", action="store_true")
p.add_argument("--thread-sanitize", action="store_true")
p.add_argument("--allocation-test", action="store_true")
p.add_argument("--profile", action="store_true")
p.add_argument("--plan-runs", action="store_true")
p.add_argument("--tile-links", action="store_true")
p.add_argument("--compose-spans", action="store_true")
p.add_argument("--vdp1-spans", action="store_true")
p.add_argument("--vdp1-lines", action="store_true")
p.add_argument("--smpc38", action="store_true")
p.add_argument("--graphics36", action="store_true")
p.add_argument("--seta-core", action="store_true")
p.add_argument("--structural-sh2", action="store_true")
p.add_argument("--event-exec", action="store_true")
p.add_argument("--native-exec", action="store_true")
p.add_argument("--cpu-cost", action="store_true")
p.add_argument("--source-cache", action="store_true")
p.add_argument("--memory-observer", action="store_true")
p.add_argument("--parallel-video", action="store_true")
p.add_argument("--accelerated", action="store_true")
p.add_argument("--batched-video", action="store_true")
p.add_argument("--tile-cache", action="store_true")
p.add_argument("--block-jit", action="store_true")
p.add_argument("--disc-boot", action="store_true")
p.add_argument("--render-cache", action="store_true")
p.add_argument("--gpu-pipeline", action="store_true")
p.add_argument("--compact-dispatch", action="store_true")
p.add_argument("--dispatcher", action="store_true")
p.add_argument("--trace-jit", action="store_true")
p.add_argument("--trace-spans", action="store_true")
p.add_argument("--vdp2-priority", action="store_true")
p.add_argument("--vdp2-bands", action="store_true")
p.add_argument("--compositor-guard", action="store_true")
p.add_argument("--gpu-compositor", action="store_true")
p.add_argument("--boot-checkpoints", action="store_true")
p.add_argument('--feature',action='append',default=[],choices=['FRAME_SKIP','CELL_MEMO','CELL_MEMO_VERIFY','CELL_MEMO_MUTANT1','CELL_MEMO_MUTANT2','SPRITE_DIRECT','SPRITE_DIRECT_VERIFY','SPRITE_DIRECT_MUTANT','VRAM_TRACK','VRAM_TRACK_VERIFY','VRAM_TRACK_MUTANT','SCU_DMA_IDLE','CELL_PAGES','CELL_PAGES_MUTANT','CDDA_RESET','CELL_NAMES','PROBE_PC_TRACE','CS2_WORD_DATA','CACHE_PURGE4','SCSP_EGHOLD','SCU_DSP_IDLE','VDP1_ASYNC','SH2_BOOST','VDP1_DIRTY','VDP2_ASYNC','VIDEO_PIPE','SLICE_DIVISOR','VG','VDP2_GPU','VG_CHECK','VDP1_EXACT','SOUND_CORE','CD_SEEK','SCU_DMA_FAST','SCU_DSP_DMA_NOW','SLAVE_CORE','LOOP_COSTS','VG_ASYNC','DSP_PROFILE','DSP_IDLE_DMA','DSP_IDLE_DMA_SWITCH','VG_TIMING','VDP1_FIELD_SKIP','VDP1_FIELD_SKIP_SWITCH','SOUND_STEAL','DEBUG_WRAM_WATCH','DSP_DMA_REGS','VDP2_BYTE_WRITE','SPRITE_LINE_PRIO','VDP1_LANES','SCSP_KEYLOG','VDP2_REGLOG','VDP1_DRAW_ON_SWAP','SCSP_RAM_FULL','CD_SEEK_FAD','VDP1_LANES_VERIFY','SCSP_IRQ_LEVEL','SCSP_DSP','VG_SPLIT','SCSP_TRACE','SCSP_REG_BE','VDP1_SWAP_JOIN','VDP1_BUDGET','VDP1_LATE_READ','VDP2_VBLANK_LINES','SCU_DSTA_LEVELS','SCU_BUS_WAIT','SCU_CBUS_HALT','SCU_DSP_SYNC','SCU_DSP_LOOP_EXACT','SCSP_LERP','SCSP_LOOP_EXACT','SCSP_OUT_LEVEL','SCSP_FNS_BIT10','VDP2_LINE_SCROLL','VDP2_COEF_CRAM','CS2_SOFT_RESET','FETCH_SOUND_RAM','SOUND_CATCHUP','VDP1_ERASE_EXACT','SINIT_PENDING','CACHE_RAM_FETCH','SCU_DMA_BUS_CHECK','SOUND_YIELD','VDP1_LANE_SPAN','SOUND_HELPER','VG_SOUND_DRAIN','RESET_TRACE','SH2_DMA_AHEAD','SOUND_POSTED_WRITES','SOUND_PIPELINE','SOUND_SYNC_LOG','PROBE_ICF_LOG','M68K_PC_LOG','INTERLACE_FIELD','M68K_FAST_MEM','M68K_SCAN_FOLD','SCSP_DSP_FAST','VDP1_MODE_LOG','VDP1_MID','SCU_DMA_DIRECT','VDP1_MID_AB','SOUND_DEPTH64'],help='Opt-in MERCURYGX2_<NAME>=1 (round42)')
p.add_argument('--loop-dispatch',action='store_true');p.add_argument('--memory-dispatch',action='store_true');p.add_argument('--renderer26',action='store_true');p.add_argument('--cpu-recovery',action='store_true');p.add_argument('--sh2-fusion',action='store_true');a = p.parse_args()
if a.event_exec:a.native_exec=True
if a.native_exec:a.structural_sh2=True
if a.cpu_cost:a.structural_sh2=True
if a.structural_sh2:
    assert a.sh2_fusion
    a.source_cache=True
if a.source_cache: a.memory_observer=True
root = Path(__file__).resolve().parent.parent
vendor = root / "third_party/yabause-core"
src = vendor / "src"
build = a.build.resolve()
build.mkdir(parents=True, exist_ok=True)
gen = build / "generated"
gen.mkdir(exist_ok=True)

def run(args, **kw):
    r = subprocess.run(list(map(str, args)), capture_output=True, text=True, **kw)
    if r.returncode:
        raise RuntimeError(" ".join(map(str, args)) + "\n" + r.stdout + r.stderr)
    return r

generator_inputs = [src / "musashi/m68kmake.c", src / "musashi/m68k_in.c"]
if not (gen / "m68kops.c").exists() or any(x.stat().st_mtime > (gen / "m68kops.c").stat().st_mtime for x in generator_inputs):
    run([a.host_cc, "-O2", generator_inputs[0], "-o", gen / "m68kmake"])
    run([gen / "m68kmake", str(gen) + "/", generator_inputs[1]])

sources = [src / name for name in json.loads((vendor / "sources.json").read_text())]
sources += sorted(gen.glob("*.c"))
if a.memory_observer:
    sources += [root / "src/core/integration" / n for n in ("memory_versions.c", "memory_observer.c")]
if a.event_exec:
    sources += [root / "src/core/translation/execution_cache.c", root / "src/core/integration/execution_events.c"]
if 'SOUND_CORE' in a.feature:
    sources += [root / "src/core/integration/sound_worker.c"]
if 'SLAVE_CORE' in a.feature:
    sources += [root / "src/core/integration/slave_thread.c"]
flags = ["-std=gnu99", "-O2", "-g", "-fcommon", "-fno-strict-aliasing", "-fwrapv",
         "-ffunction-sections", "-fdata-sections", "-DHAVE_STDINT_H=1",
         "-DHAVE_C99_VARIADIC_MACROS=1", "-DHAVE_STRCASECMP=1", "-DHAVE_SYS_TIME_H=1",
         "-DHAVE_GETTIMEOFDAY=1", "-DHAVE_FLOORF=1", "-DHAVE_MUSASHI=1", "-DNO_CLI=1",
         '-DPACKAGE="MercuryGX2"', '-DVERSION="0.1.0-dev"', '-DMERCURYGX2_EXTERNAL_BIOS=1', '-DMERCURYGX2_NO_OSD=1',
         "-I" + str(src), "-I" + str(src / "musashi"), "-I" + str(gen), "-I" + str(root / "src")]
if a.target == "wiiu":
    flags += ["-mcpu=750", "-meabi", "-mhard-float", "-D__WIIU__", "-D__WUT__",
              "-I" + os.environ["WUT_ROOT"] + "/include"]
if a.thread_sanitize:
    assert a.target=="host" and not a.sanitize
    flags += ["-O1", "-fsanitize=thread", "-fno-omit-frame-pointer"]
if a.sanitize:
    flags += ["-O1", "-fsanitize=address", "-fno-omit-frame-pointer"]
if a.allocation_test:
    flags += ["-include", str(root / "tests/bios-integration/allocations.h")]
if a.parallel_video:
    flags += ["-DMERCURYGX2_PARALLEL_VIDEO=1", "-DMERCURYGX2_FAST_SPRITES=1"]
if a.batched_video:
    assert a.accelerated and a.parallel_video
    flags += ["-DMERCURYGX2_GPU_BATCHED=1"]
if a.tile_cache:
    assert a.batched_video
    flags += ["-DMERCURYGX2_TILE_CACHE=1"]
if a.block_jit:
    assert a.accelerated
    flags += ["-DMERCURYGX2_BLOCK_JIT=1"]
    if a.target=="host":flags += ["-DMERCURYGX2_JIT_TEST_VM=1"]
if a.smpc38:flags += ["-DMERCURYGX2_SMPC38=1"]
if a.graphics36:
    assert a.seta_core and a.renderer26
    flags += ["-DMERCURYGX2_GRAPHICS36=1"]
    if a.target=="host":flags += ["-DMERCURYGX2_JIT_TEST_VM=1"]
if a.plan_runs:
    assert a.graphics36 and a.renderer26
    flags += ["-DMERCURYGX2_PLAN_RUNS=1"]
if a.tile_links:
    assert a.graphics36 and a.renderer26 and a.tile_cache and not a.source_cache
    flags += ["-DMERCURYGX2_TILE_LINKS=1"]
if a.vdp1_spans:
    assert a.parallel_video and a.batched_video
    flags += ["-DMERCURYGX2_VDP1_SPANS=1"]
if a.vdp1_lines:
    assert a.parallel_video
    flags += ["-DMERCURYGX2_VDP1_LINES=1"]
if a.compose_spans:
    assert a.graphics36 and a.renderer26
    flags += ["-DMERCURYGX2_COMPOSE_SPANS=1"]
if 'CELL_MEMO' in a.feature:assert a.tile_links
flags += ["-DMERCURYGX2_"+name+"=1" for name in a.feature]
if a.seta_core:
    assert not (a.block_jit or a.dispatcher or a.memory_observer)
    flags += ["-DMERCURYGX2_SETA_CORE=1"]
if a.accelerated:
    flags += ["-DMERCURYGX2_ACCELERATED=1"]
if a.vdp2_bands:
    assert a.vdp2_priority
    flags += ["-DMERCURYGX2_VDP2_BANDS=1"]
if a.compositor_guard:
    assert a.vdp2_priority
    flags += ["-DMERCURYGX2_COMPOSITOR_GUARD=1"]
if a.vdp2_priority:
    assert a.gpu_compositor and a.batched_video and a.tile_cache
    flags += ["-DMERCURYGX2_VDP2_PRIORITY=1"]
if a.gpu_compositor:
    assert a.batched_video
    flags += ["-DMERCURYGX2_GPU_COMPOSITOR=1"]
if a.sh2_fusion:
    assert a.cpu_recovery
    flags+=['-DMERCURYGX2_SH2_FUSION=1']
if a.cpu_recovery:
    assert a.renderer26
    flags += ['-DMERCURYGX2_CPU_RECOVERY=1']
if a.renderer26:
    assert (a.memory_dispatch or a.seta_core) and a.gpu_pipeline and a.render_cache
    flags+=['-DMERCURYGX2_RENDERER26=1']
if a.memory_dispatch:
    assert a.loop_dispatch
    flags += ["-DMERCURYGX2_MEMORY_DISPATCH=1"]
if a.loop_dispatch:
    assert a.compact_dispatch
    flags += ["-DMERCURYGX2_LOOP_DISPATCH=1"]
if a.compact_dispatch:
    assert a.dispatcher
    flags += ["-DMERCURYGX2_COMPACT_DISPATCH=1"]
if a.render_cache:
    assert a.gpu_pipeline
    flags += ["-DMERCURYGX2_RENDER_CACHE=1"]
if a.gpu_pipeline:
    assert a.vdp2_bands and a.compositor_guard
    flags += ["-DMERCURYGX2_GPU_PIPELINE=1"]
if a.dispatcher:
    assert a.block_jit
    flags += ["-DMERCURYGX2_DISPATCHER=1"]
if a.trace_spans:
    assert a.trace_jit
    flags += ["-DMERCURYGX2_TRACE_SPANS=1"]
if a.trace_jit:
    assert a.block_jit
    flags += ["-DMERCURYGX2_TRACE_JIT=1"]
if a.disc_boot:
    flags += ["-DMERCURYGX2_DISC_BOOT=1"]
if a.boot_checkpoints:
    flags += ["-DMERCURYGX2_BOOT_CHECKPOINTS=1"]
if a.profile:
    flags += ["-DMERCURYGX2_PERF_ENABLED=1"]
if a.cpu_cost: flags += ["-DMERCURYGX2_CPU_COST=1"]
if a.event_exec: flags += ["-DMERCURYGX2_EVENT_EXEC=1"]
if a.native_exec: flags += ["-DMERCURYGX2_NATIVE_EXEC=1"]
if a.structural_sh2: flags += ["-DMERCURYGX2_STRUCTURAL_SH2=1"]
if a.source_cache:
    flags += ["-DMERCURYGX2_SOURCE_CACHE=1"]
if a.memory_observer:
    flags += ["-DMERCURYGX2_MEMORY_OBSERVER=1"]
stamp = hashlib.sha256((a.cc + repr(flags)).encode())
for header in sorted(src.rglob("*.*")):
    stamp.update(header.read_bytes())
stamp.update((root / "src/core/integration/perf.h").read_bytes())
stamp.update((root / "src/core/integration/video_workers.h").read_bytes())
for header in sorted((root / "src/core/integration").glob("*.*")):
    stamp.update(header.read_bytes())
if a.event_exec:
    for source in sorted((root / "src/core/translation").glob("*.*")):
        stamp.update(source.read_bytes())
signature = stamp.hexdigest()
stamp_file = build / "compile-signature"
same_flags = stamp_file.exists() and stamp_file.read_text() == signature

def compile_source(source):
    name = str(source.relative_to(src)) if source.is_relative_to(src) else source.name
    obj = build / "objects" / (name + ".o")
    obj.parent.mkdir(parents=True, exist_ok=True)
    if not same_flags or not obj.exists() or source.stat().st_mtime > obj.stat().st_mtime:
        run([a.cc, *flags, "-c", source, "-o", obj])
    return obj

with concurrent.futures.ThreadPoolExecutor(max_workers=min(4, os.cpu_count() or 1)) as pool:
    objects = list(pool.map(compile_source, sources))
archive = build / "libyabause.a"
if not same_flags or not archive.exists() or any(x.stat().st_mtime > archive.stat().st_mtime for x in objects):
    # Replace the archive so removed sources cannot leave stale members behind.
    temporary = build / "libyabause.tmp.a"
    temporary.unlink(missing_ok=True)
    run([a.ar, "rcs", temporary, *objects])
    temporary.replace(archive)
stamp_file.write_text(signature)
print(archive)
