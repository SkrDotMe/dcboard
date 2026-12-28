/* task.h - one task: the bytes of its file, understood and changed. No files
 * are touched here. */
#ifndef DCB_TASK_H
#define DCB_TASK_H

#include "util.h"

#define TASK_MAX_FILE (1 << 20)
#define RANK_MAX      32

enum { PRIO_LOW, PRIO_NORMAL, PRIO_HIGH, PRIO_URGENT, PRIO_COUNT };
extern const char *const PRIO_NAME[PRIO_COUNT];
int prio_find(const char *name); /* or -1 */

typedef struct {
    char  *title;    /* never NULL */
    char  *status;   /* "" = the first column */
    char  *estimate; /* as it is written; "" if none */
    int    prio;
    char **tags;
    int    ntags;
    int    due, created, done; /* a day or NO_DAY */
    char   rank[RANK_MAX + 1]; /* "" if none */
    char   uid[9];             /* "" if none */
    int    checks, checked;    /* items of the checklist */
    size_t body;               /* where the text begins */
    char   err[96];            /* why the file cannot be understood, or "" */
    char   warn[96];           /* a field that is passed over, or "" */
} task_t;

void task_parse(task_t *t, const char *p, size_t n);
void task_free(task_t *t);

/* Puts in out the file p[0..n) with one field changed; everything else stays
 * byte for byte. The value is written as it is: use task_quote for a title.
 * 0, or -1 if the file has no front matter. */
int  task_set(sbuf_t *out, const char *p, size_t n, const char *key, const char *value);
void task_quote(sbuf_t *out, const char *s); /* quotes only if YAML needs them */

/* One line of the text: 1 if it is an item of a checklist. The mark is at *at,
 * and what it says begins at *text. */
int task_check_line(const char *s, size_t n, size_t *at, size_t *text);

/* The n:th item (from 0) of the checklist of a file: 1, and where its mark is. */
int task_check_at(const char *p, size_t n, int nth, size_t *mark);

int id_valid(const char *s, size_t n, size_t max); /* [a-z0-9-]+ */
int uid_valid(const char *s, size_t n);            /* 8 hexadecimal digits */

/* The order in a column (DESIGN.md, chapter 4). */
int  rank_valid(const char *s);
/* A rank between a and b; NULL is the end of the column. 0, or -1 if there is
 * none that is short enough, or if a is not before b. */
int  rank_between(const char *a, const char *b, char out[RANK_MAX + 1]);
void rank_even(int i, int n, char out[RANK_MAX + 1]); /* the i:th of n, evenly apart */

#endif
