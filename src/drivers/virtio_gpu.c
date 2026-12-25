/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/drivers/virtio_gpu.c
 * Description: VirtIO GPU driver implementation
 * ============================================================================ */

#include <aeos/virtio_gpu.h>
#include <aeos/framebuffer.h>
#include <aeos/kprintf.h>
#include <aeos/string.h>
#include <aeos/heap.h>

/* Virtqueue configuration */
#define VIRTQ_SIZE 64  /* Queue size (must be power of 2) */

/* Virtqueue structure */
typedef struct {
    virtq_desc_t *desc;      /* Descriptor table */
    virtq_avail_t *avail;    /* Available ring */
    virtq_used_t *used;      /* Used ring */
    uint16_t last_used_idx;  /* Last processed used index */
    uint16_t num_free;       /* Number of free descriptors */
    uint16_t free_head;      /* First free descriptor */
} virtqueue_t;

static struct {
    volatile uint32_t *mmio;
    uint32_t next_resource_id;
    uint32_t display_resource_id;   /* 0 until the display is set up */
    bool initialized;
} gpu_dev;

/* Control virtqueue (queue 0) */
static virtqueue_t ctrl_vq;

/**
 * Initialize a virtqueue
 */
static int virtqueue_init(virtqueue_t *vq, volatile uint32_t *mmio, uint32_t queue_idx)
{
    uint32_t queue_size;
    size_t desc_size, avail_size, used_size;
    uint8_t *queue_mem;
    uint64_t desc_addr, avail_addr, used_addr;
    uint32_t i;

    /* Select queue */
    virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_SEL, queue_idx);

    /* Get maximum queue size */
    queue_size = virtio_mmio_read32(mmio, VIRTIO_MMIO_QUEUE_NUM_MAX);
    if (queue_size == 0) {
        klog_error("Queue %u not available", queue_idx);
        return -1;
    }

    if (queue_size > VIRTQ_SIZE) {
        queue_size = VIRTQ_SIZE;
    }

    /* Calculate sizes */
    desc_size = sizeof(virtq_desc_t) * queue_size;
    avail_size = sizeof(uint16_t) * (3 + queue_size);
    used_size = sizeof(uint16_t) * 3 + sizeof(virtq_used_elem_t) * queue_size;

    /* For legacy VirtIO, used ring must be page-aligned after avail ring */
    /* Calculate offset for used ring (page-aligned) */
    size_t avail_offset = desc_size;
    size_t used_offset = (desc_size + avail_size + 4095) & ~4095ULL;  /* Page-align used ring */

    /* Allocate memory (must be page-aligned for legacy v1) */
    size_t total_size = used_offset + used_size + 8192;  /* Extra for alignment */
    uint8_t *raw_mem = (uint8_t *)kmalloc(total_size);
    if (!raw_mem) {
        klog_error("Failed to allocate queue memory");
        return -1;
    }

    /* Align to 4KB page boundary (required for legacy VirtIO v1) */
    uint64_t addr = (uint64_t)raw_mem;
    uint64_t aligned_addr = (addr + 4095) & ~4095ULL;  /* Round up to next 4KB */
    queue_mem = (uint8_t *)aligned_addr;

    /* Clear queue memory */
    memset(queue_mem, 0, used_offset + used_size);

    /* Set up descriptor table */
    vq->desc = (virtq_desc_t *)queue_mem;
    vq->avail = (virtq_avail_t *)(queue_mem + avail_offset);
    vq->used = (virtq_used_t *)(queue_mem + used_offset);  /* Page-aligned for legacy */

    klog_debug("  Queue layout: desc=%p avail=%p used=%p",
              vq->desc, vq->avail, vq->used);

    /* Initialize free list */
    vq->num_free = queue_size;
    vq->free_head = 0;
    vq->last_used_idx = 0;

    for (i = 0; i < queue_size - 1; i++) {
        vq->desc[i].next = i + 1;
    }
    vq->desc[queue_size - 1].next = 0;

    /* Get physical addresses (we're using identity mapping) */
    desc_addr = (uint64_t)vq->desc;
    avail_addr = (uint64_t)vq->avail;
    used_addr = (uint64_t)vq->used;

    /* Check device version for correct initialization */
    uint32_t version = virtio_mmio_read32(mmio, VIRTIO_MMIO_VERSION);

    /* Configure queue in device */
    virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_NUM, queue_size);
    klog_debug("  Queue %u: size=%u, version=%u", queue_idx, queue_size, version);

    if (version == 1) {
        /* Legacy VirtIO v1: Use QUEUE_ALIGN and QUEUE_PFN */
        klog_debug("  Using legacy queue initialization (v1)");
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_ALIGN, 4096);  /* Page size */

        /* Calculate page frame number (descriptor table address / page size) */
        uint32_t pfn = (uint32_t)(desc_addr >> 12);  /* Divide by 4096 */
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_PFN, pfn);

        klog_debug("  Queue PFN=0x%x (desc_addr=0x%p)", pfn, (void*)desc_addr);
    } else {
        /* Modern VirtIO v2: Use separate descriptor/avail/used addresses */
        klog_debug("  Using modern queue initialization (v2)");
        klog_debug("  desc=0x%x avail=0x%x used=0x%x",
                  (uint32_t)desc_addr, (uint32_t)avail_addr, (uint32_t)used_addr);
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_DESC_LOW, (uint32_t)(desc_addr & 0xFFFFFFFF));
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_DESC_HIGH, (uint32_t)(desc_addr >> 32));
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_AVAIL_LOW, (uint32_t)(avail_addr & 0xFFFFFFFF));
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_AVAIL_HIGH, (uint32_t)(avail_addr >> 32));
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_USED_LOW, (uint32_t)(used_addr & 0xFFFFFFFF));
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_USED_HIGH, (uint32_t)(used_addr >> 32));

        /* Memory barrier before marking queue ready */
        __asm__ volatile("dmb sy" ::: "memory");

        /* Mark queue as ready */
        virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_READY, 1);
    }

    return 0;
}

