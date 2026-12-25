/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/syscall.h
 * Description: System call numbers and the dispatcher
 * ============================================================================ */

#ifndef AEOS_SYSCALL_H
#define AEOS_SYSCALL_H

#include <aeos/types.h>

/* The number goes in x8, the arguments in x0 to x2, then svc #0. The result
 * comes back in x0, and it is -1 for a call that failed. */
#define SYS_EXIT       0   /* exit(status) */
#define SYS_WRITE      1   /* write(fd, buf, len), fd 1 or 2 */
#define SYS_GETPID     3   /* getpid() */
#define SYS_YIELD      4   /* yield() */

#define STDOUT_FILENO  1
#define STDERR_FILENO  2

uint64_t syscall_handler(uint64_t num, uint64_t arg0, uint64_t arg1, uint64_t arg2);

#endif /* AEOS_SYSCALL_H */
