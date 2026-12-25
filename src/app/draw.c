/* draw.c -- everything that turns the application's state into a frame.
 *
 * The other half of app.c.  It reads state and writes pixels and characters;
 * it never changes what is being shown.  That one-way relationship is why the
 * split is here rather than somewhere else, and internal.h is the whole of
 * what the two halves say to each other.
 *
 * The frame on screen and the frame written to a PNG are composed by the same
 * function, so an exported image cannot drift from what the user was looking
 * at.
 */

#include "app/internal.h"
#include "data/vector.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app/help.h"
#include "geo/geo.h"
#include "render/hillshade.h"
#include "render/overlay.h"
#include "platform/platform.h"
#include "util/log.h"
#include "util/png.h"
#include "util/util.h"

/* ------------------------------------------------ buffers the drawing owns

   These three were declared in internal.h and defined in app.c until it was
   counted: app.c never called any of them.  A name in that header is meant to
   be one half of this file calling the other, and a function only ever used
   here is not that -- it is a function that was written on the wrong side.
   Three names off the seam, which was eighteen. */

/* One float per framebuffer pixel per channel, grown with the window.
 *
 * Shared by the difference and the ternary composite so that a window which
 * grew while one of them was off still finds room when the other is turned
 * on.  They are never both on, so three buffers is the most that is ever
 * needed at once.
 *
 * That last sentence is an assumption about app.c holding here in draw.c,
 * and for a long time nothing checked it -- the swipe, difference and
 * ternary tests each drove one mode alone.  It is checked now, by
 * test_composites_are_exclusive, which is the test to look at if this
 * ever needs a fourth buffer. */
static void ensure_channels(gty_app *a, size_t n)
{
    if (n <= a->dcap && a->dbuf && a->dtmp && a->tbuf && a->dcov) return;
    free(a->dbuf);
    free(a->dtmp);
    free(a->tbuf);
    free(a->dcov);
    a->dbuf = gty_xmalloc(n * sizeof *a->dbuf);
    a->dtmp = gty_xmalloc(n * sizeof *a->dtmp);
    a->tbuf = gty_xmalloc(n * sizeof *a->tbuf);
    a->dcov = gty_xmalloc(n * sizeof *a->dcov);
    a->dcap = n;
}

/* The same, for the shading: one value and one lit fraction per framebuffer
 * pixel.
 *
 * Separate from the three above because the shading is not exclusive with
 * them -- a difference can be shaded, and the difference is already using
 * dbuf for its result -- and because it is only allocated by a session that
 * asks for it. */
static void ensure_shade(gty_app *a, size_t n)
{
    if (n <= a->shcap && a->vbuf && a->shbuf) return;
    free(a->vbuf);
    free(a->shbuf);
    a->vbuf = gty_xmalloc(n * sizeof *a->vbuf);
    a->shbuf = gty_xmalloc(n * sizeof *a->shbuf);
    a->shcap = n;
}

/* Where the swipe line falls, in a picture `w` columns wide.
 *
 * The width is a parameter because there are two answers and both are needed.
 * The renderer splits the *image* it is drawing into; the readout compares
 * against probe_sx, which handle_mouse puts in the *view's* coordinates.
 * Those agree for every full frame and differ by a factor of two for the
 * frame after a softened one -- draw_frame renders a moving view into a
 * half-size image and puts the fine view straight back.
 *
 * It read a->img for both, so the readout compared a view coordinate against
 * an image column: with the swipe on and the view moving, everything from a
 * quarter of the way across reported the right-hand file, including half of
 * the left-hand picture.  Naming one survey's number under the other's is the
 * single thing a comparison must not do. */
static int swipe_column(const gty_app *a, int w)
{
    int x = (int)(a->swipe_at * w + 0.5);

    if (x < 1) x = 1;
    if (x > w - 1) x = w - 1;
    return x;
}

/* Folds `src` to `width` columns, breaking at spaces and keeping the
   indentation of the line being broken.
 *
 * Truncating instead would be four lines rather than thirty, and would lose
 * text silently in a narrow window -- which is the one situation where
 * somebody is most likely to be reading the help on a machine they do not
 * control. */
/* Fills the gathered paragraph to the window and empties it. */
static void flush_para(gty_buf *dst, gty_buf *para, int width, int indent)
{
    if (!para->len) return;
    gty_wrap_line(dst, (const char *)para->data, para->len, indent, width);
    para->len = 0;
}

static void wrap_into(gty_buf *dst, const char *src, size_t len, int width)
{
    const char *p = src, *end = src + len;
    gty_buf      para;          /* a paragraph, joined back into one string */
    int         para_indent = 0;

    if (width < 8) width = 8;
    memset(&para, 0, sizeof para);

    while (p <= end) {
        const char *nl = p < end ? memchr(p, '\n', (size_t)(end - p)) : NULL;
        const char *stop = nl ? nl : end;
        size_t      llen = (size_t)(stop - p);
        int         indent = 0;
        int         preformatted, blank;

        while ((size_t)indent < llen && p[indent] == ' ' && indent < width / 2)
            indent++;
        blank = llen == 0;
        /* Indented four or more is a table row or an example: laid out by
           hand, and reflowing it would destroy the columns.  Everything else
           is prose. */
        preformatted = !blank && indent >= 4;

        if (!blank && !preformatted) {
            /* Gather the paragraph rather than emitting the line.  The source
               is wrapped to seventy-two columns, and re-wrapping each of its
               lines separately at some other width gives one long line and
               one short one alternating -- filled text has to be filled from
               the whole paragraph. */
            /* Every line the manual generates carries a two-space margin.
               Joined as it stands that margin lands in the middle of a
               sentence, so it is taken off here and put back once, when the
               filled paragraph is emitted. */
            if (para.len) {
                gty_buf_append(&para, " ", 1);
                gty_buf_append(&para, p + indent, llen - (size_t)indent);
            } else {
                para_indent = indent;
                gty_buf_append(&para, p, llen);
            }
        } else {
            flush_para(dst, &para, width, para_indent);
            if (blank) {
                gty_buf_append(dst, "\n", 1);
            } else {
                gty_wrap_line(dst, p, llen, indent, width);
            }
        }

        if (!nl) break;
        p = nl + 1;
    }
    flush_para(dst, &para, width, para_indent);
    gty_buf_free(&para);
}

/* Everything that answers "why is it slow" or "why does it look like that".
 *
 * All of it already existed -- in the cache, in the terminal capabilities, in
 * the view -- and none of it was reachable from inside the program.  A number
 * that only a debugger can see is not a diagnostic. */
/* `:stats`, one function per heading.
 *
   It was one function of a hundred and eighty-seven lines, and the values it
   needed were all declared at the top of it: the cache statistics twenty
   lines from the only section that reads them, the frame history a hundred
   lines from the only loop that walks it.  The headings were already the
   structure; these are the same headings. */
static void stats_terminal(gty_app *a, gty_buf *out)
{
    const char *prog = getenv("TERM_PROGRAM");

    gty_buf_printf(out, "  terminal\n");
    /* There may not be one.  `geotty --print stats` runs without attaching to a
       terminal at all, and this used to report a cell size "(from the
       terminal)" and a query "answered no" as though both had happened --
       which is the diagnostic asserting the thing it is there to find out.
       Nothing was asked, so say that instead of answering for it. */
    if (!a->term_active) {
        gty_buf_printf(out, "    none attached -- these are the defaults, not "
                           "a measurement\n");
        gty_buf_printf(out, "    %s, %dx%d cells, cell %dx%d px\n",
                      a->gfx->name, a->term.cols, a->term.rows,
                      a->term.cell_w, a->term.cell_h);
    } else {
        gty_buf_printf(out, "    %s, %dx%d cells, cell %dx%d px%s\n",
                      a->gfx->name, a->term.cols, a->term.rows,
                      a->term.cell_w, a->term.cell_h,
                      gty_term_cell_forced(&a->term) ? "  (set by hand)"
                      : a->caps.px_local ? "  (from ConPTY, not the terminal)"
                                         : "  (from the terminal)");
    }
    /* The character cell, above, and the grid the backend cuts it into, here.
     *
     * These were one line and it printed the *backend's* grid under the
     * heading "terminal", so a sextant session was told its terminal's cell
     * was 2x3 pixels.  That is the one number a person consulting this panel
     * about a text backend actually needs, and it was the one number the
     * panel did not have.
     *
     * And whether the one divides by the other, which is the commonest reason
     * a text picture looks subtly wrong: a cell the grid does not divide has
     * to be rounded, so one row or column of subpixels is a pixel short in
     * every cell.  Spelled out rather than left to arithmetic, because somebody
     * reading a diagnostic should not have to do any. */
    {
        int gw = a->gfx->cell_w, gh = a->gfx->cell_h;
        int uw = gw > 1 && a->term.cell_w % gw != 0;
        int uh = gh > 1 && a->term.cell_h % gh != 0;

        /* Only for a backend whose grid is its own.  A pixel backend's cell
           *is* the terminal's, so "subdivided 10x20 -- divides exactly" is
           true and says nothing. */
        if (a->gfx->fixed_cell)
            gty_buf_printf(out, "    subdivided %dx%d%s%s\n", gw, gh,
                          (uw || uh) ? " -- uneven " : " -- divides exactly",
                          !(uw || uh) ? ""
                          : uw && uh ? "rows and columns"
                          : uw ? "columns" : "rows");
    }
    gty_buf_printf(out, "    framebuffer %dx%d\n", a->img.w, a->img.h);
    if (a->term_active) {
        gty_buf_printf(out, "    query answered %s, sixel %s\n",
                      a->caps.answered ? "yes" : "no",
                      a->caps.sixel ? "yes" : "no");
        /* Who answered, which is not the same question and is usually the
           more useful one.  A reply that came back faster than anything
           could travel was written by ConPTY, and describes ConPTY: the
           Sixel bit then says whether the *pipe* will carry Sixel rather
           than whether the terminal can draw it.  That is the right thing
           to switch on, and the wrong thing to report as the terminal's. */
        if (a->caps.da_local)
            gty_buf_printf(out, "      attributes came from ConPTY, not the "
                               "terminal\n");
    }
    else
        gty_buf_printf(out, "    nothing was asked\n");
    /* How many colors the stream is allowed to ask for, and where that
       came from.  There is no query for it, so it is read from two
       environment variables -- and "why are the colors wrong" is answered by
       those two names far more often than by anything else here. */
    {
        int d = gty_term_colors();
        const char *ct = getenv("COLORTERM"), *tm = getenv("TERM");
        /* Two lines, and each value clipped.  These come from the
           environment, so their length is somebody else's decision -- and a
           diagnostic that runs off the side of an eighty-column window is
           hiding the thing it was opened to show.  Both variables are ASCII
           by their own specifications, so counting bytes is counting
           columns here. */
        gty_buf_printf(out, "    colors %s  %s\n",
                      d == GTY_COLOR_TRUE ? "24-bit"
                          : d == GTY_COLOR_256 ? "256" : "16",
                      gty_term_colors_forced() ? "(set by hand)"
                                              : "(from the environment)");
        gty_buf_printf(out, "      COLORTERM=%.25s%s  TERM=%.25s%s\n",
                      ct && *ct ? ct : "(unset)",
                      ct && strlen(ct) > 25 ? ">" : "",
                      tm && *tm ? tm : "(unset)",
                      tm && strlen(tm) > 25 ? ">" : "");
    }
    if (gty_console_write_dropped())
        gty_buf_printf(out, "    %llu bytes of frames never left this "
                           "process\n",
                      (unsigned long long)gty_console_write_dropped());
    /* What the terminal called itself when asked, which is a different and
       better thing than what the environment claims -- it comes from the
       terminal on the other end of the wire, and it crosses an ssh
       connection.  Listed first for that reason: when both are here and they
       disagree, this is the one to believe. */
    if (a->term_active)
        gty_buf_printf(out, "    says it is %.40s%s\n",
                      a->caps.name[0] ? a->caps.name : "(did not answer)",
                      strlen(a->caps.name) > 40 ? ">" : "");
    /* Clipped for the same reason as the two above: the value is somebody
       else's to choose and the window is eighty columns wide. */
    gty_buf_printf(out, "    TERM_PROGRAM=%.32s%s  WT_SESSION=%s\n",
                  prog && *prog ? prog : "(unset)",
                  prog && strlen(prog) > 32 ? ">" : "",
                  getenv("WT_SESSION") ? "set" : "(unset)");
    gty_buf_printf(out, "\n");
}

static void stats_view(gty_app *a, gty_buf *out)
{
    gty_buf_printf(out, "  view\n");
    gty_buf_printf(out, "    scale %.4g  (level %d of %d)\n",
                  a->view.scale,
                  gty_view_level(&a->view, a->raster->nlevels),
                  a->raster->nlevels);
    gty_buf_printf(out, "    center %.1f, %.1f  of %lldx%lld\n",
                  a->view.cx, a->view.cy,
                  (long long)a->raster->width, (long long)a->raster->height);
    gty_buf_printf(out, "\n");
}

static void stats_tiles(gty_app *a, gty_buf *out)
{
    gty_cache_stats cs;

    gty_cache_get_stats(a->cache, &cs);
    gty_buf_printf(out, "  tiles\n");
    /* "2.0 MB of 1 MB" is not a mistake and is the one line here somebody
       would read as one: the cache is floored at eight tiles for the reason
       gty_cache_create gives, so a budget under that is rounded up.  Said
       where it is seen, and said as what it costs -- the floor is a
       capacity, so it shows before any of it is used, and the number worth
       having is the ceiling it really has rather than the one asked for. */
    {
        double hold = (double)cs.capacity * (double)a->raster->tile_w *
                      (double)a->raster->tile_h * (double)sizeof(float);

        if (hold > (double)a->cache_bytes)
            gty_buf_printf(out, "    resident %d of %d   %.1f MB of %.0f MB"
                               "  (eight tiles is the floor: up to %.1f MB)\n",
                          cs.resident, cs.capacity, cs.bytes / 1048576.0,
                          a->cache_bytes / 1048576.0, hold / 1048576.0);
        else
            gty_buf_printf(out, "    resident %d of %d   %.1f MB of %.0f MB\n",
                          cs.resident, cs.capacity, cs.bytes / 1048576.0,
                          a->cache_bytes / 1048576.0);
    }
    if (cs.failed)
        gty_buf_printf(out, "    %lld tiles could not be read and were drawn "
                           "as nodata\n", (long long)cs.failed);
    if (cs.hits + cs.misses > 0)
        gty_buf_printf(out, "    hits %lld  misses %lld  evictions %lld"
                           "   (%.2f%% hit)\n",
                      (long long)cs.hits, (long long)cs.misses,
                      (long long)cs.evictions,
                      100.0 * (double)cs.hits / (double)(cs.hits + cs.misses));
    else
        /* Empty is a true answer and a useless one.  Say what would make it
           measure something rather than leaving somebody to guess that this
           tool has to be given work before it can report on it. */
        gty_buf_printf(out, "    nothing read yet -- put a --render or a"
                           " --print value ahead of this one\n");
    gty_buf_printf(out, "    %d loading, %d pending\n", cs.loading, a->pending);
    if (a->workers > 0)
        gty_buf_printf(out, "    %d reader thread%s\n", a->workers,
                      a->workers == 1 ? "" : "s");
    else
        gty_buf_printf(out, "    reading on the main thread (--workers 0)\n");
    gty_buf_printf(out, "\n");
}

static void stats_frames(gty_app *a, gty_buf *out)
{
    int    nf = (int)(sizeof a->frame_hist / sizeof a->frame_hist[0]);
    int    have = a->frame_n < nf ? a->frame_n : nf;
    double lo = 0.0, hi = 0.0, sum = 0.0;
    int    i;

    gty_buf_printf(out, "  frames\n");
    if (have > 0) {
        lo = hi = a->frame_hist[0];
        for (i = 0; i < have; i++) {
            double v = a->frame_hist[i];
            if (v < lo) lo = v;
            if (v > hi) hi = v;
            sum += v;
        }
        gty_buf_printf(out, "    last %.1f ms   over the last %d: "
                           "%.1f min, %.1f mean, %.1f max\n",
                      a->frame_ms, have, lo, sum / have, hi);
        /* Which third of it, because the answer decides what to do next
           and is not guessable from the total.  The write is the one
           nobody thinks of: it does not show up in a profiler, and at a
           large cell size it is most of the frame. */
        gty_buf_printf(out, "    render %.1f  encode %.1f  write %.1f"
                           "   (%.0f KB to the terminal)\n",
                      a->frame_render_ms, a->frame_encode_ms,
                      a->frame_write_ms, (double)a->frame_bytes / 1024.0);
        /* A picture that is soft on purpose looks exactly like one that
           is soft by accident, so the diagnostics have to be the
           difference. */
        if (a->img.w != a->fb_w || a->img.h != a->fb_h)
            gty_buf_printf(out, "    drawn %dx%d into %dx%d -- half detail"
                               " while moving, sharp when the keys stop\n",
                          a->img.w, a->img.h, a->fb_w, a->fb_h);
    } else {
        gty_buf_printf(out, "    none drawn to a terminal yet"
                           "   (gtybench times a headless render)\n");
    }
    gty_buf_printf(out, "\n");
}

static void stats_datasets(gty_app *a, gty_buf *out)
{
    int i;

    gty_buf_printf(out, "  datasets\n");
    for (i = 0; i < a->nds; i++)
        /* Hidden is worth a word.  `layers hide` takes a dataset out of
           the picture and leaves it open, so a list that showed only the
           names would tell a script the layer is being drawn when it is
           not -- and a stack is the one arrangement where that cannot be
           seen by counting. */
        gty_buf_printf(out, "    %c %d  %s%s\n", i == a->cur ? '>' : ' ',
                      i + 1, a->ds[i].raster->name,
                      a->ds[i].shown ? "" : "  (hidden)");

    /* All four composites, not the two that happened to be written first.
       draw_frame picks between them by precedence and returns, so exactly
       one of these can be true, and which one it is decides what every
       pixel on the screen means.  A script asking --print stats what it is
       looking at was told about a difference and a swipe and left to guess
       at a ternary or a stack. */
    if (a->ternary) gty_buf_printf(out, "    %s -- 1 red, 2 green, "
                                       "3 blue\n",
                                  a->ternary == GTY_COMPOSE_RGB ? "rgb"
                                                               : "ternary");
    if (a->stack)   gty_buf_printf(out, "    stacked -- drawn bottom to "
                                       "top\n");
    if (a->diff)  gty_buf_printf(out, "    showing the difference\n");
    if (a->swipe) gty_buf_printf(out, "    swiping at %.2f\n", a->swipe_at);
    if (a->blink) gty_buf_printf(out, "    blinking every %.3g s\n",
                                a->blink / 1000.0);
    gty_buf_printf(out, "\n");
}

static void stats_log(gty_buf *out)
{
    gty_buf_printf(out, "  log\n");
    if (gty_log_path()) gty_buf_printf(out, "    writing to %s\n",
                                     gty_log_path());
    else gty_buf_printf(out, "    off   (:log FILE, or set GEOTTY_LOG)\n");
}

static void render_stats(gty_app *a, gty_buf *out)
{
    gty_buf_printf(out, "  Diagnostics\n\n");
    stats_terminal(a, out);
    stats_view(a, out);
    stats_tiles(a, out);
    stats_frames(a, out);
    stats_datasets(a, out);
    stats_log(out);
}

