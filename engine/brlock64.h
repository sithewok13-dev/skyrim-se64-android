/* R21 se64-opus-brlock: Asymmetric owner-thread Dekker fast lock for the driver's bridge_lock.
 *
 * Problem (Odin 3 heavy-scene profiles bp-205638-ring.csv / bp-205644-ring.csv / cg-213840.txt):
 *   se64_bridge_tf_route64 acquires & releases bridge_lock on EVERY one of the ~25,000-35,000
 *   turn-free D3D11 bridge calls per frame, burning ~5.5% of the entire main thread in bionic
 *   ARM64 pthread_mutex_lock/unlock PLT calls + mutex state machine, even though >99% of calls
 *   come uncontended from the single main render thread.
 *
 * Protocol (Dekker asymmetric owner lock, TSan-clean C11 SEQ_CST/RELEASE, matching region_gates64.h):
 *   - Backing mutex: the driver's real pthread_mutex_t (`bridge_lock`).
 *   - Owner thread (auto-bound once on first lock under `mutex`, or bound via se64_brlock_set_owner64;
 *     cleared cleanly on owner thread exit via pthread_key_t destructor or se64_brlock_release_owner64):
 *       lock:
 *         if (owner == self):
 *           owner_held = 1 (SEQ_CST)
 *           if (slow_want (SEQ_CST) == 0) -> ENTER CRITICAL SECTION (0 PLT calls!)
 *           else -> owner_held = 0 (RELEASE); pthread_mutex_lock(mutex)  [bounded O(1) contention fallback]
 *       unlock:
 *         if (owner == self && owner_held):
 *           owner_held = 0 (RELEASE) -> DONE (0 PLT calls!)
 *         else -> slow_unlock
 *   - Non-owner / slow-path thread:
 *       lock:
 *         pthread_mutex_lock(mutex)
 *         slow_want = 1 (SEQ_CST)
 *         while (owner_held (SEQ_CST) != 0) spin/yield   [owner finishes at most 1 in-flight CS,
 *                                                         then next owner lock sees slow_want==1 and
 *                                                         blocks on mutex -> bounded O(1) wait, 0 starvation]
 *       unlock:
 *         if (slow_want) slow_want = 0 (RELEASE)
 *         pthread_mutex_unlock(mutex)
 *
 * Happens-before (C11 / TSan):
 *   - Owner fast -> Contender: owner's `owner_held = 0 (RELEASE)` synchronizes-with contender's
 *     `owner_held (SEQ_CST) == 0`.
 *   - Contender -> Owner fast: contender's `slow_want = 0 (RELEASE)` synchronizes-with owner's
 *     `slow_want (SEQ_CST) == 0`.
 *   - Slow <-> Slow (including Owner fallback): real `pthread_mutex_unlock(mutex)` synchronizes-with
 *     `pthread_mutex_lock(mutex)`.
 *   - `slow_want` is ONLY written while holding `mutex` (serialized); `owner_held` is ONLY written by
 *     the owner thread; `owner` is ONLY written under `mutex` (0 -> self on bind, self -> 0 on exit/release
 *     by self only -> never stolen out from under a live owner).
 *
 * Default ON. Opt-out via run-dir switch `se64.brlockoff` (next to se64.ctl) or env `SE64_BRLOCK_OFF=1`.
 * Logs one startup line: `nt64 control brlock fast=1|0`. When OFF, `owner` stays 0 and every acquire/
 * release runs the exact original `pthread_mutex_lock/unlock` with zero behavioral difference. */
#ifndef SE64_BRLOCK64_H
#define SE64_BRLOCK64_H
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <sched.h>
#include <errno.h>
#if defined(__APPLE__) && !defined(SE64_BRLOCK_NO_ASYM_BUILD)
/* Added (iOS): no membarrier; the symmetric (fenced reader) path is used */
#define SE64_BRLOCK_NO_ASYM_BUILD 1
#endif
#if defined(__linux__) && !defined(SE64_BRLOCK_NO_ASYM_BUILD)
#include <sys/syscall.h>
#ifndef __NR_membarrier
#if defined(__aarch64__)
#define __NR_membarrier 283
#elif defined(__x86_64__)
#define __NR_membarrier 324
#endif
#endif
#endif
#define SE_BRLOCK_MB_EXP64 (1 << 3)
#define SE_BRLOCK_MB_REG64 (1 << 4)

