/* when.c - dates, times and lengths */
#include "when.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static const char *const MONTH[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
static const char *const WEEKDAY[] = {"monday", "tuesday",  "wednesday", "thursday",
                                      "friday", "saturday", "sunday"};

/* The two conversions are those of Howard Hinnant (public domain). */
int day_of(int y, int m, int d)
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void day_split(int day, int *y, int *m, int *d)
{
    int z = day + 719468;
    int era = (z >= 0 ? z : z - 146096) / 146097;
    int doe = z - era * 146097;
    int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = yoe + era * 400 + (*m <= 2);
}

int day_week(int day) { return ((day + 3) % 7 + 7) % 7; }

static int valid(int y, int m, int d)
{
    if (y < 1970 || y > 9999 || m < 1 || m > 12 || d < 1 || d > 31)
        return 0;
    int a, b, c;
    day_split(day_of(y, m, d), &a, &b, &c);
    return a == y && b == m && c == d;
}

/* n digits to a number, or -1 */
static int digits(const char *s, int n)
{
    int v = 0;
    for (int i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return -1;
        v = v * 10 + (s[i] - '0');
    }
    return v;
}

int date_parse(const char *s, size_t n, int *day)
{
    if (n != 10 || s[4] != '-' || s[7] != '-')
        return 0;
    int y = digits(s, 4), m = digits(s + 5, 2), d = digits(s + 8, 2);
    if (!valid(y, m, d))
        return 0;
    *day = day_of(y, m, d);
    return 1;
}

void date_fmt(char out[16], int day)
{
    int y, m, d;
    day_split(day, &y, &m, &d);
    snprintf(out, 16, "%04u-%02u-%02u", (unsigned)y % 10000u, (unsigned)m % 100u, (unsigned)d % 100u);
}

int date_input(const char *s, int today, int *day)
{
    size_t n = strlen(s);
    int    a, b, y, end = 0;
    char   unit;
    if (date_parse(s, n, day))
        return 1;
    if (!strcasecmp(s, "today") || !strcasecmp(s, "tomorrow") || !strcasecmp(s, "yesterday")) {
        *day = today + (!strcasecmp(s, "tomorrow") ? 1 : !strcasecmp(s, "yesterday") ? -1 : 0);
        return 1;
    }
    for (int i = 0; n >= 3 && i < 7; i++)
        if (n <= strlen(WEEKDAY[i]) && !strncasecmp(s, WEEKDAY[i], n)) {
            *day = today + (i - day_week(today) + 6) % 7 + 1; /* the next one after today */
            return 1;
        }
    if (s[0] == '+' && s[1] >= '0' && s[1] <= '9' && sscanf(s, "+%4d%c%n", &a, &unit, &end) == 2 &&
        (size_t)end == n && (unit == 'd' || unit == 'w')) {
        *day = today + a * (unit == 'w' ? 7 : 1);
        return 1;
    }
    if (s[0] < '0' || s[0] > '9')
        return 0;
    if (sscanf(s, "%2d.%2d.%4d%n", &a, &b, &y, &end) == 3 && (size_t)end == n) {
        if (!valid(y, b, a))
            return 0;
        *day = day_of(y, b, a);
        return 1;
    }
    end = 0;
    if (sscanf(s, "%2d.%2d%n", &a, &b, &end) == 2 &&
        ((size_t)end == n || ((size_t)end + 1 == n && s[end] == '.'))) {
        int m, d;
        day_split(today, &y, &m, &d);
        for (int i = 0; i <= 8; i++, y++) /* 29.2. can be up to eight years away */
            if (valid(y, b, a) && day_of(y, b, a) >= today) {
                *day = day_of(y, b, a);
                return 1;
            }
    }
    return 0;
}

int date_input_past(const char *s, int today, int *day)
{
    int  y, m, d, a, b, end = 0;
    size_t n = strlen(s);
    if (date_parse(s, n, day) || !strcasecmp(s, "today") || !strcasecmp(s, "yesterday"))
        return date_input(s, today, day);
    for (int i = 0; n >= 3 && i < 7; i++)
        if (n <= strlen(WEEKDAY[i]) && !strncasecmp(s, WEEKDAY[i], n)) {
            *day = today - (day_week(today) - i + 6) % 7 - 1; /* the last one before today */
            return 1;
        }
    if (s[0] < '0' || s[0] > '9')
        return 0;
    if (sscanf(s, "%2d.%2d.%4d%n", &a, &b, &y, &end) == 3 && (size_t)end == n)
        return date_input(s, today, day);
    end = 0;
    if (sscanf(s, "%2d.%2d.%n", &a, &b, &end) != 2 || (size_t)end != n)
        return 0; /* without the last dot it could be a time */
    day_split(today, &y, &m, &d);
    for (int i = 0; i <= 8; i++, y--)
        if (valid(y, b, a) && day_of(y, b, a) <= today) {
            *day = day_of(y, b, a);
            return 1;
        }
    return 0;
}

