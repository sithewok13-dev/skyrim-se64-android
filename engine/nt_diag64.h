/* SE64 parallel-NT turn diagnostic, generation 2 (R21 se64-glm-ntdiag2; docs/SE64-30FPS-CHUNKS.md
 * 02:58 N3r): hold time by ACQUIRING reason, not by last stamp.
 *
 * THE LAW (the device artefact this replaces): every held-time interval belongs to exactly one
 * event - the one that ACQUIRED (or re-took) the process turn - and keeps it until the turn is
 * released. Nothing that happens while the turn is already held may move time between buckets:
 *   - a TURN-FREE import call (SE_IMP_TURNFREE64 rows, tf variants, d3dtf '2b' bursts) never
 *     re-labels (N3r: TlsGetValue/GetCurrentThreadId/SRW rows led the imp tops at 25-28 s each
 *     although all are turn-free - stamps of turn-free calls re-labelled lazily held segments);
 *   - the FIRST DISPATCH of a dispatcher-top hold never stamps either (the other half of the
 *     artefact: a whole Tier-0 body's hold rode on whichever import the body dispatched first).
 * The generation-1 model (pending segment + stamps, ntdiag1/par5/par6) is dead; a mutant that
 * restores it must fail the contract (check_ntdiag64.c M-mutants).
 *
 * ACQUISITION REASONS (each gets exactly its own hold time, per thread):
 *   imp        Tier-2 import key: a turn-bound DIRECT import call-out (se64_nt_import_turn_call64
 *              -> the generated --ntdiag-stamp wrapper names its own acquisition at entry)
 *   se:bridge  se_call/tail call-out whose target is a D3D11/DXGI bridge thunk
 *   se:imp      "          switch-routed import thunk (reached through the dispatch chain)
 *   se:tier0    "          a Tier-0 body (guest-image target)
 *   se:nt       "          an NT entry reached through dispatch (NT-via-dispatch)
 *   se:prov     "          another provider bank (audio etc.)
 *   tail       a tail-dispatch call-out (nt_tail_dispatch64: prediction shape at the enter hook -
 *              guest_rsp_after == rsp+8 and guest_return == [rsp], both true by construction)
 *   quant      the dispatcher's re-take after an NT activation that dropped the turn at a
 *              back-edge quantum (se64_nt_try64's post-activation acquire; the hook only fires
 *              when a drop really happened - a held turn acquires nothing)
 *   tfu        a turn-free-block re-take (se64_nt_tf_unblock64: the wait ended and the import's
 *              own era resumes; key = the tf wrapper's thunk, recorded at wrapper entry)
 *   dtf        the re-take that ends a turn-free d3dtf bridge burst (se64_bridge_burst_fix64)
 *   disp       dispatcher top: every acquire without a more specific owner (the dispatch
 *              wrapper, serial scheduler work) - the scheduler's own hold, never re-labelled
 *   co:?       defensive: a call-out acquisition that closed before its first transfer
 *
 * A call-out acquisition opens as co (kind pending) and is classified by its OWN first transfer
 * (the try64 dispatch hook or the direct-import wrapper entry) - the transfer IS the acquisition
 * event, so this is classification of the acquisition, not a re-label. An untagged re-acquire
 * while the acquiring frame is still on the stack (era.live, nest >= era.nest0 - the serial
 * leave/enter of a blocking import body below the acquisition) CONTINUES the era: the re-take
 * is the era's own, not a new owner.
 *
 * Output (stderr, window deltas, printed by the releasing thread itself):
 *   ntdiag_sum tid=<tid> win_ms=<w> held_ms=<h> acq=<n> acq_per_s=<r> mean_hold_us=<m> top8=<kind>:<ms>,...
 *     every 30 s - ONE line per thread: who holds the turn, why, how long per take (top 8 kinds)
 *   ntdiag_top tid=<tid> <rank>/16 kind=<kind> k=0x<key> n=<segments> ms=<window ms> [name=..]
 *     every 60 s - the top keyed acquisitions (thunks name-resolve via nt_diag_names64.h)
 *
 * Switch: run-dir file `se64.ntdiag` next to SE64_LIVECTL_FILE, first char '1'/'0', read at NT
 * arming and polled every 5 s. Default off. ZERO COST WHEN OFF: one relaxed load per hook.
 * When on, CLOCK_MONOTONIC is read at acquire/release boundaries only.
 *
 * Weak-symbol law (runtime.h / nt_turnfree_block64.h): one instance per link unit; the driver,
 * the generated import fragment and the harnesses share the flag, the rows and the TLS state.
 * Rows keyed by host tid (one row per guest thread), written only by the owning thread. */
