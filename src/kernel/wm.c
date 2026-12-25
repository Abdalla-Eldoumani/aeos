/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/wm.c
 * Description: Window Manager implementation
 * ============================================================================ */

#include <aeos/wm.h>
#include <aeos/desktop.h>
#include <aeos/event.h>
#include <aeos/framebuffer.h>
#include <aeos/kprintf.h>
#include <aeos/notify.h>
#include <aeos/scheduler.h>
#include <aeos/timer.h>
#include <aeos/virtio_gpu.h>
#include <aeos/virtio_input.h>
#include <aeos/window.h>

#define CURSOR_WIDTH    12
#define CURSOR_HEIGHT   20
#define FRAME_MS        33

/* How much of a window stays on the screen when it's dragged over the edge */
#define DRAG_KEEP       32

static struct {
    window_t *bottom;
    window_t *top;
    window_t *focused;
    bool needs_redraw;

    int32_t mouse_x;
    int32_t mouse_y;

    window_t *drag_window;
    int32_t drag_x;             /* where on the window the mouse holds it */
    int32_t drag_y;

    /* While Alt is held, Tab moves the focus and leaves the windows where they
     * are, so it can go past the second one. */
    bool alt_tab_active;
} wm = {
    .mouse_x = FB_WIDTH / 2,
    .mouse_y = FB_HEIGHT / 2,
};

/* The mouse pointer: 1 is black, 2 is white, 0 is see-through */
static const uint8_t cursor_bitmap[CURSOR_HEIGHT][CURSOR_WIDTH] = {
    {1,0,0,0,0,0,0,0,0,0,0,0},
    {1,1,0,0,0,0,0,0,0,0,0,0},
    {1,2,1,0,0,0,0,0,0,0,0,0},
    {1,2,2,1,0,0,0,0,0,0,0,0},
    {1,2,2,2,1,0,0,0,0,0,0,0},
    {1,2,2,2,2,1,0,0,0,0,0,0},
    {1,2,2,2,2,2,1,0,0,0,0,0},
    {1,2,2,2,2,2,2,1,0,0,0,0},
    {1,2,2,2,2,2,2,2,1,0,0,0},
    {1,2,2,2,2,2,2,2,2,1,0,0},
    {1,2,2,2,2,2,2,2,2,2,1,0},
    {1,2,2,2,2,2,2,1,1,1,1,1},
    {1,2,2,2,1,2,2,1,0,0,0,0},
    {1,2,2,1,0,1,2,2,1,0,0,0},
    {1,2,1,0,0,1,2,2,1,0,0,0},
    {1,1,0,0,0,0,1,2,2,1,0,0},
    {1,0,0,0,0,0,1,2,2,1,0,0},
    {0,0,0,0,0,0,0,1,2,2,1,0},
    {0,0,0,0,0,0,0,1,2,2,1,0},
    {0,0,0,0,0,0,0,0,1,1,0,0}
};

/* ============================================================================
 * The list of windows
 * ============================================================================ */

static void list_add_top(window_t *win)
{
    win->prev = wm.top;
    win->next = NULL;
    if (wm.top != NULL) {
        wm.top->next = win;
    } else {
        wm.bottom = win;
    }
    wm.top = win;
}

static void list_remove(window_t *win)
{
    if (win->prev != NULL) {
        win->prev->next = win->next;
    } else {
        wm.bottom = win->next;
    }
    if (win->next != NULL) {
        win->next->prev = win->prev;
    } else {
        wm.top = win->prev;
    }
}

/* Move the focus and leave the order alone. */
static void set_focus(window_t *win)
{
    if (wm.focused != NULL) {
        wm.focused->focused = false;
    }
    wm.focused = win;
    if (win != NULL) {
        win->focused = true;
    }
    wm.needs_redraw = true;
}

void wm_register_window(window_t *win)
{
    win->opened_ms = timer_get_uptime_ms();
    list_add_top(win);
    set_focus(win);
}

void wm_focus_window(window_t *win)
{
    list_remove(win);
    list_add_top(win);
    set_focus(win);
}

window_t *wm_get_window_list(void)
{
    return wm.bottom;
}

static void close_window(window_t *win)
{
    if (win->closing_ms == 0) {
        win->closing_ms = timer_get_uptime_ms();
        wm.needs_redraw = true;
    }
}

/* Free the windows that have faded out. */
static void reap_closed_windows(void)
{
    uint64_t now = timer_get_uptime_ms();
    window_t *next;

    for (window_t *win = wm.bottom; win != NULL; win = next) {
        next = win->next;
        if (win->closing_ms == 0 || now - win->closing_ms < WINDOW_CLOSE_ANIM_MS) {
            continue;
        }
        if (win->on_close != NULL) {
            win->on_close(win);
        }
        if (wm.drag_window == win) {
            wm.drag_window = NULL;
        }
        list_remove(win);
        if (wm.focused == win) {
            wm.focused = NULL;
            set_focus(wm.top);
        }
        window_destroy(win);
        wm.needs_redraw = true;
    }
}

/* The next open window below this one, starting again from the top. */
static window_t *next_window(window_t *from)
{
    window_t *win = from;

    do {
        win = win->prev != NULL ? win->prev : wm.top;
    } while (win != from && win->closing_ms != 0);
    return win;
}

/* ============================================================================
 * Drawing
 * ============================================================================ */

