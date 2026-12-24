/* vmcheck: at app start, before the game code maps anything, shows where iOS
 * put this app's own binary and what else is in the address space, and asks
 * for each fixed range of the draft iPhone layout (ios/memprobe/ios_layout.h,
 * draft 1, copied below) to find out whether the big converted program landed
 * on one of them (Skyrim's image wants 0x140000000). The converted program is
 * in its own framework (SkyrimCode.framework): where dyld put it is shown too,
 * and whether it overlaps the system libraries or any range of the layout.
 * main.m calls it twice: before it loads the framework (dlopen) and after.
 * No game code, no game data. The entry point: VmCheck_Report(when). */
#ifdef VMCHECK_STUBS
#include "vmcheck_stubs.h" /* Linux syntax check only */
#else
#include <mach/mach.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#endif
#include <dlfcn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef MH_DYLIB
#define MH_DYLIB 0x6 /* mach-o/loader.h */
#endif

/* The vm_* calls from <mach/mach.h>, not the mach_vm_* ones: the iOS SDK's
 * <mach/mach_vm.h> stops with "#error mach_vm.h unsupported". On arm64
 * vm_address_t and vm_size_t are 64 bits, so nothing is lost. */

typedef struct { unsigned long long base, size; const char *name; } VmRange;
static const VmRange vm_layout[] = { /* ios_layout.h, draft 1 */
  {0x0140000000ULL, 0x3760000ULL,   "skyrimse_image"},
  {0x7e00000000ULL, 0x278000ULL,    "redist_d3dx9_42"},
  {0x7e01000000ULL, 0xC000ULL,      "redist_x3daudio1_7"},
  {0x7000000000ULL, 0x1010000ULL,   "main_stack"},
  {0x7002000000ULL, 0x4000ULL,      "main_teb"},
  {0x7003000000ULL, 0x24000ULL,     "crt_cells"},
  {0x7004000000ULL, 0x4000ULL,      "main_tls_data"},
  {0x7005000000ULL, 0x4000ULL,      "process_heap_seed"},
  {0x7005100000ULL, 0xC0000000ULL,  "heap_arena"},
  {0x7100000000ULL, 0x200000000ULL, "guest_vm"},
  {0x7300000000ULL, 0x10000000ULL,  "guest_thread_slots"},
  {0x7310000000ULL, 0x4000000ULL,   "thread_stack32_vm"},
  {0x7400000000ULL, 0x100000000ULL, "d3d11_map_windows"},
  {0x7600000000ULL, 0x100000ULL,    "dispatch_low"},
  {0x7601000000ULL, 0x4000ULL,      "import_thunks_low"},
  {0x7601004000ULL, 0x4000ULL,      "msvcp140_idcell_island"},
  {0x7601008000ULL, 0x10000ULL,     "import_thunks_high"},
  {0x7601100000ULL, 0x4000ULL,      "galaxy_error_page"},
  {0x7601104000ULL, 0x11fc000ULL,   "dispatch_space"},
  {0x7641000000ULL, 0x4000ULL,      "msvcp140_vthunks"},
  {0x7710000000ULL, 0x10000ULL,     "dxgi_memory"},
  {0x7720000000ULL, 0x86d0000ULL,   "d3d11_memory"},
  {0x7740000000ULL, 0x10000ULL,     "input_memory"},
  {0x7750000000ULL, 0x10000ULL,     "audio_proxy_memory"},
  {0x7760000000ULL, 0x4000ULL,      "bink_handle"},
  {0x7780000000ULL, 0x4000ULL,      "kernel_misc_page"},
  {0x7790000000ULL, 0x4000ULL,      "ws2_scratch"},
  {0x77a0000000ULL, 0xC000ULL,      "tm_cells"},
  {0x77b0000000ULL, 0x4000ULL,      "errno_cells"},
  {0x77c0000000ULL, 0x4000ULL,      "msvcp140_data"},
  {0x7800000000ULL, 0x4000ULL,      "tokens_windows_hooks"},
  {0x7900000000ULL, 0x4000ULL,      "tokens_winhttp"},
  {0x7910000000ULL, 0x4000ULL,      "tokens_hid_sets"},
  {0x7920000000ULL, 0x4000ULL,      "tokens_audio_backend"},
};
#define VM_N(a) (sizeof(a) / sizeof((a)[0]))
#define VM_GB (1024ULL * 1024ULL * 1024ULL)

