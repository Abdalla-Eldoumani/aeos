/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/lib/string.c
 * Description: String utility functions implementation
 * ============================================================================ */

#include <aeos/string.h>
#include <aeos/types.h>

/**
 * Get length of string
 */
size_t strlen(const char *str)
{
    size_t len = 0;

    if (str == NULL) {
        return 0;
    }

    while (str[len] != '\0') {
        len++;
    }

    return len;
}

/**
 * Compare two strings
 */
int strcmp(const char *s1, const char *s2)
{
    if (s1 == NULL || s2 == NULL) {
        return (s1 == s2) ? 0 : (s1 == NULL ? -1 : 1);
    }

    while (*s1 && (*s1 == *s2)) {
        s1++;
        s2++;
    }

    return *(unsigned char *)s1 - *(unsigned char *)s2;
}

/**
 * Compare up to n characters
 */
int strncmp(const char *s1, const char *s2, size_t n)
{
    if (s1 == NULL || s2 == NULL || n == 0) {
        return 0;
    }

    while (n > 0 && *s1 && (*s1 == *s2)) {
        s1++;
        s2++;
        n--;
    }

    if (n == 0) {
        return 0;
    }

    return *(unsigned char *)s1 - *(unsigned char *)s2;
}

/**
 * Copy string
 */
char *strcpy(char *dest, const char *src)
{
    char *d = dest;

    if (dest == NULL || src == NULL) {
        return dest;
    }

    while ((*d++ = *src++) != '\0') {
        /* Copy until null terminator */
    }

    return dest;
}

/**
 * Copy up to n characters
 */
char *strncpy(char *dest, const char *src, size_t n)
{
    size_t i;

    if (dest == NULL || src == NULL) {
        return dest;
    }

    for (i = 0; i < n && src[i] != '\0'; i++) {
        dest[i] = src[i];
    }

    /* Pad with nulls if src is shorter than n */
    for (; i < n; i++) {
        dest[i] = '\0';
    }

    return dest;
}

/**
 * Concatenate strings
 */
char *strcat(char *dest, const char *src)
{
    char *d = dest;

    if (dest == NULL || src == NULL) {
        return dest;
    }

    /* Find end of dest */
    while (*d != '\0') {
        d++;
    }

    /* Copy src to end of dest */
    while ((*d++ = *src++) != '\0') {
        /* Copy until null terminator */
    }

    return dest;
}

/**
 * Concatenate up to n characters
 */
char *strncat(char *dest, const char *src, size_t n)
{
    char *d = dest;
    size_t i;

    if (dest == NULL || src == NULL) {
        return dest;
    }

    /* Find end of dest */
    while (*d != '\0') {
        d++;
    }

    /* Copy up to n characters from src */
    for (i = 0; i < n && src[i] != '\0'; i++) {
        d[i] = src[i];
    }

    /* Null terminate */
    d[i] = '\0';

    return dest;
}

/**
 * Find first occurrence of character
 */
char *strchr(const char *str, int c)
{
    if (str == NULL) {
        return NULL;
    }

    while (*str != '\0') {
        if (*str == (char)c) {
            return (char *)str;
        }
        str++;
    }

    /* Check for null terminator match */
    if ((char)c == '\0') {
        return (char *)str;
    }

    return NULL;
}

/**
 * Find last occurrence of character
 */
char *strrchr(const char *str, int c)
{
    const char *last = NULL;

    if (str == NULL) {
        return NULL;
    }

    while (*str != '\0') {
        if (*str == (char)c) {
            last = str;
        }
        str++;
    }

    /* Check for null terminator match */
    if ((char)c == '\0') {
        return (char *)str;
    }

    return (char *)last;
}

/**
 * Find first occurrence of substring
 */
char *strstr(const char *haystack, const char *needle)
{
    size_t needle_len;
    size_t i;

    if (haystack == NULL || needle == NULL) {
        return NULL;
    }

    /* Empty needle matches at beginning */
    if (*needle == '\0') {
        return (char *)haystack;
    }

    needle_len = strlen(needle);

    while (*haystack != '\0') {
        /* Check if this position matches */
        for (i = 0; i < needle_len; i++) {
            if (haystack[i] != needle[i]) {
                break;
            }
        }

        /* Found match */
        if (i == needle_len) {
            return (char *)haystack;
        }

        haystack++;
    }

    return NULL;
}

/**
 * Tokenize string (reentrant version)
 */
char *strtok_r(char *str, const char *delim, char **saveptr)
{
    char *token;

    if (str != NULL) {
        *saveptr = str;
    }

    if (*saveptr == NULL) {
        return NULL;
    }

    /* Skip leading delimiters */
    while (**saveptr != '\0' && strchr(delim, **saveptr) != NULL) {
        (*saveptr)++;
    }

    if (**saveptr == '\0') {
        return NULL;
    }

    /* Start of token */
    token = *saveptr;

    /* Find end of token */
    while (**saveptr != '\0' && strchr(delim, **saveptr) == NULL) {
        (*saveptr)++;
    }

    /* Null-terminate token and advance saveptr */
    if (**saveptr != '\0') {
        **saveptr = '\0';
        (*saveptr)++;
    }

    return token;
}

/**
 * Copy memory
 */
void *memcpy(void *dest, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;
    size_t i;

    if (dest == NULL || src == NULL) {
        return dest;
    }

    for (i = 0; i < n; i++) {
        d[i] = s[i];
    }

    return dest;
}

