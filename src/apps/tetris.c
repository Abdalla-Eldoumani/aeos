/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/apps/tetris.c
 * Description: Tetris. Drawing a frame is also what makes the piece fall, when
 *              enough time has passed. The high score is in /tetris_high.bin.
 * ============================================================================ */

#include <aeos/apps/tetris.h>
#include <aeos/wm.h>
#include <aeos/window.h>
#include <aeos/event.h>
#include <aeos/timer.h>
#include <aeos/heap.h>
#include <aeos/string.h>
#include <aeos/vfs.h>
#include <aeos/theme.h>

#define TETRIS_COLS    10
#define TETRIS_ROWS    20
#define TETRIS_CELL_PX 16

typedef struct tetris {
    /* What has landed: 0 is empty, and 1 to 7 is the shape + 1. The falling
     * piece is not in it. */
    uint8_t  board[TETRIS_ROWS][TETRIS_COLS];

    uint8_t  piece_type;     /* 0..6 */
    uint8_t  piece_rot;      /* 0..3 */
    int8_t   piece_x;        /* where the top left of its 4x4 square is */
    int8_t   piece_y;
    uint8_t  next_type;

    uint32_t score;
    uint32_t lines_cleared;
    uint32_t level;
    uint32_t high_score;

    bool     game_over;
    bool     paused;

    uint64_t last_drop_ms;
    uint32_t drop_interval_ms;
    uint64_t rng_state;
} tetris_t;

/* ----- Layout ---------------------------------------------------------- */
#define TET_PAD          8
#define TET_BOARD_PX_W   (TETRIS_COLS * TETRIS_CELL_PX)
#define TET_BOARD_PX_H   (TETRIS_ROWS * TETRIS_CELL_PX)
#define TET_INFO_W       96
#define TET_CLIENT_W     (TET_BOARD_PX_W + 2 + TET_INFO_W + TET_PAD * 3)
#define TET_CLIENT_H     (TET_BOARD_PX_H + 2 + TET_PAD * 2)

/* ----- Tetromino shapes ------------------------------------------------ *
 * 4 rotations per shape, 16 bits per rotation laid out row-major (top
 * row in the high nibble). Bit 15 = (row 0, col 0); bit 0 = (row 3, col 3).
 *
 * Shape order matches the colour table below: I, O, T, S, Z, J, L. */
static const uint16_t TET_SHAPES[7][4] = {
    /* I */
    { 0x0F00, 0x2222, 0x00F0, 0x4444 },
    /* O */
    { 0x0660, 0x0660, 0x0660, 0x0660 },
    /* T */
    { 0x0E40, 0x4C40, 0x4E00, 0x4640 },
    /* S */
    { 0x06C0, 0x4620, 0x06C0, 0x4620 },
    /* Z */
    { 0x0C60, 0x2640, 0x0C60, 0x2640 },
    /* J */
    { 0x44C0, 0x8E00, 0x6440, 0x0E20 },
    /* L */
    { 0x4460, 0x0E80, 0xC440, 0x2E00 },
};

static const uint32_t TET_COLORS[7] = {
    0xFF00E0FFu, /* I cyan      */
    0xFFFFE000u, /* O yellow    */
    0xFFB05CFFu, /* T purple    */
    0xFF60E060u, /* S green     */
    0xFFE05050u, /* Z red       */
    0xFF5070FFu, /* J blue      */
    0xFFFF9040u, /* L orange    */
};

/* ----- Constants ------------------------------------------------------- */
#define TET_HIGH_SCORE_PATH "/tetris_high.bin"
#define TET_INITIAL_DROP_MS 800u
#define TET_MIN_DROP_MS     100u

/* Standard scoring per cleared lines (Nintendo): 1=100, 2=300, 3=500, 4=800,
 * each multiplied by current level. */
static const uint32_t TET_LINE_POINTS[5] = { 0, 100, 300, 500, 800 };

/* ----- PRNG ------------------------------------------------------------ */
static uint32_t tet_rand(tetris_t *t)
{
    /* xorshift64*, which needs a state that isn't 0 */
    uint64_t x = t->rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    t->rng_state = x;
    return (uint32_t)((x * 0x2545F4914F6CDD1DULL) >> 32);
}

