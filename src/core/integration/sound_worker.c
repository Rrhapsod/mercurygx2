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
#if defined(MERCURYGX2_SOUND_STEAL) && !defined(MERCURYGX2_SOUND_PIPELINE)
/* 79: index of the last job taken by either side. Physical 74: the VDP2
 * describe job (VG_CORE0) preempts the worker on its core for several
 * milliseconds per frame and the owner, which syncs with sound every
 * scanline, waited for it (Marvel ~6 ms per frame). Now a job is taken by a
 * compare-and-swap of `claimed` from n-1 to n: the worker before running it,
 * or the owner when it finds the job not started at its sync point, which
 * then runs it itself. There is never more than one job outstanding (the
 * owner syncs before each post), so the same jobs run in the same order on
 * the same state whichever thread runs them: results are unchanged. */
static volatile uint32_t claimed;
static int claim(uint32_t n) {
   uint32_t expected = n - 1;
   return __atomic_compare_exchange_n(&claimed, &expected, n, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}
#endif
#ifdef MERCURYGX2_SOUND_PIPELINE
#ifndef MERCURYGX2_SOUND_STEAL
#error SOUND_PIPELINE needs SOUND_STEAL
#endif
/* 110: jobs posted but not done may be several (up to the owner's depth).
 * One thread at a time runs them (the one holding `runner`), in order, each
 * after the previous one is done, so they compute what one job at a time
 * did; whichever thread runs them (worker, helper or the owner when it has
 * to wait) changes nothing. The worker on the first free core takes them
 * first; the helper only when two or more are pending (the worker is
 * behind or preempted), so the sound state seldom moves between cores. */
static volatile uint32_t runner;
volatile unsigned mgx_sound_job_seq;
static int run_lock(void) {
   uint32_t expected = 0;
   return __atomic_compare_exchange_n(&runner, &expected, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}
static void run_unlock(void) {__atomic_store_n(&runner, 0, __ATOMIC_RELEASE);}
#endif
static int running;
static MgxSoundWorkerStats stats;
static volatile uint32_t yields; /* SOUND_YIELD: lane yields (32-bit atomic: PPC32 has no 64-bit atomics) */
#ifdef MERCURYGX2_SOUND_HELPER
#ifndef MERCURYGX2_SOUND_STEAL
#error SOUND_HELPER needs SOUND_STEAL
#endif
/* 109: a second worker (the helper) on the other free core. Burning Rangers
 * (physical 102): the VDP2 describe part on core 0 runs ~5 ms a frame at the
 * owner's priority and preempts the worker there; meanwhile the owner ran the
 * posted jobs itself (SOUND_STEAL), ~3 ms a frame on the emulation core, while
 * core 2 was ~60 % idle. Both workers take a job only by the compare-and-swap
 * of `claimed`, so each job still runs once, in order, on the same state:
 * which thread runs it changes, the results do not. */
#define WORKERS 2
static unsigned worker_cores; /* bit per core running a worker (yield point) */
#else
#define WORKERS 1
#endif

#define LOAD_ACQ(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define STORE_REL(p, v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)
#define FULL_FENCE() __atomic_thread_fence(__ATOMIC_SEQ_CST)

#ifdef __WIIU__
volatile uint32_t *mgx_core_load_counter(unsigned core) __attribute__((weak)); /* core_load.cpp (CORE_LOAD builds) */
void mgx_guard_thread(void *thread) __attribute__((weak)); /* storage.cpp (LOG_WORKER builds) */
static volatile uint32_t *load[WORKERS]; /* work counter of each worker's core (kept across starts) */
#endif
#ifdef __WIIU__
#include <coreinit/thread.h>
#include <coreinit/semaphore.h>
#include <coreinit/time.h>
#include <coreinit/core.h>
#define SPIN_US 2000
static OSThread thread[WORKERS] __attribute__((aligned(8)));
static uint8_t stack[WORKERS][64 * 1024] __attribute__((aligned(16)));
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
static void wake_all(unsigned n) {while(n--) OSSignalSemaphore(&wake);}
/* 81: yield between polls. The worker spins at the priority of the VDP1
 * lane on the same core (core 0), and coreinit does not time-slice threads
 * of equal priority: the lane's draw only ran when the owner stopped posting
 * sound jobs for 2 ms (it waited for that very draw at the frame change).
 * Physical 80: each NiGHTS draw took ~13 ms on the lane for ~0.5 ms of work.
 * Yielding lets a ready lane run; the owner then takes the sound jobs the
 * worker has not started (SOUND_STEAL), with the same results. */
static void cpu_relax(void) {OSYieldThread();}
#else
#include <pthread.h>
#include <stdlib.h>
#include <time.h>
#include <sched.h>
#define SPIN_US 2000
static pthread_t thread[WORKERS];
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
static void wake_all(unsigned n) {pthread_mutex_lock(&mutex);wake_count += n;pthread_cond_broadcast(&cond);pthread_mutex_unlock(&mutex);}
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
      __atomic_add_fetch(&sleeping, 1, __ATOMIC_ACQ_REL);
      FULL_FENCE();
      if(LOAD_ACQ(&posted) == seen && !LOAD_ACQ(&stop_req)) ++stats.sleeps;
      while(LOAD_ACQ(&posted) == seen && !LOAD_ACQ(&stop_req)) (void)sleep_wait_ms();
      __atomic_sub_fetch(&sleeping, 1, __ATOMIC_ACQ_REL);
      start = 0;
   }
}

#ifdef __WIIU__
static int entry(int argc, const char **argv)
#else
static void *entry(void *arg)
#endif
{
   uint32_t seen = LOAD_ACQ(&posted);
#ifdef __WIIU__
   const int index = argc;
   (void)argv;
   if(index) stats.helper_core = OSGetCoreId(); else stats.core = OSGetCoreId();
#ifdef MERCURYGX2_SOUND_HELPER
   __atomic_or_fetch(&worker_cores, 1u << OSGetCoreId(), __ATOMIC_ACQ_REL);
#endif
#else
   const int index = (int)(intptr_t)arg;
#endif
#ifdef MERCURYGX2_SOUND_PIPELINE
   (void)seen;
   for(;;) {
      uint32_t d = LOAD_ACQ(&done), n = 0;
      if(!wait_post(d)) break; /* posted != d */
      if(index && LOAD_ACQ(&posted) - LOAD_ACQ(&done) < 2) {cpu_relax();continue;} /* helper: only when behind */
#ifndef __WIIU__
      {  /* test only (POSIX hosts): MGX_SOUND_JITTER=1 delays the workers at
            random so the owner runs or waits for many jobs; results must not change */
         static int jitter = -1;static unsigned seed = 12345;
         if(jitter < 0) {const char *e = getenv("MGX_SOUND_JITTER");jitter = e && atoi(e);}
         if(jitter) {seed = seed * 1103515245u + 12345u;if((seed >> 16) & 1) {struct timespec t = {0, (long)((seed >> 8) % 50000)};nanosleep(&t, NULL);}}
      }
#endif
      if(!run_lock()) {cpu_relax();continue;}
#ifdef __WIIU__
      {  const OSTime t0 = OSGetSystemTime();
#endif
      while((d = LOAD_ACQ(&done)) != LOAD_ACQ(&posted)) {
         mgx_sound_job_seq = d + 1;
         job_fn();
         STORE_REL(&done, d + 1);
         ++n;
      }
#ifdef __WIIU__
      if(load[index]) *load[index] += (uint32_t)OSTicksToMicroseconds(OSGetSystemTime() - t0);
      }
#endif
      run_unlock();
      if(index) stats.helper_ran += n;
   }
#else
   while(wait_post(seen)) {
      seen = LOAD_ACQ(&posted);
#ifdef MERCURYGX2_SOUND_STEAL
#ifndef __WIIU__
      {  /* test only (POSIX hosts): MGX_SOUND_JITTER=1 delays the worker at
            random so the owner takes many jobs; results must not change */
         static int jitter = -1;static unsigned seed = 12345;
         if(jitter < 0) {const char *e = getenv("MGX_SOUND_JITTER");jitter = e && atoi(e);}
         if(jitter) {seed = seed * 1103515245u + 12345u;if((seed >> 16) & 1) {struct timespec t = {0, (long)((seed >> 8) % 50000)};nanosleep(&t, NULL);}}
      }
#endif
      if(!claim(seen)) continue; /* the owner took it (or the next one is not posted yet) */
#endif
      if(index) ++stats.helper_ran;
#ifdef __WIIU__
      if(load[index]) {
         const OSTime t0 = OSGetSystemTime();
         job_fn();
         *load[index] += (uint32_t)OSTicksToMicroseconds(OSGetSystemTime() - t0);
      } else
#endif
      job_fn();
      STORE_REL(&done, seen);
   }
#endif
#ifdef __WIIU__
   return 0;
#else
   return NULL;
#endif
}

