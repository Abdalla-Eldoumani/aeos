/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/proc/exec.c
 * Description: Loads a static ELF64 file and runs it as a thread in user mode
 * ============================================================================ */

#include <aeos/exec.h>
#include <aeos/elf.h>
#include <aeos/event.h>
#include <aeos/heap.h>
#include <aeos/kprintf.h>
#include <aeos/mm.h>
#include <aeos/pmm.h>
#include <aeos/process.h>
#include <aeos/scheduler.h>
#include <aeos/spinlock.h>
#include <aeos/string.h>
#include <aeos/types.h>
#include <aeos/uart.h>
#include <aeos/usermode.h>
#include <aeos/vfs.h>
#include <aeos/virtio_input.h>
#include <aeos/vmm.h>

/* A program that fits the 2 MB window, with room for its symbols. */
#define EXEC_MAX_FILE   (4u * 1024u * 1024u)

/* The stack is at the very top of the window. What's under it is not mapped
 * unless the program is huge, so running off its end faults. */
#define USER_STACK_PAGES 4
#define USER_STACK_BASE  (USER_WINDOW_TOP - USER_STACK_PAGES * PAGE_SIZE)

/* The physical page behind each page of the user window, 0 for none. */
#define USER_PAGES ((USER_WINDOW_TOP - USER_WINDOW_BASE) / PAGE_SIZE)
static uint64_t pages[USER_PAGES];

static bool busy;
static uint64_t entry_point;
static int exit_status;

/* Give the program one page. Returns where the kernel can write to it, or 0. */
static uint64_t add_page(uint64_t uva, user_prot_t prot)
{
    uint64_t pa = pmm_alloc_page();
    if (pa != 0) {
        memset((void *)pa, 0, PAGE_SIZE);   /* it may hold another program's data */
        pages[(uva - USER_WINDOW_BASE) / PAGE_SIZE] = pa;
        vmm_map_user_page(uva, pa, prot);
    }
    return pa;
}

static void remove_all_pages(void)
{
    for (uint64_t i = 0; i < USER_PAGES; i++) {
        if (pages[i] != 0) {
            vmm_unmap_user_page(USER_WINDOW_BASE + i * PAGE_SIZE);
            pmm_free_page(pages[i]);
            pages[i] = 0;
        }
    }
}

/* Map one segment and copy it in. lowest is the end of the one before it.
 * Returns NULL, or what is wrong with it. The numbers come from the file, so
 * none is used before it is checked, and the checks are written so that they
 * can't wrap around. */
static const char *load_segment(const unsigned char *file, uint64_t size,
                                const Elf64_Phdr *ph, uint64_t lowest)
{
    if (ph->p_offset > size || ph->p_filesz > size - ph->p_offset) {
        return "a segment runs past the end of the file";
    }
    if (ph->p_memsz < ph->p_filesz) {
        return "a segment is bigger in the file than in memory";
    }
    if (ph->p_vaddr < lowest || ph->p_vaddr > USER_STACK_BASE ||
        ph->p_memsz > USER_STACK_BASE - ph->p_vaddr) {
        return "a segment is outside the user window or overlaps another";
    }
    if (!IS_PAGE_ALIGNED(ph->p_vaddr)) {
        return "a segment doesn't start on a page boundary";
    }

    user_prot_t prot = (ph->p_flags & PF_X) ? USER_TEXT : USER_DATA;
    for (uint64_t done = 0; done < ph->p_memsz; done += PAGE_SIZE) {
        uint64_t pa = add_page(ph->p_vaddr + done, prot);
        if (pa == 0) {
            return "out of memory";
        }
        if (done < ph->p_filesz) {
            uint64_t left = ph->p_filesz - done;
            memcpy((void *)pa, file + ph->p_offset + done,
                   left < PAGE_SIZE ? left : PAGE_SIZE);
        }
    }
    return NULL;
}

static const char *load_image(const unsigned char *file, uint64_t size)
{
    if (elf_validate(file, size) != 0) {
        return "not a static AArch64 executable";
    }

    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)file;
    const Elf64_Phdr *ph = (const Elf64_Phdr *)(file + eh->e_phoff);
    uint64_t lowest = USER_WINDOW_BASE;

    for (unsigned i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type != PT_LOAD) {
            continue;
        }
        const char *why = load_segment(file, size, &ph[i], lowest);
        if (why != NULL) {
            return why;
        }
        lowest = PAGE_ALIGN_UP(ph[i].p_vaddr + ph[i].p_memsz);
    }

    for (uint64_t uva = USER_STACK_BASE; uva < USER_WINDOW_TOP; uva += PAGE_SIZE) {
        if (add_page(uva, USER_DATA) == 0) {
            return "out of memory";
        }
    }

    entry_point = eh->e_entry;
    return NULL;
}

/* Read the file and map it. Returns NULL, or why it can't be run. */
static const char *load(const char *path)
{
    int fd = vfs_open(path, O_RDONLY, 0);
    if (fd < 0) {
        return "no such file";
    }

    const char *why;
    unsigned char *file = NULL;
    vfs_inode_t *inode = vfs_fd_to_file(fd)->inode;
    uint64_t size = inode->size;

    if (inode->type != VFS_FILE_REGULAR) {
        why = "not a file";
    } else if (size == 0) {
        why = "the file is empty";
    } else if (size > EXEC_MAX_FILE) {
        why = "the file is too big";
    } else if ((file = kmalloc(size)) == NULL) {
        why = "out of memory";
    } else if (vfs_read(fd, file, size) != (ssize_t)size) {
        why = "can't read the file";
    } else {
        why = load_image(file, size);
    }

    kfree(file);
    vfs_close(fd);
    return why;
}

static void user_thread(void)
{
    usermode_enter(entry_point, USER_WINDOW_TOP);
}

void exec_exit(int status)
{
    exit_status = status;
    process_exit();
}

static bool ctrl_c_typed(void)
{
    virtio_input_poll();
    return uart_take_ctrl_c() || event_take_ctrl_c();
}

static int run(const char *path)
{
    exit_status = EXEC_KILLED;      /* and that's what it stays if it is */

    uint64_t pid = process_create(user_thread, path, true);
    if (pid == 0) {
        return EXEC_NOT_LOADED;
    }

    yield();                        /* most programs are done after this */
    while (process_alive(pid)) {
        if (ctrl_c_typed() && process_kill(pid) == 0) {
            kprintf("^C\n");
        }
        sleep_ms(10);
    }
    return exit_status;
}

int elf_exec_file(const char *path)
{
    uint64_t flags = irq_save();
    bool was_busy = busy;
    busy = true;
    irq_restore(flags);

    if (was_busy) {
        kprintf("exec: another program is still running\n");
        return EXEC_NOT_LOADED;
    }

    int result = EXEC_NOT_LOADED;
    const char *why = load(path);
    if (why != NULL) {
        kprintf("exec: %s: %s\n", path, why);
    } else {
        result = run(path);
    }

    remove_all_pages();
    busy = false;
    return result;
}

/* ============================================================================
 * End of exec.c
 * ============================================================================ */
