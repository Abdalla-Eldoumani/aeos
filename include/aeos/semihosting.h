/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/semihosting.h
 * Description: Files on the machine QEMU runs on, through ARM semihosting
 * ============================================================================ */

#ifndef AEOS_SEMIHOSTING_H
#define AEOS_SEMIHOSTING_H

#include <aeos/types.h>

/* Modes for semihost_open. Both are binary, and writing empties the file. */
#define SEMIHOST_OPEN_RB    1
#define SEMIHOST_OPEN_WB    5

/**
 * Find out whether QEMU was started with -semihosting-config enable=on. If not,
 * every call below fails and nothing else changes.
 */
void semihost_init(void);

bool semihost_available(void);

/**
 * Open a file relative to where QEMU was started. Returns a handle, or -1.
 */
int semihost_open(const char *path, int mode);

int semihost_close(int fd);

/**
 * Both return the number of bytes that were not written or read, so 0 is
 * success.
 */
size_t semihost_write(int fd, const void *buf, size_t len);
size_t semihost_read(int fd, void *buf, size_t len);

/**
 * Length of an open file, or -1.
 */
ssize_t semihost_flen(int fd);

/**
 * Make QEMU exit. For the test kernel. smp_power_off works without semihosting.
 */
void semihost_exit(int code) __attribute__((noreturn));

#endif /* AEOS_SEMIHOSTING_H */
