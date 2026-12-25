/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/desktop.c
 * Description: Desktop environment implementation
 * ============================================================================ */

#include <aeos/desktop.h>
#include <aeos/framebuffer.h>
#include <aeos/kprintf.h>
#include <aeos/pl031.h>
#include <aeos/smp.h>
#include <aeos/string.h>
#include <aeos/theme.h>
#include <aeos/timer.h>
#include <aeos/window.h>
#include <aeos/wm.h>

/* Icons, in two columns */
#define ICON_SIZE         48
#define ICON_LABEL_HEIGHT 16
#define ICON_COLUMN       80
#define ICON_ROW          84
#define ICON_MARGIN       20
#define MAX_ICONS         8

/* Taskbar */
#define TASKBAR_Y         (FB_HEIGHT - TASKBAR_HEIGHT)
#define START_WIDTH       60
#define BUTTONS_X         (START_WIDTH + 12)
#define BUTTON_MAX_WIDTH  128
#define BUTTON_GAP        4
#define CLOCK_X           (FB_WIDTH - 72)

/* Start menu: a row for each icon, a line, and a row to shut down */
#define MENU_X            4
#define MENU_WIDTH        150
#define MENU_ROW          24
#define MENU_PAD          6
#define MENU_LINE         9

#define DOUBLE_CLICK_MS   500

typedef struct {
    const char *name;
    icon_shape_t shape;
    uint32_t color;
    void (*launch)(void);
    int32_t x;
    int32_t y;
} icon_t;

static struct {
    icon_t icons[MAX_ICONS];
    int icon_count;
    int selected;               /* -1 for none */
    uint64_t selected_ms;       /* when it was clicked */
    bool menu_open;
} desktop = { .selected = -1 };

/* ============================================================================
 * Icons
 * ============================================================================ */

/* A square outline with a black inside */
static void draw_screen(int32_t x, int32_t y, uint32_t color)
{
    fb_fill_rect(x + 4, y + 4, 40, 40, color);
    fb_fill_rect(x + 8, y + 8, 32, 32, 0xFF000000);
}

static void draw_icon_shape(int32_t x, int32_t y, icon_shape_t shape, uint32_t color)
{
    static const uint8_t bars[] = { 8, 14, 10, 20, 26 };
    static const char blocks[4][5] = { "r..b", "rr.b", "yrbb", "yyy." };

    switch (shape) {
    case ICON_TERMINAL:
        draw_screen(x, y, color);
        fb_puts(x + 12, y + 16, ">_", 0xFF00FF00, 0xFF000000);
        break;

    case ICON_FOLDER:
        fb_fill_rect(x + 4, y + 12, 40, 32, color);
        fb_fill_rect(x + 4, y + 8, 20, 8, color);
        fb_fill_rect(x + 6, y + 14, 36, 26, 0xFF000000);
        break;

    case ICON_GEAR:
        fb_fill_rect(x + 8, y + 20, 32, 8, color);
        fb_fill_rect(x + 20, y + 8, 8, 32, color);
        fb_fill_rect(x + 12, y + 12, 24, 24, color);
        fb_fill_rect(x + 16, y + 16, 16, 16, THEME_BG_GRADIENT_TOP);
        break;

    case ICON_INFO:
        fb_fill_rect(x + 8, y + 8, 32, 32, color);
        fb_fill_rect(x + 22, y + 14, 4, 4, 0xFFFFFFFF);
        fb_fill_rect(x + 22, y + 22, 4, 12, 0xFFFFFFFF);
        break;

    case ICON_KEYS:
        draw_screen(x, y, color);
        fb_fill_rect(x + 12, y + 12, 24, 6, color);
        for (int i = 0; i < 6; i++) {
            fb_fill_rect(x + 12 + (i % 3) * 9, y + 22 + (i / 3) * 9, 6, 6, color);
        }
        break;

    case ICON_GRAPH:
        draw_screen(x, y, color);
        for (int i = 0; i < 5; i++) {
            fb_fill_rect(x + 10 + i * 6, y + 38 - bars[i], 4, bars[i], color);
        }
        break;

    case ICON_PAGE:
        /* The corner at the top right is folded over. */
        fb_fill_rect(x + 9, y + 4, 22, 40, color);
        fb_fill_rect(x + 31, y + 12, 8, 32, color);
        for (int i = 0; i < 4; i++) {
            fb_fill_rect(x + 14, y + 16 + i * 6, i == 3 ? 12 : 20, 2, THEME_BG_DEEP);
        }
        break;

    case ICON_BLOCKS:
        for (int i = 0; i < 16; i++) {
            char block = blocks[i / 4][i % 4];
            if (block != '.') {
                fb_fill_rect(x + 4 + (i % 4) * 10, y + 4 + (i / 4) * 10, 9, 9,
                             block == 'r' ? color : block == 'b' ? THEME_ACCENT : THEME_WARNING);
            }
        }
        break;
    }
}

