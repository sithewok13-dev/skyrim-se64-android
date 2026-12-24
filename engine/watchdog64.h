#ifndef SE64_WATCHDOG64_H
#define SE64_WATCHDOG64_H
/* Opt-in diagnostic watchdog and synchronization trace. Snapshots are racy and
 * read-only; all guest-visible state is left untouched. */
#include <stdio.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <inttypes.h>
#include <sys/syscall.h>
#include "runtime.h"
#include "win64.h"
#include "guest_threads.h"
#include "events.h"
#include "semaphore.h"
#include "nt_diag64.h" /* arm N3i watch line: holder "what it is doing" rows (weak, off by default) */
#define SE64_SYNC_RING 4096
#define SE64_SYNC_HANDLES 2048
#define SE64_WATCH_MEM_RANGES 16
#define SE64_WATCH_MEM_BYTES 4096
typedef struct {uint64_t handle,release,set,reset,wait_in,wait_out,create;}Se64SyncCount;
typedef struct {uint64_t seq,rip,tid,timeout,result,handle[64];uint32_t kind,n,amount,previous;}Se64SyncEvent;
typedef struct {pthread_mutex_t gate;int enabled,monitor;uint64_t next;unsigned count;Se64SyncCount handles[SE64_SYNC_HANDLES];Se64SyncEvent ring[SE64_SYNC_RING];uint64_t mem_addr[SE64_WATCH_MEM_RANGES];size_t mem_len[SE64_WATCH_MEM_RANGES];unsigned mem_count;const SeCpu*cpu;SeEvents*events;SeSemaphores*sems;}Se64SyncTrace;
static Se64SyncTrace se64_sync_trace={.gate=PTHREAD_MUTEX_INITIALIZER};
enum {SE64_SYNC_CREATE_SEM=1,SE64_SYNC_CREATE_EVENT,SE64_SYNC_RELEASE_SEM,SE64_SYNC_SET_EVENT,SE64_SYNC_RESET_EVENT,SE64_SYNC_WAIT_IN,SE64_SYNC_WAIT_OUT};
static inline Se64SyncCount*se64_sync_count_locked(uint64_t h){for(unsigned i=0;i<se64_sync_trace.count;++i)if(se64_sync_trace.handles[i].handle==h)return &se64_sync_trace.handles[i];if(se64_sync_trace.count==SE64_SYNC_HANDLES)return NULL;Se64SyncCount*p=&se64_sync_trace.handles[se64_sync_trace.count++];memset(p,0,sizeof(*p));p->handle=h;return p;}
static inline uint64_t se64_sync_tid(const SeCpu*c){if(!c||!c->gs_base)return 0;SeCpu t=*c;t.error=0;return se_load(&t,c->gs_base+0x48,8);}
static inline void se64_sync_record_at(const SeCpu*c,uint64_t rip,uint32_t kind,const uint64_t*handles,unsigned n,uint64_t timeout,uint64_t result,uint32_t amount,uint32_t previous){if(!se64_sync_trace.enabled)return;pthread_mutex_lock(&se64_sync_trace.gate);Se64SyncEvent*e=&se64_sync_trace.ring[se64_sync_trace.next++%SE64_SYNC_RING];memset(e,0,sizeof(*e));e->seq=se64_sync_trace.next;e->rip=rip;e->tid=se64_sync_tid(c);e->kind=kind;e->timeout=timeout;e->result=result;e->amount=amount;e->previous=previous;e->n=n>64?64:n;for(unsigned i=0;i<e->n;++i){e->handle[i]=handles[i];Se64SyncCount*p=se64_sync_count_locked(handles[i]);if(p){switch(kind){case SE64_SYNC_CREATE_SEM:case SE64_SYNC_CREATE_EVENT:++p->create;break;case SE64_SYNC_RELEASE_SEM:++p->release;break;case SE64_SYNC_SET_EVENT:++p->set;break;case SE64_SYNC_RESET_EVENT:++p->reset;break;case SE64_SYNC_WAIT_IN:++p->wait_in;break;case SE64_SYNC_WAIT_OUT:++p->wait_out;break;}}}pthread_mutex_unlock(&se64_sync_trace.gate);}
static inline void se64_sync_record(const SeCpu*c,uint32_t kind,const uint64_t*handles,unsigned n,uint64_t timeout,uint64_t result,uint32_t amount,uint32_t previous){se64_sync_record_at(c,c?c->rip:0,kind,handles,n,timeout,result,amount,previous);}
static inline void se64_sync_watch_mem(const char*spec){if(!spec||!*spec)return;char*copy=strdup(spec);if(!copy)return;char*save=NULL;for(char*p=strtok_r(copy,",",&save);p&&se64_sync_trace.mem_count<SE64_WATCH_MEM_RANGES;p=strtok_r(NULL,",",&save)){char*colon=strchr(p,':');if(!colon)continue;*colon++=0;char*end1,*end2;uint64_t a=strtoull(p,&end1,0),n=strtoull(colon,&end2,0);if(*end1||*end2||!n)continue;if(n>SE64_WATCH_MEM_BYTES)n=SE64_WATCH_MEM_BYTES;unsigned i=se64_sync_trace.mem_count++;se64_sync_trace.mem_addr[i]=a;se64_sync_trace.mem_len[i]=(size_t)n;}free(copy);}
static inline void se64_sync_dump(void){if(!se64_sync_trace.enabled)return;pthread_mutex_lock(&se64_sync_trace.gate);uint64_t total=se64_sync_trace.next,first=total>SE64_SYNC_RING?total-SE64_SYNC_RING:0;fprintf(stderr,"sync_trace begin events=%" PRIu64 " retained=%" PRIu64 "\n",total,total-first);for(uint64_t s=first;s<total;++s){Se64SyncEvent*e=&se64_sync_trace.ring[s%SE64_SYNC_RING];fprintf(stderr,"sync_event seq=%" PRIu64 " kind=%u rip=0x%" PRIx64 " tid=%" PRIu64 " timeout=%" PRIu64 " result=0x%" PRIx64 " amount=%u previous=%u handles=",e->seq,e->kind,e->rip,e->tid,e->timeout,e->result,e->amount,e->previous);for(unsigned i=0;i<e->n;++i)fprintf(stderr,"%s0x%" PRIx64,i?",":"",e->handle[i]);fputc('\n',stderr);}for(unsigned i=0;i<se64_sync_trace.count;++i){Se64SyncCount*p=&se64_sync_trace.handles[i];fprintf(stderr,"sync_counts handle=0x%" PRIx64 " create=%" PRIu64 " release=%" PRIu64 " set=%" PRIu64 " reset=%" PRIu64 " wait_in=%" PRIu64 " wait_out=%" PRIu64 "\n",p->handle,p->create,p->release,p->set,p->reset,p->wait_in,p->wait_out);}pthread_mutex_unlock(&se64_sync_trace.gate);}
static inline void se64_sync_exit(void){se64_sync_dump();}
typedef struct{const SeCpu*main_cpu;SeGuestThreads*threads;SeWin*win;unsigned period;long main_tid;}Se64Watch;
static Se64Watch se64_watch_ctx;
/* livectl64.h live period override (seconds; 0 = the boot SE64_WATCH_S period);
 * same weak-unified-global convention as se64_perf_period_live64. */
