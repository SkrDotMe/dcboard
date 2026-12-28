/* ui.c - the board, one task, the week, the report, and what is asked from the user
 *
 * Every change goes the same way: the locks are taken, the board is read again,
 * the action is done to what is on the disk, and the screen shows the result. So
 * the screen never decides anything from old data. */
/* Nothing here is slow, and this is a third of the program. */
#pragma GCC optimize("Os")

#include "ui.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/signalfd.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "act.h"
#include "input.h"
#include "paint.h"
#include "report.h"
#include "screen.h"
#include "show.h"
#include "terminal.h"
#include "undo.h"
#include "utf8.h"
#include "watch.h"

#define MIN_W   60
#define MIN_H   16
#define COL_MIN 18
#define MAX_VC  (MAX_COLS * 4)
#define CTRL(c) ((c) & 31)

/* A column on the screen. When all projects are shown, those with the same id in
 * different projects are one. */
typedef struct {
    char id[33], title[64];
    int  role, limit, all, hidden; /* all = tasks in it, also those not shown */
    int *it, n, top;
} vcol_t;

enum { L_BLANK, L_HEAD, L_FIELD, L_TEXT, L_CHECK, L_ENTRY, L_MOVE };
enum { V_BOARD, V_LIST, V_WEEK, V_DAY, V_REPORT, V_TODAY };
enum { T_LATE, T_DUE, T_DOING, T_DONE, T_COUNT }; /* the parts of today */
enum { O_COLUMN, O_DUE, O_PRIO, O_TIME, O_KEY, O_COUNT };

/* A place on the screen that the mouse can click. The last one drawn is on top. */
enum { H_NONE, H_KEY, H_COL, H_CARD, H_ROW, H_CELL, H_LINE, H_POP };
typedef struct {
    int x, y, w, h, kind, a, b;
} hit_t;
enum { F_TITLE, F_STATUS, F_PRIO, F_TAGS, F_DUE, F_EST, F_COUNT };

/* A task in the week view. */
typedef struct {
    char    key[KEY_MAX];
    int     item, prj;
    int64_t day[7], secs;
} wrow_t;

/* A line of the task view. */
typedef struct {
    int         kind, n; /* a field, or the number of a checklist item */
    size_t      a, b;    /* of the text */
    int         first;   /* the first line of an item, not one that goes on */
    const char *head;
    const void *what;
} tline_t;

static struct {
    const me_t *m;
    char        dir[PATH_MAX];
    board_t     b;
    int         loaded;
    int64_t     read_at; /* monotonic seconds */
    int         prj;     /* -1 = all */
    vcol_t      col[MAX_VC];
    int         ncol, first; /* first = the leftmost one on the screen */
    int         c, r;        /* the chosen column and row */
    char        key[KEY_MAX]; /* the chosen task, "" if the column is empty */

    int      task; /* the task view is open */
    sbuf_t   text;
    tline_t *line;
    int      nline, cline, tsel, ttop;

    char    filter[256]; /* of the board and the list */
    char   *pass;        /* the tasks that it lets through */
    int     npass;
    sbuf_t *body;        /* the files, if the filter needs them */

    int    *list, nlist, lsel, ltop, order;
    int     help, htop;

    hit_t   hit[600];
    int     nhit, mouse, dragging, mx, my;
    char    drag[KEY_MAX]; /* the card that is held, "" = none */
    hit_t   click;         /* the last one, for a double click */
    int64_t click_at;
    int     watch, stale;  /* inotify; something has changed on the disk */

    int      view;
    int      day;  /* the chosen one, in the week and day views */
    wrow_t  *week; /* and one row more than there are tasks: the whole day */
    int      nweek, wsel, wtop;
    char     wkey[KEY_MAX]; /* the chosen row, "" = the whole day */
    report_t rep;           /* what the view shows; its entries are of the board b */
    int      dsel, dtop;
    char     did[9]; /* the chosen entry of the day */
    int      span, off, by, rsel, rtop;
    int      own_from, own_to; /* two dates that the user gave, or NO_DAY */

    sense_t sense; /* when it was last looked, was the user there */
    gap_t   gap[4];
    int     ngap, answering;

    undo_t undo;
    deed_t deed;
    int    lock[2];
    char   msg[700];
    int    msg_role;
    now_t  clock;
    int    runs;

    const char *pop_title; /* a list to choose from */
    char      (*pop)[80];
    int        *pop_role;
    int         npop, psel, ptop;
    const char *ask; /* a line to type */
    void      (*typed)(void); /* called when it changes */
    int         first_step; /* there is no project yet: 1 its name is asked, 2 its key */
    char        first_name[96];
    int         intro; /* the window that tells the basics is open */
    char        in[2048];
    size_t      at;

    unsigned char buf[4096];
    size_t        nbuf;
    int           sig, quit, paste, choice; /* choice = the theme */
} g;

static void say(int role, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

static void say(int role, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g.msg, sizeof g.msg, fmt, ap);
    va_end(ap);
    g.msg_role = role;
}

static int64_t wall(void)
{
    sense_t s;
    sense(&s);
    return s.wall;
}

static int64_t mono(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec;
}

