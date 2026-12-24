/* R21 se64-opus-syncprof: Lock-free atomic + direct Linux futex fast path for Win32
 * semaphores (SeSemaphore) and events (SeEvent).
 *
 * Motivation (Odin 3 heavy multi-actor simpleperf captures bp-195236/205421/205638/205644 +
 * jobwake O37 telemetry):
 *   - Across all 4 Odin 3 captures, kernel scheduler/futex wake-sleep (0xffffffd11008ec60)
 *     consumes 3.27%-5.10% of the ENTIRE process (4.08%-8.53% of all 6 JobThreads + 0.86%-2.15%
 *     of Main). JobThreads execute ~10,737 WaitForSingleObject(sem, INFINITE)/s (76.6% < 200 us)
 *     plus ~1,800 event waits/s.
 *   - Stock semaphore.h / events.h serialize every Wait/Release/Set/Reset on ONE global mutex
 *     (sems->gate / events->gate) and call pthread_cond_signal in a per-unit loop WHILE HOLDING
 *     sems->gate -> N separate futex(FUTEX_WAKE, 1) syscalls waking N JobThreads straight into
 *     a lock convoy on sems->gate.
 *
 * Protocol (TSan-clean C11 SEQ_CST/ACQ_REL + Linux FUTEX_WAIT_PRIVATE/FUTEX_WAKE_PRIVATE):
 *   - Per-object handle validation: inline slots publish `fast_handle` with RELEASE after init
 *     and clear it to 0 with RELEASE on close (while holding the registry gate). Fast lookup
 *     checks `fast_handle == handle` with ACQUIRE -> 0 global mutex locks on hot Wait/Release/
 *     Set/Reset! Invalid/closed/extra handles fall back cleanly to the gate-serialized path.
 *   - Uncontended fast path (0 locks, 0 syscalls):
 *       * WaitForSingleObject(sem): atomic CAS count > 0 -> count - 1 (ACQ_REL).
 *       * WaitForSingleObject(ev): manual = atomic load signaled (ACQUIRE); auto = CAS 1 -> 0.
 *       * ms == 0 poll: immediate WAIT_TIMEOUT (258).
 *       * ResetEvent: atomic store signaled = 0 (RELEASE).
 *       * ReleaseSemaphore / SetEvent when waiters == 0: 0 futex syscalls!
 *   - Contended slow path (Dekker SEQ_CST zero-lost-wake protocol):
 *       * Waiter:
 *           W1: atomic_fetch_add(&waiters, 1, SEQ_CST)
 *           W2: seq = atomic_load(&fast_seq, ACQUIRE)
 *           W3: re-check count / signaled with SEQ_CST (consume & waiters-- if ready)
 *           W4: FUTEX_WAIT_PRIVATE(&fast_seq, seq, relative_rem_or_NULL)
 *       * Releaser / Signaler:
 *           R1: CAS count += amount (SEQ_CST)  /  store signaled = 1 (SEQ_CST)
 *           R2: w = atomic_load(&waiters, SEQ_CST)
 *           R3: if (w > 0): atomic_fetch_add(&fast_seq, 1, RELEASE);
 *                           ONE single FUTEX_WAKE_PRIVATE(&fast_seq, wake_n) OUTSIDE any lock!
 *     Proof of zero lost wakes: W1/W3 and R1/R2 form a C11 SEQ_CST Dekker pair, so it is
 *     impossible for W3 to observe empty AND R2 to observe waiters == 0. Whenever R2 sees
 *     waiters > 0, R3 bumps fast_seq (RELEASE) before FUTEX_WAKE_PRIVATE: either W2 saw the
 *     new seq (synchronizes-with R3 -> W3 sees the token), W4 returns EAGAIN (seq mismatch),
 *     or FUTEX_WAKE_PRIVATE wakes the thread sleeping in W4.
 *   - All happens-before edges flow through C11 atomics on `count` / `signaled` (100% TSan-clean
 *     even though TSan does not intercept raw SYS_futex).
 *   - Optional bounded lock-free spin (`SE64_SYNC_FAST_SPIN_US=0..500`, default 0) polls read-only
 *     atomic `count`/`signaled` on INFINITE waits before registering as a futex waiter (never
 *     spins on finite timeouts).
 *   - Default ON. Opt-out via env `SE64_SYNC_FAST=0` or run-dir `se64.syncfastoff` (next to
 *     se64.ctl). Logs one startup line: `nt64 control syncfast fast=1|0 spin_us=<n>`. When OFF,
 *     every call runs the exact original pthread_mutex + pthread_cond code path. */
#ifndef SE64_SYNCFAST64_H
#define SE64_SYNCFAST64_H
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(__APPLE__)
#include <sys/syscall.h>
#endif
#include <time.h>
#include <unistd.h>
#if defined(__APPLE__)
/* iOS: no futex; ios_compat64.h waits on the word with os_sync / ulock. */
#include "ios_compat64.h"
#else
#include <linux/futex.h>

#ifndef FUTEX_WAIT_PRIVATE
#define FUTEX_WAIT_PRIVATE 128
#endif
#ifndef FUTEX_WAKE_PRIVATE
#define FUTEX_WAKE_PRIVATE 129
#endif
#endif

enum { SE64_SYNCFAST_SPIN_MAX_US = 500 };

typedef struct {
    uint64_t sem_futex_waits __attribute__((aligned(64)));
    uint64_t sem_futex_wakes;
    uint64_t sem_spin_hits;
    uint64_t ev_futex_waits;
    uint64_t ev_futex_wakes;
    uint64_t ev_spin_hits;
} Se64SyncFastStats64;

