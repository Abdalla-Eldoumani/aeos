/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/event.c
 * Description: Event queue system implementation
 * ============================================================================ */

#include <aeos/event.h>
#include <aeos/timer.h>
#include <aeos/uart.h>
#include <aeos/framebuffer.h>

/* Event queue */
static event_t event_queue[EVENT_QUEUE_SIZE];
static uint32_t queue_head = 0;
static uint32_t queue_count = 0;

/* Mouse state */
static int32_t mouse_x = FB_WIDTH / 2;
static int32_t mouse_y = FB_HEIGHT / 2;
static uint8_t mouse_buttons = 0;

/* Keyboard modifier state */
static uint8_t modifiers = 0;

/* ASCII lookup tables */
static const char ascii_lower[] = {
    0, 0, 0, 0, 'a', 'b', 'c', 'd',  /* 0-7 */
    'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l',  /* 8-15 */
    'm', 'n', 'o', 'p', 'q', 'r', 's', 't',  /* 16-23 */
    'u', 'v', 'w', 'x', 'y', 'z', '1', '2',  /* 24-31 */
    '3', '4', '5', '6', '7', '8', '9', '0',  /* 32-39 */
    '\n', 0x1B, '\b', '\t', ' ', '-', '=', '[',  /* 40-47: enter, esc, bs, tab, space, -, =, [ */
    ']', '\\', 0, ';', '\'', '`', ',', '.',  /* 48-55: ], \, #, ;, ', `, ,, . */
    '/', 0  /* 56-57: /, caps */
};

static const char ascii_upper[] = {
    0, 0, 0, 0, 'A', 'B', 'C', 'D',  /* 0-7 */
    'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L',  /* 8-15 */
    'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T',  /* 16-23 */
    'U', 'V', 'W', 'X', 'Y', 'Z', '!', '@',  /* 24-31 */
    '#', '$', '%', '^', '&', '*', '(', ')',  /* 32-39 */
    '\n', 0x1B, '\b', '\t', ' ', '_', '+', '{',  /* 40-47 */
    '}', '|', 0, ':', '"', '~', '<', '>',  /* 48-55 */
    '?', 0  /* 56-57 */
};

/* When the queue is full the event is lost. */
static void event_push(const event_t *event)
{
    if (queue_count < EVENT_QUEUE_SIZE) {
        event_queue[(queue_head + queue_count) % EVENT_QUEUE_SIZE] = *event;
        queue_count++;
    }
}

bool event_pop(event_t *event)
{
    if (queue_count == 0) {
        return false;
    }

    *event = event_queue[queue_head];
    queue_head = (queue_head + 1) % EVENT_QUEUE_SIZE;
    queue_count--;

    return true;
}

bool event_take_ctrl_c(void)
{
    for (uint32_t i = 0; i < queue_count; i++) {
        const event_t *e = &event_queue[(queue_head + i) % EVENT_QUEUE_SIZE];
        if (e->type == EVENT_KEY_DOWN && e->data.key.keycode == KEY_C &&
            (e->data.key.modifiers & MOD_CTRL)) {
            queue_head = (queue_head + i + 1) % EVENT_QUEUE_SIZE;
            queue_count -= i + 1;
            return true;
        }
    }
    return false;
}

static char keycode_to_ascii(keycode_t keycode, uint8_t mods)
{
    bool shift = (mods & MOD_SHIFT) != 0;

    if (keycode >= KEY_A && keycode <= KEY_Z && (mods & MOD_CAPSLOCK)) {
        shift = !shift;
    }
    if (keycode >= sizeof(ascii_lower)) {
        return 0;
    }
    return shift ? ascii_upper[keycode] : ascii_lower[keycode];
}

/**
 * Update modifier state from key event
 */
static void update_modifiers(keycode_t keycode, bool pressed)
{
    uint8_t mod = 0;

    switch (keycode) {
        case KEY_LEFTSHIFT:
        case KEY_RIGHTSHIFT:
            mod = MOD_SHIFT;
            break;
        case KEY_LEFTCTRL:
        case KEY_RIGHTCTRL:
            mod = MOD_CTRL;
            break;
        case KEY_LEFTALT:
        case KEY_RIGHTALT:
            mod = MOD_ALT;
            break;
        case KEY_LEFTMETA:
        case KEY_RIGHTMETA:
            mod = MOD_META;
            break;
        case KEY_CAPSLOCK:
            if (pressed) {
                modifiers ^= MOD_CAPSLOCK;  /* Toggle on press */
            }
            return;
        default:
            return;
    }

    if (pressed) {
        modifiers |= mod;
    } else {
        modifiers &= ~mod;
    }
}

