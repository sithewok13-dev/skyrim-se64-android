/* R21 crashdump1: fatal-signal forensics for the SE64 driver process.
 *
 * se_crash_install64() (once, at driver start, before any guest thread) installs one handler for
 * SIGSEGV/SIGBUS/SIGILL/SIGFPE/SIGABRT (SA_SIGINFO|SA_ONSTACK; bionic gives every thread an
 * alternate signal stack, the installing thread gets one here if it has none). The handler writes
 * "SE64CRASH ..." lines with write(2) only (no stdio/malloc/locks) to fd 2 (= run/logs/driver.log):
 *   signal/code/fault address, host tid + name, pc/lr/sp/x0..x30 (x86-64 host: rip/rsp/GPRs),
 *   module+offset of pc/lr (static table from dl_iterate_phdr, refreshed outside the handler;
 *   fallback: /proc/self/maps read with open/read), the guest CPU of this thread (se_crash_cpu64:
 *   rip/rsp/gs/TEB thread id), the owner of the fault address and of every register that falls into
 *   a registered VM band / reservation / heap region / CRT arena (crashring64.h registries, read
 *   WITHOUT locks through a pipe-based fault-safe copy, all counts/indices bounded), the ring events
 *   touching those pages, the last 16 ring events.
 * Then the previous disposition is restored and the signal is chained exactly as before (the saved
 * handler, e.g. Android's debuggerd handler, is invoked with the original siginfo/ucontext; with
 * SIG_DFL a hardware fault simply re-executes, an asynchronous/abort signal is re-sent with tgkill),
 * so tombstones and "killed by signal N" are unchanged. Opt-out: SE64_CRASHDUMP=0. */
#ifndef SE64_CRASHDUMP64_H
#define SE64_CRASHDUMP64_H
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <signal.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#if defined(__APPLE__)
/* Added (iOS): <ucontext.h> needs _XOPEN_SOURCE on Apple; the type is in <sys/ucontext.h> (pulled in by
 * ios_compat64.h through ios_select64.h). No <link.h>: the module table comes from dyld. */
#include <sys/ucontext.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#else
#include <ucontext.h>
#include <fcntl.h>
#include <link.h>
#endif
#include <string.h>
#include <stdlib.h>
#if !defined(__APPLE__)
#include <sys/prctl.h>
#endif
#include <sys/mman.h>
#include <errno.h>
#include <time.h>
#include <pthread.h>
#include "runtime.h"
#include "crashring64.h"

enum { SE_CD_MODS64 = 128, SE_CD_LINE64 = 768 };
typedef struct { uint64_t lo, hi, base; char name[80]; } SeCdModule64;
static SeCdModule64 se_cd_mods64[SE_CD_MODS64];
static volatile int se_cd_mod_count64;
static int se_cd_pipe64[2] = {-1, -1};
static struct sigaction se_cd_old64[65];
static int se_cd_busy64;
static char se_cd_line64[SE_CD_LINE64];
static unsigned se_cd_len64;
static const int se_cd_sigs64[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};

/* ---- output (write(2) only) ---- */
static void se_cd_flush64(void) {
    unsigned off = 0;
    while (off < se_cd_len64) { ssize_t w = write(2, se_cd_line64 + off, se_cd_len64 - off); if (w <= 0) break; off += (unsigned)w; }
    se_cd_len64 = 0;
}
static void se_cd_s64(const char *s) { while (*s) { if (se_cd_len64 >= SE_CD_LINE64 - 1) se_cd_flush64(); se_cd_line64[se_cd_len64++] = *s++; } }
static void se_cd_x64(uint64_t v) {
    char b[19]; int n = 0; b[n++] = '0'; b[n++] = 'x';
    int started = 0;
    for (int sh = 60; sh >= 0; sh -= 4) { unsigned d = (unsigned)(v >> sh) & 15; if (d || started || !sh) { started = 1; b[n++] = "0123456789abcdef"[d]; } }
    b[n] = 0; se_cd_s64(b);
}
static void se_cd_u64(uint64_t v) { char b[24]; int n = 23; b[n] = 0; do { b[--n] = (char)('0' + v % 10); v /= 10; } while (v); se_cd_s64(b + n); }
static void se_cd_nl64(void) { se_cd_s64("\n"); se_cd_flush64(); }
static void se_cd_kv64(const char *k, uint64_t v) { se_cd_s64(" "); se_cd_s64(k); se_cd_s64("="); se_cd_x64(v); }