static int threads; /* worker threads started (joined at stop) */
int mgx_sound_worker_start(MgxSoundWorkerJob job) {
   if(running) return 1;
   threads = 0;
   job_fn = job;
   posted = done = sleeping = stop_req = 0;
#ifdef MERCURYGX2_SOUND_PIPELINE
   runner = 0;
   mgx_sound_job_seq = 0;
#elif defined(MERCURYGX2_SOUND_STEAL)
   claimed = 0;
#endif
   memset(&stats, 0, sizeof(stats));
#if defined(MERCURYGX2_SOUND_YIELD) && defined(__WIIU__)
   yields = 0;
#endif
#ifdef __WIIU__
   OSInitSemaphore(&wake, 0);
#ifdef MERCURYGX2_SOUND_HELPER
   worker_cores = 0;
#endif
   {  OSThread *owner = OSGetCurrentThread();
      const unsigned core = (unsigned)OSGetCoreId();
      int i;
      for(i = 0; i < WORKERS; ++i) {
         /* worker: the core left free by the video workers; helper: the other one */
         const unsigned target = i ? (core == 2 ? 1 : 2) : (core == 0 ? 2 : 0);
         if(!OSCreateThread(&thread[i], entry, i, NULL, stack[i] + sizeof(stack[i]), sizeof(stack[i]),
                            OSGetThreadPriority(owner) + 1, (OSThreadAttributes)(1u << target))) {
            if(!i) return 0;
            break; /* no helper: the worker alone, as before */
         }
         OSSetThreadName(&thread[i], i ? "MercuryGX2 sound b" : "MercuryGX2 sound");
         OSResumeThread(&thread[i]);
         if(mgx_guard_thread) mgx_guard_thread(&thread[i]);
         if(!load[i] && mgx_core_load_counter) load[i] = mgx_core_load_counter(target);
         ++threads;
      }
   }
#else
   {  const char *inl = getenv("MGX_SOUND_INLINE");
      int i;
      if(inl && atoi(inl)) return 0;
      wake_count = 0;
      for(i = 0; i < WORKERS; ++i) {
         if(pthread_create(&thread[i], NULL, entry, (void *)(intptr_t)i)) {if(!i) return 0;break;}
         ++threads;
      }
   }
#endif
   running = 1;
   return 1;
}

#if defined(MERCURYGX2_SOUND_YIELD) && defined(__WIIU__)
#ifndef MERCURYGX2_SOUND_STEAL
#error SOUND_YIELD needs SOUND_STEAL
#endif
/* 108: Burning Rangers (physical 100). VDP1 lane 1 shares core 0 with this
 * worker at the same priority, and coreinit does not time-slice equal
 * priorities: once the lane had the core (a yield of the spinning worker)
 * it kept it for the whole draw, ~15 ms, and the owner ran ~60 % of the
 * sound jobs itself (SOUND_STEAL), ~3 ms a frame on the emulation core.
 * vdp1.c calls this after each command: on the worker's core, with a job
 * posted and not yet taken, the lane yields and the worker runs the job.
 * Only which thread runs a job and when changes; jobs and drawing do not. */
