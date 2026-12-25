# Contributing

Bug reports and patches are welcome. AEOS stays small enough to read, so if you want to add something big, open an issue first.

[ARCHITECTURE.md](ARCHITECTURE.md) is the page to read before the code. The README has the list of packages you need.

## Before you send a patch

```bash
make            # builds build/release/kernel.elf
make test       # boots a kernel that runs the tests inside itself
make check      # boots the normal one and tries it from the outside
make run-gui    # the desktop, to look at it yourself
```

CI runs the first three, and looks for `TODO`, `FIXME`, `XXX` and `HACK` in the source.

A bug fix should come with a test in `src/kernel/test_runner.c` that fails without it. If the bug only shows from the outside, like a wrong colour, put it in `scripts/check.py`.

## Verifying the GUI without a display

`make test` can't tell you that the pixels are right. A redraw that never fires, a window that paints blank or a click that lands on the wrong row all pass. `scripts/screenshot.py` can. It drives QEMU over QMP: it captures the picture with `screendump`, which works under `-display none`, and injects clicks with `input-send-event`.

```bash
make
# Two captures 2.6 s apart with no input: the taskbar clock must differ between
# them (proves the 30 FPS redraw advances live content without an event).
python3 scripts/screenshot.py --name clock --shots 2 --interval 2.6 --out /tmp

# Open an app (double-click its icon centre) and confirm the window shows content.
python3 scripts/screenshot.py --name term --double 44,44 --out /tmp   # Terminal

# Open Files (icon 1) and confirm a clicked entry highlights with no drag.
python3 scripts/screenshot.py --name files --double 124,44 --click 250,142 --before --out /tmp
```

Open the PNGs and look at them. Do this for anything that changes how the desktop looks or takes input.

## Style

- C without a standard library and without floating point. The compiler flags see to the second.
- Anything only one file uses is `static`.
- `kmalloc` and `kfree` for memory. Whole pages are for `src/mm/` and the program loader.
- `klog_info`, `klog_warn` and `klog_error` for the log, `kprintf` for what a command prints.
- A comment says why. If the code already says it, leave the comment out.

## Commits

One file in each commit, with a short lowercase message that says what the change does.

If you change what a page in `docs/` describes, change the page too.
