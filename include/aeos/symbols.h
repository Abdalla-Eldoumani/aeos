/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/symbols.h
 * Description: In-kernel symbol table and backtrace API
 * ============================================================================ */

#ifndef AEOS_SYMBOLS_H
#define AEOS_SYMBOLS_H

#include <aeos/types.h>

/**
 * Sorted by addr. scripts/gen-symbols.sh writes the table while the kernel is
 * linked.
 */
typedef struct {
    uint64_t addr;
    const char *name;
} symbol_entry_t;

extern const symbol_entry_t aeos_symbols[];
extern const uint32_t aeos_symbols_count;

/**
 * Write "<name>+0x<offset>" for an address, or "<unknown 0x...>" below the first
 * function.
 */
void symbol_lookup(uint64_t addr, char *name_buf, uint32_t buf_size);

/**
 * Print who called whom, starting from a frame pointer (x29).
 */
void backtrace(uint64_t fp);

/**
 * Write the last 4 KB of kernel output to a file on the host, if semihosting is
 * on.
 */
void crash_dump_save(const char *path);

#endif /* AEOS_SYMBOLS_H */
