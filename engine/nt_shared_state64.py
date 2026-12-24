#!/usr/bin/env python3
"""SE64 phase-5.1 step 3: shared-state table merged with THREADS-AUDIT.

Builds data/shared_state.tsv: one row per distinct piece of shared
driver/runtime state touched by imports - owner file, imports touching it
(with their phase-5.1 class mix), current protection, protection needed to
drop the global execution turn, risk, and the THREADS-AUDIT section that
already covers it (A fixes verified on master via git merge-base, see
RESULT.md; do not guess - the check output is recorded there).
"""
import csv, re
from collections import defaultdict

VB_TIP = "db0da4a3"  # agent/se64-vb-threads tip; verified ancestor of master

PROTECTION = {
    # state: (current, needed, risk, audit)
    "child_registry":        ("gate in struct (registry64.h:28)", "keep", "lost/duplicated keys, torn handles if gate dropped", "A: FIXED on master"),
    "heap":                  ("gate in struct (heap64.h:60); _Thread_local in driver", "keep gate for shared tables; TLS instances need none", "heap corruption", "A: FIXED on master"),
    "vm":                    ("gate (vm64.h se_vm_setup); lock order VM->heap", "keep", "overlapping reservations, torn span table", "A: FIXED on master"),
    "se_crt_atexit_gate":    ("process mutex (crt.h:94)", "keep; never hold across guest atexit callback", "lost exit handlers", "A: FIXED on master"),
    "child_input":           ("consumer atomics (input_state64.h)", "producer must __atomic_store (root patch)", "lost key edges, torn cursor", "A: FIXED consumer on master; producer = D"),
    "guest_threads":         ("own gate + condvars (threads.h:66)", "keep; route direct field writes through public helpers (D)", "torn slot table", "B (+D field writes)"),
    "child_events":          ("own gate (events.h:29)", "keep", "torn event table", "B"),
    "events":                ("own gate (events.h:29)", "keep", "torn event table", "B"),
    "child_mutexes":         ("own gate (mutex64.h:21); setup at arm (driver:19236)", "keep; arm-init only", "torn mutex table", "B"),
    "semaphores":            ("own gate (semaphore.h:27)", "keep", "torn semaphore table", "B"),
    "child_semaphores":      ("own gate (semaphore.h:27)", "keep", "torn semaphore table", "B"),
    "child_object_names":    ("own gate (object_names64.h:19)", "keep; init at arm instead of lazy (driver:2581)", "init race", "B + new lazy-init"),
    "child_ws2":             ("own gate (ws2_32_64.h:52)", "keep; init at arm instead of lazy (driver:2833)", "init race", "B + new lazy-init"),
    "child_wh_queue":        ("own queue lock + cond (winhttp64.h:41/:103)", "keep; pool start at arm; joins not under gate", "worker join under gate = stall", "B + new note"),
    "child_com/com_process": ("own gate (com64.h:15)", "keep", "torn refcounts", "B"),
    "child_kernel_misc":     ("own mutex", "keep; init at arm instead of lazy (driver:2536)", "init race", "B + new lazy-init"),
    "native_files":          ("own gate (file_handles64.h:57); arm-init (driver:19269)", "keep", "torn FILE table", "B"),
    "child_writer_files":    ("own gate (file_mutate64.h:80)", "keep; init at arm instead of lazy (driver:2204)", "init race", "B + new lazy-init"),
    "child_file_fast":       ("own gate", "keep; init at arm instead of lazy (driver:2873)", "init race", "new lazy-init"),
    "plugin_streams":        ("own gate (file_streams64.h:38); arm-init", "keep", "torn stream table", "B"),
    "child_find":            ("own gate (find_file64.h:24)", "keep; init at arm instead of lazy (driver:1480)", "init race", "B + new lazy-init"),
    "dynamic_tls":           ("own gate (dynamic_tls.h:19)", "keep", "torn TLS table", "B"),
    "child_perf":            ("own gate (perf_counter64.h:22)", "keep; hot QPC path wants seqlock", "missed ticks only", "B"),
    "child_guest_ticks":     ("PTHREAD_MUTEX_INITIALIZER (driver:338)", "seqlock/atomic read (hot on device)", "missed ticks / stutter", "B + perf note"),
    "win":                   ("gate (win64.h:61); per-CS mutexes (win64.h:31)", "keep; CS-retain wait must stay turn-releasing", "torn CS table, deadlock", "B"),
    "child_apcs64":          ("none (turn only)", "own gate (APC registry; guest callbacks)", "lost APCs", "D/new: ungated driver registry"),
    "child_msvcp":           ("none (turn only) + lazy ready (driver:1503)", "own gate over SeMsvcp64 data page or freeze after init", "torn locale/iostream state", "D: msvcp140_64.h no gate"),
    "child_redist_images":   ("none (turn only); lazy", "init at arm; bodies are pure math", "init race only", "new: redist jump lazy-init"),
    "child_redist_specs":    ("none (turn only); lazy", "init at arm", "init race only", "new: redist jump lazy-init"),
    "child_bink":            ("none in driver wrapper (lazy ready driver:1562)", "gate bink registry or arm-init", "init race / torn movie state", "new: ungated driver registry"),
    "child_istreams":        ("none; lazy ready (driver:1594)", "gate istream registry + arm-init", "init race", "new: ungated driver registry"),
    "child_global_memory64": ("none", "own gate", "torn global handle table", "new: ungated driver registry"),
    "child_text_clipboard64":("none", "own gate (or const-ify in headless)", "torn clipboard", "new: ungated driver registry"),
    "child_window_classes":  ("none", "own gate or const-ify", "torn class table", "new: window statics (audit C: main-thread profile)"),
    "child_window_hooks":    ("none", "own gate or drop", "torn hook list", "new: window statics"),
    "child_top_window":      ("none; lazy (driver:2661)", "arm-init const", "init race", "new: window statics"),
    "child_native_window":   ("none", "arm-init const / gate", "init race", "new: window statics"),
    "child_audio_module":    ("none", "gate audio module pointers", "torn module state", "D: audio bridge"),
    "child_audio_proxy":     ("none", "gate audio proxy", "torn proxy state", "D: audio bridge"),
    "child_audio_mixer64":   ("none", "gate mixer", "torn mixer state", "D: audio bridge"),
    "child_d3d11":           ("none (turn today; releases turn around creation)", "gate D3D11 provider state (d3d11gaps worker owns GPU contract)", "torn device state", "D: D3D11/DXGI bridge"),
    "child_dxgi":            ("none", "gate DXGI provider state", "torn factory state", "D: D3D11/DXGI bridge"),
    "child_d3d11_memory":    ("none", "gate with D3D11", "torn allocation table", "D: D3D11/DXGI bridge"),
    "child_xinput_shared":   ("none", "atomics or gate", "torn pad state", "D: input bridge"),
    "child_xinput_fd":       ("none", "arm-init", "init race", "D: input bridge"),
    "child_hid_sets":        ("none", "arm-init const", "init race", "new: ungated driver registry"),
    "child_tm_cells":        ("none; lazy map (driver:2504)", "map at arm; cells are per-thread", "init race; cells themselves per-thread", "new: lazy page map"),
    "se_srw_held64":         ("_Thread_local (srwlock64.h)", "TLS ok; guest SRW word needs atomic CAS in 5.2", "lost wakeups on the guest word", "new: srwlock guest-word protocol"),
    "child_thread_policy":   ("own gate (thread_misc64.h)", "keep; arm-init (driver:2437)", "init race", "B + new lazy-init"),
    "child_time_scale_state":("pthread_once (driver child_time_scale_once)", "keep", "none (once-safe)", "C"),
    "child_winmm_periods":   ("none", "atomic store or drop (timer hint)", "lost hint", "new: ungated"),
    "child_cursor":          ("none; lazy (driver:1049)", "arm-init", "init race", "new: window statics"),
    "child_window_message":  ("lazy map (driver:987)", "map at arm", "init race", "new: window statics"),
    "copy_state":            ("none (fixture one-shot)", "move to real file layer", "double copy", "new: fixture state"),
    "se_region_hint":        ("_Thread_local", "keep TLS", "none", "C (per-CPU)"),
    "se_shadow_active64":    ("_Thread_local", "keep TLS", "none", "C (per-CPU)"),
    "se64_log_all_state64":  ("atomic CAS (drvlog64.h:31)", "keep", "none", "C (atomic)"),
    "se64_quiet_log_state64":("read-mostly diag", "atomic load", "benign", "D: diagnostics"),
    "se_turn_last_print":    ("none (diagnostic print throttle)", "drop or atomic", "benign", "D: diagnostics"),
    "child_dispatch_armed":  ("write-once at arm (driver:19236)", "release-store at arm; acquire-load or ignore", "stale read at worst", "D: getenv-once flags"),
    "main_guest_turn":       ("the global execution turn itself", "removed by phase 5; wrapper guards must be regenerated", "P0: wrappers compare turn identity", "D: turn machinery"),
    "child_after_strict_prefix": ("write-once at arm", "release-store at arm", "stale read at worst", "D: getenv-once flags"),
    "child_mutexes_ready":   ("arm-time write-once (driver:19236)", "release barrier at arm", "stale read at worst", "D: arm flags"),
    "native_files_ready":    ("arm-time write-once (driver:19269)", "release barrier", "stale read at worst", "D: arm flags"),
    "plugin_streams_ready":  ("arm-time write-once (driver:19279)", "release barrier", "stale read at worst", "D: arm flags"),
    "com_ready":             ("arm-time write-once (driver:19257)", "release barrier", "stale read at worst", "D: arm flags"),
    "crt":                   ("_Thread_local in driver (driver:49)", "keep TLS; process CRT cell for main", "none", "C (per-CPU)"),
    "child_process_crt":     ("alias of TLS crt", "keep", "none", "C"),
    "child_time_scale_once": ("pthread_once", "keep", "none", "C"),
    "child_wh_pool_started": ("queue lock (verify)", "start pool at arm", "double pool start", "new: verify"),
    "present_pacer_ready":   ("lazy (driver:1875)", "arm-init", "init race", "new: lazy-init"),
}
EXTRA = {
    "SIZE_MAX": ("macro constant (extraction artifact)", "none", "none", "artifact: not state"),
    "ready": ("struct field 'ready' (xtime64.h:22, errno_crt64.h:13, time_scale64.h) - collapsed names", "init at arm or pthread_once per owning struct", "init race once turn drops", "new: lazy-init field"),
    "se_prof_held": ("__thread (execution.h:293)", "keep TLS", "none", "C (per-CPU)"),
    "se_prof_mine": ("__thread (execution.h:292)", "keep TLS", "none", "C (per-CPU)"),
    "se_turn_native_wake_ns": ("__thread (execution.h:231)", "keep TLS", "none", "C (per-CPU)"),
    "se_turn_since": ("__thread (execution.h:231)", "keep TLS", "none", "C (per-CPU)"),
    "se_turn_wait_start": ("__thread (execution.h:231)", "keep TLS", "none", "C (per-CPU)"),
    "se_turn_rows": ("static, no lock (execution.h:231); called under turn today", "own lock or __thread rows", "profiler tid registry race", "D: se_turn_rows"),
    "se_turn_last_print": ("static, no lock (execution.h:231)", "drop or atomic (diagnostic)", "benign", "D: diagnostics"),
    "se_turn_row_cache_ready": ("pthread_atfork-guarded init (execution.h:241)", "keep", "none", "C"),
    "se_turn_row_once": ("pthread_once", "keep", "none", "C"),
    "se_prof_slots": ("static profiler slots (execution.h:291), turn-only", "own lock or drop (diagnostics)", "lost profile samples", "D: diagnostics"),
    "se_lane_stats_writer_ns": ("lane epoch-writer counters (lane_stats64.h:30), turn-only", "atomics or drop (diagnostics)", "lost stats", "D: diagnostics"),
    "se_lane_stats_writer_n": ("lane_stats64.h:30, turn-only", "atomics or drop", "lost stats", "D: diagnostics"),
    "se_lane_stats_writer_t0": ("lane_stats64.h:30, turn-only", "atomics or drop", "lost stats", "D: diagnostics"),
    "se_lane_stats_t_first": ("lane_stats64.h:30, turn-only", "atomics or drop", "lost stats", "D: diagnostics"),
    "se_ct_mine64": ("_Thread_local (contention64.h:24)", "keep TLS", "none", "C (per-CPU)"),
    "se_ct_attempted64": ("_Thread_local (contention64.h:25)", "keep TLS", "none", "C (per-CPU)"),
    "se_ct_once64": ("pthread_once (contention64.h:26)", "keep", "none", "C"),
    "se_ct_enabled64": ("atomic init via once (contention64.h)", "keep", "none", "C"),
    "se_ct_rows64": ("atomic rows (contention64.h:23,:31)", "keep", "none", "C (atomic)"),
    "se_sleep0_state64": ("__thread (sleep64.h:37)", "keep TLS", "none", "C (per-CPU)"),
    "se_stt_state64": ("per-thread backoff state (sleep64.h:60)", "keep TLS/per-thread", "none", "C (per-CPU)"),
    "se_rand_state64": ("_Thread_local LCG (rand64.h)", "keep TLS", "none", "C (per-CPU)"),
    "se_eh_boundary64": ("eh glue per-thread state (eh_glue64.h:89)", "keep TLS/per-thread", "none", "C (per-CPU)"),
    "se_eh_catch64": ("eh_glue64.h:120 per-thread", "keep", "none", "C (per-CPU)"),
    "se_eh_cleanup64": ("eh_glue64.h:128 per-thread", "keep", "none", "C (per-CPU)"),
    "se_eh_filter_depth64": ("eh_glue64.h:151 per-thread", "keep", "none", "C (per-CPU)"),
    "se_eh_destination64": ("eh_glue64.h:129 per-thread", "keep", "none", "C (per-CPU)"),
    "se_eh_unwind_depth64": ("eh_glue64.h:152 per-thread", "keep", "none", "C (per-CPU)"),
    "se_eh_cleanup_depth64": ("eh_glue64.h:153 per-thread", "keep", "none", "C (per-CPU)"),
    "se_eh_last_plan_status64": ("eh_glue64.h:154 per-thread", "keep", "none", "C (per-CPU)"),
    "se_eh_terminate_reason64": ("eh_glue64.h:158 per-thread", "keep", "none", "C (per-CPU)"),
    "se_srw_held_count64": ("_Thread_local (srwlock64.h:15)", "keep TLS", "none", "C (per-CPU)"),
    "se_app_progress_once64": ("pthread_once (app_lifecycle64.h:84)", "keep", "none", "C"),
    "se_app_progress_shared64": ("init under pthread_once (app_lifecycle64.h:70)", "verify writers atomic; read-mostly", "torn progress read", "new: verify"),
    "child_window_phase": ("none (driver window statics)", "gate or const-ify (main-thread profile)", "torn window state", "C-note: message_queue64 main-thread profile"),
    "child_window_class": ("none", "gate or const-ify", "torn class table", "new: window statics"),
    "child_window_style": ("none", "gate or const-ify", "torn style", "new: window statics"),
    "child_window_title": ("none", "gate or const-ify", "torn title", "new: window statics"),
    "child_stl_throw64": ("none (turn only) + lazy ready", "gate with msvcp page (THREADS-AUDIT D)", "torn throw state", "D: msvcp140 slice"),
    "child_stl_throw_ready64": ("lazy (driver:3020)", "init at arm", "init race", "new: lazy-init"),
    "child_crt_exit": ("se_crt_atexit_gate (crt.h:94)", "keep; never hold across guest handler", "lost exit handlers", "A: FIXED on master"),
    "child_queue": ("main-thread message queue profile", "main-thread confinement (audit C LOW)", "message pump races", "C: message_queue64 LOW"),
    "child_script_events": ("child_script_lock (driver:447)", "keep", "torn event list", "B (own lock)"),
    "child_script_lock": ("pthread mutex (driver:447)", "keep", "none", "B"),
    "child_script_once": ("pthread_once (driver:446)", "keep", "none", "C"),
    "com_thread": ("per-guest-thread COM state", "gate with com_process", "torn apartment state", "B"),
    "com_process": ("gate (com64.h:15)", "keep", "torn refcounts", "B"),
    "platform_kernel": ("arm-time init (driver:19266)", "arm-init const", "stale read at worst", "D: arm flags"),
    "platform_modules": ("arm-time init (driver:19266)", "arm-init const", "stale read at worst", "D: arm flags"),
    "platform_random": ("arm-time seed (driver:19266); rand itself is TLS LCG", "arm-init", "stale read at worst", "D: arm flags"),
    "platform_system_destinations": ("diagnostic trace (driver:857)", "atomic or drop", "lost counts", "D: diagnostics"),
    "platform_system_outputs": ("diagnostic trace (driver:857)", "atomic or drop", "lost counts", "D: diagnostics"),
    "child_process_vm": ("alias of gated SeVm", "keep vm gate", "see vm", "A: FIXED on master (vm gate)"),
    "guest_execution": ("the turn machinery", "phase 5 removes", "P0", "D: turn machinery"),
    "child_stack32_vm": ("gated SeVm instance (vm64.h se_vm_setup)", "keep", "see vm", "A: FIXED on master"),
    "child_frontier_parks": ("frontier_park64.h own gate", "keep", "torn park state", "B"),
    "main_continuation_active": ("main-thread profile flag", "main-thread confinement", "P0-ish", "D"),
    "child_importcensus_ready64": ("lazy (driver:3213)", "init at arm", "init race", "new: lazy-init"),
    "child_gmem": ("none", "gate with global memory registry", "torn table", "new: ungated driver registry"),
    "child_xtime_clock": ("lazy anchor (xtime64.h:25)", "init at arm or atomic release", "anchor race (benign values)", "new: lazy-init"),
    "child_file_async": ("none", "gate APC registry (guest callbacks)", "lost APCs", "D/new: ungated driver registry"),
    "child_wic64": ("none", "gate WIC bridge", "torn decoder state", "new: ungated driver registry"),
    "child_wic_paths64": ("none", "gate WIC bridge", "torn path table", "new: ungated driver registry"),
    "child_wic_ready64": ("lazy", "init at arm", "init race", "new: lazy-init"),
    "child_audio_proxy_bytes": ("none", "gate audio bridge", "torn proxy bytes", "D: audio bridge"),
    "child_audio_proxy_mapped": ("none", "gate audio bridge", "init race", "D: audio bridge"),
    "child_lconv": ("shared scratch, idempotent bytes (audit C)", "per-thread scratch if setlocale ever mutates", "benign today", "C: localeconv LOW"),
    "child_headless_is_visible": ("headless profile statics", "main-thread confinement", "torn visibility", "new: window statics"),
    "child_headless_cursor_shown": ("headless profile statics", "main-thread confinement", "torn counter", "new: window statics"),
    "child_display_metric_logs": ("diagnostic", "atomic or drop", "lost logs", "D: diagnostics"),
    "child_dxgi_memory": ("none", "gate DXGI bridge", "torn memory table", "D: D3D11/DXGI bridge"),
    "child_player_active": ("none", "gate audio bridge", "torn player state", "D: audio bridge"),
    "child_player_delivering": ("none", "gate audio bridge", "torn player state", "D: audio bridge"),
    "child_input_bytes": ("none", "gate input bridge", "torn input bytes", "D: input bridge"),
    "child_window_message_bytes": ("lazy map (driver:987)", "map at arm", "init race", "new: window statics"),
    "child_bink_movie": ("none", "gate bink registry", "torn movie state", "new: ungated driver registry"),
    "child_stream_folders": ("const folder mappings", "arm-init const", "stale read at worst", "C"),
    "child_stream_mappings": ("const folder mappings", "arm-init const", "stale read at worst", "C"),
    "child_streams_wide": ("stream registry (gated)", "keep", "see plugin_streams", "B"),
    "copy_source": ("fixture one-shot state", "move to real file layer", "double copy", "new: fixture state"),
    "copy_dest": ("fixture one-shot state", "move to real file layer", "double copy", "new: fixture state"),
    "child_fixture_seed": ("write-once at arm (driver:19236)", "release barrier", "stale read at worst", "D: arm flags"),
    "fixture": ("write-once at arm", "release barrier", "stale read at worst", "D: arm flags"),
    "child_wh_head": ("queue lock (driver:2254)", "keep; join not under gate", "torn queue", "B (winhttp)"),
    "child_wh_tail": ("queue lock (driver:2254)", "keep", "torn queue", "B (winhttp)"),
    "child_wh_queue_cond": ("condvar under queue lock (driver:2258)", "keep", "lost wakeups", "B (winhttp)"),
    "child_wh_queue_lock": ("pthread mutex (driver:2254)", "keep", "none", "B (winhttp)"),
    "child_winhttp": ("winhttp64.h:41 gate", "keep", "torn handle table", "B (winhttp)"),
    "child_winhttp_once": ("pthread_once (driver:2253)", "keep", "none", "C"),
    "child_winhttp_ready": ("lazy (driver:2253)", "init at arm", "init race", "new: lazy-init"),
    "child_galaxy_uninitialized_tick": ("diagnostic counter", "atomic or drop", "lost count", "D: diagnostics"),
    "child_galaxy_uninitialized_ticks": ("diagnostic counter", "atomic or drop", "lost count", "D: diagnostics"),
    "child_writer_folders": ("const folder mappings built by lazy setup (driver:2204)", "init at arm; then const", "init race", "new: lazy-init (writer setup)"),
    "child_writer_mappings": ("const folder mappings built by lazy setup (driver:2204)", "init at arm; then const", "init race", "new: lazy-init (writer setup)"),
    "se_turn_cached_row": ("__thread row cache (execution.h:230-241)", "keep TLS", "none", "C (per-CPU)"),
    "access_errnos": ("diagnostic trace (driver:739)", "atomic or drop", "lost counts", "D: diagnostics"),
    "access_results": ("diagnostic trace (driver:739)", "atomic or drop", "lost counts", "D: diagnostics"),
    "se_unhandled_active64": ("win gate (win64.h:61)", "keep", "torn filter flag", "B"),
    "child_apcs_error64": ("none (turn only)", "gate with APC registry", "lost APC errors", "D/new: ungated driver registry"),
    "child_apcs_once64": ("pthread_once (driver:381)", "keep", "none", "C"),
    "child_rand_seeded64": ("seed-once flag", "arm-init", "double seed", "new: lazy-init"),
    "vm": ("gate (vm64.h se_vm_setup); lock order VM->heap", "keep", "overlapping reservations", "A: FIXED on master"),
}
DIAG_RE = re.compile(r"^native_.+|_calls$|_count$|_count_unrecorded$|_logged$|_lowers$|_searches$|"
                     r"_splits$|_tokens$|_compares$|_queries$|_trace$|platform_times$|platform_queries$|"
                     r"platform_random_calls$|original_file_calls$|plugin_open_calls$|^module_a_borrow_.+")
