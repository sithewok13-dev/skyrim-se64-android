/* Portable SE64 translation state. No original game code or guest-address casts.
 * This bounded oracle runtime is NOT a complete Windows runtime.
 */
#ifndef SE64_RUNTIME_H
#define SE64_RUNTIME_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <pthread.h>

/* Explicit Android build profile: ARMv8 FEAT_LRCPC is required. Ordinary
 * shared accesses retain LoadLoad/LoadStore/StoreStore order, but permit
 * x86 StoreLoad relaxation. Never infer stack privacy from RSP addressing:
 * guest stack addresses can escape to another thread. Default tokens/SeCpu
 * remain identical to the accepted immutable prefix runtime. */
#if defined(SE64_TSO_RCPC64) && defined(__aarch64__)
#ifndef __ARM_FEATURE_RCPC
#error "SE64_TSO_RCPC64 requires -march=armv8-a+rcpc (FEAT_LRCPC)"
#endif
#endif

/* Native footprint/throughput profiles are opt-in. The known-scheduler gate
 * uses SE64_INLINE_SAFEPOINT; body builders expose --fast-scheduler without
 * changing canonical lifted statements. Keep diagnostic fallback reversible. */
#ifdef SE64_LEGACY_BOUNDARIES64
#undef SE64_INLINE_SAFEPOINT
#endif

/* Opt-in code-size/throughput experiment. Preserve observers and dynamic TLS;
 * only change the compiler's inlining choice, never guest memory semantics. */
#ifdef SE64_INLINE_MEMORY
#define SE_MEMORY_INLINE64 static inline __attribute__((always_inline))
#else
#define SE_MEMORY_INLINE64 static inline
#endif

enum { SE_OK=0, SE_MEMORY=1, SE_STEPS=2, SE_TARGET=3, SE_ALIGNMENT=4, SE_TRAP=5 };
enum { CF=1, PF=4, AF=16, ZF=64, SF=128, OF=2048, ARITH=2261 };
typedef struct { uint64_t base, size; uint8_t *data; int writable; } SeRegion;
/* RET prediction is deliberately a hint layered over guest stack memory.
 * The host continuation is reached by returning through the active C call
 * frame; it is never used to manufacture a guest return address. */
struct SeCpu;
typedef int (*SeReturnContinuation64)(struct SeCpu *);
enum { SE_RETURN_PREDICTION_CAP64=256 };
typedef struct {
    uint64_t guest_return, guest_rsp_after;
    SeReturnContinuation64 host_continuation;
} SeReturnPrediction64;
typedef struct SeCpu {
    uint64_t r[16]; /* rax rcx rdx rbx rsp rbp rsi rdi r8..r15 */
    uint64_t rip, flags, defined_flags;
    uint8_t xmm[16][16];
    SeRegion *regions;
    size_t region_count;
    uint64_t steps, step_limit;
    int error;
    int (*dispatch)(struct SeCpu *,uint64_t);
    unsigned call_depth, call_limit;
    uint64_t gs_base;
    void *platform_context;
    int (*cpuid)(void *,uint32_t,uint32_t,uint32_t[4]); /* EAX EBX ECX EDX */
    int (*xgetbv)(void *,uint32_t,uint64_t *);
    uint32_t last_error;
    uint32_t mxcsr; /* Guest SSE control/status; initialize explicitly, not host fenv. */
    void *execution_context; /* per-CPU cooperative turn, never copied from parent */
    int (*safepoint)(struct SeCpu *);
    SeReturnPrediction64 return_predictions[SE_RETURN_PREDICTION_CAP64];
    unsigned return_prediction_depth, return_prediction_overflow;
    uint64_t return_prediction_hits, return_prediction_misses;
    pthread_rwlock_t *region_gate;
    size_t *region_count_shared;
} SeCpu;

/* The weak callback identifies the scheduler across translation units/DSOs;
 * arbitrary hooks and missing exports use the ordinary callback. */
#ifdef SE64_INLINE_SAFEPOINT
#include "execution_state64.h"
#ifdef __cplusplus
extern "C" {
#endif
int se_execution_safepoint_dispatch64(SeCpu*) __attribute__((weak));
#ifdef __cplusplus
}
#endif
#endif

/* True only for the scheduler callback with enough state to prove that this
 * instruction cannot yield or stop. Body DSOs can inline this predicate; all
 * unbound CPUs, unknown hooks, step limits, and expired turn deadlines retain
 * the ordinary instruction-boundary path. Parallel turns intentionally have
 * no held gate and always return SE_OK from the scheduler. */
#ifdef SE64_INLINE_SAFEPOINT
static inline __attribute__((always_inline)) int se_safepoint_fast64(SeCpu*c){
    if(c->safepoint!=se_execution_safepoint_dispatch64)return 0;
    SeExecutionTurn*t=(SeExecutionTurn*)c->execution_context;
    return t&&(t->parallel||
        (t->held&&t->quantum&&c->steps<t->next_yield));
}
#endif

/* Optional diagnostic memory observer. It is process-local and thread-local;
 * the default is NULL, so normal execution has no observer call. */
typedef void (*SeMemoryObserver64)(SeCpu *,uint64_t,size_t,int,const uint8_t *);
typedef void (*SeInstructionObserver64)(SeCpu *,uint64_t);
#define SE_SHADOW_CONTEXT_MAGIC64 UINT64_C(0x5345363453484457)
typedef struct {uint64_t magic;void*original;SeMemoryObserver64 observer;SeInstructionObserver64 trace;void*observer_state;SeCpu*owner;} SeShadowPlatform64;
#if defined(__aarch64__) && defined(SE64_MANAGED_BACKING64) && defined(SE64_POSTPREFIX_SWAP_DEFAULT) && !defined(SE64_NO_LOCAL_EXEC_TLS)
static __thread SeShadowPlatform64 *se_shadow_active64 __attribute__((tls_model("local-exec")));
#else
static __thread SeShadowPlatform64 *se_shadow_active64;
#endif
SE_MEMORY_INLINE64 SeShadowPlatform64 *se_shadow_platform64(SeCpu*c){SeShadowPlatform64*s=(SeShadowPlatform64*)c->platform_context;if(s&&s->magic==SE_SHADOW_CONTEXT_MAGIC64)return s;s=se_shadow_active64;return s&&s->owner==c?s:NULL;}
static inline void *se_platform_context64(SeCpu*c){SeShadowPlatform64*s=se_shadow_platform64(c);return s?s->original:c->platform_context;}
SE_MEMORY_INLINE64 void se_memory_observe64(SeCpu*c,uint64_t a,size_t n,int w,const uint8_t*p){SeShadowPlatform64*s=se_shadow_platform64(c);if(s&&s->observer)s->observer(c,a,n,w,p);}
SE_MEMORY_INLINE64 void se_instruction_observe64(SeCpu*c,uint64_t pc){SeShadowPlatform64*s=se_shadow_platform64(c);if(s&&s->trace)s->trace(c,pc);}

/* A lifted single-entry straight-line block may skip the per-instruction
 * step-limit and scheduler checks only when its whole instruction count fits
 * before both boundaries. The caller still increments SeCpu.steps once at
 * each original instruction. Watch/trace instrumentation, arbitrary hooks,
 * and a near deadline fall back to ordinary se_step at every instruction. */
