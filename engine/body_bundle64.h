/* Runtime resolver for the private/generated AOT body bundle.  The bundle is
 * a separate shared object so Android can package it beside the engine JNI
 * library without embedding thousands of generated bodies in the engine. */
#ifndef SE64_BODY_BUNDLE64_H
#define SE64_BODY_BUNDLE64_H
#include "body_abi64.h"
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include "dispatch_fast64.h"
/* SE64_DIRECT_CALLS is a bundle/driver compile profile, never part of the
 * immutable runtime.h identity: a TU that is built with it includes the site
 * helper header here instead of at the tail of runtime.h (which must stay
 * byte-identical so every pinned capture's ABI runtime_sha256 still admits). */
#ifdef SE64_DIRECT_CALLS
#include "direct_calls64.h"
#endif
#ifdef SE64_DISPATCH_FRONT64
/* dispatch_front64.py (driver build option): the driver text defines the
 * publisher of its dispatch front cache; the bundle-serving routes call it
 * immediately before the unchanged invoke (here and in postprefix_swap64.h). */
static void se64_front_publish64(uint64_t target,SeBodyEntry64 entry);
#endif
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <sched.h>

typedef struct {
 uint64_t target;
 const char *image_sha256;
 const char *source_sha256;
 const SeBodyAbi64 *(*abi)(void);
 SeBodyEntry64 entry;
} SeBodyBundleRecord64;
typedef const SeBodyBundleRecord64 *(*SeBodyBundleFind64)(uint64_t);
typedef const SeBodyBundleRecord64 *(*SeBodyBundleFindLabel64)(uint64_t);
typedef const char *(*SeBodyBundleRuntime64)(void);
typedef uint64_t (*SeBodyBundleNearest64)(uint64_t);
typedef size_t (*SeBodyBundleCount64)(void);
#ifndef SE64_BUNDLE_ADMISSION_CACHE
#define SE64_BUNDLE_ADMISSION_CACHE 0
#endif
#if SE64_BUNDLE_ADMISSION_CACHE != 0 && SE64_BUNDLE_ADMISSION_CACHE != 1
#error SE64_BUNDLE_ADMISSION_CACHE must be 0 or 1
#endif
#define SE_BODY_ADMISSION_SLOTS64 1024u
/* The module, runtime SHA and record manifests are immutable once loaded.
 * Default: retain one atomic immutable root-record pointer. Labels are
 * admitted each time because their requested target differs from the root.
 * Optional admission cache: avoid repeated root lookup
 * and full ABI/digest admission for a bounded working set; publish one atomic
 * immutable record pointer per slot, safe even with concurrent readers.
 * This does not change the bundle's record ABI or its already-hashed root index. */
typedef struct { void *module; SeBodyBundleFind64 find; SeBodyBundleFindLabel64 find_label; SeBodyBundleRuntime64 runtime;
 SeBodyBundleRuntime64 identity; SeBodyBundleNearest64 nearest;
 SeBodyBundleCount64 count, label_count;
 int initializing; /* native lazy-load gate, zero-initialized with the handle */
 /* Legacy diagnostic fields; never used as a concurrent cache key. */
 int runtime_verified; uint64_t cached_target; const SeBodyBundleRecord64 *cached_record;
 /* SE64_DISPATCH_FAST only: the runtime() pointer whose pin was verified.
  * The bundle module and every string it returns are immutable once loaded,
  * so the same pointer proves the same pin and a different pointer simply
  * re-runs the strcmp. Never written by the default (fast-off) path. */
 const char *verified_runtime;
#if SE64_BUNDLE_ADMISSION_CACHE
 /* Root entries only: one atomic immutable-record pointer is the entire cache
  * key/value. Interior labels retain lookup/admission because record->target
  * is their owner root, not the requested label. No negative entries. Handles
  * and their dlopen references live for the whole continuation, as before. */
 const SeBodyBundleRecord64 *admitted[SE_BODY_ADMISSION_SLOTS64];
#endif
} SeBodyBundleHandle64;

static inline size_t se_body_admission_slot64(uint64_t target){
 return (size_t)((target*UINT64_C(0x9e3779b97f4a7c15))>>40)&(SE_BODY_ADMISSION_SLOTS64-1u);
}

