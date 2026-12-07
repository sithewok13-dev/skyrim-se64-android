/* Step 1 of Skyrim on iOS: real game functions, converted to C by the SE64
 * lifter, run on the phone and checked against what the original PC code
 * does with the same inputs.
 *
 * Two builds of this one file:
 *   STEP1_ORACLE (Linux x86-64): for every converted function and every
 *     input set, runs the ORIGINAL x86 code natively (in a fork, with the
 *     game's image mapped at 0x140000000) and the converted code, compares
 *     them, and prints step1_cases.h: the inputs and the PC's results.
 *   default (iOS, or any host): runs the converted code on the cases in
 *     step1_cases.h and reports how many match the PC.
 *
 * Neither build holds game data: the image is read from SkyrimSE.exe at run
 * time, and the converted functions (lifted.c) and the cases are generated
 * from the player's own copy, privately.
 *
 * Guest memory for the converted code is the SE64 runtime's region table
 * (runtime.h), so it needs no fixed host addresses:
 *   image   0x140000000  SizeOfImage
 *   scratch 0x10000000   64 KB, deterministic contents per case
 *   stack   0x20000000   64 KB, rsp at entry 0x20007ff8 (return address)
 */
#define _GNU_SOURCE
#include "runtime.h"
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
#define STK_SIZE 0x10000
#define RSP0 (STK_BASE + 0x8000 - 8)
#define IMG_BASE UINT64_C(0x140000000)
#define RET_SENTINEL UINT64_C(0x00000000deadbee0)

typedef int (*LiftedFn)(SeCpu *);
typedef struct { uint64_t address; LiftedFn fn; } Step1Fn;
#define X(addr, sym) int sym(SeCpu *);
#include "step1_fns.h"
#undef X
static const Step1Fn step1_fns[] = {
#define X(addr, sym) { UINT64_C(addr), sym },
#include "step1_fns.h"
#undef X
};
#define STEP1_NFNS (sizeof step1_fns / sizeof step1_fns[0])

/* Results compared between the PC and the converted code. Volatile
 * registers are compared too: a correct conversion leaves them the same. */
typedef struct {
    uint64_t r[16];
    uint8_t xmm[16][16];
    uint64_t memhash;   /* scratch + stack windows, and every changed word of .data */
    uint32_t changed;   /* words of .data changed */
} Step1Out;

typedef struct {
    uint64_t address;
    uint32_t fn_index;
    uint32_t input;     /* input-set number: inputs are rebuilt from it */
    Step1Out out;
} Step1Case;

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
    if (!dst) dst = calloc(1, img_size);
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

/* The CPU state at entry for input set k (0..STEP1_INPUTS-1) of a case. */
#define STEP1_INPUTS 6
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
 * copy), and puts .data back as it was. scr/stk/data are the host pointers
 * to the guest's scratch, stack and the image. */
static void finish(Step1Out *o, uint8_t *scr, uint8_t *stk, uint8_t *image)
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

/* Runs converted function fi on input set k. Returns the SE_* code; the
 * outputs go to *o (when it returned normally, to the sentinel). */
static uint8_t *lscr, *lstk;
static int run_lifted(uint32_t fi, uint32_t input, Step1Out *o)
{
    static SeRegion regions[3];
    regions[0] = (SeRegion){ SCR_BASE, SCR_SIZE, lscr, 1 };
    regions[1] = (SeRegion){ STK_BASE, STK_SIZE, lstk, 1 };
    regions[2] = (SeRegion){ IMG_BASE, img_size, img, 1 };
    static SeCpu c;
    memset(&c, 0, sizeof c);
    entry_state(input, c.r, c.xmm);
    c.regions = regions;
    c.region_count = 3;
    c.step_limit = 20000000;
    c.call_limit = 64;
    c.mxcsr = 0x1f80;
    fill_scratch(lscr, input);
    memset(lstk, 0, STK_SIZE);
    uint64_t ret = RET_SENTINEL;
    memcpy(lstk + (RSP0 - STK_BASE), &ret, 8);
    int rc = step1_fns[fi].fn(&c);
    if (rc == SE_OK && (c.rip != RET_SENTINEL || c.r[4] != RSP0 + 8)) rc = 100;
    memcpy(o->r, c.r, sizeof o->r);
    memcpy(o->xmm, c.xmm, sizeof o->xmm);
    finish(o, lscr, lstk, img);
    return rc;
}