#ifdef SE64_INLINE_SAFEPOINT
static inline __attribute__((always_inline)) int se_step_block_fast64(SeCpu*c,uint64_t count){
    if(!count||c->error||c->steps>c->step_limit||count>c->step_limit-c->steps)return 0;
    SeShadowPlatform64*s=se_shadow_platform64(c);
    if(s&&(s->trace||s->observer))return 0;
    if(!c->safepoint)return 1;
    if(c->safepoint!=se_execution_safepoint_dispatch64)return 0;
    SeExecutionTurn*t=(SeExecutionTurn*)c->execution_context;
    if(!t)return 0;
    if(t->parallel)return 1;
    return t->held&&t->quantum&&t->next_yield>c->steps&&
        count<t->next_yield-c->steps;
}
static inline __attribute__((always_inline)) int se_step_preaccounted64(SeCpu*c){
    if(c->error)return c->error;
    ++c->steps;
    return c->error;
}
#endif

/* One original instruction boundary. A NULL hook preserves the serial
 * oracle path. Cooperative scheduling may yield here, before the complete
 * instruction semantics; it must preserve guest registers/flags/steps. */
/* Every lifted guest instruction calls this once.  Keep the complete
 * instruction-boundary contract in the body so hot translated blocks do not
 * pay an AAPCS call/return and caller-save spill for each guest instruction.
 * The safepoint remains conditional and runs at exactly the same boundary. */
static inline __attribute__((always_inline)) int se_step(SeCpu*c){
    if(c->error)return c->error;
    if(++c->steps>c->step_limit)return c->error=SE_STEPS;
    if(c->safepoint){
#ifdef SE64_INLINE_SAFEPOINT
        if(__builtin_expect(se_safepoint_fast64(c),1))return c->error;
#endif
        int rc=c->safepoint(c);if(rc)return c->error=rc;
    }
    return c->error;
}

#if defined(__x86_64__)
/* Native x86 already supplies the guest TSO ordering. Keep the host oracle's
 * aligned accesses as ordinary MOV-sized operations while retaining atomic
 * language semantics for concurrent host threads. */
#define SE_GUEST_LOAD_ORDER __ATOMIC_RELAXED
#define SE_GUEST_STORE_ORDER __ATOMIC_RELAXED
#elif defined(__aarch64__) && defined(SE64_TSO_RCPC64)
#define SE_GUEST_LOAD_ORDER __ATOMIC_ACQUIRE
#define SE_GUEST_STORE_ORDER __ATOMIC_RELEASE
#else
/* ARM64 and other weakly ordered hosts use a conservative RCsc mapping. */
#define SE_GUEST_LOAD_ORDER __ATOMIC_SEQ_CST
#define SE_GUEST_STORE_ORDER __ATOMIC_SEQ_CST
#endif

/* Optional integer-IEEE backend, linked only by stages using these opcodes.
 * First bridge scope: masked exceptions, DAZ/FTZ off, normal/zero FP inputs.
 * Unmasked exception delivery and other floating encodings stay explicit stops. */
enum {SE_FP_I64_F32,SE_FP_I64_F64,SE_FP_MUL32,SE_FP_DIV64,SE_FP_F32_F64,SE_FP_F64_I64_TRUNC,SE_FP_F32_I32_TRUNC,SE_FP_ADD32,SE_FP_I32_F32,SE_FP_SUB32=10,SE_FP_F32_I32_ROUND,SE_FP_SQRT32,SE_FP_F32_I64_TRUNC,SE_FP_MUL64,SE_FP_ADD64,SE_FP_F64_F32,SE_FP_F64_I32_TRUNC,SE_FP_SUB64,SE_FP_DIV32};
int se_fp_scalar(SeCpu*,unsigned,uint64_t,uint64_t,uint64_t*);

static inline uint64_t se_mask(unsigned n) {
    return n == 64 ? UINT64_MAX : (UINT64_C(1)<<n)-1;
}
/* Last matching region index per host thread: a pure lookup cache outside SeCpu (regions never overlap). */
static __thread size_t se_region_hint; /* __thread: also valid in the C++ bridge */
/* Direct-mapped 256-slot 64KiB-page region hint cache (512B TLS): eliminates O(N) linear scan ping-pong
 * in se_ptr when c->region_gate != NULL (parallel NT) across stack/heap/BSS/mod regions. Every slot holds
 * only a descriptor index verified live against c->regions[i] under c->region_gate (same law as se_region_hint). */
static __thread uint16_t se_region_h64[256];

/* Opt-in managed-heap accelerator. Cache only descriptor INDICES: bounds,
 * backing, permissions, current count and observer policy remain live reads.
 * Binding is allowed only for a validated disjoint region table whose owner
 * preserves disjointness (SeHeap/SeVm). Unbound/overlapping tables keep the
 * ordinary hint-first ordered search. No SeCpu layout change. */
#ifdef SE64_REGION_INDEX
#define SE_REGION_INDEX_SLOTS64 256
typedef struct {
    SeCpu *owner;
    SeRegion *regions;
    size_t index[SE_REGION_INDEX_SLOTS64];
} SeRegionIndex64;
/* Export this weak TLS pointer from the executable for body DSOs. Without
 * the export each DSO safely falls back. The 2 KiB index storage belongs to
 * the binding host thread; body DSOs add only a pointer-sized TLS symbol. */