static char vm_out[8192];
static size_t vm_len;
static void vsay(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(vm_out + vm_len, sizeof vm_out - vm_len, fmt, ap);
    va_end(ap);
    if (n > 0) vm_len += ((size_t)n < sizeof vm_out - vm_len) ? (size_t)n : sizeof vm_out - vm_len - 1;
}

static const char *sz(unsigned long long v) { /* 4 rotating buffers */
    static char b[4][16]; static int i; i = (i + 1) & 3;
    if (v >= VM_GB) snprintf(b[i], 16, "%.2fG", v / (double)VM_GB);
    else if (v >= (1ULL << 20)) snprintf(b[i], 16, "%lluM", v >> 20);
    else snprintf(b[i], 16, "%lluK", v >> 10);
    return b[i];
}
static const char *prot(int p) {
    static char b[4][4]; static int i; i = (i + 1) & 3;
    b[i][0] = (p & VM_PROT_READ) ? 'r' : '-'; b[i][1] = (p & VM_PROT_WRITE) ? 'w' : '-';
    b[i][2] = (p & VM_PROT_EXECUTE) ? 'x' : '-'; b[i][3] = 0;
    return b[i];
}
static const char *tagName(unsigned t) {
    switch (t) {
    case 0: return "untagged"; case 1: return "malloc"; case 2: return "malloc_small";
    case 3: return "malloc_large"; case 7: return "malloc_tiny"; case 11: return "malloc_nano";
    case 12: return "malloc_medium"; case 30: return "stack"; case 31: return "guard";
    case 33: return "dylib"; case 60: return "dyld"; case 61: return "dyld_malloc";
    }
    static char b[16]; snprintf(b, sizeof b, "tag %u", t); return b;
}

/* The main binary and the SkyrimCode framework: their segments (slid), from
 * their own load commands. code is 0 for the app, 1 for SkyrimCode. */
typedef struct { char name[17]; unsigned long long lo, hi; int prot, code; } VmSeg;
static VmSeg seg[32];
static int nseg, nAppSeg, nCodeSeg;
static unsigned long long appLo, appHi, codeLo, codeHi, cacheLo, cacheHi;
static const char codeSuffix[] = "/SkyrimCode.framework/SkyrimCode";
static const char *codeName[2] = {"app's own", "SkyrimCode's"};
/* The task's map top (TASK_VM_INFO max_address), 0 if unknown. Above it,
 * vm_region_recurse_64 finds nothing, so a FAIL there names the top, not
 * "next mapping". Without com.apple.developer.kernel.extended-virtual-addressing
 * an arm64 iOS app's top is at most 0xFC0000000 (xnu osfmk/mach/arm/vm_param.h,
 * MACH_VM_MAX_ADDRESS_RAW) and can be lower (osfmk/arm64/sptm/pmap/pmap.c,
 * pmap_max_64bit_offset), so the measured value is used, not a constant. */
static unsigned long long vmTop;
static const char *krName(kern_return_t kr) { /* xnu osfmk/mach/kern_return.h */
    return kr == KERN_INVALID_ADDRESS ? "KERN_INVALID_ADDRESS" : kr == KERN_NO_SPACE ? "KERN_NO_SPACE" : "";
}

/* One image's segments into seg[], its span into *lo / *hi; prints them. */
static int addImage(uint32_t i, int code, const char *title,
                    unsigned long long *lo, unsigned long long *hi) {
    const struct mach_header_64 *mh = (const struct mach_header_64 *)_dyld_get_image_header(i);
    unsigned long long slide = (unsigned long long)_dyld_get_image_vmaddr_slide(i);
    const struct load_command *lc = (const struct load_command *)(mh + 1);
    int first = nseg;
    *lo = ~0ULL; *hi = 0;
    for (uint32_t c = 0; c < mh->ncmds; c++) {
        if (lc->cmd == LC_SEGMENT_64) {
            const struct segment_command_64 *s = (const struct segment_command_64 *)lc;
            if (s->vmsize && strcmp(s->segname, "__PAGEZERO") && nseg < (int)VM_N(seg)) {
                VmSeg *g = &seg[nseg++];
                memcpy(g->name, s->segname, 16); g->name[16] = 0;
                g->lo = s->vmaddr + slide; g->hi = g->lo + s->vmsize; g->prot = s->initprot; g->code = code;
                if (g->lo < *lo) *lo = g->lo;
                if (g->hi > *hi) *hi = g->hi;
            }
        }
        lc = (const struct load_command *)((const char *)lc + lc->cmdsize);
    }
    struct stat st; const char *path = _dyld_get_image_name(i);
    unsigned long long fsz = (path && !stat(path, &st)) ? (unsigned long long)st.st_size : 0;
    vsay("%s: %s on disk, slide 0x%llx\n", title, fsz ? sz(fsz) : "?", slide);
    for (int k = first; k < nseg; k++)
        vsay(" %-10s 0x%09llx-0x%09llx %7s %s\n", seg[k].name, seg[k].lo, seg[k].hi,
             sz(seg[k].hi - seg[k].lo), prot(seg[k].prot));
    return nseg - first;
}

