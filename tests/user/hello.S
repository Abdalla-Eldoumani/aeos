/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: tests/user/hello.S
 * Description: User program: prints a line and ends
 * ============================================================================ */

    .section .text
    .globl _start
_start:
    mov   x8, #1            // write(1, msg, length)
    mov   x0, #1
    adr   x1, msg
    mov   x2, #(end - msg)
    svc   #0

    mov   x8, #0            // exit(0)
    mov   x0, #0
    svc   #0

msg:
    .ascii "hello, EL0!\n"
end:
