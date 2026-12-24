/* R21 se64-opus-bridgeptr2: bridge-local guest pointer lookup with a multi-entry
 * per-thread hint set, WITHOUT touching runtime.h (sha256(runtime.h) is the AOT
 * runtime identity; it must stay byte-identical).
 *
 * Include this header FIRST in the bridge translation unit (before anything that
 * reaches runtime.h). It includes runtime.h with se_ptr/se_load/se_store renamed to
 * se_ptr_rt64/se_load_rt64/se_store_rt64 (runtime.h's own inline helpers keep using
 * the exact runtime versions), then provides this TU's se_ptr/se_load/se_store.
 * Every later header (abi.h se_winarg, guest_bridge.hpp, ...) and every bridge call
 * site therefore uses the bridge lookup.
 *
 * Memory law (unchanged): the lookup returns non-NULL exactly when [addr,addr+n) lies
 * inside a region of the current view (c->regions, live count from region_count_shared
 * or region_count) with write permission if requested; otherwise c->error=SE_MEMORY and
 * NULL. With c->region_gate set every descriptor read happens under its rdlock. Only
 * descriptor INDICES are cached per thread; bounds, backing, permissions and count are
 * re-read live on every use, so a region swap-removed, moved or appended between two
 * calls just makes a slot miss and fall through to the ordered scan. se_memory_observe64
 * runs on every hit like the runtime. With a shadow observer/trace armed (which may
 * create overlapping spans) or n==0 the slot set is bypassed: legacy hint + ordered
 * first-match scan only.
 *
 * SE64_BRIDGE_PTR_LEGACY64 at compile time, or se_bridge_ptr_multihint64=0 at run time,
 * restores the exact runtime sequence (single hint, ordered scan). */
#ifndef SE64_BRIDGE_PTR64_H
#define SE64_BRIDGE_PTR64_H
#ifdef SE64_RUNTIME_H
#error "bridge_ptr64.h must be included before runtime.h"
#endif
#define se_ptr se_ptr_rt64
#define se_load se_load_rt64
#define se_store se_store_rt64
#include "../runtime.h"
#undef se_ptr
#undef se_load
#undef se_store

#define SE_BRIDGE_HINT_SET64 16
#define SE_BRIDGE_REGION_HINTS64 4u
#define SE_BRIDGE_TLS_FAST_SLOTS64 4u
/* R21 se64-opus-bridgefast2 + se64-opus-cpumain: per-thread lookup state in ONE struct,
 * including map_chunks64.h region hints. On ARM64 Android (dlopen'd DSO), __thread access
 * goes through linker64 tlsdesc (~1.7% of main + 5 blr/call inside se_ptr). Up to 4 hot
 * threads claim an immutable 128-byte-aligned fast slot keyed by thread pointer (1-cycle
 * mrs tpidr_el0 on ARM64 / mov %fs:0 on x86_64); a pthread_key destructor tombstones the
 * slot to 1 on thread exit so no two threads ever share a slot in process lifetime (TSan-clean).
 * Any additional thread or opt-out (se64.cpumainoff / SE64_BRIDGE_CPUMAIN_OFF=1) uses the
 * unchanged __thread se_bridge_tls64. */
