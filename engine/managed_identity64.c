#define _GNU_SOURCE
#include "managed_identity64.h"
#include "direct_memory64.h"
#include "region_epoch64.h"
#include <pthread.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#if defined(__APPLE__)
/* Added (iOS): <ucontext.h> needs _XOPEN_SOURCE there; ios_compat64.h brings
 * <sys/ucontext.h> and the Darwin register accessors (se_compat_uc_*). */
#include "ios_compat64.h"
#else
#include <ucontext.h>
#endif
#include <stdio.h>
/* Process owner, shared by main/child/native-provider DSOs. No static TLS
 * models: late dlopen after guest threads have started remains supported. */
typedef struct {uint64_t base,size;} SeIdentityBlock64;
__thread size_t se_identity_indices64[SE_IDENTITY_INDEX_SLOTS64];
__thread SeIdentityBinding64 se_identity_binding64;
static struct {
 pthread_mutex_t gate;
 SeDirectMapping64 aperture;
 SeIdentityBlock64 *blocks;
 size_t count,capacity;
 int active;
} owner={.gate=PTHREAD_MUTEX_INITIALIZER};
static int identity_signals;
static __thread SeIdentityFault64 identity_fault;
static int round_size(uint64_t n,uint64_t*out){if(!n||n>UINT64_MAX-4095)return 0;*out=(n+4095)&~UINT64_C(4095);return *out<=SIZE_MAX;}
int se_identity_active64(void){return __atomic_load_n(&owner.active,__ATOMIC_ACQUIRE);}
int se_identity_bind_cpu64(SeCpu*c){
 se_identity_binding64=(SeIdentityBinding64){0};
 if(!se_identity_active64()||!c||(c->region_count&&!c->regions)||c->region_gate||c->region_count_shared)return SE_TARGET;
 for(size_t i=0;i<c->region_count;++i){SeRegion*r=&c->regions[i];
  if(!r->size||r->base>UINT64_MAX-r->size)return SE_TARGET;
  for(size_t j=0;j<i;++j){SeRegion*p=&c->regions[j];if(r->base<p->base+p->size&&p->base<r->base+r->size)return SE_TARGET;}
 }
 se_identity_binding64=(SeIdentityBinding64){c,c->regions,se_identity_indices64,owner.aperture.base+owner.aperture.size,&identity_fault,&identity_signals};return SE_OK;
}
int se_identity_start64(int requested,uint64_t limit){
 pthread_mutex_lock(&owner.gate);
 if(owner.aperture.data||owner.count){pthread_mutex_unlock(&owner.gate);return SE_TARGET;}
 int rc=SE_OK;
 if(requested){
  if(limit<=65536||limit>SE_DIRECT_CEILING64||(limit&4095))rc=SE_TARGET;
  else if(se_direct_map64(&owner.aperture,65536,limit-65536,PROT_NONE))rc=SE_TARGET;
  else __atomic_store_n(&owner.active,1,__ATOMIC_RELEASE);
 }
 pthread_mutex_unlock(&owner.gate);
 /* A collision/unsupported page/ASan is an ordinary checked fallback. The
  * caller can report rc; no guest state or unrelated mapping was changed. */
 return rc;
}
int se_identity_owns64(const void*p,uint64_t size){
 uint64_t a=(uint64_t)(uintptr_t)p;SeDirectMapping64*m=&owner.aperture;
 return se_identity_active64()&&a>=m->base&&a-m->base<=m->size&&size<=m->size-(a-m->base);
}
void *se_identity_alloc64(uint64_t base,uint64_t size,int protection){
 uint64_t n;if(!round_size(size,&n)||protection&~(PROT_READ|PROT_WRITE)){errno=EINVAL;return MAP_FAILED;}
 if(!se_identity_active64())return mmap(NULL,(size_t)n,protection,MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE,-1,0);
 pthread_mutex_lock(&owner.gate);
 if((base&4095)||!se_identity_owns64((void*)(uintptr_t)base,n)){errno=EINVAL;goto fail;}
 for(size_t i=0;i<owner.count;++i)if(base<owner.blocks[i].base+owner.blocks[i].size&&owner.blocks[i].base<base+n){errno=EEXIST;goto fail;}
 if(owner.count==owner.capacity){size_t cap=owner.capacity?owner.capacity*2:64;
  if(cap<owner.capacity||cap>SIZE_MAX/sizeof(*owner.blocks)){errno=ENOMEM;goto fail;}
  void*p=realloc(owner.blocks,cap*sizeof(*owner.blocks));if(!p)goto fail;
  owner.blocks=p;owner.capacity=cap;
 }
 if(se_direct_protect64(&owner.aperture,base-owner.aperture.base,n,protection))goto fail;
 owner.blocks[owner.count++]=(SeIdentityBlock64){base,n};pthread_mutex_unlock(&owner.gate);return(void*)(uintptr_t)base;
fail:pthread_mutex_unlock(&owner.gate);return MAP_FAILED;
}
int se_identity_release64(void*p,uint64_t size){
 uint64_t n;if(!round_size(size,&n)){errno=EINVAL;return -1;}
 if(!se_identity_owns64(p,n))return munmap(p,(size_t)n);
 pthread_mutex_lock(&owner.gate);uint64_t base=(uint64_t)(uintptr_t)p;size_t i;
 for(i=0;i<owner.count;++i)if(owner.blocks[i].base==base&&owner.blocks[i].size==n)break;
 if(i==owner.count){errno=EINVAL;pthread_mutex_unlock(&owner.gate);return -1;}
 /* Atomic kernel replacement of ONLY a ledger-owned subrange. Unlike
  * mprotect+discard this has no intermediate partially discarded state on
  * failure. PROT_NONE anonymous replacement keeps the aperture reserved. */
 void*q=mmap(p,(size_t)n,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE|MAP_FIXED,-1,0);
 if(q==MAP_FAILED){pthread_mutex_unlock(&owner.gate);return -1;}
 if(q!=p)abort();
 owner.blocks[i]=owner.blocks[--owner.count];pthread_mutex_unlock(&owner.gate);return 0;
}
int se_identity_replace64(void*p,uint64_t size,const void*bytes){
 uint64_t n;if(!bytes||!round_size(size,&n)||size!=n)return SE_TARGET;
 pthread_mutex_lock(&owner.gate);size_t i;
 for(i=0;i<owner.count;++i)if(owner.blocks[i].base==(uintptr_t)p&&owner.blocks[i].size==n)break;
 if(i==owner.count){pthread_mutex_unlock(&owner.gate);return SE_TARGET;}
 /* No native mapping mutation here. Caller owns the stopped slot and the
  * process turn; stage/rollback buffers survive until registry publication. */
 memcpy(p,bytes,(size_t)n);pthread_mutex_unlock(&owner.gate);return SE_OK;
}
int se_identity_finish64(void){
 pthread_mutex_lock(&owner.gate);
 if(owner.count){pthread_mutex_unlock(&owner.gate);return SE_TARGET;}
 int rc=owner.aperture.data?se_direct_unmap64(&owner.aperture):SE_OK;
 if(!rc){se_identity_binding64=(SeIdentityBinding64){0};__atomic_store_n(&owner.active,0,__ATOMIC_RELEASE);free(owner.blocks);owner.blocks=NULL;owner.capacity=0;}
 pthread_mutex_unlock(&owner.gate);return rc;
}
/* Signal ownership is process-wide, fault context is per native thread.
 * Only exact assembly memory PCs and the exact active scalar operand recover.
 * All other faults go to the previous Android/libc/host handler unchanged. */