/* ---- fault-safe copy: write(2) into our own pipe returns EFAULT instead of faulting ---- */
static int se_cd_copy64(void *dst, uint64_t src, size_t n) {
    if (se_cd_pipe64[1] < 0 || !src) return -1;
    uint8_t *d = (uint8_t *)dst;
    while (n) {
        size_t chunk = n > 4096 ? 4096 : n;
        ssize_t w = write(se_cd_pipe64[1], (const void *)(uintptr_t)src, chunk);
        if (w != (ssize_t)chunk) {
            if (w > 0) { static char sink[4096]; while (read(se_cd_pipe64[0], sink, sizeof sink) > 0) {} }
            return -1;
        }
        size_t got = 0;
        while (got < chunk) { ssize_t r = read(se_cd_pipe64[0], d + got, chunk - got); if (r <= 0) return -1; got += (size_t)r; }
        d += chunk; src += chunk; n -= chunk;
    }
    return 0;
}
static int se_cd_r64(uint64_t a, uint64_t *v) { return se_cd_copy64(v, a, 8); }
static int se_cd_r32(uint64_t a, uint32_t *v) { return se_cd_copy64(v, a, 4); }
static int se_cd_readable64(uint64_t a) { uint8_t b; return se_cd_copy64(&b, a, 1) == 0; }

/* ---- module table ---- */
#if defined(__APPLE__)
/* Added (iOS): dyld's image list instead of dl_iterate_phdr. Each image's range is the span of its
 * LC_SEGMENT_64 segments (slid; __PAGEZERO left out); base is the slide, so "name+offset" is the
 * image's own link-time address, as base = dlpi_addr gives on Linux (feed it to atos -o <image>).
 * The app's own images (not in the dyld shared cache) are listed first, so the 128 slots go to them
 * before the hundreds of system libraries. */
