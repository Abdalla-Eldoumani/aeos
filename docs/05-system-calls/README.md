# User programs and system calls

The code is in `src/proc/exec.c`, `src/proc/elf.c`, `src/proc/usermode.c` and `src/syscall/syscall.c`. The programs that come with the kernel are in `tests/user/`.

## Running a program

`exec /hello` reads a static ELF file, maps its segments and starts a thread that drops to EL0, where it can't touch the kernel's memory or its registers. The shell waits for it to end. Ctrl+C ends it early.

Code can't be written and data can't be run. The program gets 16 KB of stack at the top of its window, with nothing mapped under it, so running off the end faults.

There is room for one program. The window is 2 MB with one table behind it, and a second program would need its own. A position-independent program doesn't load either, because it needs relocations and nothing here does them.

## System calls

There are four: `exit`, `write`, `getpid` and `yield`. The number goes in x8, the arguments in x0 to x2, and `svc #0` makes the call. The answer comes back in x0, and -1 means no.

Everything in those registers comes from the program and can be wrong. `write` gets an address and a length, and the kernel checks that every page in between belongs to the program. It used to check only that both ends were inside the window. A program with a hole between two segments could point there, and the kernel took the fault.

The kernel itself doesn't use system calls. The shell and the desktop run in the kernel and call its functions.

## When a program goes wrong

Try `exec /crash` and `exec /loop`.

```
AEOS> exec /crash
about to read address 0
/crash stopped: it can't read address 0x0 (pc 0x80000018)
```

Anything a program does that the CPU refuses ends the program. That used to end in the kernel's own crash screen, with the whole machine halted. A program that loops for ever is a thread like the others, so the timer takes the CPU back and Ctrl+C still works.

The tests in `src/kernel/test_runner.c` have more of these: writing over its own code, jumping to nowhere, using an instruction it isn't allowed, handing `write` an address in the kernel, and lengths that wrap around.
