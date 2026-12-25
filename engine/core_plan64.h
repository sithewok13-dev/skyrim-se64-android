/* Opt-in per-thread-class CPU placement (SE64_CORE_PLAN), HOST/Android native
 * threads only. No guest register/memory/ordering/turn-protocol change; the
 * default (variable absent) performs no scheduling syscall at all.
 *
 *   SE64_CORE_PLAN=guest:7,native:4-6[,sweep:500]
 *
 * Classes: guest (alias turn)  every guest CPU thread, applied at its first
 *                              se_execution_bind. In serial mode only the
 *                              turn holder runs, so pinning all guest threads
 *                              pins the holder without a syscall per handoff.
 *          parallel            guest threads that run concurrently
 *                              (turn.parallel); defaults to the CPUs the
 *                              guest class does NOT own (so `guest:7`
 *                              leaves the lanes on the other cores), and to
 *                              guest only when that complement is empty.
 *          mixer               XAudio2 native mixer thread (default: native)
 *          audio               AAudio service thread        (default: native)
 *          native              every other non-guest thread, incl. threads of
 *                              third-party DSOs (DXVK, SDL), found by sweep.
 *          sweep:MS            sweeper period, 0 disables (default 500 when a
 *                              native mask is configured).
 * A cpu set is the existing SE64_NATIVE_CPUS syntax (n, a-b, comma lists);
 * "inherit" leaves a class alone. Items are separated by ',' or ';'; a comma
 * token without ':' continues the previous cpu set (native:4,5,6).
 *
 * Why explicit per-thread masks: sched_setaffinity is inherited by children
 * (dev58: SE64_NATIVE_CPUS=7 put every child on the X2). A guest thread that
 * is pinned and then creates a DXVK/SDL thread hands that thread its pin, so
 * the sweeper moves every unregistered thread whose mask still equals a guest
 * pin to the native mask. Registered guest/class threads are never touched.
 * Android refusal (dev58: EINVAL, mask stayed 0-4,6): the kernel clips a request
 * to the thread's cpuset and returns EINVAL when nothing is left; that case is
 * logged with comm/Cpus_allowed/cgroup diagnostics and the mask is unchanged.
 * Affinity success is not residency proof; read /proc/<tid>/stat field 39.
 */
#ifndef SE64_CORE_PLAN64_H
#define SE64_CORE_PLAN64_H
#include "native_sched64.h"
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include <dirent.h>
#include <pthread.h>
#include <time.h>

enum { SE_CORE_GUEST64, SE_CORE_PARALLEL64, SE_CORE_MIXER64, SE_CORE_AUDIO64, SE_CORE_NATIVE64, SE_CORE_CLASSES64,
       SE_CORE_PLAN_MAXTEXT64=256, SE_CORE_REG_MAX64=512, SE_CORE_TASK_MAX64=2048, SE_CORE_LOG_MAX64=64,
       SE_CORE_SWEEP_DEFAULT_MS64=500, SE_CORE_SWEEP_MAX_MS64=60000 };
typedef struct { int set[SE_CORE_CLASSES64]; SeNativeMask64 mask[SE_CORE_CLASSES64]; int sweep_ms; /* -1 = default */ } SeCorePlan64;
/* tid-addressed variants of the SeNativeSchedOps64 callbacks (errno returns). */
typedef struct {
 void *ctx;
 int (*getmask)(void*,long tid,SeNativeMask64*);
 int (*setmask)(void*,long tid,const SeNativeMask64*);
 int (*list)(void*,long*tids,unsigned max,unsigned*count);
} SeCoreOps64;
typedef struct { int rc,read_rc,clipped,disjoint; SeNativeMask64 requested,before,after; } SeCoreResult64;
typedef struct {
 pthread_mutex_t lock;
 int init_state;       /* 0 untouched, 2 parsed */
 int enabled,parse_rc,sweeper_started,overflow;
 SeCorePlan64 plan;
 SeNativeMask64 pinned[2];int have_pinned[2]; /* effective guest/parallel masks after any cpuset clip */
 long tid[SE_CORE_REG_MAX64];uint8_t cls[SE_CORE_REG_MAX64];unsigned count;
 unsigned long applied,failed,sweeps,moved;unsigned logged;
} SeCoreState64;
/* One process-wide object even when several DSOs include this header: weak,
 * default visibility, unified by the dynamic linker. */
