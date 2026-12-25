# Files

The code is in `src/fs/`. `vfs.c` finds paths and keeps open files, `ramfs.c` stores them in memory, and `fs_persist.c` saves them.

## In memory

Files live in the kernel's heap and are gone when the machine stops. A file can be 256 KB, a directory holds 64 entries and a name has up to 63 characters. There are no permissions, no owners and no dates.

`vfs.c` wants absolute paths without `.` and `..` in them. The shell knows which directory you're in, so it works those out first.

A file stays readable while it's open, even if somebody removes it in the meantime. The last one to close it frees it.

## Two bugs worth knowing about

Opening a file to replace it didn't empty it. Saving a shorter version over a longer one left the end of the old one there, so a file of four lines with two deleted came back as `three, four, ee, four`.

`cp a b` said it had copied and changed nothing. Both names were worked out into the same buffer, so by the time the file was opened, `a` was `b`. `mv` did the same and then deleted the original.

`cp`, `mv` and the editor have tests now that compare what's in the file afterwards. `mv` doesn't copy any more either. It moves the entry.

## Saving

`save` writes the files to `aeos_fs.img` in the folder you started QEMU from, and the next boot loads them. It goes through semihosting, a way for a program in an emulator to ask for files on the machine outside. A real disk would need a driver.

The image is a header, and then every file and directory one after the other with its contents. Nothing in it is trusted. If a length, a name or an offset doesn't add up, loading stops there and you keep the files before it.
