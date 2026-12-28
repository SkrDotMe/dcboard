/* undo.c - writing down what an action did, and taking it back
 *
 * Files get their old bytes again. The log is only added to: an entry gets its old
 * state with set or drop. There is no record that opens an ended entry again, so it
 * is dropped and another one is started from the same moment. */
#pragma GCC optimize("Os") /* it runs once for a command */

#include "undo.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "clock.h"

static step_t *add(deed_t *d, int kind)
{
    GROW(d->step, d->n, d->cap);
    step_t *s = &d->step[d->n++];
    *s = (step_t){.kind = kind};
    return s;
}

void deed_file(deed_t *d, int kind, const char *path, const char *old, size_t nold, const char *p,
               size_t n)
{
    if (!d)
        return;
    step_t *s = add(d, kind);
    s->path = xstrndup(path, strlen(path));
    sb_put(&s->old, old, nold);
    sb_put(&s->new, p, n);
}

static entry_t copy(const entry_t *e)
{
    entry_t x = *e;
    x.note = xstrndup(e->note ? e->note : "", e->note ? strlen(e->note) : 0);
    return x;
}

void deed_entry(deed_t *d, const char *dir, const entry_t *was, const entry_t *is)
{
    if (!d)
        return;
    step_t *s = add(d, DID_ENTRY);
    s->dir = xstrndup(dir, strlen(dir));
    s->was = copy(was);
    s->is = copy(is);
}

void deed_move(deed_t *d, const tref_t *task, const char *from, const char *to)
{
    if (!d)
        return;
    step_t *s = add(d, DID_MOVE);
    s->task = *task;
    snprintf(s->from, sizeof s->from, "%s", from);
    snprintf(s->to, sizeof s->to, "%s", to);
}

void deed_free(deed_t *d)
{
    for (int i = 0; i < d->n; i++) {
        free(d->step[i].dir);
        free(d->step[i].path);
        sb_free(&d->step[i].old);
        sb_free(&d->step[i].new);
        free(d->step[i].was.note);
        free(d->step[i].is.note);
    }
    free(d->step);
    *d = (deed_t){0};
}

void undo_push(undo_t *u, deed_t *d)
{
    while (u->n > u->at)
        deed_free(&u->v[--u->n]);
    if (u->n == UNDO_MAX) {
        deed_free(&u->v[0]);
        memmove(u->v, u->v + 1, (UNDO_MAX - 1) * sizeof *u->v);
        u->n--;
    }
    u->v[u->n++] = *d;
    u->at = u->n;
    *d = (deed_t){0};
}

void undo_free(undo_t *u)
{
    while (u->n)
        deed_free(&u->v[--u->n]);
    u->at = 0;
}

/* projects/AB/AB-1.md to projects/AB/trash/AB-1.md */
static void trash_path(const char *path, char *out, size_t size)
{
    const char *slash = strrchr(path, '/');
    snprintf(out, size, "%.*s/trash%s", (int)(slash - path), path, slash);
}

static int file_is(const board_t *b, const char *path, const sbuf_t *want)
{
    sbuf_t s = {0};
    int    yes = !store_read(b->fd, path, TASK_MAX_FILE, &s, NULL) && s.len == want->len &&
              !memcmp(s.p, want->p, s.len);
    sb_free(&s);
    return yes;
}

static int there(const board_t *b, const char *path)
{
    return !faccessat(b->fd, path, F_OK, AT_SYMLINK_NOFOLLOW);
}

static int same_entry(const entry_t *a, const entry_t *b)
{
    return a->dropped == b->dropped &&
           (a->dropped || (a->open == b->open && a->from.t == b->from.t &&
                           (a->open || a->to.t == b->to.t) && !strcmp(a->task.key, b->task.key)));
}

static const entry_t *find_entry(const board_t *b, const char *id)
{
    static const entry_t none = {.dropped = 1};
    int                  own = me_own(b);
    for (int i = 0; own >= 0 && i < b->who[own].l.nentry; i++)
        if (!strcmp(b->who[own].l.entry[i].id, id))
            return &b->who[own].l.entry[i];
    return &none;
}

/* The steps in the order that they are done again, or taken back. */
static step_t *nth(deed_t *d, int back, int i) { return &d->step[back ? d->n - 1 - i : i]; }

/* The boards that the entries of an action are on: the open one, and perhaps one
 * whose clock was stopped. */
