#include <stdlib.h>
// SPDX-License-Identifier: GPL-2.0-only
#include "memory_observer.h"
#include "saturn_core.h"
#include "perf.h"
#ifdef MERCURYGX2_VDP1_LINES
#include "vdp1_lines.h"
#endif
#include "boot_checkpoint.h"
#ifdef MERCURYGX2_RENDERER26
#include "gpu_compositor.h"
#endif
#ifdef MERCURYGX2_DISC_BOOT
#include "disc_image.h"
#endif
#ifdef MERCURYGX2_PARALLEL_VIDEO
#include "video_workers.h"
#endif
#ifdef MERCURYGX2_SOUND_CORE
#include "sound_worker.h"
#endif
#include "yabause.h"
#include "vdp2.h"
#include "vidsoft.h"
#include "m68kmusashi.h"
#include "sh2int.h"
#ifdef MERCURYGX2_SETA_CORE
#include "vdp_gpu.h"
#endif
#include "peripheral.h"
#include "cdbase.h"
#include "cs0.h"
#include "scsp.h"
#include "scu.h"
#ifdef MERCURYGX2_DISC_M3U
#include "cs2.h"
#endif
#include <stdio.h>
/* 0.4.1: the SH-2 cache model with the Seta core for the next boot (games
   that need it: disc_image.c mgx_cache_auto) */
static int sh2_cache_force;
/* 0.4.1: port 1 holds a 3D Control Pad in analog mode (next boot) */
static int pad_analog;
#include <string.h>
#ifdef MERCURYGX2_FRAME_SKIP
extern int mercury_video_skip,mercury_video_skip_image,mercury_video_image_drawn; /* vidsoft.c */
#endif

#ifdef MERCURYGX2_SETA_CORE
#include "seta_core.h"
extern SH2Interface_struct MercurySH2Seta;
SH2Interface_struct *SH2CoreList[] = { &MercurySH2Seta, &SH2Interpreter, NULL };
#define MERCURY_SH2 (* (mgx_seta_selected()?&MercurySH2Seta:&SH2Interpreter))
#elif defined(MERCURYGX2_ACCELERATED)
#include "sh2_jit.h"
#include "vdp_gpu.h"
extern SH2Interface_struct MercurySH2PPC;
SH2Interface_struct *SH2CoreList[] = { &MercurySH2PPC, &SH2Interpreter, NULL };
#define MERCURY_SH2 MercurySH2PPC
#else
SH2Interface_struct *SH2CoreList[] = { &SH2Interpreter, NULL };
#define MERCURY_SH2 SH2Interpreter
#endif
M68K_struct *M68KCoreList[] = { &M68KMusashi, NULL };
PerInterface_struct *PERCoreList[] = { &PERDummy, NULL };
VideoInterface_struct *VIDCoreList[] = { &VIDSoft, NULL };
#ifdef MERCURYGX2_LINE_SLICES
static int line_slices;
#endif
#ifdef MERCURYGX2_SOUND
#include "sound_ax.h"
extern SoundInterface_struct SNDWiiU;
SoundInterface_struct *SNDCoreList[] = { &SNDDummy, &SNDWiiU, NULL };
static int sound_mode=1;
void mercury_saturn_set_sound(int mode) {sound_mode=mode<0?0:mode>2?2:mode;}
#else
SoundInterface_struct *SNDCoreList[] = { &SNDDummy, NULL };
#endif

#ifndef MERCURYGX2_DISC_BOOT
/* Physical backend for an empty tray: no fake disc, TOC, sectors or auth. */
static int cd_init(const char *p) { return p && *p ? -1 : 0; }
static void cd_deinit(void) {}
static int cd_status(void) { return 2; }
static s32 cd_toc(u32 *p) { (void)p; return 0; }
static s32 cd_toc10(CDInterfaceToc10 *p) { (void)p; return 0; }
static int cd_sector(u32 a, void *p) { (void)a; (void)p; return 0; }
static void cd_ahead(u32 a) { (void)a; }
static CDInterface empty_cd = { 0, "Empty drive", cd_init, cd_deinit, cd_status,
    cd_toc, cd_toc10, cd_sector, cd_ahead };
CDInterface *CDCoreList[] = { &empty_cd, NULL };
#else
extern CDInterface MercuryImageCD;
CDInterface *CDCoreList[] = { &MercuryImageCD, NULL };
#endif

