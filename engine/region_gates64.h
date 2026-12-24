/* R21 se64-opus-gatebr1: PER-CPU READER GATES for the shared guest region registry.
 *
 * Problem (Odin O22, live letter 'l'): every turn-free CPU binds c->region_gate to the ONE shared
 * SeHeap.regions_gate, and runtime.h se_ptr rdlocks/unlocks it for every guest access, so 7 cores
 * bounce one rwlock cache line (__aarch64_cas4_acq 23 %, ldadd4_rel 10 %, kernel ~12 %).
 *
 * Design (runtime.h stays BYTE-IDENTICAL - it only ever sees a pthread_rwlock_t* in c->region_gate):
 *   - a fixed pool of reader gates, one per CPU, each on its own 128-byte line, registered ONCE and
 *     never unregistered (a registered gate is just a lock; a dead CPU's gate costs writers one
 *     uncontended lock pair);
 *   - WRITERS: every pthread_rwlock_wrlock(g)/pthread_rwlock_unlock(g) of this translation unit is
 *     redirected (macros at the end, so EVERY registry writer of the TU - headers, generated driver
 *     text, future sites - is covered; a writer cannot "forget" a gate). For g == the registered
 *     shared gate the write section is: reg mutex -> every registered per-CPU gate (wrlock, index
 *     order) -> g (wrlock). Release in reverse. For any other rwlock: the plain call (one load +
 *     compare extra);
 *   - REGISTRATION (reg mutex + g wrlock, both TRY-locks: the bind path never blocks or deadlocks)
 *     initialises the slot BEFORE count is published; the full writer path holds reg for the whole
 *     section, so its held set == the registered set; a writer that took the plain path (set not yet
 *     armed for g) re-checks after acquiring g and restarts on the full path if a registration won
 *     the race (registration needs g's wrlock, so once a writer holds g the set cannot change);
 *   - READERS: a CPU gets its slot only after registration completed (se_region_gate_bind64), so it
 *     never reads under an unregistered gate. Readers hold ONE gate (their own slot, possibly nested
 *     rdlock of the same slot - bridge gate scope); the writer order slots->shared means a reader
 *     that holds its slot and then rdlocks the shared gate still progresses (the writer has not got
 *     g yet). RULE: never rdlock your own slot while holding the shared gate (no such site exists).
 *   - Memory law unchanged: a writer excludes every reader exactly as the shared wrlock did (every
 *     reader holds either g or a registered slot, and the writer holds all of them); a lookup still
 *     scans the live registry under the lock, so SE_MEMORY iff the address is not in the view.
 *
 * Opt-in: env SE64_GATE_PERCPU=1 or run-dir switch file se64.gatebr next to se64.ctl
 * (SE64_LIVECTL_FILE / _ALT), re-polled live per thread every 2^16 binds. Switch off/absent:
 * se_region_gate_bind64 returns the shared gate -> c->region_gate byte-identical to today; with no
 * slot ever registered the writer wrappers take the plain path (only the extra compare).
 * Switching off at run time is safe: bound CPUs fall back to the shared gate at their next bind,
 * writers keep locking every registered slot. */
#ifndef SE64_REGION_GATES64_H
#define SE64_REGION_GATES64_H
/* R21 ptrfast2: the reader redirect below only reaches code compiled AFTER this header. runtime.h se_ptr
 * is the reader of every se_load/se_store of the TU: if runtime.h was parsed first, se_ptr keeps the REAL
 * bionic rdlock/unlock on the per-CPU slot (exact, but the full rwlock pair per guest access) and the
 * gatecheap owner reader silently never runs (nt84..nt88: managed_identity64.h was prepended in front of
 * this header). Fail the build instead; a TU that deliberately wants the unredirected reader defines
 * SE64_REGION_GATES_AFTER_RUNTIME_OK. */
