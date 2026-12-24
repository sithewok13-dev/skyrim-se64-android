/* R21 se64-opus-framewait1: opt-in frame-timeline diagnostic ('diag2' in <run dir>/se64.jobwake).
 * Included by jobwake64.h. Observation only: no wait/set is delayed, reordered or changed; the guest
 * table lookups are READ-ONLY se_ptr reads and restore c->error; nothing is written to guest memory.
 *
 * Original structures (SkyrimSE.exe, static map in FRAMEWAIT-MAP.md):
 *   event table [0x1431785f8] = {?, sets* @+8, nsets @+0x10}, set = {HANDLE* @0, n @+8}:
 *     set 0 (26 manual-reset events) is signalled by non-main threads, set 1 (10) by main.
 *     0x140cfee30(ctx,idx) waits ev(ctx,idx); "Ragdoll post physics" waits ev(0,13), set by the
 *     bhkWorld::Update job of "Cell animations".
 *   job lists: vector [0x1431785d8], count [0x1431785e8], list = {batch*, done event @+8, cb @+0x10};
 *     run sequentially by the "ScrapHeap JobListManager" helper thread (waits list done @0x1405fece2).
 *   frame epoch: the helper's go-wait returns @0x1405fec52 (main kicked it @0x14064839f).
 *
 * Output every 60 s (after the 'jobwake site=' lines):
 *   jobwake2 frames=<epochs> period_s=60
 *   jobwake2 tid=<tid> roles=<helper|job|main...> waits=<n>
 *   jobwake2 wait site=0x.. obj=ev(s,i)|list<i>|h=0x.. n= avg_us= max_us= beg_ms= end_ms= turn_n= turn_avg_us= turn_max_us=
 *            tids=<tid>:<n>,..  (turn_* = turn-bound waits only: re-taking the execution turn after the wake;
 *            end_ms is taken BEFORE the turn re-take)
 *   jobwake2 set  site=0x.. obj=.. n= at_ms= tids=..
 *   jobwake2 list=<i> windows= jobthreads_avg=<distinct JobThreads that entered or left their semaphore
 *            wait between the end of the previous list wait and the end of this one> (proxy for "how many
 *            JobThreads worked on this list"; a thread busy through the whole window without any
 *            semaphore wait is missed, the window also covers the helper's JobListEnd callback)
 * beg_ms/end_ms/at_ms = average offset from the frame epoch of the same frame (only events within 1 s
 * after an epoch are averaged; n_off says how many). */
#ifndef SE64_JOBWAKE2_64_H
#define SE64_JOBWAKE2_64_H
#include <sys/syscall.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#ifndef SE64_JW2_EPOCH_SITE
#define SE64_JW2_EPOCH_SITE UINT64_C(0x1405fec52) /* helper go-wait return */
#endif
#ifndef SE64_JW2_JOB_SITE
#define SE64_JW2_JOB_SITE UINT64_C(0x140cf7be5)   /* JobThread semaphore wait return */
#endif
#ifndef SE64_JW2_MAIN_SITE
#define SE64_JW2_MAIN_SITE UINT64_C(0x1405fe5a1)  /* main waits helper done */
#endif
#ifndef SE64_JW2_EVTABLE
#define SE64_JW2_EVTABLE UINT64_C(0x1431785f8)
#endif
#ifndef SE64_JW2_LISTVEC
#define SE64_JW2_LISTVEC UINT64_C(0x1431785d8)
#endif
#ifndef SE64_JW2_LISTCNT
#define SE64_JW2_LISTCNT UINT64_C(0x1431785e8)
#endif
enum { SE64_JW2_RECS = 512, SE64_JW2_TIDS = 32, SE64_JW2_TIDK = 6, SE64_JW2_NCACHE = 256, SE64_JW2_LISTS = 16,
       SE64_JW2_NAME_EV = 0x10000, SE64_JW2_NAME_LIST = 0x20000, SE64_JW2_NAME_NONE = 0xffffffffu };
