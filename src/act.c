/* act.c - the actions that change a board */
#pragma GCC optimize("Os") /* it runs once for a command */

#include "act.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "undo.h"
#include "when.h"

static const char *why(void)
{
    return errno == EBADMSG ? "the file cannot be understood; dcboard check tells more"
         : errno == EAGAIN  ? "another program keeps on changing the file"
         : errno == ESTALE  ? "the text has been changed since"
         : errno == ELOOP   ? "a symbolic link is not followed" : strerror(errno);
}

/* The log is right, but the copy for quick reading is not. */
static int not_now(char *msg, size_t size)
{
    snprintf(msg, size, "the time log is right, but ~/.local/state/dcboard/now could not be written: %s",
             why());
    return -1;
}

int act_project(board_t *b, const char *key, const char *name, char *msg, size_t size)
{
    char   path[64];
    sbuf_t s = {0};
    if (!project_valid(key, strlen(key))) {
        snprintf(msg, size, "a project is 2-10 of A-Z and 0-9, beginning with a letter");
        return -1;
    }
    for (const char *c = name; *c; c++)
        if ((unsigned char)*c < 0x20) {
            snprintf(msg, size, "the name has to be on one line");
            return -1;
        }
    snprintf(path, sizeof path, "projects/%s", key);
    sb_fmt(&s, "name = %s\n"
               "columns = backlog doing review done\n"
               "title.doing = In progress\n"
               "#limit.doing = 3\n"
               "clock = doing\n"
               "done = done\n"
               "#color = 1            # 1-8, a color of the theme\n", name);
    /* A folder without the file project can be there: it was made by hand, or the
     * program was stopped in between. */
    int r = store_mkdir(b->fd, "projects") || store_mkdir(b->fd, path);
    if (!r) {
        strcat(path, "/project");
        r = store_create(b->fd, path, s.p, s.len);
    }
    if (r && errno == EEXIST)
        snprintf(msg, size, "there is already a project %s", key);
    else if (r)
        snprintf(msg, size, "%s: %s", path, why());
    sb_free(&s);
    return r ? -1 : 0;
}

int act_add(board_t *b, int prj, const new_t *n, char key[KEY_MAX], char *msg, size_t size)
{
    project_t *p = &b->prj[prj];
    sbuf_t     s = {0};
    char       rank[RANK_MAX + 1], uid[9], day[16], path[64];
    int        col = board_col(p, n->status), r = -1;
    size_t     len = strlen(n->title);
    for (size_t i = 0; i < len; i++)
        if ((unsigned char)n->title[i] < 0x20 || n->title[i] == 0x7f) {
            snprintf(msg, size, "the title has to be on one line");
            return -1;
        }
    if (strspn(n->title, " ") == len || len > 4000) {
        snprintf(msg, size, len > 4000 ? "the title is too long" : "the title is empty");
        return -1;
    }
    if (board_rank(b, prj, col, p->col[col].done, -1, rank)) {
        snprintf(msg, size, "%s: %s", p->key, why());
        return -1;
    }
    random_id(uid);
    sb_str(&s, "---\ntitle: ");
    task_quote(&s, n->title);
    sb_fmt(&s, "\nstatus: %s\n", p->col[col].id);
    if (n->prio != PRIO_NORMAL)
        sb_fmt(&s, "priority: %s\n", PRIO_NAME[n->prio]);
    if (n->ntag) {
        sb_str(&s, "tags: [");
        for (int i = 0; i < n->ntag; i++) {
            sb_str(&s, i ? ", " : "");
            sb_str(&s, n->tag[i]);
        }
        sb_str(&s, "]\n");
    }
    if (n->due != NO_DAY) {
        date_fmt(day, n->due);
        sb_fmt(&s, "due: %s\n", day);
    }
    if (n->estimate)
        sb_fmt(&s, "estimate: %s\n", n->estimate);
    date_fmt(day, b->today);
    sb_fmt(&s, "created: %s\n", day);
    if (p->col[col].done)
        sb_fmt(&s, "done: %s\n", day);
    sb_fmt(&s, "rank: %s\nuid: %s\n---\n", rank, uid);
    for (int i = 0; i < 1000; i++) {
        if (p->top >= 999999999) {
            errno = ERANGE;
            break;
        }
        snprintf(key, KEY_MAX, "%s-%d", p->key, ++p->top);
        snprintf(path, sizeof path, "projects/%s/%s.md", p->key, key);
        r = store_create(b->fd, path, s.p, s.len);
        if (!r)
            deed_file(b->deed, DID_NEW, path, "", 0, s.p, s.len);
        if (!r || errno != EEXIST)
            break;
    }
    if (r)
        snprintf(msg, size, "%s: %s", path, why());
    sb_free(&s);
    return r;
}

