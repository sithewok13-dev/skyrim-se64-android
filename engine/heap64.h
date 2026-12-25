/* Bounded single-CPU guest heap backed by real native allocations. Opaque
 * guest addresses never contain host pointers. No shared-thread heap, realloc,
 * VirtualAlloc or complete new-handler lifecycle is claimed; the UCRT aligned
 * allocation layer on top of this heap lives in winheap64.h.
 * Blocks remember the request size they were created for (arena slot table /
 * exact region size) so _msize can report it. round21:se64-glm-heap3
 */
#ifndef SE64_HEAP64_H
#define SE64_HEAP64_H
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
#include <pthread.h>
#include "crt.h"
#include "identity_owner64.h"
#include "region_epoch64.h"
#include "crashring64.h" /* R21 crashdump1: VM/arena event ring + crash registries */
/* Table mutation is complete when the write lock is released: bump the memory-map epoch first. */
static inline int se_regions_unlock_cause64(pthread_rwlock_t*g,int cause){se_mem_epoch_bump_cause64(cause);return pthread_rwlock_unlock(g);}
static inline int se_regions_unlock64(pthread_rwlock_t*g){return se_regions_unlock_cause64(g,SE_EPOCH_CAUSE_VM);}
/* OPT-IN (compile-time -DSE64_EPOCH_APPEND64, default off): a region-table APPEND does not
 * invalidate cached windows. Sound because a window describes one existing region and
 * se_heap_map_unlocked admits only a block that overlaps NO existing region (it stops on
 * overlap), the descriptor array never moves (fixed array in SeHeap, and every window also
 * pins c->regions) and descriptors are never shifted (free swaps the LAST entry into the hole).
 * Appending therefore cannot change what an address inside an existing window resolves to,
 * its permissions or its backing. Removals, permission/backing changes, VM span rebuilds,
 * CPU binding and observer arming keep bumping, so a window still cannot outlive its mapping.
 * While the hardware-checked-memory hook is installed the new pages must be re-protected, so
 * the append still bumps then (hw_apply_locked runs from that hook). */
static inline int se_regions_unlock_append64(pthread_rwlock_t*g,int cause){
#ifdef SE64_EPOCH_APPEND64
    if(__builtin_expect(__atomic_load_n(&se_hw_hook64,__ATOMIC_ACQUIRE)==0,1))return pthread_rwlock_unlock(g);
#endif
    (void)cause;return se_regions_unlock_cause64(g,SE_EPOCH_CAUSE_MAP);}
