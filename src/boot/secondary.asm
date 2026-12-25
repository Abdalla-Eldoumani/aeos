/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/boot/secondary.asm
 * Description: Where cores 1 to 3 start
 *
 * PSCI starts each core here with the MMU off and the top of its stack in x0.
 * The BSS and the page tables are ready and in use by core 0 by then, so this
 * must not touch them.
 * ============================================================================ */

    .section .text.boot
    .global secondary_entry

secondary_entry:
    mov x20, x0

    mrs x0, CurrentEL
    and x0, x0, #0xC
    lsr x0, x0, #2
    cmp x0, #2
    b.ne sec_el1

    /* Started in EL2: drop to EL1 the way boot.asm does. The timer offset is per
     * core, so it has to be cleared here too. */
    mov x0, #(1 << 31)          /* EL1 runs AArch64 */
    orr x0, x0, #(1 << 1)
    msr hcr_el2, x0
    msr cntvoff_el2, xzr
    mov x0, #3
    msr cnthctl_el2, x0         /* EL1 may use the timers */
    msr cptr_el2, xzr
    isb

    mov x0, #0x3c5              /* EL1h, interrupts masked */
    msr spsr_el2, x0
    adr x0, sec_el1
    msr elr_el2, x0
    eret

sec_el1:
    msr spsel, #1
    isb
    mov sp, x20
    bl secondary_main

sec_halt:
    wfi
    b sec_halt

/* ============================================================================
 * End of secondary.asm
 * ============================================================================ */
