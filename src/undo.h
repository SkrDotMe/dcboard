/* undo.h - what one action did, and taking it back (DESIGN.md, chapter 7.3) */
#ifndef DCB_UNDO_H
#define DCB_UNDO_H

#include "tlog.h"

enum { DID_FILE, DID_NEW, DID_TRASH, DID_ENTRY, DID_MOVE };

typedef struct {
    int     kind;
    char   *dir;         /* the board, for entries; NULL = the one that is open */
    char   *path;        /* of the task */
    sbuf_t  old, new;    /* its bytes before and after */
    entry_t was, is;     /* an entry before and after; dropped = there was none */
    tref_t  task;        /* a move */
    char    from[33], to[33];
} step_t;

/* One action. board.c, clock.c and act.c write their steps here, if the board
 * has a place for them. */
typedef struct {
    char    what[96];
    step_t *step;
    int     n, cap;
} deed_t;

void deed_file(deed_t *d, int kind, const char *path, const char *old, size_t nold, const char *p,
               size_t n);
void deed_entry(deed_t *d, const char *dir, const entry_t *was, const entry_t *is);
void deed_move(deed_t *d, const tref_t *task, const char *from, const char *to);
void deed_free(deed_t *d);

/* The actions of a session: [0, at) can be undone and [at, n) redone. */
enum { UNDO_MAX = 100 };
typedef struct {
    deed_t v[UNDO_MAX];
    int    n, at;
} undo_t;

void undo_push(undo_t *u, deed_t *d); /* takes what is in d */
void undo_free(undo_t *u);

struct board;
/* Undoes (back = 1) or redoes one action. The locks are held and the board was
 * read after that; it has to be read again. 1, 0 if there is nothing to do, or
 * -1; msg tells what was done or why not. Nothing is changed if anything that the
 * action changed has been changed by others since. */
int undo_go(undo_t *u, struct board *b, int back, char *msg, size_t size);

#endif
