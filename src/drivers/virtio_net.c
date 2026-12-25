/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/drivers/virtio_net.c
 * Description: VirtIO network device driver
 *
 * QEMU's virt board offers this device with the legacy (v1) register layout, so
 * the queues are set up like virtio_input.c's and not like virtio_gpu.c's. It is
 * polled: there is no receive interrupt.
 * ============================================================================ */

#include <aeos/virtio_net.h>
#include <aeos/virtio.h>
#include <aeos/virtio_gpu.h>   /* VIRTIO_MMIO_BASE / VIRTIO_MMIO_SIZE / VIRTIO_MMIO_COUNT */
#include <aeos/spinlock.h>
#include <aeos/kprintf.h>
#include <aeos/heap.h>
#include <aeos/string.h>

/* The device allows 1024 of each. */
#define RXQ_SIZE        32
#define TXQ_SIZE        32

/* One buffer holds the device's 10-byte header and a frame. */
#define NET_BUF_SIZE    2048

#define NET_HDR_LEN     10

typedef struct {
    virtq_desc_t  *desc;
    virtq_avail_t *avail;
    virtq_used_t  *used;
    uint8_t       *bufs;        /* size buffers of NET_BUF_SIZE */
    uint16_t       size;
    uint16_t       last_used;   /* how far we have read the used ring */
} net_virtqueue_t;

static volatile uint32_t *net_mmio = 0;
static uint8_t  net_mac[6];
static bool     net_initialized = false;
static net_virtqueue_t rxq;
static net_virtqueue_t txq;

/* Any thread can send. The queues have to be left consistent before another one
 * gets its turn. */
static spinlock_t net_lock = SPINLOCK_INIT;

/* Allocate a queue with its buffers and tell the device where it is. For
 * receiving, every buffer is handed over at once so there is somewhere for the
 * first frame to go. */
static int net_virtqueue_init(net_virtqueue_t *vq, volatile uint32_t *mmio,
                              uint32_t queue_idx, bool is_rx, uint16_t ring_size)
{
    virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_SEL, queue_idx);

    uint32_t qmax = virtio_mmio_read32(mmio, VIRTIO_MMIO_QUEUE_NUM_MAX);
    if (qmax == 0) {
        return -1;
    }
    if (ring_size > qmax) {
        ring_size = (uint16_t)qmax;
    }

    size_t desc_size  = sizeof(virtq_desc_t) * ring_size;
    size_t avail_size = sizeof(uint16_t) * (3 + ring_size);
    size_t used_size  = sizeof(uint16_t) * 3 + sizeof(virtq_used_elem_t) * ring_size;

    size_t avail_offset = desc_size;
    size_t used_offset  = (desc_size + avail_size + 4095) & ~4095ULL;
    size_t buf_offset   = used_offset + used_size;
    size_t bufs_size    = (size_t)ring_size * NET_BUF_SIZE;

    /* With room to round up to a page: the device is told a page number. */
    size_t total = buf_offset + bufs_size + 8192;
    uint8_t *raw = (uint8_t *)kmalloc(total);
    if (!raw) {
        return -1;
    }

    uint64_t aligned = ((uint64_t)raw + 4095) & ~4095ULL;
    uint8_t *mem = (uint8_t *)aligned;
    memset(mem, 0, buf_offset + bufs_size);

    vq->desc  = (virtq_desc_t *)mem;
    vq->avail = (virtq_avail_t *)(mem + avail_offset);
    vq->used  = (virtq_used_t *)(mem + used_offset);
    vq->bufs  = mem + buf_offset;
    vq->size  = ring_size;
    vq->last_used = 0;

    for (uint16_t i = 0; i < ring_size; i++) {
        vq->desc[i].addr  = (uint64_t)(vq->bufs + (size_t)i * NET_BUF_SIZE);
        vq->desc[i].len   = NET_BUF_SIZE;
        vq->desc[i].flags = is_rx ? VIRTQ_DESC_F_WRITE : 0;
        vq->desc[i].next  = 0;
    }
    vq->avail->flags = 0;
    vq->avail->idx   = 0;

    virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_NUM, ring_size);
    virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_ALIGN, 4096);
    virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_PFN, (uint32_t)((uint64_t)vq->desc >> 12));

    if (is_rx) {
        __asm__ volatile("dmb ish" ::: "memory");
        for (uint16_t i = 0; i < ring_size; i++) {
            vq->avail->ring[i] = i;
        }
        __asm__ volatile("dmb ish" ::: "memory");
        vq->avail->idx = ring_size;
        __asm__ volatile("dmb ish" ::: "memory");
    }

    return 0;
}

