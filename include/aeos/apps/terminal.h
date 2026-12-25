/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/apps/terminal.h
 * Description: Terminal emulator application
 * ============================================================================ */

#ifndef AEOS_APPS_TERMINAL_H
#define AEOS_APPS_TERMINAL_H

#include <aeos/window.h>

/**
 * Open the window. Returns NULL when there is no memory.
 */
window_t *terminal_create(void);

#endif /* AEOS_APPS_TERMINAL_H */