#ifndef MH_DYLIB_IN_CACHE
#define MH_DYLIB_IN_CACHE 0x80000000u
#endif
static int se_cd_image64(uint32_t i, int *n, int want_cache) {
    if (*n >= SE_CD_MODS64) return 1;
    const struct mach_header *h = _dyld_get_image_header(i);
    if (!h || h->magic != MH_MAGIC_64) return 0;
    if (!!(h->flags & MH_DYLIB_IN_CACHE) != want_cache) return 0;
    uint64_t slide = (uint64_t)_dyld_get_image_vmaddr_slide(i), lo = UINT64_MAX, hi = 0;
    const uint8_t *first = (const uint8_t *)h + sizeof(struct mach_header_64), *lc = first;
    for (uint32_t k = 0; k < h->ncmds; ++k) {
        const struct load_command *c = (const struct load_command *)lc;
        if ((uint64_t)(lc - first) + sizeof *c > h->sizeofcmds) break; /* stay inside the load commands */
        if (c->cmdsize < sizeof *c || (uint64_t)(lc - first) + c->cmdsize > h->sizeofcmds) break;
        if (c->cmd == LC_SEGMENT_64 && c->cmdsize >= sizeof(struct segment_command_64)) {
            const struct segment_command_64 *sg = (const struct segment_command_64 *)lc;
            if (sg->vmsize && strncmp(sg->segname, "__PAGEZERO", sizeof sg->segname) != 0) {
                uint64_t a = sg->vmaddr + slide, e = a + sg->vmsize;
                if (a < lo) lo = a;
                if (e > hi) hi = e;
            }
        }
        lc += c->cmdsize;
    }
    if (hi <= lo) return 0;
    SeCdModule64 *m = &se_cd_mods64[*n]; m->lo = lo; m->hi = hi; m->base = slide;
    const char *name = _dyld_get_image_name(i);
    if (!name || !name[0]) name = "[exe]";
    const char *slash = strrchr(name, '/'); if (slash && slash[1]) name = slash + 1;
    size_t k = 0; while (name[k] && k < sizeof m->name - 1) { m->name[k] = name[k]; ++k; } m->name[k] = 0;
    ++*n; return 0;
}
static void se_cd_refresh64(void) {
    static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&gate);
    int n = 0; se_cd_mod_count64 = 0;
    uint32_t count = _dyld_image_count();
    for (int pass = 0; pass < 2; ++pass)
        for (uint32_t i = 0; i < count; ++i) if (se_cd_image64(i, &n, pass)) break;
    __atomic_store_n(&se_cd_mod_count64, n, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&gate);
}
#else
static int se_cd_phdr64(struct dl_phdr_info *info, size_t size, void *opaque) {
    (void)size; int *n = (int *)opaque;
    if (*n >= SE_CD_MODS64) return 1;
    uint64_t lo = UINT64_MAX, hi = 0;
    for (int i = 0; i < info->dlpi_phnum; ++i) if (info->dlpi_phdr[i].p_type == PT_LOAD) {
        uint64_t a = info->dlpi_addr + info->dlpi_phdr[i].p_vaddr, e = a + info->dlpi_phdr[i].p_memsz;
        if (a < lo) lo = a; if (e > hi) hi = e;
    }
    if (hi <= lo) return 0;
    SeCdModule64 *m = &se_cd_mods64[*n]; m->lo = lo; m->hi = hi; m->base = info->dlpi_addr;
    const char *name = info->dlpi_name && info->dlpi_name[0] ? info->dlpi_name : "[exe]";
    const char *slash = strrchr(name, '/'); if (slash && slash[1]) name = slash + 1;
    size_t k = 0; while (name[k] && k < sizeof m->name - 1) { m->name[k] = name[k]; ++k; } m->name[k] = 0;
    ++*n; return 0;
}
static void se_cd_refresh64(void) {
    static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&gate);
    int n = 0; se_cd_mod_count64 = 0; dl_iterate_phdr(se_cd_phdr64, &n);
    __atomic_store_n(&se_cd_mod_count64, n, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&gate);
}
#endif
/* /proc/self/maps fallback for code mapped after the last refresh */
static int se_cd_maps64(uint64_t pc) {
    int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC); if (fd < 0) return 0;
    static char buf[4096]; static char line[512]; unsigned ll = 0; int found = 0; ssize_t r;
    while (!found && (r = read(fd, buf, sizeof buf)) > 0) for (ssize_t i = 0; i < r && !found; ++i) {
        char ch = buf[i];
        if (ch != '\n') { if (ll < sizeof line - 1) line[ll++] = ch; continue; }
        line[ll] = 0; ll = 0;
        uint64_t lo = 0, hi = 0, off = 0; const char *p = line;
        while (*p && *p != '-') { lo = lo * 16 + (uint64_t)(*p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10); ++p; } if (*p) ++p;
        while (*p && *p != ' ') { hi = hi * 16 + (uint64_t)(*p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10); ++p; }
        if (pc < lo || pc >= hi) continue;
        if (*p) ++p; while (*p && *p != ' ') ++p; if (*p) ++p; /* perms */
        while (*p && *p != ' ') { off = off * 16 + (uint64_t)(*p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10); ++p; }
        const char *path = p; int sp = 0; while (*path && sp < 3) { if (*path == ' ') { ++sp; while (*path == ' ') ++path; } else ++path; }
        const char *slash = strrchr(path, '/'); if (slash && slash[1]) path = slash + 1;
        se_cd_s64(path[0] ? path : "[anon]"); se_cd_s64("+"); se_cd_x64(pc - lo + off); se_cd_s64("(maps)"); found = 1;
    }
    close(fd); return found;
}
static void se_cd_where64(uint64_t pc) {
    int n = __atomic_load_n(&se_cd_mod_count64, __ATOMIC_ACQUIRE);
    if (n > SE_CD_MODS64) n = SE_CD_MODS64;
    for (int i = 0; i < n; ++i) if (pc >= se_cd_mods64[i].lo && pc < se_cd_mods64[i].hi) {
        se_cd_s64(se_cd_mods64[i].name); se_cd_s64("+"); se_cd_x64(pc - se_cd_mods64[i].base); return;
    }
    if (!se_cd_maps64(pc)) se_cd_s64("?");
}

