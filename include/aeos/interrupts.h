/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/interrupts.h
 * Description: Exception and interrupt handling
 * ============================================================================ */

#ifndef AEOS_INTERRUPTS_H
#define AEOS_INTERRUPTS_H

#include <aeos/types.h>

/* The two arguments vectors.asm passes to every handler. */
typedef enum {
    EXC_SYNC = 0,
    EXC_IRQ  = 1,
    EXC_FIQ  = 2,
    EXC_SERR = 3
} exception_type_t;

typedef enum {
    EXC_FROM_CURRENT_SP0 = 0,
    EXC_FROM_CURRENT_SPX = 1,   /* the kernel */
    EXC_FROM_LOWER_A64   = 2,   /* a user program */
    EXC_FROM_LOWER_A32   = 3
} exception_source_t;

/* Exception classes, the top bits of ESR_EL1. */
#define EC_UNKNOWN      0x00    /* undefined instruction, or hlt */
#define EC_SVC64        0x15
#define EC_IABT_LOWER   0x20    /* a user program jumped somewhere it can't */
#define EC_DABT_LOWER   0x24    /* a user program touched memory it can't */

/**
 * The registers vectors.asm saves on the stack.
 */
typedef struct {
    uint64_t x[31];
    uint64_t sp;
    uint64_t pc;
    uint64_t pstate;
} cpu_context_t;

typedef void (*irq_handler_t)(void);

/**
 * Install the vector table.
 */
void interrupts_init(void);

/**
 * Unmask interrupts on this core.
 */
void interrupts_enable(void);

/**
 * Call handler for every interrupt with this number.
 */
void irq_register_handler(uint32_t irq, irq_handler_t handler);

/**
 * Why the last exception happened (ESR_EL1), and the address it was about
 * (FAR_EL1).
 */
uint64_t get_exception_syndrome(void);
uint64_t get_fault_address(void);

static inline uint32_t exception_class(uint64_t esr)
{
    return (uint32_t)(esr >> 26) & 0x3F;
}

/**
 * Print the registers and a backtrace, save the log on the host and halt.
 */
void handle_exception(uint32_t source, uint32_t type, cpu_context_t *context);

extern void exception_vector_table(void);

/* How often each vector was taken, by source * 4 + type. */
extern uint64_t exception_counters[16];

#endif /* AEOS_INTERRUPTS_H */
