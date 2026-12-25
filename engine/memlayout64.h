/* Startup self-check for the SE64 guest memory layout (fast backend identity mapping).
 *
 * Pure host-side helper: no SeCpu, no guest register/flag/memory effect. It validates a
 * live region list against a declared fixed layout (docs: MEMLAYOUT.md) and reserves the
 * declared VA ranges so no later host mapping (bionic linker64, ART, /vendor GPU driver)
 * can land on a guest address. Values transcribed from the creators listed in
 * memlayout-regions.tsv; run-log cross-check ../se64-fp64/native-local/asset-local-<id>/driver.log
 * (main_heap_arena_profile 0x800100000/0x40000000, main_stack_profile 0x2fff04000..0x300004000,
 * main_vm_profile 0x900000000/0x200000000, child TLS 0xc00?82000).
 */
#ifndef SE64_MEMLAYOUT64_H
#define SE64_MEMLAYOUT64_H
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>
#include <sys/mman.h>
#include "runtime.h"
#if defined(__APPLE__)
#include "ios_compat64.h" /* Added (iOS): se_compat_reserve_fixed */
#endif
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

/* arm64 39-bit user VA (kernel arch/arm64/include/asm/memory.h: TASK_SIZE_64 = 1<<VA_BITS,
 * VA_BITS=39). Guest VA must stay below this AND below the observed Android host mmap zone. */
#define SE_MEMLAYOUT64_CEILING UINT64_C(0x8000000000)
/* Observed host zone on real devices: 0x6e06af4000..0x76046d1000 (.work/devtest/IPLAY/
 * 20261008-1514-v167/08-hang-report.txt, 20261008-1841-v169b, ODIN odin176fast). */
#define SE_MEMLAYOUT64_HOST_FLOOR UINT64_C(0x6000000000)

enum {
    SE_ML_IMAGE=0, SE_ML_REDIST, SE_ML_STACK, SE_ML_TEB, SE_ML_TLS, SE_ML_CRT,
    SE_ML_HEAP_SEED, SE_ML_ARENA, SE_ML_VM, SE_ML_THREAD_SLOT, SE_ML_STACK32,
    SE_ML_DISPATCH, SE_ML_PROVIDER, SE_ML_MAP_WINDOW, SE_ML_TOKEN, SE_ML_KINDS
};
enum { SE_ML_CLS_MAPPED=0, SE_ML_CLS_DISPATCH=1, SE_ML_CLS_TOKEN=2 };
/* A MAPPED range accepts guest regions; DISPATCH/TOKEN ranges accept none (dispatch ids
 * and opaque handles are never host-mapped, so a wild guest pointer there must fault). */
enum { SE_ML_WR_RW=1, SE_ML_WR_RO=2, SE_ML_WR_ANY=3 };
enum { SE_ML_F_IDENTITY=1, SE_ML_F_RESERVE=2, SE_ML_F_EXACT=4 };
/* Check policy bits: the 39-bit ceiling always applies; HOST_ZONE additionally rejects
 * guest VA inside the observed Android host mmap zone (fast backend). The as-run legacy
 * layout satisfies only the ceiling - that hazard is what the fast layout fixes. */
enum { SE_ML_POLICY_CEILING=1, SE_ML_POLICY_HOST_ZONE=2 };
/* Diagnostic reasons; 0 means "ok". */
enum {
    SE_ML_R_ZERO=1, SE_ML_R_ALIGN, SE_ML_R_CEILING, SE_ML_R_HOST_FLOOR, SE_ML_R_UNDECLARED,
    SE_ML_R_STRADDLE, SE_ML_R_CLASS, SE_ML_R_WRITABLE, SE_ML_R_IDENTITY, SE_ML_R_OVERLAP,
    SE_ML_R_LAYOUT_BAD
};
typedef struct SeMemLayoutRange64 {
    uint64_t base, size;
    uint16_t kind; uint8_t cls, policy, flags; const char *name;
} SeMemLayoutRange64;

/* As-run (checked HOST backend) layout. Class/policy/flags describe the region kind:
 * MAPPED kinds accept guest regions inside their range, TOKEN/DISPATCH kinds accept none. */
