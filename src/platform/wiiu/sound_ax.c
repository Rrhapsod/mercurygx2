// SPDX-License-Identifier: GPL-2.0-only
/* Saturn SCSP output through the Wii U AX mixer (MercuryGX2, opt-in SOUND).
 *
 * Yabause's ScspExec produces 735 stereo samples per emulated NTSC frame and
 * hands them over through this SoundInterface. Two AX voices (left, right)
 * play a looping ring of RING 16-bit samples each, at 44100 Hz converted by
 * AX to its 48 kHz renderer. Everything runs on the emulation thread; there is
 * no AX frame callback.
 *
 * Writer/reader: the write position runs TARGET samples ahead of the voice at
 * most. After every write the next GUARD samples are zeroed, so a reader that
 * catches up plays silence, never samples from RING ago. If the reader did
 * pass the writer (the emulation was slower than real time for long enough),
 * the writer restarts START samples ahead of it over a zeroed region.
 * Default mode: the samples go through a pitch-preserving time stretch
 * (audio_stretch.c) whose tempo follows the measured production rate.
 * On a ProcUI foreground release the voices stop; on acquire they restart from
 * a zeroed ring. Device frequency/AX setup follows the AX headers of the SDK
 * profile; SDL's Wii U audio driver (zlib, Ash Logan) was read as a reference
 * for the AX call sequence, no code was copied. */
#include "scsp.h"
#include "core/integration/sound_ax.h"
#include <sndcore2/core.h>
#include <sndcore2/voice.h>
#include <coreinit/cache.h>
#include <coreinit/memorymap.h>
#include <coreinit/time.h>
#include "core/integration/audio_stretch.h"
#include <proc_ui/procui.h>
#include <malloc.h>
#include <string.h>
#include <stdlib.h>

#ifndef SOUND_TARGET
#define SOUND_TARGET 4096
#endif
#ifndef SOUND_GAIN
#define SOUND_GAIN 1.2
#endif
#ifndef SOUND_WINDOW_US
#define SOUND_WINDOW_US 125000
#endif
enum { RING=8192, MASK=RING-1, GUARD=2048, TARGET=SOUND_TARGET, START=1536 };
/* Physical test51: the emulation produces ~81% (frameskip) / ~68% (none) of
 * real-time samples, because even a skipped frame costs >16.7 ms of CPU.
 * Saturn-rate output then gaps several times a second, and the pitch-lowering
 * mode wobbled (it followed the ring level, which saw-tooths every frame).
 * Default now: time stretch with pitch preserved (audio_stretch.c). The tempo
 * follows the production rate measured over ~1 s of wall time, corrected
 * slowly by the stretch FIFO level; ring and FIFO absorb frame-time jitter. */
static int stretch_mode=1; // 1 stretch (pitch kept), 0 Saturn rate with silences
void mgx_sound_configure(int stretch) {stretch_mode=stretch!=0;}
static MgxStretch stretch;
static int16_t stereo_tmp[4096*2];
enum { FIFO_TARGET=MGX_STRETCH_SEQ+MGX_STRETCH_SEEK+735 };
static double rate_est=44100.0,fifo_avg=FIFO_TARGET,tempo_now=1.0;
static OSTime window_start;static u32 window_frames,rate_windows;

#ifdef MERCURYGX2_SOUND_DIRECT
/* 79: physical 74 showed the stretch running all the time (50 segments per
 * second at full speed): every 20 ms WSOLA joins segments up to 10 ms apart,
 * which is audible on music even at tempo 1, and the tempo itself followed a
 * 125 ms rate estimate that jumps with frame-time jitter. Direct mode: when
 * the production rate has stayed at real time for 1 s, the samples are
 * written to the ring unchanged and only the AX resampling ratio moves, by at
 * most 0.5%, to keep the ring at DIRECT_TARGET (dynamic rate control). When
 * the ring runs low (the emulation fell behind) the stretch takes over again. */
