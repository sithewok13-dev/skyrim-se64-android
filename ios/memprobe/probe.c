/* iOS memory probe for a possible iOS build of SE64 (Skyrim SE).
 *
 * The converted Skyrim code uses guest addresses as real pointers, so every
 * range in engine/memlayout64.h must be free at exactly that address. This
 * asks iOS for each one (and checks what is in the way when it can't),
 * finds how high the app's address space goes and how big one reservation
 * can be, and reads the memory entitlements the app was signed with.
 * It contains no game code and no game data. */
#include <mach/mach.h>
#include <mach-o/dyld.h>
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>
#include "layout_table.h"
#include "ios_layout.h"

#ifndef PROBE_VARIANT
#define PROBE_VARIANT "standard"
#endif

#define GB (1024ULL * 1024ULL * 1024ULL)
#define N(a) (sizeof(a) / sizeof((a)[0]))

static char *out; static size_t outLen, outCap;
static void say(const char *fmt, ...) {
    char buf[1024]; va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    if (n < 0) return; if ((size_t)n >= sizeof buf) n = sizeof buf - 1;
    if (outLen + n + 1 > outCap) {
        outCap = (outLen + n + 1) * 2; out = realloc(out, outCap);
    }
    memcpy(out + outLen, buf, n); outLen += n; out[outLen] = 0;
}

static unsigned long long pageSize, cacheLo, cacheHi, imageLo, imageHi;

static const char *gbStr(unsigned long long v) {
    static char b[4][32]; static int i; i = (i + 1) & 3;
    if (v >= GB) snprintf(b[i], 32, "%.1f GB", v / (double)GB);
    else snprintf(b[i], 32, "%llu MB", v >> 20);
    return b[i];
}

/* What occupies addr: the system libraries, the app itself, or something else. */
static void describeOwner(unsigned long long addr, char *dst, size_t n) {
    vm_address_t a = (vm_address_t)addr; vm_size_t sz = 0;
    vm_region_basic_info_data_64_t info; mach_msg_type_number_t cnt = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t obj = MACH_PORT_NULL;
    kern_return_t kr = vm_region_64(mach_task_self(), &a, &sz, VM_REGION_BASIC_INFO_64,
                                    (vm_region_info_t)&info, &cnt, &obj);
    if (kr != KERN_SUCCESS) { snprintf(dst, n, "nothing mapped (vm_region %d)", kr); return; }
    if (a > addr) { snprintf(dst, n, "free here; next mapping at 0x%llx", (unsigned long long)a); return; }
    const char *who = "other mapping";
    if (addr >= cacheLo && addr < cacheHi) who = "iOS system libraries (shared cache)";
    else if (addr >= imageLo && addr < imageHi) who = "this app's own code";
    Dl_info dl;
    if (dladdr((void *)(uintptr_t)addr, &dl) && dl.dli_fname) {
        const char *s = strrchr(dl.dli_fname, '/'); who = s ? s + 1 : dl.dli_fname;
    }
    snprintf(dst, n, "%s, 0x%llx-0x%llx", who, (unsigned long long)a, (unsigned long long)(a + sz));
}

/* Try to own [base, base+size) exactly. Returns kern_return. */
static kern_return_t grab(unsigned long long base, unsigned long long size, vm_address_t *got) {
    vm_address_t a = (vm_address_t)base;
    kern_return_t kr = vm_allocate(mach_task_self(), &a, (vm_size_t)size, VM_FLAGS_FIXED);
    if (got) *got = a;
    return kr;
}

static unsigned long long alignDown(unsigned long long v) { return v & ~(pageSize - 1); }
static unsigned long long alignUp(unsigned long long v) { return (v + pageSize - 1) & ~(pageSize - 1); }

