/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/proc/usermode.c
 * Description: Exceptions from user programs: system calls and faults
 * ============================================================================ */

#include <aeos/usermode.h>
#include <aeos/exec.h>
#include <aeos/kprintf.h>
#include <aeos/process.h>
#include <aeos/syscall.h>
#include <aeos/types.h>

#define ESR_WRITE   (1u << 6)       /* for a data abort: it was a store */

static void report_fault(uint64_t esr, const cpu_context_t *context)
{
    kprintf("%s stopped: ", process_current()->name);

    switch (exception_class(esr)) {
        case EC_DABT_LOWER:
            kprintf("it can't %s address 0x%llx",
                    (esr & ESR_WRITE) ? "write to" : "read", get_fault_address());
            break;
        case EC_IABT_LOWER:
            kprintf("it can't run code at address 0x%llx", get_fault_address());
            break;
        case 0x07:
            kprintf("it used a floating point register, and those are off");
            break;
        case 0x22:
        case 0x26:
            kprintf("its pc or stack pointer isn't aligned");
            break;
        default:
            kprintf("it used an instruction it isn't allowed to");
            break;
    }
    kprintf(" (pc 0x%llx)\n", context->pc);
}

void handle_el0_sync(uint32_t source, uint32_t type, cpu_context_t *context)
{
    (void)source;
    (void)type;

    /* Interrupts stay masked in here, so a program is never killed halfway
     * through a system call. */
    uint64_t esr = get_exception_syndrome();

    if (exception_class(esr) == EC_SVC64) {
        context->x[0] = syscall_handler(context->x[8], context->x[0],
                                        context->x[1], context->x[2]);
        return;
    }

    report_fault(esr, context);
    exec_exit(EXEC_FAULTED);
}

/* ============================================================================
 * End of usermode.c
 * ============================================================================ */