/* What is typed on the serial terminal goes to the desktop too. */
void event_poll(void)
{
    static const uint8_t special[] = {
        [UART_KEY_UP - UART_KEY_UP] = KEY_UP,
        [UART_KEY_DOWN - UART_KEY_UP] = KEY_DOWN,
        [UART_KEY_RIGHT - UART_KEY_UP] = KEY_RIGHT,
        [UART_KEY_LEFT - UART_KEY_UP] = KEY_LEFT,
        [UART_KEY_HOME - UART_KEY_UP] = KEY_HOME,
        [UART_KEY_END - UART_KEY_UP] = KEY_END,
        [UART_KEY_PAGE_UP - UART_KEY_UP] = KEY_PAGE_UP,
        [UART_KEY_PAGE_DOWN - UART_KEY_UP] = KEY_PAGE_DOWN,
        [UART_KEY_DELETE - UART_KEY_UP] = KEY_DELETE,
    };

    while (uart_data_available()) {
        int c = uart_read_key();
        event_t event;

        event.type = EVENT_KEY_DOWN;
        event.timestamp = (uint32_t)timer_get_ticks();
        event.data.key.modifiers = modifiers;
        event.data.key.ascii = c < 128 ? (char)c : 0;

        if (c >= UART_KEY_UP) {
            event.data.key.keycode = special[c - UART_KEY_UP];
        } else if (c >= 'a' && c <= 'z') {
            event.data.key.keycode = KEY_A + (c - 'a');
        } else if (c >= 'A' && c <= 'Z') {
            event.data.key.keycode = KEY_A + (c - 'A');
            event.data.key.modifiers |= MOD_SHIFT;
        } else if (c >= '1' && c <= '9') {
            event.data.key.keycode = KEY_1 + (c - '1');
        } else if (c == '0') {
            event.data.key.keycode = KEY_0;
        } else if (c == '\r' || c == '\n') {
            event.data.key.keycode = KEY_ENTER;
            event.data.key.ascii = '\n';
        } else if (c == '\t') {
            event.data.key.keycode = KEY_TAB;
        } else if (c == ' ') {
            event.data.key.keycode = KEY_SPACE;
        } else if (c == 0x7F || c == '\b') {
            event.data.key.keycode = KEY_BACKSPACE;
            event.data.key.ascii = '\b';
        } else if (c == 0x1B) {
            event.data.key.keycode = KEY_ESCAPE;
        } else {
            event.data.key.keycode = KEY_NONE;
        }
        event_push(&event);

        event.type = EVENT_KEY_UP;
        event_push(&event);
    }
}

/**
 * Generate key event (used by input drivers)
 */
void event_generate_key(keycode_t keycode, bool pressed)
{
    event_t event;

    /* Update modifier state */
    update_modifiers(keycode, pressed);

    event.type = pressed ? EVENT_KEY_DOWN : EVENT_KEY_UP;
    event.timestamp = (uint32_t)timer_get_ticks();
    event.data.key.keycode = keycode;
    event.data.key.modifiers = modifiers;
    event.data.key.ascii = pressed ? keycode_to_ascii(keycode, modifiers) : 0;

    event_push(&event);
}

static void push_mouse(event_type_t type)
{
    event_t event;

    event.type = type;
    event.timestamp = (uint32_t)timer_get_ticks();
    event.data.mouse.x = mouse_x;
    event.data.mouse.y = mouse_y;
    event.data.mouse.buttons = mouse_buttons;
    event_push(&event);
}

static void set_mouse(int32_t x, int32_t y)
{
    x = x < 0 ? 0 : x >= FB_WIDTH ? FB_WIDTH - 1 : x;
    y = y < 0 ? 0 : y >= FB_HEIGHT ? FB_HEIGHT - 1 : y;
    if (x != mouse_x || y != mouse_y) {
        mouse_x = x;
        mouse_y = y;
        push_mouse(EVENT_MOUSE_MOVE);
    }
}

void event_generate_mouse_move(int32_t dx, int32_t dy)
{
    set_mouse(mouse_x + dx, mouse_y + dy);
}

void event_generate_mouse_x(int32_t x)
{
    set_mouse(x, mouse_y);
}

void event_generate_mouse_y(int32_t y)
{
    set_mouse(mouse_x, y);
}

void event_generate_mouse_button(uint8_t button, bool pressed)
{
    if (pressed) {
        mouse_buttons |= button;
    } else {
        mouse_buttons &= (uint8_t)~button;
    }
    push_mouse(pressed ? EVENT_MOUSE_BUTTON_DOWN : EVENT_MOUSE_BUTTON_UP);
}

/* ============================================================================
 * End of event.c
 * ============================================================================ */
