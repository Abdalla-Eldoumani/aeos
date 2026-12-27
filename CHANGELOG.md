# Changelog

## 1.0.0, December 2026

The first release you can download. `kernel.elf` boots in QEMU without building anything.

- Threads take turns on the timer's tick. The shell or the desktop, the network and every user program is a thread. `spin` starts one that never lets go of the CPU, so you can watch it happen in `ps`.
- The kernel answers pings all the time. It used to answer only while it was sending one.
- A user program that does something it shouldn't is stopped, and the shell goes on. Ctrl+C ends one that loops. `/crash` and `/loop` are there to try it.
- The desktop has the colours it was meant to have. The Terminal and Tetris windows fit on the screen, the start menu opens above the windows, and Shut down turns the machine off.
- `exec` in the Terminal window prints in the window.
- `cp`, `mv` and saving a shorter file from the editor work. All three could lose or mix up text before.
- The page allocator no longer hands out a page that is in use.
- The kernel boots without `-semihosting-config` too. `save` needs it, and says so.
- Up and down go through the last commands, in the shell and in the Terminal.
- `help` lists every command, and a pipe holds 16 KB.
- The kernel boots faster, because the progress bar that played after everything was ready is gone.
- `make check` boots the kernel and tries it from the outside.
- `make run-gui` is the new name of `run-ramfb`. `run-virtio`, `run-vnc`, `run-simple`, `run-nopersist`, `run-clean`, `screenshot` and `audit` don't exist any more. Release, debug and test builds have their own folders under `build/`.
- The page tables leave address 0 unmapped, so a null pointer in the kernel is caught.

## May 2026

- The MMU is on, with the kernel at its physical addresses and a second view of RAM in the upper half.
- User programs run at EL0. `exec` loads a static ELF file, and the program calls the kernel with `svc`.
- Cores 1 to 3 start through PSCI.
- A driver for QEMU's network card, with just enough Ethernet, ARP, IPv4 and ICMP for `ping`.
- The clock in the taskbar shows the time of day.
- The crash screen names the function, the file and the line, and the end of the log is saved on the host.
- The shell's history survives a reboot through `save`.
- The desktop is redrawn 30 times a second. Before, it waited for a key or the mouse.
- The pointer follows the host's, because QEMU gives the kernel a tablet.
- `scripts/screenshot.py` takes pictures of the desktop without a display.
- Tetris, with a high score that is saved.
- Pipes in the shell.
- Tests that run inside the kernel, and GitHub Actions to run them.

## Before that

The kernel booted to a shell and a desktop with a terminal, a file browser and a text editor. There was no changelog yet.
