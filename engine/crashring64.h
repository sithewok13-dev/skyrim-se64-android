/* R21 crashdump1: lock-free VM/arena event ring + crash-time registries.
 *
 * The fatal-signal dumper (crashdump64.h) must explain, after the fact, what OUR runtime knew about
 * a faulting address: which VirtualAlloc reservation (and the commit state of the page) or CRT arena
 * block owns it, and which recent commit/decommit/release/arena-free/reuse touched its page.
 *
 *  - Event ring: SE_CRASH_RING64 entries, one relaxed fetch_add + five plain stores per event
 *    (no lock, no syscall; the time stamp is the virtual counter). An entry is valid only when its
 *    seq equals its slot index + 1 (seq is stored last, release), so the dumper skips torn entries.
 *  - Registries: VM / heap objects are registered with their field OFFSETS (filled at the call site
 *    where the types are complete), so the dumper reads them byte-wise through a fault-safe copy
 *    without knowing SeVm/SeHeap and without taking any lock.
 *  - se_crash_cpu64: the SeCpu last seen on this host thread (set at NT call-outs; read by the dumper).
 *
 * All globals are weak + hidden: every TU of one ELF shares one copy, other DSOs keep their own.
 * Inert by itself: nothing is printed unless crashdump64.h's handler is installed. */
#ifndef SE64_CRASHRING64_H
#define SE64_CRASHRING64_H
#include <stdint.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include <stddef.h>
#include <unistd.h>
#include <sys/syscall.h>

enum { SE_CRASH_RING64 = 512, SE_CRASH_REGS64 = 16 };
enum { SE_CRASH_OP_RESERVE64 = 1, SE_CRASH_OP_COMMIT64, SE_CRASH_OP_DECOMMIT64, SE_CRASH_OP_RELEASE64,
       SE_CRASH_OP_AFREE64, SE_CRASH_OP_AREUSE64 };
typedef struct { uint64_t seq, address, size, stamp; uint32_t op, tid; } SeCrashEvent64;
typedef struct { uint64_t head; SeCrashEvent64 e[SE_CRASH_RING64]; } SeCrashRing64;

/* field offsets of SeVm / SeVmReservation / SeVmSpan */
typedef struct {
    const void *obj;
    uint32_t base, size, blocks, count;              /* in SeVm */
    uint32_t r_stride, r_base, r_size, r_committed, r_native, r_spans, r_span_count;
    uint32_t s_stride;                               /* SeVmSpan {offset,size} */
} SeCrashVmDesc64;
/* field offsets of SeHeap / SeRegion / SeArenaSlot64 */
typedef struct {
    const void *obj;
    uint32_t regions, count, g_stride, g_base, g_size, g_data; /* region table */
    uint32_t a_base, a_size, a_top, a_slots, a_cap;            /* arena */
    uint32_t t_stride, t_address, t_class, t_live, t_request;  /* arena slot */
} SeCrashHeapDesc64;
typedef struct { SeCrashVmDesc64 vm[SE_CRASH_REGS64]; SeCrashHeapDesc64 heap[SE_CRASH_REGS64]; } SeCrashRegs64;

__attribute__((weak, visibility("hidden"))) SeCrashRing64 se_crash_ring64;
__attribute__((weak, visibility("hidden"))) SeCrashRegs64 se_crash_regs64;
#if defined(__aarch64__) && defined(SE64_MANAGED_BACKING64) && defined(SE64_POSTPREFIX_SWAP_DEFAULT) && !defined(SE64_NO_LOCAL_EXEC_TLS)
__attribute__((weak, visibility("hidden"), tls_model("local-exec"))) _Thread_local void *se_crash_cpu64;
#else
__attribute__((weak, visibility("hidden"))) _Thread_local void *se_crash_cpu64;
#endif
__attribute__((weak, visibility("hidden"))) _Thread_local uint32_t se_crash_tid64;
/* refresh hook for the dumper's module table (set by the installer; NULL = not installed) */
__attribute__((weak, visibility("hidden"))) void (*se_crash_refresh64)(void);