enum {SE_HEAP_REGIONS=1024,SE_ARENA_CLASSES64=29,SE_HEAP_KEEP_RING64=512};
typedef struct SeHeap {
    SeRegion regions[SE_HEAP_REGIONS];uint8_t owned[SE_HEAP_REGIONS];size_t base_count,count;
    uint64_t base,size,cursor;
    /* Optional post-prefix arena (see se_heap_enable_arena64). */
    uint8_t*arena_data;uint64_t arena_base,arena_size,arena_top,arena_free[SE_ARENA_CLASSES64];
    /* Host-private out-of-band LIFO freelists per size class: immune to guest UAF writes
     * into freed arena blocks (arena_free[k] mirrors the top address for diagnostics). */
    uint64_t*arena_free_buf[SE_ARENA_CLASSES64];
    size_t arena_free_len[SE_ARENA_CLASSES64],arena_free_cap[SE_ARENA_CLASSES64];
    struct SeArenaSlot64*arena_slots;size_t arena_slot_cap,arena_slot_used,arena_live;
    /* round21:se64-glm-heapfid1 opt-in freed-block ACCESS profile (SE64_FREE_KEEP):
     * guest addresses of freed OWNED region blocks whose span stays published, in
     * free order (FIFO). Guarded by <gate> exactly like the region table. */
    uint64_t keep_freed[SE_HEAP_KEEP_RING64];unsigned keep_freed_count;
    /* round21:se64-vb-threads: process heaps are shared by every guest thread
     * once the global execution turn is dropped; every field above is then
     * only touched under this gate (registry insert/remove, arena free lists,
     * slot table, cursor). attach/destroy stay owner-phase: the caller must
     * not race them with imports (same contract as the region table itself). */
    pthread_mutex_t gate;
    pthread_rwlock_t regions_gate;
} SeHeap;
/* ---- round21:se64-glm-heapfid1: freed-block ACCESS fidelity profile ----
 * OPT-IN, default OFF (byte-identical to the previous behaviour). Windows 10 x64
 * never decommits a heap segment on block free: a freed small block stays inside
 * committed, READ/WRITE pages and only heap bookkeeping changes (docs/
 * SE64-HEAPFID64.md). Our arena path already keeps the span published; the
 * region path unpublishes the whole span at once, so a later CHECKED touch
 * (se_ptr row: memcpy, EnterCriticalSection field store, Tier-0 load/store)
 * stops with SE_MEMORY where Windows would continue.
 *
 * SE64_FREE_KEEP=1 keeps the freed block's span published with its exact bytes
 * (no zeroing: Windows only rewrites bookkeeping) while its backing stays
 * allocated. The block is DEAD: liveness (se_winheap_live, _msize, a second
 * free) still stops exactly as before. Registry growth stays bounded because
 * only the SE64_FREE_KEEP_SPAN most recent frees are kept (default 128, max
 * 512); the oldest kept span is retired (unpublished + native storage freed,
 * the default free path) when the budget is exceeded - the analogue of Windows
 * reusing or releasing the segment. Env is read once and cached. */
static inline int se_heap_keep_free_enabled64(unsigned*budget){
    static int enabled=-1;static unsigned span=128;
    int value=__atomic_load_n(&enabled,__ATOMIC_ACQUIRE);
    if(__builtin_expect(value<0,0)){
        const char*e=getenv("SE64_FREE_KEEP");value=(e&&e[0]=='1'&&!e[1]);
        unsigned parsed=128;const char*p=getenv("SE64_FREE_KEEP_SPAN");
        if(p&&*p){char*end;unsigned long n=strtoul(p,&end,10);
            if(n>=1&&n<=SE_HEAP_KEEP_RING64&&!*end)parsed=(unsigned)n;}
        span=parsed;__atomic_store_n(&enabled,value,__ATOMIC_RELEASE);
    }
    if(budget)*budget=span;return value;
}
/* Caller holds <gate> (mutations) or reads quiescently like the region table. */
static inline int se_heap_keep_freed64(const SeHeap*h,uint64_t address){
    for(unsigned i=0;i<h->keep_freed_count;++i)if(h->keep_freed[i]==address)return 1;
    return 0;
}
/* Retire the OLDEST kept freed span: unpublish it and free its native storage,
 * i.e. exactly what the default (profile-off) free of that block would have
 * done. Caller holds <gate> and <regions_gate> for writing. */
static inline void se_heap_keep_retire64(SeCpu *c,SeHeap *h){
    uint64_t address=h->keep_freed[0];
    for(size_t i=h->base_count;i<h->count;++i)if(h->owned[i]&&h->regions[i].base==address){
        #ifdef SE64_MANAGED_BACKING64
        se_identity_seed_free64(h->regions[i].data);
#else
        free(h->regions[i].data);
#endif
        --h->count;h->regions[i]=h->regions[h->count];h->owned[i]=h->owned[h->count];c->region_count=h->count;
        break;
    }
    --h->keep_freed_count;
    memmove(h->keep_freed,h->keep_freed+1,h->keep_freed_count*sizeof(*h->keep_freed));
}
/* Drain kept spans (oldest first) when the region table is full, so the opt-in
 * profile never reduces ALLOCATION capacity: the default behaviour would have
 * removed those regions at free time. Ring is empty when the profile is off,
 * so this is a no-op there. Caller holds <gate> only. */