extern int MercuryScspReady(void);
static int active;
static const uint8_t *external_bios;
static uint64_t frames, swaps;
static char error[192];

void YuiErrorMsg(const char *s) { snprintf(error, sizeof(error), "%s", s ? s : "Core error"); }
void YuiSwapBuffers(void) {
    ++swaps;
#ifdef MERCURYGX2_RENDERER26
    mgx_comp_frame_complete();
#endif
}

int MercuryLoadExternalBios(u8 *destination)
{
    unsigned i;
    if (!destination || !external_bios) return -1;
    for (i = 0; i < 0x80000; ++i) T2WriteByte(destination, i, external_bios[i]);
    return 0;
}

static char backup_path[512];
extern const char *bupfilename; /* yabause.c: YabauseDeInit writes the backup RAM there */
void mercury_saturn_set_backup_path(const char *path)
{
    backup_path[0] = 0;
    if (path && *path && strlen(path) + 5 < sizeof(backup_path)) strcpy(backup_path, path);
}
#ifdef MERCURYGX2_SAVE_PER_GAME
int mercury_saturn_seed_backup(const char *path, const char *seed)
{
    char tmp[600];
    static u8 buffer[0x10000];
    FILE *f;
    size_t n;
    int ok;
    if (!path || !*path || !seed || !*seed || strlen(path) + 5 > sizeof(tmp)) return 0;
    if ((f = fopen(path, "rb")) != NULL) { fclose(f); return 0; }
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if ((f = fopen(tmp, "rb")) != NULL) { fclose(f); return 0; } /* start recovers it */
    if ((f = fopen(seed, "rb")) == NULL) return 0;
    n = fread(buffer, 1, sizeof(buffer), f);
    fclose(f);
    if (n != sizeof(buffer)) return 0; /* not a 64 KiB backup file: start formats */
    if ((f = fopen(tmp, "wb")) == NULL) return -1;
    ok = fwrite(buffer, 1, sizeof(buffer), f) == sizeof(buffer);
    ok = (fclose(f) == 0) && ok;
    if (!ok) { remove(tmp); return -1; }
    return rename(tmp, path) == 0 ? 1 : -1;
}
#endif
#ifdef MERCURYGX2_BACKUP_CART
static char cart_path[512];
static u32 cart_sum; /* contents at start or at the last write */
void mercury_saturn_set_cart_backup_path(const char *path)
{
    cart_path[0] = 0;
    if (path && *path && strlen(path) + 5 < sizeof(cart_path)) strcpy(cart_path, path);
}
static int cart_ready(void)
{
    return active && CartridgeArea && CartridgeArea->carttype == CART_BACKUPRAM4MBIT && CartridgeArea->bupram && cart_path[0];
}
static u32 cart_checksum(void)
{
    /* FNV-1a over 32-bit words: a pause costs ~1 ms, no copy */
    const u32 *w = (const u32 *)CartridgeArea->bupram;
    u32 h = 2166136261u, i;
    for (i = 0; i < 0x100000 / 4; ++i) h = (h ^ w[i]) * 16777619u;
    return h;
}
static int flush_cart(void)
{
    char tmp[sizeof(cart_path) + 4];
    static u8 chunk[0x10000];
    FILE *f;
    u32 i, at, sum;
    int ok = 1;
    if (!cart_ready()) return 0;
    sum = cart_checksum();
    if (sum == cart_sum) return 0;
    snprintf(tmp, sizeof(tmp), "%s.tmp", cart_path);
    if ((f = fopen(tmp, "wb")) == NULL) return -1;
    for (at = 0; at < 0x100000 && ok; at += sizeof(chunk)) {
        for (i = 0; i < sizeof(chunk); ++i) chunk[i] = T1ReadByte(CartridgeArea->bupram, at + i);
        ok = fwrite(chunk, 1, sizeof(chunk), f) == sizeof(chunk);
    }
    ok = (fclose(f) == 0) && ok;
    if (!ok) { remove(tmp); return -1; }
    remove(cart_path);
    if (rename(tmp, cart_path) != 0) return -1;
    cart_sum = sum;
    return 1;
}
#endif
#ifdef MERCURYGX2_DISC_M3U
static char swap_path[512];
int mercury_saturn_tray_open(void)
{
    if (!active) return -1;
    mgx_disc_set_tray(1);
    return 0;
}
int mercury_saturn_change_disc(const char *path)
{
    if (!active || !path || strlen(path) >= sizeof(swap_path)) return -1;
    strcpy(swap_path, path); /* the drive keeps using the name */
    Cs2ChangeCDCore(CDCORE_ISO, swap_path);
    if (!mgx_disc_error()[0]) return 0;
    /* the image did not open: leave the drive empty (no disc; the disc
       error would stop the game at the next frame) so another can go in */
    swap_path[0] = 0;
    Cs2ChangeCDCore(CDCORE_ISO, swap_path);
    error[0] = 0;
    return -1;
}
#endif
static int flush_internal(void);
int mercury_saturn_flush_backup(void)
{
    const int r = flush_internal();
#ifdef MERCURYGX2_BACKUP_CART
    const int c = flush_cart();
    if (r < 0 || c < 0) return -1;
    return r | c;
#else
    return r;
#endif
}
static int flush_internal(void)
{
    char tmp[sizeof(backup_path) + 4];
    static u8 buffer[0x10000];
    FILE *f;
    u32 i;
    int ok;
    if (!active || !BupRam || !backup_path[0] || !BupRamWritten) return 0;
    for (i = 0; i < 0x10000; ++i) buffer[i] = T1ReadByte(BupRam, i);
    snprintf(tmp, sizeof(tmp), "%s.tmp", backup_path);
    if ((f = fopen(tmp, "wb")) == NULL) return -1;
    ok = fwrite(buffer, 1, sizeof(buffer), f) == sizeof(buffer);
    ok = (fclose(f) == 0) && ok;
    if (!ok) { remove(tmp); return -1; } /* the previous save is untouched */
    /* FAT: rename does not replace. If it fails (or the console stops)
       after the remove, the complete .tmp stays and the next start uses it. */
    remove(backup_path);
    if (rename(tmp, backup_path) != 0) return -1;
    BupRamWritten = 0;
    return 1;
}

