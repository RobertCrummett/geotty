/* passthru.c -- what does ConPTY actually let through?
 *
 * Three image protocols draw nothing on this machine while colored text
 * draws perfectly, and the usual way to investigate that is to stare at a
 * terminal and guess.  This asks the terminal instead.
 *
 * Two measurements, neither of which needs a human to look at the screen:
 *
 *   round trip   Each sequence class has a query with a defined reply -- CSI
 *                has DA1, OSC has the color queries, DCS has DECRQSS, APC
 *                has the Kitty support query.  A reply proves the class
 *                survives the trip out *and* back.  Every query is followed
 *                by a DA1 fence: DA1 travels as CSI, which we know arrives,
 *                so if the fence answers and the query did not, the terminal
 *                was reached and the sequence was not.  That distinguishes
 *                "dropped" from "still thinking".
 *
 *   did it draw  An inline image usually moves the cursor.  So: home the
 *                cursor, draw a small image *without* the flag that
 *                suppresses cursor movement, then ask where the cursor is
 *                with CSI 6n.
 *
 *                A cursor that moved is proof the image was decoded and given
 *                room.  A cursor that stayed is not proof of the opposite,
 *                and the tool now says so rather than printing "never draws":
 *                on WezTerm the iTerm2 protocol reports a cursor that stayed
 *                while photographs of that terminal show the image drawn
 *                perfectly.  Whatever answers CSI 6n on Windows does not
 *                account for every kind of inline image.  For Sixel the two
 *                have agreed everywhere this has been run; for APC and OSC
 *                images, only a photograph settles it.
 *
 * Repeating the draw at increasing sizes finds a length limit if there is
 * one, which is the difference between "this protocol cannot work here" and
 * "this protocol works but a frame is too big and must be chunked".
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/platform.h"
#include "util/base64.h"
#include "util/png.h"
#include "util/util.h"

/* ------------------------------------------------------------------- io */

static gty_buf g_in;             /* everything the terminal has said so far */

/* The report is accumulated, not printed as it goes.  Every draw test has to
   clear the screen before it can tell whether an image landed on it, so
   anything printed along the way is wiped by the next probe -- the first
   version of this tool destroyed its own output and left the screen red. */
static gty_buf g_report;

static void say(const char *fmt, ...)
{
    char    line[512];
    va_list ap;
    int     n;

    va_start(ap, fmt);
    n = vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n > sizeof line - 1) n = (int)sizeof line - 1;
    gty_buf_append(&g_report, line, (size_t)n);
    gty_buf_puts(&g_report, "\r\n");       /* raw mode: no newline translation */
}

static void emit(gty_buf *b)
{
    gty_console_write(b->data, b->len);
    gty_buf_clear(b);
}

static const char *find(const char *hay, size_t n, const char *needle)
{
    size_t m = strlen(needle);

    if (m == 0 || n < m) return NULL;
    for (size_t i = 0; i + m <= n; i++)
        if (memcmp(hay + i, needle, m) == 0) return hay + i;
    return NULL;
}

/* Reads until `needle` shows up or the time runs out.  Replies arrive split
   across reads, so everything is accumulated and searched as one string. */
static int await(const char *needle, int timeout_ms)
{
    uint64_t deadline = gty_time_ns() + (uint64_t)timeout_ms * 1000000ull;

    for (;;) {
        char     bytes[4096];
        uint64_t now = gty_time_ns();
        int      n;

        if (g_in.len && find(g_in.data, g_in.len, needle)) return 1;
        now = gty_time_ns();
        if (now >= deadline) return 0;
        n = gty_console_read(bytes, sizeof bytes,
                            (int)((deadline - now) / 1000000ull) + 1);
        if (n > 0) gty_buf_append(&g_in, bytes, (size_t)n);
    }
}

static void drain(void)
{
    char bytes[4096];

    while (gty_console_read(bytes, sizeof bytes, 20) > 0)
        ;
    gty_buf_clear(&g_in);
}

/* ------------------------------------------------------- class round trip */

