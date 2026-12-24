"""Pure driver transformer for the opt-in direct bundle transfer (C7, never writes files).

Build option `SE64_DIRECT_CALLS=1` (see prepare_pool_probe.py). Companion of
`aot_bundle64.py --direct-calls`, which rewrites indirect CALL/JMP sites of the bundle
bodies into `se_call_site()`/`se_tail_site()` (direct_calls64.h).

Two things are emitted, both at file scope at the very end of the generated driver:

* the two exported weak symbols the bundle DSO binds to
  (`se64_direct_last64`, the per-invocation publish record, and
  `se64_direct_gate64`, the per-transfer route gate), and
* the gate body itself, which re-evaluates exactly the dispatch decisions that
  surround the bundle route. It is the ONLY authority for whether a cached site may
  call the body directly, so a profile that arms a diagnostic later (stop dump, perf
  sampling, script-handler observer, an attached shadow/trace platform) or that owns
  the target through the post-prefix swap turns every cached site back into the
  unchanged dispatch path on the very next transfer.

Unset/unrelated drivers are byte-identical: the module returns the input text
unchanged and reports no metadata.
"""
import os

INCLUDE = '#include "guest_threads.h"'

MARKER = '/* SE64_DIRECT_CALLS64 */\n'

DEFINITIONS = r'''/* SE64_DIRECT_CALLS64 (build option, direct_calls_driver64.py; bundle side
 * aot_bundle64.py --direct-calls / direct_calls64.h). Emitted at file scope so
 * every dispatch helper above is already declared. Unset = this text does not
 * exist and the driver is byte-identical. */
__attribute__((weak, visibility("default"))) SeDirectLast64 se64_direct_last64;
/* The hoisted gate's published word (R21 input78b): see direct_calls64.h.
 * The bundle's per-hit fast path reads ONLY this record (plus its own site
 * and the per-CPU shadow platform check); the exported gate below stays the
 * independent authority that re-derives the same decision from live state. */
__attribute__((weak, visibility("default"))) SeDirectLane64 se64_direct_lane64;
/* Process-wide bind/refusal tally of the exported gate (R21 input78s/78b):
 * one line every 15 s from the reporter thread below, unconditionally. */
__attribute__((weak, visibility("default"))) SeDirectReport64 se64_direct_report64;
/* Every gate hit and every refusal of the exported gate passes through the
 * accounting wrapper; the bundle fast path accounts its own hits through the
 * published perf slots, so this counter covers the gate route only. */
static __thread uint64_t se64_direct_hits64, se64_direct_refused64;
__attribute__((weak, visibility("default"))) int se64_direct_account64(int allowed) {
 if (allowed) {
  if ((++se64_direct_hits64 & UINT64_C(0x3ffff)) == 0)
   fprintf(stderr, "se64_direct_sites thread=%ld hits=%llu refused=%llu\n",
           (long)SE64_OS_GETTID(), (unsigned long long)se64_direct_hits64,
           (unsigned long long)se64_direct_refused64);
 } else ++se64_direct_refused64;
 return allowed;
}
/* Target-independent part of child_script_handler_observe64(): the observer
 * is armed by a fixed environment, so the word refuses every site while the
 * diagnostic runs instead of refusing only the six script points. */
static int se64_direct_script_diag64(void) {
 static int enabled = -1;
 int v = __atomic_load_n(&enabled, __ATOMIC_ACQUIRE);
 if (v < 0) {
  const char *e = getenv("SE64_SCRIPT_INPUT_DIAG");
  v = e && !strcmp(e, "1");
  __atomic_store_n(&enabled, v, __ATOMIC_RELEASE);
 }
 return v;
}
/* The bundle's exact accounting slots: Se64PerfCounters keeps dispatch,
 * body_calls and direct_hits as its first three members (asserted in
 * perfstats64.h), so one pointer covers the triple the sampler reports. */
static uint64_t *se64_direct_perf_slots64(void) { return (uint64_t*)&se64_perf_counters; }

/* Recompute the lane word from LIVE state (never from the previous word) and
 * publish it under the record's seqlock, bumping the generation. Every input
 * the word snapshots is read here, so a lazily initialised facility (stop-dump
 * env, script-handler env, perf counters, post-prefix swap, parallel routes)
 * is resolved at publish time and cannot hide behind a stale word. */
static void se64_direct_lane_publish_live64(void) {
 uint32_t flags = 0;
 if (child_dispatch_armed && child_after_strict_prefix) flags |= SE64_DIRECT_F_PREFIX64;
 if (child_stop_enabled_now64()) flags |= SE64_DIRECT_F_STOPD64;
 if (se64_direct_script_diag64()) flags |= SE64_DIRECT_F_SCRIPT64;
 if (se64_perf_timing_on64()) flags |= SE64_DIRECT_F_TIMING64;
 if (se64_perf_on64()) flags |= SE64_DIRECT_F_PERF64;
#ifdef SE64_POSTPREFIX_SWAP64_H
 if (se_postswap_mode64() &&
     atomic_load_explicit(&se_postswap_state64.state, memory_order_acquire) == 2)
  flags |= SE64_DIRECT_F_SWAP64;
#endif
 if (se_execution_parallel_all64(&main_guest_turn)) flags |= SE64_DIRECT_F_PARALLEL64;
 uint32_t s = __atomic_load_n(&se64_direct_lane64.seq, __ATOMIC_RELAXED);
 __atomic_store_n(&se64_direct_lane64.seq, s + 1u, __ATOMIC_RELAXED);
 __atomic_store_n(&se64_direct_lane64.flags, flags, __ATOMIC_RELAXED);
 __atomic_store_n(&se64_direct_lane64.perf,
                  (flags & SE64_DIRECT_F_PERF64) ? se64_direct_perf_slots64() : NULL,
                  __ATOMIC_RELAXED);
 __atomic_store_n(&se64_direct_lane64.gen,
                  __atomic_load_n(&se64_direct_lane64.gen, __ATOMIC_RELAXED) + 1u,
                  __ATOMIC_RELAXED);
 __atomic_store_n(&se64_direct_lane64.seq, s + 2u, __ATOMIC_RELEASE);
}
/* First-publish guard used by the bundle's se64_direct_publish64 (its call
 * site is the driver's own bundle route, which runs after dispatch arming). */
static void se64_direct_lane_ensure64(void) {
 if (__atomic_load_n(&se64_direct_lane64.gen, __ATOMIC_ACQUIRE)) return;
 se64_direct_lane_publish_live64();
}
/* What the shared headers call at their state transitions (post-prefix swap
 * one-shot initialisation, perf sampler start). */
static void se64_direct_lane_hook64(void) { se64_direct_lane_publish_live64(); }
static int se64_direct_gate64_inner(SeCpu *c, uint64_t target) {
 /* Returns the FIRST refusing reason (SE64_DIRECT_R_*), or ALLOW. The order
  * is part of the report contract (stable refusal reason per profile). */
 if (!child_dispatch_armed || !child_after_strict_prefix) return SE64_DIRECT_R_UNARMED64;
 /* imports, redist thunks and driver-resident API bodies keep the dispatcher */
 if (target >= UINT64_C(0x700000000000)) return SE64_DIRECT_R_IMPORT64;
 /* an attached observer/trace platform must see every transfer */
 if (se_shadow_platform64(c)) return SE64_DIRECT_R_SHADOW64;
 /* the stop ring/signature and the eager call capture are per transfer */
 if (child_stop_enabled_now64()) return SE64_DIRECT_R_STOPD64;
 if (child_script_handler_observe64(target)) return SE64_DIRECT_R_SCRIPT64;
 /* Timing frames attribute per-dispatch wall time around dispatch_impl: a
  * direct transfer has no dispatch_impl, so it stays refused. The PLAIN
  * counters do not need the dispatcher: the bundle counts the transfer
  * through the published perf slots, so the sampler's dispatch / body_bundle
  * / direct totals stay exact while the transfer itself stays direct. */
 if (se64_perf_timing_on64()) return SE64_DIRECT_R_TIMING64;
 /* Parallel-all lanes release and re-acquire the exclusive turn around the
  * bundle entry (se_execution_guest_call_dispatch64); se_call_entry calls the
  * entry directly, so a lane turn must keep the dispatcher. */
 if (se_execution_parallel_all64((SeExecutionTurn*)c->execution_context)) return SE64_DIRECT_R_PARALLEL64;
#ifdef SE64_POSTPREFIX_SWAP64_H
 /* the post-prefix swap owns every prefix root it serves */
 if (se_postswap_mode64() &&
     atomic_load_explicit(&se_postswap_state64.state, memory_order_acquire) == 2 &&
     se_postswap_lookup64(&se_postswap_state64, target)) return SE64_DIRECT_R_SWAP64;
#endif
 return SE64_DIRECT_R_ALLOW64;
}
/* Every gate hit and every refusal passes through the accounting wrapper and
 * the process-wide reason tally, so any run (device included) reports the
 * gate route's rate and its reasons without touching guest state. The bundle
 * fast path never calls this; the contract compares the two. */
__attribute__((weak, visibility("default"))) int se64_direct_gate64(SeCpu *c, uint64_t target) {
 int reason = se64_direct_gate64_inner(c, target);
 se64_direct_report_reason64((unsigned)reason);
 return se64_direct_account64(reason == SE64_DIRECT_R_ALLOW64);
}
/* Unconditional 15 s report (R21 input78s/78b): the reporter thread is
 * started once at dispatch arming (see the arming anchor patch below) and
 * only ever reads the two static records; SE64_DIRECT_CALLS driver builds
 * only. One stderr line / 15 s, cheap on purpose: a device run must show
 * whether the sites bind and, if not, the exact live refusal reason. */
static void *se64_direct_lane_thread64(void *arg) {
 (void)arg;
 /* First line IMMEDIATELY, then every 15 s: a device run that stops inside
  * the first 15 s (arm C1 stopped at the audio init, boot-to-menu needs
  * minutes) still proves the reporter armed and shows the live lane state;
  * C1 had zero lines because the driver died before the first tick. */
 se64_direct_lane_line64(stderr);
 for (;;) {
  struct timespec ts;ts.tv_sec=15;ts.tv_nsec=0;
  while (nanosleep(&ts,&ts)==-1&&errno==EINTR){}
  se64_direct_lane_line64(stderr);
 }
 return 0;
}
static void se64_direct_lane_report_start64(void) {
 static int started=0;
 if (__atomic_load_n(&started,__ATOMIC_RELAXED))return;
 if (__atomic_exchange_n(&started,1,__ATOMIC_ACQ_REL))return;
 pthread_t thread;
 if (pthread_create(&thread,0,se64_direct_lane_thread64,0)==0)pthread_detach(thread);
}
/* Arm the shared-header hook WITHOUT any .init_array entry (R21 input78c).
 * The published lane record starts zeroed (gen=0, flags=0); the bundle's
 * per-hit fast path needs the positive PREFIX bit, so an unpublished word
 * refuses every site and keeps the unchanged dispatch path. The first live
 * publish comes from the dispatch-arming anchor below or from the bundle
 * route (se64_direct_lane_ensure64 / se64_direct_publish64's gen==0 check),
 * both of which run after libc is fully initialised.
 *
 * Defining the exported pointer HERE with a static initializer is what makes
 * the hook visible to the perf-sampler / post-prefix-swap call sites in the
 * shared headers: it must NOT stay a weak UNDEFINED declaration. input78b
 * instead assigned it from an ELF constructor; the weak-undefined symbol
 * resolved to address 0, so the very first constructor instruction pair
 * (GOT load + store through it) SIGSEGV'd on the Tab before main
 * (se64_direct_lane_init64+16, fault addr 0). driver_start_audit64.py now
 * rejects any constructor that stores through (or calls) a weak-undefined
 * GOT slot, and driver_start_gate64.sh executes the real static-linked
 * driver start under qemu-aarch64. */
__attribute__((weak, visibility("default"))) void (*se64_direct_lane_publish64)(void) = se64_direct_lane_hook64;
'''
def patch_direct_calls64(driver, enabled=None):
    """Append the direct-transfer driver symbols. Returns (text, metadata)."""
    if enabled is None:
        enabled = os.environ.get('SE64_DIRECT_CALLS') == '1'
    if not enabled:
        return driver, None
    if MARKER in driver:
        raise ValueError('direct calls already applied')
    if driver.count(INCLUDE) != 1:
        raise ValueError('unique driver include anchor required')
    if driver.count('switch(target){') != 1:
        raise ValueError('unique dispatch switch anchor required')
    if driver.count('child_stop_enabled_now64') < 1:
        raise ValueError('driver has no stop-dump gate to mirror')
    # Symbols the gate references must already exist in the driver text (the
    # observer/perf predicates come from runtime.h and perfstats64.h, which the
    # driver includes; these four are driver-local and must not drift).
    for symbol in ('child_dispatch_armed', 'child_after_strict_prefix',
                   'child_script_handler_observe64', 'child_stop_enabled_now64'):
        if symbol not in driver:
            raise ValueError('driver lacks ' + symbol)
    # The bundle-route publisher lives in body_bundle64.h behind the same define,
    # so the driver translation unit must see it as well (driver text only).
    driver = '#define SE64_DIRECT_CALLS 1 /* SE64_DIRECT_CALLS64 build option */\n' + \
        driver.replace(INCLUDE, INCLUDE +
                       '\n#include "direct_calls64.h"\n'
                       '#include <stdio.h>\n#include <unistd.h>\n#include <sys/syscall.h>\n'
                       '#include <pthread.h>\n#include <time.h>\n#include <errno.h>', 1)
    # The arming anchors live far above the appended definitions, so the
    # republish entry point they call must be declared (and defined, because it
    # runs during driver initialisation) before them. The definitions block
    # re-defines the two static helpers; this thin exported wrapper is the one
    # shared with the post-prefix swap and perf sampler hooks.
    driver = driver.replace(
        INCLUDE + '\n#include "direct_calls64.h"\n',
        INCLUDE + '\n#include "direct_calls64.h"\n'
        'void se64_direct_lane_republish64(void);\n'
        'void se64_direct_lane_republish64(void){'
        'if(se64_direct_lane_publish64)se64_direct_lane_publish64();}\n'
        'static void se64_direct_lane_report_start64(void); /* defined in the appended block */\n', 1)
    # Re-publish the lane word at the two driver-text points that change a
    # snapshotted input (the weak hook resolves inside the appended block, so
    # the calls are textually valid only after the definitions are appended).
    armed = 'child_dispatch_armed=getenv("SE64_CHILD_DISPATCH")!=NULL;'
    prefix = 'child_stop_main64=&c;child_after_strict_prefix=1;'
    if driver.count(armed) != 1:
        raise ValueError('unique dispatch-arming anchor required (found %d)' % driver.count(armed))
    if driver.count(prefix) != 1:
        raise ValueError('unique strict-prefix anchor required (found %d)' % driver.count(prefix))
    driver = driver.replace(armed, armed + 'se64_direct_lane_republish64();'
                            'se64_direct_lane_report_start64();', 1)
    driver = driver.replace(prefix, prefix + 'se64_direct_lane_republish64();', 1)
    return driver + MARKER + DEFINITIONS, {
        'build_option': 'SE64_DIRECT_CALLS=1',
        'bundle_switch': 'aot_bundle64.py --direct-calls',
        'gate': 'dispatch_armed & after_strict_prefix & target<0x700000000000 & no observer & '
                'stop-dump gate closed & script observer closed & no timing frames & no '
                'parallel-all lanes & post-prefix swap does not own the target',
        'hoisted': 'driver lane word (flags+generation) published at every input change; '
                   'the per-hit fast path reads the word, the site publish word and the '
                   'per-CPU shadow platform only',
        'perf_tolerant': 'plain SE64_PERF_S counters keep the transfer direct (the bundle '
                         'counts through the published slots); SE64_PERF_TIMING still refuses',
        'report': 'process-wide per-reason gate tally (se64_direct_report64) + one '
                  'se64_direct_lane64 line every 15 s from a detached reporter thread '
                  'started at dispatch arming (no env key)',
        'hook_arm': 'se64_direct_lane_publish64 is a weak DEFINED pointer with a static '
                    'initializer (no ELF constructor): an unpublished zero lane word '
                    'refuses every site, the arming anchor / first bundle route publishes '
                    'the first live word (input78c fix for the boot SIGSEGV)',
    }
