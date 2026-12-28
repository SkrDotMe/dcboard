/* show.c - tasks as colored text and as JSON */
#pragma GCC optimize("Os") /* it runs once for a command */

#include "show.h"

#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "paint.h"
#include "utf8.h"
#include "when.h"

#define BAR 6

const int PRIO_ROLE[PRIO_COUNT] = {DK_DIM, P_PLAIN, DK_WARN, DK_BAD};
const int PRIO_SIGN[PRIO_COUNT] = {S_LOW, -1, S_HIGH, S_URGENT};

/* Waiting is dim, work is bright, and done is green. */
int col_role(const project_t *p, int c)
{
    return c < 0            ? DK_BAD
         : p->col[c].done  ? DK_GOOD
         : p->col[c].clock ? DK_ACCENT
         : c == 0          ? DK_DIM : DK_ACCENT2;
}

int due_role(const board_t *b, const item_t *it)
{
    int c = it->col;
    return c >= 0 && b->prj[it->prj].col[c].done ? DK_DIM
         : it->t.due < b->today      ? DK_BAD
         : it->t.due <= b->today + 1 ? DK_WARN
         : it->t.due < b->today + 7  ? P_PLAIN : DK_DIM;
}

int time_role(const item_t *it)
{
    return !it->estimate                       ? P_PLAIN
         : it->secs > it->estimate             ? DK_BAD
         : it->secs * 5 > it->estimate * 4     ? DK_WARN : DK_GOOD;
}

int tag_role(const char *tag) { return series((int)(hash_str(tag) % 8) + 1); }

void due_text(const board_t *b, const item_t *it, char *out, size_t size)
{
    char d[24];
    int  c = it->col, done = c >= 0 && b->prj[it->prj].col[c].done;
    *out = '\0';
    if (it->t.due == NO_DAY || (done && it->t.done != NO_DAY && it->t.done <= it->t.due))
        return;
    date_human(d, sizeof d, it->t.due, b->today);
    snprintf(out, size, "%s%s", !done && it->t.due < b->today ? "late " : "", d);
}

void time_text(const item_t *it, char *out, size_t size)
{
    char a[24], e[24];
    len_fmt(a, sizeof a, it->secs);
    len_fmt(e, sizeof e, it->estimate);
    if (it->estimate)
        snprintf(out, size, "%s/%s", a, e);
    else
        snprintf(out, size, "%s", it->secs ? a : "");
}

static void time_bar(const item_t *it, int width)
{
    int64_t full = it->estimate ? it->secs * width / it->estimate : 0;
    if (it->secs && !full)
        full = 1;
    for (int i = 0; i < width; i++)
        paint(stdout, i < full ? time_role(it) : DK_LINE, 0, "%s", sign(i < full ? S_FULL : S_EMPTY));
}

int screen_width(void)
{
    struct winsize w;
    if (!isatty(1))
        return 0;
    return !ioctl(1, TIOCGWINSZ, &w) && w.ws_col ? w.ws_col : 80;
}

static int tags_cells(const task_t *t)
{
    int n = 0;
    for (int i = 0; i < t->ntags; i++)
        n += 2 + text_cells(t->tags[i], strlen(t->tags[i]));
    return n;
}

static void put_key(const board_t *b, const item_t *it, int width)
{
    paint(stdout, series(b->prj[it->prj].color), P_BOLD, "%s", it->key);
    paint_pad(stdout, width - (int)strlen(it->key));
}

static void right(int role, const char *s, int width)
{
    if (width) {
        paint_pad(stdout, width - (int)strlen(s) + 2);
        paint(stdout, role, 0, "%s", s);
    }
}