/* Sends `query`, then a DA1 fence, and reports which of the two came back --
 * and how long it took, which turns out to be the more important half.
 *
 * "Answered" is not the same as "reached the terminal".  On Windows ConPTY
 * answers several queries from its own screen model without passing them on:
 * DA1 everywhere, the pixel size under Windows Terminal, DECRQM always.  Those
 * replies come back in a fraction of a millisecond, where a reply that
 * traveled to a terminal and back takes fifteen to forty.  Two orders of
 * magnitude apart, with nothing in between, so the elapsed time says which
 * happened -- and without it this tool reports "the class survives" about a
 * class that never left the pipe.
 *
 * That is not hypothetical: this file reported DCS as surviving to mintty on
 * the strength of a reply, and mintty draws no Sixel. */
static char g_trip[96];

static const char *round_trip(const char *query, size_t qlen, const char *reply)
{
    gty_buf   out;
    uint64_t t0;
    double   ms;

    memset(&out, 0, sizeof out);
    drain();
    gty_buf_append(&out, query, qlen);
    gty_buf_puts(&out, "\x1b[c");            /* the fence */
    emit(&out);
    gty_buf_free(&out);

    t0 = gty_time_ns();
    if (await(reply, 400)) {
        ms = (double)(gty_time_ns() - t0) / 1e6;
        if (ms < 5.0)
            snprintf(g_trip, sizeof g_trip,
                     "answered in %.1f ms -- too fast to have left the pipe",
                     ms);
        else
            snprintf(g_trip, sizeof g_trip, "answered in %.1f ms", ms);
        return g_trip;
    }
    /* The fence has had the same 400 ms; if it landed, the terminal is awake
       and simply never produced this reply. */
    return await("\x1b[?", 100) ? "no reply (but it answered the fence)"
                                : "silent (it answered nothing)";
}

/* ------------------------------------------------------------------ da1 */

/* What the device attributes reply actually said.
 *
 * "answered" above proves CSI survives the round trip; it does not say what
 * came back, and what came back is how the viewer decides whether to use
 * Sixel.  Attribute 4 is the Sixel bit.  Printing the whole list means the
 * decision can be checked from a report rather than reasoned about, and means
 * a terminal that advertises something unexpected is visible rather than
 * silently believed.
 */
static void device_attributes(void)
{
    gty_buf out;
    const char *p, *q;
    int sixel = 0;

    memset(&out, 0, sizeof out);
    drain();
    gty_buf_puts(&out, "\x1b[c");
    emit(&out);
    gty_buf_free(&out);

    say("");
    if (!await("\x1b[?", 400)) {
        say("device attributes -- no reply");
        say("");
        return;
    }
    p = find(g_in.data, g_in.len, "\x1b[?");
    if (!p) { say("device attributes -- no reply"); say(""); return; }
    p += 3;

    /* The reply is CSI ? a ; b ; c ... c -- a list of numbers.  Scan it for
       the one that matters rather than trying to name all of them. */
    for (q = p; *q && *q != 'c'; q++) {
        if (q == p || q[-1] == ';') {
            int v = atoi(q);
            if (v == 4) sixel = 1;
        }
    }

    say("device attributes -- what the terminal says it is");
    say("  CSI ? %.*s c", (int)(q - p), p);
    say("  attribute 4 (Sixel) %s -- this is what picks the Sixel backend",
        sixel ? "PRESENT" : "absent");
    say("");
}

/* --------------------------------------------------------- xtversion */

/* Asks the terminal to name itself: `CSI > 0 q`, answered with
   `DCS > | NAME ST`.
 *
 * Worth knowing because the viewer's other way of learning the terminal's
 * name is TERM_PROGRAM, and an environment variable is not a property of the
 * terminal.  It is inherited by every child process, so it says what terminal
 * you *were* in; and it does not cross an ssh connection at all, which is
 * exactly the case where the viewer has least to go on and falls back to
 * drawing with characters.  A reply here comes from the terminal on the other
 * end of the wire, whatever the environment says.
 *
 * The reply is DCS, which is the class ConPTY is known to drop in the
 * outbound direction -- so whether it survives *inbound* is a measurement and
 * not a deduction, and it is the whole point of asking here. */
