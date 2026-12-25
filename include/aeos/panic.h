/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/panic.h
 * Description: What the kernel does when it can't go on
 * ============================================================================ */

#ifndef AEOS_PANIC_H
#define AEOS_PANIC_H

/**
 * Save the log on the host, put what and where on the display if there is one,
 * and stop. The serial port should have the details already.
 */
void panic(const char *what, const char *where) __attribute__((noreturn));

#endif /* AEOS_PANIC_H */
