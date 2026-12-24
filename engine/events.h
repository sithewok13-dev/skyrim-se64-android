/* Bounded unnamed Win32 event contracts backed by actual pthread waiting.
 * Handles are full64-bit guest tokens. Names/security/APCs/multiwait/kernel
 * namespaces are open. Fresh slots are used first; once every slot of the
 * expanded table has been handed out at least once, a closed slot is reused
 * under a new handle generation inside the fixed SE_EVENT_SPAN handle span, so
 * a closed handle stays invalid until its slot generation wraps (like Win32
 * kernel handle-value reuse). Reuse never happens inside the serialized
 * SE_EVENT_MAX prefix profile: the first allocations keep generation 0, so
 * slot/handle layout of the prefix stays bit-identical. */
#ifndef SE64_EVENTS_H
#define SE64_EVENTS_H
#include "win64.h"
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include "syncfast64.h"
#include "jobspin64.h"
#define SE_EVENT_BASE UINT64_C(0x7300000000)
/* SE_EVENT_MAX is the serialized prefix profile (snapshot layout). Storage may
 * grow to SE_EVENT_CEILING only after that prefix is serialized; exhaustion of an
 * expanded table stops instead of returning an artificial Win32 failure. */
enum {SE_EVENT_MAX=64,SE_EVENT_CEILING=4096,SE_EVENT_CREATE,SE_EVENT_CLOSE,SE_EVENT_SET,SE_EVENT_RESET,SE_EVENT_WAIT};
/* Handles SE_EVENT_BASE .. SE_EVENT_BASE+16*SE_EVENT_SPAN (generation*CEILING+slot),
 * i.e. 0x7300000000..0x733ffffff0: disjoint from every other token prefix. */
#define SE_EVENT_SPAN (UINT64_C(1)<<26)
#define SE_EVENT_GENERATIONS (SE_EVENT_SPAN/SE_EVENT_CEILING)
typedef struct {pthread_cond_t condition;unsigned active,manual,signaled,waiters,gen;uint64_t fast_handle;uint32_t fast_seq;} SeEvent;
/* Prefix-snapshot layout note (round21:se64-glm-reuse): the original field
 * order/count/capacity/expanded is unchanged and the reuse state is APPENDED at
 * the end of the struct; SeEvent gained a trailing generation word, which the
 * snapshot does not serialize (the generation lives in the handle word). */
typedef struct {pthread_mutex_t gate;SeEvent events[SE_EVENT_CEILING];unsigned count,capacity,expanded;
 unsigned free_count;uint32_t free_slots[SE_EVENT_CEILING];} SeEvents;
static inline int se_events_setup(SeEvents*t){memset(t,0,sizeof(*t));t->capacity=SE_EVENT_MAX;return pthread_mutex_init(&t->gate,NULL);}
/* Grow only; returns1 when capacity is now>=requested. */
static inline int se_events_expand(SeEvents*t,unsigned capacity){
 pthread_mutex_lock(&t->gate);int ok=capacity<=SE_EVENT_CEILING&&capacity>=t->capacity;if(ok){t->capacity=capacity;t->expanded=1;}pthread_mutex_unlock(&t->gate);return ok;
}
/* Caller must join all users before destruction. */
static inline int se_events_destroy(SeEvents*t){
 for(unsigned i=0;i<t->count;++i){if(__atomic_load_n(&t->events[i].waiters,__ATOMIC_ACQUIRE))return EBUSY;int rc=pthread_cond_destroy(&t->events[i].condition);if(rc)return rc;}
 return pthread_mutex_destroy(&t->gate);
}
static inline int se_event_range(uint64_t h){return h>=SE_EVENT_BASE&&h<SE_EVENT_BASE+16*SE_EVENT_SPAN;}
static inline uint64_t se_event_handle(unsigned slot,uint32_t gen){return SE_EVENT_BASE+16*((uint64_t)gen*SE_EVENT_CEILING+slot);}
static inline SeEvent*se_event_locked(SeEvents*t,uint64_t handle){
 if(!se_event_range(handle)||(handle-SE_EVENT_BASE)%16)return NULL;
 uint64_t index=(handle-SE_EVENT_BASE)/16;
 unsigned slot=(unsigned)(index%SE_EVENT_CEILING);uint32_t gen=(uint32_t)(index/SE_EVENT_CEILING);
 if(slot>=t->count||!t->events[slot].active||t->events[slot].gen!=gen)return NULL;
 return &t->events[slot];
}
/* Lock-free handle lookup for syncfast64 (events[] is fixed storage; fast_handle published
 * with RELEASE after init and cleared to 0 with RELEASE on close). */