static void xtversion(void)
{
    gty_buf out;
    const char *p, *q;

    memset(&out, 0, sizeof out);
    drain();
    gty_buf_puts(&out, "\x1b[>0q");
    gty_buf_puts(&out, "\x1b[c");            /* the same fence as above */
    emit(&out);
    gty_buf_free(&out);

    say("");
    say("xtversion -- does the terminal name itself?");
    if (!await("\x1bP>|", 400)) {
        say("  CSI > 0 q   %s",
            await("\x1b[?", 100) ? "no reply (but it answered the fence)"
                                : "silent (it answered nothing)");
        say("  -- so the terminal cannot be identified except by environment");
        say("");
        return;
    }
    p = find(g_in.data, g_in.len, "\x1bP>|");
    if (!p) { say("  CSI > 0 q   no reply"); say(""); return; }
    p += 4;
    for (q = p; (size_t)(q - g_in.data) < g_in.len && *q != '\x1b' &&
                *q != '\x07'; q++)
        ;
    say("  CSI > 0 q   %.*s", (int)(q - p), p);
    say("  -- a name that arrives over ssh, where TERM_PROGRAM does not");
    say("");
}

/* ------------------------------------------------------- window geometry */

/* The three geometry queries, and who answers them.
 *
 * On Windows this is not idle curiosity.  ConPTY sits between the program and
 * the terminal and answers `CSI 14t` itself, out of its own idea of a cell --
 * a nominal 10x20 -- so the pixel size that comes back describes ConPTY and
 * not the window.  Everything downstream believes it: the framebuffer is
 * sized from it, and so is the pixel aspect the view corrects for.
 *
 * `CSI 16t` asks for the cell directly.  If ConPTY does not implement it, it
 * may reach the terminal, and then the reply is the real cell -- which is
 * worth knowing whether or not it can be used, because the two answers
 * together say which of them is a fiction.
 *
 * Reply forms, all CSI, all ending in `t`:
 *
 *      CSI 4 ; height ; width t     to 14t, text area in pixels
 *      CSI 6 ; height ; width t     to 16t, one cell in pixels
 *      CSI 8 ; rows   ; cols  t     to 18t, text area in cells
 */
static int window_query(const char *query, char lead, int *first, int *second)
{
    gty_buf out;
    char   want[8];
    const char *p;

    memset(&out, 0, sizeof out);
    drain();
    gty_buf_puts(&out, query);
    gty_buf_puts(&out, "\x1b[c");            /* the same fence as above */
    emit(&out);
    gty_buf_free(&out);

    snprintf(want, sizeof want, "\x1b[%c;", lead);
    if (!await(want, 400)) return 0;

    p = find(g_in.data, g_in.len, want);
    if (!p) return 0;
    p += strlen(want);
    *first = atoi(p);
    while (*p && *p != ';') p++;
    if (*p != ';') return 0;
    *second = atoi(p + 1);
    return 1;
}

static void geometry(void)
{
    int px_h = 0, px_w = 0, cell_h = 0, cell_w = 0, rows = 0, cols = 0;
    int have_px, have_cell, have_cells;

    have_px    = window_query("\x1b[14t", '4', &px_h, &px_w);
    have_cell  = window_query("\x1b[16t", '6', &cell_h, &cell_w);
    have_cells = window_query("\x1b[18t", '8', &rows, &cols);

    say("");
    say("window geometry -- three questions about the same window");
    if (have_px)    say("  CSI 14t  text area   %d x %d px", px_w, px_h);
    else            say("  CSI 14t  text area   no reply");
    if (have_cell)  say("  CSI 16t  one cell    %d x %d px", cell_w, cell_h);
    else            say("  CSI 16t  one cell    no reply");
    if (have_cells) say("  CSI 18t  text area   %d x %d cells", cols, rows);
    else            say("  CSI 18t  text area   no reply");

    /* The cross-check that names the liar.  If the pixel area divided by the
       cell count is not the cell the terminal reports, then one of the two
       replies did not come from the terminal. */
    if (have_px && have_cells && rows > 0 && cols > 0) {
        int implied_w = px_w / cols, implied_h = px_h / rows;
        say("  14t / 18t implies a cell of %d x %d px", implied_w, implied_h);
        if (have_cell && (implied_w != cell_w || implied_h != cell_h))
            say("  -- and 16t disagrees, so the two answers have "
                "different authors");
        else if (have_cell)
            say("  -- and 16t agrees, so both came from the same place");
    }
    say("");
}

