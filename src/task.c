/* task.c - front matter, checklists and ranks
 *
 * Only the part of YAML that dcnotes, Obsidian and people write is understood:
 * "key: value" from the beginning of a line, with lists for the tags. What is
 * not understood is kept, never thrown away. */
#include "task.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "when.h"

const char *const PRIO_NAME[PRIO_COUNT] = {"low", "normal", "high", "urgent"};

enum { F_TITLE, F_STATUS, F_PRIORITY, F_TAGS, F_DUE, F_ESTIMATE, F_CREATED, F_DONE, F_RANK, F_UID,
       F_COUNT };
static const char *const FIELD[F_COUNT] = {"title",    "status",  "priority", "tags", "due",
                                           "estimate", "created", "done",     "rank", "uid"};

typedef struct {
    int    found;
    size_t a, b; /* the value on its line, with what comes after it */
    size_t next; /* after the lines that go on from this one */
    size_t more; /* where they begin */
} field_t;

int prio_find(const char *name)
{
    for (int i = 0; i < PRIO_COUNT; i++)
        if (!strcasecmp(name, PRIO_NAME[i]))
            return i;
    return -1;
}

int id_valid(const char *s, size_t n, size_t max)
{
    if (!n || n > max)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '-'))
            return 0;
    return 1;
}

int uid_valid(const char *s, size_t n)
{
    if (n != 8)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f')))
            return 0;
    return 1;
}

static int is(const char *p, size_t a, size_t b, const char *z)
{
    return b - a == strlen(z) && !memcmp(p + a, z, b - a);
}

static int begins(const char *p, size_t a, size_t b, const char *z)
{
    size_t n = strlen(z);
    return b - a >= n && !memcmp(p + a, z, n);
}

/* The length of the key that a line begins with, or 0. */
static size_t key_len(const char *p, size_t a, size_t b)
{
    size_t i = a;
    while (i < b && ((p[i] >= 'a' && p[i] <= 'z') || (p[i] >= 'A' && p[i] <= 'Z') ||
                     (p[i] >= '0' && p[i] <= '9') || p[i] == '_' || p[i] == '-'))
        i++;
    return i > a && i < b && p[i] == ':' && (i + 1 == b || p[i + 1] == ' ' || p[i + 1] == '\t')
               ? i - a : 0;
}

/* Finds the fields that dcboard knows. *end is the closing line and *body what
 * is after it. Returns NULL, or what is wrong. */
static const char *scan(const char *p, size_t n, field_t f[F_COUNT], size_t *end, size_t *body,
                        int *odd)
{
    size_t   pos = 0, a, b;
    field_t *last = NULL;
    memset(f, 0, F_COUNT * sizeof *f);
    *odd = 0;
    if (n >= 3 && !memcmp(p, "\xef\xbb\xbf", 3))
        pos = 3;
    if (!next_line(p, n, &pos, &a, &b) || !is(p, a, b, "---"))
        return "the file does not begin with ---";
    for (int line = 2; next_line(p, n, &pos, &a, &b); line++) {
        if (is(p, a, b, "---") || is(p, a, b, "...")) {
            *end = a;
            *body = pos;
            return NULL;
        }
        if (begins(p, a, b, "<<<<<<<") || begins(p, a, b, ">>>>>>>") || is(p, a, b, "======="))
            return "a conflict of git has not been solved";
        if (a == b || p[a] == '#')
            continue;
        if (p[a] == ' ' || p[a] == '\t' || p[a] == '-') {
            if (last) {
                if (last->next == last->more)
                    last->more = a;
                last->next = pos;
            }
            continue;
        }
        size_t k = key_len(p, a, b);
        last = NULL;
        if (!k) {
            if (!*odd)
                *odd = line;
            continue;
        }
        for (int i = 0; i < F_COUNT; i++) {
            if (!is(p, a, a + k, FIELD[i]))
                continue;
            if (f[i].found)
                return "a field is there twice";
            f[i] = (field_t){1, a + k + 1, b, pos, pos};
            last = &f[i];
        }
    }
    return "the --- after the fields is missing";
}

/* Reads one value from p[a..b): plain or in quotes. In a list it ends at a
 * comma or a bracket too. *used is where it ended. NULL if it makes no sense. */
