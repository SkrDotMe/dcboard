/* me.c - settings, and the log of this machine */
#pragma GCC optimize("Os") /* it runs once for a command */

#include "me.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "dckit.h"

static int yes(const char *v) { return strcasecmp(v, "no") && strcasecmp(v, "off") && strcmp(v, "0"); }

void me_load(me_t *m)
{
    char    v[64];
    int64_t secs;
    *m = (me_t){.day_secs = 27000, .done_days = 14, .auto_clock = 1, .mouse = -1, .day_start = 240,
                .away = 1800, .long_entry = 36000};
    dk_own_path(m->config, sizeof m->config, "dcboard");
    if (!m->config[0])
        return;
    dk_get(m->config, "board", m->board, sizeof m->board);
    dk_get(m->config, "log", m->log, sizeof m->log);
    dk_get(m->config, "editor", m->editor, sizeof m->editor);
    if (dk_get(m->config, "day_hours", v, sizeof v - 1)) {
        strcat(v, "h");
        if (len_parse(v, strlen(v), 0, &secs) && secs <= 86400)
            m->day_secs = (int)secs;
    }
    if (dk_get(m->config, "done_days", v, sizeof v) && atoi(v) > 0)
        m->done_days = atoi(v);
    if (dk_get(m->config, "auto_clock", v, sizeof v))
        m->auto_clock = yes(v);
    if (dk_get(m->config, "mouse", v, sizeof v))
        m->mouse = yes(v);
    int min;
    if (dk_get(m->config, "day_start", v, sizeof v) && clock_input(v, strlen(v), &min) && min < 720)
        m->day_start = min;
    /* What is not a number is as if it was not there, but 0 is an answer. */
    if (dk_get(m->config, "away", v, sizeof v) && v[0] >= '0' && v[0] <= '9' && atoi(v) <= 1440)
        m->away = atoi(v) * 60;
    if (dk_get(m->config, "long_entry", v, sizeof v) && v[0] >= '0' && v[0] <= '9' && atoi(v) <= 1000)
        m->long_entry = atoi(v) * 3600;
}

/* $VAR/dcboard or ~/fallback/dcboard. 0 if there is no home. */
static int xdg(char *out, size_t size, const char *var, const char *fallback)
{
    const char *x = getenv(var), *home = getenv("HOME");
    int         n = x && x[0] == '/'         ? snprintf(out, size, "%s/dcboard", x)
                  : home && home[0] == '/' ? snprintf(out, size, "%s/%s/dcboard", home, fallback)
                                             : -1;
    return n > 0 && (size_t)n < size;
}

int me_board(const me_t *m, const char *option, char *out, size_t size)
{
    char        cwd[PATH_MAX];
    const char *env = getenv("DCBOARD_DIR"), *home = getenv("HOME");
    if (option || (env && *env)) {
        snprintf(out, size, "%s", option ? option : env);
        return 1;
    }
    for (int more = getcwd(cwd, sizeof cwd - 12) != NULL; more;) {
        size_t n = strlen(cwd);
        strcpy(cwd + n, n > 1 ? "/.dcboard" : ".dcboard");
        if (!access(cwd, F_OK)) {
            snprintf(out, size, "%s", cwd);
            return 1;
        }
        cwd[n] = '\0';
        char *slash = strrchr(cwd, '/');
        more = slash && n > 1;
        if (more)
            slash[slash == cwd] = '\0';
    }
    if (m->board[0]) {
        int n = m->board[0] == '~' && m->board[1] == '/' && home
                    ? snprintf(out, size, "%s%s", home, m->board + 1)
                    : snprintf(out, size, "%s", m->board);
        return n > 0 && (size_t)n < size ? 1 : -1;
    }
    return xdg(out, size, "XDG_DATA_HOME", ".local/share") ? 0 : -1;
}

