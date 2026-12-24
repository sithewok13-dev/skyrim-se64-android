/* Native pthread-backed Win64 startup synchronization and export registry.
 * Registry handles are opaque guest tokens, never host pointers/PE modules.
 * Only the declared APIs are implemented; no Windows DLL code is executed.
 * Guest CS layout is 40 bytes on AMD64. Private Windows debug/waiter fields,
 * exceptions and arbitrary DLL loading are not emulated.
 */
#ifndef SE64_WIN64_H
#define SE64_WIN64_H
#include <pthread.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include <limits.h>
#include <stdlib.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
#include "crt.h"
#include "time_scale64.h"
#define SE_WIN_MODULE UINT64_C(0x7100000000)
enum {SE_WIN_INIT_CS,SE_WIN_ENTER_CS,SE_WIN_LEAVE_CS,SE_WIN_TRY_CS,
      SE_WIN_INIT_CV,SE_WIN_SLEEP_CV,SE_WIN_WAKE_ALL,SE_WIN_WAKE_ONE,
      SE_WIN_MODULE_W,SE_WIN_PROC,SE_WIN_GET_ERROR,SE_WIN_SET_ERROR,SE_WIN_SET_EXCEPTION_FILTER,SE_WIN_INIT_CS_VOID,SE_WIN_DELETE_CS};
enum {SE_WIN_INIT_CS_EX=16};
/* The cold startup profile presents the same eight guest CPUs to both
 * GetSystemInfo and GetLogicalProcessorInformation. This is a declared guest
 * compatibility profile, independent of the physical host CPU count. */
#define SE_WIN_DECLARED_LOGICAL_PROCESSORS64 8u
enum {SE_WIN_GET_LOGICAL_PROCESSOR_INFORMATION=15};
enum {SE_WIN_MAX_OBJECTS=128,SE_WIN_CS_CEILING=16384,SE_WIN_MAX_EXPORTS=32,SE_WIN_CS_HASH=32768};
/* Nodes containing native mutexes never move. The embedded cold-start nodes
 * preserve the prefix layout; later nodes are individually owned allocations. */
typedef struct SeWinCs {uint64_t address;pthread_mutex_t mutex;pthread_t owner;unsigned depth;uint32_t guest_owner;unsigned active,inflight;unsigned native_waiters,index;struct SeWinCs *next_free;} SeWinCs;
#ifndef SE_WIN_CS_CALLOC64
#define SE_WIN_CS_CALLOC64(n,s) calloc((n),(s))
#endif
#ifndef SE_WIN_CS_FREE64
#define SE_WIN_CS_FREE64(p) free(p)
#endif
typedef struct {uint64_t address;pthread_cond_t condition;} SeWinCv;
typedef struct {const char *name;uint64_t address;} SeWinExport;
typedef struct {
    pthread_mutex_t gate;
    SeWinCs cs[SE_WIN_CS_CEILING];SeWinCv cv[SE_WIN_MAX_OBJECTS];
    SeWinExport exports[SE_WIN_MAX_EXPORTS];unsigned cs_count,cv_count,export_count,cs_capacity;
    uint32_t logical_processor_count;
    /* Index/pointer metadata may move under gate; native mutex nodes cannot.
     * CS_CEILING is a legacy inline-storage size / embedding reserve hint,
     * never a limit. Hashing retains full guest addresses. */
    SeWinCs **cs_overflow,*cs_free_head;
    uint64_t cs_hash_initial[SE_WIN_CS_HASH],*cs_hash;
    size_t cs_hash_capacity,cs_hash_used;
    unsigned cs_free_count;
    uint64_t image_base;
    uint64_t unhandled_filter; /* registration only; SEH delivery remains unsupported */
    void *context;
    uint64_t (*thread_id)(void *); /* optional, consistent with GetCurrentThreadId provider */
    const struct SeTimeScale64 *time_scale; /* optional guest time dilation; NULL = identity */
} SeWin;
static inline int se_win_setup(SeWin *w,uint64_t image){
    memset(w,0,sizeof(*w));w->image_base=image;w->cs_capacity=SE_WIN_MAX_OBJECTS;
    w->cs_hash=w->cs_hash_initial;w->cs_hash_capacity=SE_WIN_CS_HASH;
    w->logical_processor_count=SE_WIN_DECLARED_LOGICAL_PROCESSORS64;return pthread_mutex_init(&w->gate,NULL);
}
/* gate held for all indexed access; operators retain the node, not this table. */
static inline SeWinCs *se_win_cs_at(SeWin*w,unsigned index){
    return index<SE_WIN_CS_CEILING?&w->cs[index]:w->cs_overflow[index-SE_WIN_CS_CEILING];
}
static inline size_t se_win_cs_slot(uint64_t address,size_t capacity){
    uint64_t h=address;h^=h>>33;h*=UINT64_C(0xff51afd7ed558ccd);h^=h>>33;
    return (size_t)h&(capacity-1);
}
/* Prepare all fallible metadata allocations before publication. Rehashing also
 * removes tombstones so repeated Delete/Init with new addresses stays bounded
 * by the peak simultaneously allocated registry, not lifetime init count. */
