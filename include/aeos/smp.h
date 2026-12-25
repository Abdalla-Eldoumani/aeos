/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/smp.h
 * Description: Starting the other cores
 * ============================================================================ */

#ifndef AEOS_SMP_H
#define AEOS_SMP_H

#include <aeos/types.h>

#define SMP_MAX_CPUS 4

/**
 * Start cores 1 to 3 through PSCI. Each one turns on its MMU, says it is there
 * and goes to sleep: they don't run threads yet. A core that doesn't start is
 * logged and left out, so this always returns.
 */
void smp_init(void);

/**
 * Whether a core has come up. Core 0 is the one that asks.
 */
bool smp_is_online(uint32_t cpu);

/**
 * Turn the machine off. QEMU exits.
 */
void smp_power_off(void) __attribute__((noreturn));

#ifdef TEST_BUILD
/**
 * Run job(core) on cores 1 to 3 at the same time and wait for them. Returns how
 * many ran it.
 */
uint32_t smp_test_run(void (*job)(uint32_t cpu));
#endif

#endif /* AEOS_SMP_H */