void mercury_saturn_stop(void)
{
    /* 78: each step leaves a durable checkpoint (HOME -> Close during a game
       froze before any later log line in physical 77) */
    MGX_STOP_WATCH(1); /* 0.5.1: a step that does not end is reported (STOP STALL) */
    MGX_BOOT_CHECKPOINT("core.stop.begin", active);
    MGX_HEAP_CHECK("stop",0); /* 0.5.1: the heap before anything is freed */
    MGX_MEMORY_STOP();
    if (active) {
        PerPortReset();
        if (mercury_saturn_flush_backup() < 0) YuiErrorMsg("Backup RAM save failed");
        MGX_BOOT_CHECKPOINT("core.stop.backup", 0);
        bupfilename = NULL; /* saved above (atomically); DeInit must not rewrite it */
#ifdef MERCURYGX2_BACKUP_CART
        if (CartridgeArea) CartridgeArea->filename = NULL; /* same for the backup cartridge */
#endif
        /* 0.5.1 (round 103): every helper thread idle or ended before the
           core frees anything (physical 93 and 95 froze after core.stop.sh2):
           the last sound job, the VDP1/VDP2 jobs in flight, then the disc
           read-ahead thread. */
#ifdef MERCURYGX2_SOUND_CORE
        mgx_sound_worker_wait();
#endif
#ifdef MERCURYGX2_PARALLEL_VIDEO
        mgx_video_workers_quiesce(); /* the threads end at the end (the owner stays on its core) */
        MGX_BOOT_CHECKPOINT("core.stop.threads", 0);
#endif
#if defined(MERCURYGX2_DISC_BOOT) && defined(MERCURYGX2_DISC_AHEAD)
        mgx_disc_quiesce();
#endif
        YabauseDeInit();
        active = 0;
        MGX_BOOT_CHECKPOINT("core.stop.deinit", 0);
    }
    external_bios = NULL;
#ifdef MERCURYGX2_ACCELERATED
    mgx_vdp_gpu_shutdown();
    MGX_BOOT_CHECKPOINT("core.stop.gpu", 0);
#endif
#ifdef MERCURYGX2_PARALLEL_VIDEO
    mgx_video_workers_shutdown();
    MGX_BOOT_CHECKPOINT("core.stop.workers", 0);
#endif
    MGX_HEAP_CHECK("stopped",0);
    MGX_STOP_WATCH(0);
}

int mercury_saturn_start(const uint8_t *bios, size_t size, unsigned region, unsigned ram_mib)
{
    return mercury_saturn_start_disc(bios,size,region,ram_mib,NULL);
}