/* Opt-in (SE64_DISPATCH_FAST=1) per-thread memo of admitted records.
 * Records and their ABI manifests are immutable after the acquire in
 * se_body_bundle_load64, so a memoized record needs no re-admission; the
 * entry is only stored after the unchanged find/manifest checks passed. The
 * handle pointer is part of the key because a driver owns more than one
 * handle (the dispatch bundle and the post-prefix swap bundle). */
#define SE_BODY_TCACHE64 512u
#define SE_BODY_TCACHE_WAYS64 2u
typedef struct {
 const SeBodyBundleHandle64 *handle;
 uint64_t target;
 const SeBodyBundleRecord64 *record;
} SeBodyTCacheSlot64;
static _Thread_local SeBodyTCacheSlot64 se_body_tcache64[SE_BODY_TCACHE64*SE_BODY_TCACHE_WAYS64];
static inline size_t se_body_tcache_slot64(uint64_t target){
 return (size_t)((target*UINT64_C(0x9e3779b97f4a7c15))>>40)&(SE_BODY_TCACHE64-1u);
}

/* Match the Android unknown-body frontier on HOST when the caller explicitly
 * requests bundle-only execution.  The helper changes only SeCpu.error. */
static inline int se_body_bundle_unknown_detail64(SeBodyBundleHandle64 *h,SeCpu *c,uint64_t target){
 if(!c)return -1;
 const char *id=h&&h->identity?h->identity():"legacy-no-bundle-id";
 const char *runtime=h&&h->runtime?h->runtime():"unavailable";
 uint64_t nearest=h&&h->nearest?h->nearest(target):0;
 char symbol[96];
 if(nearest)snprintf(symbol,sizeof symbol,"se_body_entry_body_%016llx+0x%llx",(unsigned long long)nearest,(unsigned long long)(target-nearest));
 else strcpy(symbol,"unavailable-rebuild-bundle-with-diagnostics");
 fprintf(stderr,"body_bundle_unknown_stop64 target=0x%llx pc=0x%llx thread=%ld teb=0x%llx nearest_symbol=%s nearest_is_lower_root=1 bundle_id=%s runtime_sha256=%s status=SE_TARGET\n",
  (unsigned long long)target,(unsigned long long)c->rip,(long)SE64_OS_GETTID(),
  (unsigned long long)c->gs_base,symbol,id,runtime);
 if(!c->error)c->error=SE_TARGET;
 return c->error;
}
static inline int se_body_bundle_unknown_stop64(SeCpu *c,uint64_t target){
 return se_body_bundle_unknown_detail64(NULL,c,target);
}

/* Keep the manifest ABI contract identical to se_body_manifest_ok64 in the
 * HOST request loader, without compiling its request/filesystem path on Android. */
static inline int se_body_bundle_manifest_ok64(const SeBodyAbi64*a,uint64_t target,
                                                const char*image,const char*runtime,
                                                const char*source){
 const size_t offsets[]={SE_BODY_CPU_FIELDS64(SE_BODY_OFFSET64)};
 return a&&a->version==1&&a->cpu_size==sizeof(SeCpu)&&a->pointer_size==sizeof(void*)&&
  a->fields==SE_BODY_FIELD_COUNT64&&a->original_target==target&&
  !memcmp(a->offsets,offsets,sizeof(offsets))&&!memcmp(a->image_sha256,image,65)&&
  !memcmp(a->runtime_sha256,runtime,65)&&!memcmp(a->source_sha256,source,65);
}
static inline int se_body_bundle_image_pinned64(const char *sha){
 static const char *const pins[]={
  "9b0fc7880c4b12d436bfb59bcae64868f176dbc04010adbd9bc2ecb64bc8ed3f",
  "1d6f5aa25ac2f1e55d3fd89cd5b33edd4de3709bf0353c75ab8645cebc087fa5",
  "9460709339701ad471a5cabe6365355f4d586dc4fcb86507c1331839dc555446"
 };
 if(!sha)return 0;for(size_t i=0;i<sizeof(pins)/sizeof(pins[0]);++i)if(!memcmp(sha,pins[i],65))return 1;return 0;
}
/* A release-published module is the commit record for all resolved exports.
 * Only initialization takes the per-handle native gate; release before entry(c),
 * whose original code may recursively resolve another bundle body. */