/* ---- owner lookup (lock-free, bounded, fault-safe) ---- */
static int se_cd_owner64(uint64_t a, uint64_t *guest) { /* appends to the current line; returns 1 when something owns/brackets a;
    *guest = the guest address of a (native views of a reservation/arena/region are translated back) */
    *guest = a;
    for (int k = 0; k < SE_CRASH_REGS64; ++k) {
        SeCrashVmDesc64 d = se_crash_regs64.vm[k];
        if (!d.obj || d.r_stride > 256 || d.s_stride != 16) continue;
        uint64_t o = (uint64_t)(uintptr_t)d.obj, base, size, blocks; uint32_t count;
        if (se_cd_r64(o + d.base, &base) || se_cd_r64(o + d.size, &size) || se_cd_r64(o + d.blocks, &blocks) || se_cd_r32(o + d.count, &count)) continue;
        if (count > (1u << 20)) count = 1u << 20;
        for (uint32_t i = 0; i < count; ++i) {
            uint8_t r[256]; if (se_cd_copy64(r, blocks + (uint64_t)i * d.r_stride, d.r_stride)) break;
            uint64_t rb, rs, rc, rn, sp; uint32_t sc;
            memcpy(&rb, r + d.r_base, 8); memcpy(&rs, r + d.r_size, 8); memcpy(&rc, r + d.r_committed, 8);
            memcpy(&rn, r + d.r_native, 8); memcpy(&sp, r + d.r_spans, 8); memcpy(&sc, r + d.r_span_count, 4);
            uint64_t off;
            if (a >= rb && a - rb < rs) off = a - rb; else if (rn && a >= rn && a - rn < rs) off = a - rn; else continue;
            uint64_t page = off & ~UINT64_C(4095); int committed = 0;
            if (sc > (1u << 16)) sc = 1u << 16;
            for (uint32_t j = 0; j < sc; ++j) { uint64_t s[2]; if (se_cd_copy64(s, sp + (uint64_t)j * 16, 16)) break; if (page >= s[0] && page - s[0] < s[1]) { committed = 1; break; } }
            *guest = rb + off;
            se_cd_s64("vm"); se_cd_u64((uint64_t)k); se_cd_s64(" reservation"); se_cd_kv64("base", rb); se_cd_kv64("size", rs);
            se_cd_kv64("native", rn); se_cd_kv64("committed_bytes", rc); se_cd_kv64("page", rb + page);
            se_cd_s64(committed ? " state=committed" : " state=reserved/decommitted");
            se_cd_s64(se_cd_readable64((rn ? rn : rb) + page) ? " host=readable" : " host=fault");
            return 1;
        }
        if (a >= base && a - base < size) { se_cd_s64("vm"); se_cd_u64((uint64_t)k); se_cd_s64(" band"); se_cd_kv64("base", base); se_cd_kv64("size", size); se_cd_s64(" unreserved"); return 1; }
    }
    for (int k = 0; k < SE_CRASH_REGS64; ++k) {
        SeCrashHeapDesc64 d = se_crash_regs64.heap[k];
        if (!d.obj || d.t_stride > 64 || d.g_stride > 128) continue;
        uint64_t o = (uint64_t)(uintptr_t)d.obj, ab = 0, as = 0, at = 0, sl = 0, cap = 0;
        if (!se_cd_r64(o + d.a_base, &ab) && !se_cd_r64(o + d.a_size, &as) && as && a >= ab && a - ab < as) {
            se_cd_r64(o + d.a_top, &at); se_cd_r64(o + d.a_slots, &sl); se_cd_r64(o + d.a_cap, &cap);
            se_cd_s64("heap"); se_cd_u64((uint64_t)k); se_cd_s64(" arena"); se_cd_kv64("base", ab); se_cd_kv64("top", at);
            if (a - ab >= at) { se_cd_s64(" beyond-top"); return 1; }
            if (cap > (UINT64_C(1) << 26)) cap = UINT64_C(1) << 26;
            uint64_t best = 0, bclass = 0, breq = 0; int blive = -1;
            static uint8_t chunk[4032]; uint64_t per = sizeof chunk / d.t_stride;
            for (uint64_t i = 0; i < cap; i += per) {
                uint64_t n = cap - i < per ? cap - i : per;
                if (se_cd_copy64(chunk, sl + i * d.t_stride, (size_t)(n * d.t_stride))) break;
                for (uint64_t j = 0; j < n; ++j) {
                    const uint8_t *s = chunk + j * d.t_stride; uint64_t sa, rq; uint32_t cl, lv;
                    memcpy(&sa, s + d.t_address, 8); memcpy(&cl, s + d.t_class, 4); memcpy(&lv, s + d.t_live, 4); memcpy(&rq, s + d.t_request, 8);
                    if (!sa || cl > 40 || a < sa || a - sa >= (UINT64_C(16) << cl)) continue;
                    if (blive < 1) { best = sa; bclass = cl; breq = rq; blive = lv ? 1 : 0; }
                }
            }
            if (blive < 0) se_cd_s64(" block=none");
            else { se_cd_kv64("block", best); se_cd_kv64("size", UINT64_C(16) << bclass); se_cd_kv64("request", breq); se_cd_kv64("offset", a - best); se_cd_s64(blive ? " state=live" : " state=tombstone(freed)"); }
            return 1;
        }
        uint64_t regions = o + d.regions, cnt = 0;
        if (se_cd_r64(o + d.count, &cnt)) continue;
        if (cnt > 4096) cnt = 4096;
        for (uint64_t i = 0; i < cnt; ++i) {
            uint8_t g[128]; if (se_cd_copy64(g, regions + i * d.g_stride, d.g_stride)) break;
            uint64_t gb, gs, gd; memcpy(&gb, g + d.g_base, 8); memcpy(&gs, g + d.g_size, 8); memcpy(&gd, g + d.g_data, 8);
            if ((a >= gb && a - gb < gs) || (gd && a >= gd && a - gd < gs)) {
                if (!(a >= gb && a - gb < gs)) *guest = gb + (a - gd);
                se_cd_s64("heap"); se_cd_u64((uint64_t)k); se_cd_s64(" region"); se_cd_kv64("index", i); se_cd_kv64("base", gb); se_cd_kv64("size", gs); se_cd_kv64("data", gd);
                return 1;
            }
        }
    }
    return 0;
}

