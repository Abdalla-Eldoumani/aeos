/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/stack_guard.c
 * Description: Notices when a kernel stack has overflowed
 * ============================================================================ */

#include <aeos/stack_guard.h>
#include <aeos/kprintf.h>
#include <aeos/symbols.h>

bool stack_guard_intact(const void *stack_base)
{
    return *(volatile const uint64_t *)stack_base == STACK_GUARD_MAGIC;
}

void stack_guard_check(const process_t *proc, uint64_t pc)
{
    if (proc == NULL || stack_guard_intact(proc->stack_base)) {
        return;
    }

    __asm__ volatile("msr DAIFSet, #0xF" ::: "memory");
    klog_fatal("stack overflow in thread '%s'", proc->name);
    if (pc != 0) {
        char name[96];
        symbol_lookup(pc, name, sizeof(name));
        klog_fatal("at %p, %s", (void *)pc, name);
    }

    while (1) {
        __asm__ volatile("wfi");
    }
}

/* ============================================================================
 * End of stack_guard.c
 * ============================================================================ */