static inline int se_body_bundle_load_locked64(SeBodyBundleHandle64 *h){
 if(__atomic_load_n(&h->module,__ATOMIC_ACQUIRE))return h->find&&h->find_label&&h->runtime?0:-1;
const char *path=getenv("SE64_BODY_BUNDLE");
#if defined(__ANDROID__)
 if(!path||!*path)path="libse64bodybundle.so";
#else
 if(!path||!*path)return 1;
#endif
 fprintf(stderr,"body_bundle_open64 path=%s\n",path);
 void *module=dlopen(path,RTLD_NOW|RTLD_LOCAL);
 if(!module){fprintf(stderr,"body_bundle_open_stop64 path=%s error=%s\n",path,dlerror());return -1;}
 void *symbol=dlsym(module,"se_body_bundle_find64");memcpy(&h->find,&symbol,sizeof(h->find));
 symbol=dlsym(module,"se_body_bundle_runtime_sha256");memcpy(&h->runtime,&symbol,sizeof(h->runtime));
 symbol=dlsym(module,"se_body_bundle_find_label64");memcpy(&h->find_label,&symbol,sizeof(h->find_label));
 symbol=dlsym(module,"se_body_bundle_identity64");memcpy(&h->identity,&symbol,sizeof(h->identity));
 symbol=dlsym(module,"se_body_bundle_nearest64");memcpy(&h->nearest,&symbol,sizeof(h->nearest));
 symbol=dlsym(module,"se_body_bundle_count64");memcpy(&h->count,&symbol,sizeof(h->count));
 symbol=dlsym(module,"se_body_bundle_label_count64");memcpy(&h->label_count,&symbol,sizeof(h->label_count));
 __atomic_store_n(&h->module,module,__ATOMIC_RELEASE);
 if(!h->find||!h->find_label||!h->runtime){fprintf(stderr,"body_bundle_symbol_stop64 path=%s find=%d labels=%d runtime=%d\n",path,!!h->find,!!h->find_label,!!h->runtime);return -1;}
 fprintf(stderr,"body_bundle_loaded64 path=%s bundle_id=%s entries=%zu labels=%zu runtime_sha256=%s metadata_complete=%d\n",
  path,h->identity?h->identity():"legacy-no-bundle-id",h->count?h->count():0,
  h->label_count?h->label_count():0,h->runtime(),!!h->identity&&!!h->count&&!!h->label_count);
 return 0;
}
static inline int se_body_bundle_load64(SeBodyBundleHandle64 *h){
 if(!h)return -1;
 if(__atomic_load_n(&h->module,__ATOMIC_ACQUIRE))return h->find&&h->find_label&&h->runtime?0:-1;
 for(;;){
  int expected=0;
  if(__atomic_compare_exchange_n(&h->initializing,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))break;
  sched_yield();
 }
 int rc=se_body_bundle_load_locked64(h);
 __atomic_store_n(&h->initializing,0,__ATOMIC_RELEASE);return rc;
}
/* Added: interior-label entries. find_label serves a target that is not a
 * body's root but a label inside one. The guest's normal way there is a
 * return: a RET whose host continuation did not line up hands its return
 * address back to dispatch (se_ret's SE_TAIL_PENDING), so [rsp-8] still holds
 * the address just popped. Any other entry at a label (an indirect CALL/JMP
 * into the middle of a function, an exception or thread continuation) used to
 * run with no trace, which would hide a real mid-function miss.
 * Classes: ret (= [rsp-8], the RET route), call_site (the bytes before it are
 * a CALL: a return point reached another way, e.g. RET imm16 or an unwind),
 * interior (neither: the suspicious one), unread (the check would be seen by a
 * shadow observer, or the guest read failed; counted, not classified).
 * Always on: the counts (the RET class in a per-thread batch, so the return
 * route adds one guest load and a thread-local add, no shared write) and a
 * line at the 1st, 2nd, 4th, 8th... interior entry, and at exit. Off by
 * default: SE64_LABEL_ENTRY_LOG=1 logs each interior address once (4096
 * addresses at most, then only counted). Host memory only: the guest load
 * keeps c->error as it was and nothing guest-visible is written, so every
 * route (Android with the JIT included) takes the same path as before. */
