/* SE64 guest time dilation (opt-in experiment): SE64_TIME_SCALE=<divisor>.
 * The recompiled guest runs far slower than native while its clocks would
 * otherwise advance in real time, so time-budgeted engine work ("process the
 * queue until N ms elapsed") makes almost no progress per frame. With a
 * divisor S every guest-visible clock advances at real_time/S and every guest
 * timeout/sleep lasts guest*S real milliseconds, so relative semantics
 * (budgets, deadlines, spin exits, waits) stay consistent.
 *
 * Contract: divisor 1 (env unset/empty/invalid) is the exact identity -- same
 * values, granularity, stops and native sleeps as the unscaled profile.
 * Scaling is applied only to the ELAPSED part after each clock's own lazy
 * anchor: the anchor value itself (prefix fixture value or native first read)
 * is returned unchanged, so the strict prefix stays byte-identical and no
 * clock ever steps backwards. Post-prefix QPC, GetTickCount/timeGetTime,
 * GetTickCount64, and declared UTC FILETIME all use suspend-aware
 * CLOCK_BOOTTIME, so their elapsed portion includes device sleep. All scaled
 * clock families share the same rate/divisor.
 * Strict-prefix GetSystemTimeAsFileTime/_time64/GetTickCount64 values remain
 * their captured fixtures; only the post-prefix providers advance. Timeouts
 * measured against a frozen strict-prefix fixture are not multiplied. */
#ifndef SE64_TIME_SCALE64_H
#define SE64_TIME_SCALE64_H
#include <stdint.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <time.h>

#define SE_TIME_SCALE_ENV64 "SE64_TIME_SCALE"
#define SE_TIME_SCALE_MAX64 UINT64_C(1000000000)

typedef struct SeTimeScale64{uint64_t divisor;}SeTimeScale64;

/* Parse the env var once at setup. Unset/empty -> identity. "0", trailing
 * junk or values above SE_TIME_SCALE_MAX64 are invalid: identity plus one
 * stderr line (fail-safe; an experiment knob is never a guest-visible
 * success path). Returns 0 always; s->divisor is 1 on any refusal. */
static inline int se_time_scale_setup64(SeTimeScale64*s,const char*name){
 s->divisor=1;
 const char*v=name?getenv(name):NULL;
 if(!v||!*v)return 0;
 char*end=0;unsigned long long d=strtoull(v,&end,10);
 if(!end||end==v||*end||d<1){
  fprintf(stderr,"se_time_scale_invalid env=%s value=%s identity=1\n",name,v);return 0;}
 if(d>SE_TIME_SCALE_MAX64){
  fprintf(stderr,"se_time_scale_clamped env=%s value=%llu max=%llu\n",name,d,
   (unsigned long long)SE_TIME_SCALE_MAX64);d=SE_TIME_SCALE_MAX64;}
 s->divisor=d;
 fprintf(stderr,"se_time_scale env=%s divisor=%llu guest_clock_rate=real/%llu timeout_rate=real*%llu\n",
  name,(unsigned long long)d,(unsigned long long)d,(unsigned long long)d);
 return 0;
}
static inline uint64_t se_time_scale_divisor64(const SeTimeScale64*s){
 return s&&s->divisor?s->divisor:UINT64_C(1);}
/* Floor-divided elapsed nanoseconds between two samples of the SAME host
 * monotonic clock. now<start (clock went backwards) is an error: never
 * fabricate guest time. */
static inline int se_time_scale_elapsed_ns64(const SeTimeScale64*s,
 const struct timespec*start,const struct timespec*now,int64_t*out){
 int64_t ns=(int64_t)(now->tv_sec-start->tv_sec)*INT64_C(1000000000)
  +(now->tv_nsec-start->tv_nsec);
 if(ns<0||!out)return -1;
 *out=ns/(int64_t)se_time_scale_divisor64(s);return 0;
}
/* Guest->real timeout multiplier, 64-bit milliseconds, saturating. The 0
 * (poll) and all-ones (INFINITE-style) sentinels pass through unchanged:
 * zero stays zero and infinite stays infinite, only finite values dilate. */
