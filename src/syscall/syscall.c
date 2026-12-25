/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/syscall/syscall.c
 * Description: System calls. Everything in the arguments comes from a user
 *              program and can be wrong.
 * ============================================================================ */

#include <aeos/syscall.h>
#include <aeos/exec.h>
#include <aeos/kprintf.h>
#include <aeos/process.h>
#include <aeos/scheduler.h>
#include <aeos/types.h>
#include <aeos/vmm.h>

#define FAILED ((uint64_t)-1)

static uint64_t sys_exit(uint64_t status, uint64_t unused1, uint64_t unused2)
{
    (void)unused1;
    (void)unused2;
    exec_exit((int)(status & 0xFF));
}

static uint64_t sys_write(uint64_t fd, uint64_t buf, uint64_t len)
{
    if (fd != STDOUT_FILENO && fd != STDERR_FILENO) {
        return FAILED;
    }

    /* Without this a program could have the kernel print the kernel's memory, or
     * fault on its behalf. */
    if (!vmm_user_range_mapped(buf, len)) {
        klog_warn("write: %llu bytes at 0x%llx are not the program's", len, buf);
        return FAILED;
    }

    for (uint64_t i = 0; i < len; i++) {
        kprintf_putc(((const char *)buf)[i]);
    }
    return len;
}

static uint64_t sys_getpid(uint64_t unused0, uint64_t unused1, uint64_t unused2)
{
    (void)unused0;
    (void)unused1;
    (void)unused2;
    return process_current()->pid;
}

static uint64_t sys_yield(uint64_t unused0, uint64_t unused1, uint64_t unused2)
{
    (void)unused0;
    (void)unused1;
    (void)unused2;
    yield();
    return 0;
}

typedef uint64_t (*syscall_fn_t)(uint64_t, uint64_t, uint64_t);

static const syscall_fn_t syscall_table[] = {
    [SYS_EXIT]   = sys_exit,
    [SYS_WRITE]  = sys_write,
    [SYS_GETPID] = sys_getpid,
    [SYS_YIELD]  = sys_yield,
};

uint64_t syscall_handler(uint64_t num, uint64_t arg0, uint64_t arg1, uint64_t arg2)
{
    if (num >= sizeof(syscall_table) / sizeof(syscall_table[0]) ||
        syscall_table[num] == NULL) {
        klog_warn("no system call %llu", num);
        return FAILED;
    }
    klog_debug("svc %llu from %s", num, process_current()->name);
    return syscall_table[num](arg0, arg1, arg2);
}

/* ============================================================================
 * End of syscall.c
 * ============================================================================ */