/**
 * Submit a command to the control virtqueue
 * @param cmd Command buffer (read-only)
 * @param cmd_len Command length
 * @param resp Response buffer (write-only)
 * @param resp_len Response length
 * @return 0 on success, -1 on error
 */
static int virtio_gpu_submit_cmd(void *cmd, size_t cmd_len, void *resp, size_t resp_len)
{
    volatile uint32_t *mmio = gpu_dev.mmio;
    uint16_t cmd_desc, resp_desc;
    uint16_t old_avail_idx;

    if (!gpu_dev.initialized || ctrl_vq.num_free < 2) {
        return -1;
    }

    /* Allocate descriptor for command */
    cmd_desc = ctrl_vq.free_head;
    ctrl_vq.free_head = ctrl_vq.desc[cmd_desc].next;
    ctrl_vq.num_free--;

    /* Allocate descriptor for response */
    resp_desc = ctrl_vq.free_head;
    ctrl_vq.free_head = ctrl_vq.desc[resp_desc].next;
    ctrl_vq.num_free--;

    /* Set up command descriptor (device reads from this) */
    ctrl_vq.desc[cmd_desc].addr = (uint64_t)cmd;
    ctrl_vq.desc[cmd_desc].len = cmd_len;
    ctrl_vq.desc[cmd_desc].flags = VIRTQ_DESC_F_NEXT;
    ctrl_vq.desc[cmd_desc].next = resp_desc;

    /* Set up response descriptor (device writes to this) */
    ctrl_vq.desc[resp_desc].addr = (uint64_t)resp;
    ctrl_vq.desc[resp_desc].len = resp_len;
    ctrl_vq.desc[resp_desc].flags = VIRTQ_DESC_F_WRITE;
    ctrl_vq.desc[resp_desc].next = 0;

    /* Add to available ring */
    old_avail_idx = ctrl_vq.avail->idx;
    ctrl_vq.avail->ring[old_avail_idx % VIRTQ_SIZE] = cmd_desc;

    /* Memory barrier - ensure all memory writes are visible */
    __asm__ volatile("dmb ish" ::: "memory");
    __asm__ volatile("dsb ish" ::: "memory");

    ctrl_vq.avail->idx = old_avail_idx + 1;

    /* Another barrier after updating avail idx */
    __asm__ volatile("dmb ish" ::: "memory");
    __asm__ volatile("dsb ish" ::: "memory");

    /* Notify device (write to queue notify register) */
    virtio_mmio_write32(mmio, VIRTIO_MMIO_QUEUE_NOTIFY, 0);

    /* Wait for response (with timeout to prevent infinite hang) */
    uint32_t timeout = 1000000;  /* ~1 second timeout */
    while (ctrl_vq.used->idx == ctrl_vq.last_used_idx) {
        if (--timeout == 0) {
            /* Check interrupt status to see if device tried to signal */
            uint32_t isr = virtio_mmio_read32(mmio, VIRTIO_MMIO_INTERRUPT_STATUS);
            klog_error("GPU command timeout! used->idx=%u last_used=%u isr=0x%x",
                       ctrl_vq.used->idx, ctrl_vq.last_used_idx, isr);
            /* Return descriptors to free list */
            ctrl_vq.desc[resp_desc].next = ctrl_vq.free_head;
            ctrl_vq.free_head = cmd_desc;
            ctrl_vq.num_free += 2;
            return -1;
        }
        /* Memory barrier before reading used ring */
        __asm__ volatile("dmb ish" ::: "memory");
    }

    /* Process completion and free descriptors */
    ctrl_vq.last_used_idx++;

    /* Return descriptors to free list */
    ctrl_vq.desc[resp_desc].next = ctrl_vq.free_head;
    ctrl_vq.free_head = cmd_desc;
    ctrl_vq.num_free += 2;

    return 0;
}