#ifdef __cplusplus
extern "C" {
#endif
__attribute__((weak,visibility("default"))) __thread SeRegionIndex64 *se_region_index64;
#ifdef __cplusplus
}
#endif
static inline void se_region_index_disable64(void){
    se_region_index64=NULL;
}
static inline int se_region_index_bind64(SeCpu*c,SeRegionIndex64*m){
    se_region_index_disable64();
    if(!c||!m||c->region_gate||c->region_count_shared)return 0;
    memset(m,0,sizeof(*m));
    for(size_t i=0;i<c->region_count;++i){
        const SeRegion*r=&c->regions[i];
        if(!r->size||r->base>UINT64_MAX-r->size)return 0;
        for(size_t j=0;j<i;++j){const SeRegion*p=&c->regions[j];
            if(r->base<p->base+p->size&&p->base<r->base+r->size)return 0;
        }
    }
    m->owner=c;m->regions=c->regions;
    for(unsigned i=0;i<SE_REGION_INDEX_SLOTS64;++i)m->index[i]=SIZE_MAX;
    se_region_index64=m;
    return 1;
}
static inline int se_region_index_active64(SeCpu*c,size_t n){
    SeRegionIndex64*m=se_region_index64;
    if(!n||!m||m->owner!=c||m->regions!=c->regions||c->region_gate||c->region_count_shared)return 0;
    SeShadowPlatform64*s=se_shadow_platform64(c);
    return !s||(!s->observer&&!s->trace);
}
#endif
#ifdef SE64_FAST_REGION_HIT64
static __attribute__((noinline)) uint8_t *se_ptr_slow64(SeCpu *c, uint64_t addr, size_t n, int write) {
#else
SE_MEMORY_INLINE64 uint8_t *se_ptr(SeCpu *c, uint64_t addr, size_t n, int write) {
#endif
    if(c->region_gate)pthread_rwlock_rdlock(c->region_gate);
    size_t count=c->region_count_shared?*c->region_count_shared:c->region_count;
    size_t h=se_region_hint;
    if (h<count) {
        SeRegion *r=&c->regions[h];
        if (addr>=r->base && n<=r->size && addr-r->base<=r->size-n && (!write || r->writable))
            {uint8_t*p=r->data+(addr-r->base);se_memory_observe64(c,addr,n,write,p);if(c->region_gate)pthread_rwlock_unlock(c->region_gate);return p;}
    }
    const unsigned hk=(unsigned)(((addr>>16)*UINT64_C(0x9e3779b97f4a7c15))>>56);
    {
        const size_t hi=(size_t)se_region_h64[hk];
        if (hi<count) {
            SeRegion *r=&c->regions[hi];
            if (addr>=r->base && n<=r->size && addr-r->base<=r->size-n && (!write || r->writable)) {
                se_region_hint=hi;
                uint8_t*p=r->data+(addr-r->base);
                se_memory_observe64(c,addr,n,write,p);
                if(c->region_gate)pthread_rwlock_unlock(c->region_gate);
                return p;
            }
        }
    }
#ifdef SE64_REGION_INDEX
    int cached=se_region_index_active64(c,n);
    if(cached){
        SeRegionIndex64*m=se_region_index64;
        unsigned k=(unsigned)(((addr>>12)*UINT64_C(0x9e3779b97f4a7c15))>>56);
        size_t i=m->index[k];
        if(i<count){
            SeRegion*r=&c->regions[i];
            if(addr>=r->base&&n<=r->size&&addr-r->base<=r->size-n&&(!write||r->writable)){
                se_region_hint=i;
                if(i<UINT16_MAX)se_region_h64[hk]=(uint16_t)i;
                uint8_t*p=r->data+(addr-r->base);
                se_memory_observe64(c,addr,n,write,p);
                return p;
            }
        }
    }
#endif
    for (size_t i=0; i<count; ++i) {
        SeRegion *r=&c->regions[i];
        if (addr>=r->base && n<=r->size && addr-r->base<=r->size-n && (!write || r->writable))
            { se_region_hint=i;
                if(i<UINT16_MAX)se_region_h64[hk]=(uint16_t)i;
#ifdef SE64_REGION_INDEX
                if(cached){SeRegionIndex64*m=se_region_index64;m->index[(unsigned)(((addr>>12)*UINT64_C(0x9e3779b97f4a7c15))>>56)]=i;}
#endif
                uint8_t*p=r->data+(addr-r->base);se_memory_observe64(c,addr,n,write,p);if(c->region_gate)pthread_rwlock_unlock(c->region_gate);return p; }
    }
    if(c->region_gate)pthread_rwlock_unlock(c->region_gate);
    c->error=SE_MEMORY;
    return NULL;
}
#ifdef SE64_FAST_REGION_HIT64
/* Keep a last-region hit at the access site. Cache only the descriptor index:
 * mutable bounds, backing, permissions and count are read afresh, so reserve,
 * decommit, descriptor replacement and CPU/table switches need no invalidation.
 * Shared registries retain the complete lock/lookup path above. Zero lengths,
 * wrapping/malformed descriptors and observer callbacks keep the old contract. */
static inline __attribute__((always_inline)) uint8_t *se_ptr(SeCpu *c, uint64_t addr, size_t n, int write) {
#ifndef SE64_LEGACY_POINTER64
    if(__builtin_expect(!c->region_gate&&!c->region_count_shared,1)) {
        size_t h=se_region_hint;
        if(h<c->region_count) {
            SeRegion*r=&c->regions[h];
            if(addr>=r->base&&n<=r->size&&addr-r->base<=r->size-n&&(!write||r->writable)) {
                uint8_t*p=r->data+(addr-r->base);
                se_memory_observe64(c,addr,n,write,p);
                if(c->region_gate)pthread_rwlock_unlock(c->region_gate);
                return p;
            }
        }
    }
#endif
    return se_ptr_slow64(c,addr,n,write);
}
#endif
SE_MEMORY_INLINE64 uint64_t se_load(SeCpu *c, uint64_t a, unsigned n) {
    uint64_t v=0; uint8_t *p=se_ptr(c,a,n,0);
    if (p) {
        /* Guest CPUs may now run concurrently. Use one native access for the
         * naturally aligned scalar widths, and atomic byte accesses for
         * unaligned/scalar-tail cases. x86 HOST's relaxed atomics inherit TSO;
         * ARM defaults to seq_cst; the explicit FEAT_LRCPC profile uses
         * LDAPR/STLR on other-multi-copy-atomic ARMv8. Keep unaligned
         * byte decomposition and fault behavior unchanged. */
        if ((n==2||n==4||n==8) && !(a&(n-1)) && !((uintptr_t)p&(n-1))) {
            if(n==2)v=__atomic_load_n((const uint16_t *)(const void *)p,SE_GUEST_LOAD_ORDER);
            else if(n==4)v=__atomic_load_n((const uint32_t *)(const void *)p,SE_GUEST_LOAD_ORDER);
            else v=__atomic_load_n((const uint64_t *)(const void *)p,SE_GUEST_LOAD_ORDER);
        } else for (unsigned i=0;i<n;++i) v |= (uint64_t)__atomic_load_n(p+i,SE_GUEST_LOAD_ORDER)<<(i*8);
    }
    return v;
}
SE_MEMORY_INLINE64 void se_store(SeCpu *c,uint64_t a,uint64_t v,unsigned n) {
    uint8_t *p=se_ptr(c,a,n,1);
    if (p) {
        if ((n==2||n==4||n==8) && !(a&(n-1)) && !((uintptr_t)p&(n-1))) {
            if(n==2)__atomic_store_n((uint16_t *)(void *)p,(uint16_t)v,SE_GUEST_STORE_ORDER);
            else if(n==4)__atomic_store_n((uint32_t *)(void *)p,(uint32_t)v,SE_GUEST_STORE_ORDER);
            else __atomic_store_n((uint64_t *)(void *)p,v,SE_GUEST_STORE_ORDER);
        } else for(unsigned i=0;i<n;++i)__atomic_store_n(p+i,(uint8_t)(v>>(i*8)),SE_GUEST_STORE_ORDER);
    }
}
/* Exact 66 F3 AB REP STOSW,64-bit address/count. Match the existing
 * STOSD completed-store/step policy, preserving flags/DF/MXCSR unchanged. */
static inline int se_rep_stos16(SeCpu*c){
    if(c->error)return c->error;
    while(c->r[1]){
        se_store(c,c->r[7],(uint16_t)c->r[0],2);if(c->error)return c->error;
        --c->r[1];if(c->flags&UINT64_C(0x400))c->r[7]-=2;else c->r[7]+=2;
        if(++c->steps>c->step_limit)return c->error=SE_STEPS;
    }
    return SE_OK;
}
/* Exact F3 AB REP STOSD,64-bit address/count. Each completed store commits
 * RDI/RCX before the next budget/memory stop. DF and integer flags unchanged.
 * Native instruction emitter already accounts for the first REP entry. */
static inline int se_rep_stos32(SeCpu*c){
    if(c->error)return c->error;
    while(c->r[1]){
        se_store(c,c->r[7],(uint32_t)c->r[0],4);if(c->error)return c->error;
        --c->r[1];if(c->flags&UINT64_C(0x400))c->r[7]-=4;else c->r[7]+=4;
        if(++c->steps>c->step_limit)return c->error=SE_STEPS;
    }
    return SE_OK;
}
/* Exact F3 48 AB REP STOSQ,64-bit address/count. Match the existing
 * STOSD completed-store/step policy, preserving flags/DF/MXCSR unchanged. */
static inline int se_rep_stos64(SeCpu*c){
    if(c->error)return c->error;
    while(c->r[1]){
        se_store(c,c->r[7],c->r[0],8);if(c->error)return c->error;
        --c->r[1];if(c->flags&UINT64_C(0x400))c->r[7]-=8;else c->r[7]+=8;
        if(++c->steps>c->step_limit)return c->error=SE_STEPS;
    }
    return SE_OK;
}
/* LOCK and memory XCHG have a single sequentially consistent RMW operation.
 * Unaligned guest atomics fail explicitly until a cross-access fallback exists.
 * Shared words must be accessed atomically by ALL participating guest threads.
 * Ordinary guest loads/stores still require a separate x86 memory-model layer.
 */
static inline uint64_t se_atomic(SeCpu *c,uint64_t addr,uint64_t expected,
                                 uint64_t value,unsigned n,int exchange) {
    uint8_t *p=se_ptr(c,addr,n,1);if(!p)return 0;
    if((addr&(n-1))||((uintptr_t)p&(n-1))){c->error=SE_ALIGNMENT;return 0;}
#define SE_ATOMIC_CASE(N,T) case N: { T old=(T)expected; \
    if(exchange)old=__atomic_exchange_n((T *)(void *)p,(T)value,__ATOMIC_SEQ_CST); \
    else __atomic_compare_exchange_n((T *)(void *)p,&old,(T)value,0,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST); \
    return old; }
    switch(n){SE_ATOMIC_CASE(1,uint8_t) SE_ATOMIC_CASE(2,uint16_t)
              SE_ATOMIC_CASE(4,uint32_t) SE_ATOMIC_CASE(8,uint64_t)}
#undef SE_ATOMIC_CASE
    c->error=SE_MEMORY;return 0;
}
static inline int se_cpuid(SeCpu *c){
    uint32_t v[4];
    if(!c->cpuid||!c->cpuid(se_platform_context64(c),(uint32_t)c->r[0],(uint32_t)c->r[1],v))
        return c->error=SE_TARGET;
    c->r[0]=v[0];c->r[3]=v[1];c->r[1]=v[2];c->r[2]=v[3];return SE_OK;
}
/* Explicit native barriers, not compiler-only no-ops. ARM LFENCE uses a
 * stronger synchronization sequence; this is not a full x86 memory model. */
