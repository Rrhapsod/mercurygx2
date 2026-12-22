.DEFAULT_GOAL := all
DEVKITPRO ?= /opt/devkitpro
DEVKITPPC ?= $(DEVKITPRO)/devkitPPC
export DEVKITPRO DEVKITPPC

SETA_PROBE ?= 0
JIT_PROBE ?= 0
SH2_PROBE ?= 0
MEMORY_PROBE ?= 0
IPC_PROBE ?= 0
SCU_PROBE ?= 0
INTBACK_PROBE ?= 0
CART_PROBE ?= 0
BIOS_PROBE ?= 0
MATCH_TRACE ?= 0
PLAN_RUNS ?= 0
COMPOSE_SPANS ?= 0
VDP1_LINES ?= 0
TILE_LINKS ?= 0
FRAME_SKIP ?= 0
CELL_MEMO ?= 0
LOG_BATCH ?= 0
DELAY_LOOPS ?= 0
SPRITE_DIRECT ?= 0
VRAM_TRACK ?= 0
SETA_FASTPATH ?= 0
SETA_DEVICE_READ ?= 0
SCU_DMA_IDLE ?= 0
LOG_ROTATE ?= 0
PRESENT_ASYNC ?= 0
DELAY_SLICE ?= 0
SETA_LINKS ?= 0
QUAD_TABLES ?= 0
LOG_UDP_FALLBACK ?= 0
CELL_PAGES ?= 0
SOUND ?= 0
CDDA_RESET ?= 0
CELL_NAMES ?= 0
CS2_WORD_DATA ?= 0
SCSP_EGHOLD ?= 0
SCU_DSP_IDLE ?= 0
DSP_IDLE_DMA ?= 0
VDP1_FIELD_SKIP ?= 0
VG_CORE0 ?= 0
SOUND_STEAL ?= 0
DSP_DMA_REGS ?= 0
VDP2_BYTE_WRITE ?= 0
SPRITE_LINE_PRIO ?= 0
VDP1_LANES ?= 0
VDP1_DRAW_ON_SWAP ?= 0
CD_SEEK_FAD ?= 0
# 78: SCSP sound-CPU interrupt line from SCIPD & SCIEB at every change (Mednafen)
SCSP_IRQ_LEVEL ?= 0
# 78: SCSP DSP program, effect sends and CD audio through EXTS/EFSDL, master volume (Mednafen mix)
SCSP_DSP ?= 0
# 78: VDP2 describe in two parts on cores 0 and 2; back screen first pixel only for the GPU
VG_SPLIT ?= 0
# 80: sound trace (new key-ons, SH-2 command writes, slots) in the log at each MENU pause
SCSP_TRACE ?= 0
# 80: SCSP register file in Saturn byte order on big-endian hosts (byte reads of slot registers; Rayman sound effects)
SCSP_REG_BE ?= 0
# 80: SH-2 wait states of device accesses charged by the Seta CPU (interpreter's cache-through table)
SETA_WAITS ?= 0
SETA_RAM_WAITS ?= 0
# 80: POLL_LOOPS also folds wait loops that count their turns in a register (delay-slot add)
POLL_COUNT ?= 0
# 81: VDP1 draws in flight joined at a frame change only (not at every VBLANK)
VDP1_SWAP_JOIN ?= 0
VDP1_BUDGET ?= 0
VDP1_LATE_READ ?= 0
# 98: registers written during VBLANK reach the per-line copies of the image drawn at VBLANK-OUT (vdp2.c)
VDP2_VBLANK_LINES ?= 0
SCU_DSTA_LEVELS ?= 0
SCU_BUS_WAIT ?= 0
SCU_CBUS_HALT ?= 0
# 99: an SH-2 access to the SCU DSP ports first runs the DSP up to that SH-2 cycle (scu.c ScuDspSync)
SCU_DSP_SYNC ?= 0
# 102: SCU DSP LPS/BTM loops one cycle per pass with LOP modulo 0x1000, as Mednafen (scu.c)
SCU_DSP_LOOP_EXACT ?= 0
# 101: SCSP sample playback interpolated (Mednafen), exact loop wrap, 27/32 output level (scsp.c)
SCSP_LERP ?= 0
SCSP_LOOP_EXACT ?= 0
SCSP_OUT_LEVEL ?= 0
# 102: SCSP OCT/FNS register bit 10 XORed with the implied 1 of 1.FNS (Mednafen; MK Trilogy announcer)
SCSP_FNS_BIT10 ?= 0
# 105: CD "Initialize CD System" soft reset bit (filters, partitions, transfers; Mednafen SWReset; cs2.c)
CS2_SOFT_RESET ?= 0
# 105: SH-2 instruction fetch from sound RAM (X-Men COTA calls code there; sh2int.c fetch list)
FETCH_SOUND_RAM ?= 0
# 105: the 68000 runs the elapsed slices before each SH-2 access to the sound side (Vampire Savior; scsp.c)
SOUND_CATCHUP ?= 0
# 107: VDP1 erase window bounds as Mednafen (X3*8 exclusive; Sexy Parodius data at x 320+; vidsoft.c)
VDP1_ERASE_EXACT ?= 0
# 107: Seta code arena 16 MiB instead of 4 MiB (Burning Rangers refilled 4 MiB every ~30 frames; arena_size.h)
SETA_ARENA16 ?= 0
# 107: a block index invalidated before gets a worst-case arena region that its
# later recompiles reuse (Burning Rangers self-modifying code; compiler.c)
SETA_REUSE ?= 0
# 108: a rewritten block keeps up to four compiled versions with their SH-2
# words; a lookup whose words match one installs it without compiling
# (Burning Rangers patches six blocks ~130 times a frame; compiler.c)
SETA_VERSIONS ?= 0
# 108: a SINIT written while the slave's capture flag is still set by a SINIT
# of the same master slice is captured when the slave clears the flag
# (Mr. Bones: two SINITs in one slice were seen as one; sh2core.c)
SINIT_PENDING ?= 0
# 108: the interpreter fetches code in the cache data array (0xC0000000,
# cache used as RAM) from DataArray with the cache model off, as data accesses
# do (Mr. Bones' slave decoder; sh2int.c, sh2idle.c)
CACHE_RAM_FETCH ?= 0
# 108: an SCU DMA whose source or destination has no SCU bus (BIOS, low work
# RAM...) or whose ends share a bus transfers nothing and raises the illegal
# DMA interrupt (Deep Fear movies: a DMA from address 0 overwrote the first
# VDP1 command; scu.c, Mednafen)
SCU_DMA_BUS_CHECK ?= 0
# 108: a VDP1 lane on the sound worker's core yields between commands while a
# sound job waits (Burning Rangers: the lane kept core 0 for whole draws and the
# emulation core ran the sound jobs; vdp1.c, sound_worker.c; timing only)
SOUND_YIELD ?= 0
# 108: the VDP1 lane split balances the lanes' end times from the owner's
# submission, not their working time (lane 1 starts late on a busy core 0;
# vidsoft.c, video_workers.cpp; rows only)
VDP1_LANE_SPAN ?= 0
# 109: a second sound worker on core 2 takes the posted jobs while the one on
# core 0 is preempted (Burning Rangers: the owner ran ~1/3 of the jobs itself;
# sound_worker.c; which thread runs a job only)
SOUND_HELPER ?= 0
# 109: the owner finishes the posted sound job before submitting the VDP2
# describe parts, which would freeze it on the workers' cores (scsp.c, vidsoft.c)
VG_SOUND_DRAIN ?= 0
# 109 (diagnostic): the master's last slices, registers, stack and CD commands
# logged when it enters the BIOS reset code after the game ran (Deep Fear went
# back to the BIOS CD menu; seta_core.c, cs2.c; read only)
RESET_TRACE ?= 0
# 110: an SH-2 on-chip DMA started inside a slice gets that slice's DMA ticks
# at once instead of after the slice, so the code after the start reads what
# the DMA wrote (Deep Fear went to the BIOS CD menu: a 2-byte DMA copy read 20
# instructions later; sh2core.c, seta_core.c)
SH2_DMA_AHEAD ?= 0
# 111: in double-density interlace the field with TVSTAT ODD = 1 shows the
# even lines, as Mednafen; Yabause showed the odd ones, so the VDP1 field a
# game picks from ODD (FBCR DIL) sat one line off the VDP2 layers (Cotton
# Boomerang's title and portraits blurred; vidsoft.c)
INTERLACE_FIELD ?= 0
# 111: the sound 68000 (Musashi) reads and writes sound RAM directly instead
# of through two function pointers per access (exact; musashi/m68kcpu.h)
M68K_FAST_MEM ?= 0
# 111: 68000 scan loops (move.b (An),Dx / beq / lea d(An),An / dbf) over zero
# bytes of sound RAM applied at once, with the same registers, flags and
# cycles (the SEGA sound driver's command-slot scan: half of Burning Rangers'
# 68000 time; musashi/m68kcpu.c)
M68K_SCAN_FOLD ?= 0
# 111: the SCSP DSP runs its live steps of a sample in one function with its
# registers in locals (same operations; the per-step calls and state stores
# were most of Burning Rangers' sound time; scspdsp.c). Needs SCSP_DSP=1
SCSP_DSP_FAST ?= 0
# 112: VDP1 sprite lines in 16-bit pixel mode plot through one function with
# the per-command state (clip, mode, mesh, lanes) set once per line instead of
# putpixel's per-pixel tests; same writes and same lane state as putpixel and
# getpixel (vdp1_exact.inc). Burning Rangers' textured gouraud sprites.
VDP1_MID ?= 0
# 112: a poll loop folded at slice start is remembered (CPU state, code and
# values read by the second pass); the next slice with the same state, code
# and values is consumed without interpreting the passes (seta_core.c)
POLL_MEMO ?= 0
# 112: bus-wait wrappers test the SCU DMA slot before calling ScuBusWait, and
# SCU DMA ticks call the page handler behind the wrapper while ScuBusWait
# would return at once (scu.c, memory.c). Needs SCU_BUS_WAIT, SCU_CBUS_HALT
# and SCU_DMA_FAST
SCU_DMA_DIRECT ?= 0
# 110: SH-2/SCU writes to sound RAM are posted to the next sound job (or the
# owner's next sound access) with their 68000 catch-up cycles, in order,
# instead of waiting for the job and running the 68000 on the owner
# (Burning Rangers spun ~5 ms a frame on them; scsp.c, needs SOUND_CATCHUP)
SOUND_POSTED_WRITES ?= 0
# 110: up to 8 line jobs of sound queue up while MCIEB is 0 (no SCSP interrupt
# to the SH-2s can be raised): the owner waits only for room, at synced
# sound accesses and at frame end (Burning Rangers waited at half of all
# lines; scsp.c, sound_worker.c; needs SOUND_POSTED_WRITES and SOUND_STEAL)
SOUND_PIPELINE ?= 0
# 113: sound queue of 64 line jobs instead of 8, and the owner's sound waits
# logged by kind and by line (scsp.c; needs SOUND_PIPELINE)
SOUND_DEPTH64 ?= 0
# 101: VDP2 line scroll table read per interval group X/Y/zoom (vidsoft.c, Mednafen)
VDP2_LINE_SCROLL ?= 0
# 101: RBG coefficient table in the color RAM when RAMCTL CRKTE is set (vidshared, GPU shader)
VDP2_COEF_CRAM ?= 0
# 81: VDP2 packet and VDP1 state written to logs/pause-N-*.bin at each MENU pause (diagnosis)
PAUSE_DUMP ?= 0
# 102: game saves per game: saves/<game>.bkr (first copy from the shared backup.bin)
SAVE_PER_GAME ?= 0
# 102: 4 Mbit backup RAM cartridge saves/<game>.bcr for games without a RAM cartridge
BACKUP_CART ?= 0
# 102: .m3u multi-disc playlists in the game list, disc change from the pause screen
DISC_M3U ?= 0
# 0.3.1: CHD disc images (third_party/libretro-common rchd reader, MIT)
DISC_CHD ?= 0
# 0.3.1: FAT32 USB drive (games) through libfat + libmocha. Needs an SDK
# profile that has them (r51-wut1.9.1-sdl2.32.7-usb-20261028).
USB_FAT ?= 0
# 0.3.1: compiled-code map in 8-byte units (stores next to code stay on the fast path)
SETA_CODE_FINE ?= 0
# 0.3.1: diagnostic log: periodic samples of the code the emulation core runs (pc_sampler.cpp)
PC_SAMPLE ?= 0
# 0.3.1: IDLE_LOOPS also folds wait loops that store (same values every pass)
IDLE_WRITES ?= 0
SOUND_DIRECT ?= 0
# 102: direct sound mode keeps 80 ms buffered instead of 50 ms (sound_ax.c)
SOUND_DIRECT_DEEP ?= 0
VDP1_ASYNC ?= 0
VDP1_DIRTY ?= 0
VDP2_ASYNC ?= 0
VIDEO_PIPE ?= 0
SETA_STORE_RUNS ?= 0
PRESENTER_SHADER_INC ?=
VDP2_GPU ?= 0
VG_CHECK ?= 0
VG_ASYNC ?= 0
SH2_BOOST ?= 0
CACHE_PURGE4 ?= 0
SETA_LDC_IRQ ?= 0
SETA_CYCLES ?= 0
CART_AUTO ?= 0
VDP2_REJECTS ?= 0
POLL_LOOPS ?= 0
IDLE_LOOPS ?= 0
VDP1_EXACT ?= 0
SOUND_CORE ?= 0
SETA_CODE_MAP ?= 0
CD_SEEK ?= 0
DISC_AHEAD ?= 0
SCU_DMA_FAST ?= 0
SETA_DCACHE ?= 0
SLAVE_CORE ?= 0
SCU_DSP_DMA_NOW ?= 0
LOG_WORKER ?= 0
LOOP_COSTS ?= 0
CORE_LOAD ?= 0
GUI ?= 0
AUTOTEST ?= 0
ifeq ($(MATCH_TRACE),1)
ifneq ($(BIOS_PROBE),38)
$(error MATCH_TRACE requires BIOS_PROBE=38 and separate BUILD/DIST_SD/BUILD_PROFILE)
endif
ifneq ($(origin BUILD)$(origin DIST_SD)$(origin BUILD_PROFILE),command linecommand linecommand line)
$(error MATCH_TRACE requires explicit BUILD, DIST_SD and BUILD_PROFILE)
endif
ifeq ($(BUILD),build-wiiu-smpc)
$(error MATCH_TRACE must not overwrite the build38 directory)
endif
endif
ifneq ($(filter 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
ifneq ($(JIT_PROBE)$(SH2_PROBE)$(MEMORY_PROBE)$(IPC_PROBE)$(SCU_PROBE)$(INTBACK_PROBE)$(CART_PROBE),0000000)
$(error BIOS_PROBE e demais probes usam builds separados)
endif
ifneq ($(filter 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
ifneq ($(filter 35 36 37 38,$(BIOS_PROBE)),)
ifeq ($(BIOS_PROBE),38)
BUILD := build-wiiu-smpc
DIST_SD := dist-smpc/sd
BUILD_PROFILE := smpc-20261108
else ifeq ($(BIOS_PROBE),37)
BUILD := build-wiiu-input
DIST_SD := dist-input/sd
BUILD_PROFILE := input-20261108
else ifeq ($(BIOS_PROBE),36)
BUILD := build-wiiu-graphics
DIST_SD := dist-graphics/sd
BUILD_PROFILE := graphics-20261108
else
BUILD := build-wiiu-seta-core
DIST_SD := dist-seta-core/sd
BUILD_PROFILE := seta-core-20261107
endif
else ifeq ($(BIOS_PROBE),33)
BUILD := build-wiiu-event-exec
DIST_SD := dist-event-exec/sd
BUILD_PROFILE := event-exec-20261106
else ifeq ($(BIOS_PROBE),32)
BUILD := build-wiiu-native-exec
DIST_SD := dist-native-exec/sd
BUILD_PROFILE := native-exec-20261106
else ifeq ($(BIOS_PROBE),31)
BUILD := build-wiiu-cpu-cost
DIST_SD := dist-cpu-cost/sd
BUILD_PROFILE := cpu-cost-20261105
else ifeq ($(BIOS_PROBE),30)
BUILD := build-wiiu-structural-sh2
DIST_SD := dist-structural-sh2/sd
BUILD_PROFILE := structural-sh2-20261104
else ifeq ($(BIOS_PROBE),29)
BUILD := build-wiiu-source-cache
DIST_SD := dist-source-cache/sd
BUILD_PROFILE := source-cache-20261101
else ifeq ($(BIOS_PROBE),28)
BUILD := build-wiiu-sh2-fusion
DIST_SD := dist-sh2-fusion/sd
BUILD_PROFILE := sh2-fusion-20261031
else ifeq ($(BIOS_PROBE),27)
BUILD := build-wiiu-cpu-recovery
DIST_SD := dist-cpu-recovery/sd
BUILD_PROFILE := cpu-recovery-20261031
else ifeq ($(BIOS_PROBE),26)
BUILD := build-wiiu-renderer-resident
DIST_SD := dist-renderer-resident/sd
BUILD_PROFILE := renderer-resident-20261030
else ifeq ($(BIOS_PROBE),25)
BUILD := build-wiiu-memory-blocks
DIST_SD := dist-memory-blocks/sd
BUILD_PROFILE := memory-blocks-20261030
else ifeq ($(BIOS_PROBE),24)
BUILD := build-wiiu-native-loops
DIST_SD := dist-native-loops/sd
BUILD_PROFILE := native-loops-20261030
else ifeq ($(BIOS_PROBE),23)
BUILD := build-wiiu-native-blocks
DIST_SD := dist-native-blocks/sd
BUILD_PROFILE := native-blocks-20261029
else ifeq ($(BIOS_PROBE),22)
BUILD := build-wiiu-renderer-cache
DIST_SD := dist-renderer-cache/sd
BUILD_PROFILE := renderer-cache-20261028
else ifeq ($(BIOS_PROBE),21)
BUILD := build-wiiu-dispatcher-gx2
DIST_SD := dist-dispatcher-gx2/sd
BUILD_PROFILE := dispatcher-gx2-20261027
else ifeq ($(BIOS_PROBE),20)
BUILD := build-wiiu-vdp-bands
DIST_SD := dist-vdp-bands/sd
BUILD_PROFILE := vdp-bands-20261026
else ifeq ($(BIOS_PROBE),19)
BUILD := build-wiiu-video-guard
DIST_SD := dist-video-guard/sd
BUILD_PROFILE := video-guard-20261025
else ifeq ($(BIOS_PROBE),18)
BUILD := build-wiiu-display-fix
DIST_SD := dist-display-fix/sd
BUILD_PROFILE := display-fix-20261025
else
BUILD := build-wiiu-renderer
DIST_SD := dist-renderer/sd
BUILD_PROFILE := renderer-20261025
endif
CORE_PROFILE_OPTION := --profile --parallel-video --accelerated --batched-video --tile-cache --block-jit --disc-boot --trace-jit --trace-spans --gpu-compositor --vdp2-priority --boot-checkpoints $(if $(filter 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),--compositor-guard) $(if $(filter 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),--vdp2-bands) $(if $(filter 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),--dispatcher --gpu-pipeline) $(if $(filter 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),--render-cache) $(if $(filter 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),--compact-dispatch) $(if $(filter 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),--loop-dispatch) $(if $(filter 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),--memory-dispatch) $(if $(filter 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),--renderer26) $(if $(filter 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),--cpu-recovery) $(if $(filter 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),--sh2-fusion)
else ifeq ($(BIOS_PROBE),16)
BUILD := build-wiiu-rework
DIST_SD := dist-rework/sd
BUILD_PROFILE := rework-20261025
CORE_PROFILE_OPTION := --profile --parallel-video --accelerated --batched-video --tile-cache --block-jit --disc-boot --trace-jit --trace-spans --gpu-compositor --boot-checkpoints
else ifeq ($(BIOS_PROBE),15)
BUILD := build-wiiu-performance-fix
DIST_SD := dist-performance-fix/sd
BUILD_PROFILE := performance-fix-20261025
CORE_PROFILE_OPTION := --profile --parallel-video --accelerated --batched-video --tile-cache --block-jit --disc-boot --trace-jit --boot-checkpoints
else ifeq ($(BIOS_PROBE),14)
BUILD := build-wiiu-performance
DIST_SD := dist-performance/sd
BUILD_PROFILE := performance-20261025
CORE_PROFILE_OPTION := --profile --parallel-video --accelerated --batched-video --tile-cache --block-jit --disc-boot --trace-jit --gpu-compositor
else ifeq ($(BIOS_PROBE),13)
BUILD := build-wiiu-disc-boot
DIST_SD := dist-disc-boot/sd
BUILD_PROFILE := disc-boot-20261025
CORE_PROFILE_OPTION := --profile --parallel-video --accelerated --batched-video --tile-cache --block-jit --disc-boot
else ifeq ($(BIOS_PROBE),12)
BUILD := build-wiiu-bios-blocks
DIST_SD := dist-bios-blocks/sd
BUILD_PROFILE := bios-blocks-20261025
CORE_PROFILE_OPTION := --profile --parallel-video --accelerated --batched-video --tile-cache --block-jit
else ifeq ($(BIOS_PROBE),11)
BUILD := build-wiiu-bios-tiles
DIST_SD := dist-bios-tiles/sd
BUILD_PROFILE := bios-tiles-20261025
CORE_PROFILE_OPTION := --profile --parallel-video --accelerated --batched-video --tile-cache
else ifeq ($(BIOS_PROBE),10)
BUILD := build-wiiu-bios-batched
DIST_SD := dist-bios-batched/sd
BUILD_PROFILE := bios-batched-20261025
CORE_PROFILE_OPTION := --profile --parallel-video --accelerated --batched-video
else ifeq ($(BIOS_PROBE),9)
BUILD := build-wiiu-bios-accelerated
DIST_SD := dist-bios-accelerated/sd
BUILD_PROFILE := bios-accelerated-20261025
CORE_PROFILE_OPTION := --profile --parallel-video --accelerated
else ifeq ($(BIOS_PROBE),8)
BUILD := build-wiiu-bios-parallel
DIST_SD := dist-bios-parallel/sd
BUILD_PROFILE := bios-parallel-20261024
CORE_PROFILE_OPTION := --profile --parallel-video
else ifeq ($(BIOS_PROBE),7)
BUILD := build-wiiu-bios-gpu
DIST_SD := dist-bios-gpu/sd
BUILD_PROFILE := bios-gpu-20261024
CORE_PROFILE_OPTION := --profile
else ifeq ($(BIOS_PROBE),6)
BUILD := build-wiiu-bios-profile
DIST_SD := dist-bios-profile/sd
BUILD_PROFILE := bios-profile-20261024
CORE_PROFILE_OPTION := --profile
else ifeq ($(BIOS_PROBE),5)
BUILD := build-wiiu-bios-integration
DIST_SD := dist-bios-integration/sd
BUILD_PROFILE := bios-integration-20261024
else ifeq ($(BIOS_PROBE),4)
BUILD := build-wiiu-bios-scu-init
DIST_SD := dist-bios-scu-init/sd
BUILD_PROFILE := bios-scu-init-20261024
else ifeq ($(BIOS_PROBE),3)
BUILD := build-wiiu-bios-cache
DIST_SD := dist-bios-cache/sd
BUILD_PROFILE := bios-cache-20261024
else ifeq ($(BIOS_PROBE),2)
BUILD := build-wiiu-bios-ccr
DIST_SD := dist-bios-ccr/sd
BUILD_PROFILE := bios-ccr-20261024
else
BUILD := build-wiiu-bios
DIST_SD := dist-bios/sd
BUILD_PROFILE := bios-runner-20261024
endif
else ifneq ($(BIOS_PROBE),0)
$(error BIOS_PROBE deve ser 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20 ou 21)
else ifeq ($(CART_PROBE),1)
ifneq ($(JIT_PROBE)$(SH2_PROBE)$(MEMORY_PROBE)$(IPC_PROBE)$(SCU_PROBE)$(INTBACK_PROBE),000000)
$(error CART_PROBE e demais probes usam builds separados)
endif
BUILD := build-wiiu-cart
DIST_SD := dist-cart/sd
BUILD_PROFILE := saturn-cart-20261024
else ifneq ($(CART_PROBE),0)
$(error CART_PROBE deve ser 0 ou 1)
else ifeq ($(INTBACK_PROBE),1)
ifneq ($(JIT_PROBE)$(SH2_PROBE)$(MEMORY_PROBE)$(IPC_PROBE)$(SCU_PROBE),00000)
$(error INTBACK_PROBE e demais probes usam builds separados)
endif
BUILD := build-wiiu-intback
DIST_SD := dist-intback/sd
BUILD_PROFILE := saturn-intback-20261024
else ifneq ($(INTBACK_PROBE),0)
$(error INTBACK_PROBE deve ser 0 ou 1)
else ifeq ($(SCU_PROBE),1)
ifneq ($(JIT_PROBE)$(SH2_PROBE)$(MEMORY_PROBE)$(IPC_PROBE),0000)
$(error SCU_PROBE e demais probes usam builds separados)
endif
BUILD := build-wiiu-scu
DIST_SD := dist-scu/sd
BUILD_PROFILE := saturn-scu-20261024
else ifneq ($(SCU_PROBE),0)
$(error SCU_PROBE deve ser 0 ou 1)
else ifeq ($(IPC_PROBE),1)
ifneq ($(JIT_PROBE)$(SH2_PROBE)$(MEMORY_PROBE),000)
$(error IPC_PROBE e demais probes usam builds separados)
endif
BUILD := build-wiiu-ipc
DIST_SD := dist-ipc/sd
BUILD_PROFILE := saturn-ipc-20261024
else ifneq ($(IPC_PROBE),0)
$(error IPC_PROBE deve ser 0 ou 1)
else ifeq ($(MEMORY_PROBE),1)
ifneq ($(JIT_PROBE)$(SH2_PROBE),00)
$(error MEMORY_PROBE, SH2_PROBE e JIT_PROBE usam builds separados)
endif
BUILD := build-wiiu-memory
DIST_SD := dist-memory/sd
BUILD_PROFILE := saturn-memory-20261024
else ifneq ($(MEMORY_PROBE),0)
$(error MEMORY_PROBE deve ser 0 ou 1)
else ifeq ($(SH2_PROBE),1)
ifneq ($(JIT_PROBE),0)
$(error SH2_PROBE e JIT_PROBE usam builds separados)
endif
BUILD := build-wiiu-sh2
DIST_SD := dist-sh2/sd
BUILD_PROFILE := sh2-core-20261024
else ifneq ($(SH2_PROBE),0)
$(error SH2_PROBE deve ser 0 ou 1)
else ifeq ($(JIT_PROBE),3)
BUILD := build-wiiu-jit-cache
DIST_SD := dist-jit-cache/sd
BUILD_PROFILE := jit-cache-20261024
else ifeq ($(JIT_PROBE),2)
BUILD := build-wiiu-jit-abi
DIST_SD := dist-jit-abi/sd
BUILD_PROFILE := jit-abi-20261024
else ifeq ($(JIT_PROBE),1)
BUILD := build-wiiu-jit
DIST_SD := dist-jit/sd
BUILD_PROFILE := jit-probe-20261023
else ifeq ($(JIT_PROBE),0)
BUILD := build-wiiu
DIST_SD := dist/sd
BUILD_PROFILE := exit-fix-20261022
else
$(error JIT_PROBE deve ser 0, 1, 2 ou 3)
endif
ifeq ($(SETA_PROBE),1)
ifneq ($(BIOS_PROBE)$(JIT_PROBE)$(SH2_PROBE)$(MEMORY_PROBE)$(IPC_PROBE)$(SCU_PROBE)$(INTBACK_PROBE)$(CART_PROBE),00000000)
$(error SETA_PROBE is an isolated executable; other probes must be zero)
endif
BUILD := build-wiiu-seta-exec
DIST_SD := dist-seta-exec/sd
BUILD_PROFILE := seta-exec-20261107
endif
TARGET := $(abspath $(BUILD)/MercuryGX2)
SOURCES := src/main.cpp src/platform/wiiu/input.cpp src/platform/wiiu/video.cpp src/platform/wiiu/storage.cpp src/platform/framebuffer.cpp
ifneq ($(filter 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
SOURCES := $(filter-out src/main.cpp,$(SOURCES)) src/diagnostics/bios_integration_main.cpp src/diagnostics/bios_integration.cpp src/diagnostics/sha256.cpp
CORE_LIBRARY := $(BUILD)/core/libyabause.a
OBJECTS_EXTRA := $(BUILD)/src/core/integration/saturn_core.o
endif
ifneq ($(filter 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
OBJECTS_EXTRA += $(BUILD)/src/core/integration/perf.o
endif
ifneq ($(filter 1 2 3 4,$(BIOS_PROBE)),)
SOURCES += src/core/sh2/interpreter.cpp src/core/saturn/memory.cpp src/core/saturn/ram_cartridge.cpp src/core/saturn/dual_sh2.cpp src/core/saturn/smpc.cpp src/diagnostics/sha256.cpp src/diagnostics/bios_runner.cpp
endif
ifeq ($(CART_PROBE),1)
SOURCES += src/core/sh2/interpreter.cpp src/core/saturn/memory.cpp src/core/saturn/ram_cartridge.cpp src/core/saturn/dual_sh2.cpp src/core/saturn/smpc.cpp src/diagnostics/saturn_cart_probe.cpp
endif
ifeq ($(INTBACK_PROBE),1)
SOURCES += src/core/sh2/interpreter.cpp src/core/saturn/memory.cpp src/core/saturn/ram_cartridge.cpp src/core/saturn/dual_sh2.cpp src/core/saturn/smpc.cpp src/diagnostics/saturn_intback_probe.cpp
endif
ifeq ($(SCU_PROBE),1)
SOURCES += src/core/sh2/interpreter.cpp src/core/saturn/memory.cpp src/core/saturn/ram_cartridge.cpp src/core/saturn/dual_sh2.cpp src/core/saturn/smpc.cpp src/diagnostics/saturn_scu_probe.cpp
endif
ifeq ($(IPC_PROBE),1)
SOURCES += src/core/sh2/interpreter.cpp src/core/saturn/memory.cpp src/core/saturn/ram_cartridge.cpp src/core/saturn/dual_sh2.cpp src/core/saturn/smpc.cpp src/diagnostics/saturn_ipc_probe.cpp
endif
ifeq ($(MEMORY_PROBE),1)
SOURCES += src/core/sh2/interpreter.cpp src/core/saturn/memory.cpp src/core/saturn/ram_cartridge.cpp src/diagnostics/saturn_memory_probe.cpp
endif
ifeq ($(SH2_PROBE),1)
SOURCES += src/core/sh2/interpreter.cpp src/diagnostics/sh2_probe.cpp
endif
ifneq ($(filter 1 2 3,$(JIT_PROBE)),)
SOURCES += src/platform/wiiu/jit_probe.cpp
endif
ifneq ($(filter 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
SOURCES += src/platform/wiiu/gx2_presenter.cpp
endif
ifneq ($(filter 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
SOURCES += src/platform/wiiu/video_workers.cpp
endif
ifneq ($(filter 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
SOURCES += src/platform/wiiu/jit_arena.cpp src/platform/wiiu/vdp_gpu.cpp
OBJECTS_EXTRA += $(BUILD)/src/core/integration/sh2_jit.o $(BUILD)/src/core/integration/sh2_ppc_emit.o
endif
ifneq ($(filter 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
OBJECTS_EXTRA += $(BUILD)/src/core/integration/sh2_ppc_block.o
endif
ifneq ($(filter 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
SOURCES += src/diagnostics/boot_selection.cpp
OBJECTS_EXTRA += $(BUILD)/src/core/integration/disc_image.o
ifeq ($(DISC_CHD),1)
CHD_OPT ?= -O2
CHD_FLAGS := -DHAVE_RCHD_DEFLATE -DHAVE_RCHD_LZMA -DHAVE_RCHD_FLAC -DHAVE_RCHD_ZSTD -DHAVE_RFLAC -DHAVE_RZSTD \
	-isystem third_party/libretro-common/include -Ithird_party/libretro-common
CHD_SOURCES := third_party/libretro-common/formats/chd/rchd.c third_party/libretro-common/encodings/encoding_deflate.c \
	third_party/libretro-common/encodings/encoding_huffman.c third_party/libretro-common/encodings/encoding_rzstd.c \
	third_party/libretro-common/encodings/encoding_crc32.c third_party/libretro-common/encodings/encoding_xxh64.c \
	third_party/libretro-common/formats/7z/r7z_lzma.c third_party/libretro-common/formats/flac/rflac.c \
	third_party/libretro-common/mgx_cpu_features.c
OBJECTS_EXTRA += $(patsubst %.c,$(BUILD)/%.o,$(CHD_SOURCES))
# libretro-common (unchanged upstream files: no -Werror)
$(BUILD)/third_party/libretro-common/%.o: third_party/libretro-common/%.c
	@mkdir -p $(@D)
	$(CC) $(MACHDEP) -std=gnu99 $(CHD_OPT) -g -ffunction-sections -fdata-sections $(CHD_FLAGS) -c $< -o $@
endif
endif
ifneq ($(filter 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
OBJECTS_EXTRA += $(BUILD)/src/core/integration/sh2_ppc_trace.o
endif
ifneq ($(filter 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
SOURCES += src/platform/wiiu/boot_checkpoint.cpp
endif
ifneq ($(filter 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
OBJECTS_EXTRA += $(BUILD)/src/core/integration/sh2_dispatch_emit.o
endif
ifeq ($(SETA_PROBE),1)
SOURCES := $(filter-out src/main.cpp,$(SOURCES)) src/diagnostics/seta_probe_main.cpp src/diagnostics/seta_validation.cpp src/diagnostics/seta_benchmark.cpp src/diagnostics/sha256.cpp src/platform/wiiu/jit_arena.cpp src/core/sh2/interpreter.cpp
OBJECTS_EXTRA += $(BUILD)/src/core/seta/compiler.o $(BUILD)/src/core/seta/runtime.o $(BUILD)/src/core/seta/jit_code.o
endif
ifneq ($(filter 35 36 37 38,$(BIOS_PROBE)),)
OBJECTS_EXTRA := $(filter-out $(BUILD)/src/core/integration/sh2_%,$(OBJECTS_EXTRA))
OBJECTS_EXTRA += $(BUILD)/src/core/integration/seta_core.o $(BUILD)/src/core/seta/compiler.o $(BUILD)/src/core/seta/runtime.o $(BUILD)/src/core/seta/jit_code.o
endif
ifeq ($(SOUND),1)
OBJECTS_EXTRA += $(BUILD)/src/platform/wiiu/sound_ax.o $(BUILD)/src/core/integration/audio_stretch.o
endif
ifeq ($(VDP2_GPU),1)
# VDP2 drawn by GPU shaders (src/core/vdp2gpu, tools/build_vdp2_shaders.py).
SOURCES += src/platform/wiiu/vdp2_gpu.cpp
# C reference model: image checks of the GPU path on the console (and the
# VG_CHECK bench comparison with the CPU renderer).
OBJECTS_EXTRA += $(BUILD)/src/core/vdp2gpu/vdp2gpu_model.o
endif
ifeq ($(PC_SAMPLE),1)
SOURCES += src/platform/wiiu/pc_sampler.cpp
endif
ifeq ($(CORE_LOAD),1)
SOURCES += src/platform/wiiu/core_load.cpp
endif
ifeq ($(GUI),1)
# 71: menu (src/ui, platform-free; src/platform/wiiu/menu.cpp) instead of the text screen
SOURCES += src/ui/canvas.cpp src/ui/font.cpp src/ui/image.cpp src/ui/settings.cpp src/ui/catalog.cpp src/ui/logo.cpp src/ui/app.cpp src/platform/wiiu/menu.cpp
# 72: cover downloads (HTTPS with the vendored Mbed TLS, Mozilla roots embedded)
SOURCES += src/net/https.cpp src/net/cover_fetch.cpp src/net/update.cpp
MBEDTLS_FLAGS := -DMBEDTLS_CONFIG_FILE=\"net/mgx_mbedtls_config.h\" -Isrc -isystem third_party/mbedtls/include
MBEDTLS_OBJECTS := $(patsubst %.c,$(BUILD)/%.o,$(wildcard third_party/mbedtls/library/*.c))
OBJECTS_EXTRA += $(MBEDTLS_OBJECTS) $(BUILD)/cacert_pem.o
endif
OBJECTS := $(patsubst %.cpp,$(BUILD)/%.o,$(SOURCES)) $(OBJECTS_EXTRA)
ifneq ($(filter 2 3,$(JIT_PROBE)),)
SOURCES += src/platform/wiiu/jit_abi.cpp
OBJECTS += $(BUILD)/src/platform/wiiu/jit_abi.o $(BUILD)/src/platform/wiiu/jit_abi_call.o
endif
ifeq ($(JIT_PROBE),3)
OBJECTS += $(BUILD)/src/platform/wiiu/jit_cache_probe.o
endif

.PHONY: all clean doctor package
doctor:
	@bash tools/check_toolchain.sh
clean:
	rm -rf $(BUILD)

REQUESTED_GOALS := $(if $(MAKECMDGOALS),$(MAKECMDGOALS),all)
ifneq ($(filter-out clean doctor,$(REQUESTED_GOALS)),)
ifeq ($(wildcard $(DEVKITPRO)/wut/share/wut_rules),)
$(error SDK Wii U ausente: execute 'make doctor' e consulte docs/build.md)
endif
include $(DEVKITPRO)/wut/share/wut_rules

ifneq ($(filter 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
PROFILE21_FLAGS := -DMERCURYGX2_DISPATCHER=1 -DMERCURYGX2_GPU_PIPELINE=1
endif
ifneq ($(filter 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
PROFILE21_FLAGS += -DMERCURYGX2_RENDER_CACHE=1
endif
ifneq ($(filter 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
PROFILE21_FLAGS += -DMERCURYGX2_COMPACT_DISPATCH=1
endif
ifneq ($(filter 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
PROFILE21_FLAGS += -DMERCURYGX2_LOOP_DISPATCH=1
endif
ifneq ($(filter 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
PROFILE21_FLAGS += -DMERCURYGX2_MEMORY_DISPATCH=1
endif
ifneq ($(filter 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
PROFILE21_FLAGS += -DMERCURYGX2_RENDERER26=1
endif
ifneq ($(filter 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
PROFILE21_FLAGS += -DMERCURYGX2_CPU_RECOVERY=1
endif
ifneq ($(filter 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
PROFILE21_FLAGS += -DMERCURYGX2_SH2_FUSION=1
endif
CPPFLAGS := $(PROFILE21_FLAGS) -Isrc -I$(BUILD) -I$(WUT_ROOT)/include -D__WIIU__ -D__WUT__
ifneq ($(filter 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_STRUCTURAL_SH2=1 -DMERCURYGX2_SOURCE_CACHE=1
CORE_PROFILE_OPTION += --structural-sh2
MEMORY_OBSERVER := 1
endif
# Observer is opt-in; candidate29 connects its executable/video consumers.
ifeq ($(BIOS_PROBE),29)
CPPFLAGS += -DMERCURYGX2_SOURCE_CACHE=1
CORE_PROFILE_OPTION += --source-cache
MEMORY_OBSERVER := 1
endif
ifeq ($(MEMORY_OBSERVER),1)
CPPFLAGS += -DMERCURYGX2_MEMORY_OBSERVER=1
CORE_PROFILE_OPTION += --memory-observer
endif
ifneq ($(filter 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_DISC_BOOT=1
$(BUILD)/src/core/integration/disc_image.o: src/core/integration/disc_image.c src/core/integration/disc_image.h
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(MACHDEP) -std=gnu99 -O2 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections -DHAVE_STDINT_H -isystem third_party/yabause-core/src -c $< -o $@
endif
ifneq ($(filter 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_GPU_PRESENT=1
endif
ifneq ($(filter 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_PARALLEL_VIDEO=1 -DMERCURYGX2_FAST_SPRITES=1
endif
ifneq ($(filter 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_BLOCK_JIT=1
ifneq ($(filter 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_TRACE_JIT=1
endif
ifeq ($(BIOS_PROBE),14)
CPPFLAGS += -DMERCURYGX2_GPU_COMPOSITOR=1
endif
ifneq ($(filter 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_BOOT_CHECKPOINTS=1
endif
ifneq ($(filter 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_TRACE_SPANS=1 -DMERCURYGX2_GPU_COMPOSITOR=1 -DMERCURYGX2_COMPOSITOR_LINEAR=1
endif
ifneq ($(filter 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_VDP2_PRIORITY=1
ifneq ($(filter 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_VDP2_BANDS=1
endif
ifneq ($(filter 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_COMPOSITOR_GUARD=1
endif
ifeq ($(BIOS_PROBE),18)
CPPFLAGS += -DMERCURYGX2_DISPLAY_FIX=1
endif
endif
endif
ifneq ($(filter 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_TILE_CACHE=1
endif
ifneq ($(filter 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_GPU_BATCHED=1
endif
ifneq ($(filter 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_ACCELERATED=1
$(BUILD)/src/core/integration/sh2_jit.o $(BUILD)/src/core/integration/sh2_ppc_emit.o $(BUILD)/src/core/integration/sh2_ppc_block.o $(BUILD)/src/core/integration/sh2_ppc_trace.o $(BUILD)/src/core/integration/sh2_dispatch_emit.o: $(BUILD)/src/core/integration/%.o: src/core/integration/%.c $(CORE_LIBRARY)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(MACHDEP) -std=gnu99 -O2 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections -DHAVE_STDINT_H -isystem third_party/yabause-core/src -c $< -o $@
endif
ifneq ($(filter 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_PERF_ENABLED=1
$(BUILD)/src/core/integration/perf.o: src/core/integration/perf.c src/core/integration/perf.h src/core/integration/cpu_cost.h src/core/integration/cpu_cost.inc src/core/integration/match_trace.h src/core/integration/match_trace.inc
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(MACHDEP) -std=gnu99 -O2 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections -c $< -o $@
endif
ifneq ($(filter 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 35 36 37 38,$(BIOS_PROBE)),)
$(CORE_LIBRARY): FORCE
	python3 tools/build_yabause_core.py $(BUILD)/core --target wiiu --cc $(CC) --ar $(AR) $(CORE_PROFILE_OPTION)
$(BUILD)/src/core/integration/saturn_core.o: src/core/integration/saturn_core.c $(CORE_LIBRARY)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(MACHDEP) -std=gnu99 -O2 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections -DHAVE_STDINT_H -isystem third_party/yabause-core/src -c $< -o $@
endif
ifneq ($(filter 1 2 3 4,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_BIOS_PROBE=1
endif
ifneq ($(filter 2 3 4,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_BIOS_CCR=1
endif
ifneq ($(filter 3 4,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_BIOS_CACHE=1
endif
ifeq ($(BIOS_PROBE),4)
CPPFLAGS += -DMERCURYGX2_BIOS_SCU_INIT=1
endif
ifeq ($(CART_PROBE),1)
CPPFLAGS += -DMERCURYGX2_CART_PROBE=1
endif
ifeq ($(INTBACK_PROBE),1)
CPPFLAGS += -DMERCURYGX2_INTBACK_PROBE=1
endif
ifeq ($(SCU_PROBE),1)
CPPFLAGS += -DMERCURYGX2_SCU_PROBE=1
endif
ifeq ($(IPC_PROBE),1)
CPPFLAGS += -DMERCURYGX2_IPC_PROBE=1
endif
ifeq ($(MEMORY_PROBE),1)
CPPFLAGS += -DMERCURYGX2_MEMORY_PROBE=1
endif
ifeq ($(SH2_PROBE),1)
CPPFLAGS += -DMERCURYGX2_SH2_PROBE=1
endif
ifneq ($(filter 1 2 3,$(JIT_PROBE)),)
CPPFLAGS += -DMERCURYGX2_JIT_PROBE=1
endif
ifeq ($(JIT_PROBE),3)
CPPFLAGS += -DMERCURYGX2_JIT_CACHE=1
endif
ifneq ($(filter 2 3,$(JIT_PROBE)),)
CPPFLAGS += -DMERCURYGX2_JIT_ABI=1
$(BUILD)/jit_abi_blob.h: src/platform/wiiu/jit_abi_program.S tools/build_jit_blob.py
	@mkdir -p $(BUILD)
	python3 tools/build_jit_blob.py src/platform/wiiu/jit_abi_program.S $(BUILD)
$(BUILD)/src/platform/wiiu/jit_abi.o: $(BUILD)/jit_abi_blob.h
endif
CXXFLAGS := $(MACHDEP) -std=gnu++17 -O2 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections -fno-exceptions -fno-rtti
LDFLAGS := $(MACHDEP) $(RPXSPECS) -L$(WUT_ROOT)/lib -Wl,--gc-sections,-Map,$(TARGET).map

all: $(TARGET).wuhb
$(BUILD)/build_info.h: FORCE
	@mkdir -p $(BUILD)
	@python3 tools/build_info.py $@ $(BUILD_PROFILE)
.PHONY: FORCE
$(BUILD)/%.o: %.cpp $(BUILD)/build_info.h
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@
$(BUILD)/%.o: %.S $(BUILD)/build_info.h
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(MACHDEP) -g -MMD -MP -c $< -o $@
$(TARGET).elf: $(OBJECTS) $(CORE_LIBRARY)
	$(CXX) $(LDFLAGS) $(OBJECTS) $(CORE_LIBRARY) $(USB_LIBS) -lwut -lm -o $@
$(TARGET).rpx: $(TARGET).elf
	elf2rpl $< $@
$(TARGET).wuhb: $(TARGET).rpx assets/icon.png assets/tv.png assets/drc.png tools/package_wuhb.sh
	bash tools/package_wuhb.sh $< $@
package: $(TARGET).wuhb
	@mkdir -p $(DIST_SD)/wiiu/apps/MercuryGX2
	cp $(TARGET).wuhb $(DIST_SD)/wiiu/apps/MercuryGX2/
-include $(OBJECTS:.o=.d)
endif

ifeq ($(BIOS_PROBE),31)
CPPFLAGS += -DMERCURYGX2_CPU_COST=1
CORE_PROFILE_OPTION += --cpu-cost
endif

ifeq ($(BIOS_PROBE),33)
CPPFLAGS += -DMERCURYGX2_EVENT_EXEC=1
CORE_PROFILE_OPTION += --event-exec
endif
ifneq ($(filter 32 33 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_NATIVE_EXEC=1
CORE_PROFILE_OPTION += --native-exec
endif

ifneq ($(filter 1,$(SETA_PROBE))$(filter 35 36 37 38,$(BIOS_PROBE)),)
$(BUILD)/src/core/seta/compiler.o: src/core/seta/compiler.c src/core/seta/emit_ppc.inc src/core/seta/sh2.h src/core/seta/runtime.h src/core/seta/types.h src/core/seta/compiler.h
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(MACHDEP) -std=gnu99 -O2 -g -ffunction-sections -fdata-sections -MMD -MP -c $< -o $@
$(BUILD)/src/core/seta/runtime.o: src/core/seta/runtime.c src/core/seta/runtime.h src/core/seta/sh2.h src/core/seta/types.h src/core/seta/compiler.h
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(MACHDEP) -std=gnu99 -O2 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections -MMD -MP -c $< -o $@
$(BUILD)/src/core/seta/jit_code.o: src/core/seta/jit_code.S
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(MACHDEP) -Wa,-mregnames -g -c $< -o $@
endif

# Profile35 deliberately excludes the old SH2 dispatcher, guards and observer.
ifneq ($(filter 35 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS := $(filter-out -DMERCURYGX2_DISPATCHER=1 -DMERCURYGX2_COMPACT_DISPATCH=1 -DMERCURYGX2_LOOP_DISPATCH=1 -DMERCURYGX2_MEMORY_DISPATCH=1 -DMERCURYGX2_CPU_RECOVERY=1 -DMERCURYGX2_SH2_FUSION=1 -DMERCURYGX2_STRUCTURAL_SH2=1 -DMERCURYGX2_SOURCE_CACHE=1 -DMERCURYGX2_MEMORY_OBSERVER=1 -DMERCURYGX2_BLOCK_JIT=1 -DMERCURYGX2_TRACE_JIT=1 -DMERCURYGX2_TRACE_SPANS=1 -DMERCURYGX2_NATIVE_EXEC=1,$(CPPFLAGS)) -DMERCURYGX2_SETA_CORE=1
CORE_PROFILE_OPTION := --seta-core --profile --parallel-video --accelerated --batched-video --tile-cache --disc-boot --gpu-compositor --vdp2-priority --boot-checkpoints --compositor-guard --vdp2-bands --gpu-pipeline --render-cache --renderer26
$(BUILD)/src/core/integration/seta_core.o: src/core/integration/seta_core.c src/core/integration/idle_loop.h src/core/integration/delay_loop.h src/core/integration/slave_spec.inc src/core/integration/slave_thread.h $(CORE_LIBRARY)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(MACHDEP) -std=gnu99 -O2 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections -DHAVE_STDINT_H -isystem third_party/yabause-core/src -c $< -o $@
endif

ifneq ($(filter 36 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_GRAPHICS36=1
CORE_PROFILE_OPTION += --graphics36
endif

ifneq ($(filter 37 38,$(BIOS_PROBE)),)
CPPFLAGS += -DMERCURYGX2_INPUT37=1
LDFLAGS += -Wl,--wrap=SmpcReadByte
endif

ifeq ($(BIOS_PROBE),38)
CPPFLAGS += -DMERCURYGX2_SMPC38=1
CORE_PROFILE_OPTION += --smpc38
endif
ifeq ($(MATCH_TRACE),1)
CPPFLAGS += -DMERCURYGX2_MATCH_TRACE=1
endif
ifeq ($(PLAN_RUNS),1)
ifneq ($(MATCH_TRACE),1)
$(error PLAN_RUNS requires isolated MATCH_TRACE build for this experiment)
endif
CPPFLAGS += -DMERCURYGX2_PLAN_RUNS=1
CORE_PROFILE_OPTION += --plan-runs
endif
ifeq ($(COMPOSE_SPANS),1)
ifneq ($(MATCH_TRACE),1)
$(error COMPOSE_SPANS requires isolated MATCH_TRACE build for this experiment)
endif
CPPFLAGS += -DMERCURYGX2_COMPOSE_SPANS=1
CORE_PROFILE_OPTION += --compose-spans
endif
ifeq ($(TILE_LINKS),1)
ifneq ($(MATCH_TRACE)$(PLAN_RUNS),11)
$(error TILE_LINKS requires the isolated MATCH_TRACE build with PLAN_RUNS)
endif
CPPFLAGS += -DMERCURYGX2_TILE_LINKS=1
CORE_PROFILE_OPTION += --tile-links
endif
ifeq ($(CELL_MEMO),1)
ifneq ($(TILE_LINKS),1)
$(error CELL_MEMO requires TILE_LINKS)
endif
CPPFLAGS += -DMERCURYGX2_CELL_MEMO=1
CORE_PROFILE_OPTION += --feature CELL_MEMO
endif
ifeq ($(FRAME_SKIP),1)
ifneq ($(MATCH_TRACE),1)
$(error FRAME_SKIP requires isolated MATCH_TRACE build)
endif
CPPFLAGS += -DMERCURYGX2_FRAME_SKIP=1
CORE_PROFILE_OPTION += --feature FRAME_SKIP
endif
ifeq ($(SPRITE_DIRECT),1)
ifneq ($(COMPOSE_SPANS)$(FRAME_SKIP),11)
$(error SPRITE_DIRECT requires COMPOSE_SPANS and FRAME_SKIP)
endif
CPPFLAGS += -DMERCURYGX2_SPRITE_DIRECT=1
CORE_PROFILE_OPTION += --feature SPRITE_DIRECT
endif
ifeq ($(VRAM_TRACK),1)
ifneq ($(TILE_LINKS),1)
$(error VRAM_TRACK requires TILE_LINKS)
endif
CPPFLAGS += -DMERCURYGX2_VRAM_TRACK=1
CORE_PROFILE_OPTION += --feature VRAM_TRACK
endif
ifeq ($(SETA_FASTPATH),1)
ifneq ($(FAST_RAM)$(MATCH_TRACE),11)
$(error SETA_FASTPATH requires FAST_RAM in the isolated MATCH_TRACE build)
endif
CPPFLAGS += -DMERCURYGX2_SETA_FASTPATH=1
endif
ifeq ($(SETA_DEVICE_READ),1)
ifneq ($(SETA_FASTPATH),1)
$(error SETA_DEVICE_READ requires SETA_FASTPATH)
endif
CPPFLAGS += -DMERCURYGX2_SETA_DEVICE_READ=1
endif
ifeq ($(CELL_NAMES),1)
ifneq ($(CELL_PAGES),1)
$(error CELL_NAMES refines CELL_PAGES)
endif
CPPFLAGS += -DMERCURYGX2_CELL_NAMES=1
CORE_PROFILE_OPTION += --feature CELL_NAMES
endif
ifeq ($(CDDA_RESET),1)
CPPFLAGS += -DMERCURYGX2_CDDA_RESET=1
CORE_PROFILE_OPTION += --feature CDDA_RESET
endif
ifeq ($(CS2_WORD_DATA),1)
CPPFLAGS += -DMERCURYGX2_CS2_WORD_DATA=1
CORE_PROFILE_OPTION += --feature CS2_WORD_DATA
endif
ifeq ($(SCSP_EGHOLD),1)
CPPFLAGS += -DMERCURYGX2_SCSP_EGHOLD=1
CORE_PROFILE_OPTION += --feature SCSP_EGHOLD
endif
ifeq ($(SH2_BOOST),1)
CPPFLAGS += -DMERCURYGX2_SH2_BOOST=1
CORE_PROFILE_OPTION += --feature SH2_BOOST
endif
ifeq ($(VG_ASYNC),1)
ifneq ($(VDP2_GPU),1)
$(error VG_ASYNC moves the describe pass of VDP2_GPU)
endif
endif
ifeq ($(VDP2_GPU),1)
ifeq ($(VDP2_ASYNC),1)
$(error VDP2_GPU replaces VDP2_ASYNC: the VDP2 is drawn by the GPU)
endif
CPPFLAGS += -DMERCURYGX2_VG=1 -DMERCURYGX2_VDP2_GPU=1 -DMERCURYGX2_VDP2_SHADERS_H=\"$(abspath $(BUILD))/vdp2gpu_shaders.h\"
CORE_PROFILE_OPTION += --feature VG --feature VDP2_GPU
ifeq ($(VG_CHECK),1)
ifneq ($(AUTOTEST),1)
$(error VG_CHECK is an AUTOTEST (Cemu bench) mode)
endif
CPPFLAGS += -DMERCURYGX2_VG_CHECK=1
CORE_PROFILE_OPTION += --feature VG_CHECK
endif
ifeq ($(VG_ASYNC),1)
ifeq ($(VG_CHECK),1)
$(error VG_ASYNC: the VG_CHECK bench draws with the CPU renderer at VBLANK-OUT)
endif
ifneq ($(VDP1_ASYNC),1)
$(error VG_ASYNC uses the VDP1_ASYNC worker slots)
endif
CPPFLAGS += -DMERCURYGX2_VG_ASYNC=1
CORE_PROFILE_OPTION += --feature VG_ASYNC
endif
$(BUILD)/src/core/vdp2gpu/vdp2gpu_model.o: src/core/vdp2gpu/vdp2gpu_model.c src/core/vdp2gpu/vdp2gpu_pixel.inc src/core/vdp2gpu/vdp2gpu_layout.h src/core/vdp2gpu/vdp2gpu.h
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(MACHDEP) -DVG_MODEL_EMBED=1 -std=gnu99 -O2 -g -fwrapv -Wall -ffunction-sections -fdata-sections -c $< -o $@
$(BUILD)/src/platform/wiiu/vdp2_gpu.o: $(BUILD)/vdp2gpu_shaders.h
$(BUILD)/vdp2gpu_shaders.h: src/core/vdp2gpu/vdp2gpu_pixel.inc src/core/vdp2gpu/vdp2gpu_layout.h tools/build_vdp2_shaders.py
	@mkdir -p $(dir $@)
	python3 tools/build_vdp2_shaders.py $@ $(if $(CAFEGLSL),--compiler $(CAFEGLSL)) $(if $(filter 1,$(AUTOTEST)),--debug-paths)
endif
ifneq ($(PRESENTER_SHADER_INC),)
CPPFLAGS += -DMERCURYGX2_PRESENTER_SHADER_INC=\"$(abspath $(PRESENTER_SHADER_INC))\"
endif
ifeq ($(SETA_STORE_RUNS),1)
CPPFLAGS += -DMERCURYGX2_SETA_STORE_RUNS=1
endif
ifeq ($(SETA_CODE_MAP),1)
CPPFLAGS += -DMERCURYGX2_SETA_CODE_MAP=1
endif
ifeq ($(VIDEO_PIPE),1)
ifneq ($(VDP2_ASYNC),1)
$(error VIDEO_PIPE requires VDP2_ASYNC)
endif
CPPFLAGS += -DMERCURYGX2_VIDEO_PIPE=1
CORE_PROFILE_OPTION += --feature VIDEO_PIPE
endif
ifeq ($(VDP2_ASYNC),1)
ifneq ($(VDP1_DIRTY),1)
$(error VDP2_ASYNC requires VDP1_DIRTY and VDP1_ASYNC)
endif
CPPFLAGS += -DMERCURYGX2_VDP2_ASYNC=1
CORE_PROFILE_OPTION += --feature VDP2_ASYNC
endif
ifeq ($(VDP1_DIRTY),1)
ifneq ($(VDP1_ASYNC),1)
$(error VDP1_DIRTY requires VDP1_ASYNC)
endif
CPPFLAGS += -DMERCURYGX2_VDP1_DIRTY=1
CORE_PROFILE_OPTION += --feature VDP1_DIRTY
endif
ifeq ($(VDP1_ASYNC),1)
CPPFLAGS += -DMERCURYGX2_VDP1_ASYNC=1
CORE_PROFILE_OPTION += --feature VDP1_ASYNC
endif
ifeq ($(SCU_DSP_IDLE),1)
CPPFLAGS += -DMERCURYGX2_SCU_DSP_IDLE=1
CORE_PROFILE_OPTION += --feature SCU_DSP_IDLE
endif
ifeq ($(VG_CORE0),1)
ifneq ($(VG_ASYNC),1)
$(error VG_CORE0 moves the VG_ASYNC job)
endif
CPPFLAGS += -DMERCURYGX2_VG_CORE0=1
endif
# 79: when the sound worker has not started the posted scanline job (the
# describe job of VG_CORE0 preempts it on core 0), the owner runs it itself
ifeq ($(SOUND_STEAL),1)
ifneq ($(SOUND_CORE),1)
$(error SOUND_STEAL needs SOUND_CORE)
endif
CPPFLAGS += -DMERCURYGX2_SOUND_STEAL=1
CORE_PROFILE_OPTION += --feature SOUND_STEAL
endif
# 79: SCU DSP DMA leaves RA0/WA0 at the address after the transfer (Mednafen);
# Yabause's table made Marvel's DSP output creep over its VDP1 queue pointer
ifeq ($(DSP_DMA_REGS),1)
CPPFLAGS += -DMERCURYGX2_DSP_DMA_REGS=1
CORE_PROFILE_OPTION += --feature DSP_DMA_REGS
endif
# 76: byte writes to VDP2 registers merge into the register word (dropped upstream; Resident Evil menu text)
ifeq ($(VDP2_BYTE_WRITE),1)
CPPFLAGS += -DMERCURYGX2_VDP2_BYTE_WRITE=1
CORE_PROFILE_OPTION += --feature VDP2_BYTE_WRITE
endif
# 76: sprite priorities / color calculation ratios read per line (Resident Evil menu text)
ifeq ($(SPRITE_LINE_PRIO),1)
CPPFLAGS += -DMERCURYGX2_SPRITE_LINE_PRIO=1
CORE_PROFILE_OPTION += --feature SPRITE_LINE_PRIO
endif
# 77: CD seek by FAD finds the track among all of them (Die Hard Arcade music)
ifeq ($(CD_SEEK_FAD),1)
CPPFLAGS += -DMERCURYGX2_CD_SEEK_FAD=1
CORE_PROFILE_OPTION += --feature CD_SEEK_FAD
endif
ifeq ($(SCSP_IRQ_LEVEL),1)
CPPFLAGS += -DMERCURYGX2_SCSP_IRQ_LEVEL=1
CORE_PROFILE_OPTION += --feature SCSP_IRQ_LEVEL
endif
ifeq ($(SCSP_DSP),1)
CPPFLAGS += -DMERCURYGX2_SCSP_DSP=1
CORE_PROFILE_OPTION += --feature SCSP_DSP
endif
ifeq ($(VG_SPLIT),1)
CPPFLAGS += -DMERCURYGX2_VG_SPLIT=1
CORE_PROFILE_OPTION += --feature VG_SPLIT
endif
ifeq ($(PC_SAMPLE),1)
CPPFLAGS += -DMERCURYGX2_PC_SAMPLE=1
endif
ifeq ($(IDLE_WRITES),1)
ifneq ($(IDLE_LOOPS),1)
$(error IDLE_WRITES needs IDLE_LOOPS=1)
endif
CPPFLAGS += -DMERCURYGX2_IDLE_WRITES=1
endif
ifeq ($(SETA_CODE_FINE),1)
ifneq ($(SETA_CODE_MAP),1)
$(error SETA_CODE_FINE needs SETA_CODE_MAP=1)
endif
CPPFLAGS += -DMERCURYGX2_SETA_CODE_FINE=1
endif
ifeq ($(USB_FAT),1)
ifeq ($(wildcard $(WUT_ROOT)/usr/lib/libmocha.a $(WUT_ROOT)/usr/lib/libfat.a),)
$(error USB_FAT needs libfat and libmocha in $$WUT_ROOT/usr (see third_party/usb-libraries/README.md))
endif
CPPFLAGS += -DMERCURYGX2_USB_FAT=1 -isystem $(WUT_ROOT)/usr/include
USB_LIBS := -L$(WUT_ROOT)/usr/lib -lfat -lmocha
endif
ifeq ($(DISC_CHD),1)
CPPFLAGS += -DMERCURYGX2_DISC_CHD=1 -isystem third_party/libretro-common/include
endif
ifeq ($(PAUSE_DUMP),1)
CPPFLAGS += -DMERCURYGX2_PAUSE_DUMP=1
endif
ifeq ($(SAVE_PER_GAME),1)
CPPFLAGS += -DMERCURYGX2_SAVE_PER_GAME=1
endif
ifeq ($(BACKUP_CART),1)
CPPFLAGS += -DMERCURYGX2_BACKUP_CART=1
endif
ifeq ($(DISC_M3U),1)
CPPFLAGS += -DMERCURYGX2_DISC_M3U=1
endif
ifeq ($(VDP1_SWAP_JOIN),1)
CPPFLAGS += -DMERCURYGX2_VDP1_SWAP_JOIN=1
CORE_PROFILE_OPTION += --feature VDP1_SWAP_JOIN
endif
ifeq ($(VDP1_BUDGET),1)
CPPFLAGS += -DMERCURYGX2_VDP1_BUDGET=1
CORE_PROFILE_OPTION += --feature VDP1_BUDGET
endif
ifeq ($(VDP1_LATE_READ),1)
# 98: the VDP1 reads its command table while it draws (vdp1.c)
CPPFLAGS += -DMERCURYGX2_VDP1_LATE_READ=1
CORE_PROFILE_OPTION += --feature VDP1_LATE_READ
endif
ifeq ($(VDP2_VBLANK_LINES),1)
CPPFLAGS += -DMERCURYGX2_VDP2_VBLANK_LINES=1
CORE_PROFILE_OPTION += --feature VDP2_VBLANK_LINES
endif
ifeq ($(SCU_DSTA_LEVELS),1)
CPPFLAGS += -DMERCURYGX2_SCU_DSTA_LEVELS=1
CORE_PROFILE_OPTION += --feature SCU_DSTA_LEVELS
endif
ifeq ($(SCU_BUS_WAIT),1)
CPPFLAGS += -DMERCURYGX2_SCU_BUS_WAIT=1
CORE_PROFILE_OPTION += --feature SCU_BUS_WAIT
endif
ifeq ($(SCU_CBUS_HALT),1)
CPPFLAGS += -DMERCURYGX2_SCU_CBUS_HALT=1
CORE_PROFILE_OPTION += --feature SCU_CBUS_HALT
endif
ifeq ($(SCU_DSP_SYNC),1)
CPPFLAGS += -DMERCURYGX2_SCU_DSP_SYNC=1
CORE_PROFILE_OPTION += --feature SCU_DSP_SYNC
endif
ifeq ($(SCU_DSP_LOOP_EXACT),1)
CPPFLAGS += -DMERCURYGX2_SCU_DSP_LOOP_EXACT=1
CORE_PROFILE_OPTION += --feature SCU_DSP_LOOP_EXACT
endif
ifeq ($(SCSP_LERP),1)
CPPFLAGS += -DMERCURYGX2_SCSP_LERP=1
CORE_PROFILE_OPTION += --feature SCSP_LERP
endif
ifeq ($(SCSP_LOOP_EXACT),1)
CPPFLAGS += -DMERCURYGX2_SCSP_LOOP_EXACT=1
CORE_PROFILE_OPTION += --feature SCSP_LOOP_EXACT
endif
ifeq ($(SCSP_OUT_LEVEL),1)
CPPFLAGS += -DMERCURYGX2_SCSP_OUT_LEVEL=1
CORE_PROFILE_OPTION += --feature SCSP_OUT_LEVEL
endif
ifeq ($(SCSP_FNS_BIT10),1)
CPPFLAGS += -DMERCURYGX2_SCSP_FNS_BIT10=1
CORE_PROFILE_OPTION += --feature SCSP_FNS_BIT10
endif
ifeq ($(CS2_SOFT_RESET),1)
CPPFLAGS += -DMERCURYGX2_CS2_SOFT_RESET=1
CORE_PROFILE_OPTION += --feature CS2_SOFT_RESET
endif
ifeq ($(FETCH_SOUND_RAM),1)
CPPFLAGS += -DMERCURYGX2_FETCH_SOUND_RAM=1
CORE_PROFILE_OPTION += --feature FETCH_SOUND_RAM
endif
ifeq ($(SOUND_CATCHUP),1)
CPPFLAGS += -DMERCURYGX2_SOUND_CATCHUP=1
CORE_PROFILE_OPTION += --feature SOUND_CATCHUP
endif
ifeq ($(VDP1_ERASE_EXACT),1)
CPPFLAGS += -DMERCURYGX2_VDP1_ERASE_EXACT=1
CORE_PROFILE_OPTION += --feature VDP1_ERASE_EXACT
endif
ifeq ($(SETA_ARENA16),1)
CPPFLAGS += -DMERCURYGX2_SETA_ARENA16=1
endif
ifeq ($(SETA_REUSE),1)
CPPFLAGS += -DMERCURYGX2_SETA_REUSE=1
endif
ifeq ($(SETA_VERSIONS),1)
ifneq ($(SETA_REUSE),1)
$(error SETA_VERSIONS needs SETA_REUSE)
endif
CPPFLAGS += -DMERCURYGX2_SETA_VERSIONS=1
endif
ifeq ($(SINIT_PENDING),1)
CPPFLAGS += -DMERCURYGX2_SINIT_PENDING=1
CORE_PROFILE_OPTION += --feature SINIT_PENDING
endif
ifeq ($(CACHE_RAM_FETCH),1)
CPPFLAGS += -DMERCURYGX2_CACHE_RAM_FETCH=1
CORE_PROFILE_OPTION += --feature CACHE_RAM_FETCH
endif
ifeq ($(VDP1_LANE_SPAN),1)
ifneq ($(VDP1_LANES),1)
$(error VDP1_LANE_SPAN needs VDP1_LANES)
endif
CPPFLAGS += -DMERCURYGX2_VDP1_LANE_SPAN=1
CORE_PROFILE_OPTION += --feature VDP1_LANE_SPAN
endif
ifeq ($(SOUND_HELPER),1)
ifneq ($(SOUND_STEAL),1)
$(error SOUND_HELPER needs SOUND_STEAL)
endif
CPPFLAGS += -DMERCURYGX2_SOUND_HELPER=1
CORE_PROFILE_OPTION += --feature SOUND_HELPER
endif
ifeq ($(RESET_TRACE),1)
CPPFLAGS += -DMERCURYGX2_RESET_TRACE=1
CORE_PROFILE_OPTION += --feature RESET_TRACE
endif
ifeq ($(SH2_DMA_AHEAD),1)
CPPFLAGS += -DMERCURYGX2_SH2_DMA_AHEAD=1
CORE_PROFILE_OPTION += --feature SH2_DMA_AHEAD
endif
ifeq ($(INTERLACE_FIELD),1)
CPPFLAGS += -DMERCURYGX2_INTERLACE_FIELD=1
CORE_PROFILE_OPTION += --feature INTERLACE_FIELD
endif
ifeq ($(M68K_FAST_MEM),1)
CPPFLAGS += -DMERCURYGX2_M68K_FAST_MEM=1
CORE_PROFILE_OPTION += --feature M68K_FAST_MEM
endif
ifeq ($(M68K_SCAN_FOLD),1)
CPPFLAGS += -DMERCURYGX2_M68K_SCAN_FOLD=1
CORE_PROFILE_OPTION += --feature M68K_SCAN_FOLD
endif
ifeq ($(VDP1_MID),1)
ifneq ($(VDP1_EXACT),1)
$(error VDP1_MID=1 needs VDP1_EXACT=1)
endif
CPPFLAGS += -DMERCURYGX2_VDP1_MID=1
CORE_PROFILE_OPTION += --feature VDP1_MID
endif
ifeq ($(SCU_DMA_DIRECT),1)
ifneq ($(SCU_BUS_WAIT)$(SCU_CBUS_HALT)$(SCU_DMA_FAST),111)
$(error SCU_DMA_DIRECT=1 needs SCU_BUS_WAIT=1 SCU_CBUS_HALT=1 SCU_DMA_FAST=1)
endif
CPPFLAGS += -DMERCURYGX2_SCU_DMA_DIRECT=1
CORE_PROFILE_OPTION += --feature SCU_DMA_DIRECT
endif
ifeq ($(POLL_MEMO),1)
ifneq ($(POLL_LOOPS),1)
$(error POLL_MEMO=1 needs POLL_LOOPS=1)
endif
CPPFLAGS += -DMERCURYGX2_POLL_MEMO=1
endif
ifeq ($(SCSP_DSP_FAST),1)
ifneq ($(SCSP_DSP),1)
$(error SCSP_DSP_FAST=1 needs SCSP_DSP=1)
endif
CPPFLAGS += -DMERCURYGX2_SCSP_DSP_FAST=1
CORE_PROFILE_OPTION += --feature SCSP_DSP_FAST
endif
ifeq ($(SOUND_POSTED_WRITES),1)
ifneq ($(SOUND_CORE)$(SOUND_CATCHUP),11)
$(error SOUND_POSTED_WRITES=1 requires SOUND_CORE=1 SOUND_CATCHUP=1)
endif
CPPFLAGS += -DMERCURYGX2_SOUND_POSTED_WRITES=1
CORE_PROFILE_OPTION += --feature SOUND_POSTED_WRITES
endif
ifeq ($(SOUND_PIPELINE),1)
ifneq ($(SOUND_POSTED_WRITES)$(SOUND_STEAL),11)
$(error SOUND_PIPELINE=1 requires SOUND_POSTED_WRITES=1 SOUND_STEAL=1)
endif
CPPFLAGS += -DMERCURYGX2_SOUND_PIPELINE=1
CORE_PROFILE_OPTION += --feature SOUND_PIPELINE
endif
ifeq ($(VG_SOUND_DRAIN),1)
ifneq ($(SOUND_CORE)$(VG_SPLIT),11)
$(error VG_SOUND_DRAIN needs SOUND_CORE and VG_SPLIT)
endif
CPPFLAGS += -DMERCURYGX2_VG_SOUND_DRAIN=1
CORE_PROFILE_OPTION += --feature VG_SOUND_DRAIN
endif
ifeq ($(SOUND_YIELD),1)
ifneq ($(SOUND_STEAL),1)
$(error SOUND_YIELD needs SOUND_STEAL)
endif
CPPFLAGS += -DMERCURYGX2_SOUND_YIELD=1
CORE_PROFILE_OPTION += --feature SOUND_YIELD
endif
ifeq ($(SOUND_DEPTH64),1)
ifneq ($(SOUND_PIPELINE),1)
$(error SOUND_DEPTH64 needs SOUND_PIPELINE)
endif
CPPFLAGS += -DMERCURYGX2_SOUND_DEPTH64=1
CORE_PROFILE_OPTION += --feature SOUND_DEPTH64
endif
ifeq ($(SCU_DMA_BUS_CHECK),1)
CPPFLAGS += -DMERCURYGX2_SCU_DMA_BUS_CHECK=1
CORE_PROFILE_OPTION += --feature SCU_DMA_BUS_CHECK
endif
ifeq ($(VDP2_LINE_SCROLL),1)
CPPFLAGS += -DMERCURYGX2_VDP2_LINE_SCROLL=1
CORE_PROFILE_OPTION += --feature VDP2_LINE_SCROLL
endif
ifeq ($(VDP2_COEF_CRAM),1)
CPPFLAGS += -DMERCURYGX2_VDP2_COEF_CRAM=1
CORE_PROFILE_OPTION += --feature VDP2_COEF_CRAM
endif
ifeq ($(POLL_COUNT),1)
CPPFLAGS += -DMERCURYGX2_POLL_COUNT=1
endif
ifeq ($(SETA_WAITS),1)
CPPFLAGS += -DMERCURYGX2_SETA_WAITS=1
endif
ifeq ($(SETA_RAM_WAITS),1)
CPPFLAGS += -DMERCURYGX2_SETA_RAM_WAITS=1
endif
ifeq ($(SCSP_REG_BE),1)
CPPFLAGS += -DMERCURYGX2_SCSP_REG_BE=1
CORE_PROFILE_OPTION += --feature SCSP_REG_BE
endif
ifeq ($(SCSP_TRACE),1)
CPPFLAGS += -DMERCURYGX2_SCSP_TRACE=1
CORE_PROFILE_OPTION += --feature SCSP_TRACE
endif
# 77: automatic VDP1 plot only after a frame change (Mednafen; Resident Evil camera changes)
ifeq ($(VDP1_DRAW_ON_SWAP),1)
CPPFLAGS += -DMERCURYGX2_VDP1_DRAW_ON_SWAP=1
CORE_PROFILE_OPTION += --feature VDP1_DRAW_ON_SWAP
endif
# 77: VDP1 drawing as two lanes (rows split) on core 2 and core 0
ifeq ($(VDP1_LANES),1)
ifneq ($(VDP1_ASYNC),1)
$(error VDP1_LANES splits the VDP1_ASYNC job)
endif
CPPFLAGS += -DMERCURYGX2_VDP1_LANES=1
CORE_PROFILE_OPTION += --feature VDP1_LANES
endif
# test-only (Cemu bench): every two-lane draw redrawn as one lane and compared (log VDP1 LANES VERIFY)
ifeq ($(VDP1_LANES_VERIFY),1)
CPPFLAGS += -DMERCURYGX2_VDP1_LANES_VERIFY=1
CORE_PROFILE_OPTION += --feature VDP1_LANES_VERIFY
endif
# 79: sound straight to AX at full speed (rate kept by the AX resampler), time stretch only when slower
ifeq ($(SOUND_DIRECT),1)
ifneq ($(SOUND),1)
$(error SOUND_DIRECT needs SOUND)
endif
CPPFLAGS += -DMERCURYGX2_SOUND_DIRECT=1
endif
ifeq ($(SOUND_DIRECT_DEEP),1)
ifneq ($(SOUND_DIRECT),1)
$(error SOUND_DIRECT_DEEP needs SOUND_DIRECT)
endif
CPPFLAGS += -DSOUND_DIRECT_TARGET=3528 -DSOUND_DIRECT_MAX=5120
endif
ifeq ($(VDP1_FIELD_SKIP),1)
ifneq ($(VDP1_EXACT),1)
$(error VDP1_FIELD_SKIP is a VDP1_EXACT path)
endif
CPPFLAGS += -DMERCURYGX2_VDP1_FIELD_SKIP=1
CORE_PROFILE_OPTION += --feature VDP1_FIELD_SKIP
endif
ifeq ($(DSP_IDLE_DMA),1)
ifneq ($(SCU_DSP_IDLE),1)
$(error DSP_IDLE_DMA requires SCU_DSP_IDLE=1)
endif
CPPFLAGS += -DMERCURYGX2_DSP_IDLE_DMA=1
CORE_PROFILE_OPTION += --feature DSP_IDLE_DMA
endif
ifeq ($(CACHE_PURGE4),1)
CPPFLAGS += -DMERCURYGX2_CACHE_PURGE4=1
CORE_PROFILE_OPTION += --feature CACHE_PURGE4
endif
ifeq ($(SOUND),1)
ifneq ($(MATCH_TRACE),1)
$(error SOUND is defined for the isolated MATCH_TRACE build)
endif
CPPFLAGS += -DMERCURYGX2_SOUND=1
$(BUILD)/src/platform/wiiu/sound_ax.o: src/platform/wiiu/sound_ax.c src/core/integration/sound_ax.h $(CORE_LIBRARY)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(MACHDEP) -std=gnu99 -O2 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections -DHAVE_STDINT_H -Isrc -isystem third_party/yabause-core/src -c $< -o $@
$(BUILD)/src/core/integration/audio_stretch.o: src/core/integration/audio_stretch.c src/core/integration/audio_stretch.h
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(MACHDEP) -std=gnu99 -O2 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections -c $< -o $@
endif
ifeq ($(CELL_PAGES),1)
ifneq ($(CELL_MEMO),1)
$(error CELL_PAGES refines CELL_MEMO)
endif
CPPFLAGS += -DMERCURYGX2_CELL_PAGES=1
CORE_PROFILE_OPTION += --feature CELL_PAGES
endif
ifeq ($(LOG_UDP_FALLBACK),1)
CPPFLAGS += -DMERCURYGX2_LOG_UDP_FALLBACK=1
endif
ifeq ($(QUAD_TABLES),1)
ifneq ($(MATCH_TRACE),1)
$(error QUAD_TABLES is defined for the isolated MATCH_TRACE build)
endif
CPPFLAGS += -DMERCURYGX2_QUAD_TABLES=1
endif
ifeq ($(SETA_LINKS),1)
ifneq ($(SETA_DEVICE_READ),1)
$(error SETA_LINKS requires SETA_DEVICE_READ (and so SETA_FASTPATH))
endif
CPPFLAGS += -DMERCURYGX2_SETA_LINKS=1
endif
ifeq ($(SETA_LDC_IRQ),1)
CPPFLAGS += -DMERCURYGX2_SETA_LDC_IRQ=1
endif
ifeq ($(SETA_CYCLES),1)
CPPFLAGS += -DMERCURYGX2_SETA_CYCLES=1
endif
ifeq ($(CART_AUTO),1)
CPPFLAGS += -DMERCURYGX2_CART_AUTO=1
endif
ifeq ($(VDP2_REJECTS),1)
CPPFLAGS += -DMERCURYGX2_VDP2_REJECTS=1
endif
ifeq ($(POLL_LOOPS),1)
CPPFLAGS += -DMERCURYGX2_POLL_LOOPS=1
endif
ifeq ($(IDLE_LOOPS),1)
CPPFLAGS += -DMERCURYGX2_IDLE_LOOPS=1
endif
ifeq ($(VDP1_EXACT),1)
CPPFLAGS += -DMERCURYGX2_VDP1_EXACT=1
CORE_PROFILE_OPTION += --feature VDP1_EXACT
endif
ifeq ($(SOUND_CORE),1)
CPPFLAGS += -DMERCURYGX2_SOUND_CORE=1
CORE_PROFILE_OPTION += --feature SOUND_CORE
endif
ifeq ($(CD_SEEK),1)
CPPFLAGS += -DMERCURYGX2_CD_SEEK=1
CORE_PROFILE_OPTION += --feature CD_SEEK
endif
ifeq ($(DISC_AHEAD),1)
CPPFLAGS += -DMERCURYGX2_DISC_AHEAD=1
endif
ifeq ($(SCU_DMA_FAST),1)
CPPFLAGS += -DMERCURYGX2_SCU_DMA_FAST=1
CORE_PROFILE_OPTION += --feature SCU_DMA_FAST
endif
ifeq ($(SETA_DCACHE),1)
CPPFLAGS += -DMERCURYGX2_SETA_DCACHE=1
endif
ifeq ($(SLAVE_CORE),1)
CPPFLAGS += -DMERCURYGX2_SLAVE_CORE=1
CORE_PROFILE_OPTION += --feature SLAVE_CORE
endif
ifeq ($(LOG_WORKER),1)
CPPFLAGS += -DMERCURYGX2_LOG_WORKER=1
endif
ifeq ($(LOOP_COSTS),1)
CPPFLAGS += -DMERCURYGX2_LOOP_COSTS=1
CORE_PROFILE_OPTION += --feature LOOP_COSTS
endif
ifeq ($(CORE_LOAD),1)
ifneq ($(LOG_WORKER),1)
$(error CORE_LOAD needs LOG_WORKER (watch_running))
endif
CPPFLAGS += -DMERCURYGX2_CORE_LOAD=1
endif
ifeq ($(GUI),1)
CPPFLAGS += -DMERCURYGX2_GUI=1
endif
ifeq ($(SCU_DSP_DMA_NOW),1)
CPPFLAGS += -DMERCURYGX2_SCU_DSP_DMA_NOW=1
CORE_PROFILE_OPTION += --feature SCU_DSP_DMA_NOW
endif
ifeq ($(AUTOTEST),1)
CPPFLAGS += -DMERCURYGX2_AUTOTEST=1
endif
ifeq ($(SCU_DMA_IDLE),1)
CPPFLAGS += -DMERCURYGX2_SCU_DMA_IDLE=1
CORE_PROFILE_OPTION += --feature SCU_DMA_IDLE
endif
ifeq ($(LOG_ROTATE),1)
CPPFLAGS += -DMERCURYGX2_LOG_ROTATE=1
endif
ifeq ($(PRESENT_ASYNC),1)
ifneq ($(FRAME_SKIP),1)
$(error PRESENT_ASYNC is defined for the FRAME_SKIP presentation path)
endif
CPPFLAGS += -DMERCURYGX2_PRESENT_ASYNC=1
endif
ifeq ($(DELAY_SLICE),1)
ifneq ($(DELAY_LOOPS),1)
$(error DELAY_SLICE requires DELAY_LOOPS)
endif
CPPFLAGS += -DMERCURYGX2_DELAY_SLICE=1
endif
ifeq ($(DELAY_LOOPS),1)
ifneq ($(MATCH_TRACE)$(FAST_RAM),11)
$(error DELAY_LOOPS requires the isolated MATCH_TRACE build with FAST_RAM)
endif
CPPFLAGS += -DMERCURYGX2_DELAY_LOOPS=1
endif
ifeq ($(LOG_BATCH),1)
ifneq ($(MATCH_TRACE),1)
$(error LOG_BATCH requires isolated MATCH_TRACE build)
endif
CPPFLAGS += -DMERCURYGX2_LOG_BATCH=1
endif
ifeq ($(VDP1_LINES),1)
ifneq ($(MATCH_TRACE),1)
$(error VDP1_LINES requires isolated MATCH_TRACE build)
endif
CPPFLAGS += -DMERCURYGX2_VDP1_LINES=1
CORE_PROFILE_OPTION += --vdp1-lines
endif

ifeq ($(FAST_RAM),1)
CPPFLAGS += -DMERCURYGX2_FAST_RAM=1
endif
ifeq ($(VDP1_SPANS),1)
ifneq ($(VDP1_LINES),1)
$(error VDP1_SPANS requires VDP1_LINES and isolated MATCH_TRACE build)
endif
CPPFLAGS += -DMERCURYGX2_VDP1_SPANS=1
CORE_PROFILE_OPTION += --vdp1-spans
endif

# Release (0.6.0): the option set tested on the console (game build 109, with
# the menu; 0.3.0 began this with build 76). Each option is described in docs/build.md; the diagnostic ones
# write nothing unless the log is turned on in Settings.
# CAFEGLSL=<glslcompiler>: shader compiler outside this workspace (tools/cafeglsl).
RELEASE_OPTIONS := BIOS_PROBE=38 MATCH_TRACE=1 PLAN_RUNS=1 COMPOSE_SPANS=1 VDP1_LINES=1 VDP1_SPANS=1 FAST_RAM=1 TILE_LINKS=1 CELL_MEMO=1 FRAME_SKIP=1 LOG_BATCH=1 DELAY_LOOPS=1 SPRITE_DIRECT=1 VRAM_TRACK=1 SETA_FASTPATH=1 SETA_DEVICE_READ=1 SCU_DMA_IDLE=1 LOG_ROTATE=1 PRESENT_ASYNC=1 DELAY_SLICE=1 SETA_LINKS=1 QUAD_TABLES=1 LOG_UDP_FALLBACK=1 CELL_PAGES=1 SOUND=1 CDDA_RESET=1 CELL_NAMES=1 CS2_WORD_DATA=1 CACHE_PURGE4=1 SETA_LDC_IRQ=1 SETA_CYCLES=1 SCSP_EGHOLD=1 SCU_DSP_IDLE=1 DSP_IDLE_DMA=1 VDP1_FIELD_SKIP=1 VG_CORE0=1 SOUND_STEAL=1 SOUND_DIRECT=1 VDP2_BYTE_WRITE=1 SPRITE_LINE_PRIO=1 POLL_LOOPS=1 CART_AUTO=1 VDP2_REJECTS=1 VDP1_ASYNC=1 VDP1_LANES=1 VDP1_DRAW_ON_SWAP=1 CD_SEEK_FAD=1 VDP1_DIRTY=1 SH2_BOOST=1 SETA_STORE_RUNS=1 VDP2_GPU=1 IDLE_LOOPS=1 VDP1_EXACT=1 SOUND_CORE=1 SETA_CODE_MAP=1 CD_SEEK=1 DISC_AHEAD=1 SCU_DMA_FAST=1 SCU_DSP_DMA_NOW=1 LOG_WORKER=1 CORE_LOAD=1 LOOP_COSTS=1 VG_ASYNC=1 GUI=1 SCSP_IRQ_LEVEL=1 SCSP_DSP=1 VG_SPLIT=1 SCSP_REG_BE=1 SCSP_TRACE=1 SETA_WAITS=1 POLL_COUNT=1 VDP1_SWAP_JOIN=1 DISC_CHD=1 USB_FAT=1 SETA_CODE_FINE=1 PC_SAMPLE=1 IDLE_WRITES=1 VDP1_BUDGET=1 VDP1_LATE_READ=1 VDP2_VBLANK_LINES=1 SCU_BUS_WAIT=1 SCU_CBUS_HALT=1 SCU_DSP_SYNC=1 SCSP_LERP=1 SCSP_LOOP_EXACT=1 SCSP_OUT_LEVEL=1 VDP2_LINE_SCROLL=1 VDP2_COEF_CRAM=1 SCU_DSP_LOOP_EXACT=1 SCSP_FNS_BIT10=1 SOUND_DIRECT_DEEP=1 SAVE_PER_GAME=1 BACKUP_CART=1 DISC_M3U=1 CS2_SOFT_RESET=1 FETCH_SOUND_RAM=1 SOUND_CATCHUP=1 VDP1_ERASE_EXACT=1 SETA_ARENA16=1 SETA_REUSE=1 SINIT_PENDING=1 CACHE_RAM_FETCH=1 SCU_DMA_BUS_CHECK=1 SOUND_YIELD=1 SETA_VERSIONS=1 VDP1_LANE_SPAN=1 SOUND_HELPER=1 VG_SOUND_DRAIN=1 RESET_TRACE=1 SH2_DMA_AHEAD=1 SOUND_POSTED_WRITES=1 SOUND_PIPELINE=1 INTERLACE_FIELD=1 M68K_FAST_MEM=1 M68K_SCAN_FOLD=1 SCSP_DSP_FAST=1 VDP1_MID=1 POLL_MEMO=1 SCU_DMA_DIRECT=1
.PHONY: release
release:
	$(MAKE) $(RELEASE_OPTIONS) BUILD=build-wiiu-release DIST_SD=dist-release/sd BUILD_PROFILE=release-0.6.0

ifeq ($(GUI),1)
$(BUILD)/src/net/https.o: CPPFLAGS += $(MBEDTLS_FLAGS)
# stb_image at -O2 (devkitPPC gcc 16.2) failed to inflate the downloaded PNG
# covers on the Cemu bench ("bad codelengths"; same bytes decode at -O1/-O0
# and on PowerPC Linux gcc 13 -O2). Cause (compiler or Cemu) not isolated.
IMAGE_FLAGS ?= -O1
$(BUILD)/src/ui/image.o: CXXFLAGS += $(IMAGE_FLAGS)
# Mbed TLS (third_party/mbedtls, unchanged upstream code: no -Werror)
$(BUILD)/third_party/mbedtls/library/%.o: third_party/mbedtls/library/%.c src/net/mgx_mbedtls_config.h
	@mkdir -p $(@D)
	$(CC) $(MACHDEP) -std=gnu99 -O2 -g -ffunction-sections -fdata-sections $(MBEDTLS_FLAGS) -Ithird_party/mbedtls/library -c $< -o $@
$(BUILD)/cacert_pem.c: third_party/cacert/cacert.pem tools/bin2c.py
	@mkdir -p $(@D)
	python3 tools/bin2c.py $< mgx_cacert_pem $@
$(BUILD)/cacert_pem.o: $(BUILD)/cacert_pem.c
	$(CC) $(MACHDEP) -O2 -c $< -o $@
endif
