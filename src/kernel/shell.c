/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/shell.c
 * Description: Interactive shell implementation with history
 * ============================================================================ */

#include <aeos/shell.h>
#include <aeos/kprintf.h>
#include <aeos/uart.h>
#include <aeos/string.h>
#include <aeos/process.h>
#include <aeos/scheduler.h>
#include <aeos/smp.h>
#include <aeos/pmm.h>
#include <aeos/heap.h>
#include <aeos/interrupts.h>
#include <aeos/vfs.h>
#include <aeos/fs_persist.h>
#include <aeos/semihosting.h>
#include <aeos/timer.h>
#include <aeos/editor.h>
#include <aeos/gui.h>
#include <aeos/exec.h>
#include <aeos/net.h>
#include <aeos/virtio_net.h>

#define ANSI_RESET     "\033[0m"
#define ANSI_RED       "\033[31m"
#define ANSI_GREEN     "\033[32m"
#define ANSI_YELLOW    "\033[33m"
#define ANSI_BLUE      "\033[34m"
#define ANSI_CYAN      "\033[36m"

#define PROMPT ANSI_GREEN "AEOS" ANSI_RESET "> "

/* ============================================================================
 * Command history
 * ============================================================================ */
#define HISTORY_SIZE    32
#define HISTORY_LINE_LEN SHELL_MAX_LINE

/* `save` keeps the history on the host too: this header, then `count` lines of
 * `line_len` bytes, oldest first. */
#define HIST_IMAGE_FILENAME "aeos_hist.img"
#define HIST_MAGIC      0x41454853u     /* "AEHS" */
#define HIST_VERSION    1u

typedef struct hist_header {
    uint32_t magic;
    uint32_t version;
    uint32_t count;
    uint32_t line_len;
} hist_header_t;

static char history[HISTORY_SIZE][HISTORY_LINE_LEN];
static int history_count = 0;
static int history_start = 0;      /* Oldest entry index */

static struct {
    hist_header_t header;
    char lines[HISTORY_SIZE][HISTORY_LINE_LEN];
} hist_image;

void history_add(const char *cmd)
{
    int last = (history_start + history_count - 1) % HISTORY_SIZE;

    if (cmd[0] == '\0' || (history_count > 0 && strcmp(history[last], cmd) == 0)) {
        return;
    }
    if (history_count < HISTORY_SIZE) {
        history_count++;
    } else {
        history_start = (history_start + 1) % HISTORY_SIZE;
    }
    char *line = history[(history_start + history_count - 1) % HISTORY_SIZE];
    strncpy(line, cmd, HISTORY_LINE_LEN - 1);
    line[HISTORY_LINE_LEN - 1] = '\0';
}

const char *history_get(int back)
{
    if (back < 0 || back >= history_count) {
        return NULL;
    }
    return history[(history_start + history_count - 1 - back) % HISTORY_SIZE];
}

int history_save(void)
{
    hist_image.header = (hist_header_t){
        .magic = HIST_MAGIC, .version = HIST_VERSION,
        .count = (uint32_t)history_count, .line_len = HISTORY_LINE_LEN,
    };
    for (int i = 0; i < history_count; i++) {
        memcpy(hist_image.lines[i], history_get(history_count - 1 - i), HISTORY_LINE_LEN);
    }

    int fd = semihost_open(HIST_IMAGE_FILENAME, SEMIHOST_OPEN_WB);
    if (fd < 0) {
        return -1;
    }
    size_t left = semihost_write(fd, &hist_image, sizeof(hist_header_t) +
                                 (size_t)history_count * HISTORY_LINE_LEN);
    semihost_close(fd);
    return left == 0 ? 0 : -1;
}

/* A file that is missing, damaged or something else leaves the history empty. */
void history_load(void)
{
    const hist_header_t *h = &hist_image.header;

    history_count = 0;
    history_start = 0;

    int fd = semihost_open(HIST_IMAGE_FILENAME, SEMIHOST_OPEN_RB);
    if (fd < 0) {
        return;
    }
    ssize_t length = semihost_flen(fd);
    bool read = length >= (ssize_t)sizeof(*h) && length <= (ssize_t)sizeof(hist_image) &&
                semihost_read(fd, &hist_image, (size_t)length) == 0;
    semihost_close(fd);

    if (!read || h->magic != HIST_MAGIC || h->version != HIST_VERSION ||
        h->line_len != HISTORY_LINE_LEN || h->count > HISTORY_SIZE ||
        (size_t)length != sizeof(*h) + (size_t)h->count * HISTORY_LINE_LEN) {
        klog_warn("%s isn't a history this kernel saved", HIST_IMAGE_FILENAME);
        return;
    }
    memcpy(history, hist_image.lines, (size_t)h->count * HISTORY_LINE_LEN);
    for (uint32_t i = 0; i < h->count; i++) {
        history[i][HISTORY_LINE_LEN - 1] = '\0';
    }
    history_count = (int)h->count;
    klog_info("Loaded %s (%u commands)", HIST_IMAGE_FILENAME, h->count);
}

/* Current working directory */
static char cwd[MAX_PATH_LEN] = "/";

/* ============================================================================
 * Shell pipes
 *
 * The stages of a pipe run one after the other. Everything a stage prints goes
 * through kprintf_output_hook into a buffer, and the next stage reads it back
 * with shell_pipe_readline.
 * ============================================================================ */
#define SHELL_PIPE_SIZE        16384
#define SHELL_MAX_PIPE_STAGES  4

typedef struct shell_pipe {
    char     buf[SHELL_PIPE_SIZE];
    uint32_t write_pos;
    uint32_t read_pos;
    bool     full;
} shell_pipe_t;

