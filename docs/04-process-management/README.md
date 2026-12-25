# Threads

The code is in `src/proc/`. `process.c` makes and ends threads, `scheduler.c` decides who runs, and `context.asm` does the switch.

## What runs

`ps` in the shell shows them.

```
  PID CPU  STATE       TICKS   HEAP_B  NAME
    1   0  RUNNING         8        0  main
    2   0  READY          18    16736  idle/cpu0
    3   1  RUNNING         0      224  idle/cpu1
    4   2  RUNNING         0      224  idle/cpu2
    5   3  RUNNING         0      224  idle/cpu3
    6   0  SLEEPING        0    16736  net
```

`main` is the code that booted the kernel. It turned into the first thread, and it runs the shell or the desktop. `net` looks for received packets a hundred times a second. `idle/cpu0` runs when nobody else wants to, and it puts the CPU to sleep. A user program is a thread too while it runs. `spin` starts one that never gives up the CPU, which is the easiest way to see the scheduler take it away.

## Whose turn it is

Threads take turns of 10 ticks, a tenth of a second. A thread that was asleep goes to the front of the line when it wakes up, because it has had less of the CPU than the ones that never let go. That's what keeps the shell quick while two threads spin.

Only core 0 runs threads. The other three are started through PSCI, turn on their MMU, report in and sleep. They used to wait with `wfe`, which QEMU doesn't put to sleep, so an idle kernel kept all four of its threads busy on your machine. With `wfi` it hardly uses any.

## The switch

`context_switch` saves the registers that a C function has to preserve. The compiler has already put the rest on the stack, because to it this is just a function call. A new thread starts in `thread_start`, which turns interrupts on, since the switch to it may have happened inside the timer's handler.

The offsets of the saved registers are written out in the assembly. When the thread's name changed from a pointer into an array of 32 characters, every register moved by 24 bytes in the struct, and the assembly didn't. Nothing noticed, because nothing switched threads at the time. The next two threads that yielded to each other hung the kernel. Three `_Static_assert`s in `process.h` now stop the build when the struct and the assembly disagree.

## The end of a thread

A thread can't free the stack it's standing on. It puts itself on a list, and whoever runs next frees it.

`kill` ends user programs and `spin` threads. It refuses the ones that belong to the kernel.
