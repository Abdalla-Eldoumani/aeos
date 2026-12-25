/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/proc/scheduler.c
 * Description: Preemptive round-robin scheduler for core 0
 * ============================================================================ */

#include <aeos/scheduler.h>
#include <aeos/kprintf.h>
#include <aeos/spinlock.h>
#include <aeos/stack_guard.h>
#include <aeos/timer.h>
#include <aeos/types.h>
#include <aeos/vfs.h>

/* How many ticks of 10 ms a thread gets before the next one's turn. */
#define TIME_SLICE 10

extern void context_switch(process_t *from, process_t *to);

static struct {
    process_t *current;
    process_t *idle;            /* runs when nothing is ready, never queued */
    process_t *ready_head;
    process_t *ready_tail;
    process_t *sleeping;
    process_t *dead;            /* exited, to be freed by the next thread */
    uint64_t context_switches;
    uint64_t idle_ms;
    uint64_t idle_since;
} scheduler;

/* The timer handler takes this lock too, so hold it with interrupts masked. */
static spinlock_t scheduler_lock = SPINLOCK_INIT;

process_t *process_current(void)
{
    return scheduler.current;
}

static void push_back(process_t *proc)
{
    proc->state = PROCESS_READY;
    proc->time_slice = TIME_SLICE;
    proc->next = NULL;
    if (scheduler.ready_head == NULL) {
        scheduler.ready_head = proc;
    } else {
        scheduler.ready_tail->next = proc;
    }
    scheduler.ready_tail = proc;
}

static void push_front(process_t *proc)
{
    proc->state = PROCESS_READY;
    proc->next = scheduler.ready_head;
    scheduler.ready_head = proc;
    if (scheduler.ready_tail == NULL) {
        scheduler.ready_tail = proc;
    }
}

static process_t *pop_front(void)
{
    process_t *proc = scheduler.ready_head;
    if (proc != NULL) {
        scheduler.ready_head = proc->next;
        if (scheduler.ready_head == NULL) {
            scheduler.ready_tail = NULL;
        }
    }
    return proc;
}

static void free_the_dead(void)
{
    while (scheduler.dead != NULL) {
        process_t *proc = scheduler.dead;
        scheduler.dead = proc->next;
        process_free(proc);
    }
}

/* Hand the CPU to the first ready thread. The caller holds the lock and has
 * already put the current thread on the list it belongs on. The lock is dropped
 * before the switch. Interrupts stay masked until each thread restores its own
 * state, since a tick in the middle would save registers to the wrong PCB. */
static void switch_to_next(void)
{
    process_t *from = scheduler.current;
    process_t *to = pop_front();
    if (to == NULL) {
        to = scheduler.idle;
    }

    if (from == scheduler.idle) {
        from->state = PROCESS_READY;
    }
    to->state = PROCESS_RUNNING;
    scheduler.current = to;

    if (to == from) {
        spin_unlock(&scheduler_lock);
        return;
    }

    if (from == scheduler.idle) {
        scheduler.idle_ms += timer_get_uptime_ms() - scheduler.idle_since;
    } else if (to == scheduler.idle) {
        scheduler.idle_since = timer_get_uptime_ms();
    }
    scheduler.context_switches++;
    spin_unlock(&scheduler_lock);
    stack_guard_check(from, 0);
    context_switch(from, to);

    /* This thread's turn again. A thread can't free the stack it stands on, so
     * whoever runs next does it. */
    free_the_dead();
}

static void idle_loop(void)
{
    while (1) {
        __asm__ volatile("wfi");
    }
}

void scheduler_init(void)
{
    static process_t boot_thread = { .name = "main" };

    process_t *idle = process_new(idle_loop, "idle/cpu0");
    boot_thread.fd_table = vfs_fd_table_create();
    if (idle == NULL || boot_thread.fd_table == NULL) {
        klog_fatal("no memory for the first threads");
        idle_loop();
    }

    boot_thread.stack_base = &__stack_limit;
    boot_thread.state = PROCESS_RUNNING;
    process_register(&boot_thread);
    process_register(idle);

    scheduler.idle = idle;
    scheduler.current = &boot_thread;   /* from here the ticks count */
}