static shell_pipe_t *shell_active_input  = NULL;
static shell_pipe_t *shell_active_output = NULL;

static void shell_pipe_putc(char c)
{
    shell_pipe_t *p = shell_active_output;
    if (p == NULL) {
        return;     /* another thread was printing when the pipe ended */
    }
    if (p->write_pos < SHELL_PIPE_SIZE) {
        p->buf[p->write_pos++] = c;
    } else {
        p->full = true;
    }
}

int shell_pipe_readline(char *buf, int max)
{
    shell_pipe_t *p = shell_active_input;

    if (p == NULL || p->read_pos >= p->write_pos) {
        return -1;
    }

    int i = 0;
    while (p->read_pos < p->write_pos && i < max - 1) {
        char c = p->buf[p->read_pos++];
        if (c == '\n') {
            break;
        }
        buf[i++] = c;
    }
    buf[i] = '\0';
    return i;
}

bool shell_has_pipe_input(void)
{
    return shell_active_input != NULL;
}

/**
 * Print shell banner
 */
static void print_banner(void)
{
    kprintf("\n" ANSI_CYAN);
    kprintf("╔════════════════════════════════════════════════════╗\n");
    kprintf("║   " ANSI_GREEN "%-49s" ANSI_CYAN "║\n", "AEOS shell");
    kprintf("║   " ANSI_RESET "%-49s" ANSI_CYAN "║\n", "Abdalla's Educational Operating System");
    kprintf("╚════════════════════════════════════════════════════╝" ANSI_RESET "\n\n");
    kprintf(ANSI_YELLOW "help" ANSI_RESET " lists the commands. "
            ANSI_YELLOW "exec /hello" ANSI_RESET " runs a program in user mode.\n\n");
}

/* Turn what was typed into an absolute path without "." or ".." in it. Prints
 * why and returns false when it's too long. */
static bool resolve_path(const char *typed, char path[MAX_PATH_LEN])
{
    size_t length = 0;

    if (typed[0] != '/' && strcmp(cwd, "/") != 0) {
        strcpy(path, cwd);
        length = strlen(cwd);
    }

    while (*typed != '\0') {
        size_t part = 0;
        while (typed[part] != '\0' && typed[part] != '/') {
            part++;
        }

        if (part == 2 && typed[0] == '.' && typed[1] == '.') {
            while (length > 0 && path[--length] != '/') {
            }
        } else if (part > 0 && !(part == 1 && typed[0] == '.')) {
            if (length + 1 + part >= MAX_PATH_LEN) {
                kprintf("that path is too long\n");
                return false;
            }
            path[length++] = '/';
            memcpy(path + length, typed, part);
            length += part;
        }
        typed += typed[part] == '/' ? part + 1 : part;
    }

    if (length == 0) {
        path[length++] = '/';
    }
    path[length] = '\0';
    return true;
}

const char *shell_cwd(void)
{
    return cwd;
}

static bool is_directory(const char *path)
{
    vfs_inode_t *inode;
    return vfs_path_lookup(path, &inode) == 0 && inode->type == VFS_FILE_DIRECTORY;
}

/* Take the last n characters off the screen. */
static void rub_out(int n)
{
    while (n-- > 0) {
        kprintf("\b \b");
    }
}

int shell_readline(char *buf, int maxlen)
{
    int length = 0;
    int back = -1;      /* how far back in the history this line is */

    while (1) {
        int key = uart_read_key();

        if (key == '\r' || key == '\n') {
            kprintf("\n");
            buf[length] = '\0';
            history_add(buf);
            return length;
        } else if ((key == '\b' || key == 0x7F) && length > 0) {
            rub_out(1);
            length--;
        } else if (key == UART_KEY_UP || key == UART_KEY_DOWN) {
            int to = back + (key == UART_KEY_UP ? 1 : -1);
            const char *line = to == -1 ? "" : history_get(to);
            if (line != NULL) {
                rub_out(length);
                strncpy(buf, line, (size_t)maxlen - 1);
                buf[maxlen - 1] = '\0';
                length = (int)strlen(buf);
                kprintf("%s", buf);
                back = to;
            }
        } else if (key >= 32 && key < 127 && length < maxlen - 1) {
            buf[length++] = (char)key;
            kprintf("%c", key);
        }
    }
}

/**
 * Parse command line into argc/argv
 */
void shell_parse(char *line, int *argc, char **argv)
{
    int i = 0;
    char *p = line;

    /* Skip leading whitespace */
    while (*p == ' ' || *p == '\t') {
        p++;
    }

    /* Parse arguments */
    while (*p != '\0' && i < SHELL_MAX_ARGS) {
        /* Start of argument */
        argv[i++] = p;

        /* Find end of argument */
        while (*p != '\0' && *p != ' ' && *p != '\t') {
            p++;
        }

        /* Null-terminate argument */
        if (*p != '\0') {
            *p++ = '\0';
            /* Skip whitespace */
            while (*p == ' ' || *p == '\t') {
                p++;
            }
        }
    }

    *argc = i;
}

/**
 * Run a command line, which can be several commands with | between them
 */
