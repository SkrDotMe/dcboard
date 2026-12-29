/* me.h - the user's own settings, where the board is, and the log of this machine */
#ifndef DCB_ME_H
#define DCB_ME_H

#include "board.h"

typedef struct {
    char config[4096]; /* the file; "" if there is no home */
    char board[4096];  /* the setting */
    char log[128];
    char editor[256]; /* "" if not told */
    int  day_secs, done_days;
    int  auto_clock; /* a card that comes to a clock column starts it */
    int  mouse; /* -1 = as in the settings that the dc programs share */
    int  day_start; /* minutes after midnight */
    int  away, long_entry; /* seconds before a question, 0 = never */
} me_t;

void me_load(me_t *m);

/* Where the board is (DESIGN.md, chapter 3). 1 = a place that somebody named or
 * a .dcboard, 0 = the default one, -1 = there is no home. */
int me_board(const me_t *m, const char *option, char *out, size_t size);

/* ~/.local/state/dcboard as a descriptor; it is made if make is 1. -1 and errno. */
int me_state(int make);

/* Locks what an action changes: the state directory first, if clock is 1, and then
 * the board. 0, or -1 and what to tell. A board that is not there is no error here. */
int  me_lock(const char *dir, int clock, int lock[2], char *msg, size_t size);
void me_unlock(int lock[2]);

/* The log of this machine in b->who, or -1. */
int me_own(const board_t *b);

/* The path in the board of the log that this machine adds to; it is made if there
 * is none yet. Needs the lock. 0, or -1 and errno. */
int me_log(const me_t *m, const board_t *b, char *out, size_t size);

#endif