static inline long se64_brlock_membarrier64(int cmd) {
#if defined(__NR_membarrier) && !defined(SE64_BRLOCK_NO_ASYM_BUILD)
    return syscall(__NR_membarrier, cmd, 0, 0);
#else
    (void)cmd; errno = ENOSYS; return -1;
#endif
}

typedef struct Se64BrLock64 {
    /* Cache line 0 (64B): all hot owner-thread state on one L1 line */
    uint32_t owner_held;       /* 0 or 1; written ONLY by the owner thread */
    uint32_t slow_want;        /* 0 or 1; written ONLY while holding mutex */
    uintptr_t owner;           /* owner thread token; 0 = unbound */
    pthread_mutex_t *mutex;    /* backing pthread_mutex_t (e.g. &bridge_lock) */
    int enabled;               /* -1 = unprobed, 0 = off (brlockoff), 1 = fast ON */
    uint32_t init_flags;       /* bit 0 = startup log emitted, bit 1 = disable auto-bind */
    uint32_t asym;             /* Wave 9: 1 iff MEMBARRIER_CMD_PRIVATE_EXPEDITED registered -> owner uses plain str+ldr */
    /* Cache line 1 (64B): cold diagnostics (separate line to avoid false sharing) */
    uint64_t slow_acquires __attribute__((aligned(64)));
    uint64_t owner_fallbacks;
    uint64_t contender_waits;
    uint64_t owner_binds;
    uint64_t owner_unbinds;
    uint64_t asym_barriers;
} __attribute__((aligned(128))) Se64BrLock64;

_Static_assert(sizeof(Se64BrLock64) == 128, "Se64BrLock64 must stay one 128-byte line pair");

static Se64BrLock64 se64_brlock64 = { .enabled = -1 };
static int se64_brlock_logged64;
static pthread_key_t se64_brlock_key64;
static pthread_once_t se64_brlock_key_once64 = PTHREAD_ONCE_INIT;

static inline uintptr_t se64_brlock_self64(void) {
#if defined(__APPLE__)
    /* Added (iOS): TPIDR_EL0 is not the thread pointer on Apple (TPIDRRO_EL0 is);
     * pthread_self() reads it */
    return (uintptr_t)pthread_self();
#elif defined(__aarch64__)
    return (uintptr_t)__builtin_thread_pointer();
#elif defined(__x86_64__)
    uintptr_t t;
    __asm__("mov %%fs:0,%0" : "=r"(t));
    return t;
#else
    return (uintptr_t)pthread_self();
#endif
}

static inline void se64_brlock_cpu_relax64(void) {
#if defined(__aarch64__)
    __asm__ __volatile__("yield" ::: "memory");
#elif defined(__x86_64__)
    __builtin_ia32_pause();
#endif
}

static int se64_brlock_probe_off64(void) {
    const char *e = getenv("SE64_BRLOCK_OFF");
    if (e && e[0] == '1' && !e[1]) return 1;
    static const char *const names[2] = { "SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT" };
    static const char sw[] = "se64.brlockoff";
    for (unsigned i = 0; i < 2; ++i) {
        const char *p = getenv(names[i]);
        size_t n = p ? strlen(p) : 0;
        if (n < 8 || n > 480 || strcmp(p + n - 8, "se64.ctl")) continue;
        char path[512];
        memcpy(path, p, n - 8);
        memcpy(path + n - 8, sw, sizeof sw);
        if (!access(path, R_OK)) return 1;
    }
    return 0;
}

static int se64_brlock_probe_noasym64(void) {
    const char *e = getenv("SE64_BRLOCK_NO_ASYM");
    if (e && e[0] == '1' && !e[1]) return 1;
    static const char *const names[2] = { "SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT" };
    static const char sw[] = "se64.brlocknoasym";
    for (unsigned i = 0; i < 2; ++i) {
        const char *p = getenv(names[i]);
        size_t n = p ? strlen(p) : 0;
        if (n < 8 || n > 480 || strcmp(p + n - 8, "se64.ctl")) continue;
        char path[512];
        memcpy(path, p, n - 8);
        memcpy(path + n - 8, sw, sizeof sw);
        if (!access(path, R_OK)) return 1;
    }
    return 0;
}

