/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/apps/settings.c
 * Description: Settings application
 * ============================================================================ */

#include <aeos/apps/settings.h>
#include <aeos/framebuffer.h>
#include <aeos/heap.h>
#include <aeos/pmm.h>
#include <aeos/string.h>
#include <aeos/theme.h>
#include <aeos/timer.h>
#include <aeos/window.h>
#include <aeos/wm.h>

#define WIDTH   350
#define HEIGHT  251

#define PAD     10
#define HEADING 24
#define ROW     14

/* A panel with room for this many rows. Returns where the first one goes. */
static int32_t panel(window_t *win, int32_t y, const char *heading, int rows)
{
    window_fill_rect(win, PAD, y, win->client_width - 2 * PAD, HEADING + rows * ROW + 10, THEME_SURFACE_2);
    window_puts_large(win, 2 * PAD, y + 5, heading, THEME_ACCENT, THEME_SURFACE_2);
    return y + HEADING + 4;
}

static int32_t row(window_t *win, int32_t y, const char *label, const char *value)
{
    window_puts(win, 2 * PAD, y, label, THEME_TEXT_SECONDARY, THEME_SURFACE_2);
    window_puts(win, 120, y, value, THEME_TEXT_PRIMARY, THEME_SURFACE_2);
    return y + ROW;
}

static void settings_paint(window_t *win)
{
    pmm_stats_t ram;
    heap_stats_t heap;
    char text[40];
    uint64_t up = timer_get_uptime_sec();
    int32_t y;

    pmm_get_stats(&ram);
    heap_get_stats(&heap);

    window_clear(win, THEME_SURFACE_1);

    y = panel(win, PAD, "Memory", 2);
    snprintf(text, sizeof(text), "%llu of %llu MB used",
             ram.used_pages * 4 / 1024, ram.total_pages * 4 / 1024);
    y = row(win, y, "RAM", text);
    snprintf(text, sizeof(text), "%llu of %llu KB used", heap.used_size / 1024, heap.total_size / 1024);
    y = row(win, y, "Heap", text);

    y = panel(win, y + 16, "System", 3);
    y = row(win, y, "Arch", "ARMv8-A AArch64");
    y = row(win, y, "CPU", "Cortex-A57");
    snprintf(text, sizeof(text), "%llu:%02llu:%02llu", up / 3600, up / 60 % 60, up % 60);
    y = row(win, y, "Uptime", text);

    y = panel(win, y + 16, "Display", 1);
    snprintf(text, sizeof(text), "%ux%u, 32 bits a pixel", FB_WIDTH, FB_HEIGHT);
    row(win, y, "Resolution", text);
}

window_t *settings_create(void)
{
    window_t *win = window_create("Settings", 200, 100, WIDTH, HEIGHT);
    if (win == NULL) {
        return NULL;
    }
    win->on_paint = settings_paint;
    wm_register_window(win);
    return win;
}

/* ============================================================================
 * End of settings.c
 * ============================================================================ */