/* Anything the viewer would show as words, as words.
 *
 * The panels and the status line already compose text and then position it;
 * this hands the text to a caller with nowhere to position it -- a script, or
 * a program driving this one.  Without it a viewer driven from a command line
 * could be told everything and asked nothing.
 *
 * Returns 0 if `what` named something. */
static int curve_measure(gty_app *a, int wait, const gty_raster **of);
static void meta_text(const gty_raster *r, gty_buf *out, const char *lead);

int gty_app_print(gty_app *a, const char *what, gty_buf *out)
{
    if (strcmp(what, "status") == 0) {
        char line[640];
        char held[sizeof a->status];

        /* The readout, not whatever the screen would be showing instead.
         *
           A message displaces the readout on screen, which is what a status
           line is for; status_text does that for both callers and the agent
           path inherited it.  But the agent topic gives the two their own
           names -- `status` is "the whole readout line" and `messages` is
           "what the status line said and lost" -- and sharing one buffer
           collapsed them.  Any file without pyramids answered --print
           status with the gdaladdo advice, and asking for both printed that
           sentence twice and the readout not at all, which is the one shape
           a script cannot recover from: the answers come in the order asked,
           so two prints must be two answers.

           Put back afterward rather than cleared: a --render later on the
           same command line still draws the message, and the ring that
           --print messages reads is a different store, so nothing is lost
           by taking it out of this one answer. */
        memcpy(held, a->status, sizeof held);
        a->status[0] = 0;
        status_text(a, line, (int)sizeof line, 1, 0);
        memcpy(a->status, held, sizeof held);
        gty_buf_printf(out, "%s\n", line);
        return 0;
    }
    /* One answer, no sentence around it.  A program asking what is at a
       place wants a number it can use, not a line to take apart -- and the
       words for "there is nothing there" have to be distinguishable from a
       number, which is why they are the same words the screen uses. */
    if (strcmp(what, "value") == 0) {
        gty_readout r;

        probe_readout(a, 1, &r);
        /* The number, not the number the status line drew.
         *
         * valtxt is %.6g because it goes in a narrow line a person
         * skims, and this handed a script the same rounding: band 22
         * of the geodawn survey reads 48439.7 where the file holds
         * more, so figures of real data left the agent path to make a
         * status line fit.  The header for gty_readout states the rule
         * -- "the status line dresses this up in a sentence; a script
         * asking for one number wants it undressed" -- and the
         * difference branch below had always followed it while this
         * branch did not.
         *
         * Nine figures, matching that branch: it round-trips a float32
         * sample exactly, and the seventeen a float64 would need
         * prints 48439.699999999997 for the far commoner case, which
         * is worse for every use a script has.  A float64 raster is
         * not round-tripped here, and that is the trade rather than an
         * oversight.
         *
         * The words stay the words the screen uses: "there is nothing
         * there" has to stay distinguishable from a number, and
         * have_value is set exactly where a number was produced. */
        if (r.differencing) {
            if (r.have_value && r.have_b)
                gty_buf_printf(out, "%.9g\n", r.value - r.bvalue);
            else
                gty_buf_printf(out, "--\n");
        } else if (r.have_value) {
            gty_buf_printf(out, "%.9g\n", r.value);
        } else {
            gty_buf_printf(out, "%s\n", r.valtxt);
        }
        return 0;
    }
    /* A line a band: its number, its value, and its name where it has one.
       The name last, because it is the one that may have spaces in it. */
    if (strcmp(what, "curve") == 0) {
        const gty_raster *r;
        int i, inside = curve_measure(a, 1, &r);

        for (i = 0; i < a->curve_n; i++) {
            const char *name = gty_raster_band_name(r, i);
            char        v[32];

            if (a->curve_v[i] == a->curve_v[i])
                snprintf(v, sizeof v, "%.9g", (double)a->curve_v[i]);
            else
                snprintf(v, sizeof v, "%s", inside ? "nodata" : "--");
            gty_buf_printf(out, name && *name ? "%d %s %s\n" : "%d %s\n",
                           i + 1, v, name);
        }
        return 0;
    }
    if (strcmp(what, "position") == 0) {
        gty_readout r;

        probe_readout(a, 0, &r);
        gty_buf_printf(out, "%s\n", r.coord);
        return 0;
    }
    /* The zoom at which every sample is drawn the same height, as the N of
       N:1.  Multiples of it are even too, and 0 means there is no such zoom.
     *
       Here because a program driving geotty has the same question a person does
       and no status line to read it from: the answer is announced once, when
       the backend is chosen, and a script that set the backend on the
       command line never saw it.  It also lets tools\gridcheck.ps1 compare
       what geotty predicts against what a photograph shows, instead of printing
       both and leaving the comparison to whoever is reading.
     *
       A pixel backend answers 1, not 0.  It has no character cell to divide,
       which is what 0 used to be saying, but that is not the question --
       iterm and sixel are both handed a framebuffer of exactly cols*cell_w
       by rows*cell_h and send it at that size, so one framebuffer pixel is
       one screen pixel and every whole ratio draws every sample alike.
       Photographed in iterm, which is the one of the two WezTerm will draw:
       1:1 gave runs of 1 pixel, 2:1 of 2, 3:1 of 3, 4:1 of 4, and 1.41:1
       alternated 1 and 2.  Answering 0 there told a caller nothing where
       the truth is the most permissive answer there is.
     *
       That was found by gridcheck rather than by reading: it expected uneven
       at every whole ratio, because 0 means no multiple qualifies, and
       reported four mismatches out of five. */
    if (strcmp(what, "evenzoom") == 0) {
        int n = !a->gfx                ? 0
              : !a->gfx->fixed_cell    ? 1
              : even_zoom(a->term.cell_w, a->term.cell_h,
                          a->gfx->cell_w, a->gfx->cell_h);
        gty_buf_printf(out, "%d\n", n);
        return 0;
    }
    if (strcmp(what, "level") == 0) {
        gty_readout r;

        probe_readout(a, 0, &r);
        gty_buf_printf(out, "%d\n", r.level);
        return 0;
    }
    /* Three answers shaped for the next program rather than for a reader.
     *
       info says all of this already, in a layout a person skims -- and a
       pipeline that wants the system has to cut "EPSG:32755" out of the
       eighth line of it, which is a parser somebody writes once per script
       and gets wrong when the file has bands.  Each of these is one line
       holding exactly what another tool's argument takes:

           cs2cs $(geotty --print crs f) EPSG:4326
           gdalwarp -te $(geotty --print extent f) ...
           gdalwarp -te $(geotty --print region day2.geotty) ...

       crs is a code where there is one, because a code is the one spelling
       every tool agrees on.  A file that names a system with no code gets
       the name back, which is for a person and will be refused by cs2cs --
       loudly, which is the right way for that to fail.  A file that records
       nothing answers none: a word, so it cannot be mistaken for a system,
       the same bargain value makes with nodata. */
    if (strcmp(what, "crs") == 0) {
        const gty_raster *r = a->raster;

        if (strncmp(r->crs, "EPSG:", 5) == 0)
            gty_buf_printf(out, "%s\n", r->crs);
        else if (a->proj.kind != GTY_PROJ_NONE && a->proj.epsg > 0)
            gty_buf_printf(out, "EPSG:%d\n", a->proj.epsg);
        else if (gty_proj_epsg_from_name(r->crs) > 0)
            gty_buf_printf(out, "EPSG:%d\n", gty_proj_epsg_from_name(r->crs));
        else
            gty_buf_printf(out, "%s\n", r->crs[0] ? r->crs : "none");
        return 0;
    }
    /* xmin ymin xmax ymax, which is the order gdalwarp -te and ogr2ogr
       -spat both take.  %.15g rather than info's four decimals: it prints
       500000 as 500000 and a degree to more places than a survey has, and
       a number meant for another program should not have been rounded for
       a column. */
    if (strcmp(what, "extent") == 0) {
        const gty_raster *r = a->raster;
        /* A survey's is its readings', not the window's drawn round them. */
        const gty_vector *vec = gty_raster_vector(r);
        gty_extent e = vec ? vec->extent
                           : gty_gt_extent(&r->gt, (double)r->width,
                                           (double)r->height);

        gty_buf_printf(out, "%.15g %.15g %.15g %.15g\n",
                      e.xmin, e.ymin, e.xmax, e.ymax);
        return 0;
    }
    /* The box somebody drew, in the same shape -- so looking is how the
       numbers for a crop are chosen and another program does the cutting.
       The same two corners a session writes, through the same transform,
       sorted because -te wants them sorted and a box has no direction.
       none for no box, a line included: two ends are not an extent. */
    if (strcmp(what, "region") == 0) {
        double ax, ay, cx, cy;

        if (a->mode != GTY_MODE_REGION) {
            gty_buf_printf(out, "none\n");
            return 0;
        }
        gty_gt_apply(&a->raster->gt, a->anchor_x, a->anchor_y, &ax, &ay);
        gty_gt_apply(&a->raster->gt, a->cur_x, a->cur_y, &cx, &cy);
        gty_buf_printf(out, "%.15g %.15g %.15g %.15g\n",
                      ax < cx ? ax : cx, ay < cy ? ay : cy,
                      ax < cx ? cx : ax, ay < cy ? cy : ay);
        return 0;
    }
    if (strcmp(what, "info") == 0)  { info_text(a, out, 0); return 0; }
    if (strcmp(what, "feature") == 0) {
        gty_readout r;

        probe_readout(a, 1, &r);
        gty_buf_printf(out, "%s\n", r.said ? r.said : "--");
        return 0;
    }
    if (strcmp(what, "meta") == 0)  { meta_text(a->raster, out, ""); return 0; }
    if (strcmp(what, "stats") == 0) { render_stats(a, out); return 0; }
    if (strcmp(what, "buffers") == 0) { buffers_text(a, out); return 0; }
    if (strcmp(what, "layers") == 0)  { layers_text(a, out);  return 0; }
    if (strcmp(what, "messages") == 0) {
        int first = a->nmsg > GTY_NMSG ? a->nmsg - GTY_NMSG : 0, i;
        for (i = first; i < a->nmsg; i++)
            gty_buf_printf(out, "%s\n", a->msg[i % GTY_NMSG]);
        return 0;
    }
    return -1;
}

void log_stats(gty_app *a)
{
    gty_buf      b;
    const char *p, *end;

    if (!gty_log_path() || !a->cache || !a->raster) return;

    memset(&b, 0, sizeof b);
    render_stats(a, &b);

    /* One log line per line of the panel, so the log reads the same way the
       screen does. */
    p = (const char *)b.data;
    end = p + b.len;
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        size_t      len = nl ? (size_t)(nl - p) : (size_t)(end - p);

        if (len) gty_log("%.*s", (int)len, p);
        if (!nl) break;
        p = nl + 1;
    }
    gty_buf_free(&b);
}

/* Renders the open topic into the panel buffer, wrapped to the window, and
 * counts the lines it came to.
 *
 * The text is generated rather than stored so that the help and the command
 * table cannot disagree; the cost is a few kilobytes of formatting, paid when
 * the panel opens or the window changes width. */
/* Defined with the rest of the metadata screen, below.  Declared here
   because the panel that shows it is generated above it, and moving either
   would separate info_compose from info_text, which are one text in two
   shapes. */
static void info_compose(gty_app *a, gty_buf *out);

int help_is_live(const gty_app *a)
{
    return a->help_kind == GTY_HELP_STATS ||
           a->help_kind == GTY_HELP_MESSAGES ||
           a->help_kind == GTY_HELP_BUFFERS ||
           a->help_kind == GTY_HELP_LAYERS ||
           a->help_kind == GTY_HELP_INFO;
}

/* vim's :ls, into a buffer the caller owns.
 *
 * A function rather than a block inside render_help, so that the panel
 * and --print buffers cannot come to say different things -- which is
 * how info_text and render_stats are already arranged, and :ls was the
 * one list of the four with no way to ask it from a script. */
void buffers_text(gty_app *a, gty_buf *out)
{
    /* vim's :ls, with vim's marks: % is this buffer, # the one B flips
       to, + an unwritten session.  The current buffer's row reads the
       live fields -- its parked slot is stale by design. */
    int i;

    gty_buf_printf(out, "  Buffers\n\n");
    for (i = 0; i < a->nbufs; i++) {
        const gty_buffer  *b    = &a->bufs[i];
        int               live = i == a->curbuf;
        const gty_dataset *ds   = live ? a->ds : b->ds;
        const char *path = live ? a->session_path : b->session_path;
        const char *crs  = live ? a->crs : b->crs;
        int         nds  = live ? a->nds : b->nds;
        int         dirt = live ? gty_session_dirty(a) : b->dirty;
        char        name[40];

        if (!b->used) continue;
        /* What the buffer holds, when it has no session name yet.
         *
           "[no session]" is true and it is not the question.  The
           topic's own framing is that buffers are for different
           grounds -- another project, another area -- so two of them
           reading "1 [no session]" and "2 [no session]" leave the
           reader to tell a magnetic survey from a shapefile by its
           EPSG code.  vim shows [No Name] only for a buffer with no
           file in it; one holding a file shows the file.

           The first dataset's name, and how many more, because a
           stacked buffer has no single name and the count is already
           in the row after this one.  A written session still wins:
           that is the name the user chose and the name :w goes to. */
        if (path[0])
            snprintf(name, sizeof name, "%s", path);
        else if (nds > 1)
            snprintf(name, sizeof name, "%s +%d",
                     ds[0].raster->name, nds - 1);
        else if (nds == 1)
            snprintf(name, sizeof name, "%s", ds[0].raster->name);
        else
            snprintf(name, sizeof name, "[empty]");
        /* Four spaces of lead, not two: wrap_into reads a two-space
           line as prose and joins it into the next -- a session path
           long enough to wrap turned two rows into one reflowed
           paragraph.  Four says "laid out by hand", which this is. */
        /* Twenty-six and twenty-two.  The name column was thirty-two
           when it held a session path and almost always held "[no
           session]" instead; now it holds a dataset name, which is
           shorter.  The system column was twelve, which fits an EPSG
           code and not "WGS 84 / UTM zone 11N" -- so a buffer holding
           a Geosoft grid pushed the count out of line with every
           other row.  Both are the widest real case and neither
           truncates: something longer costs the alignment of one row,
           which is what it cost before for every one of them. */
        gty_buf_printf(out, "    %d %c%c %-26s %-22s %d dataset%s\n",
                      i + 1,
                      live ? '%' : (i == a->altbuf ? '#' : ' '),
                      dirt ? '+' : ' ',
                      name, crs[0] ? crs : "-",
                      nds, nds == 1 ? "" : "s");
    }
    gty_buf_printf(out, "\n  :bu N switches, B flips, :e FILE opens, "
                        ":bd closes   (:h buffers)\n");
}

/* The layer list, into a buffer the caller owns.
 *
 * A function for the same reason buffers_text is one: the panel and
 * --print layers must be one text.  Which layers are hidden is the part
 * a program could not ask for at all -- the status line names the active
 * dataset and nothing else, so a session reloaded with a layer hidden
 * looked exactly like one with none hidden. */
void layers_text(gty_app *a, gty_buf *out)
{
    /* Top of the stack first, because that is what covers what: the
       list reads the way the picture is layered.  % is the active
       layer -- the one the readout, the color bar and the commands
       answer for -- vim's own mark for "this one". */
    int i;

    save_dataset(a);
    gty_buf_printf(out, "  Layers   (top of the stack first; %% is "
                        "active)\n\n");
    for (i = a->nds - 1; i >= 0; i--) {
        const gty_dataset *d = &a->ds[i];

        /* Four spaces of lead for the same reason as the buffer rows:
           a real survey's name is longer than the column, and a
           two-space row is prose to wrap_into -- photographed as two
           rows reflowed into one scrambled paragraph. */
        gty_buf_printf(out, "    %2d %c %-28s %-10s %.6g .. %.6g%s\n",
                      i + 1,
                      i == a->cur ? '%' : ' ',
                      d->raster->name,
                      d->cmap->name, d->vmin, d->vmax,
                      d->shown ? "" : "   hidden");
    }
    gty_buf_printf(out, "\n  %s   (:h layers)\n",
                  a->stack ? "stacked -- drawn bottom to top"
                           : "not stacked -- :layers on draws them "
                             "together");
    /* The same list is opened two ways and only one of them makes j
       and k move a layer.  Said here as well as in the status line
       because this panel is what somebody is looking at while they
       arrange the stack.
     *
       The leading newline is not spacing.  wrap_into treats a line
       indented two as prose and joins it to the prose around it, and
       without a blank line between them this arrived reflowed into the
       footer above -- "stacked -- drawn bottom to top   (:h layers)
       LAYER mode: j lowers, k raises," across two ragged lines.
       Photographed in WezTerm, which is the only place it could be
       seen: the text is right in the buffer and wrong on the screen.
       The warning was already there ten lines up, about the rows. */
    if (a->mode == GTY_MODE_LAYER)
        gty_buf_printf(out, "\n  LAYER mode -- j and k carry this layer "
                            "through the stack; r leaves\n");
}

void render_help(gty_app *a)
{
    gty_buf raw;
    int    width = a->term.cols - 2, i;

    if (width < 20) width = 20;

    memset(&raw, 0, sizeof raw);
    if (a->help_kind == GTY_HELP_STATS) {
        render_stats(a, &raw);
    } else if (a->help_kind == GTY_HELP_BUFFERS) {
        buffers_text(a, &raw);
    } else if (a->help_kind == GTY_HELP_LAYERS) {
        layers_text(a, &raw);
    } else if (a->help_kind == GTY_HELP_MESSAGES) {
        int first = a->nmsg > GTY_NMSG ? a->nmsg - GTY_NMSG : 0;

        gty_buf_printf(&raw, "  Messages\n\n");
        if (a->nmsg == 0)
            gty_buf_printf(&raw, "  nothing yet\n");
        for (i = first; i < a->nmsg; i++)
            gty_buf_printf(&raw, "  %s\n", a->msg[i % GTY_NMSG]);
        if (gty_log_path())
            gty_buf_printf(&raw, "\n  also being written to %s\n",
                          gty_log_path());
        else
            gty_buf_printf(&raw, "\n  :log FILE writes these to a file too   (:h logging)\n");
    } else if (a->help_kind == GTY_HELP_MARKS) {
        int m;

        gty_buf_printf(&raw, "  Marks\n\n");
        for (m = 0; m < GTY_NMARKS; m++) {
            const gty_mark *k = &a->marks[m];
            char  where[64], zoom[24];
            double wx, wy;

            if (!k->set || m <= ' ' || m > '~') continue;
            /* Where it is, in the coordinates the readout uses, and how
               far in it was left.  A mark carries the zoom as well as the
               place -- that is what makes ' put you back rather than near
               -- so the list says both. */
            if (gty_gt_is_identity(&a->raster->gt)) {
                snprintf(where, sizeof where, "%.0f %.0f", k->cx, k->cy);
            } else {
                gty_gt_apply(&a->raster->gt, k->cx, k->cy, &wx, &wy);
                snprintf(where, sizeof where, "%.2f %.2f", wx, wy);
            }
            if (k->scale > 1.0)
                snprintf(zoom, sizeof zoom, "1:%.3g", k->scale);
            else
                snprintf(zoom, sizeof zoom, "%.3g:1", 1.0 / k->scale);
            gty_buf_printf(&raw, "    %c   %-28s %s\n", (char)m, where, zoom);
        }
        /* The keys under the list, not beside the title.
         *
           Four panels list things and this one said what to press in
           its own heading while the other three said it underneath.
           Which half of a panel carries the instructions is not a
           thing a reader should have to notice, so all four carry
           them in the same place and all four end with where to read
           more. */
        gty_buf_printf(&raw, "\n  'KEY jumps, mKEY sets one   (:h marks)\n");
    } else if (a->help_kind == GTY_HELP_INFO) {
        /* Folded here and not by wrap_into below, which refills paragraphs:
           every line of this is a fact of its own, and it ran them together
           -- "774 x 645  float32 stored as Geosoft grid" -- which nobody saw
           until there were sixty of them and somebody took a photograph. */
        info_text(a, &raw, width);
    } else if (a->help_kind == GTY_HELP_SEARCH) {
        gty_help_search(&raw, a->help_find);
    } else if (a->help_which) {
        gty_help_render((const gty_help_topic *)a->help_which, &raw);
    } else {
        gty_help_render_index(&raw, 1);
    }

    /* Every panel passes through here, and three of them -- :info, :ls,
       :layers -- are made of what files say about themselves. */
    gty_text_scrub((char *)raw.data, raw.len);
    a->help.len = 0;
    if (a->help_kind == GTY_HELP_INFO)
        gty_buf_append(&a->help, raw.data, raw.len);
    else
        wrap_into(&a->help, (const char *)raw.data, raw.len, width);
    gty_buf_free(&raw);

    a->help_width = width;
    a->help_lines = 0;
    for (i = 0; i < (int)a->help.len; i++)
        if (a->help.data[i] == '\n') a->help_lines++;
}

