/*
 * dcboard - a task board with a clock for the terminal
 * SPDX-License-Identifier: MIT
 *
 * This file has the commands. ui.c is the screen.
 */
#pragma GCC optimize("Os") /* it runs once for a command */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <locale.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "act.h"
#include "paint.h"
#include "report.h"
#include "show.h"
#include "ui.h"

#define VERSION "0.4.0"

enum { X_OK_, X_FAIL, X_USAGE, X_NONE };

static int fail(int code, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* The message may have names from the command line or a file in it. */
static int fail(int code, const char *fmt, ...)
{
    char    s[1200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    fflush(stdout);
    paint(stderr, DK_BAD, P_BOLD, "dcboard:");
    fputc(' ', stderr);
    paint_text(stderr, P_PLAIN, 0, s, strlen(s), -1);
    fputc('\n', stderr);
    return code;
}

enum { LAST_WEEK = 1, WEEK, MONTH, YEAR };

typedef struct {
    const char *board, *project, *column, *due, *estimate, *priority, *at, *from, *to, *by, *round;
    const char **tag;
    int          ntag, json, csv, all, place, period, color;
    char       **arg; /* what is left, the command first */
    int          narg;
} opt_t;

static void head(const char *s) { paint(stdout, DK_ACCENT, P_BOLD, "%s\n", s); }

static void line(const char *cmd, const char *args, const char *what)
{
    fputs("  ", stdout);
    paint(stdout, DK_GOOD, 0, "%s", cmd);
    int n = (int)(strlen(cmd) + strlen(args)) + (*args != 0);
    if (*args)
        paint(stdout, P_PLAIN, 0, " %s", args);
    paint_pad(stdout, 34 - n > 2 ? 34 - n : 2);
    paint(stdout, DK_DIM, 0, "%s\n", what);
}

static void help(void)
{
    printf("dcboard %s - a task board for the terminal\n\n", VERSION);
    head("Commands");
    line("dcboard", "[PROJECT|TASK]", "the board on the screen; ? is the help");
    line("dcboard project", "", "the projects");
    line("dcboard project", "KEY [NAME]", "a new project, such as SPARK");
    line("dcboard add", "[options] TITLE", "a new task; prints its key");
    line("dcboard list", "[FILTER...]", "tasks by column");
    line("dcboard show", "TASK", "everything about a task");
    line("dcboard move", "TASK COLUMN", "to another column");
    line("dcboard start", "TASK [NOTE]", "start the clock; it goes on until stop or another start");
    line("dcboard stop", "[--at 16:30]", "stop the clock");
    line("dcboard status", "", "the task that the clock runs for");
    line("dcboard log", "TASK TIME [NOTE]", "add time: 45m, 9:00-10:15, yesterday 13-14:30");
    line("dcboard report", "[options]", "where the time went; this week if not told");
    line("dcboard check", "", "what is wrong in the files; changes nothing");
    line("dcboard renumber", "FILE", "the next free number, if two tasks got the same one");
    putchar('\n');
    head("Options");
    line("--board", "DIR", "the board; also $DCBOARD_DIR or a folder .dcboard");
    line("-p, --project", "KEY", "the project");
    line("-c, --column", "COLUMN", "add: the first column if not told");
    line("--due", "DATE", "add: 2026-12-30, 30.12., fri, +3d, tomorrow");
    line("--estimate", "TIME", "add: 45m, 3h, 1h30m, 2d");
    line("--priority", "P", "add: low, normal, high, urgent");
    line("--tag", "TAG", "add: can be given many times");
    line("--top, --bottom", "", "move: the place in the column");
    line("--all", "", "list: also those done long ago");
    line("--week, --last-week", "", "report: the period; also --month and --year");
    line("--from DAY [--to DAY]", "", "report: any period; 1.12., mon, 2026-12-01");
    line("--by", "WHAT", "report: project, task, tag, day, log");
    line("--round", "TIME", "report: each task in a day up to the next 15m, say");
    line("--csv", "", "report: every entry, for a spreadsheet");
    line("--json", "", "list, show, status and report, for scripts");
    line("--color", "auto|always|never", "colors; NO_COLOR is followed too");
    line("--version, --help", "", "");
    putchar('\n');
    head("Filters");
    line("word", "", "in the key, title, tags or text; -word: not in them");
    line("#tag  @column", "", "a tag, a column");
    line("!high", "", "this priority or a higher one; quote it in bash");
    line("due:late", "", "also due:today, due:week and due:none");
}

/* 0, or the exit code + 1. Options can be anywhere; after -- there are none. */
static int options(int argc, char **argv, opt_t *o)
{
    static const struct {
        const char *name;
        char        c;
        int         value;
    } OPT[] = {{"board", 'B', 1},    {"project", 'p', 1}, {"column", 'c', 1}, {"due", 'D', 1},
               {"estimate", 'E', 1}, {"priority", 'P', 1}, {"tag", 'T', 1},   {"color", 'C', 1},
               {"json", 'J', 0},     {"all", 'A', 0},     {"top", '+', 0},    {"bottom", '-', 0},
               {"help", 'h', 0},     {"version", 'V', 0},  {"at", 'a', 1},      {"from", 'f', 1},
               {"to", 't', 1},       {"by", 'b', 1},      {"round", 'r', 1},  {"week", 'w', 0},
               {"last-week", 'l', 0}, {"month", 'm', 0},  {"year", 'y', 0},   {"csv", 'v', 0}};
    int only_words = 0, color = COLOR_AUTO;
    /* The colors first, so that a mistake is told in the right ones. */
    for (int i = 1; i < argc && strcmp(argv[i], "--"); i++) {
        const char *v = !strncmp(argv[i], "--color=", 8) ? argv[i] + 8
                      : !strcmp(argv[i], "--color") && i + 1 < argc ? argv[i + 1] : NULL;
        if (v)
            color = !strcmp(v, "always") ? COLOR_ALWAYS : !strcmp(v, "never") ? COLOR_NEVER
                  : !strcmp(v, "auto") ? COLOR_AUTO : -1;
    }
    o->color = color;
    char own[4096];
    dk_own_path(own, sizeof own, "dcboard");
    paint_init(color < 0 ? COLOR_AUTO : color, own);
    if (color < 0)
        return fail(X_USAGE, "--color is auto, always or never") + 1;
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        char  c = 0;
        int   value = 0;
        const char *v = NULL;
        if (only_words || a[0] != '-' || !a[1]) {
            o->arg[o->narg++] = a;
            continue;
        }
        if (!strcmp(a, "--")) {
            only_words = 1;
            continue;
        }
        if (a[1] == '-') {
            size_t n = strcspn(a + 2, "=");
            for (size_t k = 0; k < ARRAY_LEN(OPT); k++)
                if (strlen(OPT[k].name) == n && !strncmp(a + 2, OPT[k].name, n)) {
                    c = OPT[k].c;
                    value = OPT[k].value;
                }
            if (a[2 + n] == '=')
                v = a + 3 + n;
            if (v && !value)
                c = 0;
        } else if (!a[2] && strchr("pch", a[1])) {
            c = a[1];
            value = c != 'h';
        } else if (o->narg && !strcmp(o->arg[0], "list")) {
            o->arg[o->narg++] = a; /* -word */
            continue;
        }
        if (!c)
            return fail(X_USAGE, "there is no option %s; dcboard --help tells more", a) + 1;
        if (value && !v) {
            if (i + 1 == argc)
                return fail(X_USAGE, "%s needs a value", a) + 1;
            v = argv[++i];
        }
        switch (c) {
        case 'B': o->board = v; break;
        case 'p': o->project = v; break;
        case 'c': o->column = v; break;
        case 'D': o->due = v; break;
        case 'E': o->estimate = v; break;
        case 'P': o->priority = v; break;
        case 'T': o->tag[o->ntag++] = v; break;
        case 'J': o->json = 1; break;
        case 'A': o->all = 1; break;
        case '+': o->place = 1; break;
        case '-': o->place = -1; break;
        case 'a': o->at = v; break;
        case 'f': o->from = v; break;
        case 't': o->to = v; break;
        case 'b': o->by = v; break;
        case 'r': o->round = v; break;
        case 'w': o->period = WEEK; break;
        case 'l': o->period = LAST_WEEK; break;
        case 'm': o->period = MONTH; break;
        case 'y': o->period = YEAR; break;
        case 'v': o->csv = 1; break;
        case 'h': help(); return 1;
        case 'V': printf("dcboard %s\n", VERSION); return 1;
        default: break;
        }
    }
    return 0;
}

/* The project that is meant: -p, or the only one there is. */
static int which_project(const board_t *b, const opt_t *o, int *code)
{
    *code = X_NONE;
    if (o->project) {
        int p = board_project(b, o->project);
        if (p < 0)
            fail(0, "there is no project %s", o->project);
        return p;
    }
    if (b->nprj == 1)
        return 0;
    if (!b->nprj)
        fail(0, "there are no projects yet; make one with: dcboard project KEY NAME");
    else {
        *code = X_USAGE;
        fail(0, "there are many projects; tell which with -p KEY");
    }
    return -1;
}

/* SPARK-42, or 42 if the project is known. */
static int which_task(const board_t *b, const opt_t *o, const char *s, int *code)
{
    char key[64];
    *code = X_NONE;
    if (*s && strspn(s, "0123456789") == strlen(s) && strlen(s) < 10) {
        int p = which_project(b, o, code);
        if (p < 0)
            return -1;
        snprintf(key, sizeof key, "%s-%d", b->prj[p].key, atoi(s));
    } else
        snprintf(key, sizeof key, "%s", s);
    int i = board_item(b, key);
    if (i < 0)
        fail(0, "there is no task %s", key);
    return i;
}

static int read_text(const board_t *b, int item, sbuf_t *s)
{
    char path[64];
    board_path(b, &b->item[item], path, sizeof path);
    return store_read(b->fd, path, TASK_MAX_FILE, s, NULL);
}

static int cmd_list(board_t *b, const me_t *m, const opt_t *o)
{
    char *pick = xcalloc((size_t)b->nitem, 1);
    int   code = X_OK_, p = -1;
    if (o->project && (p = which_project(b, o, &code)) < 0) {
        free(pick);
        return code;
    }
    code = X_OK_;
    int words = 0; /* only a plain word needs the text of the files */
    for (int k = 0; k < o->narg; k++) {
        const char *w = o->arg[k] + (o->arg[k][0] == '-' && o->arg[k][1]);
        words |= !strchr("#@!", w[0]) && strncmp(w, "due:", 4);
    }
    sbuf_t s = {0};
    item_t none = {0};
    none.t.title = (char[]){""};
    none.t.status = none.t.title;
    if (b->nprj)
        for (int k = 0; k < o->narg; k++)
            if (board_match(b, &none, o->arg + k, 1, NULL, 0) < 0)
                code = fail(X_USAGE, "the filter %s means nothing; dcboard --help tells more", o->arg[k]);
    for (int i = 0; code == X_OK_ && i < b->nitem; i++) {
        if (p >= 0 && b->item[i].prj != p)
            continue;
        s.len = 0;
        if (words)
            read_text(b, i, &s);
        size_t body = b->item[i].t.body < s.len ? b->item[i].t.body : s.len;
        pick[i] = board_match(b, &b->item[i], o->arg, o->narg, s.p ? s.p + body : NULL,
                              s.len - body) == 1;
    }
    if (code == X_OK_) {
        if (o->json)
            json_list(b, pick);
        else if (!b->nprj)
            puts("There are no projects yet. Make one with: dcboard project KEY NAME");
        else
            show_list(b, m, pick, o->all || o->narg > 0);
    }
    sb_free(&s);
    free(pick);
    return code;
}

static int cmd_show(board_t *b, const opt_t *o)
{
    int    code, i;
    sbuf_t s = {0};
    if (o->narg != 1)
        return fail(X_USAGE, "give one task: dcboard show SPARK-42");
    if ((i = which_task(b, o, o->arg[0], &code)) < 0)
        return code;
    if (read_text(b, i, &s) && !b->item[i].t.err[0]) {
        sb_free(&s);
        return fail(X_FAIL, "%s: %s", b->item[i].key, strerror(errno));
    }
    if (b->item[i].t.body > s.len) /* it was changed in between */
        b->item[i].t.body = s.len;
    if (o->json)
        json_task(b, i, s.p, s.len);
    else
        show_task(b, i, s.p, s.len);
    sb_free(&s);
    return X_OK_;
}

static int cmd_add(board_t *b, const opt_t *o)
{
    new_t   n = {.prio = PRIO_NORMAL, .due = NO_DAY, .estimate = o->estimate};
    char    key[KEY_MAX], msg[600];
    int     code, p;
    int64_t secs;
    sbuf_t  title = {0};
    if (!o->narg)
        return fail(X_USAGE, "give a title: dcboard add \"Mouse lock in the arena\"");
    if ((p = which_project(b, o, &code)) < 0)
        return code;
    int col = o->column ? board_col(&b->prj[p], o->column) : 0;
    if (col < 0)
        return fail(X_NONE, "there is no column %s in %s", o->column, b->prj[p].key);
    if (o->due && !date_input(o->due, b->today, &n.due))
        return fail(X_USAGE, "%s is not a date; try 2026-12-30, 30.12., fri or +3d", o->due);
    if (o->estimate && !len_parse(o->estimate, strlen(o->estimate), b->day_secs, &secs))
        return fail(X_USAGE, "%s is not a length of time; try 45m, 3h, 1h30m or 2d", o->estimate);
    if (o->priority && (n.prio = prio_find(o->priority)) < 0)
        return fail(X_USAGE, "the priority is low, normal, high or urgent");
    for (int i = 0; i < o->ntag; i++) {
        o->tag[i] += o->tag[i][0] == '#';
        const char *t = o->tag[i];
        int         bad = !*t || !strncmp(t, "- ", 2);
        for (const char *c = t; *c; c++)
            bad |= (unsigned char)*c < 0x20 || strchr(" ,[]{}\"'#:&*!|>%@`\\", *c) != NULL;
        if (bad)
            return fail(X_USAGE, "%s cannot be a tag; use letters, numbers, - _ and /", t);
    }
    for (int i = 0; i < o->narg; i++) {
        sb_str(&title, i ? " " : "");
        sb_str(&title, o->arg[i]);
    }
    n.title = title.p;
    n.status = b->prj[p].col[col].id;
    n.tag = (char *const *)o->tag;
    n.ntag = o->ntag;
    int bad = act_add(b, p, &n, key, msg, sizeof msg);
    sb_free(&title);
    if (bad)
        return fail(X_FAIL, "%s", msg);
    paint(stdout, series(b->prj[p].color), P_BOLD, "%s", key);
    putchar('\n');
    return X_OK_;
}

static int cmd_move(board_t *b, const me_t *m, const opt_t *o)
{
    int  code, i;
    char msg[600];
    if (o->narg < 2)
        return fail(X_USAGE, "give a task and a column: dcboard move SPARK-42 doing");
    if ((i = which_task(b, o, o->arg[0], &code)) < 0)
        return code;
    const project_t *p = &b->prj[b->item[i].prj];
    sbuf_t           name = {0}; /* "in progress" may come as two words */
    for (int k = 1; k < o->narg; k++) {
        sb_str(&name, k > 1 ? " " : "");
        sb_str(&name, o->arg[k]);
    }
    int col = board_col(p, name.p), was = b->item[i].col;
    if (col < 0) {
        sbuf_t all = {0};
        for (int k = 0; k < p->ncol; k++)
            sb_fmt(&all, "%s%s", k ? ", " : "", p->col[k].id);
        code = fail(X_NONE, "%s has no column %s; there are %s", p->key, name.p, all.p);
        sb_free(&all);
        sb_free(&name);
        return code;
    }
    sb_free(&name);
    tick_t k;
    int    bad = act_move(b, m, i, col, o->place, &k, msg, sizeof msg);
    if (b->item[i].col == col) /* it can have moved even if something went wrong after it */
        show_move(b, i, was);
    show_tick(b, &k);
    return bad ? fail(X_FAIL, "%s", msg) : X_OK_;
}

/* The words from i on as one string. */
static char *join(const opt_t *o, int i)
{
    sbuf_t s = {0};
    sb_str(&s, "");
    for (int k = i; k < o->narg; k++) {
        sb_str(&s, k > i ? " " : "");
        sb_str(&s, o->arg[k]);
    }
    return s.p;
}

static int cmd_start(board_t *b, const me_t *m, const opt_t *o)
{
    int    code, i;
    char   msg[600];
    tick_t k;
    if (!o->narg)
        return fail(X_USAGE, "give a task: dcboard start SPARK-42");
    if ((i = which_task(b, o, o->arg[0], &code)) < 0)
        return code;
    char *note = join(o, 1);
    int   bad = act_start(b, m, i, note, &k, msg, sizeof msg);
    free(note);
    show_tick(b, &k);
    if (bad)
        return fail(X_FAIL, "%s", msg);
    if (!k.started)
        printf("The clock runs for %s already\n", b->item[i].key);
    return X_OK_;
}

static int cmd_stop(board_t *b, const me_t *m, const opt_t *o)
{
    char           msg[600];
    tick_t         k;
    int64_t        at = b->now;
    const entry_t *e = clock_open(b);
    if (o->narg)
        return fail(X_USAGE, "stop takes no task: dcboard stop [--at 16:30]");
    if (!e)
        return fail(X_NONE, "no clock is running");
    if (o->at) {
        int min;
        if (!clock_input(o->at, strlen(o->at), &min))
            return fail(X_USAGE, "%s is not a time of day; try 16:30", o->at);
        at = when_at(b->today, min).t;
        if (at > b->now) /* in the evening before */
            at = when_at(b->today - 1, min).t;
        if (at < e->from.t) {
            char s[32];
            when_fmt(s, e->from);
            return fail(X_USAGE, "the clock was started after %s, on %.10s at %.5s", o->at, s, s + 11);
        }
    }
    int bad = act_stop(b, m, at, &k, msg, sizeof msg);
    show_tick(b, &k);
    return bad ? fail(X_FAIL, "%s", msg) : X_OK_;
}

static int cmd_log(board_t *b, const me_t *m, const opt_t *o)
{
    int     code, i, next;
    char    msg[600], s[24], x[24], day[24];
    when_t  from = {0}, to = {0};
    int64_t over;
    if (o->narg < 2)
        return fail(X_USAGE, "give a task and a time: dcboard log SPARK-42 9:00-10:15");
    if ((i = which_task(b, o, o->arg[0], &code)) < 0)
        return code;
    if (time_input(o->arg + 1, o->narg - 1, b->now, m->day_secs, m->day_start, &from, &to, &next, msg,
                   sizeof msg))
        return fail(X_USAGE, "%s", msg);
    char *note = join(o, next + 1);
    int   bad = act_log(b, m, i, from, to, note, &over, msg, sizeof msg);
    free(note);
    if (bad)
        return fail(X_FAIL, "%s", msg);
    int h, min, h2, min2;
    when_clock(from, &h, &min);
    when_clock(to, &h2, &min2);
    len_fmt(s, sizeof s, to.t - from.t);
    date_human(day, sizeof day, when_day(from), b->today);
    paint(stdout, series(b->prj[b->item[i].prj].color), P_BOLD, "%s", b->item[i].key);
    paint(stdout, P_PLAIN, P_BOLD, "  %s", s);
    paint(stdout, DK_DIM, 0, "  %s %02d:%02d-%02d:%02d\n", day, h, min, h2, min2);
    if (over >= 60) {
        len_fmt(x, sizeof x, over);
        paint(stdout, DK_WARN, 0, "%s %s of it was recorded already\n", sign(S_NOTE), x);
    }
    return X_OK_;
}

static int cmd_status(const char *dir, const opt_t *o, int64_t now)
{
    now_t w;
    int   on = clock_status(dir, now, &w);
    if (o->json && !on)
        puts("null");
    else if (o->json)
        json_status(&w, now);
    else if (on)
        show_status(&w, now);
    return on ? X_OK_ : X_NONE;
}

static int cmd_report(board_t *b, const me_t *m, const opt_t *o)
{
    int      today = day_shifted(when_local(b->now), m->day_start), code;
    ask_t    q = {.by = BY_TASK, .prj = -1, .day_start = m->day_start};
    int64_t  secs;
    report_t r;
    if (o->narg)
        return fail(X_USAGE, "report takes only options; dcboard --help tells them");
    if (o->project && (q.prj = which_project(b, o, &code)) < 0)
        return code;
    if (o->by) {
        for (q.by = 0; q.by < BY_COUNT && strcmp(o->by, BY_NAME[q.by]); q.by++)
            ;
        if (q.by == BY_COUNT)
            return fail(X_USAGE, "--by is project, task, tag, day or log");
    }
    if (o->round) {
        if (!len_parse(o->round, strlen(o->round), m->day_secs, &secs) || secs > 86400)
            return fail(X_USAGE, "%s is not a length of time; try 15m", o->round);
        q.round = (int)secs;
    }
    report_span(o->period == MONTH ? SPAN_MONTH : o->period == YEAR ? SPAN_YEAR : SPAN_WEEK, today,
                -(o->period == LAST_WEEK), &q.from, &q.to);
    if (o->from || o->to) {
        if (!o->from || o->period)
            return fail(X_USAGE, o->from ? "give --from or a period, not both" : "--to needs --from");
        if (!date_input_past(o->from, today, &q.from))
            return fail(X_USAGE, "%s is not a day; try 1.12., mon or 2026-12-01", o->from);
        q.to = today;
        if (o->to && !date_input_past(o->to, today, &q.to))
            return fail(X_USAGE, "%s is not a day; try 7.12., fri or 2026-12-07", o->to);
        if (q.to < q.from)
            return fail(X_USAGE, "the period ends before it begins");
    }
    report_make(&r, b, &q);
    if (o->csv)
        report_csv(&r, b);
    else if (o->json)
        report_json(&r, b);
    else
        report_show(&r, b);
    report_free(&r);
    return X_OK_;
}

static int cmd_project(board_t *b, const opt_t *o)
{
    char   key[16], msg[600];
    sbuf_t name = {0};
    if (!o->narg) {
        if (!b->nprj)
            puts("There are no projects yet. Make one with: dcboard project KEY NAME");
        show_projects(b);
        return X_OK_;
    }
    snprintf(key, sizeof key, "%s", o->arg[0]);
    for (char *c = key; *c; c++)
        if (*c >= 'a' && *c <= 'z')
            *c -= 32;
    for (int i = 1; i < o->narg; i++) {
        sb_str(&name, i > 1 ? " " : "");
        sb_str(&name, o->arg[i]);
    }
    int bad = act_project(b, key, name.len ? name.p : key, msg, sizeof msg);
    sb_free(&name);
    if (bad)
        return fail(X_FAIL, "%s", msg);
    paint(stdout, series((int)(hash_str(key) % 8) + 1), P_BOLD, "%s", key);
    putchar('\n');
    return X_OK_;
}

static int64_t time_now(void)
{
    sense_t s; /* the tests can tell the time there */
    sense(&s);
    return s.wall;
}

enum { LIST, SHOW, CHECK, REPORT, STATUS, PROJECT, ADD, MOVE, START, STOP, LOG, RENUMBER, NONE };

static int cmd_renumber(board_t *b, const opt_t *o)
{
    char file[PATH_MAX], dir[PATH_MAX * 2], key[KEY_MAX], msg[600];
    if (o->narg != 1)
        return fail(X_USAGE, "give the file of one task: dcboard renumber projects/SPARK/copy.md");
    /* As it is from this folder, or from the board. */
    snprintf(dir, sizeof dir, "%s/%s", b->dir, o->arg[0]);
    if (!realpath(o->arg[0], file) && !realpath(dir, file))
        return fail(X_NONE, "%s: %s", o->arg[0], strerror(errno));
    for (int p = 0; realpath(b->dir, dir) && p < b->nprj; p++) {
        char   in[64];
        size_t n = strlen(dir), k = (size_t)snprintf(in, sizeof in, "/projects/%s/", b->prj[p].key);
        if (strncmp(file, dir, n) || strncmp(file + n, in, k) || strchr(file + n + k, '/') ||
            strlen(file) < n + k + 4 || strcmp(file + strlen(file) - 3, ".md") || file[n + k] == '.')
            continue;
        if (act_renumber(b, p, file + n + k, key, msg, sizeof msg))
            return fail(X_FAIL, "%s", msg);
        puts(key);
        return X_OK_;
    }
    return fail(X_USAGE, "%s is not a task of this board", o->arg[0]);
}

static int with_board(int cmd, const char *dir, int named, int writes, const me_t *m, const opt_t *o)
{
    board_t b;
    int     code;
    /* The time is asked after the lock, so that it goes on from what others wrote. */
    if (board_open(&b, dir, time_now(), m->day_secs)) {
        if (named || errno != ENOENT)
            return fail(X_NONE, "%s: %s", dir, strerror(errno));
        if (cmd == LIST && o->json) {
            puts("[]");
            return X_OK_;
        }
        puts("There is no board yet. Begin with: dcboard project KEY NAME");
        return cmd == SHOW || writes ? X_NONE : X_OK_;
    }
    switch (cmd) {
    case LIST: code = cmd_list(&b, m, o); break;
    case SHOW: code = cmd_show(&b, o); break;
    case CHECK:
        board_check(&b);
        code = show_check(&b) ? X_FAIL : X_OK_;
        break;
    case REPORT: code = cmd_report(&b, m, o); break;
    case PROJECT: code = cmd_project(&b, o); break;
    case ADD: code = cmd_add(&b, o); break;
    case MOVE: code = cmd_move(&b, m, o); break;
    case START: code = cmd_start(&b, m, o); break;
    case STOP: code = cmd_stop(&b, m, o); break;
    case LOG: code = cmd_log(&b, m, o); break;
    case RENUMBER: code = cmd_renumber(&b, o); break;
    default: { /* a project or a task, but there is no terminal for the screen */
        opt_t p = *o;
        if (strchr(o->arg[0], '-')) {
            code = cmd_show(&b, o);
            break;
        }
        if (board_project(&b, o->arg[0]) < 0) {
            code = fail(X_USAGE, "there is no command or project %s; dcboard --help tells more", o->arg[0]);
            break;
        }
        p.project = o->arg[0];
        p.narg = 0;
        code = cmd_list(&b, m, &p);
    }
    }
    board_close(&b);
    return code;
}

static int run(const opt_t *all, const me_t *m)
{
    static const char *const CMD[NONE] = {"list", "show", "check", "report", "status", "project",
                                          "add",  "move", "start", "stop",   "log", "renumber"};
    opt_t o = *all;
    int   cmd = 0, lock[2];
    char  dir[4096], msg[4300];
    now_t w;
    if (o.narg) {
        for (cmd = 0; cmd < NONE && strcmp(o.arg[0], CMD[cmd]); cmd++)
            ;
        /* dcboard SPARK or dcboard SPARK-42 opens it */
        char project[11];
        int  num;
        size_t n = strlen(o.arg[0]);
        if (cmd == NONE && (o.narg > 1 || (!project_valid(o.arg[0], n) &&
                                           !key_split(o.arg[0], n, project, &num))))
            return fail(X_USAGE, "there is no command %s; dcboard --help tells more", o.arg[0]);
        if (cmd != NONE) {
            o.arg++;
            o.narg--;
        }
    }
    int writes = (cmd >= ADD && cmd < NONE) || (cmd == PROJECT && o.narg);
    int named = me_board(m, o.board, dir, sizeof dir);
    if (named < 0)
        return fail(X_FAIL, "there is no home directory; tell the board with --board");
    if ((cmd == NONE || (!all->narg && !o.json && !o.all && !o.project)) && isatty(0) && isatty(1)) {
        int r = ui_run(m, dir, named, cmd == NONE ? o.arg[0] : NULL, o.color, msg, sizeof msg);
        if (r != UI_NONE)
            return r ? fail(r == UI_NOT_FOUND ? X_NONE : X_FAIL, "%s", msg) : X_OK_;
    }
    if (cmd == STATUS)
        return cmd_status(dir, &o, time_now());
    /* The clock is stopped wherever it runs, not only on the board of this folder. */
    if (cmd == STOP && !o.board && now_read(&w) && !access(w.board, F_OK)) {
        snprintf(dir, sizeof dir, "%s", w.board);
        named = 1;
    }
    if (!named && cmd == PROJECT && writes && mkdir_all(dir))
        return fail(X_FAIL, "%s: %s", dir, strerror(errno));
    int code = writes && me_lock(dir, cmd >= MOVE, lock, msg, sizeof msg) ? fail(X_FAIL, "%s", msg) : X_OK_;
    if (code == X_OK_)
        code = with_board(cmd, dir, named, writes, m, &o);
    if (writes)
        me_unlock(lock);
    return code;
}

int main(int argc, char **argv)
{
    opt_t o = {0};
    me_t  m;
    setlocale(LC_CTYPE, "");
    tzset();
    o.arg = xcalloc((size_t)argc + 1, sizeof *o.arg);
    o.tag = xcalloc((size_t)argc + 1, sizeof *o.tag);
    char **arg = o.arg;
    int    code = options(argc, argv, &o);
    if (code)
        code--;
    else {
        me_load(&m);
        code = run(&o, &m);
    }
    free(arg);
    free(o.tag);
    if ((fflush(stdout) || ferror(stdout)) && !code)
        code = fail(X_FAIL, "the output could not be written");
    return code;
}
