/* ios_select64.h: one name for each Linux-only thread, wait and clock call
 * the game process makes, so a call site can stay a single line.
 *
 * On Linux and Android every macro below expands to exactly the call the
 * site made before (the #else branch), so those builds compile the same
 * code as before. On Apple (iOS) it expands to the replacement in
 * ios_compat64.h. Nothing else is included on Linux.
 *
 * Used for:
 *   SE64_OS_GETTID()            syscall(SYS_gettid): a thread id for logs,
 *                               Win32 thread ids and per-thread records.
 *                               On Apple a 64-bit system-wide id; it is not
 *                               a pid, so never pass it to kill, setpriority
 *                               or affinity calls.
 *   SE64_OS_LIBC_GETTID()       gettid() (the libc wrapper), same as above.
 *   SE64_OS_CLOCK_BOOTTIME      CLOCK_BOOTTIME (a clock that counts device
 *                               sleep). On Apple CLOCK_MONOTONIC, which also
 *                               counts sleep there.
 *   SE64_OS_CONDATTR_SETCLOCK_MONOTONIC(attr)
 *                               pthread_condattr_setclock(attr, CLOCK_MONOTONIC).
 *                               Apple has no condition clock: a no-op that
 *                               succeeds, and every timed wait on such a
 *                               condition must use the macro below.
 *   SE64_OS_COND_TIMEDWAIT_MONOTONIC(cond, mutex, abs)
 *                               pthread_cond_timedwait with an absolute
 *                               CLOCK_MONOTONIC deadline. On Apple the time
 *                               left is waited with the relative wait.
 *   SE64_OS_CLOCK_NANOSLEEP(clock, flags, req, rem)
 *                               clock_nanosleep (returns 0 or an error
 *                               number, never -1). Apple has none.
 *   SE64_OS_MUTEX_TIMEDLOCK(mutex, abs)
 *                               pthread_mutex_timedlock (CLOCK_REALTIME
 *                               deadline). Apple has none.
 *   SE64_OS_SCHED_GETAFFINITY(tid, size, mask)
 *   SE64_OS_SCHED_SETAFFINITY(tid, size, mask)
 *                               syscall(SYS_sched_get/setaffinity, ...): bytes
 *                               copied or 0, -1 and errno. iOS has no
 *                               affinity: get reports every online CPU, set
 *                               is checked and accepted without pinning
 *                               (ios_compat64.h says exactly what happens).
 */
#ifndef SE64_IOS_SELECT64_H
#define SE64_IOS_SELECT64_H

#if defined(__APPLE__)
#include "ios_compat64.h"
#define SE64_OS_GETTID() se_compat_gettid()
#define SE64_OS_LIBC_GETTID() se_compat_gettid()
#define SE64_OS_CLOCK_BOOTTIME SE_COMPAT_CLOCK_BOOTTIME
#define SE64_OS_CONDATTR_SETCLOCK_MONOTONIC(attr) ((void)(attr), 0)
#define SE64_OS_COND_TIMEDWAIT_MONOTONIC(cond, mutex, abs) se_compat_cond_timedwait_monotonic(cond, mutex, abs)
#define SE64_OS_CLOCK_NANOSLEEP(clock, flags, req, rem) se_compat_clock_nanosleep(clock, flags, req, rem)
#define SE64_OS_MUTEX_TIMEDLOCK(mutex, abs) se_compat_mutex_timedlock(mutex, abs)
#define SE64_OS_SCHED_GETAFFINITY(tid, size, mask) se_compat_sched_getaffinity((long)(tid), size, mask)
#define SE64_OS_SCHED_SETAFFINITY(tid, size, mask) se_compat_sched_setaffinity((long)(tid), size, mask)
#else
/* The original Linux/Android calls, unchanged. */
#define SE64_OS_GETTID() syscall(SYS_gettid)
#define SE64_OS_LIBC_GETTID() gettid()
#define SE64_OS_CLOCK_BOOTTIME CLOCK_BOOTTIME
#define SE64_OS_CONDATTR_SETCLOCK_MONOTONIC(attr) pthread_condattr_setclock(attr,CLOCK_MONOTONIC)
#define SE64_OS_COND_TIMEDWAIT_MONOTONIC(cond, mutex, abs) pthread_cond_timedwait(cond,mutex,abs)
#define SE64_OS_CLOCK_NANOSLEEP(clock, flags, req, rem) clock_nanosleep(clock,flags,req,rem)
#define SE64_OS_MUTEX_TIMEDLOCK(mutex, abs) pthread_mutex_timedlock(mutex,abs)
#define SE64_OS_SCHED_GETAFFINITY(tid, size, mask) syscall(SYS_sched_getaffinity,tid,size,mask)
#define SE64_OS_SCHED_SETAFFINITY(tid, size, mask) syscall(SYS_sched_setaffinity,tid,size,mask)
#endif

#endif /* SE64_IOS_SELECT64_H */