typedef struct {
    board_t *b[2];
    board_t  other;
    int      lock, n;
} boards_t;

static board_t *board_of(const boards_t *x, const char *dir)
{
    for (int i = 0; i < x->n; i++)
        if (!strcmp(x->b[i]->dir, dir))
            return x->b[i];
    return NULL;
}

/* What has changed since, or NULL. */
static const char *changed(const boards_t *x, deed_t *d, int back, char *name, size_t size)
{
    now_t w;
    int   ours = 0, opens = 0;
    for (int i = 0; i < d->n; i++) {
        const step_t *s = nth(d, back, i);
        char          trash[80];
        if (s->kind == DID_ENTRY) {
            const board_t *b = board_of(x, s->dir);
            const entry_t *now = b ? find_entry(b, s->is.id) : NULL;
            snprintf(name, size, "the time of %s", s->is.dropped ? s->was.task.key : s->is.task.key);
            if (!b || (!same_entry(now, &s->is) && !same_entry(now, &s->was)))
                return name;
            opens |= (back ? &s->was : &s->is)->open && !(back ? &s->was : &s->is)->dropped;
            continue;
        }
        if (s->kind == DID_MOVE)
            continue;
        int seen = 0; /* a file that an earlier step brings to what this one needs */
        for (int k = 0; k < i; k++)
            seen |= nth(d, back, k)->path && !strcmp(nth(d, back, k)->path, s->path);
        if (seen)
            continue;
        snprintf(name, size, "%s", strrchr(s->path, '/') + 1);
        name[strcspn(name, ".")] = '\0';
        trash_path(s->path, trash, sizeof trash);
        int ok = s->kind == DID_FILE ? file_is(x->b[0], s->path, &s->new) || file_is(x->b[0], s->path, &s->old)
                 : there(x->b[0], s->path) != there(x->b[0], trash);
        /* A new task goes away only as it was made, or its later text would too. */
        if (ok && s->kind == DID_NEW && back && there(x->b[0], s->path))
            ok = file_is(x->b[0], s->path, &s->new);
        if (!ok)
            return name;
    }
    if (opens && now_read(&w)) { /* a clock would begin beside the one that runs */
        for (int i = 0; i < d->n; i++)
            ours |= d->step[i].kind == DID_ENTRY && !strcmp(d->step[i].is.id, w.entry);
        board_t       *b = board_of(x, w.board);
        const entry_t *e = b ? find_entry(b, w.entry) : NULL;
        if (!ours && !(e && (e->dropped || !e->open))) {
            snprintf(name, size, "the clock");
            return name;
        }
    }
    return NULL;
}

static int change_file(board_t *b, const step_t *s, int back)
{
    char trash[80], dir[64];
    if (s->kind == DID_FILE) {
        const sbuf_t *now = back ? &s->new : &s->old, *want = back ? &s->old : &s->new;
        sbuf_t        cur = {0};
        ident_t       id;
        int           bad = store_read(b->fd, s->path, TASK_MAX_FILE, &cur, &id);
        if (!bad && (cur.len != want->len || memcmp(cur.p, want->p, cur.len)))
            bad = store_replace(b->fd, s->path, &id, now->p, now->len, want->p, want->len);
        sb_free(&cur);
        return bad;
    }
    int out = (s->kind == DID_TRASH) != back; /* to the trash, or from it */
    trash_path(s->path, trash, sizeof trash);
    if (there(b, out ? trash : s->path) && !there(b, out ? s->path : trash))
        return 0;
    snprintf(dir, sizeof dir, "%.*s", (int)(strrchr(trash, '/') - trash), trash);
    if (out && store_mkdir(b->fd, dir))
        return -1;
    return store_move(b->fd, out ? s->path : trash, out ? trash : s->path);
}

/* An entry that is opened again has another id; all steps get to know it. */
static void new_id(undo_t *u, const char *old, const char *id)
{
    char was[9];
    memcpy(was, old, sizeof was);
    for (int i = 0; i < u->n; i++)
        for (int k = 0; k < u->v[i].n; k++) {
            step_t *s = &u->v[i].step[k];
            if (s->kind != DID_ENTRY || strcmp(s->is.id, was))
                continue;
            memcpy(s->is.id, id, sizeof s->is.id);
            memcpy(s->was.id, id, sizeof s->was.id);
        }
}