typedef struct {
    uint64_t key, site, handle; uint32_t name, kind, ready;
    uint64_t count, total_ns, max_ns, off_n, beg_sum, end_sum, tid_other, turn_n, turn_ns, turn_max;
    uint32_t tid[SE64_JW2_TIDK]; uint64_t tidn[SE64_JW2_TIDK];
} SeJw2Rec64;
typedef struct { uint64_t h; uint32_t name; } SeJw2Name64;
__attribute__((weak)) SeJw2Rec64 se64_jw2_recs64[SE64_JW2_RECS];
__attribute__((weak)) SeJw2Name64 se64_jw2_names64[SE64_JW2_NCACHE];
__attribute__((weak)) uint32_t se64_jw2_tids64[SE64_JW2_TIDS];
__attribute__((weak)) uint32_t se64_jw2_roles64[SE64_JW2_TIDS];
__attribute__((weak)) uint64_t se64_jw2_tidwaits64[SE64_JW2_TIDS];
__attribute__((weak)) uint64_t se64_jw2_epoch64, se64_jw2_frames64, se64_jw2_dropped64;
__attribute__((weak)) uint64_t se64_jw2_list_mask64[SE64_JW2_LISTS], se64_jw2_list_thr64[SE64_JW2_LISTS],
                               se64_jw2_list_win64[SE64_JW2_LISTS];

