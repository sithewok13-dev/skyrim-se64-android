/* R21 se64-opus-mainaff1: opt-in LIVE main-guest-thread CPU affinity (run-dir switch file se64.mainaff).
 *
 * Device fact (arm O23, Odin 3): pinning ONLY the main guest thread to the prime cores 6-7 = +11 % fps.
 * Content of <run dir>/se64.mainaff (run dir = directory of SE64_LIVECTL_FILE / _ALT, like se64.nt):
 *   "<hex mask>"  e.g. "c0" / "0xc0"  -> main pinned to (mask & full)
 *   "prime"                            -> all cpus whose cpufreq/cpuinfo_max_freq equals the maximum;
 *                                        if that is every cpu (homogeneous) nothing is pinned
 *   absent (ENOENT)                    -> main restored to the full mask
 *   unreadable / garbage / empty / mask without a usable cpu -> NO change (state kept)
 * "full" = the main thread's own affinity captured at capture time (respects Android cpusets).
 *
 * Children must never inherit the pin. Linux copies the creator's mask into every new thread, and DXVK/SDL/
 * AAudio/guest CreateThread all end in pthread_create from whichever thread calls it, in libraries we do not
 * own (no hook point). Scheme: the pin is applied by sched_setaffinity(main_tid) from the poller thread (so
 * no pre-existing thread changes), and while a pin is active a sweeper thread scans /proc/self/task every
 * 200 ms and resets every thread != main whose mask EQUALS the pinned mask to the full mask. A thread born
 * from main can therefore run at most ~200 ms on the prime cores; afterwards it is exactly where it would
 * have been without the switch. Threads with any other mask (also full) are untouched. Conflict: a thread
 * deliberately given the same mask by SE64_CORE_PLAN would be reset -> the switch is refused while
 * SE64_CORE_PLAN is set (logged once). Absent file = one failed fopen per 5 s poll, nothing else.
 * Stays out of runtime.h (AOT identity). */
#ifndef SE64_MAINAFF64_H
#define SE64_MAINAFF64_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <dirent.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */

typedef struct {
    pthread_mutex_t lock;
    long main_tid;           /* 0 = not captured */
    uint64_t full;          /* main's mask at capture */
    uint64_t pin;           /* valid when pinned */
    int pinned;
    int sweeper;             /* sweeper thread started */
    int refused;
    const char *sysfs;       /* test override; NULL = /sys/devices/system/cpu */
    unsigned long long resets;
    unsigned long long fail_mask; /* last failed request (log once) */
} SeMainAff64;
static SeMainAff64 se64_mainaff64 = {PTHREAD_MUTEX_INITIALIZER, 0, 0, 0, 0, 0, 0, NULL, 0, 0};

static int se64_mainaff_set64(long tid, const uint64_t *m) {
#if defined(__APPLE__)
    /* Added (iOS): no thread can be pinned there. Refused outright (ENOTSUP,
     * logged once per mask) rather than accepted: an accepted pin that reads
     * back as every CPU would be re-applied and logged on every 5 s poll. */
    (void)tid; (void)m;
    return ENOTSUP;
#else
    return syscall(SYS_sched_setaffinity, (pid_t)tid, sizeof *m, m) < 0 ? errno : 0;
#endif
}
static int se64_mainaff_get64(long tid, uint64_t *m) {
    *m = 0;
    return SE64_OS_SCHED_GETAFFINITY((pid_t)tid, sizeof *m, m) < 0 ? errno : 0;
}
static unsigned long long se64_mainaff_mask_u64(const uint64_t *m) {
    return (unsigned long long)*m; /* masks = plain 64-bit words, cpus 0..63, raw syscalls */
}

/* prime set of `full` read from <sysfs>/cpuN/cpufreq/cpuinfo_max_freq. 1 = a proper subset found,
 * 0 = homogeneous (every cpu has the max) or some cpu of `full` without a readable frequency. */
static int se64_mainaff_prime64(const char *sysfs, const uint64_t *full, uint64_t *out) {
    unsigned long long f[64] = {0}, mx = 0;
    int n = 0, want = 0;
    for (int i = 0; i < 64; ++i) {
        if (!(*full >> i & 1)) continue;
        ++want;
        char p[512];
        snprintf(p, sizeof p, "%s/cpu%d/cpufreq/cpuinfo_max_freq", sysfs ? sysfs : "/sys/devices/system/cpu", i);
        FILE *fp = fopen(p, "r");
        if (!fp) continue;
        unsigned long long v = 0;
        if (fscanf(fp, "%llu", &v) == 1) { f[i] = v; if (v > mx) mx = v; ++n; }
        fclose(fp);
    }
    if (!n || n != want || !mx) return 0; /* any cpu without a readable max freq: undecidable -> no-op */
    *out = 0;
    int all = 1;
    for (int i = 0; i < 64; ++i) {
        if (!(*full >> i & 1)) continue;
        if (f[i] == mx) *out |= UINT64_C(1) << i; else all = 0;
    }
    return !all;
}