/* ------------------------------------------------------------ status line */

/* The status line is assembled from whole fields rather than printed as one
 * long string, so that a narrow window can drop fields instead of cutting
 * through them.
 *
 * It used to clip from the right, and what the cut landed in was usually a
 * number.  Measured on a 4096x4096 survey: at seventy columns the value
 * `37.6786` was shown as `37.67`, and at sixty the position `602400.00
 * 6897600.00` was shown as `602400.00 6897600.`.  Both still read as a
 * complete coordinate and a complete value.  A readout whose entire job is to
 * say what is under the cursor must never show a number that is not the
 * number, and a trailing `>` sixty columns away is not a warning anybody
 * reading the value will see.
 *
 * So fields carry a rank, the least useful are dropped whole until the line
 * fits, and the line ends in `>` when any were.  Clipping is still the last
 * resort, for a window too narrow to hold even the readout. */
enum { GTY_NFIELD = 12 };

typedef struct {
    char text[192];
    int  rank;        /* 0 never drops; higher ranks drop sooner */
} gty_field;

typedef struct {
    gty_field f[GTY_NFIELD];
    int      n;
} gty_fields;

/* An empty field is not added, so a caller can compose a conditional field
   without an `if` around it. */
static void field_add(gty_fields *fs, int rank, const char *fmt, ...)
{
    va_list ap;

    if (fs->n >= GTY_NFIELD) return;
    fs->f[fs->n].rank = rank;
    va_start(ap, fmt);
    vsnprintf(fs->f[fs->n].text, sizeof fs->f[fs->n].text, fmt, ap);
    va_end(ap);
    /* Names of files, bands and shapes are in here, as the file spells them. */
    gty_text_scrub(fs->f[fs->n].text, strlen(fs->f[fs->n].text));
    if (fs->f[fs->n].text[0]) fs->n++;
}

/* Joins the fields with two spaces, dropping what does not fit in `cols`.
 *
 * `cols` of 0 means there is no window to fit into -- a log line, or a
 * script's standard output -- and every field is kept.
 *
 * Widths are counted in bytes rather than columns.  That over-counts a
 * non-ASCII filename and so may drop one field sooner than strictly
 * necessary -- and it is not merely a cheap approximation, it is what makes
 * a wide character safe here.  A UTF-8 byte count is never less than the
 * display width: one byte per column for ASCII, two bytes for a one-column
 * accented letter, three for a two-column CJK ideograph, four for a
 * two-column emoji, and two or three for a combining mark that occupies
 * none.  So a line that fits in `cols` bytes fits in `cols` columns, always.
 *
 * Counting characters instead would look more correct and would be wrong in
 * the one direction that matters: four CJK characters are four characters
 * and eight columns, and a status line built to that measure runs off the
 * end of the window.  Photographed with a CJK dataset name at 72 columns to
 * be sure of it. */
static void fields_join(const gty_fields *fs, char *out, int outsz, int cols)
{
    int keep[GTY_NFIELD];
    int i, width = 0, dropped = 0, k = 0;

    for (i = 0; i < fs->n; i++) {
        keep[i] = 1;
        width += (int)strlen(fs->f[i].text) + (i ? 2 : 0);
    }

    /* Once anything has been dropped, three columns are held back for the
       "  >" that says so -- otherwise saying the line is short is itself what
       makes it too long. */
    while (cols > 0 && width > cols - (dropped ? 3 : 0)) {
        int worst = -1;

        /* The highest rank still present, and the rightmost of equals: two
           fields worth the same are shed from the end of the line, which is
           where a reader stops looking first. */
        for (i = 0; i < fs->n; i++)
            if (keep[i] && fs->f[i].rank > 0 &&
                (worst < 0 || fs->f[i].rank >= fs->f[worst].rank))
                worst = i;
        if (worst < 0) break;          /* only undroppable fields are left */
        keep[worst] = 0;
        width -= (int)strlen(fs->f[worst].text) + 2;
        dropped = 1;
    }

    out[0] = 0;
    for (i = 0; i < fs->n; i++) {
        int n;

        if (!keep[i]) continue;
        n = snprintf(out + k, (size_t)(outsz - k), "%s%s",
                     k ? "  " : "", fs->f[i].text);
        if (n < 0 || n >= outsz - k) { k = outsz - 1; break; }
        k += n;
    }
    if (dropped && k + 3 <= cols && k + 4 <= outsz)
        snprintf(out + k, (size_t)(outsz - k), "  >");
}

/* The unit of the ground: 1 for meters, 0 for degrees, and -1 for a file that
   names no system and whose every coordinate would do as a longitude and a
   latitude.  Those are nearly always degrees and sometimes a local grid in
   meters, so no unit is said: ETOPO2 had a scale bar reading "50 m" across
   the Atlantic. */
int ground_unit(const gty_raster *r)
{
    gty_extent e;

    if (gty_crs_is_geographic(r->crs)) return 0;
    if (r->crs[0] || r->has_proj) return 1;
    e = gty_gt_extent(&r->gt, (double)r->width, (double)r->height);
    return e.xmin >= -181.0 && e.xmax <= 361.0 &&
           e.ymin >= -91.0 && e.ymax <= 91.0 ? -1 : 1;
}

/* How far across something is, on the ground, in a unit a person would use.
   Meters up to ten kilometers and kilometers past it; degrees stay degrees,
   because a fraction of a degree is what a geographic grid is measured in. */
static void format_extent(char *out, int outsz, const gty_raster *r,
                          double w, double h)
{
    int unit = ground_unit(r);

    if (unit <= 0)
        snprintf(out, (size_t)outsz, "%.4g x %.4g%s", w, h,
                 unit ? "" : " deg");
    else if (GTY_MAX(w, h) >= 10000.0)
        snprintf(out, (size_t)outsz, "%.4g x %.4g km", w / 1000.0, h / 1000.0);
    else
        snprintf(out, (size_t)outsz, "%.4g x %.4g m", w, h);
}

/* One sample for the readout.  Returns 1 if `out` was filled.
 *
 * On screen it must not block: a frame that waits on the disk is the one
 * thing this program does not do.  Printed for a script there is no frame to
 * hold up, and "..." would be a useless answer to a question somebody asked
 * in a pipeline -- so that caller waits. */
static int readout_sample(gty_tilecache *tc, gty_raster *r, int level,
                          int64_t lx, int64_t ly, int wait, float *out)
{
    if (!wait) return gty_render_sample_try(tc, r, level, lx, ly, out);
    *out = gty_render_sample(tc, r, level, lx, ly);
    return 1;
}

/* What the status line says, as text.
 *
 * The line is the program's answer to "where am I and what am I looking at",
 * which is exactly what a script wants too -- so it is composed here and
 * drawn, printed or logged by whoever asked. */
/* What the readout is pointing at: the value there, the position, and which
 * dataset answered.
 *
 * Composed here rather than inside the status line because the same question
 * is asked by a script that wants one number and no sentence around it.
 * `wait` is passed through to the sample: see readout_sample. */
/* Which sample the probe's pixel took, in `v` at `level`, through the
   renderer's own arithmetic -- gty_render_pixel_origin and
   gty_render_sample_at, nudge and all.  One function because three readouts
   ask this -- the main reading, the difference's other side, and each
   ternary channel -- and all three must ask it the same *way*: computing
   the same real number by different routes put readings on different
   samples within an ulp of a boundary, once per zoom step out of eighty,
   and dividing the coordinate down instead answered for the point rather
   than the pixel on a fifth of magnified readings.  The history and the
   measurements are at the first call site and in docs/TESTING.md. */
static void probe_sample(const gty_app *a, const gty_view *v, int level,
                         int64_t *lx, int64_t *ly)
{
    double ox, oy, sx, sy;
    double px = a->probe_sx, py = a->probe_sy;

    /* Not aimed, it answers for the middle of the view, which is a place and
       not a pixel: an even window has a boundary there, and the pixel past it
       is centered half a pixel on.  At 1:1 that is half a sample, so --goto
       to a sample's own center reported the value and the position of the
       sample one over and one down.  Moving the view half a pixel in :goto
       instead would hold only until the next :zoom. */
    if (!a->probe_from_mouse) {
        const double lscale = (double)((int64_t)1 << level);

        *lx = gty_render_sample_at(v->cx / lscale, 0.0, 0);
        *ly = gty_render_sample_at(v->cy / lscale, 0.0, 0);
        return;
    }
    gty_render_pixel_origin(v, level, v->w, v->h, &ox, &oy, &sx, &sy);
    *lx = gty_render_sample_at(ox, sx, (int)floor(px));
    *ly = gty_render_sample_at(oy, sy, (int)floor(py));
}

/* Whether a script is asking about a place a :goto could not get to.  The
   screen is not told so: there the middle of the window is what it is. */
static int off_the_data(const gty_app *a, int wait)
{
    return wait && a->missed && !a->probe_from_mouse &&
           a->view.cx == a->missed_cx && a->view.cy == a->missed_cy;
}

void probe_readout(gty_app *a, int wait, gty_readout *r)
{
    double rx, ry, wx, wy;
    float  value = 0.0f;   /* only read when have_value says it is real */
    int    level;
    int64_t lx, ly;
    /* While swiping, the readout answers for the side the cursor is on --
       otherwise hovering over the right-hand image reports the left-hand
       file's value, which is the one thing a comparison must not do. */
    const gty_dataset *probe = &a->ds[a->cur];
    gty_view pv = a->view;

    memset(r, 0, sizeof *r);
    /* Not a line, until something says which.  Zero is a line number a
       survey can really have, and only the vector branch below ever set
       this field -- so a raster readout carried a plausible "line 0"
       that no reader would question.  Harmless while nothing displayed
       it, which is exactly how long it went unnoticed. */
    r->line = -1;

    /* Wherever the readout is pointing, not only where a mouse put it.
     *
       The guard used to want probe_from_mouse, so a cursor dragged over
       the right-hand image answered for the right-hand file and the
       readout sitting in the middle of the screen did not: with the
       divider at a tenth, the center is on the right-hand image and the
       status line quoted the left-hand file at it.  That is the sentence
       above, about the one thing a comparison must not do, happening to
       the readout that is on screen when nobody has touched the mouse.

       The middle of the view is where the readout is when it is not
       aimed, which is spelled this way in two other places already. */
    {
        double sx = a->probe_from_mouse ? a->probe_sx : pv.w * 0.5;

        if (a->swipe && a->nds > 1 && sx >= swipe_column(a, pv.w)) {
            probe = &a->ds[swipe_other(a)];
            relink(&pv, a->raster, probe->raster);
        }
    }
    level = gty_view_level(&pv, probe->raster->nlevels);

    probe_view(a, &pv, &rx, &ry);

    /* Which sample the *pixel under the cursor* took, asked through the
       expression the renderer walks its rows with rather than worked out
       again here.  Computing the same real number two ways is not enough:
       the two used to straddle a sample boundary within an ulp and the
       readout named the sample beside the one on screen, down a whole
       screen column, once per zoom step out of eighty.  Sharing
       gty_render_pixel_origin is what makes them the same *way* and not
       merely the same value -- docs/TESTING.md has the arithmetic.
     *
       The pixel is the right question.  What somebody points at is a cell of
       the picture, and what they want to know is what was drawn in it, not
       the value of a neighbor they cannot see.
     *
       probe_sample reads the view's dimensions, not the image's.  They are
       the same for every frame drawn at full resolution and differ for a
       coarse one, where draw_frame renders into a half-size image and puts
       the fine view straight back -- so between that render and the next,
       img is half and view is whole.  The view is the right one: it is the
       view the user is told about, and the readout has to agree with the
       bounds check below, which asks about the point in view coordinates.
       Reading the image here made the two disagree at the edge of a coarse
       frame, and the readout said "--" over pixels the picture had drawn.
       Intermittent, because whether a frame is coarse depends on how long
       the last one took. */
    probe_sample(a, &pv, level, &lx, &ly);

    /* The coordinate names the sample that answered, not where the mouse
       happens to be inside it.
     *
       A different comparison from the one above, and a much larger one.
       That was two arithmetics for the same pixel, agreeing to within an
       ulp; this is the pixel against the point inside it, which is half a
       pixel of ground and no rounding error at all.
     *
       These are not the same place, and the difference is not small.  The
       renderer samples pixel centers, so the cursor sits up to half a pixel
       of ground from the sample its pixel drew, and a sample boundary falls
       in between often enough to matter: 22% of points at 0.47 raster units
       per pixel, 68% at 3.77 -- half the pixel's width measured in samples,
       which grows with the zoom rather than staying negligible.  Reporting
       the cursor's own position put a place and a value on one status line
       that described different cells that often, and "512340E 7043210N,
       580 nT" is exactly the sentence somebody writes down.
     *
       ROADMAP's first principle asks for the value exact and the coordinate
       correct; two numbers naming different cells fails that however
       precisely each is computed on its own.  So the pixel decides both.
     *
       The cost is that the coordinate now steps by a sample instead of
       gliding with the mouse, and magnified it holds still across a cell.
       That is the truthful picture: inside one cell there is one answer, and
       a coordinate that keeps moving implies a resolution the data does not
       have.
     *
       A vector dataset has no cells, so it keeps the cursor's position --
       there the reading is the nearest station within a few pixels, and
       gty_render_vector_at does not hand back where that station was.  Naming
       the station's own position instead is the better answer and is not
       written yet. */
    if (!gty_raster_vector(probe->raster)) {
        double n = (double)((int64_t)1 << level);
        rx = ((double)lx + 0.5) * n;
        ry = ((double)ly + 0.5) * n;
    }
    gty_gt_apply(&probe->raster->gt, rx, ry, &wx, &wy);
    /* Either the file's own coordinates or the same place in degrees; which
       one is showing is named, because two pairs of numbers that both look
       plausible are worse than one. */
    if (a->readout_latlon) {
        double lon, lat;
        if (gty_proj_to_lonlat(&probe->proj, wx, wy, &lon, &lat) == 0)
            gty_proj_format_lonlat(r->coord, sizeof r->coord, lon, lat);
        else
            snprintf(r->coord, sizeof r->coord, "?");
    } else {
        gty_format_coord(r->coord, sizeof r->coord, probe->raster->crs, wx, wy);
    }

    if (gty_raster_unit(probe->raster, probe->raster->band))
        snprintf(r->unit, sizeof r->unit, "%s",
                 gty_raster_unit(probe->raster, probe->raster->band));

    if (off_the_data(a, wait)) {
        snprintf(r->valtxt, sizeof r->valtxt, "--");
        r->ds = probe;
        r->rx = rx;
        r->ry = ry;
        r->level = level;
        return;
    }

    /* A survey has readings, not a value everywhere.  So the readout answers
       from the nearest one within a few screen pixels and says "--" beyond
       that -- which is the honest answer between two flight lines, and is
       what a nearest-neighbor search with no limit would never give: it
       would report a station half the window away, confidently. */
    if (gty_raster_vector(probe->raster)) {
        double  psx = a->probe_from_mouse ? a->probe_sx : a->view.w * 0.5;
        double  psy = a->probe_from_mouse ? a->probe_sy : a->view.h * 0.5;
        int32_t line = -1;

        if (gty_render_vector_at(probe->raster, &pv, psx, psy,
                                GTY_VEC_REACH, &value, &line)) {
            if (!isfinite(value))
                snprintf(r->valtxt, sizeof r->valtxt, "nodata");
            else {
                snprintf(r->valtxt, sizeof r->valtxt, "%.6g", (double)value);
                r->have_value = 1;
            }
            r->line = line;
            r->said = gty_vector_said_at(
                gty_raster_vector(probe->raster),
                gty_render_vector_near(probe->raster, &pv, psx, psy,
                                       GTY_VEC_REACH));
        } else {
            snprintf(r->valtxt, sizeof r->valtxt, "--");
            r->line = -1;
        }
    }
    else if (rx < 0 || ry < 0 || rx >= probe->raster->width ||
        ry >= probe->raster->height)
        snprintf(r->valtxt, sizeof r->valtxt, "--");
    else if (!readout_sample(probe->cache, probe->raster, level, lx, ly,
                             wait, &value))
        snprintf(r->valtxt, sizeof r->valtxt, "...");
    else if (gty_raster_is_nodata(probe->raster, value))
        snprintf(r->valtxt, sizeof r->valtxt, "nodata");
    else {
        snprintf(r->valtxt, sizeof r->valtxt, "%.6g", (double)value);
        r->have_value = 1;
    }

    r->ds = probe;
    r->rx = rx;
    r->ry = ry;
    r->level = level;
    r->value = (double)value;

    /* Showing a difference, the single number under the cursor is the least
       interesting of the three.  Both sides and the difference between them
       is what somebody pointing at a change wants to read. */
    if (a->diff && a->nds > 1) {
        const gty_dataset *B = &a->ds[swipe_other(a)];
        gty_view  vb = a->view;
        double   bx, by;
        float    bvalue = 0.0f;
        int      blevel;
        int64_t  blx, bly;

        relink(&vb, a->raster, B->raster);
        blevel = gty_view_level(&vb, B->raster->nlevels);
        probe_view(a, &vb, &bx, &by);
        /* The same question as the reading above, asked the same way.  It
           matters more here than there: a difference is A minus B, and if
           A comes from the pixel while B comes from the point then the
           number shown is the difference between two places -- which is
           the one thing a comparison must not be. */
        probe_sample(a, &vb, blevel, &blx, &bly);

        if (bx < 0 || by < 0 || bx >= B->raster->width ||
            by >= B->raster->height)
            snprintf(r->btxt, sizeof r->btxt, "--");
        else if (!readout_sample(B->cache, B->raster, blevel, blx, bly,
                                 wait, &bvalue))
            snprintf(r->btxt, sizeof r->btxt, "...");
        else if (gty_raster_is_nodata(B->raster, bvalue))
            snprintf(r->btxt, sizeof r->btxt, "nodata");
        else {
            snprintf(r->btxt, sizeof r->btxt, "%.6g", (double)bvalue);
            r->have_b = 1;
        }
        r->bvalue = (double)bvalue;
        r->differencing = 1;
    }
}