__attribute__((weak,visibility("default"))) unsigned se64_watch_period_live64=0;
static int se64_watch_started64;
static void se64_watch_dump(const char*who,unsigned idx,unsigned id,const SeCpu*src){SeCpu t;memcpy(&t,src,sizeof t);t.error=0;unsigned shown=0;fprintf(stderr,"watch %s idx=%u id=%u steps=%llu rip=0x%llx rsp=0x%llx rcx=0x%llx rdx=0x%llx err=%d stack=",who,idx,id,(unsigned long long)t.steps,(unsigned long long)t.rip,(unsigned long long)t.r[4],(unsigned long long)t.r[1],(unsigned long long)t.r[2],src->error);for(unsigned k=0;k<768&&shown<32;++k){uint64_t v=se_load(&t,t.r[4]+8*(uint64_t)k,8);if(t.error)break;if(v>=UINT64_C(0x140001000)&&v<UINT64_C(0x141800000)){fprintf(stderr,"%s0x%llx",shown?",":"",(unsigned long long)v);++shown;}}fputc('\n',stderr);}
static inline void se64_sync_tick(const SeCpu*cpu,SeEvents*events,SeSemaphores*sems){if(!se64_sync_trace.monitor)return;pthread_mutex_lock(&sems->gate);for(unsigned i=0;i<sems->count;++i){SeSemaphore*p=&sems->objects[i];if(p->active)fprintf(stderr,"watch semaphore handle=0x%llx count=%u max=%u waiters=%u\n",(unsigned long long)se_sem_handle(i,p->gen),p->count,p->maximum,p->waiters);}pthread_mutex_unlock(&sems->gate);pthread_mutex_lock(&events->gate);for(unsigned i=0;i<events->count;++i){SeEvent*p=&events->events[i];if(p->active)fprintf(stderr,"watch event handle=0x%llx state=%u manual=%u waiters=%u\n",(unsigned long long)se_event_handle(i,p->gen),p->signaled,p->manual,p->waiters);}pthread_mutex_unlock(&events->gate);for(unsigned i=0;i<se64_sync_trace.mem_count;++i){uint64_t a=se64_sync_trace.mem_addr[i];size_t n=se64_sync_trace.mem_len[i];SeCpu t=*cpu;t.error=0;fprintf(stderr,"watch memory address=0x%llx length=%zu bytes=",(unsigned long long)a,n);for(size_t j=0;j<n;++j){uint8_t b=(uint8_t)se_load(&t,a+j,1);if(t.error){fprintf(stderr,"<fault>");break;}fprintf(stderr,"%02x",b);}fputc('\n',stderr);}}
/* arm N3i (root 2026-11-14): the TURN line - which host thread holds the serialized process
 * turn, which guest it runs, and what it is doing. The holder is resolved through the
 * process owner (set at admission, kept across lazy NT holds): a child slot's native thread
 * identifies guest id + host tid at once; anything else holding is main (tid captured once at
 * watch arming). "Doing" = the import call-out depth plus, while the diagnostic is compiled
 * in, that host tid's accumulated category split and top import (rows are only written with
 * the switch on; a row that never appeared prints held_ms=0). Racy read-only snapshot, same
 * law as the main/child/cs lines: the pre-8aef97e4 deadlock (holder pinned in a turn-free
 * CS wait while the save-load leaver starved on the turn) was exactly this blind spot. */
