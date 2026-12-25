/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/wm.h
 * Description: Window Manager interface
 * ============================================================================ */

#ifndef AEOS_WM_H
#define AEOS_WM_H

#include <aeos/types.h>
#include <aeos/window.h>

/**
 * Show a window, on top and with the focus.
 */
void wm_register_window(window_t *win);

/**
 * Bring a window to the front and give it the focus.
 */
void wm_focus_window(window_t *win);

/**
 * The bottom window. The rest follow through next.
 */
window_t *wm_get_window_list(void);

/**
 * Handle events and draw, until the machine is turned off.
 */
void wm_run(void) __attribute__((noreturn));

#endif /* AEOS_WM_H */