/* Reads every band at the readout into curve_v, for the plot and for
 * --print curve.  Returns 0 when the readout is off the data, where every
 * value is NaN.
 *
 * At the pyramid level the readout answers from, so that the curve passes
 * through the number on the status line; `:zoom 1` is what makes both of
 * them the stored samples.
 *
 * A survey's channels are in memory and are simply copied.  A grid's are
 * asked for, and what has not been read yet is a gap until it has. */
static int curve_measure(gty_app *a, int wait, const gty_raster **of)
{
    gty_readout       ro;
    const gty_raster *r;
    const gty_vector *vec;
    double            n;
    int               i;

    probe_readout(a, 0, &ro);
    r = ro.ds->raster;
    if (of) *of = r;
    if (r->nbands > a->curve_cap) {
        free(a->curve_v);
        a->curve_v = gty_xmalloc((size_t)r->nbands * sizeof *a->curve_v);
        a->curve_cap = r->nbands;
    }
    a->curve_n = r->nbands;
    a->curve_band = r->band;
    for (i = 0; i < a->curve_n; i++) a->curve_v[i] = (float)NAN;
    if (off_the_data(a, wait)) return 0;

    vec = gty_raster_vector(r);
    if (vec) {
        gty_view v = a->view;
        int64_t  at;

        relink(&v, a->raster, r);
        at = gty_render_vector_near(
            r, &v, a->probe_from_mouse ? a->probe_sx : a->view.w * 0.5,
            a->probe_from_mouse ? a->probe_sy : a->view.h * 0.5,
            GTY_VEC_REACH);
        if (at < 0) return 0;
        for (i = 0; i < a->curve_n; i++)
            a->curve_v[i] = gty_vector_value(vec, i, at);
        return 1;
    }

    if (ro.rx < 0 || ro.ry < 0 || ro.rx >= r->width || ro.ry >= r->height)
        return 0;
    n = (double)((int64_t)1 << ro.level);
    if (!a->drill) a->drill = gty_drill_create(a->workers > 0);
    gty_drill_ask(a->drill, r, ro.ds->loaded_size, ro.ds->loaded_time,
                  ro.level, (int64_t)floor(ro.rx / n),
                  (int64_t)floor(ro.ry / n));
    if (wait) gty_drill_wait(a->drill);
    gty_drill_read(a->drill, a->curve_v, a->curve_n);
    return 1;
}

/* All three channels at the probe, as text.
 *
 * A ternary pixel is a color made of three numbers, and the one number the
 * ordinary readout would give is the one belonging to whichever channel
 * happens to be current -- which reads as "the value here" and is a third of
 * it.  Composed in the same words the single readout uses, so "nodata" and
 * "--" mean the same thing in both. */
static void ternary_readout(gty_app *a, int wait, char *out, int outsz)
{
    int c, k = 0;

    for (c = 0; c < 3 && k < outsz; c++) {
        const gty_dataset *d = &a->ds[c];
        gty_view  v = a->view;
        double   rx, ry;
        float    value = 0.0f;
        int      level;
        int64_t  lx, ly;
        char     one[32];

        relink(&v, a->raster, d->raster);
        level = gty_view_level(&v, d->raster->nlevels);
        probe_view(a, &v, &rx, &ry);
        /* The pixel's sample, as everywhere else: three channels read at
           one place have to be read at the *same* place. */
        probe_sample(a, &v, level, &lx, &ly);

        if (rx < 0 || ry < 0 || rx >= d->raster->width ||
            ry >= d->raster->height)
            snprintf(one, sizeof one, "--");
        else if (!readout_sample(d->cache, d->raster, level, lx, ly, wait,
                                 &value))
            snprintf(one, sizeof one, "...");
        else if (gty_raster_is_nodata(d->raster, value))
            snprintf(one, sizeof one, "nodata");
        else
            snprintf(one, sizeof one, "%.5g", (double)value);

        k += snprintf(out + k, (size_t)(outsz - k), "%s%s",
                      c ? " / " : "", one);
    }
}

static void shade_text(const gty_app *a, char *out, int outsz);

/* A selection on screen replaces the readout with what the selection is.
   The value under one cursor is the wrong thing to report when the user has
   just drawn a box around several million of them.
 *
   Two functions rather than one, because a box has a size and a line has a
   length, and the fields are ranked differently: the statistics are why the
   selection was made either way, but a line can lose its distance on the
   ground before a region can lose its dimensions. */
static void line_status(gty_app *a, char *out, int outsz, int cols)
{
    gty_fields fs;
    char   dims[64], ground[48] = "";
    /* How far it is, not how big -- a line has a length. */
    double dx = a->cur_x - a->anchor_x;
    double dy = a->cur_y - a->anchor_y;
    double len = sqrt(dx * dx + dy * dy);

    memset(&fs, 0, sizeof fs);
    snprintf(dims, sizeof dims, "%.0f samples", len);
    if (!gty_gt_is_identity(&a->raster->gt)) {
        double gx = dx * gty_gt_pixel_width(&a->raster->gt);
        double gy = dy * gty_gt_pixel_height(&a->raster->gt);
        double g  = sqrt(gx * gx + gy * gy);

        int    unit = ground_unit(a->raster);

        if (unit <= 0)
            snprintf(ground, sizeof ground, "%.4g%s", g, unit ? "" : " deg");
        else if (g >= 10000.0)
            snprintf(ground, sizeof ground, "%.4g km", g / 1000.0);
        else
            snprintf(ground, sizeof ground, "%.4g m", g);
    }
    /* The mode and the statistics are why the line was drawn; the length on
       the ground and the reminder of the keys are what a narrow window can
       do without. */
    field_add(&fs, 1, "-- LINE --");
    field_add(&fs, 3, "%s%s%s", dims, ground[0] ? ", " : "", ground);
    if (a->vstats.n < 1)
        field_add(&fs, 0, "nothing along it");
    else
        field_add(&fs, 0, "min %.5g  mean %.5g  max %.5g  n=%d",
                  a->vstats.min, a->vstats.mean, a->vstats.max, a->vstats.n);
    field_add(&fs, 4, " a z o V");
    fields_join(&fs, out, outsz, cols);
}

static void region_status(gty_app *a, char *out, int outsz, int cols)
{
    gty_fields fs;
    double x0, y0, x1, y1;
    char   dims[64], ground[48] = "";

    memset(&fs, 0, sizeof fs);
    region_box(a, &x0, &y0, &x1, &y1);
    snprintf(dims, sizeof dims, "%.0fx%.0f", x1 - x0, y1 - y0);
    if (!gty_gt_is_identity(&a->raster->gt))
        format_extent(ground, sizeof ground, a->raster,
                      (x1 - x0) * gty_gt_pixel_width(&a->raster->gt),
                      (y1 - y0) * gty_gt_pixel_height(&a->raster->gt));

    /* Ordered by what is worth keeping when the window is narrow: the
       numbers first, the size next, the reminder of the keys last.  The
       first version put the ground extent first and an eighty-column
       terminal cut the statistics off entirely -- which are the reason
       anybody drew the box. */
    field_add(&fs, 1, "-- REGION --");
    field_add(&fs, 2, "%s", dims);
    if (a->vstats.n < 1)
        field_add(&fs, 0, "nothing inside");
    else
        field_add(&fs, 0, "min %.5g  mean %.5g  max %.5g  n=%d",
                  a->vstats.min, a->vstats.mean, a->vstats.max, a->vstats.n);
    field_add(&fs, 3, "%s", ground);
    field_add(&fs, 4, " a z o v");
    fields_join(&fs, out, outsz, cols);
}

/* The status line, which is four lines wearing one name: what is being
   typed, what was last said, what is selected, and -- when none of those --
   what is under the cursor.
 *
   The first three are answered before the readout is composed rather than
   after, which is not only shorter.  The readout is the expensive thing in
   this file: two coordinate transforms, a projection, and a cache lookup
   that with `wait` set will block until the tile arrives -- twice over while
   differencing.  All of it used to run on every frame in which a `:` line
   was being typed or a region was selected, and be thrown away unread. */
void status_text(gty_app *a, char *out, int outsz, int wait, int cols)
{
    gty_fields fs;
    char valtxt[80];
    char name[160];
    const gty_dataset *probe;
    gty_readout ro;

    memset(&fs, 0, sizeof fs);

    if (a->cmd_mode) {
        /* The message beside the line, not instead of it.  Tab's answer --
           the names a prefix could still become -- is written while the
           line is open, and this row was showing only the line, so the
           list nobody could see was the half of completion worth having.
           Two spaces of gap, and clipped by the caller like everything
           else here. */
        /* One line editor, two prompts: / in a panel is the same row and
           the same keys, and differs in what Enter does with the line. */
        char lead = a->cmd_mode == 2 ? '/' : ':';

        if (a->status[0])
            snprintf(out, (size_t)outsz, "%c%s  %s", lead, a->cmdline,
                     a->status);
        else
            snprintf(out, (size_t)outsz, "%c%s", lead, a->cmdline);
        return;
    }
    if (a->status[0]) {
        snprintf(out, (size_t)outsz, "%s", a->status);
        return;
    }
    if (GTY_SELECTING(a)) {
        if (a->mode == GTY_MODE_LINE) line_status(a, out, outsz, cols);
        else              region_status(a, out, outsz, cols);
        return;
    }

    /* The readout answers per dataset rather than from the live working set,
       because while swiping it has to answer for the side the cursor is on.
       That makes the current dataset's slot part of what this line reads --
       and the keys that change a colormap or a contrast change the working
       set, not the slot.  Without this the line reported the colormap and
       the range as they were before the last `c`, `i`, `a` or `:cmap`. */
    save_dataset(a);

    probe_readout(a, wait, &ro);
    probe = ro.ds;
    /* With its unit, which is what makes it a measurement.  --print value
       stays a bare number: that one is for arithmetic. */
    snprintf(valtxt, sizeof valtxt, "%s%s%s", ro.valtxt,
             ro.have_value && ro.unit[0] ? " " : "",
             ro.have_value ? ro.unit : "");

    if (a->ternary && a->nds > 2) ternary_readout(a, wait, valtxt,
                                                  (int)sizeof valtxt);

    if (ro.differencing) {
        char dtxt[24];

        /* Only where both sides really have a value.  A difference against
           nothing is not zero, and the readout must not imply it is. */
        if (ro.have_value && ro.have_b)
            snprintf(dtxt, sizeof dtxt, "%+.6g", ro.value - ro.bvalue);
        else
            snprintf(dtxt, sizeof dtxt, "--");

        snprintf(valtxt, sizeof valtxt, "%s - %s = %s", ro.valtxt, ro.btxt,
                 dtxt);
    }

    /* Shown only when there is a choice, so the usual case -- one file, one
       band -- does not carry a permanent "1/1  b1/1". */
    char band[40] = "";
    int  bn = 0;

    if (a->nds > 1)
        bn = snprintf(band, sizeof band, "  %d/%d",
                      (int)(probe - a->ds) + 1, a->nds);
    if (probe->raster->nbands > 1 && bn >= 0 && bn < (int)sizeof band)
        snprintf(band + bn, sizeof band - (size_t)bn, "  b%d/%d",
                 probe->raster->band + 1, probe->raster->nbands);

    /* While differencing, the frame is not either file, so naming one of
       them would be a lie by omission -- tab re-pairs, and the reader has to
       be able to see what against what. */
    if (a->ternary && a->nds > 2)
        /* In the order the ramps are applied, which is the order they were
           opened in.  Somebody reading a color off the picture needs to
           know which file it came from, and this is the only place that can
           say so once the color bar has gone. */
        snprintf(name, sizeof name, "%s+%s+%s", a->ds[0].raster->name,
                 a->ds[1].raster->name, a->ds[2].raster->name);
    else if (a->diff && a->nds > 1)
        snprintf(name, sizeof name, "%s - %s", a->raster->name,
                 a->ds[swipe_other(a)].raster->name);
    else if (probe->kind != GTY_KIND_GENERIC)
        /* Named only when it is not the default, so an ordinary raster does
           not carry a permanent "[generic]" saying nothing. */
        snprintf(name, sizeof name, "%s [%s]", probe->raster->name,
                 gty_kind_name(probe->kind));
    else
        snprintf(name, sizeof name, "%s", probe->raster->name);

    /* A layer that is not drawn still owns this line.  The readout, the
       range, the colormap, the color bar and the histogram all describe
       the active layer -- "one idea, not two", which is what makes a single
       layer restylable inside a stack -- and hiding one does not stop it
       being active, because tuning a layer before showing it is most of
       what hiding is for.

       But then the line describes a picture that is not on screen, which is
       the exact fault the ternary topic gives as its reason for having no
       color bar: "a bar showing whichever map happened to be current would
       be a legend for a picture that is not on screen."  Ternary answers it
       by drawing no bar; here the bar is wanted, so the line says which it
       is instead.  Spelled as the layers list spells it.

       Measured on the Eagle survey: residualmag under rad_pct_k, stack on,
       K hidden.  The picture is the magnetic and the line read "= 1.17395
       [0.9516,1.981] cet-l4" -- a potassium value and a potassium ramp over
       a magnetic map, with nothing to say so. */
    if (a->stack && !probe->shown) {
        size_t n = strlen(name);
        snprintf(name + n, sizeof name - n, " (hidden)");
    }

    /* Ranked by what a narrow window can lose.  The frame time is a
       measurement nobody navigates by; the color range and the shape of the
       file are one keystroke away in `:info`; which file and which band goes
       next, because the name is also the longest and most variable field
       here.  The zoom outlasts the name because it is how you know where you
       are, `loading N` outlasts both because it is why the picture is not
       finished, and the readout never goes: it is the reason the line
       exists.  The dataset and band counters travel with the name rather
       than with the dimensions, so that what identifies the picture is not
       split across two fields that vanish at different widths. */
    /* Which mode the keys are in, when it is one the rest of the line
       cannot be told apart in.
     *
       -- LINE -- and -- REGION -- announce themselves because a selection
       replaces this whole line.  Layer mode does not: it leaves an
       ordinary readout, and the layer list it opens is the same list
       `:layers` opens without entering the mode.  So the screen was
       identical either way while `k` meant two different things -- scroll
       the list, or lift the layer through the stack -- which is the
       ambiguity the mode was added to remove.

       Rank 1, the same as the other two markers, so it sheds before the
       readout and after everything that merely describes the file. */
    if (a->mode == GTY_MODE_LAYER) field_add(&fs, 1, "-- LAYER --");
    field_add(&fs, 3, "%s%s", name, band);
    /* The band by name, when the file has one: b1/2920 is a place in a list
       and 2013-01-01T06:00 is what is on screen. */
    {
        const char *named = probe->raster->nbands > 1
            ? gty_raster_band_name(probe->raster, probe->raster->band) : NULL;
        char some[41];

        if (named && !a->diff && !a->ternary) {
            gty_utf8_copy_str(some, sizeof some, named);
            field_add(&fs, 3, "%s", some);
        }
    }
    field_add(&fs, 5, "%lldx%lld %s",
              (long long)probe->raster->width,
              (long long)probe->raster->height,
              probe->raster->dtname[0] ? probe->raster->dtname
                                       : gty_dt_name(probe->raster->dt));
    /* Magnified reads N:1, minified 1:N, which is how everybody writes a
       scale and is not how this used to.  A view at half a raster unit per
       pixel said "1:0.5", and the number a reader wants there is how many
       screen pixels a sample gets -- two -- which they had to invert in
       their head to find.
     *
       It matters more than tidiness.  Nearest-neighbor magnification is
       even only at a whole number of pixels per sample, and uneven in
       proportion to the fraction otherwise: at 1.5 every other row is twice
       the thickness of its neighbor, at 3.33 a third thicker.  Written
       N:1 that number is on the screen -- "2:1" is clean, "1.41:1" is the
       worst there is -- so the remedy, :zoom 0.5 and the like, is something
       a reader can see the need for instead of being told about.  Written
       1:0.5 it was not visible at all. */
    if (a->view.scale > 1.0)
        field_add(&fs, 2, "L%d 1:%.3g", ro.level, a->view.scale);
    else
        field_add(&fs, 2, "L%d %.3g:1", ro.level, 1.0 / a->view.scale);

    /* An overlay that was asked for and is not on screen.
     *
     * Contours at too fine an interval, or a grid at too fine a spacing, are
     * refused whole rather than drawn as a solid block -- and a refusal that
     * says nothing is indistinguishable from a feature that does not work.
     * Rank 1, so it outlives the file name and the dimensions: what is wrong
     * with the picture matters more than what the picture is called.  It is
     * gone the moment the view or the setting makes the overlay drawable, so
     * nothing has to remember to clear it. */
    /* Which mode, when it is not the plain one.  A selection says so in a
       line of its own above; look mode keeps the readout, because the whole
       point of it is watching the numbers while the colors move. */
    if (a->mode == GTY_MODE_LOOK) {
        field_add(&fs, 1, "-- LOOK --");
        field_add(&fs, 4, "hjkl range, D spread, L leaves");
    }
    /* Two refusals, two remedies, so two sentences: a coarser interval
       for one and a closer view for the other.  One word for both --
       "contours off" -- was the first draft and left somebody
       pressing = wondering what they had broken. */
    if (a->contour_said == -1)
        field_add(&fs, 1, "contour interval too fine");
    else if (a->contour_said == -2)
        field_add(&fs, 1, "contours need a closer view");
    else if (a->contour_said == -3)
        field_add(&fs, 1, "contours need one surface");
    if (a->grid_said)    field_add(&fs, 1, "grid spacing too fine");
    field_add(&fs, 0, "%s = %s", ro.coord, valtxt);

    /* Which line the reading is on.
     *
     * probe_readout has always worked this out and nothing ever showed it:
     * the field was set on every vector readout and read nowhere, which is
     * a promise in a header comment and no more.  It is worth keeping the
     * promise rather than deleting the field -- a survey is navigated by
     * line number as much as by position, and "the anomaly on line 10230"
     * is how it gets written down.
     *
     * Rank 3, so it goes before the colormap and the range on a narrow
     * window but after the position and the value it belongs to.  Only
     * when there is one: a dataset of scattered stations has no lines, and
     * -1 is how that arrives. */
    if (ro.line >= 0) field_add(&fs, 3, "line %ld", (long)ro.line);
    /* Enough of it to know the thing by.  All of it is in :info. */
    if (ro.said) {
        char some[64];

        gty_utf8_copy_str(some, sizeof some, ro.said);
        field_add(&fs, 3, "%s%s", some, ro.said[strlen(some)] ? "..." : "");
    }
    if (a->ternary && a->nds > 2)
        /* Which channel the contrast keys are working on: three ranges are
           in play and only one of them moves when `a` or `[` is pressed. */
        field_add(&fs, 5, "%s  [%.4g,%.4g] on %s",
                  a->ternary == GTY_COMPOSE_RGB ? "rgb" : "ternary",
                  probe->vmin, probe->vmax, probe->raster->name);
    else if (a->diff && a->nds > 1)
        /* A difference is drawn with a borrowed range and a borrowed
           colormap -- symmetric about zero, diverging -- and the file's own
           two are put back in its slot so that turning the difference off
           restores them.  Which is right, and made this field describe the
           file while the picture was drawn from something else: a
           blue-white-red difference of two radiometric channels reported
           "[3.847,23.89] viridis", where the bar under it read -5.211 to
           5.211 and `:range` answered -4.99562 .. 4.99562.
         *
           The name field beside it has known about a difference since it
           was written -- it says "th.ers - u.ers" rather than naming one --
           and this one had not been told.  Swipe and ternary keep reading
           the slot, and for them that is the answer: a swipe draws each
           side through its own colors, and ternary has three ranges in
           play with only one of them moving when `a` is pressed. */
        field_add(&fs, 5, "[%.4g,%.4g] %s%s", a->vmin, a->vmax,
                  a->cmap->name, a->invert ? "!" : "");
    else
        field_add(&fs, 5, "[%.4g,%.4g] %s%s", probe->vmin, probe->vmax,
                  probe->cmap->name, probe->invert ? "!" : "");
    if (shade_applies(a)) {
        char sh[128];
        shade_text(a, sh, sizeof sh);
        field_add(&fs, 5, "%s", sh);
    } else if (a->shade) {
        /* On and not drawn.  :hillshade asked for under a stack already
           says so, and the other order said nothing at all: a picture with
           relief on it lost the relief when :layers arrived and the only
           word on screen was "layers stacked, 3 of them".  The same
           sentence the contour refusal above uses, because it is the same
           reason -- several surfaces where the overlay needs one. */
        field_add(&fs, 1, "shading needs one surface");
    }
    if (a->pending > 0) field_add(&fs, 1, "loading %d", a->pending);
    field_add(&fs, 6, "%.1fms", a->frame_ms);
    fields_join(&fs, out, outsz, cols);
}

