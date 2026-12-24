/* R21 se64-glm-d3dtf1: turn-free D3D11/DXGI guest-bridge route (se64.nt letter 'b', e.g. "2b"/"2bwq20").
 * Included by nt_driver64.h after the parallel-NT turn hook declarations (it uses se64_nt_turn_acquire_fn64 /
 * se64_nt_turn_release_fn64 and the shared call-out nesting TLS). Default OFF = byte-identical behavior.
 *
 * Windows concurrency model restored for the bridge: on Windows the game's render thread issues thousands of
 * immediate-context calls per frame while job threads run; only the provider's OWN state needs mutual
 * exclusion. In parallel NT every non-turn-free call-out takes the process turn, so main's bridge work
 * (docs/SE64-30FPS-CHUNKS.md N3m/N3p: main holds the turn 49 s of 330 s, bridge 25.7 s; N3p '2wq20': bridge
 * 41.9 s of main's 82.6 s) serializes against the JobThreads' lazy quanta and vice versa.
 *
 * What the letter arms (classification: bridge_tf_inventory64.tsv):
 *   (A) bridge-private state  -> one recursive bridge mutex (the driver's existing bridge_lock; the movie
 *       thread's Tier-0 bridge calls already serialize on it exactly as before)
 *   (B) process-global state -> the method KEEPS the process turn: ID3D11DeviceContext::Map (kind 1 slot 14)
 *       and ::Unmap (kind 1 slot 15) reach mapping.check/publish/revoke = child_d3d11_map_* = se_heap_map /
 *       se_heap_remove64 region publication + se_execution_refresh, which is turn-coordinated
 *   (C) guest memory on the guest's behalf (args in, results/thunk tables out) -> identity memory, the same
 *       concurrency as Windows
 *
 * Route protocol (R21 d3dtf2: the hook sits at the top of BOTH dispatchers - initialize() gives the MAIN
 * CPU dispatch(), child_fixture_start() gives guest threads child_diagnostic_dispatch(); the d3dtf1 hook
 * only covered the second, so on the device the route never fired for main's bridge calls):
 *   eligible target at NT call-out nesting >= 1 (d3dtf2: the device's main path reaches bridge thunks at
 *   nesting 2 - the activation was entered through dispatch, the NT entry body f(c) calls out again; a
 *   live import frame below still keeps the turn, the livelock1 law) -> drop the lazily held turn FIRST
 *   with the BLOCKFREE
 *   (se64_nt_turn_release_fn64) protocol when another CPU waits (uncontended it stays lazy, zero cost), run
 *   the bridge dispatch under the bridge mutex WITHOUT the turn, and do NOT re-take it inside the route: the
 *   re-take is lazy, at the next protocol boundary that needs it (the next non-eligible call-out's
 *   se64_nt_callout_enter64 acquire, the direct-import wrapper fix, or se64_nt_try64 after the activation),
 *   exactly the state a mid-activation quantum release produces. A burst of consecutive eligible bridge calls
 *   then runs with ZERO turn traffic: enter skips the acquire (TLS burst flag), the route keeps the thread
 *   turn-free, and the first Map/Unmap/other-import call-out ends the burst by re-taking the turn.
 *   Non-eligible targets re-take the turn before the unchanged dispatcher body runs. Present (kind 8 slot 8)
 *   keeps its pacing law through a turn-free pacer (plain sleep: the thread is already off the turn).
 * R21 d3dtf2 Map/Unmap exact fast cases (still 'b', added to the route): a buffer Unmap whose window only
 *   turns STALE (the buffer Unmap body publishes/revokes nothing) and a buffer Map whose identity window
 *   is ALREADY published unchanged (same resource+bytes, the region in this CPU's snapshot, a window slot
 *   free so the turn-bound reclaim is a no-op) mutate no registry state at all, so the bridge serves them
 *   under bridge_lock alone; a Map whose native slice moved parks the result and completes the exact
 *   turn-bound tail under the re-taken turn. */
