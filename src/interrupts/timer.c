/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/interrupts/timer.c
 * Description: ARM Generic Timer: the 100 Hz tick and the clock
 * ============================================================================ */

#include <aeos/timer.h>
#include <aeos/interrupts.h>
#include <aeos/gic.h>
#include <aeos/kprintf.h>
#include <aeos/types.h>
#include <aeos/scheduler.h>
#include <aeos/stack_guard.h>

/* The virtual timer's interrupt on the QEMU virt board. */
#define TIMER_IRQ 27

static struct {
    uint64_t ticks;
    uint64_t next;          /* counter value the next tick is due at */
    uint64_t interval;      /* counts between ticks */
} timer;

static inline uint64_t counter(void)
{
    uint64_t val;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(val));
    return val;
}

static inline uint64_t counter_frequency(void)
{
    uint64_t val;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(val));
    return val;
}

static inline void set_alarm(uint64_t when)
{
    __asm__ volatile("msr cntv_cval_el0, %0\n isb" : : "r"(when));
}

static void timer_irq_handler(void)
{
    uint32_t due = 0;

    /* More than one when the host was busy and didn't run us for a while. */
    do {
        timer.next += timer.interval;
        due++;
    } while (counter() >= timer.next);
    timer.ticks += due;
    set_alarm(timer.next);      /* also clears the interrupt */

    stack_guard_check(process_current(), 0);
    scheduler_tick(due);
}

void timer_init(void)
{
    timer.interval = counter_frequency() / TIMER_FREQ_HZ;
    timer.next = counter() + timer.interval;

    irq_register_handler(TIMER_IRQ, timer_irq_handler);
    gic_enable_irq(TIMER_IRQ);

    set_alarm(timer.next);
    __asm__ volatile("msr cntv_ctl_el0, %0\n isb" : : "r"(1UL));

    klog_info("Timer: %u Hz tick from a %u Hz counter",
              TIMER_FREQ_HZ, (uint32_t)counter_frequency());
}

uint64_t timer_get_ticks(void)
{
    return timer.ticks;
}

uint64_t timer_get_uptime_ms(void)
{
    return counter() * 1000 / counter_frequency();
}

uint64_t timer_get_uptime_sec(void)
{
    return counter() / counter_frequency();
}

void timer_delay_ms(uint32_t ms)
{
    uint64_t end = counter() + counter_frequency() * ms / 1000;
    while (counter() < end) {
    }
}

/* ============================================================================
 * End of timer.c
 * ============================================================================ */