/* ------------------------------------------------------------ draw tests */

static uint8_t *flat_rgb(int w, int h, size_t *n)
{
    uint8_t *rgb;

    *n = (size_t)w * (size_t)h * 3;
    rgb = gty_xmalloc(*n);
    for (size_t i = 0; i < *n; i += 3) {
        rgb[i] = 200; rgb[i + 1] = 40; rgb[i + 2] = 40;
    }
    return rgb;
}

/* Each of these draws a flat red rectangle, and deliberately omits the flag
   that would keep the cursor still -- movement is the measurement. */
static void img_kitty(gty_buf *out, int w, int h)
{
    size_t   n, enc, off = 0;
    uint8_t *rgb = flat_rgb(w, h, &n);
    char    *b64 = gty_xmalloc(gty_base64_len(n));

    enc = gty_base64_encode(rgb, n, b64);
    /* Kitty carries a payload in 4096-byte chunks; m=1 means more follows. */
    while (off < enc) {
        size_t take = enc - off < 4096 ? enc - off : 4096;
        int    more = off + take < enc;

        if (off == 0) gty_buf_printf(out, "\x1b_Ga=T,f=24,s=%d,v=%d,m=%d;",
                                    w, h, more);
        else          gty_buf_printf(out, "\x1b_Gm=%d;", more);
        gty_buf_append(out, b64 + off, take);
        gty_buf_puts(out, "\x1b\\");
        off += take;
    }
    free(rgb);
    free(b64);
}

static void img_sixel(gty_buf *out, int w, int h)
{
    int bands = (h + 5) / 6;

    gty_buf_printf(out, "\x1bPq\"1;1;%d;%d#0;2;78;16;16", w, h);
    for (int b = 0; b < bands; b++) {
        gty_buf_printf(out, "#0!%d~", w);    /* all six rows of the band set */
        if (b + 1 < bands) gty_buf_puts(out, "-");
    }
    gty_buf_puts(out, "\x1b\\");
}

static void img_iterm(gty_buf *out, int w, int h)
{
    size_t   n, enc;
    uint8_t *rgb = flat_rgb(w, h, &n);
    gty_buf   png;
    char    *b64;

    memset(&png, 0, sizeof png);
    gty_png_encode(&png, rgb, w, h);
    b64 = gty_xmalloc(gty_base64_len(png.len));
    enc = gty_base64_encode(png.data, png.len, b64);

    gty_buf_printf(out, "\x1b]1337;File=inline=1;width=%dpx;height=%dpx;"
                       "preserveAspectRatio=0;size=%zu:", w, h, png.len);
    gty_buf_append(out, b64, enc);
    gty_buf_append(out, "\x07", 1);
    free(rgb);
    free(b64);
    gty_buf_free(&png);
}

/* The same image, but placed in a box measured in character cells, so the
   terminal scales it to fill that box.  Which is what the viewer does, and
   what img_iterm above does not -- so the difference between the two is the
   price of the scaling, and that is the number that decides whether sending
   a smaller picture is worth anything. */
static void img_iterm_cells(gty_buf *out, int w, int h, int cols, int rows)
{
    size_t   n, enc;
    uint8_t *rgb = flat_rgb(w, h, &n);
    gty_buf   png;
    char    *b64;

    memset(&png, 0, sizeof png);
    gty_png_encode(&png, rgb, w, h);
    b64 = gty_xmalloc(gty_base64_len(png.len));
    enc = gty_base64_encode(png.data, png.len, b64);

    gty_buf_printf(out, "\x1b]1337;File=inline=1;width=%d;height=%d;"
                       "preserveAspectRatio=0;doNotMoveCursor=1;size=%zu:",
                  cols, rows, png.len);
    gty_buf_append(out, b64, enc);
    gty_buf_append(out, "\x07", 1);
    free(rgb);
    free(b64);
    gty_buf_free(&png);
}

