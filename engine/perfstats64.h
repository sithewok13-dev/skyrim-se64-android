/* SE64 opt-in lightweight perf counters for the generated driver
 * (perfstats64.h). SE64_PERF_S=<seconds> (1..86400) starts one detached host
 * sampler thread that prints a snapshot to stderr every period; unset, 0 or
 * out-of-range keeps everything off. The snapshot is racy and read-only in the
 * watchdog64.h sense: the sampler never takes the guest execution turn, it
 * only borrows the host-side thread-registry mutex while copying per-thread
 * step counts, and every counter is a plain relaxed atomic on host memory.
 * Recording sites are one cached flag test plus (when enabled) relaxed atomic
 * adds; they never touch guest registers, flags, memory, MXCSR or LastError,
 * so wiring cannot change guest-visible behaviour. Counted events:
 *   se64_perf_dispatch64(target) - one entry of the driver dispatch() switch
 *     (each real dispatch, including SE_TAIL_PENDING re-entries, once); the
 *     per-thunk table only covers synthetic import thunks
 *     (>= 0x7000000000), lifted original bodies are total-only,
 *   se64_perf_body64(found)     - body-bundle resolver outcome
 *     (found==1 invoked, found==0 miss/JIT fallback),
 *   se64_perf_present64()       - one completed bridge frame Present,
 *   turn handoffs               - sampled SeExecution.serving (incremented by
 *     every completed se_execution_leave, i.e. every turn release),
 *   per guest thread guest instructions - c->steps deltas (main + live child
 *     slots), reported as steps/s per snapshot window.
 * Per-thunk/import ranking is top 10 by call delta, ties broken by target.
 *
 * SE64_PERF_TIMING=1 (needs SE64_PERF_S) additionally measures the native
 * wall time each outermost driver dispatch() spends before returning to the
 * guest (clock_gettime MONOTONIC around dispatch_impl, incl. a wait inside
 * the import). Only outermost frames are attributed: a nested dispatch (an
 * import that re-enters the driver) carries its time inside its outer frame,
 * so the per-target table plus the dispatch_ns total are exact and never
 * double-counted. The report then prints perf_native_dispatch and a
 * perf_import_time ranking (ns deltas, share of the window) sorted by time.
 * Timing costs one cached flag test per dispatch when off; the recording
 * path never touches guest registers, flags, memory, MXCSR or LastError. */
#ifndef SE64_PERFSTATS64_H
#define SE64_PERFSTATS64_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <inttypes.h>
#include <time.h>
#include "runtime.h"
#include "guest_threads.h"
#include "execution.h"
#include "drvlog64.h" /* se64_log_flush_tick64: bounded stderr sink tick (no-op unless SE64_QUIET_LOG=1) */
#include <stddef.h> /* se64_log_flush_tick64: bounded stderr sink tick (no-op unless SE64_QUIET_LOG=1) */

#define SE64_PERF_THUNKS 4096u   /* power of two: import-thunk call table */
#define SE64_PERF_THUNK_MASK (SE64_PERF_THUNKS-1u)
#define SE64_PERF_TOP 10u
#define SE64_PERF_THREADS 128u
#define SE64_PERF_IMPORT_MIN UINT64_C(0x7000000000) /* synthetic thunk space; original bodies stay below */
#define SE64_PERF_MAX_S 86400u

typedef struct{uint64_t target,calls,ns;}Se64PerfThunk;
typedef struct{
 /* First three members are ONE array for the direct-call bundle slots (a
  * direct transfer is counted by the bundle through the published pointer,
  * see direct_calls64.h); the order is asserted below and is part of the
  * driver/bundle pair. */
 uint64_t dispatch,body_calls,direct_hits;
 int enabled;                       /* set before the sampler starts; read relaxed */
 int timing;                         /* SE64_PERF_TIMING=1: outermost dispatch wall time */
 uint64_t body_misses,presents,dropped_thunks;
 uint64_t dispatch_ns,timing_entered,timing_left,timing_nested;
 Se64PerfThunk thunks[SE64_PERF_THUNKS];
}Se64PerfCounters;
typedef struct{uint64_t id,steps;}Se64PerfThreadRow;
typedef struct{
 uint64_t seq,dispatch,body_calls,direct_hits,body_misses,presents,serving,dropped_thunks,dispatch_ns;
 unsigned n_threads,n_thunks;
 Se64PerfThreadRow threads[SE64_PERF_THREADS];
 Se64PerfThunk thunks[SE64_PERF_THUNKS];
}Se64PerfSnap;
typedef struct{const SeCpu*main_cpu;SeGuestThreads*threads;SeExecution*exec;unsigned period;int timing;uint64_t start_ns,prev_ns;Se64PerfSnap prev;}Se64Perf;
/* direct_calls64.h publishes (uint64_t*)&se64_perf_counters as the bundle's
 * accounting slots [0]=dispatch [1]=body_calls [2]=direct_hits. */
