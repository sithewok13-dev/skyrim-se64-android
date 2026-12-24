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
  r=h->find(target);if(!r)r=h->find_label(target);if(!r)return 0;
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
  r=h->find(target);if(!r)r=h->find_label(target);if(!r)return 0;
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
