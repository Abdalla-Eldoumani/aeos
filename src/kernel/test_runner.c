/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/test_runner.c
 * Description: The scenarios `make test` runs, in the kernel, where the shell
 *              would start
 *
 * Each one returns NULL if it passed, or what went wrong. One that hangs is
 * caught by the time limit in the Makefile.
 * ============================================================================ */

#include <aeos/editor.h>
#include <aeos/elf.h>
#include <aeos/exec.h>
#include <aeos/framebuffer.h>
#include <aeos/fs_persist.h>
#include <aeos/heap.h>
#include <aeos/kprintf.h>
#include <aeos/lines.h>
#include <aeos/net.h>
#include <aeos/pl031.h>
#include <aeos/pmm.h>
#include <aeos/process.h>
#include <aeos/ramfs.h>
#include <aeos/scheduler.h>
#include <aeos/semihosting.h>
#include <aeos/shell.h>
#include <aeos/smp.h>
#include <aeos/spinlock.h>
#include <aeos/stack_guard.h>
#include <aeos/string.h>
#include <aeos/symbols.h>
#include <aeos/timer.h>
#include <aeos/types.h>
#include <aeos/vfs.h>
#include <aeos/vmm.h>

/* ============================================================================
 * Memory
 * ============================================================================ */

static const char *pmm_alloc_free(void)
{
    pmm_stats_t before, after;

    pmm_get_stats(&before);
    uint64_t page = pmm_alloc_page();
    if (page == 0) {
        return "no page";
    }
    if ((page & 0xFFF) != 0) {
        return "the page isn't aligned";
    }
    pmm_free_page(page);
    pmm_get_stats(&after);
    return after.free_pages == before.free_pages ? NULL : "the free count changed";
}

static const char *pmm_multi_page(void)
{
    uint64_t block = pmm_alloc_pages(2);
    if (block == 0) {
        return "no block of four pages";
    }
    pmm_free_pages(block, 2);
    return NULL;
}

/* Freeing pages 0, 2 and 1 of four makes the allocator merge blocks that are not
 * at the head of their list. */
static const char *pmm_never_twice(void)
{
    static uint8_t seen[65536 / 8];
    pmm_stats_t before, after;
    uint64_t taken = 0;     /* a list of the pages, linked through themselves */
    uint64_t count = 0;
    const char *why = NULL;

    pmm_get_stats(&before);
    memset(seen, 0, sizeof(seen));

    uint64_t four = pmm_alloc_pages(2);
    pmm_free_page(four);
    pmm_free_page(four + 2 * 4096);
    pmm_free_page(four + 1 * 4096);

    /* Take every page there is. */
    while (count < before.free_pages - 1) {
        uint64_t page = pmm_alloc_page();
        if (page == 0) {
            why = "it ran out early";
            break;
        }
        uint64_t n = (page - PHYS_RAM_START) / 4096;
        if (seen[n / 8] & (1 << (n % 8))) {
            why = "it gave out the same page twice";
            break;
        }
        seen[n / 8] |= (uint8_t)(1 << (n % 8));
        *(uint64_t *)page = taken;
        taken = page;
        count++;
    }

    while (taken != 0) {
        uint64_t next = *(uint64_t *)taken;
        pmm_free_page(taken);
        taken = next;
    }
    pmm_free_page(four + 3 * 4096);

    pmm_get_stats(&after);
    if (why == NULL && after.free_pages != before.free_pages) {
        why = "the free count changed";
    }
    return why;
}

static const char *heap_alloc_write_free(void)
{
    uint8_t *buf = kmalloc(128);
    if (buf == NULL) {
        return "kmalloc returned NULL";
    }
    memset(buf, 0xAB, 128);
    bool kept = buf[0] == 0xAB && buf[127] == 0xAB;
    kfree(buf);
    kfree(NULL);
    return kept ? NULL : "it didn't keep what was written";
}

static const char *heap_balanced(void)
{
    heap_stats_t before, after;

    heap_get_stats(&before);
    void *a = kmalloc(64);
    void *b = kmalloc(256);
    void *c = kmalloc(1024);
    kfree(a);
    kfree(c);
    kfree(b);
    heap_get_stats(&after);
    return after.used_size == before.used_size ? NULL : "memory is missing after the frees";
}

static const char *heap_refuses_huge_sizes(void)
{
    /* Both sizes wrap around to something small if nobody checks. */
    if (kcalloc(((size_t)-1) / 2 + 2, 2) != NULL) {
        return "kcalloc";
    }
    if (kmalloc((size_t)-8) != NULL) {
        return "kmalloc";
    }
    return NULL;
}

/* b's old header ends up in the middle of c, which reuses the merged a and b. */
static const char *heap_refuses_stale_free(void)
{
    heap_stats_t before, after;

    heap_get_stats(&before);
    char *a = kmalloc(64);
    char *b = kmalloc(64);
    kfree(a);
    kfree(b);
    char *c = kmalloc(128);
    kfree(b);
    kfree(c);
    heap_get_stats(&after);
    return after.used_size == before.used_size ? NULL : "the second free did something";
}