static inline int se_win_cs_reserve_locked(SeWin*w,unsigned capacity,int rehash){
    size_t hn=w->cs_hash_capacity;
    while(hn/2<capacity){if(hn>SIZE_MAX/2/sizeof(uint64_t))return 0;hn*=2;}
    SeWinCs **slots=NULL;uint64_t *hash=NULL;
    if(capacity>w->cs_capacity&&capacity>SE_WIN_CS_CEILING){
        size_t count=(size_t)capacity-SE_WIN_CS_CEILING;
        if(count>SIZE_MAX/sizeof(*slots))return 0;
        slots=SE_WIN_CS_CALLOC64(count,sizeof(*slots));if(!slots)return 0;
        if(w->cs_capacity>SE_WIN_CS_CEILING)memcpy(slots,w->cs_overflow,((size_t)w->cs_capacity-SE_WIN_CS_CEILING)*sizeof(*slots));
    }
    if(hn!=w->cs_hash_capacity||rehash){
        hash=SE_WIN_CS_CALLOC64(hn,sizeof(*hash));if(!hash){SE_WIN_CS_FREE64(slots);return 0;}
        for(unsigned i=0;i<w->cs_count;++i){SeWinCs*p=se_win_cs_at(w,i);if(p->active){
            size_t h=se_win_cs_slot(p->address,hn);while(hash[h])h=(h+1)&(hn-1);hash[h]=(uint64_t)i+1;
        }}
    }
    if(slots){SE_WIN_CS_FREE64(w->cs_overflow);w->cs_overflow=slots;}
    if(hash){if(w->cs_hash!=w->cs_hash_initial)SE_WIN_CS_FREE64(w->cs_hash);w->cs_hash=hash;w->cs_hash_capacity=hn;w->cs_hash_used=w->cs_count-w->cs_free_count;}
    if(capacity>w->cs_capacity)w->cs_capacity=capacity;
    return 1;
}
/* Backwards-compatible native reserve hint. Imports grow automatically; this
 * does not impose a guest-visible budget or change the CV/export registries. */
