/* ios_compat64.h: drop-in replacements for the simpler Linux/Android-only
 * calls the se64 runtime makes, with a Darwin (iOS arm64) implementation
 * behind __APPLE__ and the existing Linux behaviour otherwise.
 *
 * Draft, revised with verified fixes (verified/shim). The Linux side is compile- and smoke-tested on x86_64 Linux. The
 * Darwin side has NOT been compiled (no Apple SDK here): treat it as a
 * careful first draft to build against the iOS SDK and test on a device.
 *
 * Covered:
 *   se_compat_futex_wait / se_compat_futex_wake  (SYS_futex WAIT/WAKE_PRIVATE)
 *   se_compat_gettid                             (syscall(SYS_gettid))
 *   se_compat_mutex_timedlock                    (pthread_mutex_timedlock)
 *   se_compat_cond_init_monotonic / _timedwait_monotonic
 *                                                (pthread_condattr_setclock MONOTONIC)
 *   se_compat_clock_nanosleep, SE_COMPAT_CLOCK_BOOTTIME
 *   se_compat_reserve_fixed                      (mmap MAP_FIXED_NOREPLACE PROT_NONE)
 *   se_compat_map_fixed                          (mmap MAP_FIXED anon over a reservation)
 *   se_compat_discard_zero                       (madvise MADV_DONTNEED zero-fill semantics)
 *   se_compat_alias(g, h, len, replace)          (memfd + two MAP_SHARED|MAP_FIXED views;
 *                                                 replace=0: MAP_FIXED_NOREPLACE)
 *   se_compat_region_query                       (/proc/self/maps lookups)
 *   se_compat_rename_noreplace                   (renameat2 RENAME_NOREPLACE)
 *   se_compat_fd_path                            (readlink /proc/self/fd/N)
 *   se_compat_random                             (getrandom)
 *   se_compat_thread_name                        (prctl PR_GET_NAME)
 *   se_compat_thread_pointer                     (__builtin_thread_pointer as a thread key)
 *   se_compat_footprint_bytes                    (/proc/self/status VmRSS)
 *   se_compat_uc_pc / _set_pc / _reg / _sp       (ucontext register access)
 *   se_compat_sched_getaffinity / _setaffinity    (syscall SYS_sched_get/setaffinity;
 *                                                 Apple only: iOS has no affinity)
 *   se_compat_thread_cpu_port / _cpu_ns          (pthread_getcpuclockid for
 *                                                 another thread; Apple only)
 * Not covered (see REPORT.md): membarrier, per-tid signals and
 * priorities, dlopen of code, fork/exec, AAudio, AHardwareBuffer.
 */
#ifndef SE64_IOS_COMPAT64_H
#define SE64_IOS_COMPAT64_H

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#include <mach/mach.h>
/* No <mach/mach_vm.h>: for iphoneos/iphonesimulator the SDK ships it as a
 * stub holding only "#error mach_vm.h unsupported." (xnu
 * libsyscall/xcodescripts/mach_install_mig.sh, MIGS_PRIVATE_PLATFORMS /
 * MIGS_PRIVATE="mach_vm.defs"). The vm_* routines of vm_map.defs, which
 * <mach/mach.h> brings in, take the same arguments (vm_address_t,
 * vm_size_t: 64-bit on LP64) and are used on every Apple target. */
#include <Availability.h>
#include <mach/task_info.h>
#include <mach/thread_info.h> /* thread CPU time (se_compat_thread_cpu_ns) */
#include <sys/sysctl.h>      /* online CPU count (se_compat_cpu_online) */
/* No <sys/random.h>: the iOS SDK doesn't ship it; arc4random_buf comes
 * from <stdlib.h>. */
#include <stdlib.h>
#include <sys/ucontext.h>
/* arm64e (pointer authentication): the thread state is opaque
 * (__opaque_fp/lr/sp/pc) and pc writes must be signed (xnu
 * osfmk/mach/arm/_structs.h, __DARWIN_OPAQUE_ARM_THREAD_STATE64). */
#if defined(__has_feature)
#if __has_feature(ptrauth_calls)
#include <ptrauth.h>
#define SE_COMPAT_PTRAUTH 1
#endif
#endif
#if defined(__DARWIN_OPAQUE_ARM_THREAD_STATE64) && __DARWIN_OPAQUE_ARM_THREAD_STATE64
#define SE_COMPAT_OPAQUE_TS 1
#endif
#include <stdio.h>          /* renameatx_np */
#if __has_include(<os/os_sync_wait_on_address.h>)
#include <os/os_sync_wait_on_address.h>
#define SE_COMPAT_HAVE_OS_SYNC 1
#endif
#if __has_include(<os/proc.h>)
#include <os/proc.h>        /* os_proc_available_memory (iOS 13+) */
#define SE_COMPAT_HAVE_OS_PROC 1
#endif
#else /* Linux / Android */
#include <linux/futex.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <ucontext.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#ifndef MFD_CLOEXEC
#define MFD_CLOEXEC 1U
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* Clocks                                                             */
/* ------------------------------------------------------------------ */
/* Linux CLOCK_BOOTTIME counts suspend. Darwin CLOCK_MONOTONIC is realtime
 * minus boot time (1 us resolution) and includes sleep; CLOCK_MONOTONIC_RAW
 * is mach_continuous_time; CLOCK_UPTIME_RAW excludes sleep (Libc
 * gen/clock_gettime.c). CLOCK_MONOTONIC is kept: fine for ms waits. */