/* The same line, on the terminal. */
void draw_status(gty_app *a, gty_buf *out)
{
    char line[640];

    status_text(a, line, (int)sizeof line, 0, a->term.cols);
    gty_term_move(out, a->term.rows, 1);
    gty_term_reset_style(out);
    gty_term_clear_line(out);
    gty_term_put_clipped(out, line, a->term.cols);

    /* A caret where the next character will land, and only while there is
       one to land.
     *
     * The cursor is hidden for the whole session, which is right for a
     * picture and wrong for a prompt: the row can carry a completion's
     * answer written after the line, and with nothing marking the end of
     * the typed text the two read as one string.  Shown here rather than
     * on entering the mode because this is the last thing written in a
     * frame, so the cursor is left where it is put instead of wherever
     * the next escape happens to end.
     *
     * One past the colon and the text, measured the way the text was
     * written, and clamped to the window: a line longer than the screen
     * is clipped with a marker and the caret belongs on the marker rather
     * than off the edge. */
    if (a->cmd_mode) {
        int col = 2 + gty_term_columns(a->cmdline);

        if (col > a->term.cols) col = a->term.cols;
        gty_term_move(out, a->term.rows, col);
        gty_term_cursor(out, 1);
    } else {
        gty_term_cursor(out, 0);
    }
}

/* The bottom row on its own, with nothing above it touched.
 *
 * Everything above the status line is already on the terminal and is still
 * correct, so this emits that one row and stops: no render, no image, no
 * clear.  What that is worth is measured on `status_dirty` in app.h.
 *
 * The frame counters are deliberately not touched.  They describe what a
 * frame costs, and the coarse-resolution rule is decided from them -- a
 * keystroke that drew one row is not evidence about the cost of drawing the
 * picture, and letting it set fine_ms would tell that rule the frame had
 * become fast and leave it drawing at half resolution for the wrong reason. */
/* Puts the other dataset on for the length of a frame when it is its turn to
 * show, and takes it off again.
 *
 * All of it, the way tab would: its own colors, range, scale bar, contours,
 * relief and readout, through a view of the same ground.  The alternative was
 * a swipe with its line at the edge, which is less code by a function and
 * would have left one dataset's scale beside the other's picture.
 *
 * Between frames the current dataset is the current dataset, so nothing that
 * handles a key has to know about this.  Not while a box or a line is up:
 * those are in the current dataset's samples.  Returns what blink_hide needs
 * to put back, or -1. */
int blink_show(gty_app *a, gty_view *held)
{
    const gty_raster *was = a->raster;
    int               from = a->cur;

    if (!a->blink || !a->blink_side || a->nds < 2 || a->panel ||
        GTY_SELECTING(a))
        return -1;
    save_dataset(a);
    *held = a->view;
    a->cur = swipe_other(a);
    load_dataset(a);
    relink(&a->view, was, a->raster);
    a->shade_z_used = 0.0;          /* measured on the other surface */
    return from;
}

void blink_hide(gty_app *a, int from, const gty_view *held)
{
    if (from < 0) return;
    a->cur = from;
    load_dataset(a);
    a->view = *held;
    a->shade_z_used = 0.0;
}

void draw_status_frame(gty_app *a)
{
    gty_view held;
    int      from = blink_show(a, &held);

    gty_buf_clear(&a->out);
    draw_status(a, &a->out);
    blink_hide(a, from, &held);
    gty_term_flush(&a->out);
}

/* ------------------------------------------------------------ metadata */

/* Everything the file says about itself, on one screen.
 *
 * A panel rather than a line, and drawn instead of the image rather than over
 * it: text written into cells an inline image occupies is at the mercy of the
 * terminal's idea of what happens next, and a metadata display that sometimes
 * appears is worse than one that costs a keystroke to leave. */
/* Everything the file says about itself, as plain text.
 *
 * Text rather than a drawn panel because the same words are wanted in
 * three places: on the screen, in a log, and on standard output for a
 * script that has no terminal to draw on.  Composing them once and
 * positioning them separately is what makes that possible. */
/* The last column of a row is padded to its width like the others, and
   nothing follows it, so the padding is trailing whitespace on the line. */
static void trim_right(char *s)
{
    size_t n = strlen(s);

    while (n && s[n - 1] == ' ') s[--n] = 0;
}

/* What the file says about itself, a fact to a line: `key: value`. */
static void meta_text(const gty_raster *r, gty_buf *out, const char *lead)
{
    int i, n = gty_meta_count(r->meta), b, to;

    for (i = 0; i < n; i++)
        gty_buf_printf(out, "%s%s: %s\n", lead, gty_meta_key(r->meta, i),
                       gty_meta_value(r->meta, i));
    /* After the first, the unit of a band is seen by nobody until the band
       is on screen.  A run with one unit is one line: the steps of a
       variable all have its own. */
    for (b = 0; r->nbands > 1 && b < r->nbands; b = to) {
        const char *u = gty_raster_unit(r, b), *nm = gty_raster_band_name(r, b);

        for (to = b + 1; to < r->nbands; to++) {
            const char *v = gty_raster_unit(r, to);

            if (!u != !v || (u && strcmp(u, v) != 0)) break;
        }
        if (!u) continue;
        if (to - b == r->nbands)
            gty_buf_printf(out, "%sunit of every band: %s\n", lead, u);
        else if (to > b + 1)
            gty_buf_printf(out, "%sunit of bands %d to %d: %s\n", lead, b + 1,
                           to, u);
        else
            gty_buf_printf(out, "%sunit of band %d%s%s: %s\n", lead, b + 1,
                           nm ? ", " : "", nm ? nm : "", u);
    }
    if (gty_meta_dropped(r->meta))
        gty_buf_printf(out, "%s%d more, past the %d kept\n", lead,
                       gty_meta_dropped(r->meta), GTY_META_MAXENTRIES);
}

/* The bands, where the file names them.
 *
   Naming the one on screen is what a reader needs while looking at
   it; finding another one is a different question and had no answer
   at all.  22103_mag_a1.gdb is 24 channels whose first five are
   Line, flight, heading, fid and time and whose measurement is the
   twenty-fourth, so the only way to reach final_mag was to press
   Ctrl-N until it appeared.  :band takes a name now, and this is
   where the names are.

   Several to a row rather than one to a line: 24 channels is a
   list somebody scrolls past.  How many fit is measured rather
   than chosen, because the names decide it -- a radiometric grid
   has K, Th and U and a leveled magnetic survey has
   micro_leveled_correction, and a column wide enough for the
   second wastes most of a row on the first.  Written with three
   fixed columns first, and the two longest names in this very
   survey ran the row past the panel. */
static void band_list(const gty_app *a, const gty_raster *r, gty_buf *out)
{
    char row[256];
    int  i, col = 0, wide = 0, per, room;

    for (i = 0; i < r->nbands; i++) {
        const char *nm = gty_raster_band_name(r, i);
        int         w = nm ? (int)strlen(nm) : 0;

        if (w > wide) wide = w;
    }
    /* What the window has room for, not a number chosen here.
       The panel clips to the terminal like every other line, and a
       clipped row of this list loses a name -- which is the one
       thing the list exists to show.  Six for the indent this line
       carries and the margin gty_term_put_clipped leaves. */
    room = a->term.cols - 6;
    if (room < 16) room = 16;
    per = room / (wide + 5);
    if (per < 1) per = 1;

    row[0] = 0;
    for (i = 0; i < r->nbands; i++) {
        const char *nm = gty_raster_band_name(r, i);
        size_t      at = strlen(row);

        snprintf(row + at, sizeof row - at, "  %2d %-*s", i + 1,
                 wide, nm ? nm : "");
        if (++col == per) {
            trim_right(row);
            gty_buf_printf(out, "  %s\n", row);
            row[0] = 0;
            col = 0;
        }
    }
    if (col) { trim_right(row); gty_buf_printf(out, "  %s\n", row); }
}

/* Past this many, the list of bands goes after everything else.  2,920 dates
   of air temperature are 1,460 lines, and what the file said of itself was
   under them. */
enum { BANDS_FIRST = 60 };

static void info_compose(gty_app *a, gty_buf *out)
{
    const gty_raster *r = a->raster;
    const gty_vector *vec = gty_raster_vector(r);
    const char       *unit;
    gty_extent e = gty_gt_extent(&r->gt, (double)r->width, (double)r->height);
    char line[512];


    #define INFO(...) do {                                         \
        snprintf(line, sizeof line, __VA_ARGS__);                  \
        gty_buf_printf(out, "%s\n", line);                          \
    } while (0)

    if (a->nds > 1) INFO("%s   (%d of %d open)", r->name, a->cur + 1, a->nds);
    else            INFO("%s", r->name);
    gty_buf_printf(out, "\n");
    if (vec)
        INFO("  %lld reading%s in %lld %s%s", (long long)vec->npts,
             vec->npts == 1 ? "" : "s", (long long)vec->nfeat,
             vec->lines ? "line" : "shape", vec->nfeat == 1 ? "" : "s");
    else
        INFO("  %lld x %lld  %s", (long long)r->width, (long long)r->height,
             r->dtname[0] ? r->dtname : gty_dt_name(r->dt));
    if (r->nbands > 1) {
        const char *bn = gty_raster_band_name(r, r->band);

        /* Named where the file names it: "showing 3" is an index, and what
           somebody looking at a radiometric survey needs to know is that the
           index means thorium. */
        if (bn) INFO("  %d bands, showing %d, %s", r->nbands, r->band + 1, bn);
        else    INFO("  %d bands, showing %d", r->nbands, r->band + 1);

        if (bn && r->nbands <= BANDS_FIRST) band_list(a, r, out);
        else if (bn) INFO("     all of them are at the end, and :band takes a name");
    }
    INFO("  stored as %s", r->detail[0] ? r->detail : "(unrecorded)");
    if (r->kind) INFO("  about the format  :h %s", r->kind);
    /* Said under the line it corrects.  That line names the columns as the
       file has them -- "x=column 1 y=column 2" -- and after :swapxy the pair
       is being read the other way round, so leaving it alone would print a
       true sentence that reads as a false one. */
    {
        const gty_vector *vv = gty_raster_vector(r);

        if (vv && vv->swapped)
            INFO("  those two the other way round -- :swapxy is on");
    }
    if (!vec)
        INFO("  read in %dx%d tiles, %d pyramid level%s", r->tile_w, r->tile_h,
             r->nlevels, r->nlevels == 1 ? " (no overviews)" : "s");
    if (r->has_nodata) INFO("  nodata %g%s", r->nodata,
                            r->scaled ? ", as stored" : "");
    else if (!vec)     INFO("  no nodata value");
    /* Said, because the numbers on screen are then not the numbers in the
       file, and somebody comparing a readout with another program's needs
       to know which of the two they are looking at. */
    if (r->scaled)
        INFO("  values are stored x %g %c %g, as the file says to read them",
             r->scale, r->offset < 0 ? '-' : '+',
             r->offset < 0 ? -r->offset : r->offset);
    gty_buf_printf(out, "\n");

    /* Two halves: what the file said, and what this program made of it.
       They earn two fields when the file names a code and this resolved it
       -- "EPSG:32755  --  UTM 55S" -- which is most files.

       A file that spells its system out instead gives a name that resolves
       to itself, and then the line said one thing twice: a Geosoft
       parameter registry produced "WGS 84 / UTM zone 11N  --  WGS 84 / UTM
       zone 11N", and a WKT description does the same.  Nothing was wrong
       behind it; the second field simply had nothing to add. */
    {
        const char *said = r->crs[0] ? r->crs
                                     : "no coordinate system recorded";
        const char *made = a->proj.kind != GTY_PROJ_NONE ? a->proj.name : NULL;

        if (made && strcmp(said, made) != 0) INFO("  %s  --  %s", said, made);
        else                                 INFO("  %s", said);
    }
    /* A survey has no pixels, and its extent is its readings'. */
    if (vec) {
        e = vec->extent;
        if (vec->lines) INFO("  readings about %.6g apart", vec->spacing);
    } else {
        INFO("  origin %.4f %.4f", r->gt.a[0], r->gt.a[3]);
        INFO("  pixel  %.6g x %.6g", gty_gt_pixel_width(&r->gt),
             gty_gt_pixel_height(&r->gt));
    }
    if (!gty_gt_is_north_up(&r->gt))
        INFO("  rotated: [%g %g %g %g]", r->gt.a[1], r->gt.a[2],
             r->gt.a[4], r->gt.a[5]);
    INFO("  extent %.4f .. %.4f, %.4f .. %.4f",
         e.xmin, e.xmax, e.ymin, e.ymax);
    if (a->proj.kind != GTY_PROJ_NONE) {
        double lo1, la1, lo2, la2;
        char   c1[64], c2[64];

        if (gty_proj_to_lonlat(&a->proj, e.xmin, e.ymin, &lo1, &la1) == 0 &&
            gty_proj_to_lonlat(&a->proj, e.xmax, e.ymax, &lo2, &la2) == 0) {
            gty_proj_format_lonlat(c1, sizeof c1, lo1, la1);
            gty_proj_format_lonlat(c2, sizeof c2, lo2, la2);
            INFO("         %s  ..  %s", c1, c2);
        }
    }
    gty_buf_printf(out, "\n");
    unit = gty_raster_unit(r, r->band);
    INFO("  showing [%.6g, %.6g]%s%s through %s%s", a->vmin, a->vmax,
         unit ? " " : "", unit ? unit : "",
         a->cmap->name, a->invert ? " inverted" : "");
    INFO("  mode %s", gty_kind_name(a->ds[a->cur].kind));

    if (vec && vec->said) {
        gty_readout ro;

        probe_readout(a, 0, &ro);
        if (ro.said) INFO("  pointing at %s", ro.said);
    }

    {
        gty_buf said;

        memset(&said, 0, sizeof said);
        meta_text(r, &said, "  ");
        if (said.len) {
            gty_buf_printf(out, "\n  In its own words\n\n");
            gty_buf_append(out, said.data, said.len);
        }
        gty_buf_free(&said);
    }
    if (r->nbands > BANDS_FIRST && gty_raster_band_name(r, 0)) {
        gty_buf_printf(out, "\n  Every band\n\n");
        band_list(a, r, out);
    }
    #undef INFO
}

/* Wraps one already-laid-out line, indenting what runs over.
 *
 * Not wrap_into: that one refills paragraphs, and every line here is a table
 * row whose two-space margin it would treat as prose and join to the row
 * above. */
static void wrap_line_into(gty_buf *dst, const char *p, size_t len, int width)
{
    int lead = 0;

    if (len == 0) { gty_buf_append(dst, "\n", 1); return; }
    while ((size_t)lead < len && p[lead] == ' ') lead++;
    /* Four past the line's own margin, so a continuation is visibly one. */
    gty_wrap_line(dst, p, len, lead + 4, width);
}

/* The same words, folded to a window.
 *
 * `cols` of 0 means there is no window -- a log, or a script's standard
 * output -- and the lines are left as composed.  Given a width, long lines
 * wrap rather than being clipped: everything long in this panel ends in
 * numbers, the extent being two coordinate pairs, and at sixty columns the
 * clip landed inside one of them.  `6795200.0000 .. 7000000.0000` came out
 * as `6795200.0000 .. 700>`, which reads like a coordinate that was never
 * there. */
void info_text(gty_app *a, gty_buf *out, int cols)
{
    gty_buf      raw;
    const char *p, *end;

    if (cols <= 0) { info_compose(a, out); return; }

    memset(&raw, 0, sizeof raw);
    info_compose(a, &raw);
    p = (const char *)raw.data;
    end = p + raw.len;
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        size_t      len = nl ? (size_t)(nl - p) : (size_t)(end - p);

        wrap_line_into(out, p, len, cols);
        if (!nl) break;
        p = nl + 1;
    }
    gty_buf_free(&raw);
}



/* The manual, scrolled.
 *
 * The text was rendered into a->help when the panel was opened; this walks it
 * and prints the visible window of lines.  Long lines are truncated rather
 * than wrapped: help.c wraps its bodies to 72 columns, so truncation only
 * bites in a window narrower than that, and a hard cut is easier to recognize
 * as "your window is too narrow" than a ragged rewrap would be. */
/* The cursor and the selection, painted over a row that is already drawn.
 *
 * `line` is the index into the panel's text, `p`/`len` the bytes of it.  What
 * is highlighted is a byte range, turned into a screen column by measuring
 * the prefix the way gty_term_put_clipped measures it -- one character, one
 * column -- so the block lands on the character it names.
 *
 * A cursor with no selection is a one-character block, which is what a
 * terminal editor looks like and, unlike the terminal's own cursor, is
 * something a test can find in the output buffer. */
