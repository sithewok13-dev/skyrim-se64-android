/* Single-CPU native VM bridge. Guest tokens never contain host pointers.
 * MEM_RESERVE, sparse READWRITE MEM_COMMIT, MEM_DECOMMIT, MEM_RELEASE supported.
 * Protection changes and SEH remain explicit stops.
 * round21:se64-glm-memwin: address=0 MEM_RESERVE reuses freed VA (first
 * 64K-aligned gap, Windows-like) instead of a pure bump cursor, so balanced
 * reserve/MEM_RELEASE gameplay patterns cannot exhaust the band artificially;
 * band exhaustion is an explicit diagnosed provider stop (SE_TARGET).
 * Evidence + stress: check_vmstress64.c replays the
 * child_VirtualAlloc/original_VirtualFree pattern recorded in a real HOST
 * driver.log (asset-local-ozkjqpva: 31,892 commits, 10x64MiB scrap-heap
 * reserves, 874 decommits, 862MiB commit high-water, band cursor 4.96GiB/8GiB).
 */
#ifndef SE64_VM64_H
#define SE64_VM64_H
#include <sys/mman.h>
#include <pthread.h>
#include <limits.h>
#include <unistd.h>
#include "win64.h"
#include "heap64.h"
/* The guest always sees 4 KiB pages (commit/decommit round to 4 KiB, as on
 * Windows). The host's mprotect/madvise need the host's own page size, which
 * is 16 KiB on some ARM64 kernels (Apple, some Android), so the native calls
 * are rounded to it: out when committing (a host page holding any committed
 * guest page is readable and writable), in when decommitting (a host page is
 * only discarded when no committed guest page is left in it; the guest pages
 * decommitted in a host page that stays are zeroed instead). Guest views only
 * cover committed spans, so the extra bytes are never guest-visible, and
 * every byte outside a committed span stays zero. With 4 KiB host pages this
 * is exactly the previous behaviour. */
static inline uint64_t se_vm_host_page64(void){
    static uint64_t cached;
    uint64_t page=__atomic_load_n(&cached,__ATOMIC_RELAXED);
    if(!page){
        long host=sysconf(_SC_PAGESIZE);
        page=(host>4096&&host<=65536&&!(host&(host-1)))?(uint64_t)host:4096;
        __atomic_store_n(&cached,page,__ATOMIC_RELAXED);
    }
    return page;
}
/* How decommit drops host pages: mprotect + MADV_DONTNEED (Linux, Android,
 * which read back zeros), or a fresh mapping over them (Darwin, where
 * MADV_DONTNEED may keep the old contents). */
#ifndef SE_VM_DISCARD_BY_REMAP
#ifdef __APPLE__
#define SE_VM_DISCARD_BY_REMAP 1
#else
#define SE_VM_DISCARD_BY_REMAP 0
#endif
#endif
/* Initial allocation hints, not limits on valid guest reservations/spans. */
enum {SE_VM_MAX=2048,SE_VM_SPANS=64};
typedef struct {uint64_t offset,size;} SeVmSpan;
typedef struct {uint64_t base,size,committed;void *native;SeVmSpan *spans;unsigned span_count;} SeVmReservation;
/* round21:se64-vb-threads: the process VM (and the shared heap it publishes
 * views into) is mutated from every guest thread once the global execution
 * turn is dropped; reservation/span tables and the cursor are guarded by this
 * gate (lock order is always VM gate -> heap gate; heap paths never call VM).
 * setup/destroy stay owner-phase. */