/* Caller holds l->mutex. Probes SE64_BRLOCK_OFF / se64.brlockoff once and logs startup line once. */
static void se64_brlock_init_locked64(Se64BrLock64 *l) {
    if (__atomic_load_n(&l->enabled, __ATOMIC_RELAXED) >= 0) return;
    int fast = se64_brlock_probe_off64() ? 0 : 1;
    int asym = 0;
    if (fast && !se64_brlock_probe_noasym64() && se64_brlock_membarrier64(SE_BRLOCK_MB_REG64) == 0)
        asym = 1;
    __atomic_store_n(&l->asym, (uint32_t)asym, __ATOMIC_RELEASE);
    __atomic_store_n(&l->enabled, fast, __ATOMIC_RELEASE);
    if (!__atomic_exchange_n(&se64_brlock_logged64, 1, __ATOMIC_RELAXED)) {
        l->init_flags |= 1u;
        fprintf(stderr, "nt64 control brlock fast=%d asym=%d\n", fast, asym);
    }
}

static void se64_brlock_release_owner64(Se64BrLock64 *l);

static void se64_brlock_thread_exit64(void *arg) {
    Se64BrLock64 *l = (Se64BrLock64 *)arg;
    if (l && l->mutex) se64_brlock_release_owner64(l);
}

static void se64_brlock_key_init64(void) {
    (void)pthread_key_create(&se64_brlock_key64, se64_brlock_thread_exit64);
}

/* Safely release ownership ONLY by the owning thread itself (either on thread exit or explicit call
 * while NOT holding the lock). Prevents any live-owner stealing race. */
static void se64_brlock_release_owner64(Se64BrLock64 *l) {
    if (!l) return;
    pthread_mutex_t *m = __atomic_load_n(&l->mutex, __ATOMIC_ACQUIRE);
    if (!m) return;
    uintptr_t self = se64_brlock_self64();
    if (__atomic_load_n(&l->owner, __ATOMIC_RELAXED) != self) return;
    (pthread_mutex_lock)(m);
    if (__atomic_load_n(&l->owner, __ATOMIC_RELAXED) == self &&
        !__atomic_load_n(&l->owner_held, __ATOMIC_RELAXED)) {
        __atomic_store_n(&l->owner, (uintptr_t)0, __ATOMIC_RELEASE);
        __atomic_fetch_add(&l->owner_unbinds, 1, __ATOMIC_RELAXED);
    }
    (pthread_mutex_unlock)(m);
    pthread_once(&se64_brlock_key_once64, se64_brlock_key_init64);
    if (pthread_getspecific(se64_brlock_key64) == (void *)l)
        (void)pthread_setspecific(se64_brlock_key64, NULL);
}

static void se64_brlock_init64(Se64BrLock64 *l, pthread_mutex_t *m) {
    memset(l, 0, sizeof *l);
    l->enabled = -1;
    __atomic_store_n(&l->mutex, m, __ATOMIC_RELEASE);
}

static void se64_brlock_register64(pthread_mutex_t *m) {
    __atomic_store_n(&se64_brlock64.mutex, m, __ATOMIC_RELEASE);
}

/* Explicitly bind the calling thread as owner of `l`. Returns 0 on success (or when brlockoff),
 * EBUSY if another live thread already owns `l`, EINVAL if `l` has no backing mutex. */
static int se64_brlock_set_owner64(Se64BrLock64 *l) {
    if (!l) return EINVAL;
    pthread_mutex_t *m = __atomic_load_n(&l->mutex, __ATOMIC_ACQUIRE);
    if (!m) return EINVAL;
    uintptr_t self = se64_brlock_self64();
    int rc = (pthread_mutex_lock)(m);
    if (rc) return rc;
    if (__atomic_load_n(&l->enabled, __ATOMIC_RELAXED) < 0)
        se64_brlock_init_locked64(l);
    if (!__atomic_load_n(&l->enabled, __ATOMIC_RELAXED)) {
        (pthread_mutex_unlock)(m);
        return 0;
    }
    uintptr_t cur = __atomic_load_n(&l->owner, __ATOMIC_RELAXED);
    if (cur == 0) {
        pthread_once(&se64_brlock_key_once64, se64_brlock_key_init64);
        if (!pthread_getspecific(se64_brlock_key64))
            (void)pthread_setspecific(se64_brlock_key64, (void *)l);
        __atomic_store_n(&l->owner, self, __ATOMIC_RELEASE);
        __atomic_fetch_add(&l->owner_binds, 1, __ATOMIC_RELAXED);
        rc = 0;
    } else if (cur == self) {
        rc = 0;
    } else {
        rc = EBUSY;
    }
    (pthread_mutex_unlock)(m);
    return rc;
}

