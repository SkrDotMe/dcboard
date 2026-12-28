/* report.c - sums of time, as text, CSV and JSON */
#include "report.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "paint.h"
#include "show.h"
#include "utf8.h"

#define BAR 20

const char *const BY_NAME[BY_COUNT] = {"project", "task", "tag", "day", "log"};
const char *const DAY_NAME[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};

static int floor_day(int64_t t) { return (int)(t / 86400 - (t % 86400 < 0)); }

int day_shifted(when_t w, int day_start) { return floor_day(w.t + w.off - day_start * 60); }

/* The project of an entry, also of one whose task is gone. */
static int entry_project(const board_t *b, const entry_t *e)
{
    char key[11];
    int  num;
    if (e->item >= 0)
        return b->item[e->item].prj;
    return key_split(e->task.key, strlen(e->task.key), key, &num) ? board_project(b, key) : -1;
}

static const char *entry_key(const board_t *b, const entry_t *e)
{
    return e->item >= 0 ? b->item[e->item].key : e->task.key;
}

static row_t *add(row_t **a, int *n, int *cap, map_t *m, const char *id, int64_t secs)
{
    int i = map_get(m, id, -1);
    if (i < 0) {
        GROW(*a, *n, *cap);
        i = (*n)++;
        map_set(m, id, i);
        (*a)[i] = (row_t){.item = -1, .prj = -1, .day = NO_DAY};
    }
    (*a)[i].secs += secs;
    return &(*a)[i];
}

static int slice_order(const void *x, const void *y)
{
    const slice_t *a = x, *b = y;
    return a->from != b->from ? (a->from > b->from) - (a->from < b->from) : a->who - b->who;
}

static int cell_order(const void *x, const void *y)
{
    const row_t *a = x, *b = y;
    return a->day != b->day ? (a->day > b->day) - (a->day < b->day) : strcmp(a->name, b->name);
}

static int size_order(const void *x, const void *y)
{
    const row_t *a = x, *b = y;
    return a->secs != b->secs ? (a->secs < b->secs) - (a->secs > b->secs) : strcmp(a->name, b->name);
}

static int number_order(const void *x, const void *y)
{
    double a = *(const double *)x, b = *(const double *)y;
    return (a > b) - (a < b);
}

static void cut_days(report_t *r, const board_t *b)
{
    const ask_t *q = &r->ask;
    for (int w = 0; w < b->nwho; w++)
        for (int i = 0; i < b->who[w].l.nentry; i++) {
            const entry_t *e = &b->who[w].l.entry[i];
            int64_t        end = e->open ? b->now : e->to.t;
            if (e->dropped || (q->prj >= 0 && entry_project(b, e) != q->prj))
                continue;
            /* By the wall clock of its beginning, also if the clock was turned
             * during it. */
            int64_t shift = e->from.off - q->day_start * 60;
            for (int64_t t = e->from.t; t < end;) {
                int     day = floor_day(t + shift);
                int64_t next = (int64_t)(day + 1) * 86400 - shift;
                if (day > q->to)
                    break;
                if (day >= q->from) {
                    GROW(r->slice, r->nslice, r->cslice);
                    r->slice[r->nslice++] =
                        (slice_t){e, w, day, t, next < end ? next : end, next >= end};
                    r->running |= e->open && next >= end;
                }
                t = next;
            }
        }
    if (r->nslice)
        qsort(r->slice, (size_t)r->nslice, sizeof *r->slice, slice_order);
}

static void estimates(report_t *r, const board_t *b)
{
    double *v = xcalloc((size_t)b->nitem, sizeof *v);
    int     n = 0;
    for (int i = 0; i < b->nitem; i++) {
        const item_t *it = &b->item[i];
        if (it->col >= 0 && b->prj[it->prj].col[it->col].done && it->estimate && it->secs &&
            (r->ask.prj < 0 || it->prj == r->ask.prj))
            v[n++] = (double)it->secs / (double)it->estimate;
    }
    if (n) {
        qsort(v, (size_t)n, sizeof *v, number_order);
        r->ratio = n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2;
    }
    r->finished = n;
    free(v);
}

