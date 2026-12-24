/* Native DWORD milliseconds of monotonic boot uptime, including suspend on
 * Linux/Android. No Windows quantization/original-kernel-clock oracle claim. */
#ifndef SE64_TICKCOUNT32_H
#define SE64_TICKCOUNT32_H
#include "time64.h"
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
static inline int se_tickcount_millis32(int64_t seconds,int64_t nanoseconds,uint32_t*out){
 if(!out||seconds<0||nanoseconds<0||nanoseconds>=INT64_C(1000000000))return 0;
 /* Reduce before multiplying: even INT64_MAX seconds cannot overflow this
  * uint64 intermediate, and the result is exact modulo2^32 milliseconds. */
 uint64_t ms=(uint64_t)(uint32_t)seconds*1000+(uint64_t)nanoseconds/1000000;
 *out=(uint32_t)ms;return 1;
}
static inline int se_posix_tickcount32(void*unused,uint64_t*out){
 (void)unused;if(!out)return 0;
#if defined(CLOCK_BOOTTIME) || defined(__APPLE__)
 struct timespec t;uint32_t value;
 if(clock_gettime(SE64_OS_CLOCK_BOOTTIME,&t)||!se_tickcount_millis32(t.tv_sec,t.tv_nsec,&value))return 0;
 *out=value;return 1;
#else
 return 0;
#endif
}
static inline int se_tickcount32_import(SeCpu*c,SeUptime64 provider,void*context){
 if(c->error)return c->error;
 /* Reject invalid genuine return before invoking any provider side effect. */
 if(!se_ptr(c,c->r[4],8,0))return c->error;
 uint64_t value;if(!provider||!provider(context,&value))return c->error=SE_TARGET;
 return se_crt_return(c,(uint32_t)value);
}
#endif