static char *scalar(const char *p, size_t a, size_t b, int in_list, size_t *used)
{
    sbuf_t s = {0};
    while (a < b && (p[a] == ' ' || p[a] == '\t'))
        a++;
    sb_put(&s, "", 0);
    if (a < b && (p[a] == '"' || p[a] == '\'')) {
        char q = p[a++];
        for (;; a++) {
            if (a >= b)
                goto bad;
            if (p[a] == q && q == '\'' && a + 1 < b && p[a + 1] == q)
                a++;
            else if (p[a] == q)
                break;
            else if (p[a] == '\\' && q == '"') {
                if (++a >= b)
                    goto bad;
                if (p[a] == 'n' || p[a] == 't' || p[a] == 'r') {
                    sb_put(&s, " ", 1);
                    continue;
                }
                if (!strchr("\"\\/ ", p[a]))
                    goto bad;
            }
            sb_put(&s, p + a, 1);
        }
        *used = ++a;
        while (a < b && (p[a] == ' ' || p[a] == '\t'))
            a++;
        if (a < b && !(p[a] == '#' && a > *used) && !(in_list && (p[a] == ',' || p[a] == ']')))
            goto bad;
        return s.p;
    }
    size_t e = a;
    while (e < b && !(p[e] == '#' && (e == a || p[e - 1] == ' ' || p[e - 1] == '\t') && !in_list) &&
           !(in_list && (p[e] == ',' || p[e] == ']')))
        e++;
    while (e > a && (p[e - 1] == ' ' || p[e - 1] == '\t'))
        e--;
    if (e > a && strchr("|>&*{!%@`", p[a]))
        goto bad;
    sb_put(&s, p + a, e - a);
    *used = e;
    return s.p;
bad:
    sb_free(&s);
    return NULL;
}

static void add_tag(task_t *t, char *s)
{
    char *z = s;
    while (*z == '#')
        z++;
    if (*z) {
        t->tags = xrealloc(t->tags, (size_t)(t->ntags + 1) * sizeof *t->tags);
        t->tags[t->ntags++] = xstrndup(z, strlen(z));
    }
    free(s);
}

/* [a, b], a, b or lines with "- ". 0 if it makes no sense. */
static int read_tags(task_t *t, const char *p, const field_t *f, size_t *used)
{
    size_t a = f->a, b = f->b, u, pos;
    while (a < b && (p[a] == ' ' || p[a] == '\t'))
        a++;
    *used = a;
    if (a < b && p[a] == '[') {
        for (a++;;) {
            char *s = scalar(p, a, b, 1, &u);
            if (!s)
                return 0;
            add_tag(t, s);
            for (a = u; a < b && (p[a] == ' ' || p[a] == '\t'); a++)
                ;
            if (a >= b)
                return 0;
            if (p[a++] == ']') {
                *used = a;
                return 1;
            }
        }
    }
    char *s = scalar(p, a, b, 0, &u);
    if (!s)
        return 0;
    *used = u;
    for (char *z = s, *c;; z = c + 1) {
        c = strchr(z, ',');
        size_t n = c ? (size_t)(c - z) : strlen(z);
        while (n && *z == ' ')
            z++, n--;
        while (n && z[n - 1] == ' ')
            n--;
        add_tag(t, xstrndup(z, n));
        if (!c)
            break;
    }
    free(s);
    for (pos = f->more; pos < f->next && next_line(p, f->next, &pos, &a, &b);) {
        while (a < b && (p[a] == ' ' || p[a] == '\t'))
            a++;
        if (a == b || p[a] == '#')
            continue;
        if (p[a] != '-' || !(s = scalar(p, a + 1, b, 0, &u)))
            return 0;
        add_tag(t, s);
    }
    return 1;
}

int task_check_line(const char *s, size_t n, size_t *at, size_t *text)
{
    size_t i = 0;
    while (i < n && (s[i] == ' ' || s[i] == '\t'))
        i++;
    size_t d = i;
    while (d < n && s[d] >= '0' && s[d] <= '9')
        d++;
    if (d > i && d < n && (s[d] == '.' || s[d] == ')'))
        i = d + 1;
    else if (i < n && (s[i] == '-' || s[i] == '*' || s[i] == '+'))
        i++;
    else
        return 0;
    if (i + 4 > n || s[i] != ' ' || s[i + 1] != '[' || !strchr(" xX", s[i + 2]) || !s[i + 2] ||
        s[i + 3] != ']' || (i + 4 < n && s[i + 4] != ' '))
        return 0;
    *at = i + 2;
    *text = i + 5 < n ? i + 5 : n;
    return 1;
}

/* Goes through the text from pos on. Counts the checklist, stopping at the n:th
 * item if nth is not -1. */
