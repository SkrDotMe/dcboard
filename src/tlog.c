/* tlog.c - reading and writing records of time (DESIGN.md, chapter 5) */
#include "tlog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "task.h"

static const char *const KIND[] = {"start", "stop", "set", "drop", "move"};

int project_valid(const char *s, size_t n)
{
    if (n < 2 || n > 10 || s[0] < 'A' || s[0] > 'Z')
        return 0;
    for (size_t i = 1; i < n; i++)
        if (!((s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= '0' && s[i] <= '9')))
            return 0;
    return 1;
}

int key_split(const char *s, size_t n, char *project, int *num)
{
    const char *dash = n ? memchr(s, '-', n) : NULL;
    if (!dash || !project_valid(s, (size_t)(dash - s)))
        return 0;
    size_t p = (size_t)(dash - s), i = p + 1;
    int    v = 0;
    if (i >= n || n - i > 9 || s[i] == '0')
        return 0;
    for (; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return 0;
        v = v * 10 + (s[i] - '0');
    }
    memcpy(project, s, p);
    project[p] = '\0';
    *num = v;
    return 1;
}

int ref_parse(const char *s, size_t n, tref_t *r)
{
    char        project[11];
    int         num;
    const char *slash = n ? memchr(s, '/', n) : NULL;
    size_t      k = slash ? (size_t)(slash - s) : n;
    *r = (tref_t){0};
    if (!key_split(s, k, project, &num) || (slash && !uid_valid(slash + 1, n - k - 1)))
        return 0;
    memcpy(r->key, s, k);
    if (slash)
        memcpy(r->uid, slash + 1, 8);
    return 1;
}

/* The next word of a line; 0 if there is none. */
static size_t word(const char *s, size_t n, size_t *pos, const char **w)
{
    size_t i = *pos;
    if (i >= n)
        return 0;
    size_t e = i;
    while (e < n && s[e] != ' ')
        e++;
    *w = s + i;
    *pos = e < n ? e + 1 : e;
    return e - i;
}

int rec_parse(const char *s, size_t n, rec_t *r)
{
    const char *w;
    size_t      pos = 0, k;
    *r = (rec_t){.kind = -1};
    if (!n || s[0] == '#')
        return 0;
    k = word(s, n, &pos, &w);
    if (!when_parse(w, k, &r->at))
        return -1;
    k = word(s, n, &pos, &w);
    for (int i = 0; i < (int)ARRAY_LEN(KIND); i++)
        if (k == strlen(KIND[i]) && !memcmp(w, KIND[i], k))
            r->kind = i;
    if (r->kind < 0)
        return -1;
    if (r->kind == R_MOVE) {
        k = word(s, n, &pos, &w);
        if (!ref_parse(w, k, &r->task))
            return -1;
        k = word(s, n, &pos, &w);
        if (!id_valid(w, k, 32))
            return -1;
        memcpy(r->was, w, k);
        k = word(s, n, &pos, &w);
        if (!id_valid(w, k, 32) || pos < n)
            return -1;
        memcpy(r->is, w, k);
        return 1;
    }
    k = word(s, n, &pos, &w);
    if (!uid_valid(w, k))
        return -1;
    memcpy(r->id, w, 8);
    if (r->kind == R_START || r->kind == R_SET) {
        k = word(s, n, &pos, &w);
        if (!when_parse(w, k, &r->from))
            return -1;
    }
    if (r->kind == R_STOP || r->kind == R_SET) {
        k = word(s, n, &pos, &w);
        if (!when_parse(w, k, &r->to))
            return -1;
    }
    if (r->kind == R_START || r->kind == R_SET) {
        k = word(s, n, &pos, &w);
        if (!ref_parse(w, k, &r->task))
            return -1;
        r->note = s + pos;
        r->nnote = n - pos;
        return 1;
    }
    return pos < n ? -1 : 1;
}