#if defined(__APPLE__)
#define SE_COMPAT_CLOCK_BOOTTIME CLOCK_MONOTONIC
#ifndef TIMER_ABSTIME
#define TIMER_ABSTIME 1
#endif
#else
#define SE_COMPAT_CLOCK_BOOTTIME CLOCK_BOOTTIME
#endif

static inline int64_t se_compat_ts_ns(const struct timespec *t) {
    return (int64_t)t->tv_sec * 1000000000LL + t->tv_nsec;
}
static inline struct timespec se_compat_ns_ts(int64_t ns) {
    struct timespec t;
    if (ns < 0) ns = 0;
    t.tv_sec = (time_t)(ns / 1000000000LL);
    t.tv_nsec = (long)(ns % 1000000000LL);
    return t;
}
static inline int64_t se_compat_now_ns(clockid_t c) {
    struct timespec t;
    if (clock_gettime(c, &t)) return 0;
    return se_compat_ts_ns(&t);
}

/* POSIX clock_nanosleep contract: returns 0 or an error number (not -1).
 * Note: nt_bridge_tf64.h tests "== -1 && errno == EINTR", which never
 * matches POSIX/bionic clock_nanosleep (it returns EINTR itself). */
static inline int se_compat_clock_nanosleep(clockid_t c, int flags,
                                            const struct timespec *req,
                                            struct timespec *rem) {
#if defined(__APPLE__)
    struct timespec rel;
    if (flags & TIMER_ABSTIME) {
        int64_t left = se_compat_ts_ns(req) - se_compat_now_ns(c);
        if (left <= 0) return 0;
        rel = se_compat_ns_ts(left);
        rem = NULL; /* POSIX: rem unused for absolute sleeps */
    } else {
        rel = *req;
    }
    return nanosleep(&rel, rem) ? errno : 0;
#else
    return clock_nanosleep(c, flags, req, rem);
#endif
}

/* ------------------------------------------------------------------ */
/* Futex WAIT/WAKE (private, 32-bit)                                  */
/* Same contract as se64_futex_wait_private64 / _wake_private64 in     */
/* syncfast64.h: 0 on wake, value mismatch or EINTR (callers recheck); */
/* ETIMEDOUT on timeout; else an errno. rel_timeout NULL = forever.    */
/* ------------------------------------------------------------------ */
#if defined(__APPLE__)
/* The ulock fallback is compiled only when the deployment target may run
 * below iOS 17.4 / macOS 14.4 (or os_sync_* is missing from the SDK), so a
 * build targeting 17.4+ references only the public os_sync_* API. */
#if !defined(SE_COMPAT_HAVE_OS_SYNC)
#define SE_COMPAT_NEED_ULOCK 1
#elif TARGET_OS_OSX && defined(__MAC_OS_X_VERSION_MIN_REQUIRED) && __MAC_OS_X_VERSION_MIN_REQUIRED >= 140400
#define SE_COMPAT_NEED_ULOCK 0
#elif TARGET_OS_IOS && defined(__IPHONE_OS_VERSION_MIN_REQUIRED) && __IPHONE_OS_VERSION_MIN_REQUIRED >= 170400
#define SE_COMPAT_NEED_ULOCK 0
#else
#define SE_COMPAT_NEED_ULOCK 1
#endif
#endif
#if defined(__APPLE__) && SE_COMPAT_NEED_ULOCK
/* Private libsystem_kernel SPI (declared only in xnu bsd/sys/ulock.h, not
 * in the SDK; exported, and libc++'s atomic wait uses it). Fine for a
 * sideloaded build; App Store review may flag it, which is why os_sync_*
 * (public, iOS 17.4+) is tried first. */
extern int __ulock_wait(uint32_t operation, void *addr, uint64_t value, uint32_t timeout_us);
extern int __ulock_wake(uint32_t operation, void *addr, uint64_t wake_value);
#define SE_COMPAT_UL_COMPARE_AND_WAIT 1u
#define SE_COMPAT_ULF_WAKE_ALL 0x00000100u
#define SE_COMPAT_ULF_NO_ERRNO 0x01000000u
#endif