typedef char se64_perf_slots_assert64[(offsetof(Se64PerfCounters,dispatch)==0 &&
  offsetof(Se64PerfCounters,body_calls)==8 && offsetof(Se64PerfCounters,direct_hits)==16)?1:-1];

static Se64PerfCounters se64_perf_counters;
static Se64Perf se64_perf_ctx;

/* livectl64.h live period override (seconds; 0 = the boot SE64_PERF_S period).
 * Weak + default visibility: the applier (pool driver, same or another TU)
 * is unified with this sampler by the dynamic linker. Read once per report
 * window from the sampler loop, which never takes the guest turn. */
__attribute__((weak,visibility("default"))) unsigned se64_perf_period_live64=0;
/* Set once (boot start, or a livectl late start) before the poller thread is
 * created; read acquire so a late start is visible to the next apply. */
static int se64_perf_started64;
static void*se64_perf_thread64(void*); /* body below: apply starts the sampler */

static inline int se64_perf_on64(void){return __atomic_load_n(&se64_perf_counters.enabled,__ATOMIC_RELAXED);}
static inline void se64_perf_enable64(void){__atomic_store_n(&se64_perf_counters.enabled,1,__ATOMIC_RELAXED);}
static inline int se64_perf_timing_on64(void){
 /* cached relaxed reads; OFF keeps the dispatch fast path at flag tests only */
 return se64_perf_on64()&&__atomic_load_n(&se64_perf_counters.timing,__ATOMIC_RELAXED);
}

/* ---- outermost-dispatch timing frames (pure bookkeeping, explicit state) ---- */
/* A frame is per-thread depth bookkeeping. Enter returns the token for the
 * matching leave: 0 = not timed (disabled), 1 = nested frame, any other value
 * is the outermost frame's clock reading (never 0 by construction). Leave
 * with a 0 token is a no-op, leave with the nested token 1 only unwinds, and
 * leave with the outermost token (2 or greater by construction, so it can
 * never collide with the NESTED sentinel) attributes (now - token) to the
 * target bucket and the dispatch_ns total. Unbalanced leaves change nothing. */
#define SE64_PERF_TOKEN_NESTED UINT64_C(1)
typedef struct{uint64_t depth;}Se64PerfFrame;
static inline uint64_t se64_perf_frame_enter64(Se64PerfFrame*f,int enabled,uint64_t now){
 if(!enabled)return 0;
 ++f->depth;
 if(f->depth!=1)return SE64_PERF_TOKEN_NESTED;
 if(now<SE64_PERF_TOKEN_NESTED+1)now=SE64_PERF_TOKEN_NESTED+1; /* frozen clock: token stays != NESTED, != 0 */
 return now;
}
static inline int64_t se64_perf_frame_leave64(Se64PerfFrame*f,uint64_t now,uint64_t token){
 if(!token||!f->depth)return -1;    /* untimed frame, or unbalanced leave */
 --f->depth;
 if(token==SE64_PERF_TOKEN_NESTED||f->depth)return -1;   /* nested frame time belongs to the outer frame */
 return now>token?(int64_t)(now-token):0;
}
static inline void se64_perf_time_add64(Se64PerfCounters*ct,uint64_t target,int64_t elapsed_ns){
 if(elapsed_ns<=0)return;
 __atomic_add_fetch(&ct->dispatch_ns,(uint64_t)elapsed_ns,__ATOMIC_RELAXED);
 if(target<SE64_PERF_IMPORT_MIN)return;
 unsigned i=(unsigned)((target>>4)&SE64_PERF_THUNK_MASK);
 for(unsigned k=0;k<SE64_PERF_THUNKS;++k){
  Se64PerfThunk*t=&ct->thunks[(i+k)&SE64_PERF_THUNK_MASK];
  uint64_t seen=__atomic_load_n(&t->target,__ATOMIC_RELAXED);
  if(seen==target){__atomic_add_fetch(&t->ns,(uint64_t)elapsed_ns,__ATOMIC_RELAXED);return;}
 }
}

