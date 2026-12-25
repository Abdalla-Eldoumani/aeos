/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/kernel/shell.c
 * Description: Interactive shell implementation with history
 * ============================================================================ */

#include <aeos/shell.h>
#include <aeos/kprintf.h>
#include <aeos/uart.h>
#include <aeos/string.h>
#include <aeos/scheduler.h>
#include <aeos/pmm.h>
#include <aeos/heap.h>
#include <aeos/framebuffer.h>
#include <aeos/vfs.h>
#include <aeos/ramfs.h>
#include <aeos/fs_persist.h>
#include <aeos/semihosting.h>
#include <aeos/timer.h>
#include <aeos/editor.h>
#include <aeos/gui.h>
#include <aeos/exec.h>
#include <aeos/net.h>
#include <aeos/virtio_net.h>

/* External symbols from vectors.asm */
extern uint64_t exception_counters[16];

/* ANSI escape color codes for terminal output */
#define ANSI_RESET     "\033[0m"
#define ANSI_RED       "\033[31m"
#define ANSI_GREEN     "\033[32m"
#define ANSI_YELLOW    "\033[33m"
#define ANSI_BLUE      "\033[34m"
#define ANSI_MAGENTA   "\033[35m"
#define ANSI_CYAN      "\033[36m"
#define ANSI_BOLD      "\033[1m"

/* Shell prompt with color */
#define PROMPT ANSI_GREEN "AEOS" ANSI_RESET "> "
#define PROMPT_LEN 6  /* Visible length without escape codes */

/* Command history settings */
#define HISTORY_SIZE    32
#define HISTORY_LINE_LEN SHELL_MAX_LINE

/* Persistent-history blob identity. A distinct 32-bit magic (NOT FS_MAGIC, so a
 * filesystem image can never be mistaken for a history image) and a format
 * version so a future layout change rejects a stale file cleanly. 'AEHS'. */
#define HIST_MAGIC      0x41454853u
#define HIST_VERSION    1u

/* Host file the history ring persists to, alongside aeos_fs.img. It is the
 * shell's own small file, not part of the filesystem image. */
#define HIST_IMAGE_FILENAME "aeos_hist.img"

/* On-disk history blob header. The header is followed by `count` fixed-width
 * records of `line_len` bytes each, written oldest-first. */
typedef struct hist_header {
    uint32_t magic;     /* HIST_MAGIC */
    uint32_t version;   /* HIST_VERSION */
    uint32_t count;     /* live entries that follow (<= HISTORY_SIZE) */
    uint32_t line_len;  /* bytes per record (== HISTORY_LINE_LEN) */
} hist_header_t;

/* Command history circular buffer */
static char history[HISTORY_SIZE][HISTORY_LINE_LEN];
static int history_count = 0;      /* Total commands ever entered */
static int history_start = 0;      /* Oldest entry index */

/* Serialization scratch for the history blob: the header plus the full ring.
 * File-static (about 8 KB) so it is not a large stack frame; the save/load path
 * is single-threaded on the boot/`save` path. */
static char hist_blob[sizeof(hist_header_t) + HISTORY_SIZE * HISTORY_LINE_LEN];

/* Extended key codes for escape sequences (shell-specific, avoid editor.h conflicts) */
#define SHELL_KEY_UP          2000
#define SHELL_KEY_DOWN        2001
#define SHELL_KEY_RIGHT       2002
#define SHELL_KEY_LEFT        2003
#define SHELL_KEY_HOME        2004
#define SHELL_KEY_END         2005
#define SHELL_KEY_DELETE      2006

/* Current working directory */
static char cwd[256] = "/";

/* ============================================================================
 * Shell pipes
 *
 * Built-ins always print via kprintf, so the cheapest way to capture one
 * stage's output for the next is to install a kprintf_output_hook that
 * appends each character to a small ring. The next stage reads back through
 * shell_pipe_readline and writes to its own (or the original) sink. Stages
 * run serially: there are no real pipes / processes here.
 * ============================================================================ */
#define SHELL_PIPE_SIZE        256
#define SHELL_MAX_PIPE_STAGES  4

typedef struct shell_pipe {
    char     buf[SHELL_PIPE_SIZE];
    uint32_t write_pos;
    uint32_t read_pos;
} shell_pipe_t;

static shell_pipe_t *shell_active_input  = NULL;
static shell_pipe_t *shell_active_output = NULL;

static void shell_pipe_putc(char c)
{
    shell_pipe_t *p = shell_active_output;
    if (p != NULL && p->write_pos < SHELL_PIPE_SIZE) {
        p->buf[p->write_pos++] = c;
    }
}

/**
 * Read one line from the active input pipe (set up by shell_run_line for
 * non-first pipe stages). Returns line length excluding terminator, 0 for
 * an empty line, -1 if the pipe has no more data.
 *
 * Built-ins that want pipe-input support call this when their argv has no
 * filename — see cmd_grep.
 */