/* 102 (SOUND_DIRECT_DEEP): physical 94, Clockwork Knight 2 at 60 fps had 6
 * underruns and 3 falls back to the stretch in its stages, at single frames
 * of 35-50 ms (one emulated frame late plus the next one's gap): the 50 ms
 * cushion was used up. 80 ms (3528 samples) rides over them; the writer still
 * stays below RING-GUARD (5120+735 < 6144). Latency +30 ms. */
#ifndef SOUND_DIRECT_TARGET
#define SOUND_DIRECT_TARGET 2205
#endif
#ifndef SOUND_DIRECT_MAX
#define SOUND_DIRECT_MAX 4096
#endif
enum { DIRECT_TARGET=SOUND_DIRECT_TARGET, DIRECT_LOW=441, DIRECT_MAX=SOUND_DIRECT_MAX };
static int direct;
static double rate_slow=44100.0;
static OSTime good_since;
static float src_applied=1.f,src_smooth=1.f;
static u32 direct_since_adjust;
static void set_src(float factor);
#endif
static s16 *ring[2];
static AXVoice *voice[2];
static u32 write_pos,zeroed_end; // zeroed_end: ring is silent from write_pos up to here
static int ready,stopped,muted;
/* 71: output device (-1 both, 0 TV only, 1 GamePad only: the screen chosen
 * for the game) and menu pause (voices stopped, not restarted by ProcUI). */
static int route=-1,paused;
static AXVoiceDeviceMixData mix[2][6];
static unsigned volume=100;
static float base_ratio=1.f;
static MgxSoundStats stats;

static u32 play_pos(void) {
   AXVoiceOffsets offs;
   AXGetVoiceOffsets(voice[0],&offs);
   return offs.currentOffset&MASK;
}
static void zero_ring(u32 from,u32 count) {
   unsigned c;
   for(c=0;c<2;++c) {
      u32 first=from&MASK,n=count;
      if(first+n>RING) {memset(ring[c]+first,0,(RING-first)*2);n-=RING-first;first=0;}
      memset(ring[c]+first,0,n*2);
   }
}
static void store_ring(void) {DCStoreRange(ring[0],RING*2);DCStoreRange(ring[1],RING*2);}
/* Physical test52: flushing the whole 32 KiB ring and re-zeroing 8 KiB of guard
 * on every hand-over cost more than the stretch itself. Flush and zero only
 * what changed: [from, from+count) of the ring, wrapping. */
static void store_span(u32 from,u32 count) {
   unsigned c;
   if(count>=RING) {store_ring();return;}
   for(c=0;c<2;++c) {
      u32 first=from&MASK,n=count;
      if(first+n>RING) {DCStoreRange(ring[c]+first,(RING-first)*2);n-=RING-first;first=0;}
      DCStoreRange(ring[c]+first,n*2);
   }
}
/* Keep GUARD zeroed samples after write_pos, zeroing only the new part. */
static void extend_guard(void) {
   const u32 want=write_pos+GUARD,have=zeroed_end;
   const u32 missing=(want-have)&MASK;
   if(missing && missing<=GUARD) {zero_ring(have,missing);store_span(have,missing);}
   else if(missing) {zero_ring(write_pos,GUARD);store_span(write_pos,GUARD);}
   zeroed_end=want&MASK;
}
static void apply_volume(void) {
   AXVoiceVeData ve={0,0};unsigned c;
   ve.volume=muted?0:(uint16_t)(0x8000u*(volume>100?100:volume)/100u);
   for(c=0;c<2;++c) {AXVoiceBegin(voice[c]);AXSetVoiceVe(voice[c],&ve);AXVoiceEnd(voice[c]);}
}
#ifdef MERCURYGX2_SOUND_DIRECT
static void set_src(float factor) {
   unsigned c;
   src_applied=factor;stats.src_ppm=(int)((factor-1.f)*1e6f);
   if(!voice[0])return;
   for(c=0;c<2;++c) {AXVoiceBegin(voice[c]);AXSetVoiceSrcRatio(voice[c],base_ratio*factor);AXVoiceEnd(voice[c]);}
}
#endif
/* The stream starts again START samples ahead of the voice position `play`,
 * over a silent ring (stretch and rate control from scratch). */