/* One dispatch() entry. Import thunks (>= SE64_PERF_IMPORT_MIN) are also
 * attributed per target in an open-addressed table (slot = (target>>4)&mask,
 * linear probe, first-free CAS publish); a full table only drops attribution,
 * the dispatch total stays exact. */
/* The CAS expected-value object belongs only to enabled recording. GCC's
 * ASan otherwise reserves its fake-stack slot in every inlining caller even
 * when the early enable test returns. Keep the default gate stack-free. */
static __attribute__((noinline)) void se64_perf_dispatch_record64(uint64_t target){
 __atomic_add_fetch(&se64_perf_counters.dispatch,1,__ATOMIC_RELAXED);
 if(target<SE64_PERF_IMPORT_MIN)return;
 unsigned i=(unsigned)((target>>4)&SE64_PERF_THUNK_MASK);
 for(unsigned k=0;k<SE64_PERF_THUNKS;++k){
  Se64PerfThunk*t=&se64_perf_counters.thunks[(i+k)&SE64_PERF_THUNK_MASK];
  uint64_t seen=__atomic_load_n(&t->target,__ATOMIC_RELAXED);
  if(seen==target){__atomic_add_fetch(&t->calls,1,__ATOMIC_RELAXED);return;}
  if(!seen){
   uint64_t empty=0;
   if(__atomic_compare_exchange_n(&t->target,&empty,target,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED)){
    __atomic_store_n(&t->calls,1,__ATOMIC_RELAXED);return;}
  }
 }
 __atomic_add_fetch(&se64_perf_counters.dropped_thunks,1,__ATOMIC_RELAXED);
}
static inline void se64_perf_dispatch64(uint64_t target){
 if(!__builtin_expect(se64_perf_on64(),0))return;
 se64_perf_dispatch_record64(target);
}

/* Body-bundle resolver outcome: 1 = invoked body, 0 = target absent
 * (miss/JIT fallback); anything else is the existing explicit stop, uncounted. */
static inline void se64_perf_body64(int found){
 if(!__builtin_expect(se64_perf_on64(),0))return;
 if(found==1)__atomic_add_fetch(&se64_perf_counters.body_calls,1,__ATOMIC_RELAXED);
 else if(!found)__atomic_add_fetch(&se64_perf_counters.body_misses,1,__ATOMIC_RELAXED);
}

#if defined(__APPLE__)
/* Added (iOS): the app's touch overlay counts Presents for its FPS readout.
 * Weak, so every unit that includes this shares one pointer; the app finds it
 * with dlsym and sets it before the driver thread starts. */
void (*se64_ios_present_hook)(void) __attribute__((weak,visibility("default"))) = 0;
#endif
static inline void se64_perf_present64(void){
#if defined(__APPLE__)
 {void (*hook)(void)=__atomic_load_n(&se64_ios_present_hook,__ATOMIC_RELAXED);if(hook)hook();}
#endif
 if(!__builtin_expect(se64_perf_on64(),0))return;
 __atomic_add_fetch(&se64_perf_counters.presents,1,__ATOMIC_RELAXED);
}

static inline uint64_t se64_perf_now_ns64(void){struct timespec ts;if(clock_gettime(CLOCK_MONOTONIC,&ts))return 0;return (uint64_t)ts.tv_sec*1000000000u+(uint64_t)ts.tv_nsec;}

/* Driver dispatch() timing hooks (needs SE64_PERF_S and SE64_PERF_TIMING=1).
 * One _enter directly before dispatch_impl, one _end directly after it, with
 * the caller's per-thread Se64PerfFrame. Token rundown: 0 = timing off (the
 * default path costs exactly this one flag test + branch), NESTED = a nested
 * frame that only unwinds, otherwise the frame-start clock. Only the
 * outermost frame of each thread attributes (never double-counts); an
 * unbalanced leave leaves all counters untouched. */
static inline uint64_t se64_perf_dispatch_time_enter64(Se64PerfFrame*frame){
 if(!frame||!__builtin_expect(se64_perf_timing_on64(),0))return 0;
 __atomic_add_fetch(&se64_perf_counters.timing_entered,1,__ATOMIC_RELAXED);
 return se64_perf_frame_enter64(frame,1,se64_perf_now_ns64());
}
static inline void se64_perf_dispatch_time_end64(uint64_t target,Se64PerfFrame*frame,uint64_t token){
 if(!token||!frame)return;
 int64_t elapsed=se64_perf_frame_leave64(frame,se64_perf_now_ns64(),token);
 if(elapsed<0)return;
 __atomic_add_fetch(&se64_perf_counters.timing_left,1,__ATOMIC_RELAXED);
 se64_perf_time_add64(&se64_perf_counters,target,elapsed);
}