static inline int se64_brlock_set_owner_default64(void) {
    return se64_brlock_set_owner64(&se64_brlock64);
}

/* Owner contention fallback: drop owner_held (so any waiting contender immediately proceeds), then
 * acquire the real backing mutex (bounded wait until contenders finish). */
static __attribute__((noinline)) int se64_brlock_owner_fallback64(Se64BrLock64 *l) {
    __atomic_store_n(&l->owner_held, 0u, __ATOMIC_RELEASE); /*BRLOCK:FALLBACK_CLEAR*/
    int rc = (pthread_mutex_lock)(l->mutex);
    if (!rc) __atomic_fetch_add(&l->owner_fallbacks, 1, __ATOMIC_RELAXED);
    return rc;
}

/* Slow lock: non-owner contender, initial auto-bind, or brlockoff. */
static __attribute__((noinline)) int se64_brlock_slow_lock64(Se64BrLock64 *l, uintptr_t self) {
    int rc = (pthread_mutex_lock)(l->mutex);
    if (rc) return rc;
    int en = __atomic_load_n(&l->enabled, __ATOMIC_RELAXED);
    if (__builtin_expect(en < 0, 0)) {
        se64_brlock_init_locked64(l);
        en = __atomic_load_n(&l->enabled, __ATOMIC_RELAXED);
    }
    if (!en) return 0; /*BRLOCK:OFF_GUARD*/
    uintptr_t cur = __atomic_load_n(&l->owner, __ATOMIC_RELAXED);
    if (__builtin_expect(cur == 0 && !(l->init_flags & 2u), 0)) {
        pthread_once(&se64_brlock_key_once64, se64_brlock_key_init64);
        if (!pthread_getspecific(se64_brlock_key64))
            (void)pthread_setspecific(se64_brlock_key64, (void *)l);
        __atomic_store_n(&l->owner, self, __ATOMIC_RELEASE);
        __atomic_fetch_add(&l->owner_binds, 1, __ATOMIC_RELAXED);
        return 0; /* First acquire stays on l->mutex (owner_held == 0, slow_want == 0) */
    }
    if (__builtin_expect(cur == self, 0)) return 0;
    /* Non-owner contender: hold l->mutex, publish slow_want (SC), wait for owner_held == 0 (SC). */
    __atomic_fetch_add(&l->slow_acquires, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&l->slow_want, 1u, __ATOMIC_SEQ_CST); /*BRLOCK:CONTENDER_FLAG*/
    if (__atomic_load_n(&l->asym, __ATOMIC_RELAXED)) { /*BRLOCK:ASYM_BARRIER*/
        if (se64_brlock_membarrier64(SE_BRLOCK_MB_EXP64)) {
            fprintf(stderr, "nt64 brlock asym membarrier failed errno=%d - abort (fail closed)\n", errno);
            abort();
        }
        __atomic_fetch_add(&l->asym_barriers, 1, __ATOMIC_RELAXED);
    }
    for (unsigned spin = 0; __atomic_load_n(&l->owner_held, __ATOMIC_SEQ_CST); ++spin) { /*BRLOCK:CONTENDER_WAIT*/
        if (!spin) __atomic_fetch_add(&l->contender_waits, 1, __ATOMIC_RELAXED);
        if (spin < 64u) se64_brlock_cpu_relax64();
        else sched_yield();
    }
    return 0;
}

static __attribute__((noinline)) int se64_brlock_slow_unlock64(Se64BrLock64 *l) {
    if (__atomic_load_n(&l->slow_want, __ATOMIC_RELAXED))
        __atomic_store_n(&l->slow_want, 0u, __ATOMIC_RELEASE);
    return (pthread_mutex_unlock)(l->mutex);
}