static inline int se_fence(SeCpu *c,int full){
#if defined(__x86_64__)
    if(full==1)__asm__ volatile("mfence" ::: "memory");
    else if(full==2)__asm__ volatile("sfence" ::: "memory");
    else __asm__ volatile("lfence" ::: "memory");
#elif defined(__aarch64__)
    if(full==1)__asm__ volatile("dmb ish" ::: "memory");
    else if(full==2)__asm__ volatile("dmb ishst" ::: "memory");
    else __asm__ volatile("dsb ish\n\tisb" ::: "memory");
#else
    return c->error=SE_TARGET;
#endif
    return c->error;
}
static inline uint64_t se_atomic_delta32(SeCpu *c,uint64_t address,uint32_t delta){
    uint8_t *p=se_ptr(c,address,4,1);if(!p)return 0;
    if((address&3)||((uintptr_t)p&3)){c->error=SE_ALIGNMENT;return 0;}
    return __atomic_fetch_add((uint32_t *)(void *)p,delta,__ATOMIC_SEQ_CST);
}
static inline int se_pause(SeCpu *c){
#if defined(__x86_64__)
    __asm__ volatile("pause" ::: "memory");
#elif defined(__aarch64__)
    __asm__ volatile("yield" ::: "memory");
#else
    return c->error=SE_TARGET;
#endif
    return c->error;
}
static inline int se_xgetbv(SeCpu *c){
    uint64_t v;
    if(!c->xgetbv||!c->xgetbv(se_platform_context64(c),(uint32_t)c->r[1],&v))
        return c->error=SE_TARGET;
    c->r[0]=(uint32_t)v;c->r[2]=v>>32;return SE_OK;
}
static inline void se_vload(SeCpu *c,uint64_t a,uint8_t *v,unsigned n) {
    uint8_t *p=se_ptr(c,a,n,0);memset(v,0,16);if(p)for(unsigned i=0;i<n;++i)v[i]=__atomic_load_n(p+i,SE_GUEST_LOAD_ORDER);
}
static inline void se_vstore(SeCpu *c,uint64_t a,const uint8_t *v,unsigned n) {
    uint8_t *p=se_ptr(c,a,n,1);if(p)for(unsigned i=0;i<n;++i)__atomic_store_n(p+i,v[i],SE_GUEST_STORE_ORDER);
}
#undef SE_GUEST_LOAD_ORDER
#undef SE_GUEST_STORE_ORDER
static inline uint64_t se_lane(const uint8_t *v,unsigned lane,unsigned bytes) {
    uint64_t x=0;for(unsigned j=0;j<bytes;++j)x|=(uint64_t)v[lane*bytes+j]<<(j*8);return x;
}
static inline void se_setlane(uint8_t *v,unsigned lane,unsigned bytes,uint64_t x) {
    for(unsigned j=0;j<bytes;++j)v[lane*bytes+j]=(uint8_t)(x>>(j*8));
}
static inline uint64_t se_reg(SeCpu *c,unsigned i,unsigned bits,unsigned shift) {
    return (c->r[i]>>shift)&se_mask(bits);
}
static inline void se_put(SeCpu *c,unsigned i,unsigned bits,unsigned shift,uint64_t v) {
    uint64_t mask=se_mask(bits); v &= mask;
    if (bits>=32) c->r[i]=v; /* 32-bit writes zero-extend on AMD64. */
    else c->r[i]=(c->r[i]&~(mask<<shift))|(v<<shift);
}
static inline uint64_t se_sext(uint64_t v,unsigned bits) {
    uint64_t sign=UINT64_C(1)<<(bits-1); v &= se_mask(bits);
    return (v^sign)-sign; /* modulo unsigned avoids signed-overflow UB. */
}
static inline uint64_t se_szp(uint64_t r,unsigned bits) {
    r &= se_mask(bits);
    unsigned x=(unsigned)(r&255); x^=x>>4; x^=x>>2; x^=x>>1;
    return (!r?ZF:0)|((r>>(bits-1))?SF:0)|(!(x&1)?PF:0);
}
static inline uint64_t se_add(SeCpu *c,uint64_t a,uint64_t b,unsigned bits) {
    uint64_t m=se_mask(bits),s=UINT64_C(1)<<(bits-1); a&=m;b&=m;
    uint64_t r=(a+b)&m;
    c->flags=(c->flags&~(uint64_t)ARITH)|se_szp(r,bits)|(r<a?CF:0)|
        (((a^b^r)&16)?AF:0)|((~(a^b)&(a^r)&s)?OF:0);
    c->defined_flags|=ARITH;return r;
}
static inline uint64_t se_sub(SeCpu *c,uint64_t a,uint64_t b,unsigned bits) {
    uint64_t m=se_mask(bits),s=UINT64_C(1)<<(bits-1); a&=m;b&=m;
    uint64_t r=(a-b)&m;
    c->flags=(c->flags&~(uint64_t)ARITH)|se_szp(r,bits)|(a<b?CF:0)|
        (((a^b^r)&16)?AF:0)|(((a^b)&(a^r)&s)?OF:0);
    c->defined_flags|=ARITH;return r;
}
static inline uint64_t se_carry(SeCpu *c,uint64_t a,uint64_t b,unsigned bits,int subtract) {
    uint64_t m=se_mask(bits),s=UINT64_C(1)<<(bits-1),carry=c->flags&CF;a&=m;b&=m;
    unsigned __int128 wide_b=(unsigned __int128)b+carry;
    unsigned __int128 wide=subtract?(unsigned __int128)a-wide_b:(unsigned __int128)a+wide_b;
    uint64_t r=(uint64_t)wide&m;
    int cf=subtract?(unsigned __int128)a<wide_b:!!(wide>>bits);
    int of=subtract?!!((a^b)&(a^r)&s):!!(~(a^b)&(a^r)&s);
    c->flags=(c->flags&~(uint64_t)ARITH)|se_szp(r,bits)|(cf?CF:0)|
        (((a^b^r)&16)?AF:0)|(of?OF:0);c->defined_flags|=ARITH;return r;
}
static inline uint64_t se_logic(SeCpu *c,uint64_t r,unsigned bits) {
    r &= se_mask(bits);
    c->flags=(c->flags&~(uint64_t)ARITH)|se_szp(r,bits);
    c->defined_flags=(c->defined_flags|ARITH)&~(uint64_t)AF;return r;
}
static inline uint64_t se_incdec(SeCpu *c,uint64_t a,unsigned bits,int dec) {
    uint64_t cf=c->flags&CF,known=c->defined_flags&CF;
    uint64_t r=dec?se_sub(c,a,1,bits):se_add(c,a,1,bits);
    c->flags=(c->flags&~(uint64_t)CF)|cf;
    c->defined_flags=(c->defined_flags&~(uint64_t)CF)|known;return r;
}
static inline uint64_t se_shift(SeCpu *c,uint64_t a,uint64_t count,unsigned bits,int kind) {
    count&=(bits==64?63:31); a &= se_mask(bits); if(!count)return a;
    uint64_t r=0,carry=0;
    if(count<bits){
        r=kind==0?(a<<count)&se_mask(bits):a>>count;
        if(kind==2&&(a&(UINT64_C(1)<<(bits-1))))r|=se_mask(bits)^se_mask(bits-count);
        carry=kind==0?((a>>(bits-count))&1):((a>>(count-1))&1);
    }else{
        if(kind==2&&(a&(UINT64_C(1)<<(bits-1))))r=se_mask(bits);
        if(count==bits)carry=kind==0?(a&1):(a>>(bits-1));
        else if(kind==2)carry=(a>>(bits-1));
    }
    uint64_t overflow=kind==0?(((r>>(bits-1))^carry)&1):kind==1?(a>>(bits-1)):0;
    c->flags=(c->flags&~(uint64_t)ARITH)|se_szp(r,bits)|carry|(overflow?OF:0);
    c->defined_flags=(c->defined_flags|ARITH)&~(uint64_t)AF;
    if(count!=1)c->defined_flags&=~(uint64_t)OF;
    if(count>=bits&&kind!=2)c->defined_flags&=~(uint64_t)CF;
    return r;
}
static inline uint64_t se_rotate(SeCpu *c,uint64_t a,uint64_t count,unsigned bits,int right){
    unsigned masked=(unsigned)(count&(bits==64?63:31)),n=masked%bits;
    a&=se_mask(bits);if(!masked)return a;
    uint64_t r=a;
    if(n)r=right?((a>>n)|(a<<(bits-n)))&se_mask(bits):((a<<n)|(a>>(bits-n)))&se_mask(bits);
    uint64_t carry=right?(r>>(bits-1)):(r&1);
    c->flags=(c->flags&~(uint64_t)CF)|carry;c->defined_flags|=CF;
    if(masked==1){
        uint64_t overflow=right?((r>>(bits-1))^(r>>(bits-2))):((r>>(bits-1))^carry);
        c->flags=(c->flags&~(uint64_t)OF)|((overflow&1)?OF:0);c->defined_flags|=OF;
    }else c->defined_flags&=~(uint64_t)OF;
    return r;
}
/* Unsigned x86 DIV uses a double-width dividend and rejects zero/quotient
 * overflow before modifying registers. #DE is an explicit trap here, not
 * Windows exception delivery. Arithmetic flags are architecturally undefined. */