typedef struct { size_t idx[SE_BRIDGE_REGION_HINTS64]; unsigned next; } SeBridgeRegionHints64;
struct SeBridgeTls64 {
    pthread_rwlock_t *held;
    size_t hint;
    size_t set[SE_BRIDGE_HINT_SET64];
    SeBridgeRegionHints64 covers_hints;
    SeBridgeRegionHints64 exact_hints;
} __attribute__((aligned(128)));
static __thread struct SeBridgeTls64 se_bridge_tls64;
static struct SeBridgeTls64 se_bridge_tls_fast64[SE_BRIDGE_TLS_FAST_SLOTS64] __attribute__((aligned(128)));
static uintptr_t se_bridge_tls_fast_tp64[SE_BRIDGE_TLS_FAST_SLOTS64] __attribute__((aligned(128)));
static unsigned se_bridge_tls_fast_full64;
static pthread_once_t se_bridge_tls_key_once64 = PTHREAD_ONCE_INIT;
static pthread_key_t se_bridge_tls_key64;
static int se_bridge_tls_key_ok64;
static int se_bridge_cpumain_off64; /* 0 = default fast path ON, 1 = opt-out (se64.cpumainoff / SE64_BRIDGE_CPUMAIN_OFF=1) */
static void se_bridge_tls_dtor64(void *p) {
    if (p) __atomic_store_n((uintptr_t *)p, (uintptr_t)1, __ATOMIC_RELEASE); /* tombstone: never reused */
}
static void se_bridge_tls_key_init64(void) {
    if (!pthread_key_create(&se_bridge_tls_key64, se_bridge_tls_dtor64)) se_bridge_tls_key_ok64 = 1;
}
static inline __attribute__((always_inline)) uintptr_t se_bridge_self64(void) {
#if defined(__APPLE__)
    /* Added (iOS): TPIDR_EL0 is not the thread pointer on Apple (TPIDRRO_EL0 is);
     * pthread_self() reads it */
    return (uintptr_t)pthread_self();
#elif defined(__aarch64__)
    return (uintptr_t)__builtin_thread_pointer();
#elif defined(__x86_64__)
    uintptr_t t; __asm__("mov %%fs:0,%0" : "=r"(t)); return t;
#else
    return (uintptr_t)pthread_self();
#endif
}
static __attribute__((noinline)) struct SeBridgeTls64 *se_bridge_tls_slow64(uintptr_t tp) {
    for (unsigned i = 1; i < SE_BRIDGE_TLS_FAST_SLOTS64; ++i)
        if (__atomic_load_n(&se_bridge_tls_fast_tp64[i], __ATOMIC_RELAXED) == tp)
            return &se_bridge_tls_fast64[i];
    if (!__atomic_load_n(&se_bridge_tls_fast_full64, __ATOMIC_RELAXED) &&
        !__atomic_load_n(&se_bridge_cpumain_off64, __ATOMIC_RELAXED) && tp > (uintptr_t)2) {
        pthread_once(&se_bridge_tls_key_once64, se_bridge_tls_key_init64);
        if (se_bridge_tls_key_ok64 && !pthread_getspecific(se_bridge_tls_key64)) {
            int any_free = 0;
            for (unsigned i = 0; i < SE_BRIDGE_TLS_FAST_SLOTS64; ++i) {
                if (__atomic_load_n(&se_bridge_tls_fast_tp64[i], __ATOMIC_RELAXED) != 0) continue;
                any_free = 1;
                uintptr_t zero = 0;
                if (__atomic_compare_exchange_n(&se_bridge_tls_fast_tp64[i], &zero, (uintptr_t)2, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
                    if (!pthread_setspecific(se_bridge_tls_key64, &se_bridge_tls_fast_tp64[i])) {
                        __atomic_store_n(&se_bridge_tls_fast_tp64[i], tp, __ATOMIC_RELEASE);
                        return &se_bridge_tls_fast64[i];
                    }
                    __atomic_store_n(&se_bridge_tls_fast_tp64[i], (uintptr_t)0, __ATOMIC_RELEASE);
                    break;
                }
            }
            if (!any_free) __atomic_store_n(&se_bridge_tls_fast_full64, 1u, __ATOMIC_RELAXED);
        }
    }
    return &se_bridge_tls64;
}
static inline __attribute__((always_inline)) struct SeBridgeTls64 *se_bridge_tls_ptr64(void) {
    uintptr_t tp = se_bridge_self64();
    if (__builtin_expect(__atomic_load_n(&se_bridge_tls_fast_tp64[0], __ATOMIC_RELAXED) == tp, 1))
        return &se_bridge_tls_fast64[0];
    return se_bridge_tls_slow64(tp);
}
#define se_bridge_hint_set64 (se_bridge_tls_ptr64()->set)
#define se_bridge_hint64 (se_bridge_tls_ptr64()->hint)
static int se_bridge_ptr_multihint64 = 1;
/* R21 se64-opus-libcdiet: gate scope. While this thread holds c->region_gate as a READER for a whole
 * bridge call (se_bridge_gate_scope_enter64, entered only by se_d3d11_guest_dispatch_scoped64 under the
 * driver's bridge_lock on the turn-free route), se_ptr skips its own per-access rdlock/unlock pair: the
 * descriptor reads still happen under the same rdlock, only held across the call instead of re-taken per
 * access (every outcome is one of the interleavings the per-access form allowed - a writer between two
 * accesses of one call is just ordered after the call). NULL = no scope (the default, unchanged path). */
#define se_bridge_gate_held64 (se_bridge_tls_ptr64()->held)
/* R21 se64-opus-ptrfast: the region gate reader ops of the DRIVER (region_gates64.h gatecheap owner reader).
 * The bridge's gate reads (scope enter/exit, yield, per-access se_ptr outside a scope) go through these
 * two pointers. Default (NULL) = the plain pthread calls = the old behaviour byte for byte. The driver
 * installs se_region_gate_rdlock64/unlock64 ONCE from a load-time constructor (before any guest thread
 * exists); after the first gate operation of this DSO the pair is frozen, so a section is always released
 * by the same implementation that acquired it (LIFO pairing law of gatecheap). With the driver ops the
 * bridge readers become ordinary gatecheap readers: the owner thread of a per-CPU slot uses the Dekker
 * flag, everybody else the real rwlock; writers exclude both exactly as before. */
typedef int (*SeBridgeGateOp64)(pthread_rwlock_t *);
static SeBridgeGateOp64 se_bridge_gate_rd_op64, se_bridge_gate_un_op64;
static int se_bridge_gate_ops_frozen64;
static inline int se_bridge_gate_rdlock64(pthread_rwlock_t *g){
    SeBridgeGateOp64 f=__atomic_load_n(&se_bridge_gate_rd_op64,__ATOMIC_RELAXED);
    if(__builtin_expect(!__atomic_load_n(&se_bridge_gate_ops_frozen64,__ATOMIC_RELAXED),0))__atomic_store_n(&se_bridge_gate_ops_frozen64,1,__ATOMIC_RELAXED);
    return f?f(g):pthread_rwlock_rdlock(g);
}
static inline int se_bridge_gate_unlock64(pthread_rwlock_t *g){
    SeBridgeGateOp64 f=__atomic_load_n(&se_bridge_gate_un_op64,__ATOMIC_RELAXED);
    return f?f(g):pthread_rwlock_unlock(g);
}
static inline pthread_rwlock_t *se_bridge_gate_scope_enter64(SeCpu *c){
    pthread_rwlock_t*g=c?c->region_gate:NULL;
    if(!g||se_bridge_gate_held64)return NULL; /* no gate, or already inside a scope: nothing to do */
    se_bridge_gate_rdlock64(g);se_bridge_gate_held64=g;return g;
}
static inline void se_bridge_gate_scope_exit64(pthread_rwlock_t *g){
    if(!g)return;
    se_bridge_gate_held64=NULL;se_bridge_gate_unlock64(g);
}
static inline unsigned se_bridge_hint_slot64(uint64_t addr){
    return (unsigned)(((addr>>12)*UINT64_C(0x9e3779b97f4a7c15))>>60)&(SE_BRIDGE_HINT_SET64-1);
}
static inline int se_bridge_region_has64(const SeRegion*r,uint64_t addr,size_t n,int write){
    return addr>=r->base&&n<=r->size&&addr-r->base<=r->size-n&&(!write||r->writable);
}
#ifdef __cplusplus
/* R21 se64-opus-libcdiet: every driver mapping callback (check/publish/revoke/view: supersede, se_heap_map,
 * se_execution_refresh - the regions_gate WRITE lock) runs with this thread's gate scope (bridge_ptr64.h)
 * dropped and re-taken afterwards, so a scoped call can never request the write lock while holding a
 * read lock. Outside a scope (se_bridge_gate_held64==NULL: the default) this is a plain call. */
struct SeBridgeGateYield64{pthread_rwlock_t*g;SeBridgeGateYield64():g(se_bridge_gate_held64){if(g){se_bridge_gate_held64=nullptr;se_bridge_gate_unlock64(g);}}
 ~SeBridgeGateYield64(){if(g){se_bridge_gate_rdlock64(g);se_bridge_gate_held64=g;}}
 SeBridgeGateYield64(const SeBridgeGateYield64&)=delete;SeBridgeGateYield64&operator=(const SeBridgeGateYield64&)=delete;};
template<class F,class...A>static inline auto se_gate_yield64(F f,A...a)->decltype(f(a...)){SeBridgeGateYield64 y;return f(a...);}
#endif
static inline int se_bridge_has_shadow64(const SeCpu *c) {
#ifndef SE64_BRIDGE_NO_THREAD_SHADOW64
    if (se_shadow_active64) return 1;
#endif
    if (__builtin_expect(c->platform_context != NULL, 0)) {
        const SeShadowPlatform64 *s = (const SeShadowPlatform64 *)c->platform_context;
        if (s->magic == SE_SHADOW_CONTEXT_MAGIC64 && (s->observer || s->trace)) return 1;
    }
    return 0;
}
static inline void se_bridge_observe64(SeCpu *c, uint64_t addr, size_t n, int write, const uint8_t *p) {
#ifdef SE64_BRIDGE_NO_THREAD_SHADOW64
    if (__builtin_expect(c->platform_context != NULL, 0)) {
        SeShadowPlatform64 *s = (SeShadowPlatform64 *)c->platform_context;
        if (s->magic == SE_SHADOW_CONTEXT_MAGIC64 && s->observer) s->observer(c, addr, n, write, p);
    }
#else
    se_memory_observe64(c, addr, n, write, p);
#endif
}
static __attribute__((noinline)) uint8_t *se_ptr_slow64(SeCpu *c, uint64_t addr, size_t n, int write, struct SeBridgeTls64 *tls) {
    pthread_rwlock_t *gate = c->region_gate;
    if (gate && gate == tls->held) gate = NULL; /* libcdiet: held for the whole call by this thread */
    if (gate) se_bridge_gate_rdlock64(gate);
    size_t count = c->region_count_shared ? *c->region_count_shared : c->region_count;
    SeRegion *regions = c->regions;
#ifndef SE64_BRIDGE_PTR_LEGACY64
    int probe = n != 0 && __atomic_load_n(&se_bridge_ptr_multihint64, __ATOMIC_RELAXED) != 0;
    if (probe && se_bridge_has_shadow64(c)) probe = 0;
    unsigned slot = se_bridge_hint_slot64(addr);
    if (probe) {
        size_t h = tls->set[slot];
        if (h < count && se_bridge_region_has64(&regions[h], addr, n, write)) {
            tls->hint = h;
            uint8_t *p = regions[h].data + (addr - regions[h].base);
            se_bridge_observe64(c, addr, n, write, p);
            if (gate) se_bridge_gate_unlock64(gate);
            return p;
        }
    }
#else
    const int probe = 0; unsigned slot = 0;
#endif
    size_t h = tls->hint;
    if (h < count && se_bridge_region_has64(&regions[h], addr, n, write)) {
        if (probe) tls->set[slot] = h;
        uint8_t *p = regions[h].data + (addr - regions[h].base);
        se_bridge_observe64(c, addr, n, write, p);
        if (gate) se_bridge_gate_unlock64(gate);
        return p;
    }
    for (size_t i = 0; i < count; ++i) {
        if (se_bridge_region_has64(&regions[i], addr, n, write)) {
            tls->hint = i;
            if (probe) tls->set[slot] = i;
            uint8_t *p = regions[i].data + (addr - regions[i].base);
            se_bridge_observe64(c, addr, n, write, p);
            if (gate) se_bridge_gate_unlock64(gate);
            return p;
        }
    }
    if (gate) se_bridge_gate_unlock64(gate);
    c->error = SE_MEMORY;
    return NULL;
}
static inline __attribute__((always_inline)) uint8_t *se_ptr(SeCpu *c, uint64_t addr, size_t n, int write) {
    struct SeBridgeTls64 *tls = se_bridge_tls_ptr64();
#ifndef SE64_BRIDGE_PTR_LEGACY64
    if (__builtin_expect(!__atomic_load_n(&se_bridge_cpumain_off64, __ATOMIC_RELAXED), 1)) {
        if (__builtin_expect(c->region_gate == tls->held && n != 0 && !c->platform_context
#ifndef SE64_BRIDGE_NO_THREAD_SHADOW64
            && !se_shadow_active64
#endif
            , 1)) {
            const size_t count = c->region_count_shared ? *c->region_count_shared : c->region_count;
            const SeRegion *regions = c->regions;
            size_t h = tls->hint;
            if (__builtin_expect(h < count && se_bridge_region_has64(&regions[h], addr, n, write), 1))
                return regions[h].data + (addr - regions[h].base);
            if (__builtin_expect(__atomic_load_n(&se_bridge_ptr_multihint64, __ATOMIC_RELAXED) != 0, 1)) {
                unsigned slot = se_bridge_hint_slot64(addr);
                h = tls->set[slot];
                if (__builtin_expect(h < count && se_bridge_region_has64(&regions[h], addr, n, write), 1)) {
                    tls->hint = h;
                    return regions[h].data + (addr - regions[h].base);
                }
            }
        }
    }
#endif
    return se_ptr_slow64(c, addr, n, write, tls);
}
/* Same access discipline as runtime.h se_load/se_store, routed through the bridge se_ptr.
 * runtime.h #undefs its ordering macros at its end; this is the identical selection. */
#if defined(__x86_64__)
#define SE_BRIDGE_LOAD_ORDER64 __ATOMIC_RELAXED
#define SE_BRIDGE_STORE_ORDER64 __ATOMIC_RELAXED
#elif defined(__aarch64__) && defined(SE64_TSO_RCPC64)
#define SE_BRIDGE_LOAD_ORDER64 __ATOMIC_ACQUIRE
#define SE_BRIDGE_STORE_ORDER64 __ATOMIC_RELEASE
#else
#define SE_BRIDGE_LOAD_ORDER64 __ATOMIC_SEQ_CST
#define SE_BRIDGE_STORE_ORDER64 __ATOMIC_SEQ_CST
#endif
static inline uint64_t se_load(SeCpu *c, uint64_t a, unsigned n) {
    uint64_t v=0; uint8_t *p=se_ptr(c,a,n,0);
    if (p) {
        if ((n==2||n==4||n==8) && !(a&(n-1)) && !((uintptr_t)p&(n-1))) {
            if(n==2)v=__atomic_load_n((const uint16_t *)(const void *)p,SE_BRIDGE_LOAD_ORDER64);
            else if(n==4)v=__atomic_load_n((const uint32_t *)(const void *)p,SE_BRIDGE_LOAD_ORDER64);
            else v=__atomic_load_n((const uint64_t *)(const void *)p,SE_BRIDGE_LOAD_ORDER64);
        } else for (unsigned i=0;i<n;++i) v |= (uint64_t)__atomic_load_n(p+i,SE_BRIDGE_LOAD_ORDER64)<<(i*8);
    }
    return v;
}
static inline void se_store(SeCpu *c,uint64_t a,uint64_t v,unsigned n) {
    uint8_t *p=se_ptr(c,a,n,1);
    if (p) {
        if ((n==2||n==4||n==8) && !(a&(n-1)) && !((uintptr_t)p&(n-1))) {
            if(n==2)__atomic_store_n((uint16_t *)(void *)p,(uint16_t)v,SE_BRIDGE_STORE_ORDER64);
            else if(n==4)__atomic_store_n((uint32_t *)(void *)p,(uint32_t)v,SE_BRIDGE_STORE_ORDER64);
            else __atomic_store_n((uint64_t *)(void *)p,v,SE_BRIDGE_STORE_ORDER64);
        } else for(unsigned i=0;i<n;++i)__atomic_store_n(p+i,(uint8_t)(v>>(i*8)),SE_BRIDGE_STORE_ORDER64);
    }
}
#endif
