/* Startup services, with injectable providers for original-code oracles.
 * Return-register handling for void APIs is private to this bridge. No claim
 * is made about Windows' volatile registers or full kernel compatibility.
 */
#ifndef SE64_PLATFORM_POSIX_H
#define SE64_PLATFORM_POSIX_H
#include <time.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include <unistd.h>
#include <sys/syscall.h>
#include "abi.h"
#include "se_crt_win64.h"
typedef struct {
    void *context;
    uint64_t (*filetime)(void *);
    uint64_t (*thread_id)(void *);
    uint64_t (*process_id)(void *);
    uint64_t (*counter)(void *); /* nanosecond ticks; frequency below is1e9 */
} SePlatform;
enum { SE_FILETIME=0,SE_THREAD_ID=1,SE_PROCESS_ID=2,SE_PERF_COUNTER=3,SE_PERF_FREQUENCY=4,SE_CURRENT_THREAD=5 };
static inline int se_startup_import(SeCpu *c,SePlatform *p,unsigned service){
    /* GetCurrentThread has no provider dependency or owned handle. Windows'
     * caller-relative pseudo handle is (HANDLE)(LONG_PTR)-2 on Win64.
     * Preflight the genuine return slot before changing architectural state.
     * https://learn.microsoft.com/windows/win32/api/processthreadsapi/nf-processthreadsapi-getcurrentthread
     */
    if(service==SE_CURRENT_THREAD){
        uint64_t resume=se_crt_load8_fast64(c,c->r[4]);if(c->error)return c->error;
        c->r[0]=UINT64_MAX-1;c->r[4]+=8;c->rip=resume;return SE_OK;
    }
    uint64_t v=0;
    if(service==SE_FILETIME||service==SE_PERF_COUNTER||service==SE_PERF_FREQUENCY){
        /* Preflight the 8-byte out pointer BEFORE any architectural state
         * changes: a stop must leave registers and memory unchanged. */
        uint64_t out=se_winarg(c,0);
        if(!se_ptr(c,out,8,1)||c->error)return c->error;
        v=service==SE_FILETIME?p->filetime(p->context)
         :(service==SE_PERF_COUNTER?p->counter(p->context):UINT64_C(1000000000));
        se_store(c,out,v,8);c->r[0]=service==SE_FILETIME?0:1;
    }else if(service==SE_THREAD_ID)c->r[0]=(uint32_t)p->thread_id(p->context);
    else if(service==SE_PROCESS_ID)c->r[0]=(uint32_t)p->process_id(p->context);
    else{c->error=SE_TARGET;return c->error;}
    if(c->error)return c->error;
    c->rip=se_crt_load8_fast64(c,c->r[4]);if(c->error)return c->error;c->r[4]+=8;
    return SE_OK;
}
static inline uint64_t se_posix_filetime(void *unused){
    (void)unused;struct timespec t;
    if(clock_gettime(CLOCK_REALTIME,&t)!=0)return 0;
    return ((uint64_t)t.tv_sec+UINT64_C(11644473600))*UINT64_C(10000000)+(uint64_t)t.tv_nsec/100;
}
static inline uint64_t se_posix_counter(void *unused){
    (void)unused;struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t)!=0)return 0;
    return (uint64_t)t.tv_sec*UINT64_C(1000000000)+(uint64_t)t.tv_nsec;
}
static inline uint64_t se_posix_process(void *unused){(void)unused;return (uint32_t)getpid();}
static inline uint64_t se_posix_thread(void *unused){(void)unused;return (uint32_t)SE64_OS_GETTID();}
static inline SePlatform se_posix_platform(void){
    SePlatform p={NULL,se_posix_filetime,se_posix_thread,se_posix_process,se_posix_counter};return p;
}
#endif