/* parse switch content. 1 = pin to *out, 0 = "nothing to pin" (homogeneous prime / mask == full), -1 = garbage */
static int se64_mainaff_parse64(const char *buf, const char *sysfs, const uint64_t *full, uint64_t *out) {
    while (*buf == ' ' || *buf == '\t') ++buf;
    size_t n = strlen(buf);
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ' || buf[n - 1] == '\t')) --n;
    if (n == 5 && !memcmp(buf, "prime", 5)) return se64_mainaff_prime64(sysfs, full, out) ? 1 : 0;
    if (n > 2 && buf[0] == '0' && (buf[1] == 'x' || buf[1] == 'X')) { buf += 2; n -= 2; }
    if (!n || n > 16) return -1;
    unsigned long long v = 0;
    for (size_t i = 0; i < n; ++i) {
        char ch = buf[i]; int d;
        if (ch >= '0' && ch <= '9') d = ch - '0';
        else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
        else return -1;
        v = (v << 4) | (unsigned)d;
    }
    *out = 0;
    int any = 0;
    for (int i = 0; i < 64; ++i) if ((v >> i & 1) && (*full >> i & 1)) { *out |= UINT64_C(1) << i; any = 1; }
    if (!any) return -1;
    return *out == *full ? 0 : 1;
}

/* the sweep: reset every non-main thread whose mask equals the pin. Returns resets done. */
static unsigned se64_mainaff_sweep64(SeMainAff64 *s) {
    unsigned done = 0;
    pthread_mutex_lock(&s->lock);
    if (!s->pinned) { pthread_mutex_unlock(&s->lock); return 0; }
    uint64_t pin = s->pin, full = s->full; long main_tid = s->main_tid;
    pthread_mutex_unlock(&s->lock);
    DIR *d = opendir("/proc/self/task");
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        long tid = strtol(e->d_name, NULL, 10);
        if (tid <= 0 || tid == main_tid) continue;
        uint64_t m;
        if (se64_mainaff_get64(tid, &m) || m != pin) continue;
        if (!se64_mainaff_set64(tid, &full)) ++done;
    }
    closedir(d);
    if (done) __atomic_add_fetch(&s->resets, done, __ATOMIC_RELAXED);
    return done;
}
static void *se64_mainaff_sweeper64(void *arg) {
    SeMainAff64 *s = (SeMainAff64 *)arg;
    for (;;) {
        struct timespec ts = {0, 200000000};
        while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {}
        se64_mainaff_sweep64(s);
    }
    return NULL;
}

/* capture: call ON the main guest thread (se64_nt_arm64 runs there, main holds the turn). */
static void se64_mainaff_capture_tid64(SeMainAff64 *s, long tid) {
    pthread_mutex_lock(&s->lock);
    if (!s->main_tid && tid > 0 && !se64_mainaff_get64(tid, &s->full)) s->main_tid = tid;
    pthread_mutex_unlock(&s->lock);
}
static void se64_mainaff_capture64(void) { se64_mainaff_capture_tid64(&se64_mainaff64, (long)SE64_OS_GETTID()); }

/* one poll with explicit switch path (NULL = removed). Returns 1 if the state changed. */
/* root (O25): 1 when a class of the SE64_CORE_PLAN text ("cls:set[,set..][;|,]cls:set", set = n | a-b,
 * "inherit" and "sweep:MS" ignored; a comma token without ':' continues the previous class set - the
 * core_plan64.h grammar) has a cpu mask EQUAL to want. */
static int se64_mainaff_plan_hit64(const char *plan, uint64_t want) {
    uint64_t cur = 0; int in_class = 0, hit = 0;
    const char *p = plan;
    while (1) {
        const char *e = p; while (*e && *e != ',' && *e != ';') ++e;
        const char *colon = memchr(p, ':', (size_t)(e - p));
        const char *set = p;
        if (colon) { /* new item: close the previous class */
            if (in_class && cur && cur == want) hit = 1;
            cur = 0; in_class = !((colon - p) == 5 && !memcmp(p, "sweep", 5)); set = colon + 1;
        }
        if (in_class && !((e - set) == 7 && !memcmp(set, "inherit", 7))) {
            char tok[32]; size_t n = (size_t)(e - set); if (n >= sizeof tok) n = sizeof tok - 1;
            memcpy(tok, set, n); tok[n] = 0;
            char *dash = strchr(tok, '-'); long a = strtol(tok, NULL, 10), b = dash ? strtol(dash + 1, NULL, 10) : a;
            if (n && a >= 0 && b >= a && b < 64) for (long c = a; c <= b; ++c) cur |= UINT64_C(1) << c;
        }
        if (!*e) break;
        p = e + 1;
    }
    if (in_class && cur && cur == want) hit = 1;
    return hit;
}

