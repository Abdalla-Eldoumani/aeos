/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/virtio_net.h
 * Description: VirtIO network device driver interface (legacy v1, polled)
 * ============================================================================ */

#ifndef AEOS_VIRTIO_NET_H
#define AEOS_VIRTIO_NET_H

#include <aeos/types.h>
#include <aeos/virtio.h>

/* The device's own registers start here. The first 6 bytes are the MAC. */
#define VIRTIO_MMIO_CONFIG  0x100

/* The only feature we accept. With others the header grows and a frame can be
 * spread over several buffers. */
#define VIRTIO_NET_F_MAC        (1u << 5)

/* The buffer net_rx_poll needs. The largest Ethernet frame is 1514 bytes. */
#define NET_RX_BUF_SIZE     2048u

/**
 * Find the network device and set it up. Returns 0, or -1 if there is none.
 */
int virtio_net_init(void);

/**
 * Send one Ethernet frame and wait until the device has taken it. Returns 0, or
 * -1 if it didn't or there is no device.
 */
int net_tx(const uint8_t *frame, uint32_t len);

/**
 * Take one received Ethernet frame, if there is one. Never waits. Returns 1 with
 * the frame in out and its length in len, 0 if there is none, or -1 without a
 * device.
 */
int net_rx_poll(uint8_t *out, uint32_t *len);

bool virtio_net_available(void);

void virtio_net_get_mac(uint8_t out_mac[6]);

#endif /* AEOS_VIRTIO_NET_H */
