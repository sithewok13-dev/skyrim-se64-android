/* Opt-in HOST diagnostics, separate from the original I/O protocol on stderr.
 * SE64_CONTENTION=1 writes contention.jsonl in the owning run directory.
 * Only native metadata is observed; all shared fields use atomic accesses.
 * A 100 ms sample is not an instantaneous scheduler or x86 memory oracle. */
#ifndef SE64_CONTENTION64_H
#define SE64_CONTENTION64_H
#include <pthread.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <fcntl.h>
enum{SE_CT_GUEST,SE_CT_TURN,SE_CT_RESOLVE,SE_CT_COMPILE,SE_CT_IMPORT,SE_CT_DONE,SE_CT_PHASES,SE_CT_ROWS=192};
typedef struct{unsigned phase;uint64_t target;}SeContentionScope64;
typedef struct{
 long tid;clockid_t clock;uint64_t seq,guest,target,since,cpu_since;
#if defined(__APPLE__)
 mach_port_t port; /* Added (iOS): the owner's thread, read by the sampler */
#endif
 unsigned phase,held,parallel;
 uint64_t wall[SE_CT_PHASES],cpu[SE_CT_PHASES],entries[SE_CT_PHASES];
}SeContentionRow64;
static SeContentionRow64 se_ct_rows64[SE_CT_ROWS];
static _Thread_local SeContentionRow64*se_ct_mine64;
static _Thread_local int se_ct_attempted64;
static pthread_once_t se_ct_once64=PTHREAD_ONCE_INIT;
static pthread_t se_ct_thread64;
static int se_ct_enabled64,se_ct_started64,se_ct_stop64;
static inline uint64_t se_ct_now64(clockid_t clock){struct timespec t;if(clock_gettime(clock,&t))return 0;return (uint64_t)t.tv_sec*UINT64_C(1000000000)+t.tv_nsec;}
#if defined(__APPLE__)
/* Added (iOS): the owner reads its own CPU time the same way the sampler
 * reads it (thread_info through the thread's port), so both sides of a
 * subtraction come from one clock. That clock is only updated when the
 * kernel records the thread's times, so the sampler's figure for a phase
 * still running is approximate and can read 0 (a diagnostic only). */