#if defined(SE64_RUNTIME_H) && !defined(SE64_REGION_GATES_AFTER_RUNTIME_OK) && !defined(SE64_REGION_GATES_NO_REDIRECT)
#error "region_gates64.h must be included before runtime.h (else runtime.h se_ptr bypasses the gatecheap reader)"
#endif
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#include <stdint.h>
#include <sched.h>

#ifndef SE_REGION_GATES_MAX64
#define SE_REGION_GATES_MAX64 64
#endif
typedef struct SeRegionGateSlot64 {
    pthread_rwlock_t lock;
    const void *cpu;
    /* R21 gatecheap1 (se64.gatecheap): owner-only Dekker reader on the second half-line. rd is
     * written only by the owner thread, wr only by full writers (under reg), owner is claimed once
     * (CAS 0 -> thread token at bind), cdepth is touched only by the owner thread. */
    unsigned rd __attribute__((aligned(64)));
    unsigned wr;
    uintptr_t owner;
    unsigned cdepth;
    unsigned asym; /* ptrasym: owner-only, set at the owner's bind (acquire of the sticky writer flag) */
} __attribute__((aligned(128))) SeRegionGateSlot64;
#ifdef __APPLE__
/* Darwin's pthread_rwlock_t is 200 bytes (56 on Linux), so the slot spans
 * several 128-byte lines; it only has to stay whole lines (Apple's arm64
 * cache line is 128 bytes). */
_Static_assert(sizeof(SeRegionGateSlot64) % 128 == 0, "gate slot must stay whole 128-byte lines");
#else
_Static_assert(sizeof(SeRegionGateSlot64) == 128, "gate slot must stay one 128-byte line pair");
#endif

typedef struct SeRegionGateSet64 {
    pthread_mutex_t reg;               /* registration + every full write section */
    pthread_rwlock_t *shared;          /* the armed shared gate (set once, under reg + its wrlock) */
    unsigned count;                    /* registered slots, monotonic, release-published under reg+wrlock */
    pthread_rwlock_t *wlocked;         /* the shared gate while a FULL write section is open */
    unsigned held;                     /* slots locked by the open full write section */
    unsigned long long writes, slot_locks, binds, reg_fail; /* diagnostics (writes/slot_locks under reg) */
    unsigned long long cheap_waits; /* gatecheap: writer spins on a reader flag (under reg) */
    unsigned long long asym_barriers; /* ptrasym: writer membarriers (under reg) */
    SeRegionGateSlot64 slot[SE_REGION_GATES_MAX64];
} SeRegionGateSet64;
static SeRegionGateSet64 se_region_gates64 = {.reg = PTHREAD_MUTEX_INITIALIZER};

/* ---- gatecheap (R21 se64-opus-gatecheap1): cheap owner reader for the per-CPU slots ----
 * Problem (arm O26): every se_ptr of the driver TU on a turn-free CPU pays bionic rdlock+unlock on
 * its private, uncontended slot (~11 % of the critical main thread).
 * Protocol (Dekker, both sides sequentially consistent; arm64: STLR then LDAR are ordered, no DMB):
 *   reader (OWNER thread of the slot only, driver TU only, switch on):
 *     nested (cdepth>0): ++cdepth.                         [the outer acquisition already excludes]
 *     else: rd=1 (SC); if wr (SC) == 0 -> cdepth=1, held; else rd=0, REAL rdlock (today's path).
 *     unlock: owner && cdepth>0 -> --cdepth, at 0 rd=0 (release); else the real unlock.
 *   writer (full write section, under reg; before the real slot wrlocks as today):
 *     wr=1 (SC) on every registered slot, then wait until rd (SC) == 0 on each; after the real
 *     unlocks wr=0 (release). Either the reader sees wr=1 (and takes the real rdlock, which the
 *     writer's wrlock excludes exactly as today) or the writer sees rd=1 and waits for it.
 *   Every OTHER reader of a slot (body-bundle Tier-0 / NT lib / bridge DSO se_ptr compiled without
 *   this header, non-owner threads) keeps the REAL rwlock: writers still take every real wrlock,
 *   so the gate object stays a plain pthread_rwlock_t for them. Requirement (proved for the
 *   current tree in RESULT.md): every redirected rdlock is released by a redirected unlock (same
 *   TU, LIFO) - a cheap section is never released by foreign code and vice versa.
 *   Deadlock: the writer's rd-wait replaces its wait inside wrlock for the same reader section;
 *   a reader that falls back while the writer spins takes the real rdlock (writer has not got it).
 * Switch: run-dir file se64.gatecheap (needs se64.gatebr) or env SE64_GATE_CHEAP=1, polled with
 * the gatebr poll; absent -> no owner is ever claimed -> every rdlock/unlock is the real call
 * (one range compare extra) and writers find every rd==0. */