__attribute__((weak,visibility("default"))) SeCoreState64 se_core_state64={PTHREAD_MUTEX_INITIALIZER};

static inline const char*se_core_class_name64(int c){
 static const char*const n[]={"guest","parallel","mixer","audio","native"};return c>=0&&c<SE_CORE_CLASSES64?n[c]:"?";
}
static inline int se_core_mask_empty64(const SeNativeMask64*m){for(unsigned i=0;i<SE_NATIVE_MASK_WORDS64;++i)if(m->word[i])return 0;return 1;}
static inline int se_core_mask_equal64(const SeNativeMask64*a,const SeNativeMask64*b){return !memcmp(a,b,sizeof *a);}
static inline void se_core_mask_and64(SeNativeMask64*o,const SeNativeMask64*a,const SeNativeMask64*b){for(unsigned i=0;i<SE_NATIVE_MASK_WORDS64;++i)o->word[i]=a->word[i]&b->word[i];}

/* ---- parser ---------------------------------------------------------- */
static inline int se_core_class_of_name64(const char*s,size_t n){
 if(n==5&&!memcmp(s,"guest",5))return SE_CORE_GUEST64;
 if(n==4&&!memcmp(s,"turn",4))return SE_CORE_GUEST64;
 if(n==8&&!memcmp(s,"parallel",8))return SE_CORE_PARALLEL64;
 if(n==5&&!memcmp(s,"mixer",5))return SE_CORE_MIXER64;
 if(n==5&&!memcmp(s,"audio",5))return SE_CORE_AUDIO64;
 if(n==6&&!memcmp(s,"native",6))return SE_CORE_NATIVE64;
 return -1;
}
/* Returns 0 or EINVAL; *out is untouched on error. */
static inline int se_core_plan_parse64(const char*text,SeCorePlan64*out){
 SeCorePlan64 plan;memset(&plan,0,sizeof plan);plan.sweep_ms=-1;
 if(!text||!*text||strlen(text)>=SE_CORE_PLAN_MAXTEXT64)return EINVAL;
 char buf[SE_CORE_PLAN_MAXTEXT64];strcpy(buf,text);
 int cur=-2;           /* -2 none, -1 sweep, >=0 class */
 char val[SE_CORE_PLAN_MAXTEXT64];size_t vlen=0;int seen[SE_CORE_CLASSES64]={0},seen_sweep=0,have=0;
 char*p=buf;char sep=0;
 for(;;){
  char*e=p;while(*e&&*e!=','&&*e!=';')++e;
  char next=*e;*e=0;
  if(!*p)return EINVAL;
  char*colon=strchr(p,':');
  if(colon){
   if(have){ /* finalize previous item */
    if(cur==-1){/* sweep handled at start */}
    else if(vlen){SeNativeMask64 m;if(strcmp(val,"inherit")){if(se_native_cpuset_parse64(val,&m))return EINVAL;plan.mask[cur]=m;plan.set[cur]=1;}}
   }
   int cls=colon==p?-3:se_core_class_of_name64(p,(size_t)(colon-p));
   int is_sweep=(size_t)(colon-p)==5&&!memcmp(p,"sweep",5);
   if(cls==-3||(cls<0&&!is_sweep))return EINVAL;
   if(is_sweep){
    if(seen_sweep)return EINVAL;seen_sweep=1;unsigned n;const char*q=colon+1;
    if(se_native_number64(&q,SE_CORE_SWEEP_MAX_MS64,&n)||*q)return EINVAL;plan.sweep_ms=(int)n;cur=-1;have=1;vlen=0;val[0]=0;
   }else{
    if(seen[cls])return EINVAL;seen[cls]=1;cur=cls;have=1;
    vlen=strlen(colon+1);if(!vlen)return EINVAL;memcpy(val,colon+1,vlen+1);
   }
  }else{
   /* continuation: only after a ',' and only of a cpu set */
   if(!have||cur<0||sep!=',')return EINVAL;
   size_t n=strlen(p);if(vlen+1+n>=sizeof val)return EINVAL;val[vlen++]=',';memcpy(val+vlen,p,n+1);vlen+=n;
  }
  sep=next;
  if(!next)break;
  p=e+1;
 }
 if(cur>=0&&vlen){SeNativeMask64 m;if(strcmp(val,"inherit")){if(se_native_cpuset_parse64(val,&m))return EINVAL;plan.mask[cur]=m;plan.set[cur]=1;}}
 *out=plan;return 0;
}
/* Class resolution with the documented fallbacks; returns 1 if a mask applies. */
static inline int se_core_class_mask64(const SeCorePlan64*pl,int cls,SeNativeMask64*out){
 int c=cls;
 if(c==SE_CORE_PARALLEL64&&!pl->set[c])c=SE_CORE_GUEST64;
 if((c==SE_CORE_MIXER64||c==SE_CORE_AUDIO64)&&!pl->set[c])c=SE_CORE_NATIVE64;
 if(c<0||c>=SE_CORE_CLASSES64||!pl->set[c])return 0;
 *out=pl->mask[c];return 1;
}
/* Parallel-class default (2026-11-09). A `guest:N`-only plan used to make the
 * concurrent `parallel` class inherit the SERIALIZED guest pin, so every
 * parallel lane piled onto the one core the turn holder runs on: the lanes
 * gained exactly nothing (docs/SE64-30FPS-PLAN.md lever 1). When `parallel` is
 * not given explicitly, it now defaults to the CPUs the guest class does NOT
 * own, resolved once from the union of the live thread masks (the process's
 * effective CPU set). An empty complement keeps the historical guest fallback,
 * and an explicit `parallel:` always wins. Scheduling placement only: guest
 * registers, memory, ordering, imports and the turn protocol are untouched. */
