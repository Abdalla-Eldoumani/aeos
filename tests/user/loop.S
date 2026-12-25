/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: tests/user/loop.S
 * Description: User program: loops for ever without a system call
 * ============================================================================ */

    .section .text
    .globl _start
_start:
    mov   x8, #1            // write(1, msg, length)
    mov   x0, #1
    adr   x1, msg
    mov   x2, #(end - msg)
    svc   #0

1:  b     1b

msg:
    .ascii "looping for ever, Ctrl+C ends me\n"
end:
