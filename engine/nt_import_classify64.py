#!/usr/bin/env python3
"""SE64 phase-5.1 import thread-safety classifier (step 2).

Reads the per-import closure table produced by nt_import_threads64.py
(data/import_threads.tsv) and emits data/import_classes.tsv with exactly one
class per import:

  pure      no shared process state beyond TLS / arm-time-constant reads /
            diagnostic trace counters; reentrant as-is
  locked    all shared state is already behind its own mutex/gate/atomics
            (evidence cites the lock)
  legacy    only safe under today\'s global execution turn (unprotected
            lazy-init flags, ungated driver registries, msvcp data page,
            unknown rows - fail closed)
  blocking  waits/sleeps/exits a thread: must release every lock before
            blocking (evidence cites where the turn is released today)
  callback  invokes guest code (comparators, atexit walk, wndproc, unwind,
            longjmp resume): must not hold the legacy lock across it

Rule order: curated per-name/per-thunk overrides (from the manual review of
every non-pure family), then mechanical rules (callback tokens, blocking
names, lazy-init ready flags, gated families, benign-state-only).  Every
non-pure row carries an evidence string (file:line or driver symbol).
"""
import argparse, csv, json, re, sys
from collections import Counter, defaultdict

# ---------------------------------------------------------------- evidence
E = {
    "qsort64":      "qsort64.h:15 se_crt_callback (guest comparator)",
    "atexit_walk":  "crt.h:94 se_crt_atexit_gate held while walking guest handlers (crt.h:71 se_crt_callback)",
    "initterm":     "crt.h _initterm calls each guest initializer from the table (se_crt_callback in closure)",
    "wndproc":      "driver:987 child_window_message_ready -> se_window_message64 invokes guest wndproc (window message dispatch)",
    "eh_unwind":    "eh_glue64.h unwind path dispatches guest handlers (longjmp/se_call in closure)",
    "sleep":        "sleep64.h yield path + execution.h:701 se_execution_wait_import_scaled (se_execution_leave before native wait)",
    "wait_multi":   "wait_multi64.h:39 gate; execution.h:701-719 releases turn (se_execution_leave) before native wait",
    "thread_exit":  "driver child_exit_thread -> se_thread_exit64; turn released permanently at exit (threads.h)",
    "srw_contend":  "srwlock64.h R21 par6: contended acquire drops the authority (se_execution_leave / tf block) before the node-condvar wait, re-takes before the mutating decision",
    "sleep_cv":     "driver:19024 se_execution_win_import SE_WIN_SLEEP_CV (waits on CV; execution.h wait protocol releases turn)",
    "mutex64":      "mutex64.h:21 se_mutexes gate",
    "events64":     "events.h:29 se_events gate",
    "sem64":        "semaphore.h:27 se_semaphores gate",
    "threads64":    "threads.h:66 se_guest_threads gate",
    "object_names": "object_names64.h:19 se_names gate",
    "registry64":   "registry64.h:28 se_registry gate",
    "ws2_32":       "ws2_32_64.h:52 gate",
    "winhttp64":    "winhttp64.h:41 gate + own queue lock/cond (:103 worker wake under gate)",
    "com64":        "com64.h:15 gate",
    "kernel_module":"kernel_module64.h:28 gate",
    "vm64":         "vm64.h se_vm_setup se_vm gate",
    "heap64":       "heap64.h:60 se_heap gate",
    "file_handles": "file_handles64.h:57 native_files gate",
    "file_mutate":  "file_mutate64.h:80 writer registry gate",
    "file_streams": "file_streams64.h:38 stream registry gate",
    "find_file64":  "find_file64.h:24 find gate",
    "dtls":         "dynamic_tls.h:19 se_dtls gate",
    "perf64":       "perf_counter64.h:22 gate",
    "win64_gate":   "win64.h:61 se_win gate",
    "win64_cs":     "win64.h:31 per-CS recursive mutex + win64.h:61 gate",
    "cs_retain":    "win64.h:31 per-CS mutex; execution.h:743 CS-retain protocol releases turn before waiting",
    "input_state":  "input_state64.h atomic consumer clear-on-read (THREADS-AUDIT A)",
    "tick_gate":    "driver:338 child_guest_ticks.gate = PTHREAD_MUTEX_INITIALIZER",
    "msvcp":        "msvcp140_64.h has no gate + driver:1503 child_msvcp_ready lazy (THREADS-AUDIT D)",
    "redist":       "driver child_redist_jump: redist_images/specs lazy init, no gate (bodies are pure math)",
    "winhttp_note": "worker pool join at close must not hold the gate",
}
LAZY_RE = re.compile(
    r"^child_(window_message|cursor|find|msvcp|bink|istreams|thread_policy|tm|kernel_misc|object_names|top_window|ws2|writer|file_fast|redist_images|redist_specs)_?ready@driver$"
    r"|^ready@(xtime64|errno_crt64)\.h$|^present_pacer_ready@driver$|^child_wh_pool_started@driver$"
    r"|_ready@driver")