__attribute__((weak)) int se64_syncfast_init_state64;  /* 0=uninit, 1=initing, 2=ready */
__attribute__((weak)) int se64_syncfast_on64 = 1;      /* 1=fast ON (default), 0=off */
__attribute__((weak)) unsigned se64_syncfast_spin_us64;
__attribute__((weak)) Se64SyncFastStats64 se64_syncfast_stats64;

static inline void se64_syncfast_relax64(void) {
#if defined(__aarch64__)
    __asm__ __volatile__("yield" ::: "memory");
#elif defined(__x86_64__)
    __asm__ __volatile__("pause" ::: "memory");
#else
    __asm__ __volatile__("" ::: "memory");
#endif
}

static inline uint64_t se64_syncfast_now_ns64(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

static inline int se64_syncfast_probe_off64(void) {
    const char *e = getenv("SE64_SYNC_FAST");
    if (e && e[0] == '0' && !e[1]) return 1;
    static const char *const names[2] = { "SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT" };
    static const char sw[] = "se64.syncfastoff";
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

static inline unsigned se64_syncfast_probe_spin64(void) {
    const char *e = getenv("SE64_SYNC_FAST_SPIN_US");
    if (!e || !*e) return 0;
    char *end = NULL;
    unsigned long v = strtoul(e, &end, 10);
    if (end == e || *end) return 0;
    return v > SE64_SYNCFAST_SPIN_MAX_US ? (unsigned)SE64_SYNCFAST_SPIN_MAX_US : (unsigned)v;
}

static __attribute__((noinline)) void se64_syncfast_init_slow64(void) {
    int expected = 0;
    if (__atomic_compare_exchange_n(&se64_syncfast_init_state64, &expected, 1, 0,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        int fast = se64_syncfast_probe_off64() ? 0 : 1; /*SYNCFAST:OFF_GUARD*/
        unsigned spin = fast ? se64_syncfast_probe_spin64() : 0u;
        __atomic_store_n(&se64_syncfast_on64, fast, __ATOMIC_RELEASE);
        __atomic_store_n(&se64_syncfast_spin_us64, spin, __ATOMIC_RELEASE);
        __atomic_store_n(&se64_syncfast_init_state64, 2, __ATOMIC_RELEASE);
        fprintf(stderr, "nt64 control syncfast fast=%d spin_us=%u\n", fast, spin);
    } else {
        while (__atomic_load_n(&se64_syncfast_init_state64, __ATOMIC_ACQUIRE) != 2)
            se64_syncfast_relax64();
    }
}

static inline int se64_syncfast_enabled64(void) {
    if (__builtin_expect(__atomic_load_n(&se64_syncfast_init_state64, __ATOMIC_ACQUIRE) != 2, 0))
        se64_syncfast_init_slow64();
    return __atomic_load_n(&se64_syncfast_on64, __ATOMIC_RELAXED);
}

static inline unsigned se64_syncfast_spin_us_get64(void) {
    return __atomic_load_n(&se64_syncfast_spin_us64, __ATOMIC_RELAXED);
}

/* Raw Linux futex wrappers: return 0 on wake/EAGAIN/EINTR, ETIMEDOUT on timeout, else errno. */
static inline int se64_futex_wait_private64(uint32_t *uaddr, uint32_t expected, const struct timespec *rel_timeout) {
#if defined(__APPLE__)
    return se_compat_futex_wait(uaddr, expected, rel_timeout);
#else
    long rc = syscall(SYS_futex, uaddr, FUTEX_WAIT_PRIVATE, expected, rel_timeout, NULL, 0);
    if (rc == 0) return 0;
    int err = errno;
    if (err == EAGAIN || err == EINTR) return 0;
    if (err == ETIMEDOUT) return ETIMEDOUT;
    return err ? err : EINVAL;
#endif
}

static inline int se64_futex_wake_private64(uint32_t *uaddr, int count) {
    if (count <= 0) return 0;
#if defined(__APPLE__)
    return se_compat_futex_wake(uaddr, count);
#else
    long rc = syscall(SYS_futex, uaddr, FUTEX_WAKE_PRIVATE, count, NULL, NULL, 0);
    if (rc >= 0) return 0;
    int err = errno;
    return err ? err : EINVAL;
#endif
}

/* Compute relative remaining timespec from absolute CLOCK_MONOTONIC deadline. Returns 1 if expired. */
static inline int se64_syncfast_rem64(const struct timespec *end, struct timespec *rem) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) return -1;
    if (now.tv_sec > end->tv_sec || (now.tv_sec == end->tv_sec && now.tv_nsec >= end->tv_nsec))
        return 1;
    rem->tv_sec = end->tv_sec - now.tv_sec;
    rem->tv_nsec = end->tv_nsec - now.tv_nsec;
    if (rem->tv_nsec < 0) {
        --rem->tv_sec;
        rem->tv_nsec += 1000000000L;
    }
    return 0;
}

static inline void se64_syncfast_line64(FILE *out) {
    if (__atomic_load_n(&se64_syncfast_init_state64, __ATOMIC_ACQUIRE) != 2) return;
    fprintf(out, "nt64 syncfast fast=%d spin_us=%u sem_waits=%llu sem_wakes=%llu sem_spin=%llu "
                 "ev_waits=%llu ev_wakes=%llu ev_spin=%llu\n",
            __atomic_load_n(&se64_syncfast_on64, __ATOMIC_RELAXED),
            __atomic_load_n(&se64_syncfast_spin_us64, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_syncfast_stats64.sem_futex_waits, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_syncfast_stats64.sem_futex_wakes, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_syncfast_stats64.sem_spin_hits, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_syncfast_stats64.ev_futex_waits, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_syncfast_stats64.ev_futex_wakes, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_syncfast_stats64.ev_spin_hits, __ATOMIC_RELAXED));
}

#endif