static int se64_mainaff_apply_path64(SeMainAff64 *s, const char *path, int start_sweeper) {
    char buf[64] = {0};
    int removed = 0, have = 0;
    if (!path) removed = 1;
    else {
        FILE *f = fopen(path, "r");
        if (!f) { if (errno == ENOENT) removed = 1; else return 0; } /* unreadable: no change */
        else { size_t got = fread(buf, 1, sizeof buf - 1, f); fclose(f); buf[got] = 0; have = 1; }
    }
    pthread_mutex_lock(&s->lock);
    if (!s->main_tid) { pthread_mutex_unlock(&s->lock); return 0; }
    uint64_t want = 0; int pin = 0;
    if (have) {
        int r = se64_mainaff_parse64(buf, s->sysfs, &s->full, &want);
        if (r < 0) { pthread_mutex_unlock(&s->lock); return 0; } /* garbage: no change */
        pin = r == 1;
        /* root (O25: the shipped refusal under ANY SE64_CORE_PLAN made the switch a no-op on the Odin profile
         * "guest:0-7,native:0-7,mixer:0-5,audio:0-5"): the only real conflict is a core-plan class whose mask
         * EQUALS the pin - the inherited-pin sweeper would reset those deliberately placed threads. Refuse
         * exactly that case; any other plan is compatible (registered guest threads are never swept by the
         * core plan, and our sweeper only resets threads whose mask equals the pin). */
        const char *cp = getenv("SE64_CORE_PLAN");
        if (pin && cp && *cp && se64_mainaff_plan_hit64(cp, want)) {
            if (!s->refused) { s->refused = 1; fprintf(stderr, "nt64 control mainaff refused reason=core_plan_same_mask mask=%llx\n", (unsigned long long)want); }
            pthread_mutex_unlock(&s->lock); return 0;
        }
    } else (void)removed;
    if (pin == s->pinned && (!pin || want == s->pin)) {
        /* root (O25): something else (core-plan guest bind at parallel adoption) may rebind main later;
         * while pinned, re-check main's actual mask each poll and re-apply the pin if it drifted. */
        uint64_t cur = 0;
        if (!pin || se64_mainaff_get64(s->main_tid, &cur) || cur == want) { pthread_mutex_unlock(&s->lock); return 0; }
        int rr = se64_mainaff_set64(s->main_tid, &want);
        long tid = s->main_tid; pthread_mutex_unlock(&s->lock);
        fprintf(stderr, "nt64 control mainaff reapplied=%llx was=%llx tid=%ld rc=%d\n", (unsigned long long)want, (unsigned long long)cur, tid, rr);
        return !rr;
    }
    const uint64_t *m = pin ? &want : &s->full;
    int rc = se64_mainaff_set64(s->main_tid, m);
    unsigned long long mv = se64_mainaff_mask_u64(m);
    long tid = s->main_tid;
    int say = 1;
    if (!rc) { s->pinned = pin; if (pin) s->pin = want; s->fail_mask = 0; }
    else { say = s->fail_mask != mv + 1; s->fail_mask = mv + 1; }
    int need_sweeper = !rc && pin && start_sweeper && !s->sweeper;
    if (need_sweeper) s->sweeper = 1;
    pthread_mutex_unlock(&s->lock);
    if (say) fprintf(stderr, "nt64 control mainaff=%llx tid=%ld rc=%d\n", mv, tid, rc);
    if (need_sweeper) {
        pthread_t th; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&th, &a, se64_mainaff_sweeper64, s)) { pthread_mutex_lock(&s->lock); s->sweeper = 0; pthread_mutex_unlock(&s->lock); }
        pthread_attr_destroy(&a);
    }
    if (!rc && pin) se64_mainaff_sweep64(s); /* threads main created just now */
    return !rc;
}

/* driver poll (5 s, se64_nt_thread64): path from SE64_LIVECTL_FILE / _ALT like se64.nt; neither env = no-op */
static void se64_mainaff_poll64(void) {
    static const char *const names[2] = {"SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT"};
    const char *first = NULL; char path[512];
    for (unsigned i = 0; i < 2; ++i) {
        const char *p = getenv(names[i]);
        size_t n = p ? strlen(p) : 0;
        if (n < 8 || n > 480 || strcmp(p + n - 8, "se64.ctl")) continue;
        memcpy(path, p, n - 8); memcpy(path + n - 8, "se64.mainaff", 13);
        if (!access(path, F_OK)) { se64_mainaff_apply_path64(&se64_mainaff64, path, 1); return; }
        if (!first) first = p;
    }
    if (first && se64_mainaff64.pinned) se64_mainaff_apply_path64(&se64_mainaff64, NULL, 1); /* removed everywhere */
}
#endif