# ready flags written once at dispatch-arm (driver:19211-19279), before any guest
# thread can call an import: benign for classification (add release barrier in 5.2)
ARM_READY = {
    "child_mutexes_ready", "com_ready", "vm_ready", "heap_ready", "win_ready",
    "events_ready", "dynamic_tls_ready", "semaphores_ready", "guest_threads_ready",
    "native_files_ready", "plugin_streams_ready",
}
# states that are arm-time-only or per-thread or diagnostic (purity baseline)
BENIGN = {
    "child_dispatch_armed", "main_guest_turn", "se_region_hint", "se_shadow_active64",
    "heap", "crt", "se_prof_held", "se_turn_native_wake_ns", "SIZE_MAX",
    "se64_quiet_log_state64", "se_eh_destination64", "se_eh_filter_depth64",
    "child_after_strict_prefix", "se64_log_all_state64",  # arm-time phase flag; log toggle is atomic (drvlog64.h:31)
    "se_turn_last_print",  # diagnostic print throttle
    "se_srw_held64", "se_srw_held_count64", "se_crt_atexit_gate", "child_process_crt",
}
DIAG_RE = re.compile(
    r"^native_.+|_calls$|_count$|_count_unrecorded$|_logged$|_lowers$|_searches$|"
    r"_splits$|_tokens$|_compares$|_queries$|_trace$|platform_times$|platform_queries$|"
    r"platform_random_calls$|original_file_calls$|plugin_open_calls$|^module_a_borrow_.+")