int mercury_saturn_start_disc(const uint8_t *bios, size_t size, unsigned region, unsigned ram_mib,const char *disc_path)
{
    yabauseinit_struct init;
    int rc;
    if (active) return -1;
    error[0] = 0;
    if (!bios || size != 0x80000 || (region != 1 && region != 4 && region != 12) ||
        (ram_mib != 0 && ram_mib != 1 && ram_mib != 4)) {
        YuiErrorMsg("Invalid external BIOS/settings"); return -1;
    }
#ifdef MERCURYGX2_PARALLEL_VIDEO
    MGX_BOOT_CHECKPOINT("core.workers.before",0);
    if(!mgx_video_workers_init()) {YuiErrorMsg("Video worker initialization/affinity failed");return -1;}
    MGX_BOOT_CHECKPOINT("core.workers.after",0);
#endif
#ifdef MERCURYGX2_ACCELERATED
#ifndef MERCURYGX2_SETA_CORE
    mgx_sh2_jit_configure();
#endif
    MGX_BOOT_CHECKPOINT("core.gpu.before",0);
    mgx_vdp_gpu_init(); /* Optional; audited CPU fallback on allocation failure. */
    MGX_BOOT_CHECKPOINT("core.gpu.after",0);
#endif
    memset(&init, 0, sizeof(init));
#ifdef MERCURYGX2_DISC_BOOT
    init.cdcoretype = CDCORE_ISO;
    init.cdpath = (char *)disc_path;
#else
    if(disc_path && *disc_path) {YuiErrorMsg("Disc backend not enabled");mercury_saturn_stop();return -1;}
#endif
    init.biospath = "validated-external-bios";
    if (backup_path[0]) {
        /* An interrupted save left only the complete temporary file. */
        char tmp[sizeof(backup_path) + 4];
        FILE *f = fopen(backup_path, "rb");
        snprintf(tmp, sizeof(tmp), "%s.tmp", backup_path);
        if (f) fclose(f);
        else rename(tmp, backup_path);
        init.buppath = backup_path;
    }
    init.vidcoretype = VIDCORE_SOFT;
#ifdef MERCURYGX2_SOUND
    if(sound_mode) {init.sndcoretype = SNDCORE_WIIU_AX;mgx_sound_configure(sound_mode==1);}
    else init.sndcoretype = SNDCORE_DUMMY;
#endif
    init.sh2coretype = MERCURY_SH2.id;
    init.m68kcoretype = M68KMusashi.id;
    init.clocksync = 1;
    init.basetime = 946684800; /* Reproducible volatile RTC, 2000-01-01. */
    init.regionid = region;
    init.videoformattype = region == 12;
    init.carttype = ram_mib == 4 ? CART_DRAM32MBIT : ram_mib == 1 ? CART_DRAM8MBIT : CART_NONE;
#ifdef MERCURYGX2_BACKUP_CART
    if (init.carttype == CART_NONE && cart_path[0]) {
        /* 102: games without a RAM cartridge get the backup cartridge */
        char tmp[sizeof(cart_path) + 4];
        FILE *f = fopen(cart_path, "rb");
        snprintf(tmp, sizeof(tmp), "%s.tmp", cart_path);
        if (f) fclose(f);
        else rename(tmp, cart_path);
        init.carttype = CART_BACKUPRAM4MBIT;
        init.cartpath = cart_path;
    }
#endif
#ifdef MERCURYGX2_SETA_CORE
    mgx_seta_configure();
    init.sh2coretype = MERCURY_SH2.id;
#ifdef MERCURYGX2_SETA_DCACHE
    /* SH-2 data cache with the Seta core too (Mednafen's default "data"
     * mode): contents, purges and access timing of the interpreter's model. */
    init.sh2_cache_enabled = 1;
#else
    init.sh2_cache_enabled = !mgx_seta_selected() || sh2_cache_force;
#endif
#else
    init.sh2_cache_enabled = 1;
#endif
#ifdef MGX_TEST_CACHE_ENV
    /* replay tests only: MGX_TEST_CACHE=0/1 overrides the SH-2 cache model */
    if (getenv("MGX_TEST_CACHE")) init.sh2_cache_enabled = atoi(getenv("MGX_TEST_CACHE")) != 0;
#endif
    init.use_sh2_dma_timing = init.use_scu_dma_timing = 1;
#ifdef MERCURYGX2_PROBE_PC_TRACE
    if (getenv("MGX_PROBE_NO_SCU_DMA_TIMING")) init.use_scu_dma_timing = 0; /* host probe experiments only */
    if (getenv("MGX_PROBE_NO_SH2_DMA_TIMING")) init.use_sh2_dma_timing = 0;
#endif
    external_bios = bios;
    active = 1; /* DeInit is audited and safe for partial initialization. */
    frames = swaps = 0;
#ifdef MERCURYGX2_FRAME_SKIP
    mercury_video_skip = mercury_video_skip_image = 0; mercury_video_image_drawn = 1;
#endif
#ifdef MERCURYGX2_VDP1_LINES
    mgx_vdp1_lines_reset();
#endif
#ifdef MERCURYGX2_FAST_SPRITES
    {extern u64 MercuryFastSprites,MercuryGeneralQuads;
     MercuryFastSprites=MercuryGeneralQuads=0;}
#endif
    MGX_BOOT_CHECKPOINT("core.init.before",region);
    rc = YabauseInit(&init);
#ifdef MERCURYGX2_LINE_SLICES
    /* Upstream line mode: two SH-2 slices per scanline (before/after HBLANK-IN)
       instead of ten, one SCU/SMPC/68k step per line. */
    if (rc == 0 && line_slices) YabauseSetDecilineMode(0);
#endif
    MGX_BOOT_CHECKPOINT("core.init.after",(uint32_t)rc);
    MGX_HEAP_CHECK("start",0); /* 0.5.1 (round 103) */
    external_bios = NULL;
    if (rc != 0 || error[0] || !MercuryScspReady() || SH2Core != &MERCURY_SH2 || M68K != &M68KMusashi ||
        VIDCore != &VIDSoft || yabsys.emulatebios || yabsys.usequickload || yabsys.UseThreads) {
#ifdef MERCURYGX2_DISC_BOOT
        if(mgx_disc_error()[0])YuiErrorMsg(mgx_disc_error());
#endif
        if (!error[0]) YuiErrorMsg("Core initialization failed");
        mercury_saturn_stop(); return -1;
    }
#ifdef MERCURYGX2_BACKUP_CART
    if (cart_ready()) cart_sum = cart_checksum();
#endif
    MGX_MEMORY_START(ram_mib);
    /* A native pad packet, with upstream button handlers. No host key registry
       or allocation is needed; the SMPC consumes this standard 4-byte packet. */
    PerPortReset();
    PORTDATA1.data[0] = 0xf1;
    PORTDATA1.data[1] = PERPAD;
    PORTDATA1.data[2] = PORTDATA1.data[3] = 0xff;
    PORTDATA1.size = 4;
    if (pad_analog) {
        /* 0.4.1: 3D Control Pad, analog mode (ID 0x16): the same two button
           bytes, then thumb X, thumb Y (0 = left/up), right and left
           trigger, as Mednafen's IODevice_3DPad sends them. Centred and
           released until the first frame sets the axes. */
        PORTDATA1.data[1] = PER3DPAD;
        PORTDATA1.data[4] = PORTDATA1.data[5] = 0x80;
        PORTDATA1.data[6] = PORTDATA1.data[7] = 0;
        PORTDATA1.size = 8;
    }
    return 0;
}

