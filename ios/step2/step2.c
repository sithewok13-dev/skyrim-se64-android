/* Step 2 of Skyrim on iOS: the WHOLE game program, converted to C by the
 * SE64 full bundle (body_bundle64.py, the Android build's own conversion),
 * run on the phone and checked against what the original PC code does with
 * the same inputs. Unlike step 1, functions call each other: a call goes
 * through the bundle's address table (se_body_bundle_find_label64), as in
 * the game.
 *
 * Two builds of this one file:
 *   STEP2_ORACLE (Linux x86-64): for the bundle's functions in the main
 *     image, runs the ORIGINAL x86 code natively (in a fork, the game's image
 *     mapped at 0x140000000) and the converted code on the same inputs,
 *     compares them, and writes the cases the PC could run (an input set and
 *     a hash of the PC's results) to a binary file.
 *   default (iOS, or any host): runs the converted code on those cases and
 *     reports how many match the PC.
 *
 * Neither build holds game data: the image is read from SkyrimSE.exe at run
 * time; the converted bundle and the cases come from the player's own copy,
 * privately.
 *
 * Guest memory is the SE64 runtime's region table:
 *   image   0x140000000  SizeOfImage
 *   scratch 0x10000000   64 KB, deterministic contents per case
 *   stack   0x20000000   256 KB, rsp at entry 0x2003fef8 (return address)
 */
#define _GNU_SOURCE
#include "body_abi64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <time.h>
#include <sys/utsname.h>

#define SCR_BASE UINT64_C(0x10000000)
#define SCR_SIZE 0x10000
#define STK_BASE UINT64_C(0x20000000)
#define STK_SIZE 0x40000
#define RSP0 (STK_BASE + STK_SIZE - 0x108)  /* home space above it */
#define IMG_BASE UINT64_C(0x140000000)
/* The guest sees 64 MB at the image base, as the PC side maps it: reads past
 * the image's own size give zeros on both sides. */
#define IMG_SPAN 0x4000000
#define RET_SENTINEL UINT64_C(0x00000000deadbee0)
#define STEP_LIMIT 4000000

/* The bundle's table (bundle_table.c). */
typedef struct { uint64_t target; const char *image_sha256; const char *source_sha256;
                 const SeBodyAbi64 *(*abi)(void); SeBodyEntry64 entry; } BundleRecord;
const BundleRecord *se_body_bundle_find_label64(uint64_t address);
size_t se_body_bundle_count64(void);

/* The optional driver hooks the bodies refer to weakly. Mach-O wants every
 * weak reference resolved at link time, so they're defined here, each with
 * the meaning the bodies give a missing hook. */
int se_execution_guest_call_dispatch64(SeCpu *c, SeBodyEntry64 e) { return e(c); }
int se_execution_safepoint_dispatch64(SeCpu *c) { (void)c; return 0; }
int se_execution_pause_dispatch64(SeCpu *c) { (void)c; return 0; }
int se_region_sites_mode64 = 1;
int se_region_epoch_verify64 = 0;

typedef struct {
    uint64_t r[16];
    uint8_t xmm[16][16];
    uint64_t memhash;   /* scratch + stack windows, and every changed word of .data */
    uint32_t changed;   /* words of .data changed */
} StepOut;

/* A case in the cases file (little-endian, packed to 24 bytes). */
typedef struct {
    uint64_t address;
    uint32_t input;     /* input-set number: the inputs are rebuilt from it */
    uint32_t reserved;
    uint64_t outhash;   /* hash of the PC's StepOut */
} StepCase;
#define CASES_MAGIC "SE64ST2\0"

/* ---------------------------------------------------------------- image */
static uint8_t *img;            /* the guest image (converted code's view) */
static uint8_t *img_pristine;   /* the writable sections as loaded */
static uint64_t img_size, data_lo, data_hi;

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return p[0] | p[1] << 8; }

/* Lays the PE's sections out at their virtual addresses into dst (or a new
 * buffer when dst is NULL). Returns the buffer; NULL with *err on failure. */
