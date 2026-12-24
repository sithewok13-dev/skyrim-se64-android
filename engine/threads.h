/* Bounded native thread handles and lifetime, independently implemented.
 * invoke must bootstrap a private guest CPU/Win64 stack/TEB/TLS and execute
 * the full64 start/parameter; this layer never casts guest PCs to host code.
 * No guest scheduling/memory model, loader notifications, APCs or SEH claim.
 * Join users before teardown; CloseHandle does not terminate a thread.
 */
#ifndef SE64_THREADS_H
#define SE64_THREADS_H
#include "semaphore.h"
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include <stdlib.h>
#include <sys/types.h>
#include <sys/syscall.h>
#include <unistd.h>
#define SE_THREAD_BASE UINT64_C(0x7500000000)
/* Handles SE_THREAD_BASE .. SE_THREAD_BASE+16*SE_THREAD_SPAN
 * (generation*MAX+slot), i.e. 0x7500000000..0x753ffffff0: disjoint from every
 * other token prefix. Fresh slots first; a slot is reused under a new handle
 * generation only after its thread FINISHED and its handle was closed, so a
 * closed/stale handle stays invalid until its slot generation wraps (mutex64
 * model). */
#define SE_THREAD_SPAN (UINT64_C(1)<<26)
#define SE_THREAD_GENERATIONS (SE_THREAD_SPAN/SE_THREAD_MAX)
enum{SE_THREAD_MAX=256,SE_THREAD_ACTIVE=259};
enum{SE_THREAD_CREATE,SE_THREAD_RESUME,SE_THREAD_EXITCODE,SE_THREAD_WAIT,SE_THREAD_CLOSE,SE_THREAD_GET_ID};
/* A nonreturning guest ExitThread unwinds translated C frames through an
 * explicit terminal status. The CPU invocation owner consumes this status,
 * reads the DWORD RCX exit code and completes the native thread. This is not
 * CRT detach/TLS callback/SEH processing and must never be treated as SE_OK. */
enum{SE_GUEST_THREAD_EXIT=256};
/* Native invocation completion marker, never a guest CPU error: a CRT void
 * callback returned normally and its owned guest handle must close. Explicit
 * ExitThread bypasses this CRT return path and retains its existing behavior. */
enum{SE_THREAD_CRT_RETURN=769}; /* distinct from SE_TAIL_PENDING 257, WAIT_TIMEOUT 258, SE_PROCESS_EXIT 512 */
static inline int se_thread_exit_import(SeCpu*c){
 (void)se_winarg(c,0);if(c->error)return c->error;
 return c->error=SE_GUEST_THREAD_EXIT;
}
/* Win64 pseudo handle for the calling thread, not a registry-owned handle.
 * Consumer APIs must resolve it in their caller context; those methods are
 * separate from this retrieval operation. */
