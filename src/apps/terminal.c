/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/apps/terminal.c
 * Description: Terminal emulator application
 * ============================================================================ */

#include <aeos/apps/terminal.h>
#include <aeos/heap.h>
#include <aeos/kprintf.h>
#include <aeos/shell.h>
#include <aeos/string.h>
#include <aeos/timer.h>
#include <aeos/window.h>
#include <aeos/wm.h>

/* Almost the whole width of the screen, and down to the taskbar */
#define WIDTH           634
#define HEIGHT          385
#define PAD             4
#define CHAR_WIDTH      8
#define CHAR_HEIGHT     16
#define COLS ((WIDTH - 2 * WINDOW_BORDER_WIDTH - 2 * PAD) / CHAR_WIDTH)
#define ROWS ((HEIGHT - WINDOW_TITLE_HEIGHT - WINDOW_BORDER_WIDTH - 2 * PAD) / CHAR_HEIGHT)
#define SCROLLBACK_LINES 200

/* Indexes into term_colors */
#define TERM_COLOR_BLACK    0
#define TERM_COLOR_GREEN    2
#define TERM_COLOR_BLUE     4
#define TERM_COLOR_WHITE    7

typedef struct {
    char ch;
    uint8_t fg;
    uint8_t bg;
} terminal_cell_t;

typedef enum {
    ANSI_NORMAL = 0,
    ANSI_ESC    = 1,   /* saw ESC, expect '[' */
    ANSI_CSI    = 2    /* inside CSI, collecting params and final byte */
} ansi_state_t;

typedef struct {
    terminal_cell_t cells[ROWS][COLS];
    uint32_t cursor_x;
    uint32_t cursor_y;
    uint8_t current_fg;
    uint8_t current_bg;
    bool cursor_visible;

    /* The command being typed */
    char input_buffer[SHELL_MAX_LINE];
    uint32_t input_pos;
    int history_back;           /* which old one it is, or -1 */

    /* The escape sequence being read */
    ansi_state_t ansi_state;
    bool     ansi_private;      /* it starts with ? */
    bool     ansi_seen_param;
    uint8_t  ansi_param_count;  /* index of the parameter being read */
    uint16_t ansi_params[8];

    /* The lines that scrolled off the top, as a ring. scrollback_head is the
     * next slot to write. viewport_offset is how many rows back the window
     * shows, and 0 is the live screen. */
    terminal_cell_t scrollback[SCROLLBACK_LINES][COLS];
    uint32_t scrollback_head;
    uint32_t scrollback_count;
    uint32_t viewport_offset;
} terminal_t;

/* The 16 colours escape sequences can ask for */
static const uint32_t term_colors[] = {
    0xFF000000,  /* Black */
    0xFFCC0000,  /* Red */
    0xFF00CC00,  /* Green */
    0xFFCCCC00,  /* Yellow */
    0xFF0066CC,  /* Blue */
    0xFFCC00CC,  /* Magenta */
    0xFF00CCCC,  /* Cyan */
    0xFFCCCCCC,  /* White */
    /* Bright variants */
    0xFF666666,  /* Bright Black */
    0xFFFF0000,  /* Bright Red */
    0xFF00FF00,  /* Bright Green */
    0xFFFFFF00,  /* Bright Yellow */
    0xFF0099FF,  /* Bright Blue */
    0xFFFF00FF,  /* Bright Magenta */
    0xFF00FFFF,  /* Bright Cyan */
    0xFFFFFFFF   /* Bright White */
};

static void terminal_putchar(terminal_t *term, char c);

/* The terminal whose command is running */
static terminal_t *active_terminal;

static void terminal_kprintf_hook(char c)
{
    terminal_putchar(active_terminal, c);
}

