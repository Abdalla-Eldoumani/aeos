/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/mm/vmm.c
 * Description: Page tables: the kernel's map and the user program's window
 * ============================================================================ */

#include <aeos/vmm.h>
#include <aeos/mm.h>
#include <aeos/kprintf.h>

/* An array, because a read of four bytes through a scalar char is out of bounds
 * to the compiler. */
extern char _kernel_start[];

/* The devices the kernel uses sit between these: the GIC, the UART, the clock
 * and the virtio slots. */
#define DEVICES_START   0x08000000ULL
#define DEVICES_END     0x0A200000ULL

/* MAIR_EL1 entries, picked by a descriptor's AttrIndx field. */
#define ATTRIDX_DEVICE  0u
#define ATTRIDX_NORMAL  1u

/* Descriptor bits (ARMv8-A VMSAv8-64). At levels 1 and 2, 0b01 is a block and
 * 0b11 points to the next table. At level 3, 0b11 is a page. */
#define DESC_BLOCK      0x1ULL
#define DESC_TABLE      0x3ULL
#define DESC_PAGE       0x3ULL
#define DESC_ATTR(idx)  ((uint64_t)(idx) << 2)
#define DESC_EL0_RW     (1ULL << 6)     /* without either, user code has no access */
#define DESC_EL0_RO     (3ULL << 6)
#define DESC_SH_INNER   (3ULL << 8)
#define DESC_AF         (1ULL << 10)    /* a clear access flag faults */
#define DESC_PXN        (1ULL << 53)    /* the kernel can't run it */
#define DESC_UXN        (1ULL << 54)    /* user code can't run it */

#define L1_INDEX(va)    (((va) >> 30) & 0x1FF)  /* 1 GB each */
#define L2_INDEX(va)    (((va) >> 21) & 0x1FF)  /* 2 MB each */
#define L3_INDEX(va)    (((va) >> 12) & 0x1FF)  /* 4 KB each */

#define SCTLR_M  (1ULL << 0)
#define SCTLR_C  (1ULL << 2)
#define SCTLR_I  (1ULL << 12)

/* All in BSS, so every entry starts out invalid. */
static uint64_t ttbr0_l1[512] __attribute__((aligned(4096)));
static uint64_t ttbr1_l1[512] __attribute__((aligned(4096)));
static uint64_t device_l2[512] __attribute__((aligned(4096)));
static uint64_t user_l2[512] __attribute__((aligned(4096)));
static uint64_t user_l3[512] __attribute__((aligned(4096)));

static void vmm_build_tables(void)
{
    /* Only the devices are mapped below RAM. The 128 MB under them stay empty,
     * so using a null pointer faults and says where. */
    ttbr0_l1[L1_INDEX(DEVICES_START)] = (uint64_t)device_l2 | DESC_TABLE;
    for (uint64_t pa = DEVICES_START; pa < DEVICES_END; pa += 0x200000) {
        device_l2[L2_INDEX(pa)] = pa | DESC_AF | DESC_PXN | DESC_UXN |
                                  DESC_ATTR(ATTRIDX_DEVICE) | DESC_BLOCK;
    }

    /* RAM as one block. The kernel runs from it, so it is writable and
     * executable. */
    uint64_t ram = PHYS_RAM_START | DESC_AF | DESC_SH_INNER |
                   DESC_ATTR(ATTRIDX_NORMAL) | DESC_BLOCK;
    ttbr0_l1[L1_INDEX(PHYS_RAM_START)] = ram;
    ttbr1_l1[L1_INDEX(VMM_TTBR1_BASE + PHYS_RAM_START)] = ram;

    ttbr0_l1[L1_INDEX(USER_WINDOW_BASE)] = (uint64_t)user_l2 | DESC_TABLE;
    user_l2[L2_INDEX(USER_WINDOW_BASE)] = (uint64_t)user_l3 | DESC_TABLE;
}