#ifndef SE64_NT_BRIDGE_TF64_H
#define SE64_NT_BRIDGE_TF64_H
#include <stdint.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include "nt_diag64.h"         /* R21 ntdiag2: the dtf acquisition tag (opt-in se64.ntdiag) */
#include "d3d11/guest_slots.h"
#include "present_cap64.h"     /* pace120: opt-in absolute-grid SE64_PRESENT_FPS_CAP */
#include "se64_perf_ctl64.h"   /* nt85: live thermal step-down FPS cap from libmain */
#include "brlock64.h"          /* R21 brlock: asymmetric owner-thread Dekker fast lock for bridge_lock */

/* R21 se64-opus-routefast: hot NT -> D3D11 bridge call-out & route wrapper diet.
 * Default ON; opt-out via env SE64_ROUTE_FAST=0 or run-dir file `se64.routefastoff`
 * (next to se64.ctl). Logs one startup line: `nt64 control routefast fast=1|0`. */
static int se64_routefast_state64 = -1;
static int se64_routefast_logged64;
__attribute__((noinline, cold))
static int se64_routefast_probe_off64(void) {
    const char *e = getenv("SE64_ROUTE_FAST");
    if (e && e[0] == '0' && !e[1]) return 1;
    static const char *const names[2] = { "SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT" };
    static const char sw[] = "se64.routefastoff";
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
__attribute__((noinline, cold))
static int se64_routefast_init64(void) {
    int fast = se64_routefast_probe_off64() ? 0 : 1; /*ROUTEFAST:OFF_GUARD*/
    __atomic_store_n(&se64_routefast_state64, fast, __ATOMIC_RELEASE);
    if (!__atomic_exchange_n(&se64_routefast_logged64, 1, __ATOMIC_RELAXED))
        fprintf(stderr, "nt64 control routefast fast=%d\n", fast);
    return fast;
}
static inline __attribute__((always_inline)) int se64_routefast_on64(void) {
    int v = __atomic_load_n(&se64_routefast_state64, __ATOMIC_RELAXED);
    if (__builtin_expect(v < 0, 0)) return se64_routefast_init64();
    return v;
}

_Static_assert(SE_D3D11_GUEST_THUNKS == UINT64_C(0x7005000000), "primary D3D11 bank base");
_Static_assert(SE_D3D11_GUEST_THUNK_BANK_BYTES == UINT64_C(0x1000000), "primary D3D11 bank size");
_Static_assert(SE_D3D11_CONTEXT_MAP == 14 && SE_D3D11_CONTEXT_UNMAP == 15, "Map/Unmap slots");
_Static_assert(SE_D3D11_GUEST_LEGACY_CAPACITY >= 9u, "overflow bank cannot alias kind 1 or 8");

/* Extended single-pass classification:
 *   0 = not a bridge target
 *   1 = D3D11 primary/overflow eligible (A)/(C)
 *   2 = D3D11 Present (kind 8 slot 8)
 *   3 = D3D11 Map/Unmap (kind 1 slots 14/15)
 *   4 = DXGI provider bank (0x7006000000..0x7006004000)
 * Checks the hot 0x7005... D3D11 primary bank first with bitmask arithmetic. */
static inline __attribute__((always_inline)) int se64_bridge_tf_classify_ex64(uint64_t target) {
    if (__builtin_expect((target >> 24) == (SE_D3D11_GUEST_THUNKS >> 24), 1)) {
        if (__builtin_expect((target & 15u) != 0, 0)) return 0;
        uint32_t off = (uint32_t)target & 0xFFFFFFu;
        if (__builtin_expect((off & ~0x10u) == 0x0010E0u, 0)) return 3; /*ROUTEFAST:CLS_MAP_UNMAP*/
        if (__builtin_expect(off == 0x008080u, 0)) return 2;            /*ROUTEFAST:CLS_PRESENT*/
        return 1;
    }
    if (target >= UINT64_C(0x7006000000) && target < UINT64_C(0x7006004000)) return 4;
    if (target >= SE_D3D11_GUEST_OVERFLOW_THUNKS &&
        target - SE_D3D11_GUEST_OVERFLOW_THUNKS < SE_D3D11_GUEST_OVERFLOW_THUNK_BYTES)
        return (target & 15u) == 0 ? 1 : 0;
    if (target >= SE_D3D11_GUEST_OVERFLOW2_THUNKS &&
        target - SE_D3D11_GUEST_OVERFLOW2_THUNKS < SE_D3D11_GUEST_OVERFLOW2_THUNK_BYTES)
        return (target & 15u) == 0 ? 1 : 0;
    return 0;
}

/* classification: 0 = not a bridge target, 1 = eligible (A)/(C), 2 = eligible + Present (blocking, paced),
 * 3 = bridge target but (B): keeps the process turn. Pure function of the target address (no state). */
static inline __attribute__((always_inline)) int se64_bridge_tf_classify64(uint64_t target) {
    int cls = se64_bridge_tf_classify_ex64(target);
    return cls == 4 ? 1 : cls;
}

/* 'b' armed (live-toggle safe: applied from se64_nt_apply_switch64, polled every 5 s). */
static int se64_bridge_tf_enabled64;
#if defined(__aarch64__) && !defined(SE64_NO_LOCAL_EXEC_TLS)
#define SE64_DRV_TLS_LE64 __attribute__((tls_model("local-exec")))
#else
#define SE64_DRV_TLS_LE64
#endif
/* TLS: this thread is inside a turn-free bridge burst (the turn is NOT held here; the pending call-out was
 * not acquired). Set by the tf route after a drop, cleared at the burst boundary (any re-take) and at the
 * end of the NT activation (se64_nt_try64). Weak-shared shape of se64_nt_callout_nest64: driver-local. */
static __thread int se64_bridge_burst64 SE64_DRV_TLS_LE64;

typedef struct {
    uint64_t calls, dxgi, drops, drop_keep, enter_skips, burst_fixes, declines, presents, ns;
    /* R21 d3dtf2 Map/Unmap fast path: map_fast = Map served turn-free (window revived or taken
     * over, registry untouched), map_slow = Map parked + completed under the re-taken turn
     * (slice not published / native failure with a saturated table),
     * unmap_fast = buffer Unmap served turn-free (window only went stale). */
    uint64_t map_fast, map_slow, unmap_fast;
} SeBridgeTfStats64;
static SeBridgeTfStats64 se64_bridge_tf_stats64;
#define SE_BRIDGE_TF_ADD64(f) __atomic_fetch_add(&se64_bridge_tf_stats64.f, 1, __ATOMIC_RELAXED)

/* R21 d3dtf4: per-thread batching of the PER-CALL counters. The device routes ~59k calls/s; four
 * relaxed RMWs on one shared cache line per call (the movie thread's turn-bound Present epilogue
 * updates the same lines) measured 5.2 ns/call against 1.5 ns for a TLS accumulate
 * (bench_d3dtf_route64, component table). The batch is folded into the shared atomics at every
 * burst boundary (drop, burst fix, park re-take, activation end) and at 32 accumulated calls, so
 * anything that reads the counters after an activation end sees the exact totals; the 5 s status
 * line can trail each thread by at most 31 calls (~40 us of ns). */
typedef struct { uint64_t calls, ns, declines, drop_keep, map_fast, map_slow, unmap_fast, enter_skips; } SeBridgeTfBatch64;
static __thread SeBridgeTfBatch64 se64_bridge_tf_batch64 SE64_DRV_TLS_LE64;
static __thread unsigned se64_bridge_tf_burst_len64 SE64_DRV_TLS_LE64; /* consecutive eligible calls served by the route */
static __thread int se64_bridge_tf_wall_set64 SE64_DRV_TLS_LE64;       /* this thread stored the shared wall clock once */
/* R21 se64-opus-hotpath2: SAMPLED per-call timing. The route used to bracket EVERY served call with a
 * clock_gettime pair (~3 % of the main thread on the Odin at ~23k bridge calls/frame). Now only 1 of
 * every SE_BRIDGE_TF_SAMPLE64 calls per thread is timed and its dt is added scaled by that period, so
 * ns stays an unbiased estimate of the summed serve time (exact in expectation; the 5 s line's ns is
 * sum(sampled dt) * 64). Always timed exactly (scale 1): a Present (its dt feeds present_ns and the
 * pacer law), this thread's first call (it stores the shared wall clock), and every call when
 * SE64_BRIDGE_TF_TIMING=1 (opt-in exact timing, the pre-hotpath2 statistic). Returns the scale
 * (0 = do not time this call). */
#define SE_BRIDGE_TF_SAMPLE64 64u
static __thread unsigned se64_bridge_tf_sample64;
static int se64_bridge_tf_exact64 = -1;
__attribute__((noinline, cold))
static int se64_bridge_tf_exact_init64(void) {
    const char *v = getenv("SE64_BRIDGE_TF_TIMING");
    int e = v && v[0] == '1' && !v[1];
    __atomic_store_n(&se64_bridge_tf_exact64, e, __ATOMIC_RELAXED);
    return e;
}
static inline __attribute__((always_inline)) uint64_t se64_bridge_tf_timed64(int force) {
    if (__builtin_expect(force || !se64_bridge_tf_wall_set64, 0)) return 1;
    int e = __atomic_load_n(&se64_bridge_tf_exact64, __ATOMIC_RELAXED);
    if (__builtin_expect(e < 0, 0)) e = se64_bridge_tf_exact_init64();
    if (__builtin_expect(e, 0)) return 1;
    return (++se64_bridge_tf_sample64 & (SE_BRIDGE_TF_SAMPLE64 - 1u)) ? 0 : SE_BRIDGE_TF_SAMPLE64;
}
__attribute__((noinline, cold))
static void se64_bridge_tf_fold64(void) {
    SeBridgeTfBatch64 *b = &se64_bridge_tf_batch64;
    if (b->calls | b->declines | b->drop_keep | b->map_fast | b->map_slow | b->unmap_fast | b->enter_skips) {
        if (b->calls) __atomic_fetch_add(&se64_bridge_tf_stats64.calls, b->calls, __ATOMIC_RELAXED);
        if (b->ns) __atomic_fetch_add(&se64_bridge_tf_stats64.ns, b->ns, __ATOMIC_RELAXED);
        if (b->declines) __atomic_fetch_add(&se64_bridge_tf_stats64.declines, b->declines, __ATOMIC_RELAXED);
        if (b->drop_keep) __atomic_fetch_add(&se64_bridge_tf_stats64.drop_keep, b->drop_keep, __ATOMIC_RELAXED);
        if (b->map_fast) __atomic_fetch_add(&se64_bridge_tf_stats64.map_fast, b->map_fast, __ATOMIC_RELAXED);
        if (b->map_slow) __atomic_fetch_add(&se64_bridge_tf_stats64.map_slow, b->map_slow, __ATOMIC_RELAXED);
        if (b->unmap_fast) __atomic_fetch_add(&se64_bridge_tf_stats64.unmap_fast, b->unmap_fast, __ATOMIC_RELAXED);
        if (b->enter_skips) __atomic_fetch_add(&se64_bridge_tf_stats64.enter_skips, b->enter_skips, __ATOMIC_RELAXED);
        b->calls = b->ns = b->declines = b->drop_keep = b->map_fast = b->map_slow = b->unmap_fast = b->enter_skips = 0;
    }
}

/* R21 se64-opus-turn5: the burst-fix (dtf) census - WHICH target ends a turn-free burst, per thread.
 * The 'l' derived driver (lazyco_driver_patch64.py) stores the key right before every burst-fix site
 * it knows: the dispatcher route head stores the dispatched target, the direct-import wrappers store
 * their thunk. 0 = a re-take site that stores no key (an unpatched driver: every row is k=0). Off
 * (se64.ntdiag absent) = one relaxed load in the fix (the census is inside the ntdiag branch) and the
 * key store is a plain TLS write on the burst-only path. Printed every 60 s by the fixing thread as
 * `ntdtf window_ms= total= lost=` + `ntdtf rank= tid= k= n= [name=dll!fn]` (top 48 by count). */
static __thread uint64_t se64_bridge_dtf_key64;
#define SE64_BRIDGE_DTF_SLOTS64 1024u
static uint64_t se64_bridge_dtf_k64[SE64_BRIDGE_DTF_SLOTS64], se64_bridge_dtf_n64[SE64_BRIDGE_DTF_SLOTS64];
static long se64_bridge_dtf_tid64[SE64_BRIDGE_DTF_SLOTS64];
static uint64_t se64_bridge_dtf_total64, se64_bridge_dtf_lost64, se64_bridge_dtf_last64;
static __thread long se64_bridge_dtf_mytid64;
__attribute__((noinline, cold))
static void se64_bridge_dtf_report64(uint64_t now) {
    static int busy;
    if (__atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE)) return;
    uint64_t win = now - __atomic_load_n(&se64_bridge_dtf_last64, __ATOMIC_RELAXED);
    __atomic_store_n(&se64_bridge_dtf_last64, now, __ATOMIC_RELAXED);
    fprintf(stderr, "ntdtf window_ms=%llu total=%llu lost=%llu\n", (unsigned long long)(win / 1000000u),
            (unsigned long long)__atomic_exchange_n(&se64_bridge_dtf_total64, 0, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_exchange_n(&se64_bridge_dtf_lost64, 0, __ATOMIC_RELAXED));
    static unsigned char taken[SE64_BRIDGE_DTF_SLOTS64];
    memset(taken, 0, sizeof taken);
    for (unsigned rank = 1; rank <= 48; ++rank) {
        unsigned best = SE64_BRIDGE_DTF_SLOTS64; uint64_t bn = 0;
        for (unsigned i = 0; i < SE64_BRIDGE_DTF_SLOTS64; ++i) {
            uint64_t n = __atomic_load_n(&se64_bridge_dtf_n64[i], __ATOMIC_RELAXED);
            if (!taken[i] && n > bn) { bn = n; best = i; }
        }
        if (best == SE64_BRIDGE_DTF_SLOTS64) break;
        taken[best] = 1;
        uint64_t k = __atomic_load_n(&se64_bridge_dtf_k64[best], __ATOMIC_RELAXED);
        const char *dll = "?", *name = se_ntdiag_imp_name64(k, &dll);
        fprintf(stderr, "ntdtf rank=%u tid=%ld k=0x%llx n=%llu", rank, __atomic_load_n(&se64_bridge_dtf_tid64[best], __ATOMIC_RELAXED),
                (unsigned long long)k, (unsigned long long)bn);
        if (strcmp(name, "?")) fprintf(stderr, " name=%s!%s", dll, name);
        fputc('\n', stderr);
    }
    for (unsigned i = 0; i < SE64_BRIDGE_DTF_SLOTS64; ++i) __atomic_store_n(&se64_bridge_dtf_n64[i], 0, __ATOMIC_RELAXED);
    __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
}
/* one keyed burst fix (the caller checked se_ntdiag_on()); the slot is claimed by (tid, key) */
__attribute__((noinline, cold))
static void se64_bridge_dtf_note64(void) {
    uint64_t k = se64_bridge_dtf_key64;
    se64_bridge_dtf_key64 = 0;
    if (!se64_bridge_dtf_mytid64) se64_bridge_dtf_mytid64 = (long)SE64_OS_GETTID();
    long tid = se64_bridge_dtf_mytid64;
    __atomic_fetch_add(&se64_bridge_dtf_total64, 1, __ATOMIC_RELAXED);
    uint64_t id = (k ^ ((uint64_t)tid << 40)) | 1u; /* never 0: 0 marks a free slot */
    uint64_t h = (id * UINT64_C(0x9E3779B97F4A7C15)) >> 54;
    for (unsigned p = 0; p < 64; ++p) {
        unsigned i = (unsigned)((h + p) & (SE64_BRIDGE_DTF_SLOTS64 - 1));
        uint64_t cur = __atomic_load_n(&se64_bridge_dtf_k64[i], __ATOMIC_ACQUIRE);
        long ct = __atomic_load_n(&se64_bridge_dtf_tid64[i], __ATOMIC_ACQUIRE);
        if (!cur && !ct) {
            long z = 0;
            if (__atomic_compare_exchange_n(&se64_bridge_dtf_tid64[i], &z, tid, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                __atomic_store_n(&se64_bridge_dtf_k64[i], k, __ATOMIC_RELEASE);
                cur = k; ct = tid;
            } else { ct = z; cur = __atomic_load_n(&se64_bridge_dtf_k64[i], __ATOMIC_ACQUIRE); }
        }
        if (ct == tid && cur == k) {
            __atomic_fetch_add(&se64_bridge_dtf_n64[i], 1, __ATOMIC_RELAXED);
            goto counted;
        }
    }
    __atomic_fetch_add(&se64_bridge_dtf_lost64, 1, __ATOMIC_RELAXED);
counted:;
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now = (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
    uint64_t last = __atomic_load_n(&se64_bridge_dtf_last64, __ATOMIC_RELAXED);
    if (!last) __atomic_compare_exchange_n(&se64_bridge_dtf_last64, &last, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
    else if (now - last >= UINT64_C(60000000000)) se64_bridge_dtf_report64(now);
}

/* Burst boundary: re-take the turn if this thread is inside a turn-free burst. Returns 0 ok / -1 error
 * (c->error set). Called from (a) the dispatcher hook for every non-eligible target while the flag is set,
 * (b) the head of every non-turn-free direct-import wrapper (se64_nt_import_turn_call64 skipped the enter
 * acquire because the flag was set: the import body must not run turn-free), (c) nothing else. */
__attribute__((noinline, cold))
static int se64_bridge_burst_fix64(SeCpu *c) {
    if (!se64_bridge_burst64) return 0;
    se64_bridge_burst64 = 0;
    se64_bridge_tf_burst_len64 = 0; /* R21 d3dtf4: the next eligible call opens a fresh burst */
    se64_bridge_tf_fold64();
    SE_BRIDGE_TF_ADD64(burst_fixes);
    /* R21 ntdiag2: this acquire ends a turn-free burst - tag it so the hold it opens is
     * attributed to the burst-fix re-take, never to whatever runs next under the turn */
    if (se_ntdiag_on()) { se_ntdiag_tag_dtf64(); se64_bridge_dtf_note64(); } /* turn5: + keyed census */
    else se64_bridge_dtf_key64 = 0;
    if (se64_nt_turn_acquire_fn64 && se64_nt_turn_acquire_fn64(c) < 0) return -1;
    if (se_ntdiag_on()) se_ntdiag_tag_clear64();
    return 0;
}
/* End of an NT activation: the dispatcher takes the turn back afterwards (se64_nt_try64), so a burst must
 * not survive into the Tier-0 body that follows (Tier-0 code runs under the turn). */
static void se64_bridge_burst_end64(void) {
    if (se64_bridge_burst64) {
        se64_bridge_burst64 = 0;
        SE_BRIDGE_TF_ADD64(burst_fixes);
    }
    se64_bridge_tf_burst_len64 = 0; /* R21 d3dtf4: the Tier-0 body that follows breaks the run */
    se64_bridge_tf_fold64();        /* the activation end is a contract observation point */
}

/* R21 d3dtf2: a parked Map (the native slice moved) must complete with the exact turn-bound tail, i.e.
 * UNDER the turn: end the burst and re-take it BEFORE re-entering the bridge mutex (lock order: the turn
 * is never acquired while bridge_lock is held). Returns 0 ok / -1 error (c->error set). */
__attribute__((noinline, cold))
static int se64_bridge_tf_burst_retake64(SeCpu *c) {
    if (se64_bridge_burst64) {
        se64_bridge_burst64 = 0;
        SE_BRIDGE_TF_ADD64(burst_fixes);
    }
    se64_bridge_tf_burst_len64 = 0; /* R21 d3dtf4: the parked completion re-took the turn */
    se64_bridge_tf_fold64();
    if (se64_nt_turn_acquire_fn64 && se64_nt_turn_acquire_fn64(c) < 0) return -1;
    return 0;
}

/* Turn-free Present pacer: the same 60 Hz / min-interval law as the turn-bound pacer in child_d3d11_call,
 * but the wait is a plain sleep - this thread is already off the turn, which is what the turn-bound
 * leave/sleep/enter sequence exists to achieve. Returns 0 ok / -1 misconfigured (the caller stops). */
__attribute__((noinline, cold))
static int se64_bridge_tf_pacer64(uint32_t sync_interval, int vsync_on) {
    static uint64_t next_vsync;
    static uint64_t vsync_period;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    uint64_t t = (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
    if (vsync_on) {
        if (!vsync_period) { /* SE64_PRESENT_HZ, the same opt-in law as the turn-bound pacer (default 60) */
            uint64_t hz = 60;
            const char *rate = getenv("SE64_PRESENT_HZ");
            if (rate && *rate) hz = strtoull(rate, 0, 10);
            vsync_period = hz ? 1000000000u / hz : 16666667u;
        }
        if (sync_interval && (!next_vsync || next_vsync + 3 * vsync_period < t)) next_vsync = t;
        uint64_t until = sync_interval ? (next_vsync += vsync_period) : t;
        if (until > t) {
            struct timespec wait = {(time_t)(until / 1000000000u), (long)(until % 1000000000u)};
#if defined(__APPLE__)
            /* Added (iOS): the call returns the error number itself */
            while (SE64_OS_CLOCK_NANOSLEEP(CLOCK_MONOTONIC, TIMER_ABSTIME, &wait, NULL) == EINTR) {}
#else
            while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &wait, NULL) == -1 && errno == EINTR) {}
#endif
        }
        return 0;
    }
    /* pace120 + nt85: SE64_PRESENT_FPS_CAP (absolute grid, vsync-aligned at 120 Hz for 40/60/120)
     * plus live thermal step-down override from se64-perf-ctl.shm (60 -> 40 -> 30 -> restore). */
    static int present_cap_state = -1; /* -1 unparsed, 0 off, 1 on */
    static uint32_t present_cap_base_fps = 0;
    static Se64PresentCap64 present_cap;
    if (present_cap_state < 0) {
        uint32_t fps;
        if (se64_present_cap_parse64(getenv("SE64_PRESENT_FPS_CAP"), &fps)) return -1;
        present_cap_base_fps = fps;
        present_cap.fps = fps;
        present_cap_state = fps ? 1 : 0;
        if (fps) fprintf(stderr, "se64 present_cap fps=%u grid=absolute slot0_ns=0 interval_ns=%llu (turn-free pacer)\n",
                         fps, (unsigned long long)(1000000000u / fps));
    }
    {
        int has_perf_shm = 0;
        uint32_t live_fps = se64_perf_ctl_read_effective_fps(&has_perf_shm);
        if (has_perf_shm) {
            uint32_t want_fps = live_fps ? live_fps : present_cap_base_fps;
            if (want_fps != present_cap.fps) {
                fprintf(stderr, "se64 present_cap live_update fps=%u->%u (base=%u)\n",
                        present_cap.fps, want_fps, present_cap_base_fps);
                present_cap.fps = want_fps;
                present_cap.base_ns = 0;
                present_cap.k = 0;
                present_cap_state = want_fps ? 1 : 0;
            }
        }
    }
    if (present_cap_state) {
        uint64_t until = se64_present_cap_deadline64(&present_cap, t);
        if (until > t) {
            struct timespec wait = {(time_t)(until / 1000000000u), (long)(until % 1000000000u)};
#if defined(__APPLE__)
            /* Added (iOS): the call returns the error number itself */
            while (SE64_OS_CLOCK_NANOSLEEP(CLOCK_MONOTONIC, TIMER_ABSTIME, &wait, NULL) == EINTR) {}
#else
            while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &wait, NULL) == -1 && errno == EINTR) {}
#endif
        }
        if (present_cap.frames % 600u == 0)
            fprintf(stderr, "se64 present_cap frames=%llu waits=%llu late_kept=%llu resyncs=%llu\n",
                    (unsigned long long)present_cap.frames, (unsigned long long)present_cap.waits,
                    (unsigned long long)present_cap.late_kept, (unsigned long long)present_cap.resyncs);
        return 0;
    }
    static int present_min_ms = -1;
    static uint64_t present_prev_end;
    if (present_min_ms < 0) {
        present_min_ms = 0;
        const char *mi = getenv("SE64_PRESENT_MIN_INTERVAL_MS");
        if (mi && *mi) {
            char *miend;
            unsigned long miv = strtoul(mi, &miend, 10);
            if (miend == mi || *miend || !miv || miv > 100000ul) return -1;
            present_min_ms = (int)miv;
        }
    }
    if (!present_min_ms) {
        present_prev_end = t;
        return 0;
    }
    uint64_t until = present_prev_end + (uint64_t)present_min_ms * 1000000u;
    if (until > t) {
        struct timespec wait = {(time_t)(until / 1000000000u), (long)(until % 1000000000u)};
#if defined(__APPLE__)
        /* Added (iOS): the call returns the error number itself */
        while (SE64_OS_CLOCK_NANOSLEEP(CLOCK_MONOTONIC, TIMER_ABSTIME, &wait, NULL) == EINTR) {}
#else
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &wait, NULL) == -1 && errno == EINTR) {}
#endif
        clock_gettime(CLOCK_MONOTONIC, &now);
        t = (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
    }
    present_prev_end = t;
    return 0;
}