static inline int se_compat_futex_wait(uint32_t *uaddr, uint32_t expected,
                                       const struct timespec *rel_timeout) {
#if defined(__APPLE__)
    uint64_t ns = 0;
    if (rel_timeout) {
        int64_t v = se_compat_ts_ns(rel_timeout);
        /* Both Darwin APIs read timeout 0 as "no timeout" (ulock) or invalid
         * (os_sync): emulate futex's already-expired wait explicitly. */
        if (v <= 0)
            return __atomic_load_n(uaddr, __ATOMIC_SEQ_CST) == expected ? ETIMEDOUT : 0;
        ns = (uint64_t)v;
    }
#if defined(SE_COMPAT_HAVE_OS_SYNC)
#if SE_COMPAT_NEED_ULOCK
    if (__builtin_available(iOS 17.4, macOS 14.4, *))
#endif
    {
        int rc = ns
            ? os_sync_wait_on_address_with_timeout(uaddr, expected, sizeof *uaddr,
                  OS_SYNC_WAIT_ON_ADDRESS_NONE, OS_CLOCK_MACH_ABSOLUTE_TIME, ns)
            : os_sync_wait_on_address(uaddr, expected, sizeof *uaddr,
                  OS_SYNC_WAIT_ON_ADDRESS_NONE);
        if (rc >= 0) return 0;          /* woken, or value already differed */
        int err = errno;
        if (err == EINTR || err == EFAULT) return 0;  /* EFAULT: page not yet faulted in; caller rechecks */
        if (err == ETIMEDOUT) return ETIMEDOUT;
        return err ? err : EINVAL;
    }
#endif
#if SE_COMPAT_NEED_ULOCK
    {
        uint32_t us = 0;  /* 0 = forever */
        int capped = 0;
        if (ns) {
            uint64_t u = (ns + 999u) / 1000u;           /* round up: never 0 */
            capped = u > UINT32_MAX;
            us = capped ? UINT32_MAX : (uint32_t)u;
        }
        int rc = __ulock_wait(SE_COMPAT_UL_COMPARE_AND_WAIT | SE_COMPAT_ULF_NO_ERRNO,
                              uaddr, expected, us);
        if (rc >= 0) return 0;
        rc = -rc;
        if (rc == EINTR || rc == EFAULT) return 0;
        /* The kernel returns ETIMEDOUT when the (capped) timeout ends (xnu
         * bsd/kern/sys_ulock.c, THREAD_TIMED_OUT). A wait longer than
         * UINT32_MAX us (~71.6 min) was cut short: report a spurious wake
         * (0) so the caller re-waits, not an early timeout. */
        if (rc == ETIMEDOUT) return capped ? 0 : ETIMEDOUT;
        return rc;
    }
#endif
#else
    long rc = syscall(SYS_futex, uaddr, FUTEX_WAIT_PRIVATE, expected, rel_timeout, NULL, 0);
    if (rc == 0) return 0;
    int err = errno;
    if (err == EAGAIN || err == EINTR) return 0;
    if (err == ETIMEDOUT) return ETIMEDOUT;
    return err ? err : EINVAL;
#endif
}

/* futex wakes exactly up to count; Darwin wakes one or all. Wake-one is
 * repeated until count is reached or nobody is left (ENOENT); counts of
 * INT32_MAX (manual-reset events) use wake-all. */
static inline int se_compat_futex_wake(uint32_t *uaddr, int count) {
    if (count <= 0) return 0;
#if defined(__APPLE__)
#if defined(SE_COMPAT_HAVE_OS_SYNC)
#if SE_COMPAT_NEED_ULOCK
    if (__builtin_available(iOS 17.4, macOS 14.4, *))
#endif
    {
        if (count == INT32_MAX) {
            if (os_sync_wake_by_address_all(uaddr, sizeof *uaddr, OS_SYNC_WAKE_BY_ADDRESS_NONE)
                && errno != ENOENT) return errno;
            return 0;
        }
        for (int i = 0; i < count; ++i)
            if (os_sync_wake_by_address_any(uaddr, sizeof *uaddr, OS_SYNC_WAKE_BY_ADDRESS_NONE))
                return errno == ENOENT ? 0 : errno;
        return 0;
    }
#endif
#if SE_COMPAT_NEED_ULOCK
    {
        uint32_t op = SE_COMPAT_UL_COMPARE_AND_WAIT | SE_COMPAT_ULF_NO_ERRNO;
        if (count == INT32_MAX) {
            int rc = __ulock_wake(op | SE_COMPAT_ULF_WAKE_ALL, uaddr, 0);
            return (rc >= 0 || rc == -ENOENT) ? 0 : -rc;
        }
        for (int i = 0; i < count; ++i) {
            int rc = __ulock_wake(op, uaddr, 0);
            if (rc < 0) return rc == -ENOENT ? 0 : -rc;
        }
        return 0;
    }
#endif
#else
    long rc = syscall(SYS_futex, uaddr, FUTEX_WAKE_PRIVATE, count, NULL, NULL, 0);
    if (rc >= 0) return 0;
    int err = errno;
    return err ? err : EINVAL;
#endif
}

/* ------------------------------------------------------------------ */
/* Thread ids, names, thread pointer                                   */
/* ------------------------------------------------------------------ */
/* Darwin thread ids are 64-bit, system-wide, never reused during boot.
 * They fit in 32 bits in practice (the runtime truncates to a Win32
 * DWORD id); the value is NOT usable with kill/setpriority/affinity:
 * per-thread control on Darwin needs the pthread_t or mach port. */
static inline long se_compat_gettid(void) {
#if defined(__APPLE__)
    /* No per-thread cache: this is called from signal handlers (crash
     * report, profiler), where a thread-local variable's first use could
     * allocate, and a cache would keep the parent's id in a forked child.
     * pthread_threadid_np on the current thread only reads its own record. */
    uint64_t id = 0;
    (void)pthread_threadid_np(NULL, &id);
    return (long)id;
#else
    return (long)syscall(SYS_gettid);
#endif
}

static inline int se_compat_thread_name(char *out, size_t cap) {
    if (!cap) return EINVAL;
#if defined(__APPLE__)
    return pthread_getname_np(pthread_self(), out, cap);
#else
    char n[17] = {0};
    if (prctl(PR_GET_NAME, n, 0, 0, 0)) return errno;
    snprintf(out, cap, "%s", n);
    return 0;
#endif
}

/* A cheap unique per-thread word (brlock64.h, region_gates64.h and
 * d3d11/bridge_ptr64.h use __builtin_thread_pointer only as a key). On
 * Darwin arm64 the user TSD base is TPIDRRO_EL0, not TPIDR_EL0, and
 * pthread_self() reads it; never "mrs tpidr_el0" there. */
static inline uintptr_t se_compat_thread_pointer(void) {
#if defined(__APPLE__)
    return (uintptr_t)pthread_self();
#else
    return (uintptr_t)__builtin_thread_pointer();
#endif
}