static int walk_body(const char *p, size_t n, size_t pos, int nth, size_t *mark, int *all, int *done,
                     int *conflict)
{
    size_t a, b, at, text;
    char   fence = 0;
    int    ours = 0, theirs = 0;
    *all = *done = 0;
    while (next_line(p, n, &pos, &a, &b)) {
        size_t i = a;
        while (i < b && i < a + 3 && p[i] == ' ')
            i++;
        if (begins(p, i, b, "```") || begins(p, i, b, "~~~")) {
            if (!fence)
                fence = p[i];
            else if (fence == p[i])
                fence = 0;
            continue;
        }
        ours |= begins(p, a, b, "<<<<<<< ");
        theirs |= begins(p, a, b, ">>>>>>> ");
        if (!fence && task_check_line(p + a, b - a, &at, &text)) {
            if (*all == nth) {
                *mark = a + at;
                return 1;
            }
            ++*all;
            *done += p[a + at] != ' ';
        }
    }
    *conflict = ours && theirs;
    return 0;
}

int task_check_at(const char *p, size_t n, int nth, size_t *mark)
{
    field_t f[F_COUNT];
    size_t  end, body;
    int     odd, all, done, conflict;
    return !scan(p, n, f, &end, &body, &odd) && walk_body(p, n, body, nth, mark, &all, &done, &conflict);
}

static void read_body(task_t *t, const char *p, size_t n)
{
    int    conflict = 0;
    size_t mark;
    walk_body(p, n, t->body, -1, &mark, &t->checks, &t->checked, &conflict);
    if (conflict)
        snprintf(t->err, sizeof t->err, "a conflict of git has not been solved");
}

void task_parse(task_t *t, const char *p, size_t n)
{
    field_t     f[F_COUNT];
    size_t      end, used;
    int         odd;
    const char *bad;
    *t = (task_t){.prio = PRIO_NORMAL, .due = NO_DAY, .created = NO_DAY, .done = NO_DAY};
    if (n > TASK_MAX_FILE)
        bad = "the file is over 1 MiB";
    else if (n && memchr(p, 0, n))
        bad = "the file is not text";
    else
        bad = scan(p, n, f, &end, &t->body, &odd);
    if (!bad && !f[F_TITLE].found)
        bad = "there is no title";
    for (int i = 0; !bad && i < F_COUNT; i++) {
        if (!f[i].found)
            continue;
        if (i == F_TAGS) {
            if (!read_tags(t, p, &f[i], &used))
                snprintf(t->warn, sizeof t->warn, "the tags are not a list");
            continue;
        }
        char *v = f[i].next > f[i].more ? NULL : scalar(p, f[i].a, f[i].b, 0, &used);
        int   ok = v != NULL;
        if (ok && *v)
            switch (i) {
            case F_TITLE: t->title = v; v = NULL; break;
            case F_STATUS: t->status = v; v = NULL; break;
            case F_ESTIMATE: {
                int64_t secs;
                if ((ok = len_parse(v, strlen(v), 3600, &secs))) {
                    t->estimate = v;
                    v = NULL;
                }
                break;
            }
            case F_PRIORITY:
                ok = prio_find(v) >= 0;
                t->prio = ok ? prio_find(v) : PRIO_NORMAL;
                break;
            case F_DUE: ok = date_parse(v, strlen(v), &t->due); break;
            case F_CREATED: ok = date_parse(v, strlen(v), &t->created); break;
            case F_DONE: ok = date_parse(v, strlen(v), &t->done); break;
            case F_RANK:
                if ((ok = rank_valid(v)))
                    strcpy(t->rank, v);
                break;
            case F_UID:
                if ((ok = uid_valid(v, strlen(v))))
                    memcpy(t->uid, v, 9);
                break;
            default: break;
            }
        free(v);
        if (!ok && i == F_TITLE)
            bad = "the title cannot be understood";
        else if (!ok)
            snprintf(t->warn, sizeof t->warn, "%s cannot be understood", FIELD[i]);
    }
    if (!bad && !t->title)
        bad = "the title is empty";
    if (bad)
        snprintf(t->err, sizeof t->err, "%s", bad);
    else {
        if (odd && !t->warn[0])
            snprintf(t->warn, sizeof t->warn, "line %d cannot be understood", odd);
        read_body(t, p, n);
    }
    if (!t->title)
        t->title = xstrndup("", 0);
    if (!t->status)
        t->status = xstrndup("", 0);
    if (!t->estimate)
        t->estimate = xstrndup("", 0);
}

void task_free(task_t *t)
{
    free(t->title);
    free(t->status);
    free(t->estimate);
    for (int i = 0; i < t->ntags; i++)
        free(t->tags[i]);
    free(t->tags);
    *t = (task_t){0};
}