static inline int se_div(SeCpu *c,uint64_t divisor,unsigned bits){
    if(c->error)return c->error;
    divisor&=se_mask(bits);
    uint64_t low=se_reg(c,0,bits,0),high=bits==8?se_reg(c,0,8,8):se_reg(c,2,bits,0);
    if(!divisor||high>=divisor)return c->error=SE_TRAP;
    unsigned __int128 dividend=((unsigned __int128)high<<bits)|low;
    uint64_t quotient=(uint64_t)(dividend/divisor),remainder=(uint64_t)(dividend%divisor);
    if(bits==8){se_put(c,0,8,0,quotient);se_put(c,0,8,8,remainder);}
    else{se_put(c,0,bits,0,quotient);se_put(c,2,bits,0,remainder);}
    c->defined_flags&=~(uint64_t)ARITH;return SE_OK;
}
/* Signed32/64 IDIV, unsigned-magnitude arithmetic avoids C signed-overflow UB.
 * #DE remains an explicit trap; no Windows exception delivery is claimed. */
static inline int se_idiv(SeCpu*c,uint64_t divisor,unsigned bits){
 if(c->error)return c->error;if(bits!=32&&bits!=64)return c->error=SE_TARGET;
 uint64_t mask=se_mask(bits),low=se_reg(c,0,bits,0),high=se_reg(c,2,bits,0);divisor&=mask;
 if(!divisor)return c->error=SE_TRAP;unsigned negative=(unsigned)(high>>(bits-1)),divisor_negative=(unsigned)(divisor>>(bits-1));
 unsigned __int128 wide=((unsigned __int128)high<<bits)|low,wide_mask=bits==64?~(unsigned __int128)0:(((unsigned __int128)1<<(2*bits))-1);
 unsigned __int128 magnitude=negative?((~wide)+1)&wide_mask:wide;
 uint64_t denominator=divisor_negative?(0-divisor)&mask:divisor;unsigned sign=negative^divisor_negative;
 unsigned __int128 quotient=magnitude/denominator,remainder=magnitude%denominator,limit=((unsigned __int128)1<<(bits-1))-(sign?0:1);
 if(quotient>limit)return c->error=SE_TRAP;
 se_put(c,0,bits,0,sign?0-(uint64_t)quotient:(uint64_t)quotient);se_put(c,2,bits,0,negative?0-(uint64_t)remainder:(uint64_t)remainder);c->defined_flags&=~(uint64_t)ARITH;return SE_OK;
}
/* Scalar (U)COMISS/COMISD per Intel SDM, verified against native x86 hardware:
 * any NaN -> unordered ZF|PF|CF, IE for SNaN (UCOMI*) or any NaN (COMI*), no DE;
 * otherwise subnormal inputs are signed zero under DAZ (MXCSR bit6) or else set DE.
 * Raising an unmasked IE/DE (#XM) or reserved MXCSR bits stop explicitly with no
 * state change. Integer sign-magnitude ordering avoids host FP state; XMM unchanged. */
static inline int se_fp_compare(SeCpu*c,uint64_t a,uint64_t b,unsigned bits,int signal_qnan){
 if(c->error)return c->error;
 if(c->mxcsr&UINT32_C(0xffff0000))return c->error=SE_TRAP;
 const uint64_t sign=UINT64_C(1)<<(bits-1),magnitude=sign-1;
 const uint64_t inf=bits==64?UINT64_C(0x7ff0000000000000):UINT64_C(0x7f800000);
 const uint64_t quiet=bits==64?UINT64_C(0x0008000000000000):UINT64_C(0x00400000);
 const uint64_t smallest=bits==64?UINT64_C(0x0010000000000000):UINT64_C(0x00800000);
 uint64_t aa=a&magnitude,bb=b&magnitude;uint32_t raise=0;unsigned flags;
 int an=aa>inf,bn=bb>inf;
 if(an||bn){
  int snan=(an&&!(a&quiet))||(bn&&!(b&quiet));
  if(snan||signal_qnan)raise=1;
  flags=ZF|PF|CF;
 }else{
  if((aa&&aa<smallest)||(bb&&bb<smallest)){
   if(c->mxcsr&0x40){if(aa<smallest){a&=sign;aa=0;}if(bb<smallest){b&=sign;bb=0;}}
   else raise=2;
  }
  if(a==b||(!aa&&!bb))flags=ZF;
  else if((a^b)&sign)flags=(a&sign)?CF:0;
  else flags=((a&sign)?a>b:a<b)?CF:0;
 }
 if((raise&1)&&!(c->mxcsr&0x80))return c->error=SE_TRAP;
 if((raise&2)&&!(c->mxcsr&0x100))return c->error=SE_TRAP;
 c->mxcsr|=raise;c->flags=(c->flags&~(uint64_t)ARITH)|flags;c->defined_flags|=ARITH;return SE_OK;
}
static inline int se_ucomiss(SeCpu*c,uint32_t a,uint32_t b){return se_fp_compare(c,a,b,32,0);}
static inline int se_comiss(SeCpu*c,uint32_t a,uint32_t b){return se_fp_compare(c,a,b,32,1);}
static inline int se_ucomisd(SeCpu*c,uint64_t a,uint64_t b){return se_fp_compare(c,a,b,64,0);}
static inline int se_comisd(SeCpu*c,uint64_t a,uint64_t b){return se_fp_compare(c,a,b,64,1);}
/* MINSS/MAXSS per Intel SDM, verified against native x86 hardware: any NaN operand
 * returns source2 and raises IE; otherwise equal values (incl. +0/-0) return source2,
 * subnormal sources become signed zero under DAZ or raise DE. Raising an unmasked
 * flag (#XM) or reserved MXCSR bits stop with nothing committed. */
