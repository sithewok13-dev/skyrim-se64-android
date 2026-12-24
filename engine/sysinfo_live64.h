/* Post-prefix system-info clocks (se64-glm-k32sysinfo).
 * GetTickCount64 and GetSystemTimeAsFileTime are frozen fixture constants in
 * the strict prefix; post-prefix they must advance MONOTONICALLY from the
 * accepted prefix fixture profile (never backwards, never a fabricated jump):
 * the uptime provider latches the prefix fixture milliseconds once and adds
 * native CLOCK_BOOTTIME elapsed time (optionally divided by the shared
 * SE64_TIME_SCALE divisor like every other guest clock). The FILETIME import
 * stores a caller-supplied value; the generated driver feeds it from the same
 * declared-UTC advancing clock as _Xtime_get_ticks, so wall-clock APIs stay
 * mutually consistent. Provider failure is an explicit stop, never fake time.
 */
#ifndef SE64_SYSINFO_LIVE64_H
#define SE64_SYSINFO_LIVE64_H
#include "crt.h"
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include "time_scale64.h"
#include <pthread.h>
#include <time.h>
typedef struct{pthread_mutex_t gate;const SeTimeScale64*scale;uint64_t anchor_ms;struct timespec start;int ready;}SeSysinfoTick64;
/* Latch anchor/scale for the first use. anchor_ms is the prefix fixture value;
 * scale may be NULL (identity). Once latched (first provider call pending or
 * done) later, different values are ignored: the anchor never moves. */
static inline void se_sysinfo_tick64_anchor(SeSysinfoTick64*s,uint64_t anchor_ms,const SeTimeScale64*scale){
    if(!s)return;
    if(pthread_mutex_lock(&s->gate))return;
    if(!s->ready){s->anchor_ms=anchor_ms;s->scale=scale;}
    pthread_mutex_unlock(&s->gate);
}
/* SeUptime64-compatible provider (int(*)(void*,uint64_t*)): anchor_ms +
 * floor(scaled elapsed CLOCK_BOOTTIME ns / 1e6). First call fixes the lazy
 * anchor instant; every later call is >= the previous value. BOOTTIME includes
 * suspend elapsed time, matching Windows GetTickCount64 uptime semantics. */
static inline int se_sysinfo_tick64_provider(void*context,uint64_t*out){
    SeSysinfoTick64*s=context;struct timespec now;
    if(!s||!out)return 0;
    if(pthread_mutex_lock(&s->gate))return 0;
    /* The timestamp and lazy anchor must have the same mutex order. */
    if(clock_gettime(SE64_OS_CLOCK_BOOTTIME,&now)){pthread_mutex_unlock(&s->gate);return 0;}
    if(!s->ready){s->start=now;s->ready=1;}
    struct timespec start=s->start;const SeTimeScale64*scale=s->scale;uint64_t base=s->anchor_ms;
    pthread_mutex_unlock(&s->gate);
    int64_t ns=0;
    if(se_time_scale_elapsed_ns64(scale,&start,&now,&ns))return 0;
    if(base>UINT64_MAX-(uint64_t)ns/1000000)return 0;
    *out=base+(uint64_t)ns/1000000;return 1;
}
/* VOID GetSystemTimeAsFileTime(LPFILETIME): 8-byte store, private void-RAX
 * convention (RAX=0), no other guest state touched. */
static inline int se_system_time_as_filetime_import64(SeCpu*c,uint64_t filetime){
    uint64_t out=se_winarg(c,0);if(c->error)return c->error;
    if(!se_ptr(c,out,8,1))return c->error;
    se_store(c,out,filetime,8);if(c->error)return c->error;
    return se_crt_return(c,0);
}
/* Declared-UTC wall providers (se64-glm-time64). The generated driver feeds
 * _time64/_ftime64/GetLocalTime from the same advancing FILETIME clock as
 * GetSystemTimeAsFileTime/_Xtime_get_ticks. clock follows the
 * se_advancing_filetime64 convention: 0 = success (FILETIME, 100 ns since 1601),
 * nonzero = failure. Output is seconds/millis since 1970; a clock failure or a
 * FILETIME before the Unix epoch is rejected (callers stop explicitly). */
#define SE_FILETIME_UNIX_EPOCH64 UINT64_C(116444736000000000)
typedef struct{int(*clock)(void*,uint64_t*);void*context;}SeWallLive64;
static inline int se_wall_live_milli64(void*state,uint64_t*seconds,uint32_t*millis){
    const SeWallLive64*w=state;uint64_t ft;
    if(!w||!w->clock||!seconds||!millis||w->clock(w->context,&ft)||ft<SE_FILETIME_UNIX_EPOCH64)return 0;
    ft-=SE_FILETIME_UNIX_EPOCH64;*seconds=ft/UINT64_C(10000000);*millis=(uint32_t)(ft%UINT64_C(10000000)/UINT64_C(10000));return 1;
}
static inline int se_wall_live_seconds64(void*state,uint64_t*seconds){
    uint32_t millis;return se_wall_live_milli64(state,seconds,&millis);
}
#endif