/* Status line for the 5 s control-poll report (device A/B: how much bridge work ran turn-free). */
static void se64_bridge_tf_line64(FILE *out) {
    if (!__atomic_load_n(&se64_bridge_tf_enabled64, __ATOMIC_RELAXED) && !se64_bridge_tf_stats64.calls) return;
    fprintf(out, "nt64 bridge_tf calls=%llu dxgi=%llu presents=%llu drops=%llu drop_keep=%llu enter_skips=%llu "
                 "burst_fixes=%llu declines=%llu map_fast=%llu map_slow=%llu unmap_fast=%llu ns=%llu\n",
            (unsigned long long)__atomic_load_n(&se64_bridge_tf_stats64.calls, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_bridge_tf_stats64.dxgi, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_bridge_tf_stats64.presents, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_bridge_tf_stats64.drops, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_bridge_tf_stats64.drop_keep, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_bridge_tf_stats64.enter_skips, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_bridge_tf_stats64.burst_fixes, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_bridge_tf_stats64.declines, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_bridge_tf_stats64.map_fast, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_bridge_tf_stats64.map_slow, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_bridge_tf_stats64.unmap_fast, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_bridge_tf_stats64.ns, __ATOMIC_RELAXED));
    se64_brlock_line64(out);
#ifdef SE64_REGION_GATES64_H
    se_region_gates_line64(out); /* R21 ptrfast2: writer frequency / ptrasym barriers */
#endif
}
#endif