/* The records that bring an entry from what it is to what it has to be. */
static void entry_records(undo_t *u, const board_t *b, step_t *s, int back, sbuf_t *out)
{
    const entry_t *now = find_entry(b, s->is.id), *want = back ? &s->was : &s->is;
    rec_t          r = {.at = when_local(b->now), .from = want->from, .to = want->to, .task = want->task};
    if (same_entry(now, want))
        return;
    memcpy(r.id, s->is.id, sizeof r.id);
    r.note = want->note;
    r.nnote = strlen(want->note);
    if (!now->dropped && (want->dropped || want->open)) {
        r.kind = R_DROP;
        rec_fmt(out, &r);
    }
    if (want->dropped)
        return;
    r.kind = want->open ? R_START : R_SET;
    if (want->open) {
        random_id(r.id);
        new_id(u, s->is.id, r.id);
    }
    rec_fmt(out, &r);
}

static int write_logs(undo_t *u, const boards_t *x, deed_t *d, int back)
{
    int bad = 0;
    for (int k = 0; k < x->n && !bad; k++) {
        const board_t *b = x->b[k];
        sbuf_t         s = {0};
        int            own = me_own(b);
        for (int i = 0; i < d->n; i++) {
            step_t *t = nth(d, back, i);
            if (t->kind == DID_ENTRY && !strcmp(t->dir, b->dir))
                entry_records(u, b, t, back, &s);
            if (t->kind == DID_MOVE && !k) {
                rec_t r = {.kind = R_MOVE, .at = when_local(b->now), .task = t->task};
                memcpy(r.was, back ? t->to : t->from, sizeof r.was);
                memcpy(r.is, back ? t->from : t->to, sizeof r.is);
                rec_fmt(&s, &r);
            }
        }
        if (s.len && own >= 0) {
            char log[300];
            snprintf(log, sizeof log, "time/%s.log", b->who[own].name);
            bad = store_append(b->fd, log, s.p, s.len);
        }
        sb_free(&s);
    }
    return bad;
}

/* The file now after the logs have changed: from the board where a clock runs. */
static int sync_now(const boards_t *x)
{
    int bad = 0;
    for (int k = x->n - 1; k >= 0; k--) {
        board_t again;
        if (board_open(&again, x->b[k]->dir, x->b[k]->now, x->b[k]->day_secs))
            return -1;
        int runs = clock_open(&again) != NULL;
        if (runs || !k)
            bad = clock_sync(&again, 0);
        board_close(&again);
        if (runs)
            break;
    }
    return bad;
}

int undo_go(undo_t *u, board_t *b, int back, char *msg, size_t size)
{
    if (back ? !u->at : u->at == u->n) {
        snprintf(msg, size, back ? "nothing to undo" : "nothing to redo");
        return 0;
    }
    deed_t  *d = &u->v[back ? u->at - 1 : u->at];
    boards_t x = {.b = {b, NULL}, .lock = -1, .n = 1};
    char     name[120];
    int      r = -1, times = 0;
    for (int i = 0; i < d->n; i++) {
        const step_t *s = &d->step[i];
        times |= s->kind == DID_ENTRY;
        if (s->kind != DID_ENTRY || x.n > 1 || !strcmp(s->dir, b->dir))
            continue;
        int fd = open(s->dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        x.lock = fd < 0 ? -1 : store_lock(fd);
        if (fd >= 0)
            close(fd);
        if (x.lock >= 0 && !board_open(&x.other, s->dir, b->now, b->day_secs))
            x.b[x.n++] = &x.other;
    }
    const char *what = changed(&x, d, back, name, sizeof name);
    if (what)
        snprintf(msg, size, "not %s: %s has been changed since", back ? "undone" : "redone", what);
    else {
        int bad = 0;
        for (int i = 0; i < d->n && !bad; i++)
            if (nth(d, back, i)->path)
                bad = change_file(b, nth(d, back, i), back);
        bad = bad || write_logs(u, &x, d, back) || (times && sync_now(&x));
        if (bad)
            snprintf(msg, size, "only a part was %s: %s", back ? "undone" : "redone", strerror(errno));
        else {
            snprintf(msg, size, "%s: %s", back ? "Undone" : "Redone", d->what);
            u->at += back ? -1 : 1;
            r = 1;
        }
    }
    if (x.n > 1)
        board_close(&x.other);
    store_unlock(x.lock);
    return r;
}
