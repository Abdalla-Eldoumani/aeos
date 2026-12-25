/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/gic.h
 * Description: ARM Generic Interrupt Controller (GICv2) driver interface
 * ============================================================================ */

#ifndef AEOS_GIC_H
#define AEOS_GIC_H

#include <aeos/types.h>

/* Where the QEMU virt board has it. */
#define GICD_BASE   0x08000000  /* distributor, one for the machine */
#define GICC_BASE   0x08010000  /* CPU interface, one per core */

#define GIC_MAX_IRQ 1024

/**
 * Set up the distributor and this core's CPU interface, with every interrupt
 * off.
 */
void gic_init(void);

/**
 * Set up only the CPU interface of the core that calls it. The other cores use
 * this one: the distributor is already carrying core 0's timer.
 */
void gic_init_core(void);

void gic_enable_irq(uint32_t irq);

/**
 * Take the interrupt that is waiting and return its number, 1020 or above if
 * there is none.
 */
uint32_t gic_acknowledge_irq(void);

/**
 * Let the next interrupt with this number through.
 */
void gic_end_of_irq(uint32_t irq);

#endif /* AEOS_GIC_H */