static int testTable(const char *label, const ProbeRange *t, size_t n) {
    int bad = 0;
    say("\n== %s layout (%zu ranges), one at a time\n", label, n);
    for (size_t i = 0; i < n; i++) {
        unsigned long long lo = alignDown(t[i].base), hi = alignUp(t[i].base + t[i].size);
        const char *note = (lo != t[i].base || hi != t[i].base + t[i].size) ? " [not on 16K pages]" : "";
        vm_address_t got; kern_return_t kr = grab(lo, hi - lo, &got);
        if (kr == KERN_SUCCESS) {
            if (strcmp(t[i].cls, "MAPPED") == 0) {
                volatile unsigned char *p = (volatile unsigned char *)(uintptr_t)t[i].base;
                p[0] = 0x5a; p[t[i].size - 1] = 0xa5; /* touch first and last byte */
            }
            vm_deallocate(mach_task_self(), got, (vm_size_t)(hi - lo));
            say("ok   0x%010llx %-9s %-8s %s%s\n", t[i].base, gbStr(t[i].size), t[i].cls, t[i].name, note);
        } else {
            char why[200]; describeOwner(lo, why, sizeof why);
            say("FAIL 0x%010llx %-9s %-8s %s%s\n     kr=%d: %s\n", t[i].base, gbStr(t[i].size),
                t[i].cls, t[i].name, note, kr, why);
            bad++;
        }
    }
    /* All at once, as the game would hold them. */
    vm_address_t held[64]; vm_size_t heldSz[64]; size_t nh = 0; int allBad = 0;
    for (size_t i = 0; i < n && nh < 64; i++) {
        unsigned long long lo = alignDown(t[i].base), hi = alignUp(t[i].base + t[i].size);
        int mine = 0;
        for (size_t j = 0; j < nh; j++)
            if (lo < held[j] + heldSz[j] && hi > held[j]) mine = 1;
        if (mine) continue; /* shares a 16K page with a range already held */
        vm_address_t got;
        if (grab(lo, hi - lo, &got) == KERN_SUCCESS) { held[nh] = got; heldSz[nh++] = (vm_size_t)(hi - lo); }
        else allBad++;
    }
    for (size_t j = 0; j < nh; j++) vm_deallocate(mach_task_self(), held[j], heldSz[j]);
    say("-- %s: %d of %zu failed alone; all together: %s\n", label, bad, n,
        allBad ? "FAILED" : "all held at once");
    return bad + allBad;
}

static void ceiling(void) {
    say("\n== How high can the app map? (16 KB at each address)\n");
    unsigned long long lastOk = 0, firstFail = 0; int fails = 0;
    for (unsigned long long g = 4; g <= 1024; g += 4) {
        unsigned long long a = g * GB; vm_address_t got;
        kern_return_t kr = grab(a, pageSize, &got);
        if (kr == KERN_SUCCESS) { vm_deallocate(mach_task_self(), got, pageSize); lastOk = g; }
        else { if (!firstFail) firstFail = g; fails++; }
    }
    say("highest ok: %llu GB; first failure: %llu GB; failures: %d of 256\n", lastOk, firstFail, fails);
    say("\n== Biggest single reservation anywhere\n");
    unsigned long long best = 0;
    for (unsigned long long s = GB; s <= 512 * GB; s *= 2) {
        vm_address_t a = 0;
        kern_return_t kr = vm_allocate(mach_task_self(), &a, (vm_size_t)s, VM_FLAGS_ANYWHERE);
        if (kr == KERN_SUCCESS) { best = s; say("ok   %s at 0x%llx\n", gbStr(s), (unsigned long long)a); vm_deallocate(mach_task_self(), a, (vm_size_t)s); }
        else { say("FAIL %s (kr=%d)\n", gbStr(s), kr); break; }
    }
    (void)best;
}

static void mapSummary(void) {
    say("\n== Address space: free gaps >= 1 GB and mappings >= 256 MB\n");
    vm_address_t a = 0, prevEnd = 0;
    for (int guard = 0; guard < 200000; guard++) {
        vm_size_t sz = 0; vm_region_basic_info_data_64_t info;
        mach_msg_type_number_t cnt = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t obj = MACH_PORT_NULL;
        if (vm_region_64(mach_task_self(), &a, &sz, VM_REGION_BASIC_INFO_64,
                         (vm_region_info_t)&info, &cnt, &obj) != KERN_SUCCESS) break;
        if (a - prevEnd >= GB) say("gap  0x%010llx-0x%010llx %s\n", (unsigned long long)prevEnd,
                                   (unsigned long long)a, gbStr(a - prevEnd));
        if (sz >= 256ULL << 20) say("map  0x%010llx-0x%010llx %s\n", (unsigned long long)a,
                                    (unsigned long long)(a + sz), gbStr(sz));
        prevEnd = a + sz; a += sz;
    }
    say("last mapping ends at 0x%llx\n", (unsigned long long)prevEnd);
}

