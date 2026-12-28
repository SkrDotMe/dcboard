/* store.c - reading and writing files
 *
 * A file is replaced in one step or not at all. Writers hold the lock of the
 * board; editors and git do not know it, so the file is compared once more just
 * before it is replaced. */
#include "store.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE 1
#endif

/* For the tests: the program dies, or the disk is full, at the n:th step. */
#ifdef DCB_TEST
static int fault(void)
{
    static int  step;
    const char *die = getenv("DCB_CRASH"), *full = getenv("DCB_FULL");
    step++;
    if (die && atoi(die) == step)
        _exit(137);
    return full && atoi(full) == step;
}
#else
#define fault() 0
#endif

static int write_all(int fd, const char *p, size_t n)
{
    int full = fault();
    if (full)
        n /= 2;
    while (n) {
        ssize_t r = write(fd, p, n);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        p += r;
        n -= (size_t)r;
    }
    if (full) {
        errno = ENOSPC;
        return -1;
    }
    return 0;
}

static int sync_fd(int fd)
{
    if (fault()) {
        errno = EIO;
        return -1;
    }
    return fsync(fd);
}

/* The directory of a path, so that a rename in it is on the disk too. Some
 * file systems cannot do this, and nothing is lost by trying. */
static void sync_parent(int dir, const char *path)
{
    char        up[PATH_MAX];
    const char *slash = strrchr(path, '/');
    snprintf(up, sizeof up, "%.*s", slash ? (int)(slash - path) : 1, slash ? path : ".");
    int fd = openat(dir, up, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd >= 0) {
        fsync(fd);
        close(fd);
    }
}

static void identify(const struct stat *st, ident_t *id)
{
    *id = (ident_t){st->st_dev, st->st_ino, st->st_size, st->st_mtim, st->st_mode & 07777};
}

int store_read(int dir, const char *path, size_t max, sbuf_t *out, ident_t *id)
{
    struct stat st;
    out->len = 0;
    sb_put(out, "", 0);
    /* O_NONBLOCK: a FIFO in place of a file must not stop the program */
    int fd = openat(dir, path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0)
        return -1;
    if (fstat(fd, &st))
        goto fail;
    if (!S_ISREG(st.st_mode)) {
        errno = S_ISDIR(st.st_mode) ? EISDIR : EINVAL;
        goto fail;
    }
    for (;;) {
        char    buf[65536];
        ssize_t r = read(fd, buf, sizeof buf);
        if (r < 0 && errno == EINTR)
            continue;
        if (r < 0)
            goto fail;
        if (!r)
            break;
        if (out->len + (size_t)r > max) {
            errno = EFBIG;
            goto fail;
        }
        sb_put(out, buf, (size_t)r);
    }
    if (id)
        identify(&st, id);
    close(fd);
    return 0;
fail:;
    int e = errno;
    close(fd);
    errno = e;
    return -1;
}