#ifdef MERCURYGX2_INPUT37
/* Link wrapping observes CPU reads without modifying the SMPC or the executor.
 * Counts are diagnostic, not proof that game logic accepted a command.
 * No clocks, logs, allocation or filesystem work in the read callback. */
static MgxInputStats input_stats;
u8 FASTCALL __real_SmpcReadByte(SH2_struct *sh, u32 addr);
u8 FASTCALL __wrap_SmpcReadByte(SH2_struct *sh, u32 addr) {
    const u8 value = __real_SmpcReadByte(sh, addr);
    const u32 reg = addr & 0x7f;
    if(reg == 0x25 && SmpcRegs->OREG[0] == 0xf1 && (SmpcRegs->OREG[1] == PERPAD || SmpcRegs->OREG[1] == PER3DPAD)) {
        ++input_stats.packet_reads;
        if(!(value & 8)) ++input_stats.start_reads;
    } else if(reg == 0x75) ++input_stats.direct_reads;
    return value;
}
void mercury_saturn_input_stats(MgxInputStats *out) {
    if(!out) return;
    *out = input_stats;
    out->packet = (uint16_t)((PORTDATA1.data[2] << 8) | PORTDATA1.data[3]);
    out->oreg_packet = SmpcRegs ? (uint16_t)((SmpcRegs->OREG[2] << 8) | SmpcRegs->OREG[3]) : 0;
}
#endif
#ifdef MERCURYGX2_FRAME_SKIP
/* Display-only: the next frame is emulated completely (CPUs, devices, VDP1
 * drawing and framebuffer swap). The request applies to the images STARTED
 * from now on: the image completed by the next frame call was started by the
 * previous one. image_drawn() tells whether the image a call just completed
 * was composed and may be presented. Owner thread, between frames. */