/* Reset the device, agree on the one feature we use and read the MAC. The queues
 * have to be ready before it is told that the driver is. */
static void net_negotiate(volatile uint32_t *mmio)
{
    uint32_t status;

    virtio_mmio_write32(mmio, VIRTIO_MMIO_STATUS, 0);
    virtio_mmio_write32(mmio, VIRTIO_MMIO_STATUS, VIRTIO_STATUS_ACKNOWLEDGE);
    status = virtio_mmio_read32(mmio, VIRTIO_MMIO_STATUS);
    virtio_mmio_write32(mmio, VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_DRIVER);

    virtio_mmio_write32(mmio, VIRTIO_MMIO_GUEST_PAGE_SIZE, 4096);

    virtio_mmio_write32(mmio, VIRTIO_MMIO_DEVICE_FEATURES_SEL, 0);
    uint32_t feat_lo = virtio_mmio_read32(mmio, VIRTIO_MMIO_DEVICE_FEATURES);
    virtio_mmio_write32(mmio, VIRTIO_MMIO_DRIVER_FEATURES_SEL, 0);
    virtio_mmio_write32(mmio, VIRTIO_MMIO_DRIVER_FEATURES, feat_lo & VIRTIO_NET_F_MAC);

    status = virtio_mmio_read32(mmio, VIRTIO_MMIO_STATUS);
    virtio_mmio_write32(mmio, VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_FEATURES_OK);

    volatile uint8_t *cfg = (volatile uint8_t *)((uint64_t)mmio + VIRTIO_MMIO_CONFIG);
    for (int i = 0; i < 6; i++) {
        net_mac[i] = cfg[i];
    }

    klog_info("virtio-net: MAC %02x:%02x:%02x:%02x:%02x:%02x",
              net_mac[0], net_mac[1], net_mac[2], net_mac[3], net_mac[4], net_mac[5]);
}

int virtio_net_init(void)
{
    uint32_t i;

    memset(net_mac, 0, sizeof(net_mac));
    memset(&rxq, 0, sizeof(rxq));
    memset(&txq, 0, sizeof(txq));
    net_mmio = 0;
    net_initialized = false;

    /* Which slot it is in depends on the other -device flags. */
    for (i = 0; i < VIRTIO_MMIO_COUNT; i++) {
        uint64_t addr = VIRTIO_MMIO_BASE + ((uint64_t)i * VIRTIO_MMIO_SIZE);
        volatile uint32_t *mmio = (volatile uint32_t *)addr;
        if (virtio_mmio_read32(mmio, VIRTIO_MMIO_MAGIC) != 0x74726976) {
            continue;
        }
        if (virtio_mmio_read32(mmio, VIRTIO_MMIO_DEVICE_ID) == VIRTIO_ID_NETWORK) {
            net_mmio = mmio;
            break;
        }
    }

    if (!net_mmio) {
        klog_info("virtio-net: no device");
        return -1;
    }

    net_negotiate(net_mmio);

    if (net_virtqueue_init(&rxq, net_mmio, 0, true, RXQ_SIZE) != 0) {
        klog_warn("virtio-net: RX queue setup failed");
        return -1;
    }
    if (net_virtqueue_init(&txq, net_mmio, 1, false, TXQ_SIZE) != 0) {
        klog_warn("virtio-net: TX queue setup failed");
        return -1;
    }

    uint32_t status = virtio_mmio_read32(net_mmio, VIRTIO_MMIO_STATUS);
    virtio_mmio_write32(net_mmio, VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_DRIVER_OK);

    virtio_mmio_write32(net_mmio, VIRTIO_MMIO_QUEUE_SEL, 0);
    __asm__ volatile("dmb ish" ::: "memory");
    virtio_mmio_write32(net_mmio, VIRTIO_MMIO_QUEUE_NOTIFY, 0);

    net_initialized = true;
    return 0;
}

