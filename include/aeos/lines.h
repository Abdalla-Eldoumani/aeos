/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/lines.h
 * Description: The kernel's own table of source lines, for the panic screen
 * ============================================================================ */

#ifndef AEOS_LINES_H
#define AEOS_LINES_H

#include <aeos/types.h>

/**
 * Sorted by addr_off. scripts/gen-lines.py writes the table while the kernel is
 * linked. It has thousands of rows, so a row is packed into 8 bytes.
 */
typedef struct {
    uint32_t addr_off;   /* PC - 0x40000000 (the kernel base) */
    uint16_t file_off;   /* byte offset into aeos_line_files */
    uint16_t line;       /* source line number */
} aeos_line_entry_t;

extern const aeos_line_entry_t aeos_lines[];
extern const uint32_t aeos_lines_count;
extern const char aeos_line_files[];   /* NUL-separated file-name pool */

/**
 * Write "<file>:<line>" for an address, or nothing when the table doesn't know it.
 */
void line_lookup(uint64_t addr, char *buf, uint32_t buf_size);

#endif /* AEOS_LINES_H */