/**
 * Initialize VirtIO GPU driver
 */
int virtio_gpu_init(void)
{
    volatile uint32_t *mmio = NULL;

    /* Empty slots answer with device id 0. */
    for (uint32_t i = 0; i < VIRTIO_MMIO_COUNT && mmio == NULL; i++) {
        volatile uint32_t *slot =
            (volatile uint32_t *)(uint64_t)(VIRTIO_MMIO_BASE + i * VIRTIO_MMIO_SIZE);
        if (virtio_mmio_read32(slot, VIRTIO_MMIO_MAGIC) == VIRTIO_MAGIC &&
            virtio_mmio_read32(slot, VIRTIO_MMIO_DEVICE_ID) == VIRTIO_ID_GPU) {
            mmio = slot;
        }
    }
    if (mmio == NULL) {
        return -1;
    }
    gpu_dev.mmio = mmio;

    /* Reset device */
    virtio_mmio_write32(mmio, VIRTIO_MMIO_STATUS, 0);

    /* Set ACKNOWLEDGE status */
    virtio_mmio_write32(mmio, VIRTIO_MMIO_STATUS, VIRTIO_STATUS_ACKNOWLEDGE);

    /* Set DRIVER status */
    uint32_t status = virtio_mmio_read32(mmio, VIRTIO_MMIO_STATUS);
    virtio_mmio_write32(mmio, VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_DRIVER);

    /* Read device features using selector register */
    virtio_mmio_write32(mmio, VIRTIO_MMIO_DEVICE_FEATURES_SEL, 0);  /* Select low 32 bits */
    uint32_t features_lo = virtio_mmio_read32(mmio, VIRTIO_MMIO_DEVICE_FEATURES);
    virtio_mmio_write32(mmio, VIRTIO_MMIO_DEVICE_FEATURES_SEL, 1);  /* Select high 32 bits */
    uint32_t features_hi = virtio_mmio_read32(mmio, VIRTIO_MMIO_DEVICE_FEATURES);

    klog_debug("Device features: 0x%x%x", features_hi, features_lo);

    /* Check device version */
    uint32_t dev_version = virtio_mmio_read32(mmio, VIRTIO_MMIO_VERSION);

    /* For version 1 (legacy), feature negotiation is optional */
    /* For version 2 (modern), we MUST negotiate VIRTIO_F_VERSION_1 */
    if (dev_version == 1) {
        /* Legacy device - must set guest page size first */
        klog_debug("Using legacy VirtIO (version 1)");
        virtio_mmio_write32(mmio, VIRTIO_MMIO_GUEST_PAGE_SIZE, 4096);
    } else {
        /* Modern device - write driver features */
        /* We must accept VIRTIO_F_VERSION_1 (bit 32) */
        klog_debug("Using modern VirtIO (version 2)");

        /* Write low 32 bits of features (accept all device features) */
        virtio_mmio_write32(mmio, VIRTIO_MMIO_DRIVER_FEATURES_SEL, 0);
        virtio_mmio_write32(mmio, VIRTIO_MMIO_DRIVER_FEATURES, features_lo);

        /* Write high 32 bits - MUST include VERSION_1 (bit 0 of high word = bit 32) */
        virtio_mmio_write32(mmio, VIRTIO_MMIO_DRIVER_FEATURES_SEL, 1);
        virtio_mmio_write32(mmio, VIRTIO_MMIO_DRIVER_FEATURES, features_hi | 1);  /* Bit 32 = VERSION_1 */
    }

    /* Set FEATURES_OK */
    status = virtio_mmio_read32(mmio, VIRTIO_MMIO_STATUS);
    virtio_mmio_write32(mmio, VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_FEATURES_OK);

    /* Verify FEATURES_OK */
    status = virtio_mmio_read32(mmio, VIRTIO_MMIO_STATUS);
    if (!(status & VIRTIO_STATUS_FEATURES_OK)) {
        klog_error("Device did not accept our features");
        return -1;
    }

    /* Initialize control virtqueue (queue 0) */
    if (virtqueue_init(&ctrl_vq, mmio, 0) != 0) {
        klog_error("Failed to initialize control virtqueue");
        return -1;
    }

    /* Set DRIVER_OK */
    status = virtio_mmio_read32(mmio, VIRTIO_MMIO_STATUS);
    virtio_mmio_write32(mmio, VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_DRIVER_OK);

    gpu_dev.initialized = true;
    gpu_dev.next_resource_id = 1;   /* 0 means none */
    return 0;
}

