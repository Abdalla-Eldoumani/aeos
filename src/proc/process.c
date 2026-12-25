/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/proc/process.c
 * Description: Process control blocks: creating, listing, killing, freeing
 * ============================================================================ */

#include <aeos/process.h>
#include <aeos/scheduler.h>
#include <aeos/heap.h>
#include <aeos/kprintf.h>
#include <aeos/spinlock.h>
#include <aeos/stack_guard.h>
#include <aeos/string.h>
#include <aeos/types.h>
#include <aeos/vfs.h>

/* First code of every thread, in context.asm. */
extern void thread_start(void);

static uint64_t next_pid = 1;

/* Every process, oldest first, linked by reg_next. Core 0 is the only one that
 * touches it, so masking interrupts is enough. */
static process_t *registry;

static process_t *pcb_alloc(const char *name)
{
    process_t *proc = kcalloc(1, sizeof(process_t));
    if (proc != NULL) {
        strncpy(proc->name, name, PROCESS_NAME_MAX - 1);
        proc->cpu = smp_cpu_id();
        proc->heap_bytes = sizeof(process_t);
    }
    return proc;
}

process_t *process_new(process_entry_t entry_point, const char *name)
{
    process_t *proc = pcb_alloc(name);
    if (proc == NULL) {
        return NULL;
    }

    proc->stack_base = kmalloc(PROCESS_STACK_SIZE);
    proc->fd_table = vfs_fd_table_create();
    if (proc->stack_base == NULL || proc->fd_table == NULL) {
        process_free(proc);
        return NULL;
    }
    proc->heap_bytes += PROCESS_STACK_SIZE + sizeof(struct vfs_fd_table);
    *(uint64_t *)proc->stack_base = STACK_GUARD_MAGIC;

    /* The first switch to this thread "returns" to thread_start, which calls
     * the function in x19. */
    proc->sp = ((uint64_t)proc->stack_base + PROCESS_STACK_SIZE) & ~0xFULL;
    proc->x29 = 0;      /* where a backtrace of this thread stops */
    proc->x30 = (uint64_t)thread_start;
    proc->x19 = (uint64_t)entry_point;

    return proc;
}

uint64_t process_create(process_entry_t entry_point, const char *name, bool killable)
{
    process_t *proc = process_new(entry_point, name);
    if (proc == NULL) {
        klog_error("no memory for a thread called %s", name);
        return 0;
    }
    proc->killable = killable;

    uint64_t flags = irq_save();
    process_register(proc);
    uint64_t pid = proc->pid;
    scheduler_add_process(proc);
    irq_restore(flags);

    return pid;
}

void process_free(process_t *proc)
{
    vfs_fd_table_destroy(proc->fd_table);
    kfree(proc->stack_base);
    kfree(proc);
}

void process_register(process_t *proc)
{
    uint64_t flags = irq_save();

    process_t **link = &registry;
    while (*link != NULL) {
        link = &(*link)->reg_next;
    }
    *link = proc;
    proc->pid = next_pid++;

    irq_restore(flags);
}

static void unregister(process_t *proc)
{
    uint64_t flags = irq_save();

    for (process_t **link = &registry; *link != NULL; link = &(*link)->reg_next) {
        if (*link == proc) {
            *link = proc->reg_next;
            break;
        }
    }

    irq_restore(flags);
}

process_t *process_register_system(const char *name)
{
    process_t *proc = pcb_alloc(name);
    if (proc != NULL) {
        proc->state = PROCESS_RUNNING;
        process_register(proc);
    }
    return proc;
}

/* Call with interrupts masked, or the PCB can be gone before it's used. */
static process_t *find(uint64_t pid)
{
    process_t *proc = registry;
    while (proc != NULL && proc->pid != pid) {
        proc = proc->reg_next;
    }
    return proc;
}

bool process_alive(uint64_t pid)
{
    uint64_t flags = irq_save();
    bool alive = find(pid) != NULL;
    irq_restore(flags);
    return alive;
}

void process_exit(void)
{
    /* Off the list first, so nobody can kill it while it is on its way out. */
    unregister(process_current());
    scheduler_exit();
}

int process_kill(uint64_t pid)
{
    uint64_t flags = irq_save();
    process_t *proc = find(pid);
    if (proc == NULL || !proc->killable || proc == process_current()) {
        irq_restore(flags);
        return -1;
    }

    /* We are the thread that is running, so this one isn't. It holds no lock
     * either: those are only held with interrupts masked. It can go. */
    scheduler_remove_process(proc);
    unregister(proc);
    irq_restore(flags);

    process_free(proc);
    return 0;
}

uint32_t process_list(process_info_t *out, uint32_t max)
{
    uint32_t count = 0;
    uint64_t flags = irq_save();

    for (process_t *p = registry; p != NULL; p = p->reg_next) {
        if (count < max) {
            process_info_t *info = &out[count];
            info->pid = p->pid;
            info->state = p->state;
            info->cpu = p->cpu;
            info->total_time = p->total_time;
            info->heap_bytes = p->heap_bytes;
            memcpy(info->name, p->name, sizeof(info->name));
        }
        count++;
    }

    irq_restore(flags);
    return count;
}

/* ============================================================================
 * End of process.c
 * ============================================================================ */