static inline SeEvent*se_event_fast_lookup64(SeEvents*t,uint64_t handle){
 if(!se_event_range(handle)||(handle-SE_EVENT_BASE)%16)return NULL;
 unsigned slot=(unsigned)(((handle-SE_EVENT_BASE)/16)%SE_EVENT_CEILING);
 SeEvent*p=&t->events[slot];
 return __atomic_load_n(&p->fast_handle,__ATOMIC_ACQUIRE)==handle?p:NULL;
}
static inline int se_event_try_consume64(SeEvent*p){
 if(p->manual)return __atomic_load_n(&p->signaled,__ATOMIC_ACQUIRE)!=0;
 unsigned sig=1u;
 return __atomic_compare_exchange_n(&p->signaled,&sig,0u,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}
static inline void se_event_fast_signal_obj64(SeEvent*p){
 __atomic_store_n(&p->signaled,1u,__ATOMIC_SEQ_CST); /*SYNCFAST:EV_SET*/
 if(__atomic_load_n(&p->waiters,__ATOMIC_SEQ_CST)>0u){ /*SYNCFAST:EV_WAKE_CHECK*/
  __atomic_fetch_add(&p->fast_seq,1u,__ATOMIC_RELEASE); /*SYNCFAST:EV_SEQ_BUMP*/
  __atomic_fetch_add(&se64_syncfast_stats64.ev_futex_wakes,1u,__ATOMIC_RELAXED);
  (void)se64_futex_wake_private64(&p->fast_seq,p->manual?INT32_MAX:1);
 }
}
static inline uint64_t se_event_create(SeCpu*c,SeEvents*t,uint64_t security,uint32_t manual,uint32_t signaled,uint64_t name){
 if(security||name){c->error=SE_TARGET;return 0;}
 pthread_mutex_lock(&t->gate);
 unsigned slot;SeEvent*p;
 if(t->count<t->capacity){ /* fresh slots first: generation 0, prefix layout */
  slot=t->count;p=&t->events[slot];pthread_condattr_t attr;int rc=pthread_condattr_init(&attr);
  if(!rc){rc=SE64_OS_CONDATTR_SETCLOCK_MONOTONIC(&attr);if(!rc)rc=pthread_cond_init(&p->condition,&attr);pthread_condattr_destroy(&attr);}
  if(rc){pthread_mutex_unlock(&t->gate);se_win_error(c,8);return 0;}
  p->gen=0;++t->count;
 }else if(t->expanded&&t->free_count){
  /* Post-prefix reuse only: the condition variable is idle (closed with no
   * waiters) and stays initialized, exactly like the mutex64 registry. */
  slot=t->free_slots[--t->free_count];p=&t->events[slot];
  p->gen=(uint32_t)((p->gen+1)%SE_EVENT_GENERATIONS);
 }else{int stop=t->expanded;if(stop)se_capacity_stop64(c,"events",t->count,t->capacity,1);pthread_mutex_unlock(&t->gate);if(!stop)se_win_error(c,8);return 0;}
 p->active=1;p->manual=!!manual;
 __atomic_store_n(&p->signaled,!!signaled,__ATOMIC_RELAXED);
 __atomic_store_n(&p->waiters,0u,__ATOMIC_RELAXED);
 __atomic_store_n(&p->fast_seq,0u,__ATOMIC_RELAXED);
 uint64_t result=se_event_handle(slot,p->gen);
 __atomic_store_n(&p->fast_handle,result,__ATOMIC_RELEASE);
 pthread_mutex_unlock(&t->gate);return result;
}
static inline uint32_t se_event_fast_op64(SeCpu*c,SeEvent*p,unsigned api,uint32_t milliseconds){
 if(api==SE_EVENT_SET){
  se_event_fast_signal_obj64(p);
  return 1;
 }
 if(api==SE_EVENT_RESET){
  __atomic_store_n(&p->signaled,0u,__ATOMIC_RELEASE);
  return 1;
 }
 /* SE_EVENT_WAIT fast path: 0 locks, 0 syscalls when already signaled or poll (ms==0). */
 if(se_event_try_consume64(p))return 0;
 if(!milliseconds)return 258;
 /* Optional bounded lock-free spin (INFINITE waits only; finite timeouts never spin). */
 unsigned spin_us=milliseconds==UINT32_MAX?se64_syncfast_spin_us_get64():0u;
 if(spin_us){
  uint64_t deadline=se64_syncfast_now_ns64()+(uint64_t)spin_us*1000u;
  for(;;){
   if(se_event_try_consume64(p)){
    __atomic_fetch_add(&se64_syncfast_stats64.ev_spin_hits,1u,__ATOMIC_RELAXED);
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
 /* Contended futex wait: Dekker SEQ_CST pair with se_event_fast_signal_obj64. */
 __atomic_fetch_add(&p->waiters,1u,__ATOMIC_SEQ_CST); /*SYNCFAST:EV_WAIT_REG*/
 __atomic_fetch_add(&se64_syncfast_stats64.ev_futex_waits,1u,__ATOMIC_RELAXED);
 for(;;){
  uint32_t seq=__atomic_load_n(&p->fast_seq,__ATOMIC_ACQUIRE);
  if(p->manual){
   if(__atomic_load_n(&p->signaled,__ATOMIC_SEQ_CST)){ /*SYNCFAST:EV_RECHECK*/
    __atomic_fetch_sub(&p->waiters,1u,__ATOMIC_RELAXED);return 0;
   }
  }else{
   unsigned sig=1u;
   if(__atomic_compare_exchange_n(&p->signaled,&sig,0u,0,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST)){ /*SYNCFAST:EV_RECHECK_AUTO*/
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
  int rc=se64_futex_wait_private64(&p->fast_seq,seq,tp);
  if(rc&&rc!=ETIMEDOUT){__atomic_fetch_sub(&p->waiters,1u,__ATOMIC_RELAXED);c->error=SE_TARGET;return 0;}
 }
}
static inline uint32_t se_event_operation(SeCpu*c,SeEvents*t,unsigned api,uint64_t handle,uint32_t milliseconds){
 if(api==SE_EVENT_WAIT||api==SE_EVENT_SET)se64_jobspin_reset_tls64();
 if(api!=SE_EVENT_CLOSE&&se64_syncfast_enabled64()){
  SeEvent*fp=se_event_fast_lookup64(t,handle);
  if(__builtin_expect(fp!=NULL&&(api==SE_EVENT_WAIT||api==SE_EVENT_SET||api==SE_EVENT_RESET),1))
   return se_event_fast_op64(c,fp,api,milliseconds);
 }
 pthread_mutex_lock(&t->gate);SeEvent*p=se_event_locked(t,handle);uint32_t result=1;
 if(!p){pthread_mutex_unlock(&t->gate);se_win_error(c,6);return api==SE_EVENT_WAIT?UINT32_MAX:0;}
 if(api==SE_EVENT_CLOSE){
  /* Win32 defines concurrent close of a waited handle as undefined. Stop. */
  if(__atomic_load_n(&p->waiters,__ATOMIC_ACQUIRE)){pthread_mutex_unlock(&t->gate);c->error=SE_TARGET;return 0;}
  __atomic_store_n(&p->fast_handle,0u,__ATOMIC_RELEASE);
  p->active=0;t->free_slots[t->free_count++]=(uint32_t)(p-t->events);
 }else if(api==SE_EVENT_SET){
  p->signaled=1;int rc=p->manual?pthread_cond_broadcast(&p->condition):pthread_cond_signal(&p->condition);if(rc)c->error=SE_TARGET;
 }else if(api==SE_EVENT_RESET)p->signaled=0;
 else if(api==SE_EVENT_WAIT){
  struct timespec end;int rc=0;
  if(milliseconds!=UINT32_MAX&&milliseconds){
   if(clock_gettime(CLOCK_MONOTONIC,&end)){pthread_mutex_unlock(&t->gate);c->error=SE_TARGET;return 0;}
   end.tv_sec+=milliseconds/1000;end.tv_nsec+=(long)(milliseconds%1000)*1000000;if(end.tv_nsec>=1000000000){++end.tv_sec;end.tv_nsec-=1000000000;}
  }
  while(!p->signaled&&milliseconds){
   ++p->waiters;rc=milliseconds==UINT32_MAX?pthread_cond_wait(&p->condition,&t->gate):SE64_OS_COND_TIMEDWAIT_MONOTONIC(&p->condition,&t->gate,&end);--p->waiters;
   if(rc==ETIMEDOUT&&!p->signaled)break;
   if(rc&&rc!=ETIMEDOUT){c->error=SE_TARGET;break;}
  }
  if(p->signaled){result=0;if(!p->manual)p->signaled=0;}else result=258;
 }else c->error=SE_TARGET;
 pthread_mutex_unlock(&t->gate);return result;
}
/* R21 framewait1: opt-in observation hook for SetEvent (jobwake64.h 'diag2'); NULL = off.
 * The hook only reads (timestamps + read-only guest table lookups) and restores c->error. */
__attribute__((weak)) void (*se64_event_set_hook64)(SeCpu*,uint64_t);
static inline int se_event_import(SeCpu*c,SeEvents*t,unsigned api){
 uint64_t a=se_winarg(c,0),result=0;if(c->error)return c->error;
 if(api==SE_EVENT_SET){void(*hk)(SeCpu*,uint64_t)=__atomic_load_n(&se64_event_set_hook64,__ATOMIC_RELAXED);if(hk)hk(c,a);}
 if(api==SE_EVENT_CREATE){uint64_t manual=se_winarg(c,1),initial=se_winarg(c,2),name=se_winarg(c,3);if(c->error)return c->error;result=se_event_create(c,t,a,(uint32_t)manual,(uint32_t)initial,name);}
 else result=se_event_operation(c,t,api,a,(uint32_t)se_winarg(c,1));
 if(c->error)return c->error;return se_crt_return(c,result);
}
static inline void se_events_snapshot(SeEvents*t,uint64_t*out){
 pthread_mutex_lock(&t->gate);*out++=t->count;
 for(unsigned i=0;i<SE_EVENT_MAX;++i){SeEvent*p=&t->events[i];unsigned sig=__atomic_load_n(&p->signaled,__ATOMIC_ACQUIRE),wt=__atomic_load_n(&p->waiters,__ATOMIC_ACQUIRE);*out++=i<t->count?se_event_handle(i,p->gen):0;*out++=p->active|(p->manual<<1)|(sig<<2)|((uint64_t)wt<<32);}
 pthread_mutex_unlock(&t->gate);
}
#endif
