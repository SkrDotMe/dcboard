/* board.h - a board in memory: projects, tasks, time, and what is wrong */
#ifndef DCB_BOARD_H
#define DCB_BOARD_H

#include "store.h"
#include "task.h"
#include "tlog.h"
#include "undo.h"

#define MAX_COLS 12

typedef struct {
    char id[33];
    char title[64];
    int  limit;  /* 0 = none */
    int  clock;  /* the clock runs here */
    int  done;
} col_t;

typedef struct {
    char  key[11];
    char  name[96];
    col_t col[MAX_COLS];
    int   ncol;
    int   color; /* 1-8 */
    int   top;   /* the highest number that has been used */
} project_t;

typedef struct {
    int     prj, num;
    char    key[KEY_MAX];
    task_t  t;
    int     col;      /* -1 if the status is not a column */
    int64_t secs;     /* time recorded */
    int     running;  /* a clock runs for it */
    int64_t estimate; /* in seconds, 0 if none */
} item_t;

typedef struct {
    char   name[256]; /* without .log */
    tlog_t l;
} person_t;

/* An error keeps something from working; a note is only good to know. */
typedef struct {
    int  error;
    char where[320]; /* a file of the board, or a line of it */
    char what[200];
} problem_t;

typedef struct board {
    char       dir[4096];
    int        fd;
    project_t *prj;
    int        nprj, cprj;
    item_t    *item; /* by project, column and rank */
    int        nitem, citem;
    person_t  *who;
    int        nwho, cwho;
    problem_t *bad;
    int        nbad, cbad;
    int64_t    now;
    int        today;
    int        day_secs; /* of 1d in an estimate */
    deed_t    *deed;     /* where changes are written down for undo, or NULL */
} board_t;

/* Reads everything. 0, or -1 and errno if there is no board. Problems of single
 * files are in bad. Nothing is written. */
int  board_open(board_t *b, const char *dir, int64_t now, int day_secs);
void board_close(board_t *b);

int board_project(const board_t *b, const char *key); /* or -1; case does not matter */
int board_item(const board_t *b, const char *key);    /* or -1 */
int board_col(const project_t *p, const char *name);  /* id, title or the beginning of one */
int board_count(const board_t *b, int prj, int col);

/* Finds what only the check command wants to know: doubles, overlaps, files that
 * were left behind. */
void board_check(board_t *b);

/* 1 if the task has all the words (DESIGN.md, chapter 9.7). text is the whole
 * file, or NULL. A word that means nothing gives -1. */
int board_match(const board_t *b, const item_t *it, char *const *word, int n, const char *text,
                size_t ntext);

void board_path(const board_t *b, const item_t *it, char *out, size_t size);

/* ---- changes; the caller holds the lock and has read the board after it */

/* Fields with their new values, as they are in the file. */
typedef struct {
    const char *key;
    char        value[RANK_MAX + 1];
    const char *text; /* a longer one instead, or NULL */
} change_t;

/* Reads the file again and changes the fields. 0, or -1 and errno. */
int board_change(board_t *b, const item_t *it, const change_t *c, int n);
/* Ticks or clears the n:th item of the checklist, if it is still marked as was. */
int board_tick(board_t *b, const item_t *it, int nth, int was);

/* A rank for a task in a column, before the first one or after the last one.
 * If there is no room the whole column gets new ranks. skip is not counted.
 * Returns 0, or -1 and errno. */
/* A rank for the task item right after (or before) another one in its column. */
int board_rank_beside(board_t *b, int item, int other, int after, char out[RANK_MAX + 1]);
int board_rank(board_t *b, int prj, int col, int top, int skip, char out[RANK_MAX + 1]);

#endif