void show_list(const board_t *b, const me_t *m, const char *pick, int all)
{
    int  wkey = 0, wcheck = 0, wdue = 0, wtime = 0, bar = 0, left = 0, hidden = 0, shown = 0;
    int  width = screen_width();
    char s[64], checks[24], due[40];
    char *see = xcalloc((size_t)b->nitem, 1);
    for (int i = 0; i < b->nitem; i++) {
        const item_t *it = &b->item[i];
        if (!pick[i])
            continue;
        if (!all && it->col >= 0 && b->prj[it->prj].col[it->col].done && it->t.done != NO_DAY &&
            it->t.done < b->today - m->done_days) {
            hidden++;
            continue;
        }
        see[i] = 1;
#define MOST(w, n) ((w) = (int)(n) > (w) ? (int)(n) : (w))
        MOST(wkey, strlen(it->key));
        if (it->t.checks)
            MOST(wcheck, snprintf(s, sizeof s, "%d/%d", it->t.checked, it->t.checks));
        due_text(b, it, s, sizeof s);
        MOST(wdue, strlen(s));
        time_text(it, s, sizeof s);
        MOST(wtime, strlen(s));
        bar |= it->estimate > 0;
        MOST(left, text_cells(it->t.title, strlen(it->t.title)) + tags_cells(&it->t));
#undef MOST
    }
    int rest = 2 + wkey + 4 + (wcheck ? wcheck + 2 : 0) + (wdue ? wdue + 2 : 0) +
               (wtime ? wtime + 2 : 0) + (bar ? BAR + 1 : 0);
    if (bar && width && width - rest < 30) {
        rest -= BAR + 1;
        bar = 0;
    }
    if (width && left > width - rest)
        left = width - rest > 12 ? width - rest : 12;
    for (int i = 0, prj = -1, col = -2; i < b->nitem; i++) {
        const item_t    *it = &b->item[i];
        const project_t *p = &b->prj[it->prj];
        if (!see[i])
            continue;
        if (it->prj != prj) {
            if (shown)
                putchar('\n');
            paint(stdout, series(p->color), P_BOLD, "%s", p->key);
            if (strcmp(p->name, p->key)) {
                fputs("  ", stdout);
                paint_text(stdout, P_PLAIN, P_BOLD, p->name, strlen(p->name), -1);
            }
            putchar('\n');
            prj = it->prj;
            col = -2;
        }
        if (it->col != col) {
            int n = board_count(b, prj, it->col);
            col = it->col;
            paint(stdout, col_role(p, col), 0, "%s ", sign(S_COLUMN));
            if (col < 0)
                paint(stdout, DK_BAD, P_BOLD, "? Not in any column");
            else
                paint_text(stdout, col_role(p, col), P_BOLD, p->col[col].title,
                           strlen(p->col[col].title), -1);
            int limit = col >= 0 ? p->col[col].limit : 0;
            int over = limit && n > limit;
            if (limit)
                paint(stdout, over ? DK_BAD : DK_DIM, over ? P_BOLD : 0, "  %d/%d%s", n, limit,
                      over ? " too many" : "");
            else
                paint(stdout, DK_DIM, 0, "  %d", n);
            putchar('\n');
        }
        shown++;
        if (it->running)
            paint(stdout, DK_GOOD, P_BOLD, "%s ", sign(S_RUN));
        else
            fputs("  ", stdout);
        put_key(b, it, wkey);
        putchar(' ');
        if (it->t.err[0]) {
            paint(stdout, DK_BAD, P_BOLD, "%s  ", sign(S_NOTE));
            paint(stdout, DK_BAD, 0, "%s\n", it->t.err);
            continue;
        }
        const char *mark = PRIO_SIGN[it->t.prio] < 0 ? "" : sign(PRIO_SIGN[it->t.prio]);
        paint(stdout, PRIO_ROLE[it->t.prio], P_BOLD, "%s", mark);
        paint_pad(stdout, 3 - text_cells(mark, strlen(mark)));
        int done = col >= 0 && p->col[col].done;
        int used = paint_text(stdout, done ? DK_DIM : P_PLAIN, 0, it->t.title, strlen(it->t.title),
                              left);
        for (int k = 0; k < it->t.ntags; k++) {
            int n = text_cells(it->t.tags[k], strlen(it->t.tags[k]));
            if (used + n + 2 > left)
                break;
            paint(stdout, tag_role(it->t.tags[k]), 0, " #");
            paint_text(stdout, tag_role(it->t.tags[k]), 0, it->t.tags[k], strlen(it->t.tags[k]), -1);
            used += n + 2;
        }
        checks[0] = '\0';
        if (it->t.checks)
            snprintf(checks, sizeof checks, "%d/%d", it->t.checked, it->t.checks);
        due_text(b, it, due, sizeof due);
        time_text(it, s, sizeof s);
        if (*checks || *due || *s) { /* no spaces at the end of a line */
            paint_pad(stdout, left - used);
            right(it->t.checked == it->t.checks ? DK_GOOD : DK_DIM, checks,
                  wcheck);
            if (*due || *s)
                right(due_role(b, it), due, wdue);
            if (*s)
                right(time_role(it), s, wtime);
            if (bar && it->estimate) {
                putchar(' ');
                time_bar(it, BAR);
            }
        }
        putchar('\n');
    }
    if (hidden)
        paint(stdout, DK_DIM, 0, "%s%d done over %d days ago: --all shows them\n", shown ? "\n" : "",
              hidden, m->done_days);
    else if (!shown)
        paint(stdout, DK_DIM, 0, "No tasks\n");
    free(see);
}

static void field(const char *name) { paint(stdout, DK_DIM, 0, "  %-10s", name); }

typedef struct {
    const entry_t *e;
    int            who;
} mine_t;

static int newest(const void *x, const void *y)
{
    int64_t a = ((const mine_t *)x)->e->from.t, b = ((const mine_t *)y)->e->from.t;
    return (a < b) - (a > b);
}

/* The latest entries of a task, the newest first. */
static void show_entries(const board_t *b, int item)
{
    enum { MOST = 10 };
    mine_t *v = NULL;
    int     n = 0, cap = 0, h, m;
    char    day[24], len[24];
    for (int w = 0; w < b->nwho; w++)
        for (int i = 0; i < b->who[w].l.nentry; i++)
            if (b->who[w].l.entry[i].item == item) {
                GROW(v, n, cap);
                v[n++] = (mine_t){&b->who[w].l.entry[i], w};
            }
    if (n)
        qsort(v, (size_t)n, sizeof *v, newest);
    for (int i = 0; i < n && i < MOST; i++) {
        const entry_t *e = v[i].e;
        if (!i)
            paint(stdout, DK_ACCENT, P_BOLD, "\n  Time\n");
        date_human(day, sizeof day, when_day(e->from), b->today);
        when_clock(e->from, &h, &m);
        fputs("  ", stdout);
        paint(stdout, DK_DIM, 0, "%-12s", day);
        printf("%02d:%02d-", h, m);
        if (e->open)
            paint(stdout, DK_GOOD, P_BOLD, "now  ");
        else {
            when_clock(e->to, &h, &m);
            printf("%02d:%02d", h, m);
        }
        len_fmt(len, sizeof len, (e->open ? b->now : e->to.t) - e->from.t);
        paint(stdout, P_PLAIN, P_BOLD, "  %6s", len);
        if (*e->note) {
            fputs("  ", stdout);
            paint_text(stdout, P_PLAIN, 0, e->note, strlen(e->note), -1);
        }
        putchar('\n');
    }
    if (n > MOST)
        paint(stdout, DK_DIM, 0, "  and %d older\n", n - MOST);
    free(v);
}