/* ---- ring ---- */
static const char *se_cd_opname64(uint32_t op) {
    switch (op) { case SE_CRASH_OP_RESERVE64: return "RESERVE"; case SE_CRASH_OP_COMMIT64: return "COMMIT"; case SE_CRASH_OP_DECOMMIT64: return "DECOMMIT";
    case SE_CRASH_OP_RELEASE64: return "RELEASE"; case SE_CRASH_OP_AFREE64: return "ARENA_FREE"; case SE_CRASH_OP_AREUSE64: return "ARENA_REUSE"; }
    return "?";
}
static void se_cd_event64(const char *tag, const SeCrashEvent64 *e) {
    se_cd_s64("SE64CRASH ev "); se_cd_s64(tag); se_cd_s64(" #"); se_cd_u64(e->seq); se_cd_s64(" op="); se_cd_s64(se_cd_opname64(e->op));
    se_cd_kv64("addr", e->address); se_cd_kv64("size", e->size); se_cd_s64(" tid="); se_cd_u64(e->tid); se_cd_kv64("stamp", e->stamp); se_cd_nl64();
}
static int se_cd_slot64(uint64_t seq, SeCrashEvent64 *out) { /* seq = 1-based event number */
    const SeCrashEvent64 *e = &se_crash_ring64.e[(seq - 1) & (SE_CRASH_RING64 - 1)];
    uint64_t s1 = __atomic_load_n(&e->seq, __ATOMIC_ACQUIRE);
    SeCrashEvent64 c; c.address = e->address; c.size = e->size; c.stamp = e->stamp; c.op = e->op; c.tid = e->tid;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (s1 != seq || __atomic_load_n(&e->seq, __ATOMIC_RELAXED) != seq) return 0;
    c.seq = seq; *out = c; return 1;
}
static unsigned se_cd_ring_match64(const char *tag, uint64_t a, unsigned budget) {
    uint64_t head = __atomic_load_n(&se_crash_ring64.head, __ATOMIC_ACQUIRE), lo = head > SE_CRASH_RING64 ? head - SE_CRASH_RING64 : 0;
    uint64_t page = a & ~UINT64_C(4095); unsigned shown = 0;
    for (uint64_t s = head; s > lo && shown < budget; --s) { SeCrashEvent64 e;
        if (!se_cd_slot64(s, &e)) continue;
        if (e.address < page + 4096 && page < e.address + e.size) { se_cd_event64(tag, &e); ++shown; }
    }
    return shown;
}

