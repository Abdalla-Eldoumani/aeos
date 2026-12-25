/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/apps/sysmon.h
 * Description: System monitor: CPU and heap over the last minute
 * ============================================================================ */

#ifndef AEOS_APPS_SYSMON_H
#define AEOS_APPS_SYSMON_H

#include <aeos/window.h>

/**
 * Open the window. Returns NULL when there is no memory.
 */
window_t *sysmon_create(void);

#endif /* AEOS_APPS_SYSMON_H */

/* ============================================================================
 * End of sysmon.h
 * ============================================================================ */
