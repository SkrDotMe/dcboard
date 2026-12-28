/* report.h - where the time went (DESIGN.md, chapters 5.1 and 9.5) */
#ifndef DCB_REPORT_H
#define DCB_REPORT_H

#include "board.h"

enum { BY_PROJECT, BY_TASK, BY_TAG, BY_DAY, BY_LOG, BY_COUNT };
extern const char *const BY_NAME[BY_COUNT];

typedef struct {
    int from, to;  /* days, both included */
    int by;
    int round;     /* seconds that a task in a day is rounded up to, or 0 */
    int prj;       /* or -1 for all */
    int day_start; /* minutes after midnight */
} ask_t;

/* A piece of an entry that is within one day. */
typedef struct {
    const entry_t *e;
    int            who, day;
    int64_t        from, to;
    int            last; /* the end of the entry is here */
} slice_t;

typedef struct {
    char    name[300];
    int     item, prj, day; /* what the row is about, or -1 (NO_DAY) */
    int64_t secs;
} row_t;

typedef struct {
    ask_t    ask;
    slice_t *slice; /* by time */
    int      nslice, cslice;
    row_t   *cell;  /* a task in a day; by day and key */
    int      ncell, ccell;
    row_t   *row;   /* days in order, others from the largest */
    int      nrow, crow;
    int64_t  total;
    int      twice;   /* a task is on many rows, because it has many tags */
    int      running; /* a clock runs in this period */
    int      finished; /* tasks that are done and have an estimate and time */
    double   ratio;    /* the median of time / estimate for them */
} report_t;

/* A period with today in it, or off periods from that. */
enum { SPAN_WEEK, SPAN_MONTH, SPAN_YEAR, SPAN_COUNT };
void report_span(int span, int today, int off, int *from, int *to);
void report_period(const ask_t *q, char *out, size_t size); /* Week 52, 21-27 December 2026 */
int  report_role(const report_t *r, const board_t *b, const row_t *x);
/* How estimates have held. Returns the role of the text, or -1 if there is none. */
int  report_estimates(const report_t *r, char *out, size_t size);
extern const char *const DAY_NAME[7]; /* Mon */

int  day_shifted(when_t w, int day_start); /* the day that a moment belongs to */
void report_make(report_t *r, const board_t *b, const ask_t *ask);
void report_free(report_t *r);

void report_show(const report_t *r, const board_t *b);
void report_csv(const report_t *r, const board_t *b);
void report_json(const report_t *r, const board_t *b);

#endif