/* Move everything up a line. The one at the top goes into the scrollback. */
static void terminal_scroll(terminal_t *term)
{
    uint32_t row, col;

    for (col = 0; col < COLS; col++) {
        term->scrollback[term->scrollback_head][col] = term->cells[0][col];
    }
    term->scrollback_head = (term->scrollback_head + 1) % SCROLLBACK_LINES;
    if (term->scrollback_count < SCROLLBACK_LINES) {
        term->scrollback_count++;
    }

    for (row = 0; row < ROWS - 1; row++) {
        for (col = 0; col < COLS; col++) {
            term->cells[row][col] = term->cells[row + 1][col];
        }
    }

    for (col = 0; col < COLS; col++) {
        term->cells[ROWS - 1][col] = (terminal_cell_t){ ' ', term->current_fg, term->current_bg };
    }
}

/* What a row of the window shows. viewport_offset never goes past the oldest
 * line in the scrollback. */
static const terminal_cell_t *viewport_row(const terminal_t *term, uint32_t row)
{
    uint32_t line = term->scrollback_count - term->viewport_offset + row;

    if (line >= term->scrollback_count) {
        return term->cells[line - term->scrollback_count];
    }
    if (term->scrollback_count == SCROLLBACK_LINES) {
        line += term->scrollback_head;
    }
    return term->scrollback[line % SCROLLBACK_LINES];
}

static void terminal_clear(terminal_t *term)
{
    for (uint32_t row = 0; row < ROWS; row++) {
        for (uint32_t col = 0; col < COLS; col++) {
            term->cells[row][col] = (terminal_cell_t){ ' ', term->current_fg, term->current_bg };
        }
    }
    term->cursor_x = 0;
    term->cursor_y = 0;
}

/* ============================================================================
 * Escape sequences
 * ============================================================================ */

static void ansi_reset_parser(terminal_t *term)
{
    term->ansi_state       = ANSI_NORMAL;
    term->ansi_private     = false;
    term->ansi_seen_param  = false;
    term->ansi_param_count = 0;
    term->ansi_params[0]   = 0;
}

/* Do what a finished sequence says. The ones this terminal doesn't know, such as
 * bold, do nothing. */
static void ansi_dispatch(terminal_t *term, char final)
{
    uint32_t row, col, i;
    uint16_t p;
    uint8_t  swap;

    if (term->ansi_private) {
        if (term->ansi_param_count >= 1 && term->ansi_params[0] == 25) {
            if (final == 'l') {
                term->cursor_visible = false;
            } else if (final == 'h') {
                term->cursor_visible = true;
            }
        }
        return;
    }

    switch (final) {
    case 'H':
    case 'f':
        row = (term->ansi_param_count >= 1 && term->ansi_params[0] > 0)
              ? (uint32_t)(term->ansi_params[0] - 1) : 0;
        col = (term->ansi_param_count >= 2 && term->ansi_params[1] > 0)
              ? (uint32_t)(term->ansi_params[1] - 1) : 0;
        if (row >= ROWS) row = ROWS - 1;
        if (col >= COLS) col = COLS - 1;
        term->cursor_y = row;
        term->cursor_x = col;
        break;

    case 'J':
        if (term->ansi_param_count == 0 || term->ansi_params[0] == 2) {
            terminal_clear(term);
        }
        break;

    case 'K':
        for (col = term->cursor_x; col < COLS; col++) {
            term->cells[term->cursor_y][col] =
                (terminal_cell_t){ ' ', term->current_fg, term->current_bg };
        }
        break;

    case 'm':
        if (term->ansi_param_count == 0) {
            term->current_fg = TERM_COLOR_WHITE;
            term->current_bg = TERM_COLOR_BLACK;
            break;
        }
        for (i = 0; i < term->ansi_param_count; i++) {
            p = term->ansi_params[i];
            if (p == 0) {
                term->current_fg = TERM_COLOR_WHITE;
                term->current_bg = TERM_COLOR_BLACK;
            } else if (p == 7) {
                swap = term->current_fg;
                term->current_fg = term->current_bg;
                term->current_bg = swap;
            } else if (p >= 30 && p <= 37) {
                term->current_fg = (uint8_t)(p - 30);
            } else if (p >= 40 && p <= 47) {
                term->current_bg = (uint8_t)(p - 40);
            } else if (p >= 90 && p <= 97) {
                term->current_fg = (uint8_t)(p - 90 + 8);
            } else if (p >= 100 && p <= 107) {
                term->current_bg = (uint8_t)(p - 100 + 8);
            }
        }
        break;

    default:
        break;
    }
}