static inline int se_win_expand_cs(SeWin *w,unsigned capacity){
    int accepted=0;pthread_mutex_lock(&w->gate);
    if(capacity>w->cs_capacity)accepted=se_win_cs_reserve_locked(w,capacity,0);
    pthread_mutex_unlock(&w->gate);return accepted;
}
/* Call only after joined threads and no outstanding registry users. */
static inline int se_win_destroy(SeWin *w){
    for(unsigned i=0;i<w->cs_count;++i){SeWinCs*p=se_win_cs_at(w,i);if(p->active&&(p->depth||p->inflight))return EBUSY;}
    for(unsigned i=0;i<w->cv_count;++i){int x=pthread_cond_destroy(&w->cv[i].condition);if(x)return x;}
    for(unsigned i=0;i<w->cs_count;++i){SeWinCs*p=se_win_cs_at(w,i);if(p->active){int x=pthread_mutex_destroy(&p->mutex);if(x)return x;p->active=0;}}
    int rc=pthread_mutex_destroy(&w->gate);if(rc)return rc;
    for(unsigned i=SE_WIN_CS_CEILING;i<w->cs_count;++i)SE_WIN_CS_FREE64(se_win_cs_at(w,i));
    SE_WIN_CS_FREE64(w->cs_overflow);if(w->cs_hash!=w->cs_hash_initial)SE_WIN_CS_FREE64(w->cs_hash);
    w->cs_overflow=NULL;w->cs_hash=w->cs_hash_initial;return 0;
}
static inline int se_win_export(SeWin *w,const char *name,uint64_t address){
    if(w->export_count==SE_WIN_MAX_EXPORTS)return 0;
    w->exports[w->export_count++]=(SeWinExport){name,address};return 1;
}
static inline void se_win_error(SeCpu *c,uint32_t error){
    c->last_error=error;if(c->gs_base)se_crt_store4_fast64(c,c->gs_base+0x68,error);
}
static inline uint64_t se_win_tid(void){return (uint32_t)SE64_OS_GETTID();}
/* gate held */
static inline SeWinCs*se_win_cs_find(SeWin*w,uint64_t address){
    size_t mask=w->cs_hash_capacity-1;
    for(size_t h=se_win_cs_slot(address,w->cs_hash_capacity),n=0;n<w->cs_hash_capacity;h=(h+1)&mask,++n){uint64_t v=w->cs_hash[h];if(!v)return NULL;
        if(v!=UINT64_MAX){SeWinCs*p=se_win_cs_at(w,(unsigned)(v-1));if(p->active&&p->address==address)return p;}}
    return NULL;
}
static inline void se_win_cs_hash_insert(SeWin*w,uint64_t address,unsigned index){
    size_t h=se_win_cs_slot(address,w->cs_hash_capacity),mask=w->cs_hash_capacity-1;
    while(w->cs_hash[h]&&w->cs_hash[h]!=UINT64_MAX)h=(h+1)&mask;
    if(!w->cs_hash[h])++w->cs_hash_used;w->cs_hash[h]=(uint64_t)index+1;
}
static inline void se_win_cs_hash_erase(SeWin*w,uint64_t address,unsigned index){
    size_t mask=w->cs_hash_capacity-1;
    for(size_t h=se_win_cs_slot(address,w->cs_hash_capacity),n=0;n<w->cs_hash_capacity;h=(h+1)&mask,++n){uint64_t v=w->cs_hash[h];if(!v)return;if(v==(uint64_t)index+1){w->cs_hash[h]=UINT64_MAX;return;}}
}
static inline SeWinCs *se_win_cs(SeWin *w,uint64_t address){
    SeWinCs *result=NULL;pthread_mutex_lock(&w->gate);
    result=se_win_cs_find(w,address);
    pthread_mutex_unlock(&w->gate);return result;
}
/* Native operators pin under the registry gate before borrowing a mutex.
 * A pin spans native blocking, CV release/reacquire and execution-turn gaps.
 * se_win_cs alone remains a quiescent inspector, never an operator pin. */