/* ----- Shape queries --------------------------------------------------- */
static bool tet_shape_bit(uint8_t type, uint8_t rot, int row, int col)
{
    uint16_t bits = TET_SHAPES[type][rot];
    int idx = row * 4 + col;          /* 0..15, top-left first */
    return (bits >> (15 - idx)) & 1;
}

static bool tet_can_place(const tetris_t *t,
                          uint8_t type, uint8_t rot,
                          int x, int y)
{
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            if (!tet_shape_bit(type, rot, r, c)) continue;
            int bx = x + c;
            int by = y + r;
            if (bx < 0 || bx >= TETRIS_COLS) return false;
            if (by >= TETRIS_ROWS)            return false;
            /* Pieces start partly above the board. */
            if (by >= 0 && t->board[by][bx]) return false;
        }
    }
    return true;
}

static void tet_lock_piece(tetris_t *t)
{
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            if (!tet_shape_bit(t->piece_type, t->piece_rot, r, c)) continue;
            int bx = t->piece_x + c;
            int by = t->piece_y + r;
            if (by >= 0 && by < TETRIS_ROWS && bx >= 0 && bx < TETRIS_COLS) {
                t->board[by][bx] = (uint8_t)(t->piece_type + 1);
            }
        }
    }
}

static int tet_clear_lines(tetris_t *t)
{
    int cleared = 0;
    for (int r = TETRIS_ROWS - 1; r >= 0; r--) {
        bool full = true;
        for (int c = 0; c < TETRIS_COLS; c++) {
            if (!t->board[r][c]) { full = false; break; }
        }
        if (!full) continue;

        for (int rr = r; rr > 0; rr--) {
            for (int c = 0; c < TETRIS_COLS; c++) {
                t->board[rr][c] = t->board[rr - 1][c];
            }
        }
        for (int c = 0; c < TETRIS_COLS; c++) t->board[0][c] = 0;
        cleared++;
        r++;  /* re-examine this row index after the shift */
    }
    return cleared;
}

static void tet_spawn_piece(tetris_t *t)
{
    t->piece_type = t->next_type;
    t->piece_rot  = 0;
    t->piece_x    = TETRIS_COLS / 2 - 2;
    t->piece_y    = -1;                 /* top of board, partly above */
    t->next_type  = (uint8_t)(tet_rand(t) % 7);

    if (!tet_can_place(t, t->piece_type, t->piece_rot,
                       t->piece_x, t->piece_y)) {
        t->game_over = true;
    }
}

/* ----- High score ------------------------------------------------------ */

/* A file that isn't exactly this counts as no high score. */
#define TET_HIGH_MAGIC   0x54544541u  /* 'AETT' little-endian */
#define TET_HIGH_VERSION 1u

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t score;
    uint32_t checksum;
} tet_high_record_t;

static uint32_t tet_load_high_score(void)
{
    int fd = vfs_open(TET_HIGH_SCORE_PATH, O_RDONLY, 0);
    if (fd < 0) return 0;

    tet_high_record_t rec;
    ssize_t n = vfs_read(fd, &rec, sizeof(rec));
    vfs_close(fd);

    if (n != (ssize_t)sizeof(rec) || rec.magic != TET_HIGH_MAGIC ||
        rec.version != TET_HIGH_VERSION ||
        (rec.magic ^ rec.version ^ rec.score) != rec.checksum) {
        return 0;
    }
    return rec.score;
}

static void tet_save_high_score(uint32_t value)
{
    int fd = vfs_open(TET_HIGH_SCORE_PATH,
                      O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd < 0) return;

    tet_high_record_t rec = {
        .magic    = TET_HIGH_MAGIC,
        .version  = TET_HIGH_VERSION,
        .score    = value,
        .checksum = TET_HIGH_MAGIC ^ TET_HIGH_VERSION ^ value,
    };
    vfs_write(fd, &rec, sizeof(rec));
    vfs_close(fd);
}