/* ------------------------------------------------------------------ */
/* CPU affinity and per-thread CPU time (Apple only)                   */
/* ------------------------------------------------------------------ */
#if defined(__APPLE__)
/* iOS has no CPU affinity: an app can't pin a thread to a core or read
 * which cores a thread may use (THREAD_AFFINITY_POLICY is only a grouping
 * hint, ignored on iOS). These stand in for the raw Linux syscalls with
 * the same calling convention (bytes copied or 0 on success, -1 and errno
 * on failure), so callers keep their checks:
 *   get: every thread's "mask" is all the CPUs online (hw.activecpu: the
 *        performance and efficiency cores together), CPUs 0..n-1.
 *   set: checked as Linux checks it (EINVAL if the mask has no online CPU,
 *        EFAULT for a missing mask), then accepted without pinning; a read
 *        back still shows every online CPU, so logs that compare the two
 *        show the request was not applied. The thread's priority and QoS
 *        are not touched: a Linux CPU number says nothing about which kind
 *        of core it is on an iPhone.
 * The tid is ignored (Linux 0 = the caller): it is the same for every
 * thread. The Windows-side SetThreadAffinityMask (thread_misc64.h) never
 * calls these: it only keeps its own 8-CPU book, on every platform. */
static inline unsigned se_compat_cpu_online(void) {
    int n = 0;
    size_t len = sizeof n;
    if (sysctlbyname("hw.activecpu", &n, &len, NULL, 0) || n < 1) {
        long v = sysconf(_SC_NPROCESSORS_ONLN);
        n = v > 0 ? (int)v : 1;
    }
    return (unsigned)n;
}
static inline long se_compat_sched_getaffinity(long tid, size_t size, void *mask) {
    (void)tid;
    unsigned n = se_compat_cpu_online();
    size_t need = ((n + 63u) / 64u) * 8u; /* whole 64-bit words, as Linux reports */
    if (!mask) { errno = EFAULT; return -1; }
    if (size < need || (size & 7u)) { errno = EINVAL; return -1; }
    memset(mask, 0, size);
    unsigned char *b = (unsigned char *)mask;
    for (unsigned i = 0; i < n; ++i) b[i / 8u] |= (unsigned char)(1u << (i % 8u));
    return (long)need;
}
static inline long se_compat_sched_setaffinity(long tid, size_t size, const void *mask) {
    (void)tid;
    if (!mask) { errno = EFAULT; return -1; }
    unsigned n = se_compat_cpu_online();
    const unsigned char *b = (const unsigned char *)mask;
    for (unsigned i = 0; i < n && i / 8u < size; ++i)
        if (b[i / 8u] & (1u << (i % 8u))) return 0; /* accepted, not pinned */
    errno = EINVAL;
    return -1;
}
/* Linux pthread_getcpuclockid gives a clock another thread can read.
 * Darwin's CLOCK_THREAD_CPUTIME_ID only reads the CALLING thread, so a
 * thread that wants to be read by others hands over its mach port.
 * The port gets its own send reference, kept for good: after the thread
 * ends the name stays a dead name (never reused for another thread) and
 * se_compat_thread_cpu_ns returns 0. MACH_PORT_NULL on failure. */
static inline mach_port_t se_compat_thread_cpu_port(void) {
    mach_port_t port = pthread_mach_thread_np(pthread_self());
    if (port == MACH_PORT_NULL) return MACH_PORT_NULL;
    if (mach_port_mod_refs(mach_task_self(), port, MACH_PORT_RIGHT_SEND, 1) != KERN_SUCCESS)
        return MACH_PORT_NULL;
    return port;
}
/* User + system CPU time of a thread of this process, in ns (microsecond
 * steps); 0 when it can't be read (the thread ended, or no port), the
 * same "not available" value a failed clock_gettime gives the callers. */
static inline uint64_t se_compat_thread_cpu_ns(mach_port_t port) {
    if (port == MACH_PORT_NULL) return 0;
    thread_basic_info_data_t info;
    mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
    if (thread_info(port, THREAD_BASIC_INFO, (thread_info_t)&info, &count) != KERN_SUCCESS) return 0;
    uint64_t us = (uint64_t)info.user_time.seconds * 1000000u + (uint64_t)info.user_time.microseconds
                + (uint64_t)info.system_time.seconds * 1000000u + (uint64_t)info.system_time.microseconds;
    return us * 1000u;
}
#endif /* __APPLE__ */

/* ------------------------------------------------------------------ */
/* Timed mutex lock and monotonic condition variables                  */
/* ------------------------------------------------------------------ */
/* abstime is CLOCK_REALTIME, as POSIX pthread_mutex_timedlock. Darwin has
 * no timed lock: trylock with a short, growing sleep (10 us .. 1 ms). */
static inline int se_compat_mutex_timedlock(pthread_mutex_t *m, const struct timespec *abstime) {
#if defined(__APPLE__)
    int64_t deadline = se_compat_ts_ns(abstime), step = 10000;
    for (;;) {
        int rc = pthread_mutex_trylock(m);
        if (rc != EBUSY) return rc;
        int64_t left = deadline - se_compat_now_ns(CLOCK_REALTIME);
        if (left <= 0) return ETIMEDOUT;
        struct timespec ts = se_compat_ns_ts(left < step ? left : step);
        (void)nanosleep(&ts, NULL);
        if (step < 1000000) step *= 2;
    }
#else
    return pthread_mutex_timedlock(m, abstime);
#endif
}

