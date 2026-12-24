/* R21 se64-opus-loadfast1: opt-in LIVE Present cap while the original LoadingMenu is open.
 *
 * Run-dir switch file <run dir>/se64.loadcap (run dir from SE64_LIVECTL_FILE / _ALT, re-read every 5 s
 * from se64_jobwake_poll64): content = decimal fps 1..240 (e.g. "15"). Absent / unreadable / anything
 * else -> 0 = off = exactly the old Present path (one access per 5 s poll, no guest reads per Present).
 *
 * Loading detection (guest state, read-only, SkyrimSE.exe GOG SHA 9b0fc788..., static analysis
 * .work/agents/se64-opus-loadfast1/RESULT.md):
 *   UI singleton pointer      [0x1420f7e00]   (UI ctor 0x140fa4df0 stores rcx there @0x140fa4e11;
 *                                              the "Loading Menu" registration @0x1400b88a0 reuses it)
 *   UI menuStack (IMenu* arr) data @UI+0x110, u32 size @UI+0x120 (iterated by 0x140fa6eba..0x140fa6f11,
 *                                              which tests [menu+0x1c] menu flags per entry)
 *   LoadingMenu vtable        0x1418fb7f0     (LoadingMenu creator 0x1409385f0 writes it @0x140938666 and
 *                                              sets flags 0x20803 @0x1409386ee)
 *   loading <=> some menuStack entry's first qword == the LoadingMenu vtable.
 * The read is unlocked (the guest's own lock is not taken): a torn read can only mis-classify ONE
 * Present (cap or not), never change guest state; every pointer is validated by the caller's reader
 * (se_ptr on a peek CPU copy) and the size is bounded. Stays out of runtime.h (AOT identity). */
#ifndef SE64_LOADCAP64_H
#define SE64_LOADCAP64_H
#include <errno.h>
#include "ios_select64.h" /* Added (iOS): Linux-only calls, one name each */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { SE64_LOADCAP_FPS_MAX = 240, SE64_LOADCAP_STACK_MAX = 64 };
#define SE64_LOADCAP_UI_SLOT64      UINT64_C(0x1420f7e00)
#define SE64_LOADCAP_STACK_DATA64   UINT64_C(0x110)
#define SE64_LOADCAP_STACK_SIZE64   UINT64_C(0x120)
#define SE64_LOADCAP_LOADING_VTBL64 UINT64_C(0x1418fb7f0)

__attribute__((weak)) unsigned se64_loadcap_fps64;          /* 0 = off */
__attribute__((weak)) int se64_loadcap_state64 = -1;        /* last classification (log on change) */
__attribute__((weak)) uint64_t se64_loadcap_capped64, se64_loadcap_slept_ns64;

/* reader: copy n guest bytes at addr into out; 0 ok, nonzero = unmapped/invalid */
typedef int (*SeLoadcapRead64)(void *ctx, uint64_t addr, void *out, size_t n);

/* 1 = LoadingMenu on the UI menu stack, 0 = not (or anything unreadable) */
static inline int se64_loadcap_loading64(SeLoadcapRead64 rd, void *ctx) {
    uint64_t ui = 0, data = 0, menu = 0, vt = 0; uint32_t n = 0;
    if (rd(ctx, SE64_LOADCAP_UI_SLOT64, &ui, 8) || !ui) return 0;
    if (rd(ctx, ui + SE64_LOADCAP_STACK_SIZE64, &n, 4) || !n || n > SE64_LOADCAP_STACK_MAX) return 0;
    if (rd(ctx, ui + SE64_LOADCAP_STACK_DATA64, &data, 8) || !data) return 0;
    for (uint32_t i = 0; i < n; ++i) {
        if (rd(ctx, data + 8u * i, &menu, 8) || !menu) continue;
        if (rd(ctx, menu, &vt, 8)) continue;
        if (vt == SE64_LOADCAP_LOADING_VTBL64) return 1;
    }
    return 0;
}
static inline uint64_t se64_loadcap_now64(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
/* Called once per Present AFTER the native Present, with the caller already off the guest turn.
 * prev_end: the caller's own anchor (this Present's predecessor's return time, 0 = none).
 * Returns the new anchor. Sleeps until prev_end + 1 s / fps iff the cap is on and loading. */
static inline uint64_t se64_loadcap_present64(int loading, uint64_t prev_end) {
    unsigned fps = __atomic_load_n(&se64_loadcap_fps64, __ATOMIC_RELAXED);
    if (loading != __atomic_load_n(&se64_loadcap_state64, __ATOMIC_RELAXED)) {
        __atomic_store_n(&se64_loadcap_state64, loading, __ATOMIC_RELAXED);
        fprintf(stderr, "nt64 loadcap loading=%d fps=%u capped=%llu slept_ms=%llu\n", loading, fps,
                (unsigned long long)se64_loadcap_capped64, (unsigned long long)(se64_loadcap_slept_ns64 / 1000000u));
    }
    uint64_t now = se64_loadcap_now64();
    if (!fps || !loading || !prev_end) return now;
    uint64_t until = prev_end + 1000000000u / fps;
    if (until > now) {
        struct timespec w = {(time_t)(until / 1000000000u), (long)(until % 1000000000u)};
        while (SE64_OS_CLOCK_NANOSLEEP(CLOCK_MONOTONIC, TIMER_ABSTIME, &w, NULL) == EINTR) {}
        __atomic_fetch_add(&se64_loadcap_capped64, 1, __ATOMIC_RELAXED);
        __atomic_fetch_add(&se64_loadcap_slept_ns64, until - now, __ATOMIC_RELAXED);
        now = se64_loadcap_now64();
    }
    return now;
}
static inline unsigned se64_loadcap_parse64(const char *s) {
    while (s && (*s == ' ' || *s == '\t')) ++s;
    if (!s || *s < '0' || *s > '9') return 0;
    char *e; unsigned long v = strtoul(s, &e, 10);
    while (*e == ' ' || *e == '\t' || *e == '\r' || *e == '\n') ++e;
    if (*e || !v || v > SE64_LOADCAP_FPS_MAX) return 0;
    return (unsigned)v;
}
static void se64_loadcap_poll64(void) {
    static const char *const names[2] = {"SE64_LIVECTL_FILE", "SE64_LIVECTL_FILE_ALT"};
    char path[512], buf[32]; unsigned fps = 0;
    for (unsigned i = 0; i < 2; ++i) {
        const char *p = getenv(names[i]);
        size_t n = p ? strlen(p) : 0;
        if (n < 8 || n > 480 || strcmp(p + n - 8, "se64.ctl")) continue;
        memcpy(path, p, n - 8); memcpy(path + n - 8, "se64.loadcap", 13);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        size_t k = fread(buf, 1, sizeof buf - 1, f); fclose(f); buf[k] = 0;
        fps = se64_loadcap_parse64(buf); break;
    }
    if (__atomic_exchange_n(&se64_loadcap_fps64, fps, __ATOMIC_RELAXED) != fps)
        fprintf(stderr, "nt64 control loadcap fps=%u\n", fps);
}
#endif