/* Writes the bytes to a new file beside path, and its name to tmp. */
static int write_beside(int dir, const char *path, char *tmp, size_t size, mode_t mode,
                        const char *p, size_t n)
{
    char        id[9];
    const char *slash = strrchr(path, '/'), *name = slash ? slash + 1 : path;
    random_id(id);
    if (snprintf(tmp, size, "%.*s.%s.%s.tmp", (int)(name - path), path, name, id) >= (int)size) {
        errno = ENAMETOOLONG;
        return -1;
    }
    int fd = openat(dir, tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return -1;
    int bad = write_all(fd, p, n) || (mode != 0600 && fchmod(fd, mode)) || sync_fd(fd);
    int e = errno;
    if (close(fd) && !bad) {
        bad = 1;
        e = errno;
    }
    if (bad) {
        unlinkat(dir, tmp, 0);
        errno = e;
        return -1;
    }
    return 0;
}

int store_replace(int dir, const char *path, const ident_t *id, const char *old, size_t nold,
                  const char *p, size_t n)
{
    char        tmp[PATH_MAX];
    struct stat st;
    ident_t     now;
    if (write_beside(dir, path, tmp, sizeof tmp, id->mode, p, n))
        return -1;
    int e = 0;
    if (fault())
        e = EIO;
    else if (fstatat(dir, path, &st, AT_SYMLINK_NOFOLLOW))
        e = errno == ENOENT ? EAGAIN : errno;
    else {
        identify(&st, &now);
        if (now.dev != id->dev || now.ino != id->ino || now.size != id->size ||
            now.mtime.tv_sec != id->mtime.tv_sec || now.mtime.tv_nsec != id->mtime.tv_nsec) {
            /* Only touched, or really another one? */
            sbuf_t b = {0};
            if (store_read(dir, path, nold, &b, NULL) || b.len != nold || memcmp(b.p, old, nold))
                e = EAGAIN;
            sb_free(&b);
        }
    }
    if (!e && renameat(dir, tmp, dir, path))
        e = errno;
    if (e) {
        unlinkat(dir, tmp, 0);
        errno = e;
        return -1;
    }
    (void)fault();
    sync_parent(dir, path);
    return 0;
}

int store_create(int dir, const char *path, const char *p, size_t n)
{
    char tmp[PATH_MAX];
    if (write_beside(dir, path, tmp, sizeof tmp, 0600, p, n))
        return -1;
    int bad = fault() ? (errno = EIO, -1) : renameat2(dir, tmp, dir, path, RENAME_NOREPLACE);
    if (bad && (errno == EINVAL || errno == ENOSYS || errno == ENOTSUP)) {
        /* Some file systems cannot do it. The name is taken first, then. */
        int fd = openat(dir, path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd >= 0) {
            close(fd);
            bad = renameat(dir, tmp, dir, path);
        }
    }
    if (bad) {
        int e = errno;
        unlinkat(dir, tmp, 0);
        errno = e;
        return -1;
    }
    (void)fault();
    sync_parent(dir, path);
    return 0;
}

int store_put(int dir, const char *path, const char *p, size_t n)
{
    char tmp[PATH_MAX];
    if (write_beside(dir, path, tmp, sizeof tmp, 0600, p, n))
        return -1;
    if (fault() ? (errno = EIO, -1) : renameat(dir, tmp, dir, path)) {
        int e = errno;
        unlinkat(dir, tmp, 0);
        errno = e;
        return -1;
    }
    sync_parent(dir, path);
    return 0;
}

int store_move(int dir, const char *from, const char *to)
{
    if (fault()) {
        errno = EIO;
        return -1;
    }
    int bad = renameat2(dir, from, dir, to, RENAME_NOREPLACE);
    if (bad && (errno == EINVAL || errno == ENOSYS || errno == ENOTSUP)) {
        int fd = openat(dir, to, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0)
            return -1;
        close(fd);
        bad = renameat(dir, from, dir, to);
    }
    if (bad)
        return -1;
    sync_parent(dir, to);
    sync_parent(dir, from);
    return 0;
}

int store_remove(int dir, const char *path)
{
    if (fault()) {
        errno = EIO;
        return -1;
    }
    return unlinkat(dir, path, 0) && errno != ENOENT ? -1 : 0;
}

int store_append(int dir, const char *path, const char *p, size_t n)
{
    struct stat st;
    char        last = '\n';
    int         fd = openat(dir, path, O_RDWR | O_APPEND | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return -1;
    int bad = fstat(fd, &st) || (st.st_size && pread(fd, &last, 1, st.st_size - 1) != 1);
    if (!bad) {
        sbuf_t b = {0};
        if (last != '\n') /* a line that was not finished stays alone */
            sb_put(&b, "\n", 1);
        sb_put(&b, p, n);
        bad = write_all(fd, b.p, b.len);
        if (bad) { /* the lock is held, so all after the old end is ours */
            int e = errno;
            if (ftruncate(fd, st.st_size))
                e = errno;
            errno = e;
        }
        sb_free(&b);
        bad = bad || sync_fd(fd);
    }
    int e = errno;
    close(fd);
    errno = e;
    return bad ? -1 : 0;
}

int store_mkdir(int dir, const char *path)
{
    struct stat st;
    if (!mkdirat(dir, path, 0700)) {
        sync_parent(dir, path);
        return 0;
    }
    if (errno == EEXIST && !fstatat(dir, path, &st, AT_SYMLINK_NOFOLLOW) && !S_ISDIR(st.st_mode))
        errno = ENOTDIR;
    else if (errno == EEXIST)
        return 0;
    return -1;
}

int store_lock(int dir)
{
    int fd = openat(dir, ".lock", O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return -1;
    for (int i = 0; flock(fd, LOCK_EX | LOCK_NB); i++) {
        if ((errno != EWOULDBLOCK && errno != EINTR) || i == 200) {
            int e = errno;
            close(fd);
            errno = e;
            return -1;
        }
        nanosleep(&(struct timespec){0, 10000000}, NULL);
    }
    return fd;
}

void store_unlock(int fd)
{
    if (fd >= 0)
        close(fd);
}

int mkdir_all(const char *path)
{
    char p[PATH_MAX];
    if (snprintf(p, sizeof p, "%s", path) >= (int)sizeof p) {
        errno = ENAMETOOLONG;
        return -1;
    }
    for (char *s = p + 1;; s++) {
        if (*s && *s != '/')
            continue;
        char c = *s;
        *s = '\0';
        if (mkdir(p, 0700) && errno != EEXIST && access(p, F_OK))
            return -1;
        *s = c;
        if (!c)
            return 0;
    }
}

void random_id(char out[9])
{
    uint32_t v;
    if (getrandom(&v, sizeof v, 0) != sizeof v) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        v = (uint32_t)ts.tv_nsec * 2654435761u ^ (uint32_t)ts.tv_sec ^ (uint32_t)getpid() << 16;
    }
    snprintf(out, 9, "%08x", v);
}
