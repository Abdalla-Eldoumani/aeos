/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/drivers/virtio_input.c
 * Description: VirtIO Input device driver (keyboard and mouse)
 * ============================================================================ */

#include <aeos/virtio_input.h>
#include <aeos/virtio.h>
#include <aeos/event.h>
#include <aeos/framebuffer.h>
#include <aeos/kprintf.h>
#include <aeos/heap.h>

#define QUEUE_SIZE   64
#define MAX_DEVICES  4

typedef struct {
    volatile uint32_t *mmio;
    virtq_avail_t *avail;
    virtq_used_t *used;
    virtio_input_event_t *events;   /* one for each descriptor */
    uint16_t last_used_idx;
} input_device_t;

static input_device_t devices[MAX_DEVICES];
static uint32_t device_count;

/* From the codes Linux uses, which are the ones QEMU sends */
static const uint8_t scancode_to_keycode[128] = {
    [1]   = KEY_ESCAPE,
    [2]   = KEY_1,    [3]   = KEY_2,    [4]   = KEY_3,    [5]   = KEY_4,
    [6]   = KEY_5,    [7]   = KEY_6,    [8]   = KEY_7,    [9]   = KEY_8,
    [10]  = KEY_9,    [11]  = KEY_0,
    [12]  = KEY_MINUS, [13]  = KEY_EQUAL,
    [14]  = KEY_BACKSPACE, [15] = KEY_TAB,
    [16]  = KEY_Q,    [17]  = KEY_W,    [18]  = KEY_E,    [19]  = KEY_R,
    [20]  = KEY_T,    [21]  = KEY_Y,    [22]  = KEY_U,    [23]  = KEY_I,
    [24]  = KEY_O,    [25]  = KEY_P,
    [26]  = KEY_LEFTBRACE, [27] = KEY_RIGHTBRACE,
    [28]  = KEY_ENTER, [29] = KEY_LEFTCTRL,
    [30]  = KEY_A,    [31]  = KEY_S,    [32]  = KEY_D,    [33]  = KEY_F,
    [34]  = KEY_G,    [35]  = KEY_H,    [36]  = KEY_J,    [37]  = KEY_K,
    [38]  = KEY_L,    [39]  = KEY_SEMICOLON,
    [40]  = KEY_APOSTROPHE, [41] = KEY_GRAVE,
    [42]  = KEY_LEFTSHIFT, [43] = KEY_BACKSLASH,
    [44]  = KEY_Z,    [45]  = KEY_X,    [46]  = KEY_C,    [47]  = KEY_V,
    [48]  = KEY_B,    [49]  = KEY_N,    [50]  = KEY_M,    [51]  = KEY_COMMA,
    [52]  = KEY_DOT,  [53]  = KEY_SLASH, [54] = KEY_RIGHTSHIFT,
    [56]  = KEY_LEFTALT, [57] = KEY_SPACE,
    [58]  = KEY_CAPSLOCK,
    [59]  = KEY_F1,   [60]  = KEY_F2,   [61]  = KEY_F3,   [62]  = KEY_F4,
    [63]  = KEY_F5,   [64]  = KEY_F6,   [65]  = KEY_F7,   [66]  = KEY_F8,
    [67]  = KEY_F9,   [68]  = KEY_F10,  [87]  = KEY_F11,  [88]  = KEY_F12,
    /* Legacy AT keypad/arrow positions (only valid when num-lock is off). */
    [72]  = KEY_UP,   [75]  = KEY_LEFT, [77]  = KEY_RIGHT,[80]  = KEY_DOWN,
    /* Linux input event codes for the navigation cluster. */
    [102] = KEY_HOME,      [103] = KEY_UP,        [104] = KEY_PAGE_UP,
    [105] = KEY_LEFT,      [106] = KEY_RIGHT,     [107] = KEY_END,
    [108] = KEY_DOWN,      [109] = KEY_PAGE_DOWN, [110] = KEY_INSERT,
    [111] = KEY_DELETE,
};

/* Give the device a queue full of empty events to write into. */
static int queue_init(input_device_t *dev)
{
    volatile uint32_t *mmio = dev->mmio;

    virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_SEL, 0);
    if (virtio_mmio_read32(mmio, VIRTIO_MMIO_QUEUE_NUM_MAX) < QUEUE_SIZE) {
        return -1;
    }

    /* The descriptors and the available ring on one page, and the used ring and
     * the events on the next, which is the layout version 1 wants. */
    uint8_t *memory = kcalloc(1, 3 * 4096);
    if (memory == NULL) {
        return -1;
    }
    memory = (uint8_t *)(((uint64_t)memory + 4095) & ~4095ULL);
    virtq_desc_t *desc = (virtq_desc_t *)memory;
    dev->avail = (virtq_avail_t *)(desc + QUEUE_SIZE);
    dev->used = (virtq_used_t *)(memory + 4096);
    dev->events = (virtio_input_event_t *)&dev->used->ring[QUEUE_SIZE + 1];

    for (uint16_t i = 0; i < QUEUE_SIZE; i++) {
        desc[i].addr = (uint64_t)&dev->events[i];
        desc[i].len = sizeof(virtio_input_event_t);
        desc[i].flags = VIRTQ_DESC_F_WRITE;
        dev->avail->ring[i] = i;
    }

    virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_NUM, QUEUE_SIZE);
    if (virtio_mmio_read32(mmio, VIRTIO_MMIO_VERSION) == 1) {
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_ALIGN, 4096);
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_PFN, (uint32_t)((uint64_t)desc >> 12));
    } else {
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_DESC_LOW, (uint32_t)(uint64_t)desc);
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_DESC_HIGH, (uint32_t)((uint64_t)desc >> 32));
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_AVAIL_LOW, (uint32_t)(uint64_t)dev->avail);
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_AVAIL_HIGH, (uint32_t)((uint64_t)dev->avail >> 32));
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_USED_LOW, (uint32_t)(uint64_t)dev->used);
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_USED_HIGH, (uint32_t)((uint64_t)dev->used >> 32));
        __asm__ volatile("dmb sy" ::: "memory");
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_READY, 1);
    }

    __asm__ volatile("dmb sy" ::: "memory");
    dev->avail->idx = QUEUE_SIZE;
    __asm__ volatile("dmb sy" ::: "memory");
    return 0;
}