#define ID_DECL(n) \
 extern uint64_t se_id_load##n(uint64_t); \
 extern void se_id_store##n(uint64_t,uint64_t); \
 extern const char se_id_fault_l##n[],se_id_done_l##n[],se_id_fault_s##n[],se_id_done_s##n[];
ID_DECL(1) ID_DECL(2) ID_DECL(4) ID_DECL(8)
#undef ID_DECL
static struct sigaction identity_previous[2];
static sig_atomic_t identity_one_shot64[2];
_Static_assert(__atomic_always_lock_free(sizeof(sig_atomic_t),0),"signal one-shot claim must be lock-free");

/* ---- hwmem64: hardware-checked profile ------------------------------------
 * The descriptor table is authoritative; native protections must mirror it.
 * See docs/SE64-HWMEM.md. State changes happen under hw_state.gate (the epoch
 * hook runs inside the mutator's critical section); the fast path reads only
 * se_hw_fast64 + the slot table (1 byte per 1 MiB; 0 = checked path). */
#define HW_MAX_MARKS 4096
typedef struct {uint64_t lo,hi;} HwMark; /* slot index range [lo,hi) */
static uint8_t hw_slots[SE_HW_SLOTS64]; /* BSS, lazily zero */
static struct {
 pthread_mutex_t gate;
 SeRegion*regions;const size_t*count;
 int enabled,suspended,verify,reason;
 uint64_t validations,arms,disarms,faults,unexpected_faults,protect_calls,bad_base,bad_size,marked_slots;
 unsigned violators,violation_kinds;
 HwMark marks[HW_MAX_MARKS];size_t mark_count;
 struct {uint64_t base,size;} *ro;size_t ro_count,ro_cap; /* ranges already mprotect(PROT_READ) */
} hw_state={.gate=PTHREAD_MUTEX_INITIALIZER};
static long write_fd(int fd,const char*p,size_t n){return write(fd,p,n);}
static int hw_table_allows(uint64_t a,unsigned n,int write){
 /* Lock-free read of the authoritative table; diagnostics only. */
 SeRegion*t=hw_state.regions;const size_t*cnt=hw_state.count;if(!t||!cnt)return 0;size_t k=*cnt;
 for(size_t i=0;i<k;++i){const SeRegion*r=&t[i];
  if(a>=r->base&&n<=r->size&&a-r->base<=r->size-n&&(!write||r->writable))return 1;}
 return 0;
}
static size_t hw_ro_find(uint64_t base,uint64_t size){
 for(size_t i=0;i<hw_state.ro_count;++i)if(hw_state.ro[i].base==base&&hw_state.ro[i].size==size)return i;
 return SIZE_MAX;
}
static void hw_ro_drop(size_t i){hw_state.ro[i]=hw_state.ro[--hw_state.ro_count];}
static int hw_ro_add(uint64_t base,uint64_t size){
 if(hw_state.ro_count==hw_state.ro_cap){size_t cap=hw_state.ro_cap?hw_state.ro_cap*2:16;void*p=realloc(hw_state.ro,cap*sizeof(*hw_state.ro));if(!p)return -1;hw_state.ro=p;hw_state.ro_cap=cap;}
 hw_state.ro[hw_state.ro_count].base=base;hw_state.ro[hw_state.ro_count].size=size;++hw_state.ro_count;return 0;
}
static void hw_set_fast(int on){
 /* nslots first when disarming, slots first when arming: a torn reader sees
  * "disarmed" or a fully valid table, never a stale-pointer/old-count mix. */
 if(on){__atomic_store_n(&se_hw_fast64.slots,hw_slots,__ATOMIC_RELEASE);__atomic_store_n(&se_hw_fast64.nslots,SE_HW_SLOTS64,__ATOMIC_RELEASE);}
 else{__atomic_store_n(&se_hw_fast64.nslots,0,__ATOMIC_RELEASE);__atomic_store_n(&se_hw_fast64.slots,(const volatile uint8_t*)0,__ATOMIC_RELEASE);}
}
static int hw_add_mark(uint64_t base,uint64_t size,int kind,HwMark*nm,size_t*nn){
 /* Slots [base>>20, ceil(end>>20)) intersect the aperture. */
 hw_state.bad_base=base;hw_state.bad_size=size;hw_state.violation_kinds|=1u<<kind;++hw_state.violators;
 uint64_t lo=base>>SE_HW_SLOT_SHIFT64,hi=((base+size-1)>>SE_HW_SLOT_SHIFT64)+1;
 if(hi>SE_HW_SLOTS64)hi=SE_HW_SLOTS64;
 if(lo>=hi)return 0;
 if(*nn&&nm[*nn-1].hi>=lo&&nm[*nn-1].lo<=hi){ /* merge neighbour/overlap */
  if(lo<nm[*nn-1].lo)nm[*nn-1].lo=lo;if(hi>nm[*nn-1].hi)nm[*nn-1].hi=hi;return 0;}
 if(*nn==HW_MAX_MARKS)return -1;
 nm[(*nn)++]=(HwMark){lo,hi};return 0;
}
/* Recompute the violator set from the table, mirroring read-only protections.
 * Returns an SE_HW_* reason for the whole mode (OK = armed; per-slot exceptions
 * are in the marks). */