static uint8_t *load_image(const char *path, uint8_t *dst, const char **err)
{
    FILE *f = fopen(path, "rb");
    if (!f) { *err = "can't open SkyrimSE.exe"; return NULL; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *file = malloc(n);
    if (!file || fread(file, 1, n, f) != (size_t)n) { fclose(f); free(file); *err = "can't read SkyrimSE.exe"; return NULL; }
    fclose(f);
    uint32_t pe = rd32(file + 0x3c);
    if (n < 0x400 || memcmp(file + pe, "PE\0\0", 4)) { free(file); *err = "not a PE file"; return NULL; }
    uint16_t nsec = rd16(file + pe + 6), optsz = rd16(file + pe + 20);
    const uint8_t *opt = file + pe + 24;
    img_size = rd32(opt + 56);
    uint64_t base = (uint64_t)rd32(opt + 24) | (uint64_t)rd32(opt + 28) << 32;
    if (base != IMG_BASE) { free(file); *err = "image base isn't 0x140000000"; return NULL; }
    if (!dst) dst = calloc(1, img_size > IMG_SPAN ? img_size : IMG_SPAN);
    if (!dst) { free(file); *err = "out of memory"; return NULL; }
    memcpy(dst, file, rd32(opt + 60));  /* headers */
    const uint8_t *sec = opt + optsz;
    data_lo = data_hi = 0;
    for (unsigned i = 0; i < nsec; i++, sec += 40) {
        uint32_t vsz = rd32(sec + 8), va = rd32(sec + 12), rsz = rd32(sec + 16), raw = rd32(sec + 20), ch = rd32(sec + 36);
        uint32_t take = rsz < vsz ? rsz : vsz;
        if ((uint64_t)va + vsz > img_size || (uint64_t)raw + take > (uint64_t)n) { free(file); *err = "bad section"; return NULL; }
        memcpy(dst + va, file + raw, take);
        if (!memcmp(sec, ".data", 6) && !data_hi) { data_lo = va; data_hi = (uint64_t)va + vsz; }
        (void)ch;
    }
    free(file);
    if (!data_hi) { *err = "no .data section"; return NULL; }
    data_hi = (data_hi + 7) & ~UINT64_C(7);
    return dst;
}

/* ---------------------------------------------------------------- inputs */
static uint64_t rng_state;
static uint64_t rnd(void)
{
    uint64_t x = rng_state;
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    return rng_state = x;
}

/* Scratch words: half pointers into the scratch window (so pointer chains
 * stay inside it), a quarter small numbers, a quarter random bits. */
static void fill_scratch(uint8_t *scr, uint32_t input)
{
    rng_state = UINT64_C(0x9e3779b97f4a7c15) ^ ((uint64_t)input * UINT64_C(0x100000001b3)) ^ 0x5be;
    for (unsigned i = 0; i < SCR_SIZE; i += 8) {
        uint64_t r = rnd(), v;
        switch (r & 3) {
        case 0: case 1: v = SCR_BASE + ((rnd() % (SCR_SIZE - 0x200)) & ~UINT64_C(7)); break;
        case 2: v = rnd() % 64; break;
        default: v = rnd(); break;
        }
        memcpy(scr + i, &v, 8);
    }
}

/* The CPU state at entry for input set k (0..STEP2_INPUTS-1) of a case. */
#define STEP2_INPUTS 3
static void entry_state(uint32_t input, uint64_t r[16], uint8_t xmm[16][16])
{
    rng_state = UINT64_C(0xd1b54a32d192ed03) ^ ((uint64_t)input * UINT64_C(0x9e3779b97f4a7c15)) ^ 0x7a;
    for (int i = 0; i < 16; i++) r[i] = rnd();
    for (int i = 0; i < 16; i++) for (int j = 0; j < 16; j += 8) { uint64_t v = rnd(); memcpy(&xmm[i][j], &v, 8); }
    static const uint64_t ptr_off[4] = { 0x100, 0x800, 0x1000, 0x2000 };
    static const int argreg[4] = { 1, 2, 8, 9 };   /* rcx rdx r8 r9 */
    for (int a = 0; a < 4; a++) {
        uint64_t v;
        switch ((input + a * (input / 3 + 1)) % 4) {
        case 0: v = SCR_BASE + ptr_off[a]; break;              /* pointer */
        case 1: v = SCR_BASE + ptr_off[(a + 1) & 3] + 0x40; break;
        case 2: v = rnd() % 16; break;                          /* small */
        default: v = (input & 1) ? SCR_BASE + 0x3000 + a * 0x100 : rnd() % 1000; break;
        }
        r[argreg[a]] = v;
    }
    /* doubles in xmm0-3 for float arguments */
    for (int a = 0; a < 4; a++) {
        double d = (double)(int64_t)(rnd() % 2001 - 1000) / 8.0;
        memcpy(&xmm[a][0], &d, 8);
    }
    r[4] = RSP0;
}

/* --------------------------------------------------------------- results */
static uint64_t fnv(uint64_t h, const void *p, size_t n)
{
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= UINT64_C(0x100000001b3); }
    return h;
}

