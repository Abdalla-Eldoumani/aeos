/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/pl031.h
 * Description: PrimeCell PL031 RTC driver interface
 * ============================================================================ */

#ifndef AEOS_PL031_H
#define AEOS_PL031_H

#include <aeos/types.h>

/* On the QEMU virt board */
#define PL031_BASE 0x09010000UL

/* The seconds since 1970 on the host's clock. With -rtc base=localtime they are
 * in the host's timezone, and otherwise in UTC. */
#define PL031_DR   0x00

/**
 * Log the time.
 */
void pl031_init(void);

uint32_t pl031_now_seconds(void);

/**
 * Write the time of day as HH:MM:SS. buf needs 9 bytes, and a shorter one gets an
 * empty string.
 */
void pl031_format_hms(uint32_t secs, char *buf, uint32_t buf_size);

#endif /* AEOS_PL031_H */