static int hw_validate_locked(void){
 ++hw_state.validations;
 if(!se_identity_active64())return SE_HW_NOT_ACTIVE;
 if(sysconf(_SC_PAGESIZE)!=4096)return SE_HW_PAGE;
 uint64_t lo=owner.aperture.base,hi=owner.aperture.base+owner.aperture.size;
 SeRegion*t=hw_state.regions;const size_t*cnt=hw_state.count;if(!t||!cnt)return SE_HW_TABLE;
 size_t k=*cnt;static HwMark nm[HW_MAX_MARKS];size_t nn=0;
 hw_state.violators=0;hw_state.violation_kinds=0;
 for(size_t i=0;i<k;++i){const SeRegion*r=&t[i];
  if(!r->size||r->base>UINT64_MAX-r->size){hw_state.bad_base=r->base;hw_state.bad_size=r->size;return SE_HW_TABLE;}
  uint64_t end=r->base+r->size;
  if(end<=lo||r->base>=hi)continue; /* entirely outside the aperture: checked path only */
  uint64_t cb=r->base<lo?lo:r->base,ce=end>hi?hi:end; /* clipped to the aperture */
  int kind=SE_HW_OK;
  if(r->base<lo||end>hi)kind=SE_HW_PARTIAL;
  else if((uintptr_t)r->data!=r->base)kind=SE_HW_NONIDENTITY;
  else if((r->base|r->size)&4095){
   /* Only the partial head/tail PAGES lack exact host-page bounds; the whole pages between are exact. Mark just the
    * slots holding the partial pages (e.g. a PE image whose size is not a page multiple keeps all but its last slot). */
   uint64_t pb=(r->base+4095)&~UINT64_C(4095),pe=end&~UINT64_C(4095);
   if(pb>=pe){kind=SE_HW_SUBPAGE;}
   else{
    if(r->base!=pb&&hw_add_mark(r->base&~UINT64_C(4095),4096,SE_HW_SUBPAGE,nm,&nn))return SE_HW_TABLE;
    if(end!=pe&&hw_add_mark(pe,4096,SE_HW_SUBPAGE,nm,&nn))return SE_HW_TABLE;
    kind=SE_HW_OK;
    size_t j=hw_ro_find(r->base,r->size);
    if(!r->writable){
     if(j==SIZE_MAX){
      if(mprotect((void*)(uintptr_t)pb,(size_t)(pe-pb),PROT_READ))kind=SE_HW_PROTECT;
      else{++hw_state.protect_calls;if(hw_ro_add(r->base,r->size))kind=SE_HW_PROTECT;}
     }
    }else if(j!=SIZE_MAX){
     if(mprotect((void*)(uintptr_t)pb,(size_t)(pe-pb),PROT_READ|PROT_WRITE))kind=SE_HW_PROTECT;
     else{++hw_state.protect_calls;hw_ro_drop(j);}
    }
   }
  }else{
   size_t j=hw_ro_find(r->base,r->size);
   if(!r->writable){
    if(j==SIZE_MAX){
     if(mprotect((void*)(uintptr_t)r->base,(size_t)r->size,PROT_READ))kind=SE_HW_PROTECT;
     else{++hw_state.protect_calls;if(hw_ro_add(r->base,r->size))kind=SE_HW_PROTECT;}
    }
   }else if(j!=SIZE_MAX){
    if(mprotect((void*)(uintptr_t)r->base,(size_t)r->size,PROT_READ|PROT_WRITE))kind=SE_HW_PROTECT;
    else{++hw_state.protect_calls;hw_ro_drop(j);}
   }
  }
  if(kind&&hw_add_mark(cb,ce-cb,kind,nm,&nn))return SE_HW_TABLE;
 }
 /* Forget read-only marks whose descriptor vanished (decommit/release already
  * reset the native protection). */
 for(size_t j=0;j<hw_state.ro_count;){
  int live=0;
  for(size_t i=0;i<k;++i)if(t[i].base==hw_state.ro[j].base&&t[i].size==hw_state.ro[j].size){live=1;break;}
  if(live){++j;continue;}
  hw_ro_drop(j);
 }
 /* Apply: restore old exception slots, then set the new ones. Slot 0 (the
  * 64 KiB null guard) is never eligible. */
 for(size_t m=0;m<hw_state.mark_count;++m)for(uint64_t x=hw_state.marks[m].lo;x<hw_state.marks[m].hi;++x)hw_slots[x]=1;
 hw_slots[0]=0;
 uint64_t marked=0;
 for(size_t m=0;m<nn;++m){hw_state.marks[m]=nm[m];for(uint64_t x=nm[m].lo;x<nm[m].hi;++x){hw_slots[x]=0;++marked;}}
 hw_state.mark_count=nn;hw_state.marked_slots=marked;
 return SE_HW_OK;
}
static void hw_apply_locked(void){
 int rc=hw_state.enabled?hw_validate_locked():SE_HW_NOT_ACTIVE;
 if(rc==SE_HW_OK&&hw_state.suspended)rc=SE_HW_SUSPENDED;
 hw_state.reason=rc;
 int want=rc==SE_HW_OK;
 int old=__atomic_load_n(&se_hw_fast64.nslots,__ATOMIC_RELAXED)!=0;
 if(want&&!old)++hw_state.arms;
 if(!want&&old)++hw_state.disarms;
 if(want!=old)hw_set_fast(want);
}
static void hw_epoch_hook(void){
 pthread_mutex_lock(&hw_state.gate);
 if(hw_state.enabled)hw_apply_locked();
 pthread_mutex_unlock(&hw_state.gate);
}
int se_hw_arm64(SeRegion*regions,const size_t*count){
 pthread_mutex_lock(&hw_state.gate);
 int rc=SE_TARGET;
 if(!hw_state.enabled&&se_identity_active64()&&regions&&count&&sysconf(_SC_PAGESIZE)==4096){
  hw_state.regions=regions;hw_state.count=count;hw_state.suspended=0;
  uint64_t lim=(owner.aperture.base+owner.aperture.size)>>SE_HW_SLOT_SHIFT64;
  if(lim>SE_HW_SLOTS64)lim=SE_HW_SLOTS64;
  memset(hw_slots,0,sizeof hw_slots);memset(hw_slots+1,1,(size_t)lim-1);
  hw_state.mark_count=0;hw_state.enabled=1;
  hw_apply_locked();
  __atomic_store_n(&se_hw_hook64,hw_epoch_hook,__ATOMIC_RELEASE);
  rc=SE_OK; /* armed or not: the reason is in the stats; the checked path is correct either way */
 }
 pthread_mutex_unlock(&hw_state.gate);return rc;
}
void se_hw_disarm64(void){
 pthread_mutex_lock(&hw_state.gate);
 __atomic_store_n(&se_hw_hook64,(void(*)(void))0,__ATOMIC_RELEASE);
 hw_state.enabled=0;hw_state.reason=SE_HW_NOT_ACTIVE;
 if(__atomic_load_n(&se_hw_fast64.nslots,__ATOMIC_RELAXED))++hw_state.disarms;
 hw_set_fast(0);
 pthread_mutex_unlock(&hw_state.gate);
}
void se_hw_suspend64(void){pthread_mutex_lock(&hw_state.gate);++hw_state.suspended;if(hw_state.enabled)hw_apply_locked();pthread_mutex_unlock(&hw_state.gate);}
void se_hw_resume64(void){pthread_mutex_lock(&hw_state.gate);if(hw_state.suspended)--hw_state.suspended;if(hw_state.enabled)hw_apply_locked();pthread_mutex_unlock(&hw_state.gate);}
void se_hw_set_verify64(int v){hw_state.verify=v!=0;}
uint64_t se_hw_fault_count64(void){return __atomic_load_n(&hw_state.faults,__ATOMIC_RELAXED);}
void se_hw_stats64(SeHwStats64*o){
 pthread_mutex_lock(&hw_state.gate);
 uint64_t eligible=0;
 if(hw_state.enabled){uint64_t lim=(owner.aperture.base+owner.aperture.size)>>SE_HW_SLOT_SHIFT64;if(lim>SE_HW_SLOTS64)lim=SE_HW_SLOTS64;for(uint64_t x=0;x<lim;++x)eligible+=hw_slots[x];}
 *o=(SeHwStats64){hw_state.validations,hw_state.arms,hw_state.disarms,__atomic_load_n(&hw_state.faults,__ATOMIC_RELAXED),__atomic_load_n(&hw_state.unexpected_faults,__ATOMIC_RELAXED),hw_state.protect_calls,
  __atomic_load_n(&se_hw_fast64.nslots,__ATOMIC_RELAXED)!=0,hw_state.reason,hw_state.suspended,hw_state.bad_base,hw_state.bad_size,hw_state.marked_slots,eligible,hw_state.violators,hw_state.violation_kinds};
 pthread_mutex_unlock(&hw_state.gate);
}
/* Page-exact mirror audit through the kernel's own view (/proc/self/maps),
 * restricted to ELIGIBLE slots (exception slots are checked-path territory).
 * Pass 1: every accessible native page must be covered by a descriptor with
 * the same writability. Pass 2: every descriptor page must be accessible with
 * the descriptor's permission. PROT_NONE VMAs (the reserved aperture) are skipped. */