static inline int se_core_allowed64(const SeCoreOps64*ops,SeNativeMask64*out){
 memset(out,0,sizeof *out);
 long tids[SE_CORE_TASK_MAX64];unsigned n=0;
 if(ops->list(ops->ctx,tids,SE_CORE_TASK_MAX64,&n))return 0;
 int any=0;
 for(unsigned i=0;i<n;++i){SeNativeMask64 m;if(ops->getmask(ops->ctx,tids[i],&m))continue;
  for(unsigned w=0;w<SE_NATIVE_MASK_WORDS64;++w)out->word[w]|=m.word[w];any=1;}
 return any;
}
/* Pure form for contracts: resolve against an explicit allowed set. */
static inline int se_core_plan_resolve_mask64(SeCorePlan64*pl,const SeNativeMask64*allowed){
 if(pl->set[SE_CORE_PARALLEL64]||!pl->set[SE_CORE_GUEST64])return 0;
 SeNativeMask64 comp;memset(&comp,0,sizeof comp);
 for(unsigned w=0;w<SE_NATIVE_MASK_WORDS64;++w)comp.word[w]=allowed->word[w]&~pl->mask[SE_CORE_GUEST64].word[w];
 if(se_core_mask_empty64(&comp))return 0; /* keep the guest fallback */
 pl->mask[SE_CORE_PARALLEL64]=comp;pl->set[SE_CORE_PARALLEL64]=1;return 1;
}
static inline int se_core_plan_resolve64(SeCorePlan64*pl,const SeCoreOps64*ops){
 SeNativeMask64 allowed;if(!se_core_allowed64(ops,&allowed))return 0;
 return se_core_plan_resolve_mask64(pl,&allowed);
}
static inline int se_core_sweep_ms64(const SeCorePlan64*pl){
 if(pl->sweep_ms>=0)return pl->sweep_ms;
 return pl->set[SE_CORE_NATIVE64]?SE_CORE_SWEEP_DEFAULT_MS64:0;
}

