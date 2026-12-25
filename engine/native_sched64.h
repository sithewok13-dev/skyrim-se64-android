/* Opt-in native-thread scheduling hints, separate from guest Windows state.
 * No privileged policy, cgroup change, frequency write or TSO change. Linux
 * may clip affinity/uclamp; log readback, never infer that a hint took effect.
 */
#ifndef SE64_NATIVE_SCHED64_H
#define SE64_NATIVE_SCHED64_H
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */

enum { SE_NATIVE_CPU_MAX64=1024, SE_NATIVE_MASK_WORDS64=1024/(8*sizeof(unsigned long)) };
typedef struct { unsigned long word[SE_NATIVE_MASK_WORDS64]; } SeNativeMask64;
typedef struct { int affinity, clamp; SeNativeMask64 cpus; uint32_t util_min; } SeNativeSched64;
typedef struct { uint32_t size,policy; uint64_t flags; int32_t nice; uint32_t priority;
 uint64_t runtime,deadline,period; uint32_t util_min,util_max; } SeNativeAttr64;
typedef struct {
 void *ctx;
 int (*getmask)(void*,SeNativeMask64*);
 int (*setmask)(void*,const SeNativeMask64*);
 int (*getattr)(void*,SeNativeAttr64*);
 int (*setattr)(void*,const SeNativeAttr64*);
} SeNativeSchedOps64;
typedef struct { int affinity_rc,affinity_read_rc,clamp_rc,clamp_read_rc;
 SeNativeMask64 before,after; SeNativeAttr64 attr_before,attr_after; } SeNativeSchedResult64;

static inline void se_native_cpu_set64(SeNativeMask64*m,unsigned i){m->word[i/(8*sizeof(unsigned long))]|=1UL<<(i%(8*sizeof(unsigned long)));}
static inline int se_native_cpu_isset64(const SeNativeMask64*m,unsigned i){return !!(m->word[i/(8*sizeof(unsigned long))]&(1UL<<(i%(8*sizeof(unsigned long)))));}
/* Decimal with a moving cursor, bounded before multiplication. */
static inline int se_native_number64(const char**s,unsigned limit,unsigned*out){
 const char*p=*s;unsigned n=0;if(*p<'0'||*p>'9')return EINVAL;
 do{unsigned d=(unsigned)(*p-'0');if(d>limit||n>(limit-d)/10)return EINVAL;n=n*10+d;++p;}while(*p>='0'&&*p<='9');
 *s=p;*out=n;return 0;
}
static inline int se_native_cpuset_parse64(const char*s,SeNativeMask64*out){
 SeNativeMask64 m={{0}};if(!s||!*s)return EINVAL;
 for(;;){unsigned a,b;if(se_native_number64(&s,SE_NATIVE_CPU_MAX64-1,&a))return EINVAL;b=a;
  if(*s=='-'){++s;if(se_native_number64(&s,SE_NATIVE_CPU_MAX64-1,&b)||b<a)return EINVAL;}
  for(unsigned i=a;i<=b;++i)se_native_cpu_set64(&m,i);
  if(!*s)break;if(*s++!=','||!*s)return EINVAL;
 }
 *out=m;return 0;
}
static inline int se_native_sched_parse64(SeNativeSched64*out,const char*cpus,const char*clamp){
 SeNativeSched64 v={0};
 if(cpus&&strcmp(cpus,"inherit")){if(se_native_cpuset_parse64(cpus,&v.cpus))return EINVAL;v.affinity=1;}
 if(clamp){const char*p=clamp;unsigned n;if(se_native_number64(&p,1024,&n)||*p)return EINVAL;v.clamp=1;v.util_min=n;}
 *out=v;return 0;
}
/* Callbacks return errno values. Affinity and clamp are independent hints;
 * a denied request is recorded and leaves execution to the OS scheduler. */
