/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/boot/macros.m4
 * Description: m4 macros for the assembly files
 * ============================================================================ */

/* m4 quotes with ` and ', and comments here have apostrophes in them. */
changequote(`«', `»')

/* ZERO_MEMORY(start, end, temporary): the three are registers */
define(«ZERO_MEMORY», «
    mov $3, xzr
1:  cmp $1, $2
    b.ge 2f
    str $3, [$1], 8
    b 1b
2:
»)

define(«ISB», «isb»)
define(«WFI», «wfi»)

/* ============================================================================
 * End of macros.m4
 * ============================================================================ */