void show_task(const board_t *b, int item, const char *text, size_t n)
{
    const item_t    *it = &b->item[item];
    const project_t *p = &b->prj[it->prj];
    const task_t    *t = &it->t;
    char             d[24], h[24];
    put_key(b, it, 0);
    fputs("  ", stdout);
    if (t->err[0]) {
        paint(stdout, DK_BAD, P_BOLD, "%s %s\n", sign(S_NOTE), t->err);
        return;
    }
    paint_text(stdout, P_PLAIN, P_BOLD, t->title, strlen(t->title), -1);
    fputs("\n\n", stdout);
    field("Status");
    paint(stdout, col_role(p, it->col), 0, "%s ", sign(S_COLUMN));
    const char *title = it->col < 0 ? t->status : p->col[it->col].title;
    paint_text(stdout, col_role(p, it->col), P_BOLD, title, strlen(title), -1);
    paint(stdout, DK_BAD, 0, "%s", it->col < 0 ? "  is not a column" : "");
    putchar('\n');
    if (t->prio != PRIO_NORMAL) {
        field("Priority");
        paint(stdout, PRIO_ROLE[t->prio], P_BOLD, "%s %s\n", sign(PRIO_SIGN[t->prio]),
              PRIO_NAME[t->prio]);
    }
    if (t->ntags) {
        field("Tags");
        for (int i = 0; i < t->ntags; i++) {
            paint(stdout, tag_role(t->tags[i]), 0, i ? " #" : "#");
            paint_text(stdout, tag_role(t->tags[i]), 0, t->tags[i], strlen(t->tags[i]), -1);
        }
        putchar('\n');
    }
    if (t->due != NO_DAY) {
        field("Due");
        date_fmt(d, t->due);
        date_human(h, sizeof h, t->due, b->today);
        paint(stdout, due_role(b, it), 0, "%s  %s", d, h);
        if (due_role(b, it) == DK_BAD)
            paint(stdout, DK_BAD, P_BOLD, ", late");
        putchar('\n');
    }
    if (it->secs || it->estimate) {
        field("Time");
        time_text(it, h, sizeof h);
        paint(stdout, time_role(it), P_BOLD, "%s", h);
        if (it->estimate) {
            putchar(' ');
            time_bar(it, 20);
            if (it->secs > it->estimate) {
                len_fmt(h, sizeof h, it->secs - it->estimate);
                paint(stdout, DK_BAD, 0, " %s over", h);
            }
        }
        putchar('\n');
    }
    if (it->running) {
        field("Clock");
        paint(stdout, DK_GOOD, P_BOLD, "%s running\n", sign(S_RUN));
    }
    if (t->checks) {
        field("Checklist");
        paint(stdout, t->checked == t->checks ? DK_GOOD : P_PLAIN, 0, "%d/%d\n", t->checked, t->checks);
    }
    if (t->created != NO_DAY) {
        field("Created");
        date_fmt(d, t->created);
        paint(stdout, DK_DIM, 0, "%s\n", d);
    }
    if (t->done != NO_DAY) {
        field("Done");
        date_fmt(d, t->done);
        paint(stdout, DK_GOOD, 0, "%s\n", d);
    }
    if (t->warn[0]) {
        field("");
        paint(stdout, DK_WARN, 0, "%s %s\n", sign(S_NOTE), t->warn);
    }
    size_t pos = t->body, a, e, at, say;
    int    any = 0, fence = 0, blank = 0;
    while (next_line(text, n, &pos, &a, &e)) {
        const char *s = text + a;
        size_t      len = e - a;
        if (!len) {
            blank = 1;
            continue;
        }
        if (!any || blank)
            putchar('\n');
        any = 1;
        blank = 0;
        fputs("  ", stdout);
        int mark = len >= 3 && (!memcmp(s, "```", 3) || !memcmp(s, "~~~", 3));
        if (mark || fence) {
            fence ^= mark;
            paint_text(stdout, DK_DIM, 0, s, len, -1);
        } else if (task_check_line(s, len, &at, &say)) {
            int    done = s[at] != ' ';
            size_t in = 0;
            while (in < len && (s[in] == ' ' || s[in] == '\t'))
                in++;
            paint_pad(stdout, (int)in);
            paint(stdout, done ? DK_GOOD : DK_ACCENT, 0, "%s ", sign(done ? S_DONE : S_TODO));
            paint_text(stdout, done ? DK_DIM : P_PLAIN, 0, s + say, len - say, -1);
        } else if (s[0] == '#' && s[strspn(s, "#")] == ' ')
            paint_text(stdout, DK_ACCENT, P_BOLD, s, len, -1);
        else if (s[0] == '>')
            paint_text(stdout, DK_DIM, 0, s, len, -1);
        else
            paint_text(stdout, P_PLAIN, 0, s, len, -1);
        putchar('\n');
    }
    show_entries(b, item);
}