static inline uint64_t se_time_scale_timeout64(const SeTimeScale64*s,uint64_t ms){
 if(!ms||ms==UINT64_MAX)return ms;
 uint64_t d=se_time_scale_divisor64(s);
 return ms>UINT64_MAX/d?UINT64_MAX:ms*d;
}
/* DWORD variant for Sleep/WaitFor* imports: finite values are multiplied and
 * clamped just below UINT32_MAX so the scaled timeout can never alias the
 * INFINITE sentinel (0xFFFFFFFF) of the unscaled API. */
static inline uint32_t se_time_scale_timeout_dword64(const SeTimeScale64*s,uint32_t ms){
 if(!ms||ms==UINT32_MAX)return ms;
 uint64_t scaled=se_time_scale_timeout64(s,ms);
 return scaled>=UINT32_MAX?UINT32_MAX-1:(uint32_t)scaled;
}
/* Scaled GetTickCount/timeGetTime-style uptime provider (signature-compatible
 * with SeUptime64/SeWinmmTick64: int(*)(void*,uint64_t*)). First call
 * anchors on the native CLOCK_BOOTTIME milliseconds (strict-prefix value
 * unchanged) and stores a BOOTTIME sample; later calls return
 * base + floor(elapsed_boottime_ns/divisor/1e6), including suspend. gate must be initialized
 * (PTHREAD_MUTEX_INITIALIZER) before the first call; scale may be assigned
 * once up front or per call by the wrapper. Failure (clock read, backwards
 * sample, lock) returns 0: the import stops, no fake time. */
typedef struct{pthread_mutex_t gate;const SeTimeScale64*scale;int ready;
 uint64_t base_ms;struct timespec start;}SeScaledTickcount64;
static inline int se_scaled_tickcount64(void*context,uint64_t*out){
 SeScaledTickcount64*s=context;
 if(!s||!out)return 0;
 struct timespec boot;
 if(se_time_scale_divisor64(s->scale)==1){ /* identity: exact native value, no anchor */
  if(clock_gettime(SE64_OS_CLOCK_BOOTTIME,&boot))return 0;
  if(boot.tv_sec<0||boot.tv_nsec<0||boot.tv_nsec>=1000000000
   ||(uint64_t)boot.tv_sec>(UINT64_MAX-999999)/1000)return 0;
  *out=(uint64_t)boot.tv_sec*1000+(uint64_t)boot.tv_nsec/1000000;return 1;
 }
 if(pthread_mutex_lock(&s->gate))return 0;
 /* Sample the same suspend-aware clock under the lazy-anchor lock. A delayed
  * caller must not compare a stale pre-lock sample with a newer anchor. */
 if(clock_gettime(SE64_OS_CLOCK_BOOTTIME,&boot)){pthread_mutex_unlock(&s->gate);return 0;}
 if(!s->ready){
  if(boot.tv_sec<0||boot.tv_nsec<0||boot.tv_nsec>=1000000000
   ||(uint64_t)boot.tv_sec>(UINT64_MAX-999999)/1000){pthread_mutex_unlock(&s->gate);return 0;}
  s->base_ms=(uint64_t)boot.tv_sec*1000+(uint64_t)boot.tv_nsec/1000000;
  s->start=boot;s->ready=1;
 }
 uint64_t value=s->base_ms;int64_t elapsed=0;
 int ok=!se_time_scale_elapsed_ns64(s->scale,&s->start,&boot,&elapsed)
  &&value<=UINT64_MAX-(uint64_t)elapsed/1000000;
 if(ok)value+=(uint64_t)elapsed/1000000;
 pthread_mutex_unlock(&s->gate);
 if(!ok)return 0;
 *out=value;return 1;
}
#endif