LAZY_RE = re.compile(r"_ready$")

def protection_for(state, declared):
    for key in (state, state.split(":")[0]):
        if key in EXTRA:
            return EXTRA[key]
        if key in PROTECTION:
            return PROTECTION[key]
    if DIAG_RE.search(state):
        return ("none (diagnostic trace)", "__atomic or drop (TSan-visible races are benign but noisy)", "lost counts only", "D: diagnostics")
    if LAZY_RE.search(state):
        return ("lazy init inside import call (unprotected)", "init at arm or pthread_once", "init race once turn drops", "new: lazy-init flag")
    return ("turn only (none)", "gate or arm-init; then re-classify import", "data race", "new: ungated")

def main():
    idx = list(csv.DictReader(open("data/shared_state_index.tsv"), delimiter="\t"))
    threads = list(csv.DictReader(open("data/import_threads.tsv"), delimiter="\t"))
    classes = {r["thunk"]: r for r in csv.DictReader(open("data/import_classes.tsv"), delimiter="\t")}
    touch = defaultdict(lambda: defaultdict(int))  # state -> class -> n
    names = defaultdict(list)
    for r in threads:
        cl = classes.get(r["thunk"], {}).get("class", "?")
        for s in r["shared_state"].split(";"):
            if not s:
                continue
            base = s.split("@")[0]
            touch[base][cl] += 1
            if len(names[base]) < 5 and r["name"] not in names[base]:
                names[base].append(r["name"])
    out = []
    for row in idx:
        state = row["state"]; base = state.split("@")[0]
        cur, need, risk, audit = protection_for(base, row["declared_at"])
        mix = touch.get(base, {})
        total = sum(mix.values())
        out.append({
            "state": state, "owner": row["declared_at"],
            "imports_touching": row["imports_touching"],
            "class_mix": ";".join("%s=%d" % kv for kv in sorted(mix.items())) or "-",
            "example_imports": ",".join(names.get(base, [])[:5]),
            "current_protection": cur, "needed_protection": need, "risk": risk,
            "threads_audit": audit,
            "vb_threads_on_master": ("yes" if "A:" in audit else ""),
        })
    out.sort(key=lambda r: -int(r["imports_touching"]))
    cols = ["state", "owner", "imports_touching", "class_mix", "example_imports",
            "current_protection", "needed_protection", "risk", "threads_audit", "vb_threads_on_master"]
    with open("data/shared_state.tsv", "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=cols, delimiter="\t", lineterminator="\n")
        w.writeheader(); w.writerows(out)
    real = [r for r in out if "diagnostic" not in r["current_protection"]]
    print("states:", len(out), " non-diagnostic:", len(real))

if __name__ == "__main__":
    main()