/* Take the next byte of a sequence that has begun. One that makes no sense is
 * dropped. */
static void ansi_feed(terminal_t *term, char c)
{
    if (term->ansi_state == ANSI_ESC) {
        if (c == '[') {
            term->ansi_state = ANSI_CSI;
            return;
        }
        ansi_reset_parser(term);
        return;
    }

    if (c == '?' && !term->ansi_seen_param && term->ansi_param_count == 0) {
        term->ansi_private = true;
        return;
    }
    if (c >= '0' && c <= '9') {
        if (term->ansi_param_count < 8) {
            term->ansi_params[term->ansi_param_count] =
                (uint16_t)(term->ansi_params[term->ansi_param_count] * 10
                           + (uint16_t)(c - '0'));
            term->ansi_seen_param = true;
        }
        return;
    }
    if (c == ';') {
        if (term->ansi_param_count < 7) {
            term->ansi_param_count++;
            term->ansi_params[term->ansi_param_count] = 0;
        }
        return;
    }
    /* The last byte. ansi_param_count was an index until now. */
    if (term->ansi_seen_param) {
        term->ansi_param_count++;
    }
    ansi_dispatch(term, c);
    ansi_reset_parser(term);
}

/* ============================================================================
 * Printing
 * ============================================================================ */

static void terminal_putchar(terminal_t *term, char c)
{
    if (term->ansi_state != ANSI_NORMAL) {
        ansi_feed(term, c);
        return;
    }

    if (c == 0x1B) {
        term->ansi_state = ANSI_ESC;
    } else if (c == '\n') {
        term->cursor_x = 0;
        term->cursor_y++;
    } else if (c == '\r') {
        term->cursor_x = 0;
    } else if (c == '\b') {
        if (term->cursor_x > 0) {
            term->cursor_x--;
        }
    } else if (c == '\t') {
        term->cursor_x = (term->cursor_x + 8) & ~7u;
    } else if (c >= 32 && c < 127) {
        term->cells[term->cursor_y][term->cursor_x] =
            (terminal_cell_t){ c, term->current_fg, term->current_bg };
        term->cursor_x++;
    }

    if (term->cursor_x >= COLS) {
        term->cursor_x = 0;
        term->cursor_y++;
    }
    if (term->cursor_y >= ROWS) {
        terminal_scroll(term);
        term->cursor_y--;
    }
}

static void terminal_puts(terminal_t *term, const char *str)
{
    while (*str != '\0') {
        terminal_putchar(term, *str++);
    }
}

static void terminal_show_prompt(terminal_t *term)
{
    terminal_puts(term, "\033[32maeos\033[0m:\033[94m");
    terminal_puts(term, shell_cwd());
    terminal_puts(term, "\033[0m$ ");
}

/* ============================================================================
 * The window
 * ============================================================================ */

/* The desktop waits while the command runs. It goes on drawing when the command
 * has finished, or after Ctrl+C if that was a program. */
static void run_command(terminal_t *term)
{
    active_terminal = term;
    kprintf_output_hook = terminal_kprintf_hook;
    shell_run_line(term->input_buffer);
    kprintf_output_hook = NULL;
}

/* Take the last n characters that were typed back off the screen. */
static void rub_out(terminal_t *term, uint32_t n)
{
    for (; n > 0 && term->input_pos > 0; n--) {
        term->input_pos--;
        if (term->cursor_x > 0) {
            term->cursor_x--;
        } else if (term->cursor_y > 0) {
            term->cursor_y--;
            term->cursor_x = COLS - 1;
        }
        term->cells[term->cursor_y][term->cursor_x].ch = ' ';
    }
}