void scheduler_add_process(process_t *proc)
{
    uint64_t flags = spin_lock_irqsave(&scheduler_lock);
    push_back(proc);
    spin_unlock_irqrestore(&scheduler_lock, flags);
}

void scheduler_remove_process(process_t *proc)
{
    uint64_t flags = spin_lock_irqsave(&scheduler_lock);

    process_t *prev = NULL;
    for (process_t *p = scheduler.ready_head; p != NULL; prev = p, p = p->next) {
        if (p != proc) {
            continue;
        }
        if (prev == NULL) {
            scheduler.ready_head = p->next;
        } else {
            prev->next = p->next;
        }
        if (scheduler.ready_tail == p) {
            scheduler.ready_tail = prev;
        }
        break;
    }

    for (process_t **link = &scheduler.sleeping; *link != NULL; link = &(*link)->next) {
        if (*link == proc) {
            *link = proc->next;
            break;
        }
    }

    spin_unlock_irqrestore(&scheduler_lock, flags);
}

void yield(void)
{
    if (scheduler.current == NULL) {
        return;
    }

    uint64_t flags = spin_lock_irqsave(&scheduler_lock);
    push_back(scheduler.current);
    switch_to_next();
    irq_restore(flags);
}

void sleep_ms(uint32_t ms)
{
    uint32_t ticks = (ms * TIMER_FREQ_HZ + 999) / 1000;

    if (scheduler.current == NULL) {
        timer_delay_ms(ms);
        return;
    }

    uint64_t flags = spin_lock_irqsave(&scheduler_lock);
    process_t *self = scheduler.current;
    self->state = PROCESS_BLOCKED;
    self->wake_tick = timer_get_ticks() + ticks;
    self->next = scheduler.sleeping;
    scheduler.sleeping = self;
    switch_to_next();
    irq_restore(flags);
}

void scheduler_exit(void)
{
    spin_lock_irqsave(&scheduler_lock);
    process_t *self = scheduler.current;
    self->state = PROCESS_ZOMBIE;
    self->next = scheduler.dead;
    scheduler.dead = self;
    switch_to_next();
    __builtin_unreachable();
}

void scheduler_tick(uint32_t ticks)
{
    process_t *self = scheduler.current;
    if (self == NULL) {
        return;
    }

    spin_lock(&scheduler_lock);
    self->total_time += ticks;
    self->time_slice -= ticks < self->time_slice ? ticks : self->time_slice;

    /* A thread that wakes up goes first. It slept, so it has had less of the CPU
     * than the ones that never let go of it. */
    process_t *woken = NULL;
    process_t **link = &scheduler.sleeping;
    while (*link != NULL) {
        process_t *p = *link;
        if (p->wake_tick > timer_get_ticks()) {
            link = &p->next;
            continue;
        }
        *link = p->next;
        p->next = woken;
        woken = p;
    }

    if (woken == NULL && (self->time_slice > 0 || scheduler.ready_head == NULL)) {
        spin_unlock(&scheduler_lock);
        return;
    }

    if (self != scheduler.idle) {
        if (self->time_slice > 0) {
            push_front(self);   /* back right after them, with the rest of its slice */
        } else {
            push_back(self);
        }
    }
    while (woken != NULL) {
        process_t *p = woken;
        woken = p->next;
        p->time_slice = TIME_SLICE;
        push_front(p);
    }

    switch_to_next();
}

void scheduler_get_stats(scheduler_stats_t *stats)
{
    uint64_t flags = spin_lock_irqsave(&scheduler_lock);
    stats->ready = 0;
    for (process_t *p = scheduler.ready_head; p != NULL; p = p->next) {
        stats->ready++;
    }
    stats->context_switches = scheduler.context_switches;
    stats->idle_ms = scheduler.idle_ms;
    spin_unlock_irqrestore(&scheduler_lock, flags);
}

/* ============================================================================
 * End of scheduler.c
 * ============================================================================ */