void mercury_saturn_video_skip(int skip) { mercury_video_skip = skip != 0; }
int mercury_saturn_image_drawn(void) { return mercury_video_image_drawn; }
unsigned mercury_saturn_frame_us(void) { return active && yabsys.IsPal ? 20000u : 16683u; }
#endif
#ifdef MERCURYGX2_VDP1_ASYNC
extern int mercury_vdp1_parallel;
#ifdef MERCURYGX2_VDP2_ASYNC
extern int mercury_vdp2_parallel;
#endif
void mercury_saturn_set_vdp1_parallel(int enabled) {
    mercury_vdp1_parallel = enabled != 0;
#ifdef MERCURYGX2_VDP2_ASYNC
    mercury_vdp2_parallel = enabled != 0; /* one switch: video on the background cores */
#endif
}
#endif
#ifdef MERCURYGX2_SH2_BOOST
extern unsigned mercury_sh2_master_pct;
void mercury_saturn_set_sh2_cache(int enabled) { sh2_cache_force = enabled != 0; }
void mercury_saturn_set_sh2_boost(unsigned pct) { mercury_sh2_master_pct = pct < 100 ? 100 : pct > 200 ? 200 : pct; }
#endif
void mercury_saturn_set_pad_analog(int enabled) { pad_analog = enabled != 0; }
int mercury_saturn_pad_analog(void) { return active && PORTDATA1.data[1] == PER3DPAD; }
void mercury_saturn_set_axes(uint32_t axes) {
    if (!active || PORTDATA1.data[1] != PER3DPAD) return;
    PORTDATA1.data[4] = (u8)(axes >> 24);
    PORTDATA1.data[5] = (u8)(axes >> 16);
    PORTDATA1.data[6] = (u8)(axes >> 8);
    PORTDATA1.data[7] = (u8)axes;
}
#ifdef MERCURYGX2_SLICE_DIVISOR
extern int mercury_slices_per_line;
void mercury_saturn_set_slices(int per_line) { mercury_slices_per_line = per_line < 2 ? 2 : per_line > 40 ? 40 : per_line; } /* tests only (match_native.c); 76: up to 40 */
#endif
#ifdef MERCURYGX2_LINE_SLICES
void mercury_saturn_set_line_slices(int enabled) { line_slices = enabled != 0; }
#endif
int mercury_saturn_frame(uint16_t buttons)
{
    unsigned i;
    PerPad_struct *pad = (PerPad_struct *)(PORTDATA1.data + 1);
    static void (*const press[])(PerPad_struct *) = {
        PerPadUpPressed, PerPadRightPressed, PerPadDownPressed, PerPadLeftPressed,
        PerPadRTriggerPressed, PerPadLTriggerPressed, PerPadStartPressed,
        PerPadAPressed, PerPadBPressed, PerPadCPressed, PerPadXPressed,
        PerPadYPressed, PerPadZPressed };
    static void (*const release[])(PerPad_struct *) = {
        PerPadUpReleased, PerPadRightReleased, PerPadDownReleased, PerPadLeftReleased,
        PerPadRTriggerReleased, PerPadLTriggerReleased, PerPadStartReleased,
        PerPadAReleased, PerPadBReleased, PerPadCReleased, PerPadXReleased,
        PerPadYReleased, PerPadZReleased };
    if (!active) return -1;
#ifdef MERCURYGX2_INPUT37
    if(!frames) memset(&input_stats, 0, sizeof(input_stats));
#endif
    for (i = 0; i < 13; ++i) (buttons & (1u << i) ? press[i] : release[i])(pad);
    MGX_PROFILE_BEGIN(MGX_PERF_CORE);
#if defined(MERCURYGX2_ACCELERATED) && !defined(MERCURYGX2_SETA_CORE)
    mgx_sh2_jit_sampling=(frames%16)==0;
#endif
    if(frames<3)MGX_BOOT_CHECKPOINT("core.frame.begin",(uint32_t)frames+1);
    const int result = YabauseExec();
    if(frames<3)MGX_BOOT_CHECKPOINT("core.frame.end",(uint32_t)frames+1);
#if defined(MERCURYGX2_ACCELERATED) && !defined(MERCURYGX2_SETA_CORE)
    mgx_sh2_jit_sampling=0;
#endif
    MGX_PROFILE_END(MGX_PERF_CORE);
#ifdef MERCURYGX2_DISC_BOOT
    if(mgx_disc_error()[0])YuiErrorMsg(mgx_disc_error());
#endif
#ifdef MERCURYGX2_SETA_CORE
    if(mgx_seta_selected()) {MgxSetaStats st;mgx_seta_stats(&st);if(st.error) {
        snprintf(error,sizeof(error),"Seta error %u PC=%08x address=%08x",st.error,st.fault_pc,st.fault_address);
    }}
#endif
    if (result != 0 || error[0]) return -1;
    ++frames;
    return 0;
}

