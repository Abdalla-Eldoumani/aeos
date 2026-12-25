/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/gui.h
 * Description: Starting the desktop
 * ============================================================================ */

#ifndef AEOS_GUI_H
#define AEOS_GUI_H

#include <aeos/types.h>

/**
 * Set up the desktop and its icons. Returns -1 when there is no display.
 */
int gui_init(void);

/**
 * Run the desktop, until the machine is turned off.
 */
void gui_run(void) __attribute__((noreturn));

bool gui_is_running(void);

#endif /* AEOS_GUI_H */