static inline uint64_t se_crash_stamp64(void) {
#if defined(__aarch64__)
    uint64_t v; __asm__ __volatile__("mrs %0, cntvct_el0" : "=r"(v)); return v;
#elif defined(__x86_64__)
    uint32_t lo, hi; __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi)); return ((uint64_t)hi << 32) | lo;
#else
    return 0;
#endif
}
static inline uint32_t se_crash_mytid64(void) {
    uint32_t t = se_crash_tid64;
    if (__builtin_expect(!t, 0)) { t = (uint32_t)SE64_OS_GETTID(); se_crash_tid64 = t; }
    return t;
}
static inline void se_crash_event64(uint32_t op, uint64_t address, uint64_t size) {
    uint64_t i = __atomic_fetch_add(&se_crash_ring64.head, 1, __ATOMIC_RELAXED);
#ifdef SE_CRASH_MUTANT_RINGIDX
    SeCrashEvent64 *e = &se_crash_ring64.e[(i + 1) & (SE_CRASH_RING64 - 1)];
#else
    SeCrashEvent64 *e = &se_crash_ring64.e[i & (SE_CRASH_RING64 - 1)];
#endif
    e->address = address; e->size = size; e->stamp = se_crash_stamp64();
    e->op = op; e->tid = se_crash_mytid64();
    __atomic_store_n(&e->seq, i + 1, __ATOMIC_RELEASE);
}
static inline void se_crash_note_cpu64(void *cpu) { if (__builtin_expect(se_crash_cpu64 != cpu, 0)) se_crash_cpu64 = cpu; }

static inline void se_crash_register_vm64(const SeCrashVmDesc64 *d) {
    int free_slot = -1;
    for (int i = 0; i < SE_CRASH_REGS64; ++i) {
        const void *o = __atomic_load_n(&se_crash_regs64.vm[i].obj, __ATOMIC_ACQUIRE);
        if (o == d->obj) { free_slot = i; break; }
        if (!o && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) return;
    SeCrashVmDesc64 *s = &se_crash_regs64.vm[free_slot];
    __atomic_store_n(&s->obj, (const void *)0, __ATOMIC_RELEASE);
    SeCrashVmDesc64 copy = *d; copy.obj = 0; *s = copy;
    __atomic_store_n(&s->obj, d->obj, __ATOMIC_RELEASE);
    void (*refresh)(void) = __atomic_load_n(&se_crash_refresh64, __ATOMIC_ACQUIRE);
    if (refresh) refresh();
}
static inline void se_crash_register_heap64(const SeCrashHeapDesc64 *d) {
    int free_slot = -1;
    for (int i = 0; i < SE_CRASH_REGS64; ++i) {
        const void *o = __atomic_load_n(&se_crash_regs64.heap[i].obj, __ATOMIC_ACQUIRE);
        if (o == d->obj) { free_slot = i; break; }
        if (!o && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) return;
    SeCrashHeapDesc64 *s = &se_crash_regs64.heap[free_slot];
    __atomic_store_n(&s->obj, (const void *)0, __ATOMIC_RELEASE);
    SeCrashHeapDesc64 copy = *d; copy.obj = 0; *s = copy;
    __atomic_store_n(&s->obj, d->obj, __ATOMIC_RELEASE);
}
static inline void se_crash_unregister64(const void *obj) {
    for (int i = 0; i < SE_CRASH_REGS64; ++i) {
        const void *v = obj;
        __atomic_compare_exchange_n(&se_crash_regs64.vm[i].obj, &v, (const void *)0, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
        v = obj;
        __atomic_compare_exchange_n(&se_crash_regs64.heap[i].obj, &v, (const void *)0, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
    }
}
#define SE_CRASH_U32OFF64(T, f) ((uint32_t)offsetof(T, f))
#endif
