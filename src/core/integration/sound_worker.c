// SPDX-License-Identifier: GPL-2.0-only
/* Sound worker (see sound_worker.h). The owner posts by bumping `posted`
 * (release) and waits until `done` reaches it (acquire); the worker runs the
 * job between the two, so every write of the job is visible to the owner after
 * the wait and every write of the owner before the post is visible to the job.
 * Between jobs the worker spins for a while (a job arrives every emulated
 * scanline while a game runs) and then sleeps on a semaphore (menu, pause,
 * HOME). Wii U: coreinit thread pinned to core 0, below the owner's
 * priority so system threads on that core preempt the spin. Other hosts
 * (tests): POSIX threads; MGX_SOUND_INLINE=1 runs the jobs on the caller. */
#include "core/integration/sound_worker.h"
#include <stdint.h>
#include <string.h>

volatile unsigned mgx_watch_wait; /* what the owner waits for (watchdog): 1 sound, 2 async video */
static MgxSoundWorkerJob job_fn;
static volatile uint32_t posted, done, sleeping, stop_req;
static int running;
static MgxSoundWorkerStats stats;

#define LOAD_ACQ(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define STORE_REL(p, v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)
#define FULL_FENCE() __atomic_thread_fence(__ATOMIC_SEQ_CST)

#ifdef __WIIU__
volatile uint32_t *mgx_core_load_counter(unsigned core) __attribute__((weak)); /* core_load.cpp (CORE_LOAD builds) */
static volatile uint32_t *load; /* work counter of the worker's core (kept across starts) */
#endif
#ifdef __WIIU__
#include <coreinit/thread.h>
#include <coreinit/semaphore.h>
#include <coreinit/time.h>
#include <coreinit/core.h>
#define SPIN_US 2000
static OSThread thread __attribute__((aligned(8)));
static uint8_t stack[64 * 1024] __attribute__((aligned(16)));
static OSSemaphore wake;
static uint64_t now_us(void) {return OSTicksToMicroseconds(OSGetSystemTime());}
/* 68: the sleeping worker also looks for a post every millisecond, so a
 * wakeup lost to memory ordering can never stall the owner (seen in the Cemu
 * bench: posted=n, done=n-1, sleeping=1). The semaphore still wakes it at
 * the next check. */
static int sleep_wait_ms(void) {
   /* OSWaitSemaphore has no timeout in coreinit: poll the count instead. */
   if(OSTryWaitSemaphore(&wake) > 0) return 1;
   OSSleepTicks(OSMillisecondsToTicks(1));
   return 0;
}
static void wake_signal(void) {OSSignalSemaphore(&wake);}
static void cpu_relax(void) {}
#else
#include <pthread.h>
#include <stdlib.h>
#include <time.h>
#include <sched.h>
#define SPIN_US 2000
static pthread_t thread;
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static unsigned wake_count;
static uint64_t now_us(void) {struct timespec t;clock_gettime(CLOCK_MONOTONIC, &t);return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;}
static int sleep_wait_ms(void) {
   struct timespec t;clock_gettime(CLOCK_REALTIME, &t);t.tv_nsec += 1000000;if(t.tv_nsec >= 1000000000) {t.tv_nsec -= 1000000000;++t.tv_sec;}
   int woken = 0;
   pthread_mutex_lock(&mutex);
   if(!wake_count) pthread_cond_timedwait(&cond, &mutex, &t);
   if(wake_count) {--wake_count;woken = 1;}
   pthread_mutex_unlock(&mutex);
   return woken;
}
static void wake_signal(void) {pthread_mutex_lock(&mutex);++wake_count;pthread_cond_signal(&cond);pthread_mutex_unlock(&mutex);}
static void cpu_relax(void) {sched_yield();}
#endif

