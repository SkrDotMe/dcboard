/* screen.c - drawing with cells */
#include "screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "paint.h"
#include "terminal.h"
#include "utf8.h"
#include "util.h"

typedef struct {
    char          s[15];
    unsigned char n;     /* bytes; 0 = the right half of a wide character */
    unsigned char fg, bg, attr;
} cell_t;

int scr_w, scr_h;

static cell_t                *g_now, *g_old;
static int                    g_bits, g_own_bg, g_cx, g_cy, g_all;
static const struct dk_theme *g_theme;

void scr_open(int bits, int own_bg)
{
    g_bits = bits;
    g_own_bg = own_bg;
}

void scr_theme(const struct dk_theme *t)
{
    g_theme = t;
    g_all = 1;
}

void scr_resize(int w, int h)
{
    scr_w = w;
    scr_h = h;
    size_t n = (size_t)w * (size_t)h;
    g_now = xrealloc(g_now, n * sizeof *g_now);
    g_old = xrealloc(g_old, n * sizeof *g_old);
    memset(g_old, 0, n * sizeof *g_old);
    g_all = 1;
    scr_clear();
}

void scr_close(void)
{
    free(g_now);
    free(g_old);
    g_now = g_old = NULL;
}

void scr_reset(void) { g_all = 1; }

void scr_clear(void)
{
    g_cx = -1;
    scr_fill(0, 0, scr_w, scr_h, DK_BG);
}

static void put(int x, int y, const char *s, size_t n, int wide, int fg, int bg, int attr)
{
    cell_t *row = g_now + (size_t)y * (size_t)scr_w, *c = row + x;
    /* Half of a wide character cannot stay. */
    if (!c->n && x)
        c[-1].s[0] = ' ', c[-1].n = 1;
    if (x + wide + 1 < scr_w && !c[wide + 1].n)
        c[wide + 1].s[0] = ' ', c[wide + 1].n = 1;
    memset(c, 0, sizeof *c);
    memcpy(c->s, s, n);
    c->n = (unsigned char)n;
    c->fg = (unsigned char)fg;
    c->bg = (unsigned char)bg;
    c->attr = (unsigned char)attr;
    if (wide) {
        memset(c + 1, 0, sizeof *c);
        c[1].fg = c->fg;
        c[1].bg = c->bg;
        c[1].attr = c->attr;
    }
}

void scr_fill(int x, int y, int w, int h, int bg)
{
    for (int j = y < 0 ? 0 : y; j < y + h && j < scr_h; j++)
        for (int i = x < 0 ? 0 : x; i < x + w && i < scr_w; i++)
            put(i, j, " ", 1, 0, DK_TEXT, bg, 0);
}

int scr_text(int x, int y, int max, int fg, int bg, int attr, const char *s, size_t n)
{
    int used = 0, cells, ok;
    if (max > scr_w - x)
        max = scr_w - x;
    if (y < 0 || y >= scr_h || x < 0 || max <= 0)
        return 0;
    int cut = text_cells(s, n) > max;
    for (size_t i = 0; i < n;) {
        size_t k = utf8_cluster((const unsigned char *)s + i, n - i, &cells, &ok);
        if (used + cells > max - cut)
            break;
        if (cells && ok && k < sizeof g_now->s)
            put(x + used, y, s + i, k, cells > 1, fg, bg, attr);
        else
            for (int c = 0; c < cells; c++) {
                const char *r = s[i] == '\t' ? " " : paint_ascii ? "?" : "\xef\xbf\xbd";
                put(x + used + c, y, r, strlen(r), 0, fg, bg, attr);
            }
        used += cells;
        i += k;
    }
    if (cut) {
        const char *e = paint_ascii ? ">" : "\xe2\x80\xa6";
        put(x + used++, y, e, strlen(e), 0, fg, bg, attr);
    }
    return used;
}

int scr_str(int x, int y, int fg, int bg, int attr, const char *s)
{
    return scr_text(x, y, scr_w, fg, bg, attr, s, strlen(s));
}

void scr_cursor(int x, int y)
{
    g_cx = x;
    g_cy = y;
}

static void style(const cell_t *c)
{
    char s[96], k[32];
    int  few = g_bits <= 4 || g_theme->kind == DK_TERMINAL;
    int  sel = c->bg == DK_SEL_BG, attr = c->attr, n;
    if (g_theme->kind == DK_MONO && (c->fg == DK_BAD || c->fg == DK_WARN))
        attr |= P_BOLD;
    n = snprintf(s, sizeof s, "\x1b[0%s%s", attr & P_BOLD ? ";1" : "", attr & P_STRIKE ? ";9" : "");
    if (!g_bits || (few && sel)) /* what is chosen has to be seen in any 16 colors */
        n += snprintf(s + n, sizeof s - (size_t)n, "%s", sel ? ";7" : "");
    else if (few)
        n += snprintf(s + n, sizeof s - (size_t)n, ";%d", paint_ansi(c->fg));
    else {
        n += snprintf(s + n, sizeof s - (size_t)n, ";%s",
                      dk_sgr(k, sizeof k, g_theme->c[c->fg], 0, g_bits));
        if (c->bg != DK_BG || g_own_bg)
            n += snprintf(s + n, sizeof s - (size_t)n, ";%s",
                          dk_sgr(k, sizeof k, g_theme->c[c->bg], 1, g_bits));
    }
    ob_write(s, (size_t)n);
    ob_str("m");
}

void scr_flush(void)
{
    char s[40];
    int  sent = 0;
    for (int y = 0; y < scr_h; y++) {
        cell_t *now = g_now + (size_t)y * (size_t)scr_w, *old = g_old + (size_t)y * (size_t)scr_w;
        int     a = 0, b = scr_w - 1;
        if (!g_all) {
            while (a < scr_w && !memcmp(&now[a], &old[a], sizeof *now))
                a++;
            if (a == scr_w)
                continue;
            while (!memcmp(&now[b], &old[b], sizeof *now))
                b--;
            while (a && (!now[a].n || !old[a].n)) /* from the beginning of a character */
                a--;
        }
        if (!sent++)
            ob_str("\x1b[?2026h\x1b[?25l"); /* the terminal shows it all at once, if it can */
        snprintf(s, sizeof s, "\x1b[%d;%dH", y + 1, a + 1);
        ob_str(s);
        for (int x = a; x < scr_w && (x <= b || !now[x].n); x++) {
            const cell_t *c = &now[x];
            if (x == a || c->fg != c[-1].fg || c->bg != c[-1].bg || c->attr != c[-1].attr)
                style(c);
            ob_write(c->s, c->n);
        }
        memcpy(old, now, (size_t)scr_w * sizeof *now);
    }
    if (sent)
        ob_str("\x1b[0m");
    if (g_cx >= 0) {
        snprintf(s, sizeof s, "\x1b[%d;%dH\x1b[?25h", g_cy + 1, g_cx + 1);
        ob_str(s);
    } else
        ob_str("\x1b[?25l");
    if (sent)
        ob_str("\x1b[?2026l");
    g_all = 0;
    ob_flush();
}