int shell_pipe_readline(char *buf, int max)
{
    shell_pipe_t *p = shell_active_input;

    if (p == NULL || buf == NULL || max <= 0 || p->read_pos >= p->write_pos) {
        return -1;
    }

    int i = 0;
    while (p->read_pos < p->write_pos && i < max - 1) {
        char c = p->buf[p->read_pos++];
        if (c == '\n') {
            break;
        }
        if (c == '\r') {
            continue;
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

/* Forward declarations for built-in commands */
static int cmd_help(int argc, char **argv);
static int cmd_clear(int argc, char **argv);
static int cmd_echo(int argc, char **argv);
static int cmd_ps(int argc, char **argv);
static int cmd_meminfo(int argc, char **argv);
static int cmd_ls(int argc, char **argv);
static int cmd_cat(int argc, char **argv);
static int cmd_touch(int argc, char **argv);
static int cmd_mkdir(int argc, char **argv);
static int cmd_cd(int argc, char **argv);
static int cmd_pwd(int argc, char **argv);
static int cmd_rm(int argc, char **argv);
static int cmd_cp(int argc, char **argv);
static int cmd_mv(int argc, char **argv);
static int cmd_save(int argc, char **argv);
static int cmd_uname(int argc, char **argv);
static int cmd_uptime(int argc, char **argv);
static int cmd_irqinfo(int argc, char **argv);
static int cmd_edit(int argc, char **argv);
static int cmd_history(int argc, char **argv);
static int cmd_time(int argc, char **argv);
static int cmd_hexdump(int argc, char **argv);
static int cmd_write(int argc, char **argv);
static int cmd_grep(int argc, char **argv);
static int cmd_exit(int argc, char **argv);
static int cmd_startx(int argc, char **argv);
static int cmd_run_elf(int argc, char **argv);
static int cmd_kill(int argc, char **argv);
static int cmd_ping(int argc, char **argv);

/* Built-in command table */
typedef struct {
    const char *name;
    int (*func)(int argc, char **argv);
    const char *description;
} shell_cmd_t;

static const shell_cmd_t builtin_commands[] = {
    {"help",    cmd_help,    "Show this help message"},
    {"clear",   cmd_clear,   "Clear the screen"},
    {"echo",    cmd_echo,    "Print text to console"},
    {"ps",      cmd_ps,      "List running processes"},
    {"meminfo", cmd_meminfo, "Display memory information"},
    {"ls",      cmd_ls,      "List files in directory"},
    {"cat",     cmd_cat,     "Display file contents"},
    {"touch",   cmd_touch,   "Create empty file"},
    {"mkdir",   cmd_mkdir,   "Create directory"},
    {"cd",      cmd_cd,      "Change directory"},
    {"pwd",     cmd_pwd,     "Print working directory"},
    {"rm",      cmd_rm,      "Remove file or directory"},
    {"cp",      cmd_cp,      "Copy file"},
    {"mv",      cmd_mv,      "Move/rename file"},
    {"save",    cmd_save,    "Save filesystem to persistent storage"},
    {"uname",   cmd_uname,   "Show system information"},
    {"uptime",  cmd_uptime,  "Show system uptime"},
    {"irqinfo", cmd_irqinfo, "Show interrupt statistics"},
    {"edit",    cmd_edit,    "Edit file (vim-like editor)"},
    {"vi",      cmd_edit,    "Edit file (alias for edit)"},
    {"history", cmd_history, "Show command history"},
    {"time",    cmd_time,    "Time command execution"},
    {"hexdump", cmd_hexdump, "Hex dump of file contents"},
    {"write",   cmd_write,   "Write text to file"},
    {"grep",    cmd_grep,    "Search for pattern in file"},
    {"exit",    cmd_exit,    "Exit the shell"},
    {"startx",  cmd_startx,  "Start graphical desktop environment"},
    {"exec",    cmd_run_elf, "Load and run a static ELF64 at EL0"},
    {"kill",    cmd_kill,    "Kill a process by PID"},
    {"ping",    cmd_ping,    "Ping an IPv4 host (ICMP echo)"},
    {NULL,      NULL,        NULL}
};

/**
 * Add command to history
 */
static void history_add(const char *cmd)
{
    int idx;

    /* Don't add empty commands or duplicates of last command */
    if (cmd[0] == '\0') {
        return;
    }

    /* Check if same as last command */
    if (history_count > 0) {
        int last_idx = (history_start + history_count - 1) % HISTORY_SIZE;
        if (strcmp(history[last_idx], cmd) == 0) {
            return;
        }
    }

    /* Add to circular buffer */
    if (history_count < HISTORY_SIZE) {
        idx = history_count;
        history_count++;
    } else {
        /* Buffer full, overwrite oldest */
        idx = history_start;
        history_start = (history_start + 1) % HISTORY_SIZE;
    }

    strncpy(history[idx], cmd, HISTORY_LINE_LEN - 1);
    history[idx][HISTORY_LINE_LEN - 1] = '\0';
}

/**
 * Get history entry by relative index (0 = most recent)
 */
static const char *history_get(int rel_idx)
{
    int count = (history_count < HISTORY_SIZE) ? history_count : HISTORY_SIZE;

    if (rel_idx < 0 || rel_idx >= count) {
        return NULL;
    }

    int idx = (history_start + count - 1 - rel_idx) % HISTORY_SIZE;
    return history[idx];
}

/**
 * Persist the history ring to aeos_hist.img via the raw semihosting primitives.
 *
 * Writes the magic-versioned header followed by the live entries oldest-first.
 * The oldest entry is at history_start; walking forward modulo HISTORY_SIZE for
 * `count` entries yields chronological order, so a reload reconstructs the ring
 * with history_start = 0. Gated on semihost_available so a non-semihosting boot
 * is a clean no-op. A failed open/write is logged and returns -1 (never hangs);
 * cmd_save treats that as non-fatal so the FS save still reports success.
 */
int history_save(void)
{
    hist_header_t *hdr;
    uint32_t count;
    uint32_t i;
    size_t blob_len;
    size_t not_written;
    int fd;

    if (!semihost_available()) {
        klog_warn("history: semihosting unavailable - history not saved");
        return -1;
    }

    count = (history_count < HISTORY_SIZE) ? (uint32_t)history_count : HISTORY_SIZE;

    hdr = (hist_header_t *)hist_blob;
    hdr->magic = HIST_MAGIC;
    hdr->version = HIST_VERSION;
    hdr->count = count;
    hdr->line_len = HISTORY_LINE_LEN;

    /* Records oldest-first: start at history_start, walk the ring forward. */
    for (i = 0; i < count; i++) {
        int idx = (history_start + (int)i) % HISTORY_SIZE;
        char *rec = hist_blob + sizeof(hist_header_t) + (size_t)i * HISTORY_LINE_LEN;
        memcpy(rec, history[idx], HISTORY_LINE_LEN);
    }

    blob_len = sizeof(hist_header_t) + (size_t)count * HISTORY_LINE_LEN;

    fd = semihost_open(HIST_IMAGE_FILENAME, SEMIHOST_OPEN_WB);
    if (fd < 0) {
        klog_warn("history: cannot open '%s' for writing", HIST_IMAGE_FILENAME);
        return -1;
    }

    not_written = semihost_write(fd, hist_blob, blob_len);
    semihost_close(fd);
    if (not_written != 0) {
        klog_warn("history: write failed (%u bytes not written)", (uint32_t)not_written);
        return -1;
    }

    klog_info("history: saved %u entries to '%s'", count, HIST_IMAGE_FILENAME);
    return 0;
}

/**
 * Load the history ring from aeos_hist.img at boot, validating before trusting.
 *
 * Mirrors fs_load_from_disk's discipline: gate on semihosting, open read-only,
 * bound by the file length and the blob buffer, then validate magic + version +
 * bounds (count <= HISTORY_SIZE, line_len == HISTORY_LINE_LEN) BEFORE indexing
 * any record. Any failure (missing/foreign/malformed image) falls back to an
 * empty ring - a bad image must never hang or fault the path to the WM loop
 * (the dominant non-negotiable). The read is bounded by HISTORY_SIZE, never a
 * loop driven by an attacker-supplied count.
 */
void history_load(void)
{
    hist_header_t *hdr;
    ssize_t file_len;
    size_t want;
    size_t not_read;
    uint32_t count;
    uint32_t i;
    int fd;

    /* Start empty; every early return below leaves the ring cleared. */
    history_count = 0;
    history_start = 0;

    if (!semihost_available()) {
        return;
    }

    fd = semihost_open(HIST_IMAGE_FILENAME, SEMIHOST_OPEN_RB);
    if (fd < 0) {
        /* No saved history - the missing-file path, not an error. */
        return;
    }

    file_len = semihost_flen(fd);
    if (file_len <= (ssize_t)sizeof(hist_header_t) ||
        (size_t)file_len > sizeof(hist_blob)) {
        /* Too small to hold a header+record, or larger than the buffer. */
        semihost_close(fd);
        return;
    }

    not_read = semihost_read(fd, hist_blob, (size_t)file_len);
    semihost_close(fd);
    if (not_read != 0) {
        return;
    }

    hdr = (hist_header_t *)hist_blob;
    if (hdr->magic != HIST_MAGIC ||
        hdr->version != HIST_VERSION ||
        hdr->count > HISTORY_SIZE ||
        hdr->line_len != HISTORY_LINE_LEN) {
        /* Foreign or malformed image - reject to empty (Pitfall 10). */
        klog_warn("history: ignoring foreign or malformed '%s'", HIST_IMAGE_FILENAME);
        return;
    }

    /* The header is trusted now, but still require the file to actually hold the
     * records it claims before reading them. */
    count = hdr->count;
    want = sizeof(hist_header_t) + (size_t)count * HISTORY_LINE_LEN;
    if ((size_t)file_len < want) {
        klog_warn("history: truncated '%s' - ignoring", HIST_IMAGE_FILENAME);
        return;
    }

    /* Populate oldest-first into a ring that starts at 0. The bound is the
     * validated count (<= HISTORY_SIZE), never unbounded. */
    for (i = 0; i < count; i++) {
        char *rec = hist_blob + sizeof(hist_header_t) + (size_t)i * HISTORY_LINE_LEN;
        memcpy(history[i], rec, HISTORY_LINE_LEN);
        history[i][HISTORY_LINE_LEN - 1] = '\0';  /* defensive NUL terminate */
    }
    history_count = (int)count;
    history_start = 0;

    klog_info("history: loaded %u entries from '%s'", count, HIST_IMAGE_FILENAME);
}

#ifdef TEST_BUILD
/* History test seam - thin wrappers over the file-static ring so
 * test_history_persist_roundtrip can seed and inspect it. Compiled out of
 * production. */
void shell_test_history_reset(void)
{
    history_count = 0;
    history_start = 0;
}

void shell_test_history_seed(const char *line)
{
    history_add(line);
}

int shell_test_history_count(void)
{
    return (history_count < HISTORY_SIZE) ? history_count : HISTORY_SIZE;
}

const char *shell_test_history_get(int rel_idx)
{
    return history_get(rel_idx);
}
#endif /* TEST_BUILD */


/**
 * Initialize shell
 */
void shell_init(void)
{
    /* Load persisted history from aeos_hist.img if present. history_load itself
     * starts from an empty ring and falls back to empty on a missing, foreign,
     * or malformed image, so this both restores prior history and replaces the
     * old unconditional clear. It is bounded and never faults the boot path. */
    history_load();

    klog_info("Shell subsystem initialized (with history)");
}

/**
 * Print shell banner
 */
static void print_banner(void)
{
    kprintf("\n");
    kprintf(ANSI_CYAN "╔════════════════════════════════════════════════════╗\n");
    kprintf("║   " ANSI_GREEN "AEOS Interactive Shell v2.0" ANSI_CYAN "                    ║\n");
    kprintf("║   " ANSI_RESET "Abdalla's Educational Operating System" ANSI_CYAN "         ║\n");
    kprintf("╚════════════════════════════════════════════════════╝" ANSI_RESET "\n");
    kprintf("\n");
    kprintf("Type " ANSI_YELLOW "'help'" ANSI_RESET " for commands, ");
    kprintf(ANSI_YELLOW "'history'" ANSI_RESET " to see command history\n");
    kprintf("Use " ANSI_YELLOW "'edit'" ANSI_RESET " or " ANSI_YELLOW "'vi'" ANSI_RESET " to open the text editor\n");
    kprintf("\n");
}

/**
 * Resolve a path relative to current working directory
 * Returns pointer to static buffer containing absolute path
 */
static const char *resolve_path(const char *path)
{
    static char resolved[512];

    /* If path is NULL or empty, use current directory */
    if (path == NULL || path[0] == '\0') {
        return cwd;
    }

    /* If path is already absolute, return as-is */
    if (path[0] == '/') {
        return path;
    }

    /* Combine cwd with relative path */
    if (strcmp(cwd, "/") == 0) {
        /* Root directory - don't add extra slash */
        resolved[0] = '/';
        resolved[1] = '\0';
        strncat(resolved, path, sizeof(resolved) - 2);
    } else {
        /* Non-root directory - add slash separator */
        strncpy(resolved, cwd, sizeof(resolved) - 1);
        resolved[sizeof(resolved) - 1] = '\0';

        size_t len = strlen(resolved);
        if (len < sizeof(resolved) - 2) {
            resolved[len] = '/';
            resolved[len + 1] = '\0';
            strncat(resolved, path, sizeof(resolved) - len - 2);
        }
    }

    return resolved;
}

/**
 * Read a line with basic editing support
 * Simple version that just uses blocking UART reads
 */
int shell_readline(char *buf, int maxlen)
{
    int pos = 0;
    char c;

    while (1) {
        while (!uart_data_available()) {
            net_poll();
            __asm__ volatile("wfi");
        }
        c = uart_getc();

        if (c == '\r' || c == '\n') {
            /* End of line */
            uart_putc('\n');
            buf[pos] = '\0';

            /* Add to history if non-empty */
            if (pos > 0) {
                history_add(buf);
            }

            return pos;
        } else if (c == '\b' || c == 0x7F) {
            /* Backspace */
            if (pos > 0) {
                pos--;
                uart_putc('\b');
                uart_putc(' ');
                uart_putc('\b');
            }
        } else if (c >= 32 && c < 127) {
            /* Printable character */
            if (pos < maxlen - 1) {
                buf[pos++] = c;
                uart_putc(c);
            }
        }
        /* Ignore other control characters including escape sequences */
    }
}

/**
 * Parse command line into argc/argv
 */
int shell_parse(char *line, int *argc, char **argv)
{
    int i = 0;
    char *p = line;

    *argc = 0;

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
    return 0;
}

/**
 * Execute a built-in command
 */
int shell_execute(int argc, char **argv)
{
    int i;

    if (argc == 0) {
        return 0;
    }

    /* Look for built-in command */
    for (i = 0; builtin_commands[i].name != NULL; i++) {
        if (strcmp(argv[0], builtin_commands[i].name) == 0) {
            return builtin_commands[i].func(argc, argv);
        }
    }

    /* Command not found */
    kprintf("%s: command not found\n", argv[0]);
    kprintf("Type 'help' for available commands\n");
    return -1;
}

/**
 * Run a single command line. Splits on `|` so `ls | grep foo` chains the
 * stages through ring-buffer pipes; without a `|` the line takes the same
 * tokenize-then-shell_execute path as before.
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

    /* Single command path: avoid the hook-juggling overhead. */
    if (n_stages == 1) {
        char *argv[SHELL_MAX_ARGS];
        int argc;
        shell_parse(stages[0], &argc, argv);
        if (argc > 0) {
            shell_execute(argc, argv);
        }
        return;
    }

    /* Pipe path: ping-pong between two ring buffers. */
    shell_pipe_t pipes[2];
    pipes[0].write_pos = pipes[0].read_pos = 0;
    pipes[1].write_pos = pipes[1].read_pos = 0;

    kprintf_hook_fn outer_hook = kprintf_output_hook;
    shell_pipe_t *prev_output = NULL;

    for (int s = 0; s < n_stages; s++) {
        bool is_last = (s == n_stages - 1);

        shell_active_input = prev_output;

        if (is_last) {
            /* Final stage writes wherever the caller's kprintf was already
             * pointing — UART for shell_run, GUI cell buffer for the
             * terminal app. */
            shell_active_output = NULL;
            kprintf_output_hook = outer_hook;
        } else {
            shell_pipe_t *out = &pipes[s & 1];
            out->write_pos = 0;
            out->read_pos = 0;
            shell_active_output = out;
            kprintf_output_hook = shell_pipe_putc;
        }

        char *argv[SHELL_MAX_ARGS];
        int argc;
        shell_parse(stages[s], &argc, argv);
        if (argc > 0) {
            shell_execute(argc, argv);
        }

        if (!is_last) {
            prev_output = shell_active_output;
        }
    }

    shell_active_input = NULL;
    shell_active_output = NULL;
    kprintf_output_hook = outer_hook;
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
 * help - Show available commands
 */
static int cmd_help(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    kprintf("\n" ANSI_CYAN "Available commands:" ANSI_RESET "\n\n");

    kprintf(ANSI_YELLOW "File Operations:" ANSI_RESET "\n");
    kprintf("  " ANSI_GREEN "ls" ANSI_RESET "        - List files in directory\n");
    kprintf("  " ANSI_GREEN "cat" ANSI_RESET "       - Display file contents\n");
    kprintf("  " ANSI_GREEN "touch" ANSI_RESET "     - Create empty file\n");
    kprintf("  " ANSI_GREEN "mkdir" ANSI_RESET "     - Create directory\n");
    kprintf("  " ANSI_GREEN "rm" ANSI_RESET "        - Remove file or directory\n");
    kprintf("  " ANSI_GREEN "cp" ANSI_RESET "        - Copy file\n");
    kprintf("  " ANSI_GREEN "mv" ANSI_RESET "        - Move/rename file\n");
    kprintf("  " ANSI_GREEN "cd" ANSI_RESET "        - Change directory\n");
    kprintf("  " ANSI_GREEN "pwd" ANSI_RESET "       - Print working directory\n");
    kprintf("  " ANSI_GREEN "write" ANSI_RESET "     - Write text to file\n");
    kprintf("  " ANSI_GREEN "hexdump" ANSI_RESET "   - Hex dump of file contents\n");
    kprintf("  " ANSI_GREEN "grep" ANSI_RESET "      - Search for pattern in file\n");

    kprintf("\n" ANSI_YELLOW "Editor:" ANSI_RESET "\n");
    kprintf("  " ANSI_GREEN "edit" ANSI_RESET "/" ANSI_GREEN "vi" ANSI_RESET "  - Vim-like text editor\n");

    kprintf("\n" ANSI_YELLOW "System Information:" ANSI_RESET "\n");
    kprintf("  " ANSI_GREEN "ps" ANSI_RESET "        - List running processes\n");
    kprintf("  " ANSI_GREEN "meminfo" ANSI_RESET "   - Display memory information\n");
    kprintf("  " ANSI_GREEN "uptime" ANSI_RESET "    - Show system uptime\n");
    kprintf("  " ANSI_GREEN "irqinfo" ANSI_RESET "   - Show interrupt statistics\n");
    kprintf("  " ANSI_GREEN "uname" ANSI_RESET "     - Show system information\n");

    kprintf("\n" ANSI_YELLOW "Shell Utilities:" ANSI_RESET "\n");
    kprintf("  " ANSI_GREEN "echo" ANSI_RESET "      - Print text to console\n");
    kprintf("  " ANSI_GREEN "clear" ANSI_RESET "     - Clear the screen\n");
    kprintf("  " ANSI_GREEN "history" ANSI_RESET "   - Show command history\n");
    kprintf("  " ANSI_GREEN "time" ANSI_RESET "      - Time command execution\n");
    kprintf("  " ANSI_GREEN "help" ANSI_RESET "      - Show this help message\n");

    kprintf("\n" ANSI_YELLOW "Persistence:" ANSI_RESET "\n");
    kprintf("  " ANSI_GREEN "save" ANSI_RESET "      - Save filesystem to host\n");
    kprintf("  " ANSI_GREEN "exit" ANSI_RESET "      - Exit the shell\n");

    kprintf("\n");
    return 0;
}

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
    scheduler_stats_t stats;
    (void)argc;
    (void)argv;

    scheduler_get_stats(&stats);

    kprintf("\nProcess Information:\n");
    kprintf("  Total processes:   %u\n", stats.total_processes);
    kprintf("  Running processes: %u\n", stats.running_processes);
    kprintf("  Context switches:  %llu\n", stats.context_switches);

    /* Per-process listing from the SCHEDULER-INDEPENDENT registry (reg_next),
     * so it shows kernel threads/idle and any loaded EL0 process without
     * touching the run queue. The CPU column is p->last_cpu (the core a process
     * last ran on / was last touched on): core 0 for the primary's processes,
     * cores 1..3 for the per-core idle markers (idle/cpuN, which carry their
     * represented core). It records the LAST core to touch a PCB, NOT live
     * cross-core scheduling (bounded scope).
     *
     * TICKS is the REAL p->total_time, incremented on every 100 Hz timer tick by
     * scheduler_tick. In the bounded scope the scheduler is dormant and idle
     * (PID 1) is current throughout, so the ticks accrue on idle - honest: idle
     * IS the running process most of the time. HEAP_B is p->heap_bytes, the bytes
     * ATTRIBUTABLE to the PCB (its struct + stack + fd table), NOT a global heap
     * profile - the kernel heap is shared and kmalloc has no owner. Both columns
     * are (uint32_t)-cast: the values are small (ticks count slowly, attributed
     * bytes are a few KB) and the kprintf has no l/ll length modifier. */
    kprintf("\n  PID  CPU  STATE      TICKS    HEAP_B   NAME\n");
    for (process_t *p = process_registry_head(); p != NULL; p = p->reg_next) {
        const char *st;
        switch (p->state) {
            case PROCESS_READY:   st = "READY";   break;
            case PROCESS_RUNNING: st = "RUNNING"; break;
            case PROCESS_BLOCKED: st = "BLOCKED"; break;
            case PROCESS_ZOMBIE:  st = "ZOMBIE";  break;
            default:              st = "?";        break;
        }
        kprintf("  %-4u %-3u %-10s %-8u %-8u %s\n",
                (uint32_t)p->pid, (uint32_t)p->last_cpu, st,
                (uint32_t)p->total_time, (uint32_t)p->heap_bytes, p->name);
    }
    kprintf("\n");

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
    kprintf("  Total pages:  %u (%u MB)\n",
            pmm_stats.total_pages,
            pmm_stats.total_pages * 4 / 1024);
    kprintf("  Used pages:   %u (%u MB)\n",
            pmm_stats.used_pages,
            pmm_stats.used_pages * 4 / 1024);
    kprintf("  Free pages:   %u (%u MB)\n",
            pmm_stats.free_pages,
            pmm_stats.free_pages * 4 / 1024);

    kprintf("\nKernel Heap:\n");
    kprintf("  Total size:   %u KB\n", heap_stats.total_size / 1024);
    kprintf("  Used:         %u bytes\n", heap_stats.used_size);
    kprintf("  Free:         %u KB\n", heap_stats.free_size / 1024);
    kprintf("  Allocations:  %u\n", heap_stats.num_allocs);
    kprintf("  Frees:        %u\n", heap_stats.num_frees);

    kprintf("\n");
    return 0;
}

/**
 * ls - List files in current directory
 */
static int cmd_ls(int argc, char **argv)
{
    const char *path;
    int fd;
    vfs_dirent_t entry;
    int ret;

    /* Resolve path - default to cwd if no argument */
    path = (argc > 1) ? resolve_path(argv[1]) : cwd;

    /* Open directory */
    fd = vfs_open(path, O_RDONLY, 0);
    if (fd < 0) {
        kprintf("ls: cannot access '%s': No such file or directory\n", path);
        return -1;
    }

    kprintf("\nListing: %s\n", path);
    kprintf("------------------------------------------------------\n");

    /* Read directory entries */
    while (1) {
        ret = vfs_readdir(fd, &entry);
        if (ret < 0) {
            break;
        }

        klog_debug("ls: got entry name='%s' type=%d size=%llu",
                   entry.name, entry.type, entry.size);

        /* Print entry with color */
        if (entry.type == VFS_FILE_DIRECTORY) {
            klog_debug("ls: printing directory entry");
            kprintf("  " ANSI_BLUE "[DIR]" ANSI_RESET "  " ANSI_BLUE "%s/" ANSI_RESET "\n", entry.name);
            klog_debug("ls: directory entry printed");
        } else {
            klog_debug("ls: printing file entry");
            kprintf("  [FILE] %s (%u bytes)\n", entry.name, (uint32_t)entry.size);
            klog_debug("ls: file entry printed");
        }
    }

    kprintf("------------------------------------------------------\n\n");

    vfs_close(fd);
    return 0;
}

/**
 * cat - Display file contents
 */
static int cmd_cat(int argc, char **argv)
{
    int fd;
    char buffer[256];
    ssize_t bytes_read;
    const char *path;

    if (argc < 2) {
        kprintf("Usage: cat <filename>\n");
        return -1;
    }

    /* Resolve path relative to cwd */
    path = resolve_path(argv[1]);

    /* Open file */
    fd = vfs_open(path, O_RDONLY, 0);
    if (fd < 0) {
        kprintf("cat: %s: No such file or directory\n", argv[1]);
        return -1;
    }

    /* Read and print file contents */
    kprintf("\n");
    while (1) {
        bytes_read = vfs_read(fd, buffer, sizeof(buffer) - 1);
        if (bytes_read <= 0) {
            break;
        }

        buffer[bytes_read] = '\0';
        kprintf("%s", buffer);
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
    int fd;
    const char *path;

    if (argc < 2) {
        kprintf("Usage: touch <filename>\n");
        return -1;
    }

    /* Resolve path relative to cwd */
    path = resolve_path(argv[1]);

    /* Create file */
    fd = vfs_open(path, O_CREAT | O_WRONLY, 0644);
    if (fd < 0) {
        kprintf("touch: cannot create '%s': Permission denied or path not found\n", argv[1]);
        return -1;
    }

    kprintf("Created file: %s\n", argv[1]);
    vfs_close(fd);
    return 0;
}

/**
 * mkdir - Create directory
 */
static int cmd_mkdir(int argc, char **argv)
{
    int ret;
    const char *path;

    if (argc < 2) {
        kprintf("Usage: mkdir <directory>\n");
        return -1;
    }

    /* Resolve path relative to cwd */
    path = resolve_path(argv[1]);

    /* Create directory */
    ret = vfs_mkdir(path, 0755);
    if (ret < 0) {
        kprintf("mkdir: cannot create directory '%s'\n", argv[1]);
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
    const char *path = (argc > 1) ? argv[1] : "/";
    int fd;
    char new_cwd[256];

    /* Handle special case: ".." (parent directory) */
    if (strcmp(path, "..") == 0) {
        /* Find the last '/' in cwd and truncate there */
        size_t len = strlen(cwd);
        if (len > 1) {
            /* Start from end and find last '/' */
            char *last_slash = NULL;
            for (size_t i = len - 1; i > 0; i--) {
                if (cwd[i] == '/') {
                    last_slash = &cwd[i];
                    break;
                }
            }
            if (last_slash != NULL) {
                if (last_slash == cwd) {
                    /* Parent is root */
                    strcpy(cwd, "/");
                } else {
                    /* Truncate at last slash */
                    *last_slash = '\0';
                }
            } else {
                /* No slash found, go to root */
                strcpy(cwd, "/");
            }
        }
        /* Already at root, stay there */
        return 0;
    }

    /* Handle special case: "." (current directory) */
    if (strcmp(path, ".") == 0) {
        /* Stay in current directory */
        return 0;
    }

    /* Build absolute path */
    if (path[0] == '/') {
        /* Absolute path */
        strncpy(new_cwd, path, sizeof(new_cwd) - 1);
        new_cwd[sizeof(new_cwd) - 1] = '\0';
    } else {
        /* Relative path - append to current directory */
        if (strcmp(cwd, "/") == 0) {
            new_cwd[0] = '/';
            strncpy(new_cwd + 1, path, sizeof(new_cwd) - 2);
            new_cwd[sizeof(new_cwd) - 1] = '\0';
        } else {
            strncpy(new_cwd, cwd, sizeof(new_cwd) - 1);
            new_cwd[sizeof(new_cwd) - 1] = '\0';
            size_t cwd_len = strlen(new_cwd);
            if (cwd_len < sizeof(new_cwd) - 1) {
                new_cwd[cwd_len] = '/';
                strncpy(new_cwd + cwd_len + 1, path, sizeof(new_cwd) - cwd_len - 2);
                new_cwd[sizeof(new_cwd) - 1] = '\0';
            }
        }
    }

    /* Open and confirm it's actually a directory before committing the cd. */
    fd = vfs_open(new_cwd, O_RDONLY, 0);
    if (fd < 0) {
        kprintf("cd: %s: No such file or directory\n", path);
        return -1;
    }
    {
        vfs_file_t *file = vfs_fd_to_file(fd);
        if (file == NULL || file->inode == NULL ||
            file->inode->type != VFS_FILE_DIRECTORY) {
            vfs_close(fd);
            kprintf("cd: %s: Not a directory\n", path);
            return -1;
        }
    }
    vfs_close(fd);

    /* Update current working directory */
    strncpy(cwd, new_cwd, sizeof(cwd) - 1);
    cwd[sizeof(cwd) - 1] = '\0';

    /* Normalize path (remove trailing slash unless it's root) */
    size_t len = strlen(cwd);
    if (len > 1 && cwd[len - 1] == '/') {
        cwd[len - 1] = '\0';
    }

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

/**
 * rm - Remove file or directory
 */
static int cmd_rm(int argc, char **argv)
{
    int ret;
    int arg_idx = 1;
    int recursive = 0;
    int force = 0;

    if (argc < 2) {
        kprintf("Usage: rm [-rf] <file|directory>\n");
        return -1;
    }

    /* Parse flags */
    while (arg_idx < argc && argv[arg_idx][0] == '-') {
        char *flag = argv[arg_idx];

        /* Skip the '-' */
        flag++;

        /* Parse each character in the flag */
        while (*flag != '\0') {
            if (*flag == 'r') {
                recursive = 1;
            } else if (*flag == 'f') {
                force = 1;
            } else {
                kprintf("rm: invalid option -- '%c'\n", *flag);
                kprintf("Usage: rm [-rf] <file|directory>\n");
                return -1;
            }
            flag++;
        }

        arg_idx++;
    }

    /* Check if we have a file/directory argument */
    if (arg_idx >= argc) {
        kprintf("Usage: rm [-rf] <file|directory>\n");
        return -1;
    }

    /* Get the file/directory to remove and resolve path */
    const char *target = resolve_path(argv[arg_idx]);

    /* Try to remove as file first */
    ret = vfs_unlink(target);
    if (ret < 0) {
        /* If unlink failed, try rmdir if recursive flag is set */
        if (recursive) {
            ret = vfs_rmdir(target);
            if (ret < 0 && !force) {
                kprintf("rm: cannot remove '%s': Directory not empty or no such file\n", target);
                return -1;
            }
        } else if (!force) {
            kprintf("rm: cannot remove '%s': Is a directory (use -r)\n", target);
            return -1;
        }
    }

    if (ret == 0) {
        kprintf("Removed: %s\n", target);
    }

    return 0;
}

/**
 * cp - Copy file
 */
static int cmd_cp(int argc, char **argv)
{
    int src_fd, dst_fd;
    char buffer[512];
    ssize_t bytes_read, bytes_written;
    const char *src_path, *dst_path;

    if (argc < 3) {
        kprintf("Usage: cp <source> <destination>\n");
        return -1;
    }

    /* Resolve paths relative to cwd */
    src_path = resolve_path(argv[1]);
    dst_path = resolve_path(argv[2]);

    /* Open source file */
    src_fd = vfs_open(src_path, O_RDONLY, 0);
    if (src_fd < 0) {
        kprintf("cp: cannot open '%s': No such file\n", argv[1]);
        return -1;
    }

    /* Create destination file */
    dst_fd = vfs_open(dst_path, O_CREAT | O_WRONLY, 0644);
    if (dst_fd < 0) {
        kprintf("cp: cannot create '%s'\n", argv[2]);
        vfs_close(src_fd);
        return -1;
    }

    /* Copy data */
    while (1) {
        bytes_read = vfs_read(src_fd, buffer, sizeof(buffer));
        if (bytes_read <= 0) {
            break;
        }

        bytes_written = vfs_write(dst_fd, buffer, bytes_read);
        if (bytes_written < 0 || bytes_written != bytes_read) {
            kprintf("cp: write error\n");
            vfs_close(src_fd);
            vfs_close(dst_fd);
            return -1;
        }
    }

    kprintf("Copied: %s -> %s\n", argv[1], argv[2]);

    vfs_close(src_fd);
    vfs_close(dst_fd);
    return 0;
}

/**
 * mv - Move/rename file
 */
static int cmd_mv(int argc, char **argv)
{
    /* For now, implement as copy + delete */
    int ret;
    const char *src_path;

    if (argc < 3) {
        kprintf("Usage: mv <source> <destination>\n");
        return -1;
    }

    /* Copy file */
    char *cp_argv[] = {"cp", argv[1], argv[2]};
    ret = cmd_cp(3, cp_argv);
    if (ret < 0) {
        return -1;
    }

    /* Delete source - resolve path */
    src_path = resolve_path(argv[1]);
    ret = vfs_unlink(src_path);
    if (ret < 0) {
        kprintf("mv: cannot remove '%s' after copy\n", argv[1]);
        return -1;
    }

    kprintf("Moved: %s -> %s\n", argv[1], argv[2]);
    return 0;
}

/**
 * save - Save filesystem to persistent storage
 */
static int cmd_save(int argc, char **argv)
{
    vfs_filesystem_t *fs;
    int ret;

    (void)argc;
    (void)argv;

    kprintf("\nSaving filesystem to disk...\n");

    /* Get root filesystem */
    fs = vfs_get_root_fs();
    if (fs == NULL) {
        kprintf("[ERROR] Failed to get root filesystem\n");
        return -1;
    }

    /* Save filesystem to disk */
    ret = fs_save_to_disk(fs);
    if (ret < 0) {
        kprintf("[ERROR] Failed to save filesystem to disk\n");
        return -1;
    }

    /* Persist the command history alongside the FS. The FS save already
     * succeeded, so a history_save failure is logged and ignored here - it must
     * NOT turn this deliberate `save` into a failure. */
    if (history_save() == 0) {
        kprintf("Command history saved.\n");
    } else {
        kprintf("Command history not saved (history persistence unavailable).\n");
    }

    kprintf("Filesystem saved successfully!\n");
    kprintf("Changes will persist across reboots (stored on disk.img)\n\n");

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
    kprintf("Version: 1.0.0\n");
    kprintf("Architecture: AArch64 (ARMv8-A)\n");
    kprintf("Platform: QEMU virt (Cortex-A57)\n");
    kprintf("\n");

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
    const char *path;

    if (argc < 2) {
        kprintf("Usage: edit <filename>\n");
        kprintf("       vi <filename>\n");
        return -1;
    }

    /* Resolve path relative to cwd */
    path = resolve_path(argv[1]);

    /* Run the editor */
    editor_run(path);

    return 0;
}

/**
 * history - Show command history
 */
static int cmd_history(int argc, char **argv)
{
    int count = (history_count < HISTORY_SIZE) ? history_count : HISTORY_SIZE;
    int i;

    (void)argc;
    (void)argv;

    if (count == 0) {
        kprintf("No commands in history.\n");
        return 0;
    }

    kprintf("\nCommand History:\n");
    for (i = count - 1; i >= 0; i--) {
        const char *cmd = history_get(i);
        if (cmd != NULL) {
            kprintf("  %3d  %s\n", count - i, cmd);
        }
    }
    kprintf("\n");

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
    int fd;
    unsigned char buffer[16];
    ssize_t bytes_read;
    size_t offset = 0;
    const char *path;
    int i;

    if (argc < 2) {
        kprintf("Usage: hexdump <filename>\n");
        return -1;
    }

    path = resolve_path(argv[1]);

    fd = vfs_open(path, O_RDONLY, 0);
    if (fd < 0) {
        kprintf(ANSI_RED "hexdump: cannot open '%s': No such file" ANSI_RESET "\n", argv[1]);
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

        /* Limit output to prevent flooding */
        if (offset >= 512) {
            kprintf("... (truncated at 512 bytes, file may be larger)\n");
            break;
        }
    }

    kprintf("\nTotal: %u bytes\n\n", (unsigned int)offset);

    vfs_close(fd);
    return 0;
}

/**
 * write - Write text to file
 */
static int cmd_write(int argc, char **argv)
{
    int fd;
    const char *path;
    int i;

    if (argc < 3) {
        kprintf("Usage: write <filename> <text...>\n");
        kprintf("       Creates file and writes text to it\n");
        return -1;
    }

    path = resolve_path(argv[1]);

    fd = vfs_open(path, O_CREAT | O_WRONLY, 0644);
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
    int fd;
    char buffer[512];
    char line[256];
    ssize_t bytes_read;
    const char *path;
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

    path = resolve_path(argv[2]);

    fd = vfs_open(path, O_RDONLY, 0);
    if (fd < 0) {
        kprintf(ANSI_RED "grep: cannot open '%s': No such file" ANSI_RESET "\n", argv[2]);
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
 * exit - Exit shell
 */
static int cmd_exit(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    kprintf("\nExiting shell...\n");
    kprintf("System halted.\n");
    kprintf("\nPress Ctrl+A then X to exit QEMU\n");

    /* Halt in infinite loop */
    while (1) {
        __asm__ volatile("wfi");
    }

    return 0;
}

/**
 * startx - Start graphical desktop environment
 */
static int cmd_startx(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    kprintf("\nStarting graphical desktop environment...\n");

    /* Initialize GUI if not already initialized */
    if (gui_init() == 0) {
        /* Run GUI - this will block until user exits */
        gui_run();

        /* GUI exited, return to shell */
        kprintf("\nReturned to text shell.\n");
        kprintf("Type 'startx' to launch GUI again, or 'help' for commands.\n\n");
    } else {
        kprintf(ANSI_RED "Error: Failed to initialize GUI." ANSI_RESET "\n");
        kprintf("Make sure you're running with graphical display support:\n");
        kprintf("  make run-ramfb   (recommended)\n");
        kprintf("  make run-virtio\n");
    }

    return 0;
}

/**
 * exec - Load and run a static ELF64 at EL0.
 *
 * Resolves the path argument and hands it to elf_exec_file (the same loader the
 * boot path uses). The loader logs "exec: loaded ..." / "exec: ... returned"
 * itself, so on success this prints nothing extra; on a negative return it
 * reports the failure (the loader already logged the specific reason). The EL0
 * program runs synchronously to completion, then the prompt returns.
 */
static int cmd_run_elf(int argc, char **argv)
{
    if (argc < 2) {
        kprintf("Usage: exec <path>\n");
        return -1;
    }

    const char *path = resolve_path(argv[1]);
    int ret = elf_exec_file(path);
    if (ret < 0) {
        kprintf("exec: %s: failed to load (%d)\n", argv[1], ret);
        return -1;
    }

    return 0;
}

/**
 * kill - Set the kill flag on a registered process by PID.
 *
 * Parses a decimal PID (no libc strtoull; rejects non-digit input) and calls
 * process_kill, which sets kill_requested on the matching registry PCB. The flag
 * is honored at the target's next EL0 syscall boundary (a registered
 * process is reaped at its next svc, not preemptively from a second prompt).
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
        /* Reject before the accumulate would wrap uint64_t (no UINT64_MAX in
         * this tree, so the ((uint64_t)-1) idiom the editor guards use). A
         * wrapped pid could collide with a real registered pid. */
        if (pid > (((uint64_t)-1) - 9) / 10) {
            kprintf("kill: pid '%s' out of range\n", argv[1]);
            return -1;
        }
        pid = pid * 10 + (uint64_t)(*c - '0');
    }

    int ret = process_kill(pid);
    if (ret == 0) {
        kprintf("kill: signaled pid %u\n", (uint32_t)pid);
        return 0;
    }

    kprintf("kill: no process with pid %u\n", (uint32_t)pid);
    return -1;
}

/**
 * ping - Send one ICMP echo to an IPv4 host and print the bounded result.
 *
 * Parses a dotted-quad (four 0-255 octets split on '.', no DNS/hostname) the
 * way cmd_kill parses a pid: digit-only fields, range-guarded, malformed input
 * rejected with an invalid-ip message and -1. With no argument it defaults to
 * the slirp gateway 10.0.2.2 (the demo target; only 10.0.2.2 is guaranteed to
 * reply in this build - any other parse-valid address may legitimately time
 * out, which is fine).
 *
 * The bound lives entirely inside net_ping (a uptime-ms deadline in production,
 * a spin-count under TEST_BUILD), so this command does NO waiting itself: it
 * calls net_ping once and prints reply/timeout/no-device. It NEVER loops or
 * hangs the prompt.
 */
static int cmd_ping(int argc, char **argv)
{
    uint8_t ip[IP_ADDR_LEN] = { GW_IP_0, GW_IP_1, GW_IP_2, GW_IP_3 };

    if (argc >= 2) {
        /* Parse exactly four octets split on '.', each digit-only and 0-255.
         * Reject non-digits, an octet > 255, and a wrong dot count (missing or
         * extra) - the cmd_kill range-guard idiom adapted to four fields, so a
         * malformed arg can never produce a wrong address or overflow. */
        const char *c = argv[1];
        int octet_idx = 0;
        for (;;) {
            if (*c < '0' || *c > '9') {
                kprintf("ping: invalid ip '%s'\n", argv[1]);
                return -1;
            }
            uint32_t octet = 0;
            while (*c >= '0' && *c <= '9') {
                octet = octet * 10 + (uint32_t)(*c - '0');
                if (octet > 255) {
                    kprintf("ping: invalid ip '%s'\n", argv[1]);
                    return -1;
                }
                c++;
            }
            if (octet_idx >= IP_ADDR_LEN) {
                kprintf("ping: invalid ip '%s'\n", argv[1]);
                return -1;
            }
            ip[octet_idx++] = (uint8_t)octet;

            if (*c == '\0') {
                break;
            }
            if (*c != '.') {
                kprintf("ping: invalid ip '%s'\n", argv[1]);
                return -1;
            }
            c++;        /* step over the dot to the next octet */
        }
        if (octet_idx != IP_ADDR_LEN) {
            kprintf("ping: invalid ip '%s'\n", argv[1]);
            return -1;
        }
    }

    if (!virtio_net_available()) {
        kprintf("ping: no network device\n");
        return -1;
    }

    /* net_ping resolves the next hop, sends one echo, and bounded-polls for the
     * matching reply. It is bounded internally; we never wait here. */
    int rc = net_ping(ip);
    if (rc == 0) {
        kprintf("reply from %u.%u.%u.%u\n",
                (uint32_t)ip[0], (uint32_t)ip[1], (uint32_t)ip[2], (uint32_t)ip[3]);
    } else {
        kprintf("ping %u.%u.%u.%u: timeout\n",
                (uint32_t)ip[0], (uint32_t)ip[1], (uint32_t)ip[2], (uint32_t)ip[3]);
    }
    return rc;
}

/* ============================================================================
 * End of shell.c
 * ============================================================================ */
