#include "terminal/term.h"

#include <string.h>

#include "platform/platform.h"
#include "terminal/gfx.h"
#include "terminal/input.h"
#include "util/log.h"

/* Used until the terminal answers the pixel-size query.  A wrong guess only
   affects the aspect ratio of the first frame. */
#define FALLBACK_CELL_W 10
#define FALLBACK_CELL_H 20

/* Autowrap has to be off.  A status line longer than the window would
   otherwise wrap at the bottom row, and wrapping on the bottom row scrolls the
   alternate screen -- once per frame, so the display marches upward and fills
   with old status lines.  It only shows up in a window narrow enough for a
   line to overflow, which is why a maximized terminal looks fine. */
static const char ENTER_SEQ[] =
    "\x1b[?1049h"   /* alternate screen        */
    "\x1b[?25l"     /* hide cursor             */
    "\x1b[?7l"      /* no autowrap             */
    "\x1b[?1000h"   /* mouse: button events    */
    "\x1b[?1002h"   /* mouse: drag reporting   */
    "\x1b[?1006h"   /* mouse: SGR coordinates  */
    "\x1b[2J";

static const char LEAVE_SEQ[] =
    "\x1b[?1006l\x1b[?1002l\x1b[?1000l"
    "\x1b[?7h"
    "\x1b[?25h"
    "\x1b[0m"
    "\x1b[?1049l";

const char *gty_term_enter_sequence(void) { return ENTER_SEQ; }
const char *gty_term_leave_sequence(void) { return LEAVE_SEQ; }

static void raw_write(const char *s, size_t n) { gty_console_write(s, n); }

static void cleanup_hook(void) { raw_write(LEAVE_SEQ, sizeof LEAVE_SEQ - 1); gty_console_restore(); }

void gty_term_defaults(gty_term *t)
{
    t->cols = 80;
    t->rows = 24;
    t->px_w = t->px_h = 0;
    t->cell_w = FALLBACK_CELL_W;
    t->cell_h = FALLBACK_CELL_H;
}

int gty_term_init(gty_term *t)
{
    if (gty_console_init() != 0) return -1;
    gty_term_defaults(t);
    gty_console_size(&t->cols, &t->rows);
    raw_write(ENTER_SEQ, sizeof ENTER_SEQ - 1);
    gty_fatal_set_cleanup(cleanup_hook);
    /* The same cleanup for the ways the console is taken away rather than
       left: closing the window, Ctrl-Break, a logoff.  Without it the shell
       that comes back is in raw mode with the cursor hidden. */
    gty_console_on_interrupt(cleanup_hook);
    return 0;
}

void gty_term_shutdown(gty_term *t)
{
    GTY_UNUSED(t);
    gty_fatal_set_cleanup(NULL);
    gty_console_on_interrupt(NULL);
    raw_write(LEAVE_SEQ, sizeof LEAVE_SEQ - 1);
    gty_console_restore();
}

int gty_term_poll_size(gty_term *t)
{
    int cols, rows;

    gty_console_size(&cols, &rows);
    if (cols == t->cols && rows == t->rows) return 0;
    t->cols = cols;
    t->rows = rows;
    /* The pixel size is stale now; ask again and keep the old cell size in
       the meantime so the next frame is still roughly right. */
    gty_term_query_pixel_size();
    return 1;
}

void gty_term_query_pixel_size(void)
{
    static const char q[] = "\x1b[14t";
    gty_log("asking for the text area in pixels");
    raw_write(q, sizeof q - 1);
}

void gty_term_force_cell(gty_term *t, int cell_w, int cell_h)
{
    if (cell_w < 2 || cell_h < 2) return;
    t->cell_w = cell_w;
    t->cell_h = cell_h;
    t->cell_forced = 1;
    gty_log("cell size forced to %dx%d", cell_w, cell_h);
}

int gty_term_cell_forced(const gty_term *t) { return t->cell_forced; }

