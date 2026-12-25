/* session.c -- a session written as the commands that rebuild it.
 *
 * The file :w produces is not a format.  It is a list of : commands, one a
 * line, behind a magic comment -- the same vocabulary a person types, run
 * through the same dispatcher when the file is opened.  That is the whole
 * design: there is nothing to parse that the program cannot already parse,
 * nothing to document that the manual does not already document, and a
 * session file can be read, edited, or written from scratch by anybody who
 * has read :h commands.
 *
 * It records where the data is and how it is arranged -- paths, view,
 * colors, overlays, marks -- and none of the data itself.  A viewer never
 * writes spatial data; a session file is a picture of a session, like the
 * PNG and the log, and AGENTS.md's list of what may be written names it.
 *
 * The serializer is also the change detector.  :q refuses while the text
 * this would write differs from the text last written or loaded, so "have
 * I lost anything" and "what would :w keep" are one question with one
 * answer: what the file does not carry, quitting does not guard.  That is
 * why transient state -- the selection, the probe, the terminal's own
 * settings -- is deliberately absent on both sides of the bargain.
 *
 * Two things reload measured rather than byte-exact, and the topic says so:
 * an equal-area spread is re-measured from the first frame drawn, and a
 * view or mark lands within rounding of the affine transforms it traveled
 * through -- under a pixel, which the readout cannot tell apart. */
#include "app/app.h"
#include "app/help.h"
#include "app/internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "data/vector.h"
#include "geo/geo.h"
#include "terminal/term.h"
#include "util/log.h"
#include "platform/platform.h"
#include "util/util.h"

/* The first line of every session file, and how one is told from a raster:
   by what is inside it, like everything else this opens. */
static const char MAGIC[] = "# geotty session";

/* Three bytes an editor may put in front of the first line.
 *
 * A session is text, and the manual says so twice -- "every line of it is
 * a command from this manual", "read, edited, or written from scratch by
 * hand".  Take that up in an editor that saves UTF-8 with a mark, which
 * Notepad does and Windows PowerShell's Set-Content does, and the file
 * comes back beginning ef bb bf.  Without this the magic no longer matches
 * at offset zero, the file stops being a session, and the refusal is "not
 * a raster this program reads" -- a long way from "your editor added a
 * byte-order mark".  The same three bytes are dropped in xyz.c for the
 * same reason: what a table saved from Excel begins with. */
static size_t bom(const void *bytes, size_t n)
{
    const unsigned char *b = bytes;

    return (n >= 3 && b[0] == 0xef && b[1] == 0xbb && b[2] == 0xbf) ? 3 : 0;
}

int gty_session_looks_like(const void *bytes, size_t n)
{
    size_t k = bom(bytes, n);

    return n - k >= sizeof MAGIC - 1 &&
           memcmp((const char *)bytes + k, MAGIC, sizeof MAGIC - 1) == 0;
}

/* The command words for the enums.  Spelled here rather than shared with
   the dispatcher because they are vocabulary, not implementation -- they
   can no more change than :cmap can -- and the round-trip test holds them:
   a word the dispatcher would not accept fails the replay. */
static const char *const KIND_WORD[] = { "generic", "radiometric",
                                         "magnetic", "gravity" };

static void emit_view(gty_buf *out, const gty_app *a, double cx, double cy,
                      double scale)
{
    double wx, wy;

    gty_gt_apply(&a->raster->gt, cx, cy, &wx, &wy);
    gty_buf_printf(out, "zoom %.17g\n", scale);
    gty_buf_printf(out, "goto %.17g %.17g\n", wx, wy);
}

/* Where the view is, written as its intent where there is one.
 *
   A fitted view is written as `fit` rather than as its number: the number
   is samples per screen pixel, which depends on the window and the
   terminal's cell -- so a session written at fit and reloaded in a
   different window landed at the old window's scale instead of simply
   fitting the new one.  `fit` refits wherever it lands, which is what "I
   was looking at the whole survey" means everywhere.  A view that is
   fit-scaled but panned off center cannot happen (panning at fit is
   clamped to nothing), but the center is checked anyway: if it ever can,
   the exact form below still reloads it. */
static void emit_where(gty_buf *out, const gty_app *a)
{
    if (gty_view_is_fit_scale(&a->view, a->raster->width, a->raster->height) &&
        a->view.cx == a->raster->width * 0.5 &&
        a->view.cy == a->raster->height * 0.5)
        gty_buf_printf(out, "fit\n");
    else
        emit_view(out, a, a->view.cx, a->view.cy, a->view.scale);
}