void shell_run_line(char *line)
{
    char *stages[SHELL_MAX_PIPE_STAGES];
    int n_stages = 0;
    char *p = line;

    if (p == NULL) {
        return;
    }
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p == '\0') {
        return;
    }

    stages[n_stages++] = p;
    while (*p != '\0') {
        if (*p == '|') {
            *p++ = '\0';
            while (*p == ' ' || *p == '\t') {
                p++;
            }
            if (n_stages >= SHELL_MAX_PIPE_STAGES) {
                kprintf("shell: too many pipe stages (max %d)\n",
                        SHELL_MAX_PIPE_STAGES);
                return;
            }
            stages[n_stages++] = p;
        } else {
            p++;
        }
    }

    /* Each stage reads what the one before it wrote, so two are enough. */
    static shell_pipe_t pipes[2];
    kprintf_hook_fn outer_hook = kprintf_output_hook;
    shell_pipe_t *in = NULL;

    for (int s = 0; s < n_stages; s++) {
        shell_pipe_t *out = NULL;
        if (s < n_stages - 1) {
            out = &pipes[s & 1];
            out->write_pos = 0;
            out->read_pos = 0;
            out->full = false;
        }
        shell_active_input = in;
        shell_active_output = out;
        kprintf_output_hook = out != NULL ? shell_pipe_putc : outer_hook;

        char *argv[SHELL_MAX_ARGS];
        int argc;
        shell_parse(stages[s], &argc, argv);
        shell_execute(argc, argv);

        kprintf_output_hook = outer_hook;
        if (out != NULL && out->full) {
            kprintf("shell: only the first %u KB went through the pipe\n", SHELL_PIPE_SIZE / 1024);
        }
        in = out;
    }

    shell_active_input = NULL;
    shell_active_output = NULL;
}

/**
 * Main shell loop
 */
void shell_run(void)
{
    char line[SHELL_MAX_LINE];

    print_banner();

    while (1) {
        /* Print prompt */
        kprintf(PROMPT);

        /* Read command */
        shell_readline(line, SHELL_MAX_LINE);

        /* Execute (with pipe support). */
        shell_run_line(line);
    }
}

/* ========================================================================== */
/* Built-in Commands                                                         */
/* ========================================================================== */

/**
 * clear - Clear screen
 */
static int cmd_clear(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    /* ANSI escape code to clear screen */
    kprintf("\033[2J\033[H");
    return 0;
}

/**
 * echo - Print arguments
 */
static int cmd_echo(int argc, char **argv)
{
    int i;

    for (i = 1; i < argc; i++) {
        kprintf("%s", argv[i]);
        if (i < argc - 1) {
            kprintf(" ");
        }
    }
    kprintf("\n");

    return 0;
}

/**
 * ps - List processes
 */
static int cmd_ps(int argc, char **argv)
{
    static const char *const states[] = {
        [PROCESS_READY] = "READY", [PROCESS_RUNNING] = "RUNNING",
        [PROCESS_BLOCKED] = "SLEEPING", [PROCESS_ZOMBIE] = "ZOMBIE",
    };
    static process_info_t list[32];
    scheduler_stats_t stats;
    (void)argc;
    (void)argv;

    uint32_t count = process_list(list, 32);
    scheduler_get_stats(&stats);

    kprintf("%u processes, %llu context switches\n\n", count, stats.context_switches);
    kprintf("%5s %3s  %-8s %8s %8s  %s\n", "PID", "CPU", "STATE", "TICKS", "HEAP_B", "NAME");
    for (uint32_t i = 0; i < count && i < 32; i++) {
        kprintf("%5llu %3u  %-8s %8llu %8llu  %s\n", list[i].pid, list[i].cpu,
                states[list[i].state], list[i].total_time, list[i].heap_bytes, list[i].name);
    }
    if (count > 32) {
        kprintf("and %u more\n", count - 32);
    }

    return 0;
}

/**
 * meminfo - Show memory information
 */
static int cmd_meminfo(int argc, char **argv)
{
    pmm_stats_t pmm_stats;
    heap_stats_t heap_stats;
    (void)argc;
    (void)argv;

    pmm_get_stats(&pmm_stats);
    heap_get_stats(&heap_stats);

    kprintf("\nMemory Information:\n\n");

    kprintf("Physical Memory (PMM):\n");
    kprintf("  Total pages:  %llu (%llu MB)\n",
            pmm_stats.total_pages,
            pmm_stats.total_pages * 4 / 1024);
    kprintf("  Used pages:   %llu (%llu MB)\n",
            pmm_stats.used_pages,
            pmm_stats.used_pages * 4 / 1024);
    kprintf("  Free pages:   %llu (%llu MB)\n",
            pmm_stats.free_pages,
            pmm_stats.free_pages * 4 / 1024);

    kprintf("\nKernel Heap:\n");
    kprintf("  Total size:   %llu KB\n", heap_stats.total_size / 1024);
    kprintf("  Used:         %llu bytes\n", heap_stats.used_size);
    kprintf("  Free:         %llu KB\n", heap_stats.free_size / 1024);
    kprintf("  Allocations:  %llu\n", heap_stats.num_allocs);
    kprintf("  Frees:        %llu\n", heap_stats.num_frees);

    kprintf("\n");
    return 0;
}

/**
 * ls - List a directory
 */
static int cmd_ls(int argc, char **argv)
{
    char path[MAX_PATH_LEN];
    vfs_inode_t *inode;
    vfs_dirent_t entry;

    if (!resolve_path(argc > 1 ? argv[1] : ".", path)) {
        return -1;
    }
    if (vfs_path_lookup(path, &inode) < 0) {
        kprintf("ls: %s: No such file or directory\n", path);
        return -1;
    }
    if (inode->type == VFS_FILE_REGULAR) {
        kprintf("  [FILE] %s (%llu bytes)\n", path, inode->size);
        return 0;
    }

    kprintf("\nListing: %s\n", path);
    kprintf("------------------------------------------------------\n");
    int fd = vfs_open(path, O_RDONLY, 0);
    while (vfs_readdir(fd, &entry) == 0) {
        if (entry.type == VFS_FILE_DIRECTORY) {
            kprintf("  " ANSI_BLUE "[DIR]  %s/" ANSI_RESET "\n", entry.name);
        } else {
            kprintf("  [FILE] %s (%llu bytes)\n", entry.name, entry.size);
        }
    }
    vfs_close(fd);
    kprintf("------------------------------------------------------\n\n");
    return 0;
}