int me_state(int make)
{
    char dir[PATH_MAX];
    if (!xdg(dir, sizeof dir, "XDG_STATE_HOME", ".local/state")) {
        errno = ENOENT;
        return -1;
    }
    if (make && mkdir_all(dir))
        return -1;
    return open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
}

int me_own(const board_t *b)
{
    sbuf_t ids = {0};
    size_t pos = 0, a, e;
    int    own = -1, state = me_state(0);
    if (state < 0)
        return -1;
    if (!store_read(state, "logs", 1 << 20, &ids, NULL))
        while (own < 0 && next_line(ids.p, ids.len, &pos, &a, &e))
            for (int w = 0; w < b->nwho; w++)
                if (b->who[w].l.version == TLOG_VERSION && e - a == 8 &&
                    !memcmp(ids.p + a, b->who[w].l.id, 8))
                    own = w;
    sb_free(&ids);
    close(state);
    return own;
}

int me_log(const me_t *m, const board_t *b, char *out, size_t size)
{
    char   base[128], id[9], line[16];
    sbuf_t head = {0};
    int    r = -1, own = me_own(b);
    if (own >= 0) { /* it is known by its id, so the file can be renamed */
        snprintf(out, size, "time/%s.log", b->who[own].name);
        return 0;
    }
    if (m->log[0])
        snprintf(base, sizeof base, "%s", m->log);
    else {
        char                 host[64] = "";
        const struct passwd *pw = getpwuid(getuid());
        const char          *user = pw ? pw->pw_name : getenv("USER");
        gethostname(host, sizeof host - 1);
        snprintf(base, sizeof base, "%.60s-%.60s", user && *user ? user : "user", *host ? host : "host");
    }
    for (char *s = base; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') ||
              *s == '-' || *s == '_' || (*s == '.' && s != base)))
            *s = '_';
    int state = me_state(1);
    if (state < 0)
        return -1;
    /* A part of the id is in the name: two machines can have the same name, and
     * their logs meet in git. The id is written down before the log is made,
     * because a log that nobody owns would be of no use. */
    random_id(id);
    snprintf(out, size, "time/%s-%.4s.log", base, id);
    snprintf(line, sizeof line, "%s\n", id);
    if (!store_mkdir(b->fd, "time") &&
        (!store_append(state, "logs", line, 9) ||
         (errno == ENOENT && !store_create(state, "logs", line, 9)))) {
        sb_fmt(&head, "# dcboard time log %d %s\n", TLOG_VERSION, id);
        r = store_create(b->fd, out, head.p, head.len);
    }
    int e = errno;
    sb_free(&head);
    close(state);
    errno = e;
    return r;
}

int me_lock(const char *dir, int clock, int lock[2], char *msg, size_t size)
{
    lock[0] = lock[1] = -1;
    if (clock) {
        int state = me_state(1);
        lock[0] = state < 0 ? -1 : store_lock(state);
        int e = errno;
        if (state >= 0)
            close(state);
        if (lock[0] < 0) {
            snprintf(msg, size, "~/.local/state/dcboard: %s",
                     e == EWOULDBLOCK ? "another dcboard keeps it locked" : strerror(e));
            return -1;
        }
    }
    int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return 0; /* reading it tells what is wrong */
    lock[1] = store_lock(fd);
    int e = errno;
    if (lock[1] >= 0 && store_create(fd, ".gitignore", ".lock\n.*.tmp\n", 13) && errno != EEXIST) {
        e = errno;
        store_unlock(lock[1]);
        lock[1] = -1;
    }
    close(fd);
    if (lock[1] >= 0)
        return 0;
    snprintf(msg, size, "%s: %s", dir,
             e == EWOULDBLOCK ? "another dcboard keeps it locked" : strerror(e));
    me_unlock(lock);
    return -1;
}

void me_unlock(int lock[2])
{
    store_unlock(lock[1]);
    store_unlock(lock[0]);
    lock[0] = lock[1] = -1;
}