/**
 * Set memory to value
 */
void *memset(void *dest, int c, size_t n)
{
    unsigned char *d = (unsigned char *)dest;
    size_t i;

    if (dest == NULL) {
        return dest;
    }

    for (i = 0; i < n; i++) {
        d[i] = (unsigned char)c;
    }

    return dest;
}

/**
 * Compare memory
 */
int memcmp(const void *s1, const void *s2, size_t n)
{
    const unsigned char *p1 = (const unsigned char *)s1;
    const unsigned char *p2 = (const unsigned char *)s2;
    size_t i;

    if (s1 == NULL || s2 == NULL) {
        return 0;
    }

    for (i = 0; i < n; i++) {
        if (p1[i] != p2[i]) {
            return p1[i] - p2[i];
        }
    }

    return 0;
}

/**
 * Move memory (handles overlapping regions)
 */
void *memmove(void *dest, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;
    size_t i;

    if (dest == NULL || src == NULL || n == 0) {
        return dest;
    }

    if (d < s) {
        /* Copy forward */
        for (i = 0; i < n; i++) {
            d[i] = s[i];
        }
    } else {
        /* Copy backward */
        for (i = n; i > 0; i--) {
            d[i - 1] = s[i - 1];
        }
    }

    return dest;
}

/* Writes value into buf, which holds 20 digits, and returns how many it took. */
static int to_digits(char *buf, uint64_t value, uint32_t base, bool upper)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char reversed[20];
    int len = 0;

    do {
        reversed[len++] = digits[value % base];
        value /= base;
    } while (value != 0);

    for (int i = 0; i < len; i++) {
        buf[i] = reversed[len - 1 - i];
    }
    return len;
}

int vformat(format_put_fn put, void *arg, const char *fmt, va_list args)
{
    int count = 0;

    for (; *fmt != '\0'; fmt++) {
        if (*fmt != '%') {
            put(*fmt, arg);
            count++;
            continue;
        }
        fmt++;

        bool left = false;
        bool zeros = false;
        for (; *fmt == '-' || *fmt == '0'; fmt++) {
            if (*fmt == '-') {
                left = true;
            } else {
                zeros = true;
            }
        }

        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt++ - '0');
        }

        int precision = -1;
        if (*fmt == '.') {
            fmt++;
            precision = 0;
            while (*fmt >= '0' && *fmt <= '9') {
                precision = precision * 10 + (*fmt++ - '0');
            }
        }

        bool wide = false;      /* long is 64 bits here, so l and ll are the same */
        while (*fmt == 'l') {
            wide = true;
            fmt++;
        }

        char digits[20];
        const char *text = digits;
        const char *prefix = "";
        int len = 0;

        switch (*fmt) {
            case 'd':
            case 'i': {
                int64_t value = wide ? va_arg(args, int64_t) : va_arg(args, int32_t);
                if (value < 0) {
                    prefix = "-";
                }
                len = to_digits(digits, value < 0 ? -(uint64_t)value : (uint64_t)value, 10, false);
                break;
            }
            case 'u':
            case 'x':
            case 'X': {
                uint64_t value = wide ? va_arg(args, uint64_t) : va_arg(args, uint32_t);
                len = to_digits(digits, value, *fmt == 'u' ? 10 : 16, *fmt == 'X');
                break;
            }
            case 'p':
                prefix = "0x";
                zeros = true;
                width = 18;
                len = to_digits(digits, (uint64_t)va_arg(args, void *), 16, false);
                break;
            case 's':
                text = va_arg(args, const char *);
                if (text == NULL) {
                    text = "(null)";
                }
                while (len != precision && text[len] != '\0') {
                    len++;
                }
                zeros = false;
                break;
            case 'c':
                digits[0] = (char)va_arg(args, int);
                len = 1;
                zeros = false;
                break;
            case '%':
                digits[0] = '%';
                len = 1;
                break;
            case '\0':
                return count;
            default:            /* print what we don't know as it is */
                prefix = "%";
                text = fmt;
                len = 1;
                break;
        }

        int padding = width - len - (int)strlen(prefix);
        for (int i = 0; !left && !zeros && i < padding; i++) {
            put(' ', arg);
        }
        for (const char *p = prefix; *p != '\0'; p++) {
            put(*p, arg);
        }
        for (int i = 0; !left && zeros && i < padding; i++) {
            put('0', arg);
        }
        for (int i = 0; i < len; i++) {
            put(text[i], arg);
        }
        for (int i = 0; left && i < padding; i++) {
            put(' ', arg);
        }
        count += len + (int)strlen(prefix) + (padding > 0 ? padding : 0);
    }

    return count;
}

struct buffer {
    char *at;
    size_t room;        /* without the terminator */
};

static void put_in_buffer(char c, void *arg)
{
    struct buffer *b = arg;
    if (b->room > 0) {
        *b->at++ = c;
        b->room--;
    }
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list args)
{
    if (buf == NULL || size == 0) {
        return 0;
    }

    struct buffer b = { .at = buf, .room = size - 1 };
    vformat(put_in_buffer, &b, fmt, args);
    *b.at = '\0';
    return (int)(b.at - buf);
}

int snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list args;

    va_start(args, fmt);
    int length = vsnprintf(buf, size, fmt, args);
    va_end(args);
    return length;
}

/* ============================================================================
 * End of string.c
 * ============================================================================ */
