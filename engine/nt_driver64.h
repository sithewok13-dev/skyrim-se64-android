/* Native tier (NT) embedding for the generated child driver (docs/PLAN-SE64-NATIVE-TIER.md 4.2/4.5/6.2).
 * Included by nt_driver_patch64.py right after heap64.h; requires the managed identity driver
 * (managed_identity_recipe64.py, SE64_MANAGED_BACKING64) for guest == host addresses.
 *
 * 1. Identity for host-backed guest bands: every se_heap_map() whose data != base is turned into an
 *    identity region by aliasing the host pages (memfd, MAP_SHARED) at the guest address, so host code
 *    keeps using its own pointer while guest code (Tier-0 via data==base, NT directly) sees the same
 *    bytes at the guest address. Bands that cannot be aliased are logged (nt64_identity_violation).
 * 2. Arming after the strict prefix: switch file `se64.nt` next to SE64_LIVECTL_FILE (first char '1')
 *    or SE64_NT=1; libse64native.so via dlopen (SE64_NT_LIB overrides the name). The file is polled
 *    every 15 s; '0' disables new NT entries at run time (in-flight activations finish normally).
 * 3. se64_nt_try64(): dispatch hook at the inner dispatcher; exact function entries only.
 *    Extra images (R21 se64-glm-ntredist1): the pinned redistributable guest images get their
 *    own per-image tables (same exact-entry rule, se64_nt_load_extra64 above); absent symbols
 *    keep the single-image dispatch bit for bit.
 * No guest-visible address, byte, register or import result changes. */
#ifndef SE64_NT_DRIVER64_H
#define SE64_NT_DRIVER64_H
#include <dlfcn.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <pthread.h>
#include <errno.h>
#include <stdlib.h>
#include <time.h>
#include "managed_identity64.h"
#include "crashring64.h" /* R21 crashdump1 */
#include "native_tier_table64.h"
#include "nt_turnfree_ctx64.h"
#include "nt_import_table64.h" /* se64_import_lookup64: exact switch-routed import test (ntdiag) */
#include "mainaff64.h"         /* R21 mainaff1: opt-in live main-thread affinity (run-dir switch se64.mainaff) */
#include "nt_diag64.h"         /* R21 ntdiag: WHAT holds the turn (opt-in run-dir switch se64.ntdiag) */
#if defined(__APPLE__)
#include "ios_compat64.h"      /* Added (iOS): se_compat_alias, se_compat_page_size (no memfd on Apple) */
#endif
#ifndef MFD_CLOEXEC
#define MFD_CLOEXEC 1U
#endif
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#define SE64_NT_APERTURE_LIMIT64 UINT64_C(0x4000000000) /* se_identity_start64 limit in the managed recipe */

static void se64_nt_block64(const char *why);
static int se64_nt_identity_windows64;
typedef struct { uint64_t base, len; uintptr_t host; } SeNtAlias64;
/* Fixed provider bands outside the identity aperture (MEMLAYOUT.md 1). They are created lazily, after Android has
 * mapped the Vulkan driver etc. into the same 0x7d..0x7f.. zone (device arm N1c: 0x7d10000000 was taken). Reserve
 * them PROT_NONE at the first region publication (early in main, before DXVK) so the aliases can replace our own
 * reservation later; a band that cannot be reserved keeps NT off for the whole process (decided before arming). */
typedef struct { uint64_t base, len; int reserved; } SeNtBand64;
/* (the former 0x7d.. post-prefix bands live at 0x3d.. inside the identity aperture: nt_driver_patch64.py) */
/* iOS: NT is always off there, whatever the entitlements. Arming needs the identity aperture
 * (se_identity_active64), and that is a se_direct_map64 mapping, whose span() takes only 4 KiB host pages
 * (direct_memory64.c); iOS has 16 KiB pages, so identity never comes up, the log says
 * "nt64 off reason=identity_inactive" and the game runs on Tier-0 (slower, same results). The app also points
 * SE64_NT_LIB at nothing. The Darwin code below (bands, aliases, cells) is kept compiled but is not reached on
 * iOS. If identity is ever allowed on 16 KiB hosts: these bands (0x7e30000000-0x7f40020000, about 505 GB up)
 * lie above the default iOS address limit (about 64 GB) and need the extended-virtual-addressing entitlement,
 * and se64_nt_alias64 must then refuse a new alias that shares a 16 KiB page with an earlier one at a
 * different host offset (today it only skips ranges wholly inside an earlier alias). */
static SeNtBand64 se64_nt_bands64[] = {
    {UINT64_C(0x7e30000000), 0x10000, 0}, {UINT64_C(0x7e40000000), 0x10000, 0}, {UINT64_C(0x7e60000000), 0x10000, 0},
    {UINT64_C(0x7e80000000), 0x10000, 0}, {UINT64_C(0x7f40000000), 0x20000, 0}};
