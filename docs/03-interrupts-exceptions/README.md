# Interrupts and crashes

The code is in `src/interrupts/`, with `src/kernel/panic.c` and `src/kernel/backtrace.c` for the end of the story.

## The tick

The timer interrupts 100 times a second. That tick wakes sleeping threads and takes the CPU from a thread whose turn is over. If the machine QEMU runs on was busy and several ticks are late, the handler counts them all at once, so the clock stays right.

The time of day and the uptime don't come from the ticks. They're read from the clock chip and from the CPU's counter, which run whether or not interrupts are on.

Two things about the interrupt controller aren't obvious from the code.

The timer is in group 0. For an interrupt in group 1, reading the acknowledge register returns 1022 and not the number, and the register that would return it needs security extensions QEMU's controller doesn't have. The interrupt then never gets acknowledged and comes back for ever.

`handle_irq` says "done" to the controller before it calls the handler. The timer's handler can switch to another thread, and it only gets back to finish when the first thread runs again. In the other order no further tick arrived in between, so the second thread kept the CPU.

## The vector table

The table has 16 slots of 128 bytes, and each slot here is a single branch. The handlers used to be written into the slots. One grew past 128 bytes and pushed the ones after it out of place, and the CPU landed in the middle of the wrong handler. For a while the timer only worked because of where that happened to be.

## When the kernel crashes

`handle_exception` masks interrupts and prints the registers and a backtrace with function names and source lines:

```
PC sym: cmd_panic+0x4  shell.c:1370
Backtrace:
  #0  0x4000436c  shell_run+0x8c  (shell.c:422)
  #1  0x40001374  kernel_main+0x1b4  (main.c:63)
```

QEMU doesn't load a kernel's debug information, so the kernel can't look there. `scripts/gen-lines.py` and `scripts/gen-symbols.sh` turn it into two tables, and the kernel is linked a second time with those inside. They come after the code, so no function moves between the two links.

The end of the log goes to `build/crash.log`, and with a display the reason is on the screen too. Type `panic` in the shell to see it.

Every kernel stack has a magic number at its bottom, checked on every tick and at every switch. There is no unmapped page under a stack that would fault, so an overflow is noticed a moment after it happened. It still beats finding out from whatever got overwritten.

## Without semihosting

`save` writes files on your machine through semihosting, which is a `hlt` instruction that QEMU answers. If QEMU wasn't told to, the `hlt` traps. The handler recognises it, returns -1 as if the call had failed, and goes on. That's how one kernel boots both ways.
