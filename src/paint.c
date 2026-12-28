/* paint.c - colors and safe text */
#define DCKIT_IMPLEMENTATION
#include "paint.h"

#include <langinfo.h>
#include <stdarg.h>

#include "utf8.h"

int paint_ascii;

static int                    g_bits[2]; /* stdout, stderr */
static int                    g_ansi;    /* the 16 colors of the terminal */
static const struct dk_theme *g_theme;

/* The background is left as it is, because this is ordinary output among that of
 * other programs. So the original look and few colors use the terminal's own 16,
 * which its user has chosen to fit its background. */
static const unsigned char ANSI[DK_COLORS] = {
    [DK_BG] = 30,   [DK_PANEL] = 30,  [DK_LINE] = 90,   [DK_FAINT] = 90,  [DK_DIM] = 90,
    [DK_TEXT] = 39, [DK_BRIGHT] = 39, [DK_ACCENT] = 36, [DK_ACCENT2] = 35, [DK_SEL_BG] = 34,
    [DK_SEL_FG] = 39, [DK_COOL] = 34, [DK_GOOD] = 32,   [DK_WARN] = 33,   [DK_BAD] = 31,
    [DK_S1] = 36,   [DK_S2] = 32,     [DK_S3] = 34,     [DK_S4] = 35,     [DK_S5] = 33,
    [DK_S6] = 95,   [DK_S7] = 94,     [DK_S8] = 96};

int paint_ansi(int role) { return ANSI[role]; }

void paint_init(int mode, const char *own)
{
    struct dk_config c;
    dk_load(&c);
    int bits = dk_color_bits();
    if (c.color >= 0 && c.color < bits)
        bits = c.color;
    if (mode == COLOR_ALWAYS && !bits)
        bits = 4;
    for (int i = 0; i < 2; i++)
        g_bits[i] = mode == COLOR_NEVER || (mode == COLOR_AUTO && !isatty(i + 1)) ? 0 : bits;
    int choice = dk_choice_own(own);
    g_theme = dk_theme_get(dk_choice_theme(choice == DK_NO_THEME ? DK_SHARED : choice));
    g_ansi = bits <= 4 || g_theme->kind == DK_DEFAULT || g_theme->kind == DK_TERMINAL;
    paint_ascii = c.ascii == 1 || (c.ascii < 0 && strcmp(nl_langinfo(CODESET), "UTF-8") != 0);
}

static int begin(FILE *f, int role, int attr)
{
    int  bits = g_bits[f == stderr];
    char sgr[32] = "";
    if (!bits || (role == P_PLAIN && !attr))
        return 0;
    /* In a theme of grays the sign and the weight tell what the color cannot. */
    if (g_theme->kind == DK_MONO && (role == DK_BAD || role == DK_WARN))
        attr |= P_BOLD;
    if (role >= 0 && g_ansi)
        snprintf(sgr, sizeof sgr, "%d", ANSI[role]);
    else if (role >= 0)
        dk_sgr(sgr, sizeof sgr, g_theme->c[role], 0, bits);
    fprintf(f, "\033[%s%s%s%sm", sgr, attr & P_BOLD ? (*sgr ? ";1" : "1") : "",
            (attr & P_STRIKE) && (*sgr || attr & P_BOLD) ? ";" : "", attr & P_STRIKE ? "9" : "");
    return 1;
}

static void end(FILE *f, int on)
{
    if (on)
        fputs("\033[0m", f);
}

void paint(FILE *f, int role, int attr, const char *fmt, ...)
{
    char    s[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    if (n <= 0)
        return;
    size_t len = strlen(s);
    int    lf = s[len - 1] == '\n'; /* the color ends before the end of the line */
    s[len - (size_t)lf] = '\0';
    if (*s) {
        int on = begin(f, role, attr);
        fputs(s, f);
        end(f, on);
    }
    if (lf)
        fputc('\n', f);
}

int text_cells(const char *s, size_t n)
{
    int sum = 0, cells, ok;
    for (size_t i = 0; i < n; sum += cells)
        i += utf8_cluster((const unsigned char *)s + i, n - i, &cells, &ok);
    return sum;
}

int paint_text(FILE *f, int role, int attr, const char *s, size_t n, int max)
{
    int used = 0, cells, ok;
    int cut = max >= 0 && text_cells(s, n) > max;
    if (max == 0)
        return 0;
    int on = begin(f, role, attr);
    for (size_t i = 0; i < n;) {
        size_t k = utf8_cluster((const unsigned char *)s + i, n - i, &cells, &ok);
        if (cut && used + cells > max - 1)
            break;
        if (ok)
            fwrite(s + i, 1, k, f);
        else
            fputs(s[i] == '\t' ? " " : paint_ascii ? "?" : "\xef\xbf\xbd", f);
        used += cells;
        i += k;
    }
    if (cut) {
        fputs(paint_ascii ? ">" : "\xe2\x80\xa6", f);
        used++;
    }
    end(f, on);
    return used;
}

void paint_pad(FILE *f, int cells)
{
    if (cells > 0)
        fprintf(f, "%*s", cells, "");
}

int series(int n) { return DK_S1 + (n - 1) % 8; }

const char *sign(int which)
{
    static const char *const S[][2] = {
        [S_URGENT] = {"▲▲", "!!"}, [S_HIGH] = {"▲", "!"},  [S_LOW] = {"▽", "-"},
        [S_COLUMN] = {"■", "="},   [S_FULL] = {"━", "#"},  [S_EMPTY] = {"─", "."},
        [S_DONE] = {"✓", "x"},     [S_TODO] = {"○", "o"},  [S_ERROR] = {"✗", "x"},
        [S_NOTE] = {"!", "!"},     [S_TO] = {"→", "->"},   [S_RUN] = {"●", "*"},
        [S_STOP] = {"□", "o"}};
    return S[which][paint_ascii];
}