static void help_mark_row(const gty_app *a, gty_buf *out, int row, int line,
                          const char *p, int len)
{
    int from = -1, to = -1;
    int lo = a->help_sel, hi = a->help_cur;
    int lo_col = a->help_sel_col, hi_col = a->help_col;
    int col, i;
    char one[1024];

    if (a->help_sel < 0) {
        if (line != a->help_cur) return;
        /* col_on's clamping, done here rather than reached across the seam:
           draw.c does not own the cursor and must not move it. */
        from = hi_col >= len ? (len ? len - 1 : 0) : hi_col;
        while (from > 0 && (p[from] & 0xc0) == 0x80) from--;
        to = from + 1;
        while (to < len && (p[to] & 0xc0) == 0x80) to++;
        if (len == 0) { from = 0; to = 0; }
    } else {
        if (hi_col >= len) hi_col = len ? len - 1 : 0;
        while (hi_col > 0 && (p[hi_col] & 0xc0) == 0x80) hi_col--;
        if (lo > hi || (lo == hi && lo_col > hi_col)) {
            int t = lo; lo = hi; hi = t;
            t = lo_col; lo_col = hi_col; hi_col = t;
        }
        if (line < lo || line > hi) return;
        if (a->help_linewise) { from = 0; to = len; }
        else {
            from = line == lo ? lo_col : 0;
            to   = line == hi ? hi_col : len;
            if (line == hi) {
                to++;
                while (to < len && (p[to] & 0xc0) == 0x80) to++;
            }
        }
        if (from > len) from = len;
        if (to > len) to = len;
    }
    if (to < from) return;

    /* Where that byte sits on the screen, measured the way the row was
       written: the panel starts at column 1. */
    for (i = 0, col = 0; i < from && i < (int)sizeof one - 1; i++)
        if ((p[i] & 0xc0) != 0x80) col++;
    gty_term_move(out, row, col + 1);
    gty_term_reverse(out, 1);
    if (to > from) {
        int n = to - from;
        if (n > (int)sizeof one - 1) n = (int)sizeof one - 1;
        memcpy(one, p + from, (size_t)n);
        one[n] = 0;
        gty_term_put_clipped(out, one, a->term.cols - col);
    } else {
        /* A blank line inside a selection, or a cursor resting on one.  A
           space rather than the line's own bytes, because it has none: the
           byte at `p` is the newline that ended the line before, and writing
           that moves the terminal's cursor down a row -- which on the last
           row of the panel scrolls the screen out from under the footer.
           Found by photographing a linewise selection whose second line was
           blank, which is every second line of the metadata panel. */
        gty_buf_puts(out, " ");
    }
    gty_term_reverse(out, 0);
    gty_term_reset_style(out);
}

static void draw_help(gty_app *a, gty_buf *out)
{
    int         rows = a->term.rows - 1;   /* the status line keeps one */
    int         row = 1, line = 0;
    const char *p = (const char *)a->help.data;
    const char *end = p + a->help.len;

    if (rows < 1) rows = 1;
    gty_term_clear(out);

    /* The text was wrapped to this width when the topic was opened; a resize
       since then means doing it again.
     *
     * The two diagnostic panels are wrapped again every frame regardless,
     * because they describe a system that is still moving and a snapshot of
     * one is not a diagnostic -- it is a claim about a moment nobody can see
     * any more.  `geotty --cmd stats` opened one before the terminal had been
     * probed, and it sat on screen saying the terminal had answered nothing
     * while the log, four lines later, recorded exactly what it answered.
     * Rewrapping a few kilobytes of text costs nothing beside the frame it
     * is drawn in. */
    if (a->help_width != a->term.cols - 2 || help_is_live(a))
        render_help(a);

    while (p < end && row <= rows) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        size_t      len = nl ? (size_t)(nl - p) : (size_t)(end - p);

        if (line >= a->help_top) {
            gty_term_move(out, row, 1);
            /* The title is the first line of whatever was generated, and it
               is the one line that is a heading rather than a sentence. */
            gty_help_write_line(out, p, len, line == 0, 1);
            gty_term_reset_style(out);
            /* And then the cursor and the selection over the top of it, as a
               second pass on the same row.
             *
               Over rather than through, because gty_help_write_line colors a
               line by reading what its parts are -- a key, a command, prose
               -- and splitting it into three pieces to highlight the middle
               one would color each piece as though it were a whole line.
               Writing the span again in reverse video costs one more escape
               and leaves that reading intact.  It also loses the syntax
               color under the selection, which is what a selection should
               look like. */
            help_mark_row(a, out, row, line, p, (int)len);
            row++;
        }
        line++;
        if (!nl) break;
        p = nl + 1;
    }

    /* Say so when there is more, because a help screen that silently ends
       mid-sentence reads as a bug in the help rather than a short window.
       The footer is written last and truncated to the window, so it can
       never wrap and scroll the screen out from under itself. */
    {
        char foot[160];
        int  max = a->term.cols - 2;

        /* What to press, and where you are.  Two footers rather than one
           because a panel that fits needs no scrolling advice and every
           panel needs to say how to copy out of it -- which is the whole
           reason the cursor exists, and is not guessable. */
        if (a->help_sel >= 0)
            snprintf(foot, sizeof foot,
                     "  -- %s --  move to extend, y copies, q clears  "
                     "(%d/%d)",
                     a->help_linewise ? "SELECT LINES" : "SELECT",
                     a->help_cur + 1, a->help_lines);
        else {
            /* Enter is named where it goes somewhere: the manual, its
               index and a word search.  On :info or :stats it has nothing
               to follow, and a footer that offers a key which then says
               "nothing to follow" on every line is worse than one that
               does not mention it.
             *
               The motion keys gave their place to / when search arrived.
               Both would not fit: with Enter and / the line ran past
               eighty columns at (120/120), and the count is the part that
               gets clipped.  Of the two, hjkl is the one somebody tries
               unprompted and / the one they would not know was there. */
            int manual = a->help_kind == GTY_HELP_INDEX ||
                         a->help_kind == GTY_HELP_TOPIC ||
                         a->help_kind == GTY_HELP_SEARCH;

            snprintf(foot, sizeof foot,
                     "  %s%s/ finds, v selects, y copies, q closes  (%d/%d)",
                     a->help_top + rows < a->help_lines ? "-- more --  "
                                                        : "",
                     manual ? "Enter follows, " : "hjkl moves, ",
                     a->help_cur + 1, a->help_lines);
        }
        if (max < 0) max = 0;
        gty_term_move(out, a->term.rows, 1);
        gty_term_put_clipped(out, foot, max);
    }
}

/* How the renderer is asked to draw, in one place.
 *
 * Two callers need it -- the frame on screen and the frame written to a file
 * -- and they were building it separately, which is a slow way of arranging
 * for an exported image to stop matching what the user was looking at. */
static void render_opts(const gty_app *a, gty_render_opts *o)
{
    memset(o, 0, sizeof *o);
    o->cmap = a->cmap;
    o->vmin = a->vmin;
    o->vmax = a->vmax;
    o->invert = a->invert;
    /* NULL when linear, which is the identity and one array read per pixel
       cheaper.  The table lives in the working set, so it follows a dataset
       change the way the colormap does. */
    o->tf = a->dist == GTY_DIST_LINEAR ? NULL : a->tf;
    /* Of the frame being drawn, which may be a half-size one: the height is
       a share of the picture and not a number of pixels. */
    o->wiggle = a->wiggle / 100.0 * a->img.h;
    /* Black, and the same black for a place with no survey and a place in
       the survey with no reading.  They were two grays six values apart,
       which is a distinction the eye reports as a smudge rather than as
       information; where the data stops is drawn as a line instead, which
       can be seen.  Black rather than dark gray because a colormap has to
       read against it and every one of them starts dark. */
    o->bg[0] = 0;  o->bg[1] = 0;  o->bg[2] = 0;
    o->nodata_rgb[0] = 0; o->nodata_rgb[1] = 0; o->nodata_rgb[2] = 0;
    /* Not black: this one means "the tiles have not arrived", which is a
       statement about the program rather than about the ground, and it is
       worth being able to tell from an empty view. */
    o->loading_rgb[0] = 28; o->loading_rgb[1] = 28; o->loading_rgb[2] = 34;
}

/* The scales drawn onto a frame: what the colors mean, and how far it is
   across.  Both are labeled from here because only the app knows what the
   numbers are -- the value range it is showing, and whether the raster's
   world units are meters or degrees. */
/* A contour interval nobody had to choose.
 *
 * Turning contours on and being asked for an interval first is a worse
 * experience than being shown some: the number that makes a readable map
 * depends on the range in view, which is the thing the user has just changed
 * by zooming.  So a first interval is picked from the range and can then be
 * overridden, and it is picked in the units a person would have picked in --
 * one, two or five times a power of ten -- because a map contoured every
 * 6.4375 is a map nobody can read a value off.
 *
 * About fifteen lines across the range: enough to show shape, few enough to
 * see the picture underneath. */
double gty_nice_step(double span, int want)
{
    double raw, mag, norm;

    if (!(span > 0.0) || want < 1) return 0.0;
    raw = span / want;
    mag = pow(10.0, floor(log10(raw)));
    norm = raw / mag;
    if (norm < 1.5)      return 1.0 * mag;
    else if (norm < 3.5) return 2.0 * mag;
    else if (norm < 7.5) return 5.0 * mag;
    return 10.0 * mag;
}

/* The interval in force: the one that was asked for, or one chosen from what
   is on screen.  Not stored back, so that a range the user changes gets a
   fresh suggestion while a chosen interval is never quietly replaced. */
double contour_interval(const gty_app *a)
{
    if (a->contour_interval > 0.0) return a->contour_interval;
    return gty_nice_step(a->vmax - a->vmin, 15);
}

/* Contours and the grid, over a picture that is otherwise finished.
 *
 * After the hillshade, because a contour is a line on the map rather than a
 * property of the surface and shading it would make it fade wherever the
 * slope faced away.  Before the color bar and the scale bar, which are
 * furniture and belong on top of everything. */
static void draw_marks(gty_app *a, const float *vals)
{
    /* Both refusals belong to the frame, so both are worked out here and
       nowhere else.
     *
       They used to be remembered: five places -- three in the contour
       command, one in a buffer switch and one in undo -- set them back to
       zero, because a field that outlived its own setting would describe
       something that was no longer on.  Cleared at the top of the frame
       that recomputes them, none of those five is needed, and the field
       cannot outlive anything.

       Nothing to contour is a third refusal.  A ternary, a stack and a
       swipe compose their pixels out of several datasets and hand no value
       field over, so `contour 25 | ternary on` answered about the interval
       and then drew a picture with no lines on it.  The message the other
       order gives -- ternary refusing a contour dataset by name -- was
       never reached, because nothing was refusing anything: the contours
       were simply not asked for. */
    a->contour_said = a->contour && !vals ? -3 : 0;
    a->grid_said = 0;

    if (a->contour && vals) {
        gty_contour_opts c;

        memset(&c, 0, sizeof c);
        c.base = a->contour_base;
        c.interval = contour_interval(a);
        c.index_every = a->contour_index;
        /* The sample lattice, in framebuffer pixels.  The overlay marches
           samples rather than pixels and cannot ask the view for them, so
           the step and the first sample center are handed over: the step
           is pixels per sample on each axis, and the origin is the center
           of the sample the top-left pixel falls in -- which is usually
           left of and above the image, and the overlay allows for it. */
        {
            double col, row;

            c.stepx = a->view.scale > 0.0 ? 1.0 / a->view.scale : 0.0;
            c.stepy = gty_view_scale_y(&a->view) > 0.0
                    ? 1.0 / gty_view_scale_y(&a->view) : 0.0;
            gty_view_to_raster(&a->view, 0.0, 0.0, &col, &row);
            gty_view_to_screen(&a->view, floor(col) + 0.5, floor(row) + 0.5,
                              &c.ox, &c.oy);
            /* The moving frame is half size and drawn to the same cell
               box, so one of its pixels is two on the screen. */
            c.pixel_scale = a->frame_coarse ? 2.0 : 1.0;
        }
        /* Recorded rather than announced.  A message repeated every frame
           cannot be read and buries whatever else the status line had to
           say; a field that is present while the condition is and gone
           when it is not says the same thing and stops saying it by
           itself.  Two conditions now, and they want different words: too
           many levels is answered with a coarser interval, too far out is
           answered by zooming in. */
        a->contour_said = gty_draw_contours(&a->img, vals, &c);
        if (a->contour_said == -1)
            gty_log("contour: interval %g refused over range %g..%g",
                   c.interval, a->vmin, a->vmax);
        else if (a->contour_said == -2)
            gty_log("contour: %.2gx%.2g px per sample, under the %d a line "
                   "needs to mean anything", c.stepx, c.stepy,
                   GTY_CONTOUR_MIN_PX);
    }

    if (a->grid) {
        gty_grid_opts g;

        memset(&g, 0, sizeof g);
        g.x0 = a->grid_ox;
        g.y0 = a->grid_oy;
        g.dx = a->grid_dx;
        g.dy = a->grid_dy;
        g.label = a->grid_label;
        /* The rows the color bar is about to take.  It is drawn after the
           grid and covers what is under it, which left a northing label
           whose line crossed the left edge low enough showing as its first
           two digits with the bar's own text over the rest.  Asked of the
           bar rather than guessed, because the bar drops its labels on a
           small framebuffer and then takes a third of the height. */
        g.reserve_bottom = a->colorbar && !a->ternary &&
                           a->shade != GTY_SHADE_GRAY &&
                           !(a->stack && !a->ds[a->cur].shown)
                             ? gty_render_colorbar_rows(&a->img, 1) : 0;
        a->grid_said =
            (gty_draw_grid(&a->img, &a->view, &a->raster->gt, &a->frame, &g) < 0);
        if (a->grid_said)
            gty_log("grid: spacing %g refused at scale %g", g.dx, a->view.scale);
    }
}

static void draw_overlays(gty_app *a, const gty_render_opts *o)
{
    char lo[24], hi[24];
    double px;

    if (!a->colorbar) return;

    /* A ternary picture is three ramps at once, so there is no single scale
       to draw and the bar would show whichever colormap happened to be
       current -- a legend for a map that is not on screen, which is worse
       than no legend.  Which file is which color is said in words instead,
       where there is room to say it.
     *
       Gray shading is the same case: the values are not on the screen at all,
       only the shape.  The distance scale still applies to both and is still
       drawn for both.

       An active layer that is hidden is the third instance of it, and was
       missed because the rule had only ever been applied where it was first
       written.  The bar, the readout and the histogram all describe the
       active layer -- that is what makes one layer restylable inside a
       stack -- and :la hide does not stop a layer being active, since
       setting one up before showing it is most of what hiding is for.  So
       the bar was drawing that layer's ramp over a picture drawn from
       another one: measured on the Eagle survey, eagle_residualmag under
       eagle_rad_pct_k with K hidden gave a blue-white-red magnetic map
       under a black-red-yellow bar reading 0.9509 to 1.981, which is
       potassium.  The status line says "(hidden)" now, but a PNG has no
       status line, so a figure carried the false legend and nothing else.
       No bar is worse than no legend only when the legend is true. */
    if (!a->ternary && a->shade != GTY_SHADE_GRAY &&
        !(a->stack && !a->ds[a->cur].shown)) {
        snprintf(lo, sizeof lo, "%.4g", a->vmin);
        snprintf(hi, sizeof hi, "%.4g", a->vmax);
        /* And the unit, where there is room for it: a figure gets passed on
           without the file it was made from. */
        if (!a->diff && gty_raster_unit(a->raster, a->raster->band)) {
            char        with[80];
            const char *u = gty_raster_unit(a->raster, a->raster->band);

            /* The font has no percent sign -- five rows of three cannot hold
               one without loose pixels -- and potassium is given in it. */
            snprintf(with, sizeof with, "%s %s", hi,
                     strcmp(u, "%") == 0 ? "pct" : u);
            if (gty_render_can_write(with) &&
                gty_render_label_scale(lo, with, GTY_MIN(a->img.w / 4, 240),
                                       1) > 0)
                snprintf(hi, sizeof hi, "%s", with);
        }
        gty_render_colorbar(&a->img, o, lo, hi);
    }

    /* One framebuffer pixel covers `scale` raster pixels, each of which is
       the geotransform's pixel size across.  A raster with no geotransform
       gets no distance scale rather than a meaningless one. */
    px = gty_gt_pixel_width(&a->raster->gt) * a->view.scale;
    if (px > 0.0 && a->raster->gt.a[1] != 1.0)
        gty_render_scalebar(&a->img, px,
                           ground_unit(a->raster));
}

/* The distribution of what is on screen -- or of what is inside the region,
 * if one is up, since that is then what the contrast keys are working on.
 *
 * Sampled per frame rather than cached, because a frame is only drawn when
 * something changed, and everything that changes the picture also changes
 * this.  Four thousand samples: enough for sixty-four bins, and a quarter of
 * what the stretch uses, because a shape does not need the precision a
 * percentile does. */
/* The curve has the top of the frame, unless a line is up: its profile is
   about the line just drawn. */
static int curve_shown(const gty_app *a)
{
    return a->curve && a->curve_n > 1 && a->mode != GTY_MODE_LINE;
}

static void draw_curve(gty_app *a, const gty_render_opts *o)
{
    if (curve_shown(a))
        gty_render_curve(&a->img, o, a->curve_v, a->curve_n, a->curve_band);
}

static void draw_histogram(gty_app *a)
{
    enum { MAXS = 64 * 64 };
    static float s[MAXS];
    double x0, y0, x1, y1, dmin, dmax;
    int    n, i;
    gty_render_opts o;

    /* Both want the top of the frame, and a profile is the more specific
       answer: it is about the line just drawn, and the distribution is about
       the whole view whether or not one was asked for. */
    if (!a->hist || a->mode == GTY_MODE_LINE || curve_shown(a)) return;

    /* A difference is not in any file, so it is sampled from the frame that
       was just composed rather than from the raster. */
    if (a->diff && a->nds > 1) {
        size_t total = (size_t)a->img.w * a->img.h, k;
        size_t stride = total / MAXS + 1;

        n = 0;
        for (k = 0; k < total && n < MAXS; k += stride)
            if (a->dbuf[k] == a->dbuf[k]) s[n++] = a->dbuf[k];
        if (n < 2) return;
    } else {
        if (GTY_SELECTING(a)) region_box(a, &x0, &y0, &x1, &y1);
        else           gty_view_bounds(&a->view, &x0, &y0, &x1, &y1);

        /* A survey drawn from its readings has no tiles to resample, so the
           readings inside the rectangle are the distribution.  The same
           idea as `a`, whose comment in auto_range says why it matters:
           "the one dataset where stretching to what is on screen matters
           most -- one hot line otherwise sets the range for the whole
           flight."  The histogram is how you see that hot line, and it drew
           nothing at all on a survey and said nothing either.  Refusing was
           the alternative and it would have been a false reason: the
           readings are right there, and percentiles already walk them. */
        if (gty_raster_vector(a->raster))
            n = gty_render_vector_sample(a->raster, x0, y0, x1, y1, s, MAXS);
        else
            n = gty_render_sample_region(a->cache, a->raster,
                                        gty_view_level(&a->view,
                                                      a->raster->nlevels),
                                        x0, y0, x1, y1, s, MAXS);
        if (n < 2) return;
    }

    /* The axis spans the data, not the display range: the point is to see
       what is being clipped, which needs the clipped part to be on it. */
    dmin = dmax = s[0];
    for (i = 1; i < n; i++) {
        if (s[i] < dmin) dmin = s[i];
        if (s[i] > dmax) dmax = s[i];
    }
    /* But never a window so much wider than the display range that the part
       being adjusted is a few pixels of it. */
    if (dmin > a->vmin) dmin = a->vmin;
    if (dmax < a->vmax) dmax = a->vmax;

    render_opts(a, &o);
    gty_render_histogram(&a->img, &o, s, n, dmin, dmax);
}

