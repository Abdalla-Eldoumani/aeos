/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/notify.h
 * Description: Messages that slide in at the top right and fade out
 * ============================================================================ */

#ifndef AEOS_NOTIFY_H
#define AEOS_NOTIFY_H

#include <aeos/types.h>

/**
 * Show a message for four seconds, cut to 30 characters. The oldest goes when
 * there are three already.
 */
void notify_info(const char *msg);
void notify_error(const char *msg);

/**
 * Draw the messages, on top of everything but the mouse pointer.
 */
void notify_render(void);

bool notify_active(void);

/**
 * Fade them all out now.
 */
void notify_dismiss_all(void);

#endif /* AEOS_NOTIFY_H */

/* ============================================================================
 * End of notify.h
 * ============================================================================ */