static void terminal_key(window_t *win, key_event_t *key)
{
    terminal_t *term = win->user_data;

    /* A page up and down leaves one line of the old one. */
    if (key->keycode == KEY_PAGE_UP) {
        term->viewport_offset += ROWS - 1;
        if (term->viewport_offset > term->scrollback_count) {
            term->viewport_offset = term->scrollback_count;
        }
        return;
    }
    if (key->keycode == KEY_PAGE_DOWN) {
        term->viewport_offset -= term->viewport_offset < ROWS - 1 ? term->viewport_offset : ROWS - 1;
        return;
    }

    /* Anything else goes back to the live screen. */
    term->viewport_offset = 0;

    if (key->ascii >= 32 && key->ascii < 127) {
        if (term->input_pos < sizeof(term->input_buffer) - 1) {
            term->input_buffer[term->input_pos++] = key->ascii;
            terminal_putchar(term, key->ascii);
        }
    } else if (key->keycode == KEY_ENTER) {
        terminal_putchar(term, '\n');
        term->input_buffer[term->input_pos] = '\0';
        history_add(term->input_buffer);
        run_command(term);
        term->input_pos = 0;
        term->history_back = -1;
        terminal_show_prompt(term);
    } else if (key->keycode == KEY_BACKSPACE) {
        rub_out(term, 1);
    } else if (key->keycode == KEY_ESCAPE) {
        rub_out(term, term->input_pos);
    } else if (key->keycode == KEY_UP || key->keycode == KEY_DOWN) {
        int to = term->history_back + (key->keycode == KEY_UP ? 1 : -1);
        const char *line = to == -1 ? "" : history_get(to);
        if (line != NULL) {
            rub_out(term, term->input_pos);
            strcpy(term->input_buffer, line);
            term->input_pos = (uint32_t)strlen(line);
            terminal_puts(term, line);
            term->history_back = to;
        }
    }
}

static void terminal_paint(window_t *win)
{
    const terminal_t *term = win->user_data;

    window_clear(win, term_colors[TERM_COLOR_BLACK]);
    for (uint32_t row = 0; row < ROWS; row++) {
        const terminal_cell_t *cells = viewport_row(term, row);
        for (uint32_t col = 0; col < COLS; col++) {
            if (cells[col].ch != ' ' || cells[col].bg != TERM_COLOR_BLACK) {
                window_putchar_large(win, PAD + (int32_t)col * CHAR_WIDTH,
                                     PAD + (int32_t)row * CHAR_HEIGHT, cells[col].ch,
                                     term_colors[cells[col].fg], term_colors[cells[col].bg]);
            }
        }
    }

    /* The cursor is on for half of every second. */
    if (term->viewport_offset == 0 && term->cursor_visible && timer_get_uptime_ms() % 1000 < 500) {
        window_putchar_large(win, PAD + (int32_t)term->cursor_x * CHAR_WIDTH,
                             PAD + (int32_t)term->cursor_y * CHAR_HEIGHT,
                             term->cells[term->cursor_y][term->cursor_x].ch,
                             term_colors[TERM_COLOR_BLACK], term_colors[TERM_COLOR_WHITE]);
    }
}

window_t *terminal_create(void)
{
    terminal_t *term = kcalloc(1, sizeof(*term));
    window_t *win = term != NULL ? window_create("Terminal", 4, 50, WIDTH, HEIGHT) : NULL;
    if (win == NULL) {
        kfree(term);
        return NULL;
    }

    term->current_fg = TERM_COLOR_WHITE;
    term->current_bg = TERM_COLOR_BLACK;
    term->cursor_visible = true;
    term->history_back = -1;
    terminal_clear(term);
    terminal_puts(term, "help lists the commands. exec /hello runs a program in user mode.\n\n");
    terminal_show_prompt(term);

    win->user_data = term;
    win->on_paint = terminal_paint;
    win->on_key = terminal_key;
    wm_register_window(win);
    return win;
}

/* ============================================================================
 * End of terminal.c
 * ============================================================================ */