void gty_session_text(gty_app *a, gty_buf *out)
{
    int i, c;

    /* The live working set is newer than the current dataset's slot until
       something syncs them; serializing the slots without this would write
       the state as of the last time anything else happened to. */
    save_dataset(a);

    gty_buf_printf(out, "%s\n", MAGIC);
    gty_buf_printf(out, "# every line is a :command; geotty FILE replays them\n");

    for (i = 0; i < a->nds; i++)
        gty_buf_printf(out, "open %s\n", a->ds[i].raster->path);

    for (i = 0; i < a->nds; i++) {
        const gty_dataset *d = &a->ds[i];

        if (a->nds > 1) gty_buf_printf(out, "ds %d\n", i + 1);
        if (d->kind != GTY_KIND_GENERIC)
            gty_buf_printf(out, "syntax %s\n", KIND_WORD[d->kind]);
        if (d->raster->band > 0)
            gty_buf_printf(out, "band %d\n", d->raster->band + 1);
        /* Before the view, because it changes what a view coordinate means:
           :swapxy re-derives the raster's width, height and geotransform from
           the transposed extent, so a center written for the swapped survey
           has to be replayed against the swapped survey.  Written at all
           because it is the one thing here that is not in the file -- the
           file cannot say which column is which, which is the whole reason
           the command exists, so a session that left it out would bring the
           survey back on its side. */
        if (gty_raster_vector(d->raster) &&
            gty_raster_vector(d->raster)->swapped)
            gty_buf_printf(out, "swapxy\n");
        gty_buf_printf(out, "cmap %s\n", d->cmap->name);
        if (d->invert) gty_buf_printf(out, "invert on\n");
        /* Log belongs here and equal-area does not; the reason is at the
           bottom of this function, where equal-area is written instead.
           gty_render_tf_log is a function of the decade count alone, with
           no range and no data in it, so it round-trips wherever it is
           written. */
        if (d->dist == GTY_DIST_LOG)   gty_buf_printf(out, "spread log\n");
        /* `:auto LO HI` remembers its percentiles on purpose -- somebody
           who wants 0 and 100 once usually wants them again -- and a
           reload used to hand back 2 and 98.  Before the range and not
           after: auto recomputes vmin and vmax as a side effect, and
           the range line below overrides them, so the picture is
           unchanged to the last bit and only the two numbers survive.
           Replaying it costs nothing -- auto measures what is visible,
           not what is in the file -- and the message it leaves behind
           is cleared with the rest once the options have run. */
        if (d->clip_lo != 2.0 || d->clip_hi != 98.0)
            gty_buf_printf(out, "auto %.17g %.17g\n",
                          d->clip_lo, d->clip_hi);
        gty_buf_printf(out, "range %.17g %.17g\n", d->vmin, d->vmax);
        if (d->readout_latlon) gty_buf_printf(out, "crs latlon\n");
        if (!d->shown) gty_buf_printf(out, "layers hide\n");
    }
    if (a->nds > 1) gty_buf_printf(out, "ds %d\n", a->cur + 1);

    /* At most one of these is on; each clears the others.  The difference
       borrows its colormap and symmetric range, so the range written after
       it is the live borrowed one, which is what the screen showed.  The
       draw order needs no line of its own: the open lines are the ds[]
       order, which is the stack. */
    if (a->stack)      gty_buf_printf(out, "layers on\n");
    else if (a->ternary)
        gty_buf_printf(out, a->ternary == GTY_COMPOSE_RGB ? "rgb on\n"
                                                        : "ternary on\n");
    else if (a->diff) {
        gty_buf_printf(out, "diff on\n");
        gty_buf_printf(out, "range %.17g %.17g\n", a->vmin, a->vmax);
    } else if (a->swipe)
        gty_buf_printf(out, "swipe %.17g\n", a->swipe_at);
    else if (a->blink)
        gty_buf_printf(out, "blink %.17g\n", a->blink / 1000.0);

    /* A setting somebody chose outlives the overlay being turned off.
     *
       `grid off` and `contour off` keep their spacing -- ask `:grid` after
       one and it still says "every 5000" -- so a session written with the
       overlay off used to lose the number, and the next `:grid` in the
       reloaded session came back at the default instead.  The picture is
       identical either way, which is exactly why it went unnoticed.
       Written as the two commands that rebuild the state, because that is
       what every other line of this file is.

       The frame is not in this: `:frame off` is gty_frame_none, which
       memsets the struct, so there is no setting left to carry. */
    if (a->contour || a->contour_interval > 0.0 ||
        a->contour_base != 0.0 || a->contour_index > 1) {
        if (a->contour_interval > 0.0)
            gty_buf_printf(out, "contour %.17g\n", a->contour_interval);
        else if (a->contour)
            gty_buf_printf(out, "contour on\n");
        if (a->contour_base != 0.0)
            gty_buf_printf(out, "contour base %.17g\n", a->contour_base);
        if (a->contour_index > 1)
            gty_buf_printf(out, "contour index %d\n", a->contour_index);
        if (!a->contour) gty_buf_printf(out, "contour off\n");
    }
    if (a->grid || a->grid_dx > 0.0 || a->grid_ox != 0.0 ||
        a->grid_oy != 0.0 || !a->grid_label) {
        if (a->grid_dx > 0.0 && a->grid_dy > 0.0)
            gty_buf_printf(out, "grid spacing %.17g %.17g\n",
                          a->grid_dx, a->grid_dy);
        else if (a->grid_dx > 0.0)
            gty_buf_printf(out, "grid %.17g\n", a->grid_dx);
        else if (a->grid)
            gty_buf_printf(out, "grid on\n");
        if (a->grid_ox != 0.0 || a->grid_oy != 0.0)
            gty_buf_printf(out, "grid origin %.17g %.17g\n",
                          a->grid_ox, a->grid_oy);
        /* Spelled out.  This line used to be the bare `grid labels`,
           which turned them off only because the command flipped --
           so the file said one thing and meant its opposite, in a
           format the manual invites people to edit by hand. */
        if (!a->grid_label)
            gty_buf_printf(out, "grid labels off\n");
        if (!a->grid) gty_buf_printf(out, "grid off\n");
    }
    if (a->frame.on) {
        gty_buf_printf(out, "frame origin %.17g %.17g\n",
                      a->frame.x0, a->frame.y0);
        if (a->frame.rot != 0.0)
            gty_buf_printf(out, "frame rot %.17g\n", a->frame.rot);
    }
    if (a->shade) {
        gty_buf_printf(out, "hillshade %s\n",
                      a->shade == GTY_SHADE_GRAY ? "gray" : "on");
        gty_buf_printf(out, "hillshade az %.17g\n", a->shade_az);
        gty_buf_printf(out, "hillshade alt %.17g\n", a->shade_alt);
        if (a->shade_z > 0.0)
            gty_buf_printf(out, "hillshade z %.17g\n", a->shade_z);
    }
    if (!a->colorbar) gty_buf_printf(out, "bar off\n");
    if (!a->border)   gty_buf_printf(out, "border off\n");
    if (a->hist)      gty_buf_printf(out, "hist on\n");
    if (a->curve)     gty_buf_printf(out, "curve on\n");
    if (a->wiggle > 0.0) gty_buf_printf(out, "wiggle %.17g\n", a->wiggle);

    /* A mark is a place and a zoom, and :mark takes neither -- it takes
       "here".  So each mark is rebuilt by going there: zoom, goto, mark,
       through the current dataset's own transform both ways, which is what
       makes the raster coordinates round-trip whatever file they were set
       over.  The '' jump-back mark is navigation residue and stays out. */
    for (c = 33; c < 127 && c < GTY_NMARKS; c++) {
        const gty_mark *m = &a->marks[c];

        if (!m->set || c == '\'') continue;
        emit_view(out, a, m->cx, m->cy, m->scale);
        gty_buf_printf(out, "mark %c\n", c);
    }

    /* How it is being drawn, where the user said so.
     *
     * These were left out on the grounds that they belong to the terminal
     * rather than to the arrangement, and for the automatic choices that
     * is right: a session written under WezTerm, where iterm is chosen by
     * measurement, would force iterm on Windows Terminal, where it draws
     * nothing at all.  Reopening on the same terminal re-derives the same
     * answer, so nothing is lost by leaving a measurement out.
     *
     * A setting the user typed is different.  :gfx sextant is a decision
     * -- often taken because the automatic answer looked wrong -- and
     * losing it on reload means making it again every morning.  So what
     * was chosen is written and what was detected is detected again,
     * which is the same picture on the same terminal and an honest
     * request on any other.  A backend that cannot draw where the session
     * lands still says so, the way :gfx always has.
     *
     * :log likewise: it names a file this program is allowed to write,
     * and a session that turns diagnostics back on is a session that was
     * being debugged. */
    if (a->gfx_explicit && a->gfx && a->gfx->name)
        gty_buf_printf(out, "gfx %s\n", a->gfx->name);
    if (a->cfg_cell_w > 0 && a->cfg_cell_h > 0)
        gty_buf_printf(out, "cell %dx%d\n", a->cfg_cell_w, a->cfg_cell_h);
    if (gty_term_colors_forced()) {
        static const char *const DEPTH[] = { "true", "256", "16" };
        int d = gty_term_colors();

        if (d >= 0 && d < 3) gty_buf_printf(out, "colors %s\n", DEPTH[d]);
    }
    if (gty_log_path()) gty_buf_printf(out, "log %s\n", gty_log_path());

    /* Where the readout points, when it was aimed rather than left in the
       middle.  A probe is somebody's question about one sample, and it
       survives the view moving, so it survives the session too. */
    if (a->probe_from_mouse) {
        double col, row;

        gty_view_to_raster(&a->view, a->probe_sx, a->probe_sy, &col, &row);
        gty_buf_printf(out, "probe %.17g %.17g\n", col, row);
    }

    /* The selection, as the two corners that rebuild it.
     *
       This could not be written until :region and :line took coordinates,
       which is exactly what AGENTS.md recorded as the reason: "it cannot be
       as things stand: :region takes no coordinates, so there is no command
       for the file to carry."  Now there is one, so a box drawn round an
       anomaly survives being written and reopened, with its statistics.

       In the file's own units through its own transform, like goto, so the
       line reads the same way as every other position in here. */
    if (a->mode == GTY_MODE_REGION || a->mode == GTY_MODE_LINE) {
        double ax, ay, cx, cy;

        gty_gt_apply(&a->raster->gt, a->anchor_x, a->anchor_y, &ax, &ay);
        gty_gt_apply(&a->raster->gt, a->cur_x, a->cur_y, &cx, &cy);
        gty_buf_printf(out, "%s %.17g %.17g %.17g %.17g\n",
                      a->mode == GTY_MODE_LINE ? "line" : "region",
                      ax, ay, cx, cy);
    }

    emit_where(out, a);

    /* Equal-area last, and after the view, because it is the one setting
       in this file that is measured rather than declared.
     *
       :spread equal builds its table from the values on screen and the
       range in force at the moment it is asked, and then stays -- which
       the display topic states, and which is what keeps the colors still
       while you pan.  Written up with the other per-dataset settings it
       was asked before `auto`, before `range` and before the view, so its
       table came from a range and a place the session was not describing.

       Measured on 22103_mag_a1.gdb band 24, coolwarm, at 4:1 over 440000
       4178000 in a 900x650 render: the picture saved with structure across
       the full ramp reloaded as flat blue, and nothing said so -- :spread
       answered "equal" throughout, because the setting had round-tripped
       and only its table had not.  Reloading is a fixed point now, which
       it was not: the table is rebuilt from the range and the view the
       file names, so a second save agrees with the first.

       An equal-area still waiting for its first frame is written too, as
       the intent it is: without that, a session that loads `spread equal`
       and is quit before a frame is drawn reads as having changed when
       nothing has. */
    {
        int cur = a->cur, moved = 0, j;

        for (j = 0; j < a->nds; j++) {
            if (j == cur || a->ds[j].dist != GTY_DIST_EQUAL) continue;
            gty_buf_printf(out, "ds %d\n", j + 1);
            gty_buf_printf(out, "spread equal\n");
            moved = 1;
        }
        if (moved) {
            /* Back where we were, and the view said again: :ds relinks the
               view through both geotransforms, which is the right thing
               for a place and need not be the same numbers. */
            gty_buf_printf(out, "ds %d\n", cur + 1);
            emit_where(out, a);
        }
        if (a->ds[cur].dist == GTY_DIST_EQUAL || a->equal_pending)
            gty_buf_printf(out, "spread equal\n");
    }
}

