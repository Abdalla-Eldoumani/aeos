# The desktop

The code is in `src/kernel/`. `wm.c` has the main loop and the list of windows, `window.c` draws one, `desktop.c` has the icons, the taskbar and the start menu, and `notify.c` shows messages. `event.c` is the queue that input waits in.

## One frame

Everything is drawn again 30 times a second, from the back to the front, into one picture of 640 by 480 pixels. First the background and the icons, then the windows, then the taskbar and the menu, then messages, then the mouse pointer. Then the whole picture goes to the display. A window has no picture of its own, so nothing has to be copied when one moves, and nothing is ever out of date.

It didn't always redraw on its own. It used to wait for a key or the mouse, and that's why the clock stood still and a new window stayed empty until you moved something.

The start menu used to be drawn with the background. It opened behind the windows.

## Colours

The first screenshots of this desktop are cyan and pink. The theme was dark all along. A pixel in memory is blue, green, red and an unused byte, and the display had been told the unused byte comes first. So red showed up as green, green as red, and blue was always at full.

The background fades from one dark colour to a darker one. That difference is negative, and it was worked out in unsigned numbers, so it came out as four billion and some.

A check for this has to look from outside, because the numbers in memory were right the whole time. `make check` takes a screenshot of the running desktop and looks at three pixels.

## Input

The drivers for the mouse and the keyboard put events in a queue, and the main loop takes them out. A driver never calls the window manager. When there's no keyboard device, what you type in the terminal goes in the same queue.

QEMU gives the kernel a tablet. A mouse only says how far it moved, so its pointer and yours would drift apart. A tablet says where it is.

## Moving things

A window fades in over 180 ms while it slides up four pixels, and fades out in 120. The curve is `1 - (1 - t)³`, in `src/lib/anim.c`. It counts in 256ths, because the kernel is built without floating point.

## What it can't do

Windows can't be resized or minimised. The desktop is one thread, so it stands still while a command runs in the Terminal window. Most are done before you'd notice. For a program that loops, Ctrl+C ends it and the desktop goes on.