static const char *mmu_enabled(void)
{
    uint64_t sctlr;
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    return (sctlr & 1) ? NULL : "SCTLR_EL1.M is 0";
}

static const char *mmu_high_half(void)
{
    extern char _kernel_start[];
    uint64_t pa = (uint64_t)_kernel_start;
    return *(volatile uint32_t *)pa == vmm_ttbr1_alias_read(pa) ? NULL : "it reads differently";
}

/* Whether the kernel can read this address, asked without reading it. */
static bool kernel_can_read(uint64_t va)
{
    uint64_t par;
    __asm__ volatile("at s1e1r, %1\n isb\n mrs %0, par_el1" : "=r"(par) : "r"(va));
    return (par & 1) == 0;
}

static const char *mmu_null_unmapped(void)
{
    if (kernel_can_read(0) || kernel_can_read(0x07FFFFFF)) {
        return "a null pointer can be read";
    }
    return kernel_can_read(0x09000000) ? NULL : "the UART isn't mapped";
}

/* ============================================================================
 * Threads
 * ============================================================================ */

static const char *timer_hundred_a_second(void)
{
    uint64_t ms = timer_get_uptime_ms();
    uint64_t ticks = timer_get_ticks();
    sleep_ms(1000);
    ms = timer_get_uptime_ms() - ms;
    ticks = timer_get_ticks() - ticks;

    return (ticks * 10 > ms - 50 && ticks * 10 < ms + 50) ? NULL : "the ticks don't follow the clock";
}

static char turns[9];
static volatile uint32_t turn_count;

static void take_turns(char who)
{
    for (int i = 0; i < 4; i++) {
        turns[turn_count++] = who;
        yield();
    }
}

static void turn_a(void) { take_turns('a'); }
static void turn_b(void) { take_turns('b'); }

static const char *threads_yield_in_turn(void)
{
    turn_count = 0;
    process_create(turn_a, "turn_a", false);
    process_create(turn_b, "turn_b", false);
    while (turn_count < 8) {
        sleep_ms(10);
    }
    return strcmp(turns, "abababab") == 0 ? NULL : "they didn't alternate";
}

static uint64_t ticks_of(uint64_t pid)
{
    static process_info_t list[32];
    uint32_t count = process_list(list, 32);
    for (uint32_t i = 0; i < count && i < 32; i++) {
        if (list[i].pid == pid) {
            return list[i].total_time;
        }
    }
    return 0;
}

static volatile uint64_t spins[2];
static void spin_0(void) { while (1) { spins[0]++; } }
static void spin_1(void) { while (1) { spins[1]++; } }

/* Neither thread ever gives the CPU up, and this one still gets it back. */
static const char *threads_share_without_yielding(void)
{
    spins[0] = spins[1] = 0;
    uint64_t pid0 = process_create(spin_0, "spin_0", true);
    uint64_t pid1 = process_create(spin_1, "spin_1", true);

    sleep_ms(400);
    uint64_t first0 = spins[0], first1 = spins[1];
    sleep_ms(600);
    uint64_t more0 = spins[0] - first0, more1 = spins[1] - first1;
    uint64_t ticks0 = ticks_of(pid0), ticks1 = ticks_of(pid1);

    process_kill(pid0);
    process_kill(pid1);

    if (first0 == 0 || first1 == 0 || more0 == 0 || more1 == 0) {
        return "one of them stood still";
    }
    if (more0 > 3 * more1 || more1 > 3 * more0) {
        return "one of them got far more of the CPU";
    }
    if (ticks0 < 20 || ticks1 < 20 || ticks0 + ticks1 > 110) {
        return "ps doesn't add up to a second";
    }
    return NULL;
}

static void return_at_once(void)
{
}

static const char *threads_are_freed(void)
{
    heap_stats_t before, after;

    heap_get_stats(&before);
    for (int i = 0; i < 50; i++) {
        if (process_create(return_at_once, "short", false) == 0) {
            return "no memory for a thread";
        }
        yield();
    }
    sleep_ms(20);
    heap_get_stats(&after);
    return after.used_size == before.used_size ? NULL : "memory is missing";
}

static const char *threads_kill(void)
{
    heap_stats_t before, after;
    char name[16] = "victim";

    heap_get_stats(&before);
    uint64_t pid = process_create(spin_0, name, true);
    memset(name, 'x', sizeof(name) - 1);    /* the PCB has its own copy */

    static process_info_t list[32];
    uint32_t count = process_list(list, 32);
    if (strcmp(list[count - 1].name, "victim") != 0) {
        return "it isn't in the list under its name";
    }
    if (process_kill(pid) != 0 || process_alive(pid)) {
        return "it is still there";
    }
    heap_get_stats(&after);
    if (after.used_size != before.used_size) {
        return "its memory wasn't freed";
    }
    if (process_kill(pid) == 0) {
        return "it died twice";
    }
    if (process_kill(1) == 0) {
        return "the kernel's own thread could be killed";
    }
    return NULL;
}

