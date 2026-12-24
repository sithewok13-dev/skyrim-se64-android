/* Bounded unnamed process-local Win64 mutexes. Actual pthread condition waits,
 * declared guest-thread ownership and recursion; no native pointers as guest handles.
 * Names/security/duplication/APCs/multiwait/abandonment are unsupported. Join all
 * callers before teardown. Up to SE_MUTEX_MAX64 live mutexes; fresh slots first, then
 * closed slots are reused under a new generation, so a closed handle stays invalid
 * until its slot generation wraps (SE_MUTEX_SPAN64 handles, like Win32 value reuse).
 */
#ifndef SE64_MUTEX64_H
#define SE64_MUTEX64_H
#include "execution.h"
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include "time_scale64.h"
#define SE_MUTEX_BASE64 UINT64_C(0x7e10000000)
enum{SE_MUTEX_MAX64=4096,SE_MUTEX_CREATE64,SE_MUTEX_WAIT64,SE_MUTEX_RELEASE64,SE_MUTEX_CLOSE64};
#define SE_MUTEX_SPAN64 (UINT64_C(1)<<26) /* handles 0x7e10000000..0x7e50000000 */
typedef struct{pthread_cond_t changed;uint64_t owner;uint32_t depth,active,waiters,gen;}SeMutex64;
typedef struct{pthread_mutex_t gate;SeMutex64 objects[SE_MUTEX_MAX64];unsigned count,free_count;uint32_t free_slots[SE_MUTEX_MAX64];
 /* Optional declared identity provider, called with the current SeCpu*. */
 uint64_t(*thread_id)(void*);
}SeMutexes64;
static inline int se_mutex_range64(uint64_t h){return h>=SE_MUTEX_BASE64&&h<SE_MUTEX_BASE64+16*SE_MUTEX_SPAN64;}
static inline int se_mutex_setup64(SeMutexes64*t){memset(t,0,sizeof(*t));return pthread_mutex_init(&t->gate,NULL);}
static inline SeMutex64*se_mutex_locked64(SeMutexes64*t,uint64_t h){
 if(!se_mutex_range64(h)||(h-SE_MUTEX_BASE64)%16)return NULL;uint64_t x=(h-SE_MUTEX_BASE64)/16;
 unsigned i=(unsigned)(x%SE_MUTEX_MAX64);uint32_t g=(uint32_t)(x/SE_MUTEX_MAX64);
 return i<t->count&&t->objects[i].active&&t->objects[i].gen==g?&t->objects[i]:NULL;
}
static inline int se_mutex_destroy64(SeMutexes64*t){
 for(unsigned i=0;i<t->count;++i)if(t->objects[i].waiters||(t->objects[i].active&&t->objects[i].depth))return EBUSY;
 for(unsigned i=0;i<t->count;++i){int rc=pthread_cond_destroy(&t->objects[i].changed);if(rc)return rc;}
 return pthread_mutex_destroy(&t->gate);
}
/* Read while the guest turn is held. A selected provider is authoritative:
 * zero is an explicit stop, never a request for fallback or a TEB rewrite. */