static void findApp(void) {
    nseg = nAppSeg = nCodeSeg = 0; appLo = codeLo = ~0ULL; appHi = codeHi = 0;
    int gotApp = 0, gotCode = 0;
    size_t sl = strlen(codeSuffix);
    for (uint32_t i = 0; i < _dyld_image_count(); i++) {
        const struct mach_header_64 *mh = (const struct mach_header_64 *)_dyld_get_image_header(i);
        if (!mh) continue;
        const char *path = _dyld_get_image_name(i);
        size_t pl = path ? strlen(path) : 0;
        if (mh->filetype == MH_EXECUTE && !gotApp) {
            gotApp = 1; nAppSeg = addImage(i, 0, "App binary", &appLo, &appHi);
        } else if (mh->filetype == MH_DYLIB && !gotCode && pl >= sl && !strcmp(path + pl - sl, codeSuffix)) {
            gotCode = 1; nCodeSeg = addImage(i, 1, "SkyrimCode", &codeLo, &codeHi);
        }
    }
    if (!gotApp) vsay("App binary: not found among dyld images\n");
    if (!gotCode) vsay("SkyrimCode: not loaded (not among dyld's images)\n");
}

/* Which of the layout's ranges [lo, hi) overlaps: "none", or the count and
 * the first few names. */
static void overlaps(const char *what, unsigned long long lo, unsigned long long hi) {
    int n = 0;
    for (size_t i = 0; i < VM_N(vm_layout); i++)
        if (lo < vm_layout[i].base + vm_layout[i].size && hi > vm_layout[i].base) n++;
    if (!n) { vsay("%s vs the layout's %zu ranges: overlaps none\n", what, VM_N(vm_layout)); return; }
    vsay("%s vs the layout's %zu ranges: OVERLAPS %d:", what, VM_N(vm_layout), n);
    int shown = 0;
    for (size_t i = 0; i < VM_N(vm_layout) && shown < 4; i++)
        if (lo < vm_layout[i].base + vm_layout[i].size && hi > vm_layout[i].base) {
            vsay(" %s", vm_layout[i].name); shown++;
        }
    vsay("%s\n", n > shown ? " ..." : "");
}

/* Who holds addr: one of the app's segments, the system libraries, or the
 * mapping found there (tag, protection, dladdr's image if any). */
static void owner(unsigned long long addr, char *dst, size_t n) {
    for (int k = 0; k < nseg; k++)
        if (addr >= seg[k].lo && addr < seg[k].hi) {
            snprintf(dst, n, "%s %s (0x%llx-0x%llx)", codeName[seg[k].code], seg[k].name, seg[k].lo, seg[k].hi);
            return;
        }
    if (addr >= cacheLo && addr < cacheHi) { snprintf(dst, n, "iOS system libraries"); return; }
    vm_address_t a = addr; vm_size_t s = 0; natural_t depth = 0;
    vm_region_submap_info_data_64_t info; mach_msg_type_number_t cnt = VM_REGION_SUBMAP_INFO_COUNT_64;
    kern_return_t kr = vm_region_recurse_64(mach_task_self(), &a, &s, &depth,
                                              (vm_region_recurse_info_t)&info, &cnt);
    if (kr != KERN_SUCCESS || a > addr) {
        snprintf(dst, n, "nothing at the start; next mapping 0x%llx", kr == KERN_SUCCESS ? (unsigned long long)a : 0ULL);
        return;
    }
    Dl_info dl; const char *img = NULL;
    if (dladdr((void *)(uintptr_t)addr, &dl) && dl.dli_fname) {
        img = strrchr(dl.dli_fname, '/'); img = img ? img + 1 : dl.dli_fname;
    }
    snprintf(dst, n, "%s %s %s 0x%llx-0x%llx", img ? img : tagName(info.user_tag),
             prot(info.protection), info.is_submap ? "submap" : "", (unsigned long long)a,
             (unsigned long long)(a + s));
}