/* Hot inline acquire: 0 PLT calls on the uncontended owner path (ARM64 asym: plain str + ldr, 0 store-buffer drain). */
static inline int se64_brlock_lock64(Se64BrLock64 *l) {
    uintptr_t self = se64_brlock_self64();
    if (__builtin_expect(__atomic_load_n(&l->owner, __ATOMIC_RELAXED) == self, 1)) {
        if (__builtin_expect(__atomic_load_n(&l->asym, __ATOMIC_RELAXED) != 0u, 1)) {
            __atomic_store_n(&l->owner_held, 1u, __ATOMIC_RELAXED);
            __atomic_signal_fence(__ATOMIC_SEQ_CST);
#if defined(__aarch64__)
            if (__builtin_expect(__atomic_load_n(&l->slow_want, __ATOMIC_RELAXED) == 0u, 1))
                return 0;
#else
            if (__builtin_expect(__atomic_load_n(&l->slow_want, __ATOMIC_ACQUIRE) == 0u, 1))
                return 0;
#endif
            return se64_brlock_owner_fallback64(l);
        }
        __atomic_store_n(&l->owner_held, 1u, __ATOMIC_SEQ_CST); /*BRLOCK:OWNER_FLAG*/
        if (__builtin_expect(__atomic_load_n(&l->slow_want, __ATOMIC_SEQ_CST) == 0u, 1)) /*BRLOCK:OWNER_CHECK*/
            return 0;
        return se64_brlock_owner_fallback64(l);
    }
    return se64_brlock_slow_lock64(l, self);
}

/* Direct pair for callers that ALREADY know the lock is `se64_brlock64` (e.g. dd_driver64.h):
 * returns 1 when acquired via the owner fast path (so unlock is a single `stlr wzr`), 0 via slow/mutex. */
static inline __attribute__((always_inline)) int se64_brlock_lock_fast_flag64(Se64BrLock64 *l, pthread_mutex_t *m) {
    uintptr_t self = se64_brlock_self64();
    if (__builtin_expect(__atomic_load_n(&l->owner, __ATOMIC_RELAXED) == self, 1)) {
        if (__builtin_expect(__atomic_load_n(&l->asym, __ATOMIC_RELAXED) != 0u, 1)) {
            __atomic_store_n(&l->owner_held, 1u, __ATOMIC_RELAXED);
            __atomic_signal_fence(__ATOMIC_SEQ_CST);
#if defined(__aarch64__)
            if (__builtin_expect(__atomic_load_n(&l->slow_want, __ATOMIC_RELAXED) == 0u, 1))
                return 1;
#else
            if (__builtin_expect(__atomic_load_n(&l->slow_want, __ATOMIC_ACQUIRE) == 0u, 1))
                return 1;
#endif
            (void)se64_brlock_owner_fallback64(l);
            return 0;
        }
        __atomic_store_n(&l->owner_held, 1u, __ATOMIC_SEQ_CST);
        if (__builtin_expect(__atomic_load_n(&l->slow_want, __ATOMIC_SEQ_CST) == 0u, 1))
            return 1;
        (void)se64_brlock_owner_fallback64(l);
        return 0;
    }
    if (__builtin_expect(m == __atomic_load_n(&l->mutex, __ATOMIC_RELAXED) && m, 1))
        (void)se64_brlock_slow_lock64(l, self);
    else
        (void)(pthread_mutex_lock)(m);
    return 0;
}

static inline __attribute__((always_inline)) void se64_brlock_unlock_fast_flag64(Se64BrLock64 *l, pthread_mutex_t *m, int fast) {
    if (__builtin_expect(fast, 1)) {
        __atomic_store_n(&l->owner_held, 0u, __ATOMIC_RELEASE);
        return;
    }
    if (__builtin_expect(m == __atomic_load_n(&l->mutex, __ATOMIC_RELAXED) && m, 1))
        (void)se64_brlock_slow_unlock64(l);
    else
        (void)(pthread_mutex_unlock)(m);
}

/* Hot inline release: 0 PLT calls on the uncontended owner path (ARM64: mrs + ldr/cmp + ldr/cbz + stlr). */
static inline int se64_brlock_unlock64(Se64BrLock64 *l) {
    if (__builtin_expect(__atomic_load_n(&l->owner, __ATOMIC_RELAXED) == se64_brlock_self64() &&
                         __atomic_load_n(&l->owner_held, __ATOMIC_RELAXED), 1)) {
        __atomic_store_n(&l->owner_held, 0u, __ATOMIC_RELEASE); /*BRLOCK:OWNER_RELEASE*/
        return 0;
    }
    return se64_brlock_slow_unlock64(l);
}

