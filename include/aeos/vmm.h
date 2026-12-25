/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/vmm.h
 * Description: Page tables: the kernel's map and the user program's window
 * ============================================================================ */

#ifndef AEOS_VMM_H
#define AEOS_VMM_H

#include <aeos/types.h>

/* The kernel's second view of RAM starts here: physical address pa is also at
 * VMM_TTBR1_BASE + pa. The lowest address with the top 25 bits set. */
#define VMM_TTBR1_BASE  0xFFFFFF8000000000ULL

/* User programs live in this 2 MB. One page of page table entries covers it,
 * and that one page is all there is. */
#define USER_WINDOW_BASE  0x80000000ULL
#define USER_WINDOW_TOP   0x80200000ULL

/**
 * Build the kernel's page tables and turn on the MMU and the caches. RAM and
 * devices keep their physical addresses, so the code that is running goes on at
 * the same address.
 */
void vmm_init(void);

/**
 * Turn on the MMU of another core with the tables vmm_init built.
 */
void vmm_enable_secondary(void);

/**
 * Log whether the MMU is on and the high-half view of the kernel reads the same
 * as the low one.
 */
void vmm_report(void);

/**
 * Read the word at physical address pa through the high-half view.
 */
uint32_t vmm_ttbr1_alias_read(uint64_t pa);

/* A user page is either code, which the program can't write, or data, which it
 * can't run. The kernel can't run either one. */
typedef enum { USER_DATA, USER_TEXT } user_prot_t;

/**
 * Map the page at physical address pa into the user window at uva. Both are page
 * aligned and uva is inside the window.
 */
void vmm_map_user_page(uint64_t uva, uint64_t pa, user_prot_t prot);

/**
 * Remove a page from the user window. The page itself is the caller's to free.
 */
void vmm_unmap_user_page(uint64_t uva);

/**
 * Whether every byte of [uva, uva + len) is mapped for the user program.
 */
bool vmm_user_range_mapped(uint64_t uva, uint64_t len);

#endif /* AEOS_VMM_H */