/* ---- the handler ---- */
static void se_cd_handler64(int sig, siginfo_t *info, void *ctx) {
    int saved_errno = errno;
    if (__atomic_exchange_n(&se_cd_busy64, 1, __ATOMIC_ACQ_REL)) {
        /* another thread is dumping: give it time, then chain (the process is going down anyway) */
        for (int i = 0; i < 100 && __atomic_load_n(&se_cd_busy64, __ATOMIC_ACQUIRE) == 1; ++i) { struct timespec t = {0, 20000000}; nanosleep(&t, NULL); }
    } else {
        ucontext_t *uc = (ucontext_t *)ctx; uint64_t x[31] = {0}, pc = 0, sp = 0, lr = 0; int nx = 0;
#if defined(__APPLE__) && defined(__aarch64__)
        /* Added (iOS): Darwin's uc_mcontext is a pointer (__ss.__x[0..28], __fp, __lr, __sp, __pc), read
         * through the ios_compat64.h helpers; x29/x30 read as 0 where the thread state is opaque (arm64e). */
        for (int i = 0; i < 31; ++i) { const uint64_t *r = se_compat_uc_reg(uc, (unsigned)i); x[i] = r ? *r : 0; }
        pc = (uint64_t)se_compat_uc_pc(uc); sp = (uint64_t)se_compat_uc_sp(uc); lr = x[30]; nx = 31;
#elif defined(__APPLE__) && defined(__x86_64__)
        /* Added (iOS simulator on Intel): the same 16 registers, in the Linux order below. Not compiled by the
         * CI check (its simulator target is arm64 only), so this branch is untested. */
        const _STRUCT_X86_THREAD_STATE64 *ts = &uc->uc_mcontext->__ss;
        x[0] = ts->__rax; x[1] = ts->__rcx; x[2] = ts->__rdx; x[3] = ts->__rbx; x[4] = ts->__rsp; x[5] = ts->__rbp; x[6] = ts->__rsi; x[7] = ts->__rdi;
        x[8] = ts->__r8; x[9] = ts->__r9; x[10] = ts->__r10; x[11] = ts->__r11; x[12] = ts->__r12; x[13] = ts->__r13; x[14] = ts->__r14; x[15] = ts->__r15;
        pc = ts->__rip; sp = x[4]; nx = 16;
        if (se_cd_r64(sp, &lr)) lr = 0;
#elif defined(__aarch64__)
        for (int i = 0; i < 31; ++i) x[i] = uc->uc_mcontext.regs[i];
        pc = uc->uc_mcontext.pc; sp = uc->uc_mcontext.sp; lr = x[30]; nx = 31;
#elif defined(__x86_64__)
        static const int map[16] = {13, 14, 12, 11, 15, 10, 9, 8, 0, 1, 2, 3, 4, 5, 6, 7}; /* glibc REG_* indices (no _GNU_SOURCE needed) */
        for (int i = 0; i < 16; ++i) x[i] = (uint64_t)uc->uc_mcontext.gregs[map[i]];
        pc = (uint64_t)uc->uc_mcontext.gregs[16]; sp = x[4]; nx = 16;
        if (se_cd_r64(sp, &lr)) lr = 0; /* x86: [rsp] is the return address only at a call boundary */
#endif
        uint64_t fault = info ? (uint64_t)(uintptr_t)info->si_addr : 0;
#if defined(__APPLE__)
        char name[17] = {0}; (void)se_compat_thread_name(name, sizeof name); /* Added (iOS): pthread_getname_np */
#else
        char name[17] = {0}; prctl(PR_GET_NAME, name, 0, 0, 0);
#endif
        se_cd_s64("SE64CRASH begin sig="); se_cd_u64((uint64_t)sig); se_cd_s64(" code="); se_cd_u64((uint64_t)(info ? (uint32_t)info->si_code : 0));
        se_cd_kv64("fault", fault); se_cd_s64(" tid="); se_cd_u64((uint64_t)SE64_OS_GETTID()); se_cd_s64(" thread="); se_cd_s64(name); se_cd_nl64();
        se_cd_s64("SE64CRASH pc="); se_cd_x64(pc); se_cd_s64(" "); se_cd_where64(pc);
        se_cd_s64(" lr="); se_cd_x64(lr); se_cd_s64(" "); se_cd_where64(lr); se_cd_kv64("sp", sp); se_cd_nl64();
#if defined(__x86_64__)
        static const char *const xn[16] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"};
#endif
        for (int i = 0; i < nx; ++i) {
            if (i % 4 == 0) se_cd_s64("SE64CRASH regs");
#if defined(__x86_64__)
            se_cd_s64(" "); se_cd_s64(xn[i]); se_cd_s64("="); se_cd_x64(x[i]);
#else
            se_cd_s64(" x"); se_cd_u64((uint64_t)i); se_cd_s64("="); se_cd_x64(x[i]);
#endif
            if (i % 4 == 3 || i == nx - 1) se_cd_nl64();
        }
        void *cpu = se_crash_cpu64;
        se_cd_s64("SE64CRASH guest"); se_cd_kv64("cpu", (uint64_t)(uintptr_t)cpu);
        if (cpu) {
            uint64_t c = (uint64_t)(uintptr_t)cpu, rip = 0, rsp = 0, gs = 0, steps = 0, tid = 0;
            se_cd_r64(c + offsetof(SeCpu, rip), &rip); se_cd_r64(c + offsetof(SeCpu, r) + 4 * 8, &rsp);
            se_cd_r64(c + offsetof(SeCpu, gs_base), &gs); se_cd_r64(c + offsetof(SeCpu, steps), &steps);
            se_cd_kv64("rip_last_sync", rip); se_cd_kv64("rsp_last_sync", rsp); se_cd_kv64("gs", gs); se_cd_kv64("steps", steps);
            if (gs && !se_cd_r64(gs + 0x48, &tid)) { se_cd_s64(" teb_tid="); se_cd_u64(tid); }
        } else se_cd_s64(" (no NT call-out seen on this thread)");
        se_cd_nl64();
        se_cd_s64("SE64CRASH owner fault "); se_cd_x64(fault); se_cd_s64(": "); uint64_t gfault = fault, gx[31] = {0}; if (!se_cd_owner64(fault, &gfault)) se_cd_s64("unowned"); se_cd_nl64();
        int owned[31] = {0};
        for (int i = 0; i < nx && i < 29; ++i) {
            se_cd_s64("SE64CRASH owner ");
#if defined(__x86_64__)
            se_cd_s64(xn[i]);
#else
            se_cd_s64("x"); se_cd_u64((uint64_t)i);
#endif
            se_cd_s64(" "); se_cd_x64(x[i]); se_cd_s64(": ");
            if (se_cd_owner64(x[i], &gx[i])) { owned[i] = 1; se_cd_nl64(); } else se_cd_len64 = 0; /* drop unowned register lines */
        }
        uint64_t head = __atomic_load_n(&se_crash_ring64.head, __ATOMIC_ACQUIRE);
        se_cd_s64("SE64CRASH ring events="); se_cd_u64(head); se_cd_nl64();
        se_cd_ring_match64("fault", gfault, 32);
        for (int i = 0; i < nx && i < 29; ++i) if (owned[i]) {
            int dup = 0; for (int j = 0; j < i; ++j) if (owned[j] && (gx[j] & ~UINT64_C(4095)) == (gx[i] & ~UINT64_C(4095))) dup = 1;
            if (!dup && (gx[i] & ~UINT64_C(4095)) != (gfault & ~UINT64_C(4095))) {
                char tag[8] = "x"; unsigned v = (unsigned)i; if (v >= 10) { tag[1] = (char)('0' + v / 10); tag[2] = (char)('0' + v % 10); } else tag[1] = (char)('0' + v);
                se_cd_ring_match64(tag, gx[i], 8);
            }
        }
        { uint64_t lo = head > 16 ? head - 16 : 0; for (uint64_t s = lo + 1; s <= head; ++s) { SeCrashEvent64 e; if (se_cd_slot64(s, &e)) se_cd_event64("last", &e); } }
        se_cd_s64("SE64CRASH end sig="); se_cd_u64((uint64_t)sig); se_cd_nl64();
        __atomic_store_n(&se_cd_busy64, 2, __ATOMIC_RELEASE);
    }
#ifdef SE_CRASH_MUTANT_NORERAISE
    _exit(0);
#endif
    /* chain: restore the previous disposition and hand the signal over exactly as before */
    struct sigaction old = se_cd_old64[sig];
    sigaction(sig, &old, NULL);
    errno = saved_errno;
    if ((old.sa_flags & SA_SIGINFO) && old.sa_sigaction) { old.sa_sigaction(sig, info, ctx); return; }
    if (old.sa_handler != SIG_DFL && old.sa_handler != SIG_IGN) { old.sa_handler(sig); return; }
    /* SIG_DFL: a synchronous fault re-executes and kills with the same signal; anything sent by a
     * thread/process (abort, kill, tgkill) is re-sent so the default action happens on return */
#if defined(__APPLE__)
    /* Added (iOS): no tgkill; re-send the signal to this same thread */
    if (!info || info->si_code <= 0 || sig == SIGABRT) pthread_kill(pthread_self(), sig);
#else
    if (!info || info->si_code <= 0 || sig == SIGABRT) syscall(SYS_tgkill, getpid(), (pid_t)syscall(SYS_gettid), sig);
#endif
}