GATED_FAMILY = {  # root-family prefix -> (evidence key, note)
    "child_registry_call": ("registry64", ""),
    "se_dtls_import": ("dtls", ""),
    "child_perf": ("perf64", "ready flag lives inside the gated struct"),
    "child_tickcount64_import": ("tick_gate", ""),
    "child_get_thread_id": ("threads64", ""),
    "child_set_thread_priority": ("threads64", ""),
    "child_resume_thread": ("threads64", "may join target thread; join must not run under gate"),
    "child_create_thread": ("threads64", "spawned thread enters guest via dispatcher, not under this lock"),
    "child_beginthread": ("threads64", "spawned thread enters guest via dispatcher"),
    "child_malloc": ("heap64", ""), "child_free": ("heap64", ""), "child_calloc": ("heap64", ""),
    "child_heaponly": ("heap64", ""), "child_crtheap": ("heap64", ""),
    "child_virtual_alloc": ("vm64", ""), "child_virtual_free": ("vm64", ""),
    "child_win_enter": ("cs_retain", "uncontended fast path can stay lock-free in 5.2"),
    "child_win_leave": ("win64_cs", ""), "child_win_init_cs": ("win64_cs", ""),
    "child_win_delete_cs": ("win64_cs", ""), "child_win_init_cs_spin": ("win64_cs", ""),
    "child_win_init_cs_void": ("win64_cs", ""),
    "child_mutex_call": ("mutex64", "registry created at arm (driver:19236)"),
    "child_event_logged": ("events64", "op wakes waiters under gate"),
    "child_named_object": ("object_names", ""),
    "child_loadlibrary": ("kernel_module", ""),
    "child_free_module": ("kernel_module", ""),
    "child_module_local": ("kernel_module", ""),
    "child_stdio_call": ("file_streams", ""),
    "child_fopen_s": ("file_streams", ""), "child_fopen": ("file_streams", ""),
    "child_fclose": ("file_streams", ""), "child_stdio_read": ("file_streams", ""),
    "child_stdio_write": ("file_streams", ""),
    "child_istream_create": ("", ""),  # handled by lazy rule first
    "se_winarg": ("", ""),  # per-row
}
BLOCKING_NAMES = {
    "Sleep": ("sleep", "releases turn, waits scaled, re-enters (execution.h:701)"),
    "SleepEx": ("sleep", "alertable variant: also drains APCs (guest callbacks) after wake"),
    "SwitchToThread": ("sleep", "sched_yield under wait protocol"),
    "WaitForSingleObject": ("wait_multi", ""),
    "WaitForSingleObjectEx": ("wait_multi", "alertable: APC drain = guest callbacks after wake"),
    "WaitForMultipleObjects": ("wait_multi", ""),
    "WaitForMultipleObjectsEx": ("wait_multi", "alertable: APC drain = guest callbacks after wake"),
    "MsgWaitForMultipleObjectsEx": ("wait_multi", ""),
    "ExitThread": ("thread_exit", ""),
    "_endthreadex": ("thread_exit", ""),
    "_endthread": ("thread_exit", "CRT thread exit walks per-thread atexit first"),
    "AcquireSRWLockExclusive": ("srw_contend", "uncontended fast path is one guest store"),
    "AcquireSRWLockShared": ("srw_contend", "uncontended fast path is one guest store"),
    "SleepConditionVariableCS": ("sleep_cv", ""),
}
CALLBACK_NAMES = {
    "qsort": ("qsort64", ""), "bsearch": ("qsort64", ""), "bsearch_s": ("qsort64", ""),
    "exit": ("atexit_walk", "terminal afterwards: process stops while handlers run"),
    "_cexit": ("atexit_walk", ""), "_exit": ("atexit_walk", "closure includes the atexit walk"),
    "_c_exit": ("atexit_walk", "closure includes the atexit walk"),
    "abort": ("atexit_walk", "fatal path"), "terminate": ("atexit_walk", "fatal path"),
    "TerminateProcess": ("atexit_walk", "fatal path; also terminal/blocking"),
    "_initterm": ("initterm", ""), "_initterm_e": ("initterm", ""),
    "PeekMessageA": ("wndproc", "delivers pending messages to guest wndproc"),
    "DispatchMessageA": ("wndproc", ""),
    "CreateWindowExA": ("wndproc", "WM_CREATE runs guest wndproc synchronously"),
    "ShowWindow": ("wndproc", "closure reaches message dispatch"),
    "SetForegroundWindow": ("wndproc", "closure reaches message dispatch"),
    "RaiseException": ("eh_unwind", ""),
    "__CxxFrameHandler3": ("eh_unwind", ""),
    "_except_handler4_common": ("eh_unwind", ""),
    "RtlUnwindEx": ("eh_unwind", ""),
    "longjmp": ("eh_unwind", "resumes arbitrary guest frames; never hold a lock across it"),
    "WinHttpSetStatusCallback": ("winhttp64", "stores guest callback; completion dispatches on worker/poller - winhttp64.h:103"),
}
# name -> (class, evidence-key-or-literal, change_needed, note)
OVERRIDES = {
    "GetCurrentThreadId": ("pure", "", "", "reads win.thread_id, arm-time constant (driver:19211)"),
    "GetCurrentProcess": ("pure", "", "", "constant pseudo-handle"),
    "GetCurrentThread": ("pure", "", "", "constant pseudo-handle"),
    "GetLastError": ("locked", "win64_gate", "keep per-thread slot TLS in 5.2", "per-thread slot in SeWin"),
    "SetLastError": ("locked", "win64_gate", "keep per-thread slot TLS in 5.2", ""),
    "GetModuleHandleW": ("locked", "win64_gate", "", "win export/module table read"),
    "GetModuleHandleA": ("locked", "kernel_module", "", "module_a_borrow_* hits are diagnostics (P1)"),
    "GetProcAddress": ("locked", "win64_gate", "", "reads win export table"),
    "InitializeConditionVariable": ("locked", "win64_gate", "", "synthesized 0x7001010000 (driver:19023)"),
    "WakeAllConditionVariable": ("locked", "win64_cs", "", "per-CV mutex; synthesized 0x7001010020 (driver:19025)"),
    "GetLogicalProcessorInformation": ("pure", "", "", "const table; synthesized 0x7001010030 (driver:4735)"),
    "SleepConditionVariableCS": ("blocking", "sleep_cv", "", "synthesized 0x7001010010 (driver:19024)"),
    "SetUnhandledExceptionFilter": ("locked", "win64_gate", "", "stores filter pointer; filter itself runs at raise time"),
    "timeGetTime": ("locked", "tick_gate", "QPC-style seqlock read instead of mutex (hot)", "scaled tick counter"),
    "GetTickCount": ("locked", "tick_gate", "seqlock/atomic read instead of mutex (hot)", "driver:1302"),
    "GetTickCount64": ("locked", "tick_gate", "seqlock/atomic read instead of mutex", ""),
    "timeBeginPeriod": ("legacy", "driver child_winmm_periods ungated", "atomic store or drop (timer hint only)", ""),
    "timeEndPeriod": ("legacy", "driver child_winmm_periods ungated", "atomic store or drop (timer hint only)", ""),
    "GetSystemTimeAsFileTime": ("legacy", "xtime64.h:25 lazy ready flag (no lock)", "init anchor at arm or atomic release store; then pure", ""),
    "_time64": ("pure", "", "P1: platform_times trace -> atomic or drop", "clock read + diagnostics"),
    "GetSystemInfo": ("pure", "", "P1: platform_system_* trace -> atomic or drop", "const tables + trace (driver:857)"),
    "InitializeSListHead": ("pure", "", "", "single guest store; crt-callback token is closure noise"),
    "CoCreateGuid": ("pure", "", "", "host RNG into guest buffer"),
    "GetPrivateProfileIntA": ("pure", "", "P1: native_ini_* trace -> atomic or drop", "const ini tables"),
    "GetPrivateProfileStringA": ("pure", "", "P1: native_ini_* trace -> atomic or drop", "const ini tables"),
    "GetKeyState": ("locked", "input_state", "verify producer store is atomic (root patch)", ""),
    "GetAsyncKeyState": ("locked", "input_state", "verify producer store is atomic (root patch)", ""),
    "GetCursorPos": ("locked", "input_state", "verify producer store is atomic (root patch)", ""),
    "SetCursorPos": ("legacy", "driver input bridge ungated", "atomic publish of cursor intent", ""),
    "ShowCursor": ("legacy", "driver:1049 child_cursor_ready lazy + ungated", "init at arm; atomic visible counter", ""),
    "HidD_GetHidGuid": ("pure", "", "", "const GUID"),
    "GetCurrentDirectoryA": ("pure", "", "P1: cwd_queries counter", "const cwd"),
    "GetUserNameA": ("pure", "", "P1: user_calls counter", ""),
    "FindWindowA": ("pure", "", "P1: window_queries counter", "fixture stub"),
    "CopyFileA": ("legacy", "driver copy_source/dest/state ungated (fixture one-shot)", "move to real file layer (then file_mutate64.h:80)", ""),
    "CreateDirectoryA": ("pure", "", "P1: directory_count counter", "mkdir(2) is reentrant"),
    "_access": ("pure", "", "P1: access_results trace", "faccessat(2)"),
    "_stat64i32": ("pure", "", "", "stat(2) into guest buffer"),
    "_ftime64": ("pure", "", "", "clock read"),
    "_getcwd": ("legacy", "errno_crt64.h:21 lazy errno-cell map (no lock)", "map cells at arm; then pure", ""),
    "strtok_s": ("pure", "", "P1: platform_tokens trace", "state lives in caller context (guest memory)"),
    "_strlwr_s": ("pure", "", "P1: original_lower_* trace", ""),
    "_splitpath_s": ("pure", "", "P1: original_split_* trace", ""),
    "strchr": ("pure", "", "P1: native_character_* trace", "fixture variant"),
    "strstr": ("pure", "", "P1: original_search_* trace", "fixture variant"),
    "strcmp": ("pure", "", "P1: native_compare_* trace", "fixture variant"),
    "WideCharToMultiByte": ("pure", "", "", "per-call buffers, no shared state"),
    "FormatMessageA": ("pure", "", "", "per-call buffers (crt TLS scratch)"),
    "MulDiv": ("pure", "", "", "integer math"),
    "DebugBreak": ("pure", "", "", "stop path (SE_TARGET); diagnostics only"),
    "OutputDebugStringW": ("pure", "", "P1: log lock (drvlog64)", ""),
    "_purecall": ("pure", "", "", "fatal stop path"),
    "__std_terminate": ("pure", "", "", "fatal stop path"),
    "RegOpenKeyExA": ("locked", "registry64", "", "real registry route; fixture variant logs only (P1 counter)"),
    "LoadLibraryA": ("legacy", "driver child_audio_module/proxy ungated", "gate the audio module pointers (THREADS-AUDIT D)", ""),
    "FreeLibrary": ("legacy", "driver child_audio_module/proxy ungated", "gate the audio module pointers", ""),
    "CoCreateInstance": ("legacy", "driver child_audio_* ungated (THREADS-AUDIT D)", "gate audio proxy creation", ""),
    "DirectInput8Create": ("legacy", "driver child_input ungated (THREADS-AUDIT D)", "gate input bridge", ""),
    "CreateStreamOnHGlobal": ("legacy", "driver:1594 child_istreams_ready lazy + ungated", "init at arm + gate istream registry", ""),
    "D3D11CreateDeviceAndSwapChain": ("legacy", "driver child_d3d11/dxgi bridge statics ungated (THREADS-AUDIT D)", "gate D3D11/DXGI provider state; today releases turn around creation (enter/leave in closure)", ""),
    "_beginthread": ("locked", "threads64", "spawned thread re-enters guest via dispatcher", ""),
    "_beginthreadex": ("locked", "threads64", "driver:2437 child_thread_policy_ready lazy -> init at arm", ""),
    "GetExitCodeThread": ("locked", "threads64", "driver:2437 policy ready lazy -> init at arm", ""),
    "SuspendThread": ("locked", "threads64", "policy ready lazy -> init at arm; join not under gate", ""),
    "TerminateThread": ("locked", "threads64", "policy ready lazy -> init at arm; join not under gate", ""),
    "SetThreadAffinityMask": ("locked", "threads64", "policy ready lazy -> init at arm", ""),
    "SetThreadIdealProcessor": ("locked", "threads64", "policy ready lazy -> init at arm", ""),
    "SetThreadPriority": ("locked", "threads64", "", ""),
    "GetThreadId": ("locked", "threads64", "", ""),
    "VirtualAlloc": ("locked", "vm64", "", ""),
    "VirtualFree": ("locked", "vm64", "", ""),
    "TryEnterCriticalSection": ("locked", "win64_cs", "", ""),
    "_register_onexit_function": ("locked", "atexit_walk", "", "registers into gated table; handlers run at exit"),
    "_initialize_onexit_table": ("locked", "atexit_walk", "", ""),
    "_register_thread_local_exe_atexit_callback": ("locked", "atexit_walk", "", ""),
    "ReadFileEx": ("legacy", "driver child_apcs64 registry ungated", "gate APC registry; APC = guest callback delivered at alertable wait", "callback delivery happens in the wait imports"),
    "WriteFileEx": ("legacy", "driver child_apcs64 registry ungated", "gate APC registry", ""),
    "InitializeSRWLock": ("legacy", "srwlock64.h R21 par6 internally-locked node: leaf mutex+cond per guest address, guest word mirrors 0/1/2n under the gate", "done: tf variant se64_tf_srwlock64 (par6)", ""),
    "ReleaseSRWLockExclusive": ("legacy", "srwlock64.h R21 par6 internally-locked node: leaf mutex+cond per guest address, guest word mirrors 0/1/2n under the gate", "done: tf variant se64_tf_srwlock64 (par6)", ""),
    "ReleaseSRWLockShared": ("legacy", "srwlock64.h R21 par6 internally-locked node: leaf mutex+cond per guest address, guest word mirrors 0/1/2n under the gate", "done: tf variant se64_tf_srwlock64 (par6)", ""),
    "TryAcquireSRWLockExclusive": ("legacy", "srwlock64.h R21 par6 internally-locked node: leaf mutex+cond per guest address, guest word mirrors 0/1/2n under the gate", "done: tf variant se64_tf_srwlock64 (par6)", ""),
    "TryAcquireSRWLockShared": ("legacy", "srwlock64.h R21 par6 internally-locked node: leaf mutex+cond per guest address, guest word mirrors 0/1/2n under the gate", "done: tf variant se64_tf_srwlock64 (par6)", ""),
    "_gmtime64": ("legacy", "driver:2504 child_tm_cells lazy map + shared cells", "per-thread cells or gate; then pure (calendar math)", ""),
    "_localtime64": ("legacy", "driver:2504 child_tm_cells lazy map + shared cells", "per-thread cells or gate; then pure", ""),
    "GlobalAlloc": ("legacy", "driver child_global_memory64 ungated", "gate global-memory registry", ""),
    "GlobalLock": ("legacy", "driver child_global_memory64 ungated", "gate global-memory registry", ""),
    "GlobalUnlock": ("legacy", "driver child_global_memory64 ungated", "gate global-memory registry", ""),
    "MessageBoxA": ("legacy", "driver window statics ungated (headless: synthesized reply)", "main-thread profile; gate window state", ""),
    "_setjmp": ("pure", "", "", "writes guest jmpbuf; eh TLS only"),
    "powf": ("pure", "", "errno page map is lazy (errno_crt64.h:21) -> init at arm; errno cell itself is per-thread", "domain/range errors write the per-thread errno cell"),
    "_errno": ("pure", "", "errno page map lazy (errno_crt64.h:21) -> init at arm", "returns per-thread cell address"),
    "calloc": ("locked", "heap64", "errno page map lazy (errno_crt64.h:21) -> init at arm", ""),
    "?_Fiopen@std@@YAPEAU_iobuf@@PEBDHH@Z": ("locked", "file_streams", "errno page map lazy (errno_crt64.h:21) -> init at arm", ""),
    "fopen_s": ("locked", "file_streams", "errno page map lazy (errno_crt64.h:21) -> init at arm", ""),
    "rand": ("pure", "", "P1: platform_random trace", "rand64.h _Thread_local LCG"),
    "srand": ("pure", "", "P1: platform_random trace", "rand64.h _Thread_local LCG"),
    "select": ("legacy", "child_ws2_ready lazy (driver:2833)", "arm-init -> locked (ws2_32_64.h:52)", "fixture never blocks: no peers (ws2_32_64.h:8,182)"),
    "?ProcessData@api@galaxy@@YAXAEBUProcessDataOptions@@@Z": ("pure", "", "P1: galaxy tick counter", "galaxy unavailable stub"),
    # se_crt_import rows whose closure showed union noise (se_crt_callback from the
    # shared CRT tail) - curated by reading child_typed_crt arms: these never call guest code
    "memcpy": ("pure", "", "", "guest buffers; crt state is _Thread_local (driver:49)"),
    "memset": ("pure", "", "", "guest buffers"),
    "memmove": ("pure", "", "", "guest buffers"),
    "tolower": ("pure", "", "", "table lookup; HOT on device - keep lock-free"),
    "_stricmp": ("pure", "", "", "guest buffers"),
    "_strnicmp": ("pure", "", "", "guest buffers"),
    "strncpy_s": ("pure", "", "", "guest buffers"),
    "strcpy_s": ("pure", "", "", "guest buffers"),
    "__p__commode": ("pure", "", "", "returns per-process int set at startup; make arm-const in 5.2"),
    "_set_fmode": ("pure", "", "", "writes CRT TLS config (driver:49 crt is _Thread_local)"),
    "__setusermatherr": ("pure", "", "", "stores handler pointer in CRT TLS; never invoked by our math"),
    "_set_new_mode": ("pure", "", "", "CRT TLS config"),
    "_configthreadlocale": ("pure", "", "", "CRT TLS config"),
    "_configure_narrow_argv": ("pure", "", "", "CRT TLS config"),
    "_initialize_narrow_environment": ("pure", "", "", "CRT TLS config"),
    "_set_app_type": ("pure", "", "", "CRT TLS config"),
    "_execute_onexit_table": ("locked", "atexit_walk", "", "gated table ops; handlers run at exit"),
    "_crt_atexit": ("locked", "atexit_walk", "", "registers into gated table"),
    "_crt_at_quick_exit": ("locked", "atexit_walk", "", "registers into gated table"),
    "__intrinsic_setjmp": ("pure", "", "", "writes guest jmpbuf; eh TLS only"),
    "CloseHandle": ("legacy", "multi-registry close; child_file_fast lazy (driver:2873/2886)", "init file_fast at arm; registries gated -> locked", "events/mutexes/files"),
    "SetFilePointerEx": ("legacy", "child_file_fast lazy (driver:2886) + writer registry lazy (driver:2204)", "arm-init both -> locked (file_handles64.h:57)", ""),
    "GetFileSizeEx": ("legacy", "child_writer_files lazy (driver:2204 child_writer_setup from import path)", "arm-init -> locked (file_handles64.h:57)", ""),
    "ReadFile": ("legacy", "child_writer_files lazy (driver:2204)", "arm-init -> locked (file_handles64.h:57)", ""),
    "CreateDXGIFactory": ("legacy", "driver child_dxgi bridge ungated (THREADS-AUDIT D)", "gate DXGI provider state", ""),
    "GetDriveTypeA": ("legacy", "driver:2536 child_kernel_misc_ready lazy", "arm-init -> locked (own mutex)", ""),
    "GetLogicalDriveStringsA": ("legacy", "driver:2536 child_kernel_misc_ready lazy", "arm-init -> locked", ""),
    "SetFileTime": ("legacy", "writer registry lazy (driver:2204)", "arm-init -> locked (file_mutate64.h:80)", ""),
    "SetFileAttributesA": ("legacy", "writer registry lazy (driver:2204)", "arm-init -> locked (file_mutate64.h:80)", ""),
    "GetFileInformationByHandleEx": ("legacy", "writer registry lazy (driver:2204)", "arm-init -> locked (file_handles64.h:57)", ""),
    "_wstat64": ("legacy", "kernel_misc lazy (driver:2536)", "arm-init -> locked", ""),
    "CreateMutexA": ("legacy", "driver:2581 child_object_names_ready lazy (mutexes gate itself is fine)", "arm-init object_names -> locked (mutex64.h:21)", ""),
    "GetModuleFileNameW": ("legacy", "kernel_misc lazy (driver:2536); module table gated kernel_module64.h:28", "arm-init -> locked", ""),
    "GetWindowRect": ("legacy", "driver window statics ungated + child_top_window lazy (driver:2661)", "gate window state (main-thread profile)", ""),
    "SetWindowTextA": ("legacy", "driver window statics ungated", "gate window state", ""),
    "GetClassNameA": ("legacy", "driver window statics ungated", "gate window state", ""),
    "GetWindowTextA": ("legacy", "driver window statics ungated", "gate window state", ""),
    "GetWindowInfo": ("legacy", "driver window statics ungated", "gate window state", ""),
    "DestroyWindow": ("legacy", "driver window statics ungated", "gate window state", ""),
    "SetWindowPos": ("legacy", "driver window statics ungated", "gate window state", ""),
    "DefWindowProcA": ("legacy", "driver window statics ungated", "gate window state", "default: synthesized reply"),
    "IsIconic": ("legacy", "driver window statics ungated", "gate or const-ify window state", ""),
    "GetActiveWindow": ("legacy", "driver window statics ungated", "gate or const-ify", ""),
    "GetForegroundWindow": ("legacy", "driver window statics ungated", "gate or const-ify", ""),
    "AdjustWindowRect": ("legacy", "driver window statics ungated", "const-ify (pure math once state is const)", ""),
    "SetWindowsHookExA": ("legacy", "driver child_window_hooks ungated", "gate hook registry (or drop: unused in headless)", ""),
    "UnhookWindowsHookEx": ("legacy", "driver child_window_hooks ungated", "gate hook registry", ""),
    "EnumChildWindows": ("callback", "driver child_dispatch_message -> se_window_message64 guest enum proc", "guest enum proc runs: no legacy lock across it", ""),
    "IsClipboardFormatAvailable": ("legacy", "driver child_text_clipboard ungated", "gate clipboard state", ""),
    "OpenClipboard": ("legacy", "driver child_text_clipboard ungated", "gate clipboard state", ""),
    "CloseClipboard": ("legacy", "driver child_text_clipboard ungated", "gate clipboard state", ""),
    "GetClipboardData": ("legacy", "driver child_text_clipboard ungated", "gate clipboard state", ""),
    "SetClipboardData": ("legacy", "driver child_text_clipboard ungated", "gate clipboard state", ""),
    "EmptyClipboard": ("legacy", "driver child_text_clipboard ungated", "gate clipboard state", ""),
    "_setjmp3": ("pure", "", "", "writes guest jmpbuf; eh TLS only"),
}
# rows keyed by thunk address (synthesized thunks whose census name is '?')
THUNK_OVERRIDES = {
    "0x7001010000": ("InitializeConditionVariable", "locked", "win64_gate", "", "synthesized (driver:19023/19212)"),
    "0x7001010010": ("SleepConditionVariableCS", "blocking", "sleep_cv", "keep turn-release before wait", "synthesized (driver:19024/19213); un-armed fallback se_win_import op5"),
    "0x7001010020": ("WakeAllConditionVariable", "locked", "win64_cs", "", "synthesized (driver:19025/19214); per-CV mutex"),
    "0x7001010030": ("GetLogicalProcessorInformation", "pure", "", "", "const table; synthesized (driver:4735)"),
    "0x7001100000": ("?Init@api@galaxy@@stub", "pure", "", "P1: native_galaxy_* counters -> atomic or drop", "galaxy unavailable stub"),
    "0x7001100010": ("?GetError@api@galaxy@@stub", "pure", "", "P1 counters", "galaxy unavailable stub"),
    "0x7001100020": ("galaxy:unavailable-stub", "pure", "", "P1 counters", "galaxy unavailable stub"),
}
FAMILY_DEFAULT = {  # census family defaults when no override matched
    "math-leaf": ("pure", "", ""),
    "memory-block": ("pure", "", ""),
    "file-metadata": ("legacy", "driver file-layer lazy ready flags (child_writer_ready driver:2208, child_kernel_misc_ready driver:2536, native_files lazy)", "init file/writer/kernel_misc registries at arm; then locked via file_handles64.h:57 / file_mutate64.h:80"),
    "kernel-object-state": ("legacy", "driver lazy ready flags (mutexes at arm OK driver:19236; object_names lazy driver:2581)", "init object_names at arm; then locked via mutex64.h:21 / events.h:29 / semaphore.h:27"),
    "time-counter": ("locked", "perf64", "calendar conversions in this family are pure"),
    "heap": ("locked", "heap64", "vm rows -> vm64.h se_vm_setup"),
    "critical-section": ("locked", "cs_retain", "Enter/Leave contended path releases turn (execution.h:743)"),
    "thread-identity": ("pure", "", "SetThreadPriority -> threads.h:66"),
    "dynamic-tls": ("locked", "dtls", ""),
    "registry-read": ("locked", "registry64", ""),
    "string-conversion": ("pure", "", ""),
}
WINHTTP_NAMES = {"WinHttp" + s for s in (
    "Open", "Connect", "OpenRequest", "SendRequest", "ReceiveResponse", "ReadData",
    "WriteData", "CloseHandle", "QueryDataAvailable", "QueryHeaders", "SetOption",
    "SetStatusCallback", "SetTimeouts", "AddRequestHeaders")}
