/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/interrupts/exceptions.c
 * Description: Exception and interrupt handlers
 * ============================================================================ */

#include <aeos/interrupts.h>
#include <aeos/gic.h>
#include <aeos/kprintf.h>
#include <aeos/lines.h>
#include <aeos/panic.h>
#include <aeos/process.h>
#include <aeos/symbols.h>
#include <aeos/stack_guard.h>
#include <aeos/string.h>
#include <aeos/types.h>

/* hlt #0xF000, the instruction a semihosting call is made with. */
#define HLT_SEMIHOSTING 0xD45E0000u

extern char __text_start[];
extern char __text_end[];

static irq_handler_t irq_handlers[GIC_MAX_IRQ];

uint64_t get_exception_syndrome(void)
{
    uint64_t esr;
    __asm__ volatile("mrs %0, esr_el1" : "=r"(esr));
    return esr;
}

uint64_t get_fault_address(void)
{
    uint64_t far;
    __asm__ volatile("mrs %0, far_el1" : "=r"(far));
    return far;
}

static const char *class_name(uint32_t ec)
{
    switch (ec) {
        case 0x01: return "WFI/WFE";
        case EC_SVC64: return "SVC (AArch64)";
        case EC_IABT_LOWER: return "Instruction Abort (lower EL)";
        case 0x21: return "Instruction Abort (same EL)";
        case 0x22: return "PC Alignment";
        case EC_DABT_LOWER: return "Data Abort (lower EL)";
        case 0x25: return "Data Abort (same EL)";
        case 0x26: return "SP Alignment";
        case 0x3C: return "BRK instruction";
        default: return "Unknown";
    }
}

void handle_exception(uint32_t source, uint32_t type, cpu_context_t *context)
{
    __asm__ volatile("msr DAIFSet, #0xF" ::: "memory");

    /* What's being printed to a window or a pipe would never be seen. */
    kprintf_output_hook = NULL;

    /* A stack that overflowed has nothing left to print a backtrace from. */
    stack_guard_check(process_current(), context->pc);

    uint64_t esr = get_exception_syndrome();
    uint64_t far = get_fault_address();

    kprintf("\n");
    kprintf("======== EXCEPTION ========\n");

    kprintf("Type: ");
    switch (type) {
        case EXC_SYNC: kprintf("Synchronous\n"); break;
        case EXC_IRQ:  kprintf("IRQ\n"); break;
        case EXC_FIQ:  kprintf("FIQ\n"); break;
        case EXC_SERR: kprintf("SError\n"); break;
    }

    kprintf("Source: ");
    switch (source) {
        case EXC_FROM_CURRENT_SP0: kprintf("Current EL (SP0)\n"); break;
        case EXC_FROM_CURRENT_SPX: kprintf("Current EL (SPx)\n"); break;
        case EXC_FROM_LOWER_A64:   kprintf("Lower EL (AArch64)\n"); break;
        case EXC_FROM_LOWER_A32:   kprintf("Lower EL (AArch32)\n"); break;
    }

    const char *class = class_name(exception_class(esr));
    const char *thread = process_current() != NULL ? process_current()->name : "none yet";
    kprintf("Class: %s (0x%x)\n", class, exception_class(esr));
    kprintf("Thread: %s\n", thread);

    kprintf("PC:     %p\n", (void *)context->pc);
    kprintf("SP:     %p\n", (void *)context->sp);
    kprintf("ESR:    %p\n", (void *)esr);
    kprintf("FAR:    %p\n", (void *)far);
    kprintf("PSTATE: %p\n", (void *)context->pstate);

    char pc_name[96];
    char pc_line[64];
    symbol_lookup(context->pc, pc_name, sizeof(pc_name));
    line_lookup(context->pc, pc_line, sizeof(pc_line));
    kprintf("PC sym: %s  %s\n", pc_name, pc_line);

    backtrace(context->x[29]);

    kprintf("===========================\n");
    klog_fatal("Unhandled exception - system halted");

    char what[64];
    char where[128];
    snprintf(what, sizeof(what), "%s, address %p", class, (void *)far);
    snprintf(where, sizeof(where), "in %s (%s), thread %s", pc_name, pc_line, thread);
    panic(what, where);
}

/* Synchronous exceptions from the kernel itself. */
void handle_el1_sync(uint32_t source, uint32_t type, cpu_context_t *context)
{
    /* Without -semihosting-config nobody catches the hlt and it traps here.
     * Return the -1 a failed call returns, and go on after it. */
    if (exception_class(get_exception_syndrome()) == EC_UNKNOWN &&
        context->pc >= (uint64_t)__text_start && context->pc < (uint64_t)__text_end &&
        *(uint32_t *)context->pc == HLT_SEMIHOSTING) {
        context->x[0] = (uint64_t)-1;
        context->pc += 4;
        return;
    }

    handle_exception(source, type, context);
}

void handle_irq(uint32_t source, uint32_t type, cpu_context_t *context)
{
    (void)source;
    (void)type;
    (void)context;

    uint32_t irq = gic_acknowledge_irq();

    /* 1020 to 1023 mean there was nothing to acknowledge. */
    if (irq >= 1020) {
        return;
    }

    /* EOI first: the timer handler may switch threads and not come back here
     * until this one is scheduled again. */
    gic_end_of_irq(irq);

    irq_handler_t handler = irq_handlers[irq];
    if (handler != NULL) {
        handler();
    } else {
        klog_warn("Unhandled IRQ: %u", irq);
    }
}

void irq_register_handler(uint32_t irq, irq_handler_t handler)
{
    if (irq >= GIC_MAX_IRQ) {
        klog_error("Invalid IRQ number: %u", irq);
        return;
    }
    irq_handlers[irq] = handler;
}

void interrupts_init(void)
{
    __asm__ volatile("msr vbar_el1, %0" : : "r"((uint64_t)&exception_vector_table));
    __asm__ volatile("isb");

    klog_info("Vector table at %p", (void *)&exception_vector_table);
}

/* ============================================================================
 * End of exceptions.c
 * ============================================================================ */