static void draw_icon(const icon_t *icon, bool selected)
{
    int32_t label_x = icon->x + (ICON_SIZE - (int32_t)strlen(icon->name) * 8) / 2;

    if (selected) {
        fb_blend_rect(icon->x - 10, icon->y - 4, ICON_SIZE + 20,
                      ICON_SIZE + ICON_LABEL_HEIGHT + 8, THEME_ACCENT, 64);
    }
    draw_icon_shape(icon->x, icon->y, icon->shape, icon->color);
    fb_puts(label_x, icon->y + ICON_SIZE + 4, icon->name, THEME_TEXT_PRIMARY, FB_NO_BACKGROUND);
}

void desktop_add_icon(const char *name, icon_shape_t shape, uint32_t color, void (*launch)(void))
{
    if (desktop.icon_count == MAX_ICONS) {
        klog_error("No room on the desktop for %s", name);
        return;
    }
    int n = desktop.icon_count++;
    desktop.icons[n] = (icon_t){
        .name = name, .shape = shape, .color = color, .launch = launch,
        .x = ICON_MARGIN + (n % 2) * ICON_COLUMN,
        .y = ICON_MARGIN + (n / 2) * ICON_ROW,
    };
}

void desktop_paint(void)
{
    /* From one colour at the top to another at the bottom */
    for (int32_t y = 0; y < TASKBAR_Y; y++) {
        uint32_t color = 0xFF000000u;
        for (int shift = 0; shift <= 16; shift += 8) {
            int32_t top = (THEME_BG_GRADIENT_TOP >> shift) & 0xFF;
            int32_t bottom = (THEME_BG_GRADIENT_BOT >> shift) & 0xFF;
            color |= (uint32_t)(top + (bottom - top) * y / TASKBAR_Y) << shift;
        }
        fb_fill_rect(0, y, FB_WIDTH, 1, color);
    }
    for (int i = 0; i < desktop.icon_count; i++) {
        draw_icon(&desktop.icons[i], i == desktop.selected);
    }
}

void desktop_click(int32_t x, int32_t y)
{
    uint64_t now = timer_get_uptime_ms();
    int before = desktop.selected;

    desktop.selected = -1;
    for (int i = 0; i < desktop.icon_count; i++) {
        const icon_t *icon = &desktop.icons[i];
        if (x < icon->x || x >= icon->x + ICON_SIZE ||
            y < icon->y || y >= icon->y + ICON_SIZE + ICON_LABEL_HEIGHT) {
            continue;
        }
        if (i == before && now - desktop.selected_ms < DOUBLE_CLICK_MS) {
            icon->launch();
        } else {
            desktop.selected = i;
            desktop.selected_ms = now;
        }
        return;
    }
}

/* ============================================================================
 * Start menu
 * ============================================================================ */

static int32_t menu_height(void)
{
    return 2 * MENU_PAD + (desktop.icon_count + 1) * MENU_ROW + MENU_LINE;
}

static int32_t menu_y(void)
{
    return TASKBAR_Y - 4 - menu_height();
}

/* The row after the last icon is the one that shuts down. */
static int32_t menu_row_y(int row)
{
    return menu_y() + MENU_PAD + row * MENU_ROW + (row == desktop.icon_count ? MENU_LINE : 0);
}

/* The row at a point, or -1. */
static int menu_row_at(int32_t x, int32_t y)
{
    for (int row = 0; row <= desktop.icon_count; row++) {
        if (x >= MENU_X && x < MENU_X + MENU_WIDTH &&
            y >= menu_row_y(row) && y < menu_row_y(row) + MENU_ROW) {
            return row;
        }
    }
    return -1;
}

static void draw_menu(int32_t mouse_x, int32_t mouse_y)
{
    int lit = menu_row_at(mouse_x, mouse_y);

    fb_fill_rect(MENU_X, menu_y(), MENU_WIDTH, menu_height(), THEME_SURFACE_1);
    fb_draw_rect(MENU_X, menu_y(), MENU_WIDTH, menu_height(), THEME_BORDER_STRONG);
    fb_fill_rect(MENU_X + 8, menu_row_y(desktop.icon_count) - MENU_LINE / 2 - 1,
                 MENU_WIDTH - 16, 1, THEME_BORDER_STRONG);

    for (int row = 0; row <= desktop.icon_count; row++) {
        bool shut_down = row == desktop.icon_count;
        const icon_t *icon = &desktop.icons[shut_down ? 0 : row];
        int32_t y = menu_row_y(row);

        if (row == lit) {
            fb_fill_rect(MENU_X + 1, y, MENU_WIDTH - 2, MENU_ROW, THEME_SURFACE_3);
        }
        fb_fill_rect(MENU_X + 12, y + 8, 8, 8, shut_down ? THEME_DANGER : icon->color);
        fb_puts_large(MENU_X + 30, y + 4, shut_down ? "Shut down" : icon->name,
                      shut_down ? THEME_DANGER : THEME_TEXT_PRIMARY, FB_NO_BACKGROUND);
    }
}

