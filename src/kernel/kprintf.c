/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/kprintf.c
 * Description: Kernel printf and log, and the copy of it kept for crashes
 * ============================================================================ */

#include <stdarg.h>
#include <aeos/kprintf.h>
#include <aeos/spinlock.h>
#include <aeos/string.h>
#include <aeos/types.h>
#include <aeos/uart.h>

kprintf_hook_fn kprintf_output_hook = NULL;

/* The last 4 KB that were printed, wherever they went. The panic path saves them
 * on the host. */
#define KPRINTF_RING_SIZE 4096
static char       kprintf_ring[KPRINTF_RING_SIZE];
static uint32_t   kprintf_ring_pos = 0;
static bool       kprintf_ring_wrapped = false;
static spinlock_t kprintf_ring_lock = SPINLOCK_INIT;

void kprintf_putc(char c)
{
    kprintf_hook_fn hook = kprintf_output_hook;  /* another thread may clear it */

    if (hook != NULL) {
        hook(c);
    } else {
        uart_putc(c);
    }

    uint64_t flags = spin_lock_irqsave(&kprintf_ring_lock);
    kprintf_ring[kprintf_ring_pos++] = c;
    if (kprintf_ring_pos >= KPRINTF_RING_SIZE) {
        kprintf_ring_pos = 0;
        kprintf_ring_wrapped = true;
    }
    spin_unlock_irqrestore(&kprintf_ring_lock, flags);
}

void kprintf_ring_walk(kprintf_ring_sink_fn sink)
{
    /* This runs when the kernel has crashed, maybe while holding the lock. A torn
     * line in the log is better than hanging here and saving nothing. */
    int got = spin_trylock(&kprintf_ring_lock);

    if (kprintf_ring_wrapped) {
        sink(kprintf_ring + kprintf_ring_pos, KPRINTF_RING_SIZE - kprintf_ring_pos);
    }
    if (kprintf_ring_pos > 0) {
        sink(kprintf_ring, kprintf_ring_pos);
    }

    if (got) {
        spin_unlock(&kprintf_ring_lock);
    }
}

#ifdef TEST_BUILD
void kprintf_test_walk_with_lock_held(kprintf_ring_sink_fn sink)
{
    spin_lock(&kprintf_ring_lock);
    kprintf_ring_walk(sink);
    spin_unlock(&kprintf_ring_lock);
}
#endif

static void put(char c, void *unused)
{
    (void)unused;
    kprintf_putc(c);
}

int kprintf(const char *fmt, ...)
{
    va_list args;

    va_start(args, fmt);
    int count = vformat(put, NULL, fmt, args);
    va_end(args);
    return count;
}

void klog(log_level_t level, const char *fmt, ...)
{
    static const char *const prefix[] = {
        [LOG_DEBUG] = "[DEBUG] ",
        [LOG_INFO]  = "[INFO]  ",
        [LOG_WARN]  = "[WARN]  ",
        [LOG_ERROR] = "[ERROR] ",
        [LOG_FATAL] = "[FATAL] ",
    };

    /* The kernel is about to halt, so nobody will read a window or a pipe. */
    if (level == LOG_FATAL) {
        kprintf_output_hook = NULL;
    }

    kprintf("%s", prefix[level]);

    va_list args;
    va_start(args, fmt);
    vformat(put, NULL, fmt, args);
    va_end(args);

    kprintf_putc('\n');
}

/* ============================================================================
 * End of kprintf.c
 * ============================================================================ */