typedef void (*img_fn)(gty_buf *, int, int);

/* Home the cursor, draw, then ask where the cursor ended up.  Returns the row
   it reports, or 0 if it never answered.  Row 1 means nothing was drawn. */
static int draw_probe(img_fn fn, int w, int h, size_t *bytes)
{
    gty_buf      out;
    const char *p;
    int         row = 0;

    memset(&out, 0, sizeof out);
    drain();
    gty_buf_puts(&out, "\x1b[2J\x1b[1;1H");
    fn(&out, w, h);
    *bytes = out.len;
    gty_buf_puts(&out, "\x1b[6n");
    emit(&out);
    gty_buf_free(&out);

    if (!await("R", 900)) {
        row = 0;
    } else {
        /* The reply is ESC [ row ; col R.  Take the first CSI in the buffer. */
        p = find(g_in.data, g_in.len, "\x1b[");
        if (!p || sscanf(p + 2, "%d", &row) != 1) row = 0;
    }
    /* Take the image back down before the next measurement, so that one which
       did draw does not sit under the next one or outlive the run.  A Kitty
       placement lives in the terminal's image store rather than in the cells,
       so an erase does not touch it and it has to be deleted by name -- which
       is very likely why the first run of this tool ended up with a red screen
       that survived fifteen clears. */
    {
        static const char TIDY[] = "\x1b[2J\x1b[1;1H" "\x1b_Ga=d,d=A,q=2;\x1b\\";
        gty_console_write(TIDY, sizeof TIDY - 1);
    }
    return row;
}

static void draw_series(const char *name, img_fn fn)
{
    /* Spread roughly a decade apart, to bracket the limits worth suspecting:
       a few KB, ~64 KB, a few hundred KB, ~1 MB, and a full frame. */
    static const int SIZE[][2] = {
        { 32, 32 }, { 160, 96 }, { 240, 144 }, { 480, 288 },
        { 680, 408 }, { 960, 576 }, { 1600, 960 }
    };
    uint64_t dropped = gty_console_write_dropped();

    size_t best = 0, worst = 0;         /* largest that drew, smallest that did not */

    say("");
    say("  %s", name);
    /* Smallest first, and stop climbing at the first size that fails.  A
       length limit still shows up exactly -- it is the boundary between the
       last size that drew and the first that did not -- but a protocol that
       draws nothing costs the terminal four kilobytes instead of ten
       megabytes.  The first version of this sweep pushed roughly 30 MB of
       escape sequences that no terminal here could interpret, every one of
       which has to be buffered whole before it can be discarded, and that is
       the most likely reason a terminal fell over during a run. */
    for (size_t i = 0; i < sizeof SIZE / sizeof *SIZE; i++) {
        size_t bytes = 0;
        int    row = draw_probe(fn, SIZE[i][0], SIZE[i][1], &bytes);

        say("    %4dx%-4d %8zu bytes out   cursor row %-3d %s%s",
            SIZE[i][0], SIZE[i][1], bytes, row,
            row == 0 ? "no answer"
                     : row == 1 ? "cursor stayed" : "cursor moved",
            gty_console_write_dropped() > dropped ? "  [WRITE TRUNCATED]" : "");
        dropped = gty_console_write_dropped();

        if (row > 1) {
            best = bytes;
        } else {
            worst = bytes;
            if (i) say("    (stopping here: no point sending more)");
            break;
        }
    }

    /* The verdict, in one line, because this is the whole point of the run. */
    if (!best && !worst) say("    => no answer at any size");
    else if (!best)      say("    => the cursor never moved -- which is weaker "
                             "than \"never draws\"; see below");
    else if (!worst)     say("    => the cursor moved at every size tested");
    else                 say("    => LENGTH LIMIT: draws at %zu bytes, not at %zu."
                             "  Chunking would fix it.", best, worst);
}