#ifndef SE64_NT_DIAG64_H
#define SE64_NT_DIAG64_H
#include <stdio.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <stdint.h>
#include <sys/syscall.h>
#include "nt_turnfree_block64.h" /* se64_nt_active64 / se64_nt_callout_nest64 (weak TLS) */
#if defined(__has_include)
#if __has_include("nt_diag_names64.h")
#include "nt_diag_names64.h" /* build-time import names (recipe step: ntdiag_names64.py) */
#define SE64_NTDIAG_NAMES64 1
#endif
#endif

struct SeExecutionTurn; /* execution.h owns the layout (unused here: the acquire hook needs no
                          * turn fields - the continuation law is frame-extent based) */

#define SE64_NTDIAG_ROWS64 64u
#define SE64_NTDIAG_TOP64 16u
#define SE64_NTDIAG_SUM_TOP64 8u
enum { SE_NTDA_CO_WAIT = 0, /* internal: call-out acquisition awaiting its first transfer */
       SE_NTDA_IMP = 1, SE_NTDA_SE_BRIDGE = 2, SE_NTDA_SE_IMP = 3, SE_NTDA_SE_TIER0 = 4,
       SE_NTDA_SE_NT = 5, SE_NTDA_SE_PROV = 6, SE_NTDA_TAIL = 7, SE_NTDA_QUANT = 8,
       SE_NTDA_TFU = 9, SE_NTDA_DTF = 10, SE_NTDA_DISP = 11, SE_NTDA_COUNK = 12,
       SE64_NTDA_KINDS = 13 };
/* generation-1 categories (tier0/imp/bridge/ntlazy/other/audio) are gone: they were the
 * last-stamp model. The audiotf1 audio brackets (se_ntdiag_audio_in64/_out64) stay as
 * linkable no-ops: a native-code bracket is not an acquisition event, so under the law it
 * may not re-label either; the mixer thread's holds now attribute to their real acquirers
 * (seam borrows, tf unblocks, dispatcher top). */

typedef struct { int kind; uint64_t key, ns, n; } SeNtDiagTop64;
typedef struct {
    long tid;
    uint64_t kind_ns[SE64_NTDA_KINDS], kind_n[SE64_NTDA_KINDS]; /* window deltas */
    SeNtDiagTop64 top[SE64_NTDIAG_TOP64];                       /* keyed acquisitions by time */
    uint64_t acq, held_ns;      /* window turn acquisitions / attributed held time */
    uint64_t last_line, last_top;
} SeNtDiagRow64;

/* shared, one instance per process (weak law above) */
__attribute__((weak)) SeNtDiagRow64 se_ntdiag_rows64[SE64_NTDIAG_ROWS64];
__attribute__((weak)) int se_ntdiag_on64;
__attribute__((weak)) unsigned se_ntdiag_epoch64; /* bumped on every switch flip: in-flight
                                                   * segments of the old mode are dropped */
/* exact "switch-routed import thunk" test, bound by the driver at NT arming (nt_driver64.h ->
 * se64_import_lookup64, nt_import_table64.h). NULL (unbound) falls back to the numeric band. */
__attribute__((weak)) int (*se_ntdiag_imp_probe64)(uint64_t thunk);

