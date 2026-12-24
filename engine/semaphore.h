/* Bounded unnamed semaphore contracts, native pthread waits/counting.
 * Opaque guest handles,64 inline slots plus growable stable nodes. Fresh slots are handed out first; once
 * every slot has been used, a closed slot is reused under a new handle
 * generation inside the fixed SE_SEM_SPAN handle span, so a closed handle stays
 * invalid until its slot generation wraps (mutex64 model). Names/security/APCs/
 * multiwait and arbitrary kernel handles remain open. Join all users before
 * teardown. */
#ifndef SE64_SEMAPHORE_H
#define SE64_SEMAPHORE_H
#include "events.h"
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include "livectl_switch64.h"
#include "jobpath64.h" /* R21 jobpath: jpsem targeted wake + jpwait BSJobs wait */
#define SE_SEM_BASE UINT64_C(0x7400000000)
enum{SE_SEM_MAX=64};
enum{SE_SEM_CREATE,SE_SEM_RELEASE,SE_SEM_WAIT,SE_SEM_CLOSE};
/* Handles SE_SEM_BASE .. SE_SEM_BASE+16*SE_SEM_SPAN (generation*MAX+slot),
 * i.e. 0x7400000000..0x743ffffff0: disjoint from every other token prefix. */
#define SE_SEM_SPAN (UINT64_C(1)<<26)
#define SE_SEM_GENERATIONS (SE_SEM_SPAN/SE_SEM_MAX)
typedef struct{pthread_cond_t condition;uint32_t active,count,maximum,waiters,gen;uint64_t fast_handle;uint32_t fast_seq;
 /* R21 jobpath: threads inside futex_wait on fast_seq (inc before the syscall, dec after; ALWAYS maintained) */
 uint32_t jp_sleeping;} __attribute__((aligned(64))) SeSemaphore;
typedef struct SeSemaphoreExtra64{struct SeSemaphoreExtra64*next;SeSemaphore object;uint64_t handle;}SeSemaphoreExtra64;
typedef struct{pthread_mutex_t gate;SeSemaphore objects[SE_SEM_MAX];unsigned count;
 /* round21:se64-glm-reuse: reuse state appended, original field order kept. */
 unsigned free_count;uint32_t free_slots[SE_SEM_MAX];
 SeSemaphoreExtra64*extra;uint64_t next_extra;} SeSemaphores;
static inline int se_sem_range(uint64_t h){return h>=SE_SEM_BASE&&h<SE_SEM_BASE+16*SE_SEM_SPAN;}
static inline uint64_t se_sem_handle(unsigned slot,uint32_t gen){return SE_SEM_BASE+16*((uint64_t)gen*SE_SEM_MAX+slot);}
static inline int se_sem_setup(SeSemaphores*t){memset(t,0,sizeof(*t));return pthread_mutex_init(&t->gate,NULL);}
static inline int se_sem_destroy(SeSemaphores*t){
 for(unsigned i=0;i<t->count;++i)if(__atomic_load_n(&t->objects[i].waiters,__ATOMIC_ACQUIRE))return EBUSY;
 for(SeSemaphoreExtra64*n=t->extra;n;n=n->next)if(__atomic_load_n(&n->object.waiters,__ATOMIC_ACQUIRE))return EBUSY;
 for(unsigned i=0;i<t->count;++i){int rc=pthread_cond_destroy(&t->objects[i].condition);if(rc)return rc;}
 while(t->extra){SeSemaphoreExtra64*n=t->extra;int rc=pthread_cond_destroy(&n->object.condition);if(rc)return rc;t->extra=n->next;free(n);}
 return pthread_mutex_destroy(&t->gate);
}
/* Extension handles use the previously unused +8 tag in the same token band.
 * Inline identities/generations and the fixed prefix snapshot stay unchanged.
 * Nodes never move while a native waiter drops the gate on its condition. */