#ifdef MERCURYGX2_RENDERER26
const uint8_t *mercury_saturn_present_pixels(unsigned *width,unsigned *height)
#else
const uint8_t *mercury_saturn_pixels(unsigned *width, unsigned *height)
#endif
{
    int w, h, interlace;
    if (!active || !width || !height) return NULL;
#ifdef MERCURYGX2_VIDEO_PIPE
    {   /* Latest completed image: pipelined images lag one frame. */
        extern const pixel_t *MercuryComposePresent(int *, int *);
        const pixel_t *done = MercuryComposePresent(&w, &h);
        if (done && w >= 1 && h >= 1 && w <= 704 && h <= 512) {
            *width = (unsigned)w; *height = (unsigned)h;
            return (const uint8_t *)done;
        }
    }
#endif
    VIDCore->GetNativeResolution(&w, &h, &interlace);
    if (w < 1 || h < 1 || w > 704 || h > 512) return NULL;
    *width = (unsigned)w; *height = (unsigned)h;
    return (const uint8_t *)dispbuffer;
}
#ifdef MERCURYGX2_RENDERER26
const uint8_t *mercury_saturn_pixels(unsigned *width,unsigned *height) {
    const uint8_t *pixels=mercury_saturn_present_pixels(width,height);
    if(pixels)mgx_comp_stage_frame();
    return pixels;
}
#endif
uint32_t mercury_saturn_pc(void) { return active ? SH2Core->GetPC(MSH2) : 0; }
uint16_t mercury_saturn_tvmd(void) { return active ? Vdp2Regs->TVMD : 0; }
uint64_t mercury_saturn_frames(void) { return frames; }
uint64_t mercury_saturn_swaps(void) { return swaps; }
const char *mercury_saturn_error(void) { return error; }

#ifdef MERCURYGX2_FAST_SPRITES
extern u64 MercuryFastSprites,MercuryGeneralQuads;
#endif
uint64_t mercury_saturn_fast_sprites(void) {
#ifdef MERCURYGX2_FAST_SPRITES
    return MercuryFastSprites;
#else
    return 0;
#endif
}
uint64_t mercury_saturn_general_quads(void) {
#ifdef MERCURYGX2_FAST_SPRITES
    return MercuryGeneralQuads;
#else
    return 0;
#endif
}

#ifdef MERCURYGX2_CPU_COST
#include "cs2.h"
static uint64_t checkpoint_bytes(uint64_t h,const void *data,size_t size) {
    const unsigned char *p=data;
    for(size_t i=0;i<size;++i) { h^=p[i];h*=UINT64_C(1099511628211); }
    return h;
}
uint64_t mercury_saturn_checkpoint(void) {
    if(!active)return 0;
    uint64_t h=UINT64_C(14695981039346656037);
    h=checkpoint_bytes(h,&MSH2->regs,sizeof(MSH2->regs));
    h=checkpoint_bytes(h,&SSH2->regs,sizeof(SSH2->regs));
    h=checkpoint_bytes(h,HighWram,0x100000);h=checkpoint_bytes(h,LowWram,0x100000);
    h=checkpoint_bytes(h,Vdp1Ram,0x80000);h=checkpoint_bytes(h,Vdp2Ram,0x80000);
    const uint32_t cd[]={Cs2Area->status,Cs2Area->FAD,Cs2Area->reg.CR1,Cs2Area->reg.CR2,
        Cs2Area->reg.CR3,Cs2Area->reg.CR4,Cs2Area->reg.HIRQ,Cs2Area->satauth,Cs2Area->blockfreespace};
    return checkpoint_bytes(h,cd,sizeof(cd));
}
#endif