static __attribute__((noinline)) int se64_brlock_trylock64(Se64BrLock64 *l) {
    uintptr_t self = se64_brlock_self64();
    if (__atomic_load_n(&l->owner, __ATOMIC_RELAXED) == self) {
        if (__atomic_load_n(&l->owner_held, __ATOMIC_RELAXED)) return EBUSY;
        __atomic_store_n(&l->owner_held, 1u, __ATOMIC_SEQ_CST);
        if (__atomic_load_n(&l->slow_want, __ATOMIC_SEQ_CST) == 0u) return 0;
        __atomic_store_n(&l->owner_held, 0u, __ATOMIC_RELEASE);
        return (pthread_mutex_trylock)(l->mutex);
    }
    int rc = (pthread_mutex_trylock)(l->mutex);
    if (rc) return rc;
    int en = __atomic_load_n(&l->enabled, __ATOMIC_RELAXED);
    if (en < 0) {
        se64_brlock_init_locked64(l);
        en = __atomic_load_n(&l->enabled, __ATOMIC_RELAXED);
    }
    if (!en) return 0;
    if (__atomic_load_n(&l->owner, __ATOMIC_RELAXED) == 0) return 0;
    __atomic_store_n(&l->slow_want, 1u, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&l->asym, __ATOMIC_RELAXED)) {
        if (se64_brlock_membarrier64(SE_BRLOCK_MB_EXP64)) {
            fprintf(stderr, "nt64 brlock asym membarrier failed errno=%d - abort (fail closed)\n", errno);
            abort();
        }
        __atomic_fetch_add(&l->asym_barriers, 1, __ATOMIC_RELAXED);
    }
    if (__atomic_load_n(&l->owner_held, __ATOMIC_SEQ_CST)) {
        __atomic_store_n(&l->slow_want, 0u, __ATOMIC_RELEASE);
        (pthread_mutex_unlock)(l->mutex);
        return EBUSY;
    }
    __atomic_fetch_add(&l->slow_acquires, 1, __ATOMIC_RELAXED);
    return 0;
}

static inline int se64_brlock_pthread_lock64(pthread_mutex_t *m) {
    if (__builtin_expect(m == __atomic_load_n(&se64_brlock64.mutex, __ATOMIC_RELAXED) && m, 1))
        return se64_brlock_lock64(&se64_brlock64);
    return (pthread_mutex_lock)(m);
}

static inline int se64_brlock_pthread_unlock64(pthread_mutex_t *m) {
    if (__builtin_expect(m == __atomic_load_n(&se64_brlock64.mutex, __ATOMIC_RELAXED) && m, 1))
        return se64_brlock_unlock64(&se64_brlock64);
    return (pthread_mutex_unlock)(m);
}

static inline int se64_brlock_pthread_trylock64(pthread_mutex_t *m) {
    if (__builtin_expect(m == __atomic_load_n(&se64_brlock64.mutex, __ATOMIC_RELAXED) && m, 0))
        return se64_brlock_trylock64(&se64_brlock64);
    return (pthread_mutex_trylock)(m);
}

static void se64_brlock_line64(FILE *out) {
    if (!__atomic_load_n(&se64_brlock64.mutex, __ATOMIC_RELAXED)) return;
    int en = __atomic_load_n(&se64_brlock64.enabled, __ATOMIC_RELAXED);
    if (en < 0) return;
    fprintf(out, "nt64 brlock fast=%d slow=%llu fallbacks=%llu waits=%llu binds=%llu unbinds=%llu\n",
            en,
            (unsigned long long)__atomic_load_n(&se64_brlock64.slow_acquires, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_brlock64.owner_fallbacks, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_brlock64.contender_waits, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_brlock64.owner_binds, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_brlock64.owner_unbinds, __ATOMIC_RELAXED));
}

#ifndef SE64_BRLOCK_NO_REDIRECT
#define pthread_mutex_lock(m) se64_brlock_pthread_lock64(m)
#define pthread_mutex_unlock(m) se64_brlock_pthread_unlock64(m)
#define pthread_mutex_trylock(m) se64_brlock_pthread_trylock64(m)
#endif
#endif