void show_projects(const board_t *b)
{
    int w = 0;
    for (int i = 0; i < b->nprj; i++)
        w = (int)strlen(b->prj[i].key) > w ? (int)strlen(b->prj[i].key) : w;
    for (int i = 0; i < b->nprj; i++) {
        const project_t *p = &b->prj[i];
        paint(stdout, series(p->color), P_BOLD, "%s", p->key);
        paint_pad(stdout, w - (int)strlen(p->key) + 2);
        paint_text(stdout, P_PLAIN, 0, p->name, strlen(p->name), -1);
        for (int c = 0; c < p->ncol; c++) {
            int n = board_count(b, i, c);
            if (!n)
                continue;
            paint(stdout, col_role(p, c), 0, "  %s ", sign(S_COLUMN));
            paint_text(stdout, col_role(p, c), 0, p->col[c].title, strlen(p->col[c].title), -1);
            paint(stdout, col_role(p, c), 0, " %d", n);
        }
        putchar('\n');
    }
}

int show_check(const board_t *b)
{
    int errors = 0, entries = 0;
    for (int i = 0; i < b->nbad; i++) {
        const problem_t *p = &b->bad[i];
        errors += p->error;
        paint(stdout, p->error ? DK_BAD : DK_WARN, P_BOLD, "%s ", sign(p->error ? S_ERROR : S_NOTE));
        paint_text(stdout, DK_ACCENT, 0, p->where, strlen(p->where), -1);
        fputs("  ", stdout);
        paint_text(stdout, P_PLAIN, 0, p->what, strlen(p->what), -1);
        putchar('\n');
    }
    for (int i = 0; i < b->nwho; i++)
        for (int k = 0; k < b->who[i].l.nentry; k++)
            entries += !b->who[i].l.entry[k].dropped;
    if (b->nbad)
        putchar('\n');
    else
        paint(stdout, DK_GOOD, P_BOLD, "%s ", sign(S_DONE));
    printf("%d project%s, %d task%s, %d time entr%s: ", b->nprj, b->nprj == 1 ? "" : "s", b->nitem,
           b->nitem == 1 ? "" : "s", entries, entries == 1 ? "y" : "ies");
    if (!b->nbad)
        paint(stdout, DK_GOOD, 0, "no problems");
    if (errors)
        paint(stdout, DK_BAD, 0, "%d error%s", errors, errors == 1 ? "" : "s");
    if (b->nbad > errors)
        paint(stdout, DK_WARN, 0, "%s%d note%s", errors ? ", " : "", b->nbad - errors,
              b->nbad - errors == 1 ? "" : "s");
    putchar('\n');
    return errors;
}

void show_move(const board_t *b, int item, int was)
{
    const item_t    *it = &b->item[item];
    const project_t *p = &b->prj[it->prj];
    const col_t     *c = &p->col[it->col];
    put_key(b, it, 0);
    fputs("  ", stdout);
    if (was != it->col) {
        const char *from = was < 0 ? "?" : p->col[was].title;
        paint_text(stdout, col_role(p, was), 0, from, strlen(from), -1);
        paint(stdout, DK_DIM, 0, " %s ", sign(S_TO));
    }
    paint_text(stdout, col_role(p, it->col), P_BOLD, c->title, strlen(c->title), -1);
    int n = board_count(b, it->prj, it->col);
    if (c->limit && n > c->limit)
        paint(stdout, DK_BAD, P_BOLD, "  %d/%d too many", n, c->limit);
    putchar('\n');
}

/* The color of the project of a key. */
int key_role(const board_t *b, const char *key)
{
    char project[11];
    int  num, p = key_split(key, strlen(key), project, &num) ? board_project(b, project) : -1;
    return p < 0 ? DK_ACCENT : series(b->prj[p].color);
}

void show_tick(const board_t *b, const tick_t *k)
{
    char len[24];
    if (k->stopped) {
        len_fmt(len, sizeof len, k->secs);
        paint(stdout, DK_DIM, 0, "%s ", sign(S_STOP));
        paint(stdout, key_role(b, k->was.key), P_BOLD, "%s", k->was.key);
        paint(stdout, P_PLAIN, P_BOLD, "  %s", len);
        paint(stdout, DK_DIM, 0, "  the clock stopped\n");
    }
    if (k->started) {
        paint(stdout, DK_GOOD, P_BOLD, "%s ", sign(S_RUN));
        paint(stdout, key_role(b, k->is.key), P_BOLD, "%s", k->is.key);
        paint(stdout, DK_GOOD, 0, "  the clock runs\n");
    }
}

