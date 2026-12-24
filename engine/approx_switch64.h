/* Only for the step 2 test's Linux oracle on an x86 computer: never part of
 * the phone, Android or Linux game builds.
 *
 * RSQRTSS/RSQRTPS/RCPSS/RCPPS give approximate results whose exact bits depend
 * on the CPU. The converted code uses AMD Zen 4's tables on purpose
 * (approx_zen4_table64.h, generated: it is not edited for this). The oracle
 * forces this header into every converted body and into step2.c
 * (-include approx_switch64.h -DSE64_APPROX_SWITCH, see build_oracle.sh). It
 * wraps the two table functions: every use is counted in se_approx_uses, and
 * while se_approx_host is 1 the result comes from this computer's own
 * RSQRTSS/RCPSS instead of the table, so the converted code can be compared
 * bit for bit with the PC code on any x86 CPU.
 *
 * The table header is included here first, with its two functions renamed;
 * its include guard then turns the bodies' own #include of it into nothing.
 * Angle brackets pick the copy found first on the -I path (the bundle's own,
 * the one the phone builds with). */
#ifndef SE64_APPROX_SWITCH64_H
#define SE64_APPROX_SWITCH64_H
#ifndef SE64_APPROX_SWITCH
#error "approx_switch64.h is for the step 2 oracle only (build with -DSE64_APPROX_SWITCH)"
#endif
#if !defined(__x86_64__) && !defined(__i386__)
#error "approx_switch64.h needs an x86 computer (RSQRTSS/RCPSS)"
#endif
#ifdef SE64_APPROX_ZEN4_TABLE64_H
#error "approx_zen4_table64.h was included before approx_switch64.h: force this header with -include"
#endif
#include <stdint.h>
#include <string.h>
#include <xmmintrin.h>
#define se_zen4_rcp se_zen4_rcp_table
#define se_zen4_rsqrt se_zen4_rsqrt_table
#include <approx_zen4_table64.h>
#undef se_zen4_rcp
#undef se_zen4_rsqrt
#ifndef SE64_APPROX_ZEN4_TABLE64_H
#error "approx_zen4_table64.h has a new include guard: update approx_switch64.h"
#endif
/* Weak, so each body object can carry them; step2.c's own definitions win
 * (the oracle is linked with -rdynamic, so the bodies' .so files use them). */
__attribute__((weak)) int se_approx_host = 0;
__attribute__((weak)) unsigned long se_approx_uses = 0;
static inline uint32_t se_approx_host_op(uint32_t x, int rsqrt)
{
    float f;
    memcpy(&f, &x, 4);
    __m128 v = _mm_set_ss(f);
    f = _mm_cvtss_f32(rsqrt ? _mm_rsqrt_ss(v) : _mm_rcp_ss(v));
    memcpy(&x, &f, 4);
    return x;
}
static inline uint32_t se_zen4_rcp(uint32_t x)
{
    ++se_approx_uses;
    return se_approx_host ? se_approx_host_op(x, 0) : se_zen4_rcp_table(x);
}
static inline uint32_t se_zen4_rsqrt(uint32_t x)
{
    ++se_approx_uses;
    return se_approx_host ? se_approx_host_op(x, 1) : se_zen4_rsqrt_table(x);
}
#endif