/* Open the file a command was asked to read, or say why it can't. */
static int open_to_read(const char *command, const char *typed)
{
    char path[MAX_PATH_LEN];

    if (!resolve_path(typed, path)) {
        return -1;
    }
    if (is_directory(path)) {
        kprintf("%s: %s: Is a directory\n", command, typed);
        return -1;
    }
    int fd = vfs_open(path, O_RDONLY, 0);
    if (fd < 0) {
        kprintf("%s: %s: No such file or directory\n", command, typed);
    }
    return fd;
}

/**
 * cat - Display file contents
 */
static int cmd_cat(int argc, char **argv)
{
    char buffer[256];
    ssize_t bytes_read;

    if (argc < 2) {
        kprintf("Usage: cat <filename>\n");
        return -1;
    }
    int fd = open_to_read("cat", argv[1]);
    if (fd < 0) {
        return -1;
    }

    kprintf("\n");
    while ((bytes_read = vfs_read(fd, buffer, sizeof(buffer))) > 0) {
        for (ssize_t i = 0; i < bytes_read; i++) {
            kprintf_putc(buffer[i]);
        }
    }
    kprintf("\n");
    vfs_close(fd);
    return 0;
}

/**
 * touch - Create empty file
 */
static int cmd_touch(int argc, char **argv)
{
    char path[MAX_PATH_LEN];
    vfs_inode_t *existing;

    if (argc < 2) {
        kprintf("Usage: touch <filename>\n");
        return -1;
    }
    if (!resolve_path(argv[1], path)) {
        return -1;
    }
    if (vfs_path_lookup(path, &existing) == 0) {
        return 0;
    }

    int fd = vfs_open(path, O_CREAT | O_WRONLY, 0644);
    if (fd < 0) {
        kprintf("touch: cannot create '%s'\n", argv[1]);
        return -1;
    }
    vfs_close(fd);
    kprintf("Created file: %s\n", argv[1]);
    return 0;
}

/**
 * mkdir - Create directory
 */
static int cmd_mkdir(int argc, char **argv)
{
    char path[MAX_PATH_LEN];
    vfs_inode_t *existing;

    if (argc < 2) {
        kprintf("Usage: mkdir <directory>\n");
        return -1;
    }
    if (!resolve_path(argv[1], path)) {
        return -1;
    }
    if (vfs_mkdir(path, 0755) < 0) {
        kprintf("mkdir: cannot create directory '%s'%s\n", argv[1],
                vfs_path_lookup(path, &existing) == 0 ? ": It exists" : "");
        return -1;
    }
    kprintf("Created directory: %s\n", argv[1]);
    return 0;
}

/**
 * cd - Change directory
 */
static int cmd_cd(int argc, char **argv)
{
    char path[MAX_PATH_LEN];

    if (!resolve_path(argc > 1 ? argv[1] : "/", path)) {
        return -1;
    }
    if (!is_directory(path)) {
        kprintf("cd: %s: No such directory\n", argv[1]);
        return -1;
    }
    strcpy(cwd, path);
    return 0;
}

/**
 * pwd - Print working directory
 */
static int cmd_pwd(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    kprintf("%s\n", cwd);
    return 0;
}

/* Remove path and everything in it. The names inside are put on the end of path
 * and taken off again. */
static bool remove_tree(char path[MAX_PATH_LEN])
{
    size_t length = strlen(path);
    vfs_dirent_t entry;

    if (!is_directory(path)) {
        return vfs_unlink(path) == 0;
    }
    while (1) {
        int fd = vfs_open(path, O_RDONLY, 0);
        bool more = vfs_readdir(fd, &entry) == 0;
        vfs_close(fd);
        if (!more) {
            return vfs_rmdir(path) == 0;
        }
        if (length + 1 + strlen(entry.name) >= MAX_PATH_LEN) {
            return false;
        }
        path[length] = '/';
        strcpy(path + length + 1, entry.name);
        bool removed = remove_tree(path);
        path[length] = '\0';
        if (!removed) {
            return false;
        }
    }
}

/**
 * rm - Remove file or directory
 */
static int cmd_rm(int argc, char **argv)
{
    char path[MAX_PATH_LEN];
    vfs_inode_t *inode;
    bool recursive = false, force = false;
    int arg = 1;

    for (; arg < argc && argv[arg][0] == '-'; arg++) {
        for (const char *flag = argv[arg] + 1; *flag != '\0'; flag++) {
            if (*flag == 'r') {
                recursive = true;
            } else if (*flag == 'f') {
                force = true;
            } else {
                kprintf("rm: invalid option -- '%c'\n", *flag);
                return -1;
            }
        }
    }
    if (arg >= argc) {
        kprintf("Usage: rm [-rf] <file|directory>\n");
        return -1;
    }
    if (!resolve_path(argv[arg], path)) {
        return -1;
    }

    if (vfs_path_lookup(path, &inode) < 0) {
        if (force) {
            return 0;
        }
        kprintf("rm: %s: No such file or directory\n", argv[arg]);
        return -1;
    }
    if (inode->type == VFS_FILE_DIRECTORY && !recursive) {
        kprintf("rm: %s: Is a directory (use -r)\n", argv[arg]);
        return -1;
    }
    if (strcmp(path, "/") == 0 || !remove_tree(path)) {
        kprintf("rm: cannot remove '%s'\n", path);
        return -1;
    }
    kprintf("Removed: %s\n", path);
    return 0;
}