static inline SeWinCs *se_win_cs_pin(SeWin*w,uint64_t address){
    SeWinCs*p=NULL;pthread_mutex_lock(&w->gate);
    {SeWinCs*q=se_win_cs_find(w,address);if(q&&q->inflight!=UINT32_MAX){p=q;++p->inflight;}}
    pthread_mutex_unlock(&w->gate);return p;
}
static inline void se_win_cs_unpin(SeWin*w,SeWinCs*p){pthread_mutex_lock(&w->gate);--p->inflight;pthread_mutex_unlock(&w->gate);}
static inline int se_win_delete_cs_import(SeCpu*c,SeWin*w){
    uint64_t address=se_winarg(c,0);if(c->error)return c->error;
    if(c->r[4]>UINT64_MAX-8)return c->error=SE_TARGET;
    if(!se_ptr(c,c->r[4],8,0))return c->error;
    if(address&7)return c->error=SE_ALIGNMENT;
    if(!se_ptr(c,address,40,1))return c->error;
    pthread_mutex_lock(&w->gate);SeWinCs*p=NULL;
    p=se_win_cs_find(w,address);
    if(!p||p->depth||p->inflight){pthread_mutex_unlock(&w->gate);return c->error=SE_TARGET;}
    int rc=pthread_mutex_destroy(&p->mutex);
    if(!rc){se_win_cs_hash_erase(w,address,p->index);p->active=0;p->next_free=w->cs_free_head;w->cs_free_head=p;++w->cs_free_count;} /* Guest bytes are dead until reinitialization. */
    pthread_mutex_unlock(&w->gate);if(rc)return c->error=SE_TARGET;
    return se_crt_return(c,c->r[0]); /* VOID: preserve RAX, consume real RET. */
}
static inline void se_win_cs_fields(SeCpu *c,SeWinCs *p){
    se_store(c,p->address+8,p->depth?p->depth-1:UINT32_MAX,4);
    se_store(c,p->address+12,p->depth,4);se_store(c,p->address+16,p->depth?p->guest_owner:0,8);
}
static inline int se_win_init_cs(SeCpu *c,SeWin *w,uint64_t address,uint32_t spin){
    if(address&7)return c->error=SE_ALIGNMENT,0;
    if(!se_ptr(c,address,40,1))return 0;
    pthread_mutex_lock(&w->gate);
    SeWinCs *p=NULL;
    if(se_win_cs_find(w,address)){pthread_mutex_unlock(&w->gate);c->error=SE_TARGET;return 0;}
    if(w->cs_free_count)p=w->cs_free_head;
    if(!p&&w->cs_count==UINT_MAX){pthread_mutex_unlock(&w->gate);se_win_error(c,8);return 0;}
    unsigned capacity=w->cs_capacity;
    if(!p&&w->cs_count>=capacity)capacity=capacity>UINT_MAX/2?UINT_MAX:capacity*2;
    if(!se_win_cs_reserve_locked(w,capacity,w->cs_hash_used>=w->cs_hash_capacity-w->cs_hash_capacity/4)){
        pthread_mutex_unlock(&w->gate);se_win_error(c,8);return 0;
    }
    int fresh=p==NULL,allocated=0;
    if(fresh){
        if(w->cs_count<SE_WIN_CS_CEILING)p=&w->cs[w->cs_count];
        else {p=SE_WIN_CS_CALLOC64(1,sizeof(*p));allocated=1;if(!p){pthread_mutex_unlock(&w->gate);se_win_error(c,8);return 0;}}
    }
    pthread_mutexattr_t attr;int rc=pthread_mutexattr_init(&attr);
    if(!rc){rc=pthread_mutexattr_settype(&attr,PTHREAD_MUTEX_RECURSIVE);if(!rc)rc=pthread_mutex_init(&p->mutex,&attr);pthread_mutexattr_destroy(&attr);}
    if(rc){if(allocated)SE_WIN_CS_FREE64(p);pthread_mutex_unlock(&w->gate);se_win_error(c,8);return 0;}
    if(!fresh){--w->cs_free_count;w->cs_free_head=p->next_free;}
    else {p->index=w->cs_count;if(allocated)w->cs_overflow[w->cs_count-SE_WIN_CS_CEILING]=p;++w->cs_count;}
    p->address=address;p->depth=0;p->guest_owner=0;p->inflight=0;p->native_waiters=0;p->active=1;p->next_free=NULL;se_win_cs_hash_insert(w,address,p->index);
    se_store(c,address,0,8);se_win_cs_fields(c,p);se_store(c,address+24,0,8);se_store(c,address+32,w->logical_processor_count==1?0:spin&0x7fffffff,8);
    pthread_mutex_unlock(&w->gate);return !c->error;
}
/* Documented flags only. Native pthread scheduling supplies mutual exclusion;
 * the stored spin count is advisory, as in the pre-existing CS bridge. No
 * Windows debug-record ABI or deterministic spin/scheduling oracle is claimed. */
