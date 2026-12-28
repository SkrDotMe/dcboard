/* util.c - small helpers */
#include "util.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void no_memory(void)
{
    fputs("dcboard: out of memory\n", stderr);
    _Exit(1);
}

void *xrealloc(void *p, size_t n)
{
    void *q = realloc(p, n ? n : 1);
    if (!q)
        no_memory();
    return q;
}

void *xcalloc(size_t n, size_t size)
{
    void *q = calloc(n ? n : 1, size ? size : 1);
    if (!q)
        no_memory();
    return q;
}

char *xstrndup(const char *s, size_t n)
{
    char *q = xrealloc(NULL, n + 1);
    if (n)
        memcpy(q, s, n);
    q[n] = '\0';
    return q;
}

void sb_put(sbuf_t *s, const char *p, size_t n)
{
    if (s->len + n + 1 > s->cap) {
        size_t nc = s->cap ? s->cap : 256;
        while (nc < s->len + n + 1)
            nc *= 2;
        s->p = xrealloc(s->p, nc);
        s->cap = nc;
    }
    if (n)
        memcpy(s->p + s->len, p, n);
    s->len += n;
    s->p[s->len] = '\0';
}

void sb_str(sbuf_t *s, const char *z) { sb_put(s, z, strlen(z)); }

void sb_fmt(sbuf_t *s, const char *fmt, ...)
{
    char    small[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(small, sizeof small, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    if ((size_t)n < sizeof small) {
        sb_put(s, small, (size_t)n);
        return;
    }
    char *big = xrealloc(NULL, (size_t)n + 1);
    va_start(ap, fmt);
    vsnprintf(big, (size_t)n + 1, fmt, ap);
    va_end(ap);
    sb_put(s, big, (size_t)n);
    free(big);
}

void sb_free(sbuf_t *s)
{
    free(s->p);
    *s = (sbuf_t){0};
}

uint32_t hash_str(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; s++)
        h = (h ^ (unsigned char)*s) * 16777619u;
    return h ^ h >> 15;
}

static struct map_slot *map_find(const map_t *m, const char *key)
{
    size_t i = hash_str(key) & (m->cap - 1);
    while (m->slot[i].key && strcmp(m->slot[i].key, key))
        i = (i + 1) & (m->cap - 1);
    return &m->slot[i];
}

int map_get(const map_t *m, const char *key, int none)
{
    if (!m->cap)
        return none;
    struct map_slot *s = map_find(m, key);
    return s->key ? s->val : none;
}

void map_set(map_t *m, const char *key, int val)
{
    if (m->n * 2 >= m->cap) {
        map_t big = {.cap = m->cap ? m->cap * 2 : 64, .n = m->n};
        big.slot = xcalloc(big.cap, sizeof *big.slot);
        for (size_t i = 0; i < m->cap; i++)
            if (m->slot[i].key)
                *map_find(&big, m->slot[i].key) = m->slot[i];
        free(m->slot);
        *m = big;
    }
    struct map_slot *s = map_find(m, key);
    if (!s->key) {
        s->key = xstrndup(key, strlen(key));
        m->n++;
    }
    s->val = val;
}

void map_free(map_t *m)
{
    for (size_t i = 0; i < m->cap; i++)
        free(m->slot[i].key);
    free(m->slot);
    *m = (map_t){0};
}

int next_line(const char *p, size_t n, size_t *pos, size_t *a, size_t *b)
{
    if (*pos >= n)
        return 0;
    const char *lf = memchr(p + *pos, '\n', n - *pos);
    *a = *pos;
    *b = lf ? (size_t)(lf - p) : n;
    *pos = lf ? *b + 1 : n;
    if (*b > *a && p[*b - 1] == '\r')
        --*b;
    return 1;
}

/* The value of "key = value" on one line. 1 if the line is such. */
int setting(const char *p, size_t a, size_t b, char *key, size_t nkey, char *val, size_t nval)
{
    const char *eq = b > a ? memchr(p + a, '=', b - a) : NULL;
    if (!eq || p[a] == '#')
        return 0;
    size_t e = (size_t)(eq - p), v = e + 1;
    while (a < e && (p[a] == ' ' || p[a] == '\t'))
        a++;
    while (e > a && (p[e - 1] == ' ' || p[e - 1] == '\t'))
        e--;
    while (v < b && (p[v] == ' ' || p[v] == '\t'))
        v++;
    while (b > v && (p[b - 1] == ' ' || p[b - 1] == '\t'))
        b--;
    if (e == a || e - a >= nkey)
        return 0;
    memcpy(key, p + a, e - a);
    key[e - a] = '\0';
    if (b - v >= nval) /* do not cut a character in two */
        for (b = v + nval - 1; b > v && ((unsigned char)p[b] & 0xc0) == 0x80; b--)
            ;
    memcpy(val, p + v, b - v);
    val[b - v] = '\0';
    return 1;
}