static inline uint32_t se64_jw2_tid64(void) {
    static __thread uint32_t tid;
    if (!tid) tid = (uint32_t)SE64_OS_GETTID();
    return tid;
}
/* slot of the calling thread in the tid table (-1 if full) */
static inline int se64_jw2_tidslot64(uint32_t tid) {
    for (int i = 0; i < SE64_JW2_TIDS; ++i) {
        uint32_t cur = __atomic_load_n(&se64_jw2_tids64[i], __ATOMIC_ACQUIRE);
        if (cur == tid) return i;
        if (cur == 0) { uint32_t z = 0;
            if (__atomic_compare_exchange_n(&se64_jw2_tids64[i], &z, tid, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) || z == tid) return i; }
    }
    return -1;
}
/* read-only guest qword; ok=0 on failure (c->error restored by the caller) */
static inline uint64_t se64_jw2_rd64(SeCpu *c, uint64_t a, unsigned n, int *ok) {
    const uint8_t *p = se_ptr(c, a, n, 0);
    if (!p) { *ok = 0; return 0; }
    uint64_t v = 0; memcpy(&v, p, n); return v;
}
static inline uint32_t se64_jw2_lookup64(SeCpu *c, uint64_t h) {
    int err = c->error, ok = 1; uint32_t name = 0;
    uint64_t tbl = se64_jw2_rd64(c, SE64_JW2_EVTABLE, 8, &ok);
    if (ok && tbl) {
        uint64_t sets = se64_jw2_rd64(c, tbl + 8, 8, &ok); uint32_t ns = (uint32_t)se64_jw2_rd64(c, tbl + 0x10, 4, &ok);
        for (uint32_t s = 0; ok && sets && s < ns && s < 8 && !name; ++s) {
            uint64_t set = se64_jw2_rd64(c, sets + 8 * s, 8, &ok); if (!ok || !set) continue;
            uint64_t arr = se64_jw2_rd64(c, set, 8, &ok); uint32_t n = (uint32_t)se64_jw2_rd64(c, set + 8, 4, &ok);
            for (uint32_t i = 0; ok && arr && i < n && i < 64; ++i)
                if (se64_jw2_rd64(c, arr + 8 * i, 8, &ok) == h && ok) { name = SE64_JW2_NAME_EV | (s << 8) | i; break; }
        }
    }
    ok = 1;
    uint64_t vec = name ? 0 : se64_jw2_rd64(c, SE64_JW2_LISTVEC, 8, &ok);
    uint32_t cnt = name ? 0 : (uint32_t)se64_jw2_rd64(c, SE64_JW2_LISTCNT, 4, &ok);
    for (uint32_t i = 0; ok && vec && i < cnt && i < SE64_JW2_LISTS - 1; ++i) {
        uint64_t l = se64_jw2_rd64(c, vec + 8 * i, 8, &ok); if (!ok || !l) continue;
        if (se64_jw2_rd64(c, l + 8, 8, &ok) == h && ok) { name = SE64_JW2_NAME_LIST | (i + 1); break; }
    }
#ifdef SE64_JW2_MUTANT_WRITE
    { uint8_t *w = se_ptr(c, SE64_JW2_LISTCNT, 4, 1); if (w) w[0] ^= 1; } /* mutant: diag writes guest memory */
#endif
#ifdef SE64_JW2_MUTANT_ERR
    (void)se_ptr(c, 0, 8, 0); return name;                                /* mutant: c->error not restored */
#endif
    c->error = err;
    return name;
}
/* object name of an event handle (cached; negatives are re-tried after each dump) */
static inline uint32_t se64_jobwake2_name64(SeCpu *c, uint64_t h) {
    if (!c || !h) return 0;
    unsigned k = (unsigned)((h * UINT64_C(0x9e3779b97f4a7c15)) >> 56);
    for (unsigned j = 0; j < 8; ++j) {
        SeJw2Name64 *e = &se64_jw2_names64[(k + j) % SE64_JW2_NCACHE];
        uint64_t eh = __atomic_load_n(&e->h, __ATOMIC_ACQUIRE);
        if (eh == h) { uint32_t n = __atomic_load_n(&e->name, __ATOMIC_ACQUIRE); if (n) return n == SE64_JW2_NAME_NONE ? 0 : n; break; }
        if (eh == 0) break;
    }
    uint32_t name = se64_jw2_lookup64(c, h);
    for (unsigned j = 0; j < 8; ++j) {
        SeJw2Name64 *e = &se64_jw2_names64[(k + j) % SE64_JW2_NCACHE];
        uint64_t z = 0;
        if (__atomic_compare_exchange_n(&e->h, &z, h, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) || z == h) {
            __atomic_store_n(&e->name, name ? name : SE64_JW2_NAME_NONE, __ATOMIC_RELEASE); break; }
    }
    return name;
}
static inline SeJw2Rec64 *se64_jw2_rec64(uint64_t site, uint64_t handle, uint32_t name, uint32_t kind) {
    uint64_t key = (site * UINT64_C(0x9e3779b97f4a7c15)) ^ (handle * UINT64_C(0xc2b2ae3d27d4eb4f)) ^ ((uint64_t)kind << 62);
    key |= 1;
    unsigned h = (unsigned)(key >> 55);
    for (unsigned i = 0; i < 32; ++i) {
        SeJw2Rec64 *e = &se64_jw2_recs64[(h + i) % SE64_JW2_RECS];
        uint64_t cur = __atomic_load_n(&e->key, __ATOMIC_ACQUIRE);
        if (cur == 0) { uint64_t z = 0;
            if (__atomic_compare_exchange_n(&e->key, &z, key, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                e->site = site; e->handle = handle; e->name = name; e->kind = kind;
                __atomic_store_n(&e->ready, 1, __ATOMIC_RELEASE); return e; }
            cur = z; }
        if (cur == key) return e;
    }
    __atomic_fetch_add(&se64_jw2_dropped64, 1, __ATOMIC_RELAXED);
    return 0;
}
static inline void se64_jw2_account64(SeJw2Rec64 *e, uint64_t t0, uint64_t t1) {
    uint64_t ns = t1 - t0, ep = __atomic_load_n(&se64_jw2_epoch64, __ATOMIC_RELAXED);
    __atomic_fetch_add(&e->count, 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&e->total_ns, ns, __ATOMIC_RELAXED);
    uint64_t m = __atomic_load_n(&e->max_ns, __ATOMIC_RELAXED);
    while (ns > m && !__atomic_compare_exchange_n(&e->max_ns, &m, ns, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
    if (ep && t0 >= ep && t1 - ep < UINT64_C(1000000000)) {
        __atomic_fetch_add(&e->off_n, 1, __ATOMIC_RELAXED);
        __atomic_fetch_add(&e->beg_sum, t0 - ep, __ATOMIC_RELAXED);
        __atomic_fetch_add(&e->end_sum, t1 - ep, __ATOMIC_RELAXED);
    }
    uint32_t tid = se64_jw2_tid64();
    for (int i = 0; i < SE64_JW2_TIDK; ++i) {
        uint32_t cur = __atomic_load_n(&e->tid[i], __ATOMIC_ACQUIRE);
        if (cur == 0) { uint32_t z = 0;
            if (!__atomic_compare_exchange_n(&e->tid[i], &z, tid, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) cur = z; else cur = tid; }
        if (cur == tid) { __atomic_fetch_add(&e->tidn[i], 1, __ATOMIC_RELAXED); return; }
    }
    __atomic_fetch_add(&e->tid_other, 1, __ATOMIC_RELAXED);
}
/* before a wait: kept as a hook point (no state today) */
static inline void se64_jobwake2_pre64(uint32_t name, uint64_t t0) { (void)name; (void)t0; }
/* after a wait returned (any result) */
static inline void se64_jobwake2_wait64(uint64_t site, uint64_t handle, uint32_t name, uint64_t t0, uint64_t t1) {
    uint32_t tid = se64_jw2_tid64(); int slot = se64_jw2_tidslot64(tid);
    if (slot >= 0) {
        uint32_t role = site == SE64_JW2_EPOCH_SITE ? 1u : site == SE64_JW2_JOB_SITE ? 2u : site == SE64_JW2_MAIN_SITE ? 4u : 0u;
        if (role) __atomic_fetch_or(&se64_jw2_roles64[slot], role, __ATOMIC_RELAXED);
        __atomic_fetch_add(&se64_jw2_tidwaits64[slot], 1, __ATOMIC_RELAXED);
    }
    if (site == SE64_JW2_EPOCH_SITE) {
        __atomic_store_n(&se64_jw2_epoch64, t1, __ATOMIC_RELAXED);
        __atomic_fetch_add(&se64_jw2_frames64, 1, __ATOMIC_RELAXED);
    }
    if (site == SE64_JW2_JOB_SITE && slot >= 0)   /* JobThread went idle or woke: active since the previous list end */
        __atomic_fetch_or(&se64_jw2_list_mask64[0], UINT64_C(1) << slot, __ATOMIC_RELAXED);
    if ((name & 0xffff0000u) == SE64_JW2_NAME_LIST) {
        uint32_t i = name & 0xffffu;
        if (i && i < SE64_JW2_LISTS) {
            uint64_t m = __atomic_exchange_n(&se64_jw2_list_mask64[0], 0, __ATOMIC_RELAXED);
            __atomic_fetch_add(&se64_jw2_list_thr64[i], (uint64_t)__builtin_popcountll(m), __ATOMIC_RELAXED);
            __atomic_fetch_add(&se64_jw2_list_win64[i], 1, __ATOMIC_RELAXED);
        }
    }
    SeJw2Rec64 *e = se64_jw2_rec64(site, handle, name, 0);
    if (e) se64_jw2_account64(e, t0, t1);
}
/* turn-bound waits: time to re-take the execution turn after the wait returned */
static inline void se64_jobwake2_turn64(uint64_t site, uint64_t handle, uint32_t name, uint64_t ns) {
    SeJw2Rec64 *e = se64_jw2_rec64(site, handle, name, 0);
    if (!e) return;
    __atomic_fetch_add(&e->turn_n, 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&e->turn_ns, ns, __ATOMIC_RELAXED);
    uint64_t m = __atomic_load_n(&e->turn_max, __ATOMIC_RELAXED);
    while (ns > m && !__atomic_compare_exchange_n(&e->turn_max, &m, ns, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
}
/* SetEvent hook (events.h se64_event_set_hook64 while diag2 is on) */
static void se64_jobwake2_set_hook64(SeCpu *c, uint64_t handle) {
    uint64_t t = se64_jobwake_now64(), site = 0;
    int err = c->error;
    const uint8_t *p = se_ptr(c, c->r[4], 8, 0);
    if (p) memcpy(&site, p, 8);
    c->error = err;
    uint32_t name = se64_jobwake2_name64(c, handle);
    SeJw2Rec64 *e = se64_jw2_rec64(site, handle, name, 1);
    if (e) se64_jw2_account64(e, t, t);
}
static inline void se64_jobwake2_enable64(int on) {
    __atomic_store_n(&se64_event_set_hook64, on ? &se64_jobwake2_set_hook64 : (void (*)(SeCpu *, uint64_t))0, __ATOMIC_RELEASE);
}
static inline void se64_jw2_objname64(char *b, size_t n, uint32_t name, uint64_t h) {
    if ((name & 0xffff0000u) == SE64_JW2_NAME_EV) snprintf(b, n, "ev(%u,%u)", (name >> 8) & 0xffu, name & 0xffu);
    else if ((name & 0xffff0000u) == SE64_JW2_NAME_LIST) snprintf(b, n, "list%u", name & 0xffffu);
    else snprintf(b, n, "h=0x%llx", (unsigned long long)h);
}
static inline void se64_jobwake2_dump64(FILE *f, unsigned period_s) {
    fprintf(f, "jobwake2 frames=%llu period_s=%u\n",
            (unsigned long long)__atomic_exchange_n(&se64_jw2_frames64, 0, __ATOMIC_RELAXED), period_s);
    for (int i = 0; i < SE64_JW2_TIDS; ++i) {
        uint32_t tid = __atomic_load_n(&se64_jw2_tids64[i], __ATOMIC_ACQUIRE); if (!tid) continue;
        uint32_t r = __atomic_load_n(&se64_jw2_roles64[i], __ATOMIC_RELAXED);
        uint64_t w = __atomic_exchange_n(&se64_jw2_tidwaits64[i], 0, __ATOMIC_RELAXED);
        if (!w) continue;
        fprintf(f, "jobwake2 tid=%u roles=%s%s%s%s waits=%llu\n", tid, r & 1 ? "helper," : "", r & 2 ? "job," : "",
                r & 4 ? "main," : "", r ? "" : "other", (unsigned long long)w);
    }
    for (int i = 0; i < SE64_JW2_RECS; ++i) {
        SeJw2Rec64 *e = &se64_jw2_recs64[i];
        if (!__atomic_load_n(&e->ready, __ATOMIC_ACQUIRE)) continue;
        uint64_t n = __atomic_exchange_n(&e->count, 0, __ATOMIC_RELAXED); if (!n) continue;
        uint64_t t = __atomic_exchange_n(&e->total_ns, 0, __ATOMIC_RELAXED), m = __atomic_exchange_n(&e->max_ns, 0, __ATOMIC_RELAXED);
        uint64_t on = __atomic_exchange_n(&e->off_n, 0, __ATOMIC_RELAXED), bs = __atomic_exchange_n(&e->beg_sum, 0, __ATOMIC_RELAXED);
        uint64_t es = __atomic_exchange_n(&e->end_sum, 0, __ATOMIC_RELAXED), oth = __atomic_exchange_n(&e->tid_other, 0, __ATOMIC_RELAXED);
        char obj[48], tids[160]; size_t k = 0; tids[0] = 0;
        se64_jw2_objname64(obj, sizeof obj, e->name, e->handle);
        for (int j = 0; j < SE64_JW2_TIDK; ++j) {
            uint32_t tid = __atomic_load_n(&e->tid[j], __ATOMIC_ACQUIRE); uint64_t c = __atomic_exchange_n(&e->tidn[j], 0, __ATOMIC_RELAXED);
            if (tid && c && k < sizeof tids - 24) k += (size_t)snprintf(tids + k, sizeof tids - k, "%s%u:%llu", k ? "," : "", tid, (unsigned long long)c);
        }
        uint64_t tn = __atomic_exchange_n(&e->turn_n, 0, __ATOMIC_RELAXED), tt = __atomic_exchange_n(&e->turn_ns, 0, __ATOMIC_RELAXED);
        uint64_t tm = __atomic_exchange_n(&e->turn_max, 0, __ATOMIC_RELAXED);
        if (e->kind == 0)
            fprintf(f, "jobwake2 wait site=0x%llx obj=%s n=%llu avg_us=%.1f max_us=%.1f n_off=%llu beg_ms=%.3f end_ms=%.3f turn_n=%llu turn_avg_us=%.1f turn_max_us=%.1f tids=%s other=%llu\n",
                    (unsigned long long)e->site, obj, (unsigned long long)n, t / 1e3 / (double)n, m / 1e3, (unsigned long long)on,
                    on ? bs / 1e6 / (double)on : -1.0, on ? es / 1e6 / (double)on : -1.0, (unsigned long long)tn,
                    tn ? tt / 1e3 / (double)tn : 0.0, tm / 1e3, tids, (unsigned long long)oth);
        else
            fprintf(f, "jobwake2 set site=0x%llx obj=%s n=%llu n_off=%llu at_ms=%.3f tids=%s other=%llu\n",
                    (unsigned long long)e->site, obj, (unsigned long long)n, (unsigned long long)on,
                    on ? bs / 1e6 / (double)on : -1.0, tids, (unsigned long long)oth);
    }
    for (int i = 1; i < SE64_JW2_LISTS; ++i) {
        uint64_t w = __atomic_exchange_n(&se64_jw2_list_win64[i], 0, __ATOMIC_RELAXED), th = __atomic_exchange_n(&se64_jw2_list_thr64[i], 0, __ATOMIC_RELAXED);
        if (w) fprintf(f, "jobwake2 list=%d windows=%llu jobthreads_avg=%.2f\n", i, (unsigned long long)w, th / (double)w);
    }
    for (int i = 0; i < SE64_JW2_NCACHE; ++i)  /* re-try unnamed handles next period */
        if (__atomic_load_n(&se64_jw2_names64[i].name, __ATOMIC_ACQUIRE) == SE64_JW2_NAME_NONE)
            __atomic_store_n(&se64_jw2_names64[i].name, 0, __ATOMIC_RELEASE);
    uint64_t d = __atomic_exchange_n(&se64_jw2_dropped64, 0, __ATOMIC_RELAXED);
    if (d) fprintf(f, "jobwake2 dropped=%llu\n", (unsigned long long)d);
}
#endif