typedef struct {uint64_t lo,hi;int w;} HwMap;
long se_hw_audit_maps64(uint64_t*first_bad){
 FILE*f=fopen("/proc/self/maps","r");if(!f)return -1;
 pthread_mutex_lock(&hw_state.gate);
 uint64_t lo=owner.aperture.base,hi=owner.aperture.base+owner.aperture.size;
 SeRegion*t=hw_state.regions;const size_t*cnt=hw_state.count;size_t k=cnt?*cnt:0;long bad=0;char line[512];
 size_t cap=1024,n=0;HwMap*maps=malloc(cap*sizeof*maps);
 while(maps&&fgets(line,sizeof line,f)){
  unsigned long long a,b;char perms[8];if(sscanf(line,"%llx-%llx %7s",&a,&b,perms)!=3)continue;
  if(b<=lo||a>=hi)continue;if(a<lo)a=lo;if(b>hi)b=hi;
  int r=perms[0]=='r',w=perms[1]=='w';if(!r&&!w)continue;
  if(n==cap){cap*=2;void*q=realloc(maps,cap*sizeof*maps);if(!q){free(maps);maps=NULL;break;}maps=q;}
  maps[n++]=(HwMap){a,b,w};
 }
 fclose(f);
 if(!maps){pthread_mutex_unlock(&hw_state.gate);return -1;}
 for(size_t m=0;m<n;++m)for(uint64_t pg=maps[m].lo;pg<maps[m].hi;pg+=4096){
  if(!hw_slots[pg>>SE_HW_SLOT_SHIFT64])continue;
  int covered=0,cw=0;
  for(size_t i=0;i<k;++i){const SeRegion*q=&t[i];if(pg>=q->base&&pg-q->base<q->size){covered=1;cw=q->writable;break;}}
  if(!covered||(maps[m].w!=(cw!=0))){if(!bad&&first_bad)*first_bad=pg;++bad;}
 }
 for(size_t i=0;i<k;++i){const SeRegion*q=&t[i];
  uint64_t ce=q->base+q->size;if(ce<=lo||q->base>=hi)continue;
  uint64_t a=q->base<lo?lo:q->base,e=ce>hi?hi:ce;size_t m=0;
  for(uint64_t pg=a&~UINT64_C(4095);pg<e;pg+=4096){
   if(!hw_slots[pg>>SE_HW_SLOT_SHIFT64])continue;
   while(m<n&&maps[m].hi<=pg)++m;
   int ok=m<n&&maps[m].lo<=pg&&maps[m].w==(q->writable!=0);
   if(!ok){if(!bad&&first_bad)*first_bad=pg;++bad;}
  }
 }
 free(maps);pthread_mutex_unlock(&hw_state.gate);return bad;
}