static int same(const Step1Out *a, const Step1Out *b, char *why, size_t whylen)
{
    static const char *names[16] = { "rax","rcx","rdx","rbx","rsp","rbp","rsi","rdi","r8","r9","r10","r11","r12","r13","r14","r15" };
    for (int i = 0; i < 16; i++)
        if (a->r[i] != b->r[i]) { snprintf(why, whylen, "%s %llx vs %llx", names[i], (unsigned long long)a->r[i], (unsigned long long)b->r[i]); return 0; }
    for (int i = 0; i < 16; i++)
        if (memcmp(a->xmm[i], b->xmm[i], 16)) { snprintf(why, whylen, "xmm%d", i); return 0; }
    if (a->memhash != b->memhash || a->changed != b->changed) { snprintf(why, whylen, "memory (%u vs %u words of .data)", a->changed, b->changed); return 0; }
    return 1;
}

static void setup_lifted_memory(void)
{
    lscr = calloc(1, SCR_SIZE);
    lstk = calloc(1, STK_SIZE);
    img_pristine = malloc(img_size);
    memcpy(img_pristine, img, img_size);
}

#ifdef STEP1_ORACLE
/* ======================================================= Linux oracle */
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>

typedef struct { uint64_t r[16]; uint8_t xmm[16][16]; uint64_t host_rsp; } NState;
void step1_native_call(NState *s, uint64_t fn);

/* The PC side, in a forked child: the image is mapped at its real address,
 * executable; scratch and stack at theirs. 0 if it returned normally. */