/* give the calling thread an alternate signal stack if it has none (bionic threads already have one) */
static void se_crash_thread_altstack64(void) {
    stack_t cur; if (sigaltstack(NULL, &cur) == 0 && !(cur.ss_flags & SS_DISABLE) && cur.ss_sp) return;
    size_t n = 65536; void *p = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return;
    stack_t s; s.ss_sp = p; s.ss_size = n; s.ss_flags = 0; sigaltstack(&s, NULL);
}
static int se_crash_install64(void) {
    const char *e = getenv("SE64_CRASHDUMP"); if (e && e[0] == '0') return 0;
    if (se_cd_pipe64[0] < 0) {
        if (pipe(se_cd_pipe64)) return -1;
        for (int i = 0; i < 2; ++i) { fcntl(se_cd_pipe64[i], F_SETFL, O_NONBLOCK); fcntl(se_cd_pipe64[i], F_SETFD, FD_CLOEXEC); }
    }
    se_cd_refresh64();
    __atomic_store_n(&se_crash_refresh64, se_cd_refresh64, __ATOMIC_RELEASE);
    se_crash_thread_altstack64();
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = se_cd_handler64; sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (unsigned i = 0; i < sizeof se_cd_sigs64 / sizeof se_cd_sigs64[0]; ++i) sigaddset(&sa.sa_mask, se_cd_sigs64[i]);
    for (unsigned i = 0; i < sizeof se_cd_sigs64 / sizeof se_cd_sigs64[0]; ++i)
        if (sigaction(se_cd_sigs64[i], &sa, &se_cd_old64[se_cd_sigs64[i]])) return -1;
    return 1;
}
#endif
