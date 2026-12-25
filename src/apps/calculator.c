/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/apps/calculator.c
 * Description: Four-function calculator. A number is an int64 that counts
 *              millionths, since the kernel is built without floating point.
 * ============================================================================ */

#include <aeos/apps/calculator.h>
#include <aeos/heap.h>
#include <aeos/string.h>
#include <aeos/theme.h>
#include <aeos/window.h>
#include <aeos/wm.h>

#define WIDTH        200
#define HEIGHT       260

#define PAD          8
#define DISPLAY_H    36
#define BUTTONS_Y    (PAD + DISPLAY_H + 8)
#define BUTTON_GAP   2
#define COLS         4
#define ROWS         5

#define SCALE        1000000
#define DECIMALS     6
#define TYPED_MAX    12     /* digits that always fit in an int64 */
#define SHOWN_MAX    16

static const struct {
    const char *label;
    char        key;      /* what press() gets, and N for +/- */
    uint8_t     col;
    uint8_t     row;
    uint8_t     span;     /* how many columns wide */
    bool        emphasis;
} CALC_BUTTONS[] = {
    { "C",  'C', 0, 0, 1, false },
    { "+/-",'N', 1, 0, 1, false },
    { "%",  '%', 2, 0, 1, false },
    { "/",  '/', 3, 0, 1, true  },

    { "7",  '7', 0, 1, 1, false },
    { "8",  '8', 1, 1, 1, false },
    { "9",  '9', 2, 1, 1, false },
    { "*",  '*', 3, 1, 1, true  },

    { "4",  '4', 0, 2, 1, false },
    { "5",  '5', 1, 2, 1, false },
    { "6",  '6', 2, 2, 1, false },
    { "-",  '-', 3, 2, 1, true  },

    { "1",  '1', 0, 3, 1, false },
    { "2",  '2', 1, 3, 1, false },
    { "3",  '3', 2, 3, 1, false },
    { "+",  '+', 3, 3, 1, true  },

    { "0",  '0', 0, 4, 2, false },
    { ".",  '.', 2, 4, 1, false },
    { "=",  '=', 3, 4, 1, true  }
};
#define BUTTON_COUNT (sizeof(CALC_BUTTONS) / sizeof(CALC_BUTTONS[0]))

typedef struct {
    char display[SHOWN_MAX + 1];
    int64_t left;           /* the number before the operator */
    char operator;          /* + - * / or 0 */
    bool fresh;             /* the next digit starts a new number */
    bool error;             /* stays until C or a digit */
} calculator_t;

/* ============================================================================
 * Numbers
 * ============================================================================ */

/* The display always holds a number, unless it says Error. */
static int64_t read_display(const char *s)
{
    bool negative = *s == '-';
    int64_t value = 0;
    int decimals = -1;      /* -1 before the point */

    for (s += negative; *s != '\0'; s++) {
        if (*s == '.') {
            decimals = 0;
        } else if (decimals < DECIMALS) {
            value = value * 10 + (*s - '0');
            decimals += decimals >= 0;
        }
    }
    for (decimals = decimals < 0 ? 0 : decimals; decimals < DECIMALS; decimals++) {
        value *= 10;
    }
    return negative ? -value : value;
}

static void show(calculator_t *calc, int64_t value)
{
    uint64_t size = value < 0 ? -(uint64_t)value : (uint64_t)value;
    char text[32];

    int whole = snprintf(text, sizeof(text), "%s%llu", value < 0 ? "-" : "", size / SCALE);
    snprintf(text + whole, sizeof(text) - (size_t)whole, ".%06llu", size % SCALE);

    /* Cut it to fit, then drop the zeros at the end, and the point if nothing
     * is left after it. */
    text[SHOWN_MAX] = '\0';
    int length = (int)strlen(text);
    while (length > whole && (text[length - 1] == '0' || text[length - 1] == '.')) {
        length--;
    }
    text[length] = '\0';
    strcpy(calc->display, text);
}

static void show_error(calculator_t *calc)
{
    strcpy(calc->display, "Error");
    calc->error = true;
    calc->operator = 0;
    calc->fresh = true;
}

/* Returns false when the result doesn't fit or there isn't one. */
static bool compute(int64_t a, char operator, int64_t b, int64_t *result)
{
    int64_t part;

    switch (operator) {
    case '+':
        return !__builtin_add_overflow(a, b, result);
    case '-':
        return !__builtin_sub_overflow(a, b, result);
    case '*':
        /* a * b / SCALE, in pieces so that only a result that is too big
         * overflows */
        part = (a % SCALE) * (b / SCALE) + (a % SCALE) * (b % SCALE) / SCALE;
        return !__builtin_mul_overflow(a / SCALE, b, result) &&
               !__builtin_add_overflow(*result, part, result);
    default:
        if (b == 0) {
            return false;
        }
        /* a * SCALE / b, a digit after the other */
        *result = a / b;
        part = a % b;
        for (int i = 0; i < DECIMALS; i++) {
            if (__builtin_mul_overflow(*result, 10, result) ||
                __builtin_mul_overflow(part, 10, &part)) {
                return false;
            }
            *result += part / b;
            part %= b;
        }
        return true;
    }
}

/* ============================================================================
 * Keys
 * ============================================================================ */

static void clear(calculator_t *calc)
{
    memset(calc, 0, sizeof(*calc));
    strcpy(calc->display, "0");
    calc->fresh = true;
}