typedef struct { uint64_t total,ret,call_site,interior,unread,unique; } SeBodyLabelStats64;
static SeBodyLabelStats64 se_body_label_stats64 __attribute__((unused));
static __thread uint64_t se_body_label_ret_batch64 __attribute__((unused));
#define SE_BODY_LABEL_LOG_SLOTS64 4096u
static uint64_t se_body_label_seen64[SE_BODY_LABEL_LOG_SLOTS64] __attribute__((unused));
static inline int se_body_label_log_on64(void){
 static int on=-1;int v=__atomic_load_n(&on,__ATOMIC_RELAXED);
 if(v<0){const char*e=getenv("SE64_LABEL_ENTRY_LOG");v=e&&e[0]=='1'&&!e[1];__atomic_store_n(&on,v,__ATOMIC_RELAXED);}
 return v;
}
static __attribute__((unused,cold,noinline)) void se_body_label_summary64(void){
 SeBodyLabelStats64*s=&se_body_label_stats64;
 fprintf(stderr,"body_bundle_label_entries64 total=%llu ret=%llu call_site=%llu interior=%llu unread=%llu interior_unique_logged=%llu (ret counted in batches of 1024 per thread)\n",
  (unsigned long long)__atomic_load_n(&s->total,__ATOMIC_RELAXED),(unsigned long long)__atomic_load_n(&s->ret,__ATOMIC_RELAXED),
  (unsigned long long)__atomic_load_n(&s->call_site,__ATOMIC_RELAXED),(unsigned long long)__atomic_load_n(&s->interior,__ATOMIC_RELAXED),
  (unsigned long long)__atomic_load_n(&s->unread,__ATOMIC_RELAXED),(unsigned long long)__atomic_load_n(&s->unique,__ATOMIC_RELAXED));
}
/* The exit summary, registered at the first counted label entry. */
static inline void se_body_label_register64(void){
 static int registered;
 if(__builtin_expect(!__atomic_load_n(&registered,__ATOMIC_RELAXED),0)&&!__atomic_exchange_n(&registered,1,__ATOMIC_RELAXED))atexit(se_body_label_summary64);
}
/* x86-64 CALL encodings ending at the label: E8 rel32; FF /2 with ModRM
 * register (2 bytes, 3 with REX), [reg] (2), [reg+disp8] (3), [rip+disp32] or
 * [reg+disp32] (6), and their SIB forms (one byte more). A heuristic over
 * guest code bytes, for the diagnostic only. */
