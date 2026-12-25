/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: tests/user/crash.S
 * Description: User program: reads address 0, which the kernel should survive
 * ============================================================================ */

    .section .text
    .globl _start
_start:
    mov   x8, #1            // write(1, msg, length)
    mov   x0, #1
    adr   x1, msg
    mov   x2, #(end - msg)
    svc   #0

    mov   x0, #0
    ldr   x1, [x0]

    mov   x8, #0            // exit(0), if nothing stopped it
    svc   #0

msg:
    .ascii "about to read address 0\n"
end:
