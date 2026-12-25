/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/usermode.h
 * Description: Going to user mode, and what comes back from it
 * ============================================================================ */

#ifndef AEOS_USERMODE_H
#define AEOS_USERMODE_H

#include <aeos/types.h>
#include <aeos/interrupts.h>

/**
 * Run user code at entry with its stack at user_sp, with interrupts on. The
 * calling thread is the program from here on. It gets back into the kernel
 * through the exception vectors and ends with process_exit.
 */
void usermode_enter(uint64_t entry, uint64_t user_sp) __attribute__((noreturn));

/**
 * Called from the vector for every synchronous exception from user mode. A
 * system call is answered. Anything else is the program's mistake, and ends it.
 */
void handle_el0_sync(uint32_t source, uint32_t type, cpu_context_t *context);

#endif /* AEOS_USERMODE_H */