static int device_init(input_device_t *dev)
{
    volatile uint32_t *mmio = dev->mmio;
    uint32_t version = virtio_mmio_read32(mmio, VIRTIO_MMIO_VERSION);
    uint32_t status = VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER;

    virtio_mmio_write32(mmio, VIRTIO_MMIO_STATUS, 0);
    virtio_mmio_write32(mmio, VIRTIO_MMIO_STATUS, status);

    /* None of the features matter here, but version 2 wants its own bit back. */
    if (version == 1) {
        virtio_mmio_write32(mmio, VIRTIO_MMIO_GUEST_PAGE_SIZE, 4096);
    } else {
        virtio_mmio_write32(mmio, VIRTIO_MMIO_DRIVER_FEATURES_SEL, 1);
        virtio_mmio_write32(mmio, VIRTIO_MMIO_DRIVER_FEATURES, (uint32_t)(VIRTIO_F_VERSION_1 >> 32));
    }
    status |= VIRTIO_STATUS_FEATURES_OK;
    virtio_mmio_write32(mmio, VIRTIO_MMIO_STATUS, status);
    if (!(virtio_mmio_read32(mmio, VIRTIO_MMIO_STATUS) & VIRTIO_STATUS_FEATURES_OK) ||
        queue_init(dev) != 0) {
        return -1;
    }

    virtio_mmio_write32(mmio, VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_DRIVER_OK);
    virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_NOTIFY, 0);
    return 0;
}

int virtio_input_init(void)
{
    device_count = 0;
    for (uint32_t i = 0; i < VIRTIO_MMIO_COUNT && device_count < MAX_DEVICES; i++) {
        input_device_t *dev = &devices[device_count];
        *dev = (input_device_t){
            .mmio = (volatile uint32_t *)(uint64_t)(VIRTIO_MMIO_BASE + i * VIRTIO_MMIO_SIZE),
        };
        if (virtio_mmio_read32(dev->mmio, VIRTIO_MMIO_MAGIC) == VIRTIO_MAGIC &&
            virtio_mmio_read32(dev->mmio, VIRTIO_MMIO_DEVICE_ID) == VIRTIO_ID_INPUT &&
            device_init(dev) == 0) {
            device_count++;
        }
    }
    klog_info("virtio-input: %u devices", device_count);
    return device_count > 0 ? 0 : -1;
}

/* A keyboard and a mouse use different codes, so it doesn't matter which one an
 * event came from. */
static void handle(const virtio_input_event_t *ev)
{
    if (ev->type == EV_REL) {
        if (ev->code == REL_X) {
            event_generate_mouse_move((int32_t)ev->value, 0);
        } else if (ev->code == REL_Y) {
            event_generate_mouse_move(0, (int32_t)ev->value);
        }
    } else if (ev->type == EV_ABS) {
        /* A tablet's axes go from 0 to 32767. */
        if (ev->code == ABS_X) {
            event_generate_mouse_x((int32_t)(ev->value * FB_WIDTH / 32768));
        } else if (ev->code == ABS_Y) {
            event_generate_mouse_y((int32_t)(ev->value * FB_HEIGHT / 32768));
        }
    } else if (ev->type == EV_KEY) {
        if (ev->code >= BTN_LEFT && ev->code <= BTN_MIDDLE) {
            static const uint8_t buttons[] = {
                MOUSE_BUTTON_LEFT, MOUSE_BUTTON_RIGHT, MOUSE_BUTTON_MIDDLE,
            };
            event_generate_mouse_button(buttons[ev->code - BTN_LEFT], ev->value != 0);
        } else if (ev->code < sizeof(scancode_to_keycode) &&
                   scancode_to_keycode[ev->code] != KEY_NONE) {
            event_generate_key(scancode_to_keycode[ev->code], ev->value != 0);
        }
    }
}

void virtio_input_poll(void)
{
    for (uint32_t i = 0; i < device_count; i++) {
        input_device_t *dev = &devices[i];
        uint16_t first = dev->last_used_idx;

        __asm__ volatile("dmb ish" ::: "memory");
        while (dev->last_used_idx != dev->used->idx) {
            uint32_t id = dev->used->ring[dev->last_used_idx % QUEUE_SIZE].id;
            handle(&dev->events[id % QUEUE_SIZE]);

            /* Give the event back to be filled again. */
            dev->avail->ring[dev->avail->idx % QUEUE_SIZE] = (uint16_t)id;
            __asm__ volatile("dmb ish" ::: "memory");
            dev->avail->idx++;
            dev->last_used_idx++;
        }
        if (dev->last_used_idx != first) {
            virtio_mmio_write32(dev->mmio, VIRTIO_MMIO_INTERRUPT_ACK, 1);
            virtio_mmio_write32(dev->mmio, VIRTIO_MMIO_QUEUE_NOTIFY, 0);
        }
    }
}

/* ============================================================================
 * End of virtio_input.c
 * ============================================================================ */