static int64_t millis(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void hit(int x, int y, int w, int h, int kind, int a, int b)
{
    if (g.nhit < (int)ARRAY_LEN(g.hit))
        g.hit[g.nhit++] = (hit_t){x, y, w, h, kind, a, b};
}

static hit_t hit_at(int x, int y)
{
    for (int i = g.nhit; i-- > 0;) {
        const hit_t *h = &g.hit[i];
        if (x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h)
            return *h;
    }
    return (hit_t){.kind = H_NONE};
}

static int plain(int role) { return role == P_PLAIN ? DK_TEXT : role; }

/* --------------------------------------------------------- what is shown */

static int is_done(const item_t *it) { return it->col >= 0 && g.b.prj[it->prj].col[it->col].done; }

static vcol_t *vcol(const char *id, const char *title)
{
    for (int i = 0; i < g.ncol; i++)
        if (!strcmp(g.col[i].id, id))
            return &g.col[i];
    if (g.ncol == MAX_VC)
        return NULL;
    vcol_t *v = &g.col[g.ncol++];
    int     top = v->top, *it = v->it;
    *v = (vcol_t){.top = top, .it = it, .role = DK_BAD};
    snprintf(v->id, sizeof v->id, "%s", id);
    snprintf(v->title, sizeof v->title, "%s", title);
    return v;
}

static void no_bodies(void)
{
    for (int i = 0; g.body && i < g.b.nitem; i++)
        sb_free(&g.body[i]);
    free(g.body);
    g.body = NULL;
}

/* Which tasks have the words of the filter. A word that means nothing (yet) is passed
 * over, as this is done at every key. */
static void sift(void)
{
    char   copy[sizeof g.filter], *word[64], *save;
    int    n = 0, texts = 0;
    item_t none = {0};
    none.t.title = none.t.status = (char[]){""};
    g.pass = xrealloc(g.pass, (size_t)g.b.nitem + 1);
    memset(g.pass, 1, (size_t)g.b.nitem + 1);
    memcpy(copy, g.filter, sizeof copy);
    for (char *w = strtok_r(copy, " ", &save); w && n < 64 && g.b.nprj; w = strtok_r(NULL, " ", &save)) {
        if ((strchr("-#@!", w[0]) && !w[1]) || board_match(&g.b, &none, &w, 1, NULL, 0) < 0)
            continue;
        const char *x = w + (w[0] == '-');
        texts |= !strchr("#@!", x[0]) && strncmp(x, "due:", 4);
        word[n++] = w;
    }
    if (texts && !g.body) {
        g.body = xcalloc((size_t)g.b.nitem + 1, sizeof *g.body);
        for (int i = 0; i < g.b.nitem; i++) {
            char path[64];
            board_path(&g.b, &g.b.item[i], path, sizeof path);
            if (store_read(g.b.fd, path, TASK_MAX_FILE, &g.body[i], NULL))
                g.body[i].len = 0;
        }
    }
    g.npass = 0;
    for (int i = 0; i < g.b.nitem; i++) {
        const item_t *it = &g.b.item[i];
        const sbuf_t *t = texts ? &g.body[i] : NULL;
        size_t        at = !t ? 0 : it->t.body < t->len ? it->t.body : t->len;
        g.pass[i] = !n || board_match(&g.b, it, word, n, t ? t->p + at : NULL, t ? t->len - at : 0) == 1;
        g.npass += g.pass[i] && (g.prj < 0 || it->prj == g.prj);
    }
}

static void arrange(void)
{
    sift();
    char tops[MAX_VC][33];
    int  top[MAX_VC], n = g.ncol, found = 0;
    for (int i = 0; i < n; i++) {
        memcpy(tops[i], g.col[i].id, sizeof tops[i]);
        top[i] = g.col[i].top;
    }
    g.ncol = 0;
    for (int p = 0; p < g.b.nprj; p++) {
        const project_t *q = &g.b.prj[p];
        for (int c = 0; c < q->ncol && (g.prj < 0 || g.prj == p); c++) {
            vcol_t *v = vcol(q->col[c].id, q->col[c].title);
            if (v && v->role == DK_BAD) {
                v->role = col_role(q, c);
                v->limit = g.prj >= 0 ? q->col[c].limit : 0; /* a limit is of one project */
            }
        }
    }
    for (int i = 0; i < g.b.nitem; i++) {
        const item_t *it = &g.b.item[i];
        if (g.prj >= 0 && it->prj != g.prj)
            continue;
        vcol_t *v = vcol(it->col >= 0 ? g.b.prj[it->prj].col[it->col].id : "?",
                         "? Not in any column");
        if (!v)
            continue;
        v->all++;
        if (!g.pass[i])
            continue;
        if (is_done(it) && it->t.done != NO_DAY && it->t.done < g.b.today - g.m->done_days) {
            v->hidden++;
            continue;
        }
        if (!(v->n & (v->n - 1))) /* it doubles at 1, 2, 4, 8... */
            v->it = xrealloc(v->it, (size_t)(v->n ? v->n * 2 : 1) * sizeof *v->it);
        v->it[v->n++] = i;
    }
    for (int i = 0; i < g.ncol; i++) {
        g.col[i].top = 0;
        for (int k = 0; k < n; k++)
            if (!strcmp(tops[k], g.col[i].id))
                g.col[i].top = top[k];
        for (int k = 0; k < g.col[i].n && g.key[0]; k++)
            if (!strcmp(g.b.item[g.col[i].it[k]].key, g.key)) {
                g.c = i;
                g.r = k;
                found = 1;
            }
    }
    if (g.c >= g.ncol)
        g.c = g.ncol ? g.ncol - 1 : 0;
    /* The other views have also tasks that the board does not show. */
    if (!found && (g.task || g.view != V_BOARD) && (!g.key[0] || board_item(&g.b, g.key) >= 0))
        return;
    if (!found) { /* it is gone: the one that is in its place */
        int k = g.ncol ? g.col[g.c].n : 0;
        g.r = g.r >= k ? (k ? k - 1 : 0) : g.r;
        g.key[0] = '\0';
        if (k)
            memcpy(g.key, g.b.item[g.col[g.c].it[g.r]].key, sizeof g.key);
        g.task = 0;
    }
}

static int chosen(void) { return g.key[0] ? board_item(&g.b, g.key) : -1; }

static void lines(void);
static void sums(void);
static void old_questions(void);
static void make_list(void);

static int load(void)
{
    board_t b;
    char    was[11] = "";
    watch_read(g.watch); /* what has come so far is read now */
    g.stale = 0;
    if (g.prj >= 0 && g.loaded)
        memcpy(was, g.b.prj[g.prj].key, sizeof was);
    if (board_open(&b, g.dir, wall(), g.m->day_secs)) {
        say(DK_BAD, "%.300s: %s", g.dir, strerror(errno));
        return -1;
    }
    if (g.loaded) {
        no_bodies();
        board_close(&g.b);
    }
    g.b = b;
    g.watch = watch_board(g.watch, &g.b);
    g.loaded = 1;
    g.read_at = mono();
    if (*was)
        g.prj = board_project(&g.b, was);
    g.runs = clock_status(g.dir, g.b.now, &g.clock);
    arrange();
    sums();
    if (chosen() < 0)
        g.task = 0;
    if (g.task)
        lines();
    old_questions();
    return 0;
}

/* ----------------------------------------------------------------- changes */

/* Takes the locks and reads the board. The number of the chosen task, or -1 and a
 * message. */
static int begin(int need_task)
{
    char msg[600];
    if (me_lock(g.dir, 1, g.lock, msg, sizeof msg)) {
        say(DK_BAD, "%s", msg);
        return -1;
    }
    char key[KEY_MAX];
    memcpy(key, g.key, sizeof key);
    int bad = load();
    if (!bad && need_task && (!key[0] || strcmp(key, g.key))) {
        say(DK_BAD, key[0] ? "%s is not there any more" : "there is no task here%s", key);
        bad = 1;
    }
    if (bad) {
        me_unlock(g.lock);
        return -1;
    }
    g.b.deed = &g.deed;
    return need_task ? chosen() : 0;
}

/* After an action: what it did can be undone, also if only a part succeeded. */
static void finish(int bad, const char *msg, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

static void finish(int bad, const char *msg, const char *fmt, ...)
{
    va_list ap;
    g.b.deed = NULL;
    if (g.deed.n) {
        va_start(ap, fmt);
        vsnprintf(g.deed.what, sizeof g.deed.what, fmt, ap);
        va_end(ap);
        if (!bad)
            say(DK_GOOD, "%s", g.deed.what);
        undo_push(&g.undo, &g.deed);
    }
    deed_free(&g.deed);
    if (bad)
        say(DK_BAD, "%s", msg);
    int  role = g.msg_role;
    char keep[sizeof g.msg];
    memcpy(keep, g.msg, sizeof keep);
    if (!load())
        say(role, "%s", keep);
    me_unlock(g.lock);
}

/* What the clock did, after what is said already: SPARK-42 1:24, now SPARK-51 */
static void say_tick(const tick_t *k)
{
    char   len[24];
    size_t n = strlen(g.msg);
    len_fmt(len, sizeof len, k->secs);
    if (g.msg_role == DK_BAD)
        return;
    if (k->stopped)
        n += (size_t)snprintf(g.msg + n, sizeof g.msg - n, "   %s %s %s", sign(S_STOP), k->was.key, len);
    if (k->started && n < sizeof g.msg)
        snprintf(g.msg + n, sizeof g.msg - n, "   %s %s", sign(S_RUN), k->is.key);
}

static void over_limit(int item)
{
    if (item < 0 || g.msg_role == DK_BAD || g.b.item[item].col < 0)
        return;
    const item_t *it = &g.b.item[item];
    const col_t  *c = &g.b.prj[it->prj].col[it->col];
    int           n = board_count(&g.b, it->prj, it->col);
    size_t        len = strlen(g.msg);
    if (c->limit && n > c->limit) {
        snprintf(g.msg + len, sizeof g.msg - len, "   %s %s has %d/%d", sign(S_NOTE), c->title, n, c->limit);
        g.msg_role = DK_WARN;
    }
}

/* ------------------------------------------------------------- the drawing */

/* The row under the last one of a view: a question takes one. */
static int bottom(void) { return scr_h - 1 - (g.ngap > 0); }

/* How many bytes of s go on a line of w cells, cut between words if possible. */
static size_t wrap(const char *s, size_t n, int w)
{
    int    used = 0, cells, ok;
    size_t i = 0, space = 0;
    while (i < n) {
        size_t k = utf8_cluster((const unsigned char *)s + i, n - i, &cells, &ok);
        if (used + cells > w)
            return space ? space : i ? i : k;
        if (s[i] == ' ')
            space = i + 1;
        used += cells;
        i += k;
    }
    return n;
}

static int tags_line(const item_t *it, int x, int y, int w, int bg, int draw)
{
    int used = 0;
    for (int i = 0; i < it->t.ntags; i++) {
        const char *t = it->t.tags[i];
        int         n = text_cells(t, strlen(t)) + 1;
        if (used + (used > 0) + n > w)
            break;
        used += used > 0;
        if (draw) { /* not every color is seen on the background of the choice */
            int fg = bg == DK_SEL_BG ? DK_SEL_FG : tag_role(t);
            scr_str(x + used, y, fg, bg, 0, "#");
            scr_text(x + used + 1, y, n - 1, fg, bg, 0, t, strlen(t));
        }
        used += n;
    }
    return used;
}

/* One card in w cells. Returns its height; draws only if draw is set, and only
 * between the rows y0 and y1. */
static int card(int item, int x, int y, int w, int y1, int sel, int draw)
{
    const item_t *it = &g.b.item[item];
    const char   *s = it->t.title;
    size_t        n = strlen(s);
    int           h = 1, bg = sel ? DK_SEL_BG : DK_BG, done = is_done(it), in = w - 2;
    int           fg = sel ? DK_SEL_FG : done ? DK_DIM : DK_TEXT;
    char          due[40], time[64], checks[24] = "";
    due_text(&g.b, it, due, sizeof due);
    time_text(it, time, sizeof time);
    if (it->t.checks)
        snprintf(checks, sizeof checks, "%d/%d", it->t.checked, it->t.checks);
    if (it->t.err[0]) {
        s = it->t.err;
        n = strlen(s);
        fg = DK_BAD;
    }
    int rows = 1 + 1 + (wrap(s, n, in) < n) + (*due || *checks) + (*time != 0) +
               (tags_line(it, 0, 0, in, 0, 0) > 0);
    if (!draw)
        return rows;
#define ROW (y + h < y1)
    scr_fill(x, y, w, rows < y1 - y ? rows : y1 - y, bg);
    for (int i = 0; sel && i < rows && y + i < y1; i++) /* seen without colors, too */
        scr_str(x, y + i, DK_ACCENT, bg, P_BOLD, paint_ascii ? "|" : "▌");
    int used = 1 + scr_str(x + 1, y, sel ? DK_SEL_FG : series(g.b.prj[it->prj].color), bg, P_BOLD, it->key);
    if (PRIO_SIGN[it->t.prio] >= 0)
        used += 1 + scr_str(x + used + 1, y, plain(PRIO_ROLE[it->t.prio]), bg, P_BOLD,
                            sign(PRIO_SIGN[it->t.prio]));
    if (it->t.err[0])
        scr_str(x + used + 1, y, DK_BAD, bg, P_BOLD, sign(S_NOTE));
    if (it->running)
        scr_str(x + used + 1, y, DK_GOOD, bg, P_BOLD, sign(S_RUN));
    size_t k = wrap(s, n, in);
    if (ROW)
        scr_text(x + 1, y + h, in, fg, bg, sel ? P_BOLD : 0, s, k);
    h++;
    if (k < n) {
        if (ROW)
            scr_text(x + 1, y + h, in, fg, bg, sel ? P_BOLD : 0, s + k, n - k);
        h++;
    }
    if (*due || *checks) {
        if (ROW) {
            int d = *due ? scr_text(x + 1, y + h, in, plain(due_role(&g.b, it)), bg, 0, due, strlen(due)) + 1 : 0;
            if (d + (int)strlen(checks) <= in)
                scr_str(x + 1 + in - (int)strlen(checks), y + h,
                        it->t.checked == it->t.checks ? DK_GOOD : sel ? DK_SEL_FG : DK_DIM, bg, 0, checks);
        }
        h++;
    }
    if (*time) {
        if (ROW) {
            int d = scr_text(x + 1, y + h, in, plain(time_role(it)), bg, 0, time, strlen(time)) + 2;
            int bar = in - d - 1 > 8 ? 8 : in - d - 1;
            int full = it->estimate && bar > 0 ? (int)(it->secs * bar / it->estimate) : 0;
            full = full > bar ? bar : !full && it->secs ? 1 : full;
            for (int i = 0; it->estimate && bar >= 3 && i < bar; i++)
                scr_str(x + d + i, y + h, i < full ? plain(time_role(it)) : DK_LINE, bg, 0,
                        sign(i < full ? S_FULL : S_EMPTY));
        }
        h++;
    }
    if (it->t.ntags && ROW)
        tags_line(it, x + 1, y + h, in, bg, 1);
#undef ROW
    return rows;
}

static int per_screen(void)
{
    int n = scr_w / (COL_MIN + 2);
    return n < g.ncol ? n : g.ncol;
}

static void draw_board(void)
{
    int  n = per_screen(), y0 = 4, y1 = bottom() - 1;
    char s[64];
    if (!g.ncol)
        return;
    if (g.c < g.first)
        g.first = g.c;
    if (g.c >= g.first + n)
        g.first = g.c - n + 1;
    if (g.first > g.ncol - n)
        g.first = g.ncol - n;
    int w = (scr_w - 1) / n;
    for (int i = 0; i < n; i++) {
        vcol_t *v = &g.col[g.first + i];
        int     x = 1 + i * w, in = w - 2, on = g.first + i == g.c;
        int     over = v->limit && v->all > v->limit;
        hit(x - 1, 2, w, y1 - 1, H_COL, g.first + i, 0);
        snprintf(s, sizeof s, v->limit ? "%d/%d" : "%d", v->all, v->limit);
        int c = (int)strlen(s);
        int t = scr_text(x + 1, 2, in - c - 2, v->role, DK_BG, P_BOLD, v->title, strlen(v->title));
        scr_str(x + t + 2, 2, over ? DK_BAD : DK_DIM, DK_BG, over ? P_BOLD : 0, s);
        if (over && t + 2 + c + 10 <= in)
            scr_str(x + t + 3 + c, 2, DK_BAD, DK_BG, P_BOLD, "too many");
        for (int k = 0; k < in; k++)
            scr_str(x + k, 3, on ? DK_ACCENT : DK_LINE, DK_BG, 0, sign(on ? S_FULL : S_EMPTY));
        /* The chosen card has to be seen. */
        if (on && g.r < v->top)
            v->top = g.r;
        if (v->top >= v->n)
            v->top = v->n ? v->n - 1 : 0;
        /* When there is room again, it scrolls back. */
        for (int k = v->n, h = -1; v->top && k-- > 0;) {
            h += card(v->it[k], 0, 0, in, 0, 0, 0) + 1;
            if (h > y1 - y0)
                break;
            if (k < v->top)
                v->top = k;
        }
        while (on && v->top < g.r) {
            int h = 0;
            for (int k = v->top; k <= g.r; k++)
                h += card(v->it[k], 0, 0, in, 0, 0, 0) + (k < g.r);
            if (h <= y1 - y0)
                break;
            v->top++;
        }
        int y = y0, k = v->top;
        for (; k < v->n && y < y1; k++) {
            int h = card(v->it[k], x, y, in, y1, on && k == g.r, 1);
            hit(x - 1, y, w, y + h + 1 > y1 ? y1 - y : h + 1, H_CARD, g.first + i, k);
            if (y + h > y1)
                break; /* a part of it is seen */
            y += h + 1;
        }
        if (v->top) {
            snprintf(s, sizeof s, " %s%d ", paint_ascii ? "^" : "↑", v->top);
            scr_str(x + in - text_cells(s, strlen(s)), 3, DK_DIM, DK_BG, 0, s);
        }
        if (k < v->n) {
            snprintf(s, sizeof s, "%s%d more", paint_ascii ? "v" : "↓", v->n - k);
            scr_str(x + 1, y1, DK_DIM, DK_BG, 0, s);
        } else if (v->hidden) {
            snprintf(s, sizeof s, "%d older", v->hidden);
            scr_str(x + 1, y1, DK_DIM, DK_BG, 0, s);
        }
        if (!v->n && on)
            scr_str(x + 1, y0, DK_DIM, DK_BG, 0, g.filter[0] ? "nothing found" : "n: a new task");
    }
    if (g.dragging) { /* where the card would go */
        hit_t t = hit_at(g.mx, g.my);
        if (t.kind == H_CARD || t.kind == H_COL) {
            const vcol_t *v = &g.col[t.a];
            int           y = y0 - 1;
            for (int i = 0; i < g.nhit; i++) /* the last card that is seen in the column */
                if (t.kind == H_COL && g.hit[i].kind == H_CARD && g.hit[i].a == t.a && v->n)
                    y = g.hit[i].y + g.hit[i].h - 1;
            if (t.kind == H_CARD)
                y = g.my >= t.y + t.h / 2 ? t.y + t.h - 1 : t.y - 1;
            for (int k = 1; k < w - 1; k++)
                scr_str(t.x + k, y, DK_GOOD, DK_BG, P_BOLD, sign(S_FULL));
        }
    }
    if (g.first) {
        snprintf(s, sizeof s, "%s%d", paint_ascii ? "<" : "‹", g.first);
        scr_str(0, 1, DK_ACCENT, DK_BG, P_BOLD, s);
    }
    if (g.first + n < g.ncol) {
        snprintf(s, sizeof s, "%d%s", g.ncol - g.first - n, paint_ascii ? ">" : "›");
        scr_str(scr_w - text_cells(s, strlen(s)), 1, DK_ACCENT, DK_BG, P_BOLD, s);
    }
}

/* ---------------------------------------------------------------- one task */

static tline_t *line(int kind)
{
    GROW(g.line, g.nline, g.cline);
    tline_t *l = &g.line[g.nline++];
    *l = (tline_t){.kind = kind, .first = 1};
    return l;
}

typedef struct {
    int64_t     t;
    const void *p;
} timed_t;

static int latest(const void *x, const void *y)
{
    int64_t a = ((const timed_t *)x)->t, b = ((const timed_t *)y)->t;
    if (a == b) { /* of the same second, the one that was written later */
        const char *p = ((const timed_t *)x)->p, *q = ((const timed_t *)y)->p;
        return (p < q) - (p > q);
    }
    return (a < b) - (a > b);
}

static void lines(void)
{
    int      i = chosen(), checks = 0, fence = 0, n = 0, cap = 0;
    size_t   pos, a, b, at, say_at;
    timed_t *v = NULL;
    char     path[64];
    g.nline = 0;
    if (i < 0)
        return;
    const item_t *it = &g.b.item[i];
    board_path(&g.b, it, path, sizeof path);
    if (store_read(g.b.fd, path, TASK_MAX_FILE, &g.text, NULL))
        g.text.len = 0;
    for (int f = 0; f < F_COUNT && !it->t.err[0]; f++)
        line(L_FIELD)->n = f;
    line(L_BLANK);
    pos = it->t.err[0] || it->t.body > g.text.len ? 0 : it->t.body;
    while (next_line(g.text.p, g.text.len, &pos, &a, &b)) {
        const char *s = g.text.p + a;
        int         mark = b - a >= 3 && (!memcmp(s, "```", 3) || !memcmp(s, "~~~", 3));
        int         check = !fence && !mark && task_check_line(s, b - a, &at, &say_at);
        fence ^= mark;
        for (int first = 1; first || a < b; first = 0) {
            size_t   k = wrap(g.text.p + a, b - a, scr_w - 6);
            tline_t *l = line(check ? L_CHECK : L_TEXT);
            l->a = a;
            l->b = a + k;
            l->first = first;
            l->n = check ? checks : fence || mark;
            a += k;
        }
        checks += check;
    }
    for (int w = 0; w < g.b.nwho; w++)
        for (int k = 0; k < g.b.who[w].l.nentry; k++)
            if (g.b.who[w].l.entry[k].item == i) {
                GROW(v, n, cap);
                v[n++] = (timed_t){g.b.who[w].l.entry[k].from.t, &g.b.who[w].l.entry[k]};
            }
    if (n) {
        qsort(v, (size_t)n, sizeof *v, latest);
        line(L_BLANK);
        line(L_HEAD)->head = "Time";
        for (int k = 0; k < n; k++)
            line(L_ENTRY)->what = v[k].p;
    }
    n = 0;
    for (int w = 0; w < g.b.nwho; w++)
        for (int k = 0; k < g.b.who[w].l.nmove; k++) {
            const move_t *m = &g.b.who[w].l.move[k];
            if (m->task.uid[0] && it->t.uid[0] ? strcmp(m->task.uid, it->t.uid) : strcmp(m->task.key, it->key))
                continue;
            GROW(v, n, cap);
            v[n++] = (timed_t){m->at.t, m};
        }
    if (n) {
        qsort(v, (size_t)n, sizeof *v, latest);
        line(L_BLANK);
        line(L_HEAD)->head = "Moves";
        for (int k = 0; k < n; k++)
            line(L_MOVE)->what = v[k].p;
    }
    free(v);
    if (g.tsel >= g.nline)
        g.tsel = g.nline - 1;
}

static int can_choose(int l)
{
    return l >= 0 && l < g.nline &&
           (g.line[l].kind == L_FIELD || g.line[l].kind == L_ENTRY || (g.line[l].kind == L_CHECK && g.line[l].first));
}

static void draw_field(const item_t *it, int f, int y, int bg)
{
    static const char *const NAME[F_COUNT] = {"Title", "Status", "Priority", "Tags", "Due", "Estimate"};
    const project_t         *p = &g.b.prj[it->prj];
    int                      x = 14, w = scr_w - 16;
    char                     d[24], h[24], s[96];
    scr_str(3, y, bg == DK_SEL_BG ? DK_SEL_FG : DK_DIM, bg, 0, NAME[f]);
    switch (f) {
    case F_TITLE: scr_text(x, y, w, DK_BRIGHT, bg, P_BOLD, it->t.title, strlen(it->t.title)); break;
    case F_STATUS:
        scr_str(x, y, col_role(p, it->col), bg, 0, sign(S_COLUMN));
        scr_str(x + 2, y, col_role(p, it->col), bg, P_BOLD, it->col < 0 ? it->t.status : p->col[it->col].title);
        break;
    case F_PRIO:
        x += PRIO_SIGN[it->t.prio] < 0 ? 0
             : 1 + scr_str(x, y, plain(PRIO_ROLE[it->t.prio]), bg, P_BOLD, sign(PRIO_SIGN[it->t.prio]));
        scr_str(x, y, plain(PRIO_ROLE[it->t.prio]), bg, 0, PRIO_NAME[it->t.prio]);
        break;
    case F_TAGS: tags_line(it, x, y, w, bg, 1); break;
    case F_DUE:
        if (it->t.due == NO_DAY)
            break;
        date_fmt(d, it->t.due);
        date_human(h, sizeof h, it->t.due, g.b.today);
        snprintf(s, sizeof s, "%s  %s%s", d, h, due_role(&g.b, it) == DK_BAD ? ", late" : "");
        scr_str(x, y, plain(due_role(&g.b, it)), bg, 0, s);
        break;
    default:
        time_text(it, s, sizeof s);
        x += scr_str(x, y, plain(time_role(it)), bg, P_BOLD, s);
        if (it->estimate) {
            int64_t full = it->secs * 20 / it->estimate;
            for (int i = 0; i < 20; i++)
                scr_str(x + 2 + i, y, i < full ? plain(time_role(it)) : DK_LINE, bg, 0,
                        sign(i < full ? S_FULL : S_EMPTY));
            x += 24;
        } else if (it->secs)
            x += 2 + scr_str(x + 1, y, DK_DIM, bg, 0, "without an estimate");
        if (it->running)
            scr_str(x, y, DK_GOOD, bg, P_BOLD, sign(S_RUN));
    }
}

static void draw_line(const item_t *it, const tline_t *l, int y, int sel)
{
    int         bg = sel ? DK_SEL_BG : DK_BG, h, m;
    const char *s = g.text.p + l->a;
    size_t      n = l->b - l->a, at, text;
    char        t[160], day[24], len[24];
    if (sel) {
        scr_fill(1, y, scr_w - 2, 1, bg);
        scr_str(1, y, DK_ACCENT, bg, P_BOLD, paint_ascii ? "|" : "▌");
    }
    switch (l->kind) {
    case L_FIELD: draw_field(it, l->n, y, bg); break;
    case L_HEAD: scr_str(3, y, DK_ACCENT, bg, P_BOLD, l->head); break;
    case L_TEXT: {
        int head = !l->n && s[0] == '#' && s[strspn(s, "#")] == ' ';
        scr_text(3, y, scr_w - 5, head ? DK_ACCENT : l->n || (n && s[0] == '>') ? DK_DIM : DK_TEXT, bg,
                 head ? P_BOLD : 0, s, n);
        break;
    }
    case L_CHECK:
        if (l->first && task_check_line(s, n, &at, &text)) {
            int done = s[at] != ' ';
            scr_str(3, y, done ? DK_GOOD : DK_ACCENT, bg, P_BOLD, sign(done ? S_DONE : S_TODO));
            scr_text(5, y, scr_w - 7, sel ? DK_SEL_FG : done ? DK_DIM : DK_TEXT, bg, 0, s + text, n - text);
        } else
            scr_text(5, y, scr_w - 7, DK_DIM, bg, 0, s, n);
        break;
    case L_ENTRY: {
        const entry_t *e = l->what;
        date_human(day, sizeof day, when_day(e->from), g.b.today);
        when_clock(e->from, &h, &m);
        int k = snprintf(t, sizeof t, "%-12s%02d:%02d-", day, h, m);
        if (e->open)
            snprintf(t + k, sizeof t - (size_t)k, "now  ");
        else {
            when_clock(e->to, &h, &m);
            snprintf(t + k, sizeof t - (size_t)k, "%02d:%02d", h, m);
        }
        scr_str(3, y, e->open ? DK_GOOD : sel ? DK_SEL_FG : DK_DIM, bg, 0, t);
        len_fmt(len, sizeof len, (e->open ? g.b.now : e->to.t) - e->from.t);
        scr_str(34 - (int)strlen(len), y, DK_TEXT, bg, P_BOLD, len);
        scr_text(36, y, scr_w - 38, DK_TEXT, bg, 0, e->note, strlen(e->note));
        break;
    }
    case L_MOVE: {
        const move_t *v = l->what;
        date_human(day, sizeof day, when_day(v->at), g.b.today);
        when_clock(v->at, &h, &m);
        snprintf(t, sizeof t, "%-12s%02d:%02d  %s %s %s", day, h, m, v->was, sign(S_TO), v->is);
        scr_str(3, y, DK_DIM, bg, 0, t);
        break;
    }
    default: break;
    }
}

static void draw_task(void)
{
    int i = chosen(), h = bottom() - 3;
    if (i < 0)
        return;
    const item_t *it = &g.b.item[i];
    scr_str(3, 1, series(g.b.prj[it->prj].color), DK_BG, P_BOLD, it->key);
    if (it->t.err[0] || it->t.warn[0])
        scr_str(5 + (int)strlen(it->key), 1, it->t.err[0] ? DK_BAD : DK_WARN, DK_BG, P_BOLD,
                it->t.err[0] ? it->t.err : it->t.warn);
    if (g.tsel < g.ttop)
        g.ttop = g.tsel;
    if (g.tsel >= g.ttop + h)
        g.ttop = g.tsel - h + 1;
    if (g.ttop > g.nline - h)
        g.ttop = g.nline - h;
    if (g.ttop < 0)
        g.ttop = 0;
    for (int k = 0; k < h && g.ttop + k < g.nline; k++)
        hit(0, 2 + k, scr_w, 1, H_LINE, g.ttop + k, 0);
    for (int k = 0; k < h && g.ttop + k < g.nline; k++)
        draw_line(it, &g.line[g.ttop + k], 2 + k, g.ttop + k == g.tsel && can_choose(g.tsel));
    if (g.ttop + h < g.nline)
        scr_str(3, bottom() - 1, DK_DIM, DK_BG, 0, paint_ascii ? "v more" : "↓ more");
}

/* --------------------------------------------------------- the whole screen */

/* What is typed in a field, with the cursor. */
static void draw_typed(int x, int y, int w)
{
    size_t from = 0;
    int    cells, ok;
    while (text_cells(g.in + from, g.at - from) >= w)
        from += utf8_cluster((const unsigned char *)g.in + from, strlen(g.in + from), &cells, &ok);
    scr_text(x, y, w, DK_BRIGHT, DK_PANEL, 0, g.in + from, strlen(g.in + from));
    scr_cursor(x + text_cells(g.in + from, g.at - from), y);
}

static void draw_bars(void)
{
    char s[80], len[24];
    int  y = scr_h - 1, x;
    if (g.view <= V_LIST && !g.task && !g.help && (g.filter[0] || g.typed)) {
        x = 4 + scr_str(4, 1, DK_ACCENT, DK_BG, P_BOLD, "/") + scr_text(5, 1, scr_w - 30, DK_BRIGHT, DK_BG, P_BOLD, g.filter, strlen(g.filter));
        snprintf(s, sizeof s, "%d found", g.npass);
        scr_str(x + 2, 1, g.npass ? DK_DIM : DK_WARN, DK_BG, 0, s);
    }
    scr_fill(0, 0, scr_w, 1, DK_PANEL);
    scr_fill(0, y, scr_w, 1, DK_PANEL);
    int right = scr_w - 1;
    if (g.runs) {
        int64_t secs = wall() - g.clock.from.t;
        len_fmt(len, sizeof len, secs > 0 ? secs : 0);
        if (g.ngap) /* it is not sure that all of it is work */
            strcat(len, "?");
        right -= (int)(strlen(g.clock.task.key) + strlen(len)) + 3;
        scr_str(right, 0, DK_GOOD, DK_PANEL, P_BOLD, sign(S_RUN));
        x = right + 2;
        x += scr_str(x, 0, series(g.clock.color), DK_PANEL, P_BOLD, g.clock.task.key);
        scr_str(x + 1, 0, g.ngap ? DK_WARN : DK_GOOD, DK_PANEL, P_BOLD, len);
    }
    static const char *const TAB[][2] = {{"1", "Board"}, {"2", "List"}, {"3", "Week"}, {"4", "Report"},
                                         {"5", "Today"}};
    int wide = 0, on = g.view < V_DAY ? g.view : g.view - 1, n = ARRAY_LEN(TAB), brief = 0;
    for (int i = 0; i < n; i++)
        wide += (int)strlen(TAB[i][1]) + 4;
    if (right <= wide + 16) { /* only the numbers of the others */
        brief = 1;
        wide = 3 * n + (int)strlen(TAB[on][1]) + 1;
    }
    if (right > wide + 16) {
        right -= wide;
        for (int i = 0, at = right; i < n; i++) {
            int role = i == on ? DK_ACCENT : DK_DIM, attr = i == on ? P_BOLD : 0, name = !brief || i == on;
            hit(at, 0, name ? (int)strlen(TAB[i][1]) + 2 : 1, 1, H_KEY, TAB[i][0][0], 0);
            at += scr_str(at, 0, role, DK_PANEL, attr, TAB[i][0]) + (name ? 1 : 2);
            if (name)
                at += scr_str(at, 0, role, DK_PANEL, attr, TAB[i][1]) + 2;
        }
    }
    if (g.prj >= 0 && (g.view != V_TODAY || g.b.nprj == 1)) { /* today is of all */
        const project_t *p = &g.b.prj[g.prj];
        x = 1 + scr_str(1, 0, series(p->color), DK_PANEL, P_BOLD, p->key);
        if (strcmp(p->name, p->key))
            scr_text(x + 2, 0, right - x - 4, DK_TEXT, DK_PANEL, 0, p->name, strlen(p->name));
    } else {
        snprintf(s, sizeof s, "All %d projects", g.b.nprj);
        scr_str(1, 0, DK_ACCENT, DK_PANEL, P_BOLD, s);
    }
    hit(0, 0, 12, 1, H_KEY, 'P', 0);
    if (g.ask) {
        x = 1 + scr_str(1, y, DK_ACCENT, DK_PANEL, P_BOLD, g.ask) + 1;
        draw_typed(x, y, scr_w - x - 1);
        if (g.msg[0]) { /* what was wrong with it */
            scr_fill(0, y - 1, scr_w, 1, DK_BG);
            scr_text(1, y - 1, scr_w - 2, g.msg_role, DK_BG, 0, g.msg, strlen(g.msg));
        }
        return;
    }
    if (g.msg[0]) {
        scr_text(1, y, scr_w - 2, g.msg_role, DK_PANEL, 0, g.msg, strlen(g.msg));
        return;
    }
    static const char *const HINT[][2] = {{"n", "new"}, {"Enter", "open"}, {"H L", "move"},
        {"Space", "clock"}, {"/", "find"}, {"u", "undo"}, {"m", "menu"}, {"?", "help"}, {"q", "quit"}};
    static const char *const LIST[][2] = {{"Enter", "open"}, {"o", "order"}, {"/", "find"}, {"Space", "clock"},
        {"u", "undo"}, {"m", "menu"}, {"?", "help"}, {"Esc", "back"}, {NULL, NULL}};
    static const char *const TODAY[][2] = {{"Enter", "open"}, {"Space", "clock"}, {"H L", "move"},
        {"d", "due date"}, {"a", "add time"}, {"u", "undo"}, {"Esc", "back"}, {"?", "help"}, {NULL, NULL}};
    static const char *const HELP[][2] = {{"Esc", "back"}, {NULL, NULL}};
    static const char *const TASK[][2] = {{"Enter", "change or tick"}, {"e", "text"}, {"H L", "move"},
        {"Space", "clock"}, {"u", "undo"}, {"m", "menu"}, {"Esc", "back"}, {"?", "help"}, {NULL, NULL}};
    static const char *const WEEK[][2] = {{"Enter", "the day"}, {"a", "add time"}, {"[ ]", "week"},
        {"Space", "clock"}, {"u", "undo"}, {"m", "menu"}, {"Esc", "back"}, {"?", "help"}, {NULL, NULL}};
    static const char *const DAY[][2] = {{"Enter", "change"}, {"a", "add"}, {"x", "drop"}, {"o", "task"},
        {"[ ]", "day"}, {"u", "undo"}, {"Esc", "back"}, {"?", "help"}, {NULL, NULL}};
    static const char *const REP[][2] = {{"b", "by"}, {"w", "period"}, {"[ ]", "earlier, later"},
        {"f", "dates"}, {"Enter", "open"}, {"m", "menu"}, {"Esc", "back"}, {"?", "help"}, {NULL, NULL}};
    x = 1;
    for (int i = 0; i < 9; i++) {
        const char *const *h = g.help ? HELP[i] : g.task ? TASK[i] : g.view == V_WEEK ? WEEK[i] : g.view == V_DAY ? DAY[i]
                               : g.view == V_REPORT ? REP[i] : g.view == V_LIST ? LIST[i] : g.view == V_TODAY ? TODAY[i] : HINT[i];
        if (!h[0])
            break;
        if (x + (int)(strlen(h[0]) + strlen(h[1])) + 1 >= scr_w)
            break;
        int two = h[0][1] == ' ', wide_key = (int)strlen(h[0]); /* two keys, such as H L */
        hit(x, y, two ? 2 : wide_key + 1 + (int)strlen(h[1]), 1, H_KEY,
            !strcmp(h[0], "Enter") ? KEY_ENTER : !strcmp(h[0], "Esc") ? KEY_ESC : !strcmp(h[0], "Space") ? ' ' : h[0][0], 0);
        if (two)
            hit(x + 2, y, 1, 1, H_KEY, h[0][2], 0);
        x += scr_str(x, y, DK_ACCENT, DK_PANEL, P_BOLD, h[0]) + 1;
        x += scr_str(x, y, DK_DIM, DK_PANEL, 0, h[1]) + 3;
    }
}

/* 12:04, and the day if it is not today */
static void moment(char *out, size_t size, int64_t t)
{
    char   day[24];
    int    h, m;
    when_t w = when_local(t);
    when_clock(w, &h, &m);
    date_human(day, sizeof day, when_day(w), g.b.today);
    snprintf(out, size, "%s%s%02d:%02d", when_day(w) == g.b.today ? "" : day, when_day(w) == g.b.today ? "" : " ",
             h, m);
}

static int known(const gap_t *q) { return q->kind == GAP_AWAY || q->kind == GAP_SLEPT; }

static void draw_question(void)
{
    const gap_t *q = &g.gap[0];
    char         s[300], from[48], to[48], len[24];
    int          y = scr_h - 2, x;
    static const char *const KEY[][2] = {{"k", "keep"}, {"d", "drop"}, {"o", "other task"}, {"e", "edit"}};
    moment(from, sizeof from, q->from);
    moment(to, sizeof to, known(q) ? q->to : q->secs);
    len_fmt(len, sizeof len, known(q) ? q->to - q->from : q->secs);
    if (known(q))
        snprintf(s, sizeof s, "%s %s%s%s (%s). Was it work on %s?", q->kind == GAP_AWAY ? "Away" : "Asleep",
                 from, paint_ascii ? "-" : "–", to, len, q->task.key);
    else if (q->kind == GAP_SLEPT_SOME)
        snprintf(s, sizeof s, "The machine slept %s during %s. Are its times right?", len, q->task.key);
    else if (q->kind == GAP_OFF)
        snprintf(s, sizeof s, "The machine was off, until %s, during %s. Are its times right?", to, q->task.key);
    else
        snprintf(s, sizeof s, "%s has run for %s. Is that right?", q->task.key, len);
    scr_fill(0, y, scr_w, 1, DK_PANEL);
    int keys = g.answering ? known(q) ? 34 : 16 : 14;
    x = 1 + scr_str(1, y, DK_WARN, DK_PANEL, P_BOLD, "? ");
    x += scr_text(x, y, scr_w - x - keys - 1, DK_WARN, DK_PANEL, P_BOLD, s, strlen(s)) + 2;
    if (!g.answering) {
        hit(0, y, scr_w, 1, H_KEY, '\t', 0);
        x += scr_str(x, y, DK_ACCENT, DK_PANEL, P_BOLD, "Tab") + 1;
        scr_str(x, y, DK_DIM, DK_PANEL, 0, "answers");
        return;
    }
    for (int i = 0; i < 4; i++) {
        if (!known(q) && (i == 1 || i == 2)) /* dcboard does not invent a time */
            continue;
        hit(x, y, (int)strlen(KEY[i][1]) + 2, 1, H_KEY, KEY[i][0][0], 0);
        x += scr_str(x, y, DK_ACCENT, DK_PANEL, P_BOLD, KEY[i][0]) + 1;
        x += scr_str(x, y, DK_TEXT, DK_PANEL, 0, KEY[i][1]) + 2;
    }
}

/* ------------------------------------------------------ the week and the report */

/* These have tasks of the list on their rows. */
static int is_list(void) { return g.view == V_LIST || g.view == V_TODAY; }

static int today(void) { return day_shifted(when_local(g.b.now), g.m->day_start); }

static int by_order(const void *x, const void *y)
{
    int           i = *(const int *)x, k = *(const int *)y, d = 0;
    const item_t *a = &g.b.item[i], *b = &g.b.item[k];
    if (g.order != O_KEY && is_done(a) != is_done(b)) /* what is finished comes last */
        return is_done(a) - is_done(b);
    if (g.order == O_DUE && a->t.due != b->t.due)
        d = a->t.due == NO_DAY ? 1 : b->t.due == NO_DAY ? -1 : a->t.due < b->t.due ? -1 : 1;
    if (g.order == O_PRIO)
        d = b->t.prio - a->t.prio;
    if (g.order == O_TIME)
        d = (a->secs < b->secs) - (a->secs > b->secs);
    if (g.order == O_KEY)
        d = a->prj != b->prj ? a->prj - b->prj : a->num - b->num;
    return d ? d : i - k; /* by project, column and rank */
}

/* The part of today that a task is in, or -1. */
static int part_of(const item_t *it)
{
    if (is_done(it))
        return it->t.done == g.b.today ? T_DONE : -1;
    if (it->t.due != NO_DAY && it->t.due <= g.b.today)
        return it->t.due < g.b.today ? T_LATE : T_DUE;
    return it->running || (it->col >= 0 && g.b.prj[it->prj].col[it->col].clock) ? T_DOING : -1;
}

static int by_part(const void *x, const void *y)
{
    int           i = *(const int *)x, k = *(const int *)y;
    const item_t *a = &g.b.item[i], *b = &g.b.item[k];
    int           p = part_of(a), d = p - part_of(b);
    if (!d && p == T_LATE)
        d = (a->t.due > b->t.due) - (a->t.due < b->t.due);
    if (!d && p != T_DONE)
        d = b->running - a->running;
    if (!d && p != T_DONE)
        d = b->t.prio - a->t.prio;
    return d ? d : i - k;
}

static void make_list(void)
{
    int found = -1;
    g.list = xrealloc(g.list, (size_t)(g.b.nitem + 1) * sizeof *g.list);
    g.nlist = 0;
    for (int i = 0; i < g.b.nitem; i++)
        if (g.view == V_TODAY ? part_of(&g.b.item[i]) >= 0 /* of all projects */
                              : g.pass[i] && (g.prj < 0 || g.b.item[i].prj == g.prj))
            g.list[g.nlist++] = i;
    if (g.nlist)
        qsort(g.list, (size_t)g.nlist, sizeof *g.list, g.view == V_TODAY ? by_part : by_order);
    for (int i = 0; i < g.nlist; i++)
        if (!strcmp(g.b.item[g.list[i]].key, g.key))
            found = i;
    if (found >= 0)
        g.lsel = found;
    if (g.lsel >= g.nlist)
        g.lsel = g.nlist ? g.nlist - 1 : 0;
    if (found >= 0 || g.task)
        return;
    g.key[0] = '\0';
    if (g.nlist)
        memcpy(g.key, g.b.item[g.list[g.lsel]].key, sizeof g.key);
}

/* Counts again what the view shows. */
static void sums(void)
{
    ask_t q = {.by = BY_TASK, .prj = g.prj, .day_start = g.m->day_start};
    report_free(&g.rep);
    g.nweek = 0;
    if (g.view == V_BOARD)
        return;
    if (g.view == V_LIST) {
        make_list();
        return;
    }
    if (g.view == V_REPORT) {
        q.by = g.by;
        report_span(g.span, today(), g.off, &q.from, &q.to);
        if (g.own_from != NO_DAY) {
            q.from = g.own_from;
            q.to = g.own_to;
        }
        report_make(&g.rep, &g.b, &q);
        if (g.rsel >= g.rep.nrow)
            g.rsel = g.rep.nrow ? g.rep.nrow - 1 : 0;
        return;
    }
    if (g.view == V_TODAY) {
        q.prj = -1;
        q.from = q.to = today();
        report_make(&g.rep, &g.b, &q);
        make_list();
        return;
    }
    q.from = g.view == V_WEEK ? g.day - day_week(g.day) : g.day;
    q.to = g.view == V_WEEK ? q.from + 6 : g.day;
    report_make(&g.rep, &g.b, &q);
    if (g.view == V_DAY) {
        for (int i = 0; i < g.rep.nslice; i++)
            if (!strcmp(g.rep.slice[i].e->id, g.did))
                g.dsel = i;
        if (g.dsel >= g.rep.nslice)
            g.dsel = g.rep.nslice ? g.rep.nslice - 1 : 0;
        g.did[0] = '\0';
        if (g.rep.nslice)
            memcpy(g.did, g.rep.slice[g.dsel].e->id, sizeof g.did);
        return;
    }
    free(g.week);
    g.week = xcalloc((size_t)g.rep.nrow + 1, sizeof *g.week);
    int found = -1;
    for (int i = 0; i < g.rep.nrow; i++) { /* from the largest one */
        const row_t *x = &g.rep.row[i];
        wrow_t      *w = &g.week[g.nweek];
        snprintf(w->key, sizeof w->key, "%.23s", x->name);
        w->item = x->item;
        w->prj = x->prj;
        w->secs = x->secs;
        for (int k = 0; k < g.rep.ncell; k++)
            if (!strcmp(g.rep.cell[k].name, x->name))
                w->day[g.rep.cell[k].day - q.from] += g.rep.cell[k].secs;
        if (!strcmp(w->key, g.wkey))
            found = g.nweek;
        for (int d = 0; d < 7; d++)
            g.week[g.rep.nrow].day[d] += w->day[d];
        g.nweek++;
    }
    g.week[g.nweek].item = g.week[g.nweek].prj = -1;
    g.week[g.nweek].secs = g.rep.total;
    g.wsel = found >= 0 ? found : !g.wkey[0] || g.wsel > g.nweek ? g.nweek : g.wsel;
    memcpy(g.wkey, g.week[g.wsel].key, sizeof g.wkey);
}

/* The task that keys are for in these views. */
static void choose_task(void)
{
    int item = g.view == V_WEEK && g.week                   ? g.week[g.wsel].item
               : g.view == V_DAY && g.rep.nslice             ? g.rep.slice[g.dsel].e->item
               : is_list() && g.nlist                         ? g.list[g.lsel]
               : g.view == V_REPORT && g.rsel < g.rep.nrow ? g.rep.row[g.rsel].item : -1;
    g.key[0] = '\0';
    if (item >= 0)
        memcpy(g.key, g.b.item[item].key, sizeof g.key);
}

static void show_view(int view)
{
    if ((g.view <= V_LIST || g.view == V_TODAY) && view > V_LIST && view != V_TODAY) {
        g.day = today();
        memcpy(g.wkey, g.key, sizeof g.wkey); /* the chosen card, if it has time */
        g.wsel = 0;
    }
    g.view = view;
    g.task = 0;
    g.did[0] = '\0';
    g.dsel = 0;
    sums();
    if (view == V_BOARD)
        arrange();
    else
        choose_task();
}

static void title_line(const char *s, int64_t total)
{
    char len[24];
    len_fmt(len, sizeof len, total);
    scr_str(1, 2, DK_ACCENT, DK_BG, P_BOLD, s);
    scr_str(scr_w - 2 - (int)strlen(len), 2, DK_ACCENT, DK_BG, P_BOLD, len);
}

static void right_at(int end, int y, int role, int bg, int attr, const char *s)
{
    scr_str(end - text_cells(s, strlen(s)), y, role, bg, attr, s);
}

/* Is the piece recorded twice, also in a log of another computer? */
static int twice(const slice_t *a)
{
    for (int i = 0; i < g.rep.nslice; i++) {
        const slice_t *b = &g.rep.slice[i];
        if (b != a && b->from < a->to && a->from < b->to)
            return 1;
    }
    return 0;
}

static void draw_week(void)
{
    char  s[160], len[24], est[24];
    ask_t q = g.rep.ask;
    int   cw = scr_w < 76 ? 6 : 7; /* of a day */
    int   more = scr_w >= 96 ? 17 : 0, xt = scr_w - 2 - more, x0 = xt - 7 - 7 * cw, h = bottom() - 7, now = today();
    int   wkey = 0, clash[7] = {0};
    for (int n = 0; n < g.rep.nslice; n++) {
        int d = g.rep.slice[n].day - q.from;
        if (d >= 0 && d < 7 && !clash[d])
            clash[d] = twice(&g.rep.slice[n]);
    }
    report_period(&q, s, sizeof s);
    title_line(s, g.rep.total);
    for (int d = 0; d < 7; d++) {
        int y, mon, dd, day = q.from + d;
        day_split(day, &y, &mon, &dd);
        snprintf(s, sizeof s, cw < 7 ? "%s" : "%s %d", DAY_NAME[d], dd);
        right_at(x0 + (d + 1) * cw, 3, day == now ? DK_ACCENT : d > 4 ? DK_DIM : DK_TEXT, DK_BG,
                 day == g.day ? P_BOLD : 0, s);
    }
    right_at(xt, 3, DK_DIM, DK_BG, 0, "Total");
    if (more)
        right_at(xt + 17, 3, DK_DIM, DK_BG, 0, "all time");
    for (int x = 1; x < scr_w - 1; x++)
        scr_str(x, 4, DK_LINE, DK_BG, 0, sign(S_EMPTY));
    for (int i = 0; i < g.nweek; i++)
        wkey = (int)strlen(g.week[i].key) > wkey ? (int)strlen(g.week[i].key) : wkey;
    if (g.wsel < g.nweek) {
        g.wtop = g.wsel < g.wtop ? g.wsel : g.wsel >= g.wtop + h ? g.wsel - h + 1 : g.wtop;
        g.wtop = g.wtop > g.nweek - h ? g.nweek - h : g.wtop;
    }
    g.wtop = g.wtop < 0 || g.wtop >= g.nweek ? 0 : g.wtop;
    int rows = g.nweek - g.wtop < h ? g.nweek - g.wtop : h;
    for (int k = 0; k <= rows; k++) {
        int           i = k == rows ? g.nweek : g.wtop + k, y = 5 + k, sel = i == g.wsel;
        const wrow_t *w = &g.week[i];
        const item_t *it = w->item >= 0 ? &g.b.item[w->item] : NULL;
        hit(0, y, scr_w, 1, H_ROW, i, 0);
        for (int d = 0; d < 7; d++)
            hit(x0 + d * cw + 1, y, cw, 1, H_CELL, i, d);
        if (sel)
            scr_str(0, y, DK_ACCENT, DK_BG, P_BOLD, paint_ascii ? "|" : "▌");
        if (i < g.nweek) {
            scr_text(1, y, x0 - 1, w->prj >= 0 ? series(g.b.prj[w->prj].color) : DK_DIM, DK_BG, P_BOLD, w->key,
                     strlen(w->key));
            const char *t = it ? it->t.title : "(deleted)";
            if (x0 - wkey - 3 > 6)
                scr_text(wkey + 3, y, x0 - wkey - 4, it ? DK_TEXT : DK_DIM, DK_BG, sel ? P_BOLD : 0, t, strlen(t));
        } else
            scr_str(1, y, DK_DIM, DK_BG, sel ? P_BOLD : 0, !g.nweek ? "No time in this week" : x0 < 15 ? "All" : "The whole day");
        for (int d = 0; d < 7; d++) {
            int cell = sel && q.from + d == g.day, bg = cell ? DK_SEL_BG : DK_BG;
            int run = 0;
            for (int n = 0; n < g.rep.nslice; n++) /* the clock */
                run |= g.rep.slice[n].e->open && g.rep.slice[n].day == q.from + d &&
                       (i == g.nweek || g.rep.slice[n].e->item == w->item) && w->day[d];
            if (cell)
                scr_fill(x0 + d * cw + 1, y, cw, 1, bg);
            if (!w->day[d] && !cell)
                continue;
            len_fmt(len, sizeof len, w->day[d]);
            right_at(x0 + (d + 1) * cw, y, cell ? DK_SEL_FG : run ? DK_GOOD : i == g.nweek ? DK_ACCENT : DK_TEXT, bg,
                     cell || run || i == g.nweek ? P_BOLD : 0, w->day[d] ? len : paint_ascii ? "-" : "·");
            if (i == g.nweek && clash[d])
                scr_str(x0 + (d + 1) * cw - (int)strlen(len) - 1, y, DK_WARN, bg, P_BOLD, "!");
        }
        len_fmt(len, sizeof len, w->secs);
        right_at(xt, y, i == g.nweek ? DK_ACCENT : DK_TEXT, DK_BG, P_BOLD, len);
        if (more && it) { /* all time of the task, with its estimate */
            time_text(it, est, sizeof est);
            right_at(xt + 17, y, plain(time_role(it)), DK_BG, 0, est);
        }
    }
    for (int d = 0; d < 7; d++)
        if (clash[d] && 7 + rows < bottom()) {
            scr_str(1, 7 + rows, DK_WARN, DK_BG, 0, "! the same time is recorded twice; Enter shows the day");
            break;
        }
    if (g.nweek > g.wtop + rows)
        scr_str(1, 6 + rows, DK_DIM, DK_BG, 0, paint_ascii ? "v more" : "↓ more");
}

/* Where the columns of a list are; ws and wt are 0 if there is no room for them. */
typedef struct {
    int wkey, xn, xs, ws, xd, wd, wt, end;
} cols_t;

static cols_t list_cols(int narrow_status, int end)
{
    cols_t c = {.wkey = 8, .wt = end >= 74 ? 13 : 0, .wd = 14, .end = end};
    for (int i = 0; i < g.nlist; i++) {
        int n = (int)strlen(g.b.item[g.list[i]].key);
        c.wkey = n > c.wkey ? n : c.wkey;
    }
    c.ws = scr_w >= 76 ? 16 : narrow_status;
    c.xd = end - c.wt - c.wd;
    c.xs = c.xd - c.ws;
    c.xn = 1 + c.wkey + 5;
    return c;
}

static void list_head(const cols_t *c, int y)
{
    if (c->ws)
        scr_str(c->xs, y, DK_DIM, DK_BG, 0, "Status");
    scr_str(c->xd, y, DK_DIM, DK_BG, 0, "Due");
    if (c->wt)
        right_at(c->end, y, DK_DIM, DK_BG, 0, "Time");
    scr_str(c->xn, y, DK_DIM, DK_BG, 0, "Title");
}

/* The n:th task of the list. Returns the background of the row. */
static int list_row(const cols_t *c, int n, int y)
{
    char          due[40], time[64];
    const item_t *it = &g.b.item[g.list[n]];
    int           sel = n == g.lsel, bg = sel ? DK_SEL_BG : DK_BG, done = is_done(it);
    const char   *t = it->t.err[0] ? it->t.err : it->t.title;
    hit(0, y, scr_w, 1, H_ROW, n, 0);
    if (sel) {
        scr_fill(0, y, scr_w - 1, 1, bg);
        scr_str(0, y, DK_ACCENT, bg, P_BOLD, paint_ascii ? "|" : "▌");
    }
    scr_str(1, y, sel ? DK_SEL_FG : series(g.b.prj[it->prj].color), bg, P_BOLD, it->key);
    if (it->running)
        scr_str(c->wkey + 2, y, DK_GOOD, bg, P_BOLD, sign(S_RUN));
    if (it->t.err[0] || PRIO_SIGN[it->t.prio] >= 0)
        scr_str(c->wkey + 3, y, it->t.err[0] ? DK_BAD : plain(PRIO_ROLE[it->t.prio]), bg, P_BOLD,
                sign(it->t.err[0] ? S_NOTE : PRIO_SIGN[it->t.prio]));
    scr_text(c->xn, y, c->xs - c->xn - 1, it->t.err[0] ? DK_BAD : sel ? DK_SEL_FG : done ? DK_DIM : DK_TEXT, bg,
             sel ? P_BOLD : 0, t, strlen(t));
    const project_t *p = &g.b.prj[it->prj];
    const char      *s = it->col < 0 ? it->t.status : p->col[it->col].title;
    if (c->ws)
        scr_text(c->xs, y, c->ws - 1, col_role(p, it->col), bg, 0, s, strlen(s));
    due_text(&g.b, it, due, sizeof due);
    scr_text(c->xd, y, c->wd - 1, plain(due_role(&g.b, it)), bg, 0, due, strlen(due));
    time_text(it, time, sizeof time);
    if (c->wt)
        right_at(c->end, y, plain(time_role(it)), bg, 0, time);
    return bg;
}

static void draw_list(void)
{
    static const char *const ORDER[O_COUNT] = {"column", "due date", "priority", "time", "number"};
    char   s[96];
    int    h = bottom() - 5;
    cols_t c = list_cols(13, scr_w - 2);
    snprintf(s, sizeof s, "%d task%s by %s", g.nlist, g.nlist == 1 ? "" : "s", ORDER[g.order]);
    scr_str(1, 2, DK_ACCENT, DK_BG, P_BOLD, s);
    list_head(&c, 3);
    g.ltop = g.lsel < g.ltop ? g.lsel : g.lsel >= g.ltop + h ? g.lsel - h + 1 : g.ltop;
    g.ltop = g.ltop > g.nlist - h ? g.nlist - h : g.ltop;
    g.ltop = g.ltop < 0 ? 0 : g.ltop;
    for (int k = 0; k < h && g.ltop + k < g.nlist; k++)
        list_row(&c, g.ltop + k, 4 + k);
    if (!g.nlist)
        scr_str(1, 4, DK_DIM, DK_BG, 0, g.filter[0] ? "Nothing found; Esc shows all" : "No tasks yet; n makes one");
    if (g.ltop + h < g.nlist) {
        snprintf(s, sizeof s, "%s%d more", paint_ascii ? "v" : "↓", g.nlist - g.ltop - h);
        scr_str(1, bottom() - 1, DK_DIM, DK_BG, 0, s);
    }
}

/* What there is to do today in all projects, under headings, and the time of today. */
static void draw_today(void)
{
    static const struct {
        const char *name;
        int         role;
    } PART[T_COUNT] = {{"Late", DK_BAD}, {"Due today", DK_WARN}, {"In progress", DK_ACCENT}, {"Done today", DK_GOOD}};
    char   s[160], len[24];
    int    h = bottom() - 5, count[T_COUNT] = {0}, at = 0, lines = 0, day = today();
    cols_t c = list_cols(0, scr_w - 10);
    ask_t  q = g.rep.ask;
    snprintf(s, sizeof s, "%s ", DAY_NAME[day_week(day)]);
    report_period(&q, s + strlen(s), sizeof s - strlen(s));
    title_line(s, g.rep.total);
    list_head(&c, 3);
    right_at(scr_w - 2, 3, DK_DIM, DK_BG, 0, "Today");
    for (int i = 0; i < g.nlist; i++)
        count[part_of(&g.b.item[g.list[i]])]++;
    /* Every part takes its heading and an empty line before the next one. The heading of
     * the chosen task is kept on the screen if it is right above it. */
    for (int i = 0, p = 0, n = 0; p < T_COUNT; n += count[p++]) {
        lines += count[p] ? (i++ > 0) + 1 : 0;
        if (g.lsel >= n && g.lsel < n + count[p])
            at = lines + g.lsel - n;
        lines += count[p];
    }
    int head = g.nlist && (!g.lsel || part_of(&g.b.item[g.list[g.lsel]]) != part_of(&g.b.item[g.list[g.lsel - 1]]));
    g.ltop = at - head < g.ltop ? at - head : at >= g.ltop + h ? at - h + 1 : g.ltop;
    g.ltop = g.ltop > lines - h ? lines - h : g.ltop;
    g.ltop = g.ltop < 0 ? 0 : g.ltop;
    for (int i = 0, y = 4 - g.ltop, was = -1; i < g.nlist; i++, y++) {
        const item_t *it = &g.b.item[g.list[i]];
        int           p = part_of(it);
        if (p != was) {
            y += was >= 0;
            if (y >= 4 && y < 4 + h) {
                snprintf(s, sizeof s, "%d", count[p]);
                scr_str(2 + scr_str(1, y, PART[p].role, DK_BG, P_BOLD, PART[p].name), y, DK_DIM, DK_BG, 0, s);
            }
            y++;
            was = p;
        }
        if (y < 4 || y >= 4 + h)
            continue;
        int bg = list_row(&c, i, y);
        for (int k = 0; k < g.rep.nrow; k++)
            if (g.rep.row[k].item == g.list[i]) {
                len_fmt(len, sizeof len, g.rep.row[k].secs);
                right_at(scr_w - 2, y, it->running ? DK_GOOD : DK_TEXT, bg, P_BOLD, len);
            }
    }
    if (!g.nlist) {
        scr_str(1, 4, DK_GOOD, DK_BG, P_BOLD, "Nothing is due and nothing is in progress");
        scr_str(1, 5, DK_DIM, DK_BG, 0, "Choose what to do on the board (1)");
    }
    if (g.ltop + h < lines)
        scr_str(1, bottom() - 1, DK_DIM, DK_BG, 0, paint_ascii ? "v more" : "↓ more");
}

/* A heading, a key with what it does, or a sign with what it means. */
static const struct {
    const char *a, *b;
    int         sgn, role;
} GUIDE[] = {
    {"Everywhere", NULL, -1, 0},
    {"1 2 3 4 5", "the board, the list, the week, the report and today", -1, 0},
    {"Arrows, h j k l", "choose; also PgUp PgDn Home End", -1, 0},
    {"Enter, Esc", "open, and one step back", -1, 0},
    {"m", "all actions in a menu", -1, 0},
    {"u  Ctrl-R", "undo and redo what you did here", -1, 0},
    {"P  t  r  q", "project, theme, read again, quit", -1, 0},
    {"A task", NULL, -1, 0},
    {"n", "a new one in this column", -1, 0},
    {"H L, Shift-Left Right", "to another column; the clock follows", -1, 0},
    {"J K, Shift-Down Up", "down and up in its column", -1, 0},
    {"Space", "start or stop the clock, wherever the card is", -1, 0},
    {"a", "add time: 45m, 9:00-10:15, yesterday 13-14:30 and a note", -1, 0},
    {"p d g #", "priority, due date, estimate, tags", -1, 0},
    {"e", "the text in $VISUAL, $EDITOR, dcedit or vi", -1, 0},
    {"x", "to the trash; nothing is deleted for good", -1, 0},
    {"The list and finding", NULL, -1, 0},
    {"/", "find on the board and in the list; Esc shows all again", -1, 0},
    {"o", "another order of the list", -1, 0},
    {"word  -word", "in the key, title, tags or text; not in them", -1, 0},
    {"#tag  @column", "a tag, a column", -1, 0},
    {"!high", "this priority or a higher one", -1, 0},
    {"due:late", "also due:today, due:week and due:none", -1, 0},
    {"Time", NULL, -1, 0},
    {"Enter", "in the week: the entries of the day; on an entry: change it", -1, 0},
    {"x  o", "on an entry: drop it, give it to another task", -1, 0},
    {"[ ]", "the week, day or period before and after", -1, 0},
    {"b  w  f", "in the report: by what, how long, from and to", -1, 0},
    {"Tab", "answer a question about time when you were away", -1, 0},
    {"The mouse", NULL, -1, 0},
    {"Click, double click", "choose, open; keys on the last line can be clicked too", -1, 0},
    {"Drag", "a card to another column or place", -1, 0},
    {"Shift and drag", "selects text, as the terminal does it", -1, 0},
    {"Signs and colors", NULL, -1, 0},
    {NULL, "the clock runs", S_RUN, DK_GOOD},
    {NULL, "urgent", S_URGENT, DK_BAD},
    {NULL, "high priority", S_HIGH, DK_WARN},
    {NULL, "low priority", S_LOW, DK_DIM},
    {NULL, "late, or over the estimate", S_FULL, DK_BAD},
    {NULL, "due today or tomorrow, or over 80 % of the estimate", S_FULL, DK_WARN},
    {NULL, "on time", S_FULL, DK_GOOD},
    {NULL, "a file to put right, or time recorded twice; see dcboard check", S_NOTE, DK_WARN},
};

static void draw_help(void)
{
    int h = bottom() - 2, n = ARRAY_LEN(GUIDE), y = 1, rows = n;
    for (int i = 1; i < n; i++)
        rows += !GUIDE[i].b; /* an empty line before a heading */
    g.htop = g.htop > rows - h ? rows - h : g.htop;
    g.htop = g.htop < 0 ? 0 : g.htop;
    y -= g.htop;
    for (int i = 0; i < n; i++, y++) {
        y += i && !GUIDE[i].b;
        if (y < 1 || y > h)
            continue;
        if (!GUIDE[i].b)
            scr_str(2, y, DK_ACCENT, DK_BG, P_BOLD, GUIDE[i].a);
        else {
            if (GUIDE[i].a)
                scr_str(4, y, DK_GOOD, DK_BG, 0, GUIDE[i].a);
            else
                scr_str(4, y, GUIDE[i].role, DK_BG, P_BOLD, sign(GUIDE[i].sgn));
            scr_text(28, y, scr_w - 29, DK_TEXT, DK_BG, 0, GUIDE[i].b, strlen(GUIDE[i].b));
        }
    }
    if (g.htop + h < rows)
        scr_str(2, bottom() - 1, DK_DIM, DK_BG, 0, paint_ascii ? "v more" : "↓ more");
}

static void draw_day(void)
{
    char s[160], len[24], a[16], z[16];
    int  h = bottom() - 5, hh, mm, y0, mon, d;
    day_split(g.day, &y0, &mon, &d);
    snprintf(s, sizeof s, "%s %d %s %d%s", DAY_NAME[day_week(g.day)], d, month_name(mon), y0,
             g.day == today() ? ", today" : "");
    title_line(s, g.rep.total);
    if (!g.rep.nslice)
        scr_str(3, 4, DK_DIM, DK_BG, 0, "No time recorded; a adds it");
    g.dtop = g.dsel < g.dtop ? g.dsel : g.dsel >= g.dtop + h ? g.dsel - h + 1 : g.dtop;
    for (int k = 0; k < h && g.dtop + k < g.rep.nslice; k++) {
        const slice_t *c = &g.rep.slice[g.dtop + k];
        const entry_t *e = c->e;
        int            sel = g.dtop + k == g.dsel, bg = sel ? DK_SEL_BG : DK_BG, y = 4 + k, x;
        const item_t  *it = e->item >= 0 ? &g.b.item[e->item] : NULL;
        hit(0, y, scr_w, 1, H_ROW, g.dtop + k, 0);
        if (sel) {
            scr_fill(1, y, scr_w - 2, 1, bg);
            scr_str(1, y, DK_ACCENT, bg, P_BOLD, paint_ascii ? "|" : "▌");
        }
        when_clock((when_t){c->from, e->from.off}, &hh, &mm);
        snprintf(a, sizeof a, "%02d:%02d", hh, mm);
        when_clock(c->last && !e->open ? e->to : (when_t){c->to, e->from.off}, &hh, &mm);
        snprintf(z, sizeof z, "%02d:%02d", hh, mm);
        int run = c->last && e->open;
        snprintf(s, sizeof s, "%s-%s", a, run ? "now" : z);
        if (twice(c))
            scr_str(2, y, DK_WARN, bg, P_BOLD, "!");
        scr_str(3, y, run ? DK_GOOD : sel ? DK_SEL_FG : DK_TEXT, bg, 0, s);
        len_fmt(len, sizeof len, c->to - c->from);
        right_at(22, y, sel ? DK_SEL_FG : DK_TEXT, bg, P_BOLD, len);
        x = 24 + scr_str(24, y, sel ? DK_SEL_FG : key_role(&g.b, e->task.key), bg, P_BOLD, it ? it->key : e->task.key) + 2;
        const char *t = it ? it->t.title : "(deleted)";
        x += scr_text(x, y, scr_w - x - 2, sel ? DK_SEL_FG : it ? DK_TEXT : DK_DIM, bg, 0, t, strlen(t)) + 2;
        if (e->note[0] && x < scr_w - 8)
            x += scr_text(x, y, scr_w - x - 2, sel ? DK_SEL_FG : DK_DIM, bg, 0, e->note, strlen(e->note)) + 2;
        if (c->who != me_own(&g.b) && x < scr_w - 8)
            scr_text(x, y, scr_w - x - 2, sel ? DK_SEL_FG : DK_ACCENT2, bg, 0, g.b.who[c->who].name,
                     strlen(g.b.who[c->who].name));
    }
    if (g.dtop + h < g.rep.nslice)
        scr_str(3, bottom() - 1, DK_DIM, DK_BG, 0, paint_ascii ? "v more" : "↓ more");
}

static void draw_report(void)
{
    char    s[200], t[180], len[24];
    int     y = 4, wkey = 0, h, bar = scr_w >= 90 ? 30 : scr_w / 5, xbar = scr_w - bar - 8;
    int64_t most = 1;
    report_period(&g.rep.ask, t, sizeof t);
    snprintf(s, sizeof s, "%s, by %s", t, BY_NAME[g.by]);
    title_line(s, g.rep.total);
    for (int i = 0; i < g.rep.nrow; i++) {
        int n = text_cells(g.rep.row[i].name, strlen(g.rep.row[i].name));
        wkey = n > wkey ? n : wkey;
        most = g.rep.row[i].secs > most ? g.rep.row[i].secs : most;
    }
    int est = report_estimates(&g.rep, t, sizeof t), notes = (est >= 0) + g.rep.twice + g.rep.running;
    h = bottom() - y - notes - 2;
    if (!g.rep.nrow)
        scr_str(3, y, DK_DIM, DK_BG, 0, "No time recorded");
    g.rtop = g.rsel < g.rtop ? g.rsel : g.rsel >= g.rtop + h ? g.rsel - h + 1 : g.rtop;
    for (int k = 0; k < h && g.rtop + k < g.rep.nrow; k++, y++) {
        const row_t *x = &g.rep.row[g.rtop + k];
        int          sel = g.rtop + k == g.rsel, bg = sel ? DK_SEL_BG : DK_BG, role = report_role(&g.rep, &g.b, x);
        const char  *more = g.by == BY_TASK ? (x->item >= 0 ? g.b.item[x->item].t.title : "(deleted)")
                            : g.by == BY_PROJECT && x->prj >= 0 ? g.b.prj[x->prj].name : "";
        hit(0, y, scr_w, 1, H_ROW, g.rtop + k, 0);
        if (sel) {
            scr_fill(1, y, scr_w - 2, 1, bg);
            scr_str(1, y, DK_ACCENT, bg, P_BOLD, paint_ascii ? "|" : "▌");
        }
        int end = xbar - 9, name = plain(role);
        if (x->day != NO_DAY) {
            int yy, mon, d;
            day_split(x->day, &yy, &mon, &d);
            snprintf(s, sizeof s, "%s %2d %.3s", DAY_NAME[day_week(x->day)], d, month_name(mon));
            name = day_week(x->day) > 4 ? DK_DIM : DK_TEXT;
        } else
            snprintf(s, sizeof s, "%.190s", x->name);
        scr_text(3, y, end - 3, sel ? DK_SEL_FG : name, bg, P_BOLD, s, strlen(s));
        if (*more && end - wkey - 5 > 6)
            scr_text(wkey + 5, y, end - wkey - 5, sel ? DK_SEL_FG : DK_TEXT, bg, 0, more, strlen(more));
        len_fmt(len, sizeof len, x->secs);
        right_at(xbar - 1, y, sel ? DK_SEL_FG : DK_TEXT, bg, P_BOLD, len);
        int full = (int)((x->secs * bar + most - 1) / most);
        for (int b = 0; b < bar; b++)
            scr_str(xbar + b, y, b < full ? plain(role) : DK_LINE, bg, 0, sign(b < full ? S_FULL : S_EMPTY));
        snprintf(s, sizeof s, "%d %%", (int)((x->secs * 200 + g.rep.total) / (g.rep.total * 2)));
        right_at(scr_w - 2, y, sel ? DK_SEL_FG : DK_DIM, bg, 0, s);
    }
    if (g.rtop + h < g.rep.nrow)
        scr_str(3, y, DK_DIM, DK_BG, 0, paint_ascii ? "v more" : "↓ more");
    y++;
    if (g.rep.running) {
        scr_str(3, y, DK_GOOD, DK_BG, P_BOLD, sign(S_RUN));
        scr_str(5, y++, DK_DIM, DK_BG, 0, "A clock is running; it is counted until now");
    }
    if (g.rep.twice)
        scr_str(3, y++, DK_DIM, DK_BG, 0, "A task with many tags is on the row of each; the total has it once");
    if (est >= 0)
        scr_text(3, y, scr_w - 4, est, DK_BG, 0, t, strlen(t));
}

static void draw_pop(void)
{
    int w = text_cells(g.pop_title, strlen(g.pop_title)) + 4, h = g.npop < scr_h - 6 ? g.npop : scr_h - 6;
    for (int i = 0; i < g.npop; i++) {
        int n = text_cells(g.pop[i], strlen(g.pop[i])) + 6;
        w = n > w ? n : w;
    }
    w = w > scr_w - 4 ? scr_w - 4 : w;
    int x = (scr_w - w) / 2, y = (scr_h - h - 2) / 2;
    if (g.psel < g.ptop)
        g.ptop = g.psel;
    if (g.psel >= g.ptop + h)
        g.ptop = g.psel - h + 1;
    g.nhit = 0;
    hit(0, 0, scr_w, scr_h, H_KEY, KEY_ESC, 0); /* a click beside it closes it */
    hit(x, y, w, h + 2, H_NONE, 0, 0);
    scr_fill(x, y, w, h + 2, DK_PANEL);
    scr_str(x + 2, y, DK_ACCENT, DK_PANEL, P_BOLD, g.pop_title);
    for (int i = 0; i < h; i++) {
        int k = g.ptop + i, sel = k == g.psel, bg = sel ? DK_SEL_BG : DK_PANEL;
        scr_fill(x + 1, y + 1 + i, w - 2, 1, bg);
        hit(x, y + 1 + i, w, 1, H_POP, k, 0);
        if (sel)
            scr_str(x + 1, y + 1 + i, DK_ACCENT, bg, P_BOLD, paint_ascii ? ">" : "▌");
        scr_text(x + 3, y + 1 + i, w - 5, g.pop_role ? plain(g.pop_role[k]) : sel ? DK_SEL_FG : DK_TEXT, bg,
                 sel ? P_BOLD : 0, g.pop[k], strlen(g.pop[k]));
    }
    if (g.ptop + h < g.npop)
        scr_str(x + 2, y + h + 1, DK_DIM, DK_PANEL, 0, paint_ascii ? "v more" : "↓ more");
}

/* A small window over the first board: what is done with it, and where to find more. */
static void draw_intro(void)
{
    static const struct {
        int         key; /* what a click on the row does */
        const char *name, *what;
    } ROW[] = {{'n', "n", "make a task"},
               {0, "Enter", "open a task, to read or change it"},
               {0, "H L", "move it to another column"},
               {0, "", "In progress starts its clock"},
               {0, "Space", "start or stop the clock"},
               {0, "u", "undo"},
               {0, NULL, NULL},
               {'m', "m", "a menu of what can be done"},
               {'?', "?", "help: all keys"}};
    const project_t *p = &g.b.prj[g.prj < 0 ? 0 : g.prj];
    int              rows = (int)ARRAY_LEN(ROW), w = 50, h = rows + 5, x = (scr_w - w) / 2, y = (scr_h - h) / 2;
    g.nhit = 0;
    hit(0, 0, scr_w, scr_h, H_KEY, KEY_ESC, 0); /* a click anywhere else closes it */
    scr_fill(x, y, w, h, DK_PANEL);
    int at = x + 3 + scr_str(x + 3, y + 1, series(p->color), DK_PANEL, P_BOLD, p->key);
    scr_str(at + 1, y + 1, DK_BRIGHT, DK_PANEL, P_BOLD, "is ready. The basics:");
    for (int i = 0; i < rows; i++) {
        if (!ROW[i].name)
            continue;
        int more = i >= rows - 2;
        scr_str(x + 3, y + 3 + i, more ? DK_GOOD : DK_ACCENT, DK_PANEL, P_BOLD, ROW[i].name);
        scr_str(x + 11, y + 3 + i, ROW[i].name[0] ? DK_TEXT : DK_DIM, DK_PANEL, 0, ROW[i].what);
        if (ROW[i].key)
            hit(x, y + 3 + i, w, 1, H_KEY, ROW[i].key, 0);
    }
    at = x + w - 14;
    at += scr_str(at, y + h - 1, DK_ACCENT, DK_PANEL, P_BOLD, "Enter") + 1;
    scr_str(at, y + h - 1, DK_DIM, DK_PANEL, 0, "close");
}

/* What the tasks of a project with this name could be called: its longest word. */
static void key_of(const char *name, char out[11])
{
    size_t size = strlen(name), n = 0;
    char  *s = xcalloc(size + 1, 1);
    size = utf8_norm(name, size, s);
    size_t   len = 0;
    uint32_t cp;
    for (size_t i = 0; i < size; i += n) { /* letters without their marks */
        int k = utf8_decode((const unsigned char *)s + i, size - i, &cp);
        n = k > 0 ? (size_t)k : 1;
        s[len++] = k <= 0 ? ' ' : cp < 0x80 ? (char)cp : cp == 0xdf || cp == 0x161 ? 's' : cp == 0x17e ? 'z'
                   : cp >= 0xe0 && cp <= 0xff ? "aaaaaaaceeeeiiiidnooooo ouuuuyty"[cp - 0xe0] : ' ';
    }
    size = len;
    s[size] = out[0] = '\0';
    for (size_t i = 0; i < size; i += n + !n) {
        for (n = 0; i + n < size && isalnum((unsigned char)s[i + n]); n++)
            ;
        if (n < 2 || !isalpha((unsigned char)s[i]) || (n > 10 ? 10 : n) <= strlen(out))
            continue;
        snprintf(out, 11, "%.*s", (int)n, s + i);
        for (char *c = out; *c; c++)
            *c = (char)toupper((unsigned char)*c);
    }
    free(s);
    if (!out[0])
        strcpy(out, "TASK");
}

/* The first start: there is nothing to show, so a name is asked for. */
static void draw_first(void)
{
    int         w = scr_w - 8 > 60 ? 60 : scr_w - 8, x = (scr_w - w) / 2, y = scr_h / 2 - 6, in = x + 13, at;
    const char *home = getenv("HOME");
    size_t      n = home ? strlen(home) : 0;
    char        key[11], s[80];
    key_of(g.in, key);
    if (g.first_step == 2)
        snprintf(key, sizeof key, "%.10s", strlen(g.in) < sizeof key ? g.in : "");
    for (char *c = key; *c; c++)
        *c = (char)toupper((unsigned char)*c);
    scr_fill(0, 0, scr_w, 1, DK_PANEL);
    scr_str(1, 0, DK_ACCENT, DK_PANEL, P_BOLD, "dcboard");
    scr_str(x, y, DK_ACCENT, DK_BG, P_BOLD, "There are no boards yet");
    scr_str(x, y + 1, DK_TEXT, DK_BG, 0, g.first_step == 1 ? "What is the name of the first one?"
                                                           : "And a short name, which its tasks get?");
    for (int i = 1; i <= 2; i++)
        scr_str(x, y + 1 + 2 * i, i == g.first_step ? DK_ACCENT : DK_DIM, DK_BG, i == g.first_step ? P_BOLD : 0,
                i == 1 ? "Name" : "Short name");
    scr_fill(in - 1, y + 1 + 2 * g.first_step, w - 12, 1, DK_PANEL);
    draw_typed(in, y + 1 + 2 * g.first_step, w - 14);
    int hue = series((int)(hash_str(key) % 8) + 1);
    if (g.first_step == 2)
        scr_text(in, y + 3, w - 14, DK_TEXT, DK_BG, 0, g.first_name, strlen(g.first_name));
    if ((g.first_step == 2 || g.in[strspn(g.in, " ")]) && project_valid(key, strlen(key))) {
        if (g.first_step == 1)
            scr_str(in, y + 5, hue, DK_BG, P_BOLD, key);
        at = in + scr_str(in, y + 7, DK_DIM, DK_BG, 0, "Its tasks will be ");
        snprintf(s, sizeof s, "%s-1", key);
        at += scr_str(at, y + 7, hue, DK_BG, P_BOLD, s) + 1;
        snprintf(s, sizeof s, "%s-2", key);
        scr_str(at, y + 7, hue, DK_BG, P_BOLD, s);
    }
    at = in + scr_str(in, y + 8, DK_DIM, DK_BG, 0, "Kept in ");
    if (n > 1 && !strncmp(g.dir, home, n) && g.dir[n] == '/')
        at += scr_str(at, y + 8, DK_DIM, DK_BG, 0, "~");
    else
        n = 0;
    scr_text(at, y + 8, scr_w - at - 1, DK_DIM, DK_BG, 0, g.dir + n, strlen(g.dir + n));
    if (g.msg[0])
        scr_text(x, y + 10, scr_w - x - 1, g.msg_role, DK_BG, 0, g.msg, strlen(g.msg));
    scr_fill(0, scr_h - 1, scr_w, 1, DK_PANEL);
    at = 1 + scr_str(1, scr_h - 1, DK_ACCENT, DK_PANEL, P_BOLD, "Enter") + 1;
    at += scr_str(at, scr_h - 1, DK_DIM, DK_PANEL, 0, g.first_step == 1 ? "go on" : "make the board") + 3;
    at += scr_str(at, scr_h - 1, DK_ACCENT, DK_PANEL, P_BOLD, "Esc") + 1;
    scr_str(at, scr_h - 1, DK_DIM, DK_PANEL, 0, g.first_step == 1 ? "quit" : "back");
}

static void draw(void)
{
    scr_clear();
    g.nhit = 0;
    if (scr_w < MIN_W || scr_h < MIN_H) {
        char s[80];
        snprintf(s, sizeof s, "The window is %d x %d; dcboard needs %d x %d", scr_w, scr_h, MIN_W, MIN_H);
        scr_str(0, 0, DK_WARN, DK_BG, 0, s);
    } else if (g.first_step)
        draw_first();
    else {
        if (g.help)
            draw_help();
        else if (g.task)
            draw_task();
        else if (g.view == V_LIST)
            draw_list();
        else if (g.view == V_TODAY)
            draw_today();
        else if (g.view == V_WEEK)
            draw_week();
        else if (g.view == V_DAY)
            draw_day();
        else if (g.view == V_REPORT)
            draw_report();
        else
            draw_board();
        draw_bars();
        if (g.ngap) {
            g.nhit = g.answering ? 0 : g.nhit; /* only the answers */
            draw_question();
        }
        if (g.pop_title)
            draw_pop();
        if (g.intro)
            draw_intro();
    }
    scr_flush();
}

/* -------------------------------------------------------------------- keys */

static void resize(void)
{
    int w, h;
    term_size(&w, &h);
    if (w > 1000)
        w = 1000;
    if (h > 500)
        h = 500;
    scr_resize(w, h);
    if (g.task)
        lines(); /* the text is wrapped again */
}

static void apply_theme(int choice)
{
    scr_theme(dk_theme_get(dk_choice_theme(choice)));
}

static void on_signal(void)
{
    struct signalfd_siginfo si;
    while (read(g.sig, &si, sizeof si) == sizeof si)
        switch (si.ssi_signo) {
        case SIGWINCH: resize(); break;
        case SIGCONT: scr_reset(); break;
        case SIGCHLD: break;
        default: g.quit = 1;
        }
}

/* Questions about time that is no longer as it was when they were made. */
static void old_questions(void)
{
    int n = 0;
    for (int i = 0; i < g.ngap; i++) {
        const gap_t   *q = &g.gap[i];
        const entry_t *e = act_entry(&g.b, q->entry);
        int64_t        end = e ? e->open ? g.b.now : e->to.t : 0;
        /* Another dcboard has got the answer. */
        int told = g.runs && !strcmp(g.clock.entry, q->entry) && g.clock.seen.wall > (known(q) ? q->to : q->from);
        if (e && !told && (known(q) ? e->from.t <= q->from && end >= q->to : e->open))
            g.gap[n++] = *q;
    }
    g.ngap = n;
}

static void question(gap_t q)
{
    memcpy(q.entry, g.clock.entry, sizeof q.entry);
    q.task = g.clock.task;
    if (!known(&q))
        q.from = wall(); /* when it was seen */
    if (known(&q) && q.from < g.clock.from.t)
        q.from = g.clock.from.t;
    if (known(&q) && q.to - q.from < 300)
        return;
    for (int i = 0; i < g.ngap; i++) {
        gap_t *p = &g.gap[i];
        if (strcmp(p->entry, q.entry))
            continue;
        if (known(p) && known(&q) && q.from <= p->to + 60 && p->from <= q.to) { /* one and the same */
            p->from = q.from < p->from ? q.from : p->from;
            p->to = q.to > p->to ? q.to : p->to;
            p->kind = q.kind == GAP_AWAY ? GAP_AWAY : p->kind;
            return;
        }
        if (p->kind == q.kind && !known(&q)) {
            *p = q;
            return;
        }
    }
    if (g.ngap < (int)ARRAY_LEN(g.gap))
        g.gap[g.ngap++] = q;
}

/* Looks if the user or the machine has been away since the last time. The clock of
 * another board is asked about on that board. */
static void watch(void)
{
    sense_t s;
    gap_t   q = {0};
    sense(&s);
    if (g.runs && !strcmp(g.clock.board, g.dir) && g.sense.wall) {
        if (away_look(&g.sense, &s, g.m->away, &q))
            question(q);
        if (away_long(g.clock.from.t, g.clock.seen.wall, s.wall, g.m->long_entry, &q))
            question(q);
    }
    g.sense = s;
}

/* What has happened to the clock when dcboard was not open. */
static void watch_begin(void)
{
    gap_t q = {0};
    sense(&g.sense);
    if (!g.runs || strcmp(g.clock.board, g.dir))
        return;
    if (away_since(&g.clock.seen, &g.sense, &q))
        question(q);
    else if (away_long(g.clock.from.t, g.clock.seen.wall, g.sense.wall, g.m->long_entry, &q))
        question(q);
}

/* Waits for a key. Draws first, and again when the clock on the screen goes on. 0
 * when the program has to end. */
static int next_key(kev_t *ev)
{
    int flush = 0;
    while (!g.quit) {
        size_t k = input_decode(g.buf, g.nbuf, flush, ev);
        flush = 0;
        if (k) {
            g.nbuf -= k;
            memmove(g.buf, g.buf + k, g.nbuf);
            watch();
            if (ev->key == KEY_PASTE_BEGIN || ev->key == KEY_PASTE_END)
                g.paste = ev->key == KEY_PASTE_BEGIN;
            else if (ev->key == KEY_FOCUS_IN) {
                if (!g.ask && !g.pop_title && !g.answering)
                    load();
            } else if (g.paste && !g.ask)
                ; /* pasted text is not keys */
            else if (g.paste && (ev->key == KEY_ENTER || ev->key == '\t')) {
                ev->key = ' ';
                return 1;
            } else if (ev->key == KEY_MOUSE) {
                hit_t h = hit_at(ev->mx, ev->my);
                if (g.ask)
                    continue;
                if (h.kind == H_KEY && ev->mb == 0 && !ev->mrelease && !g.drag[0])
                    *ev = (kev_t){.key = h.a}; /* what is on the screen as a key */
                return 1;
            } else if (ev->key != KEY_FOCUS_OUT && ev->key != KEY_UNKNOWN)
                return 1;
            continue;
        }
        if (dk_changed() && g.choice == DK_SHARED && !g.pop_title) {
            struct dk_config c;
            dk_load(&c);
            apply_theme(g.choice);
        }
        draw();
        if (term_dead())
            return 0;
        int wait = -1;
        if (g.nbuf)
            wait = 40; /* the rest of a key, or was it Esc? */
        else if (g.runs && !g.first_step)
            wait = (int)(60 - (wall() - g.clock.from.t) % 60) * 1000;
        else if (g.view == V_TODAY)
            wait = 60000; /* the day changes */
        int can_load = !g.ask && !g.pop_title && !g.answering;
        if (g.stale && can_load && !g.nbuf)
            wait = 100; /* git and others write many files at a time */
        struct pollfd p[3] = {{g_in_fd, POLLIN, 0}, {g.sig, POLLIN, 0}, {g.watch, POLLIN, 0}};
        int           n = poll(p, 3, wait < 0 ? -1 : wait > 60000 ? 60000 : wait);
        if (n < 0 && errno != EINTR)
            return 0;
        if (n == 0 && g.nbuf)
            flush = 1;
        else if (n == 0) {
            watch();
            if (!g.ask && !g.pop_title && !g.answering)
                load(); /* the times of the cards go on, too */
        }
        if (n > 0 && p[2].revents)
            g.stale |= watch_read(g.watch);
        if (n > 0 && p[1].revents)
            on_signal();
        if (n > 0 && p[0].revents && g.nbuf < sizeof g.buf) {
            ssize_t r = read(g_in_fd, g.buf + g.nbuf, sizeof g.buf - g.nbuf);
            if (r > 0)
                g.nbuf += (size_t)r;
            else if (r == 0 || (errno != EINTR && errno != EAGAIN))
                return 0; /* the terminal is gone */
        }
    }
    return 0;
}

/* Asks for a line. What is in g.in is there to begin with. 1, or 0 for Esc. */
static int ask(const char *label)
{
    kev_t ev;
    int   ok = 0;
    g.ask = label;
    g.at = strlen(g.in);
    while (next_key(&ev)) {
        if (g.typed && (ev.key == KEY_UP || ev.key == KEY_DOWN)) /* it is found already */
            ev.key = KEY_ENTER;
        size_t n = strlen(g.in), i, k;
        int    cells, printable;
        if (ev.key == KEY_ENTER) {
            ok = 1;
            break;
        }
        if (ev.key == KEY_ESC || ev.key == CTRL('c'))
            break;
        /* where the character before the cursor begins */
        for (i = 0, k = 0; i < g.at; i += k)
            k = utf8_cluster((const unsigned char *)g.in + i, n - i, &cells, &printable);
        size_t before = g.at ? i - k : 0;
        size_t after = g.at < n ? g.at + utf8_cluster((const unsigned char *)g.in + g.at, n - g.at, &cells,
                                                      &printable) : n;
        if (ev.key == KEY_LEFT)
            g.at = before;
        else if (ev.key == KEY_RIGHT)
            g.at = after;
        else if (ev.key == KEY_HOME || ev.key == CTRL('a'))
            g.at = 0;
        else if (ev.key == KEY_END || ev.key == CTRL('e'))
            g.at = n;
        else if (ev.key == KEY_BS || ev.key == KEY_DEL || ev.key == CTRL('u') || ev.key == CTRL('w')) {
            size_t a = ev.key == KEY_BS ? before : g.at, b = ev.key == KEY_DEL ? after : g.at;
            if (ev.key == CTRL('u'))
                a = 0;
            if (ev.key == CTRL('w')) {
                while (a && g.in[a - 1] == ' ')
                    a--;
                while (a && g.in[a - 1] != ' ')
                    a--;
            }
            memmove(g.in + a, g.in + b, n - b + 1);
            g.at = a;
        } else if (ev.key >= 0x20 && ev.key < 0x110000 && !(ev.mod & (MOD_ALT | MOD_CTRL)) &&
                   utf8_width((uint32_t)ev.key) >= 0) {
            char   c[4];
            size_t len = utf8_encode((uint32_t)ev.key, c);
            if (n + len < sizeof g.in) {
                memmove(g.in + g.at + len, g.in + g.at, n - g.at + 1);
                memcpy(g.in + g.at, c, len);
                g.at += len;
            }
        }
        if (g.typed)
            g.typed();
    }
    g.ask = NULL;
    g.msg[0] = '\0';
    return ok;
}

/* A list to choose from. The number of the row, or -1. moved is called when the
 * choice changes; *key gets another key that ended it, one of those in ends. */
static int choose(const char *title, char (*row)[80], int *role, int n, int sel, void (*moved)(int),
                  const char *ends, int *key)
{
    kev_t ev;
    int   r = -1;
    g.pop_title = title;
    g.pop = row;
    g.pop_role = role;
    g.npop = n;
    g.psel = sel < 0 ? 0 : sel;
    g.ptop = 0;
    *key = 0;
    while (next_key(&ev)) {
        int was = g.psel, page = scr_h - 8;
        if (ev.key == KEY_ENTER) {
            r = g.psel;
            break;
        }
        if (ev.key < 128 && ev.key > 31 && strchr(ends, ev.key)) {
            r = g.psel;
            *key = ev.key;
            break;
        }
        if (ev.key == KEY_MOUSE) {
            hit_t h = hit_at(ev.mx, ev.my);
            if (ev.mb >= 64 && ev.mb < 66)
                g.psel = ev.mb == 64 ? (g.psel ? g.psel - 1 : 0) : g.psel < n - 1 ? g.psel + 1 : g.psel;
            else if (h.kind == H_POP && ev.mb == 0 && !ev.mrelease) {
                r = g.psel = h.a;
                break;
            }
        }
        switch (ev.key) {
        case KEY_ESC: case 'q': case CTRL('c'): g.pop_title = NULL; return -1;
        case KEY_UP: case 'k': case 'T': g.psel = (g.psel + n - 1) % n; break;
        case KEY_DOWN: case 'j': case 't': g.psel = (g.psel + 1) % n; break;
        case KEY_PGUP: g.psel = g.psel > page ? g.psel - page : 0; break;
        case KEY_PGDN: g.psel = g.psel + page < n ? g.psel + page : n - 1; break;
        case KEY_HOME: g.psel = 0; break;
        case KEY_END: g.psel = n - 1; break;
        default: break;
        }
        if (moved && g.psel != was)
            moved(g.psel);
    }
    g.pop_title = NULL;
    return r;
}

/* ----------------------------------------------------------------- actions */

static void go(int item, int col)
{
    char   msg[600] = "";
    tick_t k;
    char   what[64];
    int    bad = act_move(&g.b, g.m, item, col, 0, &k, msg, sizeof msg);
    char   key[KEY_MAX];
    memcpy(key, g.b.item[item].key, sizeof key);
    snprintf(what, sizeof what, "%s", g.b.prj[g.b.item[item].prj].col[col].title);
    finish(bad, msg, "%s %s %s", key, sign(S_TO), what);
    over_limit(chosen());
    say_tick(&k);
}

/* The card to the next column on the left or the right that its project has. */
static void move_side(int d)
{
    int i = begin(1);
    if (i < 0)
        return;
    const project_t *p = &g.b.prj[g.b.item[i].prj];
    if (g.view == V_TODAY) { /* the columns of the board can be those of another project */
        int c = g.b.item[i].col + d;
        if (c >= 0 && c < p->ncol) {
            go(i, c);
            return;
        }
        g.msg[0] = '\0';
        finish(0, "", "-");
        return;
    }
    int at = g.c;
    for (int c = 0; c < g.ncol; c++) /* also of one that the board does not show */
        if (g.b.item[i].col >= 0 && !strcmp(g.col[c].id, p->col[g.b.item[i].col].id))
            at = c;
    for (int c = at + d; c >= 0 && c < g.ncol; c += d)
        for (int k = 0; k < p->ncol; k++)
            if (!strcmp(p->col[k].id, g.col[c].id)) {
                go(i, k);
                return;
            }
    g.msg[0] = '\0';
    finish(0, "", "-");
}

static void move_in(int d)
{
    char msg[600] = "";
    int  i = begin(1), bad = 0;
    if (i < 0)
        return;
    const vcol_t *v = &g.col[g.c];
    int           r = g.r + d;
    g.msg[0] = '\0';
    /* Cards of other projects do not have a common order. */
    if (r >= 0 && r < v->n && g.b.item[v->it[r]].prj == g.b.item[i].prj)
        bad = act_place(&g.b, i, v->it[r], d > 0, msg, sizeof msg);
    finish(bad, msg, "%s %s", g.key, d > 0 ? "down" : "up");
}

static void new_task(void)
{
    char label[100], key[KEY_MAX], msg[600];
    int  p = g.prj;
    if (p < 0 && chosen() >= 0)
        p = g.b.item[chosen()].prj; /* that of the chosen card */
    if (p < 0)
        p = 0;
    int col = board_col(&g.b.prj[p], g.col[g.c].id);
    if (col < 0)
        col = 0;
    char id[33], prj[11];
    memcpy(id, g.b.prj[p].col[col].id, sizeof id);
    memcpy(prj, g.b.prj[p].key, sizeof prj);
    snprintf(label, sizeof label, "New in %s, %s:", prj, g.b.prj[p].col[col].title);
    g.in[0] = '\0';
    while (ask(label)) {
        if (!g.in[strspn(g.in, " ")])
            return;
        if (begin(0))
            return;
        p = board_project(&g.b, prj);
        if (p < 0 || board_col(&g.b.prj[p], id) < 0) {
            finish(1, "the project has changed", "-");
            return;
        }
        new_t n = {.title = g.in, .status = id, .prio = PRIO_NORMAL, .due = NO_DAY};
        int   bad = act_add(&g.b, p, &n, key, msg, sizeof msg);
        if (!bad) {
            memcpy(g.key, key, sizeof g.key);
            g.view = g.view == V_LIST ? V_LIST : V_BOARD;
            g.task = 0;
            g.filter[0] = '\0'; /* or it might not be seen */
        }
        finish(bad, msg, "%s is new", key);
        if (!bad)
            return;
    }
}

/* Changes one field of the chosen task to what is typed. */
static void edit_field(int f)
{
    static const char *const KEY[F_COUNT] = {"title", "status", "priority", "tags", "due", "estimate"};
    static const char *const LABEL[F_COUNT] = {"Title:", "", "", "Tags:", "Due (30.12., fri, +3d):",
                                               "Estimate (45m, 3h, 2d):"};
    char msg[600] = "", day[16];
    int  i = chosen(), key;
    if (i < 0)
        return;
    const item_t    *it = &g.b.item[i];
    const project_t *p = &g.b.prj[it->prj];
    if (it->t.err[0]) {
        say(DK_BAD, "%s: %s; e opens the file", it->key, it->t.err);
        return;
    }
    if (f == F_STATUS || f == F_PRIO) {
        char row[MAX_COLS][80];
        int  role[MAX_COLS], n = f == F_STATUS ? p->ncol : PRIO_COUNT;
        for (int k = 0; k < n; k++) {
            int s = f == F_PRIO ? PRIO_SIGN[PRIO_COUNT - 1 - k] : S_COLUMN;
            snprintf(row[k], sizeof row[k], "%s %s", s < 0 ? " " : sign(s),
                     f == F_PRIO ? PRIO_NAME[PRIO_COUNT - 1 - k] : p->col[k].title);
            role[k] = f == F_PRIO ? PRIO_ROLE[PRIO_COUNT - 1 - k] : col_role(p, k);
        }
        int was = f == F_PRIO ? PRIO_COUNT - 1 - it->t.prio : it->col;
        int r = choose(f == F_PRIO ? "Priority" : "Status", row, role, n, was, NULL, "", &key);
        if (r < 0 || r == was || (i = begin(1)) < 0)
            return;
        if (f == F_STATUS) {
            if (r < g.b.prj[g.b.item[i].prj].ncol)
                go(i, r);
            else
                finish(1, "the project has changed", "-");
            return;
        }
        const char *v = PRIO_NAME[PRIO_COUNT - 1 - r];
        finish(act_field(&g.b, i, "priority", v, msg, sizeof msg), msg, "%s is %s", g.key, v);
        return;
    }
    g.in[0] = '\0';
    if (f == F_TITLE)
        snprintf(g.in, sizeof g.in, "%s", it->t.title);
    if (f == F_DUE && it->t.due != NO_DAY) {
        date_fmt(day, it->t.due);
        snprintf(g.in, sizeof g.in, "%s", day);
    }
    if (f == F_EST)
        snprintf(g.in, sizeof g.in, "%s", it->t.estimate);
    for (int k = 0; f == F_TAGS && k < it->t.ntags; k++) {
        size_t n = strlen(g.in);
        snprintf(g.in + n, sizeof g.in - n, "%s%s", k ? " " : "", it->t.tags[k]);
    }
    g.msg[0] = '\0';
    while (ask(LABEL[f])) {
        sbuf_t  v = {0};
        int64_t secs;
        int     due = 0, bad = 0;
        char   *s = g.in + strspn(g.in, " ");
        size_t  n = strlen(s);
        while (n && s[n - 1] == ' ')
            s[--n] = '\0';
        sb_str(&v, "");
        if (f == F_TITLE) {
            bad = !n;
            task_quote(&v, s);
            snprintf(msg, sizeof msg, "the title is empty");
        } else if (f == F_TAGS)
            bad = act_tags(s, &v, msg, sizeof msg);
        else if (n && f == F_DUE) {
            bad = !date_input(s, g.b.today, &due);
            snprintf(msg, sizeof msg, "%.80s is not a date; try 30.12., fri or +3d", s);
            if (!bad) {
                date_fmt(day, due);
                sb_str(&v, day);
            }
        } else if (n) {
            bad = !len_parse(s, n, g.m->day_secs, &secs);
            snprintf(msg, sizeof msg, "%.80s is not a length of time; try 45m, 3h, 1h30m or 2d", s);
            sb_str(&v, s);
        }
        if (bad) { /* it can be put right */
            say(DK_BAD, "%s", msg);
            sb_free(&v);
            continue;
        }
        if ((i = begin(1)) >= 0)
            finish(act_field(&g.b, i, KEY[f], v.p, msg, sizeof msg), msg, "%s: %s", g.key, KEY[f]);
        sb_free(&v);
        return;
    }
}

static void clock_key(void)
{
    char   msg[600] = "", key[KEY_MAX];
    tick_t k;
    int    i = begin(1);
    if (i < 0)
        return;
    const entry_t *e = clock_open(&g.b);
    int            stop = e && e->item == i;
    memcpy(key, g.key, sizeof key);
    int bad = stop ? act_stop(&g.b, g.m, g.b.now, &k, msg, sizeof msg)
                   : act_start(&g.b, g.m, i, "", &k, msg, sizeof msg);
    finish(bad, msg, stop ? "The clock of %s stopped" : "The clock runs for %s", key);
    if (k.stopped)
        say_tick(&k);
}

static void say_over(int64_t over)
{
    char   len[24];
    size_t k = strlen(g.msg);
    if (over < 60 || g.msg_role == DK_BAD)
        return;
    len_fmt(len, sizeof len, over);
    snprintf(g.msg + k, sizeof g.msg - k, "   %s %s of it was recorded already", sign(S_NOTE), len);
    g.msg_role = DK_WARN;
}

static void add_time(void)
{
    char    label[100], msg[600] = "", len[24];
    int     i = chosen(), next, n;
    int64_t over;
    when_t  from, to;
    if (i < 0)
        return;
    snprintf(label, sizeof label, "Time for %s (45m, 9:00-10:15, yesterday 13-14):", g.key);
    g.in[0] = '\0';
    if ((g.view == V_WEEK || g.view == V_DAY) && !g.task && g.day != today()) {
        date_fmt(g.in, g.day);
        strcat(g.in, " ");
    }
    while (ask(label)) {
        char  copy[sizeof g.in], *word[3] = {0}, *save, *w;
        if (!g.in[strspn(g.in, " ")])
            return;
        memcpy(copy, g.in, sizeof copy);
        for (n = 0, w = strtok_r(copy, " ", &save); w && n < 3; w = strtok_r(NULL, " ", &save))
            word[n++] = w;
        if (time_input(word, n, wall(), g.m->day_secs, g.m->day_start, &from, &to, &next, msg, sizeof msg)) {
            say(DK_BAD, "%s", msg);
            continue;
        }
        const char *note = g.in; /* what is after the words of the time */
        for (int k = 0; k < next; k++) {
            note += strspn(note, " ");
            note += strcspn(note, " ");
        }
        note += strspn(note, " ");
        if ((i = begin(1)) < 0)
            return;
        len_fmt(len, sizeof len, to.t - from.t);
        int bad = act_log(&g.b, g.m, i, from, to, note, &over, msg, sizeof msg);
        finish(bad, msg, "%s to %s", len, g.key);
        if (!bad)
            say_over(over);
        return;
    }
}

/* A task by its key or a word of its title. The number of it, or -1. */
static int which_task(const char *label)
{
    int key;
    g.in[0] = '\0';
    while (ask(label)) {
        int  *v = xcalloc((size_t)g.b.nitem + 1, sizeof *v), n = 0, r = -1;
        char *w = g.in + strspn(g.in, " ");
        size_t len = strlen(w);
        while (len && w[len - 1] == ' ')
            w[--len] = '\0';
        for (int i = 0; i < g.b.nitem; i++)
            if (!strcasecmp(g.b.item[i].key, w)) {
                free(v);
                return i;
            }
        for (int done = 0; done < 2; done++) /* what is finished comes last */
            for (int i = 0; i < g.b.nitem; i++)
                if (is_done(&g.b.item[i]) == done && !g.b.item[i].t.err[0] &&
                    (strcasestr(g.b.item[i].key, w) || strcasestr(g.b.item[i].t.title, w)))
                    v[n++] = i;
        if (n) {
            char(*row)[80] = xcalloc((size_t)n, sizeof *row);
            for (int i = 0; i < n; i++)
                snprintf(row[i], sizeof *row, "%-10s %.55s", g.b.item[v[i]].key, g.b.item[v[i]].t.title);
            for (int i = 0; i < n; i++) /* a character that was cut is not shown */
                for (size_t k = strlen(row[i]), c = 0; c < 3 && k && (row[i][k - 1] & 0x80) && k > 60; c++)
                    if ((row[i][--k] & 0xc0) == 0xc0) {
                        row[i][k] = '\0';
                        break;
                    }
            r = n == 1 ? 0 : choose("Which task?", row, NULL, n, 0, NULL, "", &key);
            free(row);
        }
        r = r < 0 ? r : v[r];
        free(v);
        if (n)
            return r;
        say(DK_BAD, "there is no task with %.80s", w);
    }
    return -1;
}

/* An entry can be changed only where it was made. */
static const entry_t *own_entry(const char *id)
{
    const entry_t *e = act_entry(&g.b, id);
    if (!e)
        say(DK_BAD, "that entry is in the log of another machine; change it there");
    return e;
}

/* Changes the times and the note of an entry on one line. 1 if it was changed. */
static int edit_entry(const char *entry)
{
    char           id[9], day[16], was[sizeof g.in], msg[600] = "", len[24];
    const entry_t *e = own_entry(entry);
    int            h, m, next, n;
    int64_t        over;
    if (!e)
        return 0;
    memcpy(id, e->id, sizeof id);
    entry_t old = *e; /* the note is not used after the board is read again */
    date_fmt(day, when_day(e->from));
    when_clock(e->from, &h, &m);
    n = snprintf(g.in, sizeof g.in, "%s %02d:%02d-", day, h, m);
    if (e->open)
        n += snprintf(g.in + n, sizeof g.in - (size_t)n, "now");
    else {
        when_clock(e->to, &h, &m);
        n += snprintf(g.in + n, sizeof g.in - (size_t)n, "%02d:%02d", h, m);
    }
    int times = n; /* these bytes are the times */
    snprintf(g.in + n, sizeof g.in - (size_t)n, "%s%s", e->note[0] ? " " : "", e->note);
    memcpy(was, g.in, sizeof was);
    while (ask("Times and note:")) {
        char   copy[sizeof g.in], *word[3] = {0}, *save, *w;
        when_t from = old.from, to = old.open ? (when_t){0} : old.to;
        if (!strcmp(g.in, was))
            return 0;
        const char *note = g.in + times;
        /* Times that are as they were keep their seconds, and also a length over a day. */
        if (strncmp(g.in, was, (size_t)times) || (*note && *note != ' ')) {
            memcpy(copy, g.in, sizeof copy);
            for (n = 0, w = strtok_r(copy, " ", &save); w && n < 3; w = strtok_r(NULL, " ", &save))
                word[n++] = w;
            when_t a, z;
            if (time_input(word, n, wall(), g.m->day_secs, g.m->day_start, &a, &z, &next, msg, sizeof msg)) {
                say(DK_BAD, "%s", msg);
                continue;
            }
            size_t last = strlen(word[next - 1]);
            int    goes_on = old.open && last > 3 && !strcasecmp(word[next - 1] + last - 3, "now");
            /* A side that was not changed keeps its seconds. */
            from = a.t / 60 == old.from.t / 60 ? old.from : a;
            to = goes_on ? (when_t){0} : !old.open && z.t / 60 == old.to.t / 60 ? old.to : z;
            note = g.in;
            for (int k = 0; k < next; k++) {
                note += strspn(note, " ");
                note += strcspn(note, " ");
            }
        }
        note += strspn(note, " ");
        if (begin(0))
            return 0;
        int bad = act_entry_set(&g.b, g.m, id, -1, from, to, note, &over, msg, sizeof msg);
        len_fmt(len, sizeof len, (to.t ? to.t : g.b.now) - from.t);
        if (!bad && g.deed.n) /* the clock has another id now */
            memcpy(g.did, g.deed.step[g.deed.n - 1].is.id, sizeof g.did);
        finish(bad, msg, "%s: the entry is %s", old.task.key, len);
        say_over(over);
        return !bad;
    }
    return 0;
}

static void drop_entry(const char *entry)
{
    char           id[9], key[KEY_MAX], len[24], msg[600] = "";
    const entry_t *e = own_entry(entry);
    if (!e)
        return;
    memcpy(id, e->id, sizeof id);
    memcpy(key, e->task.key, sizeof key);
    len_fmt(len, sizeof len, (e->open ? g.b.now : e->to.t) - e->from.t);
    if (!begin(0))
        finish(act_entry_drop(&g.b, g.m, id, msg, sizeof msg), msg, "%s of %s was dropped", len, key);
}

static void give_entry(const char *entry)
{
    char           id[9], note[1024], msg[600] = "", key[KEY_MAX];
    const entry_t *e = own_entry(entry);
    int64_t        over;
    if (!e)
        return;
    memcpy(id, e->id, sizeof id);
    int i = which_task("To which task (its key or a word):");
    if (i < 0)
        return;
    memcpy(key, g.b.item[i].key, sizeof key);
    if (begin(0))
        return;
    int bad = (i = board_item(&g.b, key)) < 0 || !(e = act_entry(&g.b, id));
    snprintf(msg, sizeof msg, "the task or the entry is not there any more");
    if (!bad) {
        snprintf(note, sizeof note, "%s", e->note);
        bad = act_entry_set(&g.b, g.m, id, i, e->from, e->open ? (when_t){0} : e->to, note, &over, msg, sizeof msg);
        if (!bad && g.deed.n)
            memcpy(g.did, g.deed.step[g.deed.n - 1].is.id, sizeof g.did);
    }
    finish(bad, msg, "The entry is of %s", key);
}

/* The user has looked at the question, and it does not come back. */
static void answered(const gap_t *q)
{
    for (int i = 0; i < g.ngap; i++)
        if (!strcmp(g.gap[i].entry, q->entry) && g.gap[i].kind == q->kind && g.gap[i].from == q->from) {
            memmove(&g.gap[i], &g.gap[i + 1], (size_t)(g.ngap - i - 1) * sizeof *g.gap);
            g.ngap--;
            break;
        }
    /* Those that are still asked are not in the file, only here. */
    if (begin(0))
        return;
    const entry_t *e = clock_open(&g.b);
    if (e && !strcmp(e->id, q->entry) && clock_sync(&g.b, 1))
        say(DK_BAD, "the answer could not be saved: %s", strerror(errno));
    finish(0, "", "-");
}

static void answer(void)
{
    kev_t ev;
    char  msg[600] = "", key[KEY_MAX] = "", len[24];
    int   k = 0, item = -1;
    g.answering = 1;
    while (g.ngap && next_key(&ev)) {
        k = ev.key;
        if (k == KEY_ESC || k == '\t' || k == 'k' || k == 'e' || k == CTRL('c') ||
            (known(&g.gap[0]) && (k == 'd' || k == 'o')))
            break;
    }
    g.answering = 0;
    if (!g.ngap || g.quit)
        return;
    gap_t q = g.gap[0];
    if (k == 'k') {
        say(DK_GOOD, "Kept; times can be changed in the week view, 3");
        answered(&q);
    } else if (k == 'e') {
        if (edit_entry(q.entry))
            old_questions();
        if (g.ngap && !strcmp(g.gap[0].entry, q.entry) && g.msg_role == DK_GOOD && g.msg[0])
            answered(&q);
    } else if (k == 'd' || k == 'o') {
        if (k == 'o') {
            if ((item = which_task("It was work on (a key or a word):")) < 0)
                return;
            memcpy(key, g.b.item[item].key, sizeof key);
        }
        if (begin(0))
            return;
        int bad = key[0] && (item = board_item(&g.b, key)) < 0;
        snprintf(msg, sizeof msg, "%s is not there any more", key);
        bad = bad || act_entry_cut(&g.b, g.m, q.entry, q.from, q.to, item, msg, sizeof msg);
        len_fmt(len, sizeof len, q.to - q.from);
        if (key[0])
            finish(bad, msg, "%s went from %s to %s", len, q.task.key, key);
        else
            finish(bad, msg, "%s was taken out of %s", len, q.task.key);
    }
}

static void trash(void)
{
    char   msg[600] = "", key[KEY_MAX];
    tick_t k;
    int    i = begin(1);
    if (i < 0)
        return;
    memcpy(key, g.key, sizeof key);
    g.key[0] = '\0';
    int bad = act_trash(&g.b, g.m, i, &k, msg, sizeof msg);
    if (bad)
        memcpy(g.key, key, sizeof key);
    finish(bad, msg, "%s to the trash", key);
    say_tick(&k);
}

static void undo_key(int back)
{
    char msg[600] = "";
    if (begin(0))
        return;
    g.b.deed = NULL;
    int r = undo_go(&g.undo, &g.b, back, msg, sizeof msg);
    if (r > 0) { /* the choice goes to the task that changed */
        const deed_t *d = &g.undo.v[back ? g.undo.at : g.undo.at - 1];
        for (int i = 0; i < d->n; i++)
            if (d->step[i].path) {
                const char *s = strrchr(d->step[i].path, '/') + 1;
                snprintf(g.key, sizeof g.key, "%.*s", (int)strcspn(s, "."), s);
            }
    }
    say(r > 0 ? DK_GOOD : r ? DK_BAD : DK_DIM, "%s", msg);
    finish(0, "", "-");
}

static void tick(void)
{
    char msg[600] = "";
    int  n = g.line[g.tsel].n;
    size_t at;
    if (!task_check_at(g.text.p, g.text.len, n, &at))
        return;
    int was = g.text.p[at] != ' ', i = begin(1);
    if (i >= 0)
        finish(act_tick(&g.b, i, n, was, msg, sizeof msg), msg, "%s: %s", g.key, was ? "cleared" : "ticked");
}

static int in_path(const char *name)
{
    char        p[PATH_MAX];
    const char *s = getenv("PATH");
    while (s && *s) {
        size_t n = strcspn(s, ":");
        if (snprintf(p, sizeof p, "%.*s/%s", (int)n, s, name) < (int)sizeof p && !access(p, X_OK))
            return 1;
        s += n + (s[n] == ':');
    }
    return 0;
}

/* The task in the user's editor. The board is not locked meanwhile. */
static void edit_text(void)
{
    char        path[PATH_MAX + 80], cmd[400], file[64];
    const char *v = getenv("VISUAL"), *e = getenv("EDITOR");
    sbuf_t      old = {0}, new = {0};
    int         i = chosen(), status = 0;
    if (i < 0)
        return;
    const char *ed = g.m->editor[0] ? g.m->editor : v && *v ? v : e && *e ? e : in_path("dcedit") ? "dcedit" : "vi";
    board_path(&g.b, &g.b.item[i], file, sizeof file);
    snprintf(path, sizeof path, "%s/%s", g.dir, file);
    if (snprintf(cmd, sizeof cmd, "%s \"$1\"", ed) >= (int)sizeof cmd ||
        store_read(g.b.fd, file, TASK_MAX_FILE, &old, NULL)) {
        say(DK_BAD, "%s cannot be opened in the editor", g.key);
        return;
    }
    term_close();
    pid_t pid = fork();
    if (!pid) {
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        execl("/bin/sh", "sh", "-c", cmd, "dcboard", path, (char *)NULL);
        _exit(127);
    }
    while (pid > 0 && waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    term_open(g.mouse);
    resize();
    if (pid < 0 || (WIFEXITED(status) && WEXITSTATUS(status) == 127))
        say(DK_BAD, "the editor %.200s did not start; set $EDITOR or editor in the settings", ed);
    if (!store_read(g.b.fd, file, TASK_MAX_FILE, &new, NULL) &&
        (new.len != old.len || memcmp(new.p, old.p, new.len))) {
        deed_file(&g.deed, DID_FILE, file, old.p, old.len, new.p, new.len);
        snprintf(g.deed.what, sizeof g.deed.what, "%s: text", g.key);
        say(DK_GOOD, "%s", g.deed.what);
        undo_push(&g.undo, &g.deed);
    }
    sb_free(&old);
    sb_free(&new);
    load();
}

static void theme_moved(int row) { apply_theme(row - 1); }

static void themes(void)
{
    int  n = dk_theme_count() + 1, key;
    char(*row)[80] = xcalloc((size_t)n, sizeof *row), msg[200] = "";
    for (int i = 0; i < n; i++)
        dk_choice_name(i - 1, row[i], sizeof row[i]);
    int r = choose("Theme: Enter for dcboard, s for all", row, NULL, n, g.choice + 1, theme_moved, "s", &key);
    free(row);
    if (r >= 0) {
        int c = dk_choice_save(g.m->config, r - 1, key == 's', msg, sizeof msg);
        if (c != DK_NO_THEME)
            g.choice = c;
        say(c == DK_NO_THEME ? DK_BAD : DK_GOOD, "%s", msg);
    }
    apply_theme(g.choice);
}

/* Makes a project and goes to it. */
static int make_project(const char *key, const char *name)
{
    char msg[600] = "";
    if (begin(0))
        return -1;
    int bad = act_project(&g.b, key, name, msg, sizeof msg);
    finish(bad, msg, "%s", key);
    if (!bad) {
        say(DK_GOOD, "%s is new; n makes its first task", key);
        g.prj = board_project(&g.b, key);
        g.key[0] = '\0';
        g.c = g.r = 0;
        g.filter[0] = '\0';
    }
    return bad;
}

/* Cuts the spaces around what was typed. */
static const char *trimmed(void)
{
    size_t n = strlen(g.in);
    while (n && g.in[n - 1] == ' ')
        g.in[--n] = '\0';
    return g.in + strspn(g.in, " ");
}

/* The first start: asks for the name and the key of a project and makes it. Nothing is
 * written before that. 0 if the user did not want one. */
static int first_project(void)
{
    char key[11] = "", real[PATH_MAX];
    g.in[0] = '\0';
    for (g.first_step = 1; g.first_step;) {
        if (!ask("Name")) { /* what is asked is told by draw_first */
            if (g.first_step == 1 || g.quit)
                return 0;
            g.first_step = 1;
            snprintf(g.in, sizeof g.in, "%s", g.first_name);
            continue;
        }
        const char *s = trimmed();
        if (g.first_step == 1) {
            if (!*s)
                say(DK_WARN, "the name is empty");
            else if (strlen(s) >= sizeof g.first_name)
                say(DK_WARN, "the name is too long");
            else {
                snprintf(g.first_name, sizeof g.first_name, "%s", s);
                key_of(g.first_name, key);
                snprintf(g.in, sizeof g.in, "%s", key);
                g.first_step = 2;
            }
            continue;
        }
        int fits = strlen(s) < sizeof key;
        snprintf(key, sizeof key, "%.10s", fits ? s : "");
        for (char *c = key; *c; c++)
            *c = *c >= 'a' && *c <= 'z' ? (char)(*c - 32) : *c;
        if (!project_valid(key, strlen(key)))
            say(DK_WARN, "it is 2-10 of A-Z and 0-9, beginning with a letter");
        else if (mkdir_all(g.dir) || !realpath(g.dir, real))
            say(DK_BAD, "%.300s: %s", g.dir, strerror(errno));
        else {
            memcpy(g.dir, real, sizeof g.dir);
            if (!make_project(key, g.first_name))
                g.first_step = 0;
        }
    }
    arrange();
    sums();
    return 1;
}

static void new_project(void)
{
    char name[96];
    snprintf(g.in, sizeof g.in, "%s", "");
    if (!ask("New project, such as GARDEN The garden:"))
        return;
    char  *w = g.in + strspn(g.in, " "), *rest = w + strcspn(w, " ");
    size_t n = (size_t)(rest - w);
    rest += strspn(rest, " ");
    if (!n)
        return;
    for (char *c = w; c < w + n; c++)
        *c = *c >= 'a' && *c <= 'z' ? (char)(*c - 32) : *c;
    w[n] = '\0';
    if (strlen(*rest ? rest : w) >= sizeof name) {
        say(DK_WARN, "the name is too long");
        return;
    }
    snprintf(name, sizeof name, "%s", *rest ? rest : w);
    char key[11];
    snprintf(key, sizeof key, "%.10s", w);
    int long_key = strlen(w) >= sizeof key;
    make_project(long_key ? "" : key, name);
}

static void projects(void)
{
    int  n = g.b.nprj + 2, key;
    char(*row)[80] = xcalloc((size_t)n, sizeof *row);
    int *role = xcalloc((size_t)n, sizeof *role);
    snprintf(row[0], sizeof *row, "All projects");
    role[0] = DK_ACCENT;
    snprintf(row[n - 1], sizeof *row, "+ New project");
    role[n - 1] = DK_GOOD;
    for (int i = 1; i < n - 1; i++) {
        snprintf(row[i], sizeof *row, "%-10s %.60s", g.b.prj[i - 1].key, g.b.prj[i - 1].name);
        role[i] = series(g.b.prj[i - 1].color);
    }
    int r = choose("Project", row, role, n, g.prj + 1, NULL, "", &key);
    free(row);
    free(role);
    if (r == n - 1)
        new_project();
    if (r >= 0) {
        g.prj = r == n - 1 ? g.prj : r - 1;
        if (g.view == V_TODAY) /* it has all of them, so the board shows the choice */
            g.view = V_BOARD;
        g.task = 0;
        g.rsel = 0;
        arrange();
        sums();
    }
}

static const struct {
    int         key;
    const char *name, *what;
} MENU[] = {{'n', "n", "New task in this column"},
            {KEY_ENTER, "Enter", "Open; in a task: change a field, an entry, tick"},
            {'H', "H  Shift-Left", "Move the card to the left"},
            {'L', "L  Shift-Right", "Move the card to the right"},
            {'K', "K  Shift-Up", "Move the card up"},
            {'J', "J  Shift-Down", "Move the card down"},
            {' ', "Space", "Start or stop the clock"},
            {'a', "a", "Add time afterwards"},
            {'e', "e", "Edit the text in an editor"},
            {'/', "/", "Find on the board and in the list"},
            {'2', "2", "The list: all tasks, also those done long ago"},
            {'3', "3", "The week: times by day, where they are changed"},
            {'4', "4", "The report"},
            {'5', "5", "Today: what is late, due and in progress in all projects"},
            {'1', "1", "The board"},
            {'p', "p", "Priority"},
            {'d', "d", "Due date"},
            {'g', "g", "Estimate"},
            {'#', "#", "Tags"},
            {'x', "x", "To the trash; on an entry: drop it"},
            {'\t', "Tab", "Answer the question about the clock"},
            {'u', "u", "Undo"},
            {CTRL('r'), "Ctrl-R", "Redo"},
            {'P', "P", "Choose or make a project"},
            {'t', "t", "Theme"},
            {'r', "r", "Read the board again"},
            {'?', "?  F1", "Help"},
            {'q', "q", "Quit"}};

static int menu(void)
{
    char row[ARRAY_LEN(MENU)][80];
    int  key;
    for (size_t i = 0; i < ARRAY_LEN(MENU); i++)
        snprintf(row[i], sizeof row[i], "%-15s %s", MENU[i].name, MENU[i].what);
    int r = choose("What to do, and the keys", row, NULL, ARRAY_LEN(MENU), 0, NULL, "", &key);
    return r < 0 ? 0 : MENU[r].key;
}

static void to(int c, int r)
{
    if (c < 0 || c >= g.ncol)
        return;
    int n = g.col[c].n;
    g.c = c;
    g.r = r >= n ? n - 1 : r;
    if (g.r < 0)
        g.r = 0;
    g.key[0] = '\0';
    if (n)
        memcpy(g.key, g.b.item[g.col[c].it[g.r]].key, sizeof g.key);
}

static void filter_typed(void)
{
    size_t n = strlen(g.in);
    if (n >= sizeof g.filter)
        for (n = sizeof g.filter - 1; n && ((unsigned char)g.in[n] & 0xc0) == 0x80; n--)
            ; /* no half characters */
    memcpy(g.filter, g.in, n);
    g.filter[n] = '\0';
    arrange();
    sums();
}

static void find(void)
{
    if (g.view > V_LIST)
        show_view(V_LIST);
    g.task = 0;
    snprintf(g.in, sizeof g.in, "%s", g.filter);
    g.typed = filter_typed;
    int ok = ask("Find (word, #tag, @column, !high, due:week):");
    g.typed = NULL;
    if (!ok)
        g.filter[0] = '\0';
    arrange();
    sums();
}

/* The card that is held goes where the mouse is. */
static void drop(void)
{
    hit_t  t = hit_at(g.mx, g.my);
    char   id[33], other[KEY_MAX] = "", msg[600] = "", key[KEY_MAX], what[64];
    int    after = 1, bad = 0;
    tick_t k = {0};
    if ((t.kind != H_CARD && t.kind != H_COL) || t.a >= g.ncol)
        return;
    const vcol_t *v = &g.col[t.a];
    memcpy(id, v->id, sizeof id);
    if (t.kind == H_CARD && t.b < v->n) {
        memcpy(other, g.b.item[v->it[t.b]].key, sizeof other);
        after = g.my >= t.y + t.h / 2;
    } else if (v->n)
        memcpy(other, g.b.item[v->it[v->n - 1]].key, sizeof other);
    if (!strcmp(other, g.drag) && t.kind == H_CARD) /* on itself */
        return;
    memcpy(g.key, g.drag, sizeof g.key);
    int i = begin(1);
    if (i < 0)
        return;
    const item_t    *it = &g.b.item[i];
    const project_t *p = &g.b.prj[it->prj];
    int              col = -1, o = other[0] ? board_item(&g.b, other) : -1;
    for (int c = 0; c < p->ncol; c++)
        if (!strcmp(p->col[c].id, id))
            col = c;
    memcpy(key, it->key, sizeof key);
    if (col < 0) {
        snprintf(msg, sizeof msg, "%s has no such column", p->key);
        bad = 1;
    } else {
        snprintf(what, sizeof what, "%s", p->col[col].title);
        if (it->col != col)
            bad = act_move(&g.b, g.m, i, col, 0, &k, msg, sizeof msg);
        /* The order is only of cards of the same project. */
        if (!bad && o >= 0 && o != i && g.b.item[o].prj == it->prj && g.b.item[o].col == col)
            bad = act_place(&g.b, i, o, after, msg, sizeof msg);
    }
    g.msg[0] = '\0';
    finish(bad, msg, "%s %s %s", key, sign(S_TO), what);
    over_limit(chosen());
    say_tick(&k);
}

static void key(kev_t ev);

static void mouse(kev_t ev)
{
    hit_t h = hit_at(ev.mx, ev.my);
    if (ev.mb == 64 || ev.mb == 65) {
        kev_t k = {.key = ev.mb == 64 ? KEY_UP : KEY_DOWN};
        for (int i = 0; i < (g.task || g.help ? 3 : 1); i++)
            key(k);
        return;
    }
    if ((ev.mb & 3) != 0)
        return;
    if (ev.mb & 128) { /* it moves with the button down */
        if (!g.drag[0] || (!g.dragging && ev.mx == g.mx && ev.my == g.my))
            return;
        g.dragging = 1;
        g.mx = ev.mx;
        g.my = ev.my;
        if (h.kind == H_CARD || h.kind == H_COL)
            say(DK_ACCENT, "%s %s %s", g.drag, sign(S_TO), g.col[h.a].title);
        else
            say(DK_DIM, "%s stays where it is", g.drag);
        return;
    }
    if (ev.mrelease) {
        int was = g.dragging;
        g.dragging = 0;
        if (was) {
            g.click_at = 0; /* a new press is not a double click */
            g.msg[0] = '\0';
            g.mx = ev.mx;
            g.my = ev.my;
            drop();
        }
        g.drag[0] = '\0';
        return;
    }
    g.msg[0] = '\0';
    int twice = millis() - g.click_at < 400 && h.kind == g.click.kind && h.a == g.click.a && h.b == g.click.b;
    g.click = h;
    g.click_at = twice ? 0 : millis();
    g.drag[0] = '\0';
    kev_t enter = {.key = KEY_ENTER};
    if (h.kind == H_CARD || h.kind == H_COL) {
        to(h.a, h.kind == H_CARD ? h.b : h.a == g.c ? g.r : 0);
        if (h.kind == H_CARD && !twice) {
            memcpy(g.drag, g.key, sizeof g.drag);
            g.mx = ev.mx;
            g.my = ev.my;
        }
        if (h.kind == H_COL)
            return;
    } else if (h.kind == H_ROW || h.kind == H_CELL) {
        if (is_list())
            g.lsel = h.a;
        else if (g.view == V_DAY && h.a < g.rep.nslice) {
            g.dsel = h.a;
            memcpy(g.did, g.rep.slice[h.a].e->id, sizeof g.did);
        } else if (g.view == V_REPORT)
            g.rsel = h.a;
        else if (g.view == V_WEEK) {
            g.wsel = h.a;
            memcpy(g.wkey, g.week[h.a].key, sizeof g.wkey);
            if (h.kind == H_CELL)
                g.day = g.rep.ask.from + h.b;
        }
        choose_task();
    } else if (h.kind == H_LINE && can_choose(h.a))
        g.tsel = h.a;
    else
        return;
    if (twice)
        key(enter);
}

/* ---------------------------------------------------------------- the loop */

/* The next line that can be chosen; the text scrolls if there is none near. */
static void task_step(int d, int times)
{
    while (times--) {
        int l = g.tsel + d;
        while (l >= 0 && l < g.nline && !can_choose(l) && l != g.tsel + d * (scr_h / 2))
            l += d;
        if (l < 0 || l >= g.nline) {
            if (d < 0)
                return;
            l = g.nline - 1;
        }
        g.tsel = l;
    }
}

static void open_task(void)
{
    if (chosen() < 0)
        return;
    g.task = 1;
    g.tsel = g.ttop = 0;
    lines();
}

static void to_day(int day)
{
    int week = day - day_week(day) != g.day - day_week(g.day) || g.view == V_DAY;
    g.day = day;
    if (week)
        sums();
}

/* The keys of the week, day and report views. 0 if k is not one. */
static int view_key(int k)
{
    int page = scr_h - 9, step = k == KEY_UP || k == 'k' ? -1 : k == KEY_DOWN || k == 'j' ? 1
               : k == KEY_PGUP ? -page : k == KEY_PGDN ? page : k == KEY_HOME ? -100000 : k == KEY_END ? 100000 : 0;
    int *sel = is_list() ? &g.lsel : g.view == V_WEEK ? &g.wsel : g.view == V_DAY ? &g.dsel : &g.rsel;
    int  n = is_list() ? g.nlist : g.view == V_WEEK ? g.nweek + 1 : g.view == V_DAY ? g.rep.nslice : g.rep.nrow;
    if (step) {
        *sel = *sel + step >= n ? n - 1 : *sel + step;
        *sel = *sel < 0 ? 0 : *sel;
        if (g.view == V_WEEK)
            memcpy(g.wkey, g.week[g.wsel].key, sizeof g.wkey);
        if (g.view == V_DAY && n)
            memcpy(g.did, g.rep.slice[g.dsel].e->id, sizeof g.did);
        return 1;
    }
    if (is_list()) {
        int list = g.view == V_LIST;
        if (k == KEY_ENTER)
            open_task();
        else if (k == 'o' && list) {
            g.order = (g.order + 1) % O_COUNT;
            sums();
        } else if ((k == KEY_ESC || k == KEY_BS) && g.filter[0] && list) {
            g.filter[0] = '\0';
            arrange();
            sums();
        } else if (k == KEY_ESC || k == KEY_BS)
            show_view(V_BOARD);
        else
            return k == 'J' || k == 'K';
        return 1;
    }
    const entry_t *e = g.view == V_DAY && g.rep.nslice ? g.rep.slice[g.dsel].e : NULL;
    if (k == '[' || k == ']') {
        int d = k == '[' ? -1 : 1;
        if (g.view == V_REPORT) {
            int from = g.own_from, days = g.own_to - g.own_from + 1;
            if (from != NO_DAY) { /* as many days before or after them */
                g.own_from += d * days;
                g.own_to += d * days;
            } else
                g.off += d;
            sums();
        } else
            to_day(g.day + (g.view == V_WEEK ? d * 7 : d));
        return 1;
    }
    if (g.view != V_REPORT && (k == KEY_LEFT || k == 'h' || k == KEY_RIGHT || k == 'l')) {
        to_day(g.day + (k == KEY_LEFT || k == 'h' ? -1 : 1));
        return 1;
    }
    if (k == KEY_ESC || k == KEY_BS) {
        show_view(g.view == V_DAY ? V_WEEK : V_BOARD);
        return 1;
    }
    if (g.view == V_WEEK && k == KEY_ENTER) {
        char want[KEY_MAX];
        memcpy(want, g.wkey, sizeof want);
        show_view(V_DAY);
        for (int i = g.rep.nslice; want[0] && i-- > 0;) { /* the first one of the task */
            const entry_t *x = g.rep.slice[i].e;
            if (!strcmp(x->item >= 0 ? g.b.item[x->item].key : x->task.key, want)) {
                g.dsel = i;
                memcpy(g.did, x->id, sizeof g.did);
            }
        }
        return 1;
    }
    if (g.view == V_DAY && (k == KEY_ENTER || k == 'x' || k == 'o')) {
        if (e && k == KEY_ENTER)
            edit_entry(e->id);
        else if (e && k == 'x')
            drop_entry(e->id);
        else if (e)
            give_entry(e->id);
        return 1;
    }
    if (g.view != V_REPORT)
        return k == 'x' || k == 'H' || k == 'L' || k == 'J' || k == 'K';
    switch (k) {
    case 'b': g.by = (g.by + 1) % BY_COUNT; break;
    case 'w':
        g.span = g.own_from != NO_DAY ? 0 : (g.span + 1) % SPAN_COUNT;
        g.own_from = NO_DAY;
        g.off = 0;
        break;
    case 'f': {
        char *save, *a, *z;
        int   from, to;
        g.in[0] = '\0';
        while (ask("From and to (1.12. 7.12., or mon):")) {
            char copy[sizeof g.in];
            memcpy(copy, g.in, sizeof copy);
            a = strtok_r(copy, " ", &save);
            z = a ? strtok_r(NULL, " ", &save) : NULL;
            if (!a)
                return 1;
            if (!date_input_past(a, today(), &from) || (z && !date_input_past(z, today(), &to)))
                say(DK_BAD, "that is not a day; try 1.12., mon or 2026-12-01");
            else if (!z)
                to = today();
            if (g.msg[0])
                continue;
            if (to < from) {
                say(DK_BAD, "the period ends before it begins");
                continue;
            }
            g.own_from = from;
            g.own_to = to;
            break;
        }
        break;
    }
    case KEY_ENTER:
        if (g.rsel < g.rep.nrow && g.rep.row[g.rsel].day != NO_DAY) {
            g.day = g.rep.row[g.rsel].day;
            g.wkey[0] = '\0';
            show_view(V_DAY);
        } else if (g.rsel < g.rep.nrow && g.rep.row[g.rsel].item >= 0) {
            choose_task();
            open_task();
        }
        return 1;
    default: return k == 'x' || k == 'H' || k == 'L' || k == 'J' || k == 'K';
    }
    g.rsel = 0;
    sums();
    return 1;
}

static void key(kev_t ev)
{
    int k = ev.key, page = 4;
    if (k == KEY_MOUSE) {
        mouse(ev);
        return;
    }
    g.drag[0] = '\0';
    g.dragging = 0;
    if (ev.mod & MOD_SHIFT)
        k = k == KEY_LEFT ? 'H' : k == KEY_RIGHT ? 'L' : k == KEY_UP ? 'K' : k == KEY_DOWN ? 'J' : k;
    if (ev.mod & (MOD_ALT | MOD_CTRL))
        return;
    g.msg[0] = '\0';
    if (g.help) {
        int h = bottom() - 3, d = k == KEY_UP || k == 'k' ? -1 : k == KEY_DOWN || k == 'j' ? 1 : k == KEY_PGUP ? -h
                : k == KEY_PGDN || k == ' ' ? h : k == KEY_HOME ? -1000 : k == KEY_END ? 1000 : 0;
        g.htop = g.htop + d < 0 ? 0 : g.htop + d;
        if (k == KEY_ESC || k == 'q' || k == '?' || k == KEY_F1 || k == KEY_BS || k == CTRL('c'))
            g.help = 0;
        return;
    }
    if (k == 'm')
        k = menu();
    if (k == '?' || k == KEY_F1) {
        g.help = 1;
        g.htop = 0;
        return;
    }
    /* Others may have changed the board; what is chosen and seen should be true. */
    if (k && mono() - g.read_at > 5)
        load();
    if (g.view != V_BOARD && !g.task) {
        if (view_key(k)) {
            if (!g.task && g.view != V_BOARD)
                choose_task();
            return;
        }
        choose_task();
    }
    if (g.task && g.tsel < g.nline && g.line[g.tsel].kind == L_ENTRY && (k == 'x' || k == KEY_ENTER)) {
        const entry_t *e = g.line[g.tsel].what;
        if (k == 'x')
            drop_entry(e->id);
        else
            edit_entry(e->id);
        return;
    }
    switch (k) {
    case '1': show_view(V_BOARD); return;
    case '2': show_view(V_LIST); return;
    case '/': find(); return;
    case '3': show_view(V_WEEK); return;
    case '4': show_view(V_REPORT); return;
    case '5': show_view(V_TODAY); return;
    case '\t':
        if (g.ngap)
            answer();
        else
            say(DK_DIM, "there is no question to answer");
        return;
    case 'q': case CTRL('c'): g.quit = 1; return;
    case 'n': new_task(); return;
    case 'H': move_side(-1); return;
    case 'L': move_side(1); return;
    case ' ': clock_key(); return;
    case 'a': add_time(); return;
    case 'e': edit_text(); return;
    case 'p': edit_field(F_PRIO); return;
    case 'd': edit_field(F_DUE); return;
    case 'g': edit_field(F_EST); return;
    case '#': edit_field(F_TAGS); return;
    case 'x': trash(); return;
    case 'u': undo_key(1); return;
    case CTRL('r'): undo_key(0); return;
    case 't': themes(); return;
    case 'P': projects(); return;
    case 'r': load(); return;
    case CTRL('z'):
        term_close();
        raise(SIGSTOP);
        term_open(g.mouse);
        resize();
        load();
        return;
    default: break;
    }
    if (g.task) {
        switch (k) {
        case KEY_ESC: case KEY_LEFT: case 'h': case KEY_BS:
            g.task = 0;
            arrange();
            break;
        case KEY_UP: case 'k': task_step(-1, 1); break;
        case KEY_DOWN: case 'j': task_step(1, 1); break;
        case KEY_PGUP: g.tsel = g.tsel > scr_h - 6 ? g.tsel - (scr_h - 6) : 0; break;
        case KEY_PGDN: g.tsel = g.tsel + scr_h - 6 < g.nline ? g.tsel + scr_h - 6 : g.nline - 1; break;
        case KEY_HOME: g.tsel = 0; break;
        case KEY_END: g.tsel = g.nline - 1; break;
        case KEY_ENTER:
            if (can_choose(g.tsel) && g.line[g.tsel].kind == L_CHECK)
                tick();
            else if (can_choose(g.tsel))
                edit_field(g.line[g.tsel].n);
            break;
        default: break;
        }
        return;
    }
    if (g.view != V_BOARD)
        return;
    switch (k) {
    case KEY_ESC:
        if (g.filter[0]) {
            g.filter[0] = '\0';
            arrange();
        }
        break;
    case KEY_LEFT: case 'h': to(g.c - 1, g.r); break;
    case KEY_RIGHT: case 'l': to(g.c + 1, g.r); break;
    case KEY_UP: case 'k': to(g.c, g.r - 1); break;
    case KEY_DOWN: case 'j': to(g.c, g.r + 1); break;
    case KEY_PGUP: to(g.c, g.r - page); break;
    case KEY_PGDN: to(g.c, g.r + page); break;
    case KEY_HOME: to(g.c, 0); break;
    case KEY_END: to(g.c, INT_MAX); break;
    case 'J': move_in(1); break;
    case 'K': move_in(-1); break;
    case KEY_ENTER: open_task(); break;
    default: break;
    }
}

int ui_run(const me_t *m, const char *dir, int named, const char *open, int color, char *msg, size_t size)
{
    struct dk_config c;
    sigset_t         set, before;
    kev_t            ev;
    memset(&g, 0, sizeof g);
    g.m = m;
    g.prj = -1;
    g.by = BY_TASK;
    g.own_from = NO_DAY;
    g.watch = -1;
    int missing = !realpath(dir, g.dir);
    if (missing && (named || open || errno != ENOENT))
        return UI_NONE;
    if (missing)
        snprintf(g.dir, sizeof g.dir, "%s", dir);
    else if (load()) {
        snprintf(msg, size, "%s", g.msg);
        return UI_FAILED;
    }
    int first = !g.b.nprj;
    if (first && open) {
        board_close(&g.b);
        return UI_NONE;
    }
    if (open) {
        int i = board_item(&g.b, open), p = board_project(&g.b, open);
        if (i < 0 && p < 0) {
            snprintf(msg, size, "there is no command, project or task %s", open);
            board_close(&g.b);
            return UI_NOT_FOUND;
        }
        g.prj = i >= 0 ? g.b.item[i].prj : p;
        if (i >= 0)
            memcpy(g.key, g.b.item[i].key, sizeof g.key);
    } else if (g.b.nprj == 1)
        g.prj = 0;
    /* It begins from where the work is, not from the first card that load() chose. */
    if (!open)
        g.key[0] = '\0';
    for (int i = 0; !g.key[0] && !open && i < g.b.nitem; i++)
        if (g.b.item[i].running)
            memcpy(g.key, g.b.item[i].key, sizeof g.key);
    if (!open || !strchr(open, '-')) {
        char want[KEY_MAX];
        memcpy(want, g.key, sizeof want);
        g.c = 0;
        g.r = 0;
        if (!want[0] || g.prj >= 0)
            g.key[0] = '\0';
        if (want[0])
            memcpy(g.key, want, sizeof want);
    }
    arrange();

    dk_load(&c);
    int bits = color == COLOR_NEVER ? 0 : dk_color_bits();
    if (c.color >= 0 && c.color < bits)
        bits = c.color;
    g.choice = dk_choice_own(m->config);
    if (g.choice == DK_NO_THEME)
        g.choice = DK_SHARED;
    g.mouse = m->mouse >= 0 ? m->mouse : c.mouse != 0;
    scr_open(bits, c.background != 0);
    apply_theme(g.choice);

    sigemptyset(&set);
    const int sigs[] = {SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGWINCH, SIGCONT};
    for (size_t i = 0; i < ARRAY_LEN(sigs); i++)
        sigaddset(&set, sigs[i]);
    sigprocmask(SIG_BLOCK, &set, &before);
    signal(SIGPIPE, SIG_IGN);
    g.sig = signalfd(-1, &set, SFD_CLOEXEC | SFD_NONBLOCK);
    term_install_fatal_handlers();
    int bad = g.sig < 0 || term_open(g.mouse);
    if (!bad) {
        resize();
        watch_begin();
        if (open && strchr(open, '-'))
            open_task();
        if (!first || first_project()) {
            g.intro = first;
            while (next_key(&ev)) {
                if (g.intro) {
                    if (ev.key == KEY_MOUSE)
                        continue; /* such as the wheel; a click is a key already */
                    g.intro = 0;
                    if (ev.key != 'n' && ev.key != 'm' && ev.key != '?')
                        continue; /* any key closes it, and these do also what it told */
                }
                key(ev);
            }
        }
        term_close();
    }
    if (g.sig >= 0)
        close(g.sig);
    sigprocmask(SIG_SETMASK, &before, NULL);
    for (int i = 0; i < MAX_VC; i++)
        free(g.col[i].it);
    if (g.watch >= 0)
        close(g.watch);
    no_bodies();
    free(g.pass);
    free(g.list);
    free(g.line);
    free(g.week);
    report_free(&g.rep);
    sb_free(&g.text);
    undo_free(&g.undo);
    scr_close();
    if (g.loaded)
        board_close(&g.b);
    if (bad)
        snprintf(msg, size, "the terminal cannot be used");
    return bad ? UI_FAILED : UI_OK;
}