const char *month_name(int m)
{
    static const char *const NAME[] = {"January", "February", "March", "April", "May", "June", "July",
                                       "August", "September", "October", "November", "December"};
    return NAME[(m - 1) % 12];
}

int week_iso(int day, int *year)
{
    int m, d, thursday = day - day_week(day) + 3;
    day_split(thursday, year, &m, &d);
    return (thursday - day_of(*year, 1, 1)) / 7 + 1;
}

int clock_input(const char *s, size_t n, int *min)
{
    size_t i = 0;
    while (i < n && s[i] >= '0' && s[i] <= '9')
        i++;
    if (!i || i > 2)
        return 0;
    int h = digits(s, (int)i), m = 0;
    if (i < n) {
        if ((s[i] != ':' && s[i] != '.') || n - i != 3 || (m = digits(s + i + 1, 2)) < 0)
            return 0;
    }
    *min = h * 60 + m;
    return m < 60 && *min <= 1440;
}

int span_input(const char *s, int *from, int *to)
{
    const char *dash = strchr(s, '-');
    if (!dash || !clock_input(s, (size_t)(dash - s), from) || *from == 1440)
        return 0;
    if (!strcasecmp(dash + 1, "now")) {
        *to = -1;
        return 1;
    }
    return clock_input(dash + 1, strlen(dash + 1), to);
}

void date_human(char *out, size_t size, int day, int today)
{
    int y, m, d, ty, tm, td;
    day_split(day, &y, &m, &d);
    day_split(today, &ty, &tm, &td);
    if (day == today)
        snprintf(out, size, "today");
    else if (day == today + 1)
        snprintf(out, size, "tomorrow");
    else if (day == today - 1)
        snprintf(out, size, "yesterday");
    else if (day > today && day < today + 7)
        snprintf(out, size, "%c%.2s", WEEKDAY[day_week(day)][0] - 32, WEEKDAY[day_week(day)] + 1);
    else if (y == ty || (day > today && day < today + 180))
        snprintf(out, size, "%d %s", d, MONTH[m - 1]);
    else
        snprintf(out, size, "%d %s %d", d, MONTH[m - 1], y);
}

int when_parse(const char *s, size_t n, when_t *w)
{
    int day;
    if (n != 25 || !date_parse(s, 10, &day) || s[10] != 'T' || s[13] != ':' || s[16] != ':' ||
        s[22] != ':' || (s[19] != '+' && s[19] != '-'))
        return 0;
    int h = digits(s + 11, 2), m = digits(s + 14, 2), sec = digits(s + 17, 2);
    int oh = digits(s + 20, 2), om = digits(s + 23, 2);
    if (h < 0 || h > 23 || m < 0 || m > 59 || sec < 0 || sec > 59 || oh < 0 || oh > 15 || om < 0 ||
        om > 59)
        return 0;
    w->off = (oh * 60 + om) * 60 * (s[19] == '-' ? -1 : 1);
    w->t = (int64_t)day * 86400 + h * 3600 + m * 60 + sec - w->off;
    return 1;
}

static int64_t floor_div(int64_t a, int64_t b) { return a / b - (a % b < 0); }

void when_fmt(char out[32], when_t w)
{
    int64_t  t = w.t + w.off;
    int      day = (int)floor_div(t, 86400);
    unsigned s = (unsigned)(t - (int64_t)day * 86400) % 86400u;
    unsigned o = (unsigned)(w.off < 0 ? -w.off : w.off) / 60u;
    char     date[16];
    date_fmt(date, day);
    snprintf(out, 32, "%sT%02u:%02u:%02u%c%02u:%02u", date, s / 3600, s / 60 % 60, s % 60,
             w.off < 0 ? '-' : '+', o / 60 % 100, o % 60);
}