int gty_term_set_pixel_size(gty_term *t, int px_w, int px_h)
{
    int cw, ch;

    if (t->cell_forced) return 0;    /* the caller knows better */

    if (px_w <= 0 || px_h <= 0 || t->cols <= 0 || t->rows <= 0) {
        gty_log("pixelsize rejected: %dx%d px over %dx%d cells",
               px_w, px_h, t->cols, t->rows);
        return 0;
    }
    cw = px_w / t->cols;
    ch = px_h / t->rows;
    if (cw < 2 || ch < 2) {
        gty_log("pixelsize rejected: %dx%d px over %dx%d cells is cell %dx%d",
               px_w, px_h, t->cols, t->rows, cw, ch);
        return 0;
    }
    gty_log("pixelsize accepted: %dx%d px over %dx%d cells -> cell %dx%d",
           px_w, px_h, t->cols, t->rows, cw, ch);
    t->px_w = px_w;
    t->px_h = px_h;
    if (cw == t->cell_w && ch == t->cell_h) return 0;
    t->cell_w = cw;
    t->cell_h = ch;
    return 1;
}

void gty_term_probe(gty_term *t, gty_term_caps *caps, int timeout_ms)
{
    gty_buf    q;
    gty_input  in;
    uint64_t  deadline, sent;
    int       done = 0;

    memset(caps, 0, sizeof *caps);
    memset(&q, 0, sizeof q);
    gty_input_init(&in);

    /* XTVERSION, before the pixel query: both are answered by the terminal
       rather than by ConPTY, so this reply arrives in the same breath as the
       pixel size and is in hand before the probe stops on "both answers in".
       A terminal that does not implement it ignores it silently -- measured
       in Windows Terminal, which answers the fence and not this. */
    gty_buf_puts(&q, "\x1b[>0q");        /* XTVERSION: name yourself */
    gty_buf_puts(&q, "\x1b[14t");        /* text area in pixels */
    gty_buf_puts(&q, "\x1b[c");          /* DA1: the backstop   */
    gty_log("probe: asking, %dx%d cells, timeout %d ms",
           t->cols, t->rows, timeout_ms);
    gty_term_flush(&q);
    gty_buf_free(&q);

    sent = gty_time_ns();
    deadline = sent + (uint64_t)timeout_ms * 1000000ull;
    while (!done) {
        char bytes[256];
        gty_input_event ev;
        uint64_t now = gty_time_ns();
        int n;

        if (now >= deadline) {
            gty_log("probe: no more replies, gave up after %d ms", timeout_ms);
            break;
        }
        n = gty_console_read(bytes, sizeof bytes,
                            (int)((deadline - now) / 1000000ull) + 1);
        if (n <= 0) continue;
        gty_input_feed(&in, bytes, n);
        while (gty_input_next(&in, &ev)) {
            if (ev.kind == GTY_EV_NAME) {
                gty_log("probe: name after %.1f ms",
                       (double)(gty_time_ns() - sent) / 1e6);
                snprintf(caps->name, sizeof caps->name, "%s", ev.text);
                caps->answered = 1;
                gty_log("probe: terminal names itself %s", caps->name);
            } else if (ev.kind == GTY_EV_PIXELSIZE) {
                gty_log("probe: pixel size after %.1f ms",
                       (double)(gty_time_ns() - sent) / 1e6);
                if (gty_time_ns() - sent < 5000000ull) caps->px_local = 1;
                caps->px_w = ev.px_w;
                caps->px_h = ev.px_h;
                gty_term_set_pixel_size(t, ev.px_w, ev.px_h);
            } else if (ev.kind == GTY_EV_DA) {
                gty_log("probe: DA1 after %.1f ms, sixel=%d",
                       (double)(gty_time_ns() - sent) / 1e6, ev.ok);
                caps->answered = 1;
                caps->sixel = ev.ok;
                /* A terminal that answers DA1 and nothing else must not cost
                   the whole budget, so give the pixel size a short grace
                   rather than the remaining timeout.
                 *
                 * Only when the DA1 plausibly came from the terminal.  On
                 * Windows ConPTY answers it from its own screen model
                 * without asking anybody: measured at 0.0 ms in WezTerm,
                 * against 37.8 ms for the two replies that actually
                 * traveled to the terminal and back.  So an instant DA1 is
                 * evidence about the emulator and none at all about the
                 * terminal -- and starting the grace on it capped the budget
                 * for the terminal's own answers at 120 ms rather than the
                 * 250 it was given.
                 *
                 * Locally that is invisible, 38 being comfortably under 120.
                 * Over a link with a round trip longer than the grace it is
                 * not: the cell size and the name never arrive, the frame is
                 * laid out against the fallback guess, and the terminal is
                 * unidentified for the color depth too.  That is the ssh
                 * case, and it is why this now waits.
                 *
                 * Where the DA1 did travel, its round trip is a measurement
                 * of the link, and three times it is a fair allowance for
                 * replies that were sent before it. */
                if (gty_time_ns() - sent < 5000000ull) caps->da_local = 1;
                if (!caps->px_w) {
                    uint64_t rtt = gty_time_ns() - sent;
                    uint64_t grace;

                    if (rtt < 5000000ull) {         /* under 5 ms: not real */
                        gty_log("probe: DA1 came back in %.1f ms, so it was "
                               "answered locally -- keeping the full budget "
                               "for the terminal's own replies",
                               (double)rtt / 1e6);
                    } else {
                        grace = gty_time_ns() + 3 * rtt;
                        if (grace < gty_time_ns() + 120000000ull)
                            grace = gty_time_ns() + 120000000ull;
                        if (grace < deadline) deadline = grace;
                    }
                }
            }
            /* Stop once both answers are in, not merely when DA1 arrives.
               DA1 was meant to be a backstop that could only reply after the
               earlier queries -- and on Windows it is not, because ConPTY
               answers DA1 from its own screen model in a fraction of a
               millisecond while the pixel-size query travels on to the real
               terminal and comes back tens of milliseconds later.  Stopping at
               DA1 therefore threw away the cell size, and every first frame
               was drawn against the fallback guess. */
            if (caps->answered && caps->px_w) {
                gty_log("probe: both answers in");
                done = 1;
                break;
            }
        }
    }
}

