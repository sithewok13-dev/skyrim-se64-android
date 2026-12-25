/* Win64 MEMORYSTATUSEX bridge. Explicit wire offsets, no host ABI casts.
 * Guest virtual/commit budgets must be supplied by the embedding address
 * manager. This reports status only: no reservation/allocation is implied.
 */
#ifndef SE64_MEMORY_STATUS_H
#define SE64_MEMORY_STATUS_H
#include <sys/resource.h>
#include <stdio.h>
#include <inttypes.h>
#include "win64.h"
typedef struct {
    uint32_t load;
    uint64_t physical,available_physical,commit,available_commit,virtual_size,available_virtual;
} SeMemorySnapshot;
typedef struct {void *context;int (*query)(void *,SeMemorySnapshot *);} SeMemoryStatus;
typedef struct {uint64_t commit_limit,commit_used,virtual_size,available_virtual;} SeMemoryBudget;
#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
/* Added (iOS): GlobalMemoryStatusEx reports the phone. iOS stops an app at
 * its own memory limit (jetsam), well below the device's RAM, so the
 * available figures are what this process may still use:
 * os_proc_available_memory() (iOS 13+), its commit limit that plus the
 * footprint (TASK_VM_INFO phys_footprint, what the limit counts). The total
 * is hw.memsize; the virtual range stays the provider's. SE64_MEMORY_FIXTURE=1
 * keeps the provider's figures whole. A line goes to stderr on the first call
 * and then at most every 30 s. */
#include <os/proc.h>
#include <sys/sysctl.h>
#include <mach/mach.h>
#include <stdlib.h>
#include <time.h>
#define SE64_MEMORY_STATUS_IOS64 1
static inline int se_ios_memory_snapshot64(SeMemorySnapshot *s){
    uint64_t total=0;size_t size=sizeof total;
    if(sysctlbyname("hw.memsize",&total,&size,NULL,0)||!total)return 0;
    task_vm_info_data_t vi;mach_msg_type_number_t count=TASK_VM_INFO_COUNT;
    if(task_info(mach_task_self(),TASK_VM_INFO,(task_info_t)&vi,&count)!=KERN_SUCCESS)return 0;
    uint64_t used=vi.phys_footprint,left=0;
    if(__builtin_available(iOS 13.0,*))left=(uint64_t)os_proc_available_memory();
    if(!left)left=total>used?total-used:0; /* no limit known (e.g. under a debugger) */
    if(left>total)left=total;
    uint64_t limit=used>UINT64_MAX-left?UINT64_MAX:used+left;
    s->physical=total;s->available_physical=left;s->commit=limit;s->available_commit=left;
    s->load=(uint32_t)(100.0L*(long double)(total-left)/(long double)total);
    static uint64_t reported;struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);
    uint64_t now=(uint64_t)ts.tv_sec,last=__atomic_load_n(&reported,__ATOMIC_RELAXED);
    if((!last||now-last>=30)&&__atomic_compare_exchange_n(&reported,&last,now?now:1,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED))
        fprintf(stderr,"memory_status_ios64 footprint=%llu available=%llu limit=%llu device=%llu load=%u\n",
            (unsigned long long)used,(unsigned long long)left,(unsigned long long)limit,(unsigned long long)total,s->load);
    return 1;
}
#endif
#endif
static inline int se_memory_status(SeCpu *c,SeMemoryStatus *p,uint64_t address){
    if(!se_ptr(c,address,64,1))return 0;
    if(se_load(c,address,4)!=64){se_win_error(c,87);return 0;}
    SeMemorySnapshot s={0};
    int queried=p&&p->query&&p->query(p->context,&s);
#ifdef SE64_MEMORY_STATUS_IOS64
    if(queried&&!getenv("SE64_MEMORY_FIXTURE"))queried=se_ios_memory_snapshot64(&s);
#endif
    if(!queried||!s.physical||s.load>100||
       s.available_physical>s.physical||s.available_commit>s.commit||s.available_virtual>s.virtual_size){
        se_win_error(c,8);return 0;
    }
    se_store(c,address+4,s.load,4);se_store(c,address+8,s.physical,8);
    se_store(c,address+16,s.available_physical,8);se_store(c,address+24,s.commit,8);
    se_store(c,address+32,s.available_commit,8);se_store(c,address+40,s.virtual_size,8);
    se_store(c,address+48,s.available_virtual,8);se_store(c,address+56,0,8);
    return !c->error;
}
static inline int se_memory_status_import(SeCpu *c,SeMemoryStatus *p){
    int result=se_memory_status(c,p,se_winarg(c,0));
    if(c->error)return c->error;return se_crt_return(c,(uint64_t)result);
}
/* Linux/Android system snapshot plus explicit guest limits. MemAvailable
 * includes reclaimable pages; CommitLimit/Committed_AS describe system commit.
 * RLIMIT_AS is an additional upper bound, not a promise that malloc succeeds.
 * An embedder must incorporate its own/cgroup limits in commit_limit. No
 * fabricated virtual range is used when an address manager is not configured.
 */
static inline int se_posix_memory_status(void *context,SeMemorySnapshot *s){
    SeMemoryBudget *b=context;
    if(!b||!b->commit_limit||b->commit_used>b->commit_limit||!b->virtual_size||b->available_virtual>b->virtual_size)return 0;
    FILE *f=fopen("/proc/meminfo","r");if(!f)return 0;
    uint64_t total=0,available=0,limit=0,used=0;unsigned found=0;char line[256],key[64],unit[8];uint64_t value;
    while(fgets(line,sizeof(line),f)){
        if(sscanf(line,"%63s %" SCNu64 " %7s",key,&value,unit)!=3||strcmp(unit,"kB")||value>UINT64_MAX/1024)continue;
        value*=1024;
        if(!strcmp(key,"MemTotal:")){total=value;found|=1;}
        else if(!strcmp(key,"MemAvailable:")){available=value;found|=2;}
        else if(!strcmp(key,"CommitLimit:")){limit=value;found|=4;}
        else if(!strcmp(key,"Committed_AS:")){used=value;found|=8;}
    }
    int bad=ferror(f);fclose(f);if(bad||found!=15||!total||available>total)return 0;
    uint64_t cap=b->commit_limit;struct rlimit r;
    if(getrlimit(RLIMIT_AS,&r))return 0;
    if(r.rlim_cur!=RLIM_INFINITY&&(uint64_t)r.rlim_cur<cap)cap=(uint64_t)r.rlim_cur;
    uint64_t free_commit=limit>used?limit-used:0;
    uint64_t own_available=cap>b->commit_used?cap-b->commit_used:0;
    *s=(SeMemorySnapshot){(uint32_t)(100.0L*(long double)(total-available)/(long double)total),total,available,
        cap<limit?cap:limit,own_available<free_commit?own_available:free_commit,b->virtual_size,b->available_virtual};
    if(s->available_commit>s->commit)s->available_commit=s->commit;
    return 1;
}
#endif
