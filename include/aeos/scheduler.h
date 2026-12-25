/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/scheduler.h
 * Description: Preemptive round-robin scheduler for core 0
 * ============================================================================ */

#ifndef AEOS_SCHEDULER_H
#define AEOS_SCHEDULER_H

#include <aeos/process.h>

/**
 * Turn the code that is running into the first thread, "main", and start the
 * idle thread. Until this has run there is no process_current().
 */
void scheduler_init(void);

/**
 * Queue a thread to run.
 */
void scheduler_add_process(process_t *proc);

/**
 * Take a thread that is not running off whichever list it is on.
 */
void scheduler_remove_process(process_t *proc);

/**
 * Let the next thread run and come back when it is this one's turn again.
 */
void yield(void);

/**
 * Give up the CPU for ms milliseconds, rounded up to whole 10 ms ticks. The
 * first tick can come at once, so sleep_ms(10) waits up to 10 ms.
 */
void sleep_ms(uint32_t ms);

/**
 * Called by the timer interrupt 100 times a second, with how many ticks have
 * passed since the last call. It wakes sleepers and takes the CPU from a thread
 * whose time slice is over.
 */
void scheduler_tick(uint32_t ticks);

/**
 * End the calling thread. process_exit is the one to call.
 */
void scheduler_exit(void) __attribute__((noreturn));

typedef struct {
    uint64_t ready;                 /* threads waiting for the CPU */
    uint64_t context_switches;
    uint64_t idle_ms;               /* time with nothing to run */
} scheduler_stats_t;

void scheduler_get_stats(scheduler_stats_t *stats);

#endif /* AEOS_SCHEDULER_H */