static inline void se_native_sched_apply64(const SeNativeSched64*v,const SeNativeSchedOps64*ops,SeNativeSchedResult64*r){
 memset(r,0,sizeof(*r));
 if(v->affinity){
  r->affinity_rc=ops->getmask(ops->ctx,&r->before);
  if(!r->affinity_rc)r->affinity_rc=ops->setmask(ops->ctx,&v->cpus);
  r->affinity_read_rc=ops->getmask(ops->ctx,&r->after);
 }
 if(v->clamp){
  r->clamp_rc=ops->getattr(ops->ctx,&r->attr_before);
  if(!r->clamp_rc){
   /* KEEP_POLICY | KEEP_PARAMS | UTIL_CLAMP_MIN. Deliberately omit MAX:
    * preserve native nice/RT policy and the existing utilization ceiling. */
   SeNativeAttr64 a={0};a.size=sizeof a;a.flags=UINT64_C(0x38)|(r->attr_before.flags&UINT64_C(1));a.util_min=v->util_min;
   r->clamp_rc=ops->setattr(ops->ctx,&a);
  }
  r->clamp_read_rc=ops->getattr(ops->ctx,&r->attr_after);
 }
}
static inline int se_native_sched_getmask64(void*unused,SeNativeMask64*m){
 (void)unused;memset(m,0,sizeof(*m));return SE64_OS_SCHED_GETAFFINITY(0,sizeof(*m),m)<0?errno:0;
}
static inline int se_native_sched_setmask64(void*unused,const SeNativeMask64*m){
 (void)unused;return SE64_OS_SCHED_SETAFFINITY(0,sizeof(*m),m)<0?errno:0;
}
static inline int se_native_sched_getattr64(void*unused,SeNativeAttr64*a){
 (void)unused;memset(a,0,sizeof(*a));
#ifdef SYS_sched_getattr
 if(syscall(SYS_sched_getattr,0,a,sizeof(*a),0)<0)return errno;
 return a->size<sizeof(*a)?ENOTSUP:0;
#else
 return ENOSYS;
#endif
}
static inline int se_native_sched_setattr64(void*unused,const SeNativeAttr64*a){
 (void)unused;
#ifdef SYS_sched_setattr
 return syscall(SYS_sched_setattr,0,a,0)<0?errno:0;
#else
 (void)a;return ENOSYS;
#endif
}
static inline void se_native_sched_mask_print64(FILE*f,const SeNativeMask64*m){
 int first=1;for(unsigned i=0;i<SE_NATIVE_CPU_MAX64;++i)if(se_native_cpu_isset64(m,i)){fprintf(f,"%s%u",first?"":",",i);first=0;}if(first)fputs("none",f);
}
/* Called at guest-thread bind, never in an instruction or turn-handoff loop.
 * Native helper threads subsequently created by a guest thread can inherit
 * its hints; inspect their actual masks during an experiment. No ABI change. */
static inline void se_native_sched_once64(void){
 static __thread int done;if(done)return;done=1;
 int saved=errno;const char*cpus=getenv("SE64_NATIVE_CPUS"),*clamp=getenv("SE64_NATIVE_UCLAMP_MIN");
 {const char*plan=getenv("SE64_CORE_PLAN");if(plan&&*plan&&cpus){fprintf(stderr,"se64_native_sched tid=%ld SE64_NATIVE_CPUS ignored: SE64_CORE_PLAN owns affinity\n",(long)SE64_OS_GETTID());cpus=NULL;}}
 if(cpus||clamp){
  SeNativeSched64 v;int rc=se_native_sched_parse64(&v,cpus,clamp);
  if(rc)fprintf(stderr,"se64_native_sched tid=%ld parse_rc=%d\n",(long)SE64_OS_GETTID(),rc);
  else{
   SeNativeSchedOps64 ops={NULL,se_native_sched_getmask64,se_native_sched_setmask64,se_native_sched_getattr64,se_native_sched_setattr64};
   SeNativeSchedResult64 r;se_native_sched_apply64(&v,&ops,&r);
   flockfile(stderr);
   fprintf(stderr,"se64_native_sched tid=%ld cpus=%s affinity_rc=%d read_rc=%d effective=",(long)SE64_OS_GETTID(),cpus?cpus:"inherit",r.affinity_rc,r.affinity_read_rc);
   if(v.affinity&&!r.affinity_read_rc)se_native_sched_mask_print64(stderr,&r.after);else fputs("unqueried",stderr);
   fprintf(stderr," uclamp_requested=%s clamp_rc=%d clamp_read_rc=%d min=%u max=%u policy=%u nice=%d\n",clamp?clamp:"inherit",r.clamp_rc,r.clamp_read_rc,r.attr_after.util_min,r.attr_after.util_max,r.attr_after.policy,r.attr_after.nice);
   funlockfile(stderr);
  }
 }
 errno=saved;
}
#endif