void rec_fmt(sbuf_t *out, const rec_t *r)
{
    char t[32];
    when_fmt(t, r->at);
    sb_fmt(out, "%s %s", t, KIND[r->kind]);
    if (r->kind == R_MOVE) {
        sb_fmt(out, " %s%s%s %s %s\n", r->task.key, r->task.uid[0] ? "/" : "", r->task.uid, r->was,
               r->is);
        return;
    }
    sb_fmt(out, " %s", r->id);
    if (r->kind == R_START || r->kind == R_SET) {
        when_fmt(t, r->from);
        sb_fmt(out, " %s", t);
    }
    if (r->kind == R_STOP || r->kind == R_SET) {
        when_fmt(t, r->to);
        sb_fmt(out, " %s", t);
    }
    if (r->kind == R_START || r->kind == R_SET) {
        sb_fmt(out, " %s%s%s", r->task.key, r->task.uid[0] ? "/" : "", r->task.uid);
        if (r->nnote)
            sb_str(out, " ");
        for (size_t i = 0; i < r->nnote; i++) {
            unsigned char c = (unsigned char)r->note[i];
            sb_put(out, c < 0x20 || c == 0x7f ? " " : r->note + i, 1);
        }
    }
    sb_str(out, "\n");
}

static void bad_line(tlog_t *l, int line, const char *why)
{
    GROW(l->bad, l->nbad, l->cbad);
    l->bad[l->nbad++] = (badline_t){line, why};
}

static void header(tlog_t *l, const char *s, size_t n)
{
    static const char H[] = "# dcboard time log ";
    size_t            k = sizeof H - 1;
    if (n < k + 10 || memcmp(s, H, k))
        return;
    int v = 0;
    for (; k < n && s[k] >= '0' && s[k] <= '9' && v < 1000; k++)
        v = v * 10 + (s[k] - '0');
    if (k < n && s[k] == ' ' && uid_valid(s + k + 1, n - k - 1)) {
        l->version = v;
        memcpy(l->id, s + k + 1, 8);
    }
}

void tlog_parse(tlog_t *l, const char *p, size_t n)
{
    size_t pos = 0, a, b;
    map_t  ids = {0};
    *l = (tlog_t){0};
    for (int line = 1; next_line(p, n, &pos, &a, &b); line++) {
        rec_t r;
        /* A line is whole only when its end is there: "SPARK-4" may have been
         * going to be "SPARK-42". */
        if (p[pos - 1] != '\n') {
            bad_line(l, line, "the line is not whole");
            break;
        }
        if (line == 1)
            header(l, p + a, b - a);
        int ok = rec_parse(p + a, b - a, &r);
        if (!ok)
            continue;
        if (ok < 0) {
            bad_line(l, line, "not a record");
            continue;
        }
        if (r.kind == R_MOVE) {
            GROW(l->move, l->nmove, l->cmove);
            move_t *m = &l->move[l->nmove++];
            *m = (move_t){.at = r.at, .task = r.task};
            memcpy(m->was, r.was, sizeof m->was);
            memcpy(m->is, r.is, sizeof m->is);
            continue;
        }
        int      i = map_get(&ids, r.id, -1);
        entry_t *e = i < 0 ? NULL : &l->entry[i];
        if (r.kind == R_START && e) {
            bad_line(l, line, "this entry has begun already");
            continue;
        }
        if ((r.kind == R_STOP || r.kind == R_DROP) && (!e || e->dropped)) {
            bad_line(l, line, "there is no such entry");
            continue;
        }
        if ((r.kind == R_SET && r.to.t < r.from.t) || (r.kind == R_STOP && r.to.t < e->from.t)) {
            bad_line(l, line, "the entry ends before it begins");
            continue;
        }
        if (!e) {
            GROW(l->entry, l->nentry, l->centry);
            map_set(&ids, r.id, l->nentry);
            e = &l->entry[l->nentry++];
            *e = (entry_t){0};
            memcpy(e->id, r.id, sizeof e->id);
        }
        e->line = line;
        if (r.kind == R_DROP) {
            e->dropped = 1;
            continue;
        }
        if (r.kind != R_STOP) {
            e->from = r.from;
            e->task = r.task;
            free(e->note);
            e->note = xstrndup(r.note, r.nnote);
        }
        e->to = r.to;
        e->open = r.kind == R_START;
        e->dropped = 0;
    }
    map_free(&ids);
}

void tlog_free(tlog_t *l)
{
    for (int i = 0; i < l->nentry; i++)
        free(l->entry[i].note);
    free(l->entry);
    free(l->move);
    free(l->bad);
    *l = (tlog_t){0};
}