/* Hashes the windows and the changed words of .data (against the pristine

/* Hashes the windows and the changed words of .data (against the pristine
 * copy), and puts .data back as it was. */
static void finish(StepOut *o, uint8_t *scr, uint8_t *stk, uint8_t *image)
{
    uint64_t zero = 0;
    memcpy(stk + (RSP0 - STK_BASE), &zero, 8);  /* the return address differs by design */
    uint64_t h = UINT64_C(0xcbf29ce484222325);
    h = fnv(h, scr, SCR_SIZE);
    h = fnv(h, stk, STK_SIZE);
    uint32_t changed = 0;
    for (uint64_t off = data_lo; off < data_hi; off += 4096) {
        uint64_t end = off + 4096 < data_hi ? off + 4096 : data_hi;
        if (!memcmp(image + off, img_pristine + off, end - off)) continue;
        for (uint64_t w = off; w < end; w += 8) {
            if (memcmp(image + w, img_pristine + w, 8)) {
                h = fnv(h, &w, 8);
                h = fnv(h, image + w, 8);
                changed++;
            }
        }
        memcpy(image + off, img_pristine + off, end - off);
    }
    o->memhash = h;
    o->changed = changed;
}

static uint64_t out_hash(const StepOut *o)
{
    uint64_t h = UINT64_C(0xcbf29ce484222325);
    h = fnv(h, o->r, sizeof o->r);
    h = fnv(h, o->xmm, sizeof o->xmm);
    h = fnv(h, &o->memhash, 8);
    h = fnv(h, &o->changed, 4);
    return h;
}

/* -------------------------------------------------- the converted side */
/* A guest call or jump: the body that owns the address (an entry or a
 * resume point inside it) continues there. */
static int dispatch(SeCpu *c, uint64_t target)
{
    const BundleRecord *r = se_body_bundle_find_label64(target);
    if (!r || !r->entry) { c->rip = target; return c->error = SE_TARGET; }
    c->rip = target;
    return se_body_guest_invoke64(c, r->entry);
}

static uint8_t *lscr, *lstk;
static SeRegion regions[3];
static int run_lifted(uint64_t address, uint32_t input, StepOut *o)
{
    memset(o, 0, sizeof *o);
    regions[0] = (SeRegion){ SCR_BASE, SCR_SIZE, lscr, 1 };
    regions[1] = (SeRegion){ STK_BASE, STK_SIZE, lstk, 1 };
    regions[2] = (SeRegion){ IMG_BASE, img_size > IMG_SPAN ? img_size : IMG_SPAN, img, 1 };
    static SeCpu c;
    memset(&c, 0, sizeof c);
    entry_state(input, c.r, c.xmm);
    c.regions = regions;
    c.region_count = 3;
    c.dispatch = dispatch;
    c.step_limit = STEP_LIMIT;
    c.call_limit = 1024;
    c.mxcsr = 0x1f80;
    fill_scratch(lscr, input);
    memset(lstk, 0, STK_SIZE);
    uint64_t ret = RET_SENTINEL;
    memcpy(lstk + (RSP0 - STK_BASE), &ret, 8);
    int rc = dispatch(&c, address);
    /* A body ending in a tail call hands the target back (runtime.h se_tail).
     * After very deep recursion (past the 256-entry return cache) a body can
     * also come back with SE_OK and rip on a guest return address: carry on
     * from there until the function returns to the sentinel. */
    for (unsigned guard = 0; (rc == SE_TAIL_PENDING || (rc == SE_OK && !c.error && c.rip != RET_SENTINEL)) && guard < 100000; guard++)
        rc = dispatch(&c, c.rip);
    if (rc == SE_TAIL_PENDING) rc = SE_TARGET;
    if (rc == SE_OK && (c.rip != RET_SENTINEL || c.r[4] != RSP0 + 8)) rc = 100;
    memcpy(o->r, c.r, sizeof o->r);
    memcpy(o->xmm, c.xmm, sizeof o->xmm);
    finish(o, lscr, lstk, img);
    return rc;
}

