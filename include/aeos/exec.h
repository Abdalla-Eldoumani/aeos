/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/exec.h
 * Description: Loading a program from a file and running it in user mode
 * ============================================================================ */

#ifndef AEOS_EXEC_H
#define AEOS_EXEC_H

#include <aeos/types.h>

/* What elf_exec_file returns when the program didn't end by itself. */
#define EXEC_NOT_LOADED  -1
#define EXEC_FAULTED     -2     /* it touched memory it can't, or the like */
#define EXEC_KILLED      -3     /* Ctrl+C, or kill */

/**
 * Load a static AArch64 ELF file, run it as a thread in user mode and wait for
 * it to end. Ctrl+C ends it early.
 *
 * Returns its exit status (0 to 255) or one of the codes above. One program runs
 * at a time, because there is one user window. A second call is refused.
 */
int elf_exec_file(const char *path);

/**
 * End the calling program with this status. For the exit system call and for
 * faults.
 */
void exec_exit(int status) __attribute__((noreturn));

#endif /* AEOS_EXEC_H */
