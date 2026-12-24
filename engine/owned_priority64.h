/* Observed owned-other-thread LOWEST(-2)..HIGHEST(2), including the movie
 * thread's ABOVE_NORMAL(1). Linux policy: SCHED_OTHER nice=-priority; an
 * unprivileged raise returns FALSE/ERROR_ACCESS_DENIED; TIME_CRITICAL/IDLE
 * and other values stop. Not Windows scheduler parity. Caller owns guest process
 * execution turn. Registry gate pins target lifetime during native changes. */
#ifndef SE64_OWNED_PRIORITY64_H
#define SE64_OWNED_PRIORITY64_H
#include "threads.h"
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include <sys/resource.h>
typedef struct{pid_t tid;int policy,before,after,native_errno,applied,desired_nice;}SeOwnedPrioritySnapshot64;
typedef int(*SeOwnedPriorityApply64)(void*,const SeThread*,int);
static inline int se_owned_priority_native64(void*raw,const SeThread*t,int desired_nice){
 SeOwnedPrioritySnapshot64*s=raw;if(!s||!t||t->native_tid<=0||desired_nice<-2||desired_nice>2)return -1;memset(s,0,sizeof(*s));s->tid=t->native_tid;s->desired_nice=desired_nice;
#if defined(__APPLE__)
 /* Added (iOS): no nice value per thread id (getpriority/setpriority would read
  * native_tid as a process id). Refuse the way an unprivileged Linux raise is
  * refused (EPERM, status 5): the guest gets FALSE and ERROR_ACCESS_DENIED
  * instead of the import stopping. */
 s->native_errno=EPERM;s->applied=0;return 5;
#else
 struct sched_param parameter;int rc=pthread_getschedparam(t->native,&s->policy,&parameter);if(rc||s->policy!=SCHED_OTHER)return -1;
 errno=0;s->before=getpriority(PRIO_PROCESS,s->tid);if(errno)return -1;
 rc=setpriority(PRIO_PROCESS,s->tid,desired_nice);s->native_errno=rc?errno:0;s->applied=!rc;
 errno=0;s->after=getpriority(PRIO_PROCESS,s->tid);if(errno)return -1;
 if(!rc)return s->after==desired_nice?0:-1;
 if(s->after!=s->before)return -1;
 return s->native_errno==EPERM||s->native_errno==EACCES?5:-1;
#endif
}
static inline int se_set_owned_priority_import(SeCpu*c,SeThreads*threads,SeOwnedPriorityApply64 apply,void*context){
 uint64_t handle=se_winarg(c,0);int32_t priority=(int32_t)(uint32_t)se_winarg(c,1);if(c->error)return c->error;
 if(!threads||!apply||priority<-2||priority>2)return c->error=SE_TARGET;
 if(!se_ptr(c,c->r[4],8,0)||(c->gs_base&&!se_ptr(c,c->gs_base+0x68,4,1)))return c->error;
 if(pthread_mutex_lock(&threads->gate))return c->error=SE_TARGET;
 SeThread*t=se_thread_locked(threads,handle);int status=-1;
 if(t&&!t->finished){
  struct timespec until;if(!clock_gettime(CLOCK_MONOTONIC,&until)){
   until.tv_sec+=2;
   while(t->active&&!t->finished&&!t->native_tid){
    ++t->waiters;int rc=SE64_OS_COND_TIMEDWAIT_MONOTONIC(&t->changed,&threads->gate,&until);--t->waiters;
    if(rc&&rc!=ETIMEDOUT)break;if(rc==ETIMEDOUT&&!t->native_tid)break;
   }
   if(t->active&&!t->finished&&t->native_tid>0)status=apply(context,t,-priority);
  }
 }
 pthread_mutex_unlock(&threads->gate);
 if(status!=0&&status!=5)return c->error=SE_TARGET;
 if(status)se_win_error(c,5);if(c->error)return c->error;
 return se_crt_return(c,status?0:1);
}
/* Preserve the previously admitted -1-only entry point. */
static inline int se_set_owned_below_priority_import(SeCpu*c,SeThreads*threads,SeOwnedPriorityApply64 apply,void*context){
 int32_t priority=(int32_t)(uint32_t)se_winarg(c,1);if(c->error)return c->error;
 if(priority!=-1)return c->error=SE_TARGET;
 return se_set_owned_priority_import(c,threads,apply,context);
}
#endif