/* ---- apply (single thread) ------------------------------------------- */
/* The kernel intersects a request with the thread's cpuset and fails with
 * EINVAL only when that intersection is empty (dev58: request 7 on threads
 * whose cpuset was 0-4,6). The CURRENT mask is NOT the cpuset (a pinned
 * thread's mask is its pin), so the request is never pre-intersected here:
 * set, then read back; clipped = readback differs from the request. */
static inline void se_core_apply64(const SeCoreOps64*ops,long tid,const SeNativeMask64*req,SeCoreResult64*r){
 memset(r,0,sizeof *r);r->requested=*req;
 (void)ops->getmask(ops->ctx,tid,&r->before);
 r->rc=ops->setmask(ops->ctx,tid,req);
 r->disjoint=r->rc==EINVAL;
 r->read_rc=ops->getmask(ops->ctx,tid,&r->after);
 r->clipped=!r->rc&&!r->read_rc&&!se_core_mask_equal64(&r->after,req);
}

/* ---- registry / sweep ------------------------------------------------ */
static inline int se_core_find_locked64(const SeCoreState64*s,long tid){
 for(unsigned i=0;i<s->count;++i)if(s->tid[i]==tid)return (int)i;return -1;
}
/* Caller holds s->lock. Registry insertion precedes the syscall so the sweeper
 * (which takes the same lock) can never reclassify a thread being placed. */
static inline int se_core_register_locked64(SeCoreState64*s,long tid,int cls){
 int at=se_core_find_locked64(s,tid);
 if(at>=0){s->cls[at]=(uint8_t)cls;return 0;}
 if(s->count>=SE_CORE_REG_MAX64){s->overflow=1;return ENOSPC;}
 s->tid[s->count]=tid;s->cls[s->count++]=(uint8_t)cls;return 0;
}
static inline int se_core_place64(SeCoreState64*s,const SeCoreOps64*ops,long tid,int cls,SeCoreResult64*r){
 SeNativeMask64 want;memset(r,0,sizeof *r);
 pthread_mutex_lock(&s->lock);
 int rc=se_core_register_locked64(s,tid,cls);
 if(rc){pthread_mutex_unlock(&s->lock);r->rc=rc;return rc;}
 if(!se_core_class_mask64(&s->plan,cls,&want)){pthread_mutex_unlock(&s->lock);return 0;}
 se_core_apply64(ops,tid,&want,r);
 if(r->rc||r->read_rc)++s->failed;
 else{++s->applied;if(cls==SE_CORE_GUEST64||cls==SE_CORE_PARALLEL64){int k=cls==SE_CORE_PARALLEL64;s->pinned[k]=r->after;s->have_pinned[k]=1;}}
 pthread_mutex_unlock(&s->lock);return 1;
}
/* One sweep: drop registry entries of exited tids, then move every
 * unregistered thread whose mask still equals a guest/parallel pin to the
 * native mask. Returns the number moved; ids written to moved_out (optional). */