/**
 * Create 2D resource
 */
static uint32_t virtio_gpu_create_resource(uint32_t width, uint32_t height, uint32_t format)
{
    virtio_gpu_resource_create_2d_t cmd;
    virtio_gpu_ctrl_hdr_t resp;
    uint32_t resource_id;

    resource_id = gpu_dev.next_resource_id++;

    /* Prepare command */
    memset(&cmd, 0, sizeof(cmd));
    cmd.hdr.type = VIRTIO_GPU_CMD_RESOURCE_CREATE_2D;
    cmd.resource_id = resource_id;
    cmd.format = format;
    cmd.width = width;
    cmd.height = height;

    klog_debug("GPU CMD: CREATE_2D (0x%x) res=%u %ux%u fmt=%u",
               cmd.hdr.type, resource_id, width, height, format);

    /* Submit command */
    memset(&resp, 0, sizeof(resp));
    if (virtio_gpu_submit_cmd(&cmd, sizeof(cmd), &resp, sizeof(resp)) != 0) {
        klog_error("Failed to create resource");
        return 0;
    }

    klog_debug("Created 2D resource %u (%ux%u, format=%u)", resource_id, width, height, format);
    return resource_id;
}

/**
 * Set scanout
 */
static int virtio_gpu_set_scanout(uint32_t scanout_id, uint32_t resource_id,
                            uint32_t width, uint32_t height)
{
    virtio_gpu_set_scanout_t cmd;
    virtio_gpu_ctrl_hdr_t resp;

    /* Prepare command */
    memset(&cmd, 0, sizeof(cmd));
    cmd.hdr.type = VIRTIO_GPU_CMD_SET_SCANOUT;
    cmd.scanout_id = scanout_id;
    cmd.resource_id = resource_id;
    cmd.r.x = 0;
    cmd.r.y = 0;
    cmd.r.width = width;
    cmd.r.height = height;

    /* Submit command */
    memset(&resp, 0, sizeof(resp));
    if (virtio_gpu_submit_cmd(&cmd, sizeof(cmd), &resp, sizeof(resp)) != 0) {
        klog_error("Failed to set scanout");
        return -1;
    }

    klog_debug("Set scanout %u to resource %u (%ux%u)", scanout_id, resource_id, width, height);
    return 0;
}

/**
 * Transfer to host
 */