static void se64_watch_turn_what(long tid){
    SeNtDiagRow64 *r=0;
    for(unsigned k=0;k<SE64_NTDIAG_ROWS64;++k)if(__atomic_load_n(&se_ntdiag_rows64[k].tid,__ATOMIC_RELAXED)==tid){r=&se_ntdiag_rows64[k];break;}
    if(!r){fputc('\n',stderr);return;}
    /* R21 ntdiag2: hold time by ACQUIRING reason (the window split the ntdiag_sum line prints) */
    unsigned top=0;for(unsigned k=1;k<SE64_NTDIAG_TOP64;++k)if(r->top[k].n&&r->top[k].ns>r->top[top].ns)top=k;
    fprintf(stderr," held_ms=%llu acq=%llu top_kind=%s:%llu top_ms=%llu top_key=0x%llx",
            (unsigned long long)(r->held_ns/1000000u),(unsigned long long)r->acq,
            se_ntdiag_kind_name64(r->top[top].kind),(unsigned long long)(r->kind_ns[r->top[top].kind]/1000000u),
            (unsigned long long)(r->top[top].ns/1000000u),(unsigned long long)r->top[top].key);
    if(r->top[top].n){const char*dll="?";const char*name=se_ntdiag_imp_name64(r->top[top].key,&dll);fprintf(stderr," %s!%s",dll,name);}
    fputc('\n',stderr);
}
static void se64_watch_turn_line(const Se64Watch*w){
    const SeCpu *mc=w->main_cpu;
    SeExecutionTurn *mt=mc?(SeExecutionTurn*)mc->execution_context:0;
    SeExecution *px=mt?mt->process:0;
    pthread_t owner=px?__atomic_load_n(&px->owner,__ATOMIC_RELAXED):(pthread_t)0;
    unsigned holders=0;
    if(owner!=(pthread_t)0){
        pthread_mutex_lock(&w->threads->native.gate);
        for(unsigned i=0;i<w->threads->native.count;++i){
            SeThread*p=&w->threads->native.objects[i];
            if(p->finished||!pthread_equal(owner,p->native))continue;
            SeGuestThreadSlot*s=&w->threads->slots[i];
            ++holders;
            fprintf(stderr,"watch turn holder=child idx=%u holder_tid=%ld guest_id=%u import_depth=%u parallel=%d",
                    i,(long)p->native_tid,p->id,s->turn.import_depth,s->turn.parallel);
            se64_watch_turn_what((long)p->native_tid);
        }
        pthread_mutex_unlock(&w->threads->native.gate);
        if(!holders&&mt->held){ /* the frame/main turn: no registry slot to name it */
            ++holders;
            fprintf(stderr,"watch turn holder=main holder_tid=%ld guest_id=0 import_depth=%u parallel=%d",
                    w->main_tid,mt->import_depth,mt->parallel);
            se64_watch_turn_what(w->main_tid);
        }
    }
    fprintf(stderr,"watch turn holders=%u waiters=%u\n",holders,px?__atomic_load_n(&px->waiters,__ATOMIC_RELAXED):0u);
}
static void se64_watch_once(const Se64Watch*w){if(w->main_cpu)se64_watch_dump("main",0,0,w->main_cpu);pthread_mutex_lock(&w->threads->native.gate);for(unsigned i=0;i<w->threads->native.count;++i){SeThread*p=&w->threads->native.objects[i];if(!p->finished)se64_watch_dump("child",i,p->id,&w->threads->slots[i].cpu);}pthread_mutex_unlock(&w->threads->native.gate);pthread_mutex_lock(&w->win->gate);for(unsigned i=0;i<w->win->cs_count;++i){const SeWinCs*q=se_win_cs_at(w->win,i);if(q->depth||q->inflight||q->native_waiters)fprintf(stderr,"watch cs address=0x%llx owner=%u depth=%u inflight=%u native_waiters=%u active=%d\n",(unsigned long long)q->address,(unsigned)q->guest_owner,(unsigned)q->depth,(unsigned)q->inflight,(unsigned)q->native_waiters,(int)q->active);}pthread_mutex_unlock(&w->win->gate);se64_watch_turn_line(w);se64_sync_tick(w->main_cpu,se64_sync_trace.events,se64_sync_trace.sems);fflush(stderr);}
static void*se64_watch_thread(void*arg){const Se64Watch*w=arg;for(;;){unsigned live=(unsigned)__atomic_load_n(&se64_watch_period_live64,__ATOMIC_ACQUIRE);sleep(live?live:w->period);se64_watch_once(w);}return NULL;}
/* Late/live arming (livectl64.h; also the body of se64_watch_start_sync_impl):
 * starts the detached watchdog thread when it is not running yet, or changes
 * the dump period of the running one. Returns 1 when it runs afterwards, 0
 * when refused (period 0 or > 86400, or a LATE start without the cpu/registry
 * pointers). Snapshots stay racy and read-only; the thread never takes the
 * guest turn. Boot start and the livectl poller's creation happen in one
 * thread, so the started flag needs no lock. */