static void restart_stream(u32 play) {
   write_pos=(play+START)&MASK;zeroed_end=(play+START+GUARD)&MASK;
   mgx_stretch_reset(&stretch);rate_est=44100.0;fifo_avg=FIFO_TARGET;tempo_now=1.0;window_start=0;window_frames=0;rate_windows=0;
#ifdef MERCURYGX2_SOUND_DIRECT
   if(direct)++stats.direct_exits;
   direct=0;stats.direct=0;rate_slow=44100.0;good_since=0;direct_since_adjust=0;src_smooth=1.f;set_src(1.f);
#endif
}
/* (Re)start both voices at sample 0 of a zeroed ring, in one AX frame. */
static void start_voices(void) {
   unsigned c;
   memset(ring[0],0,RING*2);memset(ring[1],0,RING*2);store_ring();
   for(c=0;c<2;++c)AXVoiceBegin(voice[c]);
   for(c=0;c<2;++c) {
      AXVoiceOffsets offs;
      memset(&offs,0,sizeof(offs));
      offs.dataType=AX_VOICE_FORMAT_LPCM16;offs.loopingEnabled=AX_VOICE_LOOP_ENABLED;
      offs.loopOffset=0;offs.endOffset=RING-1;offs.currentOffset=0;offs.data=ring[c];
      AXSetVoiceOffsets(voice[c],&offs);
      AXSetVoiceState(voice[c],AX_VOICE_STATE_PLAYING);
   }
   for(c=0;c<2;++c)AXVoiceEnd(voice[c]);
   stopped=0;restart_stream(0);
}
static void stop_voices(void) {
   unsigned c;
   for(c=0;c<2;++c) {AXVoiceBegin(voice[c]);AXSetVoiceState(voice[c],AX_VOICE_STATE_STOPPED);AXVoiceEnd(voice[c]);}
   stopped=1;
}
static uint32_t on_release(void *unused) {(void)unused;if(ready && !stopped)stop_voices();return 0;}
static uint32_t on_acquire(void *unused) {(void)unused;if(ready && stopped && !paused)start_voices();return 0;}

static void setup_voice(unsigned c) {
   static AXVoiceDeviceMixData silent[6];
   AXVoiceBegin(voice[c]);
   AXSetVoiceType(voice[c],0);
   AXSetVoiceDeviceMix(voice[c],AX_DEVICE_TYPE_TV,0,route==1?silent:mix[c]);
   AXSetVoiceDeviceMix(voice[c],AX_DEVICE_TYPE_DRC,0,route==0?silent:mix[c]);
   AXSetVoiceSrcType(voice[c],AX_VOICE_SRC_TYPE_LINEAR);
   AXSetVoiceSrcRatio(voice[c],base_ratio);
   AXVoiceEnd(voice[c]);
}