void report_make(report_t *r, const board_t *b, const ask_t *ask)
{
    map_t cells = {0}, rows = {0};
    char  id[340];
    *r = (report_t){.ask = *ask};
    cut_days(r, b);
    for (int i = 0; i < r->nslice; i++) {
        const slice_t *s = &r->slice[i];
        const char    *log = ask->by == BY_LOG ? b->who[s->who].name : "";
        snprintf(id, sizeof id, "%s %d %s", entry_key(b, s->e), s->day, log);
        row_t *c = add(&r->cell, &r->ncell, &r->ccell, &cells, id, s->to - s->from);
        c->item = s->e->item;
        c->prj = entry_project(b, s->e);
        c->day = s->day;
        snprintf(c->name, sizeof c->name, "%s %s", entry_key(b, s->e), log);
        c->name[strlen(c->name) - !*log] = '\0'; /* the space, if there is no log */
    }
    for (int i = 0; i < r->ncell; i++) {
        row_t        *c = &r->cell[i];
        const item_t *it = c->item >= 0 ? &b->item[c->item] : NULL;
        const char   *name = c->name;
        char          day[16];
        if (ask->round)
            c->secs = (c->secs + ask->round - 1) / ask->round * ask->round;
        r->total += c->secs;
        if (ask->by == BY_TAG && it && it->t.ntags) {
            for (int k = 0; k < it->t.ntags; k++) {
                int before = 0; /* the same tag twice in a task */
                for (int j = 0; j < k; j++)
                    before |= !strcmp(it->t.tags[j], it->t.tags[k]);
                if (before)
                    continue;
                snprintf(id, sizeof id, "#%.298s", it->t.tags[k]);
                row_t *x = add(&r->row, &r->nrow, &r->crow, &rows, id, c->secs);
                snprintf(x->name, sizeof x->name, "%.299s", id);
                r->twice |= k > 0;
            }
            continue;
        }
        if (ask->by == BY_PROJECT)
            name = c->prj >= 0 ? b->prj[c->prj].key : "?";
        else if (ask->by == BY_TAG)
            name = "no tag";
        else if (ask->by == BY_LOG)
            name = strchr(c->name, ' ') ? strchr(c->name, ' ') + 1 : c->name;
        else if (ask->by == BY_DAY) {
            date_fmt(day, c->day);
            name = day;
        }
        row_t *x = add(&r->row, &r->nrow, &r->crow, &rows, name, c->secs);
        snprintf(x->name, sizeof x->name, "%s", name);
        if (ask->by == BY_DAY)
            x->day = c->day;
        else if (ask->by != BY_LOG && ask->by != BY_TAG)
            x->prj = c->prj;
        if (ask->by == BY_TASK)
            x->item = c->item;
    }
    if (r->ncell)
        qsort(r->cell, (size_t)r->ncell, sizeof *r->cell, cell_order);
    if (r->nrow)
        qsort(r->row, (size_t)r->nrow, sizeof *r->row, ask->by == BY_DAY ? cell_order : size_order);
    estimates(r, b);
    map_free(&cells);
    map_free(&rows);
}

void report_free(report_t *r)
{
    free(r->slice);
    free(r->cell);
    free(r->row);
    *r = (report_t){0};
}

/* -------------------------------------------------------------------- text */

void report_span(int span, int today, int off, int *from, int *to)
{
    int y, m, d;
    day_split(today, &y, &m, &d);
    if (span == SPAN_WEEK) {
        *from = today - day_week(today) + off * 7;
        *to = *from + 6;
        return;
    }
    int k = span == SPAN_YEAR ? (y + off) * 12 : y * 12 + m - 1 + off, n = span == SPAN_YEAR ? 12 : 1;
    *from = day_of(k / 12, k % 12 + 1, 1);
    *to = day_of((k + n) / 12, (k + n) % 12 + 1, 1) - 1;
}

void report_period(const ask_t *q, char *out, size_t size)
{
    int         y, m, d, y2, m2, d2, wy;
    char        week[24] = "", from[48] = "";
    const char *dash = paint_ascii ? "-" : "–";
    day_split(q->from, &y, &m, &d);
    day_split(q->to, &y2, &m2, &d2);
    if (q->to == q->from + 6 && !day_week(q->from))
        snprintf(week, sizeof week, "Week %d, ", week_iso(q->from, &wy));
    if (y != y2)
        snprintf(from, sizeof from, "%d %s %d %s ", d, month_name(m), y, dash);
    else if (m != m2)
        snprintf(from, sizeof from, "%d %s %s ", d, month_name(m), dash);
    else if (d != d2)
        snprintf(from, sizeof from, "%d%s", d, dash);
    snprintf(out, size, "%s%s%d %s %d", week, from, d2, month_name(m2), y2);
}