bool desktop_close_menu(void)
{
    bool was_open = desktop.menu_open;
    desktop.menu_open = false;
    return was_open;
}

/* ============================================================================
 * Taskbar
 * ============================================================================ */

/* The windows in the order they were opened. The list is in the order they are
 * stacked. */
static window_t *next_opened(const window_t *previous)
{
    window_t *next = NULL;

    for (window_t *win = wm_get_window_list(); win != NULL; win = win->next) {
        if ((previous == NULL || win->id > previous->id) && (next == NULL || win->id < next->id)) {
            next = win;
        }
    }
    return next;
}

/* Buttons get narrower when there are many, so that every window has one. */
static int32_t button_width(void)
{
    int32_t count = 1;
    for (window_t *win = wm_get_window_list(); win != NULL && win->next != NULL; win = win->next) {
        count++;
    }
    int32_t width = (CLOCK_X - BUTTONS_X) / count - BUTTON_GAP;
    return width > BUTTON_MAX_WIDTH ? BUTTON_MAX_WIDTH : width < 1 ? 1 : width;
}

static void draw_taskbar(void)
{
    int32_t x = BUTTONS_X;
    int32_t width = button_width();
    size_t fits = width > 16 ? (size_t)(width - 16) / 8 : 0;
    char text[BUTTON_MAX_WIDTH / 8];

    fb_fill_rect(0, TASKBAR_Y, FB_WIDTH, TASKBAR_HEIGHT, THEME_SURFACE_1);
    fb_fill_rect(0, TASKBAR_Y, FB_WIDTH, 1, THEME_BORDER_SUBTLE);

    fb_fill_rect(4, TASKBAR_Y + 4, START_WIDTH, TASKBAR_HEIGHT - 8, THEME_SUCCESS);
    fb_puts_large(4 + (START_WIDTH - 4 * 8) / 2, TASKBAR_Y + 8, "AEOS",
                  THEME_BG_DEEP, FB_NO_BACKGROUND);

    for (window_t *win = next_opened(NULL); win != NULL; win = next_opened(win)) {
        fb_fill_rect(x, TASKBAR_Y + 4, width, TASKBAR_HEIGHT - 8,
                     win->focused ? THEME_SURFACE_3 : THEME_SURFACE_2);
        fb_draw_rect(x, TASKBAR_Y + 4, width, TASKBAR_HEIGHT - 8,
                     win->focused ? THEME_BORDER_STRONG : THEME_BORDER_SUBTLE);
        strncpy(text, win->title, fits);
        text[fits] = '\0';
        fb_puts_large(x + 8, TASKBAR_Y + 8, text, THEME_TEXT_PRIMARY, FB_NO_BACKGROUND);
        x += width + BUTTON_GAP;
    }

    pl031_format_hms(pl031_now_seconds(), text, sizeof(text));
    fb_puts_large(CLOCK_X, TASKBAR_Y + 8, text, THEME_TEXT_PRIMARY, FB_NO_BACKGROUND);
}

void desktop_paint_bars(int32_t mouse_x, int32_t mouse_y)
{
    draw_taskbar();
    if (desktop.menu_open) {
        draw_menu(mouse_x, mouse_y);
    }
}

bool desktop_click_bars(int32_t x, int32_t y)
{
    bool was_open = desktop_close_menu();

    if (was_open && x >= MENU_X && x < MENU_X + MENU_WIDTH && y >= menu_y() && y < TASKBAR_Y - 4) {
        int row = menu_row_at(x, y);
        if (row == desktop.icon_count) {
            klog_info("Shutting down");
            smp_power_off();
        } else if (row >= 0) {
            desktop.icons[row].launch();
        }
        return true;
    }
    if (y < TASKBAR_Y) {
        return false;
    }

    if (x < START_WIDTH + 8) {
        desktop.menu_open = !was_open;
        return true;
    }
    if (x >= BUTTONS_X) {
        window_t *win = next_opened(NULL);
        for (int32_t n = (x - BUTTONS_X) / (button_width() + BUTTON_GAP); win != NULL && n > 0; n--) {
            win = next_opened(win);
        }
        if (win != NULL) {
            wm_focus_window(win);
        }
    }
    return true;
}

/* ============================================================================
 * End of desktop.c
 * ============================================================================ */
