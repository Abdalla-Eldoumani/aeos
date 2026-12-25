/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/timer.h
 * Description: ARM Generic Timer: the 100 Hz tick and the clock
 * ============================================================================ */

#ifndef AEOS_TIMER_H
#define AEOS_TIMER_H

#include <aeos/types.h>

#define TIMER_FREQ_HZ   100

/**
 * Start the tick. The GIC has to be up. The first tick arrives once interrupts
 * are enabled.
 */
void timer_init(void);

/**
 * Ticks since boot. Each one is an interrupt that was taken.
 */
uint64_t timer_get_ticks(void);

/**
 * Time since boot from the hardware counter, which runs with or without
 * interrupts.
 */
uint64_t timer_get_uptime_ms(void);
uint64_t timer_get_uptime_sec(void);

/**
 * Wait without giving up the CPU. sleep_ms in scheduler.h lets others run.
 */
void timer_delay_ms(uint32_t ms);

#endif /* AEOS_TIMER_H */