int report_estimates(const report_t *r, char *out, size_t size)
{
    if (r->finished >= 5) {
        snprintf(out, size, "Estimates: the %d tasks done took %.1f times the estimate (median)",
                 r->finished, r->ratio);
        return r->ratio <= 1 ? DK_GOOD : r->ratio <= 1.25 ? DK_WARN : DK_BAD;
    }
    snprintf(out, size, "Estimates: %d task%s done, too few to tell how they hold", r->finished,
             r->finished == 1 ? "" : "s");
    return r->finished ? DK_DIM : -1;
}

int report_role(const report_t *r, const board_t *b, const row_t *x)
{
    return x->prj >= 0           ? series(b->prj[x->prj].color)
         : x->name[0] == '#'     ? tag_role(x->name + 1)
         : x->day != NO_DAY      ? DK_ACCENT
         : r->ask.by == BY_LOG   ? DK_ACCENT2 : DK_DIM;
}

/* The name of a row in at most max cells. Returns the cells used. */
static int row_name(const report_t *r, const board_t *b, const row_t *x, int wkey, int max)
{
    int role = report_role(r, b, x), used;
    if (x->day != NO_DAY) {
        int y, m, d;
        day_split(x->day, &y, &m, &d);
        paint(stdout, day_week(x->day) > 4 ? DK_DIM : P_PLAIN, 0, "%s %2d %.3s", DAY_NAME[day_week(x->day)], d,
              month_name(m));
        return 10;
    }
    used = paint_text(stdout, role, r->ask.by < BY_TAG ? P_BOLD : 0, x->name, strlen(x->name), max);
    const char *more = r->ask.by == BY_TASK    ? (x->item >= 0 ? b->item[x->item].t.title : "(deleted)")
                       : r->ask.by == BY_PROJECT && x->prj >= 0 ? b->prj[x->prj].name : "";
    if (*more && strcmp(more, x->name) && max > wkey + 6) {
        paint_pad(stdout, wkey - used + 2);
        used = wkey + 2 + paint_text(stdout, x->item < 0 && r->ask.by == BY_TASK ? DK_DIM : P_PLAIN, 0,
                                     more, strlen(more), max - wkey - 2);
    }
    return used;
}

void report_show(const report_t *r, const board_t *b)
{
    int     width = screen_width(), wkey = 0, wname = 5;
    int64_t most = 1;
    char    s[32], t[32], line[160];
    report_period(&r->ask, line, sizeof line);
    paint(stdout, DK_ACCENT, P_BOLD, "%s\n", line);
    if (!r->nrow) {
        paint(stdout, DK_DIM, 0, "No time recorded\n");
        return;
    }
    for (int i = 0; i < r->nrow; i++) {
        const row_t *x = &r->row[i];
        int          n = text_cells(x->name, strlen(x->name));
        wkey = n > wkey ? n : wkey;
        most = x->secs > most ? x->secs : most;
    }
    for (int i = 0; i < r->nrow; i++) {
        const row_t *x = &r->row[i];
        const char  *more = r->ask.by == BY_TASK ? (x->item >= 0 ? b->item[x->item].t.title : "(deleted)")
                            : r->ask.by == BY_PROJECT && x->prj >= 0 ? b->prj[x->prj].name : "";
        int          n = x->day != NO_DAY ? 10
                       : *more ? wkey + 2 + text_cells(more, strlen(more))
                               : text_cells(x->name, strlen(x->name));
        wname = n > wname ? n : wname;
    }
    len_fmt(t, sizeof t, r->total);
    int wtime = (int)strlen(t);
    int rest = 2 + 2 + wtime + 2 + BAR + 6;
    int bar = width && width - rest < 24 ? 0 : BAR; /* the name needs the room more */
    rest -= bar ? 0 : BAR;
    if (width && wname > width - rest)
        wname = width - rest > 10 ? width - rest : 10;
    putchar('\n');
    for (int i = 0; i < r->nrow; i++) {
        const row_t *x = &r->row[i];
        len_fmt(s, sizeof s, x->secs);
        fputs("  ", stdout);
        paint_pad(stdout, wname - row_name(r, b, x, wkey, wname) + 2 + wtime - (int)strlen(s));
        paint(stdout, P_PLAIN, P_BOLD, "%s", s);
        int n = (int)((x->secs * bar + most - 1) / most);
        fputs("  ", stdout);
        for (int k = 0; k < n; k++)
            paint(stdout, report_role(r, b, x), 0, "%s", sign(S_FULL));
        for (int k = n; k < bar; k++)
            paint(stdout, DK_LINE, 0, "%s", sign(S_EMPTY));
        paint(stdout, DK_DIM, 0, " %3d %%\n", (int)((x->secs * 200 + r->total) / (r->total * 2)));
    }
    fputs("  ", stdout);
    paint(stdout, DK_DIM, 0, "Total");
    paint_pad(stdout, wname - 5 + 2);
    paint(stdout, DK_ACCENT, P_BOLD, "%s\n", t);
    if (r->twice || r->ask.round || r->running || r->finished)
        putchar('\n');
    if (r->running) {
        paint(stdout, DK_GOOD, P_BOLD, "%s ", sign(S_RUN));
        paint(stdout, DK_DIM, 0, "A clock is running; it is counted until now\n");
    }
    if (r->ask.round) {
        len_fmt(s, sizeof s, r->ask.round);
        paint(stdout, DK_WARN, 0, "Rounded: the time of a task in a day goes up to the next %s\n", s);
    }
    if (r->twice)
        paint(stdout, DK_DIM, 0, "A task with many tags is on the row of each; the total has it once\n");
    int role = report_estimates(r, line, sizeof line);
    if (role >= 0)
        paint(stdout, role, 0, "%s\n", line);
}

