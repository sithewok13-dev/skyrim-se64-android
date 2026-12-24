/* A quick check of engine/approx_switch64.h, run by build_oracle.sh APPROX=1:
 * with the switch on, se_zen4_rcp/se_zen4_rsqrt must give this CPU's own
 * RCPSS/RSQRTSS bits; off, the Zen 4 table's bits; every call counted. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <xmmintrin.h>
#include "approx_zen4_table64.h"   /* already included by the switch: nothing again */

static uint32_t native(uint32_t x, int rsqrt)
{
    float f; memcpy(&f, &x, 4);
    __m128 v = _mm_set_ss(f);
    f = _mm_cvtss_f32(rsqrt ? _mm_rsqrt_ss(v) : _mm_rcp_ss(v));
    memcpy(&x, &f, 4); return x;
}

int main(void)
{
    unsigned bad = 0, n = 0, other = 0;
    uint32_t x = 0x12345678u;
    for (int i = 0; i < 200000; i++) {
        x = x * 1664525u + 1013904223u;          /* any bits: signs, zeros, NaNs, huge, tiny */
        uint32_t in = (i < 8) ? (uint32_t[]){0, 0x80000000u, 0x3f800000u, 0x7f800000u,
                                              0xff800000u, 0x7fc00000u, 0x00000001u, 0x7f7fffffu}[i] : x;
        for (int r = 0; r < 2; r++) {
            unsigned long before = se_approx_uses;
            se_approx_host = 1;
            uint32_t h = r ? se_zen4_rsqrt(in) : se_zen4_rcp(in);
            se_approx_host = 0;
            uint32_t t = r ? se_zen4_rsqrt(in) : se_zen4_rcp(in);
            uint32_t tt = r ? se_zen4_rsqrt_table(in) : se_zen4_rcp_table(in);
            if (h != native(in, r) || t != tt || se_approx_uses != before + 2) bad++;
            if (h != t) other++;
            n++;
        }
    }
    printf("rsqrt/rcp switch check: %u calls, %u wrong, %u where this CPU's bits differ from the Zen 4 tables\n", n, bad, other);
    return bad != 0;
}