static inline uint64_t se_sem_extra_create64(SeCpu*c,SeSemaphores*t,int32_t initial,int32_t maximum){
 if(t->next_extra>=SE_SEM_SPAN)return se_capacity_stop64(c,"semaphore_handle_tokens",t->next_extra,SE_SEM_SPAN,1);
 SeSemaphoreExtra64*n=t->extra;
 while(n&&n->object.active)n=n->next;
 if(!n){
  n=calloc(1,sizeof(*n));if(!n){se_win_error(c,8);return 0;}
  pthread_condattr_t attr;int rc=pthread_condattr_init(&attr);
  if(!rc){rc=SE64_OS_CONDATTR_SETCLOCK_MONOTONIC(&attr);if(!rc)rc=pthread_cond_init(&n->object.condition,&attr);pthread_condattr_destroy(&attr);}
  if(rc){free(n);se_win_error(c,8);return 0;}
  n->next=t->extra;t->extra=n;
 }
 n->handle=SE_SEM_BASE+16*(t->next_extra++)+8;
 n->object.active=1;n->object.count=(uint32_t)initial;n->object.maximum=(uint32_t)maximum;
 return n->handle;
}
static inline SeSemaphore*se_sem_locked(SeSemaphores*t,uint64_t handle){
 if(!se_sem_range(handle))return NULL;
 if((handle-SE_SEM_BASE)%16==8){for(SeSemaphoreExtra64*n=t->extra;n;n=n->next)if(n->handle==handle&&n->object.active)return &n->object;return NULL;}
 if((handle-SE_SEM_BASE)%16)return NULL;
 uint64_t index=(handle-SE_SEM_BASE)/16;unsigned i=(unsigned)(index%SE_SEM_MAX);uint32_t g=(uint32_t)(index/SE_SEM_MAX);
 return i<t->count&&t->objects[i].active&&t->objects[i].gen==g?&t->objects[i]:NULL;
}
/* Lock-free lookup for inline semaphore slots 0..SE_SEM_MAX-1 (extra nodes use t->gate). */
static inline SeSemaphore*se_sem_fast_lookup64(SeSemaphores*t,uint64_t handle){
 if(!se_sem_range(handle)||(handle-SE_SEM_BASE)%16)return NULL;
 unsigned i=(unsigned)(((handle-SE_SEM_BASE)/16)%SE_SEM_MAX);
 SeSemaphore*p=&t->objects[i];
 return __atomic_load_n(&p->fast_handle,__ATOMIC_ACQUIRE)==handle?p:NULL;
}
static inline int se_sem_try_consume64(SeSemaphore*p){
 uint32_t cnt=__atomic_load_n(&p->count,__ATOMIC_ACQUIRE);
 while(cnt>0u){
  if(__atomic_compare_exchange_n(&p->count,&cnt,cnt-1u,1,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return 1;
 }
 return 0;
}
static inline uint64_t se_sem_create(SeCpu*c,SeSemaphores*t,uint64_t security,int32_t initial,int32_t maximum,uint64_t name){
 if(security||name){c->error=SE_TARGET;return 0;}
 if(initial<0||maximum<=0||initial>maximum){se_win_error(c,87);return 0;}
 pthread_mutex_lock(&t->gate);
 unsigned slot;SeSemaphore*p;
 if(t->count<SE_SEM_MAX){ /* fresh slots first */
  slot=t->count;p=&t->objects[slot];pthread_condattr_t attr;int rc=pthread_condattr_init(&attr);
  if(!rc){rc=SE64_OS_CONDATTR_SETCLOCK_MONOTONIC(&attr);if(!rc)rc=pthread_cond_init(&p->condition,&attr);pthread_condattr_destroy(&attr);}
  if(rc){pthread_mutex_unlock(&t->gate);se_win_error(c,8);return 0;}
  p->gen=0;++t->count;
 }else if(t->free_count){
  /* The condition variable is idle (closed with no waiters) and stays
   * initialized; only the handle generation changes. */
  slot=t->free_slots[--t->free_count];p=&t->objects[slot];
  p->gen=(uint32_t)((p->gen+1)%SE_SEM_GENERATIONS);
 }else{uint64_t result=se_sem_extra_create64(c,t,initial,maximum);pthread_mutex_unlock(&t->gate);return result;}
 p->active=1;p->maximum=(uint32_t)maximum;
 __atomic_store_n(&p->count,(uint32_t)initial,__ATOMIC_RELAXED);
 __atomic_store_n(&p->waiters,0u,__ATOMIC_RELAXED);
 __atomic_store_n(&p->fast_seq,0u,__ATOMIC_RELAXED);
 __atomic_store_n(&p->jp_sleeping,0u,__ATOMIC_RELAXED);
 uint64_t result=se_sem_handle(slot,p->gen);
 __atomic_store_n(&p->fast_handle,result,__ATOMIC_RELEASE);
 pthread_mutex_unlock(&t->gate);return result;
}
/* Win32 ReleaseSemaphore(n) makes up to n waiters runnable. Opt-in
 * (SE64_SYNC_WAKE_ONE=1) wakes min(n,waiters) instead of broadcasting to every
 * waiter (thundering herd on the guest job-queue semaphores). Safe: waiters is
 * raised under the gate before the wait and lowered after reacquiring it, so
 * it never undercounts blocked threads; every woken waiter re-tests count, so
 * a stolen unit or a timed-out waiter cannot lose a wakeup. Default off. */
static inline int se_sync_wake_one_enabled64(void){
 static int enabled=-1;int v=__atomic_load_n(&enabled,__ATOMIC_ACQUIRE);
 if(v<0){const char*e=getenv("SE64_SYNC_WAKE_ONE");v=e&&e[0]=='1'&&!e[1];__atomic_store_n(&enabled,v,__ATOMIC_RELEASE);}
 return se64_livectl_switch_read64(&se64_livectl_wake_one64,v); /* livectl64.h live override */
}
static inline int se_sem_wake64(SeSemaphore*p,uint32_t amount){
 if(!se_sync_wake_one_enabled64())return pthread_cond_broadcast(&p->condition);
 uint32_t n=amount<p->waiters?amount:p->waiters;int rc=0;
 for(uint32_t i=0;i<n&&!rc;++i)rc=pthread_cond_signal(&p->condition);
 return rc;
}
static inline void se_sem_fast_wake64(SeSemaphore*p,uint32_t amount){
 uint32_t waiters=__atomic_load_n(&p->waiters,__ATOMIC_SEQ_CST); /*SYNCFAST:SEM_WAKE_CHECK*/
 if(waiters>0u&&se64_jp_sem_on64()){
  /* R21 jobpath jpsem: SEQ_CST seq bump, then wake exactly min(amount, sleeping); no syscall when nobody sleeps
   * (Dekker pair with the waiter's sleeping++ before futex_wait - see jobpath64.h). */
#ifndef SE64_JP_MUTANT_NOSEQ
  __atomic_fetch_add(&p->fast_seq,1u,__ATOMIC_SEQ_CST); /*JOBPATH:SEM_SEQ_BUMP*/
#endif
  uint32_t sleeping=__atomic_load_n(&p->jp_sleeping,__ATOMIC_SEQ_CST); /*JOBPATH:SEM_SLEEP_CHECK*/
#ifdef SE64_JP_MUTANT_SKIPALL
  sleeping=0u;
#endif
  if(!sleeping){__atomic_fetch_add(&se64_jp_stats64.sem_skips,1u,__ATOMIC_RELAXED);return;}
  uint32_t wake_n=amount<sleeping?amount:sleeping;
  if(wake_n>(uint32_t)INT32_MAX)wake_n=(uint32_t)INT32_MAX;
  __atomic_fetch_add(&se64_jp_stats64.sem_wakes,1u,__ATOMIC_RELAXED);
  __atomic_fetch_add(&se64_jp_stats64.sem_woken,wake_n,__ATOMIC_RELAXED);
  (void)se64_futex_wake_private64(&p->fast_seq,(int)wake_n);
  return;
 }
 if(waiters>0u){
  __atomic_fetch_add(&p->fast_seq,1u,__ATOMIC_RELEASE); /*SYNCFAST:SEM_SEQ_BUMP*/
  uint32_t wake_n=se_sync_wake_one_enabled64()?(amount<waiters?amount:waiters):(uint32_t)INT32_MAX;
  if(wake_n>(uint32_t)INT32_MAX)wake_n=(uint32_t)INT32_MAX;
  __atomic_fetch_add(&se64_syncfast_stats64.sem_futex_wakes,1u,__ATOMIC_RELAXED);
  (void)se64_futex_wake_private64(&p->fast_seq,(int)wake_n);
 }
}
static inline uint32_t se_sem_fast_release64(SeCpu*c,SeSemaphore*p,int32_t amount,uint64_t previous){
 if(amount<=0){se_win_error(c,87);return 0;}
 if(previous&&!se_ptr(c,previous,4,1))return 0;
 uint32_t cnt=__atomic_load_n(&p->count,__ATOMIC_ACQUIRE);
 for(;;){
  if((uint32_t)amount>p->maximum-cnt){se_win_error(c,298);return 0;}
  if(__atomic_compare_exchange_n(&p->count,&cnt,cnt+(uint32_t)amount,0,__ATOMIC_SEQ_CST,__ATOMIC_ACQUIRE))break; /*SYNCFAST:SEM_REL_CAS*/
 }
 if(previous)se_store(c,previous,cnt,4);
 se_sem_fast_wake64(p,(uint32_t)amount);
 return !c->error;
}
static inline uint32_t se_sem_fast_wait64(SeCpu*c,SeSemaphore*p,uint32_t milliseconds){
 /* Uncontended fast path: 0 locks, 0 syscalls. */
 if(se_sem_try_consume64(p))return 0;
 if(!milliseconds)return 258;
 /* Optional bounded lock-free spin (INFINITE waits only; finite timeouts never spin). */
 unsigned spin_us=milliseconds==UINT32_MAX?se64_syncfast_spin_us_get64():0u;
 if(spin_us){
  uint64_t deadline=se64_syncfast_now_ns64()+(uint64_t)spin_us*1000u;
  for(;;){
   if(se_sem_try_consume64(p)){
    __atomic_fetch_add(&se64_syncfast_stats64.sem_spin_hits,1u,__ATOMIC_RELAXED);
    return 0;
   }
   if(se64_syncfast_now_ns64()>=deadline)break;
   for(int i=0;i<16;++i)se64_syncfast_relax64();
  }
 }
 struct timespec end;
 if(milliseconds!=UINT32_MAX){
  if(clock_gettime(CLOCK_MONOTONIC,&end)){c->error=SE_TARGET;return 0;}
  end.tv_sec+=milliseconds/1000;end.tv_nsec+=(long)(milliseconds%1000)*1000000;
  if(end.tv_nsec>=1000000000){++end.tv_sec;end.tv_nsec-=1000000000;}
 }
 /* Contended futex wait: Dekker SEQ_CST pair with se_sem_fast_release64. */
 __atomic_fetch_add(&p->waiters,1u,__ATOMIC_SEQ_CST); /*SYNCFAST:SEM_WAIT_REG*/
 __atomic_fetch_add(&se64_syncfast_stats64.sem_futex_waits,1u,__ATOMIC_RELAXED);
 for(;;){
  uint32_t seq=__atomic_load_n(&p->fast_seq,__ATOMIC_ACQUIRE);
  uint32_t cnt=__atomic_load_n(&p->count,__ATOMIC_SEQ_CST); /*SYNCFAST:SEM_RECHECK*/
  while(cnt>0u){
   if(__atomic_compare_exchange_n(&p->count,&cnt,cnt-1u,1,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){
    __atomic_fetch_sub(&p->waiters,1u,__ATOMIC_RELAXED);return 0;
   }
  }
  struct timespec rem;const struct timespec*tp=NULL;
  if(milliseconds!=UINT32_MAX){
   int exp=se64_syncfast_rem64(&end,&rem);
   if(exp<0){__atomic_fetch_sub(&p->waiters,1u,__ATOMIC_RELAXED);c->error=SE_TARGET;return 0;}
   if(exp>0){__atomic_fetch_sub(&p->waiters,1u,__ATOMIC_RELAXED);return 258;}
   tp=&rem;
  }
#ifdef SE64_JP_TEST_WIDEN
  sched_yield(); /* HOST contract only: widen the recheck -> sleep window for the lost-wake mutants */
#endif
#ifndef SE64_JP_MUTANT_LATESLEEP
  __atomic_fetch_add(&p->jp_sleeping,1u,__ATOMIC_SEQ_CST); /*JOBPATH:SEM_SLEEP_REG*/
#endif
  int rc=se64_futex_wait_private64(&p->fast_seq,seq,tp);
#ifdef SE64_JP_MUTANT_LATESLEEP
  __atomic_fetch_add(&p->jp_sleeping,1u,__ATOMIC_SEQ_CST);
#endif
  __atomic_fetch_sub(&p->jp_sleeping,1u,__ATOMIC_RELEASE); /*JOBPATH:SEM_SLEEP_UNREG*/
  if(rc&&rc!=ETIMEDOUT){__atomic_fetch_sub(&p->waiters,1u,__ATOMIC_RELAXED);c->error=SE_TARGET;return 0;}
 }
}
static inline uint32_t se_sem_release(SeCpu*c,SeSemaphores*t,uint64_t handle,int32_t amount,uint64_t previous){
 se64_jobspin_reset_tls64();
 if(se64_syncfast_enabled64()){
  SeSemaphore*fp=se_sem_fast_lookup64(t,handle);
  if(__builtin_expect(fp!=NULL,1))return se_sem_fast_release64(c,fp,amount,previous);
 }
 pthread_mutex_lock(&t->gate);SeSemaphore*p=se_sem_locked(t,handle);
 if(!p){pthread_mutex_unlock(&t->gate);se_win_error(c,6);return 0;}
 if(amount<=0){pthread_mutex_unlock(&t->gate);se_win_error(c,87);return 0;}
 if((uint32_t)amount>p->maximum-p->count){pthread_mutex_unlock(&t->gate);se_win_error(c,298);return 0;}
 if(previous&&!se_ptr(c,previous,4,1)){pthread_mutex_unlock(&t->gate);return 0;}
 if(previous)se_store(c,previous,p->count,4);p->count+=(uint32_t)amount;int rc=se_sem_wake64(p,(uint32_t)amount);pthread_mutex_unlock(&t->gate);if(rc)c->error=SE_TARGET;return !c->error;
}
static inline uint32_t se_sem_wait_close(SeCpu*c,SeSemaphores*t,unsigned api,uint64_t handle,uint32_t milliseconds){
 if(api==SE_SEM_WAIT)se64_jobspin_reset_tls64();
 if(api==SE_SEM_WAIT&&se64_syncfast_enabled64()){
  SeSemaphore*fp=se_sem_fast_lookup64(t,handle);
  if(__builtin_expect(fp!=NULL,1))return se_sem_fast_wait64(c,fp,milliseconds);
 }
 pthread_mutex_lock(&t->gate);SeSemaphore*p=se_sem_locked(t,handle);uint32_t result=1;
 if(!p){pthread_mutex_unlock(&t->gate);se_win_error(c,6);return api==SE_SEM_WAIT?UINT32_MAX:0;}
 if(api==SE_SEM_CLOSE){if(__atomic_load_n(&p->waiters,__ATOMIC_ACQUIRE)){pthread_mutex_unlock(&t->gate);c->error=SE_TARGET;return 0;}__atomic_store_n(&p->fast_handle,0u,__ATOMIC_RELEASE);p->active=0;if((handle-SE_SEM_BASE)%16!=8)t->free_slots[t->free_count++]=(uint32_t)(p-t->objects);}
 else if(api==SE_SEM_WAIT){
  struct timespec end;int rc=0;
  if(milliseconds!=UINT32_MAX&&milliseconds){if(clock_gettime(CLOCK_MONOTONIC,&end)){pthread_mutex_unlock(&t->gate);c->error=SE_TARGET;return 0;}end.tv_sec+=milliseconds/1000;end.tv_nsec+=(long)(milliseconds%1000)*1000000;if(end.tv_nsec>=1000000000){++end.tv_sec;end.tv_nsec-=1000000000;}}
  while(!p->count&&milliseconds){++p->waiters;rc=milliseconds==UINT32_MAX?pthread_cond_wait(&p->condition,&t->gate):SE64_OS_COND_TIMEDWAIT_MONOTONIC(&p->condition,&t->gate,&end);--p->waiters;if(rc==ETIMEDOUT&&!p->count)break;if(rc&&rc!=ETIMEDOUT){c->error=SE_TARGET;break;}}
  if(p->count){--p->count;result=0;}else result=258;
 }else c->error=SE_TARGET;
 pthread_mutex_unlock(&t->gate);return result;
}
static inline int se_sem_import(SeCpu*c,SeSemaphores*t,unsigned api){
 uint64_t a=se_winarg(c,0),b=se_winarg(c,1),result=0;if(c->error)return c->error;
 if(api==SE_SEM_CREATE){uint64_t maximum=se_winarg(c,2),name=se_winarg(c,3);if(c->error)return c->error;result=se_sem_create(c,t,a,(int32_t)b,(int32_t)maximum,name);}
 else if(api==SE_SEM_RELEASE){uint64_t previous=se_winarg(c,2);if(c->error)return c->error;result=se_sem_release(c,t,a,(int32_t)b,previous);}
 else result=se_sem_wait_close(c,t,api,a,(uint32_t)b);
 if(c->error)return c->error;return se_crt_return(c,result);
}
/* Event and semaphore token ranges are disjoint. */
static inline int se_waitable_import(SeCpu*c,SeEvents*events,SeSemaphores*sems,int wait){
 uint64_t handle=se_winarg(c,0);if(c->error)return c->error;
 return se_sem_range(handle)?se_sem_import(c,sems,wait?SE_SEM_WAIT:SE_SEM_CLOSE):se_event_import(c,events,wait?SE_EVENT_WAIT:SE_EVENT_CLOSE);
}
/* Fixed legacy-prefix serialization; extension nodes are not a concurrent
 * whole-process snapshot. The accepted cold prefix uses inline objects only. */
static inline void se_sem_snapshot(SeSemaphores*t,uint64_t*out){
 pthread_mutex_lock(&t->gate);*out++=t->count;
 for(unsigned i=0;i<SE_SEM_MAX;++i){SeSemaphore*p=&t->objects[i];uint32_t cnt=__atomic_load_n(&p->count,__ATOMIC_ACQUIRE),wt=__atomic_load_n(&p->waiters,__ATOMIC_ACQUIRE);*out++=i<t->count?se_sem_handle(i,p->gen):0;*out++=p->active|((uint64_t)wt<<32);*out++=cnt|((uint64_t)p->maximum<<32);}
 pthread_mutex_unlock(&t->gate);
}
#endif