WS2_HINT = "ws2"
PRINTF_STREAM = {"__stdio_common_vfprintf", "__stdio_common_vfprintf_s",
                 "__stdio_common_vfprintf_p", "__stdio_common_vfwprintf",
                 "__stdio_common_vfwprintf_s", "__stdio_common_vfwprintf_p"}
PRINTF_BUF = {"__stdio_common_vsprintf", "__stdio_common_vsprintf_s", "__stdio_common_vsprintf_p",
              "__stdio_common_vswprintf", "__stdio_common_vswprintf_s", "__stdio_common_vswprintf_p",
              "__stdio_common_vsnprintf_s", "__stdio_common_vsnwprintf_s", "__stdio_common_vswscanf"}

def evidence(key):
    return E.get(key, key)

def classify(row):
    name, fam, route = row["name"], row["family"], row["route"]
    roots = row["roots"]
    shared = [s for s in row["shared_state"].split(";") if s]
    cb = row["callback_tokens"]
    disp = name
    if row["thunk"] in THUNK_OVERRIDES:
        disp, cls, ev, ch, note = THUNK_OVERRIDES[row["thunk"]]
        return disp, cls, evidence(ev), ch, note
    # 1. curated name overrides
    if name in OVERRIDES:
        cls, ev, ch, note = OVERRIDES[name]
        return disp, cls, evidence(ev), ch, note
    # 2. explicit callback names
    if name in CALLBACK_NAMES:
        ev, note = CALLBACK_NAMES[name]
        return disp, "callback", evidence(ev), "guest code runs: hold no legacy lock across it", note
    # 3. explicit blocking names
    if name in BLOCKING_NAMES:
        ev, note = BLOCKING_NAMES[name]
        return disp, "blocking", evidence(ev), "keep turn-release before wait; never block holding a lock", note
    # 4. printf family split (stream vs buffer)
    if name in PRINTF_STREAM:
        return disp, "locked", evidence("file_streams") + " + guest FILE via _lock_file path", "guest FILE serialization must survive turn removal", ""
    if name in PRINTF_BUF:
        return disp, "pure", "", "", "writes guest buffer; per-call state only"
    # 5. winhttp family (gate + queue lock/cond; pool lazy start under queue lock)
    if name in WINHTTP_NAMES or roots.startswith("child_winhttp_call"):
        return (disp, "legacy",
                evidence("winhttp64") + "; driver child_wh_pool_started lazy (start under queue lock - verify)",
                "init worker pool at arm; joins at close must not hold gate", E["winhttp_note"])
    # 6. msvcp gate rows: no gate anywhere
    if route == "gate:msvcp":
        return disp, "legacy", evidence("msvcp"), "add own gate over SeMsvcp64 data page or freeze after init (THREADS-AUDIT D)", ""
    if route == "gate:redist":
        return disp, "legacy", evidence("redist"), "init image/spec tables at arm; bodies themselves are pure math", ""
    if route == "gate:perf":
        return disp, "locked", evidence("perf64"), "", ""
    if route == "unrouted":
        return disp, "legacy", "census: unrouted data cell (codecvt::id 0x70010014a0)", "none - never dispatched at runtime", ""
    # 7. mechanical callback token (comparators etc.)
    if "se_crt_callback" in cb or "longjmp" in cb:
        return (disp, "callback",
                evidence("qsort64") if "se_crt_callback" in cb else evidence("eh_unwind"),
                "guest code runs: hold no legacy lock across it", "")
    # 8. lazy-init ready flags -> legacy (fail closed)
    lazy = [s for s in shared
            if s.split("@")[0] not in ARM_READY
            and LAZY_RE.search(s.split("@")[0] + "@" + s.split("@", 1)[1] if "@" in s else s)]
    if lazy:
        return (disp, "legacy", "unprotected lazy-init: " + ",".join(lazy[:3]),
                "init at arm or pthread_once; registry itself is gated -> then locked", "")
    # 9. gated root families
    for famkey, (ev, note) in GATED_FAMILY.items():
        if roots.startswith(famkey):
            if ev:
                return disp, "locked", evidence(ev), "", note
            break
    # 10. ws2 / redist / window / audio / input bridges and other ungated driver state
    for s in shared:
        base = s.split("@")[0]
        if base in BENIGN or DIAG_RE.match(base):
            continue
        # state we know is gated -> locked with citation
        if base == "guest_threads":
            return disp, "locked", evidence("threads64"), "", ""
        if base == "win":
            return disp, "locked", evidence("win64_gate"), "", ""
        if base == "child_mutexes":
            return disp, "locked", evidence("mutex64"), "", ""
        if base == "child_events":
            return disp, "locked", evidence("events64"), "", ""
        if base == "child_semaphores" or base == "semaphores":
            return disp, "locked", evidence("sem64"), "", ""
        if base == "child_object_names":
            return disp, "locked", evidence("object_names"), "", ""
        if base == "native_files" or base == "child_writer_files":
            return disp, "locked", evidence("file_handles"), "", ""
        if base == "plugin_streams":
            return disp, "locked", evidence("file_streams"), "", ""
        if base == "child_registry":
            return disp, "locked", evidence("registry64"), "", ""
        if base == "child_dtls" or base == "dynamic_tls":
            return disp, "locked", evidence("dtls"), "", ""
        if base == "child_kernel_misc":
            return disp, "locked", evidence("file_handles"), "kernel_misc own mutex; ready lazy -> arm", ""
        if base == "com_process":
            return disp, "locked", evidence("com64"), "", ""
        if base.startswith("child_ws2"):
            return disp, "locked", evidence("ws2_32"), "ready lazy -> arm init", ""
        if base == "child_wh_queue" or base.startswith("child_wh_"):
            return disp, "locked", evidence("winhttp64"), E["winhttp_note"], ""
        if base == "child_guest_ticks":
            return disp, "locked", evidence("tick_gate"), "", ""
        if base == "child_perf" or base.startswith("child_qpc"):
            return disp, "locked", evidence("perf64"), "", ""
        if base == "vm":
            return disp, "locked", evidence("vm64"), "", ""
        # everything else with real shared state and no known gate -> legacy
        return disp, "legacy", "shared state without a gate: " + s, "add gate or make arm-time const; then re-class", ""
    # 11. census-family defaults
    if fam in FAMILY_DEFAULT:
        cls, ev, note = FAMILY_DEFAULT[fam]
        return disp, cls, evidence(ev), "", note
    # 12. benign-only or no shared state
    return disp, "pure", "", "", ""

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--in-tsv", default="data/import_threads.tsv")
    ap.add_argument("--out-tsv", default="data/import_classes.tsv")
    ap.add_argument("--summary", default="data/import_classes_summary.json")
    args = ap.parse_args()
    rows = list(csv.DictReader(open(args.in_tsv), delimiter="\t"))
    out = []
    counts = Counter(); legacy_states = Counter()
    for r in rows:
        disp, cls, ev, ch, note = classify(r)
        counts[cls] += 1
        if cls == "legacy":
            for tok in ev.split(":")[-1].split(","):
                legacy_states[tok.strip()[:60]] += 1
        out.append({
            "thunk": r["thunk"], "name": disp, "dll": r["dll"], "route": r["route"],
            "census_class": r["census_class"], "family": r["family"],
            "class": cls, "evidence": ev, "change_needed": ch, "notes": note,
            "shared_state": r["shared_state"], "host_calls": r["host_calls"],
            "turn_tokens": r["turn_tokens"], "callback_tokens": r["callback_tokens"],
        })
    cols = ["thunk", "name", "dll", "route", "census_class", "family", "class",
            "evidence", "change_needed", "notes", "shared_state", "host_calls",
            "turn_tokens", "callback_tokens"]
    with open(args.out_tsv, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=cols, delimiter="\t", lineterminator="\n")
        w.writeheader(); w.writerows(out)
    summary = {"rows": len(out), "counts": dict(counts),
               "legacy_evidence_top": legacy_states.most_common(20)}
    json.dump(summary, open(args.summary, "w"), indent=1)
    print(json.dumps(summary))
    bad = [o for o in out if o["class"] not in ("pure",) and not o["evidence"]]
    if bad:
        print("WARNING: %d non-pure rows without evidence" % len(bad), file=sys.stderr)
        for b in bad[:10]:
            print("  ", b["thunk"], b["name"], b["family"], file=sys.stderr)

if __name__ == "__main__":
    main()