static inline unsigned se_core_sweep64(SeCoreState64*s,const SeCoreOps64*ops,long*moved_out,unsigned moved_max,SeCoreResult64*res_out){
 long tids[SE_CORE_TASK_MAX64];unsigned n=0,moved=0;
 SeNativeMask64 nat,g,pg;int have_nat=se_core_class_mask64(&s->plan,SE_CORE_NATIVE64,&nat);
 int have_g=se_core_class_mask64(&s->plan,SE_CORE_GUEST64,&g),have_pg=se_core_class_mask64(&s->plan,SE_CORE_PARALLEL64,&pg);
 if(!have_nat||(!have_g&&!have_pg))return 0;
 pthread_mutex_lock(&s->lock);
 ++s->sweeps;
 if(ops->list(ops->ctx,tids,SE_CORE_TASK_MAX64,&n)||s->overflow){pthread_mutex_unlock(&s->lock);return 0;}
 for(unsigned i=0;i<s->count;){ /* prune exited */
  int live=0;for(unsigned k=0;k<n;++k)if(tids[k]==s->tid[i]){live=1;break;}
  if(live)++i;else{s->tid[i]=s->tid[s->count-1];s->cls[i]=s->cls[s->count-1];--s->count;}
 }
 for(unsigned k=0;k<n;++k){
  if(se_core_find_locked64(s,tids[k])>=0)continue;
  SeNativeMask64 cur;if(ops->getmask(ops->ctx,tids[k],&cur))continue;
  int inherited=(have_g&&se_core_mask_equal64(&cur,&g))||(have_pg&&se_core_mask_equal64(&cur,&pg))
   ||(s->have_pinned[0]&&se_core_mask_equal64(&cur,&s->pinned[0]))||(s->have_pinned[1]&&se_core_mask_equal64(&cur,&s->pinned[1]));
  if(!inherited||se_core_mask_equal64(&cur,&nat))continue;
  SeCoreResult64 r;se_core_apply64(ops,tids[k],&nat,&r);
  if(r.rc||r.read_rc)++s->failed;
  else{++s->moved;++moved;if(moved_out&&moved<=moved_max)moved_out[moved-1]=tids[k];}
  if(res_out)*res_out=r;
 }
 pthread_mutex_unlock(&s->lock);return moved;
}

/* ---- real operating-system ops --------------------------------------- */
static inline int se_core_os_getmask64(void*u,long tid,SeNativeMask64*m){
 (void)u;memset(m,0,sizeof *m);return SE64_OS_SCHED_GETAFFINITY((pid_t)tid,sizeof *m,m)<0?errno:0;
}
static inline int se_core_os_setmask64(void*u,long tid,const SeNativeMask64*m){
 (void)u;return SE64_OS_SCHED_SETAFFINITY((pid_t)tid,sizeof *m,m)<0?errno:0;
}
static inline int se_core_os_list64(void*u,long*tids,unsigned max,unsigned*count){
 (void)u;DIR*d=opendir("/proc/self/task");if(!d)return errno?errno:EIO;
 unsigned n=0;struct dirent*e;int rc=0;
 while((e=readdir(d))){char*end;long v=strtol(e->d_name,&end,10);if(end==e->d_name||*end||v<=0)continue;if(n>=max){rc=E2BIG;break;}tids[n++]=v;}
 closedir(d);*count=n;return rc;
}
static inline const SeCoreOps64*se_core_os_ops64(void){
 static const SeCoreOps64 ops={NULL,se_core_os_getmask64,se_core_os_setmask64,se_core_os_list64};return &ops;
}
/* livectl64.h live plan swap. A thread bound while the plan was disabled was
 * never registered (se_core_plan_guest_bind64 returns before registering),
 * so a boot-time-disabled plan cannot be adopted live: refused EACCES. On
 * success every REGISTERED thread is re-placed per the new class mask (an
 * unset class leaves its threads' masks untouched, matching the bind hook);
 * pinned[] is refreshed so the sweeper's inherited-mask detection follows the
 * new pins; a per-thread failure increments the normal failed counter and is
 * not fatal. *placed (optional) receives the number of re-placed threads. */