/* The whole map, top level (the shared cache stays one submap), adjacent
 * regions closer than 64 MB joined into one line, at most 12 lines. */
static void mapLines(void) {
    vsay("Address space (joined where gaps < 64M):\n");
    vm_address_t a = 0; int lines = 0, regions = 0, more = 0, wrapped = 0;
    unsigned long long cLo = 0, cHi = 0, cBytes = 0, tagBytes[256]; int cProt = 0, cSub = 0, open = 0;
    memset(tagBytes, 0, sizeof tagBytes);
    for (;;) {
        vm_size_t s = 0; natural_t depth = 0;
        vm_region_submap_info_data_64_t info; mach_msg_type_number_t cnt = VM_REGION_SUBMAP_INFO_COUNT_64;
        int done = wrapped || vm_region_recurse_64(mach_task_self(), &a, &s, &depth,
                                          (vm_region_recurse_info_t)&info, &cnt) != KERN_SUCCESS;
        if (!done) regions++;
        if (open && (done || a - cHi >= (64ULL << 20))) { /* close the line */
            const char *what;
            if (nAppSeg && cLo < appHi && cHi > appLo) what = "APP BINARY";
            else if (nCodeSeg && cLo < codeHi && cHi > codeLo) what = "SKYRIMCODE";
            else if (cLo < cacheHi && cHi > cacheLo) what = "system libraries";
            else {
                unsigned best = 0;
                for (unsigned t = 1; t < 256; t++) if (tagBytes[t] > tagBytes[best]) best = t;
                what = cSub ? "submap" : tagName(best);
            }
            if (lines < 12) {
                vsay(" 0x%010llx-0x%010llx %7s %s %s\n", cLo, cHi, sz(cBytes), prot(cProt), what);
                lines++;
            } else more++;
            open = 0;
        }
        if (done) break;
        if (!open) {
            cLo = a; cBytes = 0; cProt = 0; cSub = 0; open = 1;
            memset(tagBytes, 0, sizeof tagBytes);
        }
        cHi = a + s; cBytes += s; cProt |= info.protection; cSub |= info.is_submap;
        tagBytes[info.user_tag & 255] += s;
        if (a + s < a) wrapped = 1; /* the top of the space */
        else a += s;
    }
    vsay(" %d regions%s", regions, more ? "" : "\n");
    if (more) vsay(", %d more lines not shown\n", more);
}

/* Each layout range alone, then all at once; failures name what's there. */
static void ranges(void) {
    unsigned long long pg = (unsigned long long)getpagesize();
    int bad = 0;
    vsay("Draft iPhone layout, %zu ranges:\n", VM_N(vm_layout));
    for (size_t i = 0; i < VM_N(vm_layout); i++) {
        unsigned long long lo = vm_layout[i].base & ~(pg - 1);
        unsigned long long hi = (vm_layout[i].base + vm_layout[i].size + pg - 1) & ~(pg - 1);
        vm_address_t got = lo;
        kern_return_t kr = vm_allocate(mach_task_self(), &got, hi - lo, VM_FLAGS_FIXED);
        if (kr == KERN_SUCCESS) {
            vm_deallocate(mach_task_self(), got, hi - lo);
            if (i == 0) vsay(" ok   0x%010llx %s (Skyrim's image)\n", lo, vm_layout[i].name);
            continue;
        }
        bad++;
        /* What's in the way: the first thing mapped inside the range. */
        vm_address_t a = lo; vm_size_t s = 0; natural_t depth = 0;
        vm_region_submap_info_data_64_t info; mach_msg_type_number_t cnt = VM_REGION_SUBMAP_INFO_COUNT_64;
        unsigned long long hit = lo;
        if (vm_region_recurse_64(mach_task_self(), &a, &s, &depth, (vm_region_recurse_info_t)&info, &cnt) == KERN_SUCCESS
            && a > lo && a < hi) hit = a;
        char why[160];
        if (vmTop && hi > vmTop) /* past the map's end: nothing to find there */
            snprintf(why, sizeof why, "above the map's top 0x%llx", vmTop);
        else owner(hit, why, sizeof why);
        if (bad <= 6)
            vsay(" FAIL 0x%010llx %s %s kr=%d %s\n      %s\n", lo, sz(hi - lo), vm_layout[i].name, kr,
                 krName(kr), why);
    }
    if (bad > 6) vsay(" (%d more FAIL lines not shown)\n", bad - 6);
    vm_address_t held[VM_N(vm_layout)]; vm_size_t heldSz[VM_N(vm_layout)];
    size_t nh = 0; int allBad = 0;
    for (size_t i = 0; i < VM_N(vm_layout); i++) {
        unsigned long long lo = vm_layout[i].base & ~(pg - 1);
        unsigned long long hi = (vm_layout[i].base + vm_layout[i].size + pg - 1) & ~(pg - 1);
        vm_address_t got = lo;
        if (vm_allocate(mach_task_self(), &got, hi - lo, VM_FLAGS_FIXED) == KERN_SUCCESS) {
            held[nh] = got; heldSz[nh++] = hi - lo;
        } else allBad++;
    }
    for (size_t j = 0; j < nh; j++) vm_deallocate(mach_task_self(), held[j], heldSz[j]);
    vsay(" %d of %zu blocked alone; all at once: %s\n", bad, VM_N(vm_layout),
         allBad ? "FAILED" : "all held");
}

