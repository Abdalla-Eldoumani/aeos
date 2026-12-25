/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/apps/filemanager.c
 * Description: File manager application
 * ============================================================================ */

#include <aeos/apps/filemanager.h>
#include <aeos/heap.h>
#include <aeos/notify.h>
#include <aeos/ramfs.h>
#include <aeos/string.h>
#include <aeos/theme.h>
#include <aeos/vfs.h>
#include <aeos/window.h>
#include <aeos/wm.h>

#define WIDTH       400
#define HEIGHT      320
#define PAD         8
#define BAR_HEIGHT  24
#define LIST_Y      (BAR_HEIGHT + 4)
#define ROW_HEIGHT  20
#define LINE_HEIGHT 12
#define LIST_ROWS   ((HEIGHT - WINDOW_TITLE_HEIGHT - WINDOW_BORDER_WIDTH - LIST_Y) / ROW_HEIGHT)
#define VIEW_LINES  ((HEIGHT - WINDOW_TITLE_HEIGHT - WINDOW_BORDER_WIDTH - LIST_Y) / LINE_HEIGHT)
#define VIEW_COLS   ((WIDTH - 2 * WINDOW_BORDER_WIDTH - 2 * PAD) / 8)

typedef struct {
    char path[MAX_PATH_LEN];
    vfs_dirent_t entries[RAMFS_MAX_FILES + 1];  /* one more for ".." */
    int count;
    int selected;               /* -1 for none */
    int scroll;

    /* A file that is open for reading takes the place of the list. */
    bool viewing;
    char file_name[MAX_FILENAME_LEN];
    char text[2048];
    int text_length;
    int text_scroll;
    bool more_text;             /* under what the window shows */
} filemanager_t;

/* ============================================================================
 * Going places
 * ============================================================================ */

static void list_directory(filemanager_t *fm)
{
    fm->count = 0;
    fm->selected = -1;
    fm->scroll = 0;

    if (strcmp(fm->path, "/") != 0) {
        fm->entries[fm->count++] = (vfs_dirent_t){ .type = VFS_FILE_DIRECTORY, .name = ".." };
    }
    int fd = vfs_open(fm->path, O_RDONLY, 0);
    if (fd < 0) {
        notify_error("Cannot open directory");
        return;
    }
    while (fm->count <= RAMFS_MAX_FILES && vfs_readdir(fd, &fm->entries[fm->count]) == 0) {
        fm->count++;
    }
    vfs_close(fd);
}

static void go_up(filemanager_t *fm)
{
    char *slash = strrchr(fm->path, '/');
    slash[slash == fm->path ? 1 : 0] = '\0';
    list_directory(fm);
}

static bool is_text(const char *text, ssize_t length)
{
    for (ssize_t i = 0; i < length; i++) {
        if (text[i] == '\0') {
            return false;
        }
    }
    return true;
}

static void view_file(filemanager_t *fm, const char *path, const char *name)
{
    int fd = vfs_open(path, O_RDONLY, 0);
    ssize_t length = vfs_read(fd, fm->text, sizeof(fm->text));

    vfs_close(fd);
    if (length < 0) {
        notify_error("Cannot open file");
        return;
    }
    if (!is_text(fm->text, length)) {
        length = snprintf(fm->text, sizeof(fm->text), "This isn't text.\n\n"
                          "If it's a program, type this in the Terminal:\nexec %s", path);
    }
    fm->text_length = (int)length;
    fm->text_scroll = 0;
    strcpy(fm->file_name, name);
    fm->viewing = true;
}

static void open_selected(filemanager_t *fm)
{
    char path[MAX_PATH_LEN + MAX_FILENAME_LEN];

    if (fm->selected < 0) {
        return;
    }
    const vfs_dirent_t *entry = &fm->entries[fm->selected];
    if (strcmp(entry->name, "..") == 0) {
        go_up(fm);
        return;
    }

    snprintf(path, sizeof(path), "%s%s%s", fm->path,
             strcmp(fm->path, "/") == 0 ? "" : "/", entry->name);
    if (entry->type == VFS_FILE_REGULAR) {
        view_file(fm, path, entry->name);
    } else if (strlen(path) < sizeof(fm->path)) {
        strcpy(fm->path, path);
        list_directory(fm);
    }
}

/* ============================================================================
 * Drawing
 * ============================================================================ */

/* Text that ends before right, with two dots where some of it is missing. */
static void puts_before(window_t *win, int32_t right, int32_t x, int32_t y,
                        const char *text, uint32_t fg, uint32_t bg)
{
    char cut[MAX_PATH_LEN];
    size_t fits = (size_t)(right - x) / 8;

    strncpy(cut, text, sizeof(cut) - 1);
    cut[sizeof(cut) - 1] = '\0';
    if (strlen(text) > fits) {
        strcpy(cut + fits - 2, "..");
    }
    window_puts(win, x, y, cut, fg, bg);
}

static void draw_bar(window_t *win, const char *text, const char *hint)
{
    int32_t hint_x = win->client_width - PAD - (int32_t)strlen(hint) * 8;

    window_fill_rect(win, 0, 0, win->client_width, BAR_HEIGHT, THEME_SURFACE_2);
    window_fill_rect(win, 0, BAR_HEIGHT, win->client_width, 1, THEME_BORDER_SUBTLE);
    puts_before(win, hint_x - 8, PAD, 8, text, THEME_TEXT_PRIMARY, THEME_SURFACE_2);
    window_puts(win, hint_x, 8, hint, THEME_TEXT_SECONDARY, THEME_SURFACE_2);
}