void gty_term_flush(gty_buf *b)
{
    if (b->len) raw_write(b->data, b->len);
    gty_buf_clear(b);
}

void gty_term_home(gty_buf *b)       { gty_buf_puts(b, "\x1b[H"); }
void gty_term_clear(gty_buf *b)      { gty_buf_puts(b, "\x1b[2J"); }
void gty_term_clear_line(gty_buf *b) { gty_buf_puts(b, "\x1b[K"); }
void gty_term_reset_style(gty_buf *b){ gty_buf_puts(b, "\x1b[0m"); }

/* Reverse video, which is how the panel draws its cursor and its selection.
 *
 * SGR 7 and 27, not a color pair: the panel is drawn over whatever the
 * terminal's own foreground and background are, and a highlight painted in
 * chosen colors would be invisible on some themes and unreadable on others.
 * Swapping whatever is already there is the one thing that reads on all of
 * them, and is what every terminal editor uses for the same reason. */
void gty_term_reverse(gty_buf *b, int on)
{
    gty_buf_puts(b, on ? "\x1b[7m" : "\x1b[27m");
}

void gty_term_move(gty_buf *b, int row, int col)
{
    gty_buf_printf(b, "\x1b[%d;%dH", row, col);
}

void gty_term_fg(gty_buf *b, int r, int g, int bl)
{
    uint8_t c[3];
    c[0] = (uint8_t)r; c[1] = (uint8_t)g; c[2] = (uint8_t)bl;
    gty_term_put_fg(b, c);
}

/* --------------------------------------------------------- color depth */

/* How many colors the stream is allowed to ask for.
 *
 * Truecolor is nearly universal and not quite: tmux without RGB in its
 * terminal-overrides passes the escape through mangled, an older conhost does
 * not understand it, and a 256-color terminal at the far end of an ssh
 * session will show the wrong thing rather than nothing.  Every one of those
 * looks like a broken program rather than a missing capability, which is why
 * it is worth detecting and worth being able to say by hand. */
static int g_depth = GTY_COLOR_TRUE;
/* Whether the depth was chosen by hand.  The same distinction the cell size
   makes, for the same reason: "why are the colors wrong" is a different
   question depending on whether the answer came from an environment variable
   or from the command line, and a diagnostic that cannot tell them apart
   sends somebody to check the wrong one. */
static int g_depth_forced;

void gty_term_set_colors(int depth)
{
    if (depth == GTY_COLOR_TRUE || depth == GTY_COLOR_256 ||
        depth == GTY_COLOR_16) {
        g_depth = depth;
        g_depth_forced = 1;
    }
}

