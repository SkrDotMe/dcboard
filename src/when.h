/* when.h - dates, times and lengths. Nothing here reads the clock of the
 * machine except when_local, which asks the time zone. */
#ifndef DCB_WHEN_H
#define DCB_WHEN_H

#include <stddef.h>
#include <stdint.h>

#define NO_DAY INT32_MIN

/* A moment with the offset from UTC that the wall clock had. */
typedef struct {
    int64_t t;   /* seconds since 1970 UTC */
    int     off; /* seconds east of UTC, whole minutes */
} when_t;

int  day_of(int y, int m, int d);                 /* days since 1970-01-01 */
void day_split(int day, int *y, int *m, int *d);
int  day_week(int day);                           /* 0 = Monday */

int  date_parse(const char *s, size_t n, int *day); /* exactly YYYY-MM-DD; 1 if so */
void date_fmt(char out[16], int day);
/* What people type: 30.12. fri +3d +2w today tomorrow 2026-12-30. */
int  date_input(const char *s, int today, int *day);
/* The same for something that has been: fri is the last one, 30.12. too. */
int  date_input_past(const char *s, int today, int *day);
/* "today", "Wed", "30 Dec", "30 Dec 2027": short, seen from today. */
void date_human(char *out, size_t size, int day, int today);

int    when_parse(const char *s, size_t n, when_t *w); /* 2026-12-23T09:12:05+02:00 */
void   when_fmt(char out[32], when_t w);
when_t when_local(int64_t t);
int    when_day(when_t w);                       /* by its own wall clock */
void   when_clock(when_t w, int *h, int *m);

when_t when_at(int day, int min); /* min minutes after midnight by the local clock */

/* What people type for a time of day: 9, 9:15, 09.15, 24:00. */
int  clock_input(const char *s, size_t n, int *min);
/* 9:00-10:15, 13-14:30, 9:00-now. to is -1 for now. */
int  span_input(const char *s, int *from, int *to);
/* 45m, 9:00-10:15 or a day and then the times, as the first ones of n words. *next
 * is how many were used. 0, or -1 and why not. */
int  time_input(char *const *word, int n, int64_t now, int day_secs, int day_start, when_t *from,
                when_t *to, int *next, char *msg, size_t size);
int  week_iso(int day, int *year); /* 1-53, and the year that the week belongs to */
const char *month_name(int m);     /* 1-12 */

/* 45m, 3h, 1h30m, 1.5h, 2d, 1:30 to seconds. 1 if understood and over zero. */
int  len_parse(const char *s, size_t n, int day_secs, int64_t *secs);
void len_fmt(char *out, size_t size, int64_t secs); /* 1:24 */

#endif
