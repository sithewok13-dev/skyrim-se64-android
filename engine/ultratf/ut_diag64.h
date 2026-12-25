/* R21 se64-ultratf: driver glue of the route census (ut_core64.h). Included by the derived driver right
 * after the shared d3d11 timing statics (ut_driver_patch64.py), i.e. after nt_driver64.h: every name used
 * here (SeCpu/SeExecutionTurn, the nt TLS nesting, the tf stats/burst flag, the main turn) is declared.
 *
 * Switches (all live, polled by the 5 s nt64 control thread through se64_nt_ut_tick_fn64):
 *   se64.utstat (run-dir file next to se64.ctl) or env SE64_UT_STAT=1 -> status sink ON: every 5 s
 *     <run>/logs/ut-stat.txt (atomic replace), one line appended to <run>/logs/ut-hist.txt (4 MiB, .prev),
 *     the same `nt64 ut` line on stderr (flushed). Turning it on re-arms the one-shot first records.
 *     Default OFF (absent = no file I/O beyond the access() poll).
 *   se64.stdiotraceall or env SE64_STDIO_TRACE_ALL=1 -> the stdio import trace prints every call again
 *     (the limiter is only active under SE64_QUIET_LOG=1; failing calls always print).
 * Counters + first records are always on: they sit only on bridge-route FALLBACK/DECLINE branches and in
 * the turn-bound child_d3d11_call entry (never on a served turn-free call). One stderr line per reason per
 * generation. No guest-visible effect (no guest memory access: the return address is read with
 * process_vm_readv from the identity-mapped guest stack, EFAULT-safe). */
#ifndef SE64_UT_DIAG64_H
#define SE64_UT_DIAG64_H
#include "ultratf/ut_core64.h"
#include "../ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#if defined(__APPLE__)
#include <mach/mach.h> /* Added (iOS): vm_read_overwrite */
#else
#include <sys/syscall.h>
#include <sys/uio.h>
#endif

static SeUtCensus64 se64_ut_census64;
static int se64_ut_on64;
static __thread int se64_ut_c3why64 = -1; /* set by the cls-3 decline sites, consumed by the funnel */
static SeUtSnap64 se64_ut_prev64;
static uint64_t se64_ut_wall0_64;