static inline int se_body_label_after_call64(const uint8_t b[8]){
 if(b[3]==0xe8)return 1;                                         /* -5 E8 rel32 */
 if(b[6]==0xff&&(b[7]&0x38)==0x10&&((b[7]>>6)==3||((b[7]>>6)==0&&(b[7]&7)!=4&&(b[7]&7)!=5)))return 1; /* -2 */
 if(b[5]==0xff&&(b[6]&0x38)==0x10&&(((b[6]>>6)==1&&(b[6]&7)!=4)||((b[6]>>6)==0&&(b[6]&7)==4)))return 1; /* -3 */
 if(b[4]==0xff&&(b[5]&0x38)==0x10&&(b[5]>>6)==1&&(b[5]&7)==4)return 1; /* -4 [sib+disp8] */
 if(b[2]==0xff&&(b[3]&0x38)==0x10&&(((b[3]>>6)==0&&(b[3]&7)==5)||((b[3]>>6)==2&&(b[3]&7)!=4)))return 1; /* -6 */
 if(b[1]==0xff&&(b[2]&0x38)==0x10&&(b[2]>>6)==2&&(b[2]&7)==4)return 1; /* -7 [sib+disp32] */
 return 0;
}
static __attribute__((unused,cold,noinline)) void se_body_label_interior64(SeCpu*c,uint64_t target,const SeBodyBundleRecord64*r){
 uint64_t n=__atomic_add_fetch(&se_body_label_stats64.interior,1,__ATOMIC_RELAXED);
 if(!(n&(n-1))){
  fprintf(stderr,"body_bundle_label_interior64 count=%llu target=0x%llx owner=0x%llx+0x%llx\n",(unsigned long long)n,
   (unsigned long long)target,(unsigned long long)r->target,(unsigned long long)(target-r->target));
  se_body_label_summary64();
 }
 if(!se_body_label_log_on64())return;
 size_t i=(size_t)((target*UINT64_C(0x9e3779b97f4a7c15))>>52)&(SE_BODY_LABEL_LOG_SLOTS64-1);
 for(unsigned k=0;k<SE_BODY_LABEL_LOG_SLOTS64;++k,i=(i+1)&(SE_BODY_LABEL_LOG_SLOTS64-1)){
  uint64_t cur=__atomic_load_n(&se_body_label_seen64[i],__ATOMIC_ACQUIRE);
  if(cur==target)return;
  if(!cur){uint64_t z=0;
   if(__atomic_compare_exchange_n(&se_body_label_seen64[i],&z,target,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))break;
   if(z==target)return;}
  if(k+1==SE_BODY_LABEL_LOG_SLOTS64)return; /* table full: counted only */
 }
 int saved=c->error;uint64_t top=se_load(c,c->r[4],8);c->error=saved;
 fprintf(stderr,"body_bundle_label_entry64 n=%llu target=0x%llx owner=0x%llx+0x%llx rsp=0x%llx [rsp]=0x%llx depth=%u steps=%llu\n",
  (unsigned long long)__atomic_add_fetch(&se_body_label_stats64.unique,1,__ATOMIC_RELAXED),(unsigned long long)target,
  (unsigned long long)r->target,(unsigned long long)(target-r->target),(unsigned long long)c->r[4],(unsigned long long)top,
  c->call_depth,(unsigned long long)c->steps);
}
/* Called only after find() missed and find_label() matched (the label route);
 * a root entry, a memo hit and a miss never come here. */