/* Lines longer than the window go on in the next one. Returns the line after the
 * last. */
static int draw_text(window_t *win, const filemanager_t *fm)
{
    int line = -fm->text_scroll;
    int col = 0;

    for (int i = 0; i < fm->text_length; i++) {
        char c[2] = { fm->text[i], '\0' };
        if (c[0] == '\n' || col == VIEW_COLS) {
            line++;
            col = 0;
        }
        if (c[0] == '\n') {
            continue;
        }
        if (line >= 0 && line < VIEW_LINES) {
            window_puts(win, PAD + col * 8, LIST_Y + 2 + line * LINE_HEIGHT, c,
                        THEME_TEXT_PRIMARY, THEME_SURFACE_1);
        }
        col++;
    }
    return line + 1;
}

static void draw_entry(window_t *win, int32_t y, const vfs_dirent_t *entry, bool selected)
{
    uint32_t bg = selected ? THEME_SURFACE_3 : THEME_SURFACE_1;
    int32_t right = win->client_width - PAD - 4;
    char size[16];

    window_fill_rect(win, PAD - 2, y, win->client_width - 2 * PAD + 4, ROW_HEIGHT - 2, bg);
    if (entry->type == VFS_FILE_DIRECTORY) {
        window_fill_rect(win, PAD, y + 4, 14, 10, THEME_ACCENT);
        window_fill_rect(win, PAD, y + 2, 6, 3, THEME_ACCENT);
        puts_before(win, right, PAD + 20, y + 5, entry->name, THEME_ACCENT, bg);
        return;
    }

    window_fill_rect(win, PAD + 2, y + 2, 7, 14, THEME_TEXT_PRIMARY);
    window_fill_rect(win, PAD + 9, y + 5, 3, 11, THEME_TEXT_PRIMARY);
    if (entry->size < 1024) {
        snprintf(size, sizeof(size), "%llu B", entry->size);
    } else {
        snprintf(size, sizeof(size), "%llu KB", (entry->size + 512) / 1024);
    }
    right -= (int32_t)strlen(size) * 8;
    window_puts(win, right, y + 5, size, THEME_TEXT_SECONDARY, bg);
    puts_before(win, right - 8, PAD + 20, y + 5, entry->name, THEME_TEXT_PRIMARY, bg);
}

static void filemanager_paint(window_t *win)
{
    filemanager_t *fm = win->user_data;

    window_clear(win, THEME_SURFACE_1);
    if (fm->viewing) {
        fm->more_text = draw_text(win, fm) > VIEW_LINES;
        draw_bar(win, fm->file_name, fm->text_length < (int)sizeof(fm->text) ?
                 "Backspace goes back" : "Only the first 2 KB");
        return;
    }
    for (int i = 0; i < LIST_ROWS && fm->scroll + i < fm->count; i++) {
        draw_entry(win, LIST_Y + i * ROW_HEIGHT, &fm->entries[fm->scroll + i],
                   fm->scroll + i == fm->selected);
    }
    draw_bar(win, fm->path, "");
}

/* ============================================================================
 * Keys and clicks
 * ============================================================================ */

static void filemanager_key(window_t *win, key_event_t *key)
{
    filemanager_t *fm = win->user_data;

    if (fm->viewing) {
        if (key->keycode == KEY_BACKSPACE || key->keycode == KEY_ESCAPE) {
            fm->viewing = false;
        } else if (key->keycode == KEY_UP && fm->text_scroll > 0) {
            fm->text_scroll--;
        } else if (key->keycode == KEY_DOWN && fm->more_text) {
            fm->text_scroll++;
        }
        return;
    }

    if (key->keycode == KEY_UP && fm->selected > 0) {
        fm->selected--;
    } else if (key->keycode == KEY_DOWN && fm->selected < fm->count - 1) {
        fm->selected++;
    } else if (key->keycode == KEY_ENTER) {
        open_selected(fm);
    } else if (key->keycode == KEY_BACKSPACE && strcmp(fm->path, "/") != 0) {
        go_up(fm);
    }

    /* Keep the selected row in the window. */
    if (fm->selected >= 0 && fm->selected < fm->scroll) {
        fm->scroll = fm->selected;
    } else if (fm->selected >= fm->scroll + LIST_ROWS) {
        fm->scroll = fm->selected - LIST_ROWS + 1;
    }
}

/* One click selects and the next one opens. */
static void filemanager_mouse(window_t *win, mouse_event_t *mouse)
{
    filemanager_t *fm = win->user_data;

    if (fm->viewing || mouse->y < LIST_Y) {
        return;
    }
    int clicked = fm->scroll + (mouse->y - LIST_Y) / ROW_HEIGHT;
    if (clicked >= fm->count) {
        fm->selected = -1;
    } else if (clicked == fm->selected) {
        open_selected(fm);
    } else {
        fm->selected = clicked;
    }
}

window_t *filemanager_create(void)
{
    filemanager_t *fm = kcalloc(1, sizeof(*fm));
    window_t *win = fm != NULL ? window_create("Files", 150, 80, WIDTH, HEIGHT) : NULL;
    if (win == NULL) {
        kfree(fm);
        return NULL;
    }
    strcpy(fm->path, "/");
    list_directory(fm);

    win->user_data = fm;
    win->on_paint = filemanager_paint;
    win->on_key = filemanager_key;
    win->on_mouse = filemanager_mouse;
    wm_register_window(win);
    return win;
}

/* ============================================================================
 * End of filemanager.c
 * ============================================================================ */
