/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/apps/sysmon.c
 * Description: System monitor: CPU and heap over the last minute
 * ============================================================================ */

#include <aeos/apps/sysmon.h>
#include <aeos/heap.h>
#include <aeos/scheduler.h>
#include <aeos/string.h>
#include <aeos/theme.h>
#include <aeos/timer.h>
#include <aeos/window.h>
#include <aeos/wm.h>

#define SAMPLES      60     /* one a second */
#define BAR_WIDTH    4
#define PAD          10
#define GRAPH_WIDTH  (SAMPLES * BAR_WIDTH + 4)
#define GRAPH_HEIGHT 64
#define WIDTH        (GRAPH_WIDTH + 2 * PAD + 2 * WINDOW_BORDER_WIDTH)
#define HEIGHT       (WINDOW_TITLE_HEIGHT + WINDOW_BORDER_WIDTH + 2 * (GRAPH_HEIGHT + 24) + PAD)

typedef struct {
    uint8_t cpu[SAMPLES];       /* percentages, newest last */
    uint8_t heap[SAMPLES];
    uint64_t sampled_ms;
    uint64_t idle_ms;
} sysmon_t;

static void push(uint8_t samples[SAMPLES], uint64_t percent)
{
    memmove(samples, samples + 1, SAMPLES - 1);
    samples[SAMPLES - 1] = (uint8_t)(percent > 100 ? 100 : percent);
}

static void take_sample(sysmon_t *sm, uint64_t now)
{
    uint64_t elapsed = now - sm->sampled_ms;
    scheduler_stats_t sched;
    heap_stats_t heap;

    scheduler_get_stats(&sched);
    heap_get_stats(&heap);

    uint64_t idle = sched.idle_ms - sm->idle_ms;
    push(sm->cpu, idle < elapsed ? (elapsed - idle) * 100 / elapsed : 0);
    push(sm->heap, heap.used_size * 100 / heap.total_size);
    sm->sampled_ms = now;
    sm->idle_ms = sched.idle_ms;
}

static void draw_graph(window_t *win, int32_t y, const char *heading,
                       const uint8_t samples[SAMPLES], uint32_t color)
{
    window_puts_large(win, PAD, y, heading, THEME_TEXT_PRIMARY, THEME_SURFACE_1);
    y += 20;
    window_fill_rect(win, PAD, y, GRAPH_WIDTH, GRAPH_HEIGHT, THEME_BG_DEEP);
    window_draw_rect(win, PAD, y, GRAPH_WIDTH, GRAPH_HEIGHT, THEME_BORDER_SUBTLE);

    for (int i = 0; i < SAMPLES; i++) {
        int32_t height = samples[i] * (GRAPH_HEIGHT - 4) / 100;
        window_fill_rect(win, PAD + 2 + i * BAR_WIDTH, y + GRAPH_HEIGHT - 2 - height,
                         BAR_WIDTH - 1, height, color);
    }
}

static void sysmon_paint(window_t *win)
{
    sysmon_t *sm = win->user_data;
    uint64_t now = timer_get_uptime_ms();
    heap_stats_t heap;
    char text[40];

    if (now - sm->sampled_ms >= 1000) {
        take_sample(sm, now);
    }
    heap_get_stats(&heap);

    window_clear(win, THEME_SURFACE_1);
    snprintf(text, sizeof(text), "CPU 0: %u%%", sm->cpu[SAMPLES - 1]);
    draw_graph(win, 6, text, sm->cpu, THEME_SUCCESS);
    snprintf(text, sizeof(text), "Heap: %llu of %llu KB", heap.used_size / 1024, heap.total_size / 1024);
    draw_graph(win, 6 + 20 + GRAPH_HEIGHT + 4, text, sm->heap, THEME_ACCENT);
}

window_t *sysmon_create(void)
{
    sysmon_t *sm = kcalloc(1, sizeof(*sm));
    window_t *win = sm != NULL ? window_create("System Monitor", 280, 100, WIDTH, HEIGHT) : NULL;
    if (win == NULL) {
        kfree(sm);
        return NULL;
    }
    scheduler_stats_t sched;
    scheduler_get_stats(&sched);
    sm->idle_ms = sched.idle_ms;
    sm->sampled_ms = timer_get_uptime_ms();

    win->user_data = sm;
    win->on_paint = sysmon_paint;
    wm_register_window(win);
    return win;
}

/* ============================================================================
 * End of sysmon.c
 * ============================================================================ */
