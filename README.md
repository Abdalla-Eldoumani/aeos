# AEOS

AEOS is a 64-bit ARM kernel I wrote in C and assembly to learn how an operating system works. It boots in QEMU in about a second, runs programs in user mode, starts all four cores, and draws a desktop with windows you can drag around. It comes with Tetris.

![The desktop in QEMU. A program crashes in the Terminal and the shell goes on, the window is dragged out of the way, and a game of Tetris starts.](docs/aeos.gif)

## Check that it works

`make check` builds the kernel, boots it without a display and tries it from the outside. It takes about 20 seconds after the build and prints this:

```
The shell was up 0.8 seconds after QEMU started.
uptime said 15 ticks, and 518 after 5.0 seconds. That's 100.2 a second.
Two threads that never yield took turns for 3 seconds and got 155 and 154 ticks. The shell still answered.
Pinged it 10 times from outside and got 10 answers.
Ran a program that reads address 0. The kernel said "/crash stopped: it can't read address 0x0 (pc 0x80000018)", and the shell went on.
exit turned the machine off.
The desktop has a dark background (17, 22, 31), a green Terminal icon (124, 199, 143) and a yellow folder (224, 175, 104).
```

`make test` boots a second kernel that runs its tests inside itself. GitHub runs both on every push.

You need a cross compiler, QEMU, m4, make and Python 3. On Ubuntu, or Ubuntu in WSL:

```bash
sudo apt install gcc-aarch64-linux-gnu binutils-aarch64-linux-gnu qemu-system-arm m4 make python3
```

For a compiler with another name, set the start of it: `make CROSS_COMPILE=aarch64-elf-` is what Homebrew's would need. I haven't tried it on a Mac.

## Run it

You don't need the compiler to try it. Install QEMU, download [kernel.elf](https://github.com/Abdalla-Eldoumani/aeos/releases/latest/download/kernel.elf) from the latest release, and this opens the desktop:

```bash
qemu-system-aarch64 -M virt -cpu cortex-a57 -m 256M -smp 4 \
  -device virtio-gpu-device -device virtio-keyboard-device -device virtio-tablet-device \
  -netdev user,id=net0 -device virtio-net-device,netdev=net0 \
  -serial stdio -rtc base=localtime -kernel kernel.elf
```

From a clone it's shorter, and it builds the kernel first:

```bash
make run-gui    # the desktop, in a window
make run        # only the shell, in this terminal
```

Ctrl+A and then X stops QEMU in the terminal. On the desktop, Shut down is in the AEOS menu.

Things to try in the shell or in the Terminal window:

- `help` lists the commands.
- `exec /hello` runs a program in user mode. `exec /crash` runs one that reads address 0, and `exec /loop` one that never ends. Ctrl+C ends that one.
- `spin` starts a thread that never gives up the CPU. Start two, and `ps` shows them sharing it.
- `ping` asks the gateway.
- `edit poem` opens a small vim.
- `panic` crashes the kernel, so you can see it name the function and the line.

`make` puts the kernel in `build/release/kernel.elf`. `make run` and `make run-gui` also turn on semihosting, with `-semihosting-config enable=on,target=native`. `save` needs it to keep your files in `aeos_fs.img` for the next boot. It lets the kernel read and write any file you can, so leave it off for a kernel you didn't build yourself.

## How it works

The timer interrupts 100 times a second. That's when the scheduler takes the CPU from a thread whose turn is over and wakes the ones that were asleep. The shell or the desktop is one thread, the network is another, and every user program gets its own.

A user program is an ELF file. It's loaded into its own 2 MB, where its code can't be written and its data can't be run, and it can't touch the kernel's memory. It asks the kernel for things with four system calls. If it does something it shouldn't, the kernel ends it and says where it was.

The memory underneath comes from a buddy allocator for whole pages and a `kmalloc` on top of a 4 MB heap. The whole desktop is drawn again 30 times a second into plain memory, and a virtio driver sends it to QEMU.

[ARCHITECTURE.md](ARCHITECTURE.md) has the boot order and follows a click, a `save` and a ping through the kernel. From there it goes on to a page for each part, about why it's built that way and what went wrong first.

## What it doesn't do

There's no TCP. Only the first core runs threads, and one user program runs at once. The kernel's own memory is writable and executable. The desktop waits while a command runs in the Terminal window.

It only runs in QEMU, and it's for reading and changing. Nothing about it is hardened for real use.

## License

MIT, see [LICENSE](LICENSE).