typedef struct {
    int open, kind, tail;      /* kind = SE_NTDA_*; CO_WAIT while awaiting the first transfer */
    unsigned epoch;
    uint64_t key, site, t0;    /* key = thunk/target; site = the call-out's guest call site */
} SeNtDiagSeg64;
typedef struct {              /* the LAST era; it outlives its close for the continuation law */
    int kind, tail, live;     /* live = the acquiring frame is still on this thread's stack */
    uint64_t key, site;
    unsigned nest0, epoch;     /* call-out nesting when the era opened; switch epoch it belongs to */
} SeNtDiagEra64;
/* the acquisition tag: set by the site that knows WHY the next se_execution_enter happens,
 * right before it calls the acquire, and always cleared right after (the hook consumed it
 * iff the acquire really happened - a held turn acquires nothing and must not inherit it). */
enum { SE_NTDA_PEND_NONE64 = 0, SE_NTDA_PEND_CO64, SE_NTDA_PEND_QUANT64, SE_NTDA_PEND_DTF64 };
__attribute__((weak)) _Thread_local SeNtDiagSeg64 se_ntdiag_seg64;
__attribute__((weak)) _Thread_local SeNtDiagEra64 se_ntdiag_era64;
__attribute__((weak)) _Thread_local struct { int kind, tail; uint64_t site; } se_ntdiag_pend64;
__attribute__((weak)) _Thread_local SeNtDiagRow64 *se_ntdiag_mine64;
__attribute__((weak)) _Thread_local uint64_t se_ntdiag_imp_thunk64; /* the tfu key: the last
    wrapper entry seen on this thread (turn-free calls record it too - recording is not
    attributing; only the tf unblock acquire reads it) */
__attribute__((weak)) _Thread_local int se_ntdiag_audio64; /* kept linkable (provider sets it);
                                                              the audio brackets are no-ops now */

static inline int se_ntdiag_on(void) {
    return __builtin_expect(__atomic_load_n(&se_ntdiag_on64, __ATOMIC_RELAXED), 0);
}
static inline uint64_t se_ntdiag_now(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}
/* Row of the calling host thread (claimed once, then cached in TLS; a fork child inherits the
 * TLS pointer but the rows survive, so only the cache is dropped like se_turn_row_after_fork). */
