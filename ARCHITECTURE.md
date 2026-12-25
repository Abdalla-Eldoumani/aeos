# How AEOS fits together

This is the page to read before the code: what starts when, and three things followed from one end to the other.

Everything except the user programs runs in the kernel, at EL1, at its physical addresses. The kernel sits at 0x40000000, and the 256 MB of RAM end at 0x50000000. There are no messages between the parts. They call each other's functions.

```text
Apps       terminal, files, settings, about, calculator, sysmon, notes, tetris
Desktop    wm  window  desktop  notify  event        Shell   shell  editor
Core       threads (src/proc)  memory (src/mm)  files (src/fs)  network (src/net)
Drivers    framebuffer  virtio_gpu  virtio_input  virtio_net  uart  pl031  semihosting
Hardware   GICv2, the ARM timer, PL011, PL031 and virtio, all from QEMU
```

Calls go down in that picture. The one thing that comes up is input. The drivers put it in the queue in `event.c`, and the window manager takes it out when it's ready. No driver knows there is a window manager.

## Boot order

`kernel_main` in `src/kernel/main.c` starts everything, one after the other. Most of the order is there for a reason.

1. `uart_init`, so there's something to print to.
2. `mm_init` sets up the page allocator and the heap. The pages start above the boot stack, because the allocator writes into free ones.
3. `vmm_init` turns on the MMU and the caches. It comes before every driver, so they only ever see the final map.
4. `interrupts_init` installs the vector table.
5. `semihost_init` finds out whether QEMU answers semihosting calls. If it doesn't, the call traps, and that needs the vector table.
6. `gic_init`, `timer_init` and `interrupts_enable`. From here on there's a tick.
7. `scheduler_init` makes the code that is running into the first thread, `main`. Open files belong to a thread, so nothing can open one before this.
8. The filesystem. If you saved one, it comes back now.
9. The framebuffer and the display. With a display the boot screen goes up here.
10. `smp_init` starts cores 1 to 3 one by one and waits for each, but not for ever. A core that doesn't start is logged and left out.
11. `virtio_net_init`, and if there's a network card, the thread that listens to it.
12. The programs that come with the kernel are written into the filesystem as `/hello`, `/crash` and `/loop`, and the shell's history is loaded.
13. With a display, `gui_run`. Without one, or if you pressed T on the boot screen, `shell_run`. Neither comes back.

## From a click to the screen

1. The main loop, `wm_run`, wakes up every 10 ms. It calls `virtio_input_poll`, which takes what the tablet sent off its queue and puts it in the event queue.
2. `wm_run` takes the events out one by one. A press of the button goes to `mouse_down`.
3. The taskbar and the start menu get to look first, since they're drawn on top. If the click wasn't theirs, `mouse_down` looks for the top window under the pointer. If there is none, the click was on the desktop.
4. The window comes to the front. If the click was in the area the app draws, the app's `on_mouse` gets it, with coordinates counted from the corner of that area. The app changes its own data and returns.
5. The frame after that shows it. Every frame draws everything, so nobody has to say what changed.

## From `save` to a file on your machine

1. The shell finds `save` in its table and calls `cmd_save`, which calls `fs_save_to_disk`.
2. `fs_save` walks the tree from the root and writes it into a buffer: a header, then an entry for each file and directory, each followed by what's in it.
3. `semihost_open`, `semihost_write` and `semihost_close` put the buffer in `aeos_fs.img`. Each is one `hlt` instruction. QEMU does the work and goes on behind it. The kernel stands still meanwhile, so it only does this when you ask for it, at boot, and when it has crashed.
4. On the next boot `fs_load_from_disk` reads the file back and `fs_load` builds the tree from it. It checks every number on the way.

## From a ping to the answer

When somebody pings the kernel:

1. The network card writes the frame into a buffer the driver gave it. Nothing else happens yet.
2. Within 10 ms the `net` thread wakes up, and `net_rx_poll` finds the frame and gives the buffer back.
3. `net_rx_dispatch` looks at it from the outside in: Ethernet, IPv4, ICMP. At every step it checks the lengths before it reads on. What doesn't add up is dropped.
4. An echo request goes back out through `net_tx` with the addresses swapped and new checksums.

When you type `ping`, `net_ping` asks for the gateway's address with ARP, sends its own request and sleeps until the `net` thread says the answer came, or two seconds are over.

## Rules that are easy to break

- No floating point and no vectors, anywhere in the kernel. The build refuses it.
- Only core 0 runs threads. The run queue, the two allocators and the network queues have locks, so another core could join in. The filesystem has none, because only `main` opens files.
- If you change `process_t`, `context.asm` has to agree. The build checks three of its offsets.

## Where to read next

Each part has a page about why it is the way it is and what went wrong on the way:
[boot and output](docs/01-basic-output/README.md),
[memory](docs/02-memory-management/README.md),
[interrupts and crashes](docs/03-interrupts-exceptions/README.md),
[threads](docs/04-process-management/README.md),
[user programs](docs/05-system-calls/README.md),
[files](docs/06-virtual-filesystem/README.md),
[the shell and the editor](docs/07-interactive-shell/README.md),
[the desktop](docs/08-graphics-gui/README.md),
[drivers](docs/09-virtio-drivers/README.md) and
[apps](docs/10-gui-applications/README.md).