static void setup_lifted_memory(void)
{
    lscr = calloc(1, SCR_SIZE);
    lstk = calloc(1, STK_SIZE);
    img_pristine = malloc(img_size);
    memcpy(img_pristine, img, img_size);
}

#ifdef STEP2_ORACLE
/* ======================================================= Linux oracle */
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>

typedef struct { uint64_t r[16]; uint8_t xmm[16][16]; uint64_t host_rsp; } NState;

/* RSQRTSS/RSQRTPS/RCPSS/RCPPS give approximate results whose exact bits
 * depend on the CPU. The converted code uses AMD Zen 4's tables on purpose
 * (approx_zen4_table64.h), so on another CPU a case using them would differ
 * from the PC for that reason alone. With the bodies built with
 * -include approx_switch64.h -DSE64_APPROX_SWITCH and this file with
 * -DSE64_APPROX_SWITCH (build_oracle.sh APPROX=1), a case that uses them is
 * first run with this
 * computer's own instructions and compared exactly with the PC code (that
 * checks the conversion), then run again with the Zen 4 tables, and that
 * result is what the phone is asked to match (the phone always uses the
 * tables). Such cases are marked reserved = 1 in the cases file. Without the
 * define the oracle works as before. */
#ifdef SE64_APPROX_SWITCH
int se_approx_host;
unsigned long se_approx_uses;
#endif
void step1_native_call(NState *s, uint64_t fn);

/* The PC side, in a forked child: the image is mapped at its real address,
 * executable; scratch and stack at theirs. 0 if it returned normally. */
