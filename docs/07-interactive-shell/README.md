# The shell and the editor

The code is in `src/kernel/shell.c` and `src/kernel/editor.c`.

## The shell

Every command is a row in one table at the end of `shell.c`: a name, a function and a line of help. `help` prints that table. It used to be typed out by hand, and `exec`, `kill`, `ping` and `startx` were missing from it.

Up and down go through the last 32 commands. `save` keeps those too, in `aeos_hist.img`.

`|` works the simple way. The first command runs to its end and everything it prints is collected, up to 16 KB. Then the next one runs and reads that. There is no `>` or `<`, and only `grep` reads from a pipe.

The same commands run in the Terminal window. It sends the line to the same function and takes what comes back.

## Arrow keys

A terminal sends an arrow key as three bytes, and the first one is the same as Escape. In the editor, Escape means something by itself. So after an Escape the driver waits a moment for a `[`. If another key comes, it's kept for next time.

That last part matters when you paste. The editor used to lose the character after a pasted Escape, so the `:` of `:wq` went missing and nothing was saved.

## The editor

`edit file` (or `vi file`) is a small vim. You move with the arrows or `h j k l`, `w`, `b`, `0`, `$`, `gg` and `G`, and start typing with `i`, `a`, `o` or `O`. `x` deletes a character, `dd` a line, and `yy` and `p` copy one. `/` searches, with `n` and `N` for the next one. `:w`, `:q`, `:wq` and `:q!` do what you'd expect, and `:12` goes to line 12. `v` is there too, but it only ever takes the line you're on.

If a file can't be saved whole, the editor says so and stays open with your text.

It draws with escape sequences on the serial terminal, so it doesn't run in the Terminal window. The desktop has Notes for that, which uses the editor's buffer without the modes.
