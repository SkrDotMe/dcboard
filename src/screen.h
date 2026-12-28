/* screen.h - a grid of cells; only what has changed is sent to the terminal */
#ifndef DCB_SCREEN_H
#define DCB_SCREEN_H

#include <stddef.h>

#include "dckit.h"

extern int scr_w, scr_h;

/* bits as dk_color_bits; own_bg = 0 leaves the terminal its background. */
void scr_open(int bits, int own_bg);
void scr_theme(const struct dk_theme *t);
void scr_resize(int w, int h);
void scr_close(void);
void scr_clear(void);
void scr_reset(void); /* the terminal has something else on it: all is sent again */
void scr_flush(void);

/* Colors are roles, DK_...; attr is P_BOLD and P_STRIKE. Text from files is safe
 * here. At most max cells are used, with an ellipsis. Returns the cells used. */
int  scr_text(int x, int y, int max, int fg, int bg, int attr, const char *s, size_t n);
int  scr_str(int x, int y, int fg, int bg, int attr, const char *s);
void scr_fill(int x, int y, int w, int h, int bg);
void scr_cursor(int x, int y); /* until scr_clear */

#endif
