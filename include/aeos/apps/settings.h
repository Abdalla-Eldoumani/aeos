/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/apps/settings.h
 * Description: Settings application
 * ============================================================================ */

#ifndef AEOS_APPS_SETTINGS_H
#define AEOS_APPS_SETTINGS_H

#include <aeos/window.h>

/**
 * Open the window. Returns NULL when there is no memory.
 */
window_t *settings_create(void);

#endif /* AEOS_APPS_SETTINGS_H */
