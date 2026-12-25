/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/drivers/semihosting.c
 * Description: Files on the machine QEMU runs on, through ARM semihosting
 * ============================================================================ */

#include <aeos/semihosting.h>
#include <aeos/kprintf.h>
#include <aeos/string.h>

#define SYS_OPEN    0x01
#define SYS_CLOSE   0x02
#define SYS_WRITE   0x05
#define SYS_READ    0x06
#define SYS_FLEN    0x0C
#define SYS_TIME    0x11
#define SYS_EXIT    0x18

static bool available;

/* QEMU watches for this hlt and answers it. If it isn't watching, the hlt traps,
 * and handle_el1_sync makes the call return -1. args points to 64-bit values. */
static int64_t call(uint64_t op, const void *args)
{
    register uint64_t x0 __asm__("x0") = op;
    register uint64_t x1 __asm__("x1") = (uint64_t)args;
    __asm__ volatile("hlt #0xF000" : "+r"(x0) : "r"(x1) : "memory");
    return (int64_t)x0;
}

void semihost_init(void)
{
    /* The time is something it always has, and it's never -1. */
    available = call(SYS_TIME, NULL) != -1;
    klog_info("Semihosting is %s", available ? "on, so save works" : "off, so nothing is saved");
}

bool semihost_available(void)
{
    return available;
}

int semihost_open(const char *path, int mode)
{
    uint64_t args[] = { (uint64_t)path, (uint64_t)mode, strlen(path) };
    return available ? (int)call(SYS_OPEN, args) : -1;
}

int semihost_close(int fd)
{
    uint64_t args[] = { (uint64_t)fd };
    return available ? (int)call(SYS_CLOSE, args) : -1;
}

size_t semihost_write(int fd, const void *buf, size_t len)
{
    uint64_t args[] = { (uint64_t)fd, (uint64_t)buf, len };
    return available ? (size_t)call(SYS_WRITE, args) : len;
}

size_t semihost_read(int fd, void *buf, size_t len)
{
    uint64_t args[] = { (uint64_t)fd, (uint64_t)buf, len };
    return available ? (size_t)call(SYS_READ, args) : len;
}

ssize_t semihost_flen(int fd)
{
    uint64_t args[] = { (uint64_t)fd };
    return available ? call(SYS_FLEN, args) : -1;
}

void semihost_exit(int code)
{
    /* 0x20026 means the program ended by itself. */
    uint64_t args[] = { 0x20026, (uint64_t)code };
    call(SYS_EXIT, args);

    while (1) {
        __asm__ volatile("wfi");
    }
}

/* ============================================================================
 * End of semihosting.c
 * ============================================================================ */
