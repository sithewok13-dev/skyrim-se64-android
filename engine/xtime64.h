/* MSVCP140 extern "C" long long __cdecl _Xtime_get_ticks(void) (MS STL xtime.cpp):
 * GetSystemTimePreciseAsFileTime FILETIME minus _Epoch 0x19DB1DED53E8000 = 100ns ticks
 * since 1970-01-01 UTC. The FILETIME comes from the caller's declared clock; the
 * post-prefix profile anchors it at the fixture wall time and advances it with the
 * native suspend-aware CLOCK_BOOTTIME clock, so chrono deadlines expire across
 * device sleep. No arguments; RAX only. */
#ifndef SE64_XTIME64_H
#define SE64_XTIME64_H
#include "runtime.h"
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include "time_scale64.h"
#include <time.h>
#define SE_XTIME_EPOCH64 INT64_C(0x19DB1DED53E8000)
static inline int se_xtime_get_ticks_import64(SeCpu*c,uint64_t filetime){
 if(c->error)return c->error;if(filetime>(uint64_t)INT64_MAX)return c->error=SE_TARGET;
 uint64_t ret=se_load(c,c->r[4],8);if(c->error)return c->error;
 c->r[0]=(uint64_t)((int64_t)filetime-SE_XTIME_EPOCH64);c->rip=ret;c->r[4]+=8;return SE_OK;
}
/* Anchored advancing FILETIME: anchor + elapsed native CLOCK_BOOTTIME in 100ns units.
 * Scaled variant (time_scale64.h): the elapsed part is divided by the scale
 * divisor (advances at real/divisor); the anchor value and the divisor=1
 * identity profile are unchanged. */
typedef struct{uint64_t anchor_filetime;struct timespec anchor;int ready;}SeAdvancingClock64;
static inline int se_advancing_filetime64_scaled(SeAdvancingClock64*s,const SeTimeScale64*scale,uint64_t anchor_filetime,uint64_t*out){
 struct timespec now;if(clock_gettime(SE64_OS_CLOCK_BOOTTIME,&now))return -1;
 if(!s->ready){s->anchor_filetime=anchor_filetime;s->anchor=now;s->ready=1;}
 int64_t ns=0;
 if(se_time_scale_elapsed_ns64(scale,&s->anchor,&now,&ns))return -1;
 uint64_t ticks=(uint64_t)ns/100;if(s->anchor_filetime>UINT64_MAX-ticks)return -1;*out=s->anchor_filetime+ticks;return 0;
}
static inline int se_advancing_filetime64(SeAdvancingClock64*s,uint64_t anchor_filetime,uint64_t*out){
 return se_advancing_filetime64_scaled(s,(const SeTimeScale64*)0,anchor_filetime,out);
}
#endif