static inline int se_minmaxss(SeCpu*c,uint32_t a,uint32_t b,unsigned minimum,uint32_t*out){
 if(c->error)return c->error;
 if(!out||minimum>1)return c->error=SE_TARGET;
 if(c->mxcsr&UINT32_C(0xffff0000))return c->error=SE_TRAP;
 uint32_t raise=0;
 if(c->mxcsr&0x40){if(!(a&UINT32_C(0x7f800000)))a&=UINT32_C(0x80000000);if(!(b&UINT32_C(0x7f800000)))b&=UINT32_C(0x80000000);}
 uint32_t aa=a&UINT32_C(0x7fffffff),bb=b&UINT32_C(0x7fffffff),result;
 if(aa>UINT32_C(0x7f800000)||bb>UINT32_C(0x7f800000)){raise=1;result=b;}
 else{
  if((aa&&aa<UINT32_C(0x800000))||(bb&&bb<UINT32_C(0x800000)))raise=2;
  if(a==b||(!aa&&!bb))result=b;
  else{int less=((a^b)&UINT32_C(0x80000000))?!!(a>>31):((a>>31)?a>b:a<b);result=minimum?(less?a:b):(less?b:a);}
 }
 if(raise&~(c->mxcsr>>7))return c->error=SE_TRAP;
 c->mxcsr|=raise;*out=result;return SE_OK;
}
/* Bounded DIVSS: normal finite divisor, normal/zero numerator and normal/zero
 * result. Integer quotient/remainder implements all four MXCSR round modes
 * without depending on the native host's floating environment. Exceptional,
 * denormal, overflow/underflow and unmasked precision delivery remain explicit
 * stops; they are NOT synthesized Windows exceptions. On failure neither the
 * destination nor guest FP status is committed. Operands outside the fast
 * profile (zero/denormal/NaN/infinity divisor or numerator, out-of-range
 * exponent) take the full SoftFloat 8086-SSE profile of se_fp_scalar, which
 * gives masked x86 defaults (ZE -> +-inf, IE -> indefinite, DE/OE/UE/PE) and
 * still stops on DAZ/FTZ or unmasked exceptions. */
static inline int se_divss(SeCpu *c,uint32_t a,uint32_t b,uint32_t *result){
    if(c->error)return c->error;
    uint32_t aa=a&UINT32_C(0x7fffffff),bb=b&UINT32_C(0x7fffffff);
    if(c->mxcsr&UINT32_C(0xffff0000))return c->error=SE_TRAP;
    if(bb<UINT32_C(0x00800000)||bb>=UINT32_C(0x7f800000)||(aa&&aa<UINT32_C(0x00800000))||aa>=UINT32_C(0x7f800000)){
        uint64_t q;if(se_fp_scalar(c,SE_FP_DIV32,a,b,&q))return c->error;*result=(uint32_t)q;return SE_OK;
    }
    uint32_t sign=(a^b)&UINT32_C(0x80000000);
    if(!aa){*result=sign;return SE_OK;}
    uint32_t ma=(a&UINT32_C(0x007fffff))|UINT32_C(0x00800000);
    uint32_t mb=(b&UINT32_C(0x007fffff))|UINT32_C(0x00800000);
    int exponent=(int)(aa>>23)-(int)(bb>>23);
    unsigned shift=23;
    if(ma<mb){--exponent;++shift;}
    /* Pre-rounding underflow/overflow: full profile (UE/OE/denormal results). */
    if(exponent < -126 || exponent > 127){uint64_t q;if(se_fp_scalar(c,SE_FP_DIV32,a,b,&q))return c->error;*result=(uint32_t)q;return SE_OK;}
    uint64_t numerator=(uint64_t)ma<<shift;
    uint32_t quotient=(uint32_t)(numerator/mb),remainder=(uint32_t)(numerator%mb);
    unsigned mode=(c->mxcsr>>13)&3,increment=0;
    if(remainder){
        if(!(c->mxcsr&(1u<<12)))return c->error=SE_TRAP;
        if(!mode)increment=2u*remainder>mb||(2u*remainder==mb&&(quotient&1));
        else if(mode==1)increment=!!sign;
        else if(mode==2)increment=!sign;
    }
    quotient+=increment;
    if(quotient==UINT32_C(0x01000000)){quotient>>=1;++exponent;}
    if(exponent>127){uint64_t q;if(se_fp_scalar(c,SE_FP_DIV32,a,b,&q))return c->error;*result=(uint32_t)q;return SE_OK;}
    *result=sign|((uint32_t)(exponent+127)<<23)|(quotient&UINT32_C(0x007fffff));
    if(remainder)c->mxcsr|=1u<<5;
    return SE_OK;
}
/* BSR defines ZF only. For zero input the instruction's destination is
 * architecturally undefined; the lifter leaves it untouched by bridge policy.
 * Never call CLZ with zero (undefined in C). */
static inline uint64_t se_bsr(SeCpu *c,uint64_t source){
    c->flags=(c->flags&~(uint64_t)ZF)|(source?0:ZF);
    c->defined_flags=(c->defined_flags&~(uint64_t)ARITH)|ZF;
    return source?63u-(unsigned)__builtin_clzll(source):0;
}
/* BSF mirrors BSR: ZF only, zero source leaves the destination untouched by
 * the same bridge policy; never call CTZ with zero. */
static inline uint64_t se_bsf(SeCpu *c,uint64_t source){
    c->flags=(c->flags&~(uint64_t)ZF)|(source?0:ZF);
    c->defined_flags=(c->defined_flags&~(uint64_t)ARITH)|ZF;
    return source?(unsigned)__builtin_ctzll(source):0;
}
/* Unsigned32-bit one-operand MUL: EDX:EAX are each zero-extended.
 * Only CF/OF are defined; preserve other physical flag bits by policy. */
static inline int se_mul32(SeCpu*c,uint32_t source){
    if(c->error)return c->error;
    uint64_t product=(uint64_t)(uint32_t)c->r[0]*source;
    c->r[0]=(uint32_t)product;c->r[2]=(uint32_t)(product>>32);
    c->flags=(c->flags&~(uint64_t)(CF|OF))|(c->r[2]?(CF|OF):0);
    c->defined_flags=(c->defined_flags&~(uint64_t)ARITH)|CF|OF;
    return SE_OK;
}
/* Unsigned64-bit one-operand MUL: full RDX:RAX product. Only CF/OF are
 * defined; keep undefined physical flag bits by the existing runtime policy. */
