/* paint.h - colors and safe text for what the commands print. The meaning of
 * the colors is in DESIGN.md, chapter 9.7. */
#ifndef DCB_PAINT_H
#define DCB_PAINT_H

#include <stddef.h>
#include <stdio.h>

#include "dckit.h"

enum { COLOR_AUTO, COLOR_ALWAYS, COLOR_NEVER };
enum { P_BOLD = 1, P_STRIKE = 2 };
#define P_PLAIN (-1) /* the color of the terminal's own text */

/* Chooses the colors for stdout and stderr. own is the program's config file. */
void paint_init(int mode, const char *own);
int paint_ansi(int role); /* the SGR number of a role in 16 colors */
extern int paint_ascii; /* no signs outside ASCII */

/* Text from this program. role is one of DK_..., or P_PLAIN. */
void paint(FILE *f, int role, int attr, const char *fmt, ...) __attribute__((format(printf, 4, 5)));

/* Text from a file: what could control the terminal is replaced. At most max
 * cells are used (-1 = any number), with an ellipsis if it does not fit.
 * Returns the cells used. */
int paint_text(FILE *f, int role, int attr, const char *s, size_t n, int max);
int text_cells(const char *s, size_t n);
void paint_pad(FILE *f, int cells);

int series(int n);              /* 1-8 to DK_S1-DK_S8, others too */
const char *sign(int which);    /* a sign, or its ASCII form */
enum { S_URGENT, S_HIGH, S_LOW, S_COLUMN, S_FULL, S_EMPTY, S_DONE, S_TODO, S_ERROR, S_NOTE, S_TO,
       S_RUN, S_STOP };

#endif