/* Where this session says to look, for a replay to compare with. */
static void note_view(gty_app *a)
{
    a->follow.view = a->view;
    a->follow.fit = gty_view_is_fit(&a->view, a->raster->width,
                                   a->raster->height);
}

void gty_session_stamp(gty_app *a)
{
    gty_follow *w = &a->follow;

    w->loaded_size = w->loaded_time = 0;
    if (a->session_path[0])
        gty_file_stamp(a->session_path, &w->loaded_size, &w->loaded_time);
    w->seen_size = w->loaded_size;
    w->seen_time = w->loaded_time;
}

/* Serialize now and remember it as the state :q measures change against.
   Called when a session is written or loaded, and once at startup so that
   an untouched viewer still quits without ceremony. */
void gty_session_baseline(gty_app *a)
{
    note_view(a);
    gty_buf_clear(&a->session_base);
    gty_session_text(a, &a->session_base);
}

int gty_session_dirty(gty_app *a)
{
    gty_buf now;
    int    differ;

    /* No baseline yet: still inside startup, where a --cmd quit must not
       be interrogated about changes that are themselves the setup. */
    if (a->session_base.len == 0) return 0;

    memset(&now, 0, sizeof now);
    gty_session_text(a, &now);
    differ = now.len != a->session_base.len ||
             memcmp(now.data, a->session_base.data, now.len) != 0;
    gty_buf_free(&now);
    return differ;
}