/* Replaces the "pthread_condattr_setclock(CLOCK_MONOTONIC)" init blocks
 * (events.h, mutex64.h, semaphore.h, threads.h, win64.h). Darwin has no
 * condattr clock; waits go through _timedwait_monotonic below, which must
 * replace every pthread_cond_timedwait on such a condition. */
static inline int se_compat_cond_init_monotonic(pthread_cond_t *c) {
#if defined(__APPLE__)
    return pthread_cond_init(c, NULL);
#else
    pthread_condattr_t a;
    int rc = pthread_condattr_init(&a);
    if (rc) return rc;
    rc = pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    if (!rc) rc = pthread_cond_init(c, &a);
    pthread_condattr_destroy(&a);
    return rc;
#endif
}

/* abs_mono: absolute CLOCK_MONOTONIC deadline (the runtime's convention). */
static inline int se_compat_cond_timedwait_monotonic(pthread_cond_t *c, pthread_mutex_t *m,
                                                     const struct timespec *abs_mono) {
#if defined(__APPLE__)
    int64_t left = se_compat_ts_ns(abs_mono) - se_compat_now_ns(CLOCK_MONOTONIC);
    if (left <= 0) return ETIMEDOUT;
    struct timespec rel = se_compat_ns_ts(left);
    return pthread_cond_timedwait_relative_np(c, m, &rel);
#else
    return pthread_cond_timedwait(c, m, abs_mono);
#endif
}

/* ------------------------------------------------------------------ */
/* Fixed-address virtual memory                                        */
/* iOS pages are 16 KiB: every base/len here must be a multiple of     */
/* se_compat_page_size(). The Android runtime assumes 4 KiB in places  */
/* (nt_driver64.h aliasing, memlayout64.h): see REPORT.md.             */
/* ------------------------------------------------------------------ */
static inline size_t se_compat_page_size(void) {
#if defined(__APPLE__)
    return (size_t)vm_page_size;
#else
    return (size_t)sysconf(_SC_PAGESIZE);
#endif
}

#if defined(__APPLE__)
static inline vm_prot_t se_compat_vmprot(int prot) {
    vm_prot_t p = VM_PROT_NONE;
    if (prot & PROT_READ) p |= VM_PROT_READ;
    if (prot & PROT_WRITE) p |= VM_PROT_WRITE;
    /* PROT_EXEC is refused: no JIT on a stock iPhone. */
    return p;
}
#endif

static inline int se_compat_page_aligned(uint64_t v) {
    return (v & (uint64_t)(se_compat_page_size() - 1)) == 0;
}

#if defined(__APPLE__)
/* kern_return_t -> errno, kept distinct so callers can tell them apart. */
static inline int se_compat_kr_errno(kern_return_t kr) {
    switch (kr) {
    case KERN_SUCCESS: return 0;
    case KERN_NO_SPACE: return EEXIST;            /* fixed range overlaps a mapping */
    case KERN_INVALID_ADDRESS: return EFAULT;
    case KERN_INVALID_ARGUMENT: return EINVAL;
    case KERN_PROTECTION_FAILURE: return EACCES;
    case KERN_RESOURCE_SHORTAGE: return ENOMEM;
    default: return ENOMEM;
    }
}
#endif

/* Reserve [base, base+len) as PROT_NONE, failing (EEXIST) instead of
 * replacing anything already mapped: MAP_FIXED_NOREPLACE semantics. As on
 * Linux, a later mprotect(PROT_READ|PROT_WRITE) of any page-aligned part
 * commits it (vm64.h, direct_memory64.c, managed_identity64.c rely on it).
 * Darwin: vm_allocate VM_FLAGS_FIXED (no OVERWRITE) fails with
 * KERN_NO_SPACE on any overlap; only the CURRENT protection is lowered.
 * Setting the maximum to NONE would make every later mprotect fail with
 * EACCES (xnu vm_map_protect: (new_prot & max) != new_prot ->
 * KERN_PROTECTION_FAILURE; bsd/kern/kern_mman.c mprotect -> EACCES). */
static inline int se_compat_reserve_fixed(uint64_t base, uint64_t len) {
    if (!len || !se_compat_page_aligned(base) || !se_compat_page_aligned(len)) return EINVAL;
#if defined(__APPLE__)
    vm_address_t a = (vm_address_t)base;
    kern_return_t kr = vm_allocate(mach_task_self(), &a, (vm_size_t)len, VM_FLAGS_FIXED);
    if (kr != KERN_SUCCESS) return se_compat_kr_errno(kr);
    if (a != base) { (void)vm_deallocate(mach_task_self(), a, (vm_size_t)len); return EEXIST; }
    kr = vm_protect(mach_task_self(), a, (vm_size_t)len, FALSE /* current only */, VM_PROT_NONE);
    if (kr != KERN_SUCCESS) { (void)vm_deallocate(mach_task_self(), a, (vm_size_t)len); return se_compat_kr_errno(kr); }
    return 0;
#else
    void *p = mmap((void *)(uintptr_t)base, (size_t)len, PROT_NONE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) return errno;
    if ((uintptr_t)p != base) { munmap(p, (size_t)len); return EEXIST; } /* kernels < 4.17 ignore the flag */
    return 0;
#endif
}

/* Make [base, base+len) fresh zeroed anonymous memory with prot, replacing
 * what is there (normally our own reservation). base and len must be
 * multiples of se_compat_page_size() (16 KiB on iOS): else EINVAL. */