/* Point this core at the tables and turn translation on. */
static void vmm_enable(void)
{
    uint64_t mmfr0;
    __asm__ volatile("mrs %0, id_aa64mmfr0_el1" : "=r"(mmfr0));
    uint64_t ips = mmfr0 & 0x7;     /* the physical address size this CPU has */

    /* Attr1 is normal write-back memory, Attr0 is device memory. */
    uint64_t mair = 0xFFULL << 8;

    /* 4 KB pages and 39-bit addresses for both halves, with cacheable table
     * walks. TG0 and TG1 encode 4 KB differently: 0b00 and 0b10. */
    uint64_t tcr = (25ULL)              /* T0SZ */
                 | (1ULL << 8)          /* IRGN0 */
                 | (1ULL << 10)         /* ORGN0 */
                 | (3ULL << 12)         /* SH0 */
                 | (0ULL << 14)         /* TG0 */
                 | (25ULL << 16)        /* T1SZ */
                 | (1ULL << 24)         /* IRGN1 */
                 | (1ULL << 26)         /* ORGN1 */
                 | (3ULL << 28)         /* SH1 */
                 | (2ULL << 30)         /* TG1 */
                 | (ips << 32);

    __asm__ volatile("msr mair_el1, %0"  :: "r"(mair));
    __asm__ volatile("msr tcr_el1,  %0"  :: "r"(tcr));
    __asm__ volatile("msr ttbr0_el1, %0" :: "r"((uint64_t)&ttbr0_l1));
    __asm__ volatile("msr ttbr1_el1, %0" :: "r"((uint64_t)&ttbr1_l1));

    __asm__ volatile("dsb sy" ::: "memory");
    __asm__ volatile("tlbi vmalle1");
    __asm__ volatile("dsb sy" ::: "memory");
    __asm__ volatile("isb");

    /* The MMU and the caches together: what caching does with the MMU off is up
     * to the CPU. */
    uint64_t sctlr;
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    sctlr |= SCTLR_M | SCTLR_C | SCTLR_I;
    __asm__ volatile("msr sctlr_el1, %0" :: "r"(sctlr));
    __asm__ volatile("isb");
}

void vmm_init(void)
{
    vmm_build_tables();
    vmm_enable();
}

void vmm_enable_secondary(void)
{
    vmm_enable();
}

/* Make a changed entry visible to the table walker and drop the old one. */
static void sync_user_page(uint64_t uva)
{
    __asm__ volatile("dsb ish" ::: "memory");
    __asm__ volatile("tlbi vaae1is, %0" :: "r"((uva >> 12) & 0xFFFFFFFFFFFULL));
    __asm__ volatile("dsb ish" ::: "memory");
    __asm__ volatile("isb");
}

void vmm_map_user_page(uint64_t uva, uint64_t pa, user_prot_t prot)
{
    uint64_t access = (prot == USER_TEXT) ? DESC_EL0_RO : (DESC_EL0_RW | DESC_UXN);

    user_l3[L3_INDEX(uva)] = pa | access | DESC_PXN | DESC_AF | DESC_SH_INNER |
                             DESC_ATTR(ATTRIDX_NORMAL) | DESC_PAGE;
    sync_user_page(uva);
}

void vmm_unmap_user_page(uint64_t uva)
{
    user_l3[L3_INDEX(uva)] = 0;
    sync_user_page(uva);
}

bool vmm_user_range_mapped(uint64_t uva, uint64_t len)
{
    if (len == 0) {
        return true;
    }
    /* Written so that nothing here can wrap around. */
    if (uva < USER_WINDOW_BASE || uva >= USER_WINDOW_TOP || len > USER_WINDOW_TOP - uva) {
        return false;
    }
    for (uint64_t page = L3_INDEX(uva); page <= L3_INDEX(uva + len - 1); page++) {
        if (user_l3[page] == 0) {
            return false;
        }
    }
    return true;
}

uint32_t vmm_ttbr1_alias_read(uint64_t pa)
{
    return *(volatile uint32_t *)(VMM_TTBR1_BASE + pa);
}

void vmm_report(void)
{
    uint64_t sctlr;
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));

    uint64_t pa = (uint64_t)_kernel_start;
    bool same = *(volatile uint32_t *)pa == vmm_ttbr1_alias_read(pa);

    klog_info("MMU enabled (M=%u C=%u I=%u), high-half view %s",
              (uint32_t)(sctlr & 1), (uint32_t)((sctlr >> 2) & 1),
              (uint32_t)((sctlr >> 12) & 1), same ? "matches" : "DOES NOT MATCH");
}

/* ============================================================================
 * End of vmm.c
 * ============================================================================ */
