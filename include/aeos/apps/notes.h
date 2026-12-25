/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/apps/notes.h
 * Description: Notes, a plain text editor for one file
 * ============================================================================ */

#ifndef AEOS_APPS_NOTES_H
#define AEOS_APPS_NOTES_H

#include <aeos/window.h>

/**
 * Open the window. Returns NULL when there is no memory.
 */
window_t *notes_create(void);

#endif /* AEOS_APPS_NOTES_H */

/* ============================================================================
 * End of notes.h
 * ============================================================================ */