/* ------------------------------------------------------- write throughput */

/* How long does it take to hand the terminal a frame, and what decides it?
 *
 * The viewer spends three fifths of a frame writing, and the obvious model --
 * a pipe costs by the byte -- predicts that a quarter of the bytes takes a
 * quarter of the time.  It does not: a 4881 KB frame writes in 38 ms and a
 * 1221 KB one in 27, four times fewer bytes for one and a half times less
 * time.  Something other than the byte count is being paid for, and which it
 * is decides whether there is anything left to win by sending less.
 *
 * So write two payloads of the same size and compare.  One is a real inline
 * image, which the terminal has to base64-decode, inflate, and scale to the
 * cells it was given.  The other is an OSC nobody implements: ConPTY parses
 * it and the terminal discards it, so it costs the pipe exactly what the
 * image costs the pipe and costs the terminal nothing.
 *
 * If the two run at the same speed, the bytes are the cost and sending fewer
 * of them is worth it.  If the chaff is much faster, the cost is the
 * terminal's picture-handling, and it is the size of the picture on screen
 * that matters rather than the size of the payload -- which would mean a
 * smaller font or a smaller window is the remedy to offer, and that
 * compressing the payload is worth even less than it already looked. */
static double write_ms(const char *p, size_t n)
{
    uint64_t t0 = gty_time_ns();

    gty_console_write(p, n);
    return (double)(gty_time_ns() - t0) / 1e6;
}

/* An OSC with a number nothing implements, padded to about `want` bytes. */
static void chaff(gty_buf *out, size_t want)
{
    size_t i;

    gty_buf_clear(out);
    gty_buf_puts(out, "\x1b]9997;");
    for (i = out->len; i < want; i++) gty_buf_append(out, "A", 1);
    gty_buf_append(out, "\x07", 1);
}

static void throughput(void)
{
    /* Sizes chosen so the largest is about a real frame at a large cell. */
    static const int SIDE[] = { 400, 700, 1000, 1400 };
    gty_buf img, junk;
    size_t i;
    int    cols = 80, rows = 24;

    memset(&img, 0, sizeof img);
    memset(&junk, 0, sizeof junk);

    say("");
    say("write throughput -- what is actually being paid for");
    say("  an inline image, and an OSC of the same size that the terminal");
    say("  discards.  Same bytes through the same pipe; only one of them is");
    say("  a picture.");
    say("");
    say("      bytes     chaff      as sent    scaled to the window");

    gty_console_size(&cols, &rows);
    for (i = 0; i < sizeof SIDE / sizeof *SIDE; i++) {
        double a, b, c;
        int    s = SIDE[i];

        gty_buf_clear(&img);
        img_iterm(&img, s, s);
        chaff(&junk, img.len);

        /* Home first, so a frame that moves the cursor does not scroll the
           report off the screen while it is being written. */
        gty_console_write("\x1b[H", 3);
        b = write_ms(junk.data, junk.len);
        gty_console_write("\x1b[H", 3);
        a = write_ms(img.data, img.len);

        gty_buf_clear(&img);
        img_iterm_cells(&img, s, s, cols, rows > 1 ? rows - 1 : 1);
        gty_console_write("\x1b[H", 3);
        c = write_ms(img.data, img.len);

        say("  %7zu KB  %6.1f ms   %6.1f ms   %6.1f ms",
            img.len / 1024, b, a, c);
    }
    gty_buf_free(&img);
    gty_buf_free(&junk);

    say("");
    say("");
    say("  chaff and \"as sent\" together say what the pipe costs: if they");
    say("  match, the bytes are the price and a smaller payload is worth");
    say("  having.  The third column is the same image asked to fill the");
    say("  whole window in cells, which is what the viewer sends, so what it");
    say("  costs over the second is the terminal's scaling -- work set by the");
    say("  size of the picture on screen rather than by the payload.  If that");
    say("  is large, halving the frame gives back most of what it saved, and");
    say("  the remedy to offer is a smaller font or a smaller window.");
}

