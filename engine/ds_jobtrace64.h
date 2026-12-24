/* Opt-in per-guest-thread import/wait accounting (SE64_JOBTRACE=<seconds>).
 *
 * Diagnostic only: it never reads or writes guest state (no SeCpu, no guest
 * memory, no registers, no LastError). The driver calls it around one import
 * dispatch with the calling CPU's own step counter; every counter is owned by
 * the calling host thread, so no atomics and no locks are needed on the hot
 * path. A printing thread only *reads* other rows (relaxed), which can tear a
 * 64-bit counter on a 32-bit host; the HOST profile is x86-64 where aligned
 * 64-bit loads are single-copy atomic.
 *
 * Why it exists: the six original JobThreads hold a large share of the
 * serialized guest turn. This tells us, per thread, (a) how many guest steps
 * and import calls it makes, (b) how many blocking calls it makes, with the
 * timeout argument histogram and the host time actually spent inside them, and
 * (c) whether those waits return immediately (a spin dressed as a wait) or
 * really block. Paired with SE64_TURN_PROFILE=2 (per-thread PC histogram) this
 * answers "polling an empty task table" vs "doing needed work".
 *
 * Output (stderr, every SE64_JOBTRACE seconds, and once at process exit when
 * SE64_JOBTRACE_FINAL=1):
 *   jobtrace mono_s=<s> tid=<tid> steps=<n> dsteps=<n> calls=<n> dcalls=<n>
 *            wait=<n> wait_ms=<n> imm=<n> inf=<n> r0=<n> r258=<n> rother=<n>
 *            sleep=<n> sleep0=<n> sleep_ms=<n> sw=<n> setev=<n> relsem=<n>
 *            to=<b0,b1,b2,b3,b4,b5>
 *   jobtrace_top tid=<tid> tgt=0x<target> n=<count>   (up to 6 per thread)
 * Buckets: to[0]=0 ms, to[1]=1..15, to[2]=16..999, to[3]=1000..65535,
 *          to[4]=INFINITE (0xffffffff), to[5]=other.
 * "imm" counts waits that returned in < 1 ms of host time (i.e. did not
 * block); r0/r258/rother are the WaitForSingleObject* result classes.
 * Target addresses are the driver's import thunks (0x7001000000+); map them
 * with the private thunks.txt (never committed here).
 */
#ifndef SE64_DS_JOBTRACE64_H
#define SE64_DS_JOBTRACE64_H
#include <stdint.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>

#define SE_DS_JT_ROWS 64
#define SE_DS_JT_SLOTS 128
#define SE_DS_JT_TOP 6
#define SE_DS_JT_TO 6
#define SE_DS_JT_IMM_NS UINT64_C(1000000) /* < 1 ms in the wait call = did not block */

/* The imports this profile knows how to classify. Everything else is only
 * counted in the per-thread target table. */
#define SE_DS_JT_WAIT_OBJECT UINT64_C(0x7001000810)   /* (handle,ms)      */
#define SE_DS_JT_WAIT_OBJECT_EX UINT64_C(0x7001000040)/* (handle,ms,alert)*/
#define SE_DS_JT_WAIT_MULTI UINT64_C(0x7001000550)    /* (n,h*,waitAll,ms) */
#define SE_DS_JT_SLEEP UINT64_C(0x7001000880)         /* (ms)             */
#define SE_DS_JT_SWITCH UINT64_C(0x7001000480)        /* ()               */
#define SE_DS_JT_SET_EVENT UINT64_C(0x7001000020)     /* (h)              */
#define SE_DS_JT_RELEASE_SEM UINT64_C(0x7001000820)   /* (h,n,prev*)      */
#define SE_DS_JT_THRD_SLEEP UINT64_C(0x7001001560)    /* (timespec*)      */

typedef struct {
 long tid;
 uint64_t calls, steps_mark;
 uint64_t wait_calls, wait_ns, wait_imm, wait_inf, wait_res[3];
 uint64_t sleep_calls, sleep_zero, sleep_ns;
 uint64_t switch_calls, setev_calls, relsem_calls, thrdsleep_calls;
 uint64_t to[SE_DS_JT_TO];
 uint64_t key[SE_DS_JT_SLOTS], count[SE_DS_JT_SLOTS];
} SeDsJobTraceRow;

static SeDsJobTraceRow se_ds_jt_rows[SE_DS_JT_ROWS];
static uint64_t se_ds_jt_next_print;
static __thread SeDsJobTraceRow*se_ds_jt_mine;