int act_move(board_t *b, const me_t *m, int item, int col, int place, tick_t *k, char *msg,
             size_t size)
{
    item_t    *it = &b->item[item];
    project_t *p = &b->prj[it->prj];
    change_t   c[4] = {0};
    int        n = 0, was = it->col, late;
    *k = (tick_t){0};
    if (it->t.err[0]) {
        snprintf(msg, size, "%s: %s", it->key, it->t.err);
        return -1;
    }
    int top = place ? place > 0 : p->col[col].done;
    c[n].key = "status";
    snprintf(c[n++].value, sizeof c->value, "%s", p->col[col].id);
    c[n].key = "rank";
    if (board_rank(b, it->prj, col, top, item, c[n++].value)) {
        snprintf(msg, size, "%s: %s", it->key, why());
        return -1;
    }
    int from_done = was >= 0 && p->col[was].done;
    if (p->col[col].done != from_done || (p->col[col].done && it->t.done == NO_DAY)) {
        c[n].key = "done";
        c[n].value[0] = '\0';
        if (p->col[col].done) {
            char day[16];
            date_fmt(day, b->today);
            snprintf(c[n].value, sizeof c->value, "%s", day);
        }
        n++;
    }
    if (!it->t.uid[0]) { /* the log names the task by it */
        c[n].key = "uid";
        random_id(it->t.uid);
        snprintf(c[n++].value, sizeof c->value, "%s", it->t.uid);
    }
    if (board_change(b, it, c, n)) {
        snprintf(msg, size, "%s: %s", it->key, why());
        return -1;
    }
    if (was == col)
        return 0;
    it->col = col;
    rec_t r = {.kind = R_MOVE, .at = when_local(b->now)};
    memcpy(r.task.key, it->key, sizeof r.task.key);
    memcpy(r.task.uid, it->t.uid, sizeof r.task.uid);
    /* A status that is not a column may be anything, and a log line is words. */
    snprintf(r.was, sizeof r.was, "%s",
             was >= 0 ? p->col[was].id
             : id_valid(it->t.status, strlen(it->t.status), 32) ? it->t.status : "unknown");
    snprintf(r.is, sizeof r.is, "%s", p->col[col].id);
    /* It stops when its card leaves, but starts for one only if that is asked for: chapter 6.1. */
    const entry_t *e = clock_open(b);
    int            mine = e && e->item == item, what = CLOCK_LEAVE;
    if (m->auto_clock && p->col[col].clock && !mine)
        what = item;
    else if (!p->col[col].clock && mine)
        what = CLOCK_STOP;
    if (clock_do(b, m, what, b->now, NULL, &r, k, &late)) {
        snprintf(msg, size, "%s moved, but the time log could not be written%s: %s", it->key,
                 what >= 0 ? " and the clock did not start"
                 : what == CLOCK_STOP ? " and the clock did not stop" : "", why());
        return -1;
    }
    return late ? not_now(msg, size) : 0;
}

/* A task needs a uid before the log can name it. */
static int need_uid(board_t *b, item_t *it, char *msg, size_t size)
{
    change_t c = {.key = "uid"};
    if (it->t.err[0]) {
        snprintf(msg, size, "%s: %s", it->key, it->t.err);
        return -1;
    }
    if (it->t.uid[0])
        return 0;
    random_id(it->t.uid);
    memcpy(c.value, it->t.uid, sizeof it->t.uid);
    if (board_change(b, it, &c, 1)) {
        snprintf(msg, size, "%s: %s", it->key, why());
        return -1;
    }
    return 0;
}

int act_start(board_t *b, const me_t *m, int item, const char *note, tick_t *k, char *msg, size_t size)
{
    int            late;
    const entry_t *e = clock_open(b);
    *k = (tick_t){0};
    if (e && e->item == item)
        return 0;
    if (need_uid(b, &b->item[item], msg, size))
        return -1;
    if (clock_do(b, m, item, b->now, note, NULL, k, &late)) {
        snprintf(msg, size, "the clock did not start: %s", why());
        return -1;
    }
    return late ? not_now(msg, size) : 0;
}