/* Pure env parser: seconds in 1..SE64_PERF_MAX_S, else 0 (off). */
static inline unsigned se64_perf_period64(const char*spec){
 if(!spec||!*spec)return 0;
 char*end=NULL;unsigned long value=strtoul(spec,&end,10);
 if(end==spec||*end||!value||value>SE64_PERF_MAX_S)return 0;
 return (unsigned)value;
}

/* Racy snapshot: no guest turn; the thread registry gate is borrowed exactly
 * like watchdog64.h while step counts are copied. serving is read relaxed
 * (it is updated under the execution queue mutex; a torn read is impossible
 * for uint64_t and a stale value only shifts one window's rate). */
static inline void se64_perf_collect64(const Se64Perf*p,Se64PerfSnap*s){
 memset(s,0,sizeof*s);
 s->dispatch=__atomic_load_n(&se64_perf_counters.dispatch,__ATOMIC_RELAXED);
 s->body_calls=__atomic_load_n(&se64_perf_counters.body_calls,__ATOMIC_RELAXED);
 s->direct_hits=__atomic_load_n(&se64_perf_counters.direct_hits,__ATOMIC_RELAXED);
 s->body_misses=__atomic_load_n(&se64_perf_counters.body_misses,__ATOMIC_RELAXED);
 s->presents=__atomic_load_n(&se64_perf_counters.presents,__ATOMIC_RELAXED);
 s->dropped_thunks=__atomic_load_n(&se64_perf_counters.dropped_thunks,__ATOMIC_RELAXED);
 s->dispatch_ns=__atomic_load_n(&se64_perf_counters.dispatch_ns,__ATOMIC_RELAXED);
 for(unsigned i=0;i<SE64_PERF_THUNKS;++i){
  uint64_t target=__atomic_load_n(&se64_perf_counters.thunks[i].target,__ATOMIC_RELAXED);
  if(!target)continue;
  s->thunks[s->n_thunks].target=target;
  s->thunks[s->n_thunks].calls=__atomic_load_n(&se64_perf_counters.thunks[i].calls,__ATOMIC_RELAXED);
  s->thunks[s->n_thunks].ns=__atomic_load_n(&se64_perf_counters.thunks[i].ns,__ATOMIC_RELAXED);
  ++s->n_thunks;
 }
 if(p->main_cpu){s->threads[s->n_threads].id=0;s->threads[s->n_threads].steps=p->main_cpu->steps;++s->n_threads;}
 if(p->threads){
  pthread_mutex_lock(&p->threads->native.gate);
  for(unsigned i=0;i<p->threads->native.count&&s->n_threads<SE64_PERF_THREADS;++i){
   if(p->threads->native.objects[i].finished)continue;
   s->threads[s->n_threads].id=p->threads->native.objects[i].id;
   s->threads[s->n_threads].steps=p->threads->slots[i].cpu.steps;
   ++s->n_threads;
  }
  pthread_mutex_unlock(&p->threads->native.gate);
 }
 s->serving=p->exec?__atomic_load_n(&p->exec->serving,__ATOMIC_RELAXED):0;
}

static inline int se64_perf_thunk_before64(const Se64PerfThunk*a,const Se64PerfThunk*b){
 if(a->calls!=b->calls)return a->calls>b->calls; /* delta desc */
 return a->target<b->target;                      /* tie: target asc */
}

/* One report: window deltas of the collected snapshot against the previous
 * one, printed as key=value lines. now_ns must be monotonic and not before
 * the previous report (the sampler passes CLOCK_MONOTONIC). */