static inline int se_compat_map_fixed(uint64_t base, uint64_t len, int prot) {
    if (!len || !se_compat_page_aligned(base) || !se_compat_page_aligned(len)) return EINVAL;
#if defined(__APPLE__)
    if (prot & PROT_EXEC) return EPERM;
#endif
    void *p = mmap((void *)(uintptr_t)base, (size_t)len, prot,
                   MAP_PRIVATE | MAP_ANON | MAP_FIXED
#if !defined(__APPLE__)
                   | MAP_NORESERVE
#endif
                   , -1, 0);
    return p == MAP_FAILED ? errno : 0;
}

/* Linux madvise(MADV_DONTNEED) on private anonymous memory frees the pages
 * and reads back zeros (heap64.h:238, vm64.h:212, direct_memory64.c:49 rely
 * on that). Darwin MADV_DONTNEED / MADV_FREE keep the old bytes: map fresh
 * zero pages over the range instead (same address, same protection).
 * The engine discards at 4 KiB granularity; iOS pages are 16 KiB. Only the
 * whole host pages inside [addr, addr+len) are replaced; the partial head
 * and tail are zeroed with memset, so they must be writable NOW: prot must
 * include PROT_WRITE when the range is not host-page aligned (else EACCES,
 * nothing changed). Call it before any protection drop (vm64.h:209 does
 * mprotect(PROT_NONE) first: reorder on Darwin). mprotect of a sub-page
 * range to PROT_NONE also covers live neighbours: the shim can't fix that
 * (see REPORT.md, host-page region model).
 * Only for private anonymous ranges: an alias made by se_compat_alias
 * would be split. NOT for file views: file_fast64.h:134,142 madvise
 * MADV_DONTNEED on read-only MAP_PRIVATE file mappings as a page-cache
 * hint; keep those as plain madvise (harmless hint on Darwin). */
static inline int se_compat_discard_zero(void *addr, size_t len, int prot) {
    if (!len) return 0;
    uint64_t ps = (uint64_t)se_compat_page_size();
    uint64_t lo = (uint64_t)(uintptr_t)addr, hi = lo + (uint64_t)len;
    if (hi < lo) return EINVAL;
    uint64_t mlo = (lo + ps - 1) & ~(ps - 1), mhi = hi & ~(ps - 1);
    int partial = !(mlo < mhi) || mlo != lo || mhi != hi;
    if (partial && !(prot & PROT_WRITE)) return EACCES;
    if (mlo < mhi) {
#if defined(__APPLE__)
        int rc = se_compat_map_fixed(mlo, mhi - mlo, prot);
#else
        int rc = madvise((void *)(uintptr_t)mlo, (size_t)(mhi - mlo), MADV_DONTNEED) ? errno : 0;
#endif
        if (rc) return rc;
        if (lo < mlo) memset((void *)(uintptr_t)lo, 0, (size_t)(mlo - lo));
        if (mhi < hi) memset((void *)(uintptr_t)mhi, 0, (size_t)(hi - mhi));
    } else {
        memset(addr, 0, len); /* within one or two host pages, no whole page */
    }
    return 0;
}

/* Make guest [gbase, gbase+len) another view of the same pages as host
 * [hbase, hbase+len), keeping the host contents: what nt_driver64.h's
 * se64_nt_alias64 does with memfd + two MAP_SHARED|MAP_FIXED mappings.
 * gbase, hbase and len must all be multiples of se_compat_page_size()
 * (16 KiB on iOS), else EINVAL: rounding out would expose or replace up to
 * a page of neighbouring memory. nt_driver64.h:247-249 checks only 4 KiB
 * congruence; on Darwin it must require (host & (ps-1)) == (base & (ps-1))
 * and fall back to the copy path (or a page-aligned host buffer) otherwise.
 * replace: nonzero = replace what is at gbase (our own reservation, the
 * MAP_FIXED cases); zero = MAP_FIXED_NOREPLACE: EEXIST if anything is
 * mapped there (nt_driver64.h:270-273), nothing touched.
 * Darwin: vm_remap with copy=FALSE shares the host's memory object at
 * gbase (VM_FLAGS_OVERWRITE only with replace). The host range stays where
 * it is: no copy and no second fd are needed. */