#define SE_CURRENT_THREAD_PSEUDO (UINT64_MAX-UINT64_C(1))
static inline int se_current_thread_import(SeCpu*c){return se_crt_return(c,SE_CURRENT_THREAD_PSEUDO);}
typedef int(*SeThreadInvoke)(void*,uint64_t,uint64_t,uint32_t,uint32_t*);
typedef struct SeThreads SeThreads;
typedef struct{
 SeThreads*owner;pthread_t native;pthread_cond_t changed;
 uint64_t start,parameter;uint32_t id,exit_code,suspended,active,finished,waiters,gen,listed;
 int joined; /* native resources already reclaimed before guest slot reuse */
 int fault;pid_t native_tid; /* published under gate before suspended/invoke waits */
}SeThread;
struct SeThreads{
 pthread_mutex_t gate;SeThread objects[SE_THREAD_MAX];unsigned count;
 uint32_t next_id;SeThreadInvoke invoke;void*context;
 /* round21:se64-glm-reuse: reuse state appended, original field order kept. */
 unsigned free_count;uint32_t free_slots[SE_THREAD_MAX];
 /* round21:se64-glm-syncaudit: optional CURRENT-thread identity provider for
  * GetThreadId(GetCurrentThread()). Windows resolves the -2 pseudo handle to
  * the calling thread's DWORD id. Without a provider that resolution is
  * unknowable here and stays the declared 0+ERROR_INVALID_HANDLE result. */
 uint64_t(*thread_id)(void*);void*thread_id_context;
};
static inline int se_thread_range(uint64_t h){return h>=SE_THREAD_BASE&&h<SE_THREAD_BASE+16*SE_THREAD_SPAN;}
static inline uint64_t se_thread_handle(unsigned slot,uint32_t gen){return SE_THREAD_BASE+16*((uint64_t)gen*SE_THREAD_MAX+slot);}
static inline int se_threads_setup(SeThreads*t,uint32_t first_id,SeThreadInvoke invoke,void*context){
 if(!invoke||!first_id||first_id>UINT32_MAX-4*SE_THREAD_MAX)return EINVAL;
 memset(t,0,sizeof(*t));t->next_id=first_id;t->invoke=invoke;t->context=context;return pthread_mutex_init(&t->gate,NULL);
}
static inline SeThread*se_thread_locked(SeThreads*t,uint64_t h){
 if(!se_thread_range(h)||(h-SE_THREAD_BASE)%16)return NULL;
 uint64_t index=(h-SE_THREAD_BASE)/16;unsigned i=(unsigned)(index%SE_THREAD_MAX);uint32_t g=(uint32_t)(index/SE_THREAD_MAX);
 return i<t->count&&t->objects[i].active&&t->objects[i].gen==g?&t->objects[i]:NULL;
}
/* A slot becomes reusable only when its thread FINISHED, its handle was closed
 * (active==0: explicit CloseHandle or the CRT void-callback auto close) and no
 * waiter is still inside the condition wait. Idempotent under the gate. */
static inline void se_thread_retire_locked(SeThreads*t,SeThread*p){
 if(p->active||!p->finished||p->waiters||p->listed)return;
 p->listed=1;t->free_slots[t->free_count++]=(uint32_t)(p-t->objects);
}
/* Called under the registry gate. Selection is shared with the guest CPU
 * embedding, whose process turn serializes creators. Never recycle a token
 * generation after exhaustion: old handles must not become valid again. */
static inline int se_thread_available_slot_locked(SeThreads*t){
 if(t->count<SE_THREAD_MAX)return (int)t->count;
 for(unsigned k=0;k<t->free_count;++k){SeThread*p=&t->objects[t->free_slots[k]];
  if(!p->active&&p->finished&&!p->waiters&&p->gen+1<SE_THREAD_GENERATIONS)return (int)t->free_slots[k];
 }return -1;
}
static inline int se_thread_join_locked(SeThread*p){
 if(p->joined)return 0;
 int rc=pthread_join(p->native,NULL);if(!rc)p->joined=1;return rc;
}
static inline void*se_thread_main(void*raw){
 SeThread*p=raw;SeThreads*t=p->owner;pthread_mutex_lock(&t->gate);
 p->native_tid=(pid_t)SE64_OS_GETTID();pthread_cond_broadcast(&p->changed);
 while(p->suspended)pthread_cond_wait(&p->changed,&t->gate);
 pthread_mutex_unlock(&t->gate);uint32_t result=0;
 int fault=t->invoke(t->context,p->start,p->parameter,p->id,&result);
 pthread_mutex_lock(&t->gate);p->fault=fault==SE_THREAD_CRT_RETURN?0:fault;p->exit_code=result;p->finished=1;
 if(fault==SE_THREAD_CRT_RETURN)p->active=0;
 se_thread_retire_locked(t,p);
 pthread_cond_broadcast(&p->changed);pthread_mutex_unlock(&t->gate);return NULL;
}
/* Caller must have stopped using this registry. Suspended/running threads
 * make destruction EBUSY without altering any object or canceling execution. */
