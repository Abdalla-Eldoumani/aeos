/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/shell.h
 * Description: Interactive shell interface
 * ============================================================================ */

#ifndef AEOS_SHELL_H
#define AEOS_SHELL_H

#include <aeos/types.h>

/* Longest command line, counting the terminator */
#define SHELL_MAX_LINE 256

/* The most words that fit in a line, with a space after each */
#define SHELL_MAX_ARGS (SHELL_MAX_LINE / 2)

/**
 * Read commands from the serial port and run them, for ever.
 */
void shell_run(void) __attribute__((noreturn));

/**
 * Read a line into buf, with backspace, and the history on up and down. Returns
 * its length.
 */
int shell_readline(char *buf, int maxlen);

/**
 * Split line at the spaces, in place.
 */
void shell_parse(char *line, int *argc, char **argv);

/**
 * Run one command. What it returns is 0 when it worked.
 */
int shell_execute(int argc, char **argv);

/**
 * Run a line, which can be several commands with | between them. The line is
 * cut up in place. The last command prints wherever kprintf printed before.
 */
void shell_run_line(char *line);

/**
 * For commands that can read from a pipe. Reads a line into buf and returns its
 * length, or -1 at the end.
 */
int shell_pipe_readline(char *buf, int max);
bool shell_has_pipe_input(void);

/**
 * The directory that paths without a leading / start from.
 */
const char *shell_cwd(void);

/**
 * The last 32 command lines. history_get(0) is the newest one, and it returns
 * NULL when there aren't that many.
 */
void history_add(const char *line);
const char *history_get(int back);

/**
 * Keep them in a file on the host, and get them back at boot.
 */
int history_save(void);
void history_load(void);

#endif /* AEOS_SHELL_H */

/* ============================================================================
 * End of shell.h
 * ============================================================================ */