static int se64_nt_bands_state64; /* 0 = not tried, 1 = all reserved, -1 = a band is unavailable */
static void se64_nt_reserve_bands64(void) {
    if (se64_nt_bands_state64) return;
    int ok = 1;
    for (unsigned i = 0; i < sizeof se64_nt_bands64 / sizeof se64_nt_bands64[0]; ++i) {
        SeNtBand64 *b = &se64_nt_bands64[i];
#if defined(__APPLE__)
        /* Added (iOS): Darwin rejects the Linux MAP_FIXED_NOREPLACE value (0x100000) with EINVAL, so reserve with
         * vm_allocate VM_FLAGS_FIXED (no replace) through se_compat_reserve_fixed. The bases and lengths are
         * multiples of 16 KiB. errno is the helper's result (EEXIST taken, ENOMEM above the address limit). */
        int err = se_compat_reserve_fixed(b->base, b->len);
        if (err) {
            ok = 0;
            fprintf(stderr, "nt64_band_unavailable base=0x%llx len=0x%llx errno=%d\n", (unsigned long long)b->base, (unsigned long long)b->len, err);
        } else b->reserved = 1;
#else
        void *p = mmap((void *)(uintptr_t)b->base, (size_t)b->len, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
        if (p == MAP_FAILED || (uintptr_t)p != b->base) {
            if (p != MAP_FAILED) munmap(p, (size_t)b->len);
            ok = 0;
            fprintf(stderr, "nt64_band_unavailable base=0x%llx len=0x%llx errno=%d\n", (unsigned long long)b->base, (unsigned long long)b->len, errno);
        } else b->reserved = 1;
#endif
    }
    se64_nt_bands_state64 = ok ? 1 : -1;
    fprintf(stderr, "nt64_bands reserved=%d\n", ok);
}
/* Early band reservation + re-exec (arm N3o 2026-11-14: all five bands were EEXIST - the 1.6 GB body bundle and the
 * other DT_NEEDED libraries landed on 0x7e3..0x7f4 in that ASLR draw, NT stayed blocked for the whole process and
 * the game ran Tier-0 at 1.24 fps). Called first thing in main() when the NT switch file asks for NT: reserve the
 * bands now; if one is taken, re-exec the driver (a fresh ASLR draw), at most 4 times (SE64_NT_REEXEC counts). */
static int se64_nt_switch64(void);
static void se64_nt_defer_open64(void); /* R21 jobloop1 */
/* ---- R21 se64-opus-bootload: opt-in background dlopen(libse64native.so) preload --------------
 * Default OFF (byte-identical to baseline). Enabled by SE64_NT_PRELOAD=1 or run-dir switch file
 * `se64.ntpreload` (first char '1'). Started at the tail of se64_nt_early_bands64() ONLY AFTER both
 * the managed identity aperture (se_identity_active64()) and all 5 fixed NT bands are reserved, so
 * the 293 MB libse64native.so (229k relocations, zero .init_array constructors) maps and relocates
 * on a background core in parallel with the 11,130-callback strict cold prefix (~2-3 s) without
 * touching guest memory or cold-prefix state. Joined strictly before reading result in se64_nt_arm_body64(). */
typedef struct {
    int started;
    pthread_t thread;
    char path[512];
    void *lib;
    char err[256];
    uint64_t dlopen_ms;
} SeNtPreload64;
static SeNtPreload64 se64_nt_preload64;
static int se64_nt_preload_on64(void) {
    const char *e = getenv("SE64_NT_PRELOAD");
    if (e && *e) return e[0] == '1' && !e[1];
    static const char *const names[2] = {"SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT"};
    for (unsigned i = 0; i < 2; ++i) {
        const char *p = getenv(names[i]);
        size_t n = p ? strlen(p) : 0;
        if (n < 8 || n > 480 || strcmp(p + n - 8, "se64.ctl")) continue;
        char path[512]; memcpy(path, p, n - 8); memcpy(path + n - 8, "se64.ntpreload", 15);
        FILE *f = fopen(path, "r"); if (!f) continue;
        char ch = 0; size_t got = fread(&ch, 1, 1, f); fclose(f);
        if (got == 1 && ch == '1') return 1;
        return 0;
    }
    return 0;
}
static uint64_t se64_nt_preload_now_ms64(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}
static void *se64_nt_preload_worker64(void *opaque) {
    SeNtPreload64 *p = (SeNtPreload64 *)opaque;
    uint64_t t0 = se64_nt_preload_now_ms64();
    void *lib = dlopen(p->path, RTLD_NOW | RTLD_LOCAL);
    p->dlopen_ms = se64_nt_preload_now_ms64() - t0;
    p->lib = lib;
    if (!lib) {
        const char *e = dlerror();
        snprintf(p->err, sizeof p->err, "%s", e ? e : "unknown");
    }
    return NULL;
}
static void se64_nt_preload_start64(void) {
    if (se64_nt_preload64.started || !se64_nt_preload_on64()) return;
    if (!se_identity_active64() || se64_nt_bands_state64 != 1) return;
    const char *name = getenv("SE64_NT_LIB");
    const char *use = (name && *name) ? name : "libse64native.so";
    size_t len = strlen(use);
    if (!len || len >= sizeof se64_nt_preload64.path) return;
    memset(&se64_nt_preload64, 0, sizeof se64_nt_preload64);
    memcpy(se64_nt_preload64.path, use, len + 1);
    if (pthread_create(&se64_nt_preload64.thread, NULL, se64_nt_preload_worker64, &se64_nt_preload64) == 0) {
        se64_nt_preload64.started = 1;
        fprintf(stderr, "nt64 preload started path=%s\n", se64_nt_preload64.path);
    }
}
static void se64_nt_preload_discard64(void) {
    if (!se64_nt_preload64.started) return;
    pthread_join(se64_nt_preload64.thread, NULL);
    se64_nt_preload64.started = 0;
    if (se64_nt_preload64.lib) { dlclose(se64_nt_preload64.lib); se64_nt_preload64.lib = NULL; }
}
static void *se64_nt_preload_take64(const char *want_path, const char **err_out) {
    if (!se64_nt_preload64.started) {
        void *lib = dlopen(want_path, RTLD_NOW | RTLD_LOCAL);
        if (!lib && err_out) *err_out = dlerror();
        return lib;
    }
    uint64_t t0 = se64_nt_preload_now_ms64();
    pthread_join(se64_nt_preload64.thread, NULL);
    uint64_t wait_ms = se64_nt_preload_now_ms64() - t0;
    se64_nt_preload64.started = 0;
    if (strcmp(se64_nt_preload64.path, want_path) != 0) {
        if (se64_nt_preload64.lib) { dlclose(se64_nt_preload64.lib); se64_nt_preload64.lib = NULL; }
        void *lib = dlopen(want_path, RTLD_NOW | RTLD_LOCAL);
        if (!lib && err_out) *err_out = dlerror();
        return lib;
    }
    void *lib = se64_nt_preload64.lib;
    se64_nt_preload64.lib = NULL;
    fprintf(stderr, "nt64 preload joined wait_ms=%llu dlopen_ms=%llu ok=%d\n",
            (unsigned long long)wait_ms, (unsigned long long)se64_nt_preload64.dlopen_ms, lib != NULL);
    if (!lib && err_out) *err_out = se64_nt_preload64.err[0] ? se64_nt_preload64.err : "preload dlopen failed";
    return lib;
}
static int (*se64_nt_execv_fn64)(const char *, char *const *) = execv;
static int se64_nt_early_bands_first_on64(void) {
    const char *e = getenv("SE64_EARLY_BANDS_FIRST");
    if (e && *e) return e[0] == '1' && !e[1];
    static const char *const names[2] = {"SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT"};
    for (unsigned i = 0; i < 2; ++i) {
        const char *p = getenv(names[i]);
        size_t n = p ? strlen(p) : 0;
        if (n < 8 || n > 480 || strcmp(p + n - 8, "se64.ctl")) continue;
        char path[512]; memcpy(path, p, n - 8); memcpy(path + n - 8, "se64.earlybands", 16);
        FILE *f = fopen(path, "r"); if (!f) continue;
        char ch = 0; size_t got = fread(&ch, 1, 1, f); fclose(f);
        if (got == 1 && ch == '1') return 1;
        return 0;
    }
    return 0;
}
static void se64_nt_bands_reexec_if_needed64(char **argv, int prebundle) {
    if (se64_nt_bands_state64 == 1) return;
    const char *rc = getenv("SE64_NT_REEXEC");
    int n = rc ? atoi(rc) : 0;
    if (n >= 4) { fprintf(stderr, "nt64_band_reexec gave_up tries=%d\n", n); return; }
#if defined(__APPLE__)
    /* Added (iOS): an app cannot re-exec itself and there is no /proc/self/exe; the reservation stays as it is
     * (the bands taken stay unavailable, NT stays off) and no retry is made. */
    (void)argv; (void)prebundle; (void)se64_nt_execv_fn64;
    fprintf(stderr, "nt64_band_reexec unsupported_on_ios\n");
    return;
#else
    for (unsigned i = 0; i < sizeof se64_nt_bands64 / sizeof se64_nt_bands64[0]; ++i) {
        if (se64_nt_bands64[i].reserved) {
            munmap((void *)(uintptr_t)se64_nt_bands64[i].base, (size_t)se64_nt_bands64[i].len);
            se64_nt_bands64[i].reserved = 0;
        }
    }
    se64_nt_bands_state64 = 0;
    char buf[16]; snprintf(buf, sizeof buf, "%d", n + 1); setenv("SE64_NT_REEXEC", buf, 1);
    if (prebundle) fprintf(stderr, "nt64_band_reexec prebundle=1 try=%d\n", n + 1);
    else fprintf(stderr, "nt64_band_reexec try=%d\n", n + 1);
    fflush(stderr);
    se64_nt_execv_fn64("/proc/self/exe", argv);
    fprintf(stderr, "nt64_band_reexec execv_failed errno=%d\n", errno);
#endif
}
/* ---- R21 se64-opus-bootload2: opt-in pre-bundle NT band reservation --------------------------
 * Default OFF (byte-identical to baseline). Enabled by SE64_EARLY_BANDS_FIRST=1 or run-dir
 * switch file `se64.earlybands` (first char '1'). Called from android/driver_exec_entry64.c
 * BEFORE dlopen(libse64bodybundle.so) maps the 1.61 GB libse64bodybaseline.so: reserves all 5
 * fixed NT provider bands (0x7e3..0x7f4) first so the kernel places the bundle around them
 * (zero ASLR collision) and any DT_NEEDED collision re-execs in ~5 ms instead of loading 1.61 GB
 * twice. Deliberately does NOT call se64_nt_defer_open64() (which must capture the 256 MiB-stack
 * guest main thread inside se64_nt_early_bands64) or se64_nt_preload_start64() (which needs
 * se_identity_active64() from se64_driver_main). */
__attribute__((used)) void se64_nt_prebundle_bands64(int argc, char **argv) {
    (void)argc;
    if (!se64_nt_early_bands_first_on64()) return;
    int pre_sw = se64_nt_switch64();
    if (pre_sw != 1 && pre_sw != 2) return;
    se64_nt_reserve_bands64();
    if (se64_nt_bands_state64 == 1) {
        fprintf(stderr, "nt64_early_bands_first reserved=1 prebundle=1\n");
        return;
    }
    se64_nt_bands_reexec_if_needed64(argv, 1);
}
static void se64_nt_early_bands64(int argc, char **argv) {
    (void)argc;
    int sw = se64_nt_switch64();
    if (sw != 1 && sw != 2) return;
    se64_nt_defer_open64(); /* R21 jobloop1 */
    se64_nt_reserve_bands64();
    if (se64_nt_bands_state64 == 1) { se64_nt_preload_start64(); return; }
    se64_nt_bands_reexec_if_needed64(argv, 0);
}
static int se64_nt_in_band64(uint64_t base, uint64_t len) {
    for (unsigned i = 0; i < sizeof se64_nt_bands64 / sizeof se64_nt_bands64[0]; ++i) {
        const SeNtBand64 *b = &se64_nt_bands64[i];
        if (b->reserved && base >= b->base && base + len <= b->base + b->len) return 1;
    }
    return 0;
}
static SeNtAlias64 se64_nt_aliases64[64];
static unsigned se64_nt_alias_count64, se64_nt_violations64;
static pthread_mutex_t se64_nt_alias_gate64 = PTHREAD_MUTEX_INITIALIZER;

#if defined(__APPLE__)
/* Added (iOS): Apple has no memfd. The guest view is made with se_compat_alias (vm_remap of the host
 * pages, shared, not copied), so guest and host addresses see the same bytes exactly as with the Linux
 * memfd pair; the host pages stay where they are and are never touched (no copy, no fd). Mappings on
 * iOS are 16 KiB pages, so the host and guest addresses must agree modulo 16 KiB and the alias covers
 * whole 16 KiB pages; a band that does not qualify, or whose guest range is taken, fails closed exactly
 * like the Linux path (logged as an identity violation by the caller, NT stays off for that band).
 * The guest view is then made read-write explicitly (vm_remap would copy the host's current protection),
 * as Linux maps it PROT_READ|PROT_WRITE; if that fails the guest range is left as fresh PROT_NONE memory and
 * the alias fails closed (-5). The log's pages= counts 4 KiB units, as on Linux (len is whole 16 KiB pages).
 * Unlike Linux, the host keeps its own anonymous mapping and the guest view shares its memory: code that
 * later replaces that host range with fresh pages (vm64.h SE_VM_DISCARD_BY_REMAP, se_compat_discard_zero,
 * se_compat_map_fixed) would split the two views, and the game would then read stale bytes at the identity
 * address. This file does not guard against it; a later change should refuse such a discard for ranges
 * listed in se64_nt_aliases64.
 * Not reached on iOS today: NT never arms there (identity needs 4 KiB host pages; see se64_nt_bands64).
 * What the game sees: nothing; no guest address, byte or result changes. */
static int se64_nt_alias64(uint64_t base, uint64_t size, uint8_t *data) {
    uintptr_t host = (uintptr_t)data;
    const uint64_t pm = (uint64_t)se_compat_page_size() - 1;
    if ((host & pm) != (base & pm) || !size || size > UINT64_MAX - pm || base > UINT64_MAX - pm - size) return -1;
    uint64_t gpage = base & ~pm, hpage = host & ~(uintptr_t)pm;
    uint64_t len = ((base + size + pm) & ~pm) - gpage;
    pthread_mutex_lock(&se64_nt_alias_gate64);
    for (unsigned i = 0; i < se64_nt_alias_count64; ++i) {
        SeNtAlias64 *a = &se64_nt_aliases64[i];
        if (gpage >= a->base && gpage + len <= a->base + a->len && hpage - a->host == gpage - a->base) {
            pthread_mutex_unlock(&se64_nt_alias_gate64); return 0; /* re-map of an aliased band (e.g. per movie) */
        }
    }
    if (se64_nt_alias_count64 >= 64) { pthread_mutex_unlock(&se64_nt_alias_gate64); return -2; }
    /* Inside the identity aperture the owner must hand out the range first; in a band, replace our own
     * reservation; outside both, the address must be free (no replace). */
    int rc;
    if (gpage + len <= SE64_NT_APERTURE_LIMIT64) {
        void *own = se_identity_alloc64(gpage, len, PROT_READ | PROT_WRITE);
        rc = own == MAP_FAILED ? EEXIST : se_compat_alias(gpage, hpage, len, 1);
    } else if (se64_nt_in_band64(gpage, len)) {
        rc = se_compat_alias(gpage, hpage, len, 1);
    } else {
        rc = se_compat_alias(gpage, hpage, len, 0);
    }
    if (!rc && mprotect((void *)(uintptr_t)gpage, (size_t)len, PROT_READ | PROT_WRITE)) {
        int e = errno;
        (void)se_compat_map_fixed(gpage, len, PROT_NONE); /* drop the view, keep the range held */
        rc = e ? e : EACCES;
    }
    if (rc) { pthread_mutex_unlock(&se64_nt_alias_gate64); return -5; }
    se64_nt_aliases64[se64_nt_alias_count64++] = (SeNtAlias64){gpage, len, hpage};
    pthread_mutex_unlock(&se64_nt_alias_gate64);
    fprintf(stderr, "nt64_identity_alias base=0x%llx size=0x%llx host=0x%llx pages=%llu\n", (unsigned long long)base,
            (unsigned long long)size, (unsigned long long)host, (unsigned long long)(len >> 12));
    return 0;
}
#else
/* Alias [data, data+size) at guest address base. 0 = identity now available at base. */
static int se64_nt_alias64(uint64_t base, uint64_t size, uint8_t *data) {
    uintptr_t host = (uintptr_t)data;
    if ((host & 4095) != (base & 4095) || !size || base > UINT64_MAX - size) return -1;
    uint64_t gpage = base & ~UINT64_C(4095), hpage = host & ~(uintptr_t)4095;
    uint64_t len = ((base + size + 4095) & ~UINT64_C(4095)) - gpage;
    pthread_mutex_lock(&se64_nt_alias_gate64);
    for (unsigned i = 0; i < se64_nt_alias_count64; ++i) {
        SeNtAlias64 *a = &se64_nt_aliases64[i];
        if (gpage >= a->base && gpage + len <= a->base + a->len && hpage - a->host == gpage - a->base) {
            pthread_mutex_unlock(&se64_nt_alias_gate64); return 0; /* re-map of an aliased band (e.g. per movie) */
        }
    }
    if (se64_nt_alias_count64 >= 64) { pthread_mutex_unlock(&se64_nt_alias_gate64); return -2; }
    int fd = (int)syscall(SYS_memfd_create, "se64nt", MFD_CLOEXEC);
    if (fd < 0 || ftruncate(fd, (off_t)len)) { if (fd >= 0) close(fd); pthread_mutex_unlock(&se64_nt_alias_gate64); return -3; }
    void *tmp = mmap(NULL, (size_t)len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (tmp == MAP_FAILED) { close(fd); pthread_mutex_unlock(&se64_nt_alias_gate64); return -4; }
    memcpy(tmp, (const void *)hpage, (size_t)len);
    /* Guest side first (fails closed without touching the host pages). Inside the identity aperture the
     * owner must hand out the range first; outside, the address must be free. */
    void *g;
    if (gpage + len <= SE64_NT_APERTURE_LIMIT64) {
        void *own = se_identity_alloc64(gpage, len, PROT_READ | PROT_WRITE);
        g = own == MAP_FAILED ? MAP_FAILED : mmap((void *)(uintptr_t)gpage, (size_t)len, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0);
    } else if (se64_nt_in_band64(gpage, len)) {
        g = mmap((void *)(uintptr_t)gpage, (size_t)len, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0); /* our reservation */
    } else {
        g = mmap((void *)(uintptr_t)gpage, (size_t)len, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED_NOREPLACE, fd, 0);
        if (g != MAP_FAILED && (uintptr_t)g != gpage) { munmap(g, (size_t)len); g = MAP_FAILED; }
    }
    if (g == MAP_FAILED) { munmap(tmp, (size_t)len); close(fd); pthread_mutex_unlock(&se64_nt_alias_gate64); return -5; }
    /* Host side: replace the host pages in place by the same shared pages (contents already copied). */
    void *h = mmap((void *)hpage, (size_t)len, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0);
    munmap(tmp, (size_t)len); close(fd);
    if (h == MAP_FAILED) { munmap(g, (size_t)len); pthread_mutex_unlock(&se64_nt_alias_gate64); return -6; }
    se64_nt_aliases64[se64_nt_alias_count64++] = (SeNtAlias64){gpage, len, hpage};
    pthread_mutex_unlock(&se64_nt_alias_gate64);
    fprintf(stderr, "nt64_identity_alias base=0x%llx size=0x%llx host=0x%llx pages=%llu\n", (unsigned long long)base,
            (unsigned long long)size, (unsigned long long)host, (unsigned long long)(len >> 12));
    return 0;
}
#endif

/* Publish-only cells (host never reads/writes them after publication): an identity copy is exact.
 * msvcp140 codecvt::id cell 0x70010014a0 (msvcp140_64.h: memset at init, then only published). */
static int se64_nt_copy_cell64(uint64_t base, uint64_t size, const uint8_t *data) {
    if (base != UINT64_C(0x70010014a0) || size != 8) return -7;
#if defined(__APPLE__)
    /* Added (iOS): no MAP_FIXED_NOREPLACE on Darwin. Take the cell's whole host page (16 KiB) at its fixed address,
     * failing if anything is there (se_compat_reserve_fixed, zero-filled), then make it read-write. The rest of
     * that page reads as zeros, as the rest of the 4 KiB page does on Linux. Not reached on iOS today: NT never
     * arms there (identity needs 4 KiB host pages; see se64_nt_bands64), so the cell stays exempt. */
    const uint64_t pm = (uint64_t)se_compat_page_size() - 1, gpage = base & ~pm;
    if (se_compat_reserve_fixed(gpage, pm + 1)) return -8;
    if (mprotect((void *)(uintptr_t)gpage, (size_t)(pm + 1), PROT_READ | PROT_WRITE)) { munmap((void *)(uintptr_t)gpage, (size_t)(pm + 1)); return -8; }
#else
    uint64_t gpage = base & ~UINT64_C(4095);
    void *g = mmap((void *)(uintptr_t)gpage, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (g == MAP_FAILED || (uintptr_t)g != gpage) return -8;
#endif
    memcpy((void *)(uintptr_t)base, data, (size_t)size);
    fprintf(stderr, "nt64_identity_copy base=0x%llx size=%llu\n", (unsigned long long)base, (unsigned long long)size);
    return 0;
}

/* Guest cells that cannot be identity-mapped on the device and whose only guest readers are kept on Tier-0 by
 * the generator (native_tier64.NONIDENTITY_DATA_SLOTS): no NT code dereferences them, so they do not block NT. */
static int se64_nt_exempt64(uint64_t base, uint64_t size) { return base == UINT64_C(0x70010014a0) && size == 8; }

static int se64_nt_heap_map64(SeCpu *c, SeHeap *h, uint64_t base, uint64_t size, uint8_t *data, int owned) {
    if (!se64_nt_bands_state64 && se_identity_active64()) se64_nt_reserve_bands64();
    if (data && (uintptr_t)data != base && se_identity_active64() && !se64_nt_exempt64(base, size)) {
        int rc = se64_nt_alias64(base, size, data);
        if (rc) rc = se64_nt_copy_cell64(base, size, data) ? rc : 0;
        if (!rc) data = (uint8_t *)(uintptr_t)base;
        else {
            unsigned n = __atomic_add_fetch(&se64_nt_violations64, 1, __ATOMIC_RELAXED);
            se64_nt_block64("identity_violation");
            if (n <= 64) fprintf(stderr, "nt64_identity_violation base=0x%llx size=0x%llx host=%p reason=%d\n",
                                 (unsigned long long)base, (unsigned long long)size, (void *)data, rc);
        }
    }
    return se_heap_map(c, h, base, size, data, owned);
}

/* Post-Map guest pointer validation (driver D3D11 Map result): the fixed window band, or an identity window
 * (native pointer outside the aperture) once identity windows are active. */
#define SE64_NT_WINDOW_BAD64(d) (!(__atomic_load_n(&se64_nt_identity_windows64, __ATOMIC_RELAXED) && (d) >= SE64_NT_APERTURE_LIMIT64) && \
    ((d) < SE_D3D11_GUEST_MAP_BASE || ((d) - SE_D3D11_GUEST_MAP_BASE) % SE_D3D11_GUEST_MAP_MAX_BYTES || \
     ((d) - SE_D3D11_GUEST_MAP_BASE) / SE_D3D11_GUEST_MAP_MAX_BYTES >= SE_D3D11_GUEST_MAP_WINDOWS))

/* ---- identity Map windows: region-table bookkeeping (device arm N1e) ----
 * With identity windows the bridge still pre-checks its band placeholder window(k) before the native Map;
 * that address is never published (the native pData is), so the placeholder check only reports overlaps.
 * DXVK reuses DISCARD slices: a new identity window may cover a stale (unmapped, still published) identity
 * window of the same native memory. The new window supersedes it (same bytes, same address); the bridge's
 * later revoke of the superseded window is then accepted exactly once. */
static unsigned se64_nt_map_logs64;
static void se64_nt_map_overlap_log64(const SeHeap *h, uint64_t guest, uint64_t bytes, const char *what) {
    for (size_t i = 0; i < h->count; ++i) {
        const SeRegion *r = &h->regions[i];
        if (guest < r->base + r->size && r->base < guest + bytes && se64_nt_map_logs64++ < 32)
            fprintf(stderr, "nt64_map_overlap what=%s guest=0x%llx bytes=0x%llx region=%zu base=0x%llx size=0x%llx "
                    "data=%p owned=%d base_count=%zu\n", what, (unsigned long long)guest, (unsigned long long)bytes, i,
                    (unsigned long long)r->base, (unsigned long long)r->size, (void *)r->data, h->owned[i], h->base_count);
    }
}
#define SE64_NT_SUPERSEDED_MAX64 256u
static struct { uint64_t base, size; uint8_t *data; } se64_nt_superseded64[SE64_NT_SUPERSEDED_MAX64];
static unsigned se64_nt_superseded_next64;
/* Removes identity windows (base == data, outside the aperture, not owned, not a base region) that overlap
 * [guest, guest+bytes). Any other overlap is left for the caller's check (it fails closed). Returns removed. */
static unsigned se64_nt_supersede64(SeHeap *h, uint64_t guest, uint64_t bytes) {
    unsigned removed = 0;
    /* R21 viewlaw1 (the O6..O9 family): the process turn does NOT exclude turn-free shared-view
     * readers (tfrace1 view law: region_gate + region_count_shared, registry scanned under the
     * rdlock). This swap-remove runs turn-held from child_d3d11_map_publish, so it must hold the
     * regions_gate wrlock like every other registry writer - otherwise a concurrent scan misses
     * the region moved from the end of the table (valid-address SE_MEMORY) and a half-copied
     * descriptor can hand out a wrong host pointer. One loop, no early return: one bracket. */
    pthread_rwlock_wrlock(&h->regions_gate);
    for (size_t i = h->base_count; i < h->count;) {
        SeRegion *r = &h->regions[i];
        if (guest < r->base + r->size && r->base < guest + bytes && r->base == (uint64_t)(uintptr_t)r->data &&
            r->base >= SE64_NT_APERTURE_LIMIT64 && !h->owned[i]) {
            unsigned s = SE64_NT_SUPERSEDED_MAX64;
            for (unsigned k = 0; k < SE64_NT_SUPERSEDED_MAX64; ++k)
                if (!se64_nt_superseded64[k].base) { s = k; break; }
            if (s == SE64_NT_SUPERSEDED_MAX64) { /* all pending: bounded by the bridge's 64 windows, never expected */
                s = se64_nt_superseded_next64++ % SE64_NT_SUPERSEDED_MAX64;
                fprintf(stderr, "nt64_map_supersede_overflow slot=%u\n", s);
            }
            se64_nt_superseded64[s].base = r->base; se64_nt_superseded64[s].size = r->size;
            se64_nt_superseded64[s].data = r->data;
            if (se64_nt_map_logs64++ < 32)
                fprintf(stderr, "nt64_map_supersede old=0x%llx size=0x%llx new=0x%llx bytes=0x%llx\n",
                        (unsigned long long)r->base, (unsigned long long)r->size, (unsigned long long)guest,
                        (unsigned long long)bytes);
            --h->count; h->regions[i] = h->regions[h->count]; h->owned[i] = h->owned[h->count];
            h->regions[h->count] = (SeRegion){0}; h->owned[h->count] = 0; ++removed;
            continue;
        }
        ++i;
    }
    se_regions_unlock64(&h->regions_gate);
    return removed;
}
static int se64_nt_superseded_take64(uint64_t guest, uint64_t bytes, uint8_t *data) {
    for (unsigned s = 0; s < SE64_NT_SUPERSEDED_MAX64; ++s)
        if (se64_nt_superseded64[s].base == guest && se64_nt_superseded64[s].size == bytes &&
            se64_nt_superseded64[s].data == data && guest) {
            se64_nt_superseded64[s].base = 0; se64_nt_superseded64[s].size = 0; se64_nt_superseded64[s].data = 0;
            return 1;
        }
    return 0;
}
/* ---- arming and dispatch ----
 * Prefix time (se64_nt_arm64): identity alias pass, dlopen, identity Map windows, poll thread.
 * Run time (poll thread, every 5 s): the switch file arms ('1') or disarms ('0') new NT entries,
 * so one session can A/B NT vs Tier-0. Any identity violation blocks NT for the process. */
static int se64_nt_armed64, se64_nt_blocked64, se64_nt_ready64;
static SeNtFn64 (*se64_nt_lookup_fn64)(uint64_t);
static uint64_t se64_nt_lo64, se64_nt_hi64, se64_nt_hits64;

/* ---- R21 jobloop1: NT entry deferral for never-returning thread loops ----
 * Device arms O13c/O14b: the JobThreads are resumed by the pool starter and enter their worker
 * loop 0x140cf7b70 (reached from the BSThread start wrapper 0x140cd287d by `call [rax+8]`, i.e.
 * through dispatch) BEFORE main arms NT (driver log: ResumeThread + child loop semaphore waits
 * precede `nt64 ready`). se64_nt_try64 then returned 0 (unarmed) and the Tier-0 body of the loop
 * runs forever: every iteration dispatches the job runner and the semaphore WaitForSingleObject
 * through the turn (~8.7k hand-offs/s in-world). The loop never returns, so arming later never
 * reaches it. Law: while arming is PENDING (early_bands saw an NT switch on main), a NON-main
 * thread dispatching a deferral target (default 0x140cf7b70; SE64_NT_DEFER_TARGETS=hex,hex,...
 * replaces the set, "0" = none) gives up the turn at that dispatch boundary (never under a live
 * import host frame), waits bounded (SE64_NT_DEFER_MS, default 60000) for the arming to finish,
 * re-takes the turn and retries NT. Timeout / arming failure = exactly today's Tier-0 dispatch.
 * Without the switch (pending never set) or after arming (armed path) nothing changes; the strict
 * prefix has no child guest instructions and main never defers. */
#define SE64_NT_DEFER_MAX64 16u
static uint64_t se64_nt_defer_targets64[SE64_NT_DEFER_MAX64];
static unsigned se64_nt_defer_count64;
static int se64_nt_defer_pending64;              /* 1: an NT switch asked for NT, arming not finished */
static int se64_nt_arm_done64;                   /* se64_nt_arm64 returned (armed or not) */
static pthread_t se64_nt_main_thread64;
static uint64_t se64_nt_defer_ms64 = 60000;
static uint64_t se64_nt_defer_waits64, se64_nt_defer_timeouts64, se64_nt_front_declines64;
/* turn release/re-take at the deferral point: bound by the driver (nt_driver_patch64.py, real
 * execution.h primitives). release: -1 error, 0 refused (held under an import frame: no wait),
 * 1 released, 2 not held (wait without a turn). acquire: -1 error (c->error set), else 0/1. */
static int (*se64_nt_defer_release_fn64)(SeCpu *);
static int (*se64_nt_defer_acquire_fn64)(SeCpu *);
static void se64_nt_defer_init64(void) {
    se64_nt_defer_count64 = 0;
    const char *e = getenv("SE64_NT_DEFER_TARGETS");
    if (!e || !*e) { se64_nt_defer_targets64[0] = UINT64_C(0x140cf7b70); se64_nt_defer_count64 = 1; }
    else while (*e && se64_nt_defer_count64 < SE64_NT_DEFER_MAX64) {
        char *end; unsigned long long v = strtoull(e, &end, 16);
        if (end == e) break;
        if (v) se64_nt_defer_targets64[se64_nt_defer_count64++] = (uint64_t)v;
        e = *end == ',' ? end + 1 : end;
        if (*end && *end != ',') break;
    }
    const char *m = getenv("SE64_NT_DEFER_MS");
    if (m && *m) se64_nt_defer_ms64 = strtoull(m, NULL, 10);
}
/* main(): called from se64_nt_early_bands64 once the switch asks for NT */
static void se64_nt_defer_open64(void) {
    se64_nt_main_thread64 = pthread_self();
    se64_nt_defer_init64();
    if (se64_nt_defer_count64) __atomic_store_n(&se64_nt_defer_pending64, 1, __ATOMIC_RELEASE);
}
static inline int se64_nt_defer_hit64(uint64_t target) {
    for (unsigned i = 0; i < se64_nt_defer_count64; ++i) if (se64_nt_defer_targets64[i] == target) return 1;
    return 0;
}
static uint64_t se64_nt_defer_now_ms64(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}
/* 1: the caller retries NT (armed now); 0: today's dispatch; -1: turn re-take failed (rc = c->error) */
static int se64_nt_defer64(SeCpu *c, uint64_t target) {
    if (!se64_nt_defer_hit64(target) || pthread_equal(pthread_self(), se64_nt_main_thread64)) return 0;
    if (!__atomic_load_n(&se64_nt_arm_done64, __ATOMIC_ACQUIRE)) {
        if (!se64_nt_defer_release_fn64 || !se64_nt_defer_acquire_fn64) return 0;
        int rel = se64_nt_defer_release_fn64(c);
        if (rel <= 0) return 0;
        uint64_t t0 = se64_nt_defer_now_ms64(), dt = 0;
        while (!__atomic_load_n(&se64_nt_arm_done64, __ATOMIC_ACQUIRE) && (dt = se64_nt_defer_now_ms64() - t0) < se64_nt_defer_ms64) {
            struct timespec ts = {0, 1000000}; nanosleep(&ts, NULL);
        }
        int done = __atomic_load_n(&se64_nt_arm_done64, __ATOMIC_ACQUIRE);
        __atomic_add_fetch(done ? &se64_nt_defer_waits64 : &se64_nt_defer_timeouts64, 1, __ATOMIC_RELAXED);
        fprintf(stderr, "nt64_defer target=0x%llx waited_ms=%llu arm_done=%d armed=%d released=%d\n", (unsigned long long)target,
                (unsigned long long)(se64_nt_defer_now_ms64() - t0), done, __atomic_load_n(&se64_nt_armed64, __ATOMIC_RELAXED), rel);
        if (rel == 1 && se64_nt_defer_acquire_fn64(c) < 0) { if (!c->error) c->error = SE_TARGET; return -1; }
    }
    return __atomic_load_n(&se64_nt_armed64, __ATOMIC_ACQUIRE) ? 1 : 0;
}
/* Dispatch front (dispatch_front64.py, applied before this patch): a published deferral target must
 * not be served from the front table - the front sits in front of the inner dispatcher's NT hook, and
 * a loop entry published by the first (pre-arm, Tier-0) thread would be served Tier-0 to every later
 * thread. Opt-in SE64_NT_FRONT_DECLINE=1 extends the decline to every NT entry while armed (targets
 * published before arming or while the switch had NT off). */
static int se64_nt_front_decline_all64 = -1;
static inline int se64_nt_front_decline64(uint64_t target) {
    int r = 0;
    if (__builtin_expect(se64_nt_defer_count64 != 0, 0) && se64_nt_defer_hit64(target)) r = 1;
    else if (__builtin_expect(se64_nt_front_decline_all64 == 1, 0) && __atomic_load_n(&se64_nt_armed64, __ATOMIC_RELAXED)
             && target >= se64_nt_lo64 && target < se64_nt_hi64) r = se64_nt_lookup_fn64(target) != 0;
    if (r) __atomic_store_n(&se64_nt_front_declines64, __atomic_load_n(&se64_nt_front_declines64, __ATOMIC_RELAXED) + 1, __ATOMIC_RELAXED);
    return r;
}

/* ---- extra NT images (R21 se64-glm-ntredist1): the pinned redistributable guest images as
 * native-tier code (native_tier64.py --extra-image; d3dx9_42.dll at 0x180000000,
 * X3DAudio1_7.dll at 0x400000). Their functions are dispatched by the SAME rule as the main
 * image (exact entries only), through a second range/table per image the dlopen'd library
 * exports as se_nt_extra_images64 (absent in every older library = exactly today's dispatch).
 * The driver copies and validates the descriptors at arming: count bounded, ranges non-empty,
 * sorted, non-overlapping and disjoint from the main table range; any violation ignores that
 * image (logged), never dispatches into it. Guest identity of the image pages is the same law
 * as every other band (se64_nt_heap_map64 aliases child_redist_jump's lazy mapping), so NT
 * code reads/writes the same bytes Tier-0 does; the mapping stays lazy - the first import call
 * still maps the image under the turn exactly as before. */
#define SE64_NT_EXTRA_MAX64 4
static SeNtImage64 se64_nt_extra64[SE64_NT_EXTRA_MAX64]; /* lo/hi/lookup, validated copies */
static unsigned se64_nt_extra_count64, se64_nt_extra_hits64;
static void se64_nt_load_extra64(void *lib, uint64_t lo, uint64_t hi) {
    const SeNtImage64 *imgs = (const SeNtImage64 *)dlsym(lib, "se_nt_extra_images64");
    const unsigned *cnt = (const unsigned *)dlsym(lib, "se_nt_extra_image_count64");
    if (!imgs || !cnt || !*cnt) return; /* single-image library: nothing changes */
    unsigned n = *cnt, taken = 0;
    for (unsigned i = 0; i < n && taken < SE64_NT_EXTRA_MAX64; ++i) {
        const SeNtImage64 *s = &imgs[i];
        if (!s->lo || s->hi <= s->lo || !s->lookup) { fprintf(stderr, "nt64_extra_ignore idx=%u reason=range\n", i); continue; }
        if (taken && se64_nt_extra64[taken - 1].hi > s->lo) { fprintf(stderr, "nt64_extra_ignore idx=%u reason=overlap\n", i); continue; }
        if (!(s->hi <= lo || s->lo > hi)) { fprintf(stderr, "nt64_extra_ignore idx=%u reason=main_overlap\n", i); continue; }
        se64_nt_extra64[taken++] = *s;
    }
    __atomic_store_n(&se64_nt_extra_count64, taken, __ATOMIC_RELEASE);
    for (unsigned i = 0; i < taken; ++i)
        fprintf(stderr, "nt64_extra image=%u lo=0x%llx hi=0x%llx\n", i,
                (unsigned long long)se64_nt_extra64[i].lo, (unsigned long long)se64_nt_extra64[i].hi);
}
/* Exact-entry lookup over the validated extra images (called only on a main-range miss with
 * se64_nt_extra_count64 > 0). Linear scan: at most SE64_NT_EXTRA_MAX64 disjoint ranges. */
static SeNtFn64 se64_nt_extra_lookup64(uint64_t target) {
    unsigned n = __atomic_load_n(&se64_nt_extra_count64, __ATOMIC_ACQUIRE);
    for (unsigned i = 0; i < n; ++i)
        if (target >= se64_nt_extra64[i].lo && target < se64_nt_extra64[i].hi) return se64_nt_extra64[i].lookup(target);
    return 0;
}
static void se64_nt_block64(const char *why) {
    if (!__atomic_exchange_n(&se64_nt_blocked64, 1, __ATOMIC_RELAXED))
        fprintf(stderr, "nt64 blocked reason=%s\n", why);
    __atomic_store_n(&se64_nt_armed64, 0, __ATOMIC_RELEASE);
}

/* ---- phase 5 (plan 4.10/6): parallel NT. se64.nt = "2" at arming: NT code runs WITHOUT the process turn; the
 * turn becomes the legacy lock around everything non-NT (dispatch, Tier-0 bodies, imports). The driver provides
 * enter/leave (defined after execution.h, nt_driver_patch64.py) and hands them to the NT library. Experimental:
 * memory ordering stays the NT default until the TSO mapping lands (tso1). */
static int se64_nt_parallel64;
/* Per-thread count of NT-initiated call-outs (se_call / tail dispatch from NT code) currently on this host stack.
 * The dispatch hook releases the turn around an NT activation only at nesting 0 (thread procedures, the main loop):
 * guest callbacks reached from inside an import (EH filters/funclets, qsort comparators, WndProc ...) keep running
 * under the turn, because the import's host frames below them still own driver state (device arm N3: the
 * thread-name RaiseException filter deadlocked when the hook released the turn inside it).
 * Weak-shared through nt_turnfree_block64.h (R21 par3 step 2): the turn-free blocking protocol and the
 * phase-5.2 stress harness read the same counter to exclude call-out frames from the tf context. */
#include "nt_turnfree_block64.h"
/* driver primitives (no counting): acquire 1/0/-1 (acquired / already held / error), release 1/0/-1,
 * quantum(eager): at a quantum boundary release the turn when no host import/provider frame is live
 * below (the driver impl reads the turn's import_depth - R21 livelock1, arms N3d7/N3n: NT activations
 * re-entered through plain GUEST dispatch call-outs must offer the turn, while callbacks reached from
 * imports keep it, whatever the call-out nesting) AND someone waits, else re-arm the quantum; eager=1
 * is the '2e' outermost-call-out-leave request, which keeps its pre-livelock1 unconditional shape. */
static int (*se64_nt_turn_acquire_fn64)(SeCpu *);
static int (*se64_nt_turn_release_fn64)(SeCpu *);
static int (*se64_nt_turn_quantum_fn64)(SeCpu *, int);
static void se64_nt_set_turn_impl64(int (*acquire)(SeCpu *), int (*release)(SeCpu *), int (*quantum)(SeCpu *, int)) {
    se64_nt_turn_acquire_fn64 = acquire; se64_nt_turn_release_fn64 = release; se64_nt_turn_quantum_fn64 = quantum;
}
/* R21 d3dtf1: turn-free D3D11/DXGI bridge route (se64.nt 'b'). After the turn hook declarations because
 * se64_bridge_burst_fix64 re-takes the turn through them; the route itself lives in the derived driver
 * (it needs bridge_lock / the guest bridge dispatch, both declared later in the driver text). */
#include "nt_bridge_tf64.h"
/* ---- R21 se64-opus-turn3: 'l' = LAZY CALL-OUT ACQUIRE (se64.nt "2...l", needs 'b') ------------------
 * Device evidence (Odin o19, '2abwq12', ntdiag census): a JobThread enters the turn ~940 times/s;
 * ~42 % of those acquisitions are call-outs (se_call / tail dispatch / their dispatcher route) whose
 * target is a DIRECT|TURNFREE import row - GetCurrentThreadId (tail jmp [IAT] + call [reg]), Release-
 * Semaphore, fmodf, strncmp, TlsGetValue, QPC, memcpy/memset - reached from an NT site the generator
 * could not bind directly. The enter hook takes the turn BEFORE the target is known, so a row that
 * needs no turn costs a FIFO admission plus a lazily held quantum, and every such hold is time main
 * waits behind (o19: JobThreads 5.6 s of main's 10.1 s held_for_main per 60 s).
 *
 * Letter 'l' turns the not-held call-out into the existing d3dtf burst state instead of acquiring:
 * the burst state means exactly "this thread does NOT hold the turn; a pending call-out was not
 * acquired; the next boundary that needs the turn re-takes it" (nt_bridge_tf64.h), and every
 * re-take boundary of that law applies unchanged: the dispatcher-top gate re-takes for every
 * target the route does not serve (se64_bridge_burst_fix64), every non-turn-free direct-import
 * wrapper re-takes first (WRAPPER_FIX), the activation end re-takes (se64_nt_try64), a parked Map
 * re-takes. The ONE addition is the route below, which the derived driver calls at the head of
 * se64_bridge_tf_route64 (lazyco_driver_patch64.py): in the burst state a DIRECT|TURNFREE row is
 * served right there, turn-free - exactly what an NT direct site does with the turn dropped (the
 * row's TURNFREE contract, proven by the tfrace2 import net: no registry write, no callback, no
 * raise, no per-dispatch duty the wrapper does not provide), and the burst goes on. Everything
 * else is byte-identical: letter absent = no defer = today's acquire; patch absent = the letter
 * is refused (bound flag), so an unpatched driver never defers. */
static int se64_nt_lazyco64;       /* 'l' armed (live, 5 s poll like 'b') */
static int se64_nt_lazyco_bound64; /* set by the derived driver's constructor (the route call exists) */
static int se64_nt_lazyco_refused64; /* one refusal line per process */
static struct { uint64_t defers, serves, wskips; } se64_nt_lazyco_stats64;
/* handed to the NT library. LAZY release (device arm N3b: a turn round-trip per call-out made main ~16x slower):
 * NT code runs holding the turn; a call-out (se_call / tail dispatch) only makes sure the turn is held and KEEPS it
 * afterwards; the turn is given up only at a quantum boundary (NT back-edge poll) when another CPU waits, and only
 * when no host import/provider frame is live below (R21 livelock1, arms N3d7/N3n: the driver impl reads the turn's
 * import_depth). Guest callbacks reached from an import never release (device arm N3 RaiseException filter
 * deadlock), whatever the call-out nesting: every import host frame below an NT activation pins import_depth > 0. */
/* Call-out SITE census (arm N3r: JobThreads take the turn ~36k times/s each for 1-4 us call-outs; the ntdiag
 * import key is not a reliable "why"). Only while se64.ntdiag is on: every turn-bound NT call-out (se_call,
 * tail dispatch, Tier-2 import) counts its guest call site (C->rip = the transferring instruction) and whether it
 * had to ACQUIRE the turn (r == 1) or found it lazily held (r == 0). Every 60 s one thread prints the top 64 sites
 * by count (`ntcosite rank= pc= n= acq=`) and clears the table. Off: one relaxed load (se_ntdiag_on). */
#define SE64_NT_COSITE64 4096u
static uint64_t se64_nt_cosite_pc64[SE64_NT_COSITE64], se64_nt_cosite_n64[SE64_NT_COSITE64],
    se64_nt_cosite_acq64[SE64_NT_COSITE64], se64_nt_cosite_last64, se64_nt_cosite_lost64;
__attribute__((noinline, cold))
static void se64_nt_cosite_note64(uint64_t pc, int acquired) {
    uint64_t h = (pc * UINT64_C(0x9E3779B97F4A7C15)) >> 52;
    for (unsigned p = 0; p < 32; ++p) {
        unsigned i = (unsigned)((h + p) & (SE64_NT_COSITE64 - 1));
        uint64_t cur = __atomic_load_n(&se64_nt_cosite_pc64[i], __ATOMIC_RELAXED);
        if (!cur) {
            uint64_t z = 0;
            cur = __atomic_compare_exchange_n(&se64_nt_cosite_pc64[i], &z, pc, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED) ? pc : z;
        }
        if (cur == pc) {
            __atomic_fetch_add(&se64_nt_cosite_n64[i], 1, __ATOMIC_RELAXED);
            if (acquired > 0) __atomic_fetch_add(&se64_nt_cosite_acq64[i], 1, __ATOMIC_RELAXED);
            return;
        }
    }
    __atomic_fetch_add(&se64_nt_cosite_lost64, 1, __ATOMIC_RELAXED);
}
__attribute__((noinline, cold))
static void se64_nt_cosite_report64(void) {
    uint64_t now = se_ntdiag_now(), last = __atomic_load_n(&se64_nt_cosite_last64, __ATOMIC_RELAXED);
    if (!last) { __atomic_compare_exchange_n(&se64_nt_cosite_last64, &last, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED); return; }
    if (now - last < UINT64_C(60000000000)) return;
    if (!__atomic_compare_exchange_n(&se64_nt_cosite_last64, &last, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    uint64_t total = 0, total_acq = 0;
    for (unsigned i = 0; i < SE64_NT_COSITE64; ++i) {
        total += __atomic_load_n(&se64_nt_cosite_n64[i], __ATOMIC_RELAXED);
        total_acq += __atomic_load_n(&se64_nt_cosite_acq64[i], __ATOMIC_RELAXED);
    }
    fprintf(stderr, "ntcosite window_ms=%llu total=%llu acq=%llu lost=%llu\n", (unsigned long long)((now - last) / 1000000u),
            (unsigned long long)total, (unsigned long long)total_acq,
            (unsigned long long)__atomic_exchange_n(&se64_nt_cosite_lost64, 0, __ATOMIC_RELAXED));
    static unsigned char taken[SE64_NT_COSITE64];
    memset(taken, 0, sizeof taken);
    for (unsigned rank = 1; rank <= 64; ++rank) {
        unsigned best = SE64_NT_COSITE64; uint64_t bn = 0;
        for (unsigned i = 0; i < SE64_NT_COSITE64; ++i) {
            uint64_t n = __atomic_load_n(&se64_nt_cosite_n64[i], __ATOMIC_RELAXED);
            if (!taken[i] && n > bn) { bn = n; best = i; }
        }
        if (best == SE64_NT_COSITE64) break;
        taken[best] = 1;
        fprintf(stderr, "ntcosite rank=%u pc=0x%llx n=%llu acq=%llu\n", rank,
                (unsigned long long)__atomic_load_n(&se64_nt_cosite_pc64[best], __ATOMIC_RELAXED), (unsigned long long)bn,
                (unsigned long long)__atomic_load_n(&se64_nt_cosite_acq64[best], __ATOMIC_RELAXED));
    }
    for (unsigned i = 0; i < SE64_NT_COSITE64; ++i) {
        __atomic_store_n(&se64_nt_cosite_n64[i], 0, __ATOMIC_RELAXED);
        __atomic_store_n(&se64_nt_cosite_acq64[i], 0, __ATOMIC_RELAXED);
    }
}
/* R21 ntdiag2: the tail-dispatch call-out shape at the enter hook. nt_tail_dispatch64 pushes its
 * return prediction BEFORE the enter hook: {guest_return = ra = [rsp0], guest_rsp_after = rsp0+8}
 * with the target entering at rsp = rsp0 - both terms true by construction, so the conjunction
 * identifies the tail. A plain se_call fires the hook BEFORE pushing, so its top prediction is an
 * outer frame's: the test then matches only a leaf se_call issued at the caller's own frame base
 * with the outer prediction still live (both terms are then the outer call's own values) - such a
 * call is misfiled as tail: same key, coarser kind, time never lost (documented residual).
 * [rsp] is read side-effect-free through the region table (the retsite census law). */
static inline int se64_nt_callout_is_tail64(const SeCpu *c) {
    if (!c || !c->regions || !c->return_prediction_depth) return 0;
    const SeReturnPrediction64 *p = &c->return_predictions[c->return_prediction_depth - 1];
    uint64_t rsp = c->r[4];
    if (p->guest_rsp_after != rsp + 8) return 0;
    for (size_t i = 0; i < c->region_count; ++i) {
        const SeRegion *r = &c->regions[i];
        if (rsp >= r->base && r->size >= 8 && rsp - r->base <= r->size - 8) {
            uint64_t ra;
            memcpy(&ra, r->data + (rsp - r->base), 8);
            return ra == p->guest_return;
        }
    }
    return 0;
}
__attribute__((noinline, cold))
static int se64_nt_callout_enter_slow64(SeCpu *c) {
    /* R21 turn3 ('l'): not held inside an NT activation -> open the burst state instead of
     * acquiring (see the block above se64_nt_lazyco64). Held (the lazy common case, 99.6 % of all
     * call-outs on o19) or outside an activation (no se64_nt_try64 re-take below) = unchanged. */
    if (__builtin_expect(__atomic_load_n(&se64_nt_lazyco64, __ATOMIC_RELAXED), 0) &&
        __atomic_load_n(&se64_bridge_tf_enabled64, __ATOMIC_RELAXED) && se64_nt_active64 && c &&
        se64_nt_tf_held64 && se64_nt_tf_held64(c) == 0) {
        se64_bridge_burst64 = 1;
        se64_bridge_tf_burst_len64 = 0;
        __atomic_fetch_add(&se64_nt_lazyco_stats64.defers, 1, __ATOMIC_RELAXED);
        return 0;
    }
    /* R21 ntdiag2: tag WHY the next acquire happens (a held turn acquires nothing and the tag
     * is cleared right after - it can never leak into a later acquire). The call-out's own first
     * transfer (try64 dispatch / direct-import wrapper entry) classifies the pending era. */
    if (__builtin_expect(se_ntdiag_on(), 0)) se_ntdiag_tag_callout64(c ? c->rip : 0, se64_nt_callout_is_tail64(c));
    int r = se64_nt_turn_acquire_fn64(c);
    if (__builtin_expect(se_ntdiag_on(), 0)) se_ntdiag_tag_clear64();
    if (r < 0) --se64_nt_callout_nest64;
    if (se_ntdiag_on() && c) { se64_nt_cosite_note64(c->rip, r); se64_nt_cosite_report64(); }
    return r;
}
__attribute__((noinline, cold))
static int se64_nt_callout_enter_skip_slow64(void) {
    if (se64_routefast_on64())
        se64_bridge_tf_batch64.enter_skips++;
    else
        SE_BRIDGE_TF_ADD64(enter_skips);
    return 0;
}
/* R21 se64-opus-routefast: fast call-out enter when caller already verified se64_routefast_on64()==1
 * (zero atomic ldadd, zero redundant routefast_state load, zero callee-saved spills on burst skip). */
static inline __attribute__((always_inline)) int se64_nt_callout_enter_fast64(SeCpu *c) {
    ++se64_nt_callout_nest64;
    se_crash_note_cpu64(c); /* R21 crashdump1: this host thread's guest CPU for the fatal-signal dump */
    if (__builtin_expect(__atomic_load_n(&se64_bridge_tf_enabled64, __ATOMIC_RELAXED) && se64_bridge_burst64, 0)) {
        se64_bridge_tf_batch64.enter_skips++;
        return 0;
    }
    return se64_nt_callout_enter_slow64(c);
}
/* General call-out enter (used via function pointer hook from libse64native.so and non-entry paths):
 * tail-calls cold helpers so the burst-skip hot path has ZERO atomic ldadd and ZERO x19..x28 spills. */
static inline __attribute__((always_inline)) int se64_nt_callout_enter_inline64(SeCpu *c) {
    ++se64_nt_callout_nest64;
    se_crash_note_cpu64(c); /* R21 crashdump1: this host thread's guest CPU for the fatal-signal dump */
    /* R21 d3dtf1 ('2b'): the previous eligible bridge route left this thread in a turn-free burst (the
     * lazily held turn was dropped). Skip the acquire: an eligible bridge target never needs the turn,
     * and anything else re-takes it before its body runs (dispatcher hook / direct-import wrapper fix),
     * so a burst of bridge calls generates zero turn traffic instead of one FIFO ticket queue per call-out. */
    if (__builtin_expect(__atomic_load_n(&se64_bridge_tf_enabled64, __ATOMIC_RELAXED) && se64_bridge_burst64, 0)) {
        /* R21 ntdiag2: NO acquire here, so NO era opens: the burst window is attributed to
         * nobody (turn-free time is not hold time; only its dtf re-take is) */
        if (__builtin_expect(__atomic_load_n(&se64_routefast_state64, __ATOMIC_RELAXED) > 0, 1)) {
            se64_bridge_tf_batch64.enter_skips++;
            return 0;
        }
        return se64_nt_callout_enter_skip_slow64();
    }
    return se64_nt_callout_enter_slow64(c);
}
static int se64_nt_callout_enter64(SeCpu *c) {
    return se64_nt_callout_enter_inline64(c);
}
/* R21 turn3 ('l'): the dispatcher-top serve of a DIRECT|TURNFREE import row in the burst state.
 * Called by the derived driver at the head of se64_bridge_tf_route64 (the gate returns 1 for every
 * target while the burst flag is set). Returns the row's status with *handled = 1, or 0 with
 * *handled untouched (= the route's unchanged burst rules: bridge serve or burst-fix re-take).
 * The burst flag is cleared around the row call: the uniform wrapper head of the rows WITHOUT a tf
 * branch (pure rows such as GetCurrentThreadId) carries the d3dtf WRAPPER_FIX, which would re-take
 * the turn for a row that provably needs none; rows WITH a tf branch take it (se64_nt_tf_ctx64:
 * nest >= 1 and not held). After the row the burst goes on iff the turn is still not held. Guest
 * protocol = the dispatcher's own import case (`return se_imp_<thunk>(c)`): the row pops the
 * pushed return address itself; the caller (se_call / tail loop / ntbridge entry) checks it. */
__attribute__((noinline, cold))
static int se64_nt_lazyco_route_slow64(SeCpu *c, uint64_t target, int *handled) {
    const SeImportEntry64 *e = se64_import_lookup64(target);
    const uint32_t want = SE_IMP_DIRECT64 | SE_IMP_TURNFREE64;
    if (!e || !e->fn || (e->flags & want) != want) return 0;
    *handled = 1;
    se64_bridge_burst64 = 0;
    int rc = e->fn(c);
    if (!se64_nt_tf_held64 || se64_nt_tf_held64(c) == 0) se64_bridge_burst64 = 1;
    __atomic_fetch_add(&se64_nt_lazyco_stats64.serves, 1, __ATOMIC_RELAXED);
    return rc;
}
static inline __attribute__((always_inline)) int se64_nt_lazyco_route64(SeCpu *c, uint64_t target, int *handled) {
    if (__builtin_expect(target - UINT64_C(0x7001000000) >= UINT64_C(0x100000), 1)) return 0; /*ROUTEFAST:LAZYCO_BANK*/
    if (!se64_bridge_burst64 || !__atomic_load_n(&se64_nt_lazyco64, __ATOMIC_RELAXED)) return 0;
    return se64_nt_lazyco_route_slow64(c, target, handled);
}
/* R21 se64-opus-turn5 ('l', the REAL path): the burst fix of a DIRECT-import WRAPPER. The NT library
 * calls DIRECT|TURNFREE rows straight through the handed import table (se64_nt_import64 /
 * _imp_tail64 / _import_chain: NO enter hook, NO dispatcher, so se64_nt_lazyco_route64 never sees
 * them). The d3dtf WRAPPER_FIX at the head of every non-tf wrapper then re-took the turn whenever
 * such a row was called inside a turn-free burst - the main thread's d3d bridge bursts end at the
 * first memcpy/QPC/GetCurrentThreadId/TlsGetValue/fmodf/strncmp the NT code calls between two
 * bridge calls (device O20: 'l' served 0 of 1.49 M defers; burst_fixes ~8.7 k/s, mostly main).
 * The 'l' derived driver replaces that fix by this call: turnfree = the row carries
 * DIRECT|TURNFREE in se64_import_table64 (decided by the patch from the table, per wrapper).
 *   'l' armed + turnfree -> no re-take, the burst goes on: exactly the state an NT direct call of
 *       the same row runs in after a back-edge quantum drop (the row's TURNFREE contract: no
 *       registry write, no callback, no raise, no per-dispatch duty the wrapper lacks);
 *   otherwise -> the unchanged burst fix (keyed for the ntdtf census).
 * Called only with the burst flag set (the wrapper tests it first, like WRAPPER_FIX). */
static inline int se64_nt_lazyco_wrapfix64(SeCpu *c, uint64_t thunk, int turnfree) {
    if (turnfree && __atomic_load_n(&se64_nt_lazyco64, __ATOMIC_RELAXED)) {
        __atomic_fetch_add(&se64_nt_lazyco_stats64.wskips, 1, __ATOMIC_RELAXED);
        return 0;
    }
    se64_bridge_dtf_key64 = thunk;
    return se64_bridge_burst_fix64(c);
}
/* '2e' (contended-eager release, arm N3e turn profile: six JobThreads waited ~1.4 ms per short call-out behind the
 * main thread's lazily held 262,144-step quanta): when the outermost call-out returns and another CPU waits for the
 * turn, give it up NOW (the quantum impl releases iff waiters > 0); uncontended it stays lazy. Read once at arming. */
static int se64_nt_eager64;
/* Lazy-release quantum in guest steps (parallel NT): the turn re-taken for a call-out is kept for this many NT steps
 * before the back-edge poll offers it to waiters. Default 262,144 (bec2c2c1). se64.nt "2q<n>" (n = 8..20) sets 2^n,
 * read once at arming (arm N3j: each JobThread call-out kept the turn a whole 262k-step quantum, ~0.75 ms). */
static uint64_t se64_nt_quantum_steps64 = UINT64_C(262144);
__attribute__((noinline, cold))
static int se64_nt_callout_leave_eager64(SeCpu *c) {
    /* 1 = the eager '2e' release request (outermost call-out leave, nest just hit 0):
     * keeps its pre-livelock1 unconditional shape (no import_depth term) */
    return se64_nt_turn_quantum_fn64(c, 1) < 0 ? -1 : 0;
}
static inline __attribute__((always_inline)) int se64_nt_callout_leave_inline64(SeCpu *c, int acquired) {
    (void)acquired;
    if (se64_nt_callout_nest64) --se64_nt_callout_nest64;
    se_ntdiag_callout_done64(); /* R21 ntdiag2: a leaving frame ends its era's extent (no-op off);
                                 * the era itself stays: the turn is lazily kept until a real release */
    if (__builtin_expect(!se64_nt_callout_nest64 && __atomic_load_n(&se64_nt_eager64, __ATOMIC_RELAXED), 0))
        return se64_nt_callout_leave_eager64(c);
    return 0;
}
static int se64_nt_callout_leave64(SeCpu *c, int acquired) {
    return se64_nt_callout_leave_inline64(c, acquired);
}
static int se64_nt_quantum64(SeCpu *c) {
    /* 0 = an ordinary back-edge poll: the driver's impl allows the release exactly when no
     * host import/provider frame is live below (import_depth == 0), independent of call-out
     * nesting - plain guest-dispatch call-outs may release, import host frames never (N3 rule).
     * R21 ntdiag2: no poll hook anymore - the acquire hook is the only attribution boundary,
     * so there are no sticky segments to close at a back-edge. */
    return se64_nt_turn_quantum_fn64(c, 0);
}
static int se64_nt_switch64(void) {
    static const char *const names[2] = {"SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT"};
    for (unsigned i = 0; i < 2; ++i) {
        const char *p = getenv(names[i]);
        size_t n = p ? strlen(p) : 0;
        if (n < 8 || n > 480 || strcmp(p + n - 8, "se64.ctl")) continue;
        char path[512]; memcpy(path, p, n - 8); memcpy(path + n - 8, "se64.nt", 8);
        FILE *f = fopen(path, "r"); if (!f) continue;
        int ch = fgetc(f); fclose(f);
        if (ch == '0' || ch == '1' || ch == '2') return ch - '0';
    }
    const char *e = getenv("SE64_NT");
    return e && e[0] == '1' && !e[1] ? 1 : -1;
}

/* Second character of se64.nt: 'n' = keep every import on se_call (no direct import handoff at arming).
 * Read once by the import handoff; "1n"/"2n" = NT on without direct imports (A/B with one driver).
 * Parallel mode ('2') no longer disables the handoff (phase 5.2): the table's SE_IMP_TURNFREE64
 * rows are called turn-free, every other direct row under the turn hooks, everything else se_call. */
static int se64_nt_imports_disabled64(void) {
    static const char *const names[2] = {"SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT"};
    for (unsigned i = 0; i < 2; ++i) {
        const char *p = getenv(names[i]);
        size_t n = p ? strlen(p) : 0;
        if (n < 8 || n > 480 || strcmp(p + n - 8, "se64.ctl")) continue;
        char path[512]; memcpy(path, p, n - 8); memcpy(path + n - 8, "se64.nt", 8);
        FILE *f = fopen(path, "r"); if (!f) continue;
        int a = fgetc(f), b = fgetc(f); fclose(f);
        if (a == '0' || a == '1' || a == '2') return b == 'n';
    }
    return 0;
}

/* 1 if character `want` appears in the 2nd..16th character of se64.nt ('2e' = parallel + contended-eager release;
 * R21 turn3: window 7 -> 15 chars so '2abwq12l' still reads its trailing letter - strings <= 8 chars parse as before). */
static int se64_nt_switch_has64(int want) {
    static const char *const names[2] = {"SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT"};
    for (unsigned i = 0; i < 2; ++i) {
        const char *p = getenv(names[i]);
        size_t n = p ? strlen(p) : 0;
        if (n < 8 || n > 480 || strcmp(p + n - 8, "se64.ctl")) continue;
        char path[512]; memcpy(path, p, n - 8); memcpy(path + n - 8, "se64.nt", 8);
        FILE *f = fopen(path, "r"); if (!f) continue;
        int a = fgetc(f), r = 0;
        for (int k = 0; k < 15; ++k) { int ch = fgetc(f); if (ch == EOF || ch == '\n') break; if (ch == want) r = 1; } /* flags anywhere in chars 2-16 (digits never match) */
        fclose(f);
        if (a == '0' || a == '1' || a == '2') return r;
    }
    return 0;
}

/* "2q<n>": the decimal number after 'q' in the 2nd..6th character of se64.nt (0 = none). */
static int se64_nt_switch_quantum64(void) {
    static const char *const names[2] = {"SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT"};
    for (unsigned i = 0; i < 2; ++i) {
        const char *p = getenv(names[i]);
        size_t n = p ? strlen(p) : 0;
        if (n < 8 || n > 480 || strcmp(p + n - 8, "se64.ctl")) continue;
        char path[512]; memcpy(path, p, n - 8); memcpy(path + n - 8, "se64.nt", 8);
        FILE *f = fopen(path, "r"); if (!f) continue;
        char buf[17] = {0}; size_t got = fread(buf, 1, sizeof buf - 1, f); fclose(f); (void)got; /* R21 turn3: 16 chars */
        if (buf[0] != '0' && buf[0] != '1' && buf[0] != '2') return 0;
        const char *q = strchr(buf + 1, 'q'); if (!q) return 0;
        int v = 0; for (++q; *q >= '0' && *q <= '9'; ++q) v = v * 10 + (*q - '0');
        return v;
    }
    return 0;
}

/* ---- R21 se64-glm-handoff1: 'w' = cheap turn handoff (se64.nt "2w[<us>]") ----------------
 * In parallel NT every remaining turn-bound call-out pays a full contended handoff
 * (docs/SE64-30FPS-CHUNKS.md N3l: 1.2-1.8k handoffs/s, ~18 futex syscalls and ~14 sleeps
 * each on the HOST model). 'w' arms execution.h's opt-in waiter policy on the process
 * execution state: a leaving holder wakes EXACTLY the next ticket holder (no thundering
 * herd) and waiters spin a bounded adaptive budget before parking. Default (no 'w') is
 * byte-identical. "2w" = targeted wake + 20 us spin, "2w0" = targeted wake only,
 * "2w50" = 50 us. Follows the switch file LIVE like 'e'/'q' (5 s poll), so one session
 * can A/B it in-world. execution.h is included AFTER this header in the generated driver,
 * so the actual se_execution_wait_mode64 call lives behind a hook the driver installs at
 * arming (nt_driver_patch64.py); the NT library is unchanged. */
static void (*se64_nt_wait_hook64)(int, uint64_t);
/* R21 audiotf1: 'a' = turn-free XAudio2 mixing (se64.nt "2a"). The native mix
 * pass runs under the provider's audio lock only; guest seams (callbacks,
 * guest XAPO Process) borrow the worker turn for exactly the guest invocation.
 * The applier lives in the route glue (bound by nt_driver_patch64.py at the
 * audio-route anchor); NULL (no route) makes 'a' a logged no-op. */
static void (*se64_nt_audio_hook64)(int);
static int se64_nt_audio_mode64 = -1;
/* R21 audiotf2: 'v' = turn-free XAudio2 voice slots 12/16/25 (se64.nt "2abv..."). The flag lives in the
 * derived driver (audiotf_driver_patch64.py binds this pointer from a constructor); NULL = the letter is not
 * even read (an unpatched driver behaves byte-identically). */
static int *se64_nt_voice_tf_bind64;
static void (*se64_nt_voice_tf_line_fn64)(FILE *); /* status line, bound with the flag */
/* '2...m' main priority (arm N4d2): bound by nt_driver_patch64.py at arming (main turn + impl state live in
 * the injected turn impls); NULL = logged no-op. */
static void (*se64_nt_mainprio_hook64)(int);
static int se64_nt_mainprio_mode64 = -1;
/* state of the injected turn impls (main turn bound at arming; the lazy NT holder is the last NT cpu admitted by
 * the enter impl, cleared on its release) */
static struct SeExecutionTurn *se64_nt_main_turn64, *se64_nt_lazy_holder64;
static int se64_nt_mainprio64, se64_nt_main_waiting64;
static void se64_nt_mainprio_set64(int on) { __atomic_store_n(&se64_nt_mainprio64, on, __ATOMIC_RELEASE); }

static int se64_nt_wait_targeted64 = -1;
static uint64_t se64_nt_wait_spin64;
/* "w<us>": the decimal number after 'w' in the first 8 characters of se64.nt (0 = none). */
static int se64_nt_switch_wus64(void) {
    static const char *const names[2] = {"SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT"};
    for (unsigned i = 0; i < 2; ++i) {
        const char *p = getenv(names[i]);
        size_t n = p ? strlen(p) : 0;
        if (n < 8 || n > 480 || strcmp(p + n - 8, "se64.ctl")) continue;
        char path[512]; memcpy(path, p, n - 8); memcpy(path + n - 8, "se64.nt", 8);
        FILE *f = fopen(path, "r"); if (!f) continue;
        char buf[17] = {0}; size_t got = fread(buf, 1, sizeof buf - 1, f); fclose(f); (void)got; /* R21 turn3: 16 chars */
        if (buf[0] != '0' && buf[0] != '1' && buf[0] != '2') return 0;
        const char *w = strchr(buf + 1, 'w'); if (!w) return 0;
        int v = 0; for (++w; *w >= '0' && *w <= '9'; ++w) v = v * 10 + (*w - '0');
        return v;
    }
    return 0;
}
static void se64_nt_wait_apply64(int targeted, uint64_t spin_ns) {
    if (se64_nt_wait_targeted64 == (targeted ? 1 : 0) && se64_nt_wait_spin64 == spin_ns) return;
    se64_nt_wait_targeted64 = targeted ? 1 : 0;
    se64_nt_wait_spin64 = spin_ns;
    if (se64_nt_wait_hook64) se64_nt_wait_hook64(se64_nt_wait_targeted64, spin_ns);
    fprintf(stderr, "nt64 control handoff_wake=%d spin_us=%llu\n", se64_nt_wait_targeted64,
            (unsigned long long)(spin_ns / 1000u));
}

static void se64_nt_apply_switch64(void) {
    int v = se64_nt_switch64();
    if (v == 2) v = 1; /* '2' = armed + parallel (parallel itself is decided once at arming) */
    if (v != 0 && v != 1) return;
    if (v && (__atomic_load_n(&se64_nt_blocked64, __ATOMIC_RELAXED) || !__atomic_load_n(&se64_nt_ready64, __ATOMIC_ACQUIRE))) return;
    if (__atomic_exchange_n(&se64_nt_armed64, v, __ATOMIC_RELEASE) != v) fprintf(stderr, "nt64 control armed=%d\n", v);
    /* parallel mode: eager release and the lazy quantum follow the switch file LIVE (polled every 5 s), so one boot
     * with the default lazy quantum can A/B several in-world settings (arm N3j-e: eager from boot = 40k/s storm). */
    if (__atomic_load_n(&se64_nt_parallel64, __ATOMIC_ACQUIRE)) {
        (void)se64_routefast_on64(); /* emit one-time nt64 control routefast fast=1|0 */
        int e = se64_nt_switch_has64('e');
        int qn = se64_nt_switch_quantum64();
        uint64_t q = (qn >= 8 && qn <= 20) ? (UINT64_C(1) << qn) : UINT64_C(262144);
        int e0 = __atomic_exchange_n(&se64_nt_eager64, e, __ATOMIC_RELEASE);
        uint64_t q0 = __atomic_exchange_n(&se64_nt_quantum_steps64, q, __ATOMIC_RELEASE);
        if (e0 != e || q0 != q) fprintf(stderr, "nt64 control eager=%d quantum=%llu\n", e, (unsigned long long)q);
        /* R21 handoff1: 'w' follows the switch file live exactly like 'e'/'q' */
        int w = se64_nt_switch_has64('w');
        int wus = w ? se64_nt_switch_wus64() : 0;
        se64_nt_wait_apply64(w, w ? (wus > 0 ? (uint64_t)wus * 1000u : UINT64_C(20000)) : 0);
        /* R21 d3dtf1: 'b' = turn-free D3D11/DXGI bridge route, live exactly like 'e'/'q'/'w' */
        int b = se64_nt_switch_has64('b');
        int b0 = __atomic_exchange_n(&se64_bridge_tf_enabled64, b ? 1 : 0, __ATOMIC_RELEASE);
        if (b0 != (b ? 1 : 0)) fprintf(stderr, "nt64 control bridge_tf=%d\n", b ? 1 : 0);
        /* R21 audiotf2: 'v' live exactly like 'b' (only when the derived driver bound the flag) */
        if (se64_nt_voice_tf_bind64) {
            int v = se64_nt_switch_has64('v');
            int v0 = __atomic_exchange_n(se64_nt_voice_tf_bind64, v ? 1 : 0, __ATOMIC_RELEASE);
            if (v0 != (v ? 1 : 0)) fprintf(stderr, "nt64 control voice_tf=%d\n", v ? 1 : 0);
        }
        /* R21 turn3: 'l' live like 'b'. Refused unless the derived driver carries the route call
         * (bound flag) and the direct import handoff is on (the served rows are the table's
         * TURNFREE rows: with 'n' / SE64_NT_DIRECT_IMPORTS=0 NT never calls them turn-free). */
        { int l = se64_nt_switch_has64('l');
          const char *di = getenv("SE64_NT_DIRECT_IMPORTS");
          int ok = l && b && se64_nt_lazyco_bound64 && !se64_nt_imports_disabled64() && !(di && di[0] == '0' && !di[1]);
          int l0 = __atomic_exchange_n(&se64_nt_lazyco64, ok, __ATOMIC_RELEASE);
          int say = l0 != ok;
          if (!say && l && !ok && !se64_nt_lazyco_refused64) say = se64_nt_lazyco_refused64 = 1; /* refused: say it once */
          if (say) fprintf(stderr, "nt64 control lazyco=%d requested=%d bound=%d bridge_tf=%d\n", ok, l, se64_nt_lazyco_bound64, b ? 1 : 0);
        }
        /* R21 turn4: 'u' = lazy tf unblock (nt_turnfree_block64.h se64_nt_tf_unblock_lazy64), live like
         * 'b'. Parallel mode only (this block): the tf block protocol drops a turn only when parallel
         * NT armed se64_nt_turnfree_flag64; serial NT / Tier-0 never reach a skip. Independent of 'l'
         * ('l' makes the not-held call-outs that follow cheaper; without it they acquire as today). */
        { int u = se64_nt_switch_has64('u') ? 1 : 0;
          int u0 = __atomic_exchange_n(&se64_nt_tf_lazyub64, u, __ATOMIC_RELEASE);
          if (u0 != u) fprintf(stderr, "nt64 control lazyub=%d\n", u); }
        /* R21 audiotf1: 'a' follows the switch file live exactly like 'e'/'q'/'w' */
        { int a = se64_nt_switch_has64('a');
          if (a != se64_nt_audio_mode64) {
              se64_nt_audio_mode64 = a;
              if (se64_nt_audio_hook64) se64_nt_audio_hook64(a);
              else fprintf(stderr, "nt64 control turnfree_audio=%d live_route=0\n", a);
          } }
        { int m = se64_nt_switch_has64('m');
          if (m != se64_nt_mainprio_mode64) { se64_nt_mainprio_mode64 = m;
            if (se64_nt_mainprio_hook64) se64_nt_mainprio_hook64(m);
            fprintf(stderr, "nt64 control mainprio=%d bound=%d\n", m, se64_nt_mainprio_hook64 != 0); } }
    }
}

static void se64_jobwake_poll64(void);
/* R21 se64-ultratf: route-census tick (ultratf/ut_diag64.h binds it from a constructor in the derived
 * driver; NULL = not bound = byte-identical loop). Runs every 5 s on this control thread. */
static void (*se64_nt_ut_tick_fn64)(void);
/* R21 se64-tfimports: live switch tick (tfimports/tfi_driver_patch64.py binds it from a constructor in the
 * derived driver; NULL = not bound = byte-identical loop). Runs every 5 s on this control thread. */
static void (*se64_nt_tfi_tick_fn64)(void);
static void *se64_nt_thread64(void *arg) {
    (void)arg;
    for (unsigned tick = 0;; ++tick) {
        struct timespec ts = {5, 0};
        while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {}
        se64_nt_apply_switch64();
        se64_mainaff_poll64(); /* R21 mainaff1: se64.mainaff, live */
        se64_jobwake_poll64(); /* R21 jobwake1: se64.jobwake (spin=<us>, diag), live */
        se_ntdiag_apply64(); /* ntdiag: poll the run-dir switch file se64.ntdiag (5 s) */
        if (se64_nt_ut_tick_fn64) se64_nt_ut_tick_fn64(); /* R21 se64-ultratf */
        if (se64_nt_tfi_tick_fn64) se64_nt_tfi_tick_fn64(); /* R21 se64-tfimports */
        if (tick % 3 == 2)
            {fprintf(stderr, "nt64 armed=%d blocked=%d hits=%llu identity_violations=%u aliases=%u extra_images=%u extra_hits=%llu\n",
                    __atomic_load_n(&se64_nt_armed64, __ATOMIC_RELAXED), __atomic_load_n(&se64_nt_blocked64, __ATOMIC_RELAXED),
                    (unsigned long long)__atomic_load_n(&se64_nt_hits64, __ATOMIC_RELAXED), se64_nt_violations64, se64_nt_alias_count64,
                    se64_nt_extra_count64, (unsigned long long)__atomic_load_n(&se64_nt_extra_hits64, __ATOMIC_RELAXED));
            se64_bridge_tf_line64(stderr);if(se64_nt_voice_tf_line_fn64)se64_nt_voice_tf_line_fn64(stderr);
            if (__atomic_load_n(&se64_nt_lazyco64, __ATOMIC_RELAXED) || se64_nt_lazyco_stats64.defers)
                fprintf(stderr, "nt64 lazyco on=%d defers=%llu serves=%llu wskips=%llu\n", __atomic_load_n(&se64_nt_lazyco64, __ATOMIC_RELAXED),
                        (unsigned long long)__atomic_load_n(&se64_nt_lazyco_stats64.defers, __ATOMIC_RELAXED),
                        (unsigned long long)__atomic_load_n(&se64_nt_lazyco_stats64.serves, __ATOMIC_RELAXED),
                        (unsigned long long)__atomic_load_n(&se64_nt_lazyco_stats64.wskips, __ATOMIC_RELAXED));
            if (__atomic_load_n(&se64_nt_tf_lazyub64, __ATOMIC_RELAXED) || __atomic_load_n(&se64_nt_tf_lazyub_skips64, __ATOMIC_RELAXED))
                fprintf(stderr, "nt64 lazyub on=%d skips=%llu\n", __atomic_load_n(&se64_nt_tf_lazyub64, __ATOMIC_RELAXED),
                        (unsigned long long)__atomic_load_n(&se64_nt_tf_lazyub_skips64, __ATOMIC_RELAXED));} /* R21 d3dtf1: how much bridge work ran turn-free */
    }
    return NULL;
}

/* ntdiag: bind the exact import test (the table is part of this driver; nt_import_table64.h)
 * and read the run-dir switch once - the control thread above keeps polling it every 5 s. */
static int se_ntdiag_imp_probe_impl64(uint64_t thunk) { return se64_import_lookup64(thunk) != 0; }

static void se64_nt_arm_body64(SeHeap *h);
/* R21 jobloop1: every arming exit (armed or any 'nt64 off' reason) ends the deferral window */
static void se64_nt_arm_finish64(void) {
    __atomic_store_n(&se64_nt_arm_done64, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&se64_nt_defer_pending64, 0, __ATOMIC_RELEASE);
    fprintf(stderr, "nt64 defer targets=%u armed=%d waits=%llu timeouts=%llu\n", se64_nt_defer_count64,
            __atomic_load_n(&se64_nt_armed64, __ATOMIC_RELAXED), (unsigned long long)__atomic_load_n(&se64_nt_defer_waits64, __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&se64_nt_defer_timeouts64, __ATOMIC_RELAXED));
}
/* Called once after the strict prefix and the post-prefix main stack/VM/CS expansion (main holds the turn). */
static void se64_nt_arm64(SeHeap *h) {
    se64_mainaff_capture64(); /* R21 mainaff1: runs on the main guest thread (main continuation holds the turn) */
    { const char *d = getenv("SE64_NT_FRONT_DECLINE");
      int fd = d && d[0] == '1' && !d[1];
      if (!fd) {
          static const char *const fns[2] = {"SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT"};
          for (unsigned fi = 0; fi < 2 && !fd; ++fi) {
              const char *fp = getenv(fns[fi]); size_t fl = fp ? strlen(fp) : 0;
              if (fl >= 8 && fl <= 480 && !strcmp(fp + fl - 8, "se64.ctl")) {
                  char fbuf[512]; memcpy(fbuf, fp, fl - 8); memcpy(fbuf + fl - 8, "se64.ntfrontdecline", 20);
                  if (!access(fbuf, R_OK)) fd = 1;
              }
          }
      }
      se64_nt_front_decline_all64 = fd;
      fprintf(stderr, "nt64 control front_decline=%d\n", fd);
    }
    se64_nt_arm_body64(h);
    se64_nt_arm_finish64();
}
static void se64_nt_arm_body64(SeHeap *h) {
    if (!se_identity_active64()) { se64_nt_preload_discard64(); fprintf(stderr, "nt64 off reason=identity_inactive\n"); return; }
    /* Retro-alias every band published before this point; report what stays non-identity. */
    size_t bad = 0;
    pthread_mutex_lock(&h->gate);
    for (size_t i = 0; i < h->count; ++i) {
        SeRegion *r = &h->regions[i];
        if ((uintptr_t)r->data == r->base) continue;
        if (se64_nt_exempt64(r->base, r->size)) { fprintf(stderr, "nt64_identity_exempt base=0x%llx size=0x%llx\n", (unsigned long long)r->base, (unsigned long long)r->size); continue; }
        if (!se64_nt_alias64(r->base, r->size, r->data) || !se64_nt_copy_cell64(r->base, r->size, r->data)) {
            r->data = (uint8_t *)(uintptr_t)r->base; continue; /* old host pointers share the pages */
        }
        ++bad;
        fprintf(stderr, "nt64_identity_violation base=0x%llx size=0x%llx host=%p reason=prearm\n", (unsigned long long)r->base,
                (unsigned long long)r->size, (void *)r->data);
    }
    pthread_mutex_unlock(&h->gate);
    if (bad || se64_nt_violations64) se64_nt_block64("identity_prearm");
    if (se64_nt_bands_state64 != 1) se64_nt_block64("bands_unavailable");
    const char *name = getenv("SE64_NT_LIB");
    const char *use_name = name && *name ? name : "libse64native.so";
    const char *dl_err = NULL;
    void *lib = se64_nt_preload_take64(use_name, &dl_err);
    if (!lib && (!name || !*name)) {
        const char *jit_env = getenv("SE64_JIT_LIB");
        const char *jit_name = (jit_env && *jit_env) ? jit_env : "libse64jit.so";
        lib = dlopen(jit_name, RTLD_NOW | RTLD_LOCAL);
        if (lib) fprintf(stderr, "nt64 jit_fallback_loaded path=%s\n", jit_name);
    }
    if (!lib) { fprintf(stderr, "nt64 off reason=dlopen error=%s\n", dl_err ? dl_err : "unknown"); return; }
    se64_nt_lookup_fn64 = (SeNtFn64 (*)(uint64_t))dlsym(lib, "se64_nt_lookup64");
    const SeNtEntry64 *entries = (const SeNtEntry64 *)dlsym(lib, "se_nt_entries64");
    const unsigned *count = (const unsigned *)dlsym(lib, "se_nt_entry_count64");
    if (!se64_nt_lookup_fn64 || !entries || !count || !*count) { fprintf(stderr, "nt64 off reason=symbols\n"); return; }
    se64_nt_lo64 = entries[0].entry; se64_nt_hi64 = entries[*count - 1].entry + 1;
    se64_nt_load_extra64(lib, se64_nt_lo64, se64_nt_hi64);
    if (se64_nt_switch64() == 2) {
        void (*set_hooks)(int (*)(SeCpu *), int (*)(SeCpu *, int), int (*)(SeCpu *)) =
            (void (*)(int (*)(SeCpu *), int (*)(SeCpu *, int), int (*)(SeCpu *)))dlsym(lib, "se64_nt_set_turn_hooks64");
        if (set_hooks && se64_nt_turn_acquire_fn64 && se64_nt_turn_release_fn64 && se64_nt_turn_quantum_fn64) {
            set_hooks(se64_nt_callout_enter64, se64_nt_callout_leave64, se64_nt_quantum64);
            /* step-2 tf block protocol: the same impls, through linkable weak pointers, so the
             * turn-free wrapper fragments and the stress harness can drop/re-take a lazily-held
             * turn. Bound BEFORE the flag's release store: flag==1 => both bound. */
            se64_nt_tf_release64 = (int (*)(void *))se64_nt_turn_release_fn64;
            se64_nt_tf_acquire64 = (int (*)(void *))se64_nt_turn_acquire_fn64;
            __atomic_store_n(&se64_nt_parallel64, 1, __ATOMIC_RELEASE);
            __atomic_store_n(&se64_nt_turnfree_flag64, 1, __ATOMIC_RELEASE); /* rewritten wrapper guards accept turn-free CPUs */
            __atomic_store_n(&se64_nt_eager64, se64_nt_switch_has64('e'), __ATOMIC_RELEASE);
            { int qn = se64_nt_switch_quantum64(); if (qn >= 8 && qn <= 20) se64_nt_quantum_steps64 = UINT64_C(1) << qn; }
            { int w = se64_nt_switch_has64('w'); int wus = se64_nt_switch_wus64(); /* read at arming, like 'e'/'q' */
              se64_nt_wait_apply64(w, w ? (wus > 0 ? (uint64_t)wus * 1000u : UINT64_C(20000)) : 0); }
            { int a = se64_nt_switch_has64('a'); /* R21 audiotf1: read at arming; the audio route binds the hook later,
                                                  * se64_nt_apply_switch64 then flips the live provider each poll */
              if (a != se64_nt_audio_mode64) { se64_nt_audio_mode64 = a;
                if (se64_nt_audio_hook64) se64_nt_audio_hook64(a);
                else fprintf(stderr, "nt64 control turnfree_audio=%d live_route=0\n", a); } }
            { int m = se64_nt_switch_has64('m'); se64_nt_mainprio_mode64 = m;
              if (se64_nt_mainprio_hook64) se64_nt_mainprio_hook64(m);
              fprintf(stderr, "nt64 control mainprio=%d bound=%d\n", m, se64_nt_mainprio_hook64 != 0); }
            fprintf(stderr, "nt64 parallel=1 (turn = legacy lock around non-NT work; turnfree imports handed to NT) eager=%d\n",
                    se64_nt_eager64);
            fprintf(stderr, "nt64 quantum=%llu\n", (unsigned long long)se64_nt_quantum_steps64);
        } else fprintf(stderr, "nt64 parallel=0 reason=%s\n", set_hooks ? "driver_hooks" : "library_symbol");
    }
    setenv("SE64_NT_IDENTITY_WINDOWS", "1", 1); /* d3d11 bridge: Map returns the native pointer as guest address */
    __atomic_store_n(&se64_nt_identity_windows64, 1, __ATOMIC_RELEASE); /* never cleared: windows stay identity */
    se_ntdiag_imp_probe64 = se_ntdiag_imp_probe_impl64; /* ntdiag: exact switch-routed import test */
    se_ntdiag_apply64();                                /* ntdiag: run-dir switch se64.ntdiag */
    __atomic_store_n(&se64_nt_ready64, 1, __ATOMIC_RELEASE);
    se64_nt_apply_switch64();
    pthread_t th; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_create(&th, &a, se64_nt_thread64, NULL); pthread_attr_destroy(&a);
    fprintf(stderr, "nt64 ready=1 armed=%d blocked=%d functions=%u lo=0x%llx hi=0x%llx prearm_violations=%zu aliases=%u extra_images=%u\n",
            se64_nt_armed64, se64_nt_blocked64, *count, (unsigned long long)se64_nt_lo64, (unsigned long long)se64_nt_hi64, bad,
            se64_nt_alias_count64, se64_nt_extra_count64);
}

/* Dispatch TARGET census (arm N3v: after leaf/data-pointer NT the remaining ~135k turn-bound call-outs/s are
 * indirect calls/tails; which targets?): only while se64.ntdiag is on, every target reaching the inner dispatcher
 * counts (kind 1 = an NT entry reached through dispatch, 0 = not an NT entry: bridge / import thunk / Tier-0).
 * Every 60 s the top 48 by count print as `nttarget rank= t= n= nt=`. Off: one relaxed load. */
#define SE64_NT_TGT64 4096u
static uint64_t se64_nt_tgt_pc64[SE64_NT_TGT64], se64_nt_tgt_n64[SE64_NT_TGT64], se64_nt_tgt_last64, se64_nt_tgt_lost64;
static unsigned char se64_nt_tgt_nt64[SE64_NT_TGT64];
static void se64_nt_tgt_note64(uint64_t t, int is_nt) {
    uint64_t h = (t * UINT64_C(0x9E3779B97F4A7C15)) >> 52;
    for (unsigned p = 0; p < 32; ++p) {
        unsigned i = (unsigned)((h + p) & (SE64_NT_TGT64 - 1));
        uint64_t cur = __atomic_load_n(&se64_nt_tgt_pc64[i], __ATOMIC_RELAXED);
        if (!cur) {
            uint64_t z = 0;
            cur = __atomic_compare_exchange_n(&se64_nt_tgt_pc64[i], &z, t, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED) ? t : z;
        }
        if (cur == t) {
            __atomic_fetch_add(&se64_nt_tgt_n64[i], 1, __ATOMIC_RELAXED);
            __atomic_store_n(&se64_nt_tgt_nt64[i], (unsigned char)is_nt, __ATOMIC_RELAXED);
            return;
        }
    }
    __atomic_fetch_add(&se64_nt_tgt_lost64, 1, __ATOMIC_RELAXED);
}
static void se64_nt_tgt_report64(void) {
    uint64_t now = se_ntdiag_now(), last = __atomic_load_n(&se64_nt_tgt_last64, __ATOMIC_RELAXED);
    if (!last) { __atomic_compare_exchange_n(&se64_nt_tgt_last64, &last, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED); return; }
    if (now - last < UINT64_C(60000000000)) return;
    if (!__atomic_compare_exchange_n(&se64_nt_tgt_last64, &last, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    uint64_t total = 0, total_nt = 0;
    for (unsigned i = 0; i < SE64_NT_TGT64; ++i) {
        uint64_t n = __atomic_load_n(&se64_nt_tgt_n64[i], __ATOMIC_RELAXED);
        total += n; if (__atomic_load_n(&se64_nt_tgt_nt64[i], __ATOMIC_RELAXED)) total_nt += n;
    }
    fprintf(stderr, "nttarget window_ms=%llu total=%llu nt_via_dispatch=%llu lost=%llu\n",
            (unsigned long long)((now - last) / 1000000u), (unsigned long long)total, (unsigned long long)total_nt,
            (unsigned long long)__atomic_exchange_n(&se64_nt_tgt_lost64, 0, __ATOMIC_RELAXED));
    static unsigned char taken[SE64_NT_TGT64];
    memset(taken, 0, sizeof taken);
    for (unsigned rank = 1; rank <= 48; ++rank) {
        unsigned best = SE64_NT_TGT64; uint64_t bn = 0;
        for (unsigned i = 0; i < SE64_NT_TGT64; ++i) {
            uint64_t n = __atomic_load_n(&se64_nt_tgt_n64[i], __ATOMIC_RELAXED);
            if (!taken[i] && n > bn) { bn = n; best = i; }
        }
        if (best == SE64_NT_TGT64) break;
        taken[best] = 1;
        fprintf(stderr, "nttarget rank=%u t=0x%llx n=%llu nt=%u\n", rank,
                (unsigned long long)__atomic_load_n(&se64_nt_tgt_pc64[best], __ATOMIC_RELAXED), (unsigned long long)bn,
                (unsigned)__atomic_load_n(&se64_nt_tgt_nt64[best], __ATOMIC_RELAXED));
    }
    for (unsigned i = 0; i < SE64_NT_TGT64; ++i) __atomic_store_n(&se64_nt_tgt_n64[i], 0, __ATOMIC_RELAXED);
}
/* Caller census for NT entries reached through dispatch (arm N3z: 3.8 M/min, targets referenced only through
 * pointers): the guest return address at [rsp] (identity memory) names the calling site. Printed with the target
 * census as `ntretsite rank= ra= n= t=` (top 48 by count). Off: nothing (inside the ntdiag branch). */
static uint64_t se64_nt_ret_pc64[SE64_NT_TGT64], se64_nt_ret_n64[SE64_NT_TGT64], se64_nt_ret_t64[SE64_NT_TGT64];
static void se64_nt_ret_note64(uint64_t ra, uint64_t t) {
    uint64_t h = (ra * UINT64_C(0x9E3779B97F4A7C15)) >> 52;
    for (unsigned p = 0; p < 32; ++p) {
        unsigned i = (unsigned)((h + p) & (SE64_NT_TGT64 - 1));
        uint64_t cur = __atomic_load_n(&se64_nt_ret_pc64[i], __ATOMIC_RELAXED);
        if (!cur) {
            uint64_t z = 0;
            cur = __atomic_compare_exchange_n(&se64_nt_ret_pc64[i], &z, ra, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED) ? ra : z;
        }
        if (cur == ra) {
            __atomic_fetch_add(&se64_nt_ret_n64[i], 1, __ATOMIC_RELAXED);
            __atomic_store_n(&se64_nt_ret_t64[i], t, __ATOMIC_RELAXED);
            return;
        }
    }
}
static void se64_nt_ret_report64(void) {
    static unsigned char taken[SE64_NT_TGT64];
    memset(taken, 0, sizeof taken);
    for (unsigned rank = 1; rank <= 48; ++rank) {
        unsigned best = SE64_NT_TGT64; uint64_t bn = 0;
        for (unsigned i = 0; i < SE64_NT_TGT64; ++i) {
            uint64_t n = __atomic_load_n(&se64_nt_ret_n64[i], __ATOMIC_RELAXED);
            if (!taken[i] && n > bn) { bn = n; best = i; }
        }
        if (best == SE64_NT_TGT64) break;
        taken[best] = 1;
        fprintf(stderr, "ntretsite rank=%u ra=0x%llx n=%llu t=0x%llx\n", rank,
                (unsigned long long)__atomic_load_n(&se64_nt_ret_pc64[best], __ATOMIC_RELAXED), (unsigned long long)bn,
                (unsigned long long)__atomic_load_n(&se64_nt_ret_t64[best], __ATOMIC_RELAXED));
    }
    for (unsigned i = 0; i < SE64_NT_TGT64; ++i) __atomic_store_n(&se64_nt_ret_n64[i], 0, __ATOMIC_RELAXED);
}
static inline __attribute__((always_inline)) int se64_nt_try64(SeCpu *c, uint64_t target, int *rc) {
    if (__builtin_expect(!__atomic_load_n(&se64_nt_armed64, __ATOMIC_RELAXED), 1)) {
        /* R21 jobloop1: a never-returning thread loop dispatched before arming waits for it */
        if (__builtin_expect(!__atomic_load_n(&se64_nt_defer_pending64, __ATOMIC_ACQUIRE), 1)) return 0;
        int d = se64_nt_defer64(c, target);
        if (d < 0) { *rc = c->error; return 1; }
        if (!d) return 0;
    }
    if (__builtin_expect(se_ntdiag_on(), 0)) {
        /* census predicate mirrors the dispatch below: main exact-entry OR an extra-image exact
         * entry (redist NT) - the census reports "NT entry via dispatch", both ranges count */
        int is_nt;
        if (target >= se64_nt_lo64 && target < se64_nt_hi64)
            is_nt = se64_nt_lookup_fn64(target) != 0;
        else
            is_nt = __atomic_load_n(&se64_nt_extra_count64, __ATOMIC_ACQUIRE) && se64_nt_extra_lookup64(target) != 0;
        se64_nt_tgt_note64(target, is_nt);
        if (is_nt && c && c->regions) {   /* side-effect-free region lookup of [rsp] (no observers, no c->error) */
            uint64_t a = c->r[4];
            for (size_t i = 0; i < c->region_count; ++i) {
                const SeRegion *r = &c->regions[i];
                if (a >= r->base && r->size >= 8 && a - r->base <= r->size - 8) {
                    uint64_t ra; memcpy(&ra, r->data + (a - r->base), 8); se64_nt_ret_note64(ra, target); break;
                }
            }
        }
        uint64_t last = __atomic_load_n(&se64_nt_tgt_last64, __ATOMIC_RELAXED);
        se64_nt_tgt_report64();
        if (last != __atomic_load_n(&se64_nt_tgt_last64, __ATOMIC_RELAXED)) se64_nt_ret_report64();
    }
    SeNtFn64 f;
    if (__builtin_expect(target >= se64_nt_lo64 && target < se64_nt_hi64, 1)) {
        f = se64_nt_lookup_fn64(target);
        if (__builtin_expect(!f, 0)) { se_ntdiag_classify64(target); return 0; }
    } else {
        /* outside the main image: the optional extra-image tables (redist NT), same exact-entry
         * rule; with none armed (every library before the extension) this is the old reject */
        if (__builtin_expect(!__atomic_load_n(&se64_nt_extra_count64, __ATOMIC_ACQUIRE), 1)) { se_ntdiag_classify64(target); return 0; }
        f = se64_nt_extra_lookup64(target);
        if (!f) { se_ntdiag_classify64(target); return 0; }
        __atomic_store_n(&se64_nt_extra_hits64, __atomic_load_n(&se64_nt_extra_hits64, __ATOMIC_RELAXED) + 1, __ATOMIC_RELAXED);
    }
    se_ntdiag_classify_nt64(target); /* NT entry through dispatch: NT code under the turn */
    __atomic_store_n(&se64_nt_hits64, __atomic_load_n(&se64_nt_hits64, __ATOMIC_RELAXED) + 1, __ATOMIC_RELAXED);
    if (__builtin_expect(__atomic_load_n(&se64_nt_parallel64, __ATOMIC_RELAXED), 0)) {
        /* the activation starts under the turn; it may give it up at a quantum boundary (lazy release) and the
         * dispatcher needs it back when the activation returns */
        ++se64_nt_active64; /* tf context: this frame is an NT activation (step-2 block protocol) */
        *rc = f(c);
        --se64_nt_active64;
        se64_bridge_burst_end64(); /* R21 d3dtf1: a turn-free bridge burst must not survive into the Tier-0 body that follows */
        /* R21 ntdiag2: tag the dispatcher's re-take (fires only when the activation really gave
         * the turn up at a quantum back-edge or a tf block - a held turn acquires nothing) */
        if (__builtin_expect(se_ntdiag_on(), 0)) se_ntdiag_tag_quant64();
        if (se64_nt_turn_acquire_fn64(c) < 0 && !*rc) *rc = c->error ? c->error : (c->error = SE_TARGET);
        if (__builtin_expect(se_ntdiag_on(), 0)) se_ntdiag_tag_clear64();
        return 1;
    }
    ++se64_nt_active64;
    *rc = f(c);
    --se64_nt_active64;
    return 1;
}
#endif
