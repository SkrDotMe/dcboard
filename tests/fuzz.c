/* fuzz.c - broken files into the parsers, with the sanitizers on
 * usage: fuzz [seconds [seed]] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "task.h"
#include "tlog.h"

static uint64_t g_seed;
static size_t rnd(size_t n)
{
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 7;
    g_seed ^= g_seed << 17;
    return n ? (size_t)(g_seed % n) : 0;
}

static const char *const SEED[] = {
    "---\ntitle: Mouse lock\nstatus: doing\npriority: high\ntags: [arena, \"in put\"]\ndue: 2026-12-30\n"
    "estimate: 3h\ncreated: 2026-12-21\ndone:\nrank: naan\nuid: 9c1f02ab\n---\ntext\n- [x] a\n- [ ] b\n",
    "---\r\ntitle: 'it''s' # c\r\ntags:\r\n  - a\r\n  - \"b\"\r\nzz: {a: b}\r\n---\r\n```\r\n- [ ] x\r\n```\r\n",
    "# dcboard time log 1 5e0b77d1\n"
    "2026-12-23T09:12:05+02:00 start 7f3a91c2 2026-12-23T09:12:05+02:00 SPARK-42/9c1f02ab\n"
    "2026-12-23T10:32:10+02:00 stop 7f3a91c2 2026-12-23T10:32:10+02:00\n"
    "2026-12-23T10:40:00+02:00 set 7f3a91c2 2026-12-23T09:12:05+02:00 2026-12-23T10:15:00+02:00 SPARK-42 n\n"
    "2026-12-23T11:02:31+02:00 drop 7f3a91c2\n2026-12-23T11:05:00+02:00 move SPARK-42/9c1f02ab doing review\n"};
static const char *const PIECE[] = {"---\n", "\n", "\r\n", "\"", "'", "[", "]", ",", " #", ": ", "- ", "\\",
    "title: ", "tags: ", "rank: ", "\xff", "\xc3", "```\n", "- [ ] ", "<<<<<<< ", ">>>>>>> ", "|", "\t",
    "\xef\xbb\xbf", "SPARK-1", "2026-12-23T09:12:05+02:00 "};
static const char *const SET[][2] = {{"title", "new"}, {"status", "done"}, {"priority", "low"},
    {"tags", "[z]"}, {"due", "2027-01-01"}, {"estimate", "5m"}, {"done", "2027-01-02"}, {"done", ""},
    {"rank", "zzzn"}, {"uid", "00000001"}};

static void die(const char *what, const char *p, size_t n)
{
    printf("fuzz: %s with\n<<<", what);
    fwrite(p, 1, n, stdout);
    puts(">>>");
    exit(1);
}

int main(int argc, char **argv)
{
    int  secs = argc > 1 ? atoi(argv[1]) : 10;
    long rounds = 0, valid = 0;
    g_seed = argc > 2 ? strtoull(argv[2], NULL, 10) : (uint64_t)time(NULL);
    g_seed += !g_seed;
    printf("fuzz: %d s, seed %llu\n", secs, (unsigned long long)g_seed);
    for (time_t end = time(NULL) + secs; time(NULL) < end; rounds++) {
        sbuf_t s = {0};
        sb_str(&s, SEED[rnd(ARRAY_LEN(SEED))]);
        for (size_t k = rnd(5); k; k--) {
            size_t at = rnd(s.len + 1), cut = rnd(4) ? 0 : rnd(s.len - at + 1);
            sbuf_t t = {0};
            sb_put(&t, s.p, at);
            if (rnd(3))
                sb_str(&t, PIECE[rnd(ARRAY_LEN(PIECE))]);
            sb_put(&t, s.p + at + cut, s.len - at - cut);
            if (t.len && !rnd(4))
                t.p[rnd(t.len)] = (char)rnd(256);
            sb_free(&s);
            s = t;
        }
        /* An exact copy, so that reading past the end is seen. */
        char *p = malloc(s.len ? s.len : 1);
        memcpy(p, s.p, s.len);
        tlog_t l;
        tlog_parse(&l, p, s.len);
        tlog_free(&l);
        task_t a, b;
        task_parse(&a, p, s.len);
        if (!a.err[0]) {
            const char *const *set = SET[rnd(ARRAY_LEN(SET))];
            sbuf_t             o = {0};
            valid++;
            if (task_set(&o, p, s.len, set[0], set[1]))
                die("a good file was not changed", p, s.len);
            task_parse(&b, o.p, o.len);
            if (b.err[0])
                die("a change broke the file", p, s.len);
            int ok = s.len - a.body == o.len - b.body && !memcmp(p + a.body, o.p + b.body, s.len - a.body);
            ok = ok && !strcmp(strcmp(set[0], "title") ? a.title : "new", b.title);
            ok = ok && !strcmp(strcmp(set[0], "status") ? a.status : "done", b.status);
            ok = ok && !strcmp(strcmp(set[0], "rank") ? a.rank : "zzzn", b.rank);
            ok = ok && !strcmp(strcmp(set[0], "uid") ? a.uid : "00000001", b.uid);
            ok = ok && (strcmp(set[0], "tags") ? a.ntags : 1) == b.ntags;
            ok = ok && (strcmp(set[0], "due") ? a.due == b.due : b.due != a.due || b.due > 0);
            if (!ok)
                die("a change did more than it should", p, s.len);
            task_free(&b);
            sb_free(&o);
        }
        task_free(&a);
        free(p);
        sb_free(&s);
    }
    printf("fuzz: %ld files, %ld of them good tasks\n", rounds, valid);
    return 0;
}