/* The selection box, in framebuffer pixels.
 *
 * Drawn after everything else and outside the colorbar's business, so it sits
 * on top of the picture rather than being resampled with it. */
static void draw_region(gty_app *a)
{
    double rx0, ry0, rx1, ry1, sx0, sy0, sx1, sy1;

    if (!GTY_SELECTING(a)) return;

    if (a->mode == GTY_MODE_LINE) {
        gty_view_to_screen(&a->view, a->anchor_x, a->anchor_y, &sx0, &sy0);
        gty_view_to_screen(&a->view, a->cur_x, a->cur_y, &sx1, &sy1);
        gty_render_line(&a->img, (int)(sx0 + 0.5), (int)(sy0 + 0.5),
                       (int)(sx1 + 0.5), (int)(sy1 + 0.5));
        return;
    }

    region_box(a, &rx0, &ry0, &rx1, &ry1);
    gty_view_to_screen(&a->view, rx0, ry0, &sx0, &sy0);
    gty_view_to_screen(&a->view, rx1, ry1, &sx1, &sy1);
    gty_render_rect(&a->img, (int)(sx0 + 0.5), (int)(sy0 + 0.5),
                   (int)(sx1 + 0.5), (int)(sy1 + 0.5));
}

/* The values along the line, across the top of the frame. */
static void draw_profile(gty_app *a)
{
    static float s[GTY_PROFILE_MAX];
    gty_render_opts o;
    int n, want = a->img.w;

    if (a->mode != GTY_MODE_LINE) return;
    if (want > GTY_PROFILE_MAX) want = GTY_PROFILE_MAX;
    if (want < 2) return;

    n = line_samples(a, s, want);
    if (n < 2) return;

    render_opts(a, &o);
    gty_render_profile(&a->img, &o, s, n);
}

/* Renders one dataset into a vertical band of the framebuffer.
 *
 * The band is a window onto the same view as everything else, so the sub-view
 * keeps the scale and shifts the center by however far the band's middle is
 * from the frame's -- which is what makes two datasets drawn side by side
 * show the same ground rather than two views of it.
 *
 * Rendering into a scratch image and copying is a row memcpy per row.  The
 * alternative, teaching the renderer about destination rectangles, would
 * widen the one interface this program keeps deliberately narrow. */
static void render_band(gty_app *a, const gty_dataset *d, int x0, int w,
                        const gty_render_opts *base)
{
    gty_render_opts o = *base;
    gty_view v = a->view;
    int y;

    if (w < 1 || x0 < 0 || x0 + w > a->img.w) return;

    /* Into the band, then into the other file's pixels.  The order matters:
       the offset is in screen pixels of the shared view, and the conversion
       is what makes "the same ground" mean the same ground. */
    v.w = w;
    v.cx += ((double)x0 + w * 0.5 - a->img.w * 0.5) * v.scale;
    relink(&v, a->raster, d->raster);

    o.cmap = d->cmap;
    o.vmin = d->vmin;
    o.vmax = d->vmax;
    o.invert = d->invert;
    /* The other side of a swipe keeps its own distribution, as it keeps its
       own colormap and range: the two halves are two pictures of the same
       ground and the comparison is only honest if each is drawn its own
       way. */
    o.tf = d->dist == GTY_DIST_LINEAR ? NULL : d->tf;

    gty_image_resize(&a->scratch, w, a->img.h);
    gty_render(&a->scratch, d->cache, d->raster, &v, &o);
    /* In here, where the view and the colors are this dataset's.  It was
       drawn into the finished frame afterward, through the current dataset's
       view and range, so two surveys with different corners were compared
       with one of them lying where the other was. */
    if (gty_raster_vector(d->raster))
        gty_render_vector(&a->scratch, d->raster, &v, &o, 0, w - 1);

    for (y = 0; y < a->img.h; y++) {
        memcpy(a->img.rgb + ((size_t)y * a->img.w + x0) * 3,
               a->scratch.rgb + (size_t)y * w * 3, (size_t)w * 3);
        /* The mask travels with the pixels, or the outline would be drawn
           from whichever dataset was rendered into the scratch last. */
        memcpy(a->img.have + (size_t)y * a->img.w + x0,
               a->scratch.have + (size_t)y * w, (size_t)w);
    }
}

/* White, against every colormap: they are built to read against a dark
   background and none of them ends here. */
static const uint8_t EDGE_RGB[3] = { 255, 255, 255 };

/* ---------------------------------------------------------------- drawing */

/* Gives the view a new framebuffer size, and decides what that should mean
   for what is on screen.
 *
 * Two callers, and they are the same problem: the terminal changed shape, or
 * the terminal finally said what shape it was.  Every session starts with a
 * provisional character cell, because the pixel query takes a few
 * milliseconds to come back, so the first frame is always laid out against a
 * guess and this repairs it.
 *
 * Whether the whole dataset was framed decides the answer, and the question
 * is about the *scale* rather than the center: a view at the fit scale that
 * has merely been panned is still looking at the whole dataset, so it is
 * refitted and the pan is kept.  Asking the stricter question cost a real
 * bug -- pressing a pan key in the first fifty milliseconds left the raster
 * drawn at two thirds of the window for the rest of the session. */
void relayout_view(gty_app *a, int w, int h)
{
    int    was_fit, first;
    double cx, cy;

    /* The guard is here rather than in the caller because there are two
       callers now and they must not disagree about when a layout has
       happened.  draw_frame asks every frame and this is what makes that
       cheap; sync_cell_size asks the moment the display geometry changes,
       so that `:gfx` leaves a view somebody can immediately ask questions
       about rather than one that is right from the next frame onward. */
    if (w == a->fb_w && h == a->fb_h) return;
    /* Asked before the assignment below: a framebuffer that has never had
       a size is the first layout of the session, which is the one case
       where fb_cell_w is zero for a reason nobody stated. */
    first = a->fb_w == 0 && a->fb_h == 0;
    gty_log("frame: %dx%d cells, cell %dx%d, image %dx%d",
           a->term.cols, a->term.rows, a->gfx->cell_w, a->gfx->cell_h, w, h);
    a->fb_w = w;
    a->fb_h = h;

    was_fit = gty_view_is_fit_scale(&a->view, a->raster->width,
                                   a->raster->height);
    cx = a->view.cx;
    cy = a->view.cy;

    gty_image_resize(&a->img, w, h);
    gty_view_resize(&a->view, a->img.w, a->img.h);

    /* What must not change when the framebuffer does is the ground under one
       character cell.  The window is the same size on the desk and holds the
       same number of cells; all that changed is how finely each cell is
       painted.
     *
       One cell is gfx->cell_w screen pixels across, so that ground is
       cell_w * scale, and holding it means scaling by the ratio of the two
       cell widths.  One multiplication covers both axes: the ground a cell
       covers vertically is scale * cell_w * term.cell_h / term.cell_w, so
       its ratio to the horizontal is a property of the font and not of the
       backend.
     *
       A terminal resize leaves cell_w alone, so the scale is untouched and a
       wider window shows more ground, which is what a wider window should
       do.  A backend change leaves the cell count alone and moves cell_w,
       and that is the case this is really for.  Measured before it existed,
       at --zoom 4 on an 80x25 window: one cell covered 2000 m under iterm
       and 200 m the instant :gfx ansi ran -- the same view, magnified ten
       times, because a screen pixel had gone from a tenth of a cell to a
       whole one and nothing adjusted for it. */
    if (a->fb_cell_w > 0 && a->gfx->cell_w > 0 &&
        a->gfx->cell_w != a->fb_cell_w) {
        double was = a->view.scale;

        a->view.scale *= (double)a->fb_cell_w / (double)a->gfx->cell_w;
        /* What this line does to the scale is the one thing the log did
           not say, and it cost a session's debugging: a reloaded zoom
           came back divided by eleven and nothing recorded which of the
           three rules below had touched it.  Now the log answers it. */
        gty_log("layout: cell %d -> %d, scale %g -> %g (ground per cell kept)",
               a->fb_cell_w, a->gfx->cell_w, was, a->view.scale);
    } else if (a->fb_cell_w == 0 && !first) {
        /* Not the first layout, and yet no cell is remembered: something
           stated this scale -- a session's zoom line, --zoom, :zoom --
           and it is samples per screen pixel of wherever it lands. */
        gty_log("layout: scale %g taken as stated", a->view.scale);
    }
    a->fb_cell_w = a->gfx->cell_w;

    if (was_fit) {
        fit_view(a);
        a->view.cx = cx;
        a->view.cy = cy;
        gty_log("layout: refitted to %g -- the whole dataset was framed",
               a->view.scale);
    }
    gty_view_clamp_scale(&a->view, a->raster->width, a->raster->height);
    gty_view_clamp(&a->view, a->raster->width, a->raster->height);
}

int gty_want_coarse(double fine_ms, int scales_to_cells, int panel,
                   int want_fine, uint64_t now, uint64_t last_frame_ns)
{
    /* The pass that owes the sharp picture is never the one to soften it. */
    if (want_fine) return 0;
    /* A panel is text: there is no picture to coarsen. */
    if (panel) return 0;
    /* A backend that does not scale to a cell box would draw a picture that
       is smaller rather than softer, which is not the trade on offer. */
    if (!scales_to_cells) return 0;
    /* Nothing is given up until a full frame has shown it is worth giving
       up.  Read from the last *full* frame, never the last frame, or a
       coarse frame's own quickness argues against drawing another one and
       the two alternate for ever. */
    if (fine_ms <= GTY_COARSE_MS) return 0;
    /* And only while the view is moving.  No frame yet, or a long gap since
       the last one, means this is the first of a movement rather than the
       middle of one -- and a movement of one frame is over before a soft
       picture could earn anything. */
    if (last_frame_ns == 0) return 0;
    return now - last_frame_ns < GTY_BURST_NS;
}

int gty_want_refine(int coarse_frame, int dirty, uint64_t now,
                   uint64_t last_activity_ns)
{
    if (!coarse_frame) return 0;   /* the picture is already sharp */
    if (dirty) return 0;           /* a frame is owed anyway; let it draw */
    /* Nothing has happened since the program started, which is not the same
       as nothing having happened for a fifth of a second. */
    if (last_activity_ns == 0) return 0;
    return now - last_activity_ns > GTY_SETTLE_NS;
}

int gty_status_wanted(int panel, int cmd_mode, int have_status)
{
    if (panel != GTY_PANEL_HELP) return 1;
    return cmd_mode || have_status;
}

/* Read once: this is on the frame path, and getenv is not free. */
static double frame_log_ms(void)
{
    static double ms = -1.0;

    if (ms < 0.0) {
        const char *v = getenv("GEOTTY_FRAME_LOG_MS");
        char       *end;

        ms = 33.0;
        if (v && *v) {
            double d = strtod(v, &end);
            if (end != v && d >= 0.0) ms = d;
        }
    }
    return ms;
}

void draw_frame(gty_app *a)
{
    uint64_t t0 = gty_time_ns(), t_render, t_encode, t1;
    int w, h, rw, rh, coarse, from;
    gty_view fine, held;
    int img_rows = a->term.rows - 1;

    if (img_rows < 1) img_rows = 1;
    a->gfx->viewport(a->gfx, a->term.cols, img_rows, &w, &h);
    relayout_view(a, w, h);
    from = blink_show(a, &held);

    /* Half resolution while the view is moving -- see the comment on fine_ms
       in app.h for what this buys and what it costs.  A panel is text and
       has no picture to coarsen; a backend that does not scale to a cell box
       would draw a smaller picture rather than a softer one. */
    coarse = gty_want_coarse(a->fine_ms, a->gfx->scales_to_cells, a->panel,
                            a->want_fine, t0, a->last_frame_ns);
    rw = coarse ? w / 2 : w;
    rh = coarse ? h / 2 : h;
    if (rw < 1) rw = 1;
    if (rh < 1) rh = 1;
    if (coarse != a->said_coarse) {
        gty_log("frame: %s (last full frame %.1f ms, threshold %.0f)",
               coarse ? "half resolution while moving" : "full resolution",
               a->fine_ms, GTY_COARSE_MS);
        a->said_coarse = coarse;
    }

    /* The view the user is told about never changes.  The renderer and every
       overlay in it read a->view, so the coarse one is put there for the
       length of the render and taken away again -- which is why the scale on
       the status line, the readout, and where the mouse points are the same
       whether the last frame was coarse or not. */
    if (a->curve) curve_measure(a, 0, NULL);

    /* THE RULE, because getting it wrong has cost five bugs.
     *
     * For the length of this render, a->img is the coarse image and a->view
     * is the coarse view, and they agree.  The moment the render returns,
     * a->view is the *fine* one again and a->img is still coarse -- and they
     * stay that way until the next full frame.
     *
     * So anything reading both has to know which it means:
     *
     *   inside gty_app_render      both, and they match.  Every overlay --
     *                             the outline, the marks, the grid, the
     *                             contours, the region, the profile -- is
     *                             called from in there for this reason.
     *   the readout               the *view*.  It answers for the view the
     *                             user is told about, and the next full
     *                             frame is the one that will be on screen.
     *   :w and --render           the *view*, and it must resize the image
     *                             to match before rendering: a whole view
     *                             rendered into a half-size image is half
     *                             the ground at full magnification, not a
     *                             smaller picture of the same ground.
     *   the swipe line            both, separately.  The renderer splits the
     *                             image; the readout compares against
     *                             probe_sx, which is in view coordinates.
     *
     * What made all five hard to find is that they are invisible whenever
     * the machine is fast enough, and certain under the address sanitizer,
     * which softens every frame by being slow.  If something here looks
     * right and fails once a week, run the suite with -Asan first. */
    gty_image_resize(&a->img, rw, rh);
    fine = a->view;
    if (coarse) gty_view_resample(&a->view, rw, rh);
    a->frame_coarse = coarse;
    gty_app_render(a);
    a->frame_coarse = 0;
    a->view = fine;
    t_render = gty_time_ns();

    gty_buf_clear(&a->out);
    gty_term_home(&a->out);
    if (a->panel) {
        /* The image is not drawn at all while the panel is up, so whatever
           the backend left on screen has to go first. */
        a->gfx->clear(a->gfx, &a->out);
        draw_help(a, &a->out);
    } else {
        a->gfx->draw(a->gfx, &a->out, a->img.rgb, a->img.w, a->img.h);
    }
    /* The manual writes its own last line -- how far through it you are, and
       how to leave.  The dataset's status line would overwrite exactly that,
       which is how the first version of this shipped a help screen that
       stopped mid-sentence with no sign there was more.
     *
       Two things do get that row while the manual is up, because both are
       useless anywhere else: the command being typed, since : no longer
       closes the manual, and a message a command left behind.  A refusal the
       reader cannot see is worse than a footer they cannot see -- typing
       :cmap nosuch and getting silence reads as the command line being
       broken. */
    if (gty_status_wanted(a->panel, a->cmd_mode, a->status[0] != 0))
        draw_status(a, &a->out);

    /* Measured before the flush empties it. */
    a->frame_bytes = a->out.len;
    t_encode = gty_time_ns();
    gty_term_flush(&a->out);

    t1 = gty_time_ns();
    a->frame_render_ms = (double)(t_render - t0) / 1e6;
    a->frame_encode_ms = (double)(t_encode - t_render) / 1e6;
    a->frame_write_ms  = (double)(t1 - t_encode) / 1e6;
    a->frame_ms = (double)(t1 - t0) / 1e6;

    /* Only a full frame sets the benchmark the decision is made from. */
    if (coarse) {
        a->coarse_frame = 1;
    } else {
        a->fine_ms = a->frame_ms;
        a->coarse_frame = 0;
    }
    a->want_fine = 0;
    a->last_frame_ns = t1;
    a->frame_hist[a->frame_n % (int)(sizeof a->frame_hist /
                                     sizeof a->frame_hist[0])] = a->frame_ms;
    a->frame_n++;

    /* Only the outliers.  Logging every frame would make the log useless and
       the logging itself measurable; a frame over two frame times is the one
       worth explaining, and it says what it was drawing at the time.
     *
       GEOTTY_FRAME_LOG_MS moves that line, and 0 puts every frame in the
       log.  Wanted the first time a frame got faster: the frames worth
       studying were then the quick ones, and they were precisely the ones
       the threshold was hiding.  A diagnostic that shows only what is slow
       cannot be used to find out whether something got fast. */
    if (a->frame_ms > frame_log_ms())
        gty_log("frame: %.1f ms (render %.1f, encode %.1f, write %.1f of "
               "%.0f KB), %dx%d, scale %.3f, level %d, %d tiles pending",
               a->frame_ms, a->frame_render_ms, a->frame_encode_ms,
               a->frame_write_ms, (double)a->frame_bytes / 1024.0,
               a->img.w, a->img.h, a->view.scale,
               gty_view_level(&a->view, a->raster->nlevels), a->pending);
    blink_hide(a, from, &held);
}

/* Draws the current view into the framebuffer and emits nothing.
 *
 * The frame on screen and the frame written to a file are the same picture,
 * and this is the one place that decides what it looks like -- which is how
 * an exported PNG stays a copy of what the user was looking at, swipe and
 * scales included, rather than a second implementation of it. */
/* The current dataset minus the next one, into a->dbuf.
 *
 * Both are resampled through the same view -- translated into each file's own
 * pixels on the way -- so a pixel of the result is one place on the ground in
 * both surveys, whatever grids they were flown on.  Where either side has no
 * value the difference has none: a difference against nothing is not zero. */
static void render_diff(gty_app *a)
{
    size_t n = (size_t)a->img.w * a->img.h;
    size_t i;
    gty_view va = a->view, vb = a->view;
    const gty_dataset *B = &a->ds[swipe_other(a)];

    ensure_channels(a, n);

    relink(&vb, a->raster, B->raster);
    /* Side A is the live dataset, read straight from the app rather than out
       of its slot: the slot's color fields are deliberately stale while the
       difference borrows the colormap, and save_dataset here would overwrite
       the very state that turning the difference off restores. */
    /* Zeroed once and accumulated into by both sides: a pixel is covered if
       *either* survey reaches it.  Where one does and the other does not
       there is no difference to show, but there is something there -- that
       is nodata, not empty space. */
    memset(a->dcov, 0, n);
    gty_render_values(a->dbuf, a->dcov, a->img.w, a->img.h,
                     a->cache, a->raster, &va);
    gty_render_values(a->dtmp, a->dcov, a->img.w, a->img.h,
                     B->cache, B->raster, &vb);

    for (i = 0; i < n; i++) a->dbuf[i] -= a->dtmp[i];
}

/* The first three datasets as one picture, into the framebuffer.
 *
 * The channels are the first three in the order they were opened, which is
 * the order they were named on the command line -- `geotty k.gty th.gty u.gty`.
 * Nothing here guesses which file is which mineral: a program that decided
 * potassium from a filename would be right most of the time and silently
 * wrong the rest, and the status line says which file is which color so the
 * assignment is visible rather than assumed.
 *
 * Each channel is resampled through its own copy of the view, translated
 * into that file's own pixels on the way, so one framebuffer pixel is one
 * place on the ground in all three -- the surveys need not share a grid. */