static inline int se_compat_alias(uint64_t gbase, uint64_t hbase, uint64_t len, int replace) {
    if (!len || !se_compat_page_aligned(gbase) || !se_compat_page_aligned(hbase) ||
        !se_compat_page_aligned(len)) return EINVAL;
#if defined(__APPLE__)
    vm_address_t g = (vm_address_t)gbase;
    vm_prot_t cur = VM_PROT_NONE, max = VM_PROT_NONE;
    kern_return_t kr = vm_remap(mach_task_self(), &g, (vm_size_t)len, 0,
                                VM_FLAGS_FIXED | (replace ? VM_FLAGS_OVERWRITE : 0),
                                mach_task_self(), (vm_address_t)hbase,
                                FALSE /* share, not copy */, &cur, &max, VM_INHERIT_NONE);
    if (kr != KERN_SUCCESS) return se_compat_kr_errno(kr);
    if (g != gbase) { (void)vm_deallocate(mach_task_self(), g, (vm_size_t)len); return EEXIST; }
    return 0;
#else
    int fd = (int)syscall(SYS_memfd_create, "se64alias", MFD_CLOEXEC);
    if (fd < 0) return errno;
    int rc = 0;
    void *tmp = MAP_FAILED, *g = MAP_FAILED, *h = MAP_FAILED;
    if (ftruncate(fd, (off_t)len)) { rc = errno; goto out; }
    tmp = mmap(NULL, (size_t)len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (tmp == MAP_FAILED) { rc = errno; goto out; }
    memcpy(tmp, (const void *)(uintptr_t)hbase, (size_t)len);
    g = mmap((void *)(uintptr_t)gbase, (size_t)len, PROT_READ | PROT_WRITE,
             MAP_SHARED | (replace ? MAP_FIXED : MAP_FIXED_NOREPLACE), fd, 0);
    if (g == MAP_FAILED) { rc = errno; goto out; }
    if ((uintptr_t)g != gbase) { munmap(g, (size_t)len); rc = EEXIST; goto out; } /* < 4.17 */
    h = mmap((void *)(uintptr_t)hbase, (size_t)len, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0);
    if (h == MAP_FAILED) { rc = errno; munmap(g, (size_t)len); }
out:
    if (tmp != MAP_FAILED) munmap(tmp, (size_t)len);
    close(fd);
    return rc;
#endif
}

/* The mapping that contains addr, or the next one above it: start, end
 * and PROT_* bits. 0 on success, ENOENT if nothing is at or above addr.
 * Replaces /proc/self/maps scans (memlayout64.h, managed_identity64.c,
 * d3d11/map_chunks64.h, nt_mnfix64.h). */
static inline int se_compat_region_query(uint64_t addr, uint64_t *start, uint64_t *end, int *prot) {
#if defined(__APPLE__)
    vm_address_t a = (vm_address_t)addr;
    vm_size_t size = 0;
    natural_t depth = 0;
    vm_region_submap_info_data_64_t info;
    for (;;) {
        mach_msg_type_number_t count = VM_REGION_SUBMAP_INFO_COUNT_64;
        kern_return_t kr = vm_region_recurse_64(mach_task_self(), &a, &size, &depth,
                                                (vm_region_recurse_info_t)&info, &count);
        if (kr != KERN_SUCCESS) return ENOENT;
        if (info.is_submap) { ++depth; continue; }
        break;
    }
    *start = a; *end = a + size;
    *prot = ((info.protection & VM_PROT_READ) ? PROT_READ : 0) |
            ((info.protection & VM_PROT_WRITE) ? PROT_WRITE : 0) |
            ((info.protection & VM_PROT_EXECUTE) ? PROT_EXEC : 0);
    return 0;
#else
    FILE *f = fopen("/proc/self/maps", "re");
    if (!f) return errno;
    char line[512];
    int rc = ENOENT;
    while (fgets(line, sizeof line, f)) {
        unsigned long long lo, hi; char p[5] = {0};
        if (sscanf(line, "%llx-%llx %4s", &lo, &hi, p) != 3) continue;
        if (hi <= addr) continue;
        *start = lo; *end = hi;
        *prot = (p[0] == 'r' ? PROT_READ : 0) | (p[1] == 'w' ? PROT_WRITE : 0) | (p[2] == 'x' ? PROT_EXEC : 0);
        rc = 0;
        break;
    }
    fclose(f);
    return rc;
#endif
}

/* Physical footprint (what iOS's memory limit counts) and, on iOS, the
 * bytes left before the app is killed (0 if unknown). Replaces
 * /proc/self/status and /proc/meminfo reads (android_perf64.c,
 * memory_status.h). */
static inline int se_compat_footprint_bytes(uint64_t *footprint, uint64_t *available) {
    *footprint = 0; *available = 0;
#if defined(__APPLE__)
    task_vm_info_data_t vi;
    mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vi, &n) != KERN_SUCCESS) return EIO;
    *footprint = vi.phys_footprint;
#if defined(SE_COMPAT_HAVE_OS_PROC) && TARGET_OS_IPHONE
    if (__builtin_available(iOS 13.0, *)) *available = (uint64_t)os_proc_available_memory();
#endif
    return 0;
#else
    FILE *f = fopen("/proc/self/status", "re");
    if (!f) return errno;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        unsigned long long kb;
        if (sscanf(line, "VmRSS: %llu kB", &kb) == 1) { *footprint = kb * 1024u; break; }
    }
    fclose(f);
    return 0;
#endif
}

/* ------------------------------------------------------------------ */
/* Files and randomness                                                */
/* ------------------------------------------------------------------ */
/* rename without replacing an existing target. EEXIST if it exists. */
static inline int se_compat_rename_noreplace(int odir, const char *old, int ndir, const char *neu) {
#if defined(__APPLE__)
    return renameatx_np(odir, old, ndir, neu, RENAME_EXCL) ? errno : 0;
#elif defined(SYS_renameat2)
    return syscall(SYS_renameat2, odir, old, ndir, neu, 1u /* RENAME_NOREPLACE */) ? errno : 0;
#else
    return ENOSYS;
#endif
}

/* The path of an open fd (readlink("/proc/self/fd/N") on Linux). out must
 * hold at least PATH_MAX (1024 on Darwin) bytes for F_GETPATH. */
static inline int se_compat_fd_path(int fd, char *out, size_t cap) {
#if defined(__APPLE__)
    if (cap < 1024) return ERANGE;
    return fcntl(fd, F_GETPATH, out) == -1 ? errno : 0;
#else
    char link[64];
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    ssize_t n = readlink(link, out, cap - 1);
    if (n < 0) return errno;
    out[n] = 0;
    return 0;
#endif
}

static inline int se_compat_random(void *buf, size_t len) {
#if defined(__APPLE__)
    arc4random_buf(buf, len); /* cannot fail; getentropy() caps at 256 bytes */
    return 0;
#else
    uint8_t *p = (uint8_t *)buf;
    while (len) {
        long n = syscall(SYS_getrandom, p, len, 0);
        if (n < 0) { if (errno == EINTR) continue; return errno; }
        p += n; len -= (size_t)n;
    }
    return 0;
#endif
}