static inline SeNtDiagRow64 *se_ntdiag_row(void) {
    long tid = (long)SE64_OS_GETTID();
    for (unsigned i = 0; i < SE64_NTDIAG_ROWS64; ++i) {
        SeNtDiagRow64 *r = &se_ntdiag_rows64[i];
        long empty = 0;
        if (r->tid == tid) return r;
        if (__atomic_compare_exchange_n(&r->tid, &empty, tid, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return r;
    }
    return NULL; /* > 64 holding threads: this thread simply is not attributed */
}

static inline const char *se_ntdiag_imp_name64(uint64_t thunk, const char **dll) {
    *dll = "?";
#ifdef SE64_NTDIAG_NAMES64
    { unsigned lo = 0, hi = se_ntdiag_names_count64;
      while (lo < hi) { unsigned mid = (lo + hi) / 2;
        if (se_ntdiag_names64[mid].thunk == (uint64_t)thunk) { *dll = se_ntdiag_names64[mid].dll; return se_ntdiag_names64[mid].name; }
        if (se_ntdiag_names64[mid].thunk < (uint64_t)thunk) lo = mid + 1; else hi = mid; } }
#endif
    (void)thunk;
    return "?";
}
static inline const char *se_ntdiag_kind_name64(int kind) {
    static const char *const names[SE64_NTDA_KINDS] = { "co?", "imp", "se:bridge", "se:imp",
        "se:tier0", "se:nt", "se:prov", "tail", "quant", "tfu", "dtf", "disp", "co:?" };
    return kind >= 0 && kind < SE64_NTDA_KINDS ? names[kind] : "?";
}

/* close the open segment: attribute [t0, now) to its ACQUISITION reason */
static inline void se_ntdiag_close64(uint64_t now) {
    SeNtDiagSeg64 *s = &se_ntdiag_seg64;
    if (!s->open) return;
    s->open = 0;
    if (!se_ntdiag_on() || s->epoch != __atomic_load_n(&se_ntdiag_epoch64, __ATOMIC_RELAXED)) return;
    SeNtDiagRow64 *r = se_ntdiag_mine64;
    if (!r) return;
    int kind = s->kind == SE_NTDA_CO_WAIT ? SE_NTDA_COUNK : s->kind; /* never classified:
                                                                     * the call site names it */
    uint64_t key = kind == SE_NTDA_COUNK ? s->site : s->key;
    uint64_t ns = now > s->t0 ? now - s->t0 : 0;
    r->kind_ns[kind] += ns;
    r->kind_n[kind] += 1;
    r->held_ns += ns;
    if (!key) return;                       /* disp/quant/dtf: aggregate kinds, no keyed row */
    unsigned slot = SE64_NTDIAG_TOP64;      /* top-16 keyed acquisitions by accumulated time */
    for (unsigned i = 0; i < SE64_NTDIAG_TOP64; ++i)
        if (r->top[i].key == key && r->top[i].kind == kind && r->top[i].n) { slot = i; break; }
    if (slot == SE64_NTDIAG_TOP64) {
        /* fill an empty slot; else evict the smallest entry - but a full table where the
         * newcomer loses to everyone keeps its rows (writing top[16] would clobber acq) */
        unsigned smallest = SE64_NTDIAG_TOP64;
        for (unsigned i = 0; i < SE64_NTDIAG_TOP64; ++i) {
            if (!r->top[i].n) { smallest = i; break; }               /* first empty wins */
            if (smallest == SE64_NTDIAG_TOP64 || r->top[i].ns < r->top[smallest].ns) smallest = i;
        }
        if (smallest == SE64_NTDIAG_TOP64 || (r->top[smallest].n && r->top[smallest].ns >= ns)) return;
        slot = smallest;
        r->top[slot].key = key; r->top[slot].kind = kind; r->top[slot].ns = 0; r->top[slot].n = 0;
    }
    r->top[slot].ns += ns;
    r->top[slot].n += 1;
}
/* open [now, release) for the era's reason (the acquire hook is the only caller) */
static inline void se_ntdiag_open64(int kind, uint64_t key, uint64_t site, int tail, uint64_t now) {
    SeNtDiagSeg64 *s = &se_ntdiag_seg64;
    if (!se_ntdiag_mine64) se_ntdiag_mine64 = se_ntdiag_row();
    if (!se_ntdiag_mine64) { s->open = 0; return; }
    s->open = 1; s->kind = kind; s->key = key; s->site = site; s->tail = tail; s->t0 = now;
    s->epoch = __atomic_load_n(&se_ntdiag_epoch64, __ATOMIC_RELAXED);
}
/* classification of an AWAITING call-out acquisition by its own first transfer. Every other
 * kind is a closed attribution: the return is a no-op - the whole generation-1 stamp surface
 * (nested dispatches, turn-free wrapper entries, dispatcher-top first dispatches) dies here. */
static inline void se_ntdiag_finalize64(int class, uint64_t key) {
    SeNtDiagSeg64 *s = &se_ntdiag_seg64;
    if (!se_ntdiag_on() || !s->open || s->kind != SE_NTDA_CO_WAIT) return;
    s->kind = s->tail ? SE_NTDA_TAIL : class;
    s->key = key;
    if (se_ntdiag_era64.kind == SE_NTDA_CO_WAIT) { se_ntdiag_era64.kind = s->kind; se_ntdiag_era64.key = key; }
}
/* R21 par5 stamp site, generation 2 (nt_import_fns64.py --ntdiag-stamp): the generated wrapper
 * entry records its thunk (the tfu key) and classifies ONLY the call-out acquisition that is
 * still awaiting - i.e. the turn-bound DIRECT import's OWN acquire (se64_nt_import_turn_call64
 * -> call-out enter -> acquire -> wrapper entry). A TURN-FREE call can never match: it holds
 * nothing (segment closed) or runs inside a live era (kind != CO_WAIT), so it merely refreshes
 * the tfu key. That is the whole N3r fix. */
static inline void se_ntdiag_stamp_imp64(uint64_t thunk) {
    if (!se_ntdiag_on()) return;
    se_ntdiag_imp_thunk64 = thunk;
    se_ntdiag_finalize64(SE_NTDA_IMP, thunk);
}

/* the acquisition tags (see se_ntdiag_pend64 above) */
static inline void se_ntdiag_tag_callout64(uint64_t site, int tail) {
    se_ntdiag_pend64.kind = SE_NTDA_PEND_CO64; se_ntdiag_pend64.site = site; se_ntdiag_pend64.tail = tail ? 1 : 0;
}
static inline void se_ntdiag_tag_quant64(void) { se_ntdiag_pend64.kind = SE_NTDA_PEND_QUANT64; }
static inline void se_ntdiag_tag_dtf64(void) { se_ntdiag_pend64.kind = SE_NTDA_PEND_DTF64; }
static inline void se_ntdiag_tag_clear64(void) { se_ntdiag_pend64.kind = SE_NTDA_PEND_NONE64; }

static inline void se_ntdiag_print64(SeNtDiagRow64 *r, uint64_t now) {
    if (!r->last_line) r->last_line = now;
    else if (now - r->last_line >= UINT64_C(30000000000)) {
        uint64_t win = now - r->last_line;
        r->last_line = now;
        /* top-8 kinds by window time (selection into an index list; kinds are few) */
        unsigned ord[SE64_NTDA_KINDS], nk = 0;
        for (unsigned k = 0; k < SE64_NTDA_KINDS; ++k) ord[k] = k;
        for (unsigned a = 0; a < SE64_NTDA_KINDS; ++a)            /* selection sort by ns desc */
            for (unsigned b = a + 1; b < SE64_NTDA_KINDS; ++b)
                if (r->kind_ns[ord[b]] > r->kind_ns[ord[a]]) { unsigned t = ord[a]; ord[a] = ord[b]; ord[b] = t; }
        while (nk < SE64_NTDA_KINDS && r->kind_ns[ord[nk]]) ++nk;
        if (nk > SE64_NTDIAG_SUM_TOP64) nk = SE64_NTDIAG_SUM_TOP64;
        uint64_t rate_c = win ? (uint64_t)((__uint128_t)r->acq * 100000u / win) : 0; /* centi/s */
        uint64_t mean_us = r->acq ? r->held_ns / r->acq / 1000u : 0;
        fprintf(stderr, "ntdiag_sum tid=%ld win_ms=%llu held_ms=%llu acq=%llu acq_per_s=%llu.%02llu "
                        "mean_hold_us=%llu top8=", r->tid, (unsigned long long)(win / 1000000u),
                (unsigned long long)(r->held_ns / 1000000u), (unsigned long long)r->acq,
                (unsigned long long)(rate_c / 100u), (unsigned long long)(rate_c % 100u),
                (unsigned long long)mean_us);
        for (unsigned i = 0; i < nk; ++i)
            fprintf(stderr, "%s%s:%llu", i ? "," : "", se_ntdiag_kind_name64((int)ord[i]),
                    (unsigned long long)(r->kind_ns[ord[i]] / 1000000u));
        fprintf(stderr, "\n");
        memset(r->kind_ns, 0, sizeof r->kind_ns);
        memset(r->kind_n, 0, sizeof r->kind_n);
        r->acq = 0; r->held_ns = 0;
    }
    if (!r->last_top) r->last_top = now;
    else if (now - r->last_top >= UINT64_C(60000000000)) {
        r->last_top = now;
        SeNtDiagTop64 local[SE64_NTDIAG_TOP64];
        memcpy(local, r->top, sizeof local);
        for (unsigned rank = 0; rank < SE64_NTDIAG_TOP64; ++rank) { /* selection sort by time */
            unsigned best = SE64_NTDIAG_TOP64;
            for (unsigned i = rank; i < SE64_NTDIAG_TOP64; ++i)
                if (local[i].n && (best == SE64_NTDIAG_TOP64 || local[i].ns > local[best].ns)) best = i;
            if (best == SE64_NTDIAG_TOP64) break;
            SeNtDiagTop64 t = local[rank]; local[rank] = local[best]; local[best] = t;
            const char *dll = "?";
            const char *name = se_ntdiag_imp_name64(local[rank].key, &dll);
            fprintf(stderr, "ntdiag_top tid=%ld %u/%u kind=%s k=0x%llx n=%llu ms=%llu", r->tid,
                    rank + 1, SE64_NTDIAG_TOP64, se_ntdiag_kind_name64(local[rank].kind),
                    (unsigned long long)local[rank].key, (unsigned long long)local[rank].n,
                    (unsigned long long)(local[rank].ns / 1000000u));
            if (strcmp(name, "?")) fprintf(stderr, " name=%s!%s", dll, name);
            fputc('\n', stderr);
        }
        memset(r->top, 0, sizeof r->top);
    }
}

/* ---- the hook family (one relaxed load each when off) ------------------------------------------- */
/* execution.h: the only real acquire boundary. Decision order (first match wins):
 *   1. the call-out tag      - the call-out frame acquired (classified by its own transfer)
 *   2. the quant / dtf tag   - the dispatcher re-take / the burst-fix re-take
 *   3. tf-unblock signature  - untagged acquire inside an NT activation with no call-out frame
 *                              (se64_nt_tf_block64's own discriminator, see nt_turnfree_block64.h)
 *   4. live-era continuation - untagged acquire while the acquiring frame is still on the stack
 *                              (nest >= era.nest0 && era.live): the serial blocking body below
 *                              the acquisition re-took the era's turn - the era keeps its owner
 *   5. dispatcher top        - everything else (the dispatch wrapper, scheduler work) */
static inline void se_ntdiag_on_acquire64(void) {
    if (!se_ntdiag_on()) return;
    uint64_t now = se_ntdiag_now();
    se_ntdiag_close64(now);
    SeNtDiagEra64 *e = &se_ntdiag_era64;
    unsigned nest = se64_nt_callout_nest64;
    int pk = se_ntdiag_pend64.kind;
    uint64_t psite = se_ntdiag_pend64.site;
    int ptail = se_ntdiag_pend64.tail;
    se_ntdiag_pend64.kind = SE_NTDA_PEND_NONE64; /* consumed (or leaked tag: never inherit) */
    if (pk == SE_NTDA_PEND_CO64) {               /* the call-out acquired the turn */
        e->kind = SE_NTDA_CO_WAIT; e->key = 0; e->site = psite; e->tail = ptail;
        e->nest0 = nest; e->live = 1;
        se_ntdiag_open64(SE_NTDA_CO_WAIT, 0, psite, ptail, now);
    } else if (pk == SE_NTDA_PEND_QUANT64) {
        e->kind = SE_NTDA_QUANT; e->key = 0; e->site = 0; e->tail = 0;
        e->nest0 = nest; e->live = 1;
        se_ntdiag_open64(SE_NTDA_QUANT, 0, 0, 0, now);
    } else if (pk == SE_NTDA_PEND_DTF64) {
        e->kind = SE_NTDA_DTF; e->key = 0; e->site = 0; e->tail = 0;
        e->nest0 = nest; e->live = 1;
        se_ntdiag_open64(SE_NTDA_DTF, 0, 0, 0, now);
    } else if (se64_nt_active64 > 0 && nest == 0) { /* the tf-unblock re-take */
        e->kind = SE_NTDA_TFU; e->key = se_ntdiag_imp_thunk64; e->site = 0; e->tail = 0;
        e->nest0 = nest; e->live = 1;
        se_ntdiag_open64(SE_NTDA_TFU, e->key, 0, 0, now);
    } else if (e->live && e->epoch == __atomic_load_n(&se_ntdiag_epoch64, __ATOMIC_RELAXED)
               && nest >= e->nest0) {            /* the live era's own re-take */
        se_ntdiag_open64(e->kind, e->key, e->site, e->tail, now);
    } else {                                     /* dispatcher top / scheduler acquire */
        e->kind = SE_NTDA_DISP; e->key = 0; e->site = 0; e->tail = 0;
        e->nest0 = nest; e->live = 1;
        se_ntdiag_open64(SE_NTDA_DISP, 0, 0, 0, now);
    }
    e->epoch = __atomic_load_n(&se_ntdiag_epoch64, __ATOMIC_RELAXED);
    if (se_ntdiag_mine64) se_ntdiag_mine64->acq += 1;
}
static inline void se_ntdiag_on_release64(void) {
    if (!se_ntdiag_on()) return;
    uint64_t now = se_ntdiag_now();
    se_ntdiag_close64(now);
    if (se_ntdiag_era64.nest0 == 0) se_ntdiag_era64.live = 0; /* era without a call-out owner:
                                                  * its extent ended with the release */
    if (se_ntdiag_mine64) se_ntdiag_print64(se_ntdiag_mine64, now);
}
/* nt_driver64.h se64_nt_callout_leave64: the leaving call-out frame ends the extent of any era
 * it owns or that lives at its depth or above (nest dropped below the era's opening depth). */
static inline void se_ntdiag_callout_done64(void) {
    if (se_ntdiag_era64.live && se64_nt_callout_nest64 < se_ntdiag_era64.nest0) se_ntdiag_era64.live = 0;
}
/* audiotf1 brackets: linkable no-ops under the law (a native-code bracket is not an
 * acquisition; the mixer thread's holds attribute to their real acquirers). */
static inline void se_ntdiag_audio_in64(void) {}
static inline void se_ntdiag_audio_out64(void) {}
/* nt_driver64.h / se64_nt_try64: classification of a dispatch target - the acquiring call-out's
 * OWN first transfer only (finalize64 refuses everything else). */
static inline void se_ntdiag_classify64(uint64_t target) {
    int cat;
    if ((se_ntdiag_imp_probe64 && se_ntdiag_imp_probe64(target)) ||
        (!se_ntdiag_imp_probe64 && target >= UINT64_C(0x7001000000) && target < UINT64_C(0x7001003000)))
        cat = SE_NTDA_SE_IMP;
    else if ((target >= UINT64_C(0x7005000000) && target < UINT64_C(0x7006000000)) || /* d3d11 bank */
             (target >= UINT64_C(0x700a000000) && target < UINT64_C(0x7011000000)) || /* d3d11 overflow bank 1 */
             (target >= UINT64_C(0x7030000000) && target < UINT64_C(0x7038000000)) || /* d3d11 overflow bank 2 */
             (target >= UINT64_C(0x7006000000) && target < UINT64_C(0x7006004000)))   /* dxgi bank */
        cat = SE_NTDA_SE_BRIDGE;
    else if (target >= UINT64_C(0x7000000000) && target < UINT64_C(0x8000000000))     /* other provider */
        cat = SE_NTDA_SE_PROV;
    else
        cat = SE_NTDA_SE_TIER0; /* guest-image target: the Tier-0 body bundle */
    se_ntdiag_finalize64(cat, target);
}
static inline void se_ntdiag_classify_nt64(uint64_t target) {
    se_ntdiag_finalize64(SE_NTDA_SE_NT, target); /* NT entry through dispatch */
}

/* ---- the switch file (se64.ntdiag next to se64.ctl; NO env key) --------------------------------- */
static inline int se_ntdiag_switch64(void) {
    static const char *const names[2] = { "SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT" };
    for (unsigned i = 0; i < 2; ++i) {
        const char *p = getenv(names[i]);
        size_t n = p ? strlen(p) : 0;
        if (n < 8 || n > 480 || strcmp(p + n - 8, "se64.ctl")) continue;
        char path[512]; memcpy(path, p, n - 8); memcpy(path + n - 8, "se64.ntdiag", 12);
        FILE *f = fopen(path, "r"); if (!f) continue;
        int ch = fgetc(f); fclose(f);
        if (ch == '1') return 1;
        if (ch == '0') return 0;
    }
    return -1;
}
static inline void se_ntdiag_apply64(void) {
    int v = se_ntdiag_switch64();
    if (v < 0) return;
    if (v == __atomic_load_n(&se_ntdiag_on64, __ATOMIC_RELAXED)) return;
    __atomic_add_fetch(&se_ntdiag_epoch64, 1, __ATOMIC_RELAXED); /* in-flight segments drop */
    __atomic_store_n(&se_ntdiag_on64, v, __ATOMIC_RELAXED);
    fprintf(stderr, "ntdiag switch=%d\n", v);
}
#endif