/* ---- hwmem64 inline form: fault table registry ------------------------------
 * Each link unit contributes its "se_hw_ex" section: (int32 pc_rel, int32 label_rel) pairs, each relative to its own
 * address. The merged, pc-sorted absolute table is immutable once published (old tables are leaked on purpose), so
 * the signal handler reads it with one acquire load and no locks/allocation. */
typedef struct {uintptr_t pc,label;} HwEx;
typedef struct {size_t n;HwEx v[];} HwExTab;
static HwExTab*hw_ex_tab;
static pthread_mutex_t hw_ex_gate=PTHREAD_MUTEX_INITIALIZER;
static const void**hw_ex_seen;static size_t hw_ex_seen_n,hw_ex_seen_cap;
static int hw_ex_cmp(const void*a,const void*b){uintptr_t x=((const HwEx*)a)->pc,y=((const HwEx*)b)->pc;return x<y?-1:x>y;}
void se_hw_register_ex64(const void*begin,const void*end){
 if(!begin||(const char*)end<=(const char*)begin||(((uintptr_t)end-(uintptr_t)begin)&7))return;
 pthread_mutex_lock(&hw_ex_gate);
 for(size_t i=0;i<hw_ex_seen_n;++i)if(hw_ex_seen[i]==begin){pthread_mutex_unlock(&hw_ex_gate);return;}
 if(hw_ex_seen_n==hw_ex_seen_cap){size_t cap=hw_ex_seen_cap?hw_ex_seen_cap*2:64;void*p=realloc(hw_ex_seen,cap*sizeof*hw_ex_seen);if(!p){pthread_mutex_unlock(&hw_ex_gate);return;}hw_ex_seen=p;hw_ex_seen_cap=cap;}
 hw_ex_seen[hw_ex_seen_n++]=begin;
 size_t add=((uintptr_t)end-(uintptr_t)begin)/8,old=hw_ex_tab?hw_ex_tab->n:0;
 HwExTab*t=malloc(sizeof(HwExTab)+(old+add)*sizeof(HwEx));if(!t){pthread_mutex_unlock(&hw_ex_gate);return;}
 if(old)memcpy(t->v,hw_ex_tab->v,old*sizeof(HwEx));
 const int32_t*p=begin;
 for(size_t i=0;i<add;++i,p+=2)t->v[old+i]=(HwEx){(uintptr_t)(p)+(intptr_t)p[0],(uintptr_t)(p+1)+(intptr_t)p[1]};
 t->n=old+add;qsort(t->v,t->n,sizeof(HwEx),hw_ex_cmp);
 __atomic_store_n(&hw_ex_tab,t,__ATOMIC_RELEASE);
 pthread_mutex_unlock(&hw_ex_gate);
}
static uintptr_t hw_ex_find(uintptr_t pc){
 HwExTab*t=__atomic_load_n(&hw_ex_tab,__ATOMIC_ACQUIRE);if(!t)return 0;
 size_t lo=0,hi=t->n;
 while(lo<hi){size_t m=(lo+hi)/2;if(t->v[m].pc<pc)lo=m+1;else hi=m;}
 return lo<t->n&&t->v[lo].pc==pc?t->v[lo].label:0;
}
static uintptr_t id_pc(void*raw){ucontext_t*u=raw;
#if defined(__APPLE__)
 (void)u;return se_compat_uc_pc(raw);
#elif defined(__aarch64__)
 return u->uc_mcontext.pc;
#else
 return (uintptr_t)u->uc_mcontext.gregs[REG_RIP];
#endif
}
static void id_resume(void*raw,uintptr_t pc){ucontext_t*u=raw;
#if defined(__APPLE__)
 (void)u;se_compat_uc_set_pc(raw,pc);*se_compat_uc_reg(raw,0)=0;
#elif defined(__aarch64__)
 u->uc_mcontext.pc=pc;u->uc_mcontext.regs[0]=0;
#else
 u->uc_mcontext.gregs[REG_RIP]=(greg_t)pc;u->uc_mcontext.gregs[REG_RAX]=0;
#endif
}
static void id_jump(void*raw,uintptr_t pc){ucontext_t*u=raw;
#if defined(__APPLE__)
 (void)u;se_compat_uc_set_pc(raw,pc);
#elif defined(__aarch64__)
 u->uc_mcontext.pc=pc;
#else
 u->uc_mcontext.gregs[REG_RIP]=(greg_t)pc;
#endif
}
static uintptr_t id_recovery(uintptr_t pc,int write,unsigned n){
#define ID_CASE(z) if(n==z&&pc==(uintptr_t)(write?se_id_fault_s##z:se_id_fault_l##z))return(uintptr_t)(write?se_id_done_s##z:se_id_done_l##z);
 ID_CASE(1) ID_CASE(2) ID_CASE(4) ID_CASE(8)
#undef ID_CASE
 return 0;
}
/* Scalar leaf PCs retain CPU/address in the declared native registers. ARM loads first preserve CPU
 * in x2, separate from the destination x0, before issuing the faultable load.
 * Validate the exact PC, bound native thread/CPU, aperture and si_addr before
 * reading/writing that CPU. No fast access has to publish mutable TLS state. */