static inline int se_win_init_cs_ex(SeCpu*c,SeWin*w,uint64_t address,uint32_t spin,uint32_t flags){
    if(flags&~UINT32_C(0x01000000))return c->error=SE_TARGET,0;
    if(!se_win_init_cs(c,w,address,spin))return 0;
    if(flags)se_store(c,address,UINT64_MAX,8);
    return !c->error;
}
static inline int se_win_enter(SeCpu *c,SeWin *w,uint64_t address,int try_only){
    SeWinCs *p=se_win_cs_pin(w,address);if(!p)return c->error=SE_TARGET,0;
    int rc=try_only?pthread_mutex_trylock(&p->mutex):pthread_mutex_lock(&p->mutex);
    if(try_only&&rc==EBUSY){se_win_cs_unpin(w,p);return 0;}
    if(rc){se_win_cs_unpin(w,p);return c->error=SE_TARGET,0;}
    pthread_mutex_lock(&w->gate);p->owner=pthread_self();p->guest_owner=(uint32_t)(w->thread_id?w->thread_id(w->context):se_win_tid());++p->depth;se_win_cs_fields(c,p);--p->inflight;pthread_mutex_unlock(&w->gate);
    return !c->error;
}
static inline int se_win_leave(SeCpu *c,SeWin *w,uint64_t address){
    SeWinCs *p=se_win_cs_pin(w,address);if(!p)return c->error=SE_TARGET;
    pthread_mutex_lock(&w->gate);
    if(!p->depth||!pthread_equal(p->owner,pthread_self())){--p->inflight;pthread_mutex_unlock(&w->gate);return c->error=SE_TRAP;}
    --p->depth;se_win_cs_fields(c,p);pthread_mutex_unlock(&w->gate);
    int rc=pthread_mutex_unlock(&p->mutex);se_win_cs_unpin(w,p);
    if(rc)return c->error=SE_TARGET;return c->error;
}
static inline SeWinCv *se_win_cv(SeCpu *c,SeWin *w,uint64_t address,int create){
    if(address&7){c->error=SE_ALIGNMENT;return NULL;}
    if(!se_ptr(c,address,8,1))return NULL;
    pthread_mutex_lock(&w->gate);
    for(unsigned i=0;i<w->cv_count;++i)if(w->cv[i].address==address){pthread_mutex_unlock(&w->gate);return &w->cv[i];}
    if(!create||w->cv_count==SE_WIN_MAX_OBJECTS){if(create)se_capacity_stop64(c,"condition_variables",w->cv_count,SE_WIN_MAX_OBJECTS,1);else c->error=SE_TARGET;pthread_mutex_unlock(&w->gate);return NULL;}
    SeWinCv *p=&w->cv[w->cv_count];pthread_condattr_t attr;int rc=pthread_condattr_init(&attr);
    if(!rc){rc=SE64_OS_CONDATTR_SETCLOCK_MONOTONIC(&attr);if(!rc)rc=pthread_cond_init(&p->condition,&attr);pthread_condattr_destroy(&attr);}
    if(rc){pthread_mutex_unlock(&w->gate);c->error=SE_TARGET;return NULL;}
    p->address=address;++w->cv_count;se_store(c,address,0,8);pthread_mutex_unlock(&w->gate);return p;
}
static inline int se_win_sleep_cv(SeCpu *c,SeWin *w,uint64_t cv_address,uint64_t cs_address,uint32_t ms){
    SeWinCv *cv=se_win_cv(c,w,cv_address,1);if(!cv)return 0;
    SeWinCs *cs=se_win_cs_pin(w,cs_address);if(!cs)return c->error=SE_TARGET,0;
    /* Guest time dilation (time_scale64.h): dilate finite SleepConditionVariableCS
     * timeouts when the driver installed a scale; NULL keeps the identity. */
    ms=se_time_scale_timeout_dword64(w&&w->time_scale?w->time_scale:(const SeTimeScale64*)0,ms);
    struct timespec t;
    if(ms!=UINT32_MAX){
        if(clock_gettime(CLOCK_MONOTONIC,&t)){se_win_cs_unpin(w,cs);c->error=SE_TARGET;return 0;}
        t.tv_sec+=ms/1000;t.tv_nsec+=(long)(ms%1000)*1000000;
        if(t.tv_nsec>=1000000000){++t.tv_sec;t.tv_nsec-=1000000000;}
    }
    pthread_mutex_lock(&w->gate);
    if(cs->depth!=1||!pthread_equal(cs->owner,pthread_self())){--cs->inflight;pthread_mutex_unlock(&w->gate);se_win_error(c,87);return 0;}
    cs->depth=0;se_win_cs_fields(c,cs);pthread_mutex_unlock(&w->gate);
    int rc=ms==UINT32_MAX?pthread_cond_wait(&cv->condition,&cs->mutex):SE64_OS_COND_TIMEDWAIT_MONOTONIC(&cv->condition,&cs->mutex,&t);
    pthread_mutex_lock(&w->gate);cs->owner=pthread_self();cs->guest_owner=(uint32_t)(w->thread_id?w->thread_id(w->context):se_win_tid());cs->depth=1;se_win_cs_fields(c,cs);--cs->inflight;pthread_mutex_unlock(&w->gate);
    if(rc==ETIMEDOUT){se_win_error(c,1460);return 0;}
    if(rc){c->error=SE_TARGET;return 0;}return 1;
}
static inline int se_win_wake(SeCpu *c,SeWin *w,uint64_t address,int all){
    SeWinCv *p=se_win_cv(c,w,address,1);if(!p)return c->error;
    int rc=all?pthread_cond_broadcast(&p->condition):pthread_cond_signal(&p->condition);
    if(rc)c->error=SE_TARGET;return c->error;
}
static inline uint64_t se_win_module(SeCpu *c,SeWin *w,uint64_t name){
    if(!name)return w->image_base;
    char s[128];unsigned i;
    for(i=0;i<sizeof(s)-1;++i){uint64_t v=se_load(c,name+i*2,2);if(c->error)return 0;if(!v)break;if(v>127){i=sizeof(s)-1;break;}s[i]=(char)(v>='A'&&v<='Z'?v+32:v);}
    s[i]=0;
    if(!strcmp(s,"kernel32.dll")||!strcmp(s,"kernel32")||!strcmp(s,"kernelbase.dll")||!strcmp(s,"api-ms-win-core-synch-l1-2-0.dll"))return SE_WIN_MODULE;
    se_win_error(c,126);return 0;
}
static inline uint64_t se_win_proc(SeCpu *c,SeWin *w,uint64_t module,uint64_t name){
    if(module!=SE_WIN_MODULE||name<=65535){se_win_error(c,127);return 0;}
    char s[128];unsigned i;
    for(i=0;i<sizeof(s)-1;++i){uint64_t v=se_load(c,name+i,1);if(c->error)return 0;if(!v)break;s[i]=(char)v;}s[i]=0;
    for(unsigned j=0;j<w->export_count;++j)if(!strcmp(s,w->exports[j].name))return w->exports[j].address;
    se_win_error(c,127);return 0;
}
/* Win64 SYSTEM_LOGICAL_PROCESSOR_INFORMATION is 32 bytes. The declared
 * topology has one core per logical processor, one NUMA node, one package,
 * and no cache descriptors. The caller's output is untouched on a stop or
 * insufficient-buffer result. */