int net_tx(const uint8_t *frame, uint32_t len)
{
    if (!net_initialized) {
        return -1;
    }
    if (len > NET_BUF_SIZE - NET_HDR_LEN) {
        return -1;
    }

    uint64_t flags = spin_lock_irqsave(&net_lock);

    /* One buffer for every frame. The lock is held until the device is done with
     * it. */
    uint8_t *tx_buf = txq.bufs;
    memset(tx_buf, 0, NET_HDR_LEN);
    memcpy(tx_buf + NET_HDR_LEN, frame, len);

    txq.desc[0].addr  = (uint64_t)tx_buf;
    txq.desc[0].len   = NET_HDR_LEN + len;
    txq.desc[0].flags = 0;
    txq.desc[0].next  = 0;

    uint16_t ai = txq.avail->idx;
    txq.avail->ring[ai % txq.size] = 0;
    __asm__ volatile("dmb ish; dsb ish" ::: "memory");
    txq.avail->idx = (uint16_t)(ai + 1);
    __asm__ volatile("dmb ish; dsb ish" ::: "memory");

    virtio_mmio_write32(net_mmio, VIRTIO_MMIO_QUEUE_NOTIFY, 1);  /* queue 1 = TX */

    uint32_t to = 1000000;
    while (txq.used->idx == txq.last_used && --to) {
        __asm__ volatile("dmb ish" ::: "memory");
    }
    int rc;
    if (txq.used->idx != txq.last_used) {
        txq.last_used++;
        rc = 0;
    } else {
        rc = -1;
    }

    spin_unlock_irqrestore(&net_lock, flags);
    return rc;
}

int net_rx_poll(uint8_t *out, uint32_t *len)
{
    if (!net_initialized) {
        return -1;
    }
    *len = 0;

    uint64_t flags = spin_lock_irqsave(&net_lock);

    __asm__ volatile("dmb ish" ::: "memory");
    if (rxq.last_used == rxq.used->idx) {
        spin_unlock_irqrestore(&net_lock, flags);
        return 0;
    }

    uint16_t ui = (uint16_t)(rxq.last_used % rxq.size);
    uint32_t id   = rxq.used->ring[ui].id;
    uint32_t wlen = rxq.used->ring[ui].len;
    rxq.last_used++;

    if (id >= rxq.size) {
        spin_unlock_irqrestore(&net_lock, flags);
        return 0;
    }

    int rc;
    if (wlen < NET_HDR_LEN) {
        rc = 0;
    } else {
        uint32_t frame_len = wlen - NET_HDR_LEN;
        /* The device reported this length. Don't read past the buffer for it. */
        if (frame_len > NET_BUF_SIZE - NET_HDR_LEN) {
            frame_len = NET_BUF_SIZE - NET_HDR_LEN;
        }
        memcpy(out, rxq.bufs + (size_t)id * NET_BUF_SIZE + NET_HDR_LEN, frame_len);
        *len = frame_len;
        rc = 1;
    }

    /* Give the buffer back. */
    uint16_t ai = rxq.avail->idx;
    rxq.avail->ring[ai % rxq.size] = (uint16_t)id;
    __asm__ volatile("dmb ish" ::: "memory");
    rxq.avail->idx = (uint16_t)(ai + 1);
    __asm__ volatile("dmb ish" ::: "memory");
    virtio_mmio_write32(net_mmio, VIRTIO_MMIO_QUEUE_NOTIFY, 0);  /* queue 0 = RX */

    spin_unlock_irqrestore(&net_lock, flags);
    return rc;
}

bool virtio_net_available(void)
{
    return net_initialized;
}

void virtio_net_get_mac(uint8_t out_mac[6])
{
    for (int i = 0; i < 6; i++) {
        out_mac[i] = net_mac[i];
    }
}

/* ============================================================================
 * End of virtio_net.c
 * ============================================================================ */