static int se_region_gates_cheap_state64 = 0;
/* ---- ptrasym (R21 se64-ptrfast / ptrfast2, OPT-IN): asymmetric-fence owner reader ----
 * The gatecheap reader pays an RCsc STLR(rd=1) -> LDAR(wr) pair per se_ptr: the LDAR must wait until the
 * STLR - and, through release ordering, every older store of the thread - is globally visible (a store
 * buffer drain per guest access, right behind the previous access's STLR(rd=0)). Writers are rare
 * (registry mutations; mapchunks Map/Unmap publish nothing), so move the whole store->load fence to the
 * WRITER: Linux membarrier(MEMBARRIER_CMD_PRIVATE_EXPEDITED) executes a full barrier on every CPU that runs
 * a thread of this process (descheduled threads get it from the context switch) between the writer's
 * wr=1 and its rd scan. Reader (owner only, switch on): rd=1 RELAXED; compiler fence; wr load (RELAXED on
 * aarch64 - a plain LDR, no RCsc wait - ACQUIRE elsewhere: identical MOV on x86, and it gives TSan the
 * happens-before membarrier provides on the device); exit stays rd=0 RELEASE (critical-section loads may
 * not pass it). Proof sketch (P = the barrier membarrier forces on the reader's CPU, between the writer's
 * wr=1 and its rd scan): reader's rd=1 before P in program order -> visible to the scan -> the writer
 * waits for the release rd=0; rd=1 after P -> the wr load is after P too and sees wr=1 -> the reader takes
 * the real rdlock (today's path). A previous writer's effects are visible to a later fast section for the
 * same reason (its admit wr=0 is after its membarrier; a fast wr==0 load before the next P orders the
 * section before that writer). Memory law unchanged: a writer still excludes every reader.
 * Enable: run-dir se64.ptrasym (or env SE64_PTR_ASYM=1), needs gatebr + gatecheap, polled with them. On
 * first enable the poller REGISTERS (MEMBARRIER_CMD_REGISTER_PRIVATE_EXPEDITED), then - holding reg via a
 * TRY-lock, so no writer section is open - sets the sticky writer flag asym_ever, and only then publishes
 * the switch state; each owner copies it into its own slot (slot->asym) at its next bind with an ACQUIRE
 * of the sticky flag, so every write section that ran unfenced happens-before its asymmetric sections.
 * Registration/try-lock failure -> stays off (logged; retried next poll). Switching off
 * at run time flips readers back to the SC protocol; writers keep membarrier forever (sticky). A failing
 * membarrier after a successful registration aborts (fail closed, never an unfenced writer). */