static void add_to_display(calculator_t *calc, char c)
{
    size_t length = strlen(calc->display);

    if (calc->fresh || strcmp(calc->display, "0") == 0) {
        strcpy(calc->display, c == '.' ? "0" : "");
        length = strlen(calc->display);
    }
    if (length < TYPED_MAX && !(c == '.' && strchr(calc->display, '.') != NULL)) {
        calc->display[length] = c;
        calc->display[length + 1] = '\0';
    }
    calc->fresh = false;
    calc->error = false;
}

/* Work out what is waiting: the left number, the operator and the display. */
static void finish(calculator_t *calc)
{
    int64_t result;

    if (calc->operator == 0) {
        return;
    }
    if (!compute(calc->left, calc->operator, read_display(calc->display), &result)) {
        show_error(calc);
        return;
    }
    show(calc, result);
    calc->operator = 0;
    calc->fresh = true;
}

static void press(calculator_t *calc, char key)
{
    if ((key >= '0' && key <= '9') || key == '.') {
        add_to_display(calc, key);
    } else if (key == 'C') {
        clear(calc);
    } else if (calc->error) {
        return;
    } else if (key == '=') {
        finish(calc);
    } else if (key == 'N') {
        show(calc, -read_display(calc->display));
    } else if (key == '%') {
        show(calc, read_display(calc->display) / 100);
        calc->fresh = true;
    } else {
        /* 2 + 3 + works out the 5 first. 2 + * just changes the operator. */
        if (!calc->fresh) {
            finish(calc);
        }
        if (!calc->error) {
            calc->left = read_display(calc->display);
            calc->operator = key;
            calc->fresh = true;
        }
    }
}

static void calc_key(window_t *win, key_event_t *key)
{
    char c = key->ascii;

    if (c == '\n') {
        c = '=';
    } else if (c == 'c' || key->keycode == KEY_ESCAPE) {
        c = 'C';
    }
    if (c != '\0' && strchr("0123456789.+-*/%=C", c) != NULL) {
        press(win->user_data, c);
    }
}

/* ============================================================================
 * The window
 * ============================================================================ */

static void button_rect(size_t i, int32_t *x, int32_t *y, int32_t *w, int32_t *h)
{
    int32_t width = WIDTH - 2 * WINDOW_BORDER_WIDTH - 2 * PAD;
    int32_t height = HEIGHT - WINDOW_TITLE_HEIGHT - WINDOW_BORDER_WIDTH - BUTTONS_Y - PAD;
    int32_t col_w = (width + BUTTON_GAP) / COLS;
    int32_t row_h = (height + BUTTON_GAP) / ROWS;

    *x = PAD + CALC_BUTTONS[i].col * col_w;
    *y = BUTTONS_Y + CALC_BUTTONS[i].row * row_h;
    *w = CALC_BUTTONS[i].span * col_w - BUTTON_GAP;
    *h = row_h - BUTTON_GAP;
}

static void calc_paint(window_t *win)
{
    const calculator_t *calc = win->user_data;
    int32_t width = win->client_width - 2 * PAD;
    int32_t x, y, w, h;

    window_clear(win, THEME_SURFACE_1);
    window_fill_rect(win, PAD, PAD, width, DISPLAY_H, THEME_BG_DEEP);
    window_draw_rect(win, PAD, PAD, width, DISPLAY_H, THEME_BORDER_SUBTLE);
    window_puts_large(win, PAD + width - 8 - (int32_t)strlen(calc->display) * 8,
                      PAD + (DISPLAY_H - 16) / 2, calc->display,
                      calc->error ? THEME_DANGER : THEME_TEXT_PRIMARY, THEME_BG_DEEP);

    for (size_t i = 0; i < BUTTON_COUNT; i++) {
        const char *label = CALC_BUTTONS[i].label;
        button_rect(i, &x, &y, &w, &h);
        window_fill_rect(win, x, y, w, h, THEME_SURFACE_2);
        window_draw_rect(win, x, y, w, h, THEME_BORDER_SUBTLE);
        window_puts_large(win, x + (w - (int32_t)strlen(label) * 8) / 2, y + (h - 16) / 2, label,
                          CALC_BUTTONS[i].emphasis ? THEME_ACCENT : THEME_TEXT_PRIMARY,
                          THEME_SURFACE_2);
    }
}

static void calc_mouse(window_t *win, mouse_event_t *mouse)
{
    int32_t x, y, w, h;

    for (size_t i = 0; i < BUTTON_COUNT; i++) {
        button_rect(i, &x, &y, &w, &h);
        if (mouse->x >= x && mouse->x < x + w && mouse->y >= y && mouse->y < y + h) {
            press(win->user_data, CALC_BUTTONS[i].key);
        }
    }
}

window_t *calculator_create(void)
{
    calculator_t *calc = kmalloc(sizeof(*calc));
    window_t *win = calc != NULL ? window_create("Calculator", 220, 80, WIDTH, HEIGHT) : NULL;
    if (win == NULL) {
        kfree(calc);
        return NULL;
    }
    clear(calc);
    win->user_data = calc;
    win->on_paint = calc_paint;
    win->on_mouse = calc_mouse;
    win->on_key = calc_key;
    wm_register_window(win);
    return win;
}

/* ============================================================================
 * End of calculator.c
 * ============================================================================ */
