/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/drivers/pl031.c
 * Description: PrimeCell PL031 RTC driver
 * ============================================================================ */

#include <aeos/pl031.h>
#include <aeos/types.h>
#include <aeos/string.h>
#include <aeos/kprintf.h>

#define MMIO_READ(addr) (*(volatile uint32_t *)(addr))

uint32_t pl031_now_seconds(void)
{
    return MMIO_READ(PL031_BASE + PL031_DR);
}

void pl031_format_hms(uint32_t secs, char *buf, uint32_t buf_size)
{
    if (buf_size < 9) {
        if (buf_size > 0) {
            buf[0] = '\0';
        }
        return;
    }
    snprintf(buf, buf_size, "%02u:%02u:%02u", secs / 3600 % 24, secs / 60 % 60, secs % 60);
}

void pl031_init(void)
{
    char now[9];

    pl031_format_hms(pl031_now_seconds(), now, sizeof(now));
    klog_info("Clock: %s", now);
}

/* ============================================================================
 * End of pl031.c
 * ============================================================================ */
