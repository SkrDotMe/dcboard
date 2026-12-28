/* watch.c - inotify on folders, so that a file replaced by rename is seen too */
#include "watch.h"

#include <stdio.h>
#include <string.h>
#include <sys/inotify.h>
#include <unistd.h>

#include "me.h"

#define WHAT (IN_CLOSE_WRITE | IN_MOVED_TO | IN_MOVED_FROM | IN_DELETE | IN_CREATE | IN_ONLYDIR)

int watch_board(int fd, const board_t *b)
{
    char path[4200];
    int  ok = 1;
    if (fd < 0)
        fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (fd < 0)
        return -1;
    static const char *const DIR[] = {"", "/projects", "/time"};
    for (size_t i = 0; i < ARRAY_LEN(DIR); i++) {
        snprintf(path, sizeof path, "%s%s", b->dir, DIR[i]);
        inotify_add_watch(fd, path, WHAT); /* time may not be there yet */
    }
    for (int i = 0; i < b->nprj; i++) {
        snprintf(path, sizeof path, "%s/projects/%s", b->dir, b->prj[i].key);
        ok &= inotify_add_watch(fd, path, WHAT) >= 0;
    }
    int state = me_state(0); /* the clock can change on another board */
    if (state >= 0) {
        snprintf(path, sizeof path, "/proc/self/fd/%d", state);
        inotify_add_watch(fd, path, WHAT);
        close(state);
    }
    if (ok)
        return fd;
    close(fd);
    return -1;
}

int watch_read(int fd)
{
    char    buf[16384] __attribute__((aligned(__alignof__(struct inotify_event))));
    ssize_t n;
    int     yes = 0;
    while (fd >= 0 && (n = read(fd, buf, sizeof buf)) > 0)
        for (char *p = buf; p < buf + n;) {
            const struct inotify_event *e = (const struct inotify_event *)p;
            /* .lock and the files that are being written begin with a dot. */
            yes |= (e->mask & IN_Q_OVERFLOW) || (e->len && e->name[0] != '.' && strcmp(e->name, "logs"));
            p += sizeof *e + e->len;
        }
    return yes;
}
