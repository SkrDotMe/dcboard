/* away.h - signs that a clock was forgotten (DESIGN.md, chapter 6.3) */
#ifndef DCB_AWAY_H
#define DCB_AWAY_H

#include "tlog.h"

/* What the machine tells at a moment. */
typedef struct {
    int64_t wall;  /* the time of day */
    int64_t awake; /* seconds that go on only when the machine is not asleep */
    int64_t key;   /* when any terminal of the user was last read, or 0 */
    int64_t btime; /* the start of the machine */
    char    boot[40];
    int     restarts; /* another boot id tells that the machine was off */
} sense_t;

void sense(sense_t *s);

enum { GAP_AWAY, GAP_SLEPT, GAP_SLEPT_SOME, GAP_OFF, GAP_LONG };

/* One question. from and to are known only for the first two kinds. */
typedef struct {
    int     kind;
    char    entry[9];
    tref_t  task;
    int64_t from, to;
    int64_t secs; /* slept, or how long the entry is; when the machine began, if it was off */
} gap_t;

/* How long is too long. 0 = is not asked. */
typedef struct {
    int64_t away, entry;
} limits_t;

/* What happened between two moments when dcboard was open. 1 and the kind and times
 * of *g, or 0. */
int away_look(const sense_t *was, const sense_t *is, int64_t limit, gap_t *g);
/* What happened to a clock since the file now was written about it at seen. */
int away_since(const sense_t *seen, const sense_t *is, gap_t *g);
/* An entry that is too long, if that was not so when it was last asked about. */
int away_long(int64_t from, int64_t seen, int64_t now, int64_t limit, gap_t *g);

#endif