static inline int se_mutex_thread_id64(SeCpu*c,SeMutexes64*t,uint64_t*tid){
 if(c->error)return c->error;
 if(t->thread_id)*tid=t->thread_id(c);
 else{
  if(!c->gs_base||c->gs_base>UINT64_MAX-0x50)return c->error=SE_TARGET;
  *tid=se_load(c,c->gs_base+0x48,8);
 }
 if(c->error)return c->error;
 if(!*tid||*tid>UINT32_MAX)return c->error=SE_TARGET;return SE_OK;
}
/* No borrowed guest pointer survives a native wait. */
static inline int se_mutex_preflight64(SeCpu*c,SeMutexes64*t,uint64_t*tid){
 if(c->error)return c->error;
 if(c->r[4]>UINT64_MAX-8||!c->gs_base||c->gs_base>UINT64_MAX-0x6c)return c->error=SE_TARGET;
 if(!se_ptr(c,c->r[4],8,0)||!se_ptr(c,c->gs_base+0x68,4,1))return c->error;
 return se_mutex_thread_id64(c,t,tid);
}
static inline uint64_t se_mutex_create64(SeCpu*c,SeMutexes64*t,uint64_t security,uint32_t owned,uint64_t name,uint64_t tid){
 if(security||name||!tid){c->error=SE_TARGET;return 0;}
 pthread_mutex_lock(&t->gate);
 unsigned slot;SeMutex64*p;
 if(t->count<SE_MUTEX_MAX64){
  slot=t->count;p=&t->objects[slot];pthread_condattr_t attr;int rc=pthread_condattr_init(&attr);
  if(!rc){rc=SE64_OS_CONDATTR_SETCLOCK_MONOTONIC(&attr);if(!rc)rc=pthread_cond_init(&p->changed,&attr);pthread_condattr_destroy(&attr);}
  if(rc){pthread_mutex_unlock(&t->gate);se_win_error(c,8);return 0;}
  p->gen=0;++t->count;
 }else if(t->free_count){
  /* The condition variable is idle (closed with no waiters) and stays initialized. */
  slot=t->free_slots[--t->free_count];p=&t->objects[slot];p->gen=(uint32_t)((p->gen+1)%(SE_MUTEX_SPAN64/SE_MUTEX_MAX64));
 }else{se_capacity_stop64(c,"mutexes",t->count,SE_MUTEX_MAX64,1);pthread_mutex_unlock(&t->gate);return 0;}
 p->owner=owned?tid:0;p->depth=!!owned;p->active=1;p->waiters=0;
 uint64_t result=SE_MUTEX_BASE64+16*((uint64_t)p->gen*SE_MUTEX_MAX64+slot);pthread_mutex_unlock(&t->gate);return result;
}
static inline uint32_t se_mutex_operation64(SeCpu*c,SeMutexes64*t,unsigned api,uint64_t handle,uint32_t ms,uint64_t tid){
 if(!tid||tid>UINT32_MAX){c->error=SE_TARGET;return api==SE_MUTEX_WAIT64?UINT32_MAX:0;}
 pthread_mutex_lock(&t->gate);SeMutex64*p=se_mutex_locked64(t,handle);uint32_t result=1;
 if(!p){pthread_mutex_unlock(&t->gate);se_win_error(c,6);return api==SE_MUTEX_WAIT64?UINT32_MAX:0;}
 if(api==SE_MUTEX_CLOSE64){
  /* Closing a handle being waited on is undefined in Win32: explicit stop. */
  if(p->waiters)c->error=SE_TARGET;else{p->active=0;t->free_slots[t->free_count++]=(uint32_t)(p-t->objects);}
 }else if(api==SE_MUTEX_RELEASE64){
  if(!p->depth||p->owner!=tid){se_win_error(c,288);result=0;}
  else if(!--p->depth){p->owner=0;if(pthread_cond_broadcast(&p->changed))c->error=SE_TARGET;}
 }else if(api==SE_MUTEX_WAIT64){
  struct timespec end;int rc=0;
  if(ms&&ms!=UINT32_MAX){
   if(clock_gettime(CLOCK_MONOTONIC,&end)){pthread_mutex_unlock(&t->gate);c->error=SE_TARGET;return UINT32_MAX;}
   end.tv_sec+=ms/1000;end.tv_nsec+=(long)(ms%1000)*1000000;
   if(end.tv_nsec>=1000000000){++end.tv_sec;end.tv_nsec-=1000000000;}
  }
  while(p->depth&&p->owner!=tid&&ms){
   ++p->waiters;rc=ms==UINT32_MAX?pthread_cond_wait(&p->changed,&t->gate):SE64_OS_COND_TIMEDWAIT_MONOTONIC(&p->changed,&t->gate,&end);--p->waiters;
   if(rc==ETIMEDOUT&&p->depth&&p->owner!=tid)break;
   if(rc&&rc!=ETIMEDOUT){c->error=SE_TARGET;break;}
  }
  if(!c->error&&(!p->depth||p->owner==tid)){
   if(p->depth==UINT32_MAX)c->error=SE_TARGET;
   else{p->owner=tid;++p->depth;result=0;}
  }else result=258;
 }else c->error=SE_TARGET;
 pthread_mutex_unlock(&t->gate);return result;
}
/* Explicit ExitThread while owning an admitted mutex needs abandoned-mutex
 * delivery, not a fabricated unlock. The current embedding must stop. Normal
 * invocation completion/owner death and WAIT_ABANDONED are not implemented. */