static int virtio_gpu_transfer_to_host(uint32_t resource_id, uint32_t x, uint32_t y,
                                  uint32_t width, uint32_t height)
{
    virtio_gpu_transfer_to_host_2d_t cmd;
    virtio_gpu_ctrl_hdr_t resp;

    /* The device reads the framebuffer out of RAM, so what was drawn has to get
     * there first. */
    __asm__ volatile("dsb ish" ::: "memory");

    /* Prepare command */
    memset(&cmd, 0, sizeof(cmd));
    cmd.hdr.type = VIRTIO_GPU_CMD_TRANSFER_TO_HOST_2D;
    cmd.r.x = x;
    cmd.r.y = y;
    cmd.r.width = width;
    cmd.r.height = height;
    cmd.offset = 0;
    cmd.resource_id = resource_id;

    /* Submit command */
    memset(&resp, 0, sizeof(resp));
    if (virtio_gpu_submit_cmd(&cmd, sizeof(cmd), &resp, sizeof(resp)) != 0) {
        klog_error("Failed to transfer to host");
        return -1;
    }

    return 0;
}

/**
 * Flush resource
 */
static int virtio_gpu_flush(uint32_t resource_id, uint32_t x, uint32_t y,
                      uint32_t width, uint32_t height)
{
    virtio_gpu_resource_flush_t cmd;
    virtio_gpu_ctrl_hdr_t resp;

    /* Prepare command */
    memset(&cmd, 0, sizeof(cmd));
    cmd.hdr.type = VIRTIO_GPU_CMD_RESOURCE_FLUSH;
    cmd.r.x = x;
    cmd.r.y = y;
    cmd.r.width = width;
    cmd.r.height = height;
    cmd.resource_id = resource_id;

    /* Submit command */
    memset(&resp, 0, sizeof(resp));
    if (virtio_gpu_submit_cmd(&cmd, sizeof(cmd), &resp, sizeof(resp)) != 0) {
        klog_error("Failed to flush resource");
        return -1;
    }

    return 0;
}

/**
 * Attach backing store (framebuffer memory) to resource
 */
static int virtio_gpu_attach_backing(uint32_t resource_id, void *addr, uint32_t size)
{
    struct {
        virtio_gpu_resource_attach_backing_t hdr;
        virtio_gpu_mem_entry_t mem;
    } __attribute__((packed)) cmd;
    virtio_gpu_ctrl_hdr_t resp;

    /* Prepare command */
    memset(&cmd, 0, sizeof(cmd));
    cmd.hdr.hdr.type = VIRTIO_GPU_CMD_RESOURCE_ATTACH_BACKING;
    cmd.hdr.resource_id = resource_id;
    cmd.hdr.nr_entries = 1;
    cmd.mem.addr = (uint64_t)addr;
    cmd.mem.length = size;

    /* Submit command */
    memset(&resp, 0, sizeof(resp));
    if (virtio_gpu_submit_cmd(&cmd, sizeof(cmd), &resp, sizeof(resp)) != 0) {
        klog_error("Failed to attach backing");
        return -1;
    }

    klog_debug("Attached backing %p (size=%u) to resource %u", addr, size, resource_id);
    return 0;
}

/**
 * Send the framebuffer to the display. The first call sets the display up.
 */
int virtio_gpu_update_display(void)
{
    if (!gpu_dev.initialized || fb_pixels() == NULL) {
        return -1;
    }

    uint32_t id = gpu_dev.display_resource_id;
    if (id == 0) {
        /* fb_putpixel stores 0xFFRRGGBB, which is B, G, R, X in memory. */
        id = virtio_gpu_create_resource(FB_WIDTH, FB_HEIGHT, VIRTIO_GPU_FORMAT_B8G8R8X8_UNORM);
        if (id == 0 ||
            virtio_gpu_attach_backing(id, fb_pixels(), FB_WIDTH * FB_HEIGHT * 4) != 0 ||
            virtio_gpu_set_scanout(0, id, FB_WIDTH, FB_HEIGHT) != 0) {
            return -1;
        }
        gpu_dev.display_resource_id = id;
        klog_info("virtio-gpu: %ux%u display", FB_WIDTH, FB_HEIGHT);
    }

    if (virtio_gpu_transfer_to_host(id, 0, 0, FB_WIDTH, FB_HEIGHT) != 0) {
        return -1;
    }
    return virtio_gpu_flush(id, 0, 0, FB_WIDTH, FB_HEIGHT);
}

/* ============================================================================
 * End of virtio_gpu.c
 * ============================================================================ */
