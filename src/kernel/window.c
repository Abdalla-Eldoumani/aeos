/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/window.c
 * Description: Window management implementation
 * ============================================================================ */

#include <aeos/window.h>
#include <aeos/anim.h>
#include <aeos/framebuffer.h>
#include <aeos/heap.h>
#include <aeos/string.h>
#include <aeos/timer.h>

#define CLOSE_SIZE      18
#define CLOSE_MARGIN    6       /* from the right */
#define CLOSE_TOP       3
#define SHADOW_SIZE     6
#define OPEN_ANIM_MS    180
#define OPEN_SLIDE_PX   4

window_t *window_create(const char *title, int32_t x, int32_t y,
                        int32_t width, int32_t height)
{
    static uint32_t next_id = 1;
    window_t *win = kcalloc(1, sizeof(*win));

    if (win == NULL) {
        return NULL;
    }
    win->id = next_id++;
    strncpy(win->title, title, WINDOW_TITLE_MAX - 1);
    win->width = width;
    win->height = height;
    win->client_width = width - 2 * WINDOW_BORDER_WIDTH;
    win->client_height = height - WINDOW_TITLE_HEIGHT - WINDOW_BORDER_WIDTH;
    window_move(win, x, y);
    return win;
}

void window_destroy(window_t *win)
{
    kfree(win->user_data);
    kfree(win);
}

void window_move(window_t *win, int32_t x, int32_t y)
{
    win->x = x;
    win->y = y;
    win->client_x = x + WINDOW_BORDER_WIDTH;
    win->client_y = y + WINDOW_TITLE_HEIGHT;
}

/* ============================================================================
 * Drawing the window itself
 * ============================================================================ */

/* Below and to the right, fading out away from the window */
static void draw_shadow(const window_t *win)
{
    for (int32_t i = 0; i < SHADOW_SIZE; i++) {
        uint32_t alpha = (uint32_t)(SHADOW_SIZE - i) * 24;
        fb_blend_rect(win->x + win->width + i, win->y + SHADOW_SIZE,
                      1, win->height - SHADOW_SIZE + i, 0xFF000000, alpha);
        fb_blend_rect(win->x + SHADOW_SIZE, win->y + win->height + i,
                      win->width - SHADOW_SIZE + i + 1, 1, 0xFF000000, alpha);
    }
}

static void draw_frame(const window_t *win)
{
    uint32_t bar = win->focused ? THEME_ACCENT : THEME_SURFACE_3;
    int32_t close_x = win->x + win->width - CLOSE_SIZE - CLOSE_MARGIN;
    int32_t close_y = win->y + CLOSE_TOP;
    int32_t cx = close_x + CLOSE_SIZE / 2;
    int32_t cy = close_y + CLOSE_SIZE / 2;

    fb_fill_rect(win->x, win->y, win->width, WINDOW_TITLE_HEIGHT, bar);
    fb_puts_large(win->x + 8, win->y + (WINDOW_TITLE_HEIGHT - 16) / 2, win->title,
                  win->focused ? THEME_BG_DEEP : THEME_TEXT_SECONDARY, bar);

    fb_fill_rect(close_x, close_y, CLOSE_SIZE, CLOSE_SIZE, THEME_DANGER);
    fb_draw_line(cx - 4, cy - 4, cx + 4, cy + 4, THEME_TEXT_PRIMARY);
    fb_draw_line(cx - 4, cy + 4, cx + 4, cy - 4, THEME_TEXT_PRIMARY);

    fb_draw_rect(win->x, win->y, win->width, win->height,
                 win->focused ? THEME_BORDER_STRONG : THEME_BORDER_SUBTLE);
}

/* It opens in 180 ms, sliding up 4 pixels as it fades in, and closes in 120 ms,
 * fading out. */