static void SNDWiiUDeInit(void);
static int SNDWiiUInit(void) {
   static int callbacks;
   unsigned c;
   if(ready)return 0;
   memset(&stats,0,sizeof(stats));
   if(!AXIsInit()) {
      AXInitParams params;memset(&params,0,sizeof(params));
      params.renderer=AX_INIT_RENDERER_48KHZ;params.pipeline=AX_INIT_PIPELINE_SINGLE;
      AXInitWithParams(&params);
   }
   for(c=0;c<2;++c) {
      // The DSP reads the samples: keep each buffer inside one 512 MiB physical block.
      ring[c]=memalign(0x40,RING*2);
      if(!ring[c]) {stats.error=1;SNDWiiUDeInit();return -1;}
      {
         const u32 start=OSEffectiveToPhysical((uint32_t)(uintptr_t)ring[c])&0x1fffffff;
         if((start+RING*2)&0xe0000000) {stats.error=2;SNDWiiUDeInit();return -1;}
      }
      voice[c]=AXAcquireVoice(31,NULL,NULL);
      if(!voice[c]) {stats.error=3;SNDWiiUDeInit();return -1;}
   }
   memset(mix,0,sizeof(mix));
   mix[0][0].bus[0].volume=0x8000; // left voice -> left channel
   mix[1][1].bus[0].volume=0x8000; // right voice -> right channel
   base_ratio=44100.f/(float)AXGetInputSamplesPerSec();
   for(c=0;c<2;++c)setup_voice(c);
   ready=1;apply_volume();start_voices();
   if(!callbacks) { // ProcUI keeps them for the process
      ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE,on_release,NULL,40);
      ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE,on_acquire,NULL,40);
      callbacks=1;
   }
   stats.ready=1;
   return 0;
}
static void SNDWiiUDeInit(void) {
   unsigned c;
   if(ready && !stopped)stop_voices();
   for(c=0;c<2;++c) {
      if(voice[c]) {AXFreeVoice(voice[c]);voice[c]=NULL;}
      free(ring[c]);ring[c]=NULL;
   }
   if(AXIsInit())AXQuit();
   ready=0;stats.ready=0;
}
static int SNDWiiUReset(void) {return 0;}
static int SNDWiiUChangeVideoFormat(int vertfreq) {(void)vertfreq;return 0;}
/* The voice passed the writer: restart ahead of it over silence. */
static u32 ring_level(void) {
   const u32 play=play_pos();u32 buffered=(write_pos-play)&MASK;
   if(buffered>RING-GUARD) {
      ++stats.underruns;
      zero_ring(play,START+GUARD);store_span(play,START+GUARD);
      write_pos=(play+START)&MASK;zeroed_end=(play+START+GUARD)&MASK;buffered=START;
   }
   return buffered;
}
static void ring_write(const int16_t *stereo,u32 count) {
   u32 i;
   for(i=0;i<count;++i) {const u32 at=(write_pos+i)&MASK;ring[0][at]=stereo[i*2];ring[1][at]=stereo[i*2+1];}
   store_span(write_pos,count);
   write_pos=(write_pos+count)&MASK;stats.samples+=count;
}
/* Samples the SCSP may hand over now. */
static u32 SNDWiiUGetAudioSpace(void) {
   u32 buffered;
   if(!ready || stopped)return 0;
#ifdef MERCURYGX2_SOUND_DIRECT
   if(stretch_mode && direct) {buffered=ring_level();return buffered>=DIRECT_MAX?0:DIRECT_MAX-buffered;}
#endif
   if(stretch_mode)return mgx_stretch_space(&stretch)<4096?mgx_stretch_space(&stretch):4096;
   buffered=ring_level();
   return buffered>=TARGET?0:TARGET-buffered;
}
static void update_tempo(u32 frames) {
   const OSTime now=OSGetSystemTime();
   if(!window_start) {window_start=now;window_frames=0;return;}
   window_frames+=frames;
   {  const uint64_t us=(uint64_t)OSTicksToMicroseconds(now-window_start);
      if(us>=SOUND_WINDOW_US) { // 125 ms windows, each averaged 50% in (tuned on the frame times of test52)
         const double rate=window_frames*1e6/(double)us;
         rate_est=rate_windows++?rate_est*0.5+rate*0.5:rate;window_start=now;window_frames=0;
#ifdef MERCURYGX2_SOUND_DIRECT
         rate_slow=rate_slow*0.8+rate*0.2; /* ~0.6 s */
         if(rate_slow<44100.0*0.985 || rate<44100.0*0.9)good_since=0;
         else if(!good_since)good_since=now;
#endif
      } }
   fifo_avg=fifo_avg*0.9+0.1*(double)mgx_stretch_pending(&stretch);
   {  // Floor 0.35: the BIOS logo without frameskip ran at 32-39% (test52).
      double tempo=rate_est/44100.0*(1.0+SOUND_GAIN*(fifo_avg-FIFO_TARGET)/FIFO_TARGET);
      if(tempo<0.35)tempo=0.35;else if(tempo>1.1)tempo=1.1;
      tempo_now=tempo;
      {const unsigned t=(unsigned)(tempo*1000.0);if(!stats.min_ratio_x1000 || t<stats.min_ratio_x1000)stats.min_ratio_x1000=t;}
   }
}
static void SNDWiiUUpdateAudio(u32 *left,u32 *right,u32 count) {
   u32 i;
   if(!ready || stopped || !count)return;
   if(count>4096)count=4096;
   for(i=0;i<count;++i) {
      s32 l=(s32)left[i],r=(s32)right[i];
      if(l>32767)l=32767;else if(l<-32768)l=-32768;
      if(r>32767)r=32767;else if(r<-32768)r=-32768;
      stereo_tmp[i*2]=(int16_t)l;stereo_tmp[i*2+1]=(int16_t)r;
   }
   if(!stretch_mode) {
      if(count>TARGET)count=TARGET;
      ring_level();ring_write(stereo_tmp,count);
   }
#ifdef MERCURYGX2_SOUND_DIRECT
   else if(direct) {
      u32 level=ring_level();
      if(level<DIRECT_LOW) {
         /* behind real time: back to the stretch, which refills from scratch */
         direct=0;stats.direct=0;++stats.direct_exits;good_since=0;rate_slow=44100.0*0.9;
         set_src(1.f);mgx_stretch_reset(&stretch);
         mgx_stretch_push(&stretch,stereo_tmp,count);update_tempo(count);
      } else {
         if(count>DIRECT_MAX-level && level<DIRECT_MAX)count=DIRECT_MAX-level;
         if(level<DIRECT_MAX)ring_write(stereo_tmp,count);
         stats.direct_samples+=count;update_tempo(count);
         direct_since_adjust+=count;
         if(direct_since_adjust>=735) { /* about once per emulated frame */
            float err=((float)ring_level()-(float)DIRECT_TARGET)/(float)DIRECT_TARGET;
            if(err>1.f)err=1.f;else if(err<-1.f)err=-1.f;
            src_smooth=src_smooth*0.9f+0.1f*(1.f+0.005f*err);
            if(src_smooth-src_applied>0.0002f || src_applied-src_smooth>0.0002f)set_src(src_smooth);
            direct_since_adjust=0;
         }
      }
   }
#endif
   else {
      mgx_stretch_push(&stretch,stereo_tmp,count);
      update_tempo(count);
      while(ring_level()<TARGET) {
         const u32 n=mgx_stretch_pull(&stretch,stereo_tmp,MGX_STRETCH_SEQ-MGX_STRETCH_OVL,tempo_now);
         if(!n)break;
         ring_write(stereo_tmp,n);
      }
      stats.stretch_segments=stretch.segments;stats.dropped=stretch.dropped_frames;
#ifdef MERCURYGX2_SOUND_DIRECT
      /* real time for 1 s and the stretch near tempo 1: hand over its unread
         input unchanged and continue direct */
      if(good_since && OSTicksToMilliseconds(OSGetSystemTime()-good_since)>=1000 && tempo_now>0.97) {
         const u32 pending=mgx_stretch_pending(&stretch),from=(u32)stretch.position;
         u32 n=pending,level=ring_level();
         if(n>DIRECT_MAX-level)n=level<DIRECT_MAX?DIRECT_MAX-level:0;
         if(n)ring_write(stretch.in+from*2,n);
         mgx_stretch_reset(&stretch);
         direct=1;stats.direct=1;++stats.direct_entries;direct_since_adjust=0;src_smooth=1.f;
      }
#endif
   }
   extend_guard();
}
void mgx_sound_route(int device) {
   static AXVoiceDeviceMixData silent[6];
   unsigned c;
   route=device<0?-1:device?1:0;
   if(!ready)return;
   for(c=0;c<2;++c) {
      AXVoiceBegin(voice[c]);
      AXSetVoiceDeviceMix(voice[c],AX_DEVICE_TYPE_TV,0,route==1?silent:mix[c]);
      AXSetVoiceDeviceMix(voice[c],AX_DEVICE_TYPE_DRC,0,route==0?silent:mix[c]);
      AXVoiceEnd(voice[c]);
   }
}
/* 0.5.1: a menu pause keeps the voices playing over a silent ring instead of
 * stopping them. Physical 91 (Mortal Kombat): after some resumes the
 * restarted voices reported running but stayed at sample 0 (SOUND STALL
 * level 1, play=0 running=1); a stop and start again did not help, new
 * voices did. Not changing the voice state avoids that. The ring is zeroed
 * whole, so nothing old loops during the pause; the resume writes ahead of
 * the voice. HOME (ProcUI release) still stops and restarts the voices. */