/* The two paths of cp and mv. A destination that is a directory means a file of
 * the same name inside it. */
static bool resolve_two(int argc, char **argv, char from[MAX_PATH_LEN], char to[MAX_PATH_LEN])
{
    vfs_inode_t *inode;

    if (argc < 3) {
        kprintf("Usage: %s <source> <destination>\n", argv[0]);
        return false;
    }
    if (!resolve_path(argv[1], from) || !resolve_path(argv[2], to)) {
        return false;
    }
    if (vfs_path_lookup(from, &inode) < 0) {
        kprintf("%s: %s: No such file or directory\n", argv[0], argv[1]);
        return false;
    }
    if (is_directory(to)) {
        const char *name = strrchr(from, '/');
        size_t length = strcmp(to, "/") == 0 ? 0 : strlen(to);
        if (length + strlen(name) >= MAX_PATH_LEN) {
            kprintf("that path is too long\n");
            return false;
        }
        strcpy(to + length, name);
    }
    return true;
}

/**
 * cp - Copy file
 */
static int cmd_cp(int argc, char **argv)
{
    char from[MAX_PATH_LEN], to[MAX_PATH_LEN];
    char buffer[512];
    ssize_t bytes_read;

    if (!resolve_two(argc, argv, from, to)) {
        return -1;
    }
    if (is_directory(from)) {
        kprintf("cp: %s: Is a directory\n", argv[1]);
        return -1;
    }
    if (strcmp(from, to) == 0) {
        kprintf("cp: %s and %s are the same file\n", argv[1], argv[2]);
        return -1;
    }

    int from_fd = vfs_open(from, O_RDONLY, 0);
    int to_fd = vfs_open(to, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    bool copied = from_fd >= 0 && to_fd >= 0;
    while (copied && (bytes_read = vfs_read(from_fd, buffer, sizeof(buffer))) > 0) {
        copied = vfs_write(to_fd, buffer, (size_t)bytes_read) == bytes_read;
    }
    vfs_close(from_fd);
    vfs_close(to_fd);
    if (!copied) {
        kprintf("cp: cannot write '%s'\n", to);
        return -1;
    }
    kprintf("Copied: %s -> %s\n", from, to);
    return 0;
}

/**
 * mv - Move/rename file
 */
static int cmd_mv(int argc, char **argv)
{
    char from[MAX_PATH_LEN], to[MAX_PATH_LEN];

    if (!resolve_two(argc, argv, from, to)) {
        return -1;
    }
    if (vfs_rename(from, to) < 0) {
        kprintf("mv: cannot move '%s' to '%s'\n", from, to);
        return -1;
    }
    kprintf("Moved: %s -> %s\n", from, to);
    return 0;
}

/**
 * save - Save filesystem to persistent storage
 */
static int cmd_save(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    vfs_filesystem_t *fs = vfs_get_root_fs();
    if (fs == NULL || fs_save_to_disk(fs) < 0) {
        kprintf("save: the files are not saved\n");
        return -1;
    }
    kprintf("The files are in %s on the host. The next boot loads them.\n", FS_IMAGE_FILENAME);
    if (history_save() < 0) {
        kprintf("The command history is not saved.\n");
    }
    return 0;
}

/**
 * uname - Show system info
 */
static int cmd_uname(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    kprintf("\nAEOS (Abdalla's Educational Operating System)\n");
    kprintf("Version: " AEOS_VERSION "\n");
    kprintf("Architecture: AArch64 (ARMv8-A)\n");
    kprintf("Platform: QEMU virt (Cortex-A57)\n\n");

    return 0;
}

/**
 * uptime - Show system uptime
 */
static int cmd_uptime(int argc, char **argv)
{
    uint64_t uptime_sec = timer_get_uptime_sec();
    uint64_t ticks = timer_get_ticks();
    uint32_t hours, minutes, seconds;

    (void)argc;
    (void)argv;

    /* Calculate hours, minutes, seconds */
    hours = (uint32_t)(uptime_sec / 3600);
    minutes = (uint32_t)((uptime_sec % 3600) / 60);
    seconds = (uint32_t)(uptime_sec % 60);

    kprintf("\nSystem Uptime:\n");
    kprintf("  Time:  %u:%02u:%02u (hh:mm:ss)\n", hours, minutes, seconds);
    kprintf("  Ticks: %llu (at %u Hz)\n", ticks, TIMER_FREQ_HZ);
    kprintf("\n");

    return 0;
}

/**
 * irqinfo - Show interrupt statistics
 */
static int cmd_irqinfo(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    kprintf("\nInterrupt Statistics:\n\n");

    kprintf("Exception Vector Counters:\n");
    kprintf("  EL1 SP0: sync=%llu irq=%llu fiq=%llu serr=%llu\n",
            exception_counters[0], exception_counters[1],
            exception_counters[2], exception_counters[3]);
    kprintf("  EL1 SPx: sync=%llu irq=%llu fiq=%llu serr=%llu\n",
            exception_counters[4], exception_counters[5],
            exception_counters[6], exception_counters[7]);
    kprintf("  EL0 A64: sync=%llu irq=%llu fiq=%llu serr=%llu\n",
            exception_counters[8], exception_counters[9],
            exception_counters[10], exception_counters[11]);
    kprintf("  EL0 A32: sync=%llu irq=%llu fiq=%llu serr=%llu\n",
            exception_counters[12], exception_counters[13],
            exception_counters[14], exception_counters[15]);

    /* Calculate total IRQs */
    uint64_t total_irqs = exception_counters[1] + exception_counters[5] +
                          exception_counters[9] + exception_counters[13];
    kprintf("\n  Total IRQs handled: %llu\n", total_irqs);
    kprintf("\n");

    return 0;
}

/**
 * edit/vi - Edit a file with vim-like editor
 */
static int cmd_edit(int argc, char **argv)
{
    char path[MAX_PATH_LEN];

    if (argc < 2) {
        kprintf("Usage: %s <filename>\n", argv[0]);
        return -1;
    }
    if (gui_is_running()) {
        kprintf("%s draws on the serial terminal. On the desktop there's Notes.\n", argv[0]);
        return -1;
    }
    if (!resolve_path(argv[1], path)) {
        return -1;
    }
    if (is_directory(path)) {
        kprintf("%s: %s: Is a directory\n", argv[0], argv[1]);
        return -1;
    }
    editor_run(path);

    return 0;
}

/**
 * history - Show command history
 */
static int cmd_history(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    for (int i = history_count - 1; i >= 0; i--) {
        kprintf("  %3d  %s\n", history_count - i, history_get(i));
    }
    return 0;
}

/**
 * time - Time command execution
 */
static int cmd_time(int argc, char **argv)
{
    uint64_t start_ticks, end_ticks, elapsed_ticks;
    uint64_t elapsed_ms;

    if (argc < 2) {
        kprintf("Usage: time <command> [args...]\n");
        return -1;
    }

    /* Get start time */
    start_ticks = timer_get_ticks();

    /* Execute the command (shift argv to skip "time") */
    shell_execute(argc - 1, &argv[1]);

    /* Get end time */
    end_ticks = timer_get_ticks();

    /* Calculate elapsed time */
    elapsed_ticks = end_ticks - start_ticks;
    elapsed_ms = (elapsed_ticks * 1000) / TIMER_FREQ_HZ;

    kprintf("\n" ANSI_CYAN "Time:" ANSI_RESET " %llu ms (%llu ticks)\n", elapsed_ms, elapsed_ticks);

    return 0;
}

/**
 * hexdump - Hex dump of file contents
 */
static int cmd_hexdump(int argc, char **argv)
{
    unsigned char buffer[16];
    ssize_t bytes_read;
    size_t offset = 0;
    int i;

    if (argc < 2) {
        kprintf("Usage: hexdump <filename>\n");
        return -1;
    }
    int fd = open_to_read("hexdump", argv[1]);
    if (fd < 0) {
        return -1;
    }

    kprintf("\nHex dump of %s:\n", argv[1]);
    kprintf(ANSI_CYAN "Offset    00 01 02 03 04 05 06 07  08 09 0A 0B 0C 0D 0E 0F  ASCII" ANSI_RESET "\n");
    kprintf("--------  -----------------------------------------------  ----------------\n");

    while (1) {
        bytes_read = vfs_read(fd, buffer, 16);
        if (bytes_read <= 0) {
            break;
        }

        /* Print offset */
        kprintf("%08x  ", (unsigned int)offset);

        /* Print hex values */
        for (i = 0; i < 16; i++) {
            if (i == 8) {
                kprintf(" ");  /* Extra space in middle */
            }
            if (i < bytes_read) {
                kprintf("%02x ", buffer[i]);
            } else {
                kprintf("   ");
            }
        }

        /* Print ASCII representation */
        kprintf(" ");
        for (i = 0; i < bytes_read; i++) {
            if (buffer[i] >= 32 && buffer[i] < 127) {
                kprintf("%c", buffer[i]);
            } else {
                kprintf(".");
            }
        }
        kprintf("\n");

        offset += bytes_read;

        if (offset >= 512) {
            kprintf("... (only the first 512 bytes)\n");
            break;
        }
    }
    kprintf("\n");

    vfs_close(fd);
    return 0;
}

/**
 * write - Write text to file
 */
static int cmd_write(int argc, char **argv)
{
    char path[MAX_PATH_LEN];
    int i;

    if (argc < 3) {
        kprintf("Usage: write <filename> <text...>\n");
        kprintf("       Puts the text in the file and nothing else\n");
        return -1;
    }
    if (!resolve_path(argv[1], path)) {
        return -1;
    }

    int fd = vfs_open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd < 0) {
        kprintf(ANSI_RED "write: cannot create '%s'" ANSI_RESET "\n", argv[1]);
        return -1;
    }

    /* Write all arguments after filename as text */
    for (i = 2; i < argc; i++) {
        vfs_write(fd, argv[i], strlen(argv[i]));
        if (i < argc - 1) {
            vfs_write(fd, " ", 1);
        }
    }
    vfs_write(fd, "\n", 1);

    vfs_close(fd);

    kprintf(ANSI_GREEN "Wrote to %s" ANSI_RESET "\n", argv[1]);
    return 0;
}