static inline int se_threads_destroy(SeThreads*t){
 pthread_mutex_lock(&t->gate);
 for(unsigned i=0;i<t->count;++i)if(!t->objects[i].finished||t->objects[i].waiters){pthread_mutex_unlock(&t->gate);return EBUSY;}
 pthread_mutex_unlock(&t->gate);
 for(unsigned i=0;i<t->count;++i){int rc=se_thread_join_locked(&t->objects[i]);if(rc)return rc;rc=pthread_cond_destroy(&t->objects[i].changed);if(rc)return rc;}
 return pthread_mutex_destroy(&t->gate);
}
static inline uint64_t se_thread_create(SeCpu*c,SeThreads*t,uint64_t security,uint64_t stack_size,uint64_t start,uint64_t parameter,uint32_t flags,uint64_t id_out){
 /* Guest stack sizing is owned by the CPU bootstrap, not pthread_attr. Only
  * the actual original default-size request is supported at this stage. */
 if(security||stack_size||flags&~4u||!start){c->error=SE_TARGET;return 0;}
 if(id_out&&!se_ptr(c,id_out,4,1))return 0;
 pthread_mutex_lock(&t->gate);
 /* Guest thread ids must stay unique live DWORDs; a wraparound would alias
  * two live threads, so the registry stops instead of inventing an id. */
 if(t->next_id>UINT32_MAX-4){pthread_mutex_unlock(&t->gate);c->error=SE_TARGET;return 0;}
 unsigned slot;int reused=0;SeThread*p;
 if(t->count<SE_THREAD_MAX){ /* fresh slots first */
  slot=t->count;p=&t->objects[slot];pthread_condattr_t attr;int rc=pthread_condattr_init(&attr);
  if(!rc){rc=SE64_OS_CONDATTR_SETCLOCK_MONOTONIC(&attr);if(!rc)rc=pthread_cond_init(&p->changed,&attr);pthread_condattr_destroy(&attr);}
  if(rc){pthread_mutex_unlock(&t->gate);se_win_error(c,8);return 0;}
 }else{
  /* Reuse only a slot whose thread finished AND whose handle was closed. */
  int available=se_thread_available_slot_locked(t),found=-1;
  for(unsigned k=0;k<t->free_count;++k)if((int)t->free_slots[k]==available){found=(int)k;break;}
  if(found<0){se_capacity_stop64(c,"threads",t->count,SE_THREAD_MAX,1);pthread_mutex_unlock(&t->gate);return 0;}
  slot=t->free_slots[found];t->free_slots[found]=t->free_slots[--t->free_count];reused=1;p=&t->objects[slot];
  /* The previous owner already finished (it can never take this gate again),
   * so joining under the gate only reclaims its native resources. */
  if(se_thread_join_locked(p)){pthread_mutex_unlock(&t->gate);c->error=SE_TARGET;return 0;}
 }
 p->owner=t;p->start=start;p->parameter=parameter;p->id=t->next_id;p->exit_code=SE_THREAD_ACTIVE;
 p->suspended=(flags&4)!=0;p->active=1;p->finished=0;p->waiters=0;p->fault=0;p->native_tid=0;p->listed=0;
 /* Optional host-only native stack size for deep translated recursion; no guest-visible effect. */
 pthread_attr_t thread_attr;pthread_attr_t*use_attr=NULL;const char*stack_env=getenv("SE64_HOST_THREAD_STACK_MB");
 int attr_rc=0;
#if defined(__ANDROID__)
 /* Device workers require the same 256 MiB native recursion budget as HOST. */
 unsigned long stack_mb=256;
#else
 unsigned long stack_mb=stack_env?strtoul(stack_env,NULL,10):0;
#endif
 if(stack_mb){if(stack_mb<8||stack_mb>256)attr_rc=EINVAL;else{attr_rc=pthread_attr_init(&thread_attr);if(!attr_rc){attr_rc=pthread_attr_setstacksize(&thread_attr,(size_t)stack_mb<<20);if(!attr_rc)use_attr=&thread_attr;else pthread_attr_destroy(&thread_attr);}}}
 int rc=attr_rc?attr_rc:pthread_create(&p->native,use_attr,se_thread_main,p);if(use_attr)pthread_attr_destroy(use_attr);
 if(rc){
  if(reused){ /* generation not published yet: the slot goes straight back */
   p->active=0;p->finished=1;p->listed=1;t->free_slots[t->free_count++]=slot;
  }else{pthread_cond_destroy(&p->changed);memset(p,0,sizeof(*p));}
  pthread_mutex_unlock(&t->gate);se_win_error(c,8);return 0;
 }
 p->joined=0;
 if(reused)++p->gen;else p->gen=0;
 if(!reused)++t->count;
 if(id_out)se_store(c,id_out,p->id,4);
 uint64_t handle=se_thread_handle(slot,p->gen);t->next_id+=4;pthread_mutex_unlock(&t->gate);return handle;
}
static inline uint32_t se_thread_operation(SeCpu*c,SeThreads*t,unsigned api,uint64_t handle,uint64_t argument){
 pthread_mutex_lock(&t->gate);SeThread*p=se_thread_locked(t,handle);uint32_t result=0;
 /* round21:se64-glm-syncaudit: GetThreadId(GetCurrentThread()) resolves the -2
  * pseudo handle through the optional identity provider, like Windows; with no
  * provider installed this stays 0+ERROR_INVALID_HANDLE. */
 if(!p&&api==SE_THREAD_GET_ID&&handle==SE_CURRENT_THREAD_PSEUDO&&t->thread_id){
  uint64_t self=t->thread_id(t->thread_id_context);pthread_mutex_unlock(&t->gate);
  if(!self||self>UINT32_MAX)return c->error=SE_TARGET,0;
  return (uint32_t)self;
 }
 if(!p){pthread_mutex_unlock(&t->gate);se_win_error(c,6);return api==SE_THREAD_RESUME||api==SE_THREAD_WAIT?UINT32_MAX:0;}
 if(api==SE_THREAD_RESUME){result=p->suspended;if(result){--p->suspended;pthread_cond_broadcast(&p->changed);}}
 else if(api==SE_THREAD_EXITCODE){if(!se_ptr(c,argument,4,1)){pthread_mutex_unlock(&t->gate);return 0;}if(p->finished&&p->fault)c->error=p->fault;else{se_store(c,argument,p->finished?p->exit_code:SE_THREAD_ACTIVE,4);result=1;}}
 else if(api==SE_THREAD_GET_ID)result=p->id; /* GetThreadId: same DWORD CreateThread reported; finished-but-open handles keep it */
 else if(api==SE_THREAD_CLOSE){if(p->waiters)c->error=SE_TARGET;else{p->active=0;se_thread_retire_locked(t,p);result=1;}}
 else if(api==SE_THREAD_WAIT){
  uint32_t ms=(uint32_t)argument;struct timespec end;int rc=0;
  if(ms&&ms!=UINT32_MAX){if(clock_gettime(CLOCK_MONOTONIC,&end)){pthread_mutex_unlock(&t->gate);c->error=SE_TARGET;return UINT32_MAX;}end.tv_sec+=ms/1000;end.tv_nsec+=(long)(ms%1000)*1000000;if(end.tv_nsec>=1000000000){++end.tv_sec;end.tv_nsec-=1000000000;}}
  while(!p->finished&&ms){++p->waiters;rc=ms==UINT32_MAX?pthread_cond_wait(&p->changed,&t->gate):SE64_OS_COND_TIMEDWAIT_MONOTONIC(&p->changed,&t->gate,&end);--p->waiters;if(rc==ETIMEDOUT&&!p->finished)break;if(rc&&rc!=ETIMEDOUT){c->error=SE_TARGET;break;}}
  result=p->finished?0:258;if(p->finished&&p->fault)c->error=p->fault;
  /* A closed handle whose last waiter just left becomes reusable here. */
  se_thread_retire_locked(t,p);
 }else c->error=SE_TARGET;
 pthread_mutex_unlock(&t->gate);return result;
}
static inline int se_thread_import(SeCpu*c,SeThreads*t,unsigned api){
 uint64_t a=se_winarg(c,0),b=se_winarg(c,1),result=0;if(c->error)return c->error;
 if(api==SE_THREAD_CREATE){uint64_t start=se_winarg(c,2),parameter=se_winarg(c,3),flags=se_winarg(c,4),id=se_winarg(c,5);if(c->error)return c->error;result=se_thread_create(c,t,a,b,start,parameter,(uint32_t)flags,id);}
 else result=se_thread_operation(c,t,api,a,b);
 if(c->error)return c->error;return se_crt_return(c,result);
}
static inline int se_process_waitable_import(SeCpu*c,SeEvents*events,SeSemaphores*sems,SeThreads*threads,int wait){
 uint64_t h=se_winarg(c,0);if(c->error)return c->error;
 return se_thread_range(h)?se_thread_import(c,threads,wait?SE_THREAD_WAIT:SE_THREAD_CLOSE):se_waitable_import(c,events,sems,wait);
}
#endif
