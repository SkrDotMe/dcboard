/* clock.h - the clock (DESIGN.md, chapter 6). It is an entry in the log that has
 * no end yet; no program has to run for it. */
#ifndef DCB_CLOCK_H
#define DCB_CLOCK_H

#include "away.h"
#include "me.h"

/* The file now: the clock of this machine, for quick reading. */
typedef struct {
    char    board[4096]; /* "" if no clock runs */
    char    log[300];
    tref_t  task;
    char    title[256];
    char    entry[9];
    int     color;
    when_t  from;
    sense_t seen; /* when the user last knew that it was right; wall is 0 if not told */
} now_t;

int now_read(now_t *w); /* 1 if there is one */

/* What an action did to the clock. */
typedef struct {
    int     stopped, started;
    tref_t  was, is;
    int64_t secs; /* of the entry that ended */
} tick_t;

enum { CLOCK_LEAVE = -1, CLOCK_STOP = -2 }; /* or the number of a task to start for */

/* Starts or stops, and writes one more record (or NULL) in the same step. The
 * locks of the state directory and of the board are held, in this order. at is
 * the end of what runs. Returns 0, or -1 and errno; *late tells that the log was
 * written but the file now was not. */
int clock_do(board_t *b, const me_t *m, int what, int64_t at, const char *note, const rec_t *also,
             tick_t *k, int *late);

/* Writes the file now from what the log says. right = the user has just told that the
 * clock is as it has to be, so what was before is not asked again. 0, or -1 and errno. */
int clock_sync(const board_t *b, int right);

/* The open entry of this machine in a board, or NULL. */
const entry_t *clock_open(const board_t *b);

/* The clock that runs on any board, seen from the log. dir is the board to look
 * at if there is no file now. 1 and *w, or 0. Writes nothing and needs no lock. */
int clock_status(const char *dir, int64_t now, now_t *w);

#endif
