/* Native profile remains limited to the observed self-thread TIME_CRITICAL
 * request. SE64_TURN_PRIORITY opts into process-turn priorities for a
 * self-thread handle; this is guest scheduler policy, not Linux nice/RT. */
#ifndef SE64_THREAD_PRIORITY64_H
#define SE64_THREAD_PRIORITY64_H
#include "execution.h"
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include <sys/resource.h>
typedef struct{int before,after,native_errno,applied;}SePrioritySnapshot64;
typedef int(*SeSelfPriority64)(void*);
static inline int se_self_priority_native(void*raw){
 SePrioritySnapshot64*s=raw;if(!s)return -1;memset(s,0,sizeof(*s));
 int policy;struct sched_param parameter;if(pthread_getschedparam(pthread_self(),&policy,&parameter)||policy!=SCHED_OTHER)return -1;
#if defined(__APPLE__)
 /* Added (iOS): no nice value per thread id. Refuse the way an unprivileged
  * Linux raise is refused (EPERM, status 5): the guest gets FALSE and
  * ERROR_ACCESS_DENIED instead of the import stopping. */
 s->native_errno=EPERM;s->applied=0;return 5;
#else
 pid_t tid=(pid_t)syscall(SYS_gettid);
 if(tid<=0)return -1;
 errno=0;s->before=getpriority(PRIO_PROCESS,tid);if(errno)return -1;
 int rc=setpriority(PRIO_PROCESS,tid,-20);s->native_errno=rc?errno:0;s->applied=!rc;
 errno=0;s->after=getpriority(PRIO_PROCESS,tid);if(errno)return -1;
 if(!rc)return s->after==-20?0:-1;
 if(s->after!=s->before)return -1;
 return s->native_errno==EACCES||s->native_errno==EPERM?5:-1;
#endif
}
static inline int se_set_self_priority_import(SeCpu*c,SeSelfPriority64 apply,void*context){
 uint64_t handle=se_winarg(c,0);int32_t priority=(int32_t)(uint32_t)se_winarg(c,1);if(c->error)return c->error;
 if(se_execution_priority_enabled()){
  SeExecutionTurn*turn=(SeExecutionTurn*)c->execution_context;
  if(handle!=SE_CURRENT_THREAD_PSEUDO||!turn||!turn->held)return c->error=SE_TARGET;
  if(!se_ptr(c,c->r[4],8,0))return c->error;
  if(se_execution_set_priority(turn,priority))return c->error=SE_TARGET;
  return se_crt_return(c,1);
 }
 if(handle!=SE_CURRENT_THREAD_PSEUDO||priority!=15||!apply)return c->error=SE_TARGET;
 if(!se_ptr(c,c->r[4],8,0)||(c->gs_base&&!se_ptr(c,c->gs_base+0x68,4,1)))return c->error;
 int status=apply(context);if(status!=0&&status!=5)return c->error=SE_TARGET;
 if(status)se_win_error(c,(uint32_t)status);
 if(c->error)return c->error;return se_crt_return(c,status?0:1);
}
#endif