int act_stop(board_t *b, const me_t *m, int64_t at, tick_t *k, char *msg, size_t size)
{
    int late;
    if (clock_do(b, m, CLOCK_STOP, at, NULL, NULL, k, &late)) {
        snprintf(msg, size, "the clock did not stop: %s", why());
        return -1;
    }
    return late ? not_now(msg, size) : 0;
}

typedef struct { int64_t from, to; } piece_t;

static int piece_order(const void *x, const void *y)
{
    const piece_t *a = x, *b = y;
    return (a->from > b->from) - (a->from < b->from);
}

/* How much of a time this machine has recorded; what is there twice counts once. */
static int64_t recorded(const board_t *b, int64_t from, int64_t to, const char *but)
{
    piece_t *v = NULL;
    int      n = 0, cap = 0, own = me_own(b);
    int64_t  sum = 0;
    for (int i = 0; own >= 0 && i < b->who[own].l.nentry; i++) {
        const entry_t *e = &b->who[own].l.entry[i];
        int64_t        end = e->open ? b->now : e->to.t;
        if (e->dropped || end <= from || e->from.t >= to || (but && !strcmp(e->id, but)))
            continue;
        GROW(v, n, cap);
        v[n++] = (piece_t){e->from.t, end < to ? end : to};
    }
    if (n)
        qsort(v, (size_t)n, sizeof *v, piece_order);
    for (int i = 0; i < n; i++) {
        int64_t a = v[i].from > from ? v[i].from : from;
        if (v[i].to > a) {
            sum += v[i].to - a;
            from = v[i].to;
        }
    }
    free(v);
    return sum;
}

int act_log(board_t *b, const me_t *m, int item, when_t from, when_t to, const char *note,
            int64_t *over, char *msg, size_t size)
{
    char   log[300];
    sbuf_t s = {0};
    rec_t  r = {.kind = R_SET, .at = when_local(b->now), .from = from, .to = to};
    item_t *it = &b->item[item];
    *over = recorded(b, from.t, to.t, NULL);
    if (need_uid(b, it, msg, size))
        return -1;
    random_id(r.id);
    memcpy(r.task.key, it->key, sizeof r.task.key);
    memcpy(r.task.uid, it->t.uid, sizeof r.task.uid);
    r.note = note;
    r.nnote = strlen(note);
    rec_fmt(&s, &r);
    int bad = me_log(m, b, log, sizeof log) || store_append(b->fd, log, s.p, s.len);
    if (bad)
        snprintf(msg, size, "the time log could not be written: %s", why());
    else {
        entry_t none = {.dropped = 1}, x = {.task = r.task, .from = from, .to = to, .note = (char *)note};
        memcpy(none.id, r.id, sizeof none.id);
        memcpy(x.id, r.id, sizeof x.id);
        deed_entry(b->deed, b->dir, &none, &x);
    }
    sb_free(&s);
    return bad ? -1 : 0;
}

const entry_t *act_entry(const board_t *b, const char *id)
{
    int own = me_own(b);
    for (int i = 0; own >= 0 && i < b->who[own].l.nentry; i++)
        if (!strcmp(b->who[own].l.entry[i].id, id) && !b->who[own].l.entry[i].dropped)
            return &b->who[own].l.entry[i];
    return NULL;
}

typedef struct {
    const entry_t *was;
    entry_t        is;
} edit_t;

/* Writes all of the changes to the log at once, and the file now if the clock is in
 * them. was is NULL for a new entry. */
static int write_entries(board_t *b, const me_t *m, const edit_t *v, int n, char *msg, size_t size)
{
    char    log[300];
    sbuf_t  s = {0};
    int     clock = 0;
    for (int i = 0; i < n; i++) {
        const entry_t *e = &v[i].is;
        rec_t          r = {.kind = e->dropped ? R_DROP : e->open ? R_START : R_SET,
                            .at = when_local(b->now), .from = e->from, .to = e->to, .task = e->task,
                            .note = e->note, .nnote = strlen(e->note)};
        memcpy(r.id, e->id, sizeof r.id);
        rec_fmt(&s, &r);
        clock |= (e->open && !e->dropped) || (v[i].was && v[i].was->open);
    }
    int bad = me_log(m, b, log, sizeof log) || store_append(b->fd, log, s.p, s.len);
    if (bad)
        snprintf(msg, size, "the time log could not be written: %s", why());
    sb_free(&s);
    if (bad)
        return -1;
    for (int i = 0; i < n; i++) {
        entry_t none = {.dropped = 1};
        memcpy(none.id, v[i].is.id, sizeof none.id);
        deed_entry(b->deed, b->dir, v[i].was ? v[i].was : &none, &v[i].is);
    }
    if (!clock)
        return 0;
    board_t again; /* the log as it is now tells what the clock is */
    if (board_open(&again, b->dir, b->now, b->day_secs))
        return not_now(msg, size);
    bad = clock_sync(&again, 1);
    int e = errno;
    board_close(&again);
    errno = e;
    return bad ? not_now(msg, size) : 0;
}

