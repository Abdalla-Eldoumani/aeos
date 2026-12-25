# Memory

The code is in `src/mm/`. `pmm.c` hands out pages, `heap.c` is `kmalloc`, and `vmm.c` builds the page tables.

## Pages

`pmm.c` is a buddy allocator. A free block is 4 KB, or twice that, and so on up to 4 MB. To hand out a small block it cuts a big one in half until it fits. When a block comes back and its other half is free too, the two become one again.

That merge was wrong from the first version on. It checked that the other half was free, and then took the first block off the list, which was usually a different one. After freeing pages 0, 2 and 1 of four, two callers could get the same page. The `pmm_never_twice` test does exactly that and then takes every page there is, checking that each one is new.

The pages start above the boot stack. The allocator keeps its list inside the free blocks, so the first thing it does is write to the first page. When that page was the bottom of the stack, it overwrote the value that shows whether the stack has grown too far.

## The heap

`kmalloc` takes the first free block that's big enough out of 4 MB. The framebuffer is in there, and it's 1.2 MB.

Every block has a magic number in its header. If `kfree` gets a pointer without one, it logs that and leaves the heap alone, because the mistake is the caller's. If the heap finds a bad header while walking its own list, it stops the kernel, because everything after that is a guess.

## Page tables

The kernel runs at its physical addresses. All of RAM is one block that can be read, written and executed. A kernel that can't write to its own code needs smaller pages than that, and it doesn't have them yet.

Below RAM only the devices are mapped. The 128 MB under them are empty, so a null pointer faults and the crash screen says where. Before that, the whole first gigabyte was mapped as device memory, and reading through NULL gave you the start of QEMU's device tree.

RAM is also mapped a second time, at 0xFFFFFF8000000000. Nothing runs from there yet.

User programs get 2 MB at 0x80000000. A page of code can't be written and a page of data can't be run. Each page is cleared before a program gets it, and unmapped again before the allocator gets it back. That second part used to be missing, so a program could read the pages of the one before it.
