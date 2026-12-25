/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/panic.c
 * Description: What the kernel does when it can't go on
 * ============================================================================ */

#include <aeos/panic.h>
#include <aeos/framebuffer.h>
#include <aeos/symbols.h>
#include <aeos/theme.h>
#include <aeos/types.h>
#include <aeos/virtio_gpu.h>

/* Relative to where QEMU was started, so build/ in the repo */
#define CRASH_LOG "build/crash.log"

static void draw(const char *what, const char *where)
{
    if (fb_pixels() == NULL) {
        return;
    }
    fb_fill_rect(0, 0, FB_WIDTH, FB_HEIGHT, THEME_BG_DEEP);
    fb_puts_large(48, 160, "The kernel crashed", THEME_DANGER, FB_NO_BACKGROUND);
    fb_puts_large(48, 196, what, THEME_TEXT_PRIMARY, FB_NO_BACKGROUND);
    fb_puts_large(48, 220, where, THEME_TEXT_PRIMARY, FB_NO_BACKGROUND);
    fb_puts_large(48, 268, "The registers and the backtrace are in the terminal.",
                  THEME_TEXT_SECONDARY, FB_NO_BACKGROUND);
    virtio_gpu_update_display();
}

void panic(const char *what, const char *where)
{
    static bool panicking;

    __asm__ volatile("msr DAIFSet, #0xF" ::: "memory");

    /* If one of these crashes too, the second time only stops. */
    if (!panicking) {
        panicking = true;
        crash_dump_save(CRASH_LOG);
        draw(what, where);
    }
    while (1) {
        __asm__ volatile("wfi");
    }
}

/* ============================================================================
 * End of panic.c
 * ============================================================================ */