static inline int se64_ut_main64(const SeCpu *c) {
    const SeExecutionTurn *t = c ? (const SeExecutionTurn *)c->execution_context : NULL;
    return t && t == se64_nt_main_turn64;
}
__attribute__((noinline, cold))
static void se64_ut_record64(SeCpu *c, uint64_t target, int cls, unsigned reason, int main_thread) {
    SeUtFirst64 f;
    memset(&f, 0, sizeof f);
    f.target = target; f.cls = cls; f.main = main_thread; f.tid = (uint32_t)SE64_OS_LIBC_GETTID();
    f.hr = c ? (uint32_t)c->r[0] : 0;
    f.nest = (int)se64_nt_callout_nest64; f.active = (int)se64_nt_active64; f.burst = se64_bridge_burst64;
    SeExecutionTurn *t = c ? (SeExecutionTurn *)c->execution_context : NULL;
    f.import_depth = t ? (int)t->import_depth : -1;
    f.held = t ? t->held : -1;
    if (c) {
        f.rip = c->rip; f.rsp = c->r[4];
        uint64_t ra = 0;
#if defined(__APPLE__)
        /* Added (iOS): no process_vm_readv; vm_read_overwrite on this task is the same fault-safe self
         * read (an unmapped or unreadable stack slot gives an error instead of a fault). Diagnostics only:
         * the game sees nothing; the log line shows ret=0 when the slot cannot be read, as on Linux. */
        vm_size_t got = 0;
        f.ret_ok = vm_read_overwrite(mach_task_self(), (vm_address_t)c->r[4], (vm_size_t)8, (vm_address_t)(uintptr_t)&ra, &got) == KERN_SUCCESS && got == 8;
#else
        struct iovec l = {&ra, 8}, r = {(void *)(uintptr_t)c->r[4], 8};
        f.ret_ok = syscall(SYS_process_vm_readv, (long)getpid(), &l, 1L, &r, 1L, 0L) == 8; /* EFAULT-safe self read */
#endif
        f.ret = f.ret_ok ? ra : 0;
    }
    uint64_t total = 0;
    for (unsigned k = 0; k < SE_UT_CLASSES64; ++k)
        for (unsigned m = 0; m < 2; ++m) total += __atomic_load_n(&se64_ut_census64.fails[reason][k][m], __ATOMIC_RELAXED);
    f.count = total;
    f.generation = __atomic_load_n(&se64_ut_census64.generation, __ATOMIC_ACQUIRE);
    se64_ut_publish_first64(&se64_ut_census64, reason, &f);
    char line[512];
    if (se64_ut_format_first64(line, sizeof line, reason, &f) > 0) { fputs(line, stderr); fflush(stderr); }
}
static inline void se64_ut_fail64(SeCpu *c, uint64_t target, int cls, unsigned reason) {
    const int m = se64_ut_main64(c);
    se64_ut_count64(&se64_ut_census64, reason, (unsigned)cls, m);
    if (__builtin_expect(se64_ut_claim64(&se64_ut_census64, reason), 0)) se64_ut_record64(c, target, cls, reason, m);
}
/* dispatcher-top funnel: a bridge target the route did not serve (cls != 0, *handled == 0) */
__attribute__((noinline, cold))
static void se64_ut_unhandled64(SeCpu *c, uint64_t target, int cls) {
    unsigned r = SE_UT_R_COLD;
    if (cls == 3) {
        const int w = se64_ut_c3why64;
        if (w >= SE_UT_R_C3_LANE && w < SE_UT_R_COUNT) r = (unsigned)w; /* unset = the cold (not held) decline */
    }
#ifndef SE64_UT_GLUE_MUTANT_NO_CONSUME
    se64_ut_c3why64 = -1;
#endif
    se64_ut_fail64(c, target, cls, r);
}
/* SERVED turn-free device Create* / context Map whose HRESULT failed (r[0] = finish() value) */
#define SE_UT_HR_CREATE_LO64 UINT64_C(0x7005000030) /* device (object 0) slot 3 CreateBuffer */
#define SE_UT_HR_CREATE_SPAN64 UINT64_C(0x160)      /* .. slot 24 CreateQuery */
static inline int se64_ut_hr_target64(uint64_t target) {
    return target - SE_UT_HR_CREATE_LO64 < SE_UT_HR_CREATE_SPAN64 || target == UINT64_C(0x70050010e0);
}
__attribute__((noinline, cold))
static void se64_ut_hr64(SeCpu *c, uint64_t target) {
    se64_ut_fail64(c, target, target == UINT64_C(0x70050010e0) ? 3 : 1, SE_UT_R_HRFAIL);
}
/* turn-bound child_d3d11_call entry */
static inline void se64_ut_tb64(int main_thread, uint64_t target) {
    __atomic_fetch_add(&se64_ut_census64.tb_calls[main_thread ? 1 : 0], 1, __ATOMIC_RELAXED);
    if (target == UINT64_C(0x7005008080)) __atomic_fetch_add(&se64_ut_census64.tb_presents, 1, __ATOMIC_RELAXED);
}
static inline int se64_ut_stdio64(uint64_t target, int rc, int legacy) {
    return se64_ut_stdio_take64(&se64_ut_census64, target, rc, legacy);
}

