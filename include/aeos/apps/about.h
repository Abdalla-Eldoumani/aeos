/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/apps/about.h
 * Description: About dialog
 * ============================================================================ */

#ifndef AEOS_APPS_ABOUT_H
#define AEOS_APPS_ABOUT_H

#include <aeos/window.h>

/**
 * Open the window. Returns NULL when there is no memory.
 */
window_t *about_create(void);

#endif /* AEOS_APPS_ABOUT_H */