void mgx_sound_yield_point(void) {
#ifdef MERCURYGX2_SOUND_PIPELINE
   if(!running || LOAD_ACQ(&posted) == LOAD_ACQ(&done) || LOAD_ACQ(&runner)) return; /* nothing pending, or being run */
#else
   if(!running || LOAD_ACQ(&posted) == LOAD_ACQ(&claimed)) return;
#endif
#ifdef MERCURYGX2_SOUND_HELPER
   if(!(LOAD_ACQ(&worker_cores) & (1u << OSGetCoreId()))) return;
#else
   if((unsigned)OSGetCoreId() != stats.core) return;
#endif
   __atomic_add_fetch(&yields, 1, __ATOMIC_RELAXED); /* lanes on two cores (SOUND_HELPER); 32-bit atomics only */
   OSYieldThread();
}
#endif

void mgx_sound_worker_post(void) {
   ++stats.jobs;
   STORE_REL(&posted, posted + 1);
   FULL_FENCE();
   {  const uint32_t n = LOAD_ACQ(&sleeping);
      if(n == 1) wake_signal(); else if(n) wake_all(n);
   }
}

/* Watchdog (any thread, racy): posted, done, sleeping, stop. */
void mgx_sound_worker_debug(uint32_t out[4]) {out[0]=posted;out[1]=done;out[2]=sleeping;out[3]=stop_req;}
#ifdef MERCURYGX2_SOUND_PIPELINE
/* Owner: until `done` reaches `want` (want - done <= posted - done). When no
 * thread runs jobs, the owner runs the missing ones itself, in order. */
static void wait_done(uint32_t want) {
   if((int32_t)(LOAD_ACQ(&done) - want) >= 0) return;
   if(run_lock()) {
      uint32_t d;
      while((int32_t)((d = LOAD_ACQ(&done)) - want) < 0) {
         mgx_sound_job_seq = d + 1;
         job_fn();
         STORE_REL(&done, d + 1);
         ++stats.stolen;
      }
      run_unlock();
      return;
   }
   ++stats.waits;
   mgx_watch_wait = 1; /* watchdog: waiting for the sound worker */
   {  const uint64_t t0 = now_us();
      while((int32_t)(LOAD_ACQ(&done) - want) < 0) {}
      stats.wait_us += now_us() - t0;
   }
   mgx_watch_wait = 0;
}
void mgx_sound_worker_wait(void) {wait_done(posted);}
void mgx_sound_worker_wait_room(unsigned depth) {
   if(posted - LOAD_ACQ(&done) < depth) return;
   wait_done(posted - depth + 1);
}
#else
void mgx_sound_worker_wait(void) {
   const uint32_t want = posted;
   if(LOAD_ACQ(&done) == want) return;
#ifdef MERCURYGX2_SOUND_STEAL
   if(claim(want)) { /* not started: run it here */
      ++stats.stolen;
      job_fn();
      STORE_REL(&done, want);
      return;
   }
#endif
   ++stats.waits;
   mgx_watch_wait = 1; /* watchdog: waiting for the sound worker */
   {  const uint64_t t0 = now_us();
      while(LOAD_ACQ(&done) != want) {}
      stats.wait_us += now_us() - t0;
   }
   mgx_watch_wait = 0;
}
#endif

void mgx_sound_worker_stop(void) {
   if(!running) return;
   mgx_sound_worker_wait();
   STORE_REL(&stop_req, 1);
   FULL_FENCE();
   wake_all((unsigned)threads);
   {  int i;
      for(i = 0; i < threads; ++i) {
#ifdef __WIIU__
         int result = 0;OSJoinThread(&thread[i], &result);
#else
         pthread_join(thread[i], NULL);
#endif
      }
   }
   running = 0;
}

unsigned long long mgx_sound_worker_wait_total_us(void) {return stats.wait_us;} /* scsp.c wait log (owner) */
void mgx_sound_worker_stats(MgxSoundWorkerStats *out) {
   if(!out) return;
   *out = stats;
#if defined(MERCURYGX2_SOUND_YIELD) && defined(__WIIU__)
   out->yielded = yields;
#endif
}
