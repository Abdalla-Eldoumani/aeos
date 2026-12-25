/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/window.h
 * Description: Window structure and management
 * ============================================================================ */

#ifndef AEOS_WINDOW_H
#define AEOS_WINDOW_H

#include <aeos/types.h>
#include <aeos/event.h>
#include <aeos/theme.h>

/* Window title maximum length */
#define WINDOW_TITLE_MAX 64

/* What is around the client area, which is where the app draws */
#define WINDOW_TITLE_HEIGHT     24
#define WINDOW_BORDER_WIDTH     1

/* How long a window takes to fade out before it's gone */
#define WINDOW_CLOSE_ANIM_MS    120

struct window;

typedef void (*window_paint_fn)(struct window *win);
typedef void (*window_key_fn)(struct window *win, key_event_t *key);
typedef void (*window_mouse_fn)(struct window *win, mouse_event_t *mouse);
typedef void (*window_close_fn)(struct window *win);

typedef struct window {
    uint32_t id;                /* Goes up by one with every window */
    char title[WINDOW_TITLE_MAX];

    /* With the title bar and the border, on the screen */
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;

    /* Without them */
    int32_t client_x;
    int32_t client_y;
    int32_t client_width;
    int32_t client_height;

    bool focused;
    uint64_t opened_ms;
    uint64_t closing_ms;        /* When it was told to close, or 0 */

    /* Any of these can be NULL. on_mouse gets coordinates in the client area.
     * on_close is for more than freeing user_data, which happens anyway. */
    window_paint_fn on_paint;
    window_key_fn on_key;
    window_mouse_fn on_mouse;
    window_close_fn on_close;

    void *user_data;            /* From kmalloc, or NULL */

    /* The window manager's list, from the bottom window to the top one */
    struct window *next;
    struct window *prev;
} window_t;

/**
 * Create a window. The size is of the whole window. Returns NULL when there is
 * no memory. It shows up after wm_register_window.
 */
window_t *window_create(const char *title, int32_t x, int32_t y,
                        int32_t width, int32_t height);

/**
 * Free the window and its user_data.
 */
void window_destroy(window_t *win);

void window_move(window_t *win, int32_t x, int32_t y);

/**
 * Draw the whole window, wherever its opening or closing animation is.
 */
void window_draw(window_t *win);

bool window_contains_point(const window_t *win, int32_t x, int32_t y);
bool window_in_title_bar(const window_t *win, int32_t x, int32_t y);
bool window_in_close_button(const window_t *win, int32_t x, int32_t y);

/*
 * Drawing in the client area. Text and filled rectangles are cut off at its
 * edges.
 */
void window_clear(window_t *win, uint32_t color);
void window_fill_rect(window_t *win, int32_t x, int32_t y,
                      int32_t w, int32_t h, uint32_t color);
void window_draw_rect(window_t *win, int32_t x, int32_t y,
                      int32_t w, int32_t h, uint32_t color);

/**
 * Text in the 8x8 font, and the same in 8x16.
 */
void window_puts(window_t *win, int32_t x, int32_t y,
                 const char *text, uint32_t fg, uint32_t bg);
void window_puts_large(window_t *win, int32_t x, int32_t y,
                       const char *text, uint32_t fg, uint32_t bg);
void window_putchar_large(window_t *win, int32_t x, int32_t y,
                          char c, uint32_t fg, uint32_t bg);

#endif /* AEOS_WINDOW_H */