int gty_term_colors(void) { return g_depth; }
int gty_term_colors_forced(void) { return g_depth_forced; }

/* Terminals that have done 24-bit color for years and do not say so.
 *
 * COLORTERM is the convention, and for a long time the only positive
 * evidence there was.  mintty is what made a second source necessary: it has
 * been truecolor since 2015, and it hands a native Windows program
 * TERM=xterm and no COLORTERM at all, which the rule below reads as sixteen
 * colors.  Photographed under mintty, a viridis ramp in sixteen colors is
 * three blocks of gray, teal and yellow -- not a dull color scale but no
 * color scale.
 *
 * Matched case-insensitively on a prefix, because an XTVERSION reply carries
 * a version after the name: "mintty 3.7.1", "WezTerm 20240203-110809-...".
 * Every entry has been true for years.  A terminal that gains truecolor
 * tomorrow can say COLORTERM like everybody else -- this list is for the
 * ones that were already right before the convention existed. */
static int is_truecolor_name(const char *s)
{
    static const char *NAMES[] = {
        "mintty", "wezterm", "kitty", "foot", "iterm2", "contour",
        "rio", "ghostty", "alacritty", "konsole", "vscode", "hyper",
        /* What the VS Code terminal answers to XTVERSION: "xterm.js(5.3.0)".
           The entry above is its TERM_PROGRAM, which does not cross ssh. */
        "xterm.js",
    };
    size_t i, k;

    if (!s || !*s) return 0;
    for (i = 0; i < sizeof NAMES / sizeof NAMES[0]; i++) {
        const char *want = NAMES[i];
        for (k = 0; want[k]; k++) {
            int a = s[k], b = want[k];
            if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
            if (a != b) break;
        }
        if (!want[k]) return 1;
    }
    return 0;
}

void gty_term_detect_colors(void)
{
    const char *ct = getenv("COLORTERM");
    const char *term = getenv("TERM");

    /* A fresh look at the environment is not a hand-set depth, whatever was
       set before it.  Detection runs once at startup and --colors is applied
       after it, so this only matters to whoever calls them in the other
       order -- but a flag that says "by hand" about a value the environment
       just chose is worse than no flag. */
    g_depth_forced = 0;

    /* COLORTERM is the convention, and saying so is the only positive
       evidence there is -- no terminal answers a query about this. */
    if (ct && (strstr(ct, "truecolor") || strstr(ct, "24bit"))) {
        g_depth = GTY_COLOR_TRUE;
        return;
    }
    if (term && strstr(term, "256color")) {
        g_depth = GTY_COLOR_256;
        return;
    }
    /* No TERM at all is the ordinary Windows console, which has done
       truecolor since virtual terminal processing existed -- and virtual
       terminal processing is what this program needs anyway. */
    if (!term || !*term) {
        g_depth = GTY_COLOR_TRUE;
        return;
    }
    /* Before believing a TERM that mentions no color, ask who the terminal
       says it is.  Several set TERM_PROGRAM and leave TERM at "xterm". */
    if (is_truecolor_name(getenv("TERM_PROGRAM"))) {
        g_depth = GTY_COLOR_TRUE;
        return;
    }
    /* And a TERM that is itself the name of one.
     *
       This is the evidence that is left when everything better is gone:
       COLORTERM and TERM_PROGRAM do not cross an ssh connection, and
       Alacritty does not answer XTVERSION, so over ssh "TERM=alacritty" is
       all there is and the rule below read it as sixteen colors.  TERM
       does cross, because the far end needs it to find a terminfo entry.
     *
       A short list, of names that are a terminal's own entry rather than a
       claim to be compatible with one -- nothing sets TERM=xterm-kitty
       except kitty -- and "-direct", which is terminfo's own suffix for an
       entry with 24-bit color. */
    {
        static const char *OWN[] = { "alacritty", "kitty", "ghostty",
                                     "foot", "wezterm", "contour",
                                     "-direct" };
        size_t i;

        for (i = 0; i < sizeof OWN / sizeof OWN[0]; i++)
            if (strstr(term, OWN[i])) {
                g_depth = GTY_COLOR_TRUE;
                return;
            }
    }
    /* A TERM that names something and does not mention color: assume the
       sixteen every terminal has had since the 1980s.  Being dull is
       recoverable; being unreadable is not. */
    if (strstr(term, "color")) g_depth = GTY_COLOR_256;
    else                       g_depth = GTY_COLOR_16;
}

