/* show.h - what the commands print */
#ifndef DCB_SHOW_H
#define DCB_SHOW_H

#include "clock.h"

/* The tasks whose item number has a 1 in pick, by project and column. */
void show_list(const board_t *b, const me_t *m, const char *pick, int all);
void show_task(const board_t *b, int item, const char *text, size_t n);
void show_projects(const board_t *b);
int  show_check(const board_t *b); /* the number of errors */

void json_list(const board_t *b, const char *pick);
void json_task(const board_t *b, int item, const char *text, size_t n);

/* The meaning of colors and signs, for the commands and the screen alike. A role
 * can be P_PLAIN. */
extern const int PRIO_ROLE[PRIO_COUNT], PRIO_SIGN[PRIO_COUNT]; /* a sign can be -1 */
int  col_role(const project_t *p, int c);
int  due_role(const board_t *b, const item_t *it);
int  time_role(const item_t *it);
int  key_role(const board_t *b, const char *key);
void due_text(const board_t *b, const item_t *it, char *out, size_t size);
void time_text(const item_t *it, char *out, size_t size);

int  screen_width(void); /* 0 if the output is not a terminal */
int  tag_role(const char *tag);
void json_str(const char *s, size_t n);

/* What happened to the clock: nothing, one line or two. */
void show_tick(const board_t *b, const tick_t *k);
void show_status(const now_t *w, int64_t now);
void json_status(const now_t *w, int64_t now);

/* SPARK-42  Backlog → In progress, and a word if the column is too full */
void show_move(const board_t *b, int item, int was);

#endif
