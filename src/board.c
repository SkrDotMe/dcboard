/* board.c - reading a board and finding things in it */
#include "board.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "utf8.h"
#include "when.h"

#define MAX_LOG (256u << 20)

static void problem(board_t *b, int error, const char *where, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

static void problem(board_t *b, int error, const char *where, const char *fmt, ...)
{
    va_list ap;
    GROW(b->bad, b->nbad, b->cbad);
    problem_t *p = &b->bad[b->nbad++];
    p->error = error;
    snprintf(p->where, sizeof p->where, "%s", where);
    va_start(ap, fmt);
    vsnprintf(p->what, sizeof p->what, fmt, ap);
    va_end(ap);
}

static const char *read_error(void)
{
    return errno == ELOOP ? "a symbolic link is not followed"
         : errno == EFBIG ? "the file is too large"
         : errno == EINVAL || errno == EISDIR ? "this is not an ordinary file" : strerror(errno);
}

/* ---------------------------------------------------------------- projects */

static int col_find(const project_t *p, const char *id)
{
    for (int i = 0; i < p->ncol; i++)
        if (!strcmp(p->col[i].id, id))
            return i;
    return -1;
}

static int add_cols(project_t *p, char *list)
{
    char *save, *w;
    int   ok = 1;
    p->ncol = 0;
    for (w = strtok_r(list, " \t", &save); w; w = strtok_r(NULL, " \t", &save)) {
        if (!id_valid(w, strlen(w), 32) || p->ncol == MAX_COLS || col_find(p, w) >= 0) {
            ok = 0;
            continue;
        }
        col_t *c = &p->col[p->ncol++];
        *c = (col_t){0};
        snprintf(c->id, sizeof c->id, "%s", w);
        snprintf(c->title, sizeof c->title, "%s", !strcmp(w, "doing") ? "in progress" : w);
        if (c->title[0] >= 'a' && c->title[0] <= 'z')
            c->title[0] -= 32;
    }
    return ok && p->ncol;
}

static void read_project(board_t *b, project_t *p)
{
    char   path[64], key[64], val[1024], list[] = "backlog doing review done";
    sbuf_t s = {0};
    size_t pos, a, e;
    int    clock_set = 0, done_set = 0;
    snprintf(path, sizeof path, "projects/%s/project", p->key);
    snprintf(p->name, sizeof p->name, "%s", p->key);
    p->color = (int)(hash_str(p->key) % 8) + 1;
    add_cols(p, list);
    if (store_read(b->fd, path, TASK_MAX_FILE, &s, NULL) && errno != ENOENT)
        problem(b, 1, path, "%s", read_error());
    for (pos = 0; next_line(s.p, s.len, &pos, &a, &e);)
        if (setting(s.p, a, e, key, sizeof key, val, sizeof val) && !strcmp(key, "columns") &&
            !add_cols(p, val)) {
            problem(b, 1, path, "columns: 1-12 different ids of a-z, 0-9 and -");
            if (!p->ncol) {
                char again[] = "backlog doing review done";
                add_cols(p, again);
            }
        }
    int line = 0;
    for (pos = 0; next_line(s.p, s.len, &pos, &a, &e);) {
        char where[80];
        line++;
        snprintf(where, sizeof where, "%s:%d", path, line);
        if (a == e || s.p[a] == '#')
            continue;
        if (!setting(s.p, a, e, key, sizeof key, val, sizeof val)) {
            problem(b, 1, where, "this is not \"key = value\"");
            continue;
        }
        char *dot = strchr(key, '.');
        int   c = dot ? col_find(p, dot + 1) : -1;
        if (dot && c < 0 && (!strncmp(key, "title.", 6) || !strncmp(key, "limit.", 6)))
            problem(b, 0, where, "there is no column %s", dot + 1);
        else if (dot && !strncmp(key, "title.", 6) && *val)
            snprintf(p->col[c].title, sizeof p->col[c].title, "%.*s", 63, val);
        else if (dot && !strncmp(key, "limit.", 6)) {
            p->col[c].limit = atoi(val);
            if (p->col[c].limit < 1) {
                p->col[c].limit = 0;
                problem(b, 1, where, "the limit is not a number over 0");
            }
        } else if (!strcmp(key, "name") && *val)
            snprintf(p->name, sizeof p->name, "%.*s", 95, val);
        else if (!strcmp(key, "color")) {
            if (atoi(val) >= 1 && atoi(val) <= 8)
                p->color = atoi(val);
            else
                problem(b, 1, where, "the color is a number from 1 to 8");
        } else if (!strcmp(key, "clock") || !strcmp(key, "done")) {
            int   clock = key[0] == 'c';
            char *save, *w;
            *(clock ? &clock_set : &done_set) = 1;
            for (int i = 0; i < p->ncol; i++)
                *(clock ? &p->col[i].clock : &p->col[i].done) = 0;
            for (w = strtok_r(val, " \t", &save); w; w = strtok_r(NULL, " \t", &save)) {
                c = col_find(p, w);
                if (c >= 0)
                    *(clock ? &p->col[c].clock : &p->col[c].done) = 1;
                else if (strcmp(w, "none"))
                    problem(b, 1, where, "there is no column %s", w);
            }
        }
    }
    if (!clock_set && col_find(p, "doing") >= 0)
        p->col[col_find(p, "doing")].clock = 1;
    if (!done_set)
        p->col[p->ncol - 1].done = 1;
    sb_free(&s);
}

/* ------------------------------------------------------------------- tasks */

/* The number of a file KEY-n.md of this project, or 0. */
static int file_number(const project_t *p, const char *name)
{
    char   project[11];
    int    num;
    size_t n = strlen(name);
    if (n < 4 || strcmp(name + n - 3, ".md") || !key_split(name, n - 3, project, &num) ||
        strcmp(project, p->key))
        return 0;
    return num;
}

static DIR *open_dir(int fd, const char *path)
{
    int d = openat(fd, path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    DIR *r = d < 0 ? NULL : fdopendir(d);
    if (d >= 0 && !r)
        close(d);
    return r;
}

static void read_tasks(board_t *b, int k)
{
    project_t     *p = &b->prj[k];
    char           path[400];
    struct dirent *e;
    sbuf_t         s = {0};
    snprintf(path, sizeof path, "projects/%s/trash", p->key);
    DIR *d = open_dir(b->fd, path);
    while (d && (e = readdir(d)))
        if (file_number(p, e->d_name) > p->top)
            p->top = file_number(p, e->d_name);
    if (d)
        closedir(d);
    snprintf(path, sizeof path, "projects/%s", p->key);
    d = open_dir(b->fd, path);
    while (d && (e = readdir(d))) {
        int    num = file_number(p, e->d_name);
        size_t n = strlen(e->d_name);
        snprintf(path, sizeof path, "projects/%s/%s", p->key, e->d_name);
        if (!num) {
            if (e->d_name[0] != '.' && n > 3 && !strcmp(e->d_name + n - 3, ".md"))
                problem(b, 0, path, "the name is not %s-NUMBER.md, so this is not a task", p->key);
            continue;
        }
        if (num > p->top)
            p->top = num;
        GROW(b->item, b->nitem, b->citem);
        item_t *it = &b->item[b->nitem++];
        *it = (item_t){.prj = k, .num = num, .col = -1};
        snprintf(it->key, sizeof it->key, "%s-%d", p->key, num);
        if (store_read(b->fd, path, TASK_MAX_FILE, &s, NULL)) {
            task_parse(&it->t, "", 0);
            snprintf(it->t.err, sizeof it->t.err, "%.90s", read_error());
        } else
            task_parse(&it->t, s.p, s.len);
        if (it->t.err[0]) {
            problem(b, 1, path, "%s", it->t.err);
            continue;
        }
        if (it->t.warn[0])
            problem(b, 1, path, "%s", it->t.warn);
        it->col = it->t.status[0] ? col_find(p, it->t.status) : 0;
        if (it->col < 0)
            problem(b, 1, path, "there is no column %.40s", it->t.status);
        len_parse(it->t.estimate, strlen(it->t.estimate), b->day_secs, &it->estimate);
    }
    if (d)
        closedir(d);
    sb_free(&s);
}

/* -------------------------------------------------------------------- time */

static void read_logs(board_t *b)
{
    struct dirent *e;
    DIR           *d = open_dir(b->fd, "time");
    sbuf_t         s = {0};
    while (d && (e = readdir(d))) {
        char   path[300], where[320];
        size_t n = strlen(e->d_name);
        if (e->d_name[0] == '.' || n < 5 || strcmp(e->d_name + n - 4, ".log"))
            continue;
        snprintf(path, sizeof path, "time/%s", e->d_name);
        if (store_read(b->fd, path, MAX_LOG, &s, NULL)) {
            problem(b, 1, path, "%s", read_error());
            continue;
        }
        GROW(b->who, b->nwho, b->cwho);
        person_t *w = &b->who[b->nwho++];
        snprintf(w->name, sizeof w->name, "%.*s", (int)(n - 4), e->d_name);
        tlog_parse(&w->l, s.p, s.len);
        if (w->l.version != TLOG_VERSION)
            problem(b, 1, path, w->l.version > TLOG_VERSION
                    ? "this log is from a newer dcboard" : "the first line is not that of a time log");
        for (int i = 0; i < w->l.nbad; i++) {
            snprintf(where, sizeof where, "%s:%d", path, w->l.bad[i].line);
            problem(b, 0, where, "passed over: %s", w->l.bad[i].why);
        }
    }
    if (d)
        closedir(d);
    sb_free(&s);
}

static void note_number(board_t *b, const map_t *prj, const char *key)
{
    char project[11];
    int  num, k;
    if (key_split(key, strlen(key), project, &num) && (k = map_get(prj, project, -1)) >= 0 &&
        num > b->prj[k].top)
        b->prj[k].top = num;
}

/* The task of a reference: by uid, and by key if the uid tells nothing or is in
 * two files. */
static int resolve(const board_t *b, const map_t *uids, const map_t *keys, const tref_t *r)
{
    int i = r->uid[0] ? map_get(uids, r->uid, -1) : -1;
    if (i >= 0)
        return i;
    int k = map_get(keys, r->key, -1);
    /* A key with another uid is another task that has got the number. */
    return k >= 0 && i == -1 && r->uid[0] && b->item[k].t.uid[0] &&
           strcmp(b->item[k].t.uid, r->uid) ? -1 : k;
}

static void sum_time(board_t *b)
{
    map_t uids = {0}, keys = {0}, prj = {0};
    for (int i = 0; i < b->nprj; i++)
        map_set(&prj, b->prj[i].key, i);
    for (int i = 0; i < b->nitem; i++) {
        const char *u = b->item[i].t.uid;
        map_set(&keys, b->item[i].key, i);
        if (*u)
            map_set(&uids, u, map_get(&uids, u, -1) == -1 ? i : -2);
    }
    for (int w = 0; w < b->nwho; w++) {
        tlog_t *l = &b->who[w].l;
        for (int i = 0; i < l->nmove; i++)
            note_number(b, &prj, l->move[i].task.key);
        for (int i = 0; i < l->nentry; i++) {
            entry_t *e = &l->entry[i];
            note_number(b, &prj, e->task.key);
            int k = e->item = e->dropped ? -1 : resolve(b, &uids, &keys, &e->task);
            if (k >= 0)
                b->item[k].running |= e->open;
            if (k >= 0)
                b->item[k].secs += e->open ? (b->now > e->from.t ? b->now - e->from.t : 0)
                                           : e->to.t - e->from.t;
        }
    }
    map_free(&uids);
    map_free(&keys);
    map_free(&prj);
}

/* ------------------------------------------------------------------- board */

static int by_place(const void *x, const void *y)
{
    const item_t *a = x, *b = y;
    if (a->prj != b->prj)
        return a->prj - b->prj;
    int ca = a->col < 0 ? MAX_COLS : a->col, cb = b->col < 0 ? MAX_COLS : b->col;
    if (ca != cb)
        return ca - cb;
    if (!a->t.rank[0] != !b->t.rank[0])
        return !a->t.rank[0] - !b->t.rank[0];
    int r = strcmp(a->t.rank, b->t.rank);
    return r ? r : (a->num > b->num) - (a->num < b->num);
}

static int by_key(const void *x, const void *y)
{
    return strcmp(((const project_t *)x)->key, ((const project_t *)y)->key);
}

static int by_name(const void *x, const void *y)
{
    return strcmp(((const person_t *)x)->name, ((const person_t *)y)->name);
}

int board_open(board_t *b, const char *dir, int64_t now, int day_secs)
{
    struct dirent *e;
    *b = (board_t){.fd = -1, .now = now, .today = when_day(when_local(now)), .day_secs = day_secs};
    if (snprintf(b->dir, sizeof b->dir, "%s", dir) >= (int)sizeof b->dir) {
        errno = ENAMETOOLONG;
        return -1;
    }
    b->fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (b->fd < 0)
        return -1;
    DIR *d = open_dir(b->fd, "projects");
    while (d && (e = readdir(d))) {
        char path[300];
        if (e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof path, "projects/%s", e->d_name);
        int fd = openat(b->fd, path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0)
            continue;
        close(fd);
        if (!project_valid(e->d_name, strlen(e->d_name))) {
            problem(b, 0, path, "a project is 2-10 of A-Z and 0-9, beginning with a letter");
            continue;
        }
        GROW(b->prj, b->nprj, b->cprj);
        b->prj[b->nprj] = (project_t){0};
        memcpy(b->prj[b->nprj++].key, e->d_name, strlen(e->d_name) + 1);
    }
    if (d)
        closedir(d);
    if (b->nprj)
        qsort(b->prj, (size_t)b->nprj, sizeof *b->prj, by_key);
    for (int i = 0; i < b->nprj; i++) {
        read_project(b, &b->prj[i]);
        read_tasks(b, i);
    }
    if (b->nitem)
        qsort(b->item, (size_t)b->nitem, sizeof *b->item, by_place);
    read_logs(b);
    if (b->nwho)
        qsort(b->who, (size_t)b->nwho, sizeof *b->who, by_name);
    sum_time(b);
    return 0;
}

void board_close(board_t *b)
{
    for (int i = 0; i < b->nitem; i++)
        task_free(&b->item[i].t);
    for (int i = 0; i < b->nwho; i++)
        tlog_free(&b->who[i].l);
    free(b->item);
    free(b->who);
    free(b->prj);
    free(b->bad);
    if (b->fd >= 0)
        close(b->fd);
    *b = (board_t){.fd = -1};
}

int board_project(const board_t *b, const char *key)
{
    for (int i = 0; i < b->nprj; i++)
        if (!strcasecmp(b->prj[i].key, key))
            return i;
    return -1;
}

int board_item(const board_t *b, const char *key)
{
    for (int i = 0; i < b->nitem; i++)
        if (!strcasecmp(b->item[i].key, key))
            return i;
    return -1;
}

int board_col(const project_t *p, const char *name)
{
    int    found = -1;
    size_t n = strlen(name);
    for (int i = 0; i < p->ncol; i++)
        if (!strcasecmp(p->col[i].id, name) || !strcasecmp(p->col[i].title, name))
            return i;
    for (int i = 0; n && i < p->ncol; i++)
        if (!strncasecmp(p->col[i].id, name, n) || !strncasecmp(p->col[i].title, name, n)) {
            if (found >= 0)
                return -1;
            found = i;
        }
    return found;
}

int board_count(const board_t *b, int prj, int col)
{
    int n = 0;
    for (int i = 0; i < b->nitem; i++)
        n += b->item[i].prj == prj && b->item[i].col == col;
    return n;
}

void board_path(const board_t *b, const item_t *it, char *out, size_t size)
{
    snprintf(out, size, "projects/%s/%s.md", b->prj[it->prj].key, it->key);
}

/* ------------------------------------------------------------------- check */

typedef struct {
    const entry_t *e;
    int            who;
    int64_t        to;
} span_t;

static int by_start(const void *x, const void *y)
{
    const span_t *a = x, *b = y;
    return (a->e->from.t > b->e->from.t) - (a->e->from.t < b->e->from.t);
}

/* The logs of one person differ only after the name: sam-laptop, sam-desktop. */
static int same_person(const char *a, const char *b)
{
    size_t n = strcspn(a, "-");
    return n == strcspn(b, "-") && !memcmp(a, b, n);
}

static void check_overlap(board_t *b, int first)
{
    span_t *s = NULL;
    int     n = 0, cap = 0;
    for (int w = first; w < b->nwho; w++) {
        if (!same_person(b->who[first].name, b->who[w].name))
            continue;
        for (int i = 0; i < b->who[w].l.nentry; i++) {
            const entry_t *e = &b->who[w].l.entry[i];
            if (e->dropped)
                continue;
            GROW(s, n, cap);
            s[n++] = (span_t){e, w, e->open ? b->now : e->to.t};
        }
    }
    if (n)
        qsort(s, (size_t)n, sizeof *s, by_start);
    for (int i = 1, last = 0; i < n; i++) {
        int64_t over = (s[i].to < s[last].to ? s[i].to : s[last].to) - s[i].e->from.t;
        if (over >= 60) {
            char where[320], len[24], t[32];
            snprintf(where, sizeof where, "time/%.250s.log:%d", b->who[s[i].who].name, s[i].e->line);
            len_fmt(len, sizeof len, over);
            when_fmt(t, s[i].e->from);
            problem(b, 0, where, "%s and %s overlap by %s on %.10s", s[last].e->task.key,
                    s[i].e->task.key, len, t);
        }
        if (s[i].to > s[last].to)
            last = i;
    }
    free(s);
}

static void check_left(board_t *b, const char *path)
{
    struct dirent *e;
    DIR           *d = open_dir(b->fd, path);
    while (d && (e = readdir(d))) {
        size_t n = strlen(e->d_name);
        char   where[400];
        if (e->d_name[0] != '.' || n < 5 || strcmp(e->d_name + n - 4, ".tmp"))
            continue;
        snprintf(where, sizeof where, "%s/%s", path, e->d_name);
        problem(b, 0, where, "left by a program that was stopped; it can be deleted");
    }
    if (d)
        closedir(d);
}

void board_check(board_t *b)
{
    map_t uids = {0};
    char  path[320];
    for (int i = 0; i < b->nitem; i++) {
        item_t *it = &b->item[i];
        if (!it->t.uid[0])
            continue;
        int k = map_get(&uids, it->t.uid, -1);
        board_path(b, it, path, sizeof path);
        if (k >= 0)
            problem(b, 1, path, "the uid is the same as in %s", b->item[k].key);
        else
            map_set(&uids, it->t.uid, i);
    }
    map_free(&uids);
    for (int w = 0; w < b->nwho; w++) {
        int seen = 0;
        for (int v = 0; v < w; v++)
            seen |= same_person(b->who[v].name, b->who[w].name);
        if (!seen)
            check_overlap(b, w);
    }
    for (int i = 0; i < b->nprj; i++) {
        snprintf(path, sizeof path, "projects/%s", b->prj[i].key);
        check_left(b, path);
    }
    check_left(b, "time");
    check_left(b, ".");
}

/* ------------------------------------------------------------------ search */

static int has(const char *s, size_t n, const char *q)
{
    size_t a, b;
    return utf8_find(s, n, 0, q, strlen(q), &a, &b);
}

int board_match(const board_t *b, const item_t *it, char *const *word, int n, const char *text,
                size_t ntext)
{
    for (int i = 0; i < n; i++) {
        const char *w = word[i];
        int         not = w[0] == '-' && w[1], yes = 0;
        w += not;
        if (w[0] == '#' && w[1]) {
            for (int k = 0; k < it->t.ntags; k++)
                yes |= !strcasecmp(it->t.tags[k], w + 1);
        } else if (w[0] == '@' && w[1]) {
            int c = board_col(&b->prj[it->prj], w + 1);
            yes = c >= 0 ? it->col == c : !strcasecmp(it->t.status, w + 1);
        } else if (w[0] == '!' && w[1]) {
            int p = prio_find(w + 1);
            if (p < 0)
                return -1;
            yes = it->t.prio >= p;
        } else if (!strncmp(w, "due:", 4)) {
            int due = it->t.due;
            if (!strcmp(w + 4, "none"))
                yes = due == NO_DAY;
            else if (!strcmp(w + 4, "late"))
                yes = due != NO_DAY && due < b->today;
            else if (!strcmp(w + 4, "today"))
                yes = due != NO_DAY && due <= b->today;
            else if (!strcmp(w + 4, "week"))
                yes = due != NO_DAY && due < b->today + 7;
            else
                return -1;
        } else {
            yes = has(it->key, strlen(it->key), w) || has(it->t.title, strlen(it->t.title), w) ||
                  (text && has(text, ntext, w));
            for (int k = 0; k < it->t.ntags; k++)
                yes = yes || has(it->t.tags[k], strlen(it->t.tags[k]), w);
        }
        if (yes == not)
            return 0;
    }
    return 1;
}

/* ----------------------------------------------------------------- changes */

/* The new bytes of a file from the old ones; -1 and errno if it cannot be done. */
typedef int (*edit_fn)(const sbuf_t *old, sbuf_t *out, const void *arg);

static int edit_file(board_t *b, const item_t *it, edit_fn edit, const void *arg)
{
    char    path[64];
    sbuf_t  s = {0};
    ident_t id;
    int     r = -1;
    board_path(b, it, path, sizeof path);
    /* If somebody writes the file at the same time, the change is made to what
     * they wrote. */
    for (int again = 0; again < 5; again++) {
        if ((r = store_read(b->fd, path, TASK_MAX_FILE, &s, &id)))
            break;
        task_t t;
        task_parse(&t, s.p, s.len);
        int broken = t.err[0] != 0;
        task_free(&t);
        if (broken) {
            errno = EBADMSG;
            r = -1;
            break;
        }
        sbuf_t cur = {0};
        r = edit(&s, &cur, arg);
        if (!r && (cur.len != s.len || memcmp(cur.p, s.p, s.len))) {
            r = store_replace(b->fd, path, &id, s.p, s.len, cur.p, cur.len);
            if (!r)
                deed_file(b->deed, DID_FILE, path, s.p, s.len, cur.p, cur.len);
        }
        int e = errno;
        sb_free(&cur);
        errno = e;
        if (!r || e != EAGAIN)
            break;
    }
    int e = errno;
    sb_free(&s);
    errno = e;
    return r;
}

typedef struct {
    const change_t *c;
    int             n;
} changes_t;

static int edit_fields(const sbuf_t *old, sbuf_t *out, const void *arg)
{
    const changes_t *a = arg;
    sb_put(out, old->p, old->len);
    for (int i = 0; i < a->n; i++) {
        sbuf_t next = {0};
        task_set(&next, out->p, out->len, a->c[i].key, a->c[i].text ? a->c[i].text : a->c[i].value);
        sb_free(out);
        *out = next;
    }
    return 0;
}

int board_change(board_t *b, const item_t *it, const change_t *c, int n)
{
    changes_t a = {c, n};
    return edit_file(b, it, edit_fields, &a);
}

static int edit_tick(const sbuf_t *old, sbuf_t *out, const void *arg)
{
    const int *a = arg; /* which one, and what it was */
    size_t     at;
    if (!task_check_at(old->p, old->len, a[0], &at) || (old->p[at] != ' ') != a[1]) {
        errno = ESTALE;
        return -1;
    }
    sb_put(out, old->p, old->len);
    out->p[at] = a[1] ? ' ' : 'x';
    return 0;
}

int board_tick(board_t *b, const item_t *it, int nth, int was)
{
    int a[2] = {nth, was};
    return edit_file(b, it, edit_tick, a);
}

int board_rank_beside(board_t *b, int item, int other, int after, char out[RANK_MAX + 1])
{
    int prj = b->item[item].prj, col = b->item[item].col, n = 0, at = 0, prev = -1, next = -1;
    for (int i = 0; i < b->nitem; i++) {
        if (b->item[i].prj != prj || b->item[i].col != col || i == item)
            continue;
        if (i == other)
            at = n + after;
        n++;
    }
    for (int i = 0, k = 0; i < b->nitem; i++) {
        if (b->item[i].prj != prj || b->item[i].col != col || i == item)
            continue;
        if (k == at - 1)
            prev = i;
        if (k == at)
            next = i;
        k++;
    }
    /* Those with no rank come last, so before one of them is as the end. */
    const char *a = prev >= 0 ? b->item[prev].t.rank : NULL;
    const char *z = next >= 0 && b->item[next].t.rank[0] ? b->item[next].t.rank : NULL;
    if ((!a || *a) && !rank_between(a, z, out))
        return 0;
    for (int i = 0, k = 0; i < b->nitem; i++) {
        item_t *it = &b->item[i];
        if (it->prj != prj || it->col != col || i == item)
            continue;
        change_t c = {.key = "rank"};
        rank_even(k + (k >= at), n + 1, c.value);
        k++;
        if (!it->t.err[0] && board_change(b, it, &c, 1))
            return -1;
        memcpy(it->t.rank, c.value, sizeof it->t.rank);
    }
    rank_even(at, n + 1, out);
    return 0;
}

int board_rank(board_t *b, int prj, int col, int top, int skip, char out[RANK_MAX + 1])
{
    int first = -1, last = -1, n = 0, bare = 0;
    for (int i = 0; i < b->nitem; i++) {
        if (b->item[i].prj != prj || b->item[i].col != col || i == skip)
            continue;
        if (first < 0)
            first = i;
        last = i;
        n++;
        bare |= !b->item[i].t.rank[0];
    }
    if (!n)
        return rank_between(NULL, NULL, out);
    if (!(bare && !top) && b->item[first].t.rank[0] &&
        !rank_between(top ? NULL : b->item[last].t.rank, top ? b->item[first].t.rank : NULL, out))
        return 0;
    /* The end has no rank, or there is no room: the column is ranked again. */
    for (int i = 0, k = top; i < b->nitem; i++) {
        item_t *it = &b->item[i];
        if (it->prj != prj || it->col != col || i == skip)
            continue;
        change_t c = {.key = "rank"};
        rank_even(k++, n + 1, c.value);
        if (board_change(b, it, &c, 1))
            return -1;
        memcpy(it->t.rank, c.value, sizeof it->t.rank);
    }
    rank_even(top ? 0 : n, n + 1, out);
    return 0;
}