static void draw_cursor(void)
{
    for (int32_t j = 0; j < CURSOR_HEIGHT; j++) {
        for (int32_t i = 0; i < CURSOR_WIDTH; i++) {
            if (cursor_bitmap[j][i] != 0) {
                fb_putpixel(wm.mouse_x + i, wm.mouse_y + j,
                            cursor_bitmap[j][i] == 1 ? 0xFF000000 : 0xFFFFFFFF);
            }
        }
    }
}

static void draw_frame(void)
{
    wm.needs_redraw = false;

    desktop_paint();
    for (window_t *win = wm.bottom; win != NULL; win = win->next) {
        window_draw(win);
    }
    desktop_paint_bars(wm.mouse_x, wm.mouse_y);
    notify_render();
    draw_cursor();
    virtio_gpu_update_display();
}

/* ============================================================================
 * Events
 * ============================================================================ */

static void mouse_down(const mouse_event_t *mouse)
{
    if (!(mouse->buttons & MOUSE_BUTTON_LEFT) || desktop_click_bars(mouse->x, mouse->y)) {
        return;
    }

    window_t *win = wm.top;
    while (win != NULL && !window_contains_point(win, mouse->x, mouse->y)) {
        win = win->prev;
    }
    if (win == NULL) {
        desktop_click(mouse->x, mouse->y);
        return;
    }
    if (win->closing_ms != 0) {
        return;
    }

    wm_focus_window(win);
    if (window_in_close_button(win, mouse->x, mouse->y)) {
        close_window(win);
    } else if (window_in_title_bar(win, mouse->x, mouse->y)) {
        wm.drag_window = win;
        wm.drag_x = mouse->x - win->x;
        wm.drag_y = mouse->y - win->y;
    } else if (win->on_mouse != NULL) {
        mouse_event_t inside = *mouse;
        inside.x -= win->client_x;
        inside.y -= win->client_y;
        win->on_mouse(win, &inside);
    }
}

static int32_t clamp(int32_t value, int32_t min, int32_t max)
{
    return value < min ? min : value > max ? max : value;
}

static void mouse_move(const mouse_event_t *mouse)
{
    window_t *win = wm.drag_window;

    wm.mouse_x = mouse->x;
    wm.mouse_y = mouse->y;
    if (win != NULL) {
        window_move(win,
                    clamp(mouse->x - wm.drag_x, DRAG_KEEP - win->width, FB_WIDTH - DRAG_KEEP),
                    clamp(mouse->y - wm.drag_y, 0,
                          FB_HEIGHT - TASKBAR_HEIGHT - WINDOW_TITLE_HEIGHT));
    }
}

static void key_down(key_event_t *key)
{
    if (key->keycode == KEY_TAB && (key->modifiers & MOD_ALT)) {
        if (wm.focused != NULL) {
            wm.alt_tab_active = true;
            set_focus(next_window(wm.focused));
        }
        return;
    }
    if (key->keycode == KEY_F4 && (key->modifiers & MOD_ALT)) {
        if (wm.focused != NULL) {
            close_window(wm.focused);
        }
        return;
    }
    /* Escape closes what is open on top. The window gets it when there is
     * nothing to close. */
    if (key->keycode == KEY_ESCAPE) {
        bool closed = desktop_close_menu();
        if (notify_active()) {
            notify_dismiss_all();
            closed = true;
        }
        if (closed) {
            return;
        }
    }
    if (wm.focused != NULL && wm.focused->closing_ms == 0 && wm.focused->on_key != NULL) {
        wm.focused->on_key(wm.focused, key);
    }
}

static void key_up(const key_event_t *key)
{
    if ((key->keycode == KEY_LEFTALT || key->keycode == KEY_RIGHTALT) && wm.alt_tab_active) {
        wm.alt_tab_active = false;
        if (wm.focused != NULL) {
            wm_focus_window(wm.focused);
        }
    }
}

static void handle_event(event_t *event)
{
    wm.needs_redraw = true;

    switch (event->type) {
        case EVENT_MOUSE_MOVE:
            mouse_move(&event->data.mouse);
            break;
        case EVENT_MOUSE_BUTTON_DOWN:
            mouse_down(&event->data.mouse);
            break;
        case EVENT_MOUSE_BUTTON_UP:
            wm.drag_window = NULL;
            break;
        case EVENT_KEY_DOWN:
            key_down(&event->data.key);
            break;
        case EVENT_KEY_UP:
            key_up(&event->data.key);
            break;
        default:
            break;
    }
}

void wm_run(void)
{
    event_t event;
    uint64_t last_frame = 0;

    klog_info("Starting window manager main loop");

    while (1) {
        event_poll();
        virtio_input_poll();
        while (event_pop(&event)) {
            handle_event(&event);
        }
        reap_closed_windows();

        /* 30 frames a second whether or not anything happened, for the clock,
         * the animations and the graphs. Adding to the last time and not
         * starting from now keeps the average right, since this loop only looks
         * every 10 ms. An event redraws at once. */
        uint64_t now = timer_get_uptime_ms();
        if (now - last_frame >= FRAME_MS) {
            last_frame = (now - last_frame < 4 * FRAME_MS) ? last_frame + FRAME_MS : now;
            wm.needs_redraw = true;
        }
        if (wm.needs_redraw) {
            draw_frame();
        }

        sleep_ms(10);
    }
}

/* ============================================================================
 * End of wm.c
 * ============================================================================ */