static inline int se64_watch_apply_period64(const SeCpu*main_cpu,SeGuestThreads*threads,SeWin*win,unsigned period){
 if(!period||period>86400u)return 0;
 if(__atomic_load_n(&se64_watch_started64,__ATOMIC_ACQUIRE)){__atomic_store_n(&se64_watch_period_live64,period,__ATOMIC_RELEASE);return 1;}
 if(!main_cpu&&!threads&&!win)return 0;
 se64_watch_ctx=(Se64Watch){main_cpu,threads,win,period,(long)SE64_OS_GETTID()};
 pthread_t th;
 if(pthread_create(&th,NULL,se64_watch_thread,&se64_watch_ctx))return 0;
 pthread_detach(th);
 __atomic_store_n(&se64_watch_started64,1,__ATOMIC_RELEASE);
 __atomic_store_n(&se64_watch_period_live64,period,__ATOMIC_RELEASE);
 return 1;
}
static int se64_watch_start_sync_impl(const SeCpu*main_cpu,SeGuestThreads*threads,SeWin*win){const char*e=getenv("SE64_WATCH_S");unsigned long n=e?strtoul(e,NULL,10):0;if(!n||n>86400u)return 0;return se64_watch_apply_period64(main_cpu,threads,win,(unsigned)n);}
static int se64_watch_start(const SeCpu*cpu,SeGuestThreads*threads,SeWin*win){se64_sync_trace.monitor=0;se64_sync_trace.events=NULL;se64_sync_trace.sems=NULL;return se64_watch_start_sync_impl(cpu,threads,win);}
static int se64_watch_start_sync(const SeCpu*cpu,SeGuestThreads*threads,SeWin*win,SeEvents*events,SeSemaphores*sems){const char*e=getenv("SE64_SYNC_TRACE");se64_sync_trace.enabled=e&&!strcmp(e,"1");const char*w=getenv("SE64_WATCH_S");se64_sync_trace.monitor=se64_sync_trace.enabled||(w&&strtoul(w,NULL,10)>0);se64_sync_trace.cpu=cpu;se64_sync_trace.events=events;se64_sync_trace.sems=sems;if(se64_sync_trace.monitor)se64_sync_watch_mem(getenv("SE64_WATCH_MEM"));if(se64_sync_trace.enabled)atexit(se64_sync_exit);return se64_watch_start_sync_impl(cpu,threads,win);}
#endif