static inline int se_core_replan64(const char*text,const SeCoreOps64*ops,unsigned*placed){
 if(placed)*placed=0;
 SeCoreState64*s=&se_core_state64;
 if(!ops)ops=se_core_os_ops64();
 pthread_mutex_lock(&s->lock);
 if(!s->enabled){pthread_mutex_unlock(&s->lock);return EACCES;}
 SeCorePlan64 plan;
 if(se_core_plan_parse64(text,&plan)){pthread_mutex_unlock(&s->lock);return EINVAL;}
 SeNativeMask64 allowed;
 if(se_core_allowed64(ops,&allowed))(void)se_core_plan_resolve_mask64(&plan,&allowed);
 unsigned done=0;
 for(unsigned i=0;i<s->count;++i){
  SeNativeMask64 want;
  int cls=s->cls[i];
  if(!se_core_class_mask64(&plan,cls,&want))continue;
  SeCoreResult64 r;se_core_apply64(ops,s->tid[i],&want,&r);
  if(r.rc||r.read_rc)++s->failed;
  else{
   ++s->applied;++done;
   if(cls==SE_CORE_GUEST64||cls==SE_CORE_PARALLEL64){int k=cls==SE_CORE_PARALLEL64;s->pinned[k]=r.after;s->have_pinned[k]=1;}
  }
 }
 s->plan=plan;
 pthread_mutex_unlock(&s->lock);
 if(placed)*placed=done;
 return 0;
}
/* ---- diagnostics (real /proc only, bounded, failure paths) ------------ */
static inline void se_core_proc_line64(FILE*out,long tid,const char*file,const char*key,const char*label){
 char path[64],line[256];snprintf(path,sizeof path,"/proc/self/task/%ld/%s",tid,file);
 FILE*f=fopen(path,"r");if(!f)return;
 unsigned n=0;while(fgets(line,sizeof line,f)&&n<4){
  if(key&&strncmp(line,key,strlen(key)))continue;
  size_t l=strlen(line);while(l&&(line[l-1]=='\n'||line[l-1]=='\r'))line[--l]=0;
  fprintf(out," %s=[%s]",label,line);++n;if(key)break;
 }
 fclose(f);
}
static inline void se_core_diag64(FILE*out,long tid){
 se_core_proc_line64(out,tid,"comm",NULL,"comm");
 se_core_proc_line64(out,tid,"status","Cpus_allowed_list:","allowed");
 se_core_proc_line64(out,tid,"cgroup",NULL,"cgroup");
}
static inline void se_core_report64(FILE*out,const char*what,long tid,const char*cls,const SeCoreResult64*r,int diag){
 flockfile(out);
 fprintf(out,"se64_core_plan %s tid=%ld class=%s rc=%d read_rc=%d disjoint=%d clipped=%d req=",what,tid,cls,r->rc,r->read_rc,r->disjoint,r->clipped);
 se_native_sched_mask_print64(out,&r->requested);fputs(" before=",out);
 se_native_sched_mask_print64(out,&r->before);
 fputs(" now=",out);if(!r->read_rc)se_native_sched_mask_print64(out,&r->after);else fputs("unqueried",out);
 if(diag&&(r->rc||r->read_rc))se_core_diag64(out,tid);
 fputc('\n',out);funlockfile(out);
}