void mgx_sound_pause(int pause) {
   paused=pause!=0;
   if(!ready)return;
   if(stopped) {if(!paused)start_voices();return;}
   if(paused) {memset(ring[0],0,RING*2);memset(ring[1],0,RING*2);store_ring();}
   else restart_stream(play_pos());
}
static void SNDWiiUMuteAudio(void) {muted=1;if(ready)apply_volume();}
static void SNDWiiUUnMuteAudio(void) {muted=0;if(ready)apply_volume();}
static void SNDWiiUSetVolume(int v) {volume=v<0?0:(unsigned)v;if(ready)apply_volume();}

void mgx_sound_stats(MgxSoundStats *out) {if(out)*out=stats;}

/* Output watchdog (see sound_ax.h). Normal play moves the position every AX
 * frame (3 ms); a menu pause stops the voices (stopped=1) and is not watched. */
static u32 watch_play;
static OSTime watch_since,watch_recovered;
static unsigned watch_level;
int mgx_sound_watch(unsigned *play_out,int *running_out) {
   const OSTime now=OSGetSystemTime();
   u32 play;int level;
   if(!ready || stopped) {watch_since=0;return 0;}
   play=play_pos();
   if(play!=watch_play || !watch_since) {
      watch_play=play;watch_since=now;
      /* moving again for 2 s since the last recovery: start over at level 1 */
      if(watch_level && OSTicksToMilliseconds(now-watch_recovered)>=2000)watch_level=0;
      return 0;
   }
   if(OSTicksToMilliseconds(now-watch_since)<150)return 0;
   if(play_out)*play_out=play;
   if(running_out)*running_out=AXIsVoiceRunning(voice[0]);
   ++stats.stalls;
   level=(int)(watch_level<3?++watch_level:3);
   if(level==1) {
      ++stats.restarts;
      stop_voices();start_voices();
   } else if(level==2) {
      unsigned c;
      ++stats.reacquires;
      stop_voices();
      for(c=0;c<2;++c) {
         AXFreeVoice(voice[c]);
         voice[c]=AXAcquireVoice(31,NULL,NULL);
         if(!voice[c]) { /* none left: AX again at once */
            level=3;break;
         }
         setup_voice(c);
      }
      if(level==2) {apply_volume();start_voices();}
   }
   if(level==3) {
      const MgxSoundStats keep=stats; /* Init clears the counters */
      SNDWiiUDeInit();SNDWiiUInit();
      {  const unsigned now_ready=stats.ready,now_error=stats.error;
         stats=keep;stats.ready=now_ready;stats.error=now_error;
         ++stats.reinits; }
      if(ready && paused)stop_voices();
   }
   watch_recovered=now;watch_since=0;
   return level;
}

SoundInterface_struct SNDWiiU = {
   SNDCORE_WIIU_AX,
   "Wii U AX",
   SNDWiiUInit,
   SNDWiiUDeInit,
   SNDWiiUReset,
   SNDWiiUChangeVideoFormat,
   SNDWiiUUpdateAudio,
   SNDWiiUGetAudioSpace,
   SNDWiiUMuteAudio,
   SNDWiiUUnMuteAudio,
   SNDWiiUSetVolume,
#ifdef USE_SCSPMIDI
   NULL,NULL,NULL
#endif
};