int gty_session_write(gty_app *a, const char *path, char *err, int errsz)
{
    gty_buf   text;
    gty_file *f;
    int      rc;

    memset(&text, 0, sizeof text);
    gty_session_text(a, &text);

    /* Through the platform layer for the same reason the log is: fopen on
       Windows reads the code page, and a session called by an ideograph
       must land in the file the user named. */
    f = gty_file_create(path);
    if (!f) {
        snprintf(err, (size_t)errsz, "cannot create %s", path);
        gty_buf_free(&text);
        return -1;
    }
    rc = gty_file_pwrite(f, text.data, text.len, 0);
    gty_file_close(f);
    if (rc != 0) {
        snprintf(err, (size_t)errsz, "cannot write %s", path);
        gty_buf_free(&text);
        return -1;
    }

    snprintf(a->session_path, sizeof a->session_path, "%s", path);
    gty_buf_free(&a->session_base);
    a->session_base = text;              /* written and baseline are one */
    note_view(a);
    gty_session_stamp(a);                 /* our own write is not news */
    return 0;
}

/* Splits a session file into what gty_app_open needs: the `open` lines
 * become the paths and everything else becomes commands, run in order after
 * the datasets exist.  `text` is cut into lines in place and must outlive
 * the cfg that points into it.
 *
 * Only the canonical spelling `open ` is lifted out -- a hand-edited `o `
 * still works, as a command, provided at least one full `open` line remains
 * to put a first dataset under it. */