/* ---- process-wide wrappers ------------------------------------------- */
static inline int se_core_plan_enabled64(void){
#if defined(__APPLE__)
 /* Added (iOS): the developer-only core plan is off on iOS, whatever
  * SE64_CORE_PLAN says. iOS can't pin a thread to a core, and the sweeper
  * that forgets ended threads lists /proc/self/task, which iOS lacks, so
  * the thread registry would only grow until placing failed (ENOSPC
  * after 512 threads). With the plan off nothing is placed or kept. */
 return 0;
#else
 SeCoreState64*s=&se_core_state64;
 pthread_mutex_lock(&s->lock);
 if(s->init_state!=2){
  const char*e=getenv("SE64_CORE_PLAN");
  if(e&&*e){
   s->parse_rc=se_core_plan_parse64(e,&s->plan);
   if(s->parse_rc)fprintf(stderr,"se64_core_plan parse_rc=%d text=%.64s (plan ignored)\n",s->parse_rc,e);
   else{s->enabled=1;if(se_core_plan_resolve64(&s->plan,se_core_os_ops64())){flockfile(stderr);fputs("se64_core_plan parallel-default ",stderr);se_native_sched_mask_print64(stderr,&s->plan.mask[SE_CORE_PARALLEL64]);fputc('\n',stderr);funlockfile(stderr);}}
  }
  s->init_state=2;
 }
 int en=s->enabled;pthread_mutex_unlock(&s->lock);return en;
#endif
}
static inline void*se_core_sweeper64(void*unused){
 (void)unused;SeCoreState64*s=&se_core_state64;const SeCoreOps64*ops=se_core_os_ops64();
 long self=(long)SE64_OS_GETTID();SeCoreResult64 r;
 se_core_place64(s,ops,self,SE_CORE_NATIVE64,&r);
 if(s->enabled)se_core_report64(stderr,"sweeper",self,"native",&r,1);
 int ms=se_core_sweep_ms64(&s->plan);
 for(;;){
  struct timespec ts={ms/1000,(long)(ms%1000)*1000000L};nanosleep(&ts,NULL);
  long moved[8];unsigned n=se_core_sweep64(s,ops,moved,8,NULL);
  for(unsigned i=0;i<n&&i<8;++i){
   pthread_mutex_lock(&s->lock);unsigned lg=s->logged<SE_CORE_LOG_MAX64?s->logged++:SE_CORE_LOG_MAX64;pthread_mutex_unlock(&s->lock);
   if(lg<SE_CORE_LOG_MAX64){flockfile(stderr);fprintf(stderr,"se64_core_plan sweep-moved tid=%ld",moved[i]);se_core_proc_line64(stderr,moved[i],"comm",NULL,"comm");fputc('\n',stderr);funlockfile(stderr);}
  }
 }
 return NULL;
}
static inline void se_core_sweeper_start64(void){
 SeCoreState64*s=&se_core_state64;
 pthread_mutex_lock(&s->lock);int go=!s->sweeper_started&&se_core_sweep_ms64(&s->plan)>0;if(go)s->sweeper_started=1;pthread_mutex_unlock(&s->lock);
 if(!go)return;
 pthread_attr_t a;pthread_t th;if(pthread_attr_init(&a))return;pthread_attr_setdetachstate(&a,PTHREAD_CREATE_DETACHED);
 if(pthread_create(&th,&a,se_core_sweeper64,NULL)){pthread_mutex_lock(&s->lock);s->sweeper_started=0;pthread_mutex_unlock(&s->lock);}
 pthread_attr_destroy(&a);
}
/* Place the CALLING thread. errno is preserved. No-op without a plan. */
static inline void se_core_plan_thread64(int cls){
 if(!se_core_plan_enabled64())return;
 int saved=errno;SeCoreState64*s=&se_core_state64;long tid=(long)SE64_OS_GETTID();SeCoreResult64 r;
 if(se_core_place64(s,se_core_os_ops64(),tid,cls,&r)){
  pthread_mutex_lock(&s->lock);unsigned lg=s->logged<SE_CORE_LOG_MAX64?s->logged++:SE_CORE_LOG_MAX64;pthread_mutex_unlock(&s->lock);
  if(lg<SE_CORE_LOG_MAX64)se_core_report64(stderr,"place",tid,se_core_class_name64(cls),&r,1);
 }
 if(cls==SE_CORE_GUEST64||cls==SE_CORE_PARALLEL64)se_core_sweeper_start64();
 errno=saved;
}
/* Guest CPU thread bind hook (execution.h). Per-TU TLS guard avoids repeating
 * the syscalls when a thread binds again in the same class. */
static inline void se_core_plan_guest_bind64(int parallel){
 static __thread int last=-1;int cls=parallel?SE_CORE_PARALLEL64:SE_CORE_GUEST64;
 if(last==cls)return;
 if(!se_core_plan_enabled64()){last=cls;return;}
 last=cls;se_core_plan_thread64(cls);
}
#endif
