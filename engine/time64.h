/* Native64-bit milliseconds since boot, including suspended time on Linux/
 * Android. Independent service contract; not Windows timer quantization or
 * original kernel DLL execution. Provider failure stops without fake time. */
#ifndef SE64_TIME64_H
#define SE64_TIME64_H
#include <time.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include "crt.h"
typedef int(*SeUptime64)(void*,uint64_t*);
static inline int se_posix_uptime64(void*unused,uint64_t*out){
 (void)unused;
#if defined(CLOCK_BOOTTIME) || defined(__APPLE__)
 struct timespec t;if(clock_gettime(SE64_OS_CLOCK_BOOTTIME,&t)||t.tv_sec<0||t.tv_nsec<0||t.tv_nsec>=1000000000||
 (uint64_t)t.tv_sec>(UINT64_MAX-999)/1000)return 0;
 *out=(uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000;return 1;
#else
 (void)out;return 0;
#endif
}
static inline int se_tickcount64_import(SeCpu*c,SeUptime64 provider,void*context){
 if(c->error)return c->error;uint64_t result=0;
 if(!provider||!provider(context,&result))return c->error=SE_TARGET;
 return se_crt_return(c,result);
}
#endif