typedef struct {uint64_t base,size,cursor,commit_limit,committed;SeVmReservation *blocks;unsigned count,capacity;SeHeap *space;pthread_mutex_t gate;} SeVm;
static inline int se_vm_setup(SeCpu *c,SeVm *v,SeHeap *space,uint64_t base,uint64_t size,uint64_t commit_limit){
    if(base<65536||(base&65535)||!size||(size&65535)||base>UINT64_MAX-size||!space||!commit_limit)return c->error=SE_MEMORY;
    for(size_t i=0;i<c->region_count;++i){SeRegion *r=&c->regions[i];
        if(r->base>UINT64_MAX-r->size||(base<r->base+r->size&&r->base<base+size))return c->error=SE_MEMORY;
    }
    memset(v,0,sizeof(*v));v->base=base;v->size=size;v->space=space;v->commit_limit=commit_limit;
    if(pthread_mutex_init(&v->gate,NULL))return c->error=SE_MEMORY;
    {SeCrashVmDesc64 d={v,SE_CRASH_U32OFF64(SeVm,base),SE_CRASH_U32OFF64(SeVm,size),SE_CRASH_U32OFF64(SeVm,blocks),SE_CRASH_U32OFF64(SeVm,count),
     (uint32_t)sizeof(SeVmReservation),SE_CRASH_U32OFF64(SeVmReservation,base),SE_CRASH_U32OFF64(SeVmReservation,size),
     SE_CRASH_U32OFF64(SeVmReservation,committed),SE_CRASH_U32OFF64(SeVmReservation,native),SE_CRASH_U32OFF64(SeVmReservation,spans),
     SE_CRASH_U32OFF64(SeVmReservation,span_count),(uint32_t)sizeof(SeVmSpan)};
     se_crash_register_vm64(&d);se_crash_register_heap_obj64(space);} /* R21 crashdump1 */
    return SE_OK;
}
static inline uint64_t se_vm_failure(SeCpu *c,uint32_t error){se_win_error(c,error);return 0;}
/* round21:se64-glm-memwin: first 64K-aligned gap of at least n bytes between
 * the live reservations (address order, tail above the highest one included).
 * At most count+1 rounds of a linear minimum search (O(count^2) compares); no
 * allocation state is mutated. Returns 0 when only the bump cursor can serve. */
