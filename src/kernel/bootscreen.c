/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/bootscreen.c
 * Description: What the display shows while the kernel starts
 * ============================================================================ */

#include <aeos/bootscreen.h>
#include <aeos/framebuffer.h>
#include <aeos/string.h>
#include <aeos/theme.h>
#include <aeos/uart.h>
#include <aeos/virtio_gpu.h>

static void puts_centred(int32_t y, const char *text, uint32_t color)
{
    fb_puts((FB_WIDTH - (int32_t)strlen(text) * 8) / 2, y, text, color, THEME_BG_DEEP);
}

void bootscreen_show(void)
{
    fb_fill_rect(0, 0, FB_WIDTH, FB_HEIGHT, THEME_BG_DEEP);
    fb_puts_large((FB_WIDTH - 4 * 8) / 2, 200, "AEOS", THEME_ACCENT, THEME_BG_DEEP);
    puts_centred(224, "Educational Operating System", THEME_TEXT_SECONDARY);
    puts_centred(FB_HEIGHT - 24, "Press T in the terminal for text mode", THEME_TEXT_MUTED);
    virtio_gpu_update_display();
}

bool bootscreen_text_mode_requested(void)
{
    while (uart_data_available()) {
        char c = uart_getc();
        if (c == 'T' || c == 't') {
            return true;
        }
    }
    return false;
}

/* ============================================================================
 * End of bootscreen.c
 * ============================================================================ */