when_t when_local(int64_t t)
{
    struct tm tm;
    time_t    tt = (time_t)t;
    when_t    w = {.t = t};
    if (localtime_r(&tt, &tm))
        w.off = (int)(tm.tm_gmtoff / 60 * 60);
    return w;
}

when_t when_at(int day, int min)
{
    int       y, m, d;
    struct tm tm = {.tm_min = min, .tm_isdst = -1};
    day_split(day, &y, &m, &d);
    tm.tm_year = y - 1900;
    tm.tm_mon = m - 1;
    tm.tm_mday = d;
    return when_local((int64_t)mktime(&tm));
}

int when_day(when_t w) { return (int)floor_div(w.t + w.off, 86400); }

void when_clock(when_t w, int *h, int *m)
{
    int64_t s = w.t + w.off - (int64_t)when_day(w) * 86400;
    *h = (int)(s / 3600);
    *m = (int)(s / 60 % 60);
}

int len_parse(const char *s, size_t n, int day_secs, int64_t *secs)
{
    int64_t sum = 0;
    int     last = 3; /* units go from the largest to the smallest, once each */
    size_t  i = 0;
    while (i < n) {
        int64_t whole = 0, part = 0, scale = 1;
        size_t  from = i;
        for (; i < n && s[i] >= '0' && s[i] <= '9'; i++)
            if ((whole = whole * 10 + (s[i] - '0')) > 100000)
                return 0;
        if (i == from)
            return 0;
        if (i < n && s[i] == ':') { /* 1:30, alone */
            if (from || n - i != 3 || digits(s + i + 1, 2) < 0 || digits(s + i + 1, 2) > 59)
                return 0;
            *secs = whole * 3600 + digits(s + i + 1, 2) * 60;
            return *secs > 0;
        }
        if (i < n && s[i] == '.') {
            size_t dot = i++;
            for (; i < n && s[i] >= '0' && s[i] <= '9' && i - dot <= 2; i++) {
                part = part * 10 + (s[i] - '0');
                scale *= 10;
            }
            if (scale == 1)
                return 0;
        }
        if (i == n)
            return 0;
        int     unit = s[i] == 'd' ? 2 : s[i] == 'h' ? 1 : s[i] == 'm' ? 0 : 9;
        int64_t len = unit == 2 ? day_secs : unit == 1 ? 3600 : 60;
        if (unit >= last)
            return 0;
        last = unit;
        sum += whole * len + part * len / scale;
        i++;
    }
    *secs = sum;
    return sum > 0;
}

void len_fmt(char *out, size_t size, int64_t secs)
{
    snprintf(out, size, "%s%lld:%02d", secs < 0 ? "-" : "",
             (long long)((secs < 0 ? -secs : secs) / 3600),
             (int)((secs < 0 ? -secs : secs) / 60 % 60));
}

int time_input(char *const *word, int n, int64_t now, int day_secs, int day_start, when_t *from,
               when_t *to, int *next, char *msg, size_t size)
{
    const char *w = n > 0 ? word[0] : "";
    int64_t     secs;
    int         today = when_day(when_local(now)), day = today, a, z, h, min, told;
    *next = 1;
    if (len_parse(w, strlen(w), day_secs, &secs)) {
        *to = when_local(now);
        *from = when_local(now - secs);
        return 0;
    }
    if ((told = date_input_past(w, today, &day))) {
        w = n > 1 ? word[1] : "";
        *next = 2;
        if (len_parse(w, strlen(w), day_secs, &secs)) {
            snprintf(msg, size, "tell the times too, such as %s 13-14:30", word[0]);
            return -1;
        }
    }
    if (!span_input(w, &a, &z)) {
        snprintf(msg, size, "%s is not a time; try 45m, 9:00-10:15 or yesterday 13-14:30",
                 *w ? w : "nothing");
        return -1;
    }
    when_clock(when_local(now), &h, &min);
    *from = when_at(day, a);
    if (!told && from->t > now && h * 60 + min < day_start) /* after midnight 22-23 has been */
        *from = when_at(--day, a);
    *to = z < 0 ? when_local(now) : when_at(z <= a ? day + 1 : day, z);
    if (from->t > now || to->t > now)
        snprintf(msg, size, "%s has not been yet", w);
    else if (to->t <= from->t || to->t - from->t > 86400)
        snprintf(msg, size, "%s is not a time within a day", w);
    else
        return 0;
    return -1;
}