static inline int se_vm_gap64(const SeVm *v,uint64_t n,uint64_t *out){
    uint64_t probe=v->base;
    for(unsigned round=0;round<=v->count;++round){
        unsigned low=v->count;uint64_t low_base=0;
        for(unsigned i=0;i<v->count;++i)
            if(v->blocks[i].base>=probe&&(low==v->count||v->blocks[i].base<low_base)){low=i;low_base=v->blocks[i].base;}
        uint64_t end=(low==v->count)?v->base+v->size:low_base;
        uint64_t start=(probe+65535)&~UINT64_C(65535);
        if(end>start&&end-start>=n){*out=start;return 1;}
        if(low==v->count)return 0;
        uint64_t next=v->blocks[low].base+v->blocks[low].size; /* live blocks never overlap */
        if(next<=probe)return 0; /* defensive: corrupted table must not spin */
        probe=next;
    }
    return 0;
}
static inline uint64_t se_vm_reserve_unlocked(SeCpu *c,SeVm *v,uint64_t address,uint64_t size,uint32_t flags,uint32_t protection){
    if(flags!=0x2000||protection!=4){c->error=SE_TARGET;return 0;}
    if(!size)return se_vm_failure(c,87);
    uint64_t base,n;
    if(address){
        base=address&~UINT64_C(65535);
        if(size>UINT64_MAX-(address-base))return se_vm_failure(c,87);
        n=size+(address-base);
    }else{
        n=size;
        if(n>UINT64_MAX-4095)return se_vm_failure(c,87);
        n=(n+4095)&~UINT64_C(4095);
        if(n>v->size)return se_capacity_stop64(c,"vm_address_band",v->cursor,v->size,n);
        if(!se_vm_gap64(v,n,&base)){
            if(v->cursor>UINT64_MAX-65535)return se_capacity_stop64(c,"vm_address_band",v->cursor,v->size,n);
            base=v->base+((v->cursor+65535)&~UINT64_C(65535));
            if(base-v->base>v->size||n>v->size-(base-v->base))return se_capacity_stop64(c,"vm_address_band",v->cursor,v->size,n);
        }
    }
    if(n>UINT64_MAX-4095)return se_vm_failure(c,87);n=(n+4095)&~UINT64_C(4095);
    if(n>SIZE_MAX||base<v->base||base-v->base>v->size||n>v->size-(base-v->base))return se_capacity_stop64(c,"vm_address_band",v->cursor,v->size,n);
    for(unsigned i=0;i<v->count;++i)if(base<v->blocks[i].base+v->blocks[i].size&&v->blocks[i].base<base+n)return se_vm_failure(c,487);
    /* The VM gate owns this vector; no reservation pointer survives a call.
     * Grow before mapping/publishing. A real metadata allocation failure is
     * ERROR_NOT_ENOUGH_MEMORY, never a synthetic fixed-slot failure. */
    if(v->count==v->capacity){
        if(v->capacity>UINT_MAX/2)return se_vm_failure(c,8);
        unsigned capacity=v->capacity?v->capacity*2:SE_VM_MAX;
        if((uint64_t)capacity>SIZE_MAX/sizeof(*v->blocks))return se_vm_failure(c,8);
        SeVmReservation *blocks=realloc(v->blocks,(size_t)capacity*sizeof(*blocks));
        if(!blocks)return se_vm_failure(c,8);
        v->blocks=blocks;v->capacity=capacity;
    }
#ifdef SE64_MANAGED_BACKING64
    void *native=se_owner_map64(base,n,PROT_NONE);
#else
    void *native=mmap(NULL,(size_t)n,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
#endif
    if(native==MAP_FAILED)return se_vm_failure(c,8);
    v->blocks[v->count++]=(SeVmReservation){base,n,0,native};
    se_crash_event64(SE_CRASH_OP_RESERVE64,base,n);
    uint64_t end=base-v->base+n;if(end>v->cursor)v->cursor=end;
    return base;
}
static inline uint64_t se_vm_reserve(SeCpu *c,SeVm *v,uint64_t address,uint64_t size,uint32_t flags,uint32_t protection){
    pthread_mutex_lock(&v->gate);
    uint64_t base=se_vm_reserve_unlocked(c,v,address,size,flags,protection);
    pthread_mutex_unlock(&v->gate);return base;
}
static inline uint64_t se_vm_commit_unlocked(SeCpu *c,SeVm *v,uint64_t address,uint64_t size,uint32_t protection){
    if(protection!=4){c->error=SE_TARGET;return 0;}
    if(!size||address>UINT64_MAX-size)return se_vm_failure(c,87);
    uint64_t start=address&~UINT64_C(4095),last=address+size;
    if(last>UINT64_MAX-4095)return se_vm_failure(c,87);last=(last+4095)&~UINT64_C(4095);
    for(unsigned i=0;i<v->count;++i){SeVmReservation *r=&v->blocks[i];
        if(start<r->base||last>r->base+r->size)continue;
        uint64_t begin=start-r->base,end=last-r->base,covered=0;
        unsigned count=0;int inserted=0;
        for(unsigned j=0;j<r->span_count;++j){SeVmSpan old=r->spans[j];uint64_t old_end=old.offset+old.size;
            uint64_t lo=begin>old.offset?begin:old.offset,hi=end<old_end?end:old_end;if(lo<hi)covered+=hi-lo;
        }
        uint64_t extra=end-begin-covered;if(!extra)return start; /* preserve previous contents */
        if(v->committed>v->commit_limit||extra>v->commit_limit-v->committed)return se_capacity_stop64(c,"vm_commit_bytes",v->committed,v->commit_limit,extra);
        if(r->span_count==UINT_MAX||(uint64_t)r->span_count+1>SIZE_MAX/sizeof(SeVmSpan))return se_vm_failure(c,8);
        SeVmSpan *merged=malloc(((size_t)r->span_count+1)*sizeof(*merged));
        if(!merged)return se_vm_failure(c,8);
        uint64_t lo=begin,hi=end;
        for(unsigned j=0;j<r->span_count;++j){SeVmSpan old=r->spans[j];
            if(old.offset+old.size<lo)merged[count++]=old;
            else if(old.offset>hi){if(!inserted){merged[count++]=(SeVmSpan){lo,hi-lo};inserted=1;}merged[count++]=old;}
            else {if(old.offset<lo)lo=old.offset;if(old.offset+old.size>hi)hi=old.offset+old.size;}
        }
        if(!inserted)merged[count++]=(SeVmSpan){lo,hi-lo};
        SeHeap *h=v->space;
        pthread_rwlock_wrlock(&h->regions_gate);
        if(h->count-r->span_count+count>SE_HEAP_REGIONS){size_t used=h->count;se_regions_unlock64(&h->regions_gate);free(merged);return se_capacity_stop64(c,"guest_regions",used,SE_HEAP_REGIONS,count-r->span_count);}
        uint64_t host_page=se_vm_host_page64(),native_begin=begin&~(host_page-1),native_end=(end+host_page-1)&~(host_page-1);
        if(mprotect((uint8_t*)r->native+native_begin,(size_t)(native_end-native_begin),PROT_READ|PROT_WRITE)){se_regions_unlock64(&h->regions_gate);free(merged);return se_vm_failure(c,8);}
        /* Registry users hold the same execution turn. Replace only this
         * reservation's borrowed views; heap allocations/other VMs survive. */
        for(size_t j=h->base_count;j<h->count;){
            if(!h->owned[j]&&h->regions[j].base>=r->base&&h->regions[j].base-r->base<r->size){
                --h->count;h->regions[j]=h->regions[h->count];h->owned[j]=h->owned[h->count];
            }else ++j;
        }
        for(unsigned j=0;j<count;++j){SeVmSpan span=merged[j];
            h->owned[h->count]=0;h->regions[h->count++]=(SeRegion){r->base+span.offset,span.size,(uint8_t*)r->native+span.offset,1};
        }
        c->region_count=h->count;se_regions_unlock64(&h->regions_gate);free(r->spans);r->spans=merged;r->span_count=count;
        r->committed+=extra;v->committed+=extra;se_crash_event64(SE_CRASH_OP_COMMIT64,start,last-start);return start;
    }
    return se_vm_failure(c,487);
}
static inline uint64_t se_vm_commit(SeCpu *c,SeVm *v,uint64_t address,uint64_t size,uint32_t protection){
    pthread_mutex_lock(&v->gate);
    uint64_t base=se_vm_commit_unlocked(c,v,address,size,protection);
    pthread_mutex_unlock(&v->gate);return base;
}
/* A failed host protection/discard operation must not leave borrowed views
 * pointing at inaccessible pages. Inability to restore a known-owned mapping
 * is an unrecoverable host VM failure; stop rather than expose unsafe views. */
static inline void se_vm_restore_access(SeVmReservation*r){
    uint64_t host_page=se_vm_host_page64();
    for(unsigned j=0;j<r->span_count;++j){SeVmSpan s=r->spans[j];
        uint64_t lo=s.offset&~(host_page-1),hi=(s.offset+s.size+host_page-1)&~(host_page-1);
        if(mprotect((uint8_t*)r->native+lo,(size_t)(hi-lo),PROT_READ|PROT_WRITE))abort();
    }
}
/* Does any span touch [lo,hi)? */
static inline int se_vm_spans_touch64(const SeVmSpan*spans,unsigned count,uint64_t lo,uint64_t hi){
    for(unsigned j=0;j<count;++j)if(spans[j].offset<hi&&spans[j].offset+spans[j].size>lo)return 1;
    return 0;
}
static inline int se_vm_decommit_unlocked(SeCpu *c,SeVm *v,uint64_t address,uint64_t size,uint32_t flags){
    if(flags!=0x4000){c->error=SE_TARGET;return 0;}
    uint64_t start=0,last=0;int whole=!size;
    if(!whole){
        if(address>UINT64_MAX-size)return (int)se_vm_failure(c,87);
        start=address&~UINT64_C(4095);last=address+size;
        if(last>UINT64_MAX-4095)return (int)se_vm_failure(c,87);
        last=(last+4095)&~UINT64_C(4095);
    }
    for(unsigned i=0;i<v->count;++i){SeVmReservation *r=&v->blocks[i];
        uint64_t begin,end;
        if(whole){if(r->base!=address)continue;begin=0;end=r->size;}
        else{
            if(start<r->base||last>r->base+r->size)continue;
            begin=start-r->base;end=last-r->base;
        }
        /* Keep only committed pages outside [begin,end); an interior range
         * splits one span into two, so one extra entry can appear. */
        uint64_t covered=0;
        for(unsigned j=0;j<r->span_count;++j){SeVmSpan old=r->spans[j];
            uint64_t lo=begin>old.offset?begin:old.offset,hi=end<old.offset+old.size?end:old.offset+old.size;
            if(lo<hi)covered+=hi-lo;
        }
        if(!covered)return 1; /* no allocation/error for an already-decommitted range */
        if(r->span_count==UINT_MAX||(uint64_t)r->span_count+1>SIZE_MAX/sizeof(SeVmSpan))return (int)se_vm_failure(c,8);
        SeVmSpan *kept=malloc(((size_t)r->span_count+1)*sizeof(*kept));
        if(!kept)return (int)se_vm_failure(c,8);
        unsigned count=0;
        for(unsigned j=0;j<r->span_count;++j){SeVmSpan old=r->spans[j];uint64_t old_end=old.offset+old.size;
            if(old_end<=begin||old.offset>=end){kept[count++]=old;continue;}
            if(old.offset<begin)kept[count++]=(SeVmSpan){old.offset,begin-old.offset};
            if(old_end>end)kept[count++]=(SeVmSpan){end,old_end-end};
        }
        SeHeap *h=v->space;
        pthread_rwlock_wrlock(&h->regions_gate);
        if(h->count-r->span_count+count>SE_HEAP_REGIONS){size_t used=h->count;se_regions_unlock64(&h->regions_gate);free(kept);se_capacity_stop64(c,"guest_regions",used,SE_HEAP_REGIONS,1);return 0;}
        /* Publish holes only after host protection/discard succeeded. Restore
         * the old access model if either syscall fails. No Windows oracle for
         * partial native discard under exceptional kernel failure is claimed. */
        /* Kept spans lie outside [begin,end), so only the host pages that
         * straddle begin or end can still hold a committed guest page: those
         * stay accessible and the decommitted part of them is zeroed. The
         * zeroing waits until the discard below has succeeded, so a failed
         * decommit leaves every byte as it was. */
        uint64_t host_page=se_vm_host_page64(),native_begin=begin&~(host_page-1),native_end=(end+host_page-1)&~(host_page-1);
        uint64_t zero_lo[2]={0,0},zero_hi[2]={0,0};
        if(se_vm_spans_touch64(kept,count,native_begin,native_begin+host_page)){
            zero_lo[0]=begin;zero_hi[0]=end<native_begin+host_page?end:native_begin+host_page;native_begin+=host_page;
        }
        if(native_end>native_begin&&se_vm_spans_touch64(kept,count,native_end-host_page,native_end)){
            zero_lo[1]=begin>native_end-host_page?begin:native_end-host_page;zero_hi[1]=end;native_end-=host_page;
        }
        if(native_end>native_begin){
            uint8_t*discard=(uint8_t*)r->native+native_begin;size_t discard_size=(size_t)(native_end-native_begin);
#if SE_VM_DISCARD_BY_REMAP
            /* Darwin's MADV_DONTNEED keeps the old contents of anonymous
             * memory; a fresh inaccessible mapping over the range drops them. */
            if(mmap(discard,discard_size,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED,-1,0)==MAP_FAILED){
                se_regions_unlock64(&h->regions_gate);free(kept);se_vm_restore_access(r);return (int)se_vm_failure(c,8);
            }
#else
            if(mprotect(discard,discard_size,PROT_NONE)){
                se_regions_unlock64(&h->regions_gate);free(kept);se_vm_restore_access(r);return (int)se_vm_failure(c,8);
            }
            if(madvise(discard,discard_size,MADV_DONTNEED)){
                se_regions_unlock64(&h->regions_gate);free(kept);se_vm_restore_access(r);return (int)se_vm_failure(c,8);
            }
#endif
        }
        for(unsigned z=0;z<2;++z)if(zero_hi[z]>zero_lo[z])memset((uint8_t*)r->native+zero_lo[z],0,(size_t)(zero_hi[z]-zero_lo[z]));
        for(size_t j=h->base_count;j<h->count;){
            if(!h->owned[j]&&h->regions[j].base>=r->base&&h->regions[j].base-r->base<r->size){
                --h->count;h->regions[j]=h->regions[h->count];h->owned[j]=h->owned[h->count];
            }else ++j;
        }
        for(unsigned j=0;j<count;++j){SeVmSpan span=kept[j];
            h->owned[h->count]=0;h->regions[h->count++]=(SeRegion){r->base+span.offset,span.size,(uint8_t*)r->native+span.offset,1};
        }
        c->region_count=h->count;se_regions_unlock64(&h->regions_gate);free(r->spans);r->spans=kept;r->span_count=count;
        r->committed-=covered;v->committed-=covered;se_crash_event64(SE_CRASH_OP_DECOMMIT64,r->base+begin,end-begin);return 1;
    }
    return (int)se_vm_failure(c,487);
}
static inline int se_vm_decommit(SeCpu *c,SeVm *v,uint64_t address,uint64_t size,uint32_t flags){
    pthread_mutex_lock(&v->gate);
    int result=se_vm_decommit_unlocked(c,v,address,size,flags);
    pthread_mutex_unlock(&v->gate);return result;
}
static inline void se_vm_remove_view(SeCpu *c,SeVm *v,uint64_t address){
    SeHeap *h=v->space;
    pthread_mutex_lock(&h->gate);pthread_rwlock_wrlock(&h->regions_gate);
    for(size_t j=h->base_count;j<h->count;++j)if(!h->owned[j]&&h->regions[j].base==address){
        --h->count;h->regions[j]=h->regions[h->count];h->owned[j]=h->owned[h->count];if(c)c->region_count=h->count;se_regions_unlock64(&h->regions_gate);pthread_mutex_unlock(&h->gate);return;
    }
    se_regions_unlock64(&h->regions_gate);pthread_mutex_unlock(&h->gate);
}
static inline int se_vm_release_unlocked(SeCpu *c,SeVm *v,uint64_t address,uint64_t size,uint32_t flags){
    if(flags!=0x8000){c->error=SE_TARGET;return 0;}
    if(size)return (int)se_vm_failure(c,87);
    for(unsigned i=0;i<v->count;++i)if(v->blocks[i].base==address){
        SeVmReservation *r=&v->blocks[i];
        if(se_owner_unmap64(r->native,(size_t)r->size))return (int)se_vm_failure(c,487);
        se_crash_event64(SE_CRASH_OP_RELEASE64,r->base,r->size);
        for(unsigned j=0;j<r->span_count;++j)se_vm_remove_view(c,v,r->base+r->spans[j].offset);v->committed-=r->committed;free(r->spans);v->blocks[i]=v->blocks[--v->count];return 1;
    }
    return (int)se_vm_failure(c,487);
}
static inline int se_vm_release(SeCpu *c,SeVm *v,uint64_t address,uint64_t size,uint32_t flags){
    pthread_mutex_lock(&v->gate);
    int result=se_vm_release_unlocked(c,v,address,size,flags);
    pthread_mutex_unlock(&v->gate);return result;
}
/* NULL CPU is allowed only during quiescent teardown before CPU reinitializes. */
static inline int se_vm_destroy(SeCpu *c,SeVm *v){
    int rc=0;for(unsigned i=0;i<v->count;++i){
        for(unsigned j=0;j<v->blocks[i].span_count;++j)se_vm_remove_view(c,v,v->blocks[i].base+v->blocks[i].spans[j].offset);
        if(se_owner_unmap64(v->blocks[i].native,(size_t)v->blocks[i].size))rc=-1;
        free(v->blocks[i].spans);
    }
    se_crash_unregister64(v);
    free(v->blocks);if(pthread_mutex_destroy(&v->gate))rc=-1;
    memset(v,0,sizeof(*v));return rc;
}
static inline int se_vm_alloc_import(SeCpu *c,SeVm *v){
    uint64_t address=se_winarg(c,0),size=se_winarg(c,1);uint32_t flags=(uint32_t)se_winarg(c,2),protection=(uint32_t)se_winarg(c,3);
    if(c->error)return c->error;uint64_t result;
    if(flags==0x2000)result=se_vm_reserve(c,v,address,size,flags,protection);
    else if(flags==0x1000&&address)result=se_vm_commit(c,v,address,size,protection);
    else if((flags==0x1000&&!address)||flags==0x3000){
        /* Windows: MEM_COMMIT with a NULL address, or MEM_RESERVE|MEM_COMMIT,
         * reserves and commits; a failed commit leaves no reservation. */
        if(protection!=4)return c->error=SE_TARGET;
        /* One VM transaction: rollback a newly reserved range even when a
         * bookkeeping stop occurs. Keep the cursor stable on every stop. */
        pthread_mutex_lock(&v->gate);uint64_t old_cursor=v->cursor;
        uint64_t base=se_vm_reserve_unlocked(c,v,address,size,0x2000,4);
        result=0;
        if(base&&!c->error){
            uint32_t saved=c->last_error;result=se_vm_commit_unlocked(c,v,base,size,4);
            if(!result||c->error){
                int stop=c->error;uint32_t cause=c->last_error;c->error=0;
                int released=se_vm_release_unlocked(c,v,base,0,0x8000);
                if(released!=1||c->error){pthread_mutex_unlock(&v->gate);return c->error?c->error:(c->error=SE_TARGET);}
                v->cursor=old_cursor;
                if(stop){c->last_error=saved;c->error=stop;}else se_win_error(c,cause);
            }else c->last_error=saved;
        }
        pthread_mutex_unlock(&v->gate);
    }
    else return c->error=SE_TARGET;
    if(c->error)return c->error;return se_crt_return(c,result);
}
/* VirtualFree: full64 address and SIZE_T, only the low DWORD of dwFreeType. */
static inline int se_vm_free_import(SeCpu *c,SeVm *v){
    uint64_t address=se_winarg(c,0),size=se_winarg(c,1);uint32_t flags=(uint32_t)se_winarg(c,2);
    if(c->error)return c->error;int result;
    if(flags==0x4000)result=se_vm_decommit(c,v,address,size,flags);
    else if(flags==0x8000)result=se_vm_release(c,v,address,size,flags);
    else return c->error=SE_TARGET;
    if(c->error)return c->error;return se_crt_return(c,(uint64_t)result);
}
#endif