static inline int se_win_logical_processor_information(SeCpu*c,uint32_t cpus){
    uint64_t buffer=se_winarg(c,0),length_address=se_winarg(c,1);if(c->error)return c->error;
    if(!cpus||cpus>64||!length_address||c->r[4]>UINT64_MAX-8||
       (c->gs_base&&c->gs_base>UINT64_MAX-0x6c))return c->error=SE_TARGET;
    if(!se_ptr(c,c->r[4],8,0)||!se_ptr(c,length_address,4,1)||
       (c->gs_base&&!se_ptr(c,c->gs_base+0x68,4,1)))return c->error;
    uint64_t return_address=se_load(c,c->r[4],8);uint32_t have=(uint32_t)se_load(c,length_address,4);
    if(c->error)return c->error;
    uint32_t needed=(cpus+2)*32;
    if(!buffer||have<needed){
        se_store(c,length_address,needed,4);if(c->error)return c->error;
        se_win_error(c,122);c->r[0]=0;c->rip=return_address;c->r[4]+=8;return c->error;
    }
    uint8_t*out=se_ptr(c,buffer,needed,1);if(!out)return c->error;
    memset(out,0,needed);
    for(uint32_t i=0;i<cpus;++i)se_store(c,buffer+(uint64_t)i*32,UINT64_C(1)<<i,8);
    uint64_t all=cpus==64?UINT64_MAX:(UINT64_C(1)<<cpus)-1;
    se_store(c,buffer+(uint64_t)cpus*32,all,8);se_store(c,buffer+(uint64_t)cpus*32+8,1,4);
    se_store(c,buffer+(uint64_t)(cpus+1)*32,all,8);se_store(c,buffer+(uint64_t)(cpus+1)*32+8,3,4);
    se_store(c,length_address,needed,4);if(c->error)return c->error;
    return se_crt_return(c,1);
}
static inline int se_win_import(SeCpu *c,SeWin *w,unsigned api){
    uint64_t a=se_winarg(c,0),b=se_winarg(c,1),v=0;if(c->error)return c->error;
    if(api==SE_WIN_INIT_CS||api==SE_WIN_INIT_CS_VOID||api==SE_WIN_INIT_CS_EX){
        if(c->r[4]>UINT64_MAX-8||(c->gs_base&&c->gs_base>UINT64_MAX-0x6c))return c->error=SE_TARGET;
        if(!se_ptr(c,c->r[4],8,0)||(c->gs_base&&!se_ptr(c,c->gs_base+0x68,4,1)))return c->error;
    }
    switch(api){
    case SE_WIN_DELETE_CS:return se_win_delete_cs_import(c,w);
    case SE_WIN_INIT_CS_EX:v=se_win_init_cs_ex(c,w,a,(uint32_t)b,(uint32_t)se_winarg(c,2));break;
    case SE_WIN_INIT_CS:v=se_win_init_cs(c,w,a,(uint32_t)b);break;
    case SE_WIN_INIT_CS_VOID:{
        /* This VOID API has no BOOL failure channel. Generic Windows SEH/OOM
         * delivery is not implemented: stop without changing LastError/TEB
         * or consuming the genuine return, rather than inventing success. */
        uint32_t previous_error=c->last_error,previous_teb=c->gs_base?(uint32_t)se_load(c,c->gs_base+0x68,4):0;
        if(!se_win_init_cs(c,w,a,0)&&!c->error){c->last_error=previous_error;if(c->gs_base)se_store(c,c->gs_base+0x68,previous_teb,4);c->error=SE_TARGET;}
        break;}

    case SE_WIN_ENTER_CS:(void)se_win_enter(c,w,a,0);break;
    case SE_WIN_TRY_CS:v=se_win_enter(c,w,a,1);break;
    case SE_WIN_LEAVE_CS:se_win_leave(c,w,a);break;
    case SE_WIN_INIT_CV:se_win_cv(c,w,a,1);break;
    case SE_WIN_SLEEP_CV:v=se_win_sleep_cv(c,w,a,b,(uint32_t)se_winarg(c,2));break;
    case SE_WIN_WAKE_ALL:se_win_wake(c,w,a,1);break;
    case SE_WIN_WAKE_ONE:se_win_wake(c,w,a,0);break;
    case SE_WIN_MODULE_W:v=se_win_module(c,w,a);break;
    case SE_WIN_PROC:v=se_win_proc(c,w,a,b);break;
    case SE_WIN_GET_ERROR:v=c->last_error;break;
    case SE_WIN_SET_ERROR:se_win_error(c,(uint32_t)a);break;
    case SE_WIN_GET_LOGICAL_PROCESSOR_INFORMATION:return se_win_logical_processor_information(c,w->logical_processor_count);
    case SE_WIN_SET_EXCEPTION_FILTER:
        pthread_mutex_lock(&w->gate);v=w->unhandled_filter;w->unhandled_filter=a;pthread_mutex_unlock(&w->gate);break;
    default:return c->error=SE_TARGET;
    }
    if(c->error)return c->error;return se_crt_return(c,v);
}
#endif
