/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/proc/smp.c
 * Description: Starting the other cores, and turning the machine off
 * ============================================================================ */

#include <aeos/smp.h>
#include <aeos/gic.h>
#include <aeos/interrupts.h>
#include <aeos/kprintf.h>
#include <aeos/process.h>
#include <aeos/spinlock.h>
#include <aeos/string.h>
#include <aeos/types.h>
#include <aeos/vmm.h>

#define SECONDARY_STACK_SIZE 16384

/* How often to look for a core before giving up on it. A count and not a time:
 * a core that works needs far less. */
#define BRINGUP_SPINS 200000000ULL

/* PSCI function ids. CPU_ON is the 64-bit version, because an address goes with
 * it. */
#define PSCI_CPU_ON     0xC4000003ULL
#define PSCI_SYSTEM_OFF 0x84000008ULL

/* In secondary.asm. PSCI starts a core there with its MMU off, so it needs the
 * physical address, which is the one the kernel is linked at. */
extern void secondary_entry(void);

static uint8_t stacks[SMP_MAX_CPUS][SECONDARY_STACK_SIZE] __attribute__((aligned(16)));

static volatile uint32_t online[SMP_MAX_CPUS];

/* The virt board provides PSCI at EL2, so it is called with hvc. */
static int64_t psci_call(uint64_t function, uint64_t arg1, uint64_t arg2, uint64_t arg3)
{
    register uint64_t x0 __asm__("x0") = function;
    register uint64_t x1 __asm__("x1") = arg1;
    register uint64_t x2 __asm__("x2") = arg2;
    register uint64_t x3 __asm__("x3") = arg3;
    __asm__ volatile("hvc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3) : "memory");
    return (int64_t)x0;
}

bool smp_is_online(uint32_t cpu)
{
    return cpu < SMP_MAX_CPUS && online[cpu];
}

void smp_init(void)
{
    uint32_t count = 1;

    for (uint32_t cpu = 1; cpu < SMP_MAX_CPUS; cpu++) {
        /* The last argument arrives in the new core's x0. */
        int64_t rc = psci_call(PSCI_CPU_ON, cpu, (uint64_t)&secondary_entry,
                               (uint64_t)&stacks[cpu][SECONDARY_STACK_SIZE]);
        if (rc != 0) {
            klog_warn("smp: core %u didn't start (%lld)", cpu, rc);
            continue;
        }

        for (uint64_t i = 0; i < BRINGUP_SPINS && !online[cpu]; i++) {
            __asm__ volatile("isb");
        }
        if (!online[cpu]) {
            klog_warn("smp: core %u started but never got ready", cpu);
            continue;
        }

        count++;
        char name[16];
        snprintf(name, sizeof(name), "idle/cpu%u", cpu);
        process_t *idle = process_register_system(name);
        if (idle != NULL) {
            idle->cpu = cpu;
        }
    }

    klog_info("smp: %u cores online", count);
}

#ifdef TEST_BUILD
static void (*volatile test_job)(uint32_t cpu);
static volatile uint32_t test_done[SMP_MAX_CPUS];

static void run_test_job(uint32_t cpu)
{
    uint32_t irq = gic_acknowledge_irq();   /* what woke us */
    if (irq < 1020) {
        gic_end_of_irq(irq);
    }

    void (*job)(uint32_t cpu) = test_job;
    if (job != NULL && !test_done[cpu]) {
        job(cpu);
        __asm__ volatile("dmb ish" ::: "memory");
        test_done[cpu] = 1;
    }
}

uint32_t smp_test_run(void (*job)(uint32_t cpu))
{
    uint32_t ran = 0;

    for (uint32_t cpu = 1; cpu < SMP_MAX_CPUS; cpu++) {
        test_done[cpu] = 0;
    }
    test_job = job;
    __asm__ volatile("dsb ish" ::: "memory");

    /* Software interrupt 0 to cores 1 to 3 ends their wfi. */
    *(volatile uint32_t *)(uintptr_t)(GICD_BASE + 0xF00) = 0xEu << 16;

    for (uint32_t cpu = 1; cpu < SMP_MAX_CPUS; cpu++) {
        for (uint64_t i = 0; i < BRINGUP_SPINS && online[cpu] && !test_done[cpu]; i++) {
            __asm__ volatile("isb");
        }
        ran += test_done[cpu];
    }
    __asm__ volatile("dmb ish" ::: "memory");
    test_job = NULL;
    return ran;
}
#endif

/* The other cores get here from secondary.asm, each on its own stack. */
void secondary_main(void)
{
    uint32_t cpu = smp_cpu_id();

    /* The vectors first, so a fault in the rest says what it was. */
    __asm__ volatile("msr vbar_el1, %0" :: "r"((uint64_t)&exception_vector_table));
    __asm__ volatile("isb");

    vmm_enable_secondary();
    gic_init_core();

    klog_info("smp: core %u online", cpu);

    __asm__ volatile("dmb ish" ::: "memory");
    online[cpu] = 1;

    while (1) {
        __asm__ volatile("wfi");
#ifdef TEST_BUILD
        run_test_job(cpu);
#endif
    }
}

void smp_power_off(void)
{
    psci_call(PSCI_SYSTEM_OFF, 0, 0, 0);

    /* Only if there is no PSCI. */
    while (1) {
        __asm__ volatile("wfi");
    }
}

/* ============================================================================
 * End of smp.c
 * ============================================================================ */