void window_draw(window_t *win)
{
    uint64_t now = timer_get_uptime_ms();
    int32_t y = win->y;
    int32_t shown = ease_out_cubic_q8(anim_progress_q8(now, win->opened_ms, OPEN_ANIM_MS));

    window_move(win, win->x, y + OPEN_SLIDE_PX - ((OPEN_SLIDE_PX * shown) >> 8));
    if (win->closing_ms != 0) {
        shown = ANIM_Q8_ONE -
                ease_out_cubic_q8(anim_progress_q8(now, win->closing_ms, WINDOW_CLOSE_ANIM_MS));
    }

    if (win->focused && shown == ANIM_Q8_ONE) {
        draw_shadow(win);
    }
    draw_frame(win);
    if (win->on_paint != NULL) {
        win->on_paint(win);
    }
    fb_blend_rect(win->x, win->y, win->width, win->height, THEME_BG_DEEP,
                  (uint32_t)(ANIM_Q8_ONE - shown));

    window_move(win, win->x, y);
}

/* ============================================================================
 * Where a point is
 * ============================================================================ */

bool window_contains_point(const window_t *win, int32_t x, int32_t y)
{
    return x >= win->x && x < win->x + win->width &&
           y >= win->y && y < win->y + win->height;
}

bool window_in_title_bar(const window_t *win, int32_t x, int32_t y)
{
    return window_contains_point(win, x, y) && y < win->y + WINDOW_TITLE_HEIGHT;
}

bool window_in_close_button(const window_t *win, int32_t x, int32_t y)
{
    int32_t close_x = win->x + win->width - CLOSE_SIZE - CLOSE_MARGIN;
    int32_t close_y = win->y + CLOSE_TOP;

    return x >= close_x && x < close_x + CLOSE_SIZE &&
           y >= close_y && y < close_y + CLOSE_SIZE;
}

/* ============================================================================
 * Drawing in the client area
 * ============================================================================ */

void window_clear(window_t *win, uint32_t color)
{
    fb_fill_rect(win->client_x, win->client_y, win->client_width, win->client_height, color);
}

void window_fill_rect(window_t *win, int32_t x, int32_t y,
                      int32_t w, int32_t h, uint32_t color)
{
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (w > win->client_width - x) {
        w = win->client_width - x;
    }
    if (h > win->client_height - y) {
        h = win->client_height - y;
    }
    fb_fill_rect(win->client_x + x, win->client_y + y, w, h, color);
}

void window_draw_rect(window_t *win, int32_t x, int32_t y,
                      int32_t w, int32_t h, uint32_t color)
{
    window_fill_rect(win, x, y, w, 1, color);
    window_fill_rect(win, x, y + h - 1, w, 1, color);
    window_fill_rect(win, x, y, 1, h, color);
    window_fill_rect(win, x + w - 1, y, 1, h, color);
}

/* Whether a character of this height is all inside */
static bool fits(const window_t *win, int32_t x, int32_t y, int32_t height)
{
    return x >= 0 && y >= 0 && x + 8 <= win->client_width && y + height <= win->client_height;
}

void window_putchar_large(window_t *win, int32_t x, int32_t y,
                          char c, uint32_t fg, uint32_t bg)
{
    if (fits(win, x, y, 16)) {
        fb_putchar_large(win->client_x + x, win->client_y + y, c, fg, bg);
    }
}

void window_puts_large(window_t *win, int32_t x, int32_t y,
                       const char *text, uint32_t fg, uint32_t bg)
{
    for (; *text != '\0'; text++, x += 8) {
        window_putchar_large(win, x, y, *text, fg, bg);
    }
}

void window_puts(window_t *win, int32_t x, int32_t y,
                 const char *text, uint32_t fg, uint32_t bg)
{
    for (; *text != '\0'; text++, x += 8) {
        if (fits(win, x, y, 8)) {
            fb_putchar(win->client_x + x, win->client_y + y, *text, fg, bg);
        }
    }
}

/* ============================================================================
 * End of window.c
 * ============================================================================ */
