/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/virtio_input.h
 * Description: VirtIO Input device driver interface
 * ============================================================================ */

#ifndef AEOS_VIRTIO_INPUT_H
#define AEOS_VIRTIO_INPUT_H

#include <aeos/types.h>

/* Linux input event types (from linux/input-event-codes.h) */
#define EV_SYN          0x00
#define EV_KEY          0x01
#define EV_REL          0x02
#define EV_ABS          0x03

/* Relative axis codes */
#define REL_X           0x00
#define REL_Y           0x01
#define REL_WHEEL       0x08

/* Absolute axis codes (for tablet) */
#define ABS_X           0x00
#define ABS_Y           0x01

/* Key/button codes for mouse */
#define BTN_LEFT        0x110
#define BTN_RIGHT       0x111
#define BTN_MIDDLE      0x112

/* VirtIO Input event structure */
typedef struct {
    uint16_t type;      /* Event type (EV_KEY, EV_REL, etc.) */
    uint16_t code;      /* Event code */
    uint32_t value;     /* Event value */
} __attribute__((packed)) virtio_input_event_t;

/**
 * Start every keyboard, mouse and tablet there is. Returns -1 when there is none.
 */
int virtio_input_init(void);

/**
 * Turn what they have sent into events for the queue in event.h.
 */
void virtio_input_poll(void);

#endif /* AEOS_VIRTIO_INPUT_H */