#if defined(__APPLE__) && !defined(SE64_PTRASYM_DISABLE)
/* Added (iOS): no membarrier; the symmetric (fenced reader) path is used */
#define SE64_PTRASYM_DISABLE 1
#endif
#if defined(__linux__) && !defined(SE64_PTRASYM_DISABLE)
#include <sys/syscall.h>
#ifndef __NR_membarrier
#if defined(__aarch64__)
#define __NR_membarrier 283
#elif defined(__x86_64__)
#define __NR_membarrier 324
#endif
#endif
#endif
#define SE_MEMBARRIER_PRIVATE_EXPEDITED64 (1 << 3)
#define SE_MEMBARRIER_REGISTER_PRIVATE_EXPEDITED64 (1 << 4)
static int se_region_gates_asym_state64 = 0; /* switch state; each OWNER copies it into its slot at bind */
static int se_region_gates_asym_ever64 = 0;  /* writers (read under reg): sticky, membarrier before the rd scan */
static int se_region_gates_asym_fail64 = 0;  /* registration attempts refused (log once each) */
static inline long se_region_gate_membarrier64(int cmd) {
#if defined(__NR_membarrier) && !defined(SE64_PTRASYM_DISABLE)
    return syscall(__NR_membarrier, cmd, 0, 0);
#else
    (void)cmd; errno = ENOSYS; return -1;
#endif
}
static inline uintptr_t se_region_gate_self64(void) {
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
static inline SeRegionGateSlot64 *se_region_gate_slot_of64(pthread_rwlock_t *g) {
    uintptr_t o = (uintptr_t)g - (uintptr_t)&se_region_gates64.slot[0];
    return o < sizeof se_region_gates64.slot ? &se_region_gates64.slot[o / sizeof(SeRegionGateSlot64)] : (SeRegionGateSlot64 *)0;
}
static inline void se_region_gate_cheap_exclude64(unsigned n) {
    for (unsigned i = 0; i < n; ++i) __atomic_store_n(&se_region_gates64.slot[i].wr, 1u, __ATOMIC_SEQ_CST);
    if (n && __atomic_load_n(&se_region_gates_asym_ever64, __ATOMIC_RELAXED)) { /*PTRASYM:WRITER_BARRIER*/ /* read under reg */
        if (se_region_gate_membarrier64(SE_MEMBARRIER_PRIVATE_EXPEDITED64)) {
            fprintf(stderr, "nt64 ptrasym membarrier failed errno=%d - abort (fail closed)\n", errno); abort();
        }
        ++se_region_gates64.asym_barriers;
    }
    for (unsigned i = 0; i < n; ++i) /*GATECHEAP:WRITER_WAIT*/
        for (unsigned spin = 0; __atomic_load_n(&se_region_gates64.slot[i].rd, __ATOMIC_SEQ_CST); ++spin) {
            if (!spin) ++se_region_gates64.cheap_waits;
            if (spin > 64) sched_yield();
        }
}
static inline void se_region_gate_cheap_admit64(unsigned n) {
    for (unsigned i = 0; i < n; ++i) __atomic_store_n(&se_region_gates64.slot[i].wr, 0u, __ATOMIC_RELEASE);
}
static inline int se_region_gate_rdlock64(pthread_rwlock_t *g) {
    SeRegionGateSlot64 *s = se_region_gate_slot_of64(g);
    if (s && __atomic_load_n(&s->owner, __ATOMIC_RELAXED) == se_region_gate_self64()) {
        if (s->cdepth) { ++s->cdepth; return 0; }
        if (__atomic_load_n(&se_region_gates_cheap_state64, __ATOMIC_RELAXED) > 0) {
            if (s->asym) { /* ptrasym: the store->load fence is the writer's membarrier */
                __atomic_store_n(&s->rd, 1u, __ATOMIC_RELAXED); /*PTRASYM:READER_FLAG*/
                __atomic_signal_fence(__ATOMIC_SEQ_CST);
#if defined(__aarch64__)
                if (!__atomic_load_n(&s->wr, __ATOMIC_RELAXED)) { s->cdepth = 1; return 0; } /*PTRASYM:READER_CHECK*/
#else
                if (!__atomic_load_n(&s->wr, __ATOMIC_ACQUIRE)) { s->cdepth = 1; return 0; } /*PTRASYM:READER_CHECK*/
#endif
                __atomic_store_n(&s->rd, 0u, __ATOMIC_RELEASE);
                return (pthread_rwlock_rdlock)(g);
            }
            __atomic_store_n(&s->rd, 1u, __ATOMIC_SEQ_CST); /*GATECHEAP:READER_FLAG*/
            if (!__atomic_load_n(&s->wr, __ATOMIC_SEQ_CST)) { s->cdepth = 1; return 0; } /*GATECHEAP:READER_CHECK*/
            __atomic_store_n(&s->rd, 0u, __ATOMIC_RELEASE); /* writer pending: today's real rdlock */
        }
    }
    return (pthread_rwlock_rdlock)(g);
}
static inline int se_region_gate_cheap_release64(pthread_rwlock_t *g) {
    SeRegionGateSlot64 *s = se_region_gate_slot_of64(g);
    if (s && __atomic_load_n(&s->owner, __ATOMIC_RELAXED) == se_region_gate_self64() && s->cdepth) {
        if (!--s->cdepth) __atomic_store_n(&s->rd, 0u, __ATOMIC_RELEASE);
        return 1;
    }
    return 0;
}

/* ---- writer side ---- */
static inline int se_region_gate_wrlock64(pthread_rwlock_t *g) {
    for (;;) {
        if (__atomic_load_n(&se_region_gates64.shared, __ATOMIC_ACQUIRE) == g && g) {
            int rc = pthread_mutex_lock(&se_region_gates64.reg);
            if (rc) return rc;
            unsigned n = __atomic_load_n(&se_region_gates64.count, __ATOMIC_ACQUIRE); /*GATEBR:WRITER_N*/
            se_region_gate_cheap_exclude64(n);
            for (unsigned i = 0; i < n; ++i) (pthread_rwlock_wrlock)(&se_region_gates64.slot[i].lock);
            rc = (pthread_rwlock_wrlock)(g);
            if (rc) {
                for (unsigned i = n; i-- > 0;) (pthread_rwlock_unlock)(&se_region_gates64.slot[i].lock);
                se_region_gate_cheap_admit64(n);
                pthread_mutex_unlock(&se_region_gates64.reg);
                return rc;
            }
            se_region_gates64.held = n; __atomic_fetch_add(&se_region_gates64.writes, 1ull, __ATOMIC_RELAXED); /* brpush64.h epoch: atomic (read lock-free) */ se_region_gates64.slot_locks += n;
            __atomic_store_n(&se_region_gates64.wlocked, g, __ATOMIC_RELAXED);
            return 0;
        }
        int rc = (pthread_rwlock_wrlock)(g);
        if (rc || !g) return rc;
        /* registration needs g's wrlock: while we hold it the set cannot be armed for g */
        if (__atomic_load_n(&se_region_gates64.shared, __ATOMIC_ACQUIRE) != g) return 0;
        (pthread_rwlock_unlock)(g); /* armed between our check and our lock: restart on the full path */
    }
}
static inline int se_region_gate_trywrlock64(pthread_rwlock_t *g) {
    if (g && __atomic_load_n(&se_region_gates64.shared, __ATOMIC_ACQUIRE) == g)
        return se_region_gate_wrlock64(g); /* the registry gate is never try-locked by writers today: block exactly like wrlock */
    int rc = (pthread_rwlock_trywrlock)(g);
    if (rc || !g) return rc;
    if (__atomic_load_n(&se_region_gates64.shared, __ATOMIC_ACQUIRE) != g) return 0;
    (pthread_rwlock_unlock)(g);
    return se_region_gate_wrlock64(g);
}
static inline int se_region_gate_unlock64(pthread_rwlock_t *g) {
    if (se_region_gate_cheap_release64(g)) return 0;
    /* only the full writer can unlock g while wlocked==g (it holds g exclusively; any later reader
     * of g acquired it after our release and so observes the cleared field) */
    if (__builtin_expect(g == __atomic_load_n(&se_region_gates64.wlocked, __ATOMIC_RELAXED), 0) && g) {
        unsigned n = se_region_gates64.held;
        se_region_gates64.held = 0;
        __atomic_store_n(&se_region_gates64.wlocked, (pthread_rwlock_t *)0, __ATOMIC_RELAXED);
        int rc = (pthread_rwlock_unlock)(g);
        for (unsigned i = n; i-- > 0;) (pthread_rwlock_unlock)(&se_region_gates64.slot[i].lock);
        se_region_gate_cheap_admit64(n);
        pthread_mutex_unlock(&se_region_gates64.reg);
        return rc;
    }
    return (pthread_rwlock_unlock)(g);
}

/* ---- switch ---- */
static int se_region_gates_on_state64 = -1;
static __thread unsigned se_region_gates_poll64;
static int se_region_gates_probe_named64(const char *env, const char *file) {
    const char *e = getenv(env);
    if (e && e[0] == '1' && !e[1]) return 1;
    static const char *const names[2] = {"SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT"};
    size_t fl = strlen(file);
    for (unsigned i = 0; i < 2; ++i) {
        const char *p = getenv(names[i]); size_t n = p ? strlen(p) : 0;
        if (n < 8 || n > 480 || strcmp(p + n - 8, "se64.ctl")) continue;
        char path[512]; memcpy(path, p, n - 8); memcpy(path + n - 8, file, fl + 1);
        if (!access(path, R_OK)) return 1;
    }
    return 0;
}
static int se_region_gates_probe64(void) {
    /* gatecheap rides on the gatebr poll (only meaningful with per-CPU slots on) */
    int on = se_region_gates_probe_named64("SE64_GATE_PERCPU", "se64.gatebr");
    /* R21 se64-opus-ptrfast: the cheap owner reader is DEFAULT ON with the per-CPU gates; run-dir switch
     * se64.ptrlockoff (or env SE64_PTRLOCK_OFF=1) restores the real rdlock for every reader (live A/B).
     * SE64_GATE_CHEAP_DEFAULT_OFF at compile time keeps the old opt-in (se64.gatecheap) semantics. */
#ifdef SE64_GATE_CHEAP_DEFAULT_OFF
    int cheap = on && se_region_gates_probe_named64("SE64_GATE_CHEAP", "se64.gatecheap");
#else
    int cheap = on && !se_region_gates_probe_named64("SE64_PTRLOCK_OFF", "se64.ptrlockoff");
#endif
    if (cheap != __atomic_load_n(&se_region_gates_cheap_state64, __ATOMIC_RELAXED)) {
        __atomic_store_n(&se_region_gates_cheap_state64, cheap, __ATOMIC_RELAXED);
        fprintf(stderr, "nt64 control gate_cheap=%d\n", cheap);
    }
    /* ptrasym (opt-in): register, then set the sticky writer flag while NO write section is open (reg
     * try-locked: writers hold reg for their whole section), only then let readers use the protocol */
    int asym = cheap && se_region_gates_probe_named64("SE64_PTR_ASYM", "se64.ptrasym");
    if (asym && !__atomic_load_n(&se_region_gates_asym_ever64, __ATOMIC_ACQUIRE)) {
        long reg = se_region_gate_membarrier64(SE_MEMBARRIER_REGISTER_PRIVATE_EXPEDITED64);
        int err = reg ? errno : 0, busy = 0;
        if (!reg && !(busy = pthread_mutex_trylock(&se_region_gates64.reg))) {
            __atomic_store_n(&se_region_gates_asym_ever64, 1, __ATOMIC_SEQ_CST);
            pthread_mutex_unlock(&se_region_gates64.reg);
        } else {
            /* undecided (reg busy: a concurrent prober/writer) or refused: leave the published state alone */
            if (reg && __atomic_fetch_add(&se_region_gates_asym_fail64, 1, __ATOMIC_RELAXED) < 4)
                fprintf(stderr, "nt64 control ptrasym refused membarrier_register errno=%d (stays SC)\n", err);
            asym = -1;
            (void)busy;
        }
    }
    if (asym >= 0 && asym != __atomic_load_n(&se_region_gates_asym_state64, __ATOMIC_RELAXED)) {
        __atomic_store_n(&se_region_gates_asym_state64, asym, __ATOMIC_RELEASE);
        fprintf(stderr, "nt64 control ptrasym=%d\n", asym);
    }
    return on;
}
static inline int se_region_gates_on64(void) {
    int v = __atomic_load_n(&se_region_gates_on_state64, __ATOMIC_RELAXED);
    if (__builtin_expect(v < 0 || !(++se_region_gates_poll64 & ((1u << 16) - 1u)), 0)) {
        int n = se_region_gates_probe64();
        if (n != v) {
            __atomic_store_n(&se_region_gates_on_state64, n, __ATOMIC_RELAXED);
            fprintf(stderr, "nt64 control gate_percpu=%d slots=%u\n", n, __atomic_load_n(&se_region_gates64.count, __ATOMIC_RELAXED));
        }
        v = n;
    }
    return v;
}

/* ---- registration / bind ---- */
/* Register cpu's slot for shared gate g. Returns the slot gate or NULL (busy / full / other gate).
 * Never blocks: both locks are TRY-locks, so it cannot deadlock with a writer or a reader. */
static inline pthread_rwlock_t *se_region_gate_register64(const void *cpu, pthread_rwlock_t *g) {
    pthread_rwlock_t *armed = __atomic_load_n(&se_region_gates64.shared, __ATOMIC_ACQUIRE);
    if (armed && armed != g) return NULL;
    if (pthread_mutex_trylock(&se_region_gates64.reg)) /*GATEBR:REG_MUTEX*/ { __atomic_fetch_add(&se_region_gates64.reg_fail, 1, __ATOMIC_RELAXED); return NULL; }
    if ((pthread_rwlock_trywrlock)(g)) /*GATEBR:REG_WRLOCK*/ { pthread_mutex_unlock(&se_region_gates64.reg); __atomic_fetch_add(&se_region_gates64.reg_fail, 1, __ATOMIC_RELAXED); return NULL; }
    pthread_rwlock_t *out = NULL;
    unsigned n = se_region_gates64.count;
    for (unsigned i = 0; i < n; ++i) if (se_region_gates64.slot[i].cpu == cpu) out = &se_region_gates64.slot[i].lock;
    if (!out && n < SE_REGION_GATES_MAX64 && (!se_region_gates64.shared || se_region_gates64.shared == g) &&
        !pthread_rwlock_init(&se_region_gates64.slot[n].lock, NULL)) {
        se_region_gates64.slot[n].cpu = cpu;
        __atomic_store_n(&se_region_gates64.shared, g, __ATOMIC_RELEASE);
        __atomic_store_n(&se_region_gates64.count, n + 1, __ATOMIC_RELEASE);
        out = &se_region_gates64.slot[n].lock;
    }
    (pthread_rwlock_unlock)(g); pthread_mutex_unlock(&se_region_gates64.reg); /*GATEBR:REG_UNLOCK*/
    return out;
}
/* The gate a CPU must read the shared registry under: its registered slot when the switch is on
 * (registering on first use), else - and on any registration failure - the shared gate itself. */
static inline pthread_rwlock_t *se_region_gate_bind64(const void *cpu, pthread_rwlock_t *g) {
    if (!cpu || !g || !se_region_gates_on64()) return g;
    /*GATEBR:BIND_HEAD*/
    pthread_rwlock_t *s = NULL;
    if (__atomic_load_n(&se_region_gates64.shared, __ATOMIC_ACQUIRE) == g) {
        unsigned n = __atomic_load_n(&se_region_gates64.count, __ATOMIC_ACQUIRE);
        for (unsigned i = 0; i < n && !s; ++i)
            if (se_region_gates64.slot[i].cpu == cpu) s = &se_region_gates64.slot[i].lock;
    }
    if (!s) s = se_region_gate_register64(cpu, g);
    if (!s) return g;
    /* gatecheap: the first thread binding a slot with the switch on becomes its only cheap reader */
    if (__atomic_load_n(&se_region_gates_cheap_state64, __ATOMIC_RELAXED) > 0) {
        SeRegionGateSlot64 *slot = se_region_gate_slot_of64(s); uintptr_t none = 0;
        if (slot && !__atomic_load_n(&slot->owner, __ATOMIC_RELAXED))
            __atomic_compare_exchange_n(&slot->owner, &none, se_region_gate_self64(), 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
    }
    /* ptrasym: only the OWNER flips its own slot, here. The ACQUIRE of the sticky writer flag orders every
     * write section that still ran without membarrier (it held reg before the enabler) before this
     * owner's later asymmetric sections; switching off reaches each owner at its next bind. */
    {
        SeRegionGateSlot64 *slot = se_region_gate_slot_of64(s);
        if (slot && __atomic_load_n(&slot->owner, __ATOMIC_RELAXED) == se_region_gate_self64())
            slot->asym = __atomic_load_n(&se_region_gates_cheap_state64, __ATOMIC_RELAXED) > 0 &&
                         __atomic_load_n(&se_region_gates_asym_state64, __ATOMIC_RELAXED) > 0 &&
                         __atomic_load_n(&se_region_gates_asym_ever64, __ATOMIC_ACQUIRE) > 0;
    }
    return s;
}

/* R21 ptrfast2: one diagnostics line (writer frequency decides whether ptrasym pays off on a device) */
static __attribute__((unused)) void se_region_gates_line64(FILE *out) {
    if (!__atomic_load_n(&se_region_gates64.count, __ATOMIC_RELAXED)) return;
    fprintf(out, "nt64 gates slots=%u writes=%llu slot_locks=%llu cheap_waits=%llu asym_barriers=%llu reg_fail=%llu cheap=%d asym=%d\n",
            __atomic_load_n(&se_region_gates64.count, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se_region_gates64.writes, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se_region_gates64.slot_locks, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se_region_gates64.cheap_waits, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se_region_gates64.asym_barriers, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se_region_gates64.reg_fail, __ATOMIC_RELAXED),
            __atomic_load_n(&se_region_gates_cheap_state64, __ATOMIC_RELAXED), __atomic_load_n(&se_region_gates_asym_state64, __ATOMIC_RELAXED));
}

/* R21 se64-opus-ptrfast: out-of-line reader ops handed to the d3d11 guest bridge DSO (bridge_ptr64.h), so the
 * bridge's region-gate readers run the SAME gatecheap reader protocol on the SAME slot set as this TU. */
static __attribute__((unused, noinline)) int se_region_gate_rdlock_ext64(pthread_rwlock_t *g) { return se_region_gate_rdlock64(g); }
static __attribute__((unused, noinline)) int se_region_gate_unlock_ext64(pthread_rwlock_t *g) { return se_region_gate_unlock64(g); }

#ifndef SE64_REGION_GATES_NO_REDIRECT
#define pthread_rwlock_wrlock(g) se_region_gate_wrlock64(g)
#define pthread_rwlock_trywrlock(g) se_region_gate_trywrlock64(g)
#define pthread_rwlock_unlock(g) se_region_gate_unlock64(g)
#ifndef SE64_REGION_GATES_NO_CHEAP_READER
#define pthread_rwlock_rdlock(g) se_region_gate_rdlock64(g)
#endif
#endif
#endif