static void entitlements(void) {
    say("\n== Signed entitlements\n");
    void *sec = dlopen("/System/Library/Frameworks/Security.framework/Security", RTLD_LAZY);
    void *(*create)(void *) = sec ? (void *(*)(void *))dlsym(sec, "SecTaskCreateFromSelf") : NULL;
    void *(*copy)(void *, void *, void *) = sec ? (void *(*)(void *, void *, void *))dlsym(sec, "SecTaskCopyValueForEntitlement") : NULL;
    void *cf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY);
    void *(*mkstr)(void *, const char *, unsigned) = cf ? (void *(*)(void *, const char *, unsigned))dlsym(cf, "CFStringCreateWithCString") : NULL;
    void *(*cfTrue) = cf ? (void **)dlsym(cf, "kCFBooleanTrue") : NULL;
    void (*release)(void *) = cf ? (void (*)(void *))dlsym(cf, "CFRelease") : NULL;
    if (!create || !copy || !mkstr || !cfTrue || !release) { say("can't read entitlements\n"); return; }
    void *task = create(NULL);
    const char *keys[] = {"com.apple.developer.kernel.extended-virtual-addressing",
                          "com.apple.developer.kernel.increased-memory-limit",
                          "get-task-allow"};
    for (size_t i = 0; i < N(keys); i++) {
        void *k = mkstr(NULL, keys[i], 0x08000100 /* UTF-8 */);
        void *v = task ? copy(task, k, NULL) : NULL;
        say("%-56s %s\n", keys[i], v == NULL ? "missing" : (v == *cfTrue ? "YES" : "present"));
        if (v) release(v); release(k);
    }
    if (task) release(task);
}

const char *Probe_Run(void) {
    outLen = 0;
    pageSize = (unsigned long long)getpagesize();
    size_t clen = 0;
    const void *(*range)(size_t *) = (const void *(*)(size_t *))dlsym(RTLD_DEFAULT, "_dyld_get_shared_cache_range");
    const void *c = range ? range(&clen) : NULL;
    cacheLo = (unsigned long long)(uintptr_t)c; cacheHi = cacheLo + clen;
    const struct mach_header *mh = _dyld_get_image_header(0);
    imageLo = (unsigned long long)(uintptr_t)mh; imageHi = imageLo + 64ULL * 1024 * 1024;
    unsigned long long ram = 0; size_t rl = sizeof ram; sysctlbyname("hw.memsize", &ram, &rl, NULL, 0);
    char model[64] = "?"; size_t ml = sizeof model; sysctlbyname("hw.machine", model, &ml, NULL, 0);
    char osv[64] = "?"; size_t ol = sizeof osv; sysctlbyname("kern.osproductversion", osv, &ol, NULL, 0);
    size_t (*avail)(void) = (size_t (*)(void))dlsym(RTLD_DEFAULT, "os_proc_available_memory");

    say("SE64 iOS memory probe v2 (%s build)\n", PROBE_VARIANT);
    say("device %s, iOS %s, RAM %s, page %llu KB\n", model, osv, gbStr(ram), pageSize >> 10);
    say("app may use about %s before iOS closes it\n", avail ? gbStr(avail()) : "?");
    say("system libraries 0x%llx-0x%llx (%s)\n", cacheLo, cacheHi, gbStr(clen));
    say("this app's code starts at 0x%llx\n", imageLo);
    entitlements();
    int iosBad = testTable("iPhone (draft 1)", probe_ios, N(probe_ios));
    testTable("fast", probe_fast, N(probe_fast));
    testTable("legacy", probe_legacy, N(probe_legacy));
    ceiling();
    mapSummary();
    say("\nRESULT: iPhone layout %s\n", iosBad ? "has blocked ranges (see its FAIL lines)" : "fits: every range free, all held at once");
    return out;
}
