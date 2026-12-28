/* watch.h - tells when somebody else changes the board */
#ifndef DCB_WATCH_H
#define DCB_WATCH_H

#include "board.h"

/* Watches the folders of a board and the file now. Can be called again when there are
 * new folders. fd is -1 at first; returns it, or -1 if there is no inotify. */
int watch_board(int fd, const board_t *b);
/* Reads what has come. 1 if some of it matters. */
int watch_read(int fd);

#endif