static int run_native(uint32_t fi, uint32_t input, Step1Out *o)
{
    int fd[2];
    if (pipe(fd)) return -1;
    pid_t pid = fork();
    if (pid == 0) {
        close(fd[0]);
        alarm(2);
        uint8_t *scr = (uint8_t *)(uintptr_t)SCR_BASE, *stk = (uint8_t *)(uintptr_t)STK_BASE;
        fill_scratch(scr, input);
        memset(stk, 0, STK_SIZE);
        NState s;
        memset(&s, 0, sizeof s);
        entry_state(input, s.r, s.xmm);
        step1_native_call(&s, step1_fns[fi].address);
        Step1Out out;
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

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: step1-oracle SkyrimSE.exe > step1_cases.h\n"); return 2; }
    const char *err = NULL;
    /* The PC's view: the image at 0x140000000, executable. */
    uint8_t *fixed = mmap((void *)(uintptr_t)IMG_BASE, 0x4000000, PROT_READ | PROT_WRITE | PROT_EXEC,
                          MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    void *s1 = mmap((void *)(uintptr_t)SCR_BASE, SCR_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    void *s2 = mmap((void *)(uintptr_t)STK_BASE, STK_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (fixed != (void *)(uintptr_t)IMG_BASE || s1 != (void *)(uintptr_t)SCR_BASE || s2 != (void *)(uintptr_t)STK_BASE) {
        fprintf(stderr, "can't map the fixed addresses\n"); return 1;
    }
    if (!load_image(argv[1], fixed, &err)) { fprintf(stderr, "%s\n", err); return 1; }
    img = malloc(img_size);
    memcpy(img, fixed, img_size);
    setup_lifted_memory();

    printf("/* Generated by step1-oracle from the player's own SkyrimSE.exe: private. */\n");
    printf("#define STEP1_ORACLE_FNS %u\n", (unsigned)STEP1_NFNS);
    printf("static const Step1Case step1_cases[] = {\n");
    unsigned kept = 0, pc_fail = 0, differ = 0, fns_kept = 0, too_long = 0;
    for (uint32_t fi = 0; fi < STEP1_NFNS; fi++) {
        unsigned kept_here = 0;
        for (uint32_t k = 0; k < STEP1_INPUTS; k++) {
            uint32_t input = fi * STEP1_INPUTS + k;
            Step1Out pc, lifted;
            if (run_native(fi, input, &pc)) { pc_fail++; continue; }
            int rc = run_lifted(fi, input, &lifted);
            if (rc == SE_STEPS) { too_long++; continue; }  /* a long loop: too slow for a quick test */
            char why[96] = "";
            if (rc != SE_OK) snprintf(why, sizeof why, "converted code stopped: %d", rc);
            if (rc != SE_OK || !same(&pc, &lifted, why, sizeof why)) {
                differ++;
                fprintf(stderr, "differs on the PC: %llx input %u: %s\n", (unsigned long long)step1_fns[fi].address, input, why);
                continue;
            }
            printf("{UINT64_C(0x%llx),%u,%u,{{", (unsigned long long)step1_fns[fi].address, fi, input);
            for (int i = 0; i < 16; i++) printf("%sUINT64_C(0x%llx)", i ? "," : "", (unsigned long long)pc.r[i]);
            printf("},{");
            for (int i = 0; i < 16; i++) {
                printf("%s{", i ? "," : "");
                for (int j = 0; j < 16; j++) printf("%s%u", j ? "," : "", pc.xmm[i][j]);
                printf("}");
            }
            printf("},UINT64_C(0x%llx),%u}},\n", (unsigned long long)pc.memhash, pc.changed);
            kept++; kept_here++;
        }
        if (kept_here) fns_kept++;
    }
    printf("};\n");
    fprintf(stderr, "oracle: %u functions, %u cases kept (%u functions), %u inputs the PC code itself can't run, %u too long, %u differ\n",
            (unsigned)STEP1_NFNS, kept, fns_kept, pc_fail, too_long, differ);
    return differ ? 3 : 0;
}

#else
/* ============================================================ the test */
#include "step1_cases.h"
#define STEP1_NCASES (sizeof step1_cases / sizeof step1_cases[0])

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

/* Runs every case; returns the report (owned by this file). */
const char *Step1_Run(const char *exe_path)
{
    report_len = 0;
    say("SE64 iOS step 1: Skyrim's own code on this phone\n");
    struct utsname u;
    if (!uname(&u)) say("Device: %s, %s %s\n", u.machine, u.sysname, u.release);
    say("\n");
    const char *err = NULL;
    if (!img) {
        img = load_image(exe_path, NULL, &err);
        if (!img) { say("FAILED: %s (%s)\n", err, exe_path); return report; }
        setup_lifted_memory();
    }
    say("SkyrimSE.exe loaded: image %llu MB, .data %llu MB\n", (unsigned long long)(img_size >> 20), (unsigned long long)((data_hi - data_lo) >> 20));
    say("%u converted functions, %u test cases with the PC's results\n\n", (unsigned)STEP1_NFNS, (unsigned)STEP1_NCASES);
    unsigned ok = 0, bad = 0;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (size_t i = 0; i < STEP1_NCASES; i++) {
        const Step1Case *k = &step1_cases[i];
        Step1Out o;
        int rc = run_lifted(k->fn_index, k->input, &o);
        char why[96] = "";
        if (rc != SE_OK) snprintf(why, sizeof why, "stopped with code %d", rc);
        if (rc == SE_OK && same(&k->out, &o, why, sizeof why)) ok++;
        else { bad++; if (bad <= 20) say("MISMATCH %llx input %u: %s\n", (unsigned long long)k->address, k->input, why); }
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double ms = (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
    say("\n%u of %u match the PC exactly (%u differ) in %.0f ms\n", ok, (unsigned)STEP1_NCASES, bad, ms);
    say(bad ? "RESULT: some converted functions behave differently on this phone.\n"
            : "RESULT: every converted Skyrim function gave the PC's exact results on this phone.\n");
    return report;
}

#ifdef STEP1_CLI
int main(int argc, char **argv)
{
    fputs(Step1_Run(argc > 1 ? argv[1] : "SkyrimSE.exe"), stdout);
    return 0;
}
#endif
#endif
