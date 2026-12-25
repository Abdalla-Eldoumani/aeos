/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/mm.h
 * Description: Memory management common definitions and constants
 * ============================================================================ */

#ifndef AEOS_MM_H
#define AEOS_MM_H

#include <aeos/types.h>

#define PAGE_SIZE       4096
#define PAGE_SHIFT      12          /* log2(PAGE_SIZE) */
#define PAGE_MASK       (~(PAGE_SIZE - 1))

/* RAM on the QEMU virt board with -m 256M */
#define PHYS_RAM_START  0x40000000
#define PHYS_RAM_SIZE   0x10000000
#define PHYS_RAM_END    (PHYS_RAM_START + PHYS_RAM_SIZE)

#define PAGE_ALIGN_DOWN(addr)   ((addr) & PAGE_MASK)
#define PAGE_ALIGN_UP(addr)     (((addr) + PAGE_SIZE - 1) & PAGE_MASK)
#define IS_PAGE_ALIGNED(addr)   (((addr) & (PAGE_SIZE - 1)) == 0)

/**
 * Set up the page allocator and the heap.
 */
void mm_init(void);

#endif /* AEOS_MM_H */
