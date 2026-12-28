/* clock.c - starting, stopping and telling about the clock
 *
 * The log is the truth and the file now is only a copy, so everything is decided
 * from the log. */
#include "clock.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int now_read(now_t *w)
{
    sbuf_t s = {0};
    size_t pos = 0, a, b;
    char   key[16], val[4096];
    int    ok = 0, state = me_state(0);
    *w = (now_t){.color = 1};
    if (state < 0)
        return 0;
    if (!store_read(state, "now", 1 << 16, &s, NULL))
        while (next_line(s.p, s.len, &pos, &a, &b)) {
            if (!setting(s.p, a, b, key, sizeof key, val, sizeof val))
                continue;
            size_t n = strlen(val);
            if (!strcmp(key, "board") && val[0] == '/')
                memcpy(w->board, val, n + 1), ok |= 1;
            else if (!strcmp(key, "log") && !strncmp(val, "time/", 5) && !strchr(val + 5, '/'))
                snprintf(w->log, sizeof w->log, "%.299s", val), ok |= 2;
            else if (!strcmp(key, "task"))
                ok |= ref_parse(val, n, &w->task) ? 4 : 0;
            else if (!strcmp(key, "title"))
                snprintf(w->title, sizeof w->title, "%.255s", val);
            else if (!strcmp(key, "entry") && uid_valid(val, n))
                memcpy(w->entry, val, 9), ok |= 8;
            else if (!strcmp(key, "color") && atoi(val) >= 1 && atoi(val) <= 8)
                w->color = atoi(val);
            else if (!strcmp(key, "from"))
                ok |= when_parse(val, n, &w->from) ? 16 : 0;
            else if (!strcmp(key, "boot"))
                snprintf(w->seen.boot, sizeof w->seen.boot, "%.39s", val);
            else if (!strcmp(key, "seen"))
                w->seen.wall = atoll(val);
            else if (!strcmp(key, "awake"))
                w->seen.awake = atoll(val);
        }
    sb_free(&s);
    close(state);
    if (ok != 31)
        w->board[0] = '\0';
    return ok == 31;
}

/* Writes the file now, or removes it if no clock runs. */
static int now_write(const board_t *b, const char *log, const entry_t *x, int right)
{
    char   dir[PATH_MAX], from[32];
    sbuf_t s = {0};
    int    bad, state = me_state(1);
    if (state < 0)
        return -1;
    if (!x)
        bad = store_remove(state, "now");
    else if (!realpath(b->dir, dir) || strchr(dir, '\n'))
        bad = -1;
    else {
        now_t   was;
        sense_t seen;
        if (!right && now_read(&was) && was.seen.wall && !strcmp(was.entry, x->id))
            seen = was.seen; /* the same clock: what is not asked yet stays so */
        else
            sense(&seen);
        const item_t *it = x->item >= 0 ? &b->item[x->item] : NULL;
        when_fmt(from, x->from);
        sb_fmt(&s, "board = %s\nlog = %s\ntask = %s%s%s\ntitle = ", dir, log, x->task.key,
               x->task.uid[0] ? "/" : "", x->task.uid);
        for (const char *c = it ? it->t.title : ""; *c; c++)
            sb_put(&s, (unsigned char)*c < 0x20 ? " " : c, 1);
        /* the last three are for noticing that the machine was off or asleep */
        sb_fmt(&s, "\ncolor = %d\nentry = %s\nfrom = %s\nboot = %s\nseen = %lld\nawake = %lld\n",
               it ? b->prj[it->prj].color : 1, x->id, from, seen.boot, (long long)seen.wall,
               (long long)seen.awake);
        bad = store_put(state, "now", s.p, s.len);
    }
    int e = errno;
    sb_free(&s);
    close(state);
    errno = e;
    return bad;
}

const entry_t *clock_open(const board_t *b)
{
    int            own = me_own(b);
    const entry_t *e = NULL;
    for (int i = 0; own >= 0 && i < b->who[own].l.nentry; i++)
        if (b->who[own].l.entry[i].open && !b->who[own].l.entry[i].dropped)
            e = &b->who[own].l.entry[i];
    return e;
}

/* Records that end what is open in the log of this machine. There is one such
 * entry at most, unless somebody has edited the log. */
static void end_open(const board_t *b, int64_t at, sbuf_t *s, tick_t *k, deed_t *d)
{
    int own = me_own(b);
    for (int i = 0; own >= 0 && i < b->who[own].l.nentry; i++) {
        const entry_t *e = &b->who[own].l.entry[i];
        if (!e->open || e->dropped)
            continue;
        rec_t r = {.kind = R_STOP, .at = when_local(b->now)};
        /* The machine's clock may have been set back. */
        r.to = when_local(at > e->from.t ? at : e->from.t);
        memcpy(r.id, e->id, sizeof r.id);
        rec_fmt(s, &r);
        entry_t is = *e;
        is.open = 0;
        is.to = r.to;
        deed_entry(d, b->dir, e, &is);
        k->stopped = 1;
        k->was = e->task;
        k->secs = r.to.t - e->from.t;
    }
}