#define se_ct_cpu64(r) se_compat_thread_cpu_ns(r->port)
#else
#define se_ct_cpu64(r) se_ct_now64(r->clock)
#endif
static inline void se_ct_sample64(FILE*out,uint64_t now){
 for(unsigned i=0;i<SE_CT_ROWS;++i){SeContentionRow64*r=&se_ct_rows64[i];long tid=__atomic_load_n(&r->tid,__ATOMIC_ACQUIRE);if(tid<=0)continue;
  uint64_t seq=__atomic_load_n(&r->seq,__ATOMIC_ACQUIRE);if(seq&1)continue;
  uint64_t guest=__atomic_load_n(&r->guest,__ATOMIC_RELAXED),target=__atomic_load_n(&r->target,__ATOMIC_RELAXED),since=__atomic_load_n(&r->since,__ATOMIC_RELAXED),cpu_since=__atomic_load_n(&r->cpu_since,__ATOMIC_RELAXED);
  unsigned phase=__atomic_load_n(&r->phase,__ATOMIC_RELAXED),held=__atomic_load_n(&r->held,__ATOMIC_RELAXED),parallel=__atomic_load_n(&r->parallel,__ATOMIC_RELAXED);
  uint64_t wall[SE_CT_PHASES],cpu[SE_CT_PHASES],entries[SE_CT_PHASES];
  for(unsigned j=0;j<SE_CT_PHASES;++j){wall[j]=__atomic_load_n(&r->wall[j],__ATOMIC_RELAXED);cpu[j]=__atomic_load_n(&r->cpu[j],__ATOMIC_RELAXED);entries[j]=__atomic_load_n(&r->entries[j],__ATOMIC_RELAXED);}
#if defined(__APPLE__)
  uint64_t cpu_now=se_compat_thread_cpu_ns(r->port); /* Added (iOS): another thread's CPU time */
#else
  uint64_t cpu_now=se_ct_now64(r->clock);
#endif
  if(seq!=__atomic_load_n(&r->seq,__ATOMIC_ACQUIRE)||phase>=SE_CT_PHASES)continue;
  if(now>=since)wall[phase]+=now-since;
  if(cpu_now>=cpu_since&&cpu_now)cpu[phase]+=cpu_now-cpu_since;
  fprintf(out,"{\"ns\":%llu,\"tid\":%ld,\"guest\":%llu,\"phase\":%u,\"target\":%llu,\"held\":%u,\"parallel\":%u,\"cpu_available\":%s,\"wall_ns\":[",(unsigned long long)now,tid,(unsigned long long)guest,phase,(unsigned long long)target,held,parallel,cpu_now?"true":"false");
  for(unsigned j=0;j<SE_CT_PHASES;++j)fprintf(out,"%s%llu",j?",":"",(unsigned long long)wall[j]);
  fputs("],\"cpu_ns\":[",out);for(unsigned j=0;j<SE_CT_PHASES;++j)fprintf(out,"%s%llu",j?",":"",(unsigned long long)cpu[j]);
  fputs("],\"entries\":[",out);for(unsigned j=0;j<SE_CT_PHASES;++j)fprintf(out,"%s%llu",j?",":"",(unsigned long long)entries[j]);fputs("]}\n",out);
 }
 fflush(out);
}
static void*se_ct_sampler64(void*raw){FILE*out=raw;
 while(!__atomic_load_n(&se_ct_stop64,__ATOMIC_RELAXED)){struct timespec d={0,100000000};nanosleep(&d,NULL);se_ct_sample64(out,se_ct_now64(CLOCK_MONOTONIC));}
 fclose(out);return NULL;
}
static void se_ct_init64(void){
 const char*v=getenv("SE64_CONTENTION");if(!v||strcmp(v,"1"))return;
 int fd=open("contention.jsonl",O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);if(fd<0)return;
 FILE*out=fdopen(fd,"w");if(!out){close(fd);return;}
 if(pthread_create(&se_ct_thread64,NULL,se_ct_sampler64,out)){fclose(out);return;}
 se_ct_started64=se_ct_enabled64=1;
}
static inline SeContentionRow64*se_ct_row64(void){
 if(se_ct_mine64)return se_ct_mine64;
 if(se_ct_attempted64)return NULL;
 se_ct_attempted64=1;
 pthread_once(&se_ct_once64,se_ct_init64);if(!se_ct_enabled64)return NULL;
 for(unsigned i=0;i<SE_CT_ROWS;++i){SeContentionRow64*r=&se_ct_rows64[i];long empty=0;
  if(!__atomic_compare_exchange_n(&r->tid,&empty,-1,0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED))continue;
#if defined(__APPLE__)
  /* Added (iOS): no clock id names another thread, so the owner and the
   * sampler both read the thread's CPU time through its mach port
   * (se_ct_cpu64). r->clock is set only to keep the row filled in. */
  r->clock=CLOCK_THREAD_CPUTIME_ID;r->port=se_compat_thread_cpu_port();
  if(r->port==MACH_PORT_NULL){__atomic_store_n(&r->tid,0,__ATOMIC_RELEASE);return NULL;}
#else
  if(pthread_getcpuclockid(pthread_self(),&r->clock)){__atomic_store_n(&r->tid,0,__ATOMIC_RELEASE);return NULL;}
#endif
  r->since=se_ct_now64(CLOCK_MONOTONIC);r->cpu_since=se_ct_cpu64(r);r->phase=SE_CT_GUEST;
  se_ct_mine64=r;__atomic_store_n(&r->tid,(long)SE64_OS_GETTID(),__ATOMIC_RELEASE);return r;
 }
 return NULL;
}
static inline SeContentionScope64 se_ct_begin64(unsigned phase,uint64_t target){
 SeContentionScope64 old={SE_CT_GUEST,0};SeContentionRow64*r=se_ct_row64();if(!r||phase>=SE_CT_PHASES)return old;
 old.phase=__atomic_load_n(&r->phase,__ATOMIC_RELAXED);old.target=__atomic_load_n(&r->target,__ATOMIC_RELAXED);
 __atomic_add_fetch(&r->seq,1,__ATOMIC_ACQ_REL);
 uint64_t now=se_ct_now64(CLOCK_MONOTONIC),cpu=se_ct_cpu64(r),since=__atomic_load_n(&r->since,__ATOMIC_RELAXED),cpu_since=__atomic_load_n(&r->cpu_since,__ATOMIC_RELAXED);
 if(now>=since)__atomic_add_fetch(&r->wall[old.phase],now-since,__ATOMIC_RELAXED);
 if(cpu>=cpu_since&&cpu)__atomic_add_fetch(&r->cpu[old.phase],cpu-cpu_since,__ATOMIC_RELAXED);
 __atomic_store_n(&r->since,now,__ATOMIC_RELAXED);__atomic_store_n(&r->cpu_since,cpu,__ATOMIC_RELAXED);
 __atomic_store_n(&r->target,target,__ATOMIC_RELAXED);__atomic_store_n(&r->phase,phase,__ATOMIC_RELAXED);__atomic_add_fetch(&r->entries[phase],1,__ATOMIC_RELAXED);
 __atomic_add_fetch(&r->seq,1,__ATOMIC_RELEASE);return old;
}
static inline void se_ct_end64(SeContentionScope64 old){(void)se_ct_begin64(old.phase,old.target);}
static inline void se_ct_held64(unsigned held){SeContentionRow64*r=se_ct_row64();if(r)__atomic_store_n(&r->held,held,__ATOMIC_RELAXED);}
static inline void se_ct_identity64(uint64_t guest,unsigned parallel){SeContentionRow64*r=se_ct_row64();if(r){__atomic_store_n(&r->guest,guest,__ATOMIC_RELAXED);__atomic_store_n(&r->parallel,parallel,__ATOMIC_RELAXED);}}
static inline void se_ct_finish64(void){(void)se_ct_begin64(SE_CT_DONE,0);}
/* Owning test/process only, after guest threads have joined. */
static inline void se_ct_shutdown64(void){if(se_ct_started64){__atomic_store_n(&se_ct_stop64,1,__ATOMIC_RELAXED);pthread_join(se_ct_thread64,NULL);se_ct_started64=0;}}
#endif
