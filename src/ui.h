/* ui.h - the board on the screen */
#ifndef DCB_UI_H
#define DCB_UI_H

#include "me.h"

enum { UI_OK, UI_FAILED, UI_NOT_FOUND, UI_NONE }; /* NONE: there is nothing to show yet */

/* Shows the board in dir until the user quits. If it has no projects, the first one is
 * asked for; dir is made then, unless it is a place that the user named. open is a
 * project or a task to begin with, or NULL. msg tells why not, if it is not UI_OK. */
int ui_run(const me_t *m, const char *dir, int named, const char *open, int color, char *msg, size_t size);

#endif
