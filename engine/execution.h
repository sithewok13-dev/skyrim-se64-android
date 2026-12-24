/* Cooperative serialized guest execution, independently implemented.
 * Every guest CPU and provider touching published guest bytes MUST hold a
 * turn. Native waits release that turn, using scratch state with no mapped
 * guest pointers, and reacquire it before changing guest bytes/registers.
 * This permits plain loads/stores within a turn without C data races. It is
 * not concurrent x86 TSO or a complete provider adapter. Admission is FIFO
 * by default; SE64_TURN_PRIORITY opts into Windows-level priority, equal-level
 * FIFO, wake boosts and a four-second starvation promotion.
 */
#ifndef SE64_EXECUTION_H
#define SE64_EXECUTION_H
#include <errno.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include "lane_stats64.h"
#include "livectl_switch64.h"
#include <limits.h>
#include <sched.h>
#include <stdio.h>
#include "threads.h"
#include "heap64.h"
#include "time_scale64.h"
/* Turn gate: a plain pthread mutex ("gate", held while the turn is held - root's
 * child driver still uses pthread_mutex_timedlock on it for its end-of-run
 * quiesce) in front of which sits an explicit FIFO ticket queue. A plain glibc
 * mutex wakes one waiter on unlock and lets a spinning thread barge in front of
 * the just-woken one (and PI mutexes proved fragile here: a same-thread relock
 * parks forever in FUTEX_LOCK_PI and handoff leftovers abort glibc with
 * FUTEX_OWNER_DIED), so admission is serialized by ticket instead: every waiter
 * is served in arrival order, a yielder's immediate re-enter takes a fresh
 * ticket at the BACK of the queue, and no timing can starve anyone. */
#include "execution_state64.h"
#include "jobwake64.h" /* R21 jobwake1: opt-in se64.jobwake spin + diag (driver side only) */
#include "nt_turnfree_ctx64.h"     /* parallel-aware guards (phase 5.2, par2) */
#include "nt_turnfree_block64.h"   /* turn-free blocking protocol (phase 5.2, par3 step 2) */
#include "jobpath64.h"            /* R21 jobpath: jpwait/jpsem (also pulled in by semaphore.h) */
#include "contention64.h"
#include "native_sched64.h"
#include "core_plan64.h"
#include "livectl_switch64.h"
/* quiescent-v1 is an experimental provider/guest exclusion protocol, additional
 * to the existing selected-thread / bil-v1 controls. Pure guest lanes overlap;
 * ANY serialized turn drains all lanes before touching guest/provider storage.
 * No runtime.h/SeCpu change: the distinct safepoint callback intentionally
 * defeats the legacy inline/block parallel fast paths, including in DSOs. */
struct SeExecution{pthread_mutex_t gate;pthread_mutex_t queue;pthread_cond_t served;uint64_t next_ticket,serving;pthread_t owner;unsigned waiters;uint64_t generation;SeExecutionTurn*queued;int reserved;int quantum_deferred;SeExecutionTurn*prefix_turn;
 int epoch_enabled;pthread_mutex_t epoch_gate;pthread_cond_t epoch_changed;unsigned epoch_readers,epoch_writer;
 int spinwait_enabled;int parallel_all_requested,parallel_all_routes;
 /* Native-only state, deliberately outside runtime.h and SeExecutionTurn.
  * The embedding identifies main with the existing strict-prefix API. */
 int main_policy;unsigned main_streak;SeExecutionTurn*frame_turn;
 /* main-first (SE64_TURN_POLICY=main-first): the frame thread is the only
  * latency-critical guest CPU. frame_waiting is published while it sits in the
  * admission queue (i.e. it is runnable and wants the turn), and a non-frame
  * CPU then runs a SHORT slice instead of the full quantum, so the frame
  * thread gets the turn back quickly even when background CPUs poll. Both
  * values are pure scheduling budgets: no guest register/memory/flags/import
  * result/thread eligibility changes. */
 uint64_t worker_quantum,mainwait_quantum;int frame_waiting;
 /* yield-to-preempted (SE64_TURN_PREEMPT_FIRST=1): a CPU that gave the turn
  * away VOLUNTARILY (Sleep(0), SwitchToThread, PAUSE handoff) takes a fresh
  * ticket at the back of the admission queue (unchanged); a CPU that lost the
  * turn INVOLUNTARILY (full-quantum expiry at a safepoint) is admitted again
  * before every voluntary yielder, so a preempted lock holder never sits
  * behind a herd of spinners taking one Sleep(0) round-trip each. Bounded:
  * at most three consecutive front admissions precede the oldest ordinary
  * ticket, so this is an admission-order policy, never a starvation policy.
  * Pure native scheduling state: no guest register/memory/flag effect. */
 int preempt_first;uint64_t next_front_serial;unsigned front_streak;
 /* livectl64.h opt-in live override of the env-static SE64_TURN_QUANTUM
  * (0 = none). Host-only scheduling state, deliberately outside runtime.h.
  * Read by the turn holder WITHOUT the queue mutex, so reads/writes are
  * plain atomics; the applier stores under p->queue (turn boundary). */
 uint64_t quantum_override;
 /* R21 se64-glm-handoff1 (opt-in, se64.nt '2w' through nt_driver64.h; default 0 = the
  * historical broadcast protocol, byte-identical): waiter_mode 1 = a leaving holder wakes
  * EXACTLY the next ticket holder (per-turn wait_cond, se_turn_wake_next64) instead of
  * broadcasting `served` at every waiter, and a waiter spins a bounded adaptive budget
  * (waiter_spin_ns, pause/yield hint only) on handoff_hint before its first park. FIFO
  * admission, the ticket/reserved protocol, waiters accounting and the generation
  * semantics are unchanged; handoff_hint is a pure wake hint, never an admission decision.
  * served_watchers counts non-queued threads blocked on `served` waiting for a generation
  * change (se_execution_handoff, time_query_yield64.h): in waiter_mode 1 only they still
  * need the admission broadcast. */
 int waiter_mode;uint64_t waiter_spin_ns;unsigned served_watchers;unsigned private_waiters;SeExecutionTurn*handoff_hint;
 uint64_t available_ns,policy_begin_ns;uint64_t policy_segment;};
#define SE64_TURN_HANDOFF_V1 1
/* ---- R21 se64-glm-handoff1 (se64.nt '2w'): wake every waiter that may now be eligible ---
 * replacement for a bare `served` broadcast at the re-evaluation sites (priority change,
 * checkpoint, live update). In the default waiter_mode 0 this IS the bare broadcast, so the
 * default path stays byte-identical; in waiter_mode 1 each parked waiter is signalled on its
 * own condition variable (see the full policy note below) plus one broadcast for the
 * non-queued generation watchers and for waiters that parked before a mode flip. */
static inline void se_turn_wake_all64(SeExecution*p){
 if(!p->waiter_mode&&!p->private_waiters){pthread_cond_broadcast(&p->served);return;} /* pure default: the historical broadcast */
 for(SeExecutionTurn*t=p->queued;t;t=t->queue_next)if(t->wait_private)pthread_cond_signal(&t->wait_cond);
 pthread_cond_broadcast(&p->served);
}
static inline int se_execution_setup(SeExecution*p){
 p->prefix_turn=NULL;p->quantum_deferred=0;p->owner=(pthread_t)0;p->waiters=0;p->generation=0;p->next_ticket=0;p->serving=0;p->queued=NULL;p->reserved=0;
 const char*policy=getenv("SE64_TURN_POLICY");
 if(policy&&strcmp(policy,"fifo")&&strcmp(policy,"main-v1")&&strcmp(policy,"main-v1-ab")&&strcmp(policy,"main-first"))return EINVAL;
 p->main_policy=!policy||!strcmp(policy,"fifo")?0:(!strcmp(policy,"main-v1-ab")?2:(!strcmp(policy,"main-first")?3:1));p->main_streak=0;p->frame_turn=NULL;p->available_ns=0;p->policy_begin_ns=0;p->policy_segment=UINT64_MAX;
 p->frame_waiting=0;p->worker_quantum=32768;p->mainwait_quantum=4096;p->quantum_override=0;
 p->preempt_first=0;p->next_front_serial=0;p->front_streak=0;
 p->waiter_mode=0;p->waiter_spin_ns=0;p->served_watchers=0;p->private_waiters=0;p->handoff_hint=NULL;
 {const char*preempt=getenv("SE64_TURN_PREEMPT_FIRST");p->preempt_first=preempt&&!strcmp(preempt,"1");}
 /* Slice budgets are only read for main-first; malformed or out-of-range
  * values keep the documented defaults (never a zero/absurd quantum). */
 if(p->main_policy==3){
  const char*w=getenv("SE64_TURN_WORKER_QUANTUM"),*m=getenv("SE64_TURN_MAINWAIT_QUANTUM");
  unsigned long long v=w?strtoull(w,NULL,10):0;if(v>=1024&&v<=(1ull<<30))p->worker_quantum=v;
  v=m?strtoull(m,NULL,10):0;if(v>=1024&&v<=(1ull<<30))p->mainwait_quantum=v;
  if(p->mainwait_quantum>p->worker_quantum)p->mainwait_quantum=p->worker_quantum;
 }
 const char*spinwait=getenv("SE64_SPINWAIT_YIELD");p->spinwait_enabled=spinwait&&!strcmp(spinwait,"pause-v1");
 p->epoch_readers=0;p->epoch_writer=0;const char*epoch=getenv("SE64_PARALLEL_EPOCH");p->epoch_enabled=epoch&&(!strcmp(epoch,"quiescent-v1")||!strcmp(epoch,"quiescent-v2"));
 const char*lanes=getenv("SE64_PARALLEL_THREADS"),*imports=getenv("SE64_PARALLEL_IMPORTS");
 p->parallel_all_requested=epoch&&!strcmp(epoch,"quiescent-v2")&&lanes&&!strcmp(lanes,"all-v2")&&imports&&!strcmp(imports,"bil-v2");
 p->parallel_all_routes=0; /* explicit embedding capability, never inferred from env */

 int rc=pthread_mutex_init(&p->gate,NULL);
 if(!rc)rc=pthread_mutex_init(&p->queue,NULL);
 if(!rc)rc=pthread_cond_init(&p->served,NULL);
 if(rc){pthread_mutex_destroy(&p->gate);pthread_mutex_destroy(&p->queue);pthread_cond_destroy(&p->served);}
 if(!rc&&p->epoch_enabled){rc=pthread_mutex_init(&p->epoch_gate,NULL);if(!rc){rc=pthread_cond_init(&p->epoch_changed,NULL);if(rc)pthread_mutex_destroy(&p->epoch_gate);}if(rc){pthread_cond_destroy(&p->served);pthread_mutex_destroy(&p->queue);pthread_mutex_destroy(&p->gate);}}
 return rc;
}
static inline int se_execution_destroy(SeExecution*p){
 /* Owner-phase only: every native CPU joined and every lane/turn released. */
 if(p->epoch_enabled){if(p->epoch_readers||p->epoch_writer)return EBUSY;int er=pthread_cond_destroy(&p->epoch_changed);if(!er)er=pthread_mutex_destroy(&p->epoch_gate);if(er)return er;}
 int rc=pthread_cond_destroy(&p->served);
 if(!rc)rc=pthread_mutex_destroy(&p->queue);
 if(!rc)rc=pthread_mutex_destroy(&p->gate);
 return rc;
}
static inline void se_execution_epoch_pause64(SeExecutionTurn*t){
 SeExecution*p=t->process;if(!p->epoch_enabled||!t->epoch_active)return;
 pthread_mutex_lock(&p->epoch_gate);--p->epoch_readers;t->epoch_active=0;pthread_cond_broadcast(&p->epoch_changed);pthread_mutex_unlock(&p->epoch_gate);
}
static inline void se_execution_epoch_resume64(SeExecutionTurn*t){
 SeExecution*p=t->process;if(!p->epoch_enabled||!t->parallel||t->held||t->import_depth||t->epoch_active)return;
 pthread_mutex_lock(&p->epoch_gate);while(__atomic_load_n(&p->epoch_writer,__ATOMIC_ACQUIRE))pthread_cond_wait(&p->epoch_changed,&p->epoch_gate);
 ++p->epoch_readers;t->epoch_active=1;
 /* The epoch pins every descriptor until the next instruction safepoint.
  * Refresh only AFTER admission: a provider may publish while we wait. */
 if(p->parallel_all_routes&&t->epoch_cpu&&t->space){SeCpu*c=t->epoch_cpu;if(c->region_gate||c->region_count_shared||c->regions!=t->space->regions)se_mem_epoch_bump_cause64(SE_EPOCH_CAUSE_BIND);c->regions=t->space->regions;c->region_count=t->space->count;c->region_gate=NULL;c->region_count_shared=NULL;}
 pthread_mutex_unlock(&p->epoch_gate);
}
/* Called only by the sole native turn holder. Announce before waiting so new
 * guest lanes cannot barge ahead; existing lanes park at se_step boundaries. */