/* Waits until posted != seen; returns 0 when asked to stop. */
static int wait_post(uint32_t seen) {
   uint64_t start = 0;
   unsigned spins = 0;
   for(;;) {
      if(LOAD_ACQ(&posted) != seen) return 1;
      if(LOAD_ACQ(&stop_req)) return 0;
      if(++spins < 256) continue;
      spins = 0;
      if(!start) {start = now_us();continue;}
      if(now_us() - start < SPIN_US) {cpu_relax();continue;}
      /* Dekker hand-shake with the owner's post: both sides fence between
       * their store and their load, so the post is either seen here or the
       * owner sees `sleeping` and signals (an extra signal is harmless). */
      STORE_REL(&sleeping, 1);
      FULL_FENCE();
      if(LOAD_ACQ(&posted) == seen && !LOAD_ACQ(&stop_req)) ++stats.sleeps;
      while(LOAD_ACQ(&posted) == seen && !LOAD_ACQ(&stop_req)) (void)sleep_wait_ms();
      STORE_REL(&sleeping, 0);
      start = 0;
   }
}

#ifdef __WIIU__
static int entry(int argc, const char **argv)
#else
static void *entry(void *unused)
#endif
{
   uint32_t seen = LOAD_ACQ(&posted);
#ifdef __WIIU__
   (void)argc;(void)argv;
   stats.core = OSGetCoreId();
#else
   (void)unused;
#endif
   while(wait_post(seen)) {
      seen = LOAD_ACQ(&posted);
#ifdef __WIIU__
      if(load) {
         const OSTime t0 = OSGetSystemTime();
         job_fn();
         *load += (uint32_t)OSTicksToMicroseconds(OSGetSystemTime() - t0);
      } else
#endif
      job_fn();
      STORE_REL(&done, seen);
   }
#ifdef __WIIU__
   return 0;
#else
   return NULL;
#endif
}

int mgx_sound_worker_start(MgxSoundWorkerJob job) {
   if(running) return 1;
   job_fn = job;
   posted = done = sleeping = stop_req = 0;
   memset(&stats, 0, sizeof(stats));
#ifdef __WIIU__
   OSInitSemaphore(&wake, 0);
   {  OSThread *owner = OSGetCurrentThread();
      const unsigned core = (unsigned)OSGetCoreId();
      const unsigned target = core == 0 ? 2 : 0; /* the core left free by the video workers */
      if(!OSCreateThread(&thread, entry, 0, NULL, stack + sizeof(stack), sizeof(stack),
                         OSGetThreadPriority(owner) + 1, (OSThreadAttributes)(1u << target)))
         return 0;
      OSSetThreadName(&thread, "MercuryGX2 sound");
      OSResumeThread(&thread);
      if(!load && mgx_core_load_counter) load = mgx_core_load_counter(target);
   }
#else
   {  const char *inl = getenv("MGX_SOUND_INLINE");
      if(inl && atoi(inl)) return 0;
      wake_count = 0;
      if(pthread_create(&thread, NULL, entry, NULL)) return 0;
   }
#endif
   running = 1;
   return 1;
}

void mgx_sound_worker_post(void) {
   ++stats.jobs;
   STORE_REL(&posted, posted + 1);
   FULL_FENCE();
   if(LOAD_ACQ(&sleeping)) wake_signal();
}

/* Watchdog (any thread, racy): posted, done, sleeping, stop. */
void mgx_sound_worker_debug(uint32_t out[4]) {out[0]=posted;out[1]=done;out[2]=sleeping;out[3]=stop_req;}
void mgx_sound_worker_wait(void) {
   const uint32_t want = posted;
   if(LOAD_ACQ(&done) == want) return;
   ++stats.waits;
   mgx_watch_wait = 1; /* watchdog: waiting for the sound worker */
   {  const uint64_t t0 = now_us();
      while(LOAD_ACQ(&done) != want) {}
      stats.wait_us += now_us() - t0;
   }
   mgx_watch_wait = 0;
}

void mgx_sound_worker_stop(void) {
   if(!running) return;
   mgx_sound_worker_wait();
   STORE_REL(&stop_req, 1);
   FULL_FENCE();
   wake_signal();
#ifdef __WIIU__
   {int result = 0;OSJoinThread(&thread, &result);}
#else
   pthread_join(thread, NULL);
#endif
   running = 0;
}

void mgx_sound_worker_stats(MgxSoundWorkerStats *out) {if(out) *out = stats;}