/**
 * grep - Search for pattern in file
 */
static int cmd_grep(int argc, char **argv)
{
    char buffer[512];
    char line[256];
    ssize_t bytes_read;
    const char *pattern;
    int line_num = 0;
    int matches = 0;
    int line_pos = 0;
    int i;

    if (argc < 2) {
        kprintf("Usage: grep <pattern> <filename>\n");
        kprintf("       grep <pattern>            (read from pipe)\n");
        return -1;
    }
    if (argc < 3 && !shell_has_pipe_input()) {
        kprintf("Usage: grep <pattern> <filename>\n");
        return -1;
    }

    pattern = argv[1];

    /* Strip leading/trailing quotes from pattern */
    {
        int plen = strlen(pattern);
        if (plen >= 2) {
            char first = pattern[0];
            char last = pattern[plen - 1];
            if ((first == '"' && last == '"') || (first == '\'' && last == '\'')) {
                /* Create unquoted pattern in static buffer */
                static char unquoted[256];
                int i;
                for (i = 1; i < plen - 1 && i < 255; i++) {
                    unquoted[i - 1] = pattern[i];
                }
                unquoted[i - 1] = '\0';
                pattern = unquoted;
            }
        }
    }

    /* Pipe-input mode: argv has no filename, read lines from the upstream
     * stage and emit any that contain `pattern`. */
    if (argc < 3) {
        char pipe_line[256];
        int n;
        while ((n = shell_pipe_readline(pipe_line, sizeof(pipe_line))) >= 0) {
            line_num++;
            if (n > 0 && strstr(pipe_line, pattern) != NULL) {
                kprintf("%s\n", pipe_line);
                matches++;
            }
        }
        return matches > 0 ? 0 : 1;
    }

    int fd = open_to_read("grep", argv[2]);
    if (fd < 0) {
        return -1;
    }

    kprintf("\n");

    /* Read file and search line by line */
    while (1) {
        bytes_read = vfs_read(fd, buffer, sizeof(buffer) - 1);
        if (bytes_read <= 0) {
            break;
        }
        buffer[bytes_read] = '\0';

        /* Process buffer character by character */
        for (i = 0; i < bytes_read; i++) {
            if (buffer[i] == '\n' || buffer[i] == '\r') {
                /* End of line - check for pattern */
                line[line_pos] = '\0';
                line_num++;

                /* Simple substring search */
                if (line_pos > 0) {
                    char *found = NULL;
                    int j;
                    int pat_len = strlen(pattern);
                    int line_len = line_pos;

                    for (j = 0; j <= line_len - pat_len; j++) {
                        if (strncmp(&line[j], pattern, pat_len) == 0) {
                            found = &line[j];
                            break;
                        }
                    }

                    if (found != NULL) {
                        kprintf(ANSI_CYAN "%d:" ANSI_RESET " %s\n", line_num, line);
                        matches++;
                    }
                }

                line_pos = 0;
                /* Skip \r\n combination */
                if (buffer[i] == '\r' && i + 1 < bytes_read && buffer[i + 1] == '\n') {
                    i++;
                }
            } else {
                if (line_pos < (int)sizeof(line) - 1) {
                    line[line_pos++] = buffer[i];
                }
            }
        }
    }

    /* Check last line if no trailing newline */
    if (line_pos > 0) {
        line[line_pos] = '\0';
        line_num++;

        char *found = NULL;
        int j;
        int pat_len = strlen(pattern);

        for (j = 0; j <= line_pos - pat_len; j++) {
            if (strncmp(&line[j], pattern, pat_len) == 0) {
                found = &line[j];
                break;
            }
        }

        if (found != NULL) {
            kprintf(ANSI_CYAN "%d:" ANSI_RESET " %s\n", line_num, line);
            matches++;
        }
    }

    if (matches == 0) {
        kprintf("No matches found for '%s' in %s\n", pattern, argv[2]);
    } else {
        kprintf("\n" ANSI_GREEN "%d matches found" ANSI_RESET "\n", matches);
    }
    kprintf("\n");

    vfs_close(fd);
    return 0;
}

