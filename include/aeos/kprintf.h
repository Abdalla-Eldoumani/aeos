/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/kprintf.h
 * Description: Kernel printf interface for formatted output
 * ============================================================================ */

#ifndef AEOS_KPRINTF_H
#define AEOS_KPRINTF_H

#include <aeos/types.h>

/* Log levels for kernel messages */
typedef enum {
    LOG_DEBUG = 0,
    LOG_INFO  = 1,
    LOG_WARN  = 2,
    LOG_ERROR = 3,
    LOG_FATAL = 4
} log_level_t;

/**
 * Print to the serial port, or to wherever kprintf_output_hook sends it. The
 * format is vformat's in string.h.
 */
int kprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/**
 * Print one character the way kprintf does.
 */
void kprintf_putc(char c);

/**
 * Print a line with its level in front.
 */
void klog(log_level_t level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* klog_debug lines are only in the kernel when it's built with DEBUG=1. */
#ifdef DEBUG_ENABLED
#define klog_debug(fmt, ...) klog(LOG_DEBUG, fmt, ##__VA_ARGS__)
#else
#define klog_debug(fmt, ...) do {} while(0)
#endif

#define klog_info(fmt, ...)  klog(LOG_INFO, fmt, ##__VA_ARGS__)
#define klog_warn(fmt, ...)  klog(LOG_WARN, fmt, ##__VA_ARGS__)
#define klog_error(fmt, ...) klog(LOG_ERROR, fmt, ##__VA_ARGS__)
#define klog_fatal(fmt, ...) klog(LOG_FATAL, fmt, ##__VA_ARGS__)

/**
 * When this is set, output goes to it instead of the serial port. A terminal
 * window sets it while a command runs, and so does a pipe in the shell.
 */
typedef void (*kprintf_hook_fn)(char c);
extern kprintf_hook_fn kprintf_output_hook;

/**
 * Hand the last 4 KB of output to sink, oldest first, in one or two pieces.
 */
typedef void (*kprintf_ring_sink_fn)(const char *buf, uint32_t len);
void kprintf_ring_walk(kprintf_ring_sink_fn sink);

#ifdef TEST_BUILD
/* Walks the ring the way a crash inside kprintf would leave it: locked. */
void kprintf_test_walk_with_lock_held(kprintf_ring_sink_fn sink);
#endif

#endif /* AEOS_KPRINTF_H */