/* --------------------------------------------------------------------- CSV */

/* A cell of text. A spreadsheet would run one that begins like a formula. */
static void cell(const char *s, int last)
{
    size_t n = strlen(s);
    int    cells, ok;
    putchar('"');
    if (n && strchr("=+-@\t\r", s[0]))
        putchar('\'');
    for (size_t i = 0; i < n;) {
        size_t k = utf8_cluster((const unsigned char *)s + i, n - i, &cells, &ok);
        if (s[i] == '"')
            fputs("\"\"", stdout);
        else if (ok)
            fwrite(s + i, 1, k, stdout);
        else
            putchar(' ');
        i += k;
    }
    fputs(last ? "\"\r\n" : "\",", stdout);
}

void report_csv(const report_t *r, const board_t *b)
{
    char day[16], from[32], to[32];
    fputs("date,project,task,title,log,from,to,minutes,note\r\n", stdout);
    if (r->ask.round) { /* only sums are rounded, so there is a row for each of them */
        for (int i = 0; i < r->ncell; i++) {
            const row_t *c = &r->cell[i];
            date_fmt(day, c->day);
            printf("%s,%s,%.*s,", day, c->prj >= 0 ? b->prj[c->prj].key : "",
                   (int)strcspn(c->name, " "), c->name);
            cell(c->item >= 0 ? b->item[c->item].t.title : "", 0);
            printf(",,,%lld,\r\n", (long long)(c->secs / 60));
        }
        return;
    }
    for (int i = 0; i < r->nslice; i++) {
        const slice_t *s = &r->slice[i];
        int            p = entry_project(b, s->e);
        date_fmt(day, s->day);
        when_fmt(from, (when_t){s->from, s->e->from.off});
        when_fmt(to, s->last && !s->e->open ? s->e->to : (when_t){s->to, s->e->from.off});
        printf("%s,%s,%s,", day, p >= 0 ? b->prj[p].key : "", entry_key(b, s->e));
        cell(s->e->item >= 0 ? b->item[s->e->item].t.title : "", 0);
        cell(b->who[s->who].name, 0);
        printf("%s,%s,%lld,", from, s->last && s->e->open ? "" : to,
               (long long)((s->to - s->from + 30) / 60));
        cell(s->e->note, 1);
    }
}

/* -------------------------------------------------------------------- JSON */

void report_json(const report_t *r, const board_t *b)
{
    char a[16], z[16];
    date_fmt(a, r->ask.from);
    date_fmt(z, r->ask.to);
    printf("{\"from\":\"%s\",\"to\":\"%s\",\"by\":\"%s\",\"round\":%d,\"total\":%lld,\"running\":%s,"
           "\"rows\":[", a, z, BY_NAME[r->ask.by], r->ask.round, (long long)r->total,
           r->running ? "true" : "false");
    for (int i = 0; i < r->nrow; i++) {
        const row_t *x = &r->row[i];
        int          tag = r->ask.by == BY_TAG, none = tag && x->name[0] != '#';
        fputs(i ? ",\n {\"name\":" : "\n {\"name\":", stdout);
        if (none)
            fputs("null", stdout);
        else
            json_str(x->name + tag, strlen(x->name + tag));
        if (r->ask.by == BY_TASK) {
            fputs(",\"title\":", stdout);
            if (x->item >= 0)
                json_str(b->item[x->item].t.title, strlen(b->item[x->item].t.title));
            else
                fputs("null", stdout);
        }
        printf(",\"time\":%lld}", (long long)x->secs);
    }
    fputs("]}\n", stdout);
}
