/* store.h - the only module that writes to a board (DESIGN.md, chapter 7) */
#ifndef DCB_STORE_H
#define DCB_STORE_H

#include <stdint.h>
#include <sys/types.h>
#include <time.h>

#include "util.h"

/* What a file was when it was read. */
typedef struct {
    dev_t           dev;
    ino_t           ino;
    off_t           size;
    struct timespec mtime;
    mode_t          mode;
} ident_t;

/* Paths are relative to dir, a descriptor of the board. No symbolic link is
 * followed at the end of a path. These return 0, or -1 and errno. */
int store_read(int dir, const char *path, size_t max, sbuf_t *out, ident_t *id);

/* Replaces the file, if it is still what was read: old and nold are its bytes
 * then. EAGAIN means that somebody has changed it. */
int store_replace(int dir, const char *path, const ident_t *id, const char *old, size_t nold,
                  const char *p, size_t n);
int store_create(int dir, const char *path, const char *p, size_t n); /* EEXIST if it is there */
int store_append(int dir, const char *path, const char *p, size_t n);
int store_put(int dir, const char *path, const char *p, size_t n); /* whatever is there now */
int store_move(int dir, const char *from, const char *to); /* EEXIST if to is there */
int store_remove(int dir, const char *path); /* it need not be there */
int store_mkdir(int dir, const char *path); /* 0700; it may be there already */

/* The lock of the board. Waits for at most 2 s, and then fails with EWOULDBLOCK. */
int  store_lock(int dir);
void store_unlock(int fd);

int  mkdir_all(const char *path); /* with the ones above it */
void random_id(char out[9]);

#endif