/**
 * exit - Turn the machine off
 */
static int cmd_exit(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    kprintf("Bye.\n");
    smp_power_off();
}

/**
 * startx - Start the desktop, which never comes back here
 */
static int cmd_startx(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    if (gui_is_running()) {
        kprintf("This is the desktop.\n");
        return -1;
    }
    if (gui_init() != 0) {
        kprintf("There is no display. make run-gui starts QEMU with one.\n");
        return -1;
    }
    gui_run();
}

/**
 * exec - Run a program in user mode and wait for it
 */
static int cmd_run_elf(int argc, char **argv)
{
    char path[MAX_PATH_LEN];

    if (argc < 2) {
        kprintf("Usage: exec <path>\n");
        return -1;
    }
    if (!resolve_path(argv[1], path)) {
        return -1;
    }

    int status = elf_exec_file(path);
    if (status > 0) {
        kprintf("exit status %d\n", status);
    }
    return status;
}

static void spin_forever(void)
{
    while (1) {
        __asm__ volatile("nop");
    }
}

/**
 * spin - Something for the scheduler to take the CPU from
 */
static int cmd_spin(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    uint64_t pid = process_create(spin_forever, "spin", true);
    if (pid == 0) {
        return -1;
    }
    kprintf("thread %llu is spinning. ps shows its ticks, kill %llu ends it\n", pid, pid);
    return 0;
}

/**
 * panic - Read address 0 in the kernel, where nothing is mapped
 */
static int cmd_panic(int argc, char **argv)
{
    uint64_t nowhere = 0;
    (void)argc;
    (void)argv;

    __asm__ volatile("ldr %0, [%0]" : "+r"(nowhere));
    return 0;
}

/**
 * kill - End a thread or a user program by pid
 */
static int cmd_kill(int argc, char **argv)
{
    if (argc < 2) {
        kprintf("Usage: kill <pid>\n");
        return -1;
    }

    uint64_t pid = 0;
    for (const char *c = argv[1]; *c != '\0'; c++) {
        if (*c < '0' || *c > '9') {
            kprintf("kill: invalid pid '%s'\n", argv[1]);
            return -1;
        }
        /* A number that wrapped could be somebody else's pid. */
        if (pid > (((uint64_t)-1) - 9) / 10) {
            kprintf("kill: pid '%s' out of range\n", argv[1]);
            return -1;
        }
        pid = pid * 10 + (uint64_t)(*c - '0');
    }

    if (process_kill(pid) != 0) {
        kprintf("kill: %s\n", process_alive(pid) ? "that one belongs to the kernel"
                                                 : "no such process");
        return -1;
    }
    return 0;
}