static inline void se_heap_keep_drain64(SeCpu *c,SeHeap *h){
    if(!h->keep_freed_count||h->count<SE_HEAP_REGIONS)return;
    pthread_rwlock_wrlock(&h->regions_gate);
    while(h->count>=SE_HEAP_REGIONS&&h->keep_freed_count)se_heap_keep_retire64(c,h);
    se_regions_unlock_cause64(&h->regions_gate,SE_EPOCH_CAUSE_FREE);
}
/* Owner must destroy allocations before attaching this heap again. Base
 * regions are borrowed and remain owned by the embedding CPU/application. */
static inline int se_heap_attach(SeCpu *c,SeHeap *h,uint64_t base,uint64_t size){
    if((base&15)||!size||base>UINT64_MAX-size||c->region_count>=SE_HEAP_REGIONS)return c->error=SE_MEMORY;
    for(size_t i=0;i<c->region_count;++i){
        SeRegion *r=&c->regions[i];
        if(r->base>UINT64_MAX-r->size||(base<r->base+r->size&&r->base<base+size))return c->error=SE_MEMORY;
    }
    memset(h,0,sizeof(*h));h->base=base;h->size=size;h->base_count=h->count=c->region_count;
    memcpy(h->regions,c->regions,c->region_count*sizeof(SeRegion));c->regions=h->regions;
    if(pthread_mutex_init(&h->gate,NULL))return c->error=SE_MEMORY;
    if(pthread_rwlock_init(&h->regions_gate,NULL)){pthread_mutex_destroy(&h->gate);return c->error=SE_MEMORY;}
    return SE_OK;
}
static inline void se_heap_destroy(SeHeap *h){
    for(size_t i=h->base_count;i<h->count;++i)if(h->owned[i]){
#ifdef SE64_MANAGED_BACKING64
        se_identity_seed_free64(h->regions[i].data);
#else
        free(h->regions[i].data);
#endif
    }
    #ifdef SE64_MANAGED_BACKING64
    se_identity_seed_destroy64(h->base);
#endif
    if(h->arena_data)se_owner_unmap64(h->arena_data,(size_t)h->arena_size);free(h->arena_slots);
    for(unsigned k=0;k<SE_ARENA_CLASSES64;++k)free(h->arena_free_buf[k]);
    pthread_rwlock_destroy(&h->regions_gate);memset(h,0,sizeof(*h));
}
/* Shared region registry for this CPU. VM views borrow storage; only native
 * malloc blocks are owned/freeable by the CRT heap. */
static inline size_t se_heap_allocations(SeHeap *h){
    pthread_mutex_lock(&h->gate);
    size_t n=0;for(size_t i=h->base_count;i<h->count;++i)n+=h->owned[i]!=0;
    pthread_mutex_unlock(&h->gate);return n;
}
static inline int se_heap_map_unlocked(SeCpu *c,SeHeap *h,uint64_t base,uint64_t size,uint8_t *data,int owned){
    pthread_rwlock_wrlock(&h->regions_gate);
    if(h->count>=SE_HEAP_REGIONS){size_t used=h->count;se_regions_unlock64(&h->regions_gate);se_capacity_stop64(c,"guest_regions",used,SE_HEAP_REGIONS,1);return c->error;}
    if(!size||!data||base>UINT64_MAX-size){se_regions_unlock64(&h->regions_gate);return c->error=SE_MEMORY;}
    for(size_t i=0;i<h->count;++i){SeRegion *r=&h->regions[i];
        if(base<r->base+r->size&&r->base<base+size){se_regions_unlock64(&h->regions_gate);return c->error=SE_MEMORY;}
    }
    h->owned[h->count]=(uint8_t)(owned!=0);h->regions[h->count++]=(SeRegion){base,size,data,1};c->region_count=h->count;
#ifdef SE64_REGION_STATS64
    {uint64_t n=__atomic_add_fetch(&se_epoch_map_ok64,1,__ATOMIC_RELAXED);uint64_t m=c->region_count;
     uint64_t prev=__atomic_load_n(&se_epoch_regions_max64,__ATOMIC_RELAXED);
     while(m>prev&&!__atomic_compare_exchange_n(&se_epoch_regions_max64,&prev,m,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED)){}
     (void)n;}
#endif
    se_regions_unlock_append64(&h->regions_gate,SE_EPOCH_CAUSE_MAP);return SE_OK;
}
/* round21:se64-vb-threads: public map locks the shared table (VM commit views,
 * guest-thread slots, redist images). Callers already holding the gate (arena
 * enable, malloc) use the _unlocked form above. */