static inline int se_mutex_can_exit64(SeMutexes64*t,uint64_t tid){
 int okay=1;pthread_mutex_lock(&t->gate);
 for(unsigned i=0;i<t->count;++i)if(t->objects[i].active&&t->objects[i].depth&&t->objects[i].owner==tid){okay=0;break;}
 pthread_mutex_unlock(&t->gate);return okay;
}
static inline int se_mutex_import64(SeCpu*c,SeMutexes64*t,unsigned api){
 uint64_t tid=0;if(se_mutex_preflight64(c,t,&tid))return c->error;
 uint64_t a=se_winarg(c,0),result=0;if(c->error)return c->error;
 if(api==SE_MUTEX_CREATE64){uint32_t owned=(uint32_t)se_winarg(c,1);uint64_t name=se_winarg(c,2);if(c->error)return c->error;result=se_mutex_create64(c,t,a,owned,name,tid);}
 else{uint32_t ms=api==SE_MUTEX_WAIT64?(uint32_t)se_winarg(c,1):0;if(c->error)return c->error;result=se_mutex_operation64(c,t,api,a,ms,tid);}
 if(c->error)return c->error;return se_crt_return(c,result);
}
/* Scaled variant (time_scale64.h): WaitForSingleObject-on-mutex finite
 * timeouts are diluted like every other guest timeout. */
static inline int se_execution_mutex_wait_import64_scaled(SeCpu*c,SeExecutionTurn*turn,SeMutexes64*t,const SeTimeScale64*scale){
 if(!turn||!turn->held||!turn->process)return c->error=SE_TARGET;
 uint64_t tid=0;if(se_mutex_preflight64(c,t,&tid))return c->error;
 uint64_t h=se_winarg(c,0);uint32_t ms=(uint32_t)se_winarg(c,1);if(c->error)return c->error;
 ms=se_time_scale_timeout_dword64(scale,ms);
 SeCpu native={0};native.last_error=c->last_error;
 if(se_execution_leave(turn))return c->error=SE_TARGET;
 uint32_t result=se_mutex_operation64(&native,t,SE_MUTEX_WAIT64,h,ms,tid);
 if(se_execution_enter(turn))return c->error=SE_TARGET;se_execution_refresh(c,turn);
 if(native.error)return c->error=native.error;
 if(native.last_error!=c->last_error)se_win_error(c,native.last_error);
 if(c->error)return c->error;return se_crt_return(c,result);
}
static inline int se_execution_mutex_wait_import64(SeCpu*c,SeExecutionTurn*turn,SeMutexes64*t){
 return se_execution_mutex_wait_import64_scaled(c,turn,t,(const SeTimeScale64*)0);
}
/* Turn-free mutex wait (R21 par3 step 2): caller proved se64_nt_tf_ctx64 (parallel-NT
 * direct import, nesting 0). Same preflight/scratch-CPU protocol as the scaled variant,
 * with the tf block protocol instead of turn leave/enter: a lazily-held turn is dropped
 * for the wait (se_mutexes gate stays the only lock, taken inside se_mutex_operation64),
 * re-taken after. UNSCALED timeout like every turn-free variant. */
static inline int se_mutex_wait_tf64(SeCpu*c,SeMutexes64*t){
 SeExecutionTurn*turn=c->execution_context;
 if(!turn||!turn->process)return c->error=SE_TARGET;
 uint64_t tid=0;if(se_mutex_preflight64(c,t,&tid))return c->error;
 uint64_t h=se_winarg(c,0);uint32_t ms=(uint32_t)se_winarg(c,1);if(c->error)return c->error;
 int dropped=se64_nt_tf_block64(c);
 SeCpu native={0};native.last_error=c->last_error;
 uint32_t result=se_mutex_operation64(&native,t,SE_MUTEX_WAIT64,h,ms,tid);
 if(se64_nt_tf_unblock_lazy64(c,&dropped)&&!c->error)c->error=SE_TARGET;
 if(dropped)se_execution_refresh(c,turn); /* re-held only (turn4 'u' skip clears dropped) */
 if(native.error)return c->error=native.error;
 if(native.last_error!=c->last_error)se_win_error(c,native.last_error);
 if(c->error)return c->error;return se_crt_return(c,result);
}
#endif