/* Four numbers from 0 to 255 with dots between them */
static bool parse_ip(const char *c, uint8_t ip[IP_ADDR_LEN])
{
    for (int i = 0; i < IP_ADDR_LEN; i++) {
        uint32_t n = 0;

        if (*c < '0' || *c > '9') {
            return false;
        }
        while (*c >= '0' && *c <= '9') {
            n = n * 10 + (uint32_t)(*c++ - '0');
            if (n > 255) {
                return false;
            }
        }
        ip[i] = (uint8_t)n;
        if (*c++ != (i < IP_ADDR_LEN - 1 ? '.' : '\0')) {
            return false;
        }
    }
    return true;
}

/**
 * ping - Send one ping and wait up to two seconds for the answer
 */
static int cmd_ping(int argc, char **argv)
{
    uint8_t ip[IP_ADDR_LEN] = { GW_IP_0, GW_IP_1, GW_IP_2, GW_IP_3 };

    if (argc >= 2 && !parse_ip(argv[1], ip)) {
        kprintf("ping: invalid ip '%s'\n", argv[1]);
        return -1;
    }
    if (!virtio_net_available()) {
        kprintf("ping: no network device\n");
        return -1;
    }

    int rc = net_ping(ip);
    if (rc == 0) {
        kprintf("reply from %u.%u.%u.%u\n", ip[0], ip[1], ip[2], ip[3]);
    } else {
        kprintf("ping %u.%u.%u.%u: timeout\n", ip[0], ip[1], ip[2], ip[3]);
    }
    return rc;
}

/* ============================================================================
 * The command table
 * ============================================================================ */

static int cmd_help(int argc, char **argv);

/* help prints this from top to bottom. A row without a name is a heading. */
static const struct {
    const char *name;
    int (*func)(int argc, char **argv);
    const char *description;
} commands[] = {
    {NULL,      NULL,        "Files"},
    {"ls",      cmd_ls,      "List a directory"},
    {"cd",      cmd_cd,      "Go to another directory"},
    {"pwd",     cmd_pwd,     "Say which directory this is"},
    {"cat",     cmd_cat,     "Print a file"},
    {"write",   cmd_write,   "Put text in a file"},
    {"edit",    cmd_edit,    "Edit a file in a small vim (vi does the same)"},
    {"vi",      cmd_edit,    NULL},
    {"cp",      cmd_cp,      "Copy a file"},
    {"mv",      cmd_mv,      "Move or rename a file"},
    {"rm",      cmd_rm,      "Remove a file, or a directory with -r"},
    {"mkdir",   cmd_mkdir,   "Make a directory"},
    {"touch",   cmd_touch,   "Make an empty file"},
    {"grep",    cmd_grep,    "Find text in a file or in what a pipe sends"},
    {"hexdump", cmd_hexdump, "Print the bytes of a file"},
    {"save",    cmd_save,    "Keep the files for the next boot"},

    {NULL,      NULL,        "Programs and threads"},
    {"exec",    cmd_run_elf, "Run a program in user mode. Try /hello, /crash and /loop"},
    {"ps",      cmd_ps,      "List the threads"},
    {"spin",    cmd_spin,    "Start a thread that never gives up the CPU"},
    {"kill",    cmd_kill,    "End a thread or a program by its pid"},

    {NULL,      NULL,        "The machine"},
    {"ping",    cmd_ping,    "Ping an address, or the gateway without one"},
    {"meminfo", cmd_meminfo, "Show how much memory is used"},
    {"uptime",  cmd_uptime,  "Show how long it has been running"},
    {"irqinfo", cmd_irqinfo, "Count the interrupts and exceptions"},
    {"uname",   cmd_uname,   "Say what this is"},
    {"startx",  cmd_startx,  "Start the desktop"},
    {"panic",   cmd_panic,   "Crash the kernel, to see what it prints"},
    {"exit",    cmd_exit,    "Turn the machine off"},

    {NULL,      NULL,        "The shell"},
    {"help",    cmd_help,    "Print this"},
    {"history", cmd_history, "List the last commands"},
    {"time",    cmd_time,    "Time a command"},
    {"echo",    cmd_echo,    "Print some text"},
    {"clear",   cmd_clear,   "Clear the screen"},
};
#define COMMAND_COUNT (sizeof(commands) / sizeof(commands[0]))

/**
 * help - List the commands
 */
static int cmd_help(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    for (uint32_t i = 0; i < COMMAND_COUNT; i++) {
        if (commands[i].name == NULL) {
            kprintf("\n" ANSI_YELLOW "%s" ANSI_RESET "\n", commands[i].description);
        } else if (commands[i].description != NULL) {
            kprintf("  " ANSI_GREEN "%-8s" ANSI_RESET " %s\n", commands[i].name, commands[i].description);
        }
    }
    kprintf("\n");
    return 0;
}

int shell_execute(int argc, char **argv)
{
    if (argc == 0) {
        return 0;
    }
    for (uint32_t i = 0; i < COMMAND_COUNT; i++) {
        if (commands[i].name != NULL && strcmp(argv[0], commands[i].name) == 0) {
            return commands[i].func(argc, argv);
        }
    }
    kprintf("%s: command not found\n", argv[0]);
    kprintf("Type 'help' for available commands\n");
    return -1;
}

/* ============================================================================
 * End of shell.c
 * ============================================================================ */
