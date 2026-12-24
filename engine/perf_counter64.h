/* Post-prefix performance counter profile shared by KERNEL32
 * QueryPerformanceCounter/Frequency and MSVCP140 _Query_perf_counter/
 * _Query_perf_frequency (steady_clock). Frequency stays 1e9 as in the strict
 * prefix; the counter starts at se_perf_post_prefix_anchor64(prefix value) and
 * advances with native CLOCK_BOOTTIME nanoseconds, so it stays monotonic
 * through system suspend as Windows QPC does, and never runs backwards
 * relative to the constant prefix value (signed). No Windows TSC/HPET rate or jitter claim. */
#ifndef SE64_PERF_COUNTER64_H
#define SE64_PERF_COUNTER64_H
#include "abi.h"
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include "time_scale64.h"
#include <pthread.h>
#include <time.h>
#define SE_PERF_FREQUENCY64 UINT64_C(1000000000)
typedef struct{pthread_mutex_t gate;uint64_t anchor;struct timespec start;int ready;}SeAdvancingCounter64;
/* Scaled variant (time_scale64.h): elapsed CLOCK_BOOTTIME nanoseconds
 * are divided by the scale divisor, so the counter advances at real/divisor
 * while the anchor value (prefix fixture) and the identity divisor=1 profile
 * stay unchanged. */
static inline int se_advancing_counter64_scaled(SeAdvancingCounter64*s,const SeTimeScale64*scale,uint64_t anchor,uint64_t*out){
 if(!s||!out)return -1;
 if(pthread_mutex_lock(&s->gate))return -1;
 /* Sample under the anchor lock. A pre-lock sample can be older than the
  * first anchor installed by another thread and spuriously stop the clock. */
 struct timespec now;if(clock_gettime(SE64_OS_CLOCK_BOOTTIME,&now)){pthread_mutex_unlock(&s->gate);return -1;}
 if(!s->ready){s->anchor=anchor;s->start=now;s->ready=1;}
 int64_t ns=0;int ok=!se_time_scale_elapsed_ns64(scale,&s->start,&now,&ns);uint64_t base=s->anchor;pthread_mutex_unlock(&s->gate);
 if(!ok)return -1;
 /* LARGE_INTEGER is signed; the declared prefix fixture value may be negative. Continue it as
  * a signed count and fail only on signed overflow. */
 if(ns<0||(int64_t)base>INT64_MAX-ns)return -1;*out=base+(uint64_t)ns;return 0;
}
static inline int se_advancing_counter64(SeAdvancingCounter64*s,uint64_t anchor,uint64_t*out){
 return se_advancing_counter64_scaled(s,(const SeTimeScale64*)0,anchor,out);
}
/* Post-prefix anchor: Windows QPC is non-negative. The declared prefix fixture
 * value can be negative as LARGE_INTEGER (oracle artifact); the original then
 * computes negative "now - 0" frame intervals and spins forever. A negative
 * prefix value is replaced by a declared positive uptime (1h in 1e9 ticks), a
 * forward jump for every prefix-recorded value; a non-negative one is kept. */
#define SE_PERF_DECLARED_UPTIME64 UINT64_C(3600000000000)
static inline uint64_t se_perf_post_prefix_anchor64(uint64_t prefix){return (int64_t)prefix<0?SE_PERF_DECLARED_UPTIME64:prefix;}
/* long long _Query_perf_counter(void) / _Query_perf_frequency(void): RAX only. */
static inline int se_msvcp_perf_import64(SeCpu*c,uint64_t value){
 uint64_t ret=se_load(c,c->r[4],8);if(c->error)return c->error;c->r[0]=value;c->rip=ret;c->r[4]+=8;return SE_OK;
}
/* BOOL QueryPerformanceCounter/Frequency(LARGE_INTEGER*): validate slot and output before storing; TRUE. */
static inline int se_kernel_perf_import64(SeCpu*c,uint64_t value){
 uint64_t out=se_winarg(c,0);if(c->error)return c->error;if(!out)return c->error=SE_TARGET; /* NULL: access violation on Windows, unmodeled */
 if(!se_ptr(c,c->r[4],8,0)||!se_ptr(c,out,8,1))return c->error;
 se_store(c,out,value,8);uint64_t ret=se_load(c,c->r[4],8);if(c->error)return c->error;c->r[0]=1;c->rip=ret;c->r[4]+=8;return SE_OK;
}
#endif