static const entry_t *entry_or_tell(const board_t *b, const char *id, char *msg, size_t size)
{
    const entry_t *e = act_entry(b, id);
    if (!e)
        snprintf(msg, size, "that entry is not in the log of this machine");
    return e;
}

static int give_to(board_t *b, int item, entry_t *e, char *msg, size_t size)
{
    if (item < 0)
        return 0;
    if (need_uid(b, &b->item[item], msg, size))
        return -1;
    memcpy(e->task.key, b->item[item].key, sizeof e->task.key);
    memcpy(e->task.uid, b->item[item].t.uid, sizeof e->task.uid);
    return 0;
}

int act_entry_set(board_t *b, const me_t *m, const char *id, int item, when_t from, when_t to,
                  const char *note, int64_t *over, char *msg, size_t size)
{
    const entry_t *e = entry_or_tell(b, id, msg, size);
    edit_t         v[2];
    int            n = 0;
    *over = 0;
    if (!e)
        return -1;
    entry_t is = *e;
    is.from = from;
    is.to = to;
    is.open = !to.t;
    is.note = (char *)note;
    if (give_to(b, item, &is, msg, size))
        return -1;
    int64_t end = to.t ? to.t : b->now;
    if (end < from.t) {
        snprintf(msg, size, "it would end before it begins");
        return -1;
    }
    *over = recorded(b, from.t, end, id);
    if (is.open) { /* a running one cannot be changed, but it can begin again */
        if (!e->open) {
            snprintf(msg, size, "it has ended; Space starts the clock");
            return -1;
        }
        v[n] = (edit_t){e, *e};
        v[n++].is.dropped = 1;
        random_id(is.id);
        v[n++] = (edit_t){NULL, is};
    } else
        v[n++] = (edit_t){e, is};
    return write_entries(b, m, v, n, msg, size);
}

int act_entry_drop(board_t *b, const me_t *m, const char *id, char *msg, size_t size)
{
    const entry_t *e = entry_or_tell(b, id, msg, size);
    if (!e)
        return -1;
    edit_t v = {e, *e};
    v.is.dropped = 1;
    return write_entries(b, m, &v, 1, msg, size);
}

int act_entry_cut(board_t *b, const me_t *m, const char *id, int64_t from, int64_t to, int item,
                  char *msg, size_t size)
{
    const entry_t *e = entry_or_tell(b, id, msg, size);
    edit_t         v[3];
    int            n = 0;
    if (!e)
        return -1;
    int64_t end = e->open ? b->now : e->to.t;
    if (from < e->from.t)
        from = e->from.t;
    if (to > end)
        to = end;
    if (to <= from) {
        snprintf(msg, size, "the entry has been changed since");
        return -1;
    }
    v[n] = (edit_t){e, *e};
    v[n].is.open = 0;
    v[n].is.to = when_local(from);
    v[n++].is.dropped = from == e->from.t;
    if (item >= 0) {
        entry_t x = {.from = when_local(from), .to = when_local(to), .note = (char *)""};
        random_id(x.id);
        if (give_to(b, item, &x, msg, size))
            return -1;
        v[n++] = (edit_t){NULL, x};
    }
    if (e->open || to < end) {
        entry_t x = *e;
        x.from = when_local(to);
        random_id(x.id);
        v[n++] = (edit_t){NULL, x};
    }
    return write_entries(b, m, v, n, msg, size);
}

/* ------------------------------------------------------------- the screen's */

static int told(const board_t *b, int item, int bad, char *msg, size_t size)
{
    if (bad)
        snprintf(msg, size, "%s: %s", b->item[item].key, why());
    return bad;
}

