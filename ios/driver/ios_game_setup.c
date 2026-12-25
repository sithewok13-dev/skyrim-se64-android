/* First-start setup of the run folder from the player's own game files
 * (Added, iOS). A port of the Android launcher's Se64GameBuilder and
 * Se64CabExtractor (engine/android/.../se64): the same pinned SHA-256s.
 *
 * The run folder is the app's Documents folder (Files > On My iPhone >
 * SkyrimSE). The player copies their own Skyrim Special Edition folder (GOG
 * 1.6.1179) there; the app never ships any of it. At start:
 *   1. The game folder is found: Game/, the Documents folder itself, or one
 *      folder inside it that holds SkyrimSE.exe. It becomes Game/ (renamed,
 *      or its entries moved in; nothing is copied or deleted).
 *   2. Game/SkyrimSE.exe -> Game-image.bin (sections mapped, every import
 *      slot bound to 0x7001000000 + 16*i, TLS index 0), checked by SHA-256.
 *   3. Game-input.bin (48 fixed bytes).
 *   4. redist-d3dx9_42.image and redist-x3daudio1_7.image from the DirectX
 *      CABs in Game/__redist/DirectX (MS-CAB, LZX) or loose DLLs.
 *   5. source-file.bin from Game/Skyrim_Default.ini (1859 bytes, CRLF).
 *   6. Game/Skyrim.ccc and Game/Data are checked.
 * Anything missing is described in plain words for an alert. */
#define _GNU_SOURCE 1 /* memmem on Linux (the rig test); Darwin has it */
#include "ios_game_setup.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define GOG_EXE_SHA "9b0fc7880c4b12d436bfb59bcae64868f176dbc04010adbd9bc2ecb64bc8ed3f"
#define GOG_EXE_BYTES 36958208u
#define IMAGE_SHA "9c90444d0fe8432247edd4a2105eacf6387f66e519435dd2bc80acb0b263fc9e"
#define IMAGE_BYTES 58973696u
#define INPUT_SHA "23e043aa2df2d0090d8c7b2c0507cc48a69f76dfca5957d604758af0502f8fbd"
#define CCC_SHA "abdbd029c2aaf1c401c7537ae8bd9201258eb68a36f0513253c54d7c0e244a3b"
#define CCC_BYTES 2035
#define INI_BYTES 1859
#define THUNK_BASE UINT64_C(0x7001000000)
#define REDIST_STOP_BASE UINT64_C(0x7013000000)

