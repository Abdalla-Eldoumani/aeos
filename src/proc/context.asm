/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/proc/context.asm
 * Description: Switching threads, starting them, and going to user mode
 * ============================================================================ */

include(`src/boot/macros.m4')

    .section .text

/* void context_switch(process_t *from, process_t *to)
 *
 * Saves the registers a function call has to preserve, and sp, into from, and
 * loads to's. The ret then goes back to wherever to was when it was switched
 * out. The offsets are process_t's in include/aeos/process.h, which has asserts
 * on them.
 */
    .global context_switch
    .balign 4
context_switch:
    stp x19, x20, [x0, #0x30]
    stp x21, x22, [x0, #0x40]
    stp x23, x24, [x0, #0x50]
    stp x25, x26, [x0, #0x60]
    stp x27, x28, [x0, #0x70]
    stp x29, x30, [x0, #0x80]
    mov x2, sp
    str x2, [x0, #0x90]

    ldp x19, x20, [x1, #0x30]
    ldp x21, x22, [x1, #0x40]
    ldp x23, x24, [x1, #0x50]
    ldp x25, x26, [x1, #0x60]
    ldp x27, x28, [x1, #0x70]
    ldp x29, x30, [x1, #0x80]
    ldr x2, [x1, #0x90]
    mov sp, x2
    ret

/* First code a new thread runs: context_switch "returns" here with the entry
 * point in x19. Interrupts are masked because the switch may have happened in
 * the timer handler. */
    .global thread_start
    .balign 4
thread_start:
    msr daifclr, #3
    blr x19
    bl process_exit

/* void usermode_enter(uint64_t entry, uint64_t user_sp)
 *
 * An interrupt after the first msr would overwrite elr and spsr, so they are
 * masked until the eret, which loads an spsr of 0: user mode, interrupts on.
 * The registers are cleared so the program doesn't start with kernel addresses
 * in them.
 */
    .global usermode_enter
    .balign 4
usermode_enter:
    msr daifset, #2
    msr elr_el1, x0
    msr sp_el0, x1
    msr spsr_el1, xzr
    mov x0, xzr
    mov x1, xzr
    mov x2, xzr
    mov x3, xzr
    mov x4, xzr
    mov x5, xzr
    mov x6, xzr
    mov x7, xzr
    mov x8, xzr
    mov x9, xzr
    mov x10, xzr
    mov x11, xzr
    mov x12, xzr
    mov x13, xzr
    mov x14, xzr
    mov x15, xzr
    mov x16, xzr
    mov x17, xzr
    mov x18, xzr
    mov x19, xzr
    mov x20, xzr
    mov x21, xzr
    mov x22, xzr
    mov x23, xzr
    mov x24, xzr
    mov x25, xzr
    mov x26, xzr
    mov x27, xzr
    mov x28, xzr
    mov x29, xzr
    mov x30, xzr
    eret

/* ============================================================================
 * End of context.asm
 * ============================================================================ */