/* The same question asked of better evidence: the terminal's own answer to
 * XTVERSION, which arrives a few milliseconds after startup and -- unlike
 * TERM_PROGRAM -- survives ssh.
 *
 * It can only raise the depth, never lower it, and never touches one set by
 * hand: a guess that turns out to have been pessimistic is worth correcting,
 * a choice the user made is not.  Returns 1 if it changed anything, so the
 * caller can say so in the log rather than the depth moving silently. */
int gty_term_want_color(void)
{
    const char *v;

    /* Present and non-empty is what the convention means by set: NO_COLOR=""
       is how a shell says "not that", having inherited it from somewhere. */
    v = getenv("NO_COLOR");
    if (v && *v) return 0;

    v = getenv("CLICOLOR_FORCE");
    if (v && *v && strcmp(v, "0") != 0) return 1;

    return gty_stdout_is_terminal();
}

int gty_term_colors_from_name(const char *name)
{
    if (g_depth_forced || g_depth == GTY_COLOR_TRUE) return 0;
    if (!is_truecolor_name(name)) return 0;
    g_depth = GTY_COLOR_TRUE;
    return 1;
}

/* The nearest entry of the xterm 256-color palette.
 *
 * Entries 16..231 are a 6x6x6 cube whose levels are 0, 95, 135, 175, 215 and
 * 255 -- not evenly spaced, which is why the level is chosen by comparing
 * against the boundaries rather than by dividing.  232..255 are a gray ramp
 * finer than the cube's diagonal, so a gray is better served there, and a
 * colormapped raster is gray more often than not. */
static int nearest_256(const uint8_t c[3])
{
    static const int L[6] = { 0, 95, 135, 175, 215, 255 };
    int idx[3], i, k, cube, cube_err = 0, gray_err, gray, gl;

    for (k = 0; k < 3; k++) {
        int best = 0, berr = 1 << 30;
        for (i = 0; i < 6; i++) {
            int e = c[k] - L[i];
            if (e < 0) e = -e;
            if (e < berr) { berr = e; best = i; }
        }
        idx[k] = best;
        cube_err += berr * berr;
    }
    cube = 16 + 36 * idx[0] + 6 * idx[1] + idx[2];

    /* The gray ramp is only a candidate for something that is actually gray.
       Judged on total squared error alone it can win for a saturated color
       -- three middling errors beating one large one -- and then a color
       lands on a gray and one channel is fifty off.  A spread of a couple of
       dozen is the width of "gray enough to be served by a gray". */
    {
        int lo = c[0], hi = c[0], k2;
        for (k2 = 1; k2 < 3; k2++) {
            if (c[k2] < lo) lo = c[k2];
            if (c[k2] > hi) hi = c[k2];
        }
        if (hi - lo > 24) return cube;
    }

    /* The gray ramp: 8, 18, ... 238, so the entry is (v - 8) / 10 rounded.
       Truncating instead makes the map dip: gray 87 took the cube's 95 while
       88 took the ramp's 88, so a smooth ramp of grays came out with a step
       backward in it -- which on a colormapped raster is a false edge. */
    gl = (c[0] + c[1] + c[2]) / 3;
    gray = (gl - 8 + 5) / 10;
    if (gl < 8) gray = 0;
    gray = GTY_CLAMP(gray, 0, 23);
    {
        int gv = 8 + gray * 10;
        gray_err = 0;
        for (k = 0; k < 3; k++) {
            int e = c[k] - gv;
            gray_err += e * e;
        }
    }
    return gray_err < cube_err ? 232 + gray : cube;
}

/* The nearest of the sixteen. */
static int nearest_16(const uint8_t c[3])
{
    /* The usual xterm values.  Approximate by nature -- every terminal
       themes these -- so this is about hue and brightness, not accuracy. */
    static const uint8_t P[16][3] = {
        {  0,  0,  0}, {205,  0,  0}, {  0,205,  0}, {205,205,  0},
        {  0,  0,238}, {205,  0,205}, {  0,205,205}, {229,229,229},
        {127,127,127}, {255,  0,  0}, {  0,255,  0}, {255,255,  0},
        { 92, 92,255}, {255,  0,255}, {  0,255,255}, {255,255,255}
    };
    int best = 0, berr = 1 << 30, i, k;

    for (i = 0; i < 16; i++) {
        int e = 0;
        for (k = 0; k < 3; k++) {
            int d = c[k] - P[i][k];
            e += d * d;
        }
        if (e < berr) { berr = e; best = i; }
    }
    return best;
}