static inline void se64_perf_report_at64(Se64Perf*p,FILE*out,uint64_t now_ns){
 Se64PerfSnap cur;se64_perf_collect64(p,&cur);
 uint64_t window_ns=now_ns-p->prev_ns;
 double dt=window_ns?((double)window_ns/1000000000.0):1.0;
 cur.seq=p->prev.seq+1;
 fprintf(out,"perf_snapshot seq=%" PRIu64 " dt_s=%.3f threads=%u thunks=%u dropped_thunks=%" PRIu64 "\n",
         cur.seq,dt,cur.n_threads,cur.n_thunks,cur.dropped_thunks-p->prev.dropped_thunks);
 for(unsigned i=0;i<cur.n_threads;++i){
  uint64_t before=0;int known=0;
  for(unsigned j=0;j<p->prev.n_threads;++j)if(p->prev.threads[j].id==cur.threads[i].id){before=p->prev.threads[j].steps;known=1;break;}
  uint64_t delta=known&&cur.threads[i].steps>=before?cur.threads[i].steps-before:0;
  fprintf(out,"perf_thread id=%" PRIu64 " known=%d steps_delta=%" PRIu64 " ips=%.0f\n",
          cur.threads[i].id,known,delta,(double)delta/dt);
 }
 fprintf(out,"perf_dispatch calls=%" PRIu64 " per_s=%.0f total=%" PRIu64 "\n",
         cur.dispatch-p->prev.dispatch,(double)(cur.dispatch-p->prev.dispatch)/dt,cur.dispatch);
 fprintf(out,"perf_body_bundle calls=%" PRIu64 " misses=%" PRIu64 " misses_per_s=%.3f\n",
         cur.body_calls-p->prev.body_calls,cur.body_misses-p->prev.body_misses,
         (double)(cur.body_misses-p->prev.body_misses)/dt);
 /* opt-in direct bundle transfer (SE64_DIRECT_CALLS): direct hits plus the
  * bind rate over bundle-route-equivalent transfers. Unbuilt drivers keep the
  * line absent only when direct calls never ran (both counters stay 0). */
 if(cur.direct_hits||p->prev.direct_hits)
  fprintf(out,"perf_direct hits=%" PRIu64 " total=%" PRIu64 " bind_rate=%.3f\n",
          cur.direct_hits-p->prev.direct_hits,cur.direct_hits,
          cur.body_calls?((double)cur.direct_hits/(double)cur.body_calls):0.0);
 /* top SE64_PERF_TOP import thunks by window delta */
 Se64PerfThunk ranked[SE64_PERF_THUNKS];unsigned n=0;
 for(unsigned i=0;i<cur.n_thunks;++i){
  uint64_t before=0;
  for(unsigned j=0;j<p->prev.n_thunks;++j)if(p->prev.thunks[j].target==cur.thunks[i].target){before=p->prev.thunks[j].calls;break;}
  if(cur.thunks[i].calls<=before)continue;
  ranked[n].target=cur.thunks[i].target;ranked[n].calls=cur.thunks[i].calls-before;++n;
 }
 for(unsigned rank=0;rank<SE64_PERF_TOP&&rank<n;++rank){
  unsigned best=rank;
  for(unsigned i=rank+1;i<n;++i)if(se64_perf_thunk_before64(&ranked[i],&ranked[best]))best=i;
  Se64PerfThunk top=ranked[rank];ranked[rank]=ranked[best];ranked[best]=top;
  fprintf(out,"perf_import_thunk rank=%u target=0x%" PRIx64 " calls=%" PRIu64 " per_s=%.0f\n",
          rank+1u,ranked[rank].target,ranked[rank].calls,(double)ranked[rank].calls/dt);
 }
 fprintf(out,"perf_turn_handoffs count=%" PRIu64 " per_s=%.0f\n",
         cur.serving-p->prev.serving,(double)(cur.serving-p->prev.serving)/dt);
 fprintf(out,"perf_presents count=%" PRIu64 " per_s=%.0f\n",
         cur.presents-p->prev.presents,(double)(cur.presents-p->prev.presents)/dt);
 /* opt-in native dispatch wall time (SE64_PERF_TIMING=1): what the guest
  * thread spends inside import dispatch per window, and which imports own
  * it. OFF keeps the report byte-identical to the previous format. */
 if(p->timing){
  uint64_t native=cur.dispatch_ns-p->prev.dispatch_ns;
  fprintf(out,"perf_native_dispatch ns=%" PRIu64 " ms=%.3f share=%.3f\n",
          native,(double)native/1000000.0,window_ns?((double)native/(double)window_ns):0.0);
  Se64PerfThunk by_ns[SE64_PERF_THUNKS];unsigned m=0;
  for(unsigned i=0;i<cur.n_thunks;++i){
   uint64_t before=0;
   for(unsigned j=0;j<p->prev.n_thunks;++j)if(p->prev.thunks[j].target==cur.thunks[i].target){before=p->prev.thunks[j].ns;break;}
   if(cur.thunks[i].ns<=before)continue;
   by_ns[m].target=cur.thunks[i].target;
   by_ns[m].ns=cur.thunks[i].ns-before;
   by_ns[m].calls=cur.thunks[i].calls;
   ++m;
  }
  for(unsigned rank=0;rank<SE64_PERF_TOP&&rank<m;++rank){
   unsigned best=rank;
   for(unsigned i=rank+1;i<m;++i)if(by_ns[i].ns>by_ns[best].ns)best=i;
   Se64PerfThunk top=by_ns[rank];by_ns[rank]=by_ns[best];by_ns[best]=top;
  }
  for(unsigned rank=0;rank<SE64_PERF_TOP&&rank<m;++rank)
   fprintf(out,"perf_import_time rank=%u target=0x%" PRIx64 " ns=%" PRIu64 " ms=%.3f share=%.4f calls=%" PRIu64 "\n",
           rank+1u,by_ns[rank].target,by_ns[rank].ns,(double)by_ns[rank].ns/1000000.0,
           native?((double)by_ns[rank].ns/(double)native):0.0,by_ns[rank].calls);
 }
 p->prev=cur;p->prev_ns=now_ns;
 fflush(out);
}

