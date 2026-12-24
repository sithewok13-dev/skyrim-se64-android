/* R21 se64-opus-jobspin: Adaptive, low-latency NT turn-free Sleep(0) / SwitchToThread backoff.
 *
 * Motivation (Odin 3 bp-*.csv + Linux x86-64 World-Host x86world):
 *   - Legacy SE64_SLEEP0_BACKOFF / SE64_STT_BACKOFF only existed on the Tier-0 / lane-v2 path
 *     (sleep64.h / thread_misc64.h) and were never wired into NT turn-free se64_tf_sleep64.
 *   - In parallel NT mode, main's 61-fps limiter (0x140e46258) is covered by limsleep, while
 *     every JobThread SwitchToThread (BSJobs 0x140cf9167/9990/99ab/9acb/afb070..b379) and
 *     non-limiter Sleep(0) (BSReadWriteLock 0x140d03097/3af4/3b82, etc.) unconditionally called
 *     sched_yield() in a tight loop -> 0.73%-2.12% whole-process CPU (2.02%-5.40% JOB6) on
 *     Odin 3 and 3.38 cores idle spin on 30-Hz capped x86world.
 *
 * Protocol (zero cross-thread contention, zero latency penalty on short bursts):
 *   - Default OFF (max_us == 0): 1 atomic load fast path, 0 clock_gettime, 0 nanosleep,
 *     exact baseline sched_yield() behavior.
 *   - Opt-in via env SE64_JOB_BACKOFF_US=<1..1000> or live run-dir se64.jobwake token
 *     `jobspin=<0..1000>` (0 disables live; removing file restores env default).
 *   - Per-thread TLS streak counter (zero locks, TSan-clean):
 *       * First `fast_yields` (default 8) consecutive yields within a 2 ms window execute
 *         normal sched_yield() (0 sleep, sub-microsecond handoff for active job/lock bursts).
 *       * Sustained spin (> fast_yields consecutive calls within 2 ms) exponentially ramps a
 *         bounded CLOCK_MONOTONIC clock_nanosleep: 25 -> 50 -> 100 -> 200 -> ... -> max_us
 *         (clamped to [1, 1000] us), with the lazily-held NT turn dropped across the sleep.
 *       * Immediate reset (streak = 0) whenever >= 2 ms elapses without spinning OR the thread
 *         executes any real semaphore/event wait/release/set (syncfast64 / events.h / semaphore.h)
 *         or finite Sleep(ms > 0).
 *   - Stays strictly out of runtime.h (AOT identity preserved). */
#ifndef SE64_JOBSPIN64_H
#define SE64_JOBSPIN64_H

#include <errno.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include <limits.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum {
    SE64_JOBSPIN_MAX_CAP_US = 1000,
    SE64_JOBSPIN_FAST_YIELDS_DEFAULT = 8,
    SE64_JOBSPIN_BASE_US = 25
};
#define SE64_JOBSPIN_RESET_WINDOW_NS UINT64_C(2000000)

typedef struct {
    uint64_t last_ns;
    uint32_t streak;
} Se64JobSpinTls64;

typedef struct {
    uint64_t yields __attribute__((aligned(64)));
    uint64_t sleeps;
    uint64_t sleep_us_total;
} Se64JobSpinStats64;

__attribute__((weak)) int se64_jobspin_init_state64;  /* 0 = uninit, 1 = initing, 2 = ready */
__attribute__((weak)) unsigned se64_jobspin_max_us64; /* 0 = OFF (default), 1..1000 = ON */
__attribute__((weak)) unsigned se64_jobspin_fast_yields64 = SE64_JOBSPIN_FAST_YIELDS_DEFAULT;
__attribute__((weak)) Se64JobSpinStats64 se64_jobspin_stats64;
__attribute__((weak)) _Thread_local Se64JobSpinTls64 se64_jobspin_tls64;

static inline void se64_jobspin_relax64(void) {
#if defined(__aarch64__)
    __asm__ __volatile__("yield" ::: "memory");
#elif defined(__x86_64__)
    __asm__ __volatile__("pause" ::: "memory");
#else
    __asm__ __volatile__("" ::: "memory");
#endif
}