static inline int se_heap_map(SeCpu *c,SeHeap *h,uint64_t base,uint64_t size,uint8_t *data,int owned){
    pthread_mutex_lock(&h->gate);
    int rc=se_heap_map_unlocked(c,h,base,size,data,owned);
    pthread_mutex_unlock(&h->gate);return rc;
}
static inline uint64_t se_heap_oom(SeCpu *c,SeCrt *crt){
    /* Native Win32 fixed allocations share storage, not UCRT errno/new-mode.
     * A NULL CRT selects that allocation-failure contract. */
    if(!crt)return 0;
    se_store(c,crt->base+CRT_ERRNO,12,4);
    /* Calling a registered guest new-handler needs its own ABI/lifetime
       support. Stop explicitly instead of silently ignoring new-mode=1. */
    if(se_load(c,crt->base+CRT_NEW_MODE,4))c->error=SE_TARGET;
    return 0;
}
/* Post-prefix arena profile: one lazily zero-filled native mapping registered
 * as a single guest region, so large/many CRT allocations no longer consume
 * region slots. Power-of-two size classes (16B..1GiB) with LIFO free lists;
 * a live-block table makes free() accept only exact live block starts
 * (unknown/double free -> SE_MEMORY, as before). Every allocation is zeroed
 * (existing bridge policy). Freed blocks stay mapped like a real heap; no
 * Windows heap layout, coalescing, HeapValidate or realloc is claimed. */
typedef struct SeArenaSlot64{uint64_t address;uint32_t size_class;uint32_t live;uint64_t request;}SeArenaSlot64;
/* R21 crashdump1: publish this heap's region table + arena layout to the crash dumper (offsets only). */
static inline void se_crash_register_heap_obj64(const SeHeap*h){
 SeCrashHeapDesc64 d={h,SE_CRASH_U32OFF64(SeHeap,regions),SE_CRASH_U32OFF64(SeHeap,count),(uint32_t)sizeof(SeRegion),
  SE_CRASH_U32OFF64(SeRegion,base),SE_CRASH_U32OFF64(SeRegion,size),SE_CRASH_U32OFF64(SeRegion,data),
  SE_CRASH_U32OFF64(SeHeap,arena_base),SE_CRASH_U32OFF64(SeHeap,arena_size),SE_CRASH_U32OFF64(SeHeap,arena_top),
  SE_CRASH_U32OFF64(SeHeap,arena_slots),SE_CRASH_U32OFF64(SeHeap,arena_slot_cap),(uint32_t)sizeof(SeArenaSlot64),
  SE_CRASH_U32OFF64(SeArenaSlot64,address),SE_CRASH_U32OFF64(SeArenaSlot64,size_class),SE_CRASH_U32OFF64(SeArenaSlot64,live),
  SE_CRASH_U32OFF64(SeArenaSlot64,request)};
 se_crash_register_heap64(&d);
}
static inline unsigned se_arena_class64(uint64_t n){unsigned k=0;while((UINT64_C(16)<<k)<n)++k;return k;}
static inline SeArenaSlot64*se_arena_find64(SeHeap*h,uint64_t address,int insert){
 if(!h->arena_slots)return NULL;size_t mask=h->arena_slot_cap-1,i=(size_t)((address>>4)*UINT64_C(0x9e3779b97f4a7c15))&mask;
 for(size_t probe=0;probe<h->arena_slot_cap;++probe,i=(i+1)&mask){SeArenaSlot64*s=&h->arena_slots[i];
  if(s->live&&s->address==address)return s;
  if(!s->live&&s->address==address)return insert?s:NULL; /* own tombstone: reuse, one slot per address */
  if(!s->live&&!s->address)return insert?s:NULL; /* never-used slot ends the probe chain */
 }
 return NULL;
}
static inline int se_arena_grow_table64(SeHeap*h){
 size_t cap=h->arena_slot_cap?h->arena_slot_cap*2:4096;SeArenaSlot64*old=h->arena_slots;size_t old_cap=h->arena_slot_cap;
 SeArenaSlot64*n=calloc(cap,sizeof*n);if(!n)return -1;h->arena_slots=n;h->arena_slot_cap=cap;h->arena_slot_used=0;
 for(size_t i=0;i<old_cap;++i)if(old[i].live){SeArenaSlot64*s=se_arena_find64(h,old[i].address,1);*s=old[i];++h->arena_slot_used;}
 free(old);return 0;
}
/* This range belongs to the arena's private anonymous mapping. Preserve the
 * existing whole-size-class zero policy without faulting every unused page
 * into RAM. Only discard complete native pages inside the allocation: adjacent
 * live blocks can share either edge page (including on 16/64 KiB hosts).
 * Failed/unsupported advice falls back to the same memset as before. Never use
 * MADV_FREE here: it can expose the old bytes until memory pressure occurs. */