/* Late/live arming (livectl64.h; also the body of se64_perf_start64): starts
 * the detached sampler when it is not running yet, or changes the report
 * period of the running one. Returns 1 when the sampler runs afterwards,
 * 0 when refused (period 0 or out of range, or a LATE start without the
 * cpu/registry pointers — a running sampler keeps its boot pointers). Boot
 * start and the livectl poller's creation happen in one thread, so the
 * started flag needs no lock. */
static inline int se64_perf_apply_period64(const SeCpu*main_cpu,SeGuestThreads*threads,SeExecution*exec,unsigned period){
 if(!period||period>SE64_PERF_MAX_S)return 0;
 if(__atomic_load_n(&se64_perf_started64,__ATOMIC_ACQUIRE)){
  __atomic_store_n(&se64_perf_period_live64,period,__ATOMIC_RELEASE);
  return 1;
 }
 if(!main_cpu&&!threads)return 0;
 se64_perf_ctx.main_cpu=main_cpu;se64_perf_ctx.threads=threads;se64_perf_ctx.exec=exec;
 se64_perf_ctx.period=period;se64_perf_ctx.prev_ns=se64_perf_now_ns64();
 memset(&se64_perf_ctx.prev,0,sizeof se64_perf_ctx.prev);
 se64_perf_enable64();
 {extern void(*se64_direct_lane_publish64)(void)__attribute__((weak,visibility("default")));
  if(&se64_direct_lane_publish64&&se64_direct_lane_publish64)se64_direct_lane_publish64();}
 pthread_t th;
 if(pthread_create(&th,NULL,se64_perf_thread64,&se64_perf_ctx)){se64_perf_counters.enabled=0;return 0;}
 pthread_detach(th);
 __atomic_store_n(&se64_perf_started64,1,__ATOMIC_RELEASE);
 __atomic_store_n(&se64_perf_period_live64,period,__ATOMIC_RELEASE);
 return 1;
}

/* Sampler thread body (period seconds between reports). */
static void*se64_perf_thread64(void*arg){
 Se64Perf*p=arg;
 for(;;){
  unsigned live=(unsigned)__atomic_load_n(&se64_perf_period_live64,__ATOMIC_ACQUIRE);
  sleep(live?live:p->period);
  se64_perf_report_at64(p,stderr,se64_perf_now_ns64());
  se64_log_tick64(); /* SE64_QUIET_LOG=1: perf_report must surface within ~1 s (drvlog64.h); no-op when not quiet */
 }
 return NULL;
}

/* Opt-in entry point (driver main-continuation phase, beside the watchdog):
 * parses SE64_PERF_S, arms the counters and starts the detached sampler.
 * Returns 0 when disabled (counters stay cold), 1 when running. */
static inline int se64_perf_start64(const SeCpu*main_cpu,SeGuestThreads*threads,SeExecution*exec){
 unsigned period=se64_perf_period64(getenv("SE64_PERF_S"));
 if(!period)return 0;
 const char*timing=getenv("SE64_PERF_TIMING");      /* exactly "1" arms the ns measurement */
 se64_perf_ctx.timing=timing&&timing[0]=='1'&&!timing[1];
 if(se64_perf_ctx.timing)__atomic_store_n(&se64_perf_counters.timing,1,__ATOMIC_RELAXED);
 return se64_perf_apply_period64(main_cpu,threads,exec,period);
}
#endif
