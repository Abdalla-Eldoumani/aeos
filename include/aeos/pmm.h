/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/pmm.h
 * Description: Physical Memory Manager (Buddy Allocator) interface
 * ============================================================================ */

#ifndef AEOS_PMM_H
#define AEOS_PMM_H

#include <aeos/types.h>
#include <aeos/mm.h>

/* Maximum buddy order (2^MAX_ORDER pages) */
#define PMM_MAX_ORDER   10          /* Up to 2^10 = 1024 pages = 4MB */

/**
 * Physical memory statistics
 */
typedef struct {
    size_t total_pages;         /* Total physical pages */
    size_t free_pages;          /* Currently free pages */
    size_t used_pages;          /* The rest, with the kernel and the heap */
} pmm_stats_t;

/**
 * Hand the memory from kernel_end to mem_end to the allocator.
 */
void pmm_init(uint64_t mem_start, uint64_t mem_end, uint64_t kernel_end);

/**
 * Allocate 2^order contiguous physical pages
 *
 * @param order Allocation order (0 = 1 page, 1 = 2 pages, etc.)
 * @return Physical address of allocated memory, or 0 on failure
 *
 * Takes the smallest free block that is big enough and halves it until it fits.
 */
uint64_t pmm_alloc_pages(uint32_t order);

/**
 * Allocate a single physical page
 *
 * @return Physical address of allocated page, or 0 on failure
 */
static inline uint64_t pmm_alloc_page(void) {
    return pmm_alloc_pages(0);
}

/**
 * Free 2^order contiguous physical pages
 *
 * @param addr Physical address of memory to free
 * @param order Allocation order (must match allocation)
 *
 * While the other half of the block it came from is free too, the two become
 * one again.
 */
void pmm_free_pages(uint64_t addr, uint32_t order);

/**
 * Free a single physical page
 *
 * @param addr Physical address of page to free
 */
static inline void pmm_free_page(uint64_t addr) {
    pmm_free_pages(addr, 0);
}

/**
 * Get physical memory statistics
 *
 * @param stats Pointer to stats structure to fill
 */
void pmm_get_stats(pmm_stats_t *stats);

#endif /* AEOS_PMM_H */
