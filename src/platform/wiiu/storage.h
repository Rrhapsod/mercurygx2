// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstdint>
namespace mercury {
// Creates the app folders; log=false: no diagnostic.log (nothing written).
bool storage_init(bool log=true);
bool storage_log_ready();
// Infrequent boot boundaries: flush the device and close/reopen the log.
bool storage_checkpoint();
#ifdef MERCURYGX2_LOG_BATCH
// Owner thread. While enabled, log lines are buffered instead of flushed one by one.
void storage_log_batch(bool enabled);
#endif
void storage_shutdown();
#ifdef MERCURYGX2_USB_FAT
/* 0.3.1 (candidate 83): FAT32 USB drives, read through libfat + libmocha
 * (the Mocha service of Aroma). 0.5.1: both USB ports; the first drive found
 * is "usb:", a second one "usb2:". Games only: saves, covers and settings
 * stay on the SD card. Fills roots ("usb:/", "usb2:/"), returns how many. */
int storage_usb_mount(const char *roots[2]);
const char *storage_usb_status();
// After the disc image is closed; nothing is written to the drive.
void storage_usb_unmount();
#endif
#ifdef MERCURYGX2_LOG_WORKER
/* Watchdog of the log writer thread: the main loop bumps watch_beat_count
 * every iteration (watch_running while the emulation runs); watch_info, when
 * set, appends details (any thread may run it; reads are racy by design). */
extern volatile uint32_t watch_frame,watch_phase,watch_running,watch_beat_count;
extern void (*watch_info)(char *buffer,unsigned size);
inline void watch_beat(uint32_t frame,uint32_t phase) {watch_frame=frame;watch_phase=phase;++watch_beat_count;}
/* 0.5.1 (round 103): stop watchdog. While watch_guard is set (the core stops,
 * the app exits), every checkpoint calls watch_step; a step that does not end
 * within 2 s gets a "STOP STALL" line with the last sampled code of the
 * emulation core and every thread's saved state and calls, written and synced
 * by the writer thread (then every 10 s). */
extern volatile uint32_t watch_guard,watch_step_count;
extern const char *volatile watch_step_name;
inline void watch_step(const char *name) {watch_step_name=name;++watch_step_count;}
#ifdef MERCURYGX2_AUTOTEST
/* 0.5.1 (round 104), Cemu bench: the writer's next SD write takes ms longer
   (an SD card that stops answering); the game must keep running. */
void storage_test_hang(unsigned ms);
#endif
#endif
}