static inline int se_mul64(SeCpu*c,uint64_t source){
    if(c->error)return c->error;
    unsigned __int128 product=(unsigned __int128)c->r[0]*source;
    c->r[0]=(uint64_t)product;c->r[2]=(uint64_t)(product>>64);
    c->flags=(c->flags&~(uint64_t)(CF|OF))|(c->r[2]?(CF|OF):0);
    c->defined_flags=(c->defined_flags&~(uint64_t)ARITH)|CF|OF;
    return SE_OK;
}
/* Signed one-operand IMUL r/m32/r/m64: EDX:EAX (each zero-extended) or the
 * full RDX:RAX product. CF=OF=product does not fit the low half; other
 * flags are undefined and keep the existing physical-bit policy. */
static inline int se_imul1(SeCpu*c,uint64_t source,unsigned bits){
    if(c->error)return c->error;
    int overflow;
    if(bits==64){__int128 p=(__int128)(int64_t)c->r[0]*(int64_t)source;c->r[0]=(uint64_t)p;c->r[2]=(uint64_t)((unsigned __int128)p>>64);overflow=p!=(__int128)(int64_t)c->r[0];}
    else{int64_t p=(int64_t)(int32_t)(uint32_t)c->r[0]*(int32_t)(uint32_t)source;c->r[0]=(uint32_t)p;c->r[2]=(uint32_t)((uint64_t)p>>32);overflow=p!=(int64_t)(int32_t)p;}
    c->flags=(c->flags&~(uint64_t)(CF|OF))|(overflow?(CF|OF):0);
    c->defined_flags=(c->defined_flags&~(uint64_t)ARITH)|CF|OF;
    return SE_OK;
}
static inline uint64_t se_imul(SeCpu *c,uint64_t a,uint64_t b,unsigned bits) {
    __int128 sa=(__int128)(int64_t)se_sext(a,bits),sb=(__int128)(int64_t)se_sext(b,bits);
    __int128 p=sa*sb; uint64_t r=(uint64_t)p&se_mask(bits);
    int overflow=p!=(__int128)(int64_t)se_sext(r,bits);
    c->flags=(c->flags&~(uint64_t)(CF|OF))|(overflow?(CF|OF):0);
    c->defined_flags=(c->defined_flags&~(uint64_t)ARITH)|CF|OF;return r;
}
static inline int se_cond(SeCpu *c,unsigned condition) {
    int cf=!!(c->flags&CF),zf=!!(c->flags&ZF),sf=!!(c->flags&SF),of=!!(c->flags&OF),pf=!!(c->flags&PF);
    switch(condition){case 0:return of;case 1:return !of;case 2:return cf;case 3:return !cf;
    case 4:return zf;case 5:return !zf;case 6:return cf||zf;case 7:return !cf&&!zf;
    case 8:return sf;case 9:return !sf;case 10:return pf;case 11:return !pf;
    case 12:return sf!=of;case 13:return sf==of;case 14:return zf||(sf!=of);case 15:return !zf&&(sf==of);}
    return 0;
}
/* Opt-in (SE64_TAIL_TRAMPOLINE): a guest tail JMP sets rip and returns
 * SE_TAIL_PENDING instead of nesting a host frame; every looping dispatcher and
 * se_call continue at rip with constant host depth. Bodies built without the
 * macro, including the immutable prefix objects, keep the nesting behaviour. */
enum { SE_TAIL_PENDING=257 };
static inline int se_return_host_continuation64(SeCpu*c){(void)c;return SE_OK;}
static inline void se_return_prediction_clear64(SeCpu*c){
    c->return_prediction_depth=0;
    c->return_prediction_overflow=0;
}
static inline void se_return_prediction_push64(SeCpu*c,uint64_t guest_return){
    if(c->return_prediction_overflow){++c->return_prediction_overflow;return;}
    if(c->return_prediction_depth>=SE_RETURN_PREDICTION_CAP64){
        se_return_prediction_clear64(c);c->return_prediction_overflow=1;return;
    }
    SeReturnPrediction64*p=&c->return_predictions[c->return_prediction_depth++];
    p->guest_return=guest_return;p->guest_rsp_after=c->r[4]+8;
    p->host_continuation=se_return_host_continuation64;
}
/* Load and commit architectural RET first. A prediction hit requires both the
 * loaded guest address and the post-pop guest RSP to match. A mismatch flushes
 * hints (longjmp/SEH/stack switches then naturally take the ordinary path). */
static inline int se_ret(SeCpu*c){
    uint64_t target=se_load(c,c->r[4],8);if(c->error)return c->error;
    c->r[4]+=8;c->rip=target;
    if(c->return_prediction_overflow){
        se_return_prediction_clear64(c);++c->return_prediction_misses;
        return SE_TAIL_PENDING; /* cache exhausted: abandon host continuations safely */
    }
    if(c->return_prediction_depth){
        SeReturnPrediction64 p=c->return_predictions[c->return_prediction_depth-1];
        if(p.guest_return==target&&p.guest_rsp_after==c->r[4]&&p.host_continuation){
            --c->return_prediction_depth;++c->return_prediction_hits;
            return p.host_continuation(c);
        }
        se_return_prediction_clear64(c);++c->return_prediction_misses;
        return SE_TAIL_PENDING; /* caller must hand the actual guest target back to dispatch */
    }
    return SE_OK;
}
static inline void se_return_prediction_finish64(SeCpu*c,uint64_t guest_return,unsigned mark){
    if(c->return_prediction_depth<=mark)return; /* RET consumed this frame's hint, or a transfer flushed it */
    SeReturnPrediction64*p=&c->return_predictions[c->return_prediction_depth-1];
    if(p->guest_return==guest_return&&p->guest_rsp_after==c->r[4])--c->return_prediction_depth;
    else{se_return_prediction_clear64(c);++c->return_prediction_misses;}
}
static inline int se_call(SeCpu *c,uint64_t target,uint64_t resume) {
    if(!c->dispatch){c->error=SE_TARGET;c->rip=target;return c->error;}
    if(c->call_depth>=c->call_limit){c->error=SE_STEPS;return c->error;}
    /* Evaluate target before pushing: CALL [RSP+disp] uses old RSP. */
    se_store(c,c->r[4]-8,resume,8);if(c->error)return c->error;
    c->r[4]-=8;unsigned prediction_mark=c->return_prediction_depth;
    se_return_prediction_push64(c,resume);++c->call_depth;
    uint64_t misses=c->return_prediction_misses;int rc=c->dispatch(c,target);
#ifdef SE64_TAIL_TRAMPOLINE
    while(rc==SE_TAIL_PENDING&&c->return_prediction_misses==misses)rc=c->dispatch(c,c->rip);
#endif
    --c->call_depth;
    se_return_prediction_finish64(c,resume,prediction_mark);
    if(rc==SE_TAIL_PENDING&&c->return_prediction_misses!=misses)return rc;
    if(rc){c->error=rc;return rc;}
    if(c->rip!=resume){
        /* After a counted return-prediction miss inside the call (a RET
         * whose hint did not match, or a transfer that flushed the hints and
         * counted it), a later RET finds the cache empty and comes back here
         * with rip on an outer frame's return address. That is the guest's
         * real path, not a fault: hand it on like the miss itself so the
         * dispatcher carries on from rip. A flush that counts no miss still
         * ends in SE_TARGET here. */
        if(c->return_prediction_misses!=misses)return SE_TAIL_PENDING;
        c->error=SE_TARGET;return c->error;
    }
    return SE_OK;
}
/* AOT bundles may replace this with a direct call to a known body entry. The
 * default keeps the HOST/JIT dispatcher path and the same guest call contract. */
