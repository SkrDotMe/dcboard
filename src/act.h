/* act.h - the actions that change a board. The commands and the screen use the
 * same ones, so they cannot behave differently. */
#ifndef DCB_ACT_H
#define DCB_ACT_H

#include "clock.h"

typedef struct {
    const char *title;
    const char *status; /* id of a column */
    int         prio;
    char *const *tag;
    int         ntag;
    int         due;      /* or NO_DAY */
    const char *estimate; /* or NULL */
} new_t;

/* Each takes a board that was read under the lock. They return 0, or -1 and what
 * to tell the user in msg. */
int act_project(board_t *b, const char *key, const char *name, char *msg, size_t size);
int act_add(board_t *b, int prj, const new_t *n, char key[KEY_MAX], char *msg, size_t size);
/* place: -1 to the bottom, 1 to the top, 0 as is usual for the column. The task
 * can have moved also when the log could not be written; msg tells that. */
int act_move(board_t *b, const me_t *m, int item, int col, int place, tick_t *k, char *msg,
             size_t size);

/* The next free number for the task in projects/KEY/name, a file that need not have the
 * name of a task. Its uid stays, unless another task has the same one. */
int act_renumber(board_t *b, int prj, const char *name, char key[KEY_MAX], char *msg, size_t size);

/* The task to the place right after (or before) another one of its column. */
int act_place(board_t *b, int item, int other, int after, char *msg, size_t size);
/* One field; value is as it is in the file, a title goes through task_quote. */
int act_field(board_t *b, int item, const char *key, const char *value, char *msg, size_t size);
/* Tags with spaces or commas between them, to the form of the file. 0, or -1. */
int act_tags(const char *s, sbuf_t *out, char *msg, size_t size);
int act_tick(board_t *b, int item, int nth, int was, char *msg, size_t size);
int act_trash(board_t *b, const me_t *m, int item, tick_t *k, char *msg, size_t size);

/* The clock. For these, act_trash and act_move the lock of the state directory is held too. */
int act_start(board_t *b, const me_t *m, int item, const char *note, tick_t *k, char *msg, size_t size);
int act_stop(board_t *b, const me_t *m, int64_t at, tick_t *k, char *msg, size_t size);
/* Time afterwards. *over is how much of it was recorded already. */
int act_log(board_t *b, const me_t *m, int item, when_t from, when_t to, const char *note,
            int64_t *over, char *msg, size_t size);

/* Entries of this machine, by id. If one has changed or is gone, that is told. */
const entry_t *act_entry(const board_t *b, const char *id);
/* New times and note; to.t is 0 for a clock that goes on. item is a task or -1 for the
 * same one. */
int act_entry_set(board_t *b, const me_t *m, const char *id, int item, when_t from, when_t to,
                  const char *note, int64_t *over, char *msg, size_t size);
int act_entry_drop(board_t *b, const me_t *m, const char *id, char *msg, size_t size);
/* Takes from-to out of the middle of an entry, and gives it to a task if item is not -1. */
int act_entry_cut(board_t *b, const me_t *m, const char *id, int64_t from, int64_t to, int item,
                  char *msg, size_t size);

#endif