static const char *stack_guard_notices(void)
{
    uint64_t *bottom = process_current()->stack_base;
    uint64_t saved = *bottom;

    *bottom = 0;
    bool noticed = !stack_guard_intact(bottom);
    *bottom = saved;
    if (!noticed) {
        return "an overwritten guard looks fine";
    }
    return stack_guard_intact(bottom) ? NULL : "an intact guard looks broken";
}

static const char *spinlock_one_core(void)
{
    spinlock_t lock = SPINLOCK_INIT;

    if (!spin_trylock(&lock)) {
        return "a free lock couldn't be taken";
    }
    if (spin_trylock(&lock)) {
        return "a held lock was taken again";
    }
    spin_unlock(&lock);
    spin_lock(&lock);
    spin_unlock(&lock);
    return spin_trylock(&lock) ? NULL : "it isn't free after the unlock";
}

#define STRESS_ROUNDS 10000
static process_t stress_pcb[SMP_MAX_CPUS];
static spinlock_t stress_lock = SPINLOCK_INIT;
static uint64_t stress_count;

static void stress(uint32_t cpu)
{
    for (int i = 0; i < STRESS_ROUNDS; i++) {
        scheduler_add_process(&stress_pcb[cpu]);
        scheduler_remove_process(&stress_pcb[cpu]);
        spin_lock(&stress_lock);
        stress_count++;
        spin_unlock(&stress_lock);
    }
}

/* Cores 1 to 3 queue and unqueue at the same time. The PCBs have no stack, so
 * this core must not try to run one: no ticks until they are gone. */
static const char *smp_runqueue_lock(void)
{
    scheduler_stats_t before, after;

    stress_count = 0;
    uint64_t flags = irq_save();
    scheduler_get_stats(&before);
    uint32_t cores = smp_test_run(stress);
    scheduler_get_stats(&after);
    irq_restore(flags);

    if (cores != SMP_MAX_CPUS - 1) {
        return "not every core took part";
    }
    if (stress_count != (uint64_t)cores * STRESS_ROUNDS) {
        return "increments got lost under the lock";
    }
    return after.ready == before.ready ? NULL : "the queue isn't as it was";
}

/* ============================================================================
 * User programs
 * ============================================================================ */

