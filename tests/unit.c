/* unit.c - the parts that touch no files */
#pragma GCC diagnostic ignored "-Wpedantic" /* CHECK without a message */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "away.h"
#include "task.h"
#include "tlog.h"
#include "when.h"

static int g_checks, g_fail;
#define CHECK(x, ...)                                                          \
    do {                                                                       \
        g_checks++;                                                            \
        if (!(x)) {                                                            \
            g_fail++;                                                          \
            printf("%s:%d: %s", __FILE__, __LINE__, #x);                       \
            printf(" " __VA_ARGS__);                                           \
            putchar('\n');                                                     \
        }                                                                      \
    } while (0)

static uint32_t g_seed = 12345;
static int rnd(int n)
{
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 17;
    g_seed ^= g_seed << 5;
    return (int)(g_seed % (uint32_t)n);
}

/* ------------------------------------------------------------------- dates */

static void test_when(void)
{
    char   s[32], t[32];
    int    d, y, m, day;
    when_t w, v;
    for (int i = -800; i < 200000; i++) {
        day_split(i, &y, &m, &day);
        if (day_of(y, m, day) != i || m < 1 || m > 12 || day < 1 || day > 31)
            CHECK(0, "day %d", i);
    }
    CHECK(day_of(1970, 1, 1) == 0 && day_of(2000, 3, 1) == 11017);
    CHECK(day_week(day_of(2026, 12, 27)) == 6 && day_week(day_of(1969, 12, 29)) == 0);
    CHECK(date_parse("2028-02-29", 10, &d) && !date_parse("2026-02-29", 10, &d));
    CHECK(!date_parse("2026-13-01", 10, &d) && !date_parse("2026-1-01x", 10, &d));

    static const char *const GOOD[] = {"2026-12-23T09:12:05+02:00", "1970-01-01T00:00:00+00:00",
                                       "2026-06-30T23:59:59-09:30", "2027-01-01T00:30:00+14:00"};
    for (size_t i = 0; i < ARRAY_LEN(GOOD); i++) {
        CHECK(when_parse(GOOD[i], 25, &w));
        when_fmt(s, w);
        CHECK(!strcmp(s, GOOD[i]), "%s", s);
    }
    CHECK(when_parse("2026-12-23T00:12:05+02:00", 25, &w) && when_day(w) == day_of(2026, 12, 23));
    static const char *const BAD[] = {"2026-12-23T24:12:05+02:00", "2026-12-23 09:12:05+02:00",
                                      "2026-12-23T09:60:05+02:00", "2026-12-23T09:12:05Z",
                                      "2026-02-30T09:12:05+02:00", "2026-12-23T09:12:05+2:000"};
    for (size_t i = 0; i < ARRAY_LEN(BAD); i++)
        CHECK(!when_parse(BAD[i], strlen(BAD[i]), &w), "%s", BAD[i]);

    /* Both changes of daylight saving: the length stays right. */
    setenv("TZ", "EET-2EEST,M3.5.0/3,M10.5.0/4", 1);
    tzset();
    CHECK(when_parse("2026-10-25T02:30:00+03:00", 25, &w));
    v = when_local(w.t + 2 * 3600);
    when_fmt(t, v);
    CHECK(!strcmp(t, "2026-10-25T03:30:00+02:00"), "%s", t);
    CHECK(when_parse("2026-03-29T02:30:00+02:00", 25, &w));
    when_fmt(t, when_local(w.t + 3600));
    CHECK(!strcmp(t, "2026-03-29T04:30:00+03:00"), "%s", t);

    int today = day_of(2026, 12, 27); /* a Sunday */
    static const struct { const char *in, *out; } IN[] = {
        {"today", "2026-12-27"}, {"Tomorrow", "2026-12-28"}, {"yesterday", "2026-12-26"},
        {"fri", "2027-01-01"}, {"sun", "2027-01-03"}, {"monday", "2026-12-28"}, {"+3d", "2026-12-30"},
        {"+2w", "2027-01-10"}, {"30.12.", "2026-12-30"}, {"30.12", "2026-12-30"}, {"27.12.", "2026-12-27"},
        {"26.12.", "2027-12-26"}, {"1.1.", "2027-01-01"}, {"29.2.", "2028-02-29"},
        {"3.4.2028", "2028-04-03"}, {"2026-12-30", "2026-12-30"}, {"31.2.", ""}, {"fr", ""},
        {"fridays", ""}, {"+d", ""}, {"3", ""}, {"3.4.2028x", ""}, {"", ""}, {"+3dd", ""}, {"+-3d", ""}};
    for (size_t i = 0; i < ARRAY_LEN(IN); i++) {
        *s = '\0';
        if (date_input(IN[i].in, today, &d))
            date_fmt(s, d);
        CHECK(!strcmp(s, IN[i].out), "%s gave %s", IN[i].in, s);
    }
    date_human(s, sizeof s, today + 3, today);
    CHECK(!strcmp(s, "Wed"), "%s", s);
    date_human(s, sizeof s, today - 400, today);
    CHECK(!strcmp(s, "22 Nov 2025"), "%s", s);

    static const struct { const char *in, *out; } PAST[] = {
        {"today", "2026-12-27"}, {"yesterday", "2026-12-26"}, {"sun", "2026-12-20"}, {"sat", "2026-12-26"},
        {"monday", "2026-12-21"}, {"27.12.", "2026-12-27"}, {"28.12.", "2025-12-28"}, {"1.1.", "2026-01-01"},
        {"29.2.", "2024-02-29"}, {"3.4.2020", "2020-04-03"}, {"2026-12-01", "2026-12-01"}, {"tomorrow", ""},
        {"9.15", ""}, {"9", ""}, {"", ""}, {"31.2.", ""}};
    for (size_t i = 0; i < ARRAY_LEN(PAST); i++) {
        *s = '\0';
        if (date_input_past(PAST[i].in, today, &d))
            date_fmt(s, d);
        CHECK(!strcmp(s, PAST[i].out), "%s gave %s", PAST[i].in, s);
    }
    static const struct { const char *in; int from, to; } SPAN[] = {{"9-10", 540, 600},
        {"9:00-10:15", 540, 615}, {"09.15-now", 555, -1}, {"22-24", 1320, 1440}, {"23-0:15", 1380, 15},
        {"9", -9, 0}, {"9-", -9, 0}, {"-9", -9, 0}, {"9-25", -9, 0}, {"9:60-10", -9, 0}, {"24-1", -9, 0},
        {"9:5-10", -9, 0}, {"2026-12-01", -9, 0}, {"", -9, 0}, {"9-10x", -9, 0}};
    for (size_t i = 0; i < ARRAY_LEN(SPAN); i++) {
        int from = 0, to = 0, ok = span_input(SPAN[i].in, &from, &to);
        CHECK(ok == (SPAN[i].from >= 0) && (!ok || (from == SPAN[i].from && to == SPAN[i].to)), "%s",
              SPAN[i].in);
    }
    static const struct { int y, m, d, week, year; } W[] = {{2026, 12, 27, 52, 2026},
        {2027, 1, 3, 53, 2026}, {2027, 1, 4, 1, 2027}, {2024, 12, 30, 1, 2025}, {2021, 1, 1, 53, 2020},
        {2026, 1, 1, 1, 2026}, {2028, 2, 29, 9, 2028}};
    for (size_t i = 0; i < ARRAY_LEN(W); i++)
        CHECK(week_iso(day_of(W[i].y, W[i].m, W[i].d), &y) == W[i].week && y == W[i].year, "%zu", i);

    static const struct { const char *in; int secs; } LEN[] = {
        {"45m", 2700}, {"3h", 10800}, {"1h30m", 5400}, {"1.5h", 5400}, {"2d", 54000}, {"0:45", 2700},
        {"1:30", 5400}, {"1d2h", 34200}, {"0m", 0}, {"", 0}, {"3", 0}, {"h", 0}, {"30m1h", 0},
        {"1h1h", 0}, {"1:60", 0}, {"-1h", 0}, {"1.h", 0}, {"999999999h", 0}, {"1h1:30", 0}};
    for (size_t i = 0; i < ARRAY_LEN(LEN); i++) {
        int64_t secs = 0;
        int     ok = len_parse(LEN[i].in, strlen(LEN[i].in), 27000, &secs);
        CHECK(ok == (LEN[i].secs > 0) && (!ok || secs == LEN[i].secs), "%s gave %lld", LEN[i].in,
              (long long)secs);
    }
    len_fmt(s, sizeof s, 5099);
    CHECK(!strcmp(s, "1:24"));
}

/* ------------------------------------------------------------------- tasks */

static void test_set(void)
{
    static const struct { const char *in, *key, *value, *out; } T[] = {
        {"---\ntitle: a\nstatus: doing\n---\nx\n", "status", "done", "---\ntitle: a\nstatus: done\n---\nx\n"},
        /* the comment, the odd field and the order stay */
        {"---\nzz: 1\nstatus:   doing   # why\ntitle: a\n---\n", "status", "done",
         "---\nzz: 1\nstatus: done   # why\ntitle: a\n---\n"},
        {"---\r\ntitle: a\r\nstatus: x\r\n---\r\nb\r\n", "status", "y",
         "---\r\ntitle: a\r\nstatus: y\r\n---\r\nb\r\n"},
        {"---\r\ntitle: a\r\n---\r\n", "due", "2026-12-30", "---\r\ntitle: a\r\ndue: 2026-12-30\r\n---\r\n"},
        {"---\ntitle: a\n---", "rank", "n", "---\ntitle: a\nrank: n\n---"},
        {"---\ntitle: a\ndone: 2026-01-01\n---\n", "done", "", "---\ntitle: a\ndone:\n---\n"},
        {"---\ntitle: a\ndone:\n---\n", "done", "2026-01-01", "---\ntitle: a\ndone: 2026-01-01\n---\n"},
        {"---\ntitle: a\n---\n", "done", "", "---\ntitle: a\n---\n"},
        {"---\ntitle: a\ntags:\n  - x\n  - y\nrank: n\n---\n", "tags", "[z]",
         "---\ntitle: a\ntags: [z]\nrank: n\n---\n"},
        {"---\ntitle: a\ntags: [x, \"y ] z\"] # c\n---\n", "tags", "[z]",
         "---\ntitle: a\ntags: [z] # c\n---\n"},
        {"---\ntitle: \"a # b\" # c\n---\n", "title", "d", "---\ntitle: d # c\n---\n"},
        {"\xef\xbb\xbf---\ntitle: a\n---\n", "title", "b", "\xef\xbb\xbf---\ntitle: b\n---\n"},
        {"---\ntitle: a\n---\nstatus: doing\n", "status", "x",
         "---\ntitle: a\nstatus: x\n---\nstatus: doing\n"},
        {"---\ntitle: a\ndue: # when?\n---\n", "due", "2026-01-01",
         "---\ntitle: a\ndue: 2026-01-01 # when?\n---\n"}};
    for (size_t i = 0; i < ARRAY_LEN(T); i++) {
        sbuf_t s = {0};
        CHECK(!task_set(&s, T[i].in, strlen(T[i].in), T[i].key, T[i].value));
        CHECK(s.p && !strcmp(s.p, T[i].out), "case %zu gave\n%s", i, s.p ? s.p : "");
        sb_free(&s);
    }
    sbuf_t s = {0};
    CHECK(task_set(&s, "title: a\n", 9, "title", "b") == -1);
    sb_free(&s);
}

static void test_task(void)
{
    task_t      t;
    const char *f = "---\ntitle: \"Mouse: \\\"lock\\\"\"\nstatus: doing\npriority: High\n"
                    "tags: [arena, '#in put', \"x\"]\ndue: 2026-12-30\nestimate: 1h30m\n"
                    "rank: naan\nuid: 9c1f02ab\n---\ntext\n- [x] a\n  - [ ] b\n1. [X] c\n- [y] d\n"
                    "```\n- [ ] no\n```\n- [ ]\n-[ ] e\n";
    task_parse(&t, f, strlen(f));
    CHECK(!t.err[0] && !t.warn[0], "%s %s", t.err, t.warn);
    CHECK(!strcmp(t.title, "Mouse: \"lock\"") && !strcmp(t.status, "doing") && t.prio == PRIO_HIGH);
    CHECK(t.ntags == 3 && !strcmp(t.tags[1], "in put") && !strcmp(t.uid, "9c1f02ab"));
    CHECK(t.due == day_of(2026, 12, 30) && t.created == NO_DAY && !strcmp(t.rank, "naan"));
    CHECK(t.checks == 4 && t.checked == 2, "%d %d", t.checks, t.checked);
    CHECK(!strncmp(f + t.body, "text", 4));
    task_free(&t);

    static const struct { const char *in, *err, *warn; } B[] = {
        {"", "begin", ""}, {"title: a\n", "begin", ""}, {"---\ntitle: a\n", "missing", ""},
        {"---\n---\n", "no title", ""}, {"---\ntitle:\n---\n", "empty", ""},
        {"---\ntitle: a\ntitle: b\n---\n", "twice", ""}, {"---\ntitle: |\n  a\n---\n", "title cannot", ""},
        {"---\ntitle: \"a\n---\n", "title cannot", ""}, {"---\ntitle: a\n<<<<<<< x\n---\n", "git", ""},
        {"---\ntitle: a\n---\n<<<<<<< x\na\n=======\nb\n>>>>>>> y\n", "git", ""},
        {"---\ntitle: a\ndue: soon\n---\n", "", "due"}, {"---\ntitle: a\nuid: X\n---\n", "", "uid"},
        {"---\ntitle: a\nrank: na\n---\n", "", "rank"}, {"---\ntitle: a\ntags: [x\n---\n", "", "tags"},
        {"---\ntitle: a\nwhat is this\n---\n", "", "line 3"},
        {"---\ntitle: a\naliases:\n  - x\n# c\n\n---\n", "", ""}};
    for (size_t i = 0; i < ARRAY_LEN(B); i++) {
        task_parse(&t, B[i].in, strlen(B[i].in));
        CHECK(*B[i].err ? strstr(t.err, B[i].err) != NULL : !t.err[0], "case %zu: %s", i, t.err);
        CHECK(*B[i].warn ? strstr(t.warn, B[i].warn) != NULL : !t.warn[0], "case %zu: %s", i, t.warn);
        task_free(&t);
    }
    task_parse(&t, "---\ntitle: a\0b\n---\n", 18);
    CHECK(t.err[0]);
    task_free(&t);

    /* Any title comes back as it was. */
    static const char *const TITLE[] = {"plain", "Ääkköset", "a: b", "a #b", "- x", "\"q\" \\ '", "[x]",
        "yes", "12", "x:", "#1", "'a'", "a 'b'", " lead", "trail ", "* a", "!x", "%", "@me", "a:b", "---"};
    for (size_t i = 0; i < ARRAY_LEN(TITLE); i++) {
        sbuf_t s = {0};
        sb_str(&s, "---\ntitle: ");
        task_quote(&s, TITLE[i]);
        sb_str(&s, "\n---\n");
        task_parse(&t, s.p, s.len);
        CHECK(!strcmp(t.title, TITLE[i]), "%s became %s", TITLE[i], t.title);
        task_free(&t);
        sb_free(&s);
    }
}

static void test_rank(void)
{
    enum { N = 60 };
    char r[N][RANK_MAX + 1], out[RANK_MAX + 1], x[RANK_MAX + 1];
    int  again = 0, wrong = 0;
    for (int i = 0; i < N; i++)
        rank_even(i, N, r[i]);
    for (int k = 0; k < 100000; k++) {
        /* Half of the moves go to the same few places, which is the worst case. */
        int from = rnd(N), to = rnd(2) ? rnd(N) : rnd(3);
        memmove(r[from], r[from + 1], (size_t)(N - 1 - from) * sizeof *r);
        if (rank_between(to ? r[to - 1] : NULL, to < N - 1 ? r[to] : NULL, out)) {
            again++;
            for (int i = 0; i < N; i++)
                rank_even(i, N, r[i]);
            continue;
        }
        memmove(r[to + 1], r[to], (size_t)(N - 1 - to) * sizeof *r);
        strcpy(r[to], out);
        wrong += !rank_valid(out);
        for (int i = 1; i < N; i++)
            wrong += strcmp(r[i - 1], r[i]) >= 0;
    }
    CHECK(!wrong, "%d", wrong);
    CHECK(again < 1000, "ranked again %d times", again);
    printf("ranks: 100000 moves, the column was ranked again %d times\n", again);
    /* 8000 tasks one after another do not make ranks longer. */
    rank_between(NULL, NULL, x);
    for (int i = 0; i < 8000; i++) {
        CHECK(!rank_between(x, NULL, out) && strcmp(x, out) < 0 && strlen(out) == 4);
        strcpy(x, out);
    }
    CHECK(rank_between("n", "n", out) == -1 && rank_between("o", "n", out) == -1);
    CHECK(!rank_between("m", "mab", out) && strcmp("m", out) < 0 && strcmp(out, "mab") < 0, "%s", out);
    for (int n = 1; n < 3000; n = n * 3 + 1)
        for (int i = 0; i < n; i++) {
            rank_even(i, n, out);
            CHECK(rank_valid(out) && (!i || strcmp(x, out) < 0));
            strcpy(x, out);
        }
}

/* --------------------------------------------------------------------- log */

typedef struct { int is, open, dropped; int64_t from, to; char note[8]; } model_t;
enum { IDS = 40, RECS = 300 };

static int same(const tlog_t *l, const model_t *m)
{
    int n = 0, seen = 0;
    for (int i = 0; i < IDS; i++)
        n += m[i].is;
    for (int i = 0; i < l->nentry; i++) {
        const entry_t *e = &l->entry[i];
        const model_t *x = &m[strtol(e->id, NULL, 16)];
        seen += x->is && x->dropped == e->dropped &&
                (e->dropped || (x->open == e->open && x->from == e->from.t &&
                                (e->open || x->to == e->to.t) && !strcmp(x->note, e->note)));
    }
    return n == l->nentry && seen == n;
}

static void test_log(void)
{
    static model_t m[RECS + 1][IDS];
    size_t         at[RECS + 1] = {0};
    sbuf_t         s = {0};
    tlog_t         l;
    sb_str(&s, "# dcboard time log 1 5e0b77d1\n");
    at[0] = s.len;
    for (int k = 1; k <= RECS; k++) {
        memcpy(m[k], m[k - 1], sizeof m[k]);
        int      i = rnd(IDS), kind = rnd(4);
        model_t *x = &m[k][i];
        int64_t  from = 1766000000 + rnd(1000000), to = from + rnd(20000) - 2000;
        rec_t    r = {.kind = kind, .at = {from, 7200}, .from = {from, 7200}, .to = {to, 10800}};
        snprintf(r.id, sizeof r.id, "%08x", (unsigned)i);
        strcpy(r.task.key, "SPARK-42");
        strcpy(r.task.uid, rnd(2) ? "9c1f02ab" : "");
        r.note = "a  b";
        r.nnote = rnd(2) ? 4 : 0;
        rec_fmt(&s, &r);
        at[k] = s.len;
        int note = kind == R_START || kind == R_SET;
        if (kind == R_START && !x->is)
            *x = (model_t){.is = 1, .open = 1, .from = from};
        else if (kind == R_STOP && x->is && !x->dropped && to >= x->from)
            x->open = 0, x->to = to, note = 0;
        else if (kind == R_SET && to >= from)
            *x = (model_t){.is = 1, .from = from, .to = to};
        else if (kind == R_DROP && x->is && !x->dropped)
            x->dropped = 1, note = 0;
        else
            note = 0;
        if (note)
            strcpy(x->note, r.nnote ? "a  b" : "");
    }
    /* Cut at every byte: what was whole before the cut is all there. */
    int wrong = 0, k = 0;
    for (size_t n = at[0]; n <= s.len; n++) {
        while (k < RECS && at[k + 1] <= n)
            k++;
        tlog_parse(&l, s.p, n);
        wrong += !same(&l, m[k]);
        tlog_free(&l);
    }
    CHECK(!wrong, "%d", wrong);
    tlog_parse(&l, s.p, s.len);
    CHECK(l.version == 1 && !strcmp(l.id, "5e0b77d1"));
    tlog_free(&l);
    sb_free(&s);

    rec_t r;
    static const char *const BAD[] = {"2026-12-23T09:12:05+02:00", "2026-12-23T09:12:05+02:00 walk x",
        "2026-12-23T09:12:05+02:00 stop 7f3a91c2", "2026-12-23T09:12:05+02:00 drop 7f3a91c2 x",
        "2026-12-23T09:12:05+02:00 start 7f3a91c2 2026-12-23T09:12:05+02:00 ../../x",
        "2026-12-23T09:12:05+02:00 move SPARK-1 doing", "2026-12-23T09:12:05+02:00 move SPARK-1 a b c",
        "2026-12-23T09:12:05+02:00 move SPARK-01 a b", "2026-12-23T09:12:05+02:00  drop 7f3a91c2"};
    for (size_t i = 0; i < ARRAY_LEN(BAD); i++)
        CHECK(rec_parse(BAD[i], strlen(BAD[i]), &r) == -1, "%s", BAD[i]);
    CHECK(rec_parse("", 0, &r) == 0 && rec_parse("# x", 3, &r) == 0);
}

static void test_away(void)
{
    sense_t a = {.wall = 100000, .awake = 5000, .key = 99990, .btime = 90000, .boot = "one", .restarts = 1}, b = a;
    gap_t   g = {0};
#define LATER(w, k, aw) (b = a, b.wall += (w), b.key += (k), b.awake += (aw))
    LATER(60, 60, 60);
    CHECK(!away_look(&a, &b, 1800, &g));
    LATER(1790, 1799, 1790);
    CHECK(!away_look(&a, &b, 1800, &g));
    LATER(1800, 1800, 1800);
    CHECK(away_look(&a, &b, 1800, &g) && g.kind == GAP_AWAY && g.from == 99990 && g.to == 101790);
    CHECK(!away_look(&a, &b, 0, &g)); /* away = 0 */
    LATER(7200, 0, 7200); /* nobody has come back yet */
    CHECK(!away_look(&a, &b, 1800, &g));
    LATER(360, 0, 60); /* 5 minutes of sleep, and less */
    CHECK(away_look(&a, &b, 0, &g) && g.kind == GAP_SLEPT && g.from == 100000 && g.to == 100300);
    LATER(359, 0, 60);
    CHECK(!away_look(&a, &b, 0, &g));
    LATER(9000, 9000, 60); /* both: from the last key */
    CHECK(away_look(&a, &b, 1800, &g) && g.kind == GAP_AWAY && g.from == 99990 && g.to == 108990);
    LATER(-9000, 0, 60); /* the time of day was set back */
    CHECK(!away_look(&a, &b, 1800, &g));
    b = a;
    b.key = 0; /* no terminal can be seen */
    CHECK(!away_look(&a, &b, 1800, &g) && !away_look(&b, &a, 1800, &g));

    LATER(9000, 0, 9000);
    CHECK(!away_since(&a, &b, &g));
    LATER(9000, 0, 8000);
    CHECK(away_since(&a, &b, &g) && g.kind == GAP_SLEPT_SOME && g.secs == 1000);
    strcpy(b.boot, "two");
    b.btime = 104000;
    CHECK(away_since(&a, &b, &g) && g.kind == GAP_OFF && g.secs == 104000);
    b.restarts = 0;
    CHECK(!away_since(&a, &b, &g));
    b.restarts = 1;
    b.btime = 100200; /* it was started again at once */
    CHECK(!away_since(&a, &b, &g));
    a.wall = 0; /* a file of an older version */
    CHECK(!away_since(&a, &b, &g));

    CHECK(!away_long(1000, 1000, 36999, 36000, &g));
    CHECK(away_long(1000, 1000, 37000, 36000, &g) && g.kind == GAP_LONG && g.secs == 36000);
    CHECK(!away_long(1000, 37000, 90000, 36000, &g)); /* asked already */
    CHECK(!away_long(1000, 1000, 90000, 0, &g));
    sense(&a);
    CHECK(a.wall > 1700000000 && a.awake > 0 && a.boot[0] && a.btime > 1000000000);
}

int main(void)
{
    test_away();
    test_when();
    test_set();
    test_task();
    test_rank();
    test_log();
    printf("unit: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail != 0;
}