/* ----- Game step ------------------------------------------------------- */
static void tet_drop_one(tetris_t *t)
{
    if (t->game_over || t->paused) return;

    if (tet_can_place(t, t->piece_type, t->piece_rot,
                      t->piece_x, t->piece_y + 1)) {
        t->piece_y++;
    } else {
        tet_lock_piece(t);
        int n = tet_clear_lines(t);
        if (n > 0) {
            t->score += TET_LINE_POINTS[n] * t->level;
            t->lines_cleared += (uint32_t)n;
            uint32_t new_level = 1u + t->lines_cleared / 10u;
            if (new_level != t->level) {
                t->level = new_level;
                /* Speed up: 50 ms faster per level, floored. */
                if (t->drop_interval_ms > TET_MIN_DROP_MS + 50u) {
                    t->drop_interval_ms -= 50u;
                } else {
                    t->drop_interval_ms = TET_MIN_DROP_MS;
                }
            }
        }
        if (t->score > t->high_score) {
            t->high_score = t->score;
        }
        tet_spawn_piece(t);
    }
    t->last_drop_ms = timer_get_uptime_ms();
}

static void tet_reset(tetris_t *t)
{
    memset(t->board, 0, sizeof(t->board));
    t->score = 0;
    t->lines_cleared = 0;
    t->level = 1;
    t->drop_interval_ms = TET_INITIAL_DROP_MS;
    t->game_over = false;
    t->paused = false;
    t->next_type = (uint8_t)(tet_rand(t) % 7);
    tet_spawn_piece(t);
    t->last_drop_ms = timer_get_uptime_ms();
}

/* ----- Rendering ------------------------------------------------------- */
static void tet_draw_cell(window_t *win, int x, int y, uint32_t color)
{
    window_fill_rect(win, x, y, TETRIS_CELL_PX, TETRIS_CELL_PX, color);
    window_draw_rect(win, x, y, TETRIS_CELL_PX, TETRIS_CELL_PX, 0xFF000000);
}

/* A label with a number under it. Returns where the next one goes. */
static int32_t draw_number(window_t *win, int32_t x, int32_t y,
                           const char *label, uint32_t value, uint32_t color)
{
    char buf[16];

    snprintf(buf, sizeof(buf), "%u", value);
    window_puts(win, x, y, label, THEME_TEXT_SECONDARY, THEME_SURFACE_1);
    window_puts_large(win, x, y + 10, buf, color, THEME_SURFACE_1);
    return y + 32;
}

static void tetris_paint(window_t *win)
{
    tetris_t *t = win->user_data;

    if (!t->game_over && !t->paused) {
        uint64_t now = timer_get_uptime_ms();
        if (now - t->last_drop_ms >= t->drop_interval_ms) {
            tet_drop_one(t);
        }
    }

    window_clear(win, THEME_SURFACE_1);

    int bx = TET_PAD;
    int by = TET_PAD;

    /* Board frame and background. */
    window_draw_rect(win, bx, by,
                     TET_BOARD_PX_W + 2, TET_BOARD_PX_H + 2,
                     THEME_BORDER_STRONG);
    window_fill_rect(win, bx + 1, by + 1,
                     TET_BOARD_PX_W, TET_BOARD_PX_H,
                     THEME_BG_DEEP);

    /* Locked cells. */
    for (int r = 0; r < TETRIS_ROWS; r++) {
        for (int c = 0; c < TETRIS_COLS; c++) {
            uint8_t v = t->board[r][c];
            if (!v) continue;
            tet_draw_cell(win,
                          bx + 1 + c * TETRIS_CELL_PX,
                          by + 1 + r * TETRIS_CELL_PX,
                          TET_COLORS[v - 1]);
        }
    }

    /* Active piece. */
    if (!t->game_over) {
        uint32_t color = TET_COLORS[t->piece_type];
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 4; c++) {
                if (!tet_shape_bit(t->piece_type, t->piece_rot, r, c)) continue;
                int cy = t->piece_y + r;
                int cx = t->piece_x + c;
                if (cy < 0) continue;       /* hide rows above the playfield */
                tet_draw_cell(win,
                              bx + 1 + cx * TETRIS_CELL_PX,
                              by + 1 + cy * TETRIS_CELL_PX,
                              color);
            }
        }
    }

    /* Info panel. */
    int ix = bx + TET_BOARD_PX_W + 2 + TET_PAD;
    int iy = by + 2;

    iy = draw_number(win, ix, iy, "SCORE", t->score, THEME_ACCENT);
    iy = draw_number(win, ix, iy, "LEVEL", t->level, THEME_SUCCESS);
    iy = draw_number(win, ix, iy, "LINES", t->lines_cleared, THEME_TEXT_PRIMARY);
    iy = draw_number(win, ix, iy, "HIGH", t->high_score, THEME_WARNING);

    window_puts(win, ix, iy, "NEXT", THEME_TEXT_SECONDARY, THEME_SURFACE_1);
    iy += 10;
    int nb = TETRIS_CELL_PX / 2;
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            if (!tet_shape_bit(t->next_type, 0, r, c)) continue;
            window_fill_rect(win,
                             ix + c * nb, iy + r * nb,
                             nb, nb,
                             TET_COLORS[t->next_type]);
            window_draw_rect(win,
                             ix + c * nb, iy + r * nb,
                             nb, nb,
                             0xFF000000);
        }
    }
    iy += nb * 4 + 6;

    if (t->game_over) {
        window_puts(win, ix, iy,     "GAME OVER", THEME_DANGER, THEME_SURFACE_1);
        window_puts(win, ix, iy + 12, "R = NEW",  THEME_TEXT_PRIMARY, THEME_SURFACE_1);
    } else if (t->paused) {
        window_puts(win, ix, iy, "PAUSED", THEME_WARNING, THEME_SURFACE_1);
    }
}

