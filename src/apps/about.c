/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/apps/about.c
 * Description: About dialog
 * ============================================================================ */

#include <aeos/apps/about.h>
#include <aeos/string.h>
#include <aeos/theme.h>
#include <aeos/window.h>
#include <aeos/wm.h>

#define WIDTH       280
#define HEIGHT      220
#define LOGO_WIDTH  120
#define LOGO_HEIGHT 60

static void puts_centred(window_t *win, int32_t y, const char *text, uint32_t fg, uint32_t bg)
{
    int32_t x = (win->client_width - (int32_t)strlen(text) * 8) / 2;
    window_puts_large(win, x, y, text, fg, bg);
}

static void about_paint(window_t *win)
{
    static const char *const facts[][2] = {
        { "Architecture", "AArch64" },
        { "Machine", "QEMU virt" },
        { "Version", AEOS_VERSION },
    };
    int32_t logo_x = (win->client_width - LOGO_WIDTH) / 2;
    int32_t y = 136;

    window_clear(win, THEME_SURFACE_1);

    window_fill_rect(win, logo_x, 12, LOGO_WIDTH, LOGO_HEIGHT, THEME_ACCENT);
    window_fill_rect(win, logo_x + 2, 14, LOGO_WIDTH - 4, LOGO_HEIGHT - 4, THEME_SURFACE_2);
    puts_centred(win, 28, "A E O S", THEME_ACCENT, THEME_SURFACE_2);
    window_fill_rect(win, logo_x + 24, 50, LOGO_WIDTH - 48, 2, THEME_ACCENT);

    puts_centred(win, 84, "Abdalla's Educational", THEME_TEXT_PRIMARY, THEME_SURFACE_1);
    puts_centred(win, 102, "Operating System", THEME_TEXT_PRIMARY, THEME_SURFACE_1);

    for (int i = 0; i < 3; i++) {
        window_puts(win, 46, y, facts[i][0], THEME_TEXT_SECONDARY, THEME_SURFACE_1);
        window_puts(win, 158, y, facts[i][1], THEME_TEXT_PRIMARY, THEME_SURFACE_1);
        y += 16;
    }
}

window_t *about_create(void)
{
    window_t *win = window_create("About AEOS", 220, 110, WIDTH, HEIGHT);
    if (win == NULL) {
        return NULL;
    }
    win->on_paint = about_paint;
    wm_register_window(win);
    return win;
}

/* ============================================================================
 * End of about.c
 * ============================================================================ */