static int run_native(uint64_t address, uint32_t input, StepOut *o)
{
    int fd[2];
    if (pipe(fd)) return -1;
    pid_t pid = fork();
    if (pid == 0) {
        close(fd[0]);
        struct itimerval t = { { 0, 0 }, { 0, 500000 } };  /* 0.5 s of CPU */
        setitimer(ITIMER_VIRTUAL, &t, NULL);
        signal(SIGVTALRM, SIG_DFL);
        alarm(3);
        uint8_t *scr = (uint8_t *)(uintptr_t)SCR_BASE, *stk = (uint8_t *)(uintptr_t)STK_BASE;
        fill_scratch(scr, input);
        memset(stk, 0, STK_SIZE);
        NState s;
        memset(&s, 0, sizeof s);
        entry_state(input, s.r, s.xmm);
        step1_native_call(&s, address);
        StepOut out;
        memset(&out, 0, sizeof out);
        memcpy(out.r, s.r, sizeof out.r);
        memcpy(out.xmm, s.xmm, sizeof out.xmm);
        finish(&out, scr, stk, (uint8_t *)(uintptr_t)IMG_BASE);
        if (write(fd[1], &out, sizeof out) != sizeof out) _exit(3);
        _exit(0);
    }
    close(fd[1]);
    ssize_t got = read(fd[0], o, sizeof *o);
    close(fd[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    if (got != sizeof *o || !WIFEXITED(st) || WEXITSTATUS(st)) return 1;
    return 0;
}

static const char *why_differ(const StepOut *a, const StepOut *b, char *why, size_t n)
{
    static const char *names[16] = { "rax","rcx","rdx","rbx","rsp","rbp","rsi","rdi","r8","r9","r10","r11","r12","r13","r14","r15" };
    for (int i = 0; i < 16; i++)
        if (a->r[i] != b->r[i]) { snprintf(why, n, "%s %llx vs %llx", names[i], (unsigned long long)a->r[i], (unsigned long long)b->r[i]); return why; }
    for (int i = 0; i < 16; i++)
        if (memcmp(a->xmm[i], b->xmm[i], 16)) { snprintf(why, n, "xmm%d", i); return why; }
    snprintf(why, n, "memory (%u vs %u words of .data)", a->changed, b->changed);
    return why;
}

/* step2-oracle SkyrimSE.exe TARGETS PART NPARTS OUT.bin
 * TARGETS: one hex address a line (the bundle's main-image functions).
 * Does the targets whose line number % NPARTS == PART. */
int main(int argc, char **argv)
{
    if (argc < 6) { fprintf(stderr, "usage: step2-oracle SkyrimSE.exe TARGETS PART NPARTS OUT.bin\n"); return 2; }
    unsigned part = atoi(argv[3]), nparts = atoi(argv[4]);
    const char *err = NULL;
    uint8_t *fixed = mmap((void *)(uintptr_t)IMG_BASE, 0x4000000, PROT_READ | PROT_WRITE | PROT_EXEC,
                          MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    void *s1 = mmap((void *)(uintptr_t)SCR_BASE, SCR_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    void *s2 = mmap((void *)(uintptr_t)STK_BASE, STK_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (fixed != (void *)(uintptr_t)IMG_BASE || s1 != (void *)(uintptr_t)SCR_BASE || s2 != (void *)(uintptr_t)STK_BASE) {
        fprintf(stderr, "can't map the fixed addresses\n"); return 1;
    }
    if (!load_image(argv[1], fixed, &err)) { fprintf(stderr, "%s\n", err); return 1; }
    img = calloc(1, img_size > IMG_SPAN ? img_size : IMG_SPAN);
    memcpy(img, fixed, img_size);
    setup_lifted_memory();
    FILE *tf = fopen(argv[2], "r"), *out = fopen(argv[5], "wb");
    if (!tf || !out) { fprintf(stderr, "can't open the targets or the output\n"); return 1; }
    unsigned fns = 0, kept = 0, pc_fail = 0, differ = 0, fns_kept = 0, too_long = 0, stopped = 0;
    unsigned approx = 0, approx_other = 0, approx_lost = 0;
    char line[64];
    for (uint32_t fi = 0; fgets(line, sizeof line, tf); fi++) {
        if (fi % nparts != part) continue;
        uint64_t address = strtoull(line, NULL, 16);
        if (!address) continue;
        fns++;
        unsigned kept_here = 0;
        for (uint32_t k = 0; k < STEP2_INPUTS; k++) {
            uint32_t input = fi * STEP2_INPUTS + k;
            StepOut pc, lifted;
            if (run_native(address, input, &pc)) { pc_fail++; continue; }
#ifdef SE64_APPROX_SWITCH
            se_approx_host = 1;
            se_approx_uses = 0;
#endif
            int rc = run_lifted(address, input, &lifted);
#ifdef SE64_APPROX_SWITCH
            se_approx_host = 0;
#endif
            if (rc == SE_STEPS) { too_long++; continue; }  /* a long loop: too slow for a quick test */
            char why[128];
            if (rc != SE_OK) {
                stopped++;
                printf("stops %llx input %u: code %d\n", (unsigned long long)address, input, rc);
                continue;
            }
            if (memcmp(&pc, &lifted, sizeof pc)) {
                differ++;
                printf("differs %llx input %u: %s\n", (unsigned long long)address, input, why_differ(&pc, &lifted, why, sizeof why));
                continue;
            }
            StepCase sc = { address, input, 0, out_hash(&pc) };
#ifdef SE64_APPROX_SWITCH
            if (se_approx_uses) {
                /* The conversion matched with this CPU's own instructions; the
                 * phone will use the Zen 4 tables, so expect what they give.
                 * The same path is expected: if the tables' bits change the
                 * outcome (a stop, a long loop), the case is left out. */
                StepOut zen4;
                if (run_lifted(address, input, &zen4) != SE_OK) {
                    approx_lost++;
                    printf("approx-dropped %llx input %u\n", (unsigned long long)address, input);
                    continue;
                }
                sc.reserved = 1;
                sc.outhash = out_hash(&zen4);
                approx++;
                if (sc.outhash != out_hash(&pc)) {
                    approx_other++;
                    printf("approx %llx input %u: Zen 4 tables give other bits than this CPU\n", (unsigned long long)address, input);
                }
            }
#endif
            fwrite(&sc, sizeof sc, 1, out);
            kept++; kept_here++;
        }
        if (kept_here) fns_kept++;
        fflush(stdout);
    }
    fclose(out);
    fprintf(stderr, "oracle part %u: %u functions, %u cases kept (%u functions), %u inputs the PC code itself can't run, %u too long, %u stop in the converted code, %u differ",
            part, fns, kept, fns_kept, pc_fail, too_long, stopped, differ);
#ifdef SE64_APPROX_SWITCH
    fprintf(stderr, ", %u kept use rsqrt/rcp (%u with other bits than this CPU), %u rsqrt/rcp left out",
            approx, approx_other, approx_lost);
#else
    (void)approx; (void)approx_other; (void)approx_lost;
#endif
    fprintf(stderr, "\n");
    return 0;
}

#else
/* ============================================================ the test */
static char *report;
static size_t report_len, report_cap;
static void say(const char *fmt, ...)
{
    char line[512];
    va_list ap; va_start(ap, fmt); int n = vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    if (n < 0) return;
    if ((size_t)n >= sizeof line) n = sizeof line - 1;
    if (report_len + n + 1 > report_cap) { report_cap = (report_cap + n + 1) * 2; report = realloc(report, report_cap); }
    memcpy(report + report_len, line, n + 1);
    report_len += n;
}

volatile unsigned Step2_Done, Step2_Total;  /* progress, read by the app */

/* Runs every case in cases_path; returns the report (owned by this file). */
const char *Step2_Run(const char *exe_path, const char *cases_path)
{
    report_len = 0;
    say("SE64 iOS step 2: Skyrim's whole program, converted, on this phone\n");
    struct utsname u;
    if (!uname(&u)) say("Device: %s, %s %s\n", u.machine, u.sysname, u.release);
    say("\n");
    const char *err = NULL;
    if (!img) {
        img = load_image(exe_path, NULL, &err);
        if (!img) { say("FAILED: %s (%s)\n", err, exe_path); return report; }
        setup_lifted_memory();
    }
    FILE *f = fopen(cases_path, "rb");
    char magic[8];
    uint32_t n = 0;
    if (!f || fread(magic, 8, 1, f) != 1 || memcmp(magic, CASES_MAGIC, 8) || fread(&n, 4, 1, f) != 1) {
        say("FAILED: can't read the test cases (%s)\n", cases_path); if (f) fclose(f); return report;
    }
    StepCase *cases = malloc((size_t)n * sizeof *cases);
    if (!cases || fread(cases, sizeof *cases, n, f) != n) { say("FAILED: the test cases are cut short\n"); fclose(f); return report; }
    fclose(f);
    unsigned fns = 0;
    for (uint32_t i = 0; i < n; i++) if (!i || cases[i].address != cases[i - 1].address) fns++;
    say("SkyrimSE.exe loaded: image %llu MB, .data %llu MB\n", (unsigned long long)(img_size >> 20), (unsigned long long)((data_hi - data_lo) >> 20));
    say("Converted program: %u functions in the app\n", (unsigned)se_body_bundle_count64());
    unsigned zen4 = 0;
    for (uint32_t i = 0; i < n; i++) if (cases[i].reserved == 1) zen4++;
    say("Testing %u functions, %u test cases with the PC's results\n", fns, n);
    if (zen4) say("(%u of them use rsqrt/rcp: checked against the converted code's own results with the Zen 4 tables, after the conversion matched the PC on the test computer's own CPU)\n", zen4);
    say("\n");
    Step2_Total = n;
    unsigned ok = 0, bad = 0;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (uint32_t i = 0; i < n; i++) {
        const StepCase *k = &cases[i];
        StepOut o;
        int rc = run_lifted(k->address, k->input, &o);
        if (rc == SE_OK && out_hash(&o) == k->outhash) ok++;
        else {
            bad++;
            if (bad <= 20) {
                const char *ap = k->reserved == 1 ? " (an rsqrt/rcp case: expected the Zen 4 tables' results)" : "";
                if (rc != SE_OK) say("MISMATCH %llx input %u: stopped with code %d%s\n", (unsigned long long)k->address, k->input, rc, ap);
                else say("MISMATCH %llx input %u: different results%s\n", (unsigned long long)k->address, k->input, ap);
            }
        }
        Step2_Done = i + 1;
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double s = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
    say("\n%u of %u match the PC exactly (%u differ) in %.1f s\n", ok, n, bad, s);
    say(bad ? "RESULT: some converted functions behave differently on this phone.\n"
            : "RESULT: every tested Skyrim function gave the PC's exact results on this phone.\n");
    free(cases);
    return report;
}

#ifdef STEP2_CLI
int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: step2-check SkyrimSE.exe cases.bin\n"); return 2; }
    fputs(Step2_Run(argv[1], argv[2]), stdout);
    return 0;
}
#endif
#endif
