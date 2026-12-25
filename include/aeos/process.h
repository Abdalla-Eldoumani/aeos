/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/process.h
 * Description: Threads: creating, listing, ending and killing them
 * ============================================================================ */

#ifndef AEOS_PROCESS_H
#define AEOS_PROCESS_H

#include <aeos/types.h>

struct vfs_fd_table;

/* The network code keeps two frames of 2 KB on its stack, so 4 KB is too few. */
#define PROCESS_STACK_SIZE  16384

#define PROCESS_NAME_MAX    32

typedef enum {
    PROCESS_READY,
    PROCESS_RUNNING,
    PROCESS_BLOCKED,    /* asleep until wake_tick */
    PROCESS_ZOMBIE      /* exited, its memory not freed yet */
} process_state_t;

typedef struct process {
    uint64_t pid;
    process_state_t state;
    char name[PROCESS_NAME_MAX];

    /* The registers a function call has to preserve. The rest are on the
     * thread's stack by the time it is switched out. */
    uint64_t x19, x20, x21, x22;
    uint64_t x23, x24, x25, x26;
    uint64_t x27, x28, x29;
    uint64_t x30;
    uint64_t sp;

    void *stack_base;
    struct vfs_fd_table *fd_table;

    struct process *next;           /* link in whichever scheduler list it is on */
    struct process *reg_next;       /* link in the list of every process */

    uint64_t time_slice;            /* ticks left before the next thread's turn */
    uint64_t wake_tick;
    uint64_t total_time;            /* ticks it was running for */
    uint64_t heap_bytes;            /* what its PCB, stack and file table take */
    uint32_t cpu;
    bool killable;
} process_t;

/* context.asm saves and restores at these offsets. */
_Static_assert(__builtin_offsetof(process_t, x19) == 0x30, "update context.asm");
_Static_assert(__builtin_offsetof(process_t, x29) == 0x80, "update context.asm");
_Static_assert(__builtin_offsetof(process_t, sp) == 0x90, "update context.asm");

typedef void (*process_entry_t)(void);

/**
 * Start a thread at entry_point. It ends when that function returns or calls
 * process_exit. Only a thread created with killable set can be ended from
 * outside.
 *
 * Returns the pid, or 0 if there is no memory for it. There is no pointer to
 * return: by the time the caller looks, the thread may be over and freed.
 */
uint64_t process_create(process_entry_t entry_point, const char *name, bool killable);

/**
 * Build a PCB with its stack without queueing it. The scheduler makes its idle
 * thread this way.
 */
process_t *process_new(process_entry_t entry_point, const char *name);

/**
 * End the calling thread.
 */
void process_exit(void) __attribute__((noreturn));

/**
 * End another thread by pid and free it. Returns 0, or -1 if there is no such
 * process or it is not killable.
 */
int process_kill(uint64_t pid);

/**
 * Whether a process with this pid still exists.
 */
bool process_alive(uint64_t pid);

/**
 * The thread this is called from. NULL until scheduler_init has run.
 */
process_t *process_current(void);

/**
 * Free a PCB that is on no list, with its stack and file table.
 */
void process_free(process_t *proc);

/**
 * Put a PCB on the list that ps shows.
 */
void process_register(process_t *proc);

/**
 * List a core's idle loop in ps. There is no thread behind it: the other cores
 * don't run the scheduler.
 */
process_t *process_register_system(const char *name);

/* One line of ps. */
typedef struct {
    uint64_t pid;
    process_state_t state;
    uint32_t cpu;
    uint64_t total_time;
    uint64_t heap_bytes;
    char name[PROCESS_NAME_MAX];
} process_info_t;

/**
 * Copy up to max processes into out, oldest first, and return how many there
 * are. A copy, because a thread can exit while the caller is still printing.
 */
uint32_t process_list(process_info_t *out, uint32_t max);

#endif /* AEOS_PROCESS_H */