const char *VmCheck_Report(const char *when) {
    vm_len = 0; vm_out[0] = 0;
    vsay("== vmcheck: memory %s\n", when ? when : "now");
    size_t clen = 0;
    const void *(*range)(size_t *) = (const void *(*)(size_t *))dlsym(RTLD_DEFAULT, "_dyld_get_shared_cache_range");
    const void *c = range ? range(&clen) : NULL;
    cacheLo = (unsigned long long)(uintptr_t)c; cacheHi = cacheLo + clen;
    findApp();
    if (nAppSeg) {
        int over = appLo < 0x140000000ULL + 0x3760000ULL && appHi > 0x140000000ULL;
        vsay("App spans 0x%llx-0x%llx (%s): %s 0x140000000\n", appLo, appHi, sz(appHi - appLo),
             over ? "COVERS" : "clear of");
        overlaps("App", appLo, appHi);
    }
    if (nCodeSeg) {
        vsay("SkyrimCode loaded at 0x%llx-0x%llx (%s)", codeLo, codeHi, sz(codeHi - codeLo));
        if (clen) vsay(": %s the system libraries", codeLo < cacheHi && codeHi > cacheLo ? "OVERLAPS" : "clear of");
        vsay("\n");
        overlaps("SkyrimCode", codeLo, codeHi);
    }
    if (clen) vsay("System libraries 0x%llx-0x%llx\n", cacheLo, cacheHi);
    task_vm_info_data_t vmi; memset(&vmi, 0, sizeof vmi);
    mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    kern_return_t kr = task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vmi, &n);
    size_t (*avail)(void) = (size_t (*)(void))dlsym(RTLD_DEFAULT, "os_proc_available_memory");
    unsigned long long left = avail ? (unsigned long long)avail() : 0;
    if (kr == KERN_SUCCESS)
        vsay("Footprint %s, %s more allowed (limit ~%s)\nMap bounds 0x%llx-0x%llx\n",
             sz(vmi.phys_footprint), avail ? sz(left) : "?",
             avail ? sz(vmi.phys_footprint + left) : "?",
             (unsigned long long)vmi.min_address, (unsigned long long)vmi.max_address);
    else vsay("task_info failed (%d)\n", kr);
    vmTop = kr == KERN_SUCCESS ? (unsigned long long)vmi.max_address : 0;
    /* The layout needs 0x7000000000-0x7f00000000: with the extended-VA
     * entitlement the top reads up to 0x7FFFFE000000; 0xFC0000000 or lower
     * means the app was signed without it. */
    if (vmTop && vmTop < 0x7f00000000ULL)
        vsay("Map top 0x%llx is below the layout: is the app signed with "
             "com.apple.developer.kernel.extended-virtual-addressing?\n", vmTop);
    mapLines();
    ranges();
    vsay("\n");
    return vm_out;
}