static void se64_ut_snapshot64(SeUtSnap64 *s) {
    memset(s, 0, sizeof *s);
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    const uint64_t now = (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
    uint64_t w0 = __atomic_load_n(&se64_bridge_tf_wall64, __ATOMIC_RELAXED);
    if (!w0) { if (!se64_ut_wall0_64) se64_ut_wall0_64 = now; w0 = se64_ut_wall0_64; }
    s->wall_ms = now > w0 ? (now - w0) / 1000000u : 0;
    s->presents = __atomic_load_n(&se64_bridge_tf_present_count64, __ATOMIC_RELAXED);
    s->present_ms = __atomic_load_n(&se64_bridge_tf_present_ns64, __ATOMIC_RELAXED) / 1000000u;
    s->d3d11_ms = __atomic_load_n(&se64_bridge_tf_d3d11_ns64, __ATOMIC_RELAXED) / 1000000u;
    s->tf_presents = __atomic_load_n(&se64_bridge_tf_stats64.presents, __ATOMIC_RELAXED);
    s->tf_calls = __atomic_load_n(&se64_bridge_tf_stats64.calls, __ATOMIC_RELAXED);
    s->tf_map_fast = __atomic_load_n(&se64_bridge_tf_stats64.map_fast, __ATOMIC_RELAXED);
    s->tf_map_slow = __atomic_load_n(&se64_bridge_tf_stats64.map_slow, __ATOMIC_RELAXED);
    s->tf_unmap_fast = __atomic_load_n(&se64_bridge_tf_stats64.unmap_fast, __ATOMIC_RELAXED);
    s->tf_declines = __atomic_load_n(&se64_bridge_tf_stats64.declines, __ATOMIC_RELAXED);
    s->tf_drops = __atomic_load_n(&se64_bridge_tf_stats64.drops, __ATOMIC_RELAXED);
    s->tf_burst_fixes = __atomic_load_n(&se64_bridge_tf_stats64.burst_fixes, __ATOMIC_RELAXED);
    s->nt_hits = __atomic_load_n(&se64_nt_hits64, __ATOMIC_RELAXED);
    s->tf_enabled = __atomic_load_n(&se64_bridge_tf_enabled64, __ATOMIC_RELAXED);
    s->nt_armed = __atomic_load_n(&se64_nt_armed64, __ATOMIC_RELAXED);
    se64_ut_snap_census64(&se64_ut_census64, s);
}
static const char *se64_ut_ctl64(void) {
    static const char *const names[2] = {"SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT"};
    for (unsigned i = 0; i < 2; ++i) {
        const char *p = getenv(names[i]);
        size_t n = p ? strlen(p) : 0;
        if (n >= 8 && n <= 480 && !strcmp(p + n - 8, "se64.ctl")) return p;
    }
    return NULL;
}
static void se64_ut_tick64(void) {
    const char *ctl = se64_ut_ctl64();
    { /* stdio limiter opt-out, live */
        const int all = se64_ut_env_is1_64("SE64_STDIO_TRACE_ALL") || se64_ut_runfile64(ctl, "se64.stdiotraceall");
        const int prev = __atomic_exchange_n(&se64_ut_stdio_all64, all, __ATOMIC_RELAXED);
        if (prev != all) fprintf(stderr, "nt64 control stdiotrace_all=%d limiter=%d\n", all, se64_ut_stdio_limit_on64());
    }
    const int on = se64_ut_env_is1_64("SE64_UT_STAT") || se64_ut_runfile64(ctl, "se64.utstat");
    if (on != se64_ut_on64) {
        se64_ut_on64 = on;
        fprintf(stderr, "nt64 control utstat=%d\n", on);
        if (on) { se64_ut_rearm64(&se64_ut_census64); se64_ut_snapshot64(&se64_ut_prev64); }
        fflush(stderr);
        return; /* the first window starts now */
    }
    if (!on) return;
    SeUtSnap64 now;
    se64_ut_snapshot64(&now);
    static char buf[16384];
    int k = se64_ut_format64(buf, sizeof buf, &now, &se64_ut_prev64);
    if (k > 0 && (size_t)k < sizeof buf) {
        const char *nl = strchr(buf, '\n');
        const char *ut = nl ? nl + 1 : buf; /* the nt64 ut line */
        fputs(ut, stderr);
        char dir[512];
        if (ctl && !se64_ut_logs_dir64(ctl, dir, sizeof dir)) {
            (void)se64_ut_append_capped64(dir, "ut-hist.txt", ut, strlen(ut), UINT64_C(4) << 20);
            for (unsigned r = 0; r < SE_UT_R_COUNT && (size_t)k < sizeof buf - 600; ++r) {
                SeUtFirst64 f;
                if (!se64_ut_read_first64(&se64_ut_census64, r, &f)) continue;
                const int w = se64_ut_format_first64(buf + k, sizeof buf - (size_t)k, r, &f);
                if (w > 0) k += w;
            }
            (void)se64_ut_write_file64(dir, "ut-stat.txt", buf, (size_t)k);
        }
    }
    fflush(stderr);
    se64_ut_prev64 = now;
}
__attribute__((constructor)) static void se64_ut_bind64(void) {
    se64_ut_rearm64(&se64_ut_census64); /* generation 1: the first occurrence per reason logs once */
    se64_nt_ut_tick_fn64 = se64_ut_tick64;
}
#endif
