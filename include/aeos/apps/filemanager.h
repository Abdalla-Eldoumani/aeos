/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/apps/filemanager.h
 * Description: File manager application
 * ============================================================================ */

#ifndef AEOS_APPS_FILEMANAGER_H
#define AEOS_APPS_FILEMANAGER_H

#include <aeos/window.h>

/**
 * Open the window. Returns NULL when there is no memory.
 */
window_t *filemanager_create(void);

#endif /* AEOS_APPS_FILEMANAGER_H */
