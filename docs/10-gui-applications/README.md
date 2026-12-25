# Apps

The code is in `src/apps/`, one file for each.

## How an app is put together

An app is a function that makes a window and gives it up to four callbacks, for drawing, keys, clicks and closing. Its data hangs off the window and is freed with it. There is no thread behind an app. Drawing happens 30 times a second, so an app that needs to do something over time does it there. That's how a Tetris piece falls.

To add one, write the file, put it in `C_SOURCES` in the Makefile and add a line to `gui_init` in `src/kernel/gui.c`. That line gives it an icon and a row in the start menu. There's room for eight icons, so a ninth needs `MAX_ICONS` raised in `desktop.c`.

`about.c` is the shortest one to start from.

## The ones that are there

Terminal runs the shell's commands. It understands the escape sequences for colours, for moving the cursor and for clearing the screen. Page Up goes back through 200 lines.

Files shows directories and the first 2 KB of a file. Notes is the editor's buffer without vi's modes. It saves to `/notes.txt` with Ctrl+S and when you close it.

Calc counts in millionths. Whatever doesn't fit in 64 bits says Error, and so does dividing by zero.

SysMon shows how busy core 0 was in the last minute and how full the heap is. How busy means how long the idle thread didn't run.

Tetris has the usual seven pieces, gets faster with every level and keeps the high score in `/tetris_high.bin`. The arrows move and turn, space drops the piece and P pauses.

Settings and About show what the machine is. There is nothing to set yet.
