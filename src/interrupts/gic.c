/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/interrupts/gic.c
 * Description: ARM Generic Interrupt Controller (GICv2) driver for QEMU virt
 * ============================================================================ */

#include <aeos/gic.h>
#include <aeos/kprintf.h>
#include <aeos/types.h>

/* Distributor registers */
#define GICD_CTLR       (GICD_BASE + 0x000)
#define GICD_TYPER      (GICD_BASE + 0x004)
#define GICD_IGROUPR    (GICD_BASE + 0x080)
#define GICD_ISENABLER  (GICD_BASE + 0x100)
#define GICD_ICENABLER  (GICD_BASE + 0x180)
#define GICD_IPRIORITYR (GICD_BASE + 0x400)
#define GICD_ITARGETSR  (GICD_BASE + 0x800)
#define GICD_ICFGR      (GICD_BASE + 0xC00)

/* CPU interface registers */
#define GICC_CTLR   (GICC_BASE + 0x000)
#define GICC_PMR    (GICC_BASE + 0x004)
#define GICC_BPR    (GICC_BASE + 0x008)
#define GICC_IAR    (GICC_BASE + 0x00C)
#define GICC_EOIR   (GICC_BASE + 0x010)

#define GIC_ENABLE_GRP0   (1 << 0)
#define GIC_ENABLE_GRP1   (1 << 1)

#define MMIO_READ(addr)         (*(volatile uint32_t *)(uintptr_t)(addr))
#define MMIO_WRITE(addr, val)   (*(volatile uint32_t *)(uintptr_t)(addr) = (val))

void gic_init(void)
{
    uint32_t num_irqs = ((MMIO_READ(GICD_TYPER) & 0x1F) + 1) * 32;
    uint32_t i;

    MMIO_WRITE(GICD_CTLR, 0);

    /* Everything off, in group 0. A plain read of GICC_IAR returns the number of
     * a group 0 interrupt. For group 1 it returns 1022, and the register that
     * would give the number needs security extensions this GIC doesn't have. */
    for (i = 0; i < num_irqs; i += 32) {
        MMIO_WRITE(GICD_ICENABLER + (i / 32) * 4, 0xFFFFFFFF);
        MMIO_WRITE(GICD_IGROUPR + (i / 32) * 4, 0);
    }

    for (i = 0; i < num_irqs; i += 4) {
        MMIO_WRITE(GICD_IPRIORITYR + i, 0xA0A0A0A0);
    }

    /* Shared interrupts go to core 0. */
    for (i = 32; i < num_irqs; i += 4) {
        MMIO_WRITE(GICD_ITARGETSR + i, 0x01010101);
    }

    /* Level-triggered */
    for (i = 0; i < num_irqs; i += 16) {
        MMIO_WRITE(GICD_ICFGR + (i / 16) * 4, 0);
    }

    MMIO_WRITE(GICD_CTLR, GIC_ENABLE_GRP0 | GIC_ENABLE_GRP1);
    gic_init_core();

    klog_info("GIC: %u interrupt lines", num_irqs);
}

void gic_init_core(void)
{
    /* Let every priority through, with no grouping of priorities. */
    MMIO_WRITE(GICC_PMR, 0xFF);
    MMIO_WRITE(GICC_BPR, 0);

    /* FIQEn stays 0, so group 0 arrives as an IRQ and not as an FIQ. */
    MMIO_WRITE(GICC_CTLR, GIC_ENABLE_GRP0 | GIC_ENABLE_GRP1);
}

void gic_enable_irq(uint32_t irq)
{
    if (irq >= GIC_MAX_IRQ) {
        klog_error("Invalid IRQ: %u", irq);
        return;
    }
    MMIO_WRITE(GICD_ISENABLER + (irq / 32) * 4, 1u << (irq % 32));
}

uint32_t gic_acknowledge_irq(void)
{
    return MMIO_READ(GICC_IAR) & 0x3FF;
}

void gic_end_of_irq(uint32_t irq)
{
    MMIO_WRITE(GICC_EOIR, irq);
}

/* ============================================================================
 * End of gic.c
 * ============================================================================ */