static inline void se_execution_epoch_exclusive64(SeExecution*p){
 if(!p->epoch_enabled)return;pthread_mutex_lock(&p->epoch_gate);__atomic_store_n(&p->epoch_writer,1,__ATOMIC_RELEASE);
 if(se_lane_stats_enabled64())se_lane_stats_writer_begin64();
 while(p->epoch_readers)pthread_cond_wait(&p->epoch_changed,&p->epoch_gate);pthread_mutex_unlock(&p->epoch_gate);
}
static inline void se_execution_epoch_release64(SeExecution*p){
 if(!p->epoch_enabled)return;pthread_mutex_lock(&p->epoch_gate);if(se_lane_stats_enabled64())se_lane_stats_writer_end64();__atomic_store_n(&p->epoch_writer,0,__ATOMIC_RELEASE);pthread_cond_broadcast(&p->epoch_changed);pthread_mutex_unlock(&p->epoch_gate);
}
/* Custom identity is essential: runtime.h's old callback identity permits
 * unconditional parallel fast paths. Never alias this to that old callback. */
static inline int se_execution_epoch_safepoint64(SeCpu*c){
 SeExecutionTurn*t=c->execution_context;if(!t||!t->process)return SE_TARGET;
 if(t->held)return SE_OK; /* guest callback within an exclusive import */
 if(!t->parallel||!t->epoch_active)return SE_TARGET;
 if(__atomic_load_n(&t->process->epoch_writer,__ATOMIC_ACQUIRE)){se_execution_epoch_pause64(t);se_execution_epoch_resume64(t);}
 return SE_OK;
}
/* Windows thread priorities use -15..15; larger values run first. A wake from
 * a blocking synchronization wait receives a temporary +2 boost. Queue age
 * is checked at dispatch: after four seconds, the oldest waiter is promoted
 * above every ordinary priority, the balance-set-manager starvation guard. */
enum{SE_TURN_PRIORITY_MIN=-15,SE_TURN_PRIORITY_MAX=15,SE_TURN_WAKE_BOOST=2};
#define SE_TURN_STARVATION_NS UINT64_C(4000000000)
static inline int se_execution_priority_enabled(void){static int enabled=-1;int value=__atomic_load_n(&enabled,__ATOMIC_ACQUIRE);if(value<0){const char*v=getenv("SE64_TURN_PRIORITY");int parsed=v&&v[0]=='1'&&v[1]=='\0';int expected=-1;__atomic_compare_exchange_n(&enabled,&expected,parsed,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);value=__atomic_load_n(&enabled,__ATOMIC_ACQUIRE);}return value;}
static inline void se_execution_boost_next(SeExecutionTurn*t){if(t&&se_execution_priority_enabled())t->boost=SE_TURN_WAKE_BOOST;}
static inline int se_execution_set_priority(SeExecutionTurn*t,int priority){
 if(!t||priority<SE_TURN_PRIORITY_MIN||priority>SE_TURN_PRIORITY_MAX)return EINVAL;
 if(t->process){pthread_mutex_lock(&t->process->queue);t->priority=priority;se_turn_wake_all64(t->process);pthread_mutex_unlock(&t->process->queue);}else t->priority=priority;
 return 0;
}
static inline int se_execution_priority_before(const SeExecutionTurn*a,const SeExecutionTurn*b,uint64_t now){
 if(!se_execution_priority_enabled())return a->ticket<b->ticket;
 int as=(a->queued_ns&&now-a->queued_ns>=SE_TURN_STARVATION_NS),bs=(b->queued_ns&&now-b->queued_ns>=SE_TURN_STARVATION_NS);
 if(as!=bs)return as>bs;
 if(as)return a->queued_ns<b->queued_ns||(a->queued_ns==b->queued_ns&&a->ticket<b->ticket);
 int ap=a->priority+a->boost,bp=b->priority+b->boost;
 return ap!=bp?ap>bp:a->ticket<b->ticket;
}
/* The explicit diagnostic profile alternates FIFO/main-v1 in 180-second
 * monotonic windows AFTER the accepted prefix. It never changes guest time.
 * Static main-v1 has no clock division on its normal path. */
/* Live control consult (livectl64.h): the env decision stands until a live
 * control apply overrides the admission preference under the queue mutex. */
static inline int se_execution_preempt_first_on64(const SeExecution*p){return p&&se64_livectl_switch_read64(&se64_livectl_preempt_first64,p->preempt_first);}

static inline int se_execution_main_policy64(const SeExecution*p,uint64_t now){
 int policy=__atomic_load_n(&p->main_policy,__ATOMIC_RELAXED); /* livectl64.h apply is outside the turn */
 return policy==1||policy==3||(policy==2&&p->policy_begin_ns&&now>=p->policy_begin_ns&&((now-p->policy_begin_ns)/UINT64_C(180000000000)&1));
}
static inline SeExecutionTurn*se_execution_best_waiter(SeExecution*p,uint64_t now){
 int live_policy=__atomic_load_n(&p->main_policy,__ATOMIC_RELAXED);
 if(live_policy==2&&!p->prefix_turn&&p->policy_begin_ns){
  uint64_t segment=(now-p->policy_begin_ns)/UINT64_C(180000000000);
  if(segment!=p->policy_segment){p->policy_segment=segment;fprintf(stderr,"turn_policy_window now_ns=%llu segment=%llu active=%s\n",(unsigned long long)now,(unsigned long long)segment,segment&1?"main-v1":"fifo");}
 }
 /* yield-to-preempted: after an involuntary preemption a CPU waits with a
  * front_serial marker (assigned in enter only when the quantum expired);
  * serve it before every ordinary waiter up to the streak bound. The streak
  * itself is updated only at admission (se_execution_enter). The strict
  * prefix/fixture restriction always wins over this policy. */
 if(se_execution_preempt_first_on64(p)&&!p->prefix_turn){
  SeExecutionTurn*front=NULL;
  for(SeExecutionTurn*t=p->queued;t;t=t->queue_next)
   if(t->front_serial&&(!front||t->front_serial<front->front_serial))front=t;
  if(front){
   if(p->front_streak<3)return front;
   /* streak exhausted this window: fall through to the ordinary selection,
    * which still admits the front CPU through its fresh FIFO ticket. */
  }
 }
 if(live_policy&&!p->prefix_turn){
  SeExecutionTurn*oldest=NULL,*main=NULL;
  for(SeExecutionTurn*t=p->queued;t;t=t->queue_next){
   if(!oldest||t->ticket<oldest->ticket)oldest=t;
   if(t==p->frame_turn)main=t;
  }
  /* At most three overtakes before serving the globally oldest ticket.
   * A continuously queued CPU with N predecessors is admitted within
   * 4*(N+1) dispatches, regardless of new arrivals or Windows priorities.
   * This is an admission bound, not a wall-time/preemption guarantee. */
  return se_execution_main_policy64(p,now)&&main&&p->main_streak<3?main:oldest;
 }
 SeExecutionTurn*best=NULL;for(SeExecutionTurn*t=p->queued;t;t=t->queue_next)if((!p->prefix_turn||p->prefix_turn==t)&&(!best||se_execution_priority_before(t,best,now)))best=t;return best;
}
/* A declared main-first oracle must also control admission during native
 * waits, not just instruction quanta. Install before publishing children.
 * Ineligible native threads stay queued without initializing a guest CPU or
 * touching shared guest bytes. FIFO/priority order resumes at the checkpoint.
 * This is a fixture scheduling profile, not a restriction on Windows Sleep. */
static inline int se_execution_prefix_main64(SeExecution*p,SeExecutionTurn*t){
 if(!p||!t||t->process!=p||t->held)return EINVAL;
 int rc=pthread_mutex_lock(&p->queue);if(rc)return rc;
 if(p->owner!=(pthread_t)0||p->queued||p->reserved||p->prefix_turn)rc=EBUSY;
 else{p->prefix_turn=t;p->quantum_deferred=1;p->frame_turn=t;}
 pthread_mutex_unlock(&p->queue);return rc;
}
static inline void se_execution_unqueue(SeExecution*p,SeExecutionTurn*t){
 SeExecutionTurn**link=&p->queued;while(*link&&*link!=t)link=&(*link)->queue_next;if(*link)*link=t->queue_next;t->queue_next=NULL;t->queued_ns=0;
}
/* Opt-in SE64_TURN_PROFILE=1: per-host-thread held/wait time, printed every 30 s. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
/* R21 ntdiag (se64-glm-ntdiag1): WHAT holds the turn, per guest thread, in parallel NT mode.
 * Two hooks below bracket the one real hold boundary pair of the process (se_execution_enter
 * success / se_execution_leave held); one relaxed load each when the switch file is absent. */
#include "nt_diag64.h"
static inline uint64_t se_turn_now_ns(void){struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);return (uint64_t)ts.tv_sec*1000000000u+(uint64_t)ts.tv_nsec;}
static inline int se_turn_profile_on(void){static int on=-1;int value=__atomic_load_n(&on,__ATOMIC_ACQUIRE);if(value<0){const char*v=getenv("SE64_TURN_PROFILE");int parsed=v&&(v[0]=='1'||v[0]=='2');int expected=-1;__atomic_compare_exchange_n(&on,&expected,parsed,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);value=__atomic_load_n(&on,__ATOMIC_ACQUIRE);}return value;}
typedef struct{long tid;uint64_t held,wait,entries;
 uint64_t held_for_main,wait_max,handoff,handoff_max,hold_max,wake,wake_max,wake_entries;int is_main;}SeTurnProfileRow;
static SeTurnProfileRow se_turn_rows[64];static uint64_t se_turn_last_print;static __thread uint64_t se_turn_since,se_turn_wait_start,se_turn_native_wake_ns;
/* Rows are never moved or retired. Resolve the calling host thread once,
 * rather than issuing gettid twice for every profiled guest turn. A child of
 * fork has a new tid but inherits TLS: invalidate only its cached pointer,
 * preserving the old table/lookup behaviour. If atfork registration fails,
 * retain the uncached path. Callers still hold the execution gate. */
