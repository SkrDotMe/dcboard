/* away.c - was the user there, and was the machine awake?
 *
 * Only signs that cost nothing are read: the clocks of the kernel, and when the
 * user's terminals were last read. Reading them again and comparing is all there is. */
#pragma GCC optimize("Os") /* it runs once for a command */

#include "away.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SLEPT 300 /* a shorter sleep is not worth a question */

static int first_line(const char *path, char *out, size_t size)
{
    FILE *f = fopen(path, "re");
    int   ok = f && fgets(out, (int)size, f);
    out[ok ? strcspn(out, "\n") : 0] = '\0';
    if (f)
        fclose(f);
    return ok;
}

static void newest(const char *dir, const char *prefix, int64_t now, int64_t *t)
{
    DIR           *d = opendir(dir);
    struct dirent *e;
    struct stat    st;
    size_t         n = strlen(prefix);
    while (d && (e = readdir(d)))
        if (!strncmp(e->d_name, prefix, n) && e->d_name[n] >= '0' && e->d_name[n] <= '9' &&
            !fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) && S_ISCHR(st.st_mode) &&
            st.st_uid == getuid() && st.st_atime > *t && st.st_atime <= now + 8)
            *t = st.st_atime;
    if (d)
        closedir(d);
}

void sense(sense_t *s)
{
    struct timespec ts = {0};
    char            line[256];
    *s = (sense_t){.wall = (int64_t)time(NULL), .restarts = 1};
#ifdef DCB_TEST
    const char *path = getenv("DCB_SENSE"), *t = getenv("DCB_NOW");
    if (path && first_line(path, line, sizeof line)) { /* wall awake key btime boot */
        long long v[4];
        if (sscanf(line, "%lld %lld %lld %lld %39s", &v[0], &v[1], &v[2], &v[3], s->boot) == 5) {
            s->wall = v[0];
            s->awake = v[1];
            s->key = v[2];
            s->btime = v[3];
            return;
        }
    }
    if (t)
        s->wall = atoll(t);
#endif
    clock_gettime(CLOCK_MONOTONIC, &ts);
    s->awake = ts.tv_sec;
    first_line("/proc/sys/kernel/random/boot_id", line, sizeof line);
    snprintf(s->boot, sizeof s->boot, "%.39s", line);
    /* WSL turns its machine off when its last window is closed, and Windows goes on. */
    if (first_line("/proc/sys/kernel/osrelease", line, sizeof line))
        s->restarts = !strstr(line, "microsoft") && !strstr(line, "Microsoft");
    FILE *f = fopen("/proc/stat", "re");
    while (f && fgets(line, sizeof line, f))
        if (!strncmp(line, "btime ", 6))
            s->btime = atoll(line + 6);
    if (f)
        fclose(f);
    newest("/dev/pts", "", s->wall, &s->key);
    newest("/dev", "tty", s->wall, &s->key);
}

/* How much the machine slept between two moments. The time of day goes on also where
 * the kernel does not know about it, as in a virtual machine whose host sleeps. */
static int64_t slept(const sense_t *was, const sense_t *is)
{
    return (is->wall - was->wall) - (is->awake - was->awake);
}

int away_look(const sense_t *was, const sense_t *is, int64_t limit, gap_t *g)
{
    int64_t n = slept(was, is);
    int     quiet = limit && was->key && is->key - was->key >= limit, sleep = n >= SLEPT;
    if (!quiet && !sleep)
        return 0;
    g->kind = quiet ? GAP_AWAY : GAP_SLEPT;
    g->from = quiet ? was->key : was->wall;
    g->to = quiet ? is->key : was->wall + n;
    if (quiet && sleep && was->wall + n > g->to)
        g->to = was->wall + n;
    if (g->to > is->wall)
        g->to = is->wall;
    return g->to > g->from;
}

int away_since(const sense_t *seen, const sense_t *is, gap_t *g)
{
    if (!seen->wall || !seen->boot[0] || !is->boot[0])
        return 0;
    if (strcmp(seen->boot, is->boot)) {
        g->kind = GAP_OFF;
        g->secs = is->btime;
        return is->restarts && is->btime - seen->wall >= SLEPT;
    }
    g->kind = GAP_SLEPT_SOME;
    g->secs = slept(seen, is);
    return g->secs >= SLEPT;
}

int away_long(int64_t from, int64_t seen, int64_t now, int64_t limit, gap_t *g)
{
    g->kind = GAP_LONG;
    g->secs = now - from;
    return limit && now - from >= limit && seen - from < limit;
}
