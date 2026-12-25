/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/main.c
 * Description: Kernel entry point: starts everything in order, then the desktop
 *              or the shell
 * ============================================================================ */

#include <aeos/bootscreen.h>
#include <aeos/framebuffer.h>
#include <aeos/fs_persist.h>
#include <aeos/gic.h>
#include <aeos/gui.h>
#include <aeos/interrupts.h>
#include <aeos/kprintf.h>
#include <aeos/mm.h>
#include <aeos/net.h>
#include <aeos/pl031.h>
#include <aeos/ramfs.h>
#include <aeos/scheduler.h>
#include <aeos/semihosting.h>
#include <aeos/shell.h>
#include <aeos/smp.h>
#include <aeos/string.h>
#include <aeos/timer.h>
#include <aeos/types.h>
#include <aeos/uart.h>
#include <aeos/vfs.h>
#include <aeos/virtio_gpu.h>
#include <aeos/virtio_net.h>
#include <aeos/vmm.h>

#ifdef TEST_BUILD
extern void run_tests(void);
#endif

/* The user programs from tests/user, embedded by the Makefile. */
#define EMBEDDED(name) \
    extern const unsigned char _binary_##name##_elf_start[]; \
    extern const unsigned char _binary_##name##_elf_end[]
EMBEDDED(hello);
EMBEDDED(crash);
EMBEDDED(loop);

static void display_banner(void)
{
    kprintf("\n");
    kprintf("========================================\n");
    kprintf("  AEOS - Abdalla's Educational OS\n");
    kprintf("  ARMv8-A AArch64 Kernel\n");
    kprintf("========================================\n");
    kprintf("\n");
}

/* Mount the filesystem `save` left on the host, or an empty one. */
static void init_filesystem(void)
{
    vfs_filesystem_t *ramfs = ramfs_create();
    if (ramfs == NULL) {
        klog_error("Failed to create ramfs");
        return;
    }
    if (semihost_available()) {
        fs_load_from_disk(ramfs);
    }
    vfs_mount_root(ramfs);
}

/* Write a program that is built into the kernel, unless a saved file that isn't
 * a program already has its name. */
static void write_program(const char *path, const unsigned char *start,
                          const unsigned char *end)
{
    char magic[4];
    int fd = vfs_open(path, O_RDONLY, 0);
    if (fd >= 0) {
        bool program = vfs_read(fd, magic, sizeof(magic)) == sizeof(magic) &&
                       memcmp(magic, start, sizeof(magic)) == 0;
        vfs_close(fd);
        if (!program) {
            return;
        }
    }

    fd = vfs_open(path, O_CREAT | O_WRONLY | O_TRUNC, 0755);
    if (fd < 0) {
        klog_error("Failed to create %s", path);
        return;
    }
    vfs_write(fd, start, (size_t)(end - start));
    vfs_close(fd);
}

/* Returns whether there is a display. */
static bool init_graphics(void)
{
    if (fb_init() < 0) {
        klog_error("Failed to initialize framebuffer");
        return false;
    }
    if (virtio_gpu_init() != 0 || virtio_gpu_update_display() != 0) {
        klog_info("No display, so this is text mode");
        return false;
    }
    bootscreen_show();
    return true;
}

void kernel_main(void)
{
    uart_init();
    display_banner();

    mm_init();
    vmm_init();
    vmm_report();

    interrupts_init();
    semihost_init();
    gic_init();
    timer_init();
    interrupts_enable();
    scheduler_init();
    klog_info("Scheduler started");

    init_filesystem();
    bool display = init_graphics();
    smp_init();

    if (virtio_net_init() == 0) {
        net_start();
    }
    pl031_init();

    write_program("/hello", _binary_hello_elf_start, _binary_hello_elf_end);
    write_program("/crash", _binary_crash_elf_start, _binary_crash_elf_end);
    write_program("/loop", _binary_loop_elf_start, _binary_loop_elf_end);
    history_load();

#ifdef TEST_BUILD
    run_tests();
#endif

    if (display && !bootscreen_text_mode_requested()) {
        gui_init();
        gui_run();
    }
    shell_run();
}

/* ============================================================================
 * End of main.c
 * ============================================================================ */