static const SeMemLayoutRange64 se_memlayout64_legacy[] = {
    {UINT64_C(0x140000000), UINT64_C(0x3760000), SE_ML_IMAGE,    SE_ML_CLS_MAPPED, SE_ML_WR_ANY, 0, "skyrimse_image"},
    {UINT64_C(0x180000000), UINT64_C(0x275000),  SE_ML_REDIST,   SE_ML_CLS_MAPPED, SE_ML_WR_RO,  0, "redist_d3dx9_42"},
    {UINT64_C(0x400000),    UINT64_C(0x9000),    SE_ML_REDIST,   SE_ML_CLS_MAPPED, SE_ML_WR_RO,  0, "redist_x3daudio1_7"},
    {UINT64_C(0x2fff04000), UINT64_C(0x100000),  SE_ML_STACK,    SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "main_stack"},
    {UINT64_C(0x400000000), UINT64_C(0x1000),    SE_ML_TEB,      SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "main_teb"},
    {UINT64_C(0x500000000), UINT64_C(0x21000),   SE_ML_CRT,      SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "crt_cells"},
    {UINT64_C(0x600000000), UINT64_C(0x2000),    SE_ML_TLS,      SE_ML_CLS_MAPPED, SE_ML_WR_RO,  0, "main_tls_data"},
    {UINT64_C(0x800000000), UINT64_C(0x1000),    SE_ML_HEAP_SEED,SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "process_heap_seed"},
    {UINT64_C(0x800100000), UINT64_C(0xC0000000),SE_ML_ARENA,    SE_ML_CLS_MAPPED, SE_ML_WR_RW,  SE_ML_F_EXACT, "heap_arena"},
    {UINT64_C(0x900000000), UINT64_C(0x200000000),SE_ML_VM,      SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "guest_vm"},
    {UINT64_C(0xc00000000), UINT64_C(0x10000000), SE_ML_THREAD_SLOT,SE_ML_CLS_MAPPED,SE_ML_WR_RW, 0, "guest_thread_slots"},
    {UINT64_C(0xe00000000), UINT64_C(0x4000000), SE_ML_STACK32,  SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "thread_stack32_vm"},
    {UINT64_C(0x7d10000000),UINT64_C(0x10000),   SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "dxgi_memory"},
    {UINT64_C(0x7d20000000),UINT64_C(0x86d0000), SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "d3d11_memory"},
    {UINT64_C(0x5000000000),UINT64_C(0x100000000), SE_ML_MAP_WINDOW,SE_ML_CLS_MAPPED,SE_ML_WR_RW,  0, "d3d11_map_windows"},
    {UINT64_C(0x7d40000000),UINT64_C(0x10000),   SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "input_memory"},
    {UINT64_C(0x7d60000000),UINT64_C(0x10000),   SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "audio_proxy_memory"},
    {UINT64_C(0x7d70000000),UINT64_C(0x1000),    SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "bink_handle"},
    {UINT64_C(0x7e30000000),UINT64_C(0x1000),    SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RO,  0, "kernel_misc_page"},
    {UINT64_C(0x7e40000000),UINT64_C(0x1000),    SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "ws2_scratch"},
    {UINT64_C(0x7e60000000),UINT64_C(0x9000),    SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "tm_cells"},
    {UINT64_C(0x7e80000000),UINT64_C(0x4000),    SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "errno_cells"},
    {UINT64_C(0x7f40000000),UINT64_C(0x1000),    SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "msvcp140_data"},
    {UINT64_C(0x7001001000),UINT64_C(0x1000),  SE_ML_CRT,      SE_ML_CLS_MAPPED, SE_ML_WR_RW,  0, "msvcp140_idcell_island"},
    {UINT64_C(0x7001100000),UINT64_C(0x1000),  SE_ML_CRT,      SE_ML_CLS_MAPPED, SE_ML_WR_RO,  0, "galaxy_error_page"},
    /* Never-mapped ranges: dispatch ids and opaque tokens. */
    {UINT64_C(0x7000000000),UINT64_C(0x100000), SE_ML_DISPATCH, SE_ML_CLS_DISPATCH,0,          0, "dispatch_low"},
    {UINT64_C(0x7001000000),UINT64_C(0x1000),  SE_ML_DISPATCH, SE_ML_CLS_DISPATCH,0,          0, "import_thunks_low"},
    {UINT64_C(0x7001002000),UINT64_C(0xe000),  SE_ML_DISPATCH, SE_ML_CLS_DISPATCH,0,          0, "import_thunks_high"},
    {UINT64_C(0x7001101000),UINT64_C(0x11ff000),SE_ML_DISPATCH,SE_ML_CLS_DISPATCH,0,          0, "dispatch_space"},
    {UINT64_C(0x7f41000000),UINT64_C(0x1000),  SE_ML_DISPATCH, SE_ML_CLS_DISPATCH,0,          0, "msvcp140_vthunks"},
    {UINT64_C(0x7100000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,          0, "tokens_win_module"},
    {UINT64_C(0x7300000000),UINT64_C(0x4000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,          0, "tokens_events"},
    {UINT64_C(0x7400000000),UINT64_C(0x4000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,          0, "tokens_semaphores"},
    {UINT64_C(0x7500000000),UINT64_C(0x4000000), SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,          0, "tokens_threads"},
    {UINT64_C(0x7700000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,          0, "tokens_com"},
    {UINT64_C(0x7800000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,          0, "tokens_winheap"},
    {UINT64_C(0x7900000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,          0, "tokens_files"},
    {UINT64_C(0x7a00000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,          0, "tokens_find_ws2"},
    {UINT64_C(0x7b00000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,          0, "tokens_streams_ws2_events"},
    {UINT64_C(0x7c00000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,          0, "tokens_stdio"},
    {UINT64_C(0x7d00000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,          0, "tokens_windows_hooks"},
    {UINT64_C(0x7d50000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,          0, "tokens_hid_sets"},
    {UINT64_C(0x7e10000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,          0, "tokens_mutexes"},
    {UINT64_C(0x7e50000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,          0, "tokens_audio_backend"},
    {UINT64_C(0x7f00000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,          0, "tokens_winhttp"},
};
enum { SE_MEMLAYOUT64_LEGACY = sizeof se_memlayout64_legacy / sizeof se_memlayout64_legacy[0] };

/* Proposed fast-backend layout: identical low half (PE ImageBase 0x140000000 and the redist
 * bases are baked into the original code), dispatch and provider/token bands relocated below
 * the observed Android host mmap zone (MEMLAYOUT.md §3). All mapped kinds identity-mapped
 * and reserved up front. */
static const SeMemLayoutRange64 se_memlayout64_fast[] = {
    {UINT64_C(0x140000000), UINT64_C(0x3760000), SE_ML_IMAGE,    SE_ML_CLS_MAPPED, SE_ML_WR_ANY,  SE_ML_F_RESERVE, "skyrimse_image"},
    {UINT64_C(0x180000000), UINT64_C(0x275000),  SE_ML_REDIST,   SE_ML_CLS_MAPPED, SE_ML_WR_RO,   SE_ML_F_RESERVE, "redist_d3dx9_42"},
    {UINT64_C(0x400000),    UINT64_C(0x9000),    SE_ML_REDIST,   SE_ML_CLS_MAPPED, SE_ML_WR_RO,   SE_ML_F_RESERVE, "redist_x3daudio1_7"},
    {UINT64_C(0x2fff00000), UINT64_C(0x1010000), SE_ML_STACK,    SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE, "main_stack"},
    {UINT64_C(0x400000000), UINT64_C(0x1000),    SE_ML_TEB,      SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE, "main_teb"},
    {UINT64_C(0x500000000), UINT64_C(0x21000),   SE_ML_CRT,      SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE, "crt_cells"},
    {UINT64_C(0x600000000), UINT64_C(0x2000),    SE_ML_TLS,      SE_ML_CLS_MAPPED, SE_ML_WR_RO,   SE_ML_F_RESERVE, "main_tls_data"},
    {UINT64_C(0x800000000), UINT64_C(0x1000),    SE_ML_HEAP_SEED,SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE, "process_heap_seed"},
    {UINT64_C(0x800100000), UINT64_C(0xC0000000),SE_ML_ARENA,    SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE|SE_ML_F_IDENTITY|SE_ML_F_EXACT, "heap_arena"},
    {UINT64_C(0x900000000), UINT64_C(0x200000000),SE_ML_VM,      SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE, "guest_vm"},
    {UINT64_C(0xc00000000), UINT64_C(0x10000000), SE_ML_THREAD_SLOT,SE_ML_CLS_MAPPED,SE_ML_WR_RW,  SE_ML_F_RESERVE, "guest_thread_slots"},
    {UINT64_C(0xe00000000), UINT64_C(0x4000000), SE_ML_STACK32,  SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE, "thread_stack32_vm"},
    {UINT64_C(0x2000000000),UINT64_C(0x100000), SE_ML_DISPATCH, SE_ML_CLS_DISPATCH,0,           SE_ML_F_RESERVE, "dispatch_low"},
    {UINT64_C(0x2001000000),UINT64_C(0x1000),  SE_ML_DISPATCH, SE_ML_CLS_DISPATCH,0,           SE_ML_F_RESERVE, "import_thunks_low"},
    {UINT64_C(0x2001001000),UINT64_C(0x1000),  SE_ML_CRT,      SE_ML_CLS_MAPPED, SE_ML_WR_RW,  SE_ML_F_RESERVE|SE_ML_F_IDENTITY, "msvcp140_idcell_island"},
    {UINT64_C(0x2001002000),UINT64_C(0xe000),  SE_ML_DISPATCH, SE_ML_CLS_DISPATCH,0,           SE_ML_F_RESERVE, "import_thunks_high"},
    {UINT64_C(0x2001100000),UINT64_C(0x1000),  SE_ML_CRT,      SE_ML_CLS_MAPPED, SE_ML_WR_RO,  SE_ML_F_RESERVE|SE_ML_F_IDENTITY, "galaxy_error_page"},
    {UINT64_C(0x2001101000),UINT64_C(0x11ff000),SE_ML_DISPATCH,SE_ML_CLS_DISPATCH,0,           SE_ML_F_RESERVE, "dispatch_space"},
    {UINT64_C(0x2041000000),UINT64_C(0x1000),  SE_ML_DISPATCH, SE_ML_CLS_DISPATCH,0,           SE_ML_F_RESERVE, "msvcp140_vthunks"},
    {UINT64_C(0x3010000000),UINT64_C(0x10000),   SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE|SE_ML_F_IDENTITY, "dxgi_memory"},
    {UINT64_C(0x3020000000),UINT64_C(0x86d0000), SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE|SE_ML_F_IDENTITY, "d3d11_memory"},
    {UINT64_C(0x3200000000),UINT64_C(0x100000000), SE_ML_MAP_WINDOW,SE_ML_CLS_MAPPED,SE_ML_WR_RW,   SE_ML_F_RESERVE, "d3d11_map_windows"},
    {UINT64_C(0x3040000000),UINT64_C(0x10000),   SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE|SE_ML_F_IDENTITY, "input_memory"},
    {UINT64_C(0x3050000000),UINT64_C(0x10000),   SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE|SE_ML_F_IDENTITY, "audio_proxy_memory"},
    {UINT64_C(0x3060000000),UINT64_C(0x1000),    SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE|SE_ML_F_IDENTITY, "bink_handle"},
    {UINT64_C(0x3080000000),UINT64_C(0x1000),    SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RO,   SE_ML_F_RESERVE|SE_ML_F_IDENTITY, "kernel_misc_page"},
    {UINT64_C(0x3090000000),UINT64_C(0x1000),    SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE|SE_ML_F_IDENTITY, "ws2_scratch"},
    {UINT64_C(0x30a0000000),UINT64_C(0x9000),    SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE|SE_ML_F_IDENTITY, "tm_cells"},
    {UINT64_C(0x30b0000000),UINT64_C(0x4000),    SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE|SE_ML_F_IDENTITY, "errno_cells"},
    {UINT64_C(0x30c0000000),UINT64_C(0x1000),    SE_ML_PROVIDER, SE_ML_CLS_MAPPED, SE_ML_WR_RW,   SE_ML_F_RESERVE|SE_ML_F_IDENTITY, "msvcp140_data"},
    {UINT64_C(0x3110000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,           0, "tokens_hid_sets"},
    {UINT64_C(0x3120000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,           0, "tokens_audio_backend"},
    {UINT64_C(0x3000000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,           0, "tokens_windows_hooks"},
    {UINT64_C(0x3100000000),UINT64_C(0x1000),    SE_ML_TOKEN,    SE_ML_CLS_TOKEN,   0,           0, "tokens_winhttp"},
};
enum { SE_MEMLAYOUT64_FAST = sizeof se_memlayout64_fast / sizeof se_memlayout64_fast[0] };

/* Layout table self-consistency: page-aligned disjoint ranges, non-zero, below max_end
 * (pass SE_MEMLAYOUT64_HOST_FLOOR for a fast-backend table, SE_MEMLAYOUT64_CEILING for the
 * as-run legacy table), valid class/policy/kind. Returns SE_OK or SE_TARGET. */
static inline int se_memlayout_table64(const SeMemLayoutRange64 *layout, unsigned count,
                                       uint64_t max_end, int *reason) {
    for (unsigned i = 0; i < count; ++i) {
        const SeMemLayoutRange64 *r = &layout[i];
        if (!r->size || (r->base & 0xfff) || (r->size & 0xfff) || r->base > UINT64_MAX - r->size ||
            r->cls > SE_ML_CLS_TOKEN ||
            (r->cls == SE_ML_CLS_MAPPED && !(r->policy & SE_ML_WR_ANY)) || r->kind >= SE_ML_KINDS) {
            if (reason) *reason = SE_ML_R_LAYOUT_BAD; return SE_TARGET;
        }
        if (r->base + r->size > max_end) { /* max_end: 39-bit ceiling or the stricter host floor */
            if (reason) *reason = SE_ML_R_HOST_FLOOR; return SE_TARGET;
        }
        for (unsigned j = 0; j < i; ++j)
            if (r->base < layout[j].base + layout[j].size && layout[j].base < r->base + r->size) {
                if (reason) *reason = SE_ML_R_OVERLAP; return SE_TARGET;
            }
    }
    return SE_OK;
}

/* Validate a live region list against the layout. Returns SE_OK, or SE_MEMORY for a guest
 * address that no declared range covers / overlaps another region, or SE_TARGET for a region
 * that violates the declared profile (mapped data inside a token/dispatch range, wrong
 * writable policy, non-identity pointer). *bad_index (when non-NULL) is the failing region,
 * *reason one of the SE_ML_R_* codes. The region list is never modified. */
static inline int se_memlayout_check64(const SeRegion *regions, size_t count,
                                       const SeMemLayoutRange64 *layout, unsigned layout_count,
                                       unsigned policy, unsigned *bad_index, int *reason) {
    for (size_t i = 0; i < count; ++i) {
        const SeRegion *r = &regions[i];
        if (!r->size) { if (bad_index) *bad_index = (unsigned)i; if (reason) *reason = SE_ML_R_ZERO; return SE_MEMORY; }
        if ((r->base & 15) || (r->size & 7)) { if (bad_index) *bad_index = (unsigned)i; if (reason) *reason = SE_ML_R_ALIGN; return SE_MEMORY; }
        unsigned found = layout_count;
        for (unsigned j = 0; j < layout_count; ++j)
            if (r->base >= layout[j].base && r->base < layout[j].base + layout[j].size) {
                if (found != layout_count) { if (bad_index) *bad_index = (unsigned)i; if (reason) *reason = SE_ML_R_OVERLAP; return SE_MEMORY; }
                found = j;
            }
        if (r->base > UINT64_MAX - r->size) { if (bad_index) *bad_index = (unsigned)i; if (reason) *reason = SE_ML_R_CEILING; return SE_MEMORY; }
        if ((policy & SE_ML_POLICY_CEILING) && r->base + r->size > SE_MEMLAYOUT64_CEILING) {
            if (bad_index) *bad_index = (unsigned)i; if (reason) *reason = SE_ML_R_CEILING; return SE_MEMORY;
        }
        if ((policy & SE_ML_POLICY_HOST_ZONE) && r->base + r->size > SE_MEMLAYOUT64_HOST_FLOOR) {
            if (bad_index) *bad_index = (unsigned)i; if (reason) *reason = SE_ML_R_HOST_FLOOR; return SE_TARGET;
        }
        if (found == layout_count) { if (bad_index) *bad_index = (unsigned)i; if (reason) *reason = SE_ML_R_UNDECLARED; return SE_MEMORY; }
        const SeMemLayoutRange64 *slot = &layout[found];
        if (r->base + r->size > slot->base + slot->size) { if (bad_index) *bad_index = (unsigned)i; if (reason) *reason = SE_ML_R_STRADDLE; return SE_MEMORY; }
        if (slot->cls != SE_ML_CLS_MAPPED) { if (bad_index) *bad_index = (unsigned)i; if (reason) *reason = SE_ML_R_CLASS; return SE_TARGET; }
        if (!(slot->policy & (r->writable ? SE_ML_WR_RW : SE_ML_WR_RO))) { if (bad_index) *bad_index = (unsigned)i; if (reason) *reason = SE_ML_R_WRITABLE; return SE_TARGET; }
        if ((slot->flags & SE_ML_F_EXACT) && (r->base != slot->base || r->size != slot->size)) {
            if (bad_index) *bad_index = (unsigned)i; if (reason) *reason = SE_ML_R_STRADDLE; return SE_MEMORY;
        }
        if ((slot->flags & SE_ML_F_IDENTITY) && (uintptr_t)r->data != (uintptr_t)r->base) {
            if (bad_index) *bad_index = (unsigned)i; if (reason) *reason = SE_ML_R_IDENTITY; return SE_TARGET;
        }
        for (size_t j = 0; j < i; ++j)
            if (r->base < regions[j].base + regions[j].size && regions[j].base < r->base + r->size) {
                if (bad_index) *bad_index = (unsigned)i; if (reason) *reason = SE_ML_R_OVERLAP; return SE_MEMORY;
            }
    }
    return SE_OK;
}

/* Reserve every SE_ML_F_RESERVE range as PROT_NONE|MAP_NORESERVE so no later host mapping can
 * land on a guest address, proving at startup that the host does not already use it. Kernels
 * before 4.17 lack MAP_FIXED_NOREPLACE: fall back to a /proc/self/maps scan + MAP_FIXED.
 * Returns SE_OK or SE_MEMORY; *reserved counts the mappings made. Call before any guest region
 * is created; undo with se_memlayout_release64(). */
static inline int se_memlayout_reserve64(const SeMemLayoutRange64 *layout, unsigned count,
                                         unsigned *reserved, uint64_t *conflict) {
    unsigned done = 0;
    if (reserved) *reserved = 0;
    if (conflict) *conflict = 0;
    for (unsigned i = 0; i < count; ++i) {
        const SeMemLayoutRange64 *r = &layout[i];
        if (!(r->flags & SE_ML_F_RESERVE)) continue;
#if defined(__APPLE__)
        /* Added (iOS): Darwin rejects the Linux MAP_FIXED_NOREPLACE value with EINVAL and has no
         * /proc/self/maps, so the fallback below would map MAP_FIXED over whatever is there.
         * Reserve without replacing (vm_allocate VM_FLAGS_FIXED); any overlap is a conflict. */
        int rc = se_compat_reserve_fixed(r->base, r->size);
        if (rc) { if (conflict) *conflict = r->base; errno = rc; return SE_MEMORY; }
        void *p = (void *)(uintptr_t)r->base;
#else
        void *p = mmap((void *)(uintptr_t)r->base, (size_t)r->size, PROT_NONE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
        if (p == MAP_FAILED && errno == EINVAL) { /* pre-4.17 kernel: verify then replace */
            FILE *maps = fopen("/proc/self/maps", "r");
            int busy = 0;
            if (maps) {
                char line[256];
                while (fgets(line, sizeof line, maps)) {
                    uint64_t lo = strtoull(line, NULL, 16), hi;
                    const char *dash = strchr(line, '-');
                    if (!dash) continue;
                    hi = strtoull(dash + 1, NULL, 16);
                    if (lo < r->base + r->size && r->base < hi) { busy = 1; break; }
                }
                fclose(maps);
            }
            if (busy) { if (conflict) *conflict = r->base; return SE_MEMORY; }
            p = mmap((void *)(uintptr_t)r->base, (size_t)r->size, PROT_NONE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0);
        }
#endif
        if (p == MAP_FAILED) { if (conflict) *conflict = r->base; return SE_MEMORY; }
        ++done;
        if (reserved) *reserved = done;
    }
    return SE_OK;
}

/* Undo se_memlayout_reserve64(): release exactly the ranges the last successful call mapped.
 * A failed reservation leaves the already-reserved ranges mapped; this releases them, so the
 * caller must call it on both the success and the failure path before exit. */
static inline void se_memlayout_release64(const SeMemLayoutRange64 *layout, unsigned count,
                                          unsigned reserved) {
    unsigned done = 0;
    for (unsigned i = 0; i < count && done < reserved; ++i)
        if (layout[i].flags & SE_ML_F_RESERVE) { munmap((void *)(uintptr_t)layout[i].base, (size_t)layout[i].size); ++done; }
}
#endif