#define SCALAR_DECL(n) \
 extern const char se_scalar_fault_l##n[],se_scalar_done_l##n[],se_scalar_fault_s##n[],se_scalar_done_s##n[];
SCALAR_DECL(1) SCALAR_DECL(2) SCALAR_DECL(4) SCALAR_DECL(8)
#undef SCALAR_DECL
static uintptr_t id_scalar_recovery(void*raw,siginfo_t*info,SeCpu**cpu){
 uintptr_t pc=id_pc(raw),resume=0;unsigned width=0;int write=0;
#define SCALAR_CASE(n) \
 if(pc==(uintptr_t)se_scalar_fault_l##n){width=n;resume=(uintptr_t)se_scalar_done_l##n;} \
 else if(pc==(uintptr_t)se_scalar_fault_s##n){width=n;write=1;resume=(uintptr_t)se_scalar_done_s##n;}
 SCALAR_CASE(1) SCALAR_CASE(2) SCALAR_CASE(4) SCALAR_CASE(8)
#undef SCALAR_CASE
 if(!resume||!info||info->si_code<=0)return 0;
 ucontext_t*u=raw;SeCpu*c;uint64_t address;
#if defined(__APPLE__)
 (void)u;c=(SeCpu*)(uintptr_t)*se_compat_uc_reg(raw,write?0:2);address=*se_compat_uc_reg(raw,1);
#elif defined(__aarch64__)
 c=(SeCpu*)(uintptr_t)u->uc_mcontext.regs[write?0:2];address=u->uc_mcontext.regs[1];
#else
 (void)write;c=(SeCpu*)(uintptr_t)u->uc_mcontext.gregs[REG_RDI];address=(uint64_t)u->uc_mcontext.gregs[REG_RSI];
#endif
 SeIdentityBinding64*b=&se_identity_binding64;
 int hw=__atomic_load_n(&hw_state.enabled,__ATOMIC_ACQUIRE);
 if(!c||c!=b->cpu||identity_fault.cpu||(!hw&&(c->regions!=b->regions||c->region_gate||c->region_count_shared))||address<65536||address>=b->limit||width>b->limit-address||
    (address&(width-1))||(uint64_t)(uintptr_t)info->si_addr<address||
    (uint64_t)(uintptr_t)info->si_addr-address>=width)return 0;
 if(hw){__atomic_add_fetch(&hw_state.faults,1,__ATOMIC_RELAXED);
  if(hw_state.verify&&hw_table_allows(address,width,write)){
   static const char m[]="hwmem VERIFY MISMATCH: native fault at an address the checked table accepts\n";
   (void)!write_fd(2,m,sizeof m-1);abort();
  }
 }
 *cpu=c;return resume;
}
static void id_handler(int sig,siginfo_t*info,void*raw){
 uintptr_t resume=0;
 if(__atomic_load_n(&hw_state.enabled,__ATOMIC_ACQUIRE)&&info&&info->si_code>0){
  /* Inline-form site: redirect to the recovery label of the faulting instruction; registers/stack are exactly the
   * compiler's asm-goto state. The label code sets error=SE_MEMORY itself. */
  uintptr_t label=hw_ex_find(id_pc(raw));uint64_t sa=(uint64_t)(uintptr_t)info->si_addr;
  if(label&&sa>=65536&&sa<owner.aperture.base+owner.aperture.size){__atomic_add_fetch(&hw_state.faults,1,__ATOMIC_RELAXED);id_jump(raw,label);return;}
 }
 if(identity_fault.cpu&&info&&info->si_code>0&&
    (uint64_t)(uintptr_t)info->si_addr>=identity_fault.address&&
    (uint64_t)(uintptr_t)info->si_addr-identity_fault.address<identity_fault.width)
  resume=id_recovery(id_pc(raw),identity_fault.write,identity_fault.width);
 if(resume){identity_fault.cpu->error=SE_MEMORY;id_resume(raw,resume);return;}
 SeCpu*scalar_cpu=NULL;resume=id_scalar_recovery(raw,info,&scalar_cpu);
 if(resume){scalar_cpu->error=SE_MEMORY;id_resume(raw,resume);return;}
 int channel=sig==SIGBUS;
 struct sigaction previous=identity_previous[channel];
 const struct sigaction*old=&previous;
 /* Preserve the previous owner's one-shot policy for FOREIGN delivery.
  * An owned guest fault does not invoke/consume that previous handler.
  * Atomic claim prevents two native threads calling a one-shot owner. */
 if(old->sa_handler!=SIG_IGN&&(old->sa_flags&SA_RESETHAND)&&
    __atomic_exchange_n(&identity_one_shot64[channel],1,__ATOMIC_RELAXED)){
  previous.sa_handler=SIG_DFL;previous.sa_flags=0;
 }
 if(old->sa_handler==SIG_IGN)return;
 if(old->sa_handler!=SIG_DFL&&old->sa_handler!=SIG_IGN){
  if(old->sa_flags&SA_SIGINFO)old->sa_sigaction(sig,info,raw);else old->sa_handler(sig);
  return;
 }
 /* Re-deliver foreign/default signals with the prior disposition. A real
  * synchronous default fault will terminate at its original PC on retry. */
 sigaction(sig,old,NULL);
 raise(sig);
}
int se_identity_fault_install64(void){
 if(identity_signals)return SE_TARGET;
 struct sigaction action;
 for(int i=0;i<2;++i){int sig=i?SIGBUS:SIGSEGV;
  if(sigaction(sig,NULL,&identity_previous[i]))return SE_TARGET;
  __atomic_store_n(&identity_one_shot64[i],0,__ATOMIC_RELAXED);
 }
 for(int i=0;i<2;++i){
  action=identity_previous[i];action.sa_sigaction=id_handler;
  action.sa_flags=(action.sa_flags&~SA_RESETHAND)|SA_SIGINFO;
  if(sigaction(i?SIGBUS:SIGSEGV,&action,NULL)){
   if(i)sigaction(SIGSEGV,&identity_previous[0],NULL);
   return SE_TARGET;
  }
 }
 identity_signals=1;return SE_OK;
}
int se_identity_fault_remove64(void){
 if(!identity_signals)return SE_TARGET;
 struct sigaction a,b;
 if(sigaction(SIGSEGV,NULL,&a)||sigaction(SIGBUS,NULL,&b)||a.sa_sigaction!=id_handler||b.sa_sigaction!=id_handler)return SE_TARGET;
 struct sigaction restore[2]={identity_previous[0],identity_previous[1]};
 for(int i=0;i<2;++i)if((restore[i].sa_flags&SA_RESETHAND)&&__atomic_load_n(&identity_one_shot64[i],__ATOMIC_RELAXED)){restore[i].sa_handler=SIG_DFL;restore[i].sa_flags=0;}
 if(sigaction(SIGBUS,&restore[1],NULL)||sigaction(SIGSEGV,&restore[0],NULL))return SE_TARGET;
 identity_signals=0;return SE_OK;
}
uint64_t se_identity_native_load64(SeCpu*c,uint64_t a,unsigned n){
 if(!identity_signals||identity_fault.cpu||!c||!se_identity_owns64((void*)(uintptr_t)a,n)||(n!=1&&n!=2&&n!=4&&n!=8)||(a&(n-1))){if(c)c->error=SE_TARGET;return 0;}
 identity_fault.cpu=c;identity_fault.address=a;identity_fault.width=n;identity_fault.write=0;
 uint64_t v=n==1?se_id_load1(a):n==2?se_id_load2(a):n==4?se_id_load4(a):se_id_load8(a);
 identity_fault.cpu=NULL;return v;
}
void se_identity_native_store64(SeCpu*c,uint64_t a,uint64_t v,unsigned n){
 if(!identity_signals||identity_fault.cpu||!c||!se_identity_owns64((void*)(uintptr_t)a,n)||(n!=1&&n!=2&&n!=4&&n!=8)||(a&(n-1))){if(c)c->error=SE_TARGET;return;}
 identity_fault.cpu=c;identity_fault.address=a;identity_fault.width=n;identity_fault.write=1;
 if(n==1)se_id_store1(a,v);else if(n==2)se_id_store2(a,v);else if(n==4)se_id_store4(a,v);else se_id_store8(a,v);
 identity_fault.cpu=NULL;
}
void *se_identity_seed_alloc64(uint64_t base,uint64_t size,uint64_t offset,uint64_t n){
 if(offset>size||n>size-offset||n>SIZE_MAX)return NULL;
 if(!se_identity_owns64((void*)(uintptr_t)base,size))return calloc((size_t)n,1);
 /* Seed heaps are fixed-size and their heap gate serializes allocation and
  * destruction. A process cannot have two heaps at the same guest base. */
 pthread_mutex_lock(&owner.gate);int found=0;
 uint64_t rounded;if(!round_size(size,&rounded)){pthread_mutex_unlock(&owner.gate);return NULL;}
 for(size_t i=0;i<owner.count;++i)if(owner.blocks[i].base==base&&owner.blocks[i].size==rounded)found=1;
 pthread_mutex_unlock(&owner.gate);
 if(!found&&se_identity_alloc64(base,size,PROT_READ|PROT_WRITE)==MAP_FAILED)return NULL;
 void*p=(void*)(uintptr_t)(base+offset);memset(p,0,(size_t)n);return p;
}
void se_identity_seed_free64(void*p){if(p&&!se_identity_owns64(p,1))free(p);}
void se_identity_seed_destroy64(uint64_t base){
 if(!se_identity_owns64((void*)(uintptr_t)base,1))return;
 pthread_mutex_lock(&owner.gate);uint64_t n=0;
 for(size_t i=0;i<owner.count;++i)if(owner.blocks[i].base==base){n=owner.blocks[i].size;break;}
 pthread_mutex_unlock(&owner.gate);
 if(n&&se_identity_release64((void*)(uintptr_t)base,n))abort();
}