/* A program written as a few lines of assembly. */
#define PROGRAM(name, code) \
    __asm__(".pushsection .rodata\n.balign 4\n.global " #name ", " #name "_end\n" \
            #name ":\n" code "\n" #name "_end:\n.popsection"); \
    extern const unsigned char name[], name##_end[]

#define EXIT_X0     "mov x8, #0\n svc #0\n"
#define WRITE       "mov x8, #1\n svc #0\n"

/* Run it with this many zeroed pages at 0x80001000. */
#define RUN(name, pages) run_program(name, (uint64_t)(name##_end - name), pages)

static int run_program(const unsigned char *code, uint64_t len, uint64_t pages)
{
    static struct {
        Elf64_Ehdr eh;
        Elf64_Phdr ph[2];
        unsigned char code[256];
    } image;

    memset(&image, 0, sizeof(image));
    image.eh.e_ident[EI_MAG0] = ELFMAG0;
    image.eh.e_ident[EI_MAG1] = ELFMAG1;
    image.eh.e_ident[EI_MAG2] = ELFMAG2;
    image.eh.e_ident[EI_MAG3] = ELFMAG3;
    image.eh.e_ident[EI_CLASS] = ELFCLASS64;
    image.eh.e_ident[EI_DATA] = ELFDATA2LSB;
    image.eh.e_ident[EI_VERSION] = EV_CURRENT;
    image.eh.e_type = ET_EXEC;
    image.eh.e_machine = EM_AARCH64;
    image.eh.e_entry = USER_WINDOW_BASE;
    image.eh.e_phoff = sizeof(Elf64_Ehdr);
    image.eh.e_phentsize = sizeof(Elf64_Phdr);
    image.eh.e_phnum = 2;
    image.ph[0] = (Elf64_Phdr){
        .p_type = PT_LOAD, .p_flags = PF_R | PF_X, .p_vaddr = USER_WINDOW_BASE,
        .p_offset = __builtin_offsetof(__typeof__(image), code),
        .p_filesz = len, .p_memsz = len,
    };
    image.ph[1] = (Elf64_Phdr){
        .p_type = PT_LOAD, .p_flags = PF_R | PF_W, .p_vaddr = USER_WINDOW_BASE + 4096,
        .p_memsz = pages * 4096,
    };
    memcpy(image.code, code, len);

    int fd = vfs_open("/program", O_CREAT | O_WRONLY | O_TRUNC, 0755);
    vfs_write(fd, &image, sizeof(image));
    vfs_close(fd);
    return elf_exec_file("/program");
}

/* What a command prints. */
static char output[1024];
static uint32_t output_len;

static void to_output(char c)
{
    if (output_len < sizeof(output) - 1) {
        output[output_len++] = c;
    }
}

static const char *output_of(const char *command)
{
    char line[SHELL_MAX_LINE];

    strncpy(line, command, sizeof(line) - 1);
    line[sizeof(line) - 1] = '\0';
    output_len = 0;
    kprintf_output_hook = to_output;
    shell_run_line(line);
    kprintf_output_hook = NULL;
    output[output_len] = '\0';
    return output;
}

static const char *user_hello(void)
{
    return strcmp(output_of("exec /hello"), "hello, EL0!\n") == 0 ? NULL : output;
}

PROGRAM(exits_with_7, "mov x0, #7\n" EXIT_X0);
PROGRAM(getpid_twice, "mov x8, #3\n svc #0\n mov x19, x0\n mov x8, #4\n svc #0\n"
                      "mov x8, #3\n svc #0\n sub x0, x0, x19\n" EXIT_X0);

static const char *user_exit_status(void)
{
    if (RUN(exits_with_7, 0) != 7) {
        return "exit(7) didn't arrive";
    }
    return RUN(getpid_twice, 0) == 0 ? NULL : "its pid changed over a yield";
}

PROGRAM(reads_null,     "mov x0, xzr\n ldr x1, [x0]\n" EXIT_X0);
PROGRAM(reads_kernel,   "mov x0, #0x40000000\n ldr x1, [x0]\n" EXIT_X0);
PROGRAM(jumps_away,     "mov x0, #0x20000000\n br x0\n");
PROGRAM(writes_code,    "mov x0, #0x80000000\n str xzr, [x0]\n" EXIT_X0);
PROGRAM(masks_interrupts, "msr daifset, #2\n" EXIT_X0);

/* Every one of these used to halt the machine. */
static const char *user_faults(void)
{
    static const struct { const unsigned char *start, *end; const char *what; } bad[] = {
        { reads_null, reads_null_end, "reading address 0" },
        { reads_kernel, reads_kernel_end, "reading the kernel's memory" },
        { jumps_away, jumps_away_end, "jumping out of its memory" },
        { writes_code, writes_code_end, "writing over its code" },
        { masks_interrupts, masks_interrupts_end, "masking interrupts" },
    };
    heap_stats_t heap_before, heap_after;
    pmm_stats_t pmm_before, pmm_after;

    heap_get_stats(&heap_before);
    pmm_get_stats(&pmm_before);
    for (int round = 0; round < 2; round++) {
        for (uint32_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
            if (run_program(bad[i].start, (uint64_t)(bad[i].end - bad[i].start), 0) != EXEC_FAULTED) {
                return bad[i].what;
            }
        }
    }
    heap_get_stats(&heap_after);
    pmm_get_stats(&pmm_after);
    if (heap_after.used_size != heap_before.used_size ||
        pmm_after.free_pages != pmm_before.free_pages) {
        return "a program that faulted left memory behind";
    }
    return NULL;
}

PROGRAM(loops, "1: b 1b\n");

static void kill_the_program(void)
{
    static process_info_t list[32];

    sleep_ms(50);
    uint32_t count = process_list(list, 32);
    for (uint32_t i = 0; i < count && i < 32; i++) {
        if (strcmp(list[i].name, "/program") == 0) {
            process_kill(list[i].pid);
        }
    }
}

static const char *user_loop_can_be_killed(void)
{
    for (int round = 0; round < 2; round++) {
        process_create(kill_the_program, "killer", false);
        if (RUN(loops, 0) != EXEC_KILLED) {
            return "it ended some other way";
        }
    }
    return NULL;
}

PROGRAM(writes_a_hole,  "mov x0, #1\n mov x1, #0x80000000\n add x1, x1, #0x20000\n"
                        "mov x2, #16\n" WRITE EXIT_X0);
PROGRAM(writes_kernel,  "mov x0, #1\n mov x1, #0x40000000\n mov x2, #16\n" WRITE EXIT_X0);
PROGRAM(writes_wrapped, "mov x0, #1\n mov x1, #0x80000000\n mov x2, #-16\n" WRITE EXIT_X0);
PROGRAM(writes_past_end, "mov x0, #1\n mov x1, #0x80000000\n mov x2, #0x1001\n" WRITE EXIT_X0);
PROGRAM(no_such_call,   "mov x8, #9999\n svc #0\n" EXIT_X0);

/* The kernel refuses each with -1, and exit keeps the low byte of that. */
static const char *user_bad_pointers(void)
{
    if (RUN(writes_a_hole, 0) != 255) {
        return "a buffer that isn't mapped";
    }
    if (RUN(writes_kernel, 0) != 255) {
        return "a buffer in the kernel";
    }
    if (RUN(writes_wrapped, 0) != 255) {
        return "a length that wraps around";
    }
    if (RUN(writes_past_end, 0) != 255) {
        return "a buffer that ends in a page that isn't mapped";
    }
    return RUN(no_such_call, 0) == 255 ? NULL : "a system call that doesn't exist";
}

/* Not in the first 8 bytes of the page. The page allocator uses those. */
PROGRAM(leaves_a_secret, "mov x0, #0x80000000\n mov x1, #0x5e\n str x1, [x0, #0x1008]\n"
                         "mov x0, #0\n" EXIT_X0);
PROGRAM(reads_the_page,  "mov x0, #0x80000000\n ldr x0, [x0, #0x1008]\n" EXIT_X0);

static const char *user_memory_is_private(void)
{
    if (RUN(leaves_a_secret, 8) != 0) {
        return "the first program didn't run";
    }
    if (RUN(reads_the_page, 0) != EXEC_FAULTED) {
        return "the next one can read pages it doesn't have";
    }
    return RUN(reads_the_page, 8) == 0 ? NULL : "the next one's pages aren't empty";
}

static const char *elf_rejects_bad_files(void)
{
    unsigned char bad[64] = { 0x7F, 'X' };
    if (elf_validate(bad, 8) >= 0) {
        return "a file shorter than its header";
    }
    if (elf_validate(bad, sizeof(bad)) >= 0) {
        return "the wrong magic number";
    }
    if (elf_exec_file("/does_not_exist") != EXEC_NOT_LOADED || elf_exec_file("/") != EXEC_NOT_LOADED) {
        return "no file at all";
    }

    /* One that is fine except that it wants more than the 2 MB window. */
    pmm_stats_t before, after;
    pmm_get_stats(&before);
    if (RUN(exits_with_7, 1024) != EXEC_NOT_LOADED) {
        return "a program bigger than the window";
    }
    pmm_get_stats(&after);
    return after.free_pages == before.free_pages ? NULL : "a rejected file kept its pages";
}

/* ============================================================================
 * Files
 * ============================================================================ */

static bool exists(const char *path)
{
    vfs_inode_t *inode;
    return vfs_path_lookup(path, &inode) == 0;
}

static bool reads(const char *path, const char *expected)
{
    char buf[128];
    int fd = vfs_open(path, O_RDONLY, 0);
    ssize_t n = vfs_read(fd, buf, sizeof(buf));

    vfs_close(fd);
    return n == (ssize_t)strlen(expected) && memcmp(buf, expected, (size_t)n) == 0;
}

static const char *vfs_create_read_unlink(void)
{
    int fd = vfs_open("/new", O_CREAT | O_WRONLY, 0644);
    if (fd < 0 || vfs_write(fd, "hello vfs", 9) != 9) {
        return "it couldn't be written";
    }
    vfs_close(fd);
    if (!reads("/new", "hello vfs")) {
        return "it read back differently";
    }
    return vfs_unlink("/new") == 0 && !exists("/new") ? NULL : "it can't be removed";
}

static const char *vfs_refuses_bad_opens(void)
{
    char path[MAX_FILENAME_LEN + 8];

    memset(path, 'a', sizeof(path));
    path[0] = '/';
    path[sizeof(path) - 1] = '\0';
    if (vfs_open(path, O_CREAT | O_WRONLY, 0644) >= 0) {
        return "a name that is too long";
    }
    if (vfs_open("/", O_WRONLY, 0) >= 0) {
        return "writing to a directory";
    }
    return vfs_open("/hello/x", O_CREAT | O_WRONLY, 0644) < 0 ? NULL : "a file inside a file";
}

static const char *cp_and_write_replace(void)
{
    output_of("write /a one");
    output_of("write /b a much longer line");
    output_of("cp /a /b");
    if (!reads("/b", "one\n")) {
        return "cp didn't replace the file";
    }
    output_of("write /b a much longer line");
    output_of("write /b two");
    if (!reads("/b", "two\n")) {
        return "write left the end of the old text";
    }
    output_of("cp /b /b");
    return reads("/b", "two\n") ? NULL : "cp onto itself lost the file";
}

static const char *mv_keeps_the_file(void)
{
    output_of("write /a one");
    output_of("write /b a much longer line");
    output_of("mv /a /b");
    if (!reads("/b", "one\n") || exists("/a")) {
        return "it didn't take the other file's place";
    }
    output_of("mv /b /b");
    if (!reads("/b", "one\n")) {
        return "onto itself";
    }
    output_of("mkdir /dir");
    output_of("mv /b /dir");
    output_of("mv /dir /dir/inside");
    if (!reads("/dir/b", "one\n") || exists("/b")) {
        return "into a directory";
    }
    output_of("mv /dir /other");
    if (!reads("/other/b", "one\n")) {
        return "a directory";
    }
    output_of("rm -r /other");
    return exists("/other") ? "rm -r left it" : NULL;
}

static const char *shell_follows_paths(void)
{
    /* Four of these fit in a path and five don't. */
    static const char deep[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    char line[SHELL_MAX_LINE];

    output_of("mkdir /dir");
    output_of("cd /dir");
    output_of("write ./../dir//a one");
    output_of("cd ..");
    if (!reads("/dir/a", "one\n") || strcmp(output_of("pwd"), "/\n") != 0) {
        return "through . and ..";
    }
    for (int i = 0; i < 5; i++) {
        snprintf(line, sizeof(line), "mkdir %s", deep);
        output_of(line);
        snprintf(line, sizeof(line), "cd %s", deep);
        output_of(line);
    }
    bool refused = strcmp(output, "that path is too long\n") == 0;
    output_of("cd /");
    snprintf(line, sizeof(line), "rm -r /dir %s", deep);
    output_of(line);
    snprintf(line, sizeof(line), "rm -r %s", deep);
    output_of(line);
    return refused ? NULL : "one that is too long";
}

static void type(editor_t *ed, const char *keys)
{
    for (; *keys != '\0'; keys++) {
        editor_process_key(ed, *keys);
    }
}

static const char *editor_saves_what_it_shows(void)
{
    static editor_t ed;
    static char line[600];
    vfs_inode_t *inode;

    if (editor_init(&ed, "/poem") < 0) {
        return "it didn't start";
    }
    type(&ed, "ione\rtwo\rthree\rfour\x1b:w\r");
    type(&ed, "ggdddd:w\r");
    editor_cleanup(&ed);
    if (!reads("/poem", "three\nfour\n")) {
        return "two deleted lines are still in the file";
    }

    memset(line, 'x', sizeof(line));
    int fd = vfs_open("/poem", O_WRONLY | O_TRUNC, 0644);
    vfs_write(fd, line, sizeof(line));
    vfs_close(fd);
    if (editor_init(&ed, "/poem") < 0) {
        return "it didn't start";
    }
    type(&ed, ":w\r");
    editor_cleanup(&ed);
    vfs_path_lookup("/poem", &inode);
    return inode->size == sizeof(line) + 1 ? NULL : "it cut a long line";
}

/* An image of a file and a directory with a file in it. */
static uint8_t image[4096];

static ssize_t make_image(void)
{
    vfs_filesystem_t *root = vfs_get_root_fs();

    vfs_mount_root(ramfs_create());
    output_of("write /a one");
    output_of("mkdir /dir");
    output_of("write /dir/b two");
    ssize_t length = fs_save(vfs_get_root_fs(), image, sizeof(image));
    vfs_mount_root(root);
    return length;
}

static const char *image_loads(void)
{
    vfs_filesystem_t *root = vfs_get_root_fs();
    vfs_filesystem_t *copy = ramfs_create();
    ssize_t length = make_image();

    if (length < 0 || fs_load(copy, image, (size_t)length) < 0) {
        return "it was refused";
    }
    vfs_mount_root(copy);
    bool same = reads("/a", "one\n") && reads("/dir/b", "two\n");
    vfs_mount_root(root);
    return same ? NULL : "the files changed";
}

static const char *image_refuses_damage(void)
{
    enum { ROOT = sizeof(fs_image_header_t), FILE = ROOT + sizeof(fs_inode_entry_t) };
    #define AT(entry, field) entry + __builtin_offsetof(fs_inode_entry_t, field)
    static const struct { uint32_t at, value; const char *what; } damage[] = {
        { 0, 0, "the wrong magic number" },
        { AT(ROOT, type), VFS_FILE_REGULAR, "a root that is a file" },
        { AT(ROOT, num_children), 0xFFFFFFFF, "more files than there are" },
        { AT(FILE, type), 7, "a type there isn't" },
        { AT(FILE, name), 0x00622F61, "a name with a slash" },
        { AT(FILE, name), 0, "a name that is empty" },
        { AT(FILE, size), 0x7FFFFFFF, "a size past the end" },
        { AT(FILE, size) + 4, 0xFFFFFFFF, "a size that wraps around" },
        { AT(FILE, data_offset), 0xFFFFFF00, "contents outside the image" },
    };

    for (uint32_t i = 0; i < sizeof(damage) / sizeof(damage[0]); i++) {
        ssize_t length = make_image();
        memcpy(image + damage[i].at, &damage[i].value, 4);
        if (fs_load(ramfs_create(), image, (size_t)length) == 0) {
            return damage[i].what;
        }
    }

    ssize_t length = make_image();
    memset(image + AT(FILE, name), 'a', MAX_FILENAME_LEN);
    if (fs_load(ramfs_create(), image, (size_t)length) == 0) {
        return "a name that doesn't end";
    }
    length = make_image();
    for (size_t cut = 0; cut < (size_t)length; cut += 37) {
        if (fs_load(ramfs_create(), image, cut) == 0) {
            return "an image that was cut short";
        }
    }
    return NULL;
}

/* ============================================================================
 * Network
 * ============================================================================ */

static const char *net_arp_reply(void)
{
    static const uint8_t our_mac[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };
    static const uint8_t our_ip[4] = { OUR_IP_0, OUR_IP_1, OUR_IP_2, OUR_IP_3 };
    static const uint8_t request[ARP_FRAME_LEN] = {
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff,  0x52, 0x54, 0x00, 0x00, 0x00, 0x99,  0x08, 0x06,
        0x00, 0x01, 0x08, 0x00, 6, 4, 0x00, 0x01,
        0x52, 0x54, 0x00, 0x00, 0x00, 0x99,  10, 0, 2, 99,
        0, 0, 0, 0, 0, 0,  10, 0, 2, 15,
    };
    static const uint8_t expected[ARP_FRAME_LEN] = {
        0x52, 0x54, 0x00, 0x00, 0x00, 0x99,  0x52, 0x54, 0x00, 0x12, 0x34, 0x56,  0x08, 0x06,
        0x00, 0x01, 0x08, 0x00, 6, 4, 0x00, 0x02,
        0x52, 0x54, 0x00, 0x12, 0x34, 0x56,  10, 0, 2, 15,
        0x52, 0x54, 0x00, 0x00, 0x00, 0x99,  10, 0, 2, 99,
    };
    uint8_t reply[ARP_FRAME_LEN];
    uint8_t other[ARP_FRAME_LEN];

    if (arp_build_reply(request, sizeof(request), our_mac, our_ip, reply) != ARP_FRAME_LEN ||
        memcmp(reply, expected, sizeof(expected)) != 0) {
        return "the reply is wrong";
    }

    memcpy(other, request, sizeof(other));
    other[ETH_HDR_LEN + ARP_OFF_TARGET_IP + 3] = 50;
    memset(reply, 0xAA, sizeof(reply));
    if (arp_build_reply(other, sizeof(other), our_mac, our_ip, reply) != 0 || reply[0] != 0xAA) {
        return "it answered for another address";
    }
    if (arp_build_reply(request, ARP_FRAME_LEN - 1, our_mac, our_ip, reply) != 0) {
        return "it answered a frame that was cut short";
    }
    return NULL;
}

static const char *net_ping_gateway(void)
{
    static const uint8_t gateway[4] = { GW_IP_0, GW_IP_1, GW_IP_2, GW_IP_3 };
    return net_ping(gateway) == 0 ? NULL : "no reply from 10.0.2.2";
}

/* Frames whose lengths lie. A missing check reads past the buffer or wraps a
 * length, and the kernel faults. */
static const char *net_survives_bad_frames(void)
{
    uint8_t frame[ETH_HDR_LEN + 60 + ICMP_HDR_LEN];

    memset(frame, 0x41, sizeof(frame));
    net_rx_dispatch(frame, 13);                 /* shorter than an Ethernet header */

    memset(frame, 0, sizeof(frame));
    frame[12] = 0x08;
    frame[13] = 0x06;
    net_rx_dispatch(frame, 41);                 /* ARP, one byte short */

    frame[13] = 0x00;
    frame[14] = 0x4F;                           /* a header of 60 bytes */
    frame[16] = frame[17] = 0xFF;               /* and 65535 in all */
    frame[14 + IP_OFF_PROTO] = IP_PROTO_ICMP;
    net_rx_dispatch(frame, 34);

    frame[16] = 0;
    frame[17] = 20;                             /* less than its own header */
    frame[14 + 60] = ICMP_TYPE_ECHO_REQUEST;
    net_rx_dispatch(frame, sizeof(frame));
    return NULL;
}

/* ============================================================================
 * Shell, printing and the rest
 * ============================================================================ */

static const char *shell_parses_lines(void)
{
    char line[] = "   echo    hello   -la ";
    char blank[] = "      ";
    char *argv[SHELL_MAX_ARGS];
    int argc;

    shell_parse(line, &argc, argv);
    if (argc != 3 || strcmp(argv[0], "echo") != 0 || strcmp(argv[1], "hello") != 0 ||
        strcmp(argv[2], "-la") != 0) {
        return "the words are wrong";
    }
    shell_parse(blank, &argc, argv);
    if (argc != 0) {
        return "a blank line has words";
    }
    return strcmp(output_of("echo 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20"),
                  "1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20\n") == 0 ? NULL
           : "a long line loses its end";
}

/* help prints a couple of kilobytes, and this is its last line. */
static const char *pipes_carry_long_output(void)
{
    return strstr(output_of("help | grep Clear"), "Clear the screen") ? NULL : "the end is missing";
}

static const char *history_survives_reload(void)
{
    static const char *const lines[] = { "ls /", "ps", "meminfo", "history" };

    for (int i = 0; i < 4; i++) {
        history_add(lines[i]);
    }
    if (history_save() != 0) {
        return "it couldn't be saved";
    }
    history_add("typed after the save");
    history_load();

    for (int i = 0; i < 4; i++) {
        const char *line = history_get(3 - i);
        if (line == NULL || strcmp(line, lines[i]) != 0) {
            return "a line changed";
        }
    }
    return NULL;
}

static const char *formats(void)
{
    char buf[80];

    snprintf(buf, sizeof(buf), "[%5u][%-5u][%05d][%5d][%x][%X]", 42, 42, -42, -42, 0xbeef, 0xBEEF);
    if (strcmp(buf, "[   42][42   ][-0042][  -42][beef][BEEF]") != 0) {
        return "numbers";
    }
    snprintf(buf, sizeof(buf), "[%6s][%-6s][%.3s][%c][%%]", "abc", "abc", "abcdef", 'x');
    if (strcmp(buf, "[   abc][abc   ][abc][x][%]") != 0) {
        return "text";
    }
    snprintf(buf, sizeof(buf), "%llu %lld %p", 18446744073709551615ULL,
             -9223372036854775807LL - 1, (void *)0x1234);
    if (strcmp(buf, "18446744073709551615 -9223372036854775808 0x0000000000001234") != 0) {
        return "64-bit numbers";
    }
    if (snprintf(buf, 4, "abcdef") != 3 || strcmp(buf, "abc") != 0) {
        return "a buffer that is too small";
    }
    return NULL;
}

static void discard(const char *buf, uint32_t len)
{
    (void)buf;
    (void)len;
}

/* If this waited for the lock, a crash inside kprintf would hang and save no
 * log. */
static const char *crash_log_needs_no_lock(void)
{
    kprintf_test_walk_with_lock_held(discard);
    return NULL;
}

static const char *symbols_resolve(void)
{
    extern void kernel_main(void);
    char buf[64];

    symbol_lookup((uint64_t)&kernel_main, buf, sizeof(buf));
    if (strcmp(buf, "kernel_main+0x0") != 0) {
        return "kernel_main has another name";
    }
    symbol_lookup(0x100, buf, sizeof(buf));
    if (buf[0] != '<') {
        return "an address below the kernel has a name";
    }
    line_lookup((uint64_t)&kernel_main, buf, sizeof(buf));
    return strncmp(buf, "main.c:", 7) == 0 ? NULL : "kernel_main has no line";
}

static const char *clock_formats(void)
{
    static const struct { uint32_t seconds; const char *text; } cases[] = {
        { 0, "00:00:00" }, { 3661, "01:01:01" }, { 86399, "23:59:59" }, { 86400, "00:00:00" },
    };
    char buf[16];

    for (int i = 0; i < 4; i++) {
        pl031_format_hms(cases[i].seconds, buf, sizeof(buf));
        if (strcmp(buf, cases[i].text) != 0) {
            return cases[i].text;
        }
    }
    return NULL;
}

static const char *framebuffer_fills(void)
{
    const uint32_t color = 0xFF112233;

    fb_fill_rect(10, 10, 20, 20, color);
    if (fb_getpixel(10, 10) != color || fb_getpixel(29, 29) != color) {
        return "the rectangle isn't filled";
    }
    return fb_getpixel(30, 10) != color ? NULL : "it is too wide";
}

/* ============================================================================
 * Running them
 * ============================================================================ */

#define TEST(name) { #name, name }

static const struct {
    const char *name;
    const char *(*run)(void);
} tests[] = {
    TEST(pmm_alloc_free),
    TEST(pmm_multi_page),
    TEST(pmm_never_twice),
    TEST(heap_alloc_write_free),
    TEST(heap_balanced),
    TEST(heap_refuses_huge_sizes),
    TEST(heap_refuses_stale_free),
    TEST(mmu_enabled),
    TEST(mmu_high_half),
    TEST(mmu_null_unmapped),

    TEST(timer_hundred_a_second),
    TEST(threads_yield_in_turn),
    TEST(threads_share_without_yielding),
    TEST(threads_are_freed),
    TEST(threads_kill),
    TEST(stack_guard_notices),
    TEST(spinlock_one_core),
    TEST(smp_runqueue_lock),

    TEST(user_hello),
    TEST(user_exit_status),
    TEST(user_faults),
    TEST(user_loop_can_be_killed),
    TEST(user_bad_pointers),
    TEST(user_memory_is_private),
    TEST(elf_rejects_bad_files),

    TEST(vfs_create_read_unlink),
    TEST(vfs_refuses_bad_opens),
    TEST(cp_and_write_replace),
    TEST(mv_keeps_the_file),
    TEST(shell_follows_paths),
    TEST(editor_saves_what_it_shows),
    TEST(image_loads),
    TEST(image_refuses_damage),

    TEST(net_arp_reply),
    TEST(net_ping_gateway),
    TEST(net_survives_bad_frames),

    TEST(shell_parses_lines),
    TEST(pipes_carry_long_output),
    TEST(history_survives_reload),
    TEST(formats),
    TEST(crash_log_needs_no_lock),
    TEST(symbols_resolve),
    TEST(clock_formats),
    TEST(framebuffer_fills),
};

void run_tests(void)
{
    uint32_t passed = 0;
    uint32_t failed = 0;

    kprintf("\n");
    for (uint32_t i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
        const char *why = tests[i].run();
        if (why == NULL) {
            klog_info("PASS: %s", tests[i].name);
            passed++;
        } else {
            klog_error("FAIL: %s (%s)", tests[i].name, why);
            failed++;
        }
    }

    klog_info("==== TEST RESULTS: %u PASSED, %u FAILED ====", passed, failed);
    semihost_exit(failed == 0 ? 0 : 1);
}

/* ============================================================================
 * End of test_runner.c
 * ============================================================================ */
