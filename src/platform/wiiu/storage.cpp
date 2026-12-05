// SPDX-License-Identifier: GPL-2.0-only
#include "storage.h"
#include <whb/log.h>
#include <cerrno>
#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#ifndef MERCURYGX2_STORAGE_ROOT
#define MERCURYGX2_STORAGE_ROOT "/vol/external01/mercurygx2"
#endif

namespace mercury {
namespace {
FILE* logfile = nullptr;
#ifdef MERCURYGX2_LOG_BATCH
/* Periodic report lines may stay in this buffer; every other line still
 * flushes, and so does any checkpoint/exit. A hang can lose at most the lines
 * batched since the last flush; boot checkpoints remain durable. */
char log_buffer[128*1024];
bool log_batch=false;
FILE *open_log(const char *path) {
    FILE *file=std::fopen(path,"a");
    if(file)std::setvbuf(file,log_buffer,_IOFBF,sizeof(log_buffer));
    return file;
}
#else
FILE *open_log(const char *path) {return std::fopen(path,"a");}
#endif
bool directory(const std::string& path) {
    if (mkdir(path.c_str(), 0777) == 0) return true;
    struct stat info{};
    return errno == EEXIST && stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}
#ifdef MERCURYGX2_LOG_WORKER
/* MercuryGX2 (GPL-2.0-only), candidate 68: lines are copied into memory by
 * the logging thread (any thread) and written + flushed by a writer thread on
 * another core every 100 ms, so a hang of the main thread loses nothing it
 * already logged and the SD write never costs the emulation. The writer is
 * also the watchdog: while the emulation runs, a main loop that stops beating
 * for 3 s gets a "WATCHDOG stall" line (frame, phase, extra info) written and
 * synced at once, then every 10 s. */
}
} // namespace mercury
#include <coreinit/thread.h>
#include <coreinit/mutex.h>
#include <coreinit/time.h>
#include <coreinit/core.h>
#include <cstring>
namespace mercury {
volatile uint32_t watch_frame,watch_phase,watch_running,watch_beat_count;
void (*watch_info)(char *buffer,unsigned size)=nullptr;
namespace {
constexpr unsigned ring_bytes=256*1024;
char ring[2][ring_bytes];
unsigned ring_fill[2],ring_cur;
uint32_t ring_dropped;
OSMutex ring_mutex,file_mutex;
OSThread writer __attribute__((aligned(8)));
uint8_t writer_stack[32*1024] __attribute__((aligned(16)));
volatile bool writer_live,writer_stop;
bool write_out(const char *data,unsigned bytes,bool sync) {
    if(!logfile)return false;
    bool ok=!bytes || std::fwrite(data,1,bytes,logfile)==bytes;
    if(ok)ok=std::fflush(logfile)==0;
    if(ok && sync)ok=fsync(fileno(logfile))==0;
    if(!ok) {std::fclose(logfile);logfile=nullptr;}
    return ok;
}
/* Writer thread: drain the ring (swap buffers under the ring lock, write
 * under the file lock). */
void drain(bool sync) {
    OSLockMutex(&ring_mutex);
    const unsigned full=ring_cur;ring_cur^=1u;ring_fill[ring_cur]=0;
    const unsigned bytes=ring_fill[full];const uint32_t dropped=ring_dropped;ring_dropped=0;
    OSUnlockMutex(&ring_mutex);
    OSLockMutex(&file_mutex);
    if(dropped && logfile)std::fprintf(logfile,"LOG dropped_lines=%u (ring full)\n",unsigned(dropped));
    if(bytes || sync)write_out(ring[full],bytes,sync);
    OSUnlockMutex(&file_mutex);
}
int writer_entry(int,const char **) {
    uint32_t last_beat=watch_beat_count;OSTime last_change=OSGetSystemTime(),last_report=0,last_sync=0;
    while(!writer_stop) {
        OSSleepTicks(OSMillisecondsToTicks(100));
        const OSTime now=OSGetSystemTime();
        bool sync=now-last_sync>=OSTime(OSSecondsToTicks(1));
        const uint32_t beat=watch_beat_count;
        if(beat!=last_beat || !watch_running) {last_beat=beat;last_change=now;last_report=0;}
        else if(now-last_change>=OSTime(OSSecondsToTicks(3)) && (!last_report || now-last_report>=OSTime(OSSecondsToTicks(10)))) {
            char info[256];info[0]=0;
            if(watch_info)watch_info(info,sizeof(info));
            char line[400];
            std::snprintf(line,sizeof(line),"WATCHDOG stall seconds=%llu frame=%u phase=%u %s\n",
                (unsigned long long)OSTicksToMilliseconds(now-last_change)/1000ull,unsigned(watch_frame),unsigned(watch_phase),info);
            OSLockMutex(&ring_mutex);
            const unsigned n=unsigned(std::strlen(line));
            if(ring_fill[ring_cur]+n<=ring_bytes) {std::memcpy(ring[ring_cur]+ring_fill[ring_cur],line,n);ring_fill[ring_cur]+=n;}
            OSUnlockMutex(&ring_mutex);
            last_report=now;sync=true;
        }
        drain(sync);
        if(sync)last_sync=now;
    }
    drain(true);
    return 0;
}
} // namespace
extern "C" void mgx_core_load_register(void *thread,unsigned core) __attribute__((weak)); /* core_load.cpp (CORE_LOAD builds) */
namespace {
void writer_start() {
    OSInitMutex(&ring_mutex);OSInitMutex(&file_mutex);
    ring_cur=0;ring_fill[0]=ring_fill[1]=0;ring_dropped=0;writer_stop=false;
    const unsigned core=OSGetCoreId()==2?0u:2u;
    if(!OSCreateThread(&writer,writer_entry,0,nullptr,writer_stack+sizeof(writer_stack),sizeof(writer_stack),
                       OSGetThreadPriority(OSGetCurrentThread()),static_cast<OSThreadAttributes>(1u<<core)))return;
    OSSetThreadName(&writer,"MercuryGX2 log");
    OSResumeThread(&writer);writer_live=true;
    if(mgx_core_load_register)mgx_core_load_register(&writer,core);
}
void writer_halt() {
    if(!writer_live)return;
    writer_stop=true;int r=0;OSJoinThread(&writer,&r);writer_live=false;
}
#endif
void log_handler(const char* line) {
#ifdef MERCURYGX2_LOG_WORKER
    if(writer_live) {
        const unsigned n=unsigned(std::strlen(line));
        for(unsigned attempt=0;;++attempt) {
            OSLockMutex(&ring_mutex);
            if(ring_fill[ring_cur]+n+1<=ring_bytes) {
                std::memcpy(ring[ring_cur]+ring_fill[ring_cur],line,n);ring[ring_cur][ring_fill[ring_cur]+n]='\n';ring_fill[ring_cur]+=n+1;
                OSUnlockMutex(&ring_mutex);
                return;
            }
            if(attempt || n+1>ring_bytes) {++ring_dropped;OSUnlockMutex(&ring_mutex);return;}
            OSUnlockMutex(&ring_mutex);
            /* 0.4.1: a full ring (the report at a game's stop, thousands of
               lines) is written out here instead of dropping lines: physical
               85 lost the error message of a stop that way. The file lock
               first, so the writer thread is not in the middle of a buffer
               (coreinit mutexes are recursive; drain takes both). */
            OSLockMutex(&file_mutex);
            drain(false);
            OSUnlockMutex(&file_mutex);
        }
    }
#endif
    if (!logfile) return;
    bool failed=std::fprintf(logfile, "%s\n", line) < 0;
#ifdef MERCURYGX2_LOG_BATCH
    if(!failed && !log_batch)failed=std::fflush(logfile)!=0;
#else
    if(!failed)failed=std::fflush(logfile)!=0;
#endif
    if (failed) {
        // Desabilita gravação depois da primeira falha (ex.: SD removido).
        std::fclose(logfile);
        logfile = nullptr;
    }
}
}
bool storage_init(bool log) {
    // O CRT wut já monta o SD via devoptab; caminho libc validado no ScummVM.
    // Não montar/desmontar uma segunda vez um recurso pertencente ao runtime.
    const std::string root = MERCURYGX2_STORAGE_ROOT;
    if (!directory(root)) return false;
    for (const auto* name : {"bios", "games", "saves", "config", "logs", "covers"}) {
        if (!directory(root + "/" + name)) return false;
    }
    if (!log) return true; /* 71: the diagnostic log is an option (off by default in the menu builds) */
#ifdef MERCURYGX2_LOG_ROTATE
    // Keep this run and the previous one only: diagnostic.log is the run in
    // progress, diagnostic.prev.log the one before it. If the rename fails for
    // any reason other than a missing file, keep appending as before.
    {
        const std::string current = root + "/logs/diagnostic.log", previous = root + "/logs/diagnostic.prev.log";
        struct stat existing{};
        if (stat(current.c_str(), &existing) == 0) {
            std::remove(previous.c_str());
            std::rename(current.c_str(), previous.c_str());
        }
    }
#endif
    logfile = open_log((root + "/logs/diagnostic.log").c_str());
    if (!logfile) return false;
    if (!WHBAddLogHandler(log_handler)) {
        std::fclose(logfile);
        logfile = nullptr;
        return false;
    }
#ifdef MERCURYGX2_LOG_WORKER
    writer_start();
#endif
    return true;
}
bool storage_log_ready() { return logfile != nullptr; }
bool storage_checkpoint() {
#ifdef MERCURYGX2_LOG_WORKER
    if(writer_live) { /* the writer owns the file: drain and sync now, on this thread */
        drain(true);
        return logfile!=nullptr;
    }
#endif
    if(!logfile)return false;
    const bool flushed=std::fflush(logfile)==0 && fsync(fileno(logfile))==0;
    const bool closed=std::fclose(logfile)==0;
    logfile=nullptr;
    if(!flushed || !closed)return false;
    logfile=open_log(MERCURYGX2_STORAGE_ROOT "/logs/diagnostic.log");
    return logfile!=nullptr;
}
#ifdef MERCURYGX2_LOG_BATCH
void storage_log_batch(bool enabled) {log_batch=enabled;}
#endif
void storage_shutdown() {
#ifdef MERCURYGX2_LOG_WORKER
    writer_halt();
#endif
    WHBRemoveLogHandler(log_handler);
    if (logfile) { std::fclose(logfile); logfile = nullptr; }
}
}
#ifdef MERCURYGX2_USB_FAT
#include <fat.h>
#include <mocha/mocha.h>
#include <mocha/disc_interface.h>
#include <sys/iosupport.h>
namespace mercury {
namespace {
bool usb_attempted,usb_library,usb_mounted;
const char *usb_status="not attempted";
}
const char *storage_usb_mount() {
    if(usb_attempted)return usb_mounted?"usb:/":nullptr;
    usb_attempted=true;
    /* fatMount takes an existing name as success: never claim a device a
       loader or plugin already registered. */
    if(FindDevice("usb:")>=0) {usb_status="usb: already owned by another driver";return nullptr;}
    if(Mocha_InitLibrary()!=MOCHA_RESULT_SUCCESS) {usb_status="Mocha unavailable";return nullptr;}
    usb_library=true;
    /* first valid FAT partition, 4 cache pages of 64 sectors (128 KiB);
       never fatInitDefault: it would also try to take the SD card */
    usb_mounted=fatMount("usb",&Mocha_usb_disc_interface,0,4,64);
    if(!usb_mounted) {
        usb_status="no FAT32 USB drive";
        Mocha_usb_disc_interface.shutdown(); /* fatMount can fail after opening the device */
        Mocha_DeInitLibrary();usb_library=false;
        return nullptr;
    }
    usb_status="mounted";
    return "usb:/";
}
const char *storage_usb_status() {return usb_status;}
void storage_usb_unmount() {
    if(usb_mounted) {fatUnmount("usb:");Mocha_usb_disc_interface.shutdown();usb_mounted=false;usb_status="unmounted";}
    if(usb_library) {Mocha_DeInitLibrary();usb_library=false;}
}
} // namespace mercury
#endif
