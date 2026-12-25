/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/stack_guard.h
 * Description: Notices when a kernel stack has overflowed
 * ============================================================================ */

#ifndef AEOS_STACK_GUARD_H
#define AEOS_STACK_GUARD_H

#include <aeos/types.h>
#include <aeos/process.h>

/* The word at the bottom of every kernel stack. A stack that grows too far
 * writes over it. boot.asm stores the same value. */
#define STACK_GUARD_MAGIC 0xAE057ACCu

/* Bottom of the stack the kernel boots on, from linker.ld. */
extern uint64_t __stack_limit;

/**
 * Whether the word at the bottom of a stack is still there.
 */
bool stack_guard_intact(const void *stack_base);

/**
 * Halt if this thread has overrun its stack. pc is where it happened, or 0 if
 * there is no faulting instruction to name.
 */
void stack_guard_check(const process_t *proc, uint64_t pc);

#endif /* AEOS_STACK_GUARD_H */