void show_status(const now_t *w, int64_t now)
{
    char len[24];
    len_fmt(len, sizeof len, now > w->from.t ? now - w->from.t : 0);
    paint(stdout, series(w->color), P_BOLD, "%s", w->task.key);
    paint(stdout, DK_GOOD, P_BOLD, " %s", len);
    if (w->title[0]) {
        putchar(' ');
        paint_text(stdout, P_PLAIN, 0, w->title, strlen(w->title), -1);
    }
    putchar('\n');
}

/* -------------------------------------------------------------------- JSON */

void json_str(const char *s, size_t n)
{
    putchar('"');
    for (size_t i = 0; i < n;) {
        uint32_t      cp;
        unsigned char c = (unsigned char)s[i];
        int           k = utf8_decode((const unsigned char *)s + i, n - i, &cp);
        if (c == '"' || c == '\\')
            printf("\\%c", c);
        else if (c == '\n')
            fputs("\\n", stdout);
        else if (c < 0x20 || c == 0x7f)
            printf("\\u%04x", c);
        else if (k)
            fwrite(s + i, 1, (size_t)k, stdout);
        else
            fputs("\\ufffd", stdout);
        i += k ? (size_t)k : 1;
    }
    putchar('"');
}

static void js_str(const char *name, const char *s)
{
    printf(",\"%s\":", name);
    if (*s)
        json_str(s, strlen(s));
    else
        fputs("null", stdout);
}

static void js_day(const char *name, int day)
{
    char d[16] = "";
    if (day != NO_DAY)
        date_fmt(d, day);
    js_str(name, d);
}

static void js_task(const board_t *b, const item_t *it)
{
    const task_t *t = &it->t;
    printf("{\"key\":\"%s\",\"project\":\"%s\"", it->key, b->prj[it->prj].key);
    js_str("title", t->title);
    js_str("status", it->col >= 0 ? b->prj[it->prj].col[it->col].id : t->status);
    js_str("priority", PRIO_NAME[t->prio]);
    fputs(",\"tags\":[", stdout);
    for (int i = 0; i < t->ntags; i++) {
        fputs(i ? "," : "", stdout);
        json_str(t->tags[i], strlen(t->tags[i]));
    }
    putchar(']');
    js_day("due", t->due);
    js_day("created", t->created);
    js_day("done", t->done);
    if (it->estimate)
        printf(",\"estimate\":%lld", (long long)it->estimate);
    else
        fputs(",\"estimate\":null", stdout);
    printf(",\"time\":%lld,\"checklist\":{\"done\":%d,\"all\":%d}", (long long)it->secs, t->checked,
           t->checks);
    printf(",\"running\":%s", it->running ? "true" : "false");
    js_str("uid", t->uid);
    js_str("problem", t->err[0] ? t->err : t->warn);
}

void json_list(const board_t *b, const char *pick)
{
    int n = 0;
    putchar('[');
    for (int i = 0; i < b->nitem; i++)
        if (pick[i]) {
            fputs(n++ ? ",\n " : "", stdout);
            js_task(b, &b->item[i]);
            putchar('}');
        }
    fputs("]\n", stdout);
}

void json_task(const board_t *b, int item, const char *text, size_t n)
{
    size_t body = b->item[item].t.err[0] ? 0 : b->item[item].t.body;
    js_task(b, &b->item[item]);
    fputs(",\"text\":", stdout);
    json_str(text + body, n - body);
    fputs("}\n", stdout);
}

void json_status(const now_t *w, int64_t now)
{
    char from[32];
    when_fmt(from, w->from);
    printf("{\"task\":\"%s\"", w->task.key);
    js_str("title", w->title);
    js_str("from", from);
    printf(",\"time\":%lld", (long long)(now > w->from.t ? now - w->from.t : 0));
    js_str("board", w->board);
    fputs("}\n", stdout);
}