static inline uint64_t se_ds_jt_now64(void){
 struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);
 return (uint64_t)ts.tv_sec*UINT64_C(1000000000)+(uint64_t)ts.tv_nsec;
}
/* SE64_JOBTRACE=<seconds>; 0/unset/absent keeps the whole profile off. */
static inline uint64_t se_ds_jt_period64(void){
 static uint64_t period=UINT64_MAX;
 uint64_t v=__atomic_load_n(&period,__ATOMIC_ACQUIRE);
 if(v!=UINT64_MAX)return v;
 const char*e=getenv("SE64_JOBTRACE");unsigned long long s=e?strtoull(e,NULL,10):0;
 uint64_t want=(e&&s>=1&&s<=3600)?(uint64_t)s*UINT64_C(1000000000):0;
 uint64_t expected=UINT64_MAX;
 __atomic_compare_exchange_n(&period,&expected,want,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
 return __atomic_load_n(&period,__ATOMIC_ACQUIRE);
}
static inline int se_ds_jt_on64(void){return se_ds_jt_period64()!=0&&se_ds_jt_period64()!=UINT64_MAX;}

/* One row per host thread. tid is cached in TLS (one gettid per thread); a fork
 * child inherits the TLS pointer but gets a new tid, so the cached pointer is
 * validated against the live tid on every use only when the cache is stale. */
static inline SeDsJobTraceRow*se_ds_jt_row64(void){
 long tid=(long)SE64_OS_GETTID();
 SeDsJobTraceRow*r=se_ds_jt_mine;
 if(r&&r->tid==tid)return r;
 for(unsigned i=0;i<SE_DS_JT_ROWS;++i){
  SeDsJobTraceRow*c=&se_ds_jt_rows[i];
  if(c->tid==tid){se_ds_jt_mine=c;return c;}
  if(!c->tid){c->tid=tid;se_ds_jt_mine=c;return c;}
 }
 return NULL; /* more than 64 guest threads: not counted, never fatal */
}
static inline void se_ds_jt_count64(SeDsJobTraceRow*r,uint64_t target){
 uint64_t h=(target*UINT64_C(0x9e3779b97f4a7c15))>>57; /* 7 bits */
 for(unsigned k=0;k<SE_DS_JT_SLOTS;++k){
  uint64_t*key=&r->key[(h+k)&(SE_DS_JT_SLOTS-1)];
  if(*key==target){++r->count[(h+k)&(SE_DS_JT_SLOTS-1)];return;}
  if(!*key){*key=target;r->count[(h+k)&(SE_DS_JT_SLOTS-1)]=1;return;}
 }
}
static inline void se_ds_jt_bucket64(SeDsJobTraceRow*r,uint64_t ms){
 if(ms==0)++r->to[0];
 else if(ms<16)++r->to[1];
 else if(ms<1000)++r->to[2];
 else if(ms<65536)++r->to[3];
 else if((uint32_t)ms==0xffffffffu)++r->to[4];
 else ++r->to[5];
}
static inline void se_ds_jt_tick64(void);
/* Called before the import dispatch. Returns a start stamp for timed targets
 * (0 = not timed). steps is the calling CPU's own guest step counter. */
static inline uint64_t se_ds_jt_begin64(uint64_t steps,uint64_t target){
 if(!se_ds_jt_on64())return 0;
 SeDsJobTraceRow*r=se_ds_jt_row64();if(!r)return 0;
 ++r->calls;r->steps_mark=steps;
 se_ds_jt_count64(r,target);
 se_ds_jt_tick64();
 if(target==SE_DS_JT_WAIT_OBJECT||target==SE_DS_JT_WAIT_OBJECT_EX||target==SE_DS_JT_WAIT_MULTI||target==SE_DS_JT_SLEEP)
  return se_ds_jt_now64();
 return 0;
}
/* Called after the import dispatch with the same target/rc/stamp. Reads the
 * guest argument registers through the two pre-narrowed values the driver
 * extracts; no guest memory is touched here. */
static inline void se_ds_jt_end64(uint64_t target,int rc,uint64_t t0,uint64_t ms_arg,uint64_t steps){
 if(!t0)return;
 SeDsJobTraceRow*r=se_ds_jt_row64();if(!r)return;
 uint64_t dt=se_ds_jt_now64()-t0;
 r->steps_mark=steps;
 if(target==SE_DS_JT_SLEEP){
  ++r->sleep_calls;r->sleep_ns+=dt;if(ms_arg==0)++r->sleep_zero;
  se_ds_jt_bucket64(r,ms_arg);
  return;
 }
 ++r->wait_calls;r->wait_ns+=dt;
 if(dt<SE_DS_JT_IMM_NS)++r->wait_imm;
 if((uint32_t)ms_arg==0xffffffffu)++r->wait_inf;
 se_ds_jt_bucket64(r,ms_arg);
 if(rc==0)++r->wait_res[0];
 else if((uint32_t)rc==258u)++r->wait_res[1];
 else ++r->wait_res[2];
}
static inline void se_ds_jt_plain64(uint64_t target){
 if(!se_ds_jt_on64())return;
 SeDsJobTraceRow*r=se_ds_jt_row64();if(!r)return;
 if(target==SE_DS_JT_SWITCH)++r->switch_calls;
 else if(target==SE_DS_JT_SET_EVENT)++r->setev_calls;
 else if(target==SE_DS_JT_RELEASE_SEM)++r->relsem_calls;
 else if(target==SE_DS_JT_THRD_SLEEP)++r->thrdsleep_calls;
}
static inline void se_ds_jt_dump64(int final){
 uint64_t now=se_ds_jt_now64();
 fprintf(stderr,"jobtrace mono_s=%llu final=%d\n",(unsigned long long)(now/UINT64_C(1000000000)),final);
 for(unsigned i=0;i<SE_DS_JT_ROWS;++i){
  SeDsJobTraceRow*r=&se_ds_jt_rows[i];
  long tid=__atomic_load_n(&r->tid,__ATOMIC_ACQUIRE);if(!tid)continue;
  uint64_t calls=__atomic_load_n(&r->calls,__ATOMIC_RELAXED);
  uint64_t steps=__atomic_load_n(&r->steps_mark,__ATOMIC_RELAXED);
  fprintf(stderr,"jobtrace tid=%ld steps=%llu calls=%llu wait=%llu wait_ms=%llu imm=%llu inf=%llu"
                 " r0=%llu r258=%llu rother=%llu sleep=%llu sleep0=%llu sleep_ms=%llu"
                 " sw=%llu setev=%llu relsem=%llu thrdsleep=%llu to=%llu,%llu,%llu,%llu,%llu,%llu\n",
   tid,(unsigned long long)steps,(unsigned long long)calls,
   (unsigned long long)__atomic_load_n(&r->wait_calls,__ATOMIC_RELAXED),
   (unsigned long long)(__atomic_load_n(&r->wait_ns,__ATOMIC_RELAXED)/UINT64_C(1000000)),
   (unsigned long long)__atomic_load_n(&r->wait_imm,__ATOMIC_RELAXED),
   (unsigned long long)__atomic_load_n(&r->wait_inf,__ATOMIC_RELAXED),
   (unsigned long long)__atomic_load_n(&r->wait_res[0],__ATOMIC_RELAXED),
   (unsigned long long)__atomic_load_n(&r->wait_res[1],__ATOMIC_RELAXED),
   (unsigned long long)__atomic_load_n(&r->wait_res[2],__ATOMIC_RELAXED),
   (unsigned long long)__atomic_load_n(&r->sleep_calls,__ATOMIC_RELAXED),
   (unsigned long long)__atomic_load_n(&r->sleep_zero,__ATOMIC_RELAXED),
   (unsigned long long)(__atomic_load_n(&r->sleep_ns,__ATOMIC_RELAXED)/UINT64_C(1000000)),
   (unsigned long long)__atomic_load_n(&r->switch_calls,__ATOMIC_RELAXED),
   (unsigned long long)__atomic_load_n(&r->setev_calls,__ATOMIC_RELAXED),
   (unsigned long long)__atomic_load_n(&r->relsem_calls,__ATOMIC_RELAXED),
   (unsigned long long)__atomic_load_n(&r->thrdsleep_calls,__ATOMIC_RELAXED),
   (unsigned long long)__atomic_load_n(&r->to[0],__ATOMIC_RELAXED),
   (unsigned long long)__atomic_load_n(&r->to[1],__ATOMIC_RELAXED),
   (unsigned long long)__atomic_load_n(&r->to[2],__ATOMIC_RELAXED),
   (unsigned long long)__atomic_load_n(&r->to[3],__ATOMIC_RELAXED),
   (unsigned long long)__atomic_load_n(&r->to[4],__ATOMIC_RELAXED),
   (unsigned long long)__atomic_load_n(&r->to[5],__ATOMIC_RELAXED));
  /* up to SE_DS_JT_TOP most frequent targets of this thread (cumulative counts;
   * already printed slots are skipped, nothing is consumed) */
  unsigned used[SE_DS_JT_TOP];unsigned nused=0;
  for(unsigned k=0;k<SE_DS_JT_TOP;++k){
   unsigned best=0;uint64_t bestn=0;int taken=0;
   for(unsigned s=0;s<SE_DS_JT_SLOTS;++s){
    uint64_t n=__atomic_load_n(&r->count[s],__ATOMIC_RELAXED);
    if(!n||n<=bestn)continue;
    for(unsigned u=0;u<nused;++u)if(used[u]==s){taken=1;break;}
    if(taken){taken=0;continue;}
    best=s;bestn=n;
   }
   if(!bestn)break;
   used[nused++]=best;
   fprintf(stderr,"jobtrace_top tid=%ld tgt=0x%llx n=%llu\n",tid,
     (unsigned long long)r->key[best],(unsigned long long)bestn);
  }
 }
 fflush(stderr);
}
/* Cheap deadline check from the printing thread; called on every counted
 * dispatch (one relaxed load when the deadline is far away). */
static inline void se_ds_jt_tick64(void){
 uint64_t period=se_ds_jt_period64();if(!period)return;
 uint64_t now=se_ds_jt_now64(),next=__atomic_load_n(&se_ds_jt_next_print,__ATOMIC_RELAXED);
 if(!next){__atomic_compare_exchange_n(&se_ds_jt_next_print,&next,now+period,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED);return;}
 if(now<next)return;
 if(__atomic_compare_exchange_n(&se_ds_jt_next_print,&next,now+period,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED))se_ds_jt_dump64(0);
}
#endif