/* Ends the clock that runs on another board. */
static int end_elsewhere(const board_t *b, int64_t at, tick_t *k, deed_t *d)
{
    now_t       w;
    struct stat here, there;
    board_t     o;
    if (!now_read(&w) || fstat(b->fd, &here))
        return 0;
    int fd = open(w.board, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) /* a board that is gone cannot stop the work on this one */
        return errno == ENOENT || errno == ENOTDIR ? 0 : -1;
    if (!fstat(fd, &there) && here.st_dev == there.st_dev && here.st_ino == there.st_ino) {
        close(fd);
        return 0;
    }
    int lock = store_lock(fd), bad = lock < 0 || board_open(&o, w.board, b->now, b->day_secs);
    if (!bad) {
        sbuf_t s = {0};
        char   log[300];
        end_open(&o, at, &s, k, d);
        if (s.len) {
            snprintf(log, sizeof log, "time/%s.log", o.who[me_own(&o)].name);
            bad = store_append(fd, log, s.p, s.len);
        }
        sb_free(&s);
        int e = errno;
        board_close(&o);
        errno = e;
    }
    int e = errno;
    store_unlock(lock);
    close(fd);
    errno = e;
    return bad ? -1 : 0;
}

int clock_do(board_t *b, const me_t *m, int what, int64_t at, const char *note, const rec_t *also,
             tick_t *k, int *late)
{
    sbuf_t s = {0};
    char   log[300];
    rec_t  r = {.kind = R_START, .at = when_local(b->now), .from = when_local(b->now)};
    deed_t did = {0}; /* the steps are true only when the log has been written */
    int    bad = 0;
    entry_t x = {.dropped = 1};
    *k = (tick_t){0};
    *late = 0;
    if (what >= 0 && end_elsewhere(b, at, k, b->deed))
        return -1;
    if (what != CLOCK_LEAVE)
        end_open(b, at, &s, k, &did);
    if (what >= 0) {
        const item_t *it = &b->item[what];
        random_id(r.id);
        memcpy(r.task.key, it->key, sizeof r.task.key);
        memcpy(r.task.uid, it->t.uid, sizeof r.task.uid);
        r.note = note ? note : "";
        r.nnote = strlen(r.note);
        rec_fmt(&s, &r);
        entry_t none = {.dropped = 1};
        x = (entry_t){.task = r.task, .from = r.from, .open = 1, .item = what};
        memcpy(x.id, r.id, sizeof x.id);
        memcpy(none.id, r.id, sizeof none.id);
        x.note = (char *)(note ? note : "");
        deed_entry(&did, b->dir, &none, &x);
        k->started = 1;
        k->is = r.task;
    }
    if (also) {
        rec_fmt(&s, also);
        deed_move(&did, &also->task, also->was, also->is);
    }
    if (s.len) /* all in one write: a clock does not stop without the next one starting */
        bad = me_log(m, b, log, sizeof log) || store_append(b->fd, log, s.p, s.len);
    int e = errno;
    sb_free(&s);
    errno = e;
    if (bad) {
        deed_free(&did);
        *k = (tick_t){0};
        errno = e;
        return -1;
    }
    for (int i = 0; b->deed && i < did.n; i++) {
        GROW(b->deed->step, b->deed->n, b->deed->cap);
        b->deed->step[b->deed->n++] = did.step[i];
    }
    if (b->deed)
        did.n = 0; /* they are there now */
    deed_free(&did);
    if (k->started || k->stopped)
        *late = now_write(b, log, what >= 0 ? &x : NULL, 1) != 0;
    return 0;
}

int clock_sync(const board_t *b, int right)
{
    char           log[300] = "";
    const entry_t *e = clock_open(b);
    if (e)
        snprintf(log, sizeof log, "time/%s.log", b->who[me_own(b)].name);
    return now_write(b, log, e, right);
}

int clock_status(const char *dir, int64_t now, now_t *w)
{
    sbuf_t  s = {0};
    tlog_t  l;
    board_t b;
    int     found = 0;
    if (now_read(w)) { /* only one file is read, as a prompt asks this all the time */
        int fd = open(w->board, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd >= 0 && !store_read(fd, w->log, 256u << 20, &s, NULL)) {
            tlog_parse(&l, s.p, s.len);
            for (int i = l.nentry - 1; i >= 0 && !found; i--)
                found = l.entry[i].open && !l.entry[i].dropped && !strcmp(l.entry[i].id, w->entry);
            tlog_free(&l);
        }
        sb_free(&s);
        if (fd >= 0)
            close(fd);
        if (found)
            return 1;
        dir = fd >= 0 ? w->board : dir;
    }
    /* The program was stopped between the log and the file now. */
    char where[4096];
    snprintf(where, sizeof where, "%s", dir);
    *w = (now_t){.color = 1};
    if (board_open(&b, where, now, 1))
        return 0;
    const entry_t *e = clock_open(&b);
    if (e) {
        snprintf(w->board, sizeof w->board, "%s", where);
        w->task = e->task;
        w->from = e->from;
        memcpy(w->entry, e->id, sizeof w->entry);
        if (e->item >= 0) {
            snprintf(w->title, sizeof w->title, "%.255s", b.item[e->item].t.title);
            w->color = b.prj[b.item[e->item].prj].color;
        }
    }
    board_close(&b);
    return e != NULL;
}