static __thread SeTurnProfileRow*se_turn_cached_row;
static pthread_once_t se_turn_row_once=PTHREAD_ONCE_INIT;
static int se_turn_row_cache_ready;
static void se_turn_row_after_fork(void){se_turn_cached_row=NULL;}
static void se_turn_row_cache_init(void){se_turn_row_cache_ready=pthread_atfork(NULL,NULL,se_turn_row_after_fork)==0;}
static inline SeTurnProfileRow*se_turn_row(void){
 if(se_turn_cached_row)return se_turn_cached_row;
 pthread_once(&se_turn_row_once,se_turn_row_cache_init);
 long tid=(long)SE64_OS_GETTID();
 for(unsigned i=0;i<64;++i){SeTurnProfileRow*r=&se_turn_rows[i];
  if(r->tid==tid||!r->tid){r->tid=tid;if(se_turn_row_cache_ready)se_turn_cached_row=r;return r;}}
 return NULL;
}
static inline void se_turn_profile_release(SeExecutionTurn*t){/* called while still holding the gate */
 uint64_t now=se_turn_now_ns();SeTurnProfileRow*r=se_turn_row();if(r&&se_turn_since){
  uint64_t held=now-se_turn_since;r->held+=held;if(held>r->hold_max)r->hold_max=held;
  SeExecution*p=t->process;pthread_mutex_lock(&p->queue);
  uint64_t queued=p->frame_turn?p->frame_turn->queued_ns:0;
  if(queued&&t!=p->frame_turn){uint64_t begin=queued>se_turn_since?queued:se_turn_since;if(now>begin)r->held_for_main+=now-begin;}
  pthread_mutex_unlock(&p->queue);
 }
 if(!se_turn_last_print)se_turn_last_print=now;
 if(now-se_turn_last_print>30000000000ull){se_turn_last_print=now;fprintf(stderr,"turn_profile");for(unsigned i=0;i<64&&se_turn_rows[i].tid;++i)fprintf(stderr," tid%ld=held%llums/wait%llums/n%llu",se_turn_rows[i].tid,(unsigned long long)(se_turn_rows[i].held/1000000u),(unsigned long long)(se_turn_rows[i].wait/1000000u),(unsigned long long)se_turn_rows[i].entries);fprintf(stderr,"\n");
  for(unsigned i=0;i<64&&se_turn_rows[i].tid;++i){SeTurnProfileRow*v=&se_turn_rows[i];fprintf(stderr,"turn_latency tid=%ld main=%d policy=%s held_for_main_ns=%llu queue_max_ns=%llu handoff_ns=%llu handoff_max_ns=%llu hold_max_ns=%llu entries=%llu wake_ns=%llu wake_max_ns=%llu wake_entries=%llu\n",v->tid,v->is_main,se_execution_main_policy64(t->process,now)?"main-v1":"fifo",(unsigned long long)v->held_for_main,(unsigned long long)v->wait_max,(unsigned long long)v->handoff,(unsigned long long)v->handoff_max,(unsigned long long)v->hold_max,(unsigned long long)v->entries,(unsigned long long)v->wake,(unsigned long long)v->wake_max,(unsigned long long)v->wake_entries);}
 }}
/* SE64_TURN_PROFILE=2 additionally samples EVERY guest thread (every host thread that
 * ever took a turn) every 2 ms. One sample = wall ms, native PC, tid, and whether that
 * thread HELD the turn at sample time. The held flag is per-thread and read only by the
 * thread itself inside its own handler, so it is race-free; it is cleared on leave, so a
 * thread that released the turn and parked in a wait no longer produces fake holder
 * samples (the old single-holder sampler kept sampling the last holder forever and
 * blamed clock_nanosleep on it). Symbolization is OFFLINE: the handler only appends to a
 * per-thread single-producer ring, and the sampler thread resolves module+offset via
 * dladdr (never inside the handler) and flushes aggregates every 10 s:
 *   prof_mod id=<n> base=0x<hex> path=<path>          (once per loaded module)
 *   prof_agg end_ms=<ms> tid=<tid> held=<0|1> mod=<id> off=0x<hex> n=<count>
 *   prof_lost tid=<tid> n=<count>                      (per-thread ring overflow)
 * body_loader64.h additionally prints prof_body fd=<fd> target=0x<hex> so samples in
 * body DSO modules (dlopen path /proc/self/fd/<fd>) map to se_f_<guest target>.
 * Diagnostics only; x86_64 HOST. See prof_symbolize.py. */
#if defined(__x86_64__)
#include <signal.h>
#include <ucontext.h>
#include <dlfcn.h>
#include <pthread.h>
#include <string.h>
#define SE_PROF_SLOTS 192
#define SE_PROF_LOCAL 1024 /* samples buffered per guest thread */
#define SE_PROF_MODS 1024
#define SE_PROF_KEYS (1<<18)
typedef struct{const char*dli_fname;void*dli_fbase;const char*dli_sname;void*dli_saddr;}SeDlInfo;typedef int(*SeDladdr)(const void*,SeDlInfo*);
typedef struct{const char*path;uint64_t base;unsigned id;}SeProfMod;
typedef struct{long tid;uint64_t head __attribute__((aligned(64)));uint64_t tail;
 uint64_t lost;uint64_t ring[SE_PROF_LOCAL*4];}SeProfSlot;
static SeProfSlot se_prof_slots[SE_PROF_SLOTS];
static __thread SeProfSlot*se_prof_mine;
static __thread int se_prof_held;
static SeProfMod se_prof_mods[SE_PROF_MODS];static unsigned se_prof_mod_count;
typedef struct{uint64_t off,count;long tid;unsigned mod,held;}SeProfKey;
static SeProfKey se_prof_keys[SE_PROF_KEYS];static uint64_t se_prof_key_samples;
static void se_prof_signal(int sig,siginfo_t*si,void*ctx){
 (void)sig;(void)si;
 SeProfSlot*s=se_prof_mine;if(!s)return; /* guest threads only; the sampler itself is not registered */
 ucontext_t*u=ctx;struct timespec ts;
 uint64_t now=(uint64_t)clock_gettime(CLOCK_MONOTONIC,&ts)?0:(uint64_t)ts.tv_sec*1000u+(uint64_t)ts.tv_nsec/1000000u;
 uint64_t head=s->head,tail=__atomic_load_n(&s->tail,__ATOMIC_ACQUIRE); /* sole producer: own head */
 if(head-tail>=SE_PROF_LOCAL){__atomic_store_n(&s->lost,head-tail-SE_PROF_LOCAL+1,__ATOMIC_RELAXED);return;}
 uint64_t*row=&s->ring[(head&(uint64_t)(SE_PROF_LOCAL-1))*4];
 row[0]=now;row[1]=(uint64_t)u->uc_mcontext.gregs[16];row[2]=(uint64_t)s->tid;row[3]=(uint64_t)(se_prof_held!=0);
 __atomic_store_n(&s->head,head+1,__ATOMIC_RELEASE);}
static unsigned se_prof_mod_id(const char*path,uint64_t base){
 for(unsigned i=0;i<se_prof_mod_count;++i)if(se_prof_mods[i].base==base){if(strcmp(se_prof_mods[i].path,path))continue;return se_prof_mods[i].id;}
 if(se_prof_mod_count>=SE_PROF_MODS)return 0;
 unsigned id=se_prof_mod_count++;
 se_prof_mods[id]=(SeProfMod){path,base,id};fprintf(stderr,"prof_mod id=%u base=0x%llx path=%s\n",id,(unsigned long long)base,path);fflush(stderr);return id;}
static void se_prof_aggregate(uint64_t ts,uint64_t pc,long tid,unsigned held){(void)ts;
 static SeDladdr resolve;if(!resolve){void*f=dlsym((void*)0,"dladdr");memcpy(&resolve,&f,sizeof resolve);}
 SeDlInfo info;uint64_t base=0;const char*path="?";
 if(resolve&&resolve((void*)pc,&info)&&info.dli_fname){base=(uint64_t)info.dli_fbase;path=info.dli_fname;}
 unsigned mod=se_prof_mod_id(path,base);
 uint64_t off=pc>=base?pc-base:0;
 uint64_t h=(off*UINT64_C(0x9e3779b97f4a7c15))^(UINT64_C(0x2545f4914f6cdd1d)*(uint64_t)tid^((uint64_t)mod<<17)^(uint64_t)held*UINT64_C(0x100000001b3));
 for(unsigned probe=0;probe<SE_PROF_KEYS;++probe){SeProfKey*k=&se_prof_keys[(h+probe)&(uint64_t)(SE_PROF_KEYS-1)];
  if(!k->count){k->off=off;k->tid=tid;k->mod=mod;k->held=held;k->count=1;++se_prof_key_samples;return;}
  if(k->off==off&&k->tid==tid&&k->mod==mod&&k->held==held){++k->count;++se_prof_key_samples;return;}}}
static void*se_prof_thread(void*arg){(void)arg;uint64_t last=se_turn_now_ns();
 uint64_t flush_ns=10000000000ull;{const char*v=getenv("SE64_PROF_FLUSH_MS");unsigned long long ms=v?strtoull(v,NULL,10):0;if(ms>=1000&&ms<=600000)flush_ns=ms*1000000u;}
 for(;;){struct timespec d={0,2000000};nanosleep(&d,NULL);
  for(unsigned i=0;i<SE_PROF_SLOTS;++i){SeProfSlot*s=&se_prof_slots[i];long tid=__atomic_load_n(&s->tid,__ATOMIC_ACQUIRE);if(!tid)continue;
   /* tgkill by tid: an exited guest thread just yields ESRCH, unlike pthread_kill on a
    * dead pthread_t; the holder flag is cleared on leave, so idle threads sample held=0 */
   (void)syscall(SYS_tgkill,getpid(),(int)tid,SIGPROF);
   uint64_t head=__atomic_load_n(&s->head,__ATOMIC_ACQUIRE),tail=s->tail,lost=__atomic_load_n(&s->lost,__ATOMIC_RELAXED);
   if(lost){s->lost=0;fprintf(stderr,"prof_lost tid=%ld n=%llu\n",tid,(unsigned long long)lost);}
   for(;tail<head;++tail){uint64_t*row=&s->ring[(tail&(uint64_t)(SE_PROF_LOCAL-1))*4];se_prof_aggregate(row[0],row[1],(long)row[2],(unsigned)row[3]);}
   __atomic_store_n(&s->tail,tail,__ATOMIC_RELEASE);}
  uint64_t now=se_turn_now_ns();
  if(now-last>=flush_ns){last=now;uint64_t end_ms=now/1000000u;
   for(unsigned i=0;i<SE_PROF_KEYS;++i){SeProfKey*k=&se_prof_keys[i];if(!k->count)continue;
    fprintf(stderr,"prof_agg end_ms=%llu tid=%ld held=%u mod=%u off=0x%llx n=%llu\n",(unsigned long long)end_ms,k->tid,k->held,k->mod,(unsigned long long)k->off,(unsigned long long)k->count);k->count=0;}
   fflush(stderr);}}
 return NULL;}