static inline void se_arena_zero64(uint8_t*data,size_t size){
 if(size<65536){memset(data,0,size);return;}
 long native_page=sysconf(_SC_PAGESIZE);
 if(native_page<=0){memset(data,0,size);return;}
 size_t page=(size_t)native_page,head=(page-(uintptr_t)data%page)%page;
 if(head>size)head=size;
 size_t middle=(size-head)/page*page;
 memset(data,0,head);
#if defined(__APPLE__)
 /* Added (iOS): Darwin's MADV_DONTNEED keeps the old bytes of anonymous
  * memory (it returns 0, so the block would be handed out dirty). Map fresh
  * zero pages over the whole-page middle instead (the arena is private
  * anonymous read/write memory, se_owner_map64 or the managed aperture), so
  * nothing is committed until used: jetsam counts the footprint. A failed
  * map (xnu keeps the old mapping) falls back to the memset. */
 if(middle){void*fresh=mmap(data+head,middle,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON|MAP_FIXED,-1,0);
  if(fresh!=(void*)(data+head))memset(data+head,0,middle);}
#else
 if(middle&&madvise(data+head,middle,MADV_DONTNEED))memset(data+head,0,middle);
#endif
 memset(data+head+middle,0,size-head-middle);
}
static inline uint64_t se_arena_malloc64(SeCpu*c,SeCrt*crt,SeHeap*h,uint64_t request){
 uint64_t n=request?request:1;if(n>h->arena_size)return se_capacity_stop64(c,"crt_arena_bytes",h->arena_top,h->arena_size,n);
 unsigned k=se_arena_class64(n);
 if(k>=SE_ARENA_CLASSES64)return se_capacity_stop64(c,"crt_arena_bytes",h->arena_top,h->arena_size,n);
 uint64_t size=UINT64_C(16)<<k,address=0;
 unsigned alloc_k=k;
 int reuse=h->arena_free_len[k]>0;
 if(reuse){
  address=h->arena_free_buf[k][h->arena_free_len[k]-1];
 }else if(h->arena_top<=h->arena_size&&size<=h->arena_size-h->arena_top){
  address=h->arena_base+h->arena_top;
 }else{
  /* Arena bump exhausted: gracefully borrow a free block from the smallest larger class. */
  for(unsigned j=k+1;j<SE_ARENA_CLASSES64;++j){
   if(h->arena_free_len[j]>0){alloc_k=j;size=UINT64_C(16)<<j;address=h->arena_free_buf[j][h->arena_free_len[j]-1];reuse=1;break;}
  }
  if(!reuse)return se_capacity_stop64(c,"crt_arena_bytes",h->arena_top,h->arena_size,size);
 }
 if((h->arena_slot_used+1)*2>h->arena_slot_cap&&se_arena_grow_table64(h))return se_heap_oom(c,crt);
 SeArenaSlot64*s=se_arena_find64(h,address,1);if(!s)return se_heap_oom(c,crt);
 if(reuse){
  --h->arena_free_len[alloc_k];
  h->arena_free[alloc_k]=h->arena_free_len[alloc_k]?h->arena_free_buf[alloc_k][h->arena_free_len[alloc_k]-1]:0;
 }else h->arena_top+=size;
 if(!s->address)++h->arena_slot_used;*s=(SeArenaSlot64){address,alloc_k,1,request};
 if(reuse)se_crash_event64(SE_CRASH_OP_AREUSE64,address,size);
 se_arena_zero64(h->arena_data+(address-h->arena_base),(size_t)size);++h->arena_live;return address;
}
static inline int se_arena_free64(SeCpu*c,SeHeap*h,uint64_t address){
 SeArenaSlot64*s=se_arena_find64(h,address,0);if(!s)return c->error=SE_MEMORY;
 unsigned k=s->size_class;s->live=0; /* keep address as tombstone so later probes continue */
 se_crash_event64(SE_CRASH_OP_AFREE64,address,UINT64_C(16)<<k);
 if(k<SE_ARENA_CLASSES64){
  if(h->arena_free_len[k]>=h->arena_free_cap[k]){
   size_t ncap=h->arena_free_cap[k]?h->arena_free_cap[k]*2:64;
   uint64_t*nbuf=(uint64_t*)realloc(h->arena_free_buf[k],ncap*sizeof(uint64_t));
   if(nbuf){h->arena_free_buf[k]=nbuf;h->arena_free_cap[k]=ncap;}
  }
  if(h->arena_free_len[k]<h->arena_free_cap[k]){
   h->arena_free_buf[k][h->arena_free_len[k]++]=address;
   h->arena_free[k]=address;
  }
 }
 --h->arena_live;return SE_OK;
}
/* Enable once, after the strict prefix. The arena must not overlap a region. */
static inline int se_heap_enable_arena64(SeCpu*c,SeHeap*h,uint64_t base,uint64_t size){
 if(c->error)return c->error;
 pthread_mutex_lock(&h->gate);
 if(h->arena_data||(base&4095)||(size&4095)||!size||size>(UINT64_C(16)<<(SE_ARENA_CLASSES64-1))){pthread_mutex_unlock(&h->gate);return c->error=SE_TARGET;}
 void*p=se_owner_map64(base,size,PROT_READ|PROT_WRITE);
 if(p==MAP_FAILED){pthread_mutex_unlock(&h->gate);return c->error=SE_TARGET;}
 if(se_heap_map_unlocked(c,h,base,size,p,0)){se_owner_unmap64(p,(size_t)size);pthread_mutex_unlock(&h->gate);return c->error;}
 h->arena_data=p;h->arena_base=base;h->arena_size=size;h->arena_top=0;pthread_mutex_unlock(&h->gate);se_crash_register_heap_obj64(h);return SE_OK;
}
static inline uint64_t se_heap_malloc_unlocked(SeCpu *c,SeCrt *crt,SeHeap *h,uint64_t request){
    if(h->arena_data)return se_arena_malloc64(c,crt,h,request);
    uint64_t n=request?request:1;
    if(n>SIZE_MAX||h->cursor>h->size||h->cursor>UINT64_MAX-15)return se_heap_oom(c,crt);
    uint64_t offset=(h->cursor+15)&~UINT64_C(15);
    if(h->count>=SE_HEAP_REGIONS)se_heap_keep_drain64(c,h); /* opt-in profile: kept spans never cause this OOM */
    if(offset>h->size||n>h->size-offset||h->count>=SE_HEAP_REGIONS)return se_heap_oom(c,crt);
    /* Zeroing is a defined policy of this bridge, not a Windows malloc
       guarantee. It also makes untouched bytes in independent fixtures stable. */
    #ifdef SE64_MANAGED_BACKING64
    uint8_t *data=se_identity_seed_alloc64(h->base,h->size,offset,n);
#else
    uint8_t *data=calloc((size_t)n,1);
#endif
    if(!data)return se_heap_oom(c,crt);
    uint64_t address=h->base+offset;
    if(se_heap_map_unlocked(c,h,address,n,data,1)){
#ifdef SE64_MANAGED_BACKING64
        se_identity_seed_free64(data);
#else
        free(data);
#endif
        return 0;}h->cursor=offset+n;
    return address;
}
static inline int se_heap_free_unlocked(SeCpu *c,SeHeap *h,uint64_t address){
    if(!address)return SE_OK;
    if(h->arena_data&&address>=h->arena_base&&address-h->arena_base<h->arena_size)return se_arena_free64(c,h,address);
    pthread_rwlock_wrlock(&h->regions_gate);
    for(size_t i=h->base_count;i<h->count;++i)if(h->owned[i]&&h->regions[i].base==address&&!se_heap_keep_freed64(h,address)){
        unsigned budget=0;
        if(se_heap_keep_free_enabled64(&budget)){
            /* Fidelity profile: the span stays published with its exact bytes
             * (nothing is zeroed - Windows only rewrites bookkeeping) and the
             * native storage stays alive, so a checked post-free touch
             * succeeds like on Windows. The block itself is dead: the
             * !se_heap_keep_freed64() guard above makes a second free fall
             * through to SE_MEMORY, and liveness helpers reject it. */
            if(h->keep_freed_count>=budget)se_heap_keep_retire64(c,h);
            h->keep_freed[h->keep_freed_count++]=address;
#ifdef SE64_REGION_STATS64
            __atomic_add_fetch(&se_epoch_free_ok64,1,__ATOMIC_RELAXED);
#endif
            se_regions_unlock_cause64(&h->regions_gate,SE_EPOCH_CAUSE_FREE);return SE_OK;
        }
        #ifdef SE64_MANAGED_BACKING64
        se_identity_seed_free64(h->regions[i].data);
#else
        free(h->regions[i].data);
#endif
        --h->count;h->regions[i]=h->regions[h->count];h->owned[i]=h->owned[h->count];c->region_count=h->count;
#ifdef SE64_REGION_STATS64
        __atomic_add_fetch(&se_epoch_free_ok64,1,__ATOMIC_RELAXED);
#endif
        se_regions_unlock_cause64(&h->regions_gate,SE_EPOCH_CAUSE_FREE);return SE_OK;
    }
    se_regions_unlock64(&h->regions_gate);return c->error=SE_MEMORY;
}
/* round21:se64-vb-threads: malloc/free of the shared process heap lock the
 * gate; every allocation path (imports, calloc, msvcp new, winheap) routes
 * through these two, so all arena/region table mutation is serialized. */
static inline uint64_t se_heap_malloc(SeCpu *c,SeCrt *crt,SeHeap *h,uint64_t request){
    pthread_mutex_lock(&h->gate);
    uint64_t address=se_heap_malloc_unlocked(c,crt,h,request);
    pthread_mutex_unlock(&h->gate);return address;
}
static inline int se_heap_free(SeCpu *c,SeHeap *h,uint64_t address){
    pthread_mutex_lock(&h->gate);
    int rc=se_heap_free_unlocked(c,h,address);
    pthread_mutex_unlock(&h->gate);return rc;
}
static inline int se_heap_malloc_import(SeCpu *c,SeCrt *crt,SeHeap *h){
    uint64_t result=se_heap_malloc(c,crt,h,se_winarg(c,0));if(c->error)return c->error;return se_crt_return(c,result);
}
#endif