int task_set(sbuf_t *out, const char *p, size_t n, const char *key, const char *value)
{
    field_t     f[F_COUNT];
    size_t      end, body, used;
    int         odd, k = 0;
    const char *lf = n ? memchr(p, '\n', n) : NULL;
    const char *eol = lf && lf > p && lf[-1] == '\r' ? "\r\n" : "\n";
    while (k < F_COUNT && strcmp(FIELD[k], key))
        k++;
    if (k == F_COUNT || scan(p, n, f, &end, &body, &odd))
        return -1;
    if (!f[k].found) {
        sb_put(out, p, end);
        if (*value)
            sb_fmt(out, "%s: %s%s", key, value, eol);
        sb_put(out, p + end, n - end);
        return 0;
    }
    if (k == F_TAGS) {
        task_t t = {0};
        if (!read_tags(&t, p, &f[k], &used))
            used = f[k].b;
        for (int i = 0; i < t.ntags; i++)
            free(t.tags[i]);
        free(t.tags);
    } else {
        char *v = scalar(p, f[k].a, f[k].b, 0, &used);
        if (!v)
            used = f[k].b;
        free(v);
    }
    sb_put(out, p, f[k].a);
    if (*value)
        sb_fmt(out, " %s", value);
    if (used < f[k].b && p[used] == '#')
        sb_str(out, " ");
    sb_put(out, p + used, f[k].more - used);
    sb_put(out, p + f[k].next, n - f[k].next);
    return 0;
}

void task_quote(sbuf_t *out, const char *s)
{
    static const char *const word[] = {"true", "false", "null", "yes", "no", "on", "off"};
    unsigned char c = (unsigned char)s[0];
    size_t        n = strlen(s);
    int plain = n && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0x80) &&
                s[n - 1] != ' ' && s[n - 1] != ':' && !strstr(s, ": ") && !strstr(s, " #") &&
                !strchr(s, '\t');
    for (size_t i = 0; i < ARRAY_LEN(word); i++)
        plain = plain && strcasecmp(s, word[i]);
    if (plain) {
        sb_str(out, s);
        return;
    }
    sb_str(out, "\"");
    for (; *s; s++) {
        if (*s == '"' || *s == '\\')
            sb_str(out, "\\");
        sb_put(out, *s == '\t' ? " " : s, 1);
    }
    sb_str(out, "\"");
}

/* ------------------------------------------------------------------- ranks */

int rank_valid(const char *s)
{
    size_t n = strlen(s);
    if (!n || n > RANK_MAX || s[n - 1] == 'a')
        return 0;
    for (; *s; s++)
        if (*s < 'a' || *s > 'z')
            return 0;
    return 1;
}

/* The first three letters as a number. At the ends of a column the next number
 * is taken, so that adding thousands of tasks does not make ranks longer. */
static int head_get(const char *s)
{
    int v = 0, end = 0;
    for (int i = 0; i < 3; i++) {
        end |= !s[i];
        v = v * 26 + (end ? 0 : s[i] - 'a');
    }
    return v;
}

static void head_put(int v, char *out)
{
    out[0] = (char)('a' + v / 676 % 26);
    out[1] = (char)('a' + v / 26 % 26);
    out[2] = (char)('a' + v % 26);
    out[3] = 'n';
    out[4] = '\0';
}

int rank_between(const char *a, const char *b, char out[RANK_MAX + 1])
{
    if ((a && !rank_valid(a)) || (b && !rank_valid(b)) || (a && b && strcmp(a, b) >= 0))
        return -1;
    int h = !a && !b ? 26 * 26 * 13 : !b ? head_get(a) + 1 : !a ? head_get(b) - 1 : -1;
    if (h >= 0 && h < 26 * 26 * 26) {
        head_put(h, out);
        return 0;
    }
    int in_a = a != NULL, in_b = b != NULL;
    for (int i = 0; i < RANK_MAX; i++) {
        in_a = in_a && a[i];
        int da = in_a ? a[i] - 'a' : 0;
        int db = in_b ? b[i] - 'a' : 26; /* b does not end while it is equal to out */
        int mid = (da + db) / 2;
        if (mid > da) {
            out[i] = (char)('a' + mid);
            out[i + 1] = '\0';
            return 0;
        }
        out[i] = (char)('a' + da);
        if (db > da)
            in_b = 0;
    }
    return -1;
}

void rank_even(int i, int n, char out[RANK_MAX + 1])
{
    int64_t room = 26;
    int     w = 1;
    for (; room < (int64_t)n * 4; w++)
        room *= 26;
    int64_t v = (int64_t)(i + 1) * room / (n + 1);
    for (int k = w - 1; k >= 0; k--, v /= 26)
        out[k] = (char)('a' + v % 26);
    out[w] = 'n';
    out[w + 1] = '\0';
}
