/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/gui.c
 * Description: Starting the desktop, and the list of its apps
 * ============================================================================ */

#include <aeos/gui.h>
#include <aeos/wm.h>
#include <aeos/desktop.h>
#include <aeos/virtio_input.h>
#include <aeos/virtio_gpu.h>
#include <aeos/apps/terminal.h>
#include <aeos/apps/filemanager.h>
#include <aeos/apps/settings.h>
#include <aeos/apps/about.h>
#include <aeos/apps/calculator.h>
#include <aeos/apps/sysmon.h>
#include <aeos/apps/notes.h>
#include <aeos/apps/tetris.h>
#include <aeos/notify.h>
#include <aeos/kprintf.h>
#include <aeos/theme.h>

static bool running;

/* An app is NULL when there was no memory for its window. */
static void opened(const void *app)
{
    if (app == NULL) {
        notify_error("Not enough memory");
    }
}

static void open_terminal(void)    { opened(terminal_create()); }
static void open_filemanager(void) { opened(filemanager_create()); }
static void open_settings(void)    { opened(settings_create()); }
static void open_about(void)       { opened(about_create()); }
static void open_calculator(void)  { opened(calculator_create()); }
static void open_sysmon(void)      { opened(sysmon_create()); }
static void open_notes(void)       { opened(notes_create()); }
static void open_tetris(void)      { opened(tetris_create()); }

int gui_init(void)
{
    if (virtio_gpu_update_display() != 0) {
        return -1;
    }

    if (virtio_input_init() != 0) {
        klog_warn("No mouse or keyboard. What you type here goes to the desktop");
    }

    desktop_add_icon("Terminal", ICON_TERMINAL, THEME_SUCCESS,    open_terminal);
    desktop_add_icon("Files",    ICON_FOLDER,   THEME_WARNING,    open_filemanager);
    desktop_add_icon("Settings", ICON_GEAR,     THEME_TEXT_SECONDARY, open_settings);
    desktop_add_icon("About",    ICON_INFO,     THEME_ACCENT,     open_about);
    desktop_add_icon("Calc",     ICON_KEYS,     THEME_ACCENT,     open_calculator);
    desktop_add_icon("SysMon",   ICON_GRAPH,    THEME_SUCCESS,    open_sysmon);
    desktop_add_icon("Notes",    ICON_PAGE,     THEME_WARNING,    open_notes);
    desktop_add_icon("Tetris",   ICON_BLOCKS,   THEME_DANGER,     open_tetris);
    return 0;
}

void gui_run(void)
{
    running = true;
    klog_info("The desktop is up");
    wm_run();
}

bool gui_is_running(void)
{
    return running;
}

/* ============================================================================
 * End of gui.c
 * ============================================================================ */
