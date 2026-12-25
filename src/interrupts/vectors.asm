/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/interrupts/vectors.asm
 * Description: Exception vector table and the entry and exit code around it
 * ============================================================================ */

include(`src/boot/macros.m4')

/* cpu_context_t in include/aeos/interrupts.h: x0 to x30, sp, pc, pstate. */
.set CONTEXT_SIZE, 272

.macro SAVE_CONTEXT
    sub sp, sp, #CONTEXT_SIZE

    stp x0, x1, [sp, #(16 * 0)]
    stp x2, x3, [sp, #(16 * 1)]
    stp x4, x5, [sp, #(16 * 2)]
    stp x6, x7, [sp, #(16 * 3)]
    stp x8, x9, [sp, #(16 * 4)]
    stp x10, x11, [sp, #(16 * 5)]
    stp x12, x13, [sp, #(16 * 6)]
    stp x14, x15, [sp, #(16 * 7)]
    stp x16, x17, [sp, #(16 * 8)]
    stp x18, x19, [sp, #(16 * 9)]
    stp x20, x21, [sp, #(16 * 10)]
    stp x22, x23, [sp, #(16 * 11)]
    stp x24, x25, [sp, #(16 * 12)]
    stp x26, x27, [sp, #(16 * 13)]
    stp x28, x29, [sp, #(16 * 14)]
    str x30, [sp, #240]

    /* sp as it was before the exception, for the panic print */
    add x0, sp, #CONTEXT_SIZE
    str x0, [sp, #248]

    mrs x0, elr_el1
    mrs x1, spsr_el1
    stp x0, x1, [sp, #256]
.endm

.macro RESTORE_CONTEXT
    ldp x0, x1, [sp, #256]
    msr elr_el1, x0
    msr spsr_el1, x1

    ldr x30, [sp, #240]
    ldp x28, x29, [sp, #(16 * 14)]
    ldp x26, x27, [sp, #(16 * 13)]
    ldp x24, x25, [sp, #(16 * 12)]
    ldp x22, x23, [sp, #(16 * 11)]
    ldp x20, x21, [sp, #(16 * 10)]
    ldp x18, x19, [sp, #(16 * 9)]
    ldp x16, x17, [sp, #(16 * 8)]
    ldp x14, x15, [sp, #(16 * 7)]
    ldp x12, x13, [sp, #(16 * 6)]
    ldp x10, x11, [sp, #(16 * 5)]
    ldp x8, x9, [sp, #(16 * 4)]
    ldp x6, x7, [sp, #(16 * 3)]
    ldp x4, x5, [sp, #(16 * 2)]
    ldp x2, x3, [sp, #(16 * 1)]
    ldp x0, x1, [sp, #(16 * 0)]

    add sp, sp, #CONTEXT_SIZE
.endm

/* The body of one vector: save the registers, count the exception for irqinfo,
 * and call func(source, type, context). */
.macro HANDLER name, source, type, func
    .balign 4
\name:
    SAVE_CONTEXT
    adrp x0, exception_counters
    add x0, x0, :lo12:exception_counters
    ldr x1, [x0, #((\source * 4 + \type) * 8)]
    add x1, x1, #1
    str x1, [x0, #((\source * 4 + \type) * 8)]
    mov x0, #\source
    mov x1, #\type
    mov x2, sp
    bl \func
    RESTORE_CONTEXT
    eret
.endm

.macro VECTOR name
    .balign 128
    b \name
.endm

/* ============================================================================
 * The table: 16 slots of 128 bytes, aligned to 2 KB. The bodies are below it,
 * because a body doesn't fit in 128 bytes and one that spills over moves every
 * slot after it.
 * ============================================================================ */

    .section .text.vectors
    .balign 2048
    .global exception_vector_table
exception_vector_table:

    /* This core, on SP_EL0: the kernel never runs like this */
    VECTOR el1_sp0_sync
    VECTOR el1_sp0_irq
    VECTOR el1_sp0_fiq
    VECTOR el1_sp0_serror

    /* This core, in the kernel */
    VECTOR el1_sync
    VECTOR el1_irq
    VECTOR el1_fiq
    VECTOR el1_serror

    /* From a user program */
    VECTOR el0_sync
    VECTOR el0_irq
    VECTOR el0_fiq
    VECTOR el0_serror

    /* From a 32-bit user program: there are none */
    VECTOR el0_32_sync
    VECTOR el0_32_irq
    VECTOR el0_32_fiq
    VECTOR el0_32_serror

    .balign 2048

    HANDLER el1_sp0_sync,   0, 0, handle_exception
    HANDLER el1_sp0_irq,    0, 1, handle_exception
    HANDLER el1_sp0_fiq,    0, 2, handle_exception
    HANDLER el1_sp0_serror, 0, 3, handle_exception

    HANDLER el1_sync,       1, 0, handle_el1_sync
    HANDLER el1_irq,        1, 1, handle_irq
    HANDLER el1_fiq,        1, 2, handle_exception
    HANDLER el1_serror,     1, 3, handle_exception

    HANDLER el0_sync,       2, 0, handle_el0_sync
    HANDLER el0_irq,        2, 1, handle_irq
    HANDLER el0_fiq,        2, 2, handle_exception
    HANDLER el0_serror,     2, 3, handle_exception

    HANDLER el0_32_sync,    3, 0, handle_exception
    HANDLER el0_32_irq,     3, 1, handle_exception
    HANDLER el0_32_fiq,     3, 2, handle_exception
    HANDLER el0_32_serror,  3, 3, handle_exception

/* void interrupts_enable(void) */
    .global interrupts_enable
    .balign 4
interrupts_enable:
    msr daifclr, #3
    ISB
    ret

/* uint64_t exception_counters[16], four types for each of the four sources */
    .section .bss
    .balign 8
    .global exception_counters
exception_counters:
    .skip 16 * 8

/* ============================================================================
 * End of vectors.asm
 * ============================================================================ */
