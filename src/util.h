/* util.h - small helpers shared by all modules */
#ifndef DCB_UTIL_H
#define DCB_UTIL_H

#include <stddef.h>
#include <stdint.h>

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

/* These end the program if memory runs out: there is nothing sensible to do
 * then, and files are only ever replaced whole. */
void *xrealloc(void *p, size_t n);
void *xcalloc(size_t n, size_t size);
char *xstrndup(const char *s, size_t n);

/* Makes room for one more in an array that grows. */
#define GROW(a, n, cap)                                                        \
    do {                                                                       \
        if ((n) == (cap)) {                                                    \
            (cap) = (cap) ? (cap) * 2 : 16;                                    \
            (a) = xrealloc((a), (size_t)(cap) * sizeof *(a));                  \
        }                                                                      \
    } while (0)

/* growable byte string; p is always ended with a NUL after the first put */
typedef struct {
    char  *p;
    size_t len, cap;
} sbuf_t;

void sb_put(sbuf_t *s, const char *p, size_t n);
void sb_str(sbuf_t *s, const char *z);
void sb_fmt(sbuf_t *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void sb_free(sbuf_t *s);

/* From a string to a number; the keys are copied. */
typedef struct {
    struct map_slot { char *key; int val; } *slot;
    size_t n, cap;
} map_t;

int  map_get(const map_t *m, const char *key, int none);
void map_set(map_t *m, const char *key, int val);
void map_free(map_t *m);

uint32_t hash_str(const char *s);

/* The next line of p[0..n) from *pos: its bytes without the end of line are
 * [*a, *b), and *pos moves over it. 0 when there are no more. */
int next_line(const char *p, size_t n, size_t *pos, size_t *a, size_t *b);

/* "key = value" on the line p[a..b). 1 if it is such; a long value is cut. */
int setting(const char *p, size_t a, size_t b, char *key, size_t nkey, char *val, size_t nval);

#endif