static inline uint64_t se64_jobspin_now_ns64(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

static inline unsigned se64_jobspin_env_default64(void) {
    const char *e = getenv("SE64_JOB_BACKOFF_US");
    if (!e || !*e) return 0u;
    unsigned long v = 0;
    for (const char *p = e; *p; ++p) {
        if (*p < '0' || *p > '9') return 0u;
        if (v <= SE64_JOBSPIN_MAX_CAP_US) v = v * 10u + (unsigned long)(*p - '0');
    }
    if (v > SE64_JOBSPIN_MAX_CAP_US) v = SE64_JOBSPIN_MAX_CAP_US; /*JOBSPIN:ENV_CAP*/
    return (unsigned)v;
}

static inline int se64_jobspin_parse_token64(const char *s, unsigned *out_us) {
    int found = 0;
    unsigned val = 0;
    while (s && *s) {
        while (*s == ' ' || *s == ',' || *s == '\n' || *s == '\t' || *s == '\r') ++s;
        if (!*s) break;
        const char *b = s;
        while (*s && *s != ' ' && *s != ',' && *s != '\n' && *s != '\t' && *s != '\r') ++s;
        size_t len = (size_t)(s - b);
        if (len > 8 && !strncmp(b, "jobspin=", 8)) {
            const char *p = b + 8;
            unsigned long v = 0;
            int ok = 1;
            while (p < s) {
                if (*p < '0' || *p > '9') { ok = 0; break; }
                if (v <= SE64_JOBSPIN_MAX_CAP_US) v = v * 10u + (unsigned long)(*p - '0');
                ++p;
            }
            if (ok) {
                val = v > SE64_JOBSPIN_MAX_CAP_US ? (unsigned)SE64_JOBSPIN_MAX_CAP_US : (unsigned)v; /*JOBSPIN:TOK_CAP*/
                found = 1;
            }
        }
    }
    if (found && out_us) *out_us = val;
    return found;
}

static __attribute__((noinline)) void se64_jobspin_init_slow64(void) {
    int expected = 0;
    if (__atomic_compare_exchange_n(&se64_jobspin_init_state64, &expected, 1, 0,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        unsigned def = se64_jobspin_env_default64(); /*JOBSPIN:OFF_DEFAULT*/
        unsigned fy = __atomic_load_n(&se64_jobspin_fast_yields64, __ATOMIC_RELAXED);
        __atomic_store_n(&se64_jobspin_max_us64, def, __ATOMIC_RELEASE);
        __atomic_store_n(&se64_jobspin_init_state64, 2, __ATOMIC_RELEASE);
        fprintf(stderr, "nt64 control jobspin max_us=%u fast_yields=%u\n", def, fy);
    } else {
        while (__atomic_load_n(&se64_jobspin_init_state64, __ATOMIC_ACQUIRE) != 2)
            se64_jobspin_relax64();
    }
}

static inline unsigned se64_jobspin_get_max_us64(void) {
    if (__builtin_expect(__atomic_load_n(&se64_jobspin_init_state64, __ATOMIC_ACQUIRE) != 2, 0))
        se64_jobspin_init_slow64();
    return __atomic_load_n(&se64_jobspin_max_us64, __ATOMIC_RELAXED);
}

static inline void se64_jobspin_apply_text64(const char *text) {
    unsigned val = 0;
    if (!se64_jobspin_parse_token64(text, &val)) val = se64_jobspin_env_default64();
    if (val > SE64_JOBSPIN_MAX_CAP_US) val = SE64_JOBSPIN_MAX_CAP_US;
    int expected = 0;
    if (__atomic_compare_exchange_n(&se64_jobspin_init_state64, &expected, 1, 0,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&se64_jobspin_max_us64, val, __ATOMIC_RELEASE);
        __atomic_store_n(&se64_jobspin_init_state64, 2, __ATOMIC_RELEASE);
        fprintf(stderr, "nt64 control jobspin max_us=%u fast_yields=%u\n",
                val, __atomic_load_n(&se64_jobspin_fast_yields64, __ATOMIC_RELAXED));
        return;
    }
    while (__atomic_load_n(&se64_jobspin_init_state64, __ATOMIC_ACQUIRE) != 2)
        se64_jobspin_relax64();
    unsigned old = __atomic_exchange_n(&se64_jobspin_max_us64, val, __ATOMIC_RELEASE);
    if (old != val) {
        fprintf(stderr, "nt64 control jobspin max_us=%u fast_yields=%u\n",
                val, __atomic_load_n(&se64_jobspin_fast_yields64, __ATOMIC_RELAXED));
    }
}

/* Immediate per-thread streak reset (called on real semaphore/event wait/release/set and Sleep(ms>0)).
 * Predicted-not-taken when streak == 0: 0 writes, 0 atomics, 0 contention. */
static inline void se64_jobspin_reset_tls64(void) {
    if (__builtin_expect(se64_jobspin_tls64.streak != 0u, 0)) { /*JOBSPIN:SYNC_RESET*/
        se64_jobspin_tls64.streak = 0u;
        se64_jobspin_tls64.last_ns = 0u;
    }
}

/* Pure step function: returns sleep duration in microseconds (0 = perform normal fast sched_yield). */
static inline unsigned se64_jobspin_step64(Se64JobSpinTls64 *tls, uint64_t now_ns,
                                           unsigned max_us, unsigned fast_yields) {
    if (!max_us) return 0u; /*JOBSPIN:OFF_GUARD*/
    if (max_us > SE64_JOBSPIN_MAX_CAP_US) max_us = SE64_JOBSPIN_MAX_CAP_US;
    if (tls->last_ns && now_ns >= tls->last_ns &&
        (now_ns - tls->last_ns) < SE64_JOBSPIN_RESET_WINDOW_NS) { /*JOBSPIN:WINDOW_RESET*/
        if (tls->streak < UINT32_MAX) ++tls->streak;
    } else {
        tls->streak = 1u;
    }
    tls->last_ns = now_ns;
    if (tls->streak <= fast_yields) { /*JOBSPIN:FAST_YIELDS*/
        return 0u;
    }
    unsigned over = tls->streak - fast_yields - 1u;
    if (over > 6u) over = 6u; /* 25, 50, 100, 200, 400, 800, 1600 -> clamped to max_us */
    unsigned us = (unsigned)SE64_JOBSPIN_BASE_US << over;
    if (us > max_us) us = max_us; /*JOBSPIN:SLEEP_CAP*/
    return us;
}

/* Hot-path entry for se64_tf_sleep64 (Sleep(0) non-limiter & SwitchToThread).
 * Returns 0 -> caller runs baseline sched_yield(); >0 -> caller drops lazy turn and calls se64_jobspin_sleep_us64. */
static inline unsigned se64_jobspin_nap_us64(void) {
    unsigned max_us = se64_jobspin_get_max_us64();
    if (__builtin_expect(max_us == 0u, 1)) return 0u; /*JOBSPIN:FAST_OFF*/
    unsigned fy = __atomic_load_n(&se64_jobspin_fast_yields64, __ATOMIC_RELAXED);
    uint64_t now = se64_jobspin_now_ns64();
    unsigned us = se64_jobspin_step64(&se64_jobspin_tls64, now, max_us, fy);
    if (us == 0u) __atomic_fetch_add(&se64_jobspin_stats64.yields, 1u, __ATOMIC_RELAXED);
    return us;
}

/* Bounded CLOCK_MONOTONIC sleep with EINTR retry; rebases last_ns after sleep so sleep time
 * is never mistaken for guest work between two spins. Returns 0 on success, -1 on error. */
static inline int se64_jobspin_sleep_us64(unsigned us) {
    if (!us) return 0;
    if (us > SE64_JOBSPIN_MAX_CAP_US) us = SE64_JOBSPIN_MAX_CAP_US; /*JOBSPIN:SLEEP_HARD_CAP*/
    struct timespec req = { 0, (long)us * 1000L };
    struct timespec rem = { 0, 0 };
    int rc;
    while ((rc = SE64_OS_CLOCK_NANOSLEEP(CLOCK_MONOTONIC, 0, &req, &rem)) == EINTR) {
        req = rem;
    }
    if (rc != 0) return -1;
    se64_jobspin_tls64.last_ns = se64_jobspin_now_ns64();
    __atomic_fetch_add(&se64_jobspin_stats64.sleeps, 1u, __ATOMIC_RELAXED);
    __atomic_fetch_add(&se64_jobspin_stats64.sleep_us_total, (uint64_t)us, __ATOMIC_RELAXED);
    return 0;
}

static inline void se64_jobspin_stats_line64(FILE *out) {
    if (__atomic_load_n(&se64_jobspin_init_state64, __ATOMIC_ACQUIRE) != 2) return;
    unsigned max_us = __atomic_load_n(&se64_jobspin_max_us64, __ATOMIC_RELAXED);
    uint64_t yields = __atomic_load_n(&se64_jobspin_stats64.yields, __ATOMIC_RELAXED);
    uint64_t sleeps = __atomic_load_n(&se64_jobspin_stats64.sleeps, __ATOMIC_RELAXED);
    uint64_t sleep_us = __atomic_load_n(&se64_jobspin_stats64.sleep_us_total, __ATOMIC_RELAXED);
    if (!max_us && !yields && !sleeps) return;
    fprintf(out, "nt64 jobspin max_us=%u fast_yields=%u yields=%llu sleeps=%llu sleep_us_total=%llu\n",
            max_us, __atomic_load_n(&se64_jobspin_fast_yields64, __ATOMIC_RELAXED),
            (unsigned long long)yields, (unsigned long long)sleeps, (unsigned long long)sleep_us);
}

#endif