static inline int se_call_entry(SeCpu *c,uint64_t target,uint64_t resume,
                                int (*entry)(SeCpu *)) {
    if(!entry)return se_call(c,target,resume);
    if(!c->dispatch){c->error=SE_TARGET;c->rip=target;return c->error;}
    if(c->call_depth>=c->call_limit){c->error=SE_STEPS;return c->error;}
    se_store(c,c->r[4]-8,resume,8);if(c->error)return c->error;
    c->r[4]-=8;unsigned prediction_mark=c->return_prediction_depth;
    se_return_prediction_push64(c,resume);++c->call_depth;
    c->rip=target;
    uint64_t misses=c->return_prediction_misses;
    int rc=entry(c);
#ifdef SE64_TAIL_TRAMPOLINE
    while(rc==SE_TAIL_PENDING&&c->return_prediction_misses==misses)rc=c->dispatch?c->dispatch(c,c->rip):(c->error=SE_TARGET);
#endif
    --c->call_depth;
    se_return_prediction_finish64(c,resume,prediction_mark);
    if(rc==SE_TAIL_PENDING&&c->return_prediction_misses!=misses)return rc;
    if(rc){c->error=rc;return rc;}
    if(c->rip!=resume){
        /* After a counted return-prediction miss inside the call (a RET
         * whose hint did not match, or a transfer that flushed the hints and
         * counted it), a later RET finds the cache empty and comes back here
         * with rip on an outer frame's return address. That is the guest's
         * real path, not a fault: hand it on like the miss itself so the
         * dispatcher carries on from rip. A flush that counts no miss still
         * ends in SE_TARGET here. */
        if(c->return_prediction_misses!=misses)return SE_TAIL_PENDING;
        c->error=SE_TARGET;return c->error;
    }
    return SE_OK;
}
/* The return addresses host code pushes when it calls into the guest (the
 * "sentinels" of se_host_call64). They are never guest code: a dispatcher
 * that is handed one after a return-prediction miss must stop and pass the
 * miss up to the host frame that owns it, instead of dispatching it.
 *   0x7002000000        SE_CRT_RESUME (crt.h: CRT, WinHTTP, XAudio callbacks)
 *   0xfffffffffffffff1  exception funclets (eh_glue64.h, cxx_eh64.h)
 *   0x700f00c001        SE64_COOP_CALL_SENTINEL_RIP (coop hooks, SKSE)
 *   0x700f00d101        SE64_COOP_DLG_SENTINEL_RIP (coop dialogue hooks)
 *   0x7f410001c0        the msvcp140 return marker (msvcp140_64.h)
 * A header that adds a sentinel must add it here (crt.h, msvcp140_64.h and
 * the two coop headers check theirs with a _Static_assert). */
#define SE_HOST_RETURN_MARKER_EXACT64(x) ((x)==UINT64_C(0x7002000000)||(x)==UINT64_C(0xfffffffffffffff1)|| \
    (x)==UINT64_C(0x700f00c001)||(x)==UINT64_C(0x700f00d101)||(x)==UINT64_C(0x7f410001c0))
__attribute__((cold,noinline,unused))
static int se_host_return_marker_slow64(uint64_t x){return SE_HOST_RETURN_MARKER_EXACT64(x);}
/* The same test for code that runs it often (tail loops, once per dispatch
 * entry): every marker but the funclets' lies in 0x70_0000_0000 to
 * 0x7f_ffff_ffff, so a cheap inline test of that range comes first and the
 * exact one runs out of line (synthetic thunks in the range are still
 * dispatched). Not a constant expression: _Static_assert uses the EXACT one.
 * The JIT keeps a copy of the list (jit/src/cpu.rs se_host_return_marker). */
#define SE_HOST_RETURN_MARKER64(x) (__builtin_expect(((uint64_t)(x)>>36)==7,0)? \
    se_host_return_marker_slow64((uint64_t)(x)):(uint64_t)(x)==UINT64_C(0xfffffffffffffff1))
/* A call from host code into the guest (a CRT or WinHTTP callback, an
 * exception funclet, a hook) must not come back until the guest has returned
 * to the host's sentinel. When the return-prediction cache overflows (deep
 * recursion: it holds SE_RETURN_PREDICTION_CAP64 entries) or misses inside
 * the call, se_call hands back SE_TAIL_PENDING with rip on the guest address
 * the missed RET went to, and once the cache is empty a later RET comes back
 * as SE_OK with rip on the next guest return address. Keep dispatching from
 * rip, as the outermost dispatcher loop does, until rip is the sentinel.
 * A dispatcher with a tail loop (the generated driver's) runs the outer
 * frames itself and stops when rip reaches a host sentinel
 * (SE_HOST_RETURN_MARKER64), so the miss arrives here with rip on it.
 * Without a miss this is exactly se_call. */
static inline int se_host_call64(SeCpu *c,uint64_t target,uint64_t sentinel) {
    uint64_t sp=c->r[4]; /* the RET to the sentinel leaves RSP here again */
    int rc=se_call(c,target,sentinel);
    while(!c->error&&c->rip!=sentinel&&(rc==SE_TAIL_PENDING||rc==SE_OK)){
        /* the guest returned past this host call to another one's sentinel */
        if(SE_HOST_RETURN_MARKER64(c->rip)){c->error=SE_TARGET;return c->error;}
        if(c->call_depth>=c->call_limit){c->error=SE_STEPS;return c->error;}
        ++c->call_depth;rc=c->dispatch(c,c->rip);--c->call_depth;
    }
    if(c->error)return c->error;
    /* Sentinels are shared (every CRT callback uses SE_CRT_RESUME): the same
     * value at another stack level is an outer host call's, not this one's. */
    if(c->rip==sentinel&&c->r[4]!=sp){c->error=SE_TARGET;return c->error;}
    if(rc==SE_TAIL_PENDING)rc=SE_OK; /* the RET to the sentinel itself missed */
    if(rc)c->error=rc;
    return rc;
}
static inline int se_call_static(SeCpu *c,uint64_t target,uint64_t resume) {
    return se_call(c,target,resume);
}
static inline int se_tail(SeCpu *c,uint64_t target){
    if(!c->dispatch){c->error=SE_TARGET;c->rip=target;return c->error;}
#ifdef SE64_TAIL_TRAMPOLINE
    c->rip=target;return SE_TAIL_PENDING;
#endif
    if(c->call_depth>=c->call_limit){c->error=SE_STEPS;return c->error;}
    ++c->call_depth;int rc=c->dispatch(c,target);--c->call_depth;
    if(rc)c->error=rc;return rc;
}
/* lift.py uses one marker for every static tail edge. The AOT bundle
 * rewriter replaces exact roots with se_tail_entry(); HOST/JIT bodies keep
 * the dispatcher path, including when built without the tail trampoline. */
static inline int se_tail_static(SeCpu *c,uint64_t target) {
    return se_tail(c,target);
}
#ifdef SE64_TAIL_TRAMPOLINE
/* One shared AOT-bundle TLS guard makes a statically bound first tail edge
 * safe across body translation units. Nested static tail edges yield to the
 * outer loop, retaining the bounded host-stack trampoline. */
__attribute__((weak,visibility("hidden"))) __thread int se_direct_tail_active64;
#endif
static inline int se_tail_entry(SeCpu *c,uint64_t target,int (*entry)(SeCpu *)) {
    if(!entry)return se_tail(c,target);
    if(!c->dispatch){c->error=SE_TARGET;c->rip=target;return c->error;}
#ifdef SE64_TAIL_TRAMPOLINE
    c->rip=target;
    if(se_direct_tail_active64)return SE_TAIL_PENDING;
    se_direct_tail_active64=1;
    int rc=entry(c);
    while(rc==SE_TAIL_PENDING)rc=c->dispatch(c,c->rip);
    se_direct_tail_active64=0;
    if(rc)c->error=rc;
    return rc;
#else
    return se_tail(c,target);
#endif
}
#endif