int gty_term_color_index(const uint8_t rgb[3])
{
    return g_depth == GTY_COLOR_16 ? nearest_16(rgb) : nearest_256(rgb);
}

int gty_term_columns(const char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    int n = 0;

    if (!s) return 0;
    /* Lead bytes only, which is put_clipped's rule stated once: a
       continuation byte is part of the character before it and is not a
       column of its own. */
    while (*p) {
        if ((*p & 0xc0) != 0x80) n++;
        p++;
    }
    return n;
}

void gty_term_cursor(gty_buf *b, int show)
{
    gty_buf_append(b, show ? "\x1b[?25h" : "\x1b[?25l", 6);
}

void gty_term_put_clipped(gty_buf *b, const char *s, int cols)
{
    const unsigned char *p = (const unsigned char *)s;
    size_t fits = 0;        /* bytes that fit in `cols`            */
    size_t upto = 0;        /* bytes that fit in `cols` - 1        */
    int    used = 0;

    if (!s || cols <= 0) return;

    while (*p) {
        /* Sequence length from the lead byte.  A stray continuation byte is
           taken as one byte rather than rejected: this is an output path and
           dropping bytes here would hide the fault rather than show it. */
        int n = (*p < 0x80) ? 1 : (*p >= 0xf0) ? 4 : (*p >= 0xe0) ? 3
              : (*p >= 0xc0) ? 2 : 1;
        int k;

        for (k = 1; k < n; k++)
            if ((p[k] & 0xc0) != 0x80) { n = k; break; }

        if (used == cols) break;
        if (used == cols - 1) upto = fits;
        used++;
        fits += (size_t)n;
        p += n;
    }

    if (!*p) {                       /* the whole string fitted */
        gty_buf_append(b, s, fits);
        return;
    }
    if (cols == 1) { gty_buf_append(b, ">", 1); return; }
    gty_buf_append(b, s, upto);
    gty_buf_append(b, ">", 1);
}

void gty_term_put_fg(gty_buf *b, const uint8_t rgb[3])
{
    if (g_depth == GTY_COLOR_TRUE)
        gty_buf_printf(b, "\x1b[38;2;%d;%d;%dm", rgb[0], rgb[1], rgb[2]);
    else
        gty_buf_printf(b, "\x1b[38;5;%dm", gty_term_color_index(rgb));
}

void gty_term_put_bg(gty_buf *b, const uint8_t rgb[3])
{
    if (g_depth == GTY_COLOR_TRUE)
        gty_buf_printf(b, "\x1b[48;2;%d;%d;%dm", rgb[0], rgb[1], rgb[2]);
    else
        gty_buf_printf(b, "\x1b[48;5;%dm", gty_term_color_index(rgb));
}

void gty_term_color_rgb(int index, uint8_t out[3])
{
    static const int L[6] = { 0, 95, 135, 175, 215, 255 };
    static const uint8_t P[16][3] = {
        {  0,  0,  0}, {205,  0,  0}, {  0,205,  0}, {205,205,  0},
        {  0,  0,238}, {205,  0,205}, {  0,205,205}, {229,229,229},
        {127,127,127}, {255,  0,  0}, {  0,255,  0}, {255,255,  0},
        { 92, 92,255}, {255,  0,255}, {  0,255,255}, {255,255,255}
    };

    if (index < 0) index = 0;
    if (index < 16) {
        out[0] = P[index][0]; out[1] = P[index][1]; out[2] = P[index][2];
    } else if (index < 232) {
        int i = index - 16;
        out[0] = (uint8_t)L[(i / 36) % 6];
        out[1] = (uint8_t)L[(i / 6) % 6];
        out[2] = (uint8_t)L[i % 6];
    } else {
        int v = 8 + (index - 232) * 10;
        if (v > 255) v = 255;
        out[0] = out[1] = out[2] = (uint8_t)v;
    }
}
