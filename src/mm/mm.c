/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/mm/mm.c
 * Description: Memory management subsystem initialization
 * ============================================================================ */

#include <aeos/mm.h>
#include <aeos/pmm.h>
#include <aeos/heap.h>

/* From linker.ld: the kernel, then the heap, then the boot stack */
extern char __heap_start;
extern char __heap_end;
extern char __stack_top;

void mm_init(void)
{
    pmm_init(PHYS_RAM_START, PHYS_RAM_END, (uint64_t)&__stack_top);
    heap_init(&__heap_start, (size_t)(&__heap_end - &__heap_start));
}

/* ============================================================================
 * End of mm.c
 * ============================================================================ */