static inline void se_prof_note_holder(void){
 static int started;if(!started){const char*v=getenv("SE64_TURN_PROFILE");if(!v||v[0]!='2')return;started=1;struct sigaction sa;memset(&sa,0,sizeof sa);sa.sa_sigaction=se_prof_signal;sa.sa_flags=SA_SIGINFO|SA_RESTART;sigaction(SIGPROF,&sa,NULL);pthread_t th;pthread_create(&th,NULL,se_prof_thread,NULL);}
 if(!se_prof_mine){long tid=(long)SE64_OS_GETTID();for(unsigned i=0;i<SE_PROF_SLOTS;++i){SeProfSlot*s=&se_prof_slots[i];
  long expected=0;if(__atomic_compare_exchange_n(&s->tid,&expected,tid,1,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){se_prof_mine=s;break;}}}
 se_prof_held=1;}
#else
static inline void se_prof_note_holder(void){} /* sampling requires the x86_64 HOST ucontext */
#endif
/* One-timestamp policy for turn admission (round21 se64-glm-quietlog): the
 * admission clock is read ONLY when a feature that needs wall time is armed
 * (turn profiling, the Windows-priority lane, or the alternating main-v1-ab
 * window). The Android play profile arms none of them (SE64_TURN_PROFILE=0,
 * SE64_TURN_PRIORITY=0, SE64_TURN_POLICY=fifo), so a turn leave+enter pair
 * costs ZERO clock reads instead of two. Unarmed turns keep queued_ns=0;
 * every consumer guards on it (priority starvation, turn-profile
 * held_for_main) or does not read it (FIFO tickets, main-v1, main-first,
 * front-serial). Admission ORDER is unchanged in every armed configuration:
 * armed features still get a real timestamp each admission. */
static inline uint64_t se_turn_now_ns_armed64(const SeExecution*p){
 if(se_turn_profile_on())return se_turn_now_ns();
 if(se_execution_priority_enabled())return se_turn_now_ns();
 if(__atomic_load_n(&p->main_policy,__ATOMIC_RELAXED)==2)return se_turn_now_ns();
 return 0;
}
/* ---- R21 se64-glm-handoff1: opt-in waiter wake policy (se64.nt '2w') --------------------
 * Default (waiter_mode 0) keeps the historical protocol exactly: every leave/admission
 * broadcasts `served`, so every parked waiter wakes, re-runs the selection and re-parks.
 * Measured on the HOST (check_turn_handoff64.c): with W=7 guest threads that is ~18
 * futex(2) syscalls and ~14 sleeps per handoff. waiter_mode 1 changes only HOW a waiter
 * is woken, never WHO is admitted:
 *  - a leaving holder computes the next ticket holder itself (same best_waiter call the
 *    waiter would run) and signals that one waiter's own condition variable;
 *  - a waiter spins a bounded adaptive budget on handoff_hint (a pure hint published with
 *    the signal) before its first park, so an imminent handoff needs no futex at all;
 *  - threads that are NOT queued but block on `served` for a generation change
 *    (se_execution_handoff, time_query_yield64.h) are counted in served_watchers and keep
 *    receiving the admission broadcast.
 * Every invariant is preserved: FIFO tickets, the reserved/owner admission protocol, the
 * waiters count (spinners stay counted), generation publication and native_wake_enter. */
static inline void se_turn_cpu_relax64(void){
#if defined(__x86_64__)
 __builtin_ia32_pause();
#elif defined(__aarch64__)
 __asm__ volatile("yield" ::: "memory"); /* NOT wfe: an unbounded event wait would break the bounded spin */
#else
 __asm__ volatile("" ::: "memory");
#endif
}
static inline void se_turn_wait_park64(SeExecutionTurn*t){
 SeExecution*p=t->process;
 if(!t->wait_cond_ready){pthread_cond_init(&t->wait_cond,NULL);t->wait_cond_ready=1;}
 t->wait_private=1;++p->private_waiters; /* a mode flip can happen while we are parked */
 (void)pthread_cond_wait(&t->wait_cond,&p->queue);
 t->wait_private=0;--p->private_waiters;
}
/* The hand-to-next-ticket wake: called by the leaving holder under p->queue, with owner
 * already cleared. Signals exactly the waiter the next selection would admit; a waiter
 * still parked on `served` (it queued before the mode flipped) keeps the old broadcast. */
static inline void se_turn_wake_next64(SeExecution*p){
 SeExecutionTurn*next=se_execution_best_waiter(p,se_turn_now_ns_armed64(p));
 __atomic_store_n(&p->handoff_hint,next,__ATOMIC_RELEASE); /* pure hint for spinners */
 if(!next)return;
 if(next->wait_private)pthread_cond_signal(&next->wait_cond);
 else pthread_cond_broadcast(&p->served);
}
/* per-thread adaptive spin budget: full after a spin caught its handoff, halved after it
 * timed out (floor 500 ns), so a long-held turn stops paying the spin after a few misses.
 * Returns the queue-mutex reacquire status (the caller owns the queue again on 0). */
static __thread uint64_t se_turn_spin_budget64;
static inline int se_turn_spin64(SeExecution*p,SeExecutionTurn*t){
 uint64_t budget=se_turn_spin_budget64?se_turn_spin_budget64:p->waiter_spin_ns;
 uint64_t deadline=se_turn_now_ns()+budget;
 pthread_mutex_unlock(&p->queue); /* spin unserialised: the holder must get the queue back */
 int hit=0;
 while(se_turn_now_ns()<deadline){
  if(__atomic_load_n(&p->handoff_hint,__ATOMIC_ACQUIRE)==t){hit=1;break;}
  se_turn_cpu_relax64();
 }
 se_turn_spin_budget64=hit?p->waiter_spin_ns:(budget>1000?budget/2:500);
 return pthread_mutex_lock(&p->queue);
}
static inline int se_execution_enter(SeExecutionTurn*t){
 if(!t->process||t->held)return EDEADLK;
 SeExecution*p=t->process;
 if(pthread_equal(__atomic_load_n(&p->owner,__ATOMIC_RELAXED),pthread_self()))return EDEADLK; /* same host thread via any turn of this process: never queue behind ourselves */
 se_execution_epoch_pause64(t);
 SeContentionScope64 ct=se_ct_begin64(SE_CT_TURN,0);
 if(se_turn_profile_on())se_turn_wait_start=se_turn_now_ns();
 int rc=pthread_mutex_lock(&p->queue);if(rc){se_ct_end64(ct);return rc;}uint64_t ready_ns=0;
 t->ticket=p->next_ticket++;
 if(t->preempt_pending&&se_execution_preempt_first_on64(p))t->front_serial=++p->next_front_serial; /* involuntarily preempted at the last safepoint */
 else t->front_serial=0;
 t->preempt_pending=0; /* one-shot: this admission is the only consumer */
 t->queued_ns=se_turn_now_ns_armed64(p);t->queue_next=p->queued;p->queued=t;
 if(t==p->frame_turn)__atomic_store_n(&p->frame_waiting,1,__ATOMIC_RELAXED); /* main-first: runnable frame thread */
 __atomic_add_fetch(&p->waiters,1,__ATOMIC_SEQ_CST);
 for(;;){
  if(!p->waiter_mode){
   while(p->reserved||p->owner!=(pthread_t)0||se_execution_best_waiter(p,se_turn_now_ns_armed64(p))!=t)(void)pthread_cond_wait(&p->served,&p->queue);
  }else{
   /* opt-in: bounded adaptive spin before the first park (handoff_hint is a pure hint;
    * admission is still decided by the predicate below under p->queue), then park on this
    * waiter's OWN condition variable so a leaving holder can wake exactly this ticket. */
   int spun=0;
   for(;;){
    if(!(p->reserved||p->owner!=(pthread_t)0||se_execution_best_waiter(p,se_turn_now_ns_armed64(p))!=t))break;
    if(!spun&&p->waiter_spin_ns){
     spun=1;int lrc=se_turn_spin64(p,t);
     if(lrc){se_execution_unqueue(p,t);__atomic_sub_fetch(&p->waiters,1,__ATOMIC_SEQ_CST);if(t==p->frame_turn)__atomic_store_n(&p->frame_waiting,0,__ATOMIC_RELAXED);se_ct_end64(ct);return lrc;}
     continue; /* re-check the predicate under the mutex */
    }
    se_turn_wait_park64(t);
   }
  }
  p->reserved=1;
  if(se_turn_profile_on())ready_ns=p->available_ns>t->queued_ns?p->available_ns:t->queued_ns;
  if(se_execution_main_policy64(p,p->main_policy==2?se_turn_now_ns():0)&&!p->prefix_turn){if(t==p->frame_turn){if(p->main_streak<3)++p->main_streak;}else p->main_streak=0;}
  if(t->front_serial){if(p->front_streak<3u)++p->front_streak;t->front_serial=0;} /* yield-to-preempted streak, consumed at admission */
  else p->front_streak=0;
  se_execution_unqueue(p,t);t->boost=0;__atomic_sub_fetch(&p->waiters,1,__ATOMIC_SEQ_CST);
  if(t==p->frame_turn)__atomic_store_n(&p->frame_waiting,0,__ATOMIC_RELAXED); /* admitted (or re-queued below) */
  pthread_mutex_unlock(&p->queue);
  rc=pthread_mutex_lock(&p->gate);
  pthread_mutex_lock(&p->queue);p->reserved=0;
  if(!rc){__atomic_store_n(&p->owner,pthread_self(),__ATOMIC_RELAXED);t->held=1;__atomic_add_fetch(&p->generation,1,__ATOMIC_SEQ_CST);}
  /* Admission publishes owner+generation under p->queue. In the default mode the historical
   * broadcast stands (every waiter re-runs the selection). In waiter_mode 1 no queued waiter
   * can act on this event (they are only eligible after a leave, and the leaving holder wakes
   * the next ticket itself), so only the non-queued generation watchers need the broadcast. */
  if(p->waiter_mode){if(p->served_watchers)pthread_cond_broadcast(&p->served);}
  else pthread_cond_broadcast(&p->served);
  if(rc){pthread_mutex_unlock(&p->queue);se_ct_end64(ct);return rc;}
  pthread_mutex_unlock(&p->queue);break;
 }
 se_execution_epoch_exclusive64(p);
 se_ct_held64(1);se_ct_end64(ct);
 if(se_turn_profile_on()){uint64_t now=se_turn_now_ns();SeTurnProfileRow*r=se_turn_row();if(r){uint64_t wait=now-se_turn_wait_start;r->wait+=wait;if(wait>r->wait_max)r->wait_max=wait;uint64_t handoff=ready_ns&&now>ready_ns?now-ready_ns:0;r->handoff+=handoff;if(handoff>r->handoff_max)r->handoff_max=handoff;if(se_turn_native_wake_ns){uint64_t wake=now-se_turn_native_wake_ns;r->wake+=wake;if(wake>r->wake_max)r->wake_max=wake;++r->wake_entries;}r->is_main=t==p->frame_turn;++r->entries;}se_turn_since=now;se_prof_note_holder();}se_turn_native_wake_ns=0;se_ntdiag_on_acquire64();return 0;
}
/* Instrument only known synchronization returns. This starts AFTER the
 * native wait returns, so blocked sleep is excluded; OS wake-before-return
 * latency and other driver/provider waits are outside this measurement. */
static inline int se_execution_native_wake_enter64(SeExecutionTurn*t){
 if(se_turn_profile_on())se_turn_native_wake_ns=se_turn_now_ns();
 int rc=se_execution_enter(t);se_turn_native_wake_ns=0;return rc;
}
static inline int se_execution_leave(SeExecutionTurn*t){
 if(!t->process||!t->held)return EPERM;if(se_turn_profile_on())se_turn_profile_release(t);se_ntdiag_on_release64();
 SeExecution*p=t->process;
#if defined(__x86_64__)
 se_prof_held=0; /* clear on leave: a released thread must sample as idle, never as holder */
#endif
 se_execution_epoch_release64(p);
 int rc=pthread_mutex_unlock(&p->gate);if(rc)return rc;
 se_ct_held64(0);
 t->held=0;
 pthread_mutex_lock(&p->queue);__atomic_store_n(&p->owner,(pthread_t)0,__ATOMIC_RELAXED);if(se_turn_profile_on())p->available_ns=se_turn_now_ns();++p->serving;
 /* select next eligible waiter: the historical broadcast (every waiter re-runs the
  * selection), or - waiter_mode 1 - the hand-to-next-ticket wake: exactly one waiter
  * (the one best_waiter would admit) is signalled on its own condition variable. */
 if(p->waiter_mode)se_turn_wake_next64(p);
 else if(p->private_waiters)se_turn_wake_all64(p); /* leftovers of a 1->0 mode flip */
 else pthread_cond_broadcast(&p->served);
 pthread_mutex_unlock(&p->queue);
 /* A native wait may follow this leave (including a body-compile wait
  * outside an import). Only an actual guest-dispatch boundary resumes a lane. */
 return 0;
}
static inline int se_execution_yield(SeExecutionTurn*t){
 /* Deterministic FIFO handoff with no spinning and no sched_yield. leave() serves
  * the next waiting ticket and enter() takes a FRESH ticket, so this CPU is
  * queued behind every thread already waiting: each of them is guaranteed the
  * turn before this CPU gets it back, independent of host scheduling or timing.
  * (Master instead spanned up to 20000 sched_yield() here; that burned a core
  * and, in front of the plain wake-one glibc mutex, let a spinning relocker
  * barge ahead of parked waiters.) With no waiters this is a handful of
  * uncontended userspace CAS operations. */
 int rc=se_execution_leave(t);if(rc)return rc;
 return se_execution_enter(t);
}
/* Registry is stable storage; its count and borrowed VM views may change
 * while this CPU is not running. Refresh BEFORE any resumed guest access,
 * including an import's return stack or TEB error write. All publishers must
 * hold the same process turn, and teardown waits for every CPU to finish. */
static inline void se_execution_refresh(SeCpu*c,SeExecutionTurn*t){
 if(t->space){c->regions=t->space->regions;c->region_count=t->space->count;}
}
/* A provider's detached CPU copy may expose only its pinned return/proxy
 * slots. It MUST NOT inherit the live registry's count/gate: that count would
 * index beyond this private array (including through an old per-thread hint).
 * Storage lifetime is the embedding's responsibility, never granted here. */
static inline void se_execution_private_view64(SeCpu*c,SeRegion*regions,size_t count){
 c->regions=regions;c->region_count=count;c->region_gate=NULL;c->region_count_shared=NULL;se_mem_epoch_bump_cause64(SE_EPOCH_CAUSE_BIND);
}
/* A native synchronization release may wake a host thread that is parked
 * outside the serialized guest turn. Leave once and wait until a queued guest
 * thread has actually acquired the FIFO gate before this releaser queues again.
 * For ordinary releases without known waiters, avoid an unnecessary handoff. */
static inline int se_execution_handoff(SeCpu*c,SeExecutionTurn*t,int force){
 if(!t||!t->held||!t->process)return c->error=SE_TARGET;
 SeExecution*p=t->process;
 /* Parked prefix workers cannot acquire a turn yet. Waiting for one of them
  * to advance generation would deadlock the main-first checkpoint itself. */
 if(p->prefix_turn==t)return SE_OK;
 if(!force&&!__atomic_load_n(&p->waiters,__ATOMIC_SEQ_CST))return SE_OK;
 uint64_t generation=__atomic_load_n(&p->generation,__ATOMIC_SEQ_CST);
 if(se_execution_leave(t))return c->error=SE_TARGET;
 /* Admission publishes generation and broadcasts served under queue. Check
  * the predicate under that same mutex so an acquire between leave() and
  * this lock cannot be missed. Waiting consumes no CPU budget while the
  * native waiter is waking; a sched_yield loop can burn the container quota
  * needed by that very waiter. Spurious wakes still require a real acquire. */
 int rc=pthread_mutex_lock(&p->queue);if(rc)return c->error=SE_TARGET;
 ++p->served_watchers; /* waiter_mode 1: this non-queued waiter still needs the admission broadcast */
 while(__atomic_load_n(&p->generation,__ATOMIC_SEQ_CST)==generation&&!rc)
  rc=pthread_cond_wait(&p->served,&p->queue);
 --p->served_watchers;
 pthread_mutex_unlock(&p->queue);
 if(rc||se_execution_enter(t))return c->error=SE_TARGET;
 se_execution_refresh(c,t);
 return SE_OK;
}
static inline int se_execution_yield_cpu(SeCpu*c,SeExecutionTurn*t){
 int rc=se_execution_yield(t);if(!rc)se_execution_refresh(c,t);return rc;
}
/* A PAUSE is an architectural hint: allowing another runnable CPU at this
 * instruction boundary preserves its no-register/no-memory-effects contract.
 * Only rebuilt loop bodies call this optional driver export. A main-first
 * prefix, parallel lane, disabled policy or empty admission queue is unchanged.
 * Do not force-wait for an unqueued native sleeper: no such CPU may ever wake.
 * FIFO yield admits every already queued eligible CPU before this one returns.
 * Keep the ordinary quantum deadline, instruction accounting and CPU untouched;
 * refreshed VM descriptors are the sole required native-view change. */
static inline int se_execution_safepoint(SeCpu*c);
#ifdef __cplusplus
extern "C"
#endif
int se_execution_safepoint_dispatch64(SeCpu*) __attribute__((weak));
#ifdef __cplusplus
extern "C"
#endif
__attribute__((weak,noinline,visibility("default"))) int se_execution_pause_dispatch64(SeCpu*c){
 if(c->error)return c->error;
 /* Arbitrary client safepoints may own a different opaque context type. */
 if(c->safepoint!=se_execution_safepoint
    &&c->safepoint!=se_execution_safepoint_dispatch64
    &&c->safepoint!=se_execution_epoch_safepoint64)return SE_OK;
 SeExecutionTurn*t=c->execution_context;
 if(!t||!t->process)return SE_OK; /* unbound single-thread execution */
 SeExecution*p=t->process;
 if(!p->spinwait_enabled||t->parallel||p->quantum_deferred||p->prefix_turn)return SE_OK;
 if(!t->held||!t->quantum)return SE_TARGET;
 if(!__atomic_load_n(&p->waiters,__ATOMIC_SEQ_CST))return SE_OK;
 return se_execution_yield_cpu(c,t)?SE_TARGET:SE_OK;
}
/* yield-to-preempted marking decision, isolated for the contract check: an
 * involuntary preemption is a safepoint yield whose whole remaining slice
 * ran (not one flushed short because the frame thread is runnable). */
static inline int se_execution_preempt_mark64(const SeExecution*p,int slice_flushed){return p&&se_execution_preempt_first_on64(p)&&!slice_flushed;}
/* Keep the uncommon turn handoff out of the per-instruction callback frame.
 * This is the same scheduler policy and deadline update; only the native
 * function boundary changes. No translated body or SeCpu ABI changes. */
static __attribute__((noinline)) int se_execution_safepoint_slow64(SeCpu*c,SeExecutionTurn*t){
 if(!t||!t->held||!t->quantum)return SE_TARGET;
 static uint64_t override_quantum=UINT64_MAX;if(override_quantum==UINT64_MAX){const char*v=getenv("SE64_TURN_QUANTUM");unsigned long long q=v?strtoull(v,NULL,10):0;override_quantum=q>=1024&&q<=(1ull<<30)?q:0;}
 uint64_t quantum=override_quantum&&(!t->process||!t->process->quantum_deferred)?override_quantum:t->quantum;
 /* livectl64.h live override (applied under p->queue between turns); it wins
  * over the env-static value, same !quantum_deferred condition. */
 SeExecution*live_process=t->process;
 if(live_process){
  uint64_t live_quantum=__atomic_load_n(&live_process->quantum_override,__ATOMIC_RELAXED);
  if(live_quantum&&!live_process->quantum_deferred)quantum=live_quantum;
 }
 /* Smaller worker slices bound the instruction work remaining when main
  * wakes. Main keeps the caller's quantum; no guest work is dropped and
  * native/provider calls remain cooperative, with no forced preemption. */
 /* main-first: a background CPU yields a SHORT slice while the frame thread is
  * runnable (queued) and a still-shorter one once it is actually waiting, so the
  * frame thread is never behind a full background quantum. Only the slice
  * length changes; every CPU keeps its turn, so no CPU can be starved. */
 SeExecution*p=t->process;
 int slice_flushed=0;
 if(live_process){
  int live_policy=__atomic_load_n(&live_process->main_policy,__ATOMIC_RELAXED);
  if(se_execution_main_policy64(live_process,live_policy==2?se_turn_now_ns():0)&&!live_process->quantum_deferred&&live_process->frame_turn&&t!=live_process->frame_turn){
   uint64_t worker=__atomic_load_n(&live_process->worker_quantum,__ATOMIC_RELAXED);
   uint64_t mainwait=__atomic_load_n(&live_process->mainwait_quantum,__ATOMIC_RELAXED);
   uint64_t slice=live_policy==3?worker:32768;
   if(live_policy==3&&__atomic_load_n(&live_process->frame_waiting,__ATOMIC_RELAXED)&&mainwait<slice)slice=mainwait;
   if(quantum>slice){quantum=slice;slice_flushed=1;}
  }
 }
 /* countdown instead of a per-instruction 64-bit modulo */
 t->next_yield=c->steps+quantum;
 /* yield-to-preempted: mark ONLY a full-quantum expiry as an involuntary
  * preemption. A main-first short slice is flushed FOR the runnable frame
  * thread; that worker must not receive a front admission ahead of it. */
 if(se_execution_preempt_mark64(p,slice_flushed))t->preempt_pending=1;
 if(se_execution_yield_cpu(c,t))return SE_TARGET;
 return SE_OK;
}
static inline __attribute__((always_inline)) int se_execution_safepoint(SeCpu*c){
 SeExecutionTurn*t=c->execution_context;
 if(__builtin_expect(t&&t->parallel,1))return SE_OK;
 /* Fast path (every guest instruction): only the step deadline compare. While this CPU
  * holds the turn no publisher can touch the registry ("views may change while this CPU
  * is not running"), so the per-call region refresh of the old implementation was
  * redundant here; se_execution_yield_cpu refreshes after every leave/enter instead.
  * t->held/t->quantum stay on the fast-path condition so an unheld or unbound turn is
  * still the explicit SE_TARGET stop it always was (bind rejects quantum==0, and every
  * existing turn is zero-initialized, so next_yield==0 forces the checks then). */
 if(__builtin_expect(t&&t->held&&t->quantum&&c->steps<t->next_yield,1))return SE_OK;
 return se_execution_safepoint_slow64(c,t);
}
/* Host-only admission state: caller holds the process turn, or owns setup
 * before publication. A checkpoint does not inspect/mutate guest state. */
static inline void se_execution_defer_quantum64(SeExecution*p){p->quantum_deferred=1;}
static inline int se_execution_quantum_checkpoint64(SeCpu*c,SeExecutionTurn*t){
 if(!t||!t->process||!t->held)return SE_TARGET;
 SeExecution*p=t->process;
 if(pthread_mutex_lock(&p->queue))return SE_TARGET;
 if(p->prefix_turn&&p->prefix_turn!=t){pthread_mutex_unlock(&p->queue);return SE_TARGET;}
 p->quantum_deferred=0;p->prefix_turn=NULL;t->next_yield=c->steps;
 if(p->main_policy==2&&!p->policy_begin_ns)p->policy_begin_ns=se_turn_now_ns();
 se_turn_wake_all64(p);pthread_mutex_unlock(&p->queue);return SE_OK;
}
/* livectl64.h live scheduling-knob apply (never takes the guest turn; the
 * admission queue mutex is the turn-boundary serialization point). Values were
 * range-checked by the parser. policy must be 0 (fifo) or 3 (main-first);
 * writes are atomics because the turn holder reads them without the queue.
 * A policy change broadcasts served so parked waiters re-run best_waiter with
 * the new policy; quantum-only changes keep their existing wait position.
 * Returning to fifo (0) also clears the main-v1 streak bookkeeping. */
static inline int se_execution_live_update64(SeExecution*p,int have_policy,int policy,
 int have_worker,uint64_t worker_quantum,int have_mainwait,uint64_t mainwait_quantum,
 int have_quantum,uint64_t quantum_override){
 if(!p)return EINVAL;
 if(have_policy&&policy!=0&&policy!=3)return EINVAL;
 if(pthread_mutex_lock(&p->queue))return EBUSY;
 if(have_policy){
  __atomic_store_n(&p->main_policy,policy,__ATOMIC_RELAXED);
  p->main_streak=0;p->policy_segment=UINT64_MAX;
 }
 if(have_worker)__atomic_store_n(&p->worker_quantum,worker_quantum,__ATOMIC_RELAXED);
 if(have_mainwait)__atomic_store_n(&p->mainwait_quantum,mainwait_quantum,__ATOMIC_RELAXED);
 /* keep the setup invariant: the waiting slice never exceeds the worker slice */
 if(__atomic_load_n(&p->mainwait_quantum,__ATOMIC_RELAXED)>__atomic_load_n(&p->worker_quantum,__ATOMIC_RELAXED))
  __atomic_store_n(&p->mainwait_quantum,__atomic_load_n(&p->worker_quantum,__ATOMIC_RELAXED),__ATOMIC_RELAXED);
 if(have_quantum)__atomic_store_n(&p->quantum_override,quantum_override,__ATOMIC_RELAXED);
 int wake=have_policy;
 if(wake)se_turn_wake_all64(p);
 pthread_mutex_unlock(&p->queue);
 return 0;
}
/* Live waiter-policy switch (R21 se64-glm-handoff1; the driver's se64.nt '2w' applier calls
 * this under the admission queue, exactly like se_execution_live_update64). Pure host
 * scheduling state: no guest register/memory/flag effect, no admission-order change. A flip
 * wakes every parked waiter through BOTH channels (its own condvar and `served`), so a
 * waiter that parked before the flip cannot depend on the new choice being visible to the
 * next releaser. spin_ns is clamped to 100 ms; 0 = targeted wake without a spin. */
static inline int se_execution_wait_mode64(SeExecution*p,int targeted,uint64_t spin_ns){
 if(!p)return EINVAL;
 if(spin_ns>UINT64_C(100000000))spin_ns=UINT64_C(100000000);
 if(pthread_mutex_lock(&p->queue))return EBUSY;
 int was=p->waiter_mode;uint64_t was_spin=p->waiter_spin_ns;
 p->waiter_mode=targeted?1:0;p->waiter_spin_ns=p->waiter_mode?spin_ns:0;
 __atomic_store_n(&p->handoff_hint,NULL,__ATOMIC_RELEASE);
 if(was!=p->waiter_mode||was_spin!=p->waiter_spin_ns)se_turn_wake_all64(p);
 pthread_mutex_unlock(&p->queue);
 return 0;
}
/* A single weak ELF identity lets separately compiled body modules recognize
 * this scheduler, including default compact boundaries. An absent export in
 * an older driver safely falls back to its ordinary indirect callback. */
#ifdef __cplusplus
extern "C"
#endif
__attribute__((weak,noinline,visibility("default"))) int se_execution_safepoint_dispatch64(SeCpu*c){return se_execution_safepoint(c);}
/* BIL-v1 import brackets serialize native providers while parallel guest code runs between imports. */
static inline int se_execution_import_begin(SeExecutionTurn*t){
 if(!t)return EINVAL;
 if(!t->parallel)return t->held?0:se_execution_enter(t);
 if(t->import_depth==UINT_MAX)return EOVERFLOW;
 if(t->held){++t->import_depth;return 0;}
 int rc=se_execution_enter(t);if(rc)return rc;t->import_depth=1;return 0;
}
static inline int se_execution_import_end(SeExecutionTurn*t){
 if(!t)return EINVAL;
 if(!t->parallel)return 0;
 if(!t->held||!t->import_depth)return EPERM;
 if(--t->import_depth)return 0;
 int rc=se_execution_leave(t);if(!rc)se_execution_epoch_resume64(t);return rc;
}

static inline int se_execution_bind(SeCpu*c,SeExecutionTurn*t,uint64_t quantum){
 if(!t||!t->process||!quantum)return c->error=SE_TARGET;
 se_native_sched_once64();
 se_core_plan_guest_bind64(t->parallel); /* opt-in SE64_CORE_PLAN, no-op by default */
 t->quantum=quantum;c->execution_context=t;t->epoch_cpu=c;
#ifdef SE64_REGION_INDEX
 /* Managed heap mutation preserves disjointness. Index entries are always
  * rechecked against live descriptors; no pointer/range/permission is cached.
  * Parallel CPUs retain the registry lock and original lookup exclusively. */
 static __thread SeRegionIndex64 index;
 se_region_index_disable64();
 if(t->held&&t->space&&!t->parallel&&c->regions==t->space->regions&&c->region_count==t->space->count)
  (void)se_region_index_bind64(c,&index);
#endif
 c->safepoint=se_execution_safepoint_dispatch64;
 if(t->parallel&&t->process->epoch_enabled)c->safepoint=se_execution_epoch_safepoint64;
 return c->error;
}
/* all-v2 is admitted only by a dispatcher which brackets ALL native routes,
 * including bookkeeping on original-function dispatch, and uses the body-entry
 * hook below. Publish this owner-only capability before starting native CPUs. */
static inline void se_execution_parallel_routes64(SeExecution*p){p->parallel_all_routes=p->parallel_all_requested;
 /* The direct-call lane word snapshots parallel_all_routes (a lane turn must
  * keep the dispatcher, see direct_calls64.h); re-publish it here so a word
  * published before the routes armed cannot allow a lane transfer. */
 {extern void(*se64_direct_lane_publish64)(void)__attribute__((weak,visibility("default")));
  if(&se64_direct_lane_publish64&&se64_direct_lane_publish64)se64_direct_lane_publish64();}}
static inline int se_execution_parallel_all64(const SeExecutionTurn*t){
 return t&&t->process&&t->process->parallel_all_routes;
}
/* The native mixer entry itself owns borrowed graph state and stays serial.
 * Its ordinary original game peers (BSAudioManager included) are guest lanes. */
static inline int se_execution_parallel_child64(SeExecution*p,uint64_t start){
 return p&&p->parallel_all_routes&&start<UINT64_C(0x7000000000);
}
/* Upgrade the already-owned main CPU only AFTER its strict-prefix checkpoint.
 * CPU/TLS/stack identities and the immutable runtime/SeCpu ABI are untouched. */
static inline int se_execution_parallel_adopt64(SeCpu*c){
 SeExecutionTurn*t=c?c->execution_context:NULL;
 if(!se_execution_parallel_all64(t)||t->parallel)return 0;
 SeExecution*p=t->process;
 if(p->prefix_turn||p->quantum_deferred)return 0;
 if(!t->held||t->import_depth||!t->space)return EINVAL;
 t->parallel=1;se_core_plan_guest_bind64(1);t->epoch_cpu=c;c->region_gate=&t->space->regions_gate;c->region_count_shared=&t->space->count;se_mem_epoch_bump_cause64(SE_EPOCH_CAUSE_BIND);
#ifdef SE64_REGION_INDEX
 se_region_index_disable64();
#endif
 c->safepoint=se_execution_epoch_safepoint64;se_ct_identity64(0,1);return 0;
}
/* Validated guest entry; only the native dispatcher scope can be suspended.
 * A real provider's borrowed guest/native pointers remain pinned by its outer
 * import_depth, so nested guest callbacks deliberately stay exclusive. Body
 * DSOs see one optional weak export; old/default embeddings call entry directly.
 */
#ifdef __cplusplus
extern "C"
#endif
__attribute__((weak,noinline,visibility("default"))) int se_execution_guest_call_dispatch64(SeCpu*c,int(*entry)(SeCpu*)){
 if(!c||!entry)return SE_TARGET;
 if(c->safepoint!=se_execution_epoch_safepoint64)return entry(c);
 SeExecutionTurn*t=c->execution_context;
 if(!se_execution_parallel_all64(t)||!t->parallel)return entry(c);
 if(!t->held){if(!t->epoch_active)return c->error=SE_TARGET;return entry(c);}
 if(t->import_depth)return entry(c);
 if(se_execution_leave(t))return c->error=SE_TARGET;
 se_execution_epoch_resume64(t);
 int rc=entry(c);
 if(se_execution_enter(t))return c->error=SE_TARGET;
 se_execution_refresh(c,t);return rc;
}
/* R21 jobwake1: guest return address of the current import (diag key); 0 if unreadable */
static inline uint64_t se64_jobwake_site64(SeCpu*c){
 const void*p=se_crt_ptr_fast64(c,c->r[4],8,0);if(!p){c->error=0;return 0;}
 uint64_t v;memcpy(&v,p,8);return v;
}
/* Scaled variant (time_scale64.h): finite WaitForSingleObject timeouts are
 * multiplied by the scale divisor (clamped below the INFINITE sentinel) so
 * waits match the diluted clocks; 0 and INFINITE semantics are unchanged. */
static inline int se_execution_wait_import_scaled(SeCpu*c,SeExecutionTurn*turn,SeEvents*events,SeSemaphores*sems,SeThreads*threads,const SeTimeScale64*scale){
 if(!turn->held)return c->error=SE_TARGET;
 uint64_t handle=se_winarg(c,0);uint32_t ms=(uint32_t)se_winarg(c,1);if(c->error)return c->error;
 ms=se_time_scale_timeout_dword64(scale,ms);
 SeCpu native={0};native.last_error=c->last_error;
 int jw_diag=se64_jobwake_diag_on64();uint64_t jw_site=jw_diag?se64_jobwake_site64(c):0,jw_t0=jw_diag?se64_jobwake_now64():0;
 uint32_t jw_name=jw_diag==2&&se_event_range(handle)?se64_jobwake2_name64(c,handle):0;if(jw_diag==2)se64_jobwake2_pre64(jw_name,jw_t0); /* R21 framewait1 diag2 (read-only) */
 if(se_execution_leave(turn))return c->error=SE_TARGET;
 int jw_hit=se_thread_range(handle)?0:se64_jobwake_spin64(events,sems,handle,ms);
 uint32_t result;
 if(se_thread_range(handle))result=se_thread_operation(&native,threads,SE_THREAD_WAIT,handle,ms);
 else if(se_sem_range(handle))result=se_sem_wait_close(&native,sems,SE_SEM_WAIT,handle,ms);
 else result=se_event_operation(&native,events,SE_EVENT_WAIT,handle,ms);
 if(jw_diag){uint64_t jw_t1=se64_jobwake_now64();se64_jobwake_note64(jw_site,jw_t1-jw_t0,jw_hit);if(jw_diag==2)se64_jobwake2_wait64(jw_site,handle,jw_name,jw_t0,jw_t1);}
 if(result==0)se_execution_boost_next(turn);
 if(jw_diag==2){uint64_t jw_t2=se64_jobwake_now64();int jw_rc=se_execution_native_wake_enter64(turn);se64_jobwake2_turn64(jw_site,handle,jw_name,se64_jobwake_now64()-jw_t2);if(jw_rc)return c->error=SE_TARGET;}
 else if(se_execution_native_wake_enter64(turn))return c->error=SE_TARGET;
 se_execution_refresh(c,turn);
 if(native.error)return c->error=native.error;
 if(native.last_error!=c->last_error)se_win_error(c,native.last_error);
 if(c->error)return c->error;return se_crt_return(c,result);
}
static inline int se_execution_wait_import(SeCpu*c,SeExecutionTurn*turn,SeEvents*events,SeSemaphores*sems,SeThreads*threads){
 return se_execution_wait_import_scaled(c,turn,events,sems,threads,(const SeTimeScale64*)0);
}
/* Turn-free single wait (R21 par3 step 2, plan 4.10/6 phase 5.2). The caller proved the
 * turn-free context (se64_nt_tf_ctx64: parallel-NT direct import call, call-out nesting 0);
 * the wait runs holding nothing but the object family's own leaf gate (events.gate /
 * semaphores gate / threads native gate - se_event_operation / se_sem_wait_close /
 * se_thread_operation). A turn still lazily held (NT lazy release, nesting 0) is dropped
 * for the wait and re-taken after it (se64_nt_tf_block64/unblock64): never block holding
 * the turn (threadsafe2 4.4). Timeouts are UNSCALED: like the pre-arm unarmed path, the
 * parallel native lane runs on the host clock (documented deviation; the device scale
 * applies on the turn-bound path). LastError + the genuine return are written exactly
 * like the scaled variant (scratch CPU reads it, the guest CPU publishes it). */
static inline int se_wait_import_tf64(SeCpu*c,SeExecutionTurn*turn,SeEvents*events,SeSemaphores*sems,SeThreads*threads){
 if(!turn||!turn->process)return c->error=SE_TARGET;
 uint64_t handle=se_winarg(c,0);uint32_t ms=(uint32_t)se_winarg(c,1);if(c->error)return c->error;
 int jw_diag=se64_jobwake_diag_on64();uint64_t jw_site=jw_diag?se64_jobwake_site64(c):0,jw_t0=jw_diag?se64_jobwake_now64():0;
 uint32_t jw_name=jw_diag==2&&se_event_range(handle)?se64_jobwake2_name64(c,handle):0;if(jw_diag==2)se64_jobwake2_pre64(jw_name,jw_t0); /* R21 framewait1 diag2 (read-only) */
 int dropped=se64_nt_tf_block64(c);
 SeCpu native={0};native.last_error=c->last_error;
 int jw_hit=se_thread_range(handle)?0:se64_jobwake_spin64(events,sems,handle,ms);
 uint32_t result;
 if(se_thread_range(handle))result=se_thread_operation(&native,threads,SE_THREAD_WAIT,handle,ms);
 else if(se_sem_range(handle))result=se_sem_wait_close(&native,sems,SE_SEM_WAIT,handle,ms);
 else result=se_event_operation(&native,events,SE_EVENT_WAIT,handle,ms);
 if(jw_diag){uint64_t jw_t1=se64_jobwake_now64();se64_jobwake_note64(jw_site,jw_t1-jw_t0,jw_hit);if(jw_diag==2)se64_jobwake2_wait64(jw_site,handle,jw_name,jw_t0,jw_t1);}
 if(se64_nt_tf_unblock_lazy64(c,&dropped)&&!c->error)c->error=SE_TARGET;
 if(dropped)se_execution_refresh(c,turn); /* re-held: the region view may have moved */
 if(native.error)return c->error=native.error;
 if(native.last_error!=c->last_error)se_win_error(c,native.last_error);
 if(c->error)return c->error;return se_crt_return(c,result);
}
/* "Effect first, yield afterwards" for the non-blocking synchronization
 * imports. An UNCONTENDED acquisition must not be turned into a scheduling
 * opportunity: the caller keeps the process turn long enough to take the real
 * native mutex, and any pending quantum/yield obligation is honoured at the
 * next guest safepoint (i.e. at import exit), never before the effect.
 *
 * Windows behaves the same way: a real EnterCriticalSection blocks only while
 * the CS is actually owned, so a peer that is polling with Sleep(0) cannot
 * win a free CS from a holder that is three instructions away from taking it.
 * Taking a turn hand-off there instead is an ARTIFICIAL interleaving: on the
 * Tab S8 (input70 + SE64_SLEEP0_BACKOFF + SE64_SYNC_WAKE_ONE) the original
 * BSThread::Join tail stored `[this+0x48]=0` and then entered `this+8`; the
 * import boundary handed the turn to the Sleeping(0) main thread, which saw
 * the cleared flag, took the CS and then polled the thread handle forever for
 * a thread that could never acquire the lock it now owned (deadlock at
 * 18,709 reads). DEFAULT ON since then; this is native mutex acquisition,
 * never fake success, and a CONTENDED Enter still uses the unchanged
 * release/block/reacquire protocol.
 *
 * SE64_CS_RETAIN_TURN=0 restores the old order for A/B; any other value
 * (including unset) selects the default. The strict-prefix guard
 * (process->quantum_deferred) keeps the accepted prefix byte-exact. */
static inline int se_execution_cs_retain_enabled64(void){
 static int enabled=-1;int value=__atomic_load_n(&enabled,__ATOMIC_ACQUIRE);
 if(value<0){const char*v=getenv("SE64_CS_RETAIN_TURN");int parsed=1,expected=-1; /* default ON */
  if(v&&v[0]=='0'&&!v[1])parsed=0;
  __atomic_compare_exchange_n(&enabled,&expected,parsed,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
  value=__atomic_load_n(&enabled,__ATOMIC_ACQUIRE);}
 return value;
}
/* Opt-in (SE64_LANE_IMPORTS=1, all-v2 only): imports whose whole effect is
 * thread-local or guarded by their own native lock run as an epoch READER
 * (guest lane) instead of taking the exclusive provider turn, which stops
 * every other lane. Today: uncontended Enter/LeaveCriticalSection and finite
 * Sleep. Any case they cannot finish without a state change falls back to
 * the unchanged exclusive path. Default off. */
static inline int se_execution_lane_imports_enabled64(void){
 static int enabled=-1;int v=__atomic_load_n(&enabled,__ATOMIC_ACQUIRE);
 if(v<0){const char*e=getenv("SE64_LANE_IMPORTS");v=e&&e[0]=='1'&&!e[1];__atomic_store_n(&enabled,v,__ATOMIC_RELEASE);}
 return se64_livectl_switch_read64(&se64_livectl_lane_imports64,v); /* livectl64.h live override */
}
enum{SE_CS_LANE_FALLBACK=-1};
/* Lane-local EnterCriticalSection (leave=0) / LeaveCriticalSection (leave=1)
 * for a caller that is a quiescent-epoch reader (not holding the turn). Native
 * state is only touched under the registry gate and the CS's own recursive
 * mutex, exactly like se_win_enter/se_win_leave; guest bytes are written the
 * way every guest lane writes memory. Returns SE_CS_LANE_FALLBACK with NO
 * state changed when the operation would block, the CS is unknown/pinned out,
 * or the leave is not owned (the exclusive path then reproduces the original
 * outcome and error); otherwise the SeCpu error/status of the genuine return. */
/* SE64_LANE_V3=1 (lane_v3_64.h): extra lane imports; tests may reset the cached decision. */
static int se_lane3_cache64=-1;
static inline int se_lane3_enabled64(void){
 int v=__atomic_load_n(&se_lane3_cache64,__ATOMIC_ACQUIRE);
 if(v<0){const char*e=getenv("SE64_LANE_V3");v=e&&e[0]=='1'&&!e[1];__atomic_store_n(&se_lane3_cache64,v,__ATOMIC_RELEASE);}
 return se64_livectl_switch_read64(&se64_livectl_lane_v364,v); /* livectl64.h live override */
}
static inline int se_execution_cs_lane64(SeCpu*c,SeExecutionTurn*t,SeWin*w,int leave){
 if(!t||!w||t->held||t->import_depth||!t->parallel||!t->epoch_active||c->error)return SE_CS_LANE_FALLBACK;
 uint64_t address=c->r[1];
 if(address&7)return SE_CS_LANE_FALLBACK;
 SeWinCs*p=se_win_cs_pin(w,address);if(!p)return SE_CS_LANE_FALLBACK;
 if(!leave){
  if(pthread_mutex_trylock(&p->mutex)){
   /* v3: a contended Enter waits as a NON-reader (epoch paused) instead of draining every lane for the exclusive path.
    * The pin stays held while blocked, exactly like the exclusive path's native wait. */
   if(!se_lane3_enabled64()){se_win_cs_unpin(w,p);return SE_CS_LANE_FALLBACK;}
   se_execution_epoch_pause64(t);int lrc=pthread_mutex_lock(&p->mutex);se_execution_epoch_resume64(t);
   if(lrc){se_win_cs_unpin(w,p);return c->error=SE_TARGET;}
  }
  pthread_mutex_lock(&w->gate);p->owner=pthread_self();p->guest_owner=(uint32_t)(w->thread_id?w->thread_id(w->context):se_win_tid());++p->depth;se_win_cs_fields(c,p);--p->inflight;pthread_mutex_unlock(&w->gate);
 }else{
  pthread_mutex_lock(&w->gate);
  if(!p->depth||!pthread_equal(p->owner,pthread_self())){--p->inflight;pthread_mutex_unlock(&w->gate);return SE_CS_LANE_FALLBACK;}
  --p->depth;se_win_cs_fields(c,p);pthread_mutex_unlock(&w->gate);
  int rc=pthread_mutex_unlock(&p->mutex);se_win_cs_unpin(w,p);if(rc)return c->error=SE_TARGET;
 }
 if(c->error)return c->error;
 return se_crt_return(c,0);
}
/* Lane-local WaitForSingleObject(Ex, non-alertable) on a semaphore or event
 * handle. The slow protocol leaves and re-enters the EXCLUSIVE turn around the
 * native wait (two stop-the-world drains per wake); a lane only leaves the
 * epoch while blocked and rejoins as a reader. Registries are used under their
 * own gates exactly like se_execution_wait_import_scaled; the TEB LastError
 * and the genuine return are written the way any guest lane writes memory.
 * Thread/mutex/other handles and alertable waits fall back untouched. */
static inline int se_execution_wait_lane64(SeCpu*c,SeExecutionTurn*t,SeEvents*events,SeSemaphores*sems,const SeTimeScale64*scale,int ex){
 if(!t||t->held||t->import_depth||!t->parallel||!t->epoch_active||c->error)return SE_CS_LANE_FALLBACK;
 uint64_t handle=c->r[1];uint32_t ms=(uint32_t)c->r[2];
 if(ex&&(uint32_t)c->r[8])return SE_CS_LANE_FALLBACK; /* alertable: APC delivery stays on the full path */
 int is_sem=se_sem_range(handle),is_event=se_event_range(handle);
 if(!is_sem&&!is_event)return SE_CS_LANE_FALLBACK;
 if(!se_crt_ptr_fast64(c,c->r[4],8,0)){c->error=0;return SE_CS_LANE_FALLBACK;}
 ms=se_time_scale_timeout_dword64(scale,ms);
 SeCpu native={0};native.last_error=c->last_error;
 se_execution_epoch_pause64(t);
 uint32_t result=is_sem?se_sem_wait_close(&native,sems,SE_SEM_WAIT,handle,ms):se_event_operation(&native,events,SE_EVENT_WAIT,handle,ms);
 se_execution_epoch_resume64(t);
 if(native.error)return c->error=native.error;
 if(native.last_error!=c->last_error)se_win_error(c,native.last_error);
 if(c->error)return c->error;
 return se_crt_return(c,result);
}
/* Lane-local SetEvent / ResetEvent / ReleaseSemaphore on registry handles. The
 * registries serialize under their own gates; the only guest effects are the
 * optional previous-count store and the genuine return, exactly the effects of
 * se_event_import / se_sem_import. A serial-only turn handoff after waking a
 * waiter is meaningless for lanes (waiters rejoin on their own). */
static inline int se_execution_signal_lane64(SeCpu*c,SeExecutionTurn*t,SeEvents*events,SeSemaphores*sems,unsigned op){
 if(!t||t->held||t->import_depth||!t->parallel||!t->epoch_active||c->error)return SE_CS_LANE_FALLBACK;
 uint64_t handle=c->r[1];
 if(op==SE_EVENT_SET||op==SE_EVENT_RESET){if(!se_event_range(handle))return SE_CS_LANE_FALLBACK;}
 else if(!se_sem_range(handle))return SE_CS_LANE_FALLBACK;
 if(!se_crt_ptr_fast64(c,c->r[4],8,0)){c->error=0;return SE_CS_LANE_FALLBACK;}
 if(op==SE_EVENT_SET||op==SE_EVENT_RESET)return se_event_import(c,events,op);
 return se_sem_import(c,sems,SE_SEM_RELEASE);
}
/* Gate shared by lane imports whose whole effect is on the calling CPU only
 * (GetLastError, GetCurrentThreadId, GetCurrentProcessId): a guest lane that is
 * an epoch reader, not inside another import, with no pending error. */
static inline int se_execution_lane_pure_ok64(const SeCpu*c,const SeExecutionTurn*t){
 return t&&!t->held&&!t->import_depth&&t->parallel&&t->epoch_active&&!c->error;
}
/* Provider ABI thunks (thunks.txt) served as lanes when SE64_LANE_IMPORTS=1. */
#define SE_LANE_THUNK_SETEVENT UINT64_C(0x7001000020)
#define SE_LANE_THUNK_RESETEVENT UINT64_C(0x7001000030)
#define SE_LANE_THUNK_RELEASESEM UINT64_C(0x7001000820)
#define SE_LANE_THUNK_LEAVE_CS UINT64_C(0x7001000250)
#define SE_LANE_THUNK_ENTER_CS UINT64_C(0x7001000260)
#define SE_LANE_THUNK_WFSO UINT64_C(0x7001000810)
#define SE_LANE_THUNK_WFSOEX UINT64_C(0x7001000040)
static inline int se_execution_lane_dispatch64(SeCpu*c,SeExecutionTurn*t,uint64_t target,SeWin*w,SeEvents*events,SeSemaphores*sems,const SeTimeScale64*scale){
 switch(target){
 case SE_LANE_THUNK_ENTER_CS:return se_execution_cs_lane64(c,t,w,0);
 case SE_LANE_THUNK_LEAVE_CS:return se_execution_cs_lane64(c,t,w,1);
 case SE_LANE_THUNK_WFSO:return se_execution_wait_lane64(c,t,events,sems,scale,0);
 case SE_LANE_THUNK_WFSOEX:return se_execution_wait_lane64(c,t,events,sems,scale,1);
 case SE_LANE_THUNK_SETEVENT:return se_execution_signal_lane64(c,t,events,sems,SE_EVENT_SET);
 case SE_LANE_THUNK_RESETEVENT:return se_execution_signal_lane64(c,t,events,sems,SE_EVENT_RESET);
 case SE_LANE_THUNK_RELEASESEM:return se_execution_signal_lane64(c,t,events,sems,SE_SEM_RELEASE);
 default:return SE_CS_LANE_FALLBACK;}
}
/* Acquire the native recursive CS without holding up the guest owner. Guest
 * bookkeeping is performed only while holding the execution turn.
 * Default (se_execution_cs_retain_enabled64): an UNCONTENDED acquisition takes
 * the real native mutex while the caller still owns the turn, so no guest CPU
 * can be admitted between the caller's last guest store and its acquisition.
 * The attempt is confined to CS objects with no other in-flight native
 * operation (pin count 1 == our own pin), i.e. nobody else can be blocked on
 * or operating this object. A busy/recursively-pinned object, or an over-due
 * quantum, is never decided here: the pending yield stays where it was (the
 * next guest safepoint after the import returns) and a real contention uses
 * the unchanged release-turn -> block -> reacquire-turn protocol below.
 * SE64_CS_RETAIN_TURN=0 restores the old always-release order for A/B. */
static inline int se_execution_enter_cs(SeCpu*c,SeExecutionTurn*turn,SeWin*w,uint64_t address){
 if(!turn->held)return c->error=SE_TARGET;
 SeWinCs*p=se_win_cs_pin(w,address);if(!p)return c->error=SE_TARGET;
 int rc=EBUSY,acquired=0;SeExecution*process=turn->process;
 if(process&&!process->quantum_deferred&&se_execution_cs_retain_enabled64()){
  /* The native-operation pin prevents deletion while the turn is released.
   * Do not barge past a known pinned native CS operation. Other guest tickets
   * keep their FIFO/priority positions until this holder's normal safepoint;
   * uncontended EnterCriticalSection is not an extra scheduling quantum. */
  pthread_mutex_lock(&w->gate);
  if(p->inflight==1){rc=pthread_mutex_trylock(&p->mutex);acquired=!rc;}
  pthread_mutex_unlock(&w->gate);
 }
 if(!acquired){
  if(se_execution_leave(turn)){se_win_cs_unpin(w,p);return c->error=SE_TARGET;}
  rc=pthread_mutex_lock(&p->mutex);
  if(se_execution_native_wake_enter64(turn)){if(!rc)pthread_mutex_unlock(&p->mutex);se_win_cs_unpin(w,p);return c->error=SE_TARGET;}
  se_execution_refresh(c,turn);
  if(rc){se_win_cs_unpin(w,p);return c->error=SE_TARGET;}
 }else se_execution_refresh(c,turn);
 pthread_mutex_lock(&w->gate);p->owner=pthread_self();p->guest_owner=(uint32_t)(w->thread_id?w->thread_id(w->context):se_win_tid());++p->depth;se_win_cs_fields(c,p);--p->inflight;pthread_mutex_unlock(&w->gate);return c->error;
}
static inline int se_execution_sleep_cv(SeCpu*c,SeExecutionTurn*turn,SeWin*w,uint64_t cv_address,uint64_t cs_address,uint32_t ms){
 if(!turn->held)return c->error=SE_TARGET,0;
 SeWinCv*cv=se_win_cv(c,w,cv_address,1);if(!cv)return 0;
 SeWinCs*cs=se_win_cs_pin(w,cs_address);if(!cs)return c->error=SE_TARGET,0;
 struct timespec end;if(ms!=UINT32_MAX){if(clock_gettime(CLOCK_MONOTONIC,&end)){se_win_cs_unpin(w,cs);c->error=SE_TARGET;return 0;}end.tv_sec+=ms/1000;end.tv_nsec+=(long)(ms%1000)*1000000;if(end.tv_nsec>=1000000000){++end.tv_sec;end.tv_nsec-=1000000000;}}
 pthread_mutex_lock(&w->gate);
 if(cs->depth!=1||!pthread_equal(cs->owner,pthread_self())){--cs->inflight;pthread_mutex_unlock(&w->gate);se_win_error(c,87);return 0;}
 cs->depth=0;se_win_cs_fields(c,cs);pthread_mutex_unlock(&w->gate);
 if(se_execution_leave(turn)){
  pthread_mutex_lock(&w->gate);cs->depth=1;se_win_cs_fields(c,cs);--cs->inflight;pthread_mutex_unlock(&w->gate);c->error=SE_TARGET;return 0;
 }
 int rc=ms==UINT32_MAX?pthread_cond_wait(&cv->condition,&cs->mutex):SE64_OS_COND_TIMEDWAIT_MONOTONIC(&cv->condition,&cs->mutex,&end);
 /* A failed turn reacquire is terminal. Keep the pin: the native CS is
  * reacquired but guest ownership cannot be published without the turn. */
 if(se_execution_native_wake_enter64(turn)){c->error=SE_TARGET;return 0;}
 se_execution_refresh(c,turn);
 pthread_mutex_lock(&w->gate);cs->owner=pthread_self();cs->guest_owner=(uint32_t)(w->thread_id?w->thread_id(w->context):se_win_tid());cs->depth=1;se_win_cs_fields(c,cs);--cs->inflight;pthread_mutex_unlock(&w->gate);
 if(rc==ETIMEDOUT){se_win_error(c,1460);return 0;}if(rc){c->error=SE_TARGET;return 0;}return 1;
}
/* Import -> turn behaviour audit ("effect first, yield afterwards"):
 *  - EnterCriticalSection: retained uncontended acquisition, effect before any
 *    hand-off (se_execution_enter_cs); contended keeps the real wait protocol.
 *  - TryEnterCriticalSection / LeaveCriticalSection: never release the turn in
 *    the import path (se_win_import -> se_win_enter/leave), so their effect is
 *    already first; verified by check_cs_effect_first64.c.
 *  - SetEvent/ReleaseSemaphore/ReleaseMutex: effect first; the driver's
 *    optional se_execution_handoff(...,1) is the yield AFTER the effect.
 *  - Interlocked*: pure register/memory helpers, no turn interaction.
 *  - Only genuinely blocking imports release the turn BEFORE their effect:
 *    WaitForSingleObject(Ex), Sleep(ms>0), SleepConditionVariableCS.
 *  - Sleep(0)/SwitchToThread: the yield IS the effect; with SE64_SLEEP0_BACKOFF
 *    the caller naps with the turn released and re-queues asynchronously. */
static inline int se_execution_win_import(SeCpu*c,SeExecutionTurn*turn,SeWin*w,unsigned api){
 if(!turn->held)return c->error=SE_TARGET;
 if(api!=SE_WIN_ENTER_CS&&api!=SE_WIN_SLEEP_CV)return se_win_import(c,w,api);
 uint64_t a=se_winarg(c,0),b=se_winarg(c,1);uint32_t ms=api==SE_WIN_SLEEP_CV?(uint32_t)se_winarg(c,2):0;uint32_t result=0;if(c->error)return c->error;
 if(api==SE_WIN_ENTER_CS)se_execution_enter_cs(c,turn,w,a);else result=se_execution_sleep_cv(c,turn,w,a,b,ms);
 if(c->error)return c->error;return se_crt_return(c,result);
}
#endif
