/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/notify.c
 * Description: Messages that slide in at the top right and fade out
 * ============================================================================ */

#include <aeos/notify.h>
#include <aeos/anim.h>
#include <aeos/framebuffer.h>
#include <aeos/string.h>
#include <aeos/theme.h>
#include <aeos/timer.h>
#include <aeos/types.h>

#define MAX_TOASTS  3
#define WIDTH       280
#define HEIGHT      48
#define MARGIN      16
#define GAP         8
#define TEXT_MAX    30

#define SLIDE_MS    220
#define VISIBLE_MS  4000
#define FADE_MS     240

typedef struct {
    char text[TEXT_MAX + 1];
    uint32_t color;
    uint64_t posted_ms;
} toast_t;

/* The newest first */
static toast_t toasts[MAX_TOASTS];
static int count;

static void post(const char *msg, uint32_t color)
{
    for (int i = MAX_TOASTS - 1; i > 0; i--) {
        toasts[i] = toasts[i - 1];
    }
    if (count < MAX_TOASTS) {
        count++;
    }
    strncpy(toasts[0].text, msg, TEXT_MAX);
    toasts[0].text[TEXT_MAX] = '\0';
    toasts[0].color = color;
    toasts[0].posted_ms = timer_get_uptime_ms();
}

void notify_info(const char *msg)
{
    post(msg, THEME_ACCENT);
}

void notify_error(const char *msg)
{
    post(msg, THEME_DANGER);
}

bool notify_active(void)
{
    return count > 0;
}

void notify_dismiss_all(void)
{
    uint64_t now = timer_get_uptime_ms();

    for (int i = 0; i < count; i++) {
        if (now - toasts[i].posted_ms < SLIDE_MS + VISIBLE_MS) {
            toasts[i].posted_ms = now - SLIDE_MS - VISIBLE_MS;
        }
    }
}

void notify_render(void)
{
    uint64_t now = timer_get_uptime_ms();

    while (count > 0 && now - toasts[count - 1].posted_ms >= SLIDE_MS + VISIBLE_MS + FADE_MS) {
        count--;
    }

    for (int i = 0; i < count; i++) {
        const toast_t *t = &toasts[i];
        int32_t in = ease_out_cubic_q8(anim_progress_q8(now, t->posted_ms, SLIDE_MS));
        int32_t out = ease_out_cubic_q8(anim_progress_q8(now, t->posted_ms + SLIDE_MS + VISIBLE_MS,
                                                         FADE_MS));
        int32_t x = FB_WIDTH - (WIDTH + MARGIN) * in / ANIM_Q8_ONE;
        int32_t y = MARGIN + i * (HEIGHT + GAP);

        fb_fill_rect(x, y, WIDTH, HEIGHT, THEME_SURFACE_2);
        fb_draw_rect(x, y, WIDTH, HEIGHT, THEME_BORDER_STRONG);
        fb_fill_rect(x + 16, y + (HEIGHT - 8) / 2, 8, 8, t->color);
        fb_puts_large(x + 34, y + (HEIGHT - 16) / 2, t->text, THEME_TEXT_PRIMARY, THEME_SURFACE_2);
        fb_blend_rect(x, y, WIDTH, HEIGHT, THEME_BG_DEEP, (uint32_t)out);
    }
}

/* ============================================================================
 * End of notify.c
 * ============================================================================ */