#ifdef MERCURYGX2_PAUSE_DUMP
/* 81: VDP1 state at a pause (diagnosis): "VDP1PAUS", the 22 register words
 * of the VDP1 replay format, VDP1 RAM (512 KiB) and the front framebuffer
 * (256 KiB), Saturn byte order. The draw in flight is joined first. */
extern u8 *vdp1frontframebuffer;
extern void VIDSoftVdp1ReadFrameBuffer(u32 type, u32 addr, void *out);
int mercury_saturn_dump_vdp1(const char *path)
{
    FILE *f;
    u32 k;
    if (!active || !Vdp1Regs || !Vdp1Ram || !vdp1frontframebuffer) return 0;
    VIDSoftVdp1ReadFrameBuffer(0, 0, &k); /* joins a draw in flight (CPU framebuffer access path) */
    f = fopen(path, "wb");
    if (!f) return 0;
    fwrite("VDP1PAUS", 1, 8, f);
    {
        const u32 r[22] = {Vdp1Regs->TVMR, Vdp1Regs->FBCR, Vdp1Regs->PTMR, Vdp1Regs->EWDR, Vdp1Regs->EWLR, Vdp1Regs->EWRR,
            Vdp1Regs->ENDR, Vdp1Regs->EDSR, Vdp1Regs->LOPR, Vdp1Regs->COPR, Vdp1Regs->MODR, Vdp1Regs->addr,
            (u32)Vdp1Regs->localX, (u32)Vdp1Regs->localY, (u32)Vdp1Regs->systemclipX1, (u32)Vdp1Regs->systemclipY1,
            (u32)Vdp1Regs->systemclipX2, (u32)Vdp1Regs->systemclipY2, (u32)Vdp1Regs->userclipX1, (u32)Vdp1Regs->userclipY1,
            (u32)Vdp1Regs->userclipX2, (u32)Vdp1Regs->userclipY2};
        for (k = 0; k < 22; ++k) { const u8 b[4] = {(u8)(r[k] >> 24), (u8)(r[k] >> 16), (u8)(r[k] >> 8), (u8)r[k]}; fwrite(b, 1, 4, f); }
    }
    for (k = 0; k < 0x80000; ++k) fputc(T1ReadByte(Vdp1Ram, k), f);
    for (k = 0; k < 0x40000; ++k) fputc(T1ReadByte(vdp1frontframebuffer, k), f);
    return fclose(f) == 0;
}
/* 0.4.1: work RAM and SCU state at a pause (diagnosis of Marvel's missing
 * sprite tiles: its tile upload queue lives in work RAM, the SCU DMA and DSP
 * move the tiles): "WRAMPAUS", sizes of the two structures (big-endian
 * words), the SCU registers and the DSP registers as the core holds them,
 * then high and low work RAM (1 MiB each, Saturn byte order). */
int mercury_saturn_dump_wram(const char *path)
{
    FILE *f;
    scudspregs_struct dsp;
    u32 k;
    if (!active || !HighWram || !LowWram || !ScuRegs) return 0;
    f = fopen(path, "wb");
    if (!f) return 0;
    ScuDspGetRegisters(&dsp);
    fwrite("WRAMPAUS", 1, 8, f);
    {
        const u32 sz[2] = {(u32)sizeof(Scu), (u32)sizeof(dsp)};
        for (k = 0; k < 2; ++k) { const u8 b[4] = {(u8)(sz[k] >> 24), (u8)(sz[k] >> 16), (u8)(sz[k] >> 8), (u8)sz[k]}; fwrite(b, 1, 4, f); }
    }
    fwrite(ScuRegs, 1, sizeof(Scu), f);
    fwrite(&dsp, 1, sizeof(dsp), f);
#ifdef WORDS_BIGENDIAN
    fwrite(HighWram, 1, 0x100000, f); fwrite(LowWram, 1, 0x100000, f); /* T2 order is the byte order here */
#else
    for (k = 0; k < 0x100000; ++k) fputc(T2ReadByte(HighWram, k), f);
    for (k = 0; k < 0x100000; ++k) fputc(T2ReadByte(LowWram, k), f);
#endif
    return fclose(f) == 0;
}
#endif