int act_place(board_t *b, int item, int other, int after, char *msg, size_t size)
{
    change_t c = {.key = "rank"};
    return told(b, item, board_rank_beside(b, item, other, after, c.value) ||
                board_change(b, &b->item[item], &c, 1) ? -1 : 0, msg, size);
}

int act_field(board_t *b, int item, const char *key, const char *value, char *msg, size_t size)
{
    change_t c = {.key = key, .text = value};
    return told(b, item, board_change(b, &b->item[item], &c, 1), msg, size);
}

int act_tick(board_t *b, int item, int nth, int was, char *msg, size_t size)
{
    return told(b, item, board_tick(b, &b->item[item], nth, was), msg, size);
}

int act_tags(const char *s, sbuf_t *out, char *msg, size_t size)
{
    int n = 0;
    sb_str(out, "");
    while (*s) {
        size_t len = strcspn(s, " ,");
        if (*s == '#')
            s++, len--;
        for (size_t i = 0; i < len; i++)
            if ((unsigned char)s[i] < 0x20 || strchr("[]{}\"'#:&*!|>%@`\\", s[i])) {
                snprintf(msg, size, "%.*s cannot be a tag; use letters, numbers, - _ and /", (int)len, s);
                return -1;
            }
        if (len) {
            sb_str(out, n++ ? ", " : "[");
            sb_put(out, s, len);
        }
        s += len + (s[len] != '\0');
    }
    if (n)
        sb_str(out, "]");
    return 0;
}

int act_trash(board_t *b, const me_t *m, int item, tick_t *k, char *msg, size_t size)
{
    item_t        *it = &b->item[item];
    char           from[64], to[80];
    int            late = 0;
    const entry_t *e = clock_open(b);
    *k = (tick_t){0};
    board_path(b, it, from, sizeof from);
    snprintf(to, sizeof to, "projects/%s/trash", b->prj[it->prj].key);
    if (store_mkdir(b->fd, to))
        return told(b, item, -1, msg, size);
    size_t n = strlen(to);
    snprintf(to + n, sizeof to - n, "/%s.md", it->key);
    if (store_move(b->fd, from, to))
        return told(b, item, -1, msg, size);
    deed_file(b->deed, DID_TRASH, from, "", 0, "", 0);
    if (e && e->item == item && clock_do(b, m, CLOCK_STOP, b->now, NULL, NULL, k, &late)) {
        snprintf(msg, size, "%s is in the trash, but the clock did not stop: %s", it->key, why());
        return -1;
    }
    return late ? not_now(msg, size) : 0;
}

int act_renumber(board_t *b, int prj, const char *name, char key[KEY_MAX], char *msg, size_t size)
{
    project_t *p = &b->prj[prj];
    char       from[400], to[64], uid[9];
    sbuf_t     s = {0};
    ident_t    id;
    task_t     t;
    int        bad, same = 0;
    snprintf(from, sizeof from, "projects/%s/%.300s", p->key, name);
    if (store_read(b->fd, from, TASK_MAX_FILE, &s, &id)) {
        snprintf(msg, size, "%s: %s", from, why());
        return -1;
    }
    task_parse(&t, s.p, s.len);
    if (t.err[0]) {
        snprintf(msg, size, "%s: %s", from, t.err);
        task_free(&t);
        sb_free(&s);
        return -1;
    }
    for (int i = 0; i < b->nitem; i++) {
        char path[64];
        board_path(b, &b->item[i], path, sizeof path);
        same |= t.uid[0] && !strcmp(b->item[i].t.uid, t.uid) && strcmp(path, from);
    }
    task_free(&t);
    bad = 0;
    if (same) { /* a copy: the time stays with the one that it was copied from */
        sbuf_t next = {0};
        random_id(uid);
        task_set(&next, s.p, s.len, "uid", uid);
        bad = store_replace(b->fd, from, &id, s.p, s.len, next.p, next.len);
        int e = errno;
        sb_free(&next);
        errno = e;
    }
    if (!bad)
        for (bad = -1, errno = EEXIST; bad && errno == EEXIST && p->top < 999999999;) {
            snprintf(key, KEY_MAX, "%s-%d", p->key, ++p->top);
            snprintf(to, sizeof to, "projects/%s/%s.md", p->key, key);
            bad = store_move(b->fd, from, to);
        }
    if (bad)
        snprintf(msg, size, "%s: %s", from, why());
    sb_free(&s);
    return bad ? -1 : 0;
}