static void render_ternary(gty_app *a, const gty_render_opts *base)
{
    size_t n = (size_t)a->img.w * a->img.h;
    gty_ternary_channel ch[3];
    float *buf[3];
    int    c;

    ensure_channels(a, n);
    buf[0] = a->dbuf; buf[1] = a->dtmp; buf[2] = a->tbuf;

    /* The live working set belongs to whichever dataset is current, so it is
       written back before the slots are read: without this, stretching a
       channel with `a` changed the readout and not the picture. */
    save_dataset(a);

    for (c = 0; c < 3; c++) {
        const gty_dataset *d = &a->ds[c];
        gty_view v = a->view;

        relink(&v, a->raster, d->raster);
        gty_render_values(buf[c], NULL, a->img.w, a->img.h,
                         d->cache, d->raster, &v);
        ch[c].v = buf[c];
        ch[c].vmin = d->vmin;
        ch[c].vmax = d->vmax;
    }
    {
        gty_render_opts o = *base;

        o.primaries = a->ternary == GTY_COMPOSE_RGB;
        gty_render_ternary(&a->img, ch, &o);
    }
}

/* Every shown dataset, bottom to top, each through its own colors, each
 * contributing only where it has a reading.  ternary's per-channel walk,
 * generalized: the same view relinked into each file's own pixels, so one
 * framebuffer pixel is one place on the ground in every layer.
 *
 * Transparency is the NaN discipline doing a second job: outside a layer,
 * nodata within it, and tiles still loading are all NaN from
 * gty_render_values, and a pixel this layer has nothing to say about is
 * left saying whatever the layers below said.  Nodata-as-transparent is a
 * choice, and the right one here -- overlapping surveys are stacked to see
 * data wherever any of them has some, and an opaque hole in the top survey
 * would punch out exactly the readings the stack exists to show.
 *
 * One value buffer, reused per layer, so the cost is one resample and one
 * color pass per shown layer and no memory that scales with the count. */
static void render_stack(gty_app *a, const gty_render_opts *base)
{
    size_t n = (size_t)a->img.w * a->img.h, k;
    int    i;

    ensure_channels(a, n);
    save_dataset(a);

    for (k = 0; k < n; k++) {
        a->img.rgb[k * 3 + 0] = base->bg[0];
        a->img.rgb[k * 3 + 1] = base->bg[1];
        a->img.rgb[k * 3 + 2] = base->bg[2];
        a->img.have[k] = 0;
    }

    for (i = 0; i < a->nds; i++) {
        const gty_dataset *d = &a->ds[i];
        gty_view v = a->view;

        if (!d->shown) continue;
        relink(&v, a->raster, d->raster);

        if (gty_raster_vector(d->raster)) {
            gty_render_opts o = *base;

            o.cmap = d->cmap;
            o.vmin = d->vmin;
            o.vmax = d->vmax;
            o.invert = d->invert;
            o.tf = d->dist == GTY_DIST_LINEAR ? NULL : d->tf;
            gty_render_vector(&a->img, d->raster, &v, &o, 0, a->img.w - 1);
            continue;
        }

        memset(a->dcov, 0, n);
        gty_render_values(a->dbuf, a->dcov, a->img.w, a->img.h,
                         d->cache, d->raster, &v);
        {
            double span = d->vmax - d->vmin;
            double norm = span != 0.0 ? (GTY_CMAP_SIZE - 1) / span : 0.0;
            const uint8_t *tf = d->dist == GTY_DIST_LINEAR ? NULL : d->tf;

            for (k = 0; k < n; k++) {
                float val = a->dbuf[k];

                if (!(val == val)) continue;         /* nothing to say here */
                gty_render_color(a->img.rgb + k * 3, d->cmap, (double)val,
                                 d->vmin, norm, d->invert, tf);
                a->img.have[k] = 1;
            }
        }
    }
}

/* The light this frame is lit by: the user's bearing and altitude, and the
   ground geometry worked out from the raster and the view.  The geometry is
   in hillshade.c, with the units reasoning beside it, because it is the same
   question for anything that shades a raster and it wanted a test of its
   own. */
static void shade_light(const gty_app *a, gty_light *L, char *unit, int unitsz)
{
    L->azimuth = a->shade_az;
    L->altitude = a->shade_alt;
    L->z = 1.0;
    gty_hillshade_geometry(L, &a->raster->gt, a->raster->crs, &a->view,
                          gty_view_level(&a->view, a->raster->nlevels),
                          unit, unitsz);
}

/* Where the samples are in the frame that has just been drawn.  The same
   call render_core makes for the same image and view, so the shade is
   differenced across exactly the blocks the colors were painted in. */
static void shade_lattice(const gty_app *a, gty_lattice *lat)
{
    gty_render_pixel_origin(&a->view,
                           gty_view_level(&a->view, a->raster->nlevels),
                           a->img.w, a->img.h,
                           &lat->ox, &lat->oy, &lat->step_x, &lat->step_y);
}

/* Whether the shading is actually drawn.  A swipe and a ternary image
   compose their pixels out of two and three datasets and there is no single
   surface to light, so both leave the shading off -- and nothing may claim
   otherwise. */
int shade_applies(const gty_app *a)
{
    if (!a->shade) return 0;
    if (a->ternary && a->nds > 2) return 0;
    if (a->swipe && a->nds > 1) return 0;
    if (a->stack && a->nds > 1) return 0;
    return 1;
}

/* What the status line says the shading is doing.  Here because shade_light
   is what knows, and because the exaggeration in use is a number the program
   chose and therefore a number it has to show. */
static void shade_text(const gty_app *a, char *out, int outsz)
{
    gty_light L;
    char     unit[96];

    if (!shade_applies(a)) { out[0] = 0; return; }
    shade_light(a, &L, unit, sizeof unit);
    /* "z auto" until a frame has measured one, rather than the zero the field
       still holds: a session that has been asked for shading and has not
       drawn yet -- --print status with no --render -- would otherwise report
       an exaggeration of nothing as though that were the answer. */
    if (!(a->shade_z_used > 0.0))
        snprintf(out, (size_t)outsz, "shade %.0f/%.0f z auto",
                 a->shade_az, a->shade_alt);
    else
        snprintf(out, (size_t)outsz, "shade %.0f/%.0f z%.3g%s %s",
                 a->shade_az, a->shade_alt, a->shade_z_used,
                 a->shade_z > 0.0 ? "" : "*", unit);
}

/* Lights the frame that has just been drawn, from the values it was drawn
 * from.
 *
 * **What the gradient is computed on.**  The framebuffer, not the file.  At
 * the scale the viewer is drawing, one framebuffer pixel is about one sample
 * of the pyramid level it chose, so a difference across the framebuffer is a
 * difference between neighboring samples of the data that is actually on
 * screen.  Shading level 0 instead would be shading data the screen cannot
 * show: at 1:256 the relief of individual samples is far below a pixel, and
 * drawing it would be aliasing noise into a landscape.  The consequence is
 * worth stating plainly, and the manual states it -- zoomed out, the shading
 * is the relief of the averaged surface, so the slopes are gentler than the
 * ground's.  It also means the shading sharpens with the picture as finer
 * tiles land, for free.
 *
 * The picture is composed first and shaded second, so every pixel that is not
 * a value -- outside the raster, nodata, still loading -- keeps the color it
 * was given.  A hole in the data is not a plain and must not be lit as one;
 * the shade for those pixels is NaN and neither pass touches them. */
static void apply_shade(gty_app *a, const float *vals)
{
    size_t     n = (size_t)a->img.w * a->img.h;
    gty_light   L;
    gty_lattice lat;
    char       unit[96];
    int        level;

    if (n < 1) return;
    ensure_shade(a, n);
    shade_light(a, &L, unit, sizeof unit);
    shade_lattice(a, &lat);
    level = gty_view_level(&a->view, a->raster->nlevels);

    if (a->shade_z > 0.0) {
        L.z = a->shade_z;
        a->shade_z_used = L.z;
    } else {
        /* Chosen from the data, and kept until the zoom crosses into another
           pyramid level.  Recomputing every frame would make the relief
           breathe as the view panned, which is a picture changing while the
           data does not; never recomputing would flatten it to nothing on the
           way out, because a coarser surface really is gentler. */
        if (!(a->shade_z_used > 0.0) || a->shade_z_level != level) {
            a->shade_z_used = gty_hillshade_auto_z(vals, a->img.w, a->img.h,
                                                  &lat, &L, 90.0);
            a->shade_z_level = level;
        }
        L.z = a->shade_z_used;
    }

    gty_hillshade_buffer(a->shbuf, vals, a->img.w, a->img.h, &lat, &L);
    if (a->shade == GTY_SHADE_GRAY) gty_hillshade_gray(&a->img, a->shbuf);
    else                           gty_hillshade_blend(&a->img, a->shbuf);
}

void gty_app_render(gty_app *a)
{
    gty_render_opts o;
    int have_values = 0;

    if (a->curve && !a->frame_coarse) curve_measure(a, 0, NULL);
    render_opts(a, &o);
    if (a->ternary && a->nds > 2) {
        render_ternary(a, &o);
        /* No contours: three channels at once is three surfaces, and a
           contour of one of them drawn over a picture of all three would be
           a line nobody could attribute.  The grid is geometry and applies
           to any picture at all. */
        if (a->border) gty_render_outline(&a->img, EDGE_RGB);
        draw_marks(a, NULL);
        draw_overlays(a, &o);
        draw_curve(a, &o);
        draw_region(a);
        gty_render_prefetch(a->cache, a->raster, &a->view);
        a->pending = pending_all(a);
        return;
    }
    if (a->stack && a->nds > 1) {
        render_stack(a, &o);
        /* The outline marks where data of any layer stops; the histogram,
           the profile, the color bar and the readout all answer for the
           active layer, which is what the status line names.  Contours are
           passed nothing: n layers are n surfaces, ternary's rule again. */
        if (a->border) gty_render_outline(&a->img, EDGE_RGB);
        draw_marks(a, NULL);
        draw_overlays(a, &o);
        draw_histogram(a);
        draw_region(a);
        draw_curve(a, &o);
        draw_profile(a);
        gty_render_prefetch(a->cache, a->raster, &a->view);
        a->pending = pending_all(a);
        return;
    }
    if (a->diff && a->nds > 1) {
        render_diff(a);
        gty_render_from_values(&a->img, a->dbuf, a->dcov, &o);
        /* The difference is already a value per framebuffer pixel, so
           shading it costs nothing beyond the light itself. */
        if (shade_applies(a)) apply_shade(a, a->dbuf);
        if (a->border) gty_render_outline(&a->img, EDGE_RGB);
        draw_marks(a, a->dbuf);
        draw_overlays(a, &o);
        draw_histogram(a);
        draw_region(a);
        draw_curve(a, &o);
        draw_profile(a);
        gty_render_prefetch(a->cache, a->raster, &a->view);
        a->pending = pending_all(a);
        return;
    }
    if (a->swipe && a->nds > 1) {
        int split = swipe_column(a, a->img.w);
        int y;

        save_dataset(a);
        render_band(a, &a->ds[a->cur], 0, split, &o);
        render_band(a, &a->ds[swipe_other(a)], split, a->img.w - split, &o);
        /* A line, so the join is a comparison rather than a coincidence.
         *
         * Two tones, the same way a grid line and a selection are drawn:
         * whichever the ground hides, the other still draws a line in the
         * same place.  One near-white column was invisible against the light
         * end of a colormap, which is the worst place to lose it -- the line
         * is what says where one dataset stops and the other starts, and
         * without it a swipe reads as one picture with a seam in the data. */
        for (y = 0; y < a->img.h; y++) {
            uint8_t *p = a->img.rgb + ((size_t)y * a->img.w + split) * 3;

            p[0] = 235; p[1] = 235; p[2] = 238;
            if (split + 1 < a->img.w) {
                p[3] = 0; p[4] = 0; p[5] = 0;
            }
        }
        /* Two datasets side by side are two surfaces, as ternary is three.
           The grid still applies; contours would need saying which side
           they belong to, and there is nowhere to say it. */
    } else {
        gty_render(&a->img, a->cache, a->raster, &a->view, &o);
        /* Points and lines over the background gty_render just laid down -- a
           vector dataset's read_tile answers NaN everywhere, so that
           background is the whole of what it produced.  Drawn here rather
           than instead of it because the outline, the marks, the grid and the
           region all read a->img afterward, and none of them has to know
           which kind of dataset this is. */
        if (gty_raster_vector(a->raster))
            gty_render_vector(&a->img, a->raster, &a->view, &o,
                             0, a->img.w - 1);
        /* One resampling pass, however many things want the values.  The
           hillshade wanted them first and paid for the buffer; contours are
           the second customer and would otherwise walk the same tiles a
           second time for the same numbers. */
        if (shade_applies(a) || a->contour) {
            /* A second walk over the same tiles rather than one walk writing
               both.  The tile lookups are memoized across it, so what it
               costs is the resampling arithmetic and a pass over memory --
               measured, and inside the frame budget -- where the alternative
               was a third copy of the innermost loop in the program. */
            ensure_shade(a, (size_t)a->img.w * a->img.h);
            gty_render_values(a->vbuf, NULL, a->img.w, a->img.h, a->cache,
                             a->raster, &a->view);
            if (shade_applies(a)) apply_shade(a, a->vbuf);
            have_values = 1;
        }
    }
    /* Not around points and lines.
     *
     * The outline says where the survey stops, and for a raster that is one
     * line round the data and its holes.  A vector dataset has no inside:
     * every reading is its own edge, so the outline is drawn round every
     * flight line and says nothing.  Photographed on a forty-line survey --
     * each colored line came out doubled in white, half the ink saying
     * where the line was and the other half saying it again.
     *
     * The switch is left alone rather than turned off, so `:border?` still
     * answers for the setting the user chose and a raster opened in the
     * same buffer still gets its line. */
    if (a->border && !gty_raster_vector(a->raster))
        gty_render_outline(&a->img, EDGE_RGB);
    draw_marks(a, have_values ? a->vbuf : NULL);
    draw_overlays(a, &o);
    draw_histogram(a);
    draw_region(a);
    draw_curve(a, &o);
    draw_profile(a);
    gty_render_prefetch(a->cache, a->raster, &a->view);
    a->pending = pending_all(a);
    /* And what the selection measures, from the tiles this frame just used.
       See region_measure in app/internal.h for what it was measuring
       before. */
    if (GTY_SELECTING(a)) region_measure(a);
}

/* --------------------------------------------------------------- export */

int gty_app_write_png(gty_app *a, const char *path, char *err, int errsz)
{
    gty_buf   png;
    gty_file *f;
    int      ok;

    if (!path || !*path) {
        snprintf(err, (size_t)errsz, "no file named");
        return -1;
    }
    if (a->img.w <= 0 || a->img.h <= 0) {
        /* True on a terminal only before the first frame, and always without
           one -- which is where somebody meets it: :write from --cmd, in a
           script, with no framebuffer to write.  The option that does work
           headlessly is named rather than left to be found. */
        snprintf(err, (size_t)errsz,
                 "nothing has been drawn yet -- with no terminal, "
                 "--render FILE.png --size WxH is what writes a picture");
        return -1;
    }

    /* Rendered again rather than reusing the last frame, and drained first:
       what is on screen may still be sharpening, and a file keeps whatever it
       was given for ever.
     *
       Drained and rendered until nothing is outstanding, rather than once.
       A drain waits for the reads already asked for; the render that follows
       then asks for the ones it turns out to need, and those were waited for
       by nobody.  So the file kept whichever of them happened to arrive in
       time, and two identical command lines wrote different pictures --
       119636 bytes and 119681, run back to back.  On screen that is correct
       behavior and the next frame fixes it; a file has no next frame.
     *
       It settles in two passes in every case measured, and the bound is
       there so that a dataset which cannot satisfy a view -- an unreadable
       tile, retried for ever -- writes a worse picture rather than hanging a
       script.  --workers 0 reads on this thread and was always reproducible,
       which is what identified this. */
    {
        uint8_t *prev;
        size_t   n;
        int      spin;

        /* At the view's size, whatever the last frame left the image at.
         *
           draw_frame softens a moving view by rendering into a half-size
           image and putting the fine view straight back, so between that
           frame and the next, img is half and view is whole.  Rendering a
           whole view into a half-size image does not make a smaller picture
           of the same ground: the renderer centers on the image's own
           dimensions and steps at the view's scale, so it draws half the
           ground at full magnification.  Panning and then writing before the
           view settled gave a file half the expected size and a crop of what
           was asked for -- and a file has no next frame to put it right,
           which is the same reason the drain and the second render below are
           here. */
        gty_image_resize(&a->img, a->view.w, a->view.h);
        if (a->curve) curve_measure(a, 1, NULL);
        drain_all(a);
        gty_app_render(a);

        /* Until two renders running agree, rather than until nothing is
           outstanding.  "Nothing outstanding" was tried first and did not
           work: when a tile has not arrived the renderer draws the coarser
           one it already has rather than a hole, so a frame can be complete,
           report nothing pending, and still be built partly out of
           substitutes.  The count cannot see that and the pixels can. */
        n = (size_t)a->img.w * (size_t)a->img.h * 3;
        prev = malloc(n);
        a->render_unsettled = 0;
        if (prev) {
            for (spin = 0; spin < 8; spin++) {
                memcpy(prev, a->img.rgb, n);
                drain_all(a);
                gty_app_render(a);
                if (memcmp(prev, a->img.rgb, n) == 0) break;
            }
            /* Ran out of tries.  Two renders never agreed, which means the
               cache cannot hold what this view needs at once: each tile
               drawn evicts one still wanted.  Measured -- a 1024x1024 raster
               of 32x32 tiles through a one-megabyte cache never settles, and
               the same raster through sixty-four megabytes settles at once
               and is identical every run. */
            if (spin >= 8) {
                a->render_unsettled = 1;
                gty_log("render: still changing after %d passes -- the cache "
                       "cannot hold this view", spin);
            }
            free(prev);
        }
    }

    memset(&png, 0, sizeof png);
    gty_png_encode_compressed(&png, a->img.rgb, a->img.w, a->img.h);

    f = gty_file_create(path);
    if (!f) {
        /* With the reason, the way opening one has said it for a long time.
           "cannot write X" on its own leaves the reader to guess between a
           directory that is not there, a permission, a name Windows will not
           take, and -- from a WSL shell, where this program runs perfectly
           well -- a path from the wrong side of the boundary. */
        char why[200];

        gty_file_why(path, why, (int)sizeof why);
        snprintf(err, (size_t)errsz, "cannot write %s: %s", path, why);
        gty_buf_free(&png);
        return -1;
    }
    ok = gty_file_pwrite(f, png.data, png.len, 0);
    gty_file_close(f);
    gty_buf_free(&png);
    if (ok != 0) {
        /* The file was created and the bytes would not go into it, which is
           a different story: a full disk, a disconnected share, a quota. */
        char why[200];

        gty_file_why(path, why, (int)sizeof why);
        snprintf(err, (size_t)errsz, "wrote nothing to %s: %s", path, why);
        return -1;
    }
    return 0;
}