int gty_session_parse(char *text, gty_app_config *cfg, char *err, int errsz)
{
    char *p = text;
    int   lineno = 0;

    if (!gty_session_looks_like(text, strlen(text))) {
        snprintf(err, (size_t)errsz,
                 "not a session file -- the first line is not \"%s\"", MAGIC);
        return -1;
    }
    /* And past the mark, or the first line is dispatched as a command
       called "\xef\xbb\xbf# geotty session" and the file that has just
       been recognized fails on its own first line. */
    p += bom(p, strlen(p));

    while (*p) {
        char *line = p, *end = p;

        while (*end && *end != '\n' && *end != '\r') end++;
        p = end;
        while (*p == '\n' || *p == '\r') p++;
        *end = 0;
        lineno++;

        while (*line == ' ' || *line == '\t') line++;
        while (end > line && (end[-1] == ' ' || end[-1] == '\t'))
            *--end = 0;
        if (!*line || *line == '#') continue;

        if (strncmp(line, "open ", 5) == 0) {
            if (cfg->npaths >= GTY_MAX_DATASETS) {
                snprintf(err, (size_t)errsz,
                         "session line %d: opens more than %d datasets",
                         lineno, GTY_MAX_DATASETS);
                return -1;
            }
            cfg->paths[cfg->npaths++] = line + 5;
        } else {
            if (cfg->nsession_cmds >=
                (int)(sizeof cfg->session_cmds /
                      sizeof cfg->session_cmds[0])) {
                snprintf(err, (size_t)errsz,
                         "session line %d: more commands than a session "
                         "holds", lineno);
                return -1;
            }
            cfg->session_cmds[cfg->nsession_cmds++] = line;
        }
    }

    if (cfg->npaths == 0) {
        snprintf(err, (size_t)errsz,
                 "the session opens no datasets -- no `open FILE` line");
        return -1;
    }
    return 0;
}
