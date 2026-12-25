/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/spinlock.h
 * Description: Spin locks, interrupt masking and the id of this core
 * ============================================================================ */

#ifndef AEOS_SPINLOCK_H
#define AEOS_SPINLOCK_H

#include <aeos/types.h>

typedef struct { volatile uint32_t locked; } spinlock_t;

#define SPINLOCK_INIT { 0 }

/* ARM may reorder ordinary loads and stores around the lock word, so the lock
 * is taken with a load-acquire and dropped with a store-release: nothing in
 * between can move outside. */
static inline void spin_lock(spinlock_t *l) {
    uint32_t tmp, one;
    __asm__ volatile(
        "1: ldaxr   %w0, [%2]\n"
        "   cbnz    %w0, 1b\n"
        "   mov     %w1, #1\n"
        "   stlxr   %w0, %w1, [%2]\n"
        "   cbnz    %w0, 1b\n"        /* another core got there first */
        : "=&r"(tmp), "=&r"(one)
        : "r"(&l->locked)
        : "memory");
}

static inline void spin_unlock(spinlock_t *l) {
    __asm__ volatile("stlr wzr, [%0]" :: "r"(&l->locked) : "memory");
}

/* Takes the lock if it is free. Returns nonzero if it did. */
static inline int spin_trylock(spinlock_t *l) {
    uint32_t cur, one;
    __asm__ volatile(
        "   ldaxr   %w0, [%2]\n"
        "   cbz     %w0, 2f\n"
        "   clrex\n"
        "   b       1f\n"
        "2: mov     %w1, #1\n"
        "   stlxr   %w0, %w1, [%2]\n" /* cur becomes 0 on success */
        "1:\n"
        : "=&r"(cur), "=&r"(one)
        : "r"(&l->locked)
        : "memory");
    return cur == 0;
}

/* Mask interrupts on this core and return the old state for irq_restore, so
 * the pairs nest. */
static inline uint64_t irq_save(void) {
    uint64_t flags;
    __asm__ volatile("mrs %0, daif\n msr daifset, #2" : "=r"(flags) :: "memory");
    return flags;
}

static inline void irq_restore(uint64_t flags) {
    __asm__ volatile("msr daif, %0" :: "r"(flags) : "memory");
}

/* For a lock the timer handler can reach. If a tick landed while the lock was
 * held, the handler would spin on it for ever: the thread that holds it can't
 * run until the handler is done. */
static inline uint64_t spin_lock_irqsave(spinlock_t *l) {
    uint64_t flags = irq_save();
    spin_lock(l);
    return flags;
}

static inline void spin_unlock_irqrestore(spinlock_t *l, uint64_t flags) {
    spin_unlock(l);
    irq_restore(flags);
}

/* 0 on the core that boots, 1 to 3 on the others. */
static inline uint32_t smp_cpu_id(void) {
    uint64_t m;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(m));
    return (uint32_t)(m & 0xFFu);
}

#endif /* AEOS_SPINLOCK_H */
