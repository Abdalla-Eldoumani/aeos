/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/bootscreen.h
 * Description: What the display shows while the kernel starts
 * ============================================================================ */

#ifndef AEOS_BOOTSCREEN_H
#define AEOS_BOOTSCREEN_H

#include <aeos/types.h>

/**
 * Put the name on the display. It stays until the desktop is drawn.
 */
void bootscreen_show(void);

/**
 * Whether T was typed on the serial port during boot.
 */
bool bootscreen_text_mode_requested(void);

#endif /* AEOS_BOOTSCREEN_H */