/* ------------------------------------------------------------ SHA-256 */
typedef struct { uint32_t h[8]; uint64_t n; uint8_t b[64]; unsigned used; } Sha256;
static const uint32_t K256[64] = {
 0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
 0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
 0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
 0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
 0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
 0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
 0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
 0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void sha_block(Sha256 *s, const uint8_t *p)
{
    uint32_t w[64], a, b, c, d, e, f, g, h;
    for (int i = 0; i < 16; ++i)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
static void sha256_hex(const uint8_t *p, size_t n, char out[65])
{
    static const uint32_t init[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    Sha256 s;
    memcpy(s.h, init, sizeof init);
    s.n = (uint64_t)n * 8;
    size_t i = 0;
    for (; i + 64 <= n; i += 64)
        sha_block(&s, p + i);
    uint8_t last[128] = {0};
    size_t r = n - i;
    memcpy(last, p + i, r);
    last[r] = 0x80;
    size_t len = r < 56 ? 64 : 128;
    for (int k = 0; k < 8; ++k)
        last[len - 1 - k] = (uint8_t)(s.n >> (8 * k));
    sha_block(&s, last);
    if (len == 128)
        sha_block(&s, last + 64);
    for (int k = 0; k < 8; ++k)
        snprintf(out + 8 * k, 9, "%08x", s.h[k]);
}

/* ------------------------------------------------------------ helpers */
static uint16_t u16(const uint8_t *b, size_t o) { return (uint16_t)(b[o] | b[o + 1] << 8); }
static uint32_t u32(const uint8_t *b, size_t o) { return (uint32_t)b[o] | (uint32_t)b[o + 1] << 8 | (uint32_t)b[o + 2] << 16 | (uint32_t)b[o + 3] << 24; }
static uint64_t u64(const uint8_t *b, size_t o) { return u32(b, o) | (uint64_t)u32(b, o + 4) << 32; }
static void w64(uint8_t *b, size_t o, uint64_t v) { for (int i = 0; i < 8; ++i) b[o + i] = (uint8_t)(v >> (8 * i)); }

static void logf_(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("ios_setup ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

typedef struct { char *buf; size_t cap, len; int problems; } Msg;
static void say(Msg *m, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    if (m->len < m->cap) {
        int n = vsnprintf(m->buf + m->len, m->cap - m->len, fmt, ap);
        if (n > 0)
            m->len += (size_t)n < m->cap - m->len ? (size_t)n : m->cap - m->len - 1;
    }
    va_end(ap);
}
static void problem(Msg *m, const char *fmt, ...)
{
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    logf_("problem: %s", line);
    say(m, "\xE2\x80\xA2 %s\n", line);
    m->problems++;
}

static uint8_t *read_all(const char *path, size_t max, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    struct stat st;
    if (fstat(fileno(f), &st) || !S_ISREG(st.st_mode) || (uint64_t)st.st_size > max) {
        fclose(f);
        return NULL;
    }
    size_t n = (size_t)st.st_size;
    uint8_t *p = malloc(n ? n : 1);
    if (p && fread(p, 1, n, f) != n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    if (p)
        *len = n;
    return p;
}

static int write_atomic(const char *path, const uint8_t *p, size_t n)
{
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return -1;
    int ok = fwrite(p, 1, n, f) == n;
    ok &= fflush(f) == 0;
    ok &= fsync(fileno(f)) == 0;
    ok &= fclose(f) == 0;
    if (!ok || rename(tmp, path)) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

static long long file_size(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) ? (long long)st.st_size : -1;
}
static int is_dir(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* The entry of dir whose name matches want ignoring case (exact first). */
static int find_ci(const char *dir, const char *want, char *out, size_t cap)
{
    char p[1100];
    snprintf(p, sizeof p, "%s/%s", dir, want);
    struct stat st;
    if (lstat(p, &st) == 0) {
        snprintf(out, cap, "%s", p);
        return 1;
    }
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    struct dirent *e;
    int found = 0;
    while ((e = readdir(d))) {
        if (!strcasecmp(e->d_name, want)) {
            snprintf(out, cap, "%s/%s", dir, e->d_name);
            found = 1;
            break;
        }
    }
    closedir(d);
    return found;
}

/* Make dir/canon the entry's exact name (the driver opens exact paths). */
static int canon_name(const char *dir, const char *canon, char *out, size_t cap)
{
    char got[1100];
    if (!find_ci(dir, canon, got, sizeof got))
        return 0;
    snprintf(out, cap, "%s/%s", dir, canon);
    if (strcmp(got, out)) {
        if (rename(got, out)) {
            logf_("rename %s -> %s failed: %s", got, out, strerror(errno));
            snprintf(out, cap, "%s", got);
        } else
            logf_("renamed %s -> %s", got, out);
    }
    return 1;
}

/* ------------------------------------------------------------ the game folder */
static const char *const own_entries[] = {
    "Game", "Game-image.bin", "Game-input.bin", "native.bin", "redist-d3dx9_42.image",
    "redist-x3daudio1_7.image", "source-file.bin", "se64-driver-log.txt", "se64.env",
    "WritableData", "LocalAppData", "Documents", "captures", "logs", "Inbox", NULL};
static int own_entry(const char *name)
{
    if (name[0] == '.')
        return 1;
    for (const char *const *o = own_entries; *o; ++o)
        if (!strcasecmp(name, *o))
            return 1;
    return 0;
}

/* Moves every entry of src (not the app's own files) into Game/ unless Game/ has it. */
static void move_entries(const char *src, Msg *m)
{
    DIR *d = opendir(src);
    if (!d)
        return;
    struct dirent *e;
    char from[1100], to[1100], have[1100];
    while ((e = readdir(d))) {
        if (own_entry(e->d_name))
            continue;
        snprintf(from, sizeof from, "%s/%s", src, e->d_name);
        if (find_ci("Game", e->d_name, have, sizeof have)) {
            logf_("kept Game's own %s; %s left where it is", have, from);
            continue;
        }
        snprintf(to, sizeof to, "Game/%s", e->d_name);
        if (rename(from, to))
            problem(m, "Could not move %s into the Game folder (%s).", from, strerror(errno));
        else
            logf_("moved %s -> %s", from, to);
    }
    closedir(d);
}

static void locate_game(Msg *m)
{
    char p[1100];
    if (is_dir("Game") && find_ci("Game", "SkyrimSE.exe", p, sizeof p))
        return;
    if (find_ci(".", "SkyrimSE.exe", p, sizeof p)) {
        logf_("game files at the top of the folder: moving them into Game/");
        mkdir("Game", 0755);
        move_entries(".", m);
        return;
    }
    DIR *d = opendir(".");
    if (!d)
        return;
    struct dirent *e;
    char found[1100] = "";
    while ((e = readdir(d))) {
        if (own_entry(e->d_name) || !is_dir(e->d_name))
            continue;
        if (find_ci(e->d_name, "SkyrimSE.exe", p, sizeof p)) {
            snprintf(found, sizeof found, "%s", e->d_name);
            break;
        }
    }
    closedir(d);
    if (!found[0])
        return;
    if (!is_dir("Game")) {
        if (rename(found, "Game") == 0) {
            logf_("renamed the folder %s -> Game", found);
            return;
        }
        logf_("rename %s -> Game failed: %s", found, strerror(errno));
        mkdir("Game", 0755);
    }
    logf_("moving the entries of %s into Game/", found);
    move_entries(found, m);
    rmdir(found); /* only if it is empty now */
}

/* ------------------------------------------------------------ PE images */
typedef struct { uint32_t va, raw_size, raw_ptr; } Sec;
typedef struct { uint64_t base; uint32_t headers, size_of_image, import_rva, tls_rva; unsigned nsec; Sec sec[96]; } Pe;

static int parse_pe(const uint8_t *b, size_t n, Pe *pe)
{
    if (n < 0x400 || b[0] != 'M' || b[1] != 'Z')
        return -1;
    uint32_t off = u32(b, 0x3c);
    if ((size_t)off + 24 > n || memcmp(b + off, "PE\0\0", 4))
        return -1;
    size_t coff = off + 4, opt = coff + 20;
    unsigned nsec = u16(b, coff + 2), optsz = u16(b, coff + 16);
    if (opt + optsz > n || optsz < 112 || u16(b, opt) != 0x20b || nsec > 96)
        return -1;
    pe->base = u64(b, opt + 24);
    pe->size_of_image = u32(b, opt + 56);
    pe->headers = u32(b, opt + 60);
    uint32_t ndirs = u32(b, opt + 108);
    pe->import_rva = ndirs > 1 && 120 + 8 <= optsz ? u32(b, opt + 120) : 0;
    pe->tls_rva = ndirs > 9 && 112 + 72 + 8 <= optsz ? u32(b, opt + 112 + 72) : 0;
    pe->nsec = nsec;
    size_t st = opt + optsz;
    if (st + 40 * (size_t)nsec > n)
        return -1;
    for (unsigned i = 0; i < nsec; ++i) {
        pe->sec[i].va = u32(b, st + 40 * i + 12);
        pe->sec[i].raw_size = u32(b, st + 40 * i + 16);
        pe->sec[i].raw_ptr = u32(b, st + 40 * i + 20);
    }
    return 0;
}

static void map_sections(const uint8_t *b, size_t n, const Pe *pe, uint8_t *img, size_t len)
{
    size_t h = pe->headers;
    if (h > n) h = n;
    if (h > len) h = len;
    memcpy(img, b, h);
    for (unsigned i = 0; i < pe->nsec; ++i) {
        const Sec *s = &pe->sec[i];
        if (s->raw_ptr >= n)
            continue;
        size_t a = s->raw_size;
        if (a > n - s->raw_ptr)
            a = n - s->raw_ptr;
        if (a && (size_t)s->va + a <= len)
            memcpy(img + s->va, b + s->raw_ptr, a);
    }
}

/* name -> bound target, for the redist images (redist64.py) */
typedef struct { const char *name; uint64_t target; } Bind;
static const Bind shared_binds[] = {
    {"RtlCaptureContext", UINT64_C(0x7001000770)}, {"RtlLookupFunctionEntry", UINT64_C(0x7001000780)},
    {"RtlVirtualUnwind", UINT64_C(0x7001000790)}, {NULL, 0}};
static const Bind x3d_binds[] = {
    {"RtlCaptureContext", UINT64_C(0x7001000770)}, {"RtlLookupFunctionEntry", UINT64_C(0x7001000780)},
    {"RtlVirtualUnwind", UINT64_C(0x7001000790)}, {"tanf", UINT64_C(0x7001001e50)}, {"cosf", UINT64_C(0x7001001f70)},
    {"acosf", UINT64_C(0x7001001f40)}, {"atan2f", UINT64_C(0x7001001e20)}, {"sin", UINT64_C(0x7001001f00)},
    {"sinf", UINT64_C(0x7001001f60)}, {NULL, 0}};

/* binds == NULL: the game (every slot THUNK_BASE + 16*i); else by name, others REDIST_STOP_BASE + 16*i */
static void bind_imports(uint8_t *img, size_t len, uint32_t import_rva, const Bind *binds)
{
    size_t o = import_rva;
    unsigned idx = 0;
    while (o && o + 20 <= len) {
        uint32_t oft = u32(img, o), name = u32(img, o + 12), ft = u32(img, o + 16);
        if (!oft && !ft && !name)
            break;
        uint32_t lk = oft ? oft : ft;
        for (size_t s = 0; (size_t)lk + s * 8 + 8 <= len && (size_t)ft + s * 8 + 8 <= len; ++s) {
            uint64_t entry = u64(img, lk + s * 8);
            if (!entry)
                break;
            uint64_t target;
            if (!binds)
                target = THUNK_BASE + 16 * (uint64_t)idx;
            else {
                target = REDIST_STOP_BASE + 16 * (uint64_t)idx;
                if (!(entry >> 63)) {
                    size_t hn = (size_t)(entry & 0x7fffffff) + 2;
                    if (hn < len)
                        for (const Bind *bd = binds; bd->name; ++bd)
                            if (!strncmp((const char *)img + hn, bd->name, len - hn) && strlen(bd->name) < len - hn) {
                                target = bd->target;
                                break;
                            }
                }
            }
            w64(img, ft + s * 8, target);
            idx++;
        }
        o += 20;
    }
}

static int build_game_image(const char *exe_path, Msg *m)
{
    size_t n = 0;
    uint8_t *exe = read_all(exe_path, 64u << 20, &n);
    if (!exe) {
        problem(m, "Game/SkyrimSE.exe could not be read.");
        return -1;
    }
    char sha[65];
    sha256_hex(exe, n, sha);
    logf_("SkyrimSE.exe %zu bytes sha256 %s", n, sha);
    if (strcmp(sha, GOG_EXE_SHA)) {
        free(exe);
        problem(m, "Your SkyrimSE.exe is not the one this app was made for. It needs the GOG version 1.6.1179 "
                   "(%u bytes); yours is %zu bytes. The Steam version does not work.", GOG_EXE_BYTES, n);
        return -1;
    }
    Pe pe;
    if (parse_pe(exe, n, &pe)) {
        free(exe);
        problem(m, "Game/SkyrimSE.exe is damaged (not a 64-bit Windows program).");
        return -1;
    }
    size_t len = 0;
    for (unsigned i = 0; i < pe.nsec; ++i)
        if ((size_t)pe.sec[i].va + pe.sec[i].raw_size > len)
            len = (size_t)pe.sec[i].va + pe.sec[i].raw_size;
    uint8_t *img = len == IMAGE_BYTES ? calloc(1, len) : NULL;
    if (!img) {
        free(exe);
        problem(m, "Game-image.bin could not be made (size %zu).", len);
        return -1;
    }
    map_sections(exe, n, &pe, img, len);
    free(exe);
    bind_imports(img, len, pe.import_rva, NULL);
    if (pe.tls_rva && (size_t)pe.tls_rva + 24 <= len) {
        uint64_t r = u64(img, pe.tls_rva + 16) - pe.base;
        if (r + 4 <= len)
            memset(img + r, 0, 4);
    }
    sha256_hex(img, len, sha);
    int rc = -1;
    if (strcmp(sha, IMAGE_SHA))
        problem(m, "Game-image.bin came out wrong (checksum %.12s...). Please send se64-driver-log.txt.", sha);
    else if (write_atomic("Game-image.bin", img, len))
        problem(m, "Game-image.bin could not be written (%s). Is the phone full?", strerror(errno));
    else {
        logf_("Game-image.bin made (%zu bytes, checksum ok)", len);
        rc = 0;
    }
    free(img);
    return rc;
}

static int write_game_input(Msg *m)
{
    uint8_t b[48] = {0};
    w64(b, 16, 1);
    w64(b, 40, UINT64_C(0x6b8b3939b319ce7e));
    char sha[65];
    sha256_hex(b, sizeof b, sha);
    if (strcmp(sha, INPUT_SHA) || write_atomic("Game-input.bin", b, sizeof b)) {
        problem(m, "Game-input.bin could not be written.");
        return -1;
    }
    logf_("Game-input.bin written");
    return 0;
}

/* ------------------------------------------------------------ MS-CAB / LZX */
typedef struct { int maxsym; uint8_t len[656]; int32_t lookup[1 << 12]; } Huff;
typedef struct {
    const uint8_t **chunk; const uint32_t *clen; unsigned nchunks, ci; size_t cp;
    uint64_t bitbuf; int bits;
    uint8_t *window; uint32_t wsize, wmask, wpos;
    int npos, mainel;
    Huff mainT, lenT, preT, alT;
    uint32_t r0, r1, r2;
    int header_read, intel_started, uncomp_odd, block_type;
    int32_t intel_filesize; int64_t intel_curpos; int32_t block_remaining;
    int err;
} Lzx;

static int ebits[51], pbase[51];
static void lzx_tables(void)
{
    int base = 0;
    for (int i = 0; i < 51; ++i) {
        int eb = i < 4 ? 0 : (i >= 36 ? 17 : (i - 2) >> 1);
        ebits[i] = eb;
        pbase[i] = base;
        base += 1 << eb;
    }
}

static int next_byte(Lzx *z)
{
    while (z->ci == 0 || z->cp >= z->clen[z->ci - 1]) {
        if (z->ci >= z->nchunks)
            return 0;
        z->ci++;
        z->cp = 0;
    }
    return z->chunk[z->ci - 1][z->cp++];
}
static int raw_byte(Lzx *z)
{
    while (z->ci == 0 || z->cp >= z->clen[z->ci - 1]) {
        if (z->ci >= z->nchunks) {
            z->err = 1;
            return 0;
        }
        z->ci++;
        z->cp = 0;
    }
    return z->chunk[z->ci - 1][z->cp++];
}
static void ensure(Lzx *z, int n)
{
    while (z->bits < n) {
        int b0 = next_byte(z), b1 = next_byte(z);
        uint64_t word = (uint64_t)((b1 << 8) | b0) & 0xffff;
        z->bitbuf |= word << (48 - z->bits);
        z->bits += 16;
    }
}
static uint32_t peek(Lzx *z, int n) { ensure(z, n); return (uint32_t)(z->bitbuf >> (64 - n)); }
static void skip(Lzx *z, int n) { z->bitbuf <<= n; z->bits -= n; }
static uint32_t readb(Lzx *z, int n)
{
    if (!n)
        return 0;
    uint32_t v = peek(z, n);
    skip(z, n);
    return v;
}

static int huff_build(Huff *h)
{
    const int TB = 12, size = 1 << 12;
    for (int i = 0; i < size; ++i)
        h->lookup[i] = -1;
    int pos = 0;
    for (int bit = 1; bit <= TB; ++bit) {
        int mask = 1 << (TB - bit);
        for (int s = 0; s < h->maxsym; ++s)
            if (h->len[s] == bit) {
                int end = pos + mask;
                if (end > size)
                    return -1;
                for (int k = pos; k < end; ++k)
                    h->lookup[k] = bit << 16 | s;
                pos = end;
            }
    }
    if (pos != size) {
        pos <<= 16 - TB;
        for (int bit = TB + 1; bit <= 16; ++bit) {
            int mask = 1 << (16 - bit);
            for (int s = 0; s < h->maxsym; ++s)
                if (h->len[s] == bit) {
                    int idx = pos >> (16 - TB);
                    if (idx < size && h->lookup[idx] == -1)
                        h->lookup[idx] = 0;
                    pos += mask;
                }
        }
    }
    return 0;
}
static int huff_decode(Huff *h, Lzx *z)
{
    uint32_t code = peek(z, 16);
    int32_t e = h->lookup[code >> 4];
    if (e > 0) {
        skip(z, e >> 16);
        return e & 0xffff;
    }
    int pos = 0;
    for (int bit = 1; bit <= 16; ++bit) {
        int shifted = (int)(code >> (16 - bit));
        pos <<= 1;
        for (int s = 0; s < h->maxsym; ++s)
            if (h->len[s] == bit) {
                if (pos == shifted) {
                    skip(z, bit);
                    return s;
                }
                pos++;
            }
    }
    z->err = 1;
    return 0;
}

static int read_lengths(Lzx *z, uint8_t *t, int first, int last)
{
    for (int i = 0; i < 20; ++i)
        z->preT.len[i] = (uint8_t)readb(z, 4);
    if (huff_build(&z->preT))
        return -1;
    int i = first;
    while (i < last && !z->err) {
        int c = huff_decode(&z->preT, z);
        if (c == 17) {
            int y = (int)readb(z, 4) + 4;
            while (y-- > 0 && i < last) t[i++] = 0;
        } else if (c == 18) {
            int y = (int)readb(z, 5) + 20;
            while (y-- > 0 && i < last) t[i++] = 0;
        } else if (c == 19) {
            int y = (int)readb(z, 1) + 4;
            int nx = huff_decode(&z->preT, z);
            uint8_t s = (uint8_t)((t[i] - nx + 17) % 17);
            while (y-- > 0 && i < last) t[i++] = s;
        } else {
            t[i] = (uint8_t)((t[i] - c + 17) % 17);
            i++;
        }
    }
    return z->err ? -1 : 0;
}

static uint32_t raw_le32(Lzx *z)
{
    uint32_t a = (uint32_t)raw_byte(z), b = (uint32_t)raw_byte(z), c = (uint32_t)raw_byte(z), d = (uint32_t)raw_byte(z);
    return a | b << 8 | c << 16 | d << 24;
}

static int start_block(Lzx *z)
{
    if (z->uncomp_odd) {
        z->uncomp_odd = 0;
        raw_byte(z);
    }
    z->block_type = (int)readb(z, 3);
    uint32_t hi = readb(z, 16), lo = readb(z, 8);
    z->block_remaining = (int32_t)(hi << 8 | lo);
    if (z->block_type == 1 || z->block_type == 2) {
        if (z->block_type == 2) {
            for (int i = 0; i < 8; ++i)
                z->alT.len[i] = (uint8_t)readb(z, 3);
            if (huff_build(&z->alT))
                return -1;
        }
        if (read_lengths(z, z->mainT.len, 0, 256) || read_lengths(z, z->mainT.len, 256, z->mainel) || huff_build(&z->mainT))
            return -1;
        if (z->mainT.len[0xE8])
            z->intel_started = 1;
        if (read_lengths(z, z->lenT.len, 0, 249) || huff_build(&z->lenT))
            return -1;
    } else if (z->block_type == 3) {
        z->intel_started = 1;
        z->uncomp_odd = z->block_remaining & 1;
        int full = z->bits >> 4, rem = z->bits & 15;
        if (full > 0) {
            if (z->cp >= (size_t)full * 2)
                z->cp -= (size_t)full * 2;
            else
                return -1;
        }
        if (rem == 0) {
            raw_byte(z);
            raw_byte(z);
        }
        z->bitbuf = 0;
        z->bits = 0;
        z->r0 = raw_le32(z);
        z->r1 = raw_le32(z);
        z->r2 = raw_le32(z);
    } else
        return -1;
    return z->err ? -1 : 0;
}

/* Decodes frames until `need` bytes are out; returns the bytes or NULL. */
static uint8_t *lzx_decode(int wbits, const uint8_t **chunk, const uint32_t *clen, const uint32_t *ulen, unsigned n, size_t need)
{
    Lzx *z = calloc(1, sizeof *z);
    uint8_t *out = malloc(need ? need : 1), *frame = malloc(32768 + 512);
    if (!z || !out || !frame)
        goto fail;
    lzx_tables();
    z->chunk = chunk; z->clen = clen; z->nchunks = n;
    z->wsize = 1u << wbits; z->wmask = z->wsize - 1;
    z->window = calloc(1, z->wsize);
    if (!z->window)
        goto fail;
    z->npos = wbits == 21 ? 50 : wbits == 20 ? 42 : wbits * 2;
    z->mainel = 256 + (z->npos << 3);
    z->mainT.maxsym = z->mainel; z->lenT.maxsym = 249; z->preT.maxsym = 20; z->alT.maxsym = 8;
    z->r0 = z->r1 = z->r2 = 1;
    size_t outn = 0;
    for (unsigned fi = 0; fi < n && outn < need; ++fi) {
        int flen = (int)ulen[fi];
        if (flen > 32768)
            goto fail;
        if (!z->header_read) {
            z->header_read = 1;
            if (readb(z, 1)) {
                uint32_t hi = readb(z, 16), lo = readb(z, 16);
                z->intel_filesize = (int32_t)(hi << 16 | lo);
            }
        }
        int fp = 0;
        while (fp < flen) {
            if (z->block_remaining == 0 && start_block(z))
                goto fail;
            int todo = z->block_remaining < flen - fp ? z->block_remaining : flen - fp;
            if (z->block_type == 3) {
                for (int k = 0; k < todo; ++k) {
                    uint8_t b = (uint8_t)raw_byte(z);
                    z->window[z->wpos] = b;
                    frame[fp++] = b;
                    z->wpos = (z->wpos + 1) & z->wmask;
                }
                z->block_remaining -= todo;
                if (z->err)
                    goto fail;
                continue;
            }
            while (todo > 0) {
                int sym = huff_decode(&z->mainT, z);
                if (z->err)
                    goto fail;
                if (sym < 256) {
                    z->window[z->wpos] = (uint8_t)sym;
                    frame[fp++] = (uint8_t)sym;
                    z->wpos = (z->wpos + 1) & z->wmask;
                    z->block_remaining--;
                    todo--;
                    continue;
                }
                sym -= 256;
                int mlen = sym & 7;
                if (mlen == 7)
                    mlen += huff_decode(&z->lenT, z);
                mlen += 2;
                uint32_t moff = (uint32_t)(sym >> 3);
                if (moff > 2) {
                    if (moff >= 51)
                        goto fail;
                    int eb = ebits[moff];
                    moff = (uint32_t)pbase[moff] - 2;
                    if (z->block_type == 2 && eb >= 3) {
                        uint32_t v = readb(z, eb - 3) << 3;
                        moff += v + (uint32_t)huff_decode(&z->alT, z);
                    } else if (eb > 0)
                        moff += readb(z, eb);
                    z->r2 = z->r1; z->r1 = z->r0; z->r0 = moff;
                } else if (moff == 0)
                    moff = z->r0;
                else if (moff == 1) {
                    moff = z->r1; z->r1 = z->r0; z->r0 = moff;
                } else {
                    moff = z->r2; z->r2 = z->r0; z->r0 = moff;
                }
                uint32_t src = (z->wpos - moff) & z->wmask;
                for (int k = 0; k < mlen; ++k) {
                    uint8_t b = z->window[(src + (uint32_t)k) & z->wmask];
                    z->window[(z->wpos + (uint32_t)k) & z->wmask] = b;
                    if (fp + k < flen)
                        frame[fp + k] = b;
                }
                z->wpos = (z->wpos + (uint32_t)mlen) & z->wmask;
                fp += mlen;
                z->block_remaining -= mlen;
                todo -= mlen;
            }
        }
        if (flen == 32768 && z->bits > 0 && (z->bits & 15))
            skip(z, z->bits & 15);
        if (z->intel_started && z->intel_filesize > 0 && flen > 10 && z->intel_curpos < INT64_C(0xC0000000)) {
            int limit = flen - 10;
            int32_t cur = (int32_t)z->intel_curpos;
            for (int p = 0; p < limit;) {
                if (frame[p] != 0xE8) {
                    p++;
                    cur++;
                } else {
                    int32_t abs_off = (int32_t)u32(frame, (size_t)p + 1);
                    if (abs_off >= -cur && abs_off < z->intel_filesize) {
                        int32_t rel = abs_off >= 0 ? abs_off - cur : abs_off + z->intel_filesize;
                        for (int k = 0; k < 4; ++k)
                            frame[p + 1 + k] = (uint8_t)((uint32_t)rel >> (8 * k));
                    }
                    p += 5;
                    cur += 5;
                }
            }
        }
        z->intel_curpos += flen;
        size_t take = (size_t)flen < need - outn ? (size_t)flen : need - outn;
        memcpy(out + outn, frame, take);
        outn += take;
    }
    if (outn < need)
        goto fail;
    free(z->window);
    free(z);
    free(frame);
    return out;
fail:
    if (z)
        free(z->window);
    free(z);
    free(frame);
    free(out);
    return NULL;
}

/* The bytes of `want` (by base name, any case) in the cabinet, or NULL. */
static uint8_t *cab_extract(const uint8_t *raw, size_t n, const char *want, size_t *outlen)
{
    if (n < 36 || memcmp(raw, "MSCF", 4))
        return NULL;
    uint32_t coff_files = u32(raw, 16);
    unsigned nfolders = u16(raw, 26), nfiles = u16(raw, 28), flags = u16(raw, 30);
    size_t pos = 36;
    unsigned cb_folder = 0, cb_data = 0;
    if (flags & 4) {
        unsigned cb_header = u16(raw, pos);
        cb_folder = raw[pos + 2];
        cb_data = raw[pos + 3];
        pos += 4 + cb_header;
    }
    for (int k = 0; k < ((flags & 1) ? 2 : 0) + ((flags & 2) ? 2 : 0); ++k) {
        while (pos < n && raw[pos]) pos++;
        pos++;
    }
    if (nfolders == 0 || nfolders > 64 || pos + (size_t)nfolders * (8 + cb_folder) > n)
        return NULL;
    size_t folder_pos = pos;
    size_t fp = coff_files;
    for (unsigned i = 0; i < nfiles; ++i) {
        if (fp + 16 >= n)
            return NULL;
        uint32_t size = u32(raw, fp), uoff = u32(raw, fp + 4);
        unsigned ifolder = u16(raw, fp + 8);
        const char *name = (const char *)raw + fp + 16;
        size_t nl = strnlen(name, n - fp - 16);
        if (fp + 16 + nl >= n)
            return NULL;
        fp += 16 + nl + 1;
        const char *base = name;
        for (const char *c = name; *c; ++c)
            if (*c == '\\' || *c == '/')
                base = c + 1;
        if (strcasecmp(base, want) && strcasecmp(name, want))
            continue;
        if (ifolder >= nfolders)
            return NULL;
        size_t fo = folder_pos + (size_t)ifolder * (8 + cb_folder);
        uint32_t start = u32(raw, fo);
        unsigned ndata = u16(raw, fo + 4), type = u16(raw, fo + 6);
        size_t need = (size_t)uoff + size;
        const uint8_t **chunk = calloc(ndata + 1, sizeof *chunk);
        uint32_t *clen = calloc(ndata + 1, sizeof *clen), *ulen = calloc(ndata + 1, sizeof *ulen);
        uint8_t *data = NULL;
        if (chunk && clen && ulen) {
            size_t p = start;
            int ok = 1;
            for (unsigned d = 0; d < ndata && ok; ++d) {
                if (p + 8 + cb_data > n) { ok = 0; break; }
                clen[d] = u16(raw, p + 4);
                ulen[d] = u16(raw, p + 6);
                p += 8 + cb_data;
                if (p + clen[d] > n) { ok = 0; break; }
                chunk[d] = raw + p;
                p += clen[d];
            }
            if (ok && (type & 15) == 0) {
                data = malloc(need ? need : 1);
                size_t got = 0;
                for (unsigned d = 0; data && d < ndata && got < need; ++d) {
                    size_t t = clen[d] < need - got ? clen[d] : need - got;
                    memcpy(data + got, chunk[d], t);
                    got += t;
                }
                if (data && got < need) { free(data); data = NULL; }
            } else if (ok && (type & 15) == 3) {
                int wbits = (type >> 8) & 0x1f;
                if (wbits >= 15 && wbits <= 21)
                    data = lzx_decode(wbits, chunk, clen, ulen, ndata, need);
            }
        }
        free(chunk); free(clen); free(ulen);
        if (!data)
            return NULL;
        uint8_t *res = malloc(size ? size : 1);
        if (res)
            memcpy(res, data + uoff, size);
        free(data);
        *outlen = size;
        return res;
    }
    return NULL;
}

/* ------------------------------------------------------------ redist images */
typedef struct { const char *dll, *dll_sha, *cab, *out, *img_sha; uint32_t size; const Bind *binds; } Redist;
static const Redist redists[2] = {
    {"d3dx9_42.dll", "1d6f5aa25ac2f1e55d3fd89cd5b33edd4de3709bf0353c75ab8645cebc087fa5", "Aug2009_d3dx9_42_x64.cab",
     "redist-d3dx9_42.image", "3635ed8f9c19b901714809aa6260dabc318a44dc6d7de7bf0eeff35dee3ae800", 0x275000, shared_binds},
    {"X3DAudio1_7.dll", "9460709339701ad471a5cabe6365355f4d586dc4fcb86507c1331839dc555446", "Feb2010_X3DAudio_x64.cab",
     "redist-x3daudio1_7.image", "cbb661fa4460f5922cdbe34cf3faa5aae663e442c527a81b41cf4a0f54dec7d5", 0x9000, x3d_binds},
};

/* The pinned DLL: from the CAB in Game/__redist/DirectX, or loose beside the game. */
static uint8_t *find_redist_dll(const Redist *r, size_t *n)
{
    char redist[1100] = "", dx[1100] = "", p[1100];
    if (find_ci("Game", "__redist", redist, sizeof redist))
        find_ci(redist, "DirectX", dx, sizeof dx);
    const char *real[] = {dx, redist, "Game", ".", NULL};
    for (int i = 0; real[i]; ++i) {
        if (!real[i][0])
            continue;
        char sha[65];
        if (find_ci(real[i], r->cab, p, sizeof p)) {
            size_t cn = 0;
            uint8_t *cab = read_all(p, 64u << 20, &cn);
            uint8_t *dll = cab ? cab_extract(cab, cn, r->dll, n) : NULL;
            free(cab);
            if (dll) {
                sha256_hex(dll, *n, sha);
                if (!strcmp(sha, r->dll_sha)) {
                    logf_("%s from %s", r->dll, p);
                    return dll;
                }
                logf_("%s in %s has checksum %.12s..., not the expected one", r->dll, p, sha);
                free(dll);
            } else
                logf_("%s: no readable %s in it", p, r->dll);
        }
        if (find_ci(real[i], r->dll, p, sizeof p)) {
            uint8_t *dll = read_all(p, 64u << 20, n);
            if (dll) {
                sha256_hex(dll, *n, sha);
                if (!strcmp(sha, r->dll_sha)) {
                    logf_("%s from %s", r->dll, p);
                    return dll;
                }
                logf_("%s has checksum %.12s... (a 32-bit or other copy), not the expected one", p, sha);
                free(dll);
            }
        }
    }
    return NULL;
}

static int build_redist(const Redist *r, Msg *m)
{
    size_t n = 0;
    uint8_t *dll = find_redist_dll(r, &n);
    if (!dll) {
        problem(m, "%s is missing. It comes from %s in the __redist/DirectX folder of your game folder: copy __redist "
                   "into Game too.", r->dll, r->cab);
        return -1;
    }
    Pe pe;
    if (parse_pe(dll, n, &pe)) {
        free(dll);
        problem(m, "%s is damaged.", r->dll);
        return -1;
    }
    size_t len = pe.size_of_image > r->size ? pe.size_of_image : r->size;
    uint8_t *img = calloc(1, len);
    if (!img) {
        free(dll);
        return -1;
    }
    map_sections(dll, n, &pe, img, len);
    free(dll);
    bind_imports(img, len, pe.import_rva, r->binds);
    char sha[65];
    sha256_hex(img, len, sha);
    int rc = -1;
    if (strcmp(sha, r->img_sha))
        problem(m, "%s came out wrong (checksum %.12s...). Please send se64-driver-log.txt.", r->out, sha);
    else if (write_atomic(r->out, img, len))
        problem(m, "%s could not be written (%s).", r->out, strerror(errno));
    else {
        logf_("%s made (%zu bytes, checksum ok)", r->out, len);
        rc = 0;
    }
    free(img);
    return rc;
}

/* ------------------------------------------------------------ ini, ccc, Data */
static int build_source_ini(Msg *m)
{
    char p[1100];
    if (!find_ci("Game", "Skyrim_Default.ini", p, sizeof p)) {
        problem(m, "Skyrim_Default.ini is missing from the Game folder (it is in the top of your game folder).");
        return -1;
    }
    size_t n = 0;
    uint8_t *raw = read_all(p, 8192, &n);
    if (!raw) {
        problem(m, "Game/Skyrim_Default.ini could not be read.");
        return -1;
    }
    /* bare LF -> CRLF, as the Android launcher */
    uint8_t buf[8192 * 2];
    size_t k = 0;
    int has_crlf = memmem(raw, n, "\r\n", 2) != NULL, ascii = 1;
    for (size_t i = 0; i < n && k + 2 < sizeof buf; ++i) {
        if (raw[i] >= 0x80)
            ascii = 0;
        if (!has_crlf && raw[i] == '\n')
            buf[k++] = '\r';
        buf[k++] = raw[i];
    }
    free(raw);
    if (k == INI_BYTES - 1) { /* Steam's 1858 bytes: the launcher's 1-byte spacer before [Display] */
        static const char from[] = "\r\n\r\n[Display]\r\n";
        uint8_t *at = memmem(buf, k, from, sizeof from - 1);
        if (at) {
            memmove(at + 3, at + 2, k - (size_t)(at + 2 - buf));
            at[2] = ';';
            k++;
        }
    }
    if (!ascii || k != INI_BYTES || !memmem(buf, k, "sLanguage=", 10)) {
        problem(m, "Game/Skyrim_Default.ini is not the game's own file (%zu bytes, expected %d).", k, INI_BYTES);
        return -1;
    }
    if (write_atomic("source-file.bin", buf, k)) {
        problem(m, "source-file.bin could not be written.");
        return -1;
    }
    logf_("source-file.bin written from %s", p);
    return 0;
}

static void check_ccc(Msg *m)
{
    char p[1100];
    if (!canon_name("Game", "Skyrim.ccc", p, sizeof p)) {
        problem(m, "Skyrim.ccc is missing from the Game folder (it is in the top of your game folder).");
        return;
    }
    size_t n = 0;
    uint8_t *b = read_all(p, 1u << 20, &n);
    char sha[65] = "";
    if (b)
        sha256_hex(b, n, sha);
    free(b);
    if (n != CCC_BYTES || strcmp(sha, CCC_SHA))
        problem(m, "Game/Skyrim.ccc is not the GOG 1.6.1179 one (%zu bytes).", n);
}

static void check_data(Msg *m)
{
    static const char *const need[] = {"Skyrim.esm", "Update.esm", "Dawnguard.esm", "HearthFires.esm", "Dragonborn.esm",
                                       "Skyrim - Interface.bsa", "Skyrim - Misc.bsa", "Skyrim - Shaders.bsa", NULL};
    char data[1100], p[1100], missing[1024] = "";
    if (!canon_name("Game", "Data", data, sizeof data) || !is_dir(data)) {
        problem(m, "The Data folder is missing: Game must hold your game's Data folder (Skyrim.esm and the .bsa files).");
        return;
    }
    int nmiss = 0, nbsa = 0;
    for (int i = 0; need[i]; ++i)
        if (!find_ci(data, need[i], p, sizeof p) || file_size(p) <= 0) {
            snprintf(missing + strlen(missing), sizeof missing - strlen(missing), "%s%s", nmiss ? ", " : "", need[i]);
            nmiss++;
        }
    DIR *d = opendir(data);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l > 4 && !strcasecmp(e->d_name + l - 4, ".bsa"))
            nbsa++;
    }
    if (d)
        closedir(d);
    logf_("Data: %d .bsa files, %d of the checked files missing", nbsa, nmiss);
    if (nmiss)
        problem(m, "Game/Data is not complete. Missing: %s. Copy the whole Data folder again "
                   "(the files must be fully downloaded on the phone, not left in iCloud).", missing);
}

/* ------------------------------------------------------------ entry */
int se64_ios_game_setup(char *msg, size_t cap)
{
    Msg m = {msg, cap, 0, 0};
    if (cap)
        msg[0] = 0;
    locate_game(&m);
    char exe[1100];
    int have_game = is_dir("Game") && canon_name("Game", "SkyrimSE.exe", exe, sizeof exe);
    if (!have_game) {
        logf_("no SkyrimSE.exe found");
        say(&m, "Your Skyrim files are not here yet.\n\n");
        m.problems++;
    } else {
        if (file_size("Game-image.bin") != (long long)IMAGE_BYTES)
            build_game_image(exe, &m);
        if (file_size("Game-input.bin") != 48)
            write_game_input(&m);
        for (int i = 0; i < 2; ++i)
            if (file_size(redists[i].out) != (long long)redists[i].size)
                build_redist(&redists[i], &m);
        if (file_size("source-file.bin") != INI_BYTES)
            build_source_ini(&m);
        check_ccc(&m);
        check_data(&m);
    }
    static const char *const dirs[] = {"WritableData", "LocalAppData", "Documents", "captures", "logs", NULL};
    for (int i = 0; dirs[i]; ++i)
        mkdir(dirs[i], 0755);
    if (!m.problems) {
        logf_("ready");
        return 0;
    }
    say(&m, "\nWhat to do: on a computer, open your Skyrim Special Edition folder (GOG, version 1.6.1179) and copy "
            "it into Files > On My iPhone > SkyrimSE > Game, so that Game holds SkyrimSE.exe, Skyrim.ccc, "
            "Skyrim_Default.ini, the __redist folder and the Data folder. Then open the app again.\n\n"
            "Details are in se64-driver-log.txt in the same place.");
    logf_("not ready: %d problem(s)", m.problems);
    return 1;
}
