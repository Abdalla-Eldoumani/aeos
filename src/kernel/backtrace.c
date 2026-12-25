/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/backtrace.c
 * Description: Names and source lines for addresses, and the backtrace
 * ============================================================================ */

#include <aeos/symbols.h>
#include <aeos/lines.h>
#include <aeos/kprintf.h>
#include <aeos/semihosting.h>
#include <aeos/string.h>

extern char _kernel_start;
extern char __stack_top;

void symbol_lookup(uint64_t addr, char *name_buf, uint32_t buf_size)
{
    if (name_buf == NULL || buf_size == 0) {
        return;
    }

    if (aeos_symbols_count == 0 || addr < aeos_symbols[0].addr) {
        snprintf(name_buf, buf_size, "<unknown 0x%x>",
                 (uint32_t)(addr & 0xFFFFFFFFu));
        return;
    }

    uint32_t lo = 0;
    uint32_t hi = aeos_symbols_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (aeos_symbols[mid].addr <= addr) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }

    /* lo is the first function after addr. */
    uint32_t idx = lo - 1;
    uint64_t offset = addr - aeos_symbols[idx].addr;
    snprintf(name_buf, buf_size, "%s+0x%x",
             aeos_symbols[idx].name, (uint32_t)offset);
}

void line_lookup(uint64_t addr, char *buf, uint32_t buf_size)
{
    if (buf == NULL || buf_size == 0) {
        return;
    }

    buf[0] = '\0';

    if (aeos_lines_count == 0 || addr < 0x40000000ULL) {
        return;
    }

    uint32_t key = (uint32_t)(addr - 0x40000000ULL);
    if (key < aeos_lines[0].addr_off) {
        return;
    }

    uint32_t lo = 0;
    uint32_t hi = aeos_lines_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (aeos_lines[mid].addr_off <= key) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }

    const aeos_line_entry_t *entry = &aeos_lines[lo - 1];
    snprintf(buf, buf_size, "%s:%u", &aeos_line_files[entry->file_off], (uint32_t)entry->line);
}

/* x29 points at the caller's x29 and the return address. The stack grows down, so
 * each frame is at a higher address than the last. */
void backtrace(uint64_t fp)
{
    char name[96];
    char loc[64];
    const uint64_t kernel_start = (uint64_t)&_kernel_start;
    const uint64_t stack_top    = (uint64_t)&__stack_top;

    kprintf("Backtrace:\n");

    if (fp == 0) {
        kprintf("  (frame pointer is null)\n");
        return;
    }

    for (int depth = 0; depth < 16; depth++) {
        if (fp < kernel_start || fp + 16 > stack_top) {
            kprintf("  (fp 0x%x out of range)\n", (uint32_t)fp);
            return;
        }

        uint64_t *frame = (uint64_t *)fp;
        uint64_t next_fp = frame[0];
        uint64_t lr = frame[1];

        if (lr == 0) {
            return;
        }

        symbol_lookup(lr, name, sizeof(name));
        line_lookup(lr, loc, sizeof(loc));
        if (loc[0] != '\0') {
            kprintf("  #%d  0x%x  %s  (%s)\n", depth,
                    (uint32_t)(lr & 0xFFFFFFFFu), name, loc);
        } else {
            kprintf("  #%d  0x%x  %s\n", depth,
                    (uint32_t)(lr & 0xFFFFFFFFu), name);
        }

        if (next_fp == 0) {
            return;
        }
        if (next_fp <= fp) {
            kprintf("  (fp chain does not grow; halting walk)\n");
            return;
        }
        fp = next_fp;
    }

    kprintf("  (truncated at depth 16)\n");
}

static int crash_dump_fd;

static void crash_dump_sink(const char *buf, uint32_t len)
{
    semihost_write(crash_dump_fd, buf, len);
}

void crash_dump_save(const char *path)
{
    static const char banner[] = "==== AEOS CRASH LOG ====\n";

    if (!semihost_available()) {
        return;
    }
    crash_dump_fd = semihost_open(path, SEMIHOST_OPEN_WB);
    if (crash_dump_fd < 0) {
        kprintf("Can't write %s on the host\n", path);
        return;
    }
    semihost_write(crash_dump_fd, banner, sizeof(banner) - 1);
    kprintf_ring_walk(crash_dump_sink);
    semihost_close(crash_dump_fd);
    kprintf("This is also in %s on the host\n", path);
}

/* ============================================================================
 * End of backtrace.c
 * ============================================================================ */
