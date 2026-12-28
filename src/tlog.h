/* tlog.h - the time log: a text file that is only added to */
#ifndef DCB_TLOG_H
#define DCB_TLOG_H

#include "util.h"
#include "when.h"

#define TLOG_VERSION 1
#define KEY_MAX      24 /* SPARK-42: a project of 10, a dash and 9 digits */

typedef struct {
    char key[KEY_MAX];
    char uid[9]; /* "" if the log does not tell */
} tref_t;

enum { R_START, R_STOP, R_SET, R_DROP, R_MOVE };

typedef struct {
    int    kind;
    when_t at, from, to;
    char   id[9];
    tref_t task;
    char   was[33], is[33]; /* columns of a move */
    const char *note;       /* in the line, not ended with NUL */
    size_t nnote;
} rec_t;

/* 1 and the record, 0 for an empty line or a comment, or -1. */
int  rec_parse(const char *s, size_t n, rec_t *r);
void rec_fmt(sbuf_t *out, const rec_t *r); /* a line with its end */

typedef struct {
    char   id[9];
    tref_t task;
    when_t from, to;
    int    open, dropped;
    char  *note;
    int    line; /* of the last record about it */
    int    item; /* the task in a board; -1 if there is none. board.c sets it */
} entry_t;

typedef struct {
    when_t at;
    tref_t task;
    char   was[33], is[33];
} move_t;

typedef struct {
    int         line;
    const char *why;
} badline_t;

typedef struct {
    int        version; /* 0 if the first line does not tell */
    char       id[9];   /* of the log; "" likewise */
    entry_t   *entry;
    int        nentry, centry;
    move_t    *move;
    int        nmove, cmove;
    badline_t *bad;
    int        nbad, cbad;
} tlog_t;

void tlog_parse(tlog_t *l, const char *p, size_t n);
void tlog_free(tlog_t *l);

/* SPARK-42 or SPARK-42/9c1f02ab. 1 if so. */
int ref_parse(const char *s, size_t n, tref_t *r);
/* The parts of a key: 1 if it is one. project has room for 11. */
int key_split(const char *s, size_t n, char *project, int *num);
int project_valid(const char *s, size_t n); /* [A-Z][A-Z0-9]{1,9} */

#endif