/* ------------------------------------------------------------------ main */

/* The report so far, to passthru.txt.
 *
 * Twice: once as soon as the terminal has said what it is, and again at the
 * end.  It was once only at the end, and in Alacritty 0.17 on 15 November the
 * end did not come -- seven minutes into the drawing section the program was
 * still running and there was no file at all, so a run that had already
 * learned the two lines a terminal's row is made of handed back nothing.
 * The answers that cost four hundred milliseconds are now safe from the
 * section that can cost for ever. */
static int save_report(void)
{
    FILE *f = fopen("passthru.txt", "wb");

    if (!f) return 0;
    fwrite(g_report.data, 1, g_report.len, f);
    fclose(f);
    return 1;
}

int main(void)
{
    static const char CSIQ[]  = "\x1b[c";
    static const char OSC11[] = "\x1b]11;?\x1b\\";
    static const char DCSQ[]  = "\x1bP$qm\x1b\\";
    static const char APCQ[]  = "\x1b_Gi=777,s=1,v=1,a=q,t=d,f=24;AAAA\x1b\\";

    if (gty_console_init() != 0) {
        fprintf(stderr, "passthru: stdin/stdout is not a console\n");
        return 1;
    }

    say("");
    say("sequence class round trip -- does a reply come back?");
    say("  (and from where: under five milliseconds is ConPTY answering,");
    say("   not the terminal.  The CSI and DCS queries here are both ones");
    say("   ConPTY implements, so those two rows measure ConPTY and say");
    say("   nothing about what reaches the terminal.  There is no DCS query");
    say("   that could: one ConPTY knows it answers, one it does not it");
    say("   drops.  Only drawing settles that, which is further down.)");
    say("  CSI  ESC [ c              %s",
        round_trip(CSIQ, sizeof CSIQ - 1, "\x1b[?"));
    say("  OSC  ESC ] 11 ; ? ST      %s",
        round_trip(OSC11, sizeof OSC11 - 1, "\x1b]11;"));
    say("  DCS  ESC P $ q m ST       %s",
        round_trip(DCSQ, sizeof DCSQ - 1, "\x1bP"));
    say("  APC  ESC _ G a=q ... ST   %s",
        round_trip(APCQ, sizeof APCQ - 1, "\x1b_G"));

    device_attributes();
    xtversion();
    geometry();
    save_report();

    say("");
    say("did it draw? -- an inline image usually moves the cursor, so we ask");
    say("CSI 6n.  Read the answer carefully; the note underneath says why.");
    draw_series("kitty  (APC)", img_kitty);
    draw_series("sixel  (DCS)", img_sixel);
    draw_series("iterm2 (OSC)", img_iterm);

    say("");
    say("A cursor that moves is proof the image was decoded and given room.");
    say("A cursor that stays is NOT proof of the opposite, and this is the one");
    say("thing to know before believing a line above: on WezTerm the iTerm2");
    say("protocol reports a cursor that stayed, and photographs of the same");
    say("terminal show the image drawn perfectly.  Whatever answers CSI 6n on");
    say("Windows does not account for every kind of inline image, so for APC");
    say("and OSC images only a photograph settles it -- tools/shot.ps1 takes");
    say("one.  For Sixel the two have agreed everywhere it has been tried.");
    say("");
    throughput();

    say("A size whose cursor moves below a size whose cursor does not is a");
    say("length limit, and means the protocol works but a frame has to be");
    say("chunked to fit it.");
    say("");

    /* Only now is it safe to put anything on the screen.  Also written to a
       file, because a report that has to be retyped from a photograph is a
       report that arrives wrong. */
    gty_console_write("\x1b[2J\x1b[1;1H", 10);
    gty_console_write(g_report.data, g_report.len);
    gty_console_restore();

    if (save_report()) printf("(also written to passthru.txt)\n");

    gty_buf_free(&g_report);
    gty_buf_free(&g_in);
    return 0;
}
