/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: tests/user/user.ld
 * Description: Link script for the user programs: one read-only, executable
 *              segment at the start of the user window
 * ============================================================================ */

ENTRY(_start)
PHDRS { load PT_LOAD FLAGS(5); }    /* readable and executable */
SECTIONS {
    . = 0x80000000;
    .text : { *(.text*) *(.rodata*) } :load
    /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
