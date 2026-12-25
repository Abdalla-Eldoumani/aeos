/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/string.h
 * Description: String utility functions
 * ============================================================================ */

#ifndef AEOS_STRING_H
#define AEOS_STRING_H

#include <stdarg.h>
#include <aeos/types.h>

/**
 * Get length of string
 */
size_t strlen(const char *str);

/**
 * Compare two strings
 * @return 0 if equal, <0 if s1 < s2, >0 if s1 > s2
 */
int strcmp(const char *s1, const char *s2);

/**
 * Compare up to n characters of two strings
 */
int strncmp(const char *s1, const char *s2, size_t n);

/**
 * Copy string (UNSAFE - no bounds checking)
 */
char *strcpy(char *dest, const char *src);

/**
 * Copy up to n characters from string
 */
char *strncpy(char *dest, const char *src, size_t n);

/**
 * Concatenate strings (UNSAFE - no bounds checking)
 */
char *strcat(char *dest, const char *src);

/**
 * Concatenate up to n characters
 */
char *strncat(char *dest, const char *src, size_t n);

/**
 * Find first occurrence of character in string
 */
char *strchr(const char *str, int c);

/**
 * Find last occurrence of character in string
 */
char *strrchr(const char *str, int c);

/**
 * Find first occurrence of substring in string
 */
char *strstr(const char *haystack, const char *needle);

/**
 * Tokenize string (reentrant version)
 */
char *strtok_r(char *str, const char *delim, char **saveptr);

/**
 * Copy memory
 */
void *memcpy(void *dest, const void *src, size_t n);

/**
 * Set memory to value
 */
void *memset(void *dest, int c, size_t n);

/**
 * Compare memory
 */
int memcmp(const void *s1, const void *s2, size_t n);

/**
 * Move memory (handles overlapping regions)
 */
void *memmove(void *dest, const void *src, size_t n);

/**
 * The formatter behind kprintf, klog and snprintf. Calls put(c, arg) for every
 * character and returns how many there were.
 *
 * %d %i %u %x %X %p %s %c %%, with the flags - and 0, a width, a precision for
 * %s, and l or ll for 64-bit numbers.
 */
typedef void (*format_put_fn)(char c, void *arg);
int vformat(format_put_fn put, void *arg, const char *fmt, va_list args);

/**
 * Format into buf, which always ends up terminated. Returns the length of what
 * fitted.
 */
int snprintf(char *buf, size_t size, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
int vsnprintf(char *buf, size_t size, const char *fmt, va_list args)
    __attribute__((format(printf, 3, 0)));

#endif /* AEOS_STRING_H */