static inline void se_body_label_entry64(SeCpu*c,uint64_t target,const SeBodyBundleRecord64*r){
 SeShadowPlatform64*sh=se_shadow_platform64(c);
 if(__builtin_expect(sh&&sh->observer,0)){
  __atomic_add_fetch(&se_body_label_stats64.total,1,__ATOMIC_RELAXED);
  __atomic_add_fetch(&se_body_label_stats64.unread,1,__ATOMIC_RELAXED);return;
 }
 int saved=c->error;
 uint64_t popped=se_load(c,c->r[4]-8,8);int bad=c->error!=saved;c->error=saved;
 if(__builtin_expect(!bad&&popped==target,1)){
  /* The RET route: thread-local, flushed to the shared counts every 1024. */
  if(!(++se_body_label_ret_batch64&1023)){
   __atomic_add_fetch(&se_body_label_stats64.ret,1024,__ATOMIC_RELAXED);
   __atomic_add_fetch(&se_body_label_stats64.total,1024,__ATOMIC_RELAXED);se_body_label_register64();
  }
  return;
 }
 __atomic_add_fetch(&se_body_label_stats64.total,1,__ATOMIC_RELAXED);se_body_label_register64();
 uint8_t b[8];uint64_t code=se_load(c,target-8,8);bad=c->error!=saved;c->error=saved;
 if(bad){__atomic_add_fetch(&se_body_label_stats64.unread,1,__ATOMIC_RELAXED);return;}
 for(unsigned k=0;k<8;++k)b[k]=(uint8_t)(code>>(8*k));
 if(se_body_label_after_call64(b)){__atomic_add_fetch(&se_body_label_stats64.call_site,1,__ATOMIC_RELAXED);return;}
 se_body_label_interior64(c,target,r);
}
/* 1 = matched and invoked, 0 = disabled or absent target, -1 = malformed ABI. */
static inline int se_body_bundle_call64(SeBodyBundleHandle64 *h,SeCpu *c,uint64_t target,
                                         const char *expected_runtime,int *result){
 if(!h||!c||!expected_runtime||!result||c->error)return -1;
 int loaded=se_body_bundle_load64(h);if(loaded)return loaded==1?0:-1;
 /* The runtime pin is per call, including every warm hit. Handle metadata
  * and exported records are immutable after the acquire above. */
 const char *runtime_now=h->runtime();
 int fast=se_dispatch_fast64();
 /* Relaxed atomic: several guest CPUs may publish the same immutable string
  * pointer concurrently; any value read is either NULL or that same pointer. */
 if(fast&&runtime_now==__atomic_load_n(&h->verified_runtime,__ATOMIC_RELAXED)){
  /* Same immutable module string as the last verified pin. */
 }else if(strcmp(runtime_now,expected_runtime)){
  fprintf(stderr,"body_bundle_runtime_stop64 target=0x%llx\n",(unsigned long long)target);return -1;
 }else if(fast)__atomic_store_n(&h->verified_runtime,runtime_now,__ATOMIC_RELAXED);
 if(fast){
  SeBodyTCacheSlot64 *slot=&se_body_tcache64[se_body_tcache_slot64(target)*SE_BODY_TCACHE_WAYS64];
  for(unsigned way=0;way<SE_BODY_TCACHE_WAYS64;++way){
   const SeBodyBundleRecord64 *r=slot[way].record;
   if(r&&slot[way].handle==h&&slot[way].target==target){
#ifdef SE64_DIRECT_CALLS
    se64_direct_publish64(target,r->entry);
#endif
#ifdef SE64_DISPATCH_FRONT64
    se64_front_publish64(target,r->entry);
#endif
    c->rip=target;*result=se_body_guest_invoke64(c,r->entry);return 1;
   }
  }
 }
 const SeBodyBundleRecord64 *r=NULL;
#if SE64_BUNDLE_ADMISSION_CACHE
 size_t slot=se_body_admission_slot64(target);
 r=__atomic_load_n(&h->admitted[slot],__ATOMIC_ACQUIRE);
 if(!r||r->target!=target){
  r=h->find(target);if(!r){r=h->find_label(target);if(r)se_body_label_entry64(c,target,r);}if(!r)return 0;
  const SeBodyAbi64 *a=r->abi?r->abi():NULL;
  if(!r->entry||!a||!se_body_bundle_image_pinned64(r->image_sha256)||
     !se_body_bundle_manifest_ok64(a,r->target,r->image_sha256,expected_runtime,r->source_sha256)){
   fprintf(stderr,"body_bundle_abi_stop64 target=0x%llx\n",(unsigned long long)target);return -1;
  }
  if(r->target==target)__atomic_store_n(&h->admitted[slot],r,__ATOMIC_RELEASE);
 }
#else
 /* One atomic pointer supplies both root key and entry. A separately
  * published target/record pair can mix generations under parallel writers. */
 r=__atomic_load_n(&h->cached_record,__ATOMIC_ACQUIRE);
 if(!r||r->target!=target){
  r=h->find(target);if(!r){r=h->find_label(target);if(r)se_body_label_entry64(c,target,r);}if(!r)return 0;
  const SeBodyAbi64 *a=r->abi?r->abi():NULL;
  if(!r->entry||!a||!se_body_bundle_image_pinned64(r->image_sha256)||
     !se_body_bundle_manifest_ok64(a,r->target,r->image_sha256,expected_runtime,r->source_sha256)){
   fprintf(stderr,"body_bundle_abi_stop64 target=0x%llx\n",(unsigned long long)target);return -1;
  }
  if(r->target==target)__atomic_store_n(&h->cached_record,r,__ATOMIC_RELEASE);
 }
#endif
 if(fast){
  SeBodyTCacheSlot64 *slot=&se_body_tcache64[se_body_tcache_slot64(target)*SE_BODY_TCACHE_WAYS64];
  unsigned way=slot[0].record&&slot[0].target!=target?1u:0u;
  slot[way].handle=h;slot[way].target=target;slot[way].record=r;
 }
#ifdef SE64_DIRECT_CALLS
 /* Opt-in direct-call publisher (direct_calls64.h): record what this route
  * actually invoked so a bundle call site may reuse the same entry behind the
  * driver gate. Gate-closed profiles never reach here through a cache hit. */
 se64_direct_publish64(target,r->entry);
#endif
#ifdef SE64_DISPATCH_FRONT64
 se64_front_publish64(target,r->entry);
#endif
 c->rip=target;*result=se_body_guest_invoke64(c,r->entry);return 1;
}
#endif
