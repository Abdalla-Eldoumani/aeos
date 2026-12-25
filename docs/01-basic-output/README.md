# Boot and output

The code is in `src/boot/boot.asm`, `src/drivers/uart.c` and `src/kernel/kprintf.c`.

## Getting to C

QEMU puts the kernel at 0x40000000 and starts core 0 in `_start`. It's in EL1 already, with the MMU and the caches off. `boot.asm` sets up a stack, clears the BSS and calls `kernel_main`.

There is code to come down from EL2 and EL3 as well, but `make run` never uses it. A kernel started in EL2 gets as far as starting the other cores and stops, because it calls PSCI with `hvc` and nothing at EL2 answers.

The C code is built with `-mgeneral-regs-only`. The floating point registers are off at EL1, and without that flag gcc uses them for plain integer code too, which traps. It's also why the window animations and the calculator count in whole numbers.

## Printing

`uart_putc` waits until the serial port has room and sends one character. No interrupts are involved, so it works before the interrupt controller is up and after the kernel has crashed.

`kprintf`, `klog` and `snprintf` are all `vformat` in `src/lib/string.c`. They used to be three copies. One had no 64-bit numbers and the other two ignored the width of a number, so the columns of `ps` didn't line up.

When `kprintf_output_hook` is set, output goes there and not to the serial port. The Terminal window sets it while a command runs, and so does a pipe in the shell. What a user program writes goes the same way, so `exec /hello` in the Terminal prints in the window.

The last 4 KB of output stay in memory as well. When the kernel crashes, `panic` writes them to `build/crash.log` on your machine. It takes them without waiting for their lock, since the thread that crashed may be the one holding it.