/* ------------------------------------------------------------------ */
/* Signal context register access (SIGSEGV/SIGBUS handlers)            */
/* Darwin: ucontext_t.uc_mcontext is a POINTER to __darwin_mcontext64; */
/* arm64 registers are __ss.__x[0..28], __fp (x29), __lr (x30), __sp,  */
/* __pc. On iOS a fault on mapped-but-protected memory usually arrives */
/* as SIGBUS, an unmapped one as SIGSEGV: install handlers for both.   */
/* A debugger sees EXC_BAD_ACCESS first (Xcode: "process handle").     */
/* ------------------------------------------------------------------ */
static inline uintptr_t se_compat_uc_pc(void *raw) {
    ucontext_t *u = (ucontext_t *)raw;
#if defined(__APPLE__) && defined(__aarch64__)
#if defined(__darwin_arm_thread_state64_get_pc)
    return (uintptr_t)__darwin_arm_thread_state64_get_pc(u->uc_mcontext->__ss);
#elif defined(SE_COMPAT_OPAQUE_TS)
#error "opaque arm64 thread state without accessor macros: build with __DARWIN_C_LEVEL >= __DARWIN_C_FULL"
#else
    return (uintptr_t)u->uc_mcontext->__ss.__pc;
#endif
#elif defined(__APPLE__) && defined(__x86_64__)
    return (uintptr_t)u->uc_mcontext->__ss.__rip;
#elif defined(__aarch64__)
    return (uintptr_t)u->uc_mcontext.pc;
#else
    return (uintptr_t)u->uc_mcontext.gregs[REG_RIP];
#endif
}

static inline void se_compat_uc_set_pc(void *raw, uintptr_t pc) {
    ucontext_t *u = (ucontext_t *)raw;
#if defined(__APPLE__) && defined(__aarch64__)
#if defined(__darwin_arm_thread_state64_set_pc_fptr)
    /* Plain arm64 (third-party iOS apps): a plain assignment. arm64e: the
     * macro authenticates its argument as a function pointer and re-signs
     * it, so a raw address must be signed first or the pc is poisoned. */
#if defined(SE_COMPAT_PTRAUTH)
    __darwin_arm_thread_state64_set_pc_fptr(u->uc_mcontext->__ss,
        ptrauth_sign_unauthenticated((void *)pc, ptrauth_key_function_pointer, 0));
#else
    __darwin_arm_thread_state64_set_pc_fptr(u->uc_mcontext->__ss, (void *)pc);
#endif
#elif defined(SE_COMPAT_OPAQUE_TS)
#error "opaque arm64 thread state without accessor macros: build with __DARWIN_C_LEVEL >= __DARWIN_C_FULL"
#else
    u->uc_mcontext->__ss.__pc = (uint64_t)pc;
#endif
#elif defined(__APPLE__) && defined(__x86_64__)
    u->uc_mcontext->__ss.__rip = (uint64_t)pc;
#elif defined(__aarch64__)
    u->uc_mcontext.pc = pc;
#else
    u->uc_mcontext.gregs[REG_RIP] = (greg_t)pc;
#endif
}

/* aarch64 general register i (0..30); NULL if unsupported (x86_64; and
 * x29/x30 on arm64e, whose fp/lr are signed opaque fields: use
 * __darwin_arm_thread_state64_get_fp/_get_lr there). */
static inline uint64_t *se_compat_uc_reg(void *raw, unsigned i) {
    ucontext_t *u = (ucontext_t *)raw;
#if defined(__APPLE__) && defined(__aarch64__)
    if (i < 29) return (uint64_t *)&u->uc_mcontext->__ss.__x[i];
#if defined(SE_COMPAT_OPAQUE_TS)
    return NULL; /* x29/x30 are __opaque_fp/__opaque_lr: no writable uint64_t* */
#else
    if (i == 29) return (uint64_t *)&u->uc_mcontext->__ss.__fp;
    if (i == 30) return (uint64_t *)&u->uc_mcontext->__ss.__lr;
    return NULL;
#endif
#elif !defined(__APPLE__) && defined(__aarch64__)
    return i < 31 ? (uint64_t *)&u->uc_mcontext.regs[i] : NULL;
#else
    (void)u; (void)i;
    return NULL;
#endif
}

static inline uintptr_t se_compat_uc_sp(void *raw) {
    ucontext_t *u = (ucontext_t *)raw;
#if defined(__APPLE__) && defined(__aarch64__)
#if defined(__darwin_arm_thread_state64_get_sp)
    return (uintptr_t)__darwin_arm_thread_state64_get_sp(u->uc_mcontext->__ss);
#elif defined(SE_COMPAT_OPAQUE_TS)
#error "opaque arm64 thread state without accessor macros: build with __DARWIN_C_LEVEL >= __DARWIN_C_FULL"
#else
    return (uintptr_t)u->uc_mcontext->__ss.__sp;
#endif
#elif defined(__APPLE__) && defined(__x86_64__)
    return (uintptr_t)u->uc_mcontext->__ss.__rsp;
#elif defined(__aarch64__)
    return (uintptr_t)u->uc_mcontext.sp;
#else
    return (uintptr_t)u->uc_mcontext.gregs[REG_RSP];
#endif
}

#ifdef __cplusplus
}
#endif
#endif /* SE64_IOS_COMPAT64_H */