/* ----- Input ----------------------------------------------------------- */
static void tetris_key(window_t *win, key_event_t *key)
{
    tetris_t *t = win->user_data;

    if (t->game_over) {
        if (key->ascii == 'r' || key->ascii == 'R') {
            tet_reset(t);
        }
        return;
    }

    if (key->ascii == 'p' || key->ascii == 'P') {
        t->paused = !t->paused;
        if (!t->paused) {
            /* Resync gravity on resume so the next drop is on its own
             * full interval, not the leftover from before pause. */
            t->last_drop_ms = timer_get_uptime_ms();
        }
        return;
    }

    if (t->paused) return;

    switch (key->keycode) {
    case KEY_LEFT:
        if (tet_can_place(t, t->piece_type, t->piece_rot,
                          t->piece_x - 1, t->piece_y)) {
            t->piece_x--;
        }
        break;
    case KEY_RIGHT:
        if (tet_can_place(t, t->piece_type, t->piece_rot,
                          t->piece_x + 1, t->piece_y)) {
            t->piece_x++;
        }
        break;
    case KEY_DOWN:
        /* Soft drop: one row, +1 score, reset gravity timer so we don't
         * double-drop on the next paint. */
        if (tet_can_place(t, t->piece_type, t->piece_rot,
                          t->piece_x, t->piece_y + 1)) {
            t->piece_y++;
            t->score++;
            t->last_drop_ms = timer_get_uptime_ms();
        }
        break;
    case KEY_UP: {
        uint8_t new_rot = (uint8_t)((t->piece_rot + 1) & 3);
        if (tet_can_place(t, t->piece_type, new_rot,
                          t->piece_x, t->piece_y)) {
            t->piece_rot = new_rot;
        }
        break;
    }
    case KEY_SPACE: {
        /* Hard drop: send the piece all the way down, +2 per row, then
         * lock immediately. */
        int rows = 0;
        while (tet_can_place(t, t->piece_type, t->piece_rot,
                             t->piece_x, t->piece_y + 1)) {
            t->piece_y++;
            rows++;
        }
        t->score += (uint32_t)(rows * 2);
        tet_drop_one(t);   /* triggers lock + clear + spawn */
        break;
    }
    default:
        break;
    }
}

/* ----- Lifecycle ------------------------------------------------------- */
static void tetris_close(window_t *win)
{
    const tetris_t *t = win->user_data;

    if (t->high_score > 0) {
        tet_save_high_score(t->high_score);
    }
}

window_t *tetris_create(void)
{
    tetris_t *t = kcalloc(1, sizeof(*t));
    window_t *win = t == NULL ? NULL :
        window_create("Tetris", 80, 40, TET_CLIENT_W + 2 * WINDOW_BORDER_WIDTH,
                      TET_CLIENT_H + WINDOW_TITLE_HEIGHT + WINDOW_BORDER_WIDTH);
    if (win == NULL) {
        kfree(t);
        return NULL;
    }

    t->rng_state = timer_get_uptime_ms() * 0x9E3779B97F4A7C15ULL | 1;
    t->high_score = tet_load_high_score();
    tet_reset(t);

    win->user_data = t;
    win->on_paint = tetris_paint;
    win->on_key = tetris_key;
    win->on_close = tetris_close;
    wm_register_window(win);
    return win;
}

/* ============================================================================
 * End of tetris.c
 * ============================================================================ */
