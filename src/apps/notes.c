/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/apps/notes.c
 * Description: Notes, a plain text editor for /notes.txt. It keeps the text in
 *              the same editor_t as the shell's editor, without its modes:
 *              what you type goes in, and Ctrl+S saves.
 * ============================================================================ */

#include <aeos/apps/notes.h>
#include <aeos/editor.h>
#include <aeos/event.h>
#include <aeos/heap.h>
#include <aeos/string.h>
#include <aeos/theme.h>
#include <aeos/timer.h>
#include <aeos/window.h>
#include <aeos/wm.h>

#define NOTES_PATH "/notes.txt"
#define WIDTH      360
#define HEIGHT     300
#define PAD        6
#define COLS ((WIDTH - 2 * WINDOW_BORDER_WIDTH - 2 * PAD) / 8)
#define ROWS ((HEIGHT - WINDOW_TITLE_HEIGHT - WINDOW_BORDER_WIDTH - 2 * PAD) / 16)

static void notes_paint(window_t *win)
{
    const editor_t *ed = win->user_data;

    window_clear(win, THEME_SURFACE_1);
    for (int row = 0; row < ROWS && ed->scroll_row + row < ed->num_lines; row++) {
        const editor_line_t *line = &ed->lines[ed->scroll_row + row];
        for (int col = 0; col < COLS && ed->scroll_col + col < (int)line->len; col++) {
            window_putchar_large(win, PAD + col * 8, PAD + row * 16, line->chars[ed->scroll_col + col],
                                 THEME_TEXT_PRIMARY, THEME_SURFACE_1);
        }
    }

    /* The cursor is on for half of every second. */
    if (timer_get_uptime_ms() % 1000 < 500) {
        window_fill_rect(win, PAD + (ed->cursor_col - ed->scroll_col) * 8,
                         PAD + (ed->cursor_row - ed->scroll_row) * 16 + 14, 8, 2, THEME_ACCENT);
    }
}

/* Scroll so that the cursor is in the window. */
static void follow_cursor(editor_t *ed)
{
    if (ed->cursor_col > (int)ed->lines[ed->cursor_row].len) {
        ed->cursor_col = (int)ed->lines[ed->cursor_row].len;
    }
    if (ed->cursor_row < ed->scroll_row) {
        ed->scroll_row = ed->cursor_row;
    } else if (ed->cursor_row >= ed->scroll_row + ROWS) {
        ed->scroll_row = ed->cursor_row - ROWS + 1;
    }
    if (ed->cursor_col < ed->scroll_col) {
        ed->scroll_col = ed->cursor_col;
    } else if (ed->cursor_col >= ed->scroll_col + COLS) {
        ed->scroll_col = ed->cursor_col - COLS + 1;
    }
}

static void notes_key(window_t *win, key_event_t *key)
{
    editor_t *ed = win->user_data;

    if (key->modifiers & MOD_CTRL) {
        if (key->keycode == KEY_S) {
            editor_save(ed);
        }
        return;
    }

    switch (key->keycode) {
    case KEY_ENTER:
        editor_insert_newline(ed);
        break;
    case KEY_BACKSPACE:
        editor_backspace(ed);
        break;
    case KEY_DELETE:
        editor_delete_char(ed);
        break;
    case KEY_TAB:
        for (int i = 0; i < 4; i++) {
            editor_insert_char(ed, ' ');
        }
        break;
    case KEY_LEFT:
        if (ed->cursor_col > 0) {
            ed->cursor_col--;
        } else if (ed->cursor_row > 0) {
            ed->cursor_row--;
            ed->cursor_col = (int)ed->lines[ed->cursor_row].len;
        }
        break;
    case KEY_RIGHT:
        if (ed->cursor_col < (int)ed->lines[ed->cursor_row].len) {
            ed->cursor_col++;
        } else if (ed->cursor_row + 1 < ed->num_lines) {
            ed->cursor_row++;
            ed->cursor_col = 0;
        }
        break;
    case KEY_UP:
        ed->cursor_row -= ed->cursor_row > 0;
        break;
    case KEY_DOWN:
        ed->cursor_row += ed->cursor_row + 1 < ed->num_lines;
        break;
    case KEY_HOME:
        ed->cursor_col = 0;
        break;
    case KEY_END:
        ed->cursor_col = (int)ed->lines[ed->cursor_row].len;
        break;
    default:
        if (key->ascii >= 32 && key->ascii < 127) {
            editor_insert_char(ed, key->ascii);
        }
        break;
    }
    follow_cursor(ed);
}

static void notes_close(window_t *win)
{
    editor_t *ed = win->user_data;

    if (ed->modified) {
        editor_save(ed);
    }
    editor_cleanup(ed);
}

window_t *notes_create(void)
{
    editor_t *ed = kmalloc(sizeof(*ed));
    if (ed == NULL || editor_init(ed, NOTES_PATH) < 0) {
        kfree(ed);
        return NULL;
    }
    window_t *win = window_create("Notes", 160, 80, WIDTH, HEIGHT);
    if (win == NULL) {
        editor_cleanup(ed);
        kfree(ed);
        return NULL;
    }
    win->user_data = ed;
    win->on_paint = notes_paint;
    win->on_key = notes_key;
    win->on_close = notes_close;
    wm_register_window(win);
    return win;
}

/* ============================================================================
 * End of notes.c
 * ============================================================================ */
