/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/stack_guard.c
 * Description: Notices when a kernel stack has overflowed
 * ============================================================================ */

#include <aeos/stack_guard.h>
#include <aeos/kprintf.h>
#include <aeos/panic.h>
#include <aeos/string.h>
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

    char what[64];
    char where[96] = "";
    snprintf(what, sizeof(what), "Stack overflow in thread %s", proc->name);
    if (pc != 0) {
        symbol_lookup(pc, where, sizeof(where));
    }
    klog_fatal("%s %s", what, where);
    panic(what, where);
}

/* ============================================================================
 * End of stack_guard.c
 * ============================================================================ */
