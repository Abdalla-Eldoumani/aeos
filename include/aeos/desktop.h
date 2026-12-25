/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/desktop.h
 * Description: The icons, the taskbar and the start menu
 * ============================================================================ */

#ifndef AEOS_DESKTOP_H
#define AEOS_DESKTOP_H

#include <aeos/types.h>

#define TASKBAR_HEIGHT  32

typedef enum {
    ICON_TERMINAL,
    ICON_FOLDER,
    ICON_GEAR,
    ICON_INFO,
    ICON_KEYS,
    ICON_GRAPH,
    ICON_PAGE,
    ICON_BLOCKS
} icon_shape_t;

/**
 * Add an app. It gets an icon and a row in the start menu, and both call launch.
 */
void desktop_add_icon(const char *name, icon_shape_t shape, uint32_t color, void (*launch)(void));

/**
 * Draw what is behind the windows: the background and the icons.
 */
void desktop_paint(void);

/**
 * Draw what is in front of them: the taskbar and the menu. The row under the
 * mouse is lit.
 */
void desktop_paint_bars(int32_t mouse_x, int32_t mouse_y);

/**
 * A click anywhere. Returns true if it was on the taskbar or the menu, so no
 * window should get it.
 */
bool desktop_click_bars(int32_t x, int32_t y);

/**
 * A click where there is no window. The second one on an icon within half a
 * second launches it.
 */
void desktop_click(int32_t x, int32_t y);

/**
 * Close the start menu. Returns whether it was open.
 */
bool desktop_close_menu(void);

#endif /* AEOS_DESKTOP_H */
