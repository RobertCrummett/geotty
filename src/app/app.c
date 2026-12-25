#include "app/app.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "app/help.h"
#include "app/internal.h"
#include "data/vector.h"
#include "platform/platform.h"
#include "util/log.h"
#include "util/util.h"

#define PAN_STEP      0.10   /* fraction of the viewport for h/j/k/l */
#define PAN_PAGE      1.00   /* a whole screen: Ctrl-F/B, PgUp/Dn, shift-arrow */
#define ZOOM_STEP     1.4142135623730951   /* one octave in two presses */

/* Sets the status line, keeps a copy, and mirrors it to the log.
 *
 * All three from one place on purpose.  A message worth showing the user is
 * worth having in a bug report, and worth being able to scroll back to after
 * the next keystroke has wiped the line. */
/* The colormap names, as an array, for the suggestion helper.  There are
   only a handful and they change rarely, but building the list from the
   registry means a new colormap is suggestible the day it is added. */
static const char *const *cmap_names(int *n)
{
    static const char *names[32];
    int i, count = gty_colormap_count();

    if (count > (int)(sizeof names / sizeof names[0]))
        count = (int)(sizeof names / sizeof names[0]);
    for (i = 0; i < count; i++) names[i] = gty_colormap_at(i)->name;
    *n = count;
    return names;
}

/* " -- did you mean viridis?", or the whole list when nothing is close.
   Written into a caller's buffer so it can be dropped into one message: a
   second line would be lost in the status bar, which has only one. */
/* What the user typed, short enough to say back to them.
 *
 * The name is echoed so they can see which of several spellings was refused,
 * and it is their own text, so its length is theirs too: forty-eight
 * characters of it put "unknown colormap: ... -- try  (:h display)" at
 * eighty-seven columns with not one suggestion in it.  They typed it a
 * moment ago and will recognize the front of it. */
static const char *elide(char *buf, size_t sz, const char *s, size_t max)
{
    if (max + 1 > sz) max = sz - 1;
    if (strlen(s) <= max) {
        snprintf(buf, sz, "%s", s);
        return buf;
    }
    snprintf(buf, sz, "%.*s...", (int)(max - 3), s);
    return buf;
}

/* The tail of "unknown colormap: nosuch" -- a guess if there is a good one,
   and the whole list if there is not.
 *
 * `budget` is how many columns the tail may take, or 0 for as many as it
 * likes.  The status line has a width and this list does not: nine colormaps
 * made that message 104 columns, which an eighty-column window cuts at
 * "cet-l1, ce" -- half a list of names is worse than three names and an
 * address, because the reader cannot tell whether what they wanted was in
 * the half that went.  It also grows every time a colormap is added, so
 * whatever fits today would not stay fitting.
 *
 * `more` is where the rest are, appended only when the list is cut.  The
 * command line passes no budget at all: errf wraps it, so the whole list
 * costs nothing there and is worth having. */
static const char *suggest(char *buf, size_t sz, const char *want,
                           const char *const *names, int n,
                           int budget, const char *more)
{
    const char *near = gty_nearest_name(want, names, n);
    size_t used, room = sz;
    int i, cut = 0;

    if (near) {
        snprintf(buf, sz, " -- did you mean %s?", near);
        return buf;
    }
    /* Room kept for the address, since it is only written if the list is
       cut, and a cut list without it is the thing being avoided. */
    if (budget > 0) {
        size_t b = (size_t)budget;
        size_t tail = more ? strlen(more) + 2 : 0;

        if (b < room) room = b;
        room = room > tail ? room - tail : 1;
    }

    snprintf(buf, sz, " -- try");
    used = strlen(buf);
    for (i = 0; i < n; i++) {
        const char *sep = i == 0 ? " " : (i == n - 1 ? " or " : ", ");

        if (used + strlen(sep) + strlen(names[i]) >= room) { cut = 1; break; }
        snprintf(buf + used, sz - used, "%s%s", sep, names[i]);
        used = strlen(buf);
    }
    if (cut && more) snprintf(buf + used, sz - used, "  %s", more);
    return buf;
}

/* The longest message any of these has produced, and what it was.
 *
 * tools\msgcheck.py measures every message in the source, which is the only
 * way to reach one that nothing triggers -- but it measures the format
 * string with the specifiers left in place, and says so: what it reports is
 * a lower bound.  A message assembled from three "%s" can be far longer than
 * its literal and pass.  One did, at 94 columns against a limit of 78, and
 * stayed there until it was read off a failing test's output.
 *
 * This is the other half.  It costs a strlen on a path that already does a
 * vsnprintf, a snprintf and a log write, and it makes every message the
 * suite triggers -- with its real arguments, expanded -- exactly measured.
 * The two together are complete: the source scan reaches what is never
 * emitted, this reaches what is never short. */
char gty_status_longest[GTY_MSGLEN];
int  gty_status_longest_len;

static void status(gty_app *a, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(a->status, sizeof a->status, fmt, ap);
    va_end(ap);
    /* A message names what it is about, and what it is about is often a
       string out of a file.  See gty_text_scrub. */
    gty_text_scrub(a->status, strlen(a->status));

    if (!a->status[0]) return;
    /* Measured, unless it carries a name somebody else chose.
     *
       A message naming three files runs to whatever those files are called
       -- 160 columns in this suite, whose fixtures have long names -- and geotty
       cannot shorten a name without hiding which file it means.  What the
       limit is about is the text geotty writes itself, so a message containing
       an open dataset's name is left out of the measurement rather than
       raising the limit for every message to accommodate it.
     *
       Exact rather than guessed: the names are right there to compare
       against, so this excludes precisely the messages that carry one. */
    {
        int i, named = 0;

        for (i = 0; i < a->nds && !named; i++)
            if (a->ds[i].raster && a->ds[i].raster->name[0] &&
                strstr(a->status, a->ds[i].raster->name))
                named = 1;
        if (!named && (int)strlen(a->status) > gty_status_longest_len) {
            gty_status_longest_len = (int)strlen(a->status);
            snprintf(gty_status_longest, sizeof gty_status_longest, "%s",
                     a->status);
        }
    }
    snprintf(a->msg[a->nmsg % GTY_NMSG], GTY_MSGLEN, "%s", a->status);
    a->nmsg++;
    gty_log("status: %s", a->status);
}

/* ------------------------------------------------------------- inspection */

/* Raster coordinates currently being inspected. */
/* Where the readout is pointing, in the raster coordinates of a given view.
   The view is a parameter because while swiping there are two of them, one
   per side, and the answer has to come from the side the cursor is on. */
void probe_view(const gty_app *a, const gty_view *v,
                       double *rx, double *ry)
{
    double sx = a->probe_from_mouse ? a->probe_sx : a->view.w * 0.5;
    double sy = a->probe_from_mouse ? a->probe_sy : a->view.h * 0.5;
    gty_view_to_raster(v, sx, sy, rx, ry);
}

/* The smallest N, in the status line's N:1, at which every sample is drawn
 * the same height -- or 0 if there is none worth naming.
 *
 * N:1 counts framebuffer subpixels across a sample, and the rule is about
 * subpixel *rows* down one, and those are not the same number unless a
 * subpixel is square.  The renderer keeps a sample square on the screen, so
 * a sample spans
 *
 *     rows = N * cell_w * parts_y / (parts_x * cell_h)
 *
 * and on the common 10x20 cell a sextant subpixel is 5 wide and 6.67 tall,
 * which makes that 0.75N: three-quarters of a row for every column.  So the
 * zoom that draws every sample alike there is 4:1 and not 3:1, and the
 * difference is the whole reason this is computed rather than explained.
 * Photographed both: at 3:1 the runs came out 13, 14 and 20 pixels, at 4:1
 * every one of them was 20.
 *
 * Even then rows must be a whole number *and* either a multiple of parts_y
 * -- a sample covering whole cells takes every band equally often, however
 * uneven the bands are -- or the cell must divide, which makes the bands
 * equal in the first place.  Searched rather than solved because the search
 * is eight lines and the closed form is not.
 */
int even_zoom(int cell_w, int cell_h, int parts_x, int parts_y)
{
    int n;

    if (cell_w <= 0 || cell_h <= 0 || parts_x <= 0 || parts_y <= 0) return 0;
    for (n = 1; n <= 64; n++) {
        long num = (long)n * cell_w * parts_y;
        long den = (long)parts_x * cell_h;

        if (num % den) continue;                 /* not a whole number of rows */
        {
            long rows = num / den;
            if (rows < 1) continue;
            if (rows % parts_y == 0 || cell_h % parts_y == 0) return n;
        }
    }
    return 0;
}

/* "7/7/6": the sizes a run of `total` pixels comes out as when it is cut
   into `parts`, largest first.
 *
   Largest first because the order is the terminal's business and the sizes
   are not.  WezTerm gives the remainder to the earliest bands -- measured at
   seven font sizes -- but a terminal that gave it to the last would draw the
   same three sizes in a different order, and it is the sizes that say how
   uneven the grid is. */
void split_sizes(char *out, size_t n, int total, int parts)
{
    int base = parts > 0 ? total / parts : total;
    int extra = parts > 0 ? total % parts : 0;
    size_t at = 0;
    int i;

    for (i = 0; i < parts && at < n; i++)
        at += (size_t)snprintf(out + at, at < n ? n - at : 0, "%s%d",
                               i ? "/" : "", base + (i < extra ? 1 : 0));
}

/* ------------------------------------------------------------------ modes */

/* What each kind of survey wants by default.
 *
 * `signed_field` is the whole of it today: a magnetic residual and a gravity
 * anomaly are signed quantities read against zero, so they want a diverging
 * ramp with zero in the middle.  Shown through a sequential colormap
 * stretched to percentiles -- which is right for counts -- the sign of the
 * anomaly stops being visible at all, and the sign is the thing being looked
 * for. */
static const struct {
    const char *name;
    const char *what;
    int         signed_field;   /* zero belongs in the middle of the ramp  */
    int         stretch;        /* to the percentiles of what is on screen */
    const char *cmap;
} KINDS[] = {
    { "generic",     "no assumptions about the values",     0, 0, NULL       },
    { "radiometric", "counts: potassium, thorium, uranium", 0, 1, "viridis"  },
    { "magnetic",    "a signed residual field",             1, 1, "coolwarm" },
    { "gravity",     "a signed anomaly",                    1, 1, "coolwarm" },
};

/* The words :spread and :mode take, at file scope so that Tab can offer them
   and the command can check them from one list.  They were inside their own
   handlers, where a completer cannot reach -- and a second copy for Tab to
   read is a second list to forget to update.  KINDS above is here already,
   for the same reason. */
static const char *const SPREAD_NAMES[] = { "linear", "equal", "log", NULL };
static const char *const MODE_NAMES[] = { "move", "look", "region",
                                          "line", "layers", NULL };

const char *gty_kind_name(int kind)
{
    if (kind < 0 || kind >= (int)(sizeof KINDS / sizeof KINDS[0]))
        return KINDS[0].name;
    return KINDS[kind].name;
}

/* ------------------------------------------------------------- contrast */

/* The color range a dataset starts with, and what `A` goes back to.
 *
 * A file that records its own range is believed.  Most do not -- only our own
 * writer stores one -- and the placeholder that used to stand in, zero to one,
 * turned a GeoTIFF of counts per second into a solid yellow rectangle.  So the
 * range is estimated from the coarsest pyramid level instead, which is one
 * tile read on a file with overviews. */
static void set_full_range(gty_app *a)
{
    double lo, hi;

    if (a->raster->has_range && a->raster->vmax > a->raster->vmin) {
        a->vmin = a->raster->vmin;
        a->vmax = a->raster->vmax;
        return;
    }
    /* A survey's channel measured as one value throughout has no tiles to
       estimate from, and needs none. */
    lo = a->raster->vmin;
    hi = a->raster->vmax;
    if ((a->raster->has_range && gty_raster_vector(a->raster) && lo == hi) ||
        gty_raster_estimate_range(a->raster, &lo, &hi) == 0) {
        if (hi > lo) {
            a->vmin = lo;
            a->vmax = hi;
            return;
        }
        /* One flat value.  Any range draws it equally well -- every sample
           lands on the same color whatever the ends are -- but the readout
           prints the range beside the value, and `= 42  [0,1]` reads as a
           contradiction.  Centered on the value instead, so the two numbers
           agree about what is in the file. */
        a->vmin = lo - 0.5;
        a->vmax = lo + 0.5;
        return;
    }
    /* Nothing to measure at all: every sample is nodata, or not finite. */
    a->vmin = 0.0;
    a->vmax = 1.0;
}

/* Contrast from what is on screen, clipping a little off each end.
 *
 * Minimum to maximum is the obvious rule and the wrong one for real data: a
 * radiometric survey has spikes, edge artifacts and the occasional unflagged
 * value, and any one of them squeezes everything of interest into the middle
 * two colors of the ramp.  Two per cent off each end is what every GIS does
 * by default.  The extremes are still one keystroke away, and `:auto 0 100`
 * asks for them explicitly. */
static int cmp_float_asc(const void *x, const void *y)
{
    float p = *(const float *)x, q = *(const float *)y;
    return p < q ? -1 : p > q ? 1 : 0;
}

/* The contrast keys work on what is on screen; when what is on screen is a
   difference, that is the frame just composed rather than anything in a file.
   Symmetric about zero, because a signed quantity read through a diverging
   ramp must put zero in the middle or the colors lie about the sign. */
static int diff_range(gty_app *a, double plo, double phi)
{
    enum { MAXS = 128 * 128 };
    static float s[MAXS];
    size_t total = (size_t)a->img.w * a->img.h, k, stride;
    int    n = 0, i0, i1;
    double lo, hi, m;

    /* Nothing measured yet -- the first frame has not been composed, or the
       window just changed size.  Compose one rather than refusing: `a` means
       "stretch to what is on screen", and what is on screen is computable. */
    if (!a->dbuf && total >= 2) {
        gty_app_render(a);
        total = (size_t)a->img.w * a->img.h;
    }
    if (!a->dbuf || total < 2) return -1;
    stride = total / MAXS + 1;
    for (k = 0; k < total && n < MAXS; k += stride)
        if (a->dbuf[k] == a->dbuf[k]) s[n++] = a->dbuf[k];
    if (n < 2) return -1;

    qsort(s, (size_t)n, sizeof *s, cmp_float_asc);
    i0 = (int)(plo / 100.0 * (n - 1) + 0.5);
    i1 = (int)(phi / 100.0 * (n - 1) + 0.5);
    i0 = GTY_CLAMP(i0, 0, n - 1);
    i1 = GTY_CLAMP(i1, i0, n - 1);
    lo = s[i0];
    hi = s[i1];

    m = GTY_MAX(fabs(lo), fabs(hi));
    /* Returns 1 when there was nothing to stretch, so the caller can say
       so.  A difference of nothing is the most useful answer this command
       ever gives -- it is what somebody comparing two epochs, or a grid
       against its own export, is asking -- and it arrived as "auto range
       -1 .. 1 (symmetric, 2-98%)", a plausible band around zero that reads
       as a real disagreement of one unit.  The plain path has said "every
       sample on screen is X" since widen_flat was written; this one had
       not been told. */
    if (!(m > 0.0)) {
        a->vmin = -1.0;
        a->vmax = 1.0;
        return 1;
    }
    a->vmin = -m;
    a->vmax = m;
    return 0;
}

/* Dresses the live working set for the difference: coolwarm about zero,
   uninverted, stretched symmetrically to what is visible.  The dataset's
   own presentation stays in its slot -- save_dataset skips these fields
   while the difference is on -- and :diff off loads it back.  One
   function because three places need the same dressing: :diff on, a
   dataset switch under a difference, and an undo that lands in one. */
static void borrow_diff(gty_app *a)
{
    const gty_colormap *cw = gty_colormap_by_name("coolwarm");

    if (cw) a->cmap = cw;
    a->invert = 0;
    /* Compose one frame so there is something to measure, then stretch to
       it.  Headless, before any frame has been sized, there is nothing
       yet and the first real frame will do it. */
    if (a->img.w > 0 && a->img.h > 0) {
        gty_app_render(a);
        diff_range(a, a->clip_lo, a->clip_hi);
    }
}

/* A contrast window with no width, which happens whenever everything measured
   is the same number -- a flat region, a masked survey, a single-valued grid.
   Every sample lands on one color whatever the ends are, so the picture is
   the same; what is not the same is the readout, which would print `[42,42]`
   and say nothing about the data.  Widened so the two numbers describe
   something, and the caller says which value it was. */
static int widen_flat(double *lo, double *hi)
{
    if (*hi > *lo) return 0;
    *lo -= 0.5;
    *hi += 0.5;
    return 1;
}

/* The percentiles of what is on screen, whatever kind of dataset it is.
 *
 * A vector dataset has no tiles to resample, so the readings inside the
 * window are measured instead.  `a` learned that -- the comment below says
 * "without this `a` was silently a no-op on a survey, which is the one
 * dataset where stretching to what is on screen matters most" -- and
 * :syntax did not, because it called the raster half directly.
 *
 * So a magnetic survey delivered as flight lines, which is the commonest
 * form there is, took the diverging colormap over whatever range it already
 * had: [1.264, 7.262] with coolwarm over it, zero nowhere near the middle,
 * under the words "a signed residual field".  The comment beside that code
 * says what is wrong with it -- "zero in the middle, or a diverging ramp
 * lies about which side of nothing a value is on".
 *
 * One lookup, so the next thing that wants percentiles cannot get this
 * half right. */
static int visible_percentiles(gty_app *a, double plo, double phi,
                               double *lo, double *hi)
{
    if (gty_raster_vector(a->raster))
        return gty_render_vector_percentiles(a->raster, &a->view, plo, phi,
                                            lo, hi);
    return gty_render_visible_percentiles(a->cache, a->raster, &a->view,
                                         plo, phi, lo, hi);
}

/* Every channel of a ternary stretched to what is on screen.
 *
 * `a` means "stretch to the picture in front of me", and in this mode the
 * picture is three datasets.  Stretching the current one alone changed a
 * third of the color and left the answer wrong in a way that reads as
 * data: on the Eagle radiometrics, `ternary on | auto 2 98` draws a survey
 * that is blue and pink everywhere, because thorium and uranium are still
 * spread over their whole extent while potassium is not.  Every channel
 * stretched, the same picture is the ordinary greens, oranges and blues of
 * a radiometric map.  It took `auto 2 98 | ds 2 | auto 2 98 | ds 3 | auto
 * 2 98 | ds 1` to get there.
 *
 * This does not contradict the rule that each channel keeps its own range.
 * It is what makes the rule usable: three percentiles are three separate
 * measurements in three units, and none of them is imposed on another.
 * :range, which names literal values, still applies to the current channel
 * alone -- three counts of different minerals share no scale, so one pair
 * of numbers cannot mean anything for all three.
 *
 * Each channel is measured through its own view, relinked the way
 * render_ternary relinks it, so a channel on a coarser grid is measured
 * over the ground that is on screen and not over its own pixel window. */
static void ternary_auto(gty_app *a, double plo, double phi)
{
    int c, done = 0;

    /* The live range belongs to a slot before the slots are read, exactly
       as render_ternary saves before composing. */
    save_dataset(a);
    for (c = 0; c < 3; c++) {
        gty_dataset *d = &a->ds[c];
        gty_view     v = a->view;
        double      lo, hi;

        relink(&v, a->raster, d->raster);
        if (!gty_render_visible_percentiles(d->cache, d->raster, &v,
                                           plo, phi, &lo, &hi))
            continue;
        widen_flat(&lo, &hi);
        d->vmin = lo;
        d->vmax = hi;
        /* And each channel remembers the percentiles it was stretched at,
           the way a band does.  Without this, `auto 5 95` composed the
           picture at five and ninety-five and a bare `a` on any channel
           afterward restretched that channel at two and ninety-eight --
           the same request twice giving two pictures, which is the fault
           :auto LO HI was fixed of once already. */
        d->clip_lo = plo;
        d->clip_hi = phi;
        done++;
    }
    load_dataset(a);
    if (done == 0) {
        status(a, a->pending ? "auto: still loading" : "auto: nothing visible");
        return;
    }
    if (done < 3)
        status(a, "auto %g-%g%% on %d of the three channels", plo, phi, done);
    else
        status(a, "auto %g-%g%% on all three channels", plo, phi);
}

/* The same for :full, for the same reason.  Whole-file ranges are per
   channel and set_full_range reads a->raster, so each is asked in turn. */
static void ternary_full(gty_app *a)
{
    gty_raster *keep = a->raster;
    int        c;

    save_dataset(a);
    for (c = 0; c < 3; c++) {
        a->raster = a->ds[c].raster;
        set_full_range(a);
        a->ds[c].vmin = a->vmin;
        a->ds[c].vmax = a->vmax;
    }
    a->raster = keep;
    load_dataset(a);
    status(a, "the full range of each of the three channels");
}

static void auto_range(gty_app *a, double plo, double phi)
{
    double lo, hi;

    if (a->diff && a->nds > 1) {
        int flat = diff_range(a, plo, phi);

        if (flat < 0) {
            status(a, "auto: no difference to measure yet");
            return;
        }
        if (flat)
            status(a, "the two agree everywhere on screen; the scale "
                      "spans -1 to 1");
        else
            status(a, "auto range %.6g .. %.6g  (symmetric, %g-%g%%)",
                   a->vmin, a->vmax, plo, phi);
        return;
    }
    /* Here rather than at the two callers, so the `a` key and :auto cannot
       come to mean different things -- the difference above is placed the
       same way and for the same reason. */
    if (a->ternary && a->nds > 2) { ternary_auto(a, plo, phi); return; }

    /* A vector dataset has no tiles to resample, so the readings inside the
       window are measured instead.  Same percentiles, same key: without this
       `a` was silently a no-op on a survey, which is the one dataset where
       stretching to what is on screen matters most -- one hot line otherwise
       sets the range for the whole flight. */
    if (!visible_percentiles(a, plo, phi, &lo, &hi)) {
        status(a, gty_raster_vector(a->raster)
                  ? "auto: no readings on screen to measure"
                  : a->pending ? "auto: still loading"
                               : "auto: nothing visible");
        return;
    }
    if (widen_flat(&lo, &hi)) {
        a->vmin = lo;
        a->vmax = hi;
        status(a, "every sample on screen is %.6g; the scale spans %.6g to "
                  "%.6g", (lo + hi) / 2.0, lo, hi);
        return;
    }
    a->vmin = lo;
    a->vmax = hi;
    if (plo <= 0.0 && phi >= 100.0)
        status(a, "auto range %.6g .. %.6g  (full extent of what is shown)",
               lo, hi);
    else
        status(a, "auto range %.6g .. %.6g  (%g-%g%%)", lo, hi, plo, phi);
}

static void shift_range(gty_app *a, double fraction)
{
    double span = a->vmax - a->vmin;
    a->vmin += span * fraction;
    a->vmax += span * fraction;
}

static void scale_range(gty_app *a, double factor)
{
    double mid = (a->vmin + a->vmax) * 0.5;
    double half = (a->vmax - a->vmin) * 0.5 * factor;
    if (half <= 0) half = 1e-12;
    a->vmin = mid - half;
    a->vmax = mid + half;
}

/* Switches the position readout between the file's own coordinates and
   degrees.  Refuses rather than shows nonsense when the system is not one we
   recognize: a wrong coordinate looks exactly like a right one. */
static int set_readout(gty_app *a, int latlon)
{
    if (latlon && a->proj.kind == GTY_PROJ_NONE) return -1;
    a->readout_latlon = latlon;
    a->dirty = 1;
    return 0;
}

/* --------------------------------------------------------------- datasets */

void save_dataset(gty_app *a)
{
    gty_dataset *d = &a->ds[a->cur];

    d->raster = a->raster;
    d->cache = a->cache;
    d->proj = a->proj;
    d->readout_latlon = a->readout_latlon;
    d->clip_lo = a->clip_lo;
    d->clip_hi = a->clip_hi;
    d->dist = a->dist;
    memcpy(d->tf, a->tf, sizeof d->tf);
    /* While the difference is on, the live colormap, range and inversion
       are borrowed -- coolwarm about zero -- and the slot keeps the
       dataset's own for :diff off to put back.  This is called from every
       event and every frame, so without the guard the borrowed set was in
       the slot within a frame of :diff on, and turning the difference off
       "restored" coolwarm.  The command-driven tests never saw it because
       they bypass the event loop; --keys showed it first. */
    if (a->diff) return;
    d->cmap = a->cmap;
    d->vmin = a->vmin;
    d->vmax = a->vmax;
    d->invert = a->invert;
}

void load_dataset(gty_app *a)
{
    const gty_dataset *d = &a->ds[a->cur];

    a->raster = d->raster;
    a->cache = d->cache;
    a->proj = d->proj;
    a->cmap = d->cmap;
    a->vmin = d->vmin;
    a->vmax = d->vmax;
    a->invert = d->invert;
    a->readout_latlon = d->readout_latlon;
    a->clip_lo = d->clip_lo;
    a->clip_hi = d->clip_hi;
    a->dist = d->dist;
    memcpy(a->tf, d->tf, sizeof a->tf);
}

/* Moves the view from one raster's pixels to another's, keeping the place on
   the ground rather than the place in the array.
 *
 * Two surveys of the same area are compared by flipping between them, and
 * that is only a comparison if the second arrives showing the same ground at
 * the same size.  Where either raster has no geotransform there is no ground
 * to speak of, and the pixel coordinates are kept unchanged -- which is the
 * right answer for two rasters of the same shape and the only available one
 * otherwise. */
void relink(gty_view *v, const gty_raster *from, const gty_raster *to)
{
    double wx, wy, px_from, px_to;
    gty_geotransform inv;

    if (!from || !to || from == to) return;
    px_from = gty_gt_pixel_width(&from->gt);
    px_to = gty_gt_pixel_width(&to->gt);
    if (!(px_from > 0.0) || !(px_to > 0.0)) return;

    /* An identity transform means the file said nothing about where it is. */
    if (gty_gt_is_identity(&from->gt) || gty_gt_is_identity(&to->gt)) return;
    if (gty_gt_invert(&to->gt, &inv) != 0) return;

    gty_gt_apply(&from->gt, v->cx, v->cy, &wx, &wy);
    gty_gt_apply(&inv, wx, wy, &v->cx, &v->cy);
    /* scale is raster pixels per screen pixel, and a raster pixel is a
       different size on the ground in each file. */
    v->scale *= px_from / px_to;
}

/* Gives one slot the settings a freshly opened dataset should have: the
 * colormap in force, its own contrast found from its own data, and its own
 * coordinate system.
 *
 * The live fields are the working copy, so this borrows them and puts them
 * back.  Ugly for one line and right for the rest: every other path already
 * goes through save_dataset/load_dataset, and a second way of filling a slot
 * is a second thing to keep in step. */
void init_slot(gty_app *a, int i)
{
    int keep = a->cur;

    a->cur = i;
    a->raster = a->ds[i].raster;
    a->cache = a->ds[i].cache;
    a->ds[i].shown = 1;              /* a fresh layer is a drawn layer */
    a->invert = 0;
    a->readout_latlon = 0;
    a->clip_lo = 2.0;
    a->clip_hi = 98.0;
    /* Linear, and a table that says so.  The table is never read while the
       distribution is linear, but a slot whose table is all zeros is one
       memcpy away from painting the whole picture the first color of the
       ramp, and the identity costs 256 bytes once per dataset. */
    a->dist = GTY_DIST_LINEAR;
    gty_render_tf_identity(a->tf);
    if (a->raster->has_proj) a->proj = a->raster->proj;
    else                     gty_proj_from_crs(&a->proj, a->raster->crs);
    set_full_range(a);
    save_dataset(a);

    a->cur = keep;
    load_dataset(a);
}

/* Remembers the file as it is now, so that a later poll can tell whether it
   has moved.  A path that has just been opened cannot be missing, so a stamp
   that fails here leaves both at zero -- which reads as "changed" next poll
   and costs one reload attempt, not a wrong picture. */
void stamp_slot(gty_app *a, int i)
{
    gty_dataset *d = &a->ds[i];

    d->loaded_size = d->loaded_time = 0;
    gty_raster_stamp(d->raster, &d->loaded_size, &d->loaded_time);
    d->seen_size = d->loaded_size;
    d->seen_time = d->loaded_time;
    d->gone_said = 0;
}

/* Opens the same path again and puts the result where the old one was.
 *
 * Everything the user chose about the dataset stays: the colormap, the range,
 * the inversion, whether coordinates read in degrees.  It is the same file,
 * written again, and a viewer that threw those away on every export would be
 * unusable next to a program that writes one.
 *
 * The view is relinked through the old geotransform before the old raster is
 * closed, so a grid that was re-exported at a different size or origin still
 * shows the same ground rather than the same pixel indices. */
static int reload_slot(gty_app *a, int i)
{
    gty_dataset *d = &a->ds[i];
    gty_raster  *old = d->raster, *fresh;
    char        err[256] = { 0 };
    int         band = old->band;

    fresh = gty_raster_open(old->path, err, sizeof err);
    if (!fresh) {
        /* Kept, not replaced.  The bytes on screen were read successfully
           once, which is more than can be said for whatever is on disk. */
        status(a, "%s changed and will not open -- %s", old->name,
               err[0] ? err : "showing what was read before");
        gty_log("reload: %s: %s", old->path, err);
        return -1;
    }
    if (band > 0 && band < fresh->nbands) gty_raster_select_band(fresh, band);
    /* The one setting that lives in the raster and not in the slot. */
    if (gty_raster_vector(old) && gty_raster_vector(old)->swapped &&
        gty_raster_vector(fresh))
        gty_vector_swap_xy(fresh);

    gty_cache_destroy(d->cache);
    d->cache  = gty_cache_create(fresh, a->cache_bytes, a->workers);
    d->raster = fresh;
    if (i == a->cur) {
        a->raster = fresh;
        a->cache  = d->cache;
        relink(&a->view, old, fresh);
        gty_view_clamp_scale(&a->view, fresh->width, fresh->height);
        gty_view_clamp(&a->view, fresh->width, fresh->height);
    }
    gty_raster_close(old);
    a->dirty = 1;
    return 0;
}

/* The session file, when this buffer has one: an editor in another window
 * writing it is somebody rearranging the layers, so it is run again.
 *
 * Not while a line is being typed here -- a replay rebuilds the workspace,
 * and the prompt with it.  The stamp is left alone, so it happens as soon as
 * the prompt closes.  A file that is missing says nothing: editors save by
 * renaming, and gone for half a second is what that looks like. */
static int check_session(gty_app *a)
{
    gty_follow *w = &a->follow;
    uint64_t   sz = 0, tm = 0;
    char       err[256] = { 0 };
    int        lost = 0;

    if (!a->session_path[0] || a->cmd_mode) return 0;
    if (gty_file_stamp(a->session_path, &sz, &tm) != 0) return 0;
    if (sz == w->loaded_size && tm == w->loaded_time) return 0;
    if (sz != w->seen_size || tm != w->seen_time) {
        w->seen_size = sz;
        w->seen_time = tm;
        return 0;
    }
    w->loaded_size = sz;           /* once per version, run or refused */
    w->loaded_time = tm;
    if (gty_buffer_replay(a, &lost, err, (int)sizeof err) != 0) {
        /* The line, not the reason: the two together run past the window,
           and the reason has just been said by the command that refused. */
        const char *why = strstr(err, "\": ");

        if (why)
            status(a, "%.*s\" refused -- :messages says why",
                   (int)(why - err > 40 ? 40 : why - err), err);
        else
            status(a, "%s", err);
        gty_log("session: %s: %s", a->session_path, err);
        return 0;
    }
    /* The version that was read, not the one there now: opening the datasets
       may have taken seconds, and a save made meanwhile is still to come. */
    w->loaded_size = w->seen_size = sz;
    w->loaded_time = w->seen_time = tm;
    gty_log("session: %s replayed", a->session_path);
    status(a, "%s changed on disk -- replayed%s",
           gty_path_basename(a->session_path),
           lost ? ", over unwritten changes" : "");
    return 1;
}

/* Whether the files on screen are still the files on disk.
 *
 * Polled rather than watched.  Watching costs a thread and a directory handle
 * per open file and answers a question this program only needs answered
 * between frames; a stamp is one directory lookup, and asking twice a second
 * for at most eight datasets is not measurable next to drawing.
 *
 * `:log` records every reload, because a picture that changed by itself is a
 * thing somebody will want to account for afterward. */
void gty_app_check_files(gty_app *a)
{
    int i;

    if (check_session(a)) return;        /* every dataset was just opened */

    for (i = 0; i < a->nds; i++) {
        gty_dataset *d = &a->ds[i];
        uint64_t    sz = 0, tm = 0;

        if (!d->raster || !d->raster->path[0]) continue;

        if (gty_raster_stamp(d->raster, &sz, &tm) != 0) {
            if (!d->gone_said) {
                d->gone_said = 1;
                status(a, "%s is gone from disk -- still showing what was "
                          "read", d->raster->name);
                gty_log("watch: %s no longer exists", d->raster->path);
            }
            continue;
        }
        d->gone_said = 0;

        if (sz == d->loaded_size && tm == d->loaded_time) continue;
        if (sz != d->seen_size || tm != d->seen_time) {
            d->seen_size = sz;                 /* still moving; let it stop */
            d->seen_time = tm;
            continue;
        }

        /* Settled, and not what is loaded.  Either way the stamp is recorded
           as the one that was acted on, so a file that will not open is tried
           once per version of itself rather than twice a second. */
        d->loaded_size = sz;
        d->loaded_time = tm;
        if (reload_slot(a, i) == 0) {
            gty_log("reload: %s (%llu bytes)", d->raster->path,
                   (unsigned long long)sz);
            if (i == a->cur)
                status(a, "%s changed on disk -- reloaded",
                       d->raster->name);
            else
                status(a, "%s changed on disk -- reloaded (dataset %d)",
                       d->raster->name, i + 1);
        }
    }
}

static void borrow_diff(gty_app *a);

/* The comparison and composite views -- swipe, difference, ternary -- each
   name datasets by position, so none of them survives the set of datasets
   changing underneath it.  One function for :open and :close both, because
   the ternary flag was cleared by neither: it stayed set through a close,
   :ternary off was refused for want of three datasets, and the next :open
   silently recomposed a trio nobody had asked for. */
static void leave_composites(gty_app *a)
{
    a->swipe = 0;
    a->blink = 0;
    a->ternary = 0;
    if (a->diff) { a->diff = 0; load_dataset(a); }
}

int pending_all(const gty_app *a)
{
    int i, n = 0;

    for (i = 0; i < a->nds; i++)
        if (a->ds[i].cache) n += gty_cache_pending(a->ds[i].cache);
    return n;
}

void drain_all(gty_app *a)
{
    int i;

    for (i = 0; i < a->nds; i++)
        if (a->ds[i].cache) gty_cache_drain(a->ds[i].cache);
}

static int switch_dataset(gty_app *a, int to)
{
    gty_raster *from;

    if (to < 0 || to >= a->nds || to == a->cur) return -1;
    save_dataset(a);
    from = a->raster;
    /* Where `:ds#` goes back to.  Set here rather than at the callers, so
       that tab, :next, :prev, :ds N and :ds NAME all leave one behind --
       which is what makes the flip work whichever way you arrived.
     *
       :open goes through here too and wants exactly this: a new dataset
       is appended, so every existing position still means what it meant,
       and going back to what you were looking at is the useful answer.
       :close and a layer reorder are the two that move positions, and
       both clear it where they do -- the rule the undo stacks are
       emptied by. */
    a->altds = a->cur;
    a->cur = to;
    load_dataset(a);
    /* The difference dresses whichever pair is current, so a switch while
       it is on re-borrows for the new pair.  Without this, tab under a
       difference recolored the picture with the new dataset's own
       colormap and kept the old pair's range. */
    if (a->diff) borrow_diff(a);
    relink(&a->view, from, a->raster);
    {
        /* A dataset that does not cover where you were takes you somewhere
           else, and used to do it silently.
         *
           The datasets topic says tab flips between surveys of the same
           place, and when they are not of the same place the flip moves
           you: survey.gty fitted whole is centered at 603600E 6895600N, and
           switching to a survey that stops at 516000E lands 87 km away in
           a corner.  The message said "2/2  small.gty" and nothing else,
           so the next thing read off the screen is a value from somewhere
           the user did not ask about.

           This is the sentence :goto has had since --goto 60N,10E landed
           in the corner of an Australian survey: "does not cover that
           position; stopped at the nearest edge".  The same situation,
           announced there and quiet here.

           Said from in here rather than at the two call sites, which both
           wrote the same line and neither knew whether the view had
           moved. */
        double cx = a->view.cx, cy = a->view.cy;

        gty_view_clamp_scale(&a->view, a->raster->width, a->raster->height);
        gty_view_clamp(&a->view, a->raster->width, a->raster->height);
        if (a->view.cx != cx || a->view.cy != cy)
            status(a, "%d/%d  %s -- it does not cover where you were",
                   a->cur + 1, a->nds, a->raster->name);
        /* A switch under a swipe changes which two are being compared, and
           saying only where you moved to leaves that unsaid.
         *
           With three or more open the pair is the current dataset and the
           next: tab from 1 swipes 2 against 3, and the line said "2/3
           eagle_rad_equiv_u.ers" while the picture had stopped being
           th against u and become u against k.  Nothing else on screen
           carries it -- the swipe's status line names the side the cursor
           is on, because that is where the value came from, so one name is
           all it has room to mean.  :swipe, :swipe on and :swipe? all
           answer with the pair, so it could be asked for; it was only
           never volunteered.

           A difference needs none of this: its own line reads "u.ers -
           k.ers" and re-pairs with the switch, so the pair is on screen
           for as long as it lasts. */
        else if (a->swipe && a->nds > 1)
            status(a, "%d/%d  %s | %s", a->cur + 1, a->nds,
                   a->raster->name, a->ds[swipe_other(a)].raster->name);
        else
            status(a, "%d/%d  %s", a->cur + 1, a->nds, a->raster->name);
    }
    a->dirty = 1;
    return 0;
}

/* Which dataset the swipe shows on the right. */
int swipe_other(const gty_app *a)
{
    return a->nds > 1 ? (a->cur + 1) % a->nds : a->cur;
}

/* --------------------------------------------------------------- geometry */

/* Keeps the backend's idea of a screen pixel and the view's idea of its shape
   in step.  A pixel backend takes the terminal's cell size; a text backend
   defines its own subcell grid and must keep it, or mouse coordinates would be
   scaled by the font instead of by the pixels a cell actually shows. */
static void sync_cell_size(gty_app *a)
{
    double pw, ph;
    /* Asked before anything moves, and for the same reason relayout_view
       asks it: a view that was framing the whole dataset should still be
       framing the whole dataset afterward.
     *
     * This is not theoretical.  Under mintty the automatic choice lands on a
     * text backend -- the first terminal where it does, because WezTerm and
     * Windows Terminal both draw iTerm2 images -- and the backend changes
     * from one whose cell is the terminal's to one whose cell is two pixels
     * square.  The pixel aspect changes with it, so by the time the frame
     * noticed the framebuffer had shrunk from 1000x300 to 200x30 the view no
     * longer looked fitted, was not refitted, and kept a scale computed for
     * a framebuffer five times wider: a fifth of the survey, stretched
     * across the window.  Photographed, it looked like a broken renderer. */
    int was_fit = a->raster && gty_view_is_fit_scale(&a->view,
                                                    a->raster->width,
                                                    a->raster->height);

    gty_log("sync_cell_size: term cell %dx%d, gfx %s cell %dx%d%s",
           a->term.cell_w, a->term.cell_h, a->gfx->name,
           a->gfx->cell_w, a->gfx->cell_h,
           a->gfx->fixed_cell ? " (fixed)" : "");

    if (!a->gfx->fixed_cell) {
        a->gfx->cell_w = a->term.cell_w;
        a->gfx->cell_h = a->term.cell_h;
    }
    /* One screen pixel spans cell_w/gfx->cell_w of the cell horizontally and
       cell_h/gfx->cell_h of it vertically.  For a pixel backend those are the
       cell itself and the ratio is 1; for a text backend it is whatever the
       subcell grid leaves over, and the view has to undo it or the raster
       comes out stretched. */
    pw = (double)a->term.cell_w / (a->gfx->cell_w > 0 ? a->gfx->cell_w : 1);
    ph = (double)a->term.cell_h / (a->gfx->cell_h > 0 ? a->gfx->cell_h : 1);
    if (pw > 0.0) gty_view_set_par(&a->view, ph / pw);

    /* Refitted here rather than left to the frame, because the frame asks
       the question after the answer has already changed.  A view the user
       had zoomed is left where it was: only what was whole stays whole. */
    if (was_fit) fit_view(a);

    /* And the framebuffer follows now rather than at the next frame.  A
       backend change moves the size of a screen pixel, and until the view
       has been laid out against the new one the scale means something else:
       `geotty --gfx iterm --cmd "gfx ansi" --print position` answered for a
       picture ten times more magnified than the one it would have drawn,
       because nothing had drawn anything yet.  relayout_view returns at once
       if the size has not changed, so calling it here costs a comparison. */
    if (a->raster) {
        int w, h;

        /* `rows - 1` with no floor under it, which is what gty_app_open uses
           and therefore what a->view.h was first established from.  draw_frame
           keeps a floor of one picture row so that it never renders into a
           zero-height image; here that floor would give a one-row window a
           two-pixel picture it has no room for, and the window whose whole
           height is the status line is the one case where the two conventions
           disagree. */
        a->gfx->viewport(a->gfx, a->term.cols, a->term.rows - 1, &w, &h);
        relayout_view(a, w, h);
    }
}

void fit_view(gty_app *a)
{
    gty_view_fit(&a->view, a->raster->width, a->raster->height);
}

static void after_move(gty_app *a)
{
    gty_view_clamp_scale(&a->view, a->raster->width, a->raster->height);
    gty_view_clamp(&a->view, a->raster->width, a->raster->height);
    a->dirty = 1;
}

/* Remembers where the view was, in the mark named by a quote.
 *
 * vim's rule: anything that moves you somewhere else in one step sets it, so
 * '' comes back.  A pan or a zoom step does not -- they are how you look
 * around from where you are, and setting the mark on each would mean '' took
 * you back one keystroke rather than to where you were before you left.
 *
 * It costs nothing that the mark machinery does not already do: the quote is
 * a printable character, so it is simply one of the hundred and twenty-eight
 * marks, and '' is already spelled as "jump to the mark named '". */
static void set_jump(gty_app *a)
{
    a->marks['\''].cx = a->view.cx;
    a->marks['\''].cy = a->view.cy;
    a->marks['\''].scale = a->view.scale;
    a->marks['\''].set = 1;
}

/* Returns 0 if the view moved.  A failure has to reach the caller: `--cmd
   "goto ..."` on a file whose geotransform cannot be inverted said so on the
   status line and then exited 0, so a script was told the move had happened
   and went on to read a value from wherever the view already was. */
static int goto_world(gty_app *a, double x, double y)
{
    gty_geotransform inv;
    double rx, ry;

    if (gty_gt_invert(&a->raster->gt, &inv) != 0) {
        status(a, "geotransform is not invertible");
        return -1;
    }
    /* After the thing that can fail: a jump that did not happen should not
       leave a mark saying you came from somewhere. */
    set_jump(a);
    gty_gt_apply(&inv, x, y, &rx, &ry);
    a->view.cx = rx;
    a->view.cy = ry;
    after_move(a);

    /* A position outside the raster is clamped to the nearest edge, which is
       the right thing to do and the wrong thing to do quietly.  `--goto
       60N,10E` on an Australian survey landed in a corner and said nothing,
       so a script that went on to ask for a value got one -- from somewhere
       else entirely.  Said after the move, so the view is where it can get to
       and the message says where that is not. */
    a->missed = rx < 0 || ry < 0 || rx >= (double)a->raster->width ||
                ry >= (double)a->raster->height;
    a->missed_cx = a->view.cx;
    a->missed_cy = a->view.cy;
    if (a->missed)
        status(a, "%s does not cover that position; stopped at the nearest "
                  "edge", a->raster->name);
    return 0;
}

/* --------------------------------------------------------------- commands */

static int parse_double(const char *s, double *out)
{
    char *end;
    double v = strtod(s, &end);

    if (end == s) return -1;
    /* strtod reads "nan" and "inf" as happily as it reads a number, and
       every guard downstream is a comparison -- `hi <= lo` for :range,
       `phi <= plo` for :auto -- which is false for a NaN whichever way it
       is asked.  So `:range nan nan` was taken, set the color scale to a
       pair of NaNs, and was written into the session file to be taken
       again on the way back in.  `:range 0 inf` was taken the same way and
       mapped every sample to one end of the ramp.
     *
       Refused here rather than at each of the callers.  There are a dozen
       of them and only :grid guarded against it, by writing `!(v > 0.0)`
       rather than `v <= 0.0` -- a distinction the next command added would
       have to know about to get right.  Trailing text is still allowed:
       `:grid 500 200` reads its first number through here and its second
       with sscanf afterward.
     *
       The same rule the file path settled long ago and this one never
       caught up with: gty_raster_estimate_range skips a non-finite sample
       with "an infinity is not a measurement, and one of them ruins the
       range for every real value beside it".  A number typed at the
       prompt is no more a measurement than one read off a disk.
     *
       An agent computing a range from statistics that came back empty is
       the way this arrives in practice, and a blank picture with nothing
       said is the worst possible answer to it -- the more so because
       --cmd promises to stop the run and exit 1 when a command fails,
       and this one was not failing. */
    if (!isfinite(v)) return -1;
    *out = v;
    return 0;
}

/* Four numbers, or two positions in degrees, as :goto spells one.
 *
 * Returns 0 when `rest` is a pair of corners and -1 when it is anything else
 * -- including "on" and "off", which the caller goes on to handle.  Degrees
 * are recognized the way :goto recognizes them, by their hemisphere letters,
 * so what the readout prints can be pasted back in. */
static int corners_of(gty_app *a, const char *rest,
                      double *x0, double *y0, double *x1, double *y1)
{
    char        buf[256];
    const char *tok[8];
    int         n = 0;
    char       *p;

    if (!rest || !*rest) return -1;
    snprintf(buf, sizeof buf, "%s", rest);
    for (p = buf; *p; ) {
        while (*p == ' ' || *p == ',' || *p == '	') *p++ = 0;
        if (!*p) break;
        if (n < 8) tok[n++] = p;
        while (*p && *p != ' ' && *p != ',' && *p != '	') p++;
    }
    if (n != 4) return -1;

    /* Two positions in degrees: "27.3S 147.3E 27.1S 147.6E". */
    {
        char one[128], two[128];
        double lon, lat;

        snprintf(one, sizeof one, "%s %s", tok[0], tok[1]);
        snprintf(two, sizeof two, "%s %s", tok[2], tok[3]);
        if (gty_proj_parse_lonlat(one, &lon, &lat) == 0) {
            if (gty_proj_from_lonlat(&a->proj, lon, lat, x0, y0) != 0)
                return -1;
            if (gty_proj_parse_lonlat(two, &lon, &lat) != 0 ||
                gty_proj_from_lonlat(&a->proj, lon, lat, x1, y1) != 0)
                return -1;
            return 0;
        }
    }
    if (parse_double(tok[0], x0) != 0 || parse_double(tok[1], y0) != 0 ||
        parse_double(tok[2], x1) != 0 || parse_double(tok[3], y1) != 0)
        return -1;
    return 0;
}


/* One or two numbers from a command's argument, neither of them a NaN
   nor an infinity.  Returns how many were read, or -1 if either is not a
   real number -- which every caller already treats as "say the usage and
   stop", because that is what it does with a count of zero.

   sscanf reads "nan" and "inf" exactly as strtod does, so these three
   sites went round parse_double and its refusal.  `:frame rot nan` turned
   the local grid through an angle that is not one, and every coordinate
   read off it afterward was a NaN. */
static int parse_pair(const char *s, double *x, double *y)
{
    int got = sscanf(s, "%lf %lf", x, y);

    if ((got >= 1 && !isfinite(*x)) || (got >= 2 && !isfinite(*y)))
        return -1;
    return got;
}

/* Shows every topic that mentions the word, or says that none do.
 *
   Reached two ways: `:h! WORD` asks for it outright, and `:h WORD` falls
   through to it when WORD is not the name of a topic.  That second path is
   the one that matters -- the reader has a word for what they want to do
   and not the name this program filed it under, so "no help for color"
   was a dead end in front of a topic called `display` that is about
   nothing else. */
static int help_search(gty_app *a, const char *word)
{
    gty_buf probe;
    int    found;

    memset(&probe, 0, sizeof probe);
    found = gty_help_search(&probe, word);
    gty_buf_free(&probe);
    if (found <= 0) return -1;

    snprintf(a->help_find, sizeof a->help_find, "%s", word);
    a->help_kind = GTY_HELP_SEARCH;
    a->help_which = NULL;
    a->help_top = 0;
    render_help(a);
    panel_home(a);
    a->panel = GTY_PANEL_HELP;
    a->dirty = 1;
    a->status[0] = 0;
    return 0;
}

static int open_help(gty_app *a, const char *topic)
{
    const char *amb[12];
    int         namb = 0;

    a->help_top = 0;
    a->help_which = NULL;
    a->help_kind = GTY_HELP_INDEX;

    if (!*topic) {
        /* the index */
    } else {
        const gty_help_topic *t = gty_help_resolve(topic, amb, &namb, 12);

        if (!t) {
            if (namb > 0) {
                /* Ambiguous is not unknown.  "no help for t" about a prefix
                   that matches two topics reads as "t is not a topic" when
                   the truth is "t is two of them", and costs a second guess.
                   The sentence is composed in help.c so that this and the
                   command line cannot say it differently again. */
                char line[160];
                gty_help_ambiguity(line, (int)sizeof line, topic, amb, namb);
                status(a, "%s", line);
            } else {
                /* Not the name of a topic, so try it as a word before
                   giving up.  A reader who typed something this manual
                   does not file under that name has still said what they
                   are after, and until this fell through, `:h color` was
                   a dead end in front of a topic about nothing else.
                 *
                   Only the near miss is named.  Listing every topic ran
                   the line past the width it is read in, and the index is
                   one keystroke away and better laid out than a sentence
                   can be. */
                const char *near;

                if (help_search(a, topic) == 0) return 0;
                near = gty_help_nearest(topic);
                if (near)
                    status(a, "no help for %s -- did you mean %s?",
                           topic, near);
                else
                    status(a, "no help for %s   (:h for the index)", topic);
            }
            return -1;
        }
        a->help_which = t;
        a->help_kind = GTY_HELP_TOPIC;
    }

    render_help(a);
    panel_home(a);
    a->panel = GTY_PANEL_HELP;
    a->dirty = 1;
    a->status[0] = 0;
    return 0;
}

static void handle_char(gty_app *a, int ch, int mods);
static void enter_cmdline(gty_app *a);
static void do_undo(gty_app *a);
static void do_redo(gty_app *a);
static void handle_event(gty_app *a, const gty_input_event *ev);
/* Defined beside the automatic backend choice, because it is the same
   evidence read the other way round. */
static void warn_if_backend_is_blind(gty_app *a);
static int  terminal_is_wt(void);

/* Turns the escapes a key string may carry into the bytes they stand for.
 *
 * A key sequence has to survive a shell, a command line and a C string, none
 * of which can carry an Escape byte.  \e \r \n \t and \\ cover what is typed
 * by hand; \xNN covers the rest, which is how a control key is written --
 * Ctrl-F is \x06.  Returns the number of bytes produced. */
static int unescape_keys(const char *src, char *out, int outsz)
{
    int n = 0;

    while (*src && n < outsz) {
        if (*src != '\\') { out[n++] = *src++; continue; }
        src++;
        switch (*src) {
        case 'e':  out[n++] = 0x1b; src++; break;
        case 'r':  out[n++] = '\r'; src++; break;
        case 'n':  out[n++] = '\n'; src++; break;
        case 't':  out[n++] = '\t'; src++; break;
        case '\\': out[n++] = '\\'; src++; break;
        case 'x': {
            int v = 0, k = 0;
            src++;
            while (k < 2 && isxdigit((unsigned char)*src)) {
                int d = *src;
                d = d <= '9' ? d - '0' : (d | 32) - 'a' + 10;
                v = v * 16 + d;
                src++;
                k++;
            }
            if (k) out[n++] = (char)v;
            break;
        }
        case 0:    out[n++] = '\\'; break;
        default:   out[n++] = *src++; break;   /* \q is q */
        }
    }
    return n;
}

/* Runs a key sequence as though it had been typed.
 *
 * Through its own parser rather than the application's: the application's is
 * mid-parse whenever this is reached -- the Enter that submitted the command
 * came out of it -- and handing it more bytes would interleave two sequences.
 *
 * This is the join between the two halves of the vocabulary.  Every key has a
 * command, and this gives every command the keys, so neither is the poor
 * relation of the other and a script can reach all of it. */
static void run_keys(gty_app *a, const char *keys)
{
    gty_input       in;
    gty_input_event ev;
    char           bytes[512];
    int            n;

    /* :normal that runs a :normal that runs a :normal is a loop written by
       accident rather than a use anybody has.  Two deep is enough for a
       command that calls one. */
    if (a->normal_depth >= 2) {
        status(a, "normal: nested too deep");
        return;
    }
    a->normal_depth++;

    n = unescape_keys(keys, bytes, (int)sizeof bytes);
    gty_input_init(&in);
    gty_input_feed(&in, bytes, n);
    while (gty_input_next(&in, &ev)) handle_event(a, &ev);
    /* A sequence ending in a bare Escape needs the pause to resolve, and
       there is no pause here -- so supply the end of one. */
    if (gty_input_timeout(&in, &ev)) handle_event(a, &ev);

    /* Whatever it started, it finishes.  A sequence that leaves a half-typed
       command line, a pending mark or a dangling count would hand that state
       to whoever called it, and the caller did not type it.  vim's :normal
       aborts an incomplete command the same way and for the same reason. */
    a->cmd_mode = 0;
    a->cmdlen = 0;
    a->cmdline[0] = 0;
    a->pending_op = 0;
    a->count = 0;

    a->normal_depth--;
}

/* Where a bar splits one line into two commands, or NULL.
 *
 * vim's rule, including the exception: `:normal` takes the rest of the line
 * whatever is in it, because its argument is keys and a bar could be one.  A
 * literal bar elsewhere is written `\|`. */
static const char *bar_split(const char *line)
{
    const gty_cmd_doc *cd;
    char  verb[32];
    size_t n = 0;
    const char *p;

    while (*line == ' ' || *line == ':') line++;
    while (line[n] && line[n] != ' ' && n < sizeof verb - 1) {
        verb[n] = line[n];
        n++;
    }
    verb[n] = 0;
    cd = gty_cmd_resolve(verb, NULL, NULL, 0);
    if (cd && strcmp(cd->name, "normal") == 0) return NULL;

    for (p = line; *p; p++) {
        if (*p == '\\' && p[1]) { p++; continue; }
        if (*p == '|') return p;
    }
    return NULL;
}

/* Removes the backslashes that were protecting bars. */
static void unescape_bars(char *s)
{
    char *w = s;
    while (*s) {
        if (*s == '\\' && s[1] == '|') s++;
        *w++ = *s++;
    }
    *w = 0;
}

/* The compass point a bearing falls in, for the message that confirms it.
   "az 315" is a number; "az 315 (northwest)" is the thing the user meant, and
   it is how a wrapped or mistyped bearing gets noticed. */
static const char *compass_name(double az)
{
    static const char *const N[] = {"north", "northeast", "east", "southeast",
                                    "south", "southwest", "west", "northwest"};
    int i = (int)((az + 22.5) / 45.0) & 7;
    return N[i];
}

/* What the shading is, said the same way wherever it is switched.
 *
 * Three callers -- the key, the command and the startup option -- and the
 * sentence has to carry the exaggeration, because unless the user named one
 * the program chose it and a chosen number nobody sees is a picture nobody
 * can check.  The number is only known after a frame has measured it, so a
 * session that has not drawn yet says what it will do rather than inventing
 * a figure. */
static void shade_status(gty_app *a)
{
    if (!a->shade) { status(a, "hillshade off"); return; }
    /* On, and not drawn, is the case worth saying out loud: turning it on
       under a picture composed from several datasets otherwise looks like a
       key that did nothing. */
    if (!shade_applies(a)) {
        status(a, "hillshade is on but not drawn %s -- it needs one dataset",
               a->ternary ? "under a ternary image"
             : a->stack   ? "under stacked layers"
                          : "across a swipe");
        return;
    }
    /* Short because it has to fit the window it is read in.  This said
       "blended into the colors ... z measured from what is on screen" and
       assembled to 126 columns against a limit of 78 -- the format string is
       fifty characters and the three substitutions are the rest, which is
       why tools\msgcheck.py passed it every time: it measures the literal
       with the specifiers left in place and reports a lower bound.  The
       explanations moved to :h hillshade, which the line already names. */
    status(a, "hillshade %s, light %s at %.0f deg, z %s   (:h hillshade)",
           a->shade == GTY_SHADE_GRAY ? "gray" : "blended",
           compass_name(a->shade_az), a->shade_alt,
           a->shade_z > 0.0 ? "as told" : "measured");
}

/* A grid spacing nobody had to choose, from the ground the view covers.
 *
 * The same reasoning as the contour interval next door: the number that
 * makes a readable grid depends on how far across the window is, which is
 * what the user has just changed by zooming.  Rounded to one, two or five
 * times a power of ten, because a grid every 637 meters is a grid nobody can
 * count along. */
static void grid_default(gty_app *a)
{
    double across = gty_gt_pixel_width(&a->raster->gt) * a->view.scale
                  * a->view.w;

    a->grid_dx = gty_nice_step(across, 8);
    a->grid_dy = 0.0;
    if (!(a->grid_dx > 0.0)) a->grid_dx = 1.0;
    a->grid_label = 1;
}

/* The second word of a command that has settings: `contour base 40`,
   `grid spacing 100`, `hillshade az 315`.  When it is one of the
   space-separated `names`, copies it into `what` and returns what follows
   it, spaces trimmed.  NULL when it is not, which sends the caller on to
   the command's other forms.
 *
   Four commands spelled this out with a sscanf, a strlen and a loop each,
   and one of the four measured its argument from the length of the wrong
   string -- a bug that reached a release.  A whole word is matched, not a
   prefix, so `rot` cannot be answered by a table that offers `rotate`. */
static const char *subverb(const char *rest, const char *names,
                           char *what, int whatsz)
{
    const char *p;
    int         n = 0;

    while (rest[n] && rest[n] != ' ') n++;
    if (n == 0 || n >= whatsz) return NULL;
    memcpy(what, rest, (size_t)n);
    what[n] = 0;

    for (p = names; (p = strstr(p, what)) != NULL; p += n)
        if ((p == names || p[-1] == ' ') && (p[n] == 0 || p[n] == ' '))
            break;
    if (!p) return NULL;

    rest += n;
    while (*rest == ' ') rest++;
    return rest;
}

/* What a switch should become.
 *
 * Returns what was asked for, or -1 for anything else -- which three of
 * the callers read as "not that form, try the next one" rather than as an
 * error: :swipe goes on to read a fraction, :contour and :grid a spacing.
 * Nine copies of the same four-line ladder stood here before it, each
 * naming its own field twice on the way past.
 *
 * Bare turns it on, `on` and `off` say it outright, and a `?` on the
 * command asks instead of telling -- vim's `:set number` / `:set
 * nonumber` / `:set number?`.  The `no` prefix arrives as "off" from the
 * dispatcher, so there is nothing to do for it.
 *
 * Bare used to flip, and that was the one part of the grammar borrowed
 * wrongly.  `:set number` twice in vim leaves the number column on; it
 * does not turn it off again.  A command that means something different
 * the second time it is typed cannot be repeated safely, cannot be put in
 * a session file or a --cmd without knowing what came before it, and
 * cannot be recovered from by typing it again -- which is exactly what
 * somebody does when they are not sure whether the first one landed.
 * Toggling is what a key is for: b, i and d still flip, because a
 * keystroke is cheap to undo by pressing it again.
 *
 * Takes the app because a question is answered from state the caller has
 * and the dispatcher does not: this records the value so the one message
 * can be written in one place rather than in fourteen. */
static int on_off(gty_app *a, const char *rest, int now)
{
    if (a->cmd_query) {
        a->cmd_query_seen = 1;
        a->cmd_query_value = now;
        return now;                        /* asked, so nothing changes */
    }
    if (!*rest)                   return 1;
    if (strcmp(rest, "on") == 0)  return 1;
    if (strcmp(rest, "off") == 0) return 0;
    return -1;
}

/* The first three bands of the one file open, as three datasets.
 *
 * Opened again rather than read three ways from one: a band belongs to its
 * dataset (:h datasets), each has its own cache and its own color range, and
 * everything that composes three channels already knows how to be handed
 * three datasets.  The cost is two more sets of headers.
 *
 * A file of bytes is taken at 0 to 255 on every channel, not stretched to
 * what each band happens to contain.  Bytes in three bands are a picture
 * somebody already made -- an aerial photograph, a satellite's true-color
 * product -- and stretching each channel to its own extremes changes its
 * colors: a scene with no deep blue in it would be given some. */
static int rgb_from_bands(gty_app *a)
{
    char line[sizeof a->raster->path + 8];
    char path[sizeof a->raster->path];
    int  i;

    snprintf(path, sizeof path, "%s", a->raster->path);
    for (i = 1; i < 3; i++) {
        snprintf(line, sizeof line, "open %s", path);
        if (gty_app_command(a, line) != 0) return -1;
        snprintf(line, sizeof line, "band %d", i + 1);
        if (gty_app_command(a, line) != 0) return -1;
    }
    if (gty_app_command(a, "ds 1") != 0) return -1;
    if (gty_app_command(a, "band 1") != 0) return -1;
    if (strcmp(a->raster->dtname, "uint8") == 0) {
        save_dataset(a);
        for (i = 0; i < 3; i++) { a->ds[i].vmin = 0; a->ds[i].vmax = 255; }
        load_dataset(a);
    }
    return 0;
}

static const char *drawn_not_sampled(const gty_app *a, const int *ix, int n)
{
    int i;

    for (i = 0; i < n; i++)
        if (a->ds[ix[i]].raster && gty_raster_vector(a->ds[ix[i]].raster))
            return a->ds[ix[i]].raster->name;
    return NULL;
}

/* An overlay that samples a grid, asked of a survey drawn from readings.
 *
 * :diff and :ternary already refuse this and say why -- "a difference
 * samples a grid; %s is readings -- try :swipe" -- because a dataset drawn
 * from its readings has no tiles to sample.  Contours trace a sampled grid
 * and shading differentiates one, so both have that same requirement, and
 * neither said so: they confirmed the setting and drew nothing.
 *
 * Worse for contours, which have a render-time report and gave the wrong
 * reason with it -- "the view is too far out to place them -- zoom in".
 * Measured on 22103_spec_a1.csv, 291,433 readings: at 1:44 that sentence
 * appears, and at 8:1 it stops appearing and there are still no contours.
 * Advice that removes the complaint and changes nothing is worse than
 * silence, because it looks like progress.
 *
 * No in-program alternative to name, unlike :diff and :ternary, so the
 * message names the tool that would make a grid.  AGENTS.md: geotty's part is
 * to name the command, not to run it.
 *
 * `what` is the whole subject and verb -- "contours sample", "shading
 * samples" -- because the two do not agree in number and a shared "%s
 * sample a grid" reads wrong for one of them whichever way it is written.
 *
 * Returns non-zero when the command should refuse, with the reason said. */
static int needs_a_grid(gty_app *a, const char *what)
{
    const char *v = drawn_not_sampled(a, &a->cur, 1);

    if (!v) return 0;
    status(a, "%s a grid; %s is readings -- gdal_grid makes one",
           what, v);
    return 1;
}

/* The overlays: contours, the grid, and the frame the grid is drawn on --
   lines drawn over the picture rather than instead of it.
 *
   Four commands rather than one, because they are four ideas: what the data
   does, where the ground is, what system the ground is measured in, and
   where the light is.  A frame outlives the grid that made somebody set it
   -- it is what the readout will report in as well -- and burying it inside
   :grid would have made that the wrong shape later.
 *
   And four functions, which they were not: one 308-line body meant :grid
   began eighty lines into the middle of :contour.  They shared their subject
   and nothing else.  Each answers to its own name and returns 1 to anything
   else, the way every group in GROUPS does. */
static int cmd_contour(gty_app *a, const char *verb, const char *rest)
{
    char        what[16] = {0};
    const char *arg;
    double      v;
    int         want;

    if (strcmp(verb, "contour") != 0) return 1;

    /* `off` and the `?` query are safe on any dataset -- one stops drawing
       and the other only reports -- so a session or a --cmd can turn an
       overlay off without knowing what is open.  Every other form would
       leave contours on. */
    if (!a->cmd_query && strcmp(rest, "off") != 0 &&
        needs_a_grid(a, "contours sample"))
        return -1;

    want = on_off(a, rest, a->contour);
    if (want >= 0) {
        a->contour = want;
        a->dirty = 1;
        /* The interval as well, and not only for the bare `:contour` that a
           block of its own used to read here.  "contour on" by itself leaves
           somebody who then sees no lines with nothing to go on, and the
           usual reason to see none is an interval wider than the range in
           view. */
        if (a->contour)
            status(a, "contour on, every %g   (:contour N sets it)",
                   contour_interval(a));
        else
            status(a, "contour off");
        return 0;
    }
    arg = subverb(rest, "interval base index auto", what, sizeof what);
    /* A bare number is the interval, which is the setting anybody
       reaches for first and the one worth spelling shortest.  It enters
       the block below rather than sitting beside it: as its own block it
       was a second copy of the check and of both of its messages. */
    if (!arg && parse_double(rest, &v) == 0) {
        memcpy(what, "interval", sizeof "interval");
        arg = rest;
    }
    if (arg) {
        if (strcmp(what, "auto") == 0) {
            a->contour_interval = 0.0;      /* choose one per view */
            /* On, like every other way of setting the interval.  This
               returned before the line at the end of this block that
               does it, so `contour auto` was the one setting that
               arranged the lines and did not show them -- while
               answering with a number, which reads as success. */
            if (!a->contour) a->contour = 1;
                a->dirty = 1;
            status(a, "contour interval auto -- %g here",
                   contour_interval(a));
            return 0;
        }
        if (parse_double(arg, &v) != 0) {
            status(a, "usage: contour %s N", what);
            return -1;
        }
        if (strcmp(what, "interval") == 0) {
            if (!(v > 0.0)) {
                status(a, "a contour interval is a positive step "
                          "between levels; contour auto chooses one");
                return -1;
            }
            a->contour_interval = v;
            status(a, "contour every %g", v);
        } else if (strcmp(what, "base") == 0) {
            a->contour_base = v;
            status(a, "contour base %g -- levels at %g, %g, %g", v, v,
                   v + contour_interval(a), v + 2 * contour_interval(a));
        } else {
            if (v < 0.0) v = 0.0;
            a->contour_index = (int)v;
            if (a->contour_index > 1)
                status(a, "every %dth contour heavier",
                       a->contour_index);
            else
                status(a, "contours all the same weight");
        }
        if (!a->contour) a->contour = 1;
        a->dirty = 1;
        return 0;
    }
    status(a, "contour [on|off|N|auto], or contour "
              "interval/base/index N  (:h contour)");
    return -1;
}

static int cmd_grid(gty_app *a, const char *verb, const char *rest)
{
    char        what[16] = {0};
    const char *arg;
    double      v, v2;
    int         got, want;

    if (strcmp(verb, "grid") != 0) return 1;

    want = on_off(a, rest, a->grid);
    if (want >= 0) {
        a->grid = want;
        if (a->grid && !(a->grid_dx > 0.0)) grid_default(a);
        a->dirty = 1;
        if (a->grid) status(a, "grid on, every %g", a->grid_dx);
        else         status(a, "grid off");
        return 0;
    }
    {
        /* The one sub-setting the switch grammar did not reach.  `on_off`
           was written for top-level verbs, so this went on flipping after
           every other switch had stopped -- and the session file had to
           write the bare word to mean "off", which is the only way a
           toggle can express a state.  A file the manual invites people
           to edit by hand said `grid labels` and turned them off.

           `?` is deliberately not offered.  The parser takes a trailing
           `?` off the verb, so `:grid?` is a question and `:grid labels?`
           leaves the mark inside the argument; asking about a sub-setting
           is a separate grammar and nothing has asked for it. */
        const char *larg = subverb(rest, "labels", what, sizeof what);

        if (larg) {
            int lwant = on_off(a, larg, a->grid_label);

            if (lwant < 0) {
                status(a, "usage: grid labels [on|off]");
                return -1;
            }
            a->grid_label = lwant;
            a->dirty = 1;

            /* Says so when there is no grid to label.  This is the only
               grid setting that does not turn the grid on -- the others
               set where the lines go, and wanting lines somewhere plainly
               means wanting lines, while labels are a property of a grid
               rather than a reason to have one.  But a confident "grid
               labels on" followed by no change on screen is how somebody
               concludes the setting is broken, so the answer names the
               reason instead. */
            if (a->grid)
                status(a, "grid labels %s",
                       a->grid_label ? "on" : "off");
            else
                status(a, "grid labels %s -- and the grid is off  (:grid)",
                       a->grid_label ? "on" : "off");
            return 0;
        }
    }
    arg = subverb(rest, "spacing origin", what, sizeof what);
    if (!arg && parse_double(rest, &v) == 0) {     /* a bare N is spacing */
        memcpy(what, "spacing", sizeof "spacing");
        arg = rest;
    }
    if (arg) {
        got = parse_pair(arg, &v, &v2);
        if (got < 1) {
            status(a, "usage: grid %s X [Y]", what);
            return -1;
        }
        if (strcmp(what, "spacing") == 0) {
            /* `got`, not the `n` this used to name: that one is
               the length of the verb, so the second half was
               never reached and :grid spacing 100 -5 was taken.
               Found by trying to move this block into a function
               of its own, where it would not compile. */
            if (!(v > 0.0) || (got == 2 && !(v2 > 0.0))) {
                status(a, "a grid spacing is a positive distance "
                          "between lines");
                return -1;
            }
            a->grid_dx = v;
            /* One number means a square grid, which is what a survey
               grid usually is; two mean lines and stations apart. */
            a->grid_dy = (got == 2) ? v2 : 0.0;
            /* Two calls rather than one printf with three conditional
               arguments.  That one ended in a `%.*g` given a precision
               of zero for the one-number form -- and a precision of zero
               for %g means one significant digit, not none, so
               `grid spacing 100` answered "grid every 1000". */
            if (got == 2) status(a, "grid every %g by %g", v, v2);
            else          status(a, "grid every %g", v);
        } else {
            a->grid_ox = v;
            a->grid_oy = (got == 2) ? v2 : v;
            status(a, "grid through %g %g", a->grid_ox, a->grid_oy);
        }
        a->grid = 1;
        a->dirty = 1;
        return 0;
    }
    status(a, "grid [on|off|N|labels [on|off]], or grid "
              "spacing/origin X [Y]   (:h grid)");
    return -1;
}

/* Negative zero is not a bearing.
 *
 * -0.0 == 0.0 is true, which is what makes this the test; adding 0.0 to it
 * does not clear the sign, and %g prints it as "-0".  `:frame rot 0`
 * answered "grid north bearing -0" and `:frame bearing 0` answered "frame
 * turned -0", both from negating an angle that was zero. */
static double no_minus_zero(double x)
{
    return x == 0.0 ? 0.0 : x;
}

static int cmd_frame(gty_app *a, const char *verb, const char *rest)
{
    char        what[16] = {0};
    const char *arg;
    double      v, v2;

    if (strcmp(verb, "frame") != 0) return 1;

    if (!*rest) {
        if (!a->frame.on) {
            status(a, "no local frame -- coordinates are the file's own "
                      "(:h grid)");
        } else {
            status(a, "frame origin %.10g %.10g, turned %g   "
                      "(grid north %g)",
                   a->frame.x0, a->frame.y0, no_minus_zero(a->frame.rot),
                   no_minus_zero(-a->frame.rot));
        }
        return 0;
    }
    if (strcmp(rest, "off") == 0) {
        gty_frame_none(&a->frame);
        a->dirty = 1;
        status(a, "frame off -- the file's own coordinates");
        return 0;
    }
    arg = subverb(rest, "origin rot bearing", what, sizeof what);
    if (arg) {
        int got = parse_pair(arg, &v, &v2);

        if (got < 1) {
            status(a, "usage: frame %s %s", what,
                   strcmp(what, "origin") == 0 ? "X Y" : "DEGREES");
            return -1;
        }
        if (strcmp(what, "origin") == 0) {
            if (got < 2) {
                status(a, "frame origin wants both: frame origin X Y");
                return -1;
            }
            gty_frame_set(&a->frame, v, v2, a->frame.rot);
            status(a, "frame origin %.10g %.10g", v, v2);
        } else if (strcmp(what, "rot") == 0) {
            gty_frame_set(&a->frame, a->frame.x0, a->frame.y0, v);
            status(a, "frame turned %g   (grid north bearing %g)",
                   no_minus_zero(a->frame.rot),
                   no_minus_zero(-a->frame.rot));
        } else {
            gty_frame_set_bearing(&a->frame, a->frame.x0, a->frame.y0, v);
            status(a, "grid north bearing %g   (frame turned %g)",
                   no_minus_zero(v), no_minus_zero(a->frame.rot));
        }
        a->dirty = 1;
        return 0;
    }
    status(a, "frame [off], frame origin X Y, or frame rot/bearing "
              "DEGREES  (:h grid)");
    return -1;
}

static int cmd_hillshade(gty_app *a, const char *verb, const char *rest)
{
    char        what[16] = {0};
    const char *arg;
    double      v;

    if (strcmp(verb, "hillshade") != 0) return 1;

    /* Same rule and the same two exemptions as :contour above. */
    if (!a->cmd_query && strcmp(rest, "off") != 0 &&
        needs_a_grid(a, "shading samples"))
        return -1;

    /* One command with a handful of settings rather than four commands.
       They are only ever used together -- turning the shading on and then
       deciding the light -- and four verbs would spend four abbreviations
       on one feature. */
    arg = subverb(rest, "az alt z", what, sizeof what);
    if (arg) {
        if (strcmp(what, "z") == 0 && strcmp(arg, "auto") == 0) {
            a->shade_z = 0.0;
            a->shade_z_used = 0.0;      /* measure it again */
            a->dirty = 1;
            status(a, "hillshade z auto");
            return 0;
        }
        if (parse_double(arg, &v) != 0) {
            status(a, "usage: hillshade %s N%s", what,
                   strcmp(what, "z") == 0 ? "   (or auto)" : "   (degrees)");
            return -1;
        }
        if (strcmp(what, "az") == 0) {
            /* Wrapped rather than refused: 360 and -45 are both things
               somebody means, and a compass has no ends. */
            v = fmod(v, 360.0);
            if (v < 0.0) v += 360.0;
            a->shade_az = v;
            status(a, "hillshade az %.0f   (%s)", v, compass_name(v));
        } else if (strcmp(what, "alt") == 0) {
            if (v < 0.0 || v > 90.0) {
                status(a, "hillshade alt is degrees above the horizon, "
                          "0 to 90");
                return -1;
            }
            a->shade_alt = v;
            status(a, "hillshade alt %.0f", v);
        } else {
            if (!(v > 0.0)) {
                status(a, "hillshade z must be positive; "
                          "hillshade z auto measures one");
                return -1;
            }
            a->shade_z = v;
            status(a, "hillshade z %g", v);
        }
        if (!a->shade) a->shade = GTY_SHADE_BLEND;
        a->dirty = 1;
        return 0;
    }

    if (strcmp(rest, "off") == 0)        a->shade = GTY_SHADE_OFF;
    else if (strcmp(rest, "grey") == 0 ||
             strcmp(rest, "gray") == 0)  a->shade = GTY_SHADE_GRAY;
    else if (strcmp(rest, "on") == 0)    a->shade = GTY_SHADE_BLEND;
    else if (!*rest)
        /* The key spelled out: `s` cycles three states and the topic says
           the bare command is the same three, so it is.  It used to toggle
           off and lit color only, which made the manual a liar about the
           long form of exactly the key it points at. */
        a->shade = a->shade == GTY_SHADE_OFF   ? GTY_SHADE_BLEND
                 : a->shade == GTY_SHADE_BLEND ? GTY_SHADE_GRAY
                                              : GTY_SHADE_OFF;
    else {
        status(a, "hillshade on | off | gray | az DEG | alt DEG | z N");
        return -1;
    }
    a->dirty = 1;
    shade_status(a);
    return 0;
}

/* The open datasets: which one is shown, how many, and how two of them
   are compared.
 *
   Lifted out of gty_app_command, which had grown to 1,211 lines in
   one chain.  Returns 0 or -1 as that function does, and 1 for a
   verb that is none of these, which sends the caller on down the
   chain.  The runs are contiguous and in their original order, so
   this moved code rather than rearranging it. */
/* One line naming where you are among the buffers, said by every command
   and key that moves between them. */
static void buffer_status(gty_app *a)
{
    status(a, "buffer %d/%d  %s%s%s", a->curbuf + 1, a->nbufs,
           a->session_path[0] ? a->session_path : a->raster->name,
           a->crs[0] ? "  " : "", a->crs[0] ? a->crs : "");
}

/* Buffers: whole workspaces, vim's model held to this program's rules --
   a buffer is a session alive, so opening, switching, listing and closing
   are all statements about sessions.  The machinery is buffer.c's; the
   words are said here.
 *
   Returns 0 or -1 as gty_app_command does, and 1 for a verb that is none
   of these. */
static int ascii_lower_c(char c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

/* Which of `n` names this word picks, counting from one, or 0.
 *
 * Exact first, then a unique substring.  That is vim's rule for :b and the
 * useful one wherever the names are filenames: what tells two surveys apart
 * is usually in the middle rather than at the front, so eagle_rad_equiv_u
 * and eagle_rad_equiv_th are told apart by "u" and "th" and by nothing a
 * prefix can reach.  Exact wins outright, or a name that another contains
 * could not be picked at all -- base against filtered_base.
 *
 * Ambiguity is reported rather than resolved: `*ambig` is how many matched
 * when more than one did, so the caller can say so instead of choosing.
 *
 * One rule for the three commands that pick one of several -- :band, :ds and
 * :buffer -- because they are one idea, and because two rules would be two
 * things to learn.  :band was written with a prefix rule first and every
 * example in its topic survives the change; what the substring adds is
 * `:band mag` naming the five channels of a magnetic survey that have mag
 * in them, where a prefix found none of them. */
typedef const char *(*name_at)(const void *of, int i);

static int pick_by_name(name_at name_of, const void *of, int n,
                        const char *word, int *ambig)
{
    int i, hit = 0, found = 0;

    *ambig = 0;
    if (!word || !*word) return 0;

    for (i = 0; i < n; i++) {
        const char *p = name_of(of, i), *q = word;

        if (!p) continue;
        while (*p && *q && ascii_lower_c(*p) == ascii_lower_c(*q)) { p++; q++; }
        if (!*p && !*q) return i + 1;
    }
    for (i = 0; i < n; i++) {
        const char *nm = name_of(of, i);
        size_t      k, wl = strlen(word), nl;

        if (!nm) continue;
        nl = strlen(nm);
        if (wl > nl) continue;
        for (k = 0; k + wl <= nl; k++) {
            size_t j = 0;
            while (j < wl && ascii_lower_c(nm[k + j]) ==
                             ascii_lower_c(word[j])) j++;
            if (j == wl) { hit = i + 1; found++; break; }
        }
    }
    if (found > 1) { *ambig = found; return 0; }
    return hit;
}

/* Asked for rather than copied into an array: a raster's bands have no
   fixed count -- this survey has 24 and a spectrometer file 31 -- and a
   cap chosen here to size one would be a limit nobody had measured. */
static const char *band_name_at(const void *of, int i)
{
    return gty_raster_band_name((const gty_raster *)of, i);
}

/* What :ls calls a buffer: the session it was written to, or the first
   dataset in it.  Matched against the same string the list shows, because a
   name somebody can see is the only one they can type. */
static const char *buffer_name_at(const void *of, int i)
{
    const gty_app *a = (const gty_app *)of;

    if (i < 0 || i >= GTY_MAX_BUFFERS || !a->bufs[i].used) return NULL;
    if (i == a->curbuf)
        return a->session_path[0] ? a->session_path
             : a->raster           ? a->raster->name : NULL;
    if (a->bufs[i].session_path[0]) return a->bufs[i].session_path;
    return a->bufs[i].nds > 0 && a->bufs[i].ds[0].raster
             ? a->bufs[i].ds[0].raster->name : NULL;
}

static const char *dataset_name_at(const void *of, int i)
{
    const gty_app *a = (const gty_app *)of;
    return a->ds[i].raster ? a->ds[i].raster->name : NULL;
}

/* The channel called this, counting from one, or 0.  See pick_by_name. */
static int band_by_name(const gty_raster *r, const char *name, int *ambig)
{
    return pick_by_name(band_name_at, r, r->nbands, name, ambig);
}

static int cmd_buffers(gty_app *a, const char *verb, const char *rest)
{
    int is_edit = strcmp(verb, "edit") == 0;
    int is_buf  = strcmp(verb, "buffer") == 0;
    int is_ls   = strcmp(verb, "ls") == 0;
    int is_bd   = strcmp(verb, "bdelete") == 0;

    if (!is_edit && !is_buf && !is_ls && !is_bd) return 1;

    /* Mid-replay, the buffer being built is the one these would tear up;
       and before startup finishes there is nothing to switch between. */
    if (!is_ls && (a->buf_busy || !a->bufs)) {
        status(a, "a session line cannot open or switch buffers");
        return -1;
    }

    if (is_edit) {
        char werr[512] = {0};

        if (!*rest) {
            status(a, "usage: edit FILE -- a dataset or a session as a "
                      "new buffer  (:h buffers)");
            return -1;
        }
        if (gty_buffer_open(a, rest, werr, sizeof werr) != 0) {
            status(a, "%s", werr);
            return -1;
        }
        buffer_status(a);
        return 0;
    }
    if (is_buf) {
        int to;

        if (!*rest) {
            buffer_status(a);
            return 0;
        }
        /* vim's alternate, and the mark :ls has always printed for it.
           The list said `#` against a buffer and nothing accepted `#`,
           so the one row that names a shortcut named one you could not
           type; B did it and only B did.  Two spellings of one idea is
           what vim has here, and the list is what teaches the second. */
        if (strcmp(rest, "#") == 0) {
            if (a->altbuf == a->curbuf || !a->bufs[a->altbuf].used) {
                status(a, "no alternate buffer yet   (:ls lists them)");
                return -1;
            }
            to = a->altbuf;
        } else if (strcmp(rest, "next") == 0 || strcmp(rest, "prev") == 0) {
            int step = rest[0] == 'n' ? 1 : GTY_MAX_BUFFERS - 1, i;

            to = a->curbuf;
            for (i = 0; i < GTY_MAX_BUFFERS; i++) {
                to = (to + step) % GTY_MAX_BUFFERS;
                if (to < a->nbufs && a->bufs[to].used) break;
            }
            if (to == a->curbuf) {
                status(a, "only one buffer   (:e FILE opens another)");
                return -1;
            }
        } else {
            double v;

            /* A name, the way vim's :b takes one, and matched against
               what :ls shows -- the session it was written to, or the
               first dataset in it.  The refusal already spoke of names
               and the command took none, which is a sentence promising
               something the command could not do. */
            if (rest[0] < '0' || rest[0] > '9') {
                int amb = 0, pick = pick_by_name(buffer_name_at, a,
                                                 GTY_MAX_BUFFERS, rest, &amb);

                if (!pick) {
                    if (amb)
                        status(a, "\"%s\" is in %d of them -- :bu N, or "
                                  "more of it   (:ls lists them)", rest, amb);
                    else
                        status(a, "no buffer called \"%s\"   (:ls lists "
                                  "them)", rest);
                    return -1;
                }
                to = pick - 1;
            }
            else if (parse_double(rest, &v) != 0 || v != floor(v) || v < 1 ||
                     v > a->nbufs || !a->bufs[(int)v - 1].used) {
                status(a, "no buffer %s   (:ls lists them)", rest);
                return -1;
            }
            else to = (int)v - 1;
        }
        if (to == a->curbuf) {
            status(a, "buffer %d is this one", to + 1);
            return 0;
        }
        gty_buffer_switch(a, to);
        buffer_status(a);
        return 0;
    }
    if (is_bd) {
        if (!a->cmd_bang && gty_session_dirty(a)) {
            status(a, "this buffer has an unwritten session -- "
                      ":w keeps it, :bd! closes");
            return -1;
        }
        if (gty_buffer_close(a) != 0) {
            status(a, "the last buffer -- :q leaves");
            return -1;
        }
        buffer_status(a);
        return 0;
    }

    /* :ls -- the list, in the panel the other lists use. */
    a->help_which = NULL;
    a->help_kind = GTY_HELP_BUFFERS;
    a->help_top = 0;
    render_help(a);
    panel_home(a);
    a->panel = GTY_PANEL_HELP;
    a->dirty = 1;
    return 0;
}

/* Said by the key and by the command, so the two cannot drift.  The
   command used to say nothing at all when it turned the swipe on, and
   what the user saw last was whatever the :diff it displaced had just
   said on its way out. */
static void swipe_status(gty_app *a)
{
    if (a->swipe)
        status(a, "swipe: %s | %s   < > moves the line",
               a->ds[a->cur].raster->name,
               a->ds[swipe_other(a)].raster->name);
    else
        status(a, "swipe off");
}

/* Which of these datasets is drawn rather than sampled, or NULL.
 *
 * Two of the four composites combine samples per pixel and two hand each
 * dataset to its own renderer, and that decides which of them a survey of
 * readings can be part of.  :swipe and :layers draw, so the vector path
 * runs and the flight lines appear.  :ternary and :diff sample, and a
 * vector dataset has nothing to sample -- "no tiles to resample" is
 * already written down a thousand lines above this, for `a`, which
 * measures the readings instead.
 *
 * Asked for anyway, both composed a black screen and wrote "ternary" on
 * the status line, which is the refusal that says nothing draw.c argues
 * against.  Measured on the geodawn spectrometer survey at 1100x900: one
 * channel drawn alone lights 220,286 pixels, the ternary of three of its
 * channels lights 4,557, and those are the scale bar. */

static int cmd_dataset(gty_app *a, const char *verb, const char *rest)
{
    if (strcmp(verb, "swipe") == 0) {
        int want;

        if (a->nds < 2) {
            status(a, "swipe needs two datasets open");
            return -1;
        }
        want = on_off(a, rest, a->swipe);
        if (want < 0) {
            double at;

            if (parse_double(rest, &at) != 0 || at < 0.0 || at > 1.0) {
                status(a, "swipe on | off | FRACTION");
                return -1;
            }
            want = 1;
            a->swipe_at = at;
        }

        /* Exclusive with the other composites -- a swipe and a difference
           are each a statement about exactly two datasets, and a stack is
           all of them -- and cleared only once this knows it is turning
           the swipe on.
         *
           These three lines used to stand above the parse, where they ran
           whatever the argument turned out to be.  `:swipe sideways` threw
           the difference away and then refused, which is a command that
           failed and changed the picture anyway; `:swipe off` threw it
           away for nothing at all, since a difference on screen means the
           swipe was already off and turning it off again is a no-op.  The
           other three composites clear the rest inside their own
           `if (want)` for exactly this reason; this one was the odd one. */
        if (want) {
            if (a->diff)    gty_app_command(a, "diff off");
            if (a->ternary) gty_app_command(a, "ternary off");
            a->stack = 0;
            a->blink = 0;
        }
        a->swipe = want;
        a->dirty = 1;
        swipe_status(a);
        return 0;
    }
    if (strcmp(verb, "blink") == 0) {
        int    want;
        double secs = a->blink ? a->blink / 1000.0 : 0.5;

        if (a->nds < 2) {
            status(a, "blink needs two datasets open");
            return -1;
        }
        want = on_off(a, rest, a->blink != 0);
        if (want < 0) {
            /* Not faster than five changes a second.  A flash is a change
               and a change back, and three of those a second over most of a
               screen is where guidance on photosensitive epilepsy draws the
               line. */
            if (parse_double(rest, &secs) != 0 || secs < 0.2 || secs > 10.0) {
                status(a, "blink on | off | SECONDS, from 0.2 to 10");
                return -1;
            }
            want = 1;
        }
        if (want && !a->blink) {
            if (a->diff)    gty_app_command(a, "diff off");
            if (a->ternary) gty_app_command(a, "ternary off");
            a->stack = 0;
            a->swipe = 0;
        }
        a->blink = want ? (int)(secs * 1000.0 + 0.5) : 0;
        a->blink_side = 0;
        a->blink_ns = gty_time_ns();
        a->dirty = 1;
        if (want)
            status(a, "blink: %.20s | %.20s every %.3g s   f stops",
                   a->ds[a->cur].raster->name,
                   a->ds[swipe_other(a)].raster->name, secs);
        else
            status(a, "blink off");
        return 0;
    }
    if (strcmp(verb, "open") == 0) {
        gty_dataset *d;
        char        oerr[256] = {0};

        if (!*rest) {
            status(a, "usage: open FILE");
            return -1;
        }
        if (a->nds >= GTY_MAX_DATASETS) {
            status(a, "%d datasets are open, which is the limit  (:close)",
                   a->nds);
            return -1;
        }

        d = &a->ds[a->nds];
        memset(d, 0, sizeof *d);
        d->raster = gty_raster_open(rest, oerr, sizeof oerr);
        if (!d->raster) {
            status(a, "%s", oerr[0] ? oerr : "cannot open it");
            return -1;
        }
        /* One system per buffer; see open_datasets, which says why.  No
           names in the message -- the user just typed the path, and with
           it the line ran to 123 columns against the window's 78. */
        if (gty_buffer_admit_crs(a, d->raster) != 0) {
            status(a, "%.14s against this buffer's %.14s -- "
                      ":e opens it in its own", d->raster->crs, a->crs);
            gty_raster_close(d->raster);
            d->raster = NULL;
            return -1;
        }
        /* Before the cache exists, nothing else can be reading this raster. */
        d->cache = gty_cache_create(d->raster, a->cache_bytes, a->workers);
        a->nds++;
        init_slot(a, a->nds - 1);
        stamp_slot(a, a->nds - 1);
        gty_log("open: %s at runtime, now %d datasets", d->raster->name,
               a->nds);

        leave_composites(a);

        /* The undo stacks hold per-dataset settings by position, and the
           positions have just changed meaning.  Undoing across an open
           applied one dataset's colormap to another; structural changes
           were already documented as not undoable, so the stacks go --
           and the event wrapper must not note the stale before-state
           straight back in. */
        a->n_undo = a->n_redo = 0;
        a->undo_skip = 1;

        /* Opening something is a request to look at it. */
        switch_dataset(a, a->nds - 1);
        return 0;
    }
    if (strcmp(verb, "close") == 0) {
        int i, gone;

        if (a->nds < 2) {
            status(a, "%s is the only dataset open; :q quits",
                   a->raster->name);
            return -1;
        }
        gone = a->cur;

        leave_composites(a);
        /* Same reason as :open: the stacks name slots by position. */
        a->n_undo = a->n_redo = 0;
        a->undo_skip = 1;

        gty_cache_destroy(a->ds[gone].cache);
        gty_raster_close(a->ds[gone].raster);
        for (i = gone; i < a->nds - 1; i++) a->ds[i] = a->ds[i + 1];
        memset(&a->ds[a->nds - 1], 0, sizeof a->ds[0]);
        a->nds--;

        /* Whatever took its place, or the last one if it was the last. */
        a->cur = a->altds = gone < a->nds ? gone : a->nds - 1;
        load_dataset(a);
        gty_view_clamp_scale(&a->view, a->raster->width, a->raster->height);
        gty_view_clamp(&a->view, a->raster->width, a->raster->height);
        a->dirty = 1;
        status(a, "%d/%d  %s", a->cur + 1, a->nds, a->raster->name);
        return 0;
    }
    if (strcmp(verb, "next") == 0 || strcmp(verb, "prev") == 0 ||
        strcmp(verb, "ds") == 0) {
        int to;

        /* Bare, it answers -- which is what the manual says a command that
           is not a switch does when asked with no argument, and what
           :cmap, :crs, :cell and :mode all do.  This fell through to the
           bounds check and complained about a number nobody typed:
           "dataset must be between 1 and 2".
         *
           Above the one-dataset refusal, because the question is worth
           answering when there is nothing to switch to; it is setting
           that needs two.  Same wording as :close, which already reports
           where it landed. */
        if (!*rest && strcmp(verb, "ds") == 0) {
            status(a, "%d/%d  %s", a->cur + 1, a->nds, a->raster->name);
            return 0;
        }
        if (a->nds < 2) {
            status(a, "only one dataset is open");
            return -1;
        }
        if (strcmp(verb, "ds") == 0) {
            double v;

            /* vim's alternate, one level down from :bu#.  Two channels of
               one survey are compared by flipping between them, and until
               this existed the flip had a name to type every time -- or
               tab, which walks all of them and is not a flip once three
               are open. */
            if (strcmp(rest, "#") == 0) {
                if (a->altds == a->cur) {
                    status(a, "no alternate dataset yet   (:layers lists "
                              "them)");
                    return -1;
                }
                to = a->altds;
                goto chosen;
            }

            /* A name, like :band and :buffer, and for the same reason: a
               survey is known by what it is called.  Tried before the
               number, because a filename can begin with a digit and a
               number cannot be a filename -- and only when the argument is
               not one, so `ds 2` is still dataset two and not a search for
               "2" in the names. */
            if (rest[0] < '0' || rest[0] > '9') {
                int amb = 0, pick = pick_by_name(dataset_name_at, a, a->nds,
                                                 rest, &amb);

                if (!pick) {
                    if (amb)
                        status(a, "\"%s\" is in %d of the names -- :ds N, "
                                  "or more of it", rest, amb);
                    else
                        status(a, "no dataset called \"%s\"  (:i names "
                                  "this one, tab walks them)", rest);
                    return -1;
                }
                to = pick - 1;
                goto chosen;
            }
            /* Whole numbers only: `ds 2.7` used to show dataset 2, which
               is a command doing most of what was typed -- worse than
               refusing, because the typo goes unnoticed. */
            if (parse_double(rest, &v) != 0 || v < 1 || v > a->nds ||
                v != floor(v)) {
                status(a, "dataset must be between 1 and %d", a->nds);
                return -1;
            }
            to = (int)v - 1;
        } else {
            int step = strcmp(verb, "next") == 0 ? 1 : a->nds - 1;
            to = (a->cur + step) % a->nds;
        }
    chosen:
        if (to == a->cur) return 0;
        switch_dataset(a, to);
        return 0;
    }
    if (strcmp(verb, "diff") == 0) {
        int want;

        if (a->nds < 2) {
            status(a, "a difference needs two datasets open");
            return -1;
        }
        want = on_off(a, rest, a->diff);
        if (want < 0) { status(a, "diff on | off"); return -1; }

        if (want == a->diff) return 0;
        if (want) {
            int ix[2];
            const char *v;

            ix[0] = a->cur;
            ix[1] = swipe_other(a);
            v = drawn_not_sampled(a, ix, 2);
            if (v) {
                status(a, "a difference samples a grid; %s is readings "
                          "-- try :swipe", v);
                return -1;
            }
        }
        if (want) {
            /* The file's own colormap and range go back to its slot, so
               turning the difference off restores them without this having
               to remember anything itself. */
            save_dataset(a);
            a->diff = 1;
            a->swipe = 0;
            a->blink = 0;
            a->ternary = 0;
            a->stack = 0;
            borrow_diff(a);
            status(a, "difference: %s minus %s   (zero is the middle color)",
                   a->ds[a->cur].raster->name,
                   a->ds[swipe_other(a)].raster->name);
        } else {
            a->diff = 0;
            load_dataset(a);
            status(a, "difference off");
        }
        a->dirty = 1;
        return 0;
    }
    return 1;
}

/* The panels that describe the program rather than the data, and the
   log.
 *
   Lifted out of gty_app_command, which had grown to 1,211 lines in
   one chain.  Returns 0 or -1 as that function does, and 1 for a
   verb that is none of these, which sends the caller on down the
   chain.  The runs are contiguous and in their original order, so
   this moved code rather than rearranging it. */
static int cmd_diag(gty_app *a, const char *verb, const char *rest)
{
    if (strcmp(verb, "help") == 0) return open_help(a, rest);
    if (strcmp(verb, "stats") == 0) {
        a->help_which = NULL;
        a->help_kind = GTY_HELP_STATS;
        a->help_top = 0;
        render_help(a);
        panel_home(a);
        a->panel = GTY_PANEL_HELP;
        a->dirty = 1;
        return 0;
    }
    if (strcmp(verb, "messages") == 0) {
        a->help_which = NULL;
        a->help_kind = GTY_HELP_MESSAGES;
        a->help_top = 0;
        render_help(a);
        /* Opened at the end, where the newest messages are, since that is
           what somebody asking to see them is looking for. */
        a->help_top = a->help_lines - (a->term.rows - 1);
        if (a->help_top < 0) a->help_top = 0;
        panel_home(a);
        a->panel = GTY_PANEL_HELP;
        a->dirty = 1;
        return 0;
    }
    if (strcmp(verb, "log") == 0) {
        if (*rest) {
            gty_log_open(rest);
            if (!gty_log_path()) {
                char why[200];

                gty_file_why(rest, why, (int)sizeof why);
                status(a, "cannot write %s: %s", rest, why);
                return -1;
            }
            gty_log("log opened from the command line");
        }
        status(a, gty_log_path() ? "logging to %s"
                                : "not logging%s   (:h logging)",
               gty_log_path() ? gty_log_path() : "");
        return 0;
    }
    return 1;
}

/* `NAME [N]` -- one of a few words, and how many times.  Returns the key
   that does it, or 0 when the word is not one of `names`; `names` is
   NULL-terminated and `keys` runs parallel to it.  `steps` comes back as 1
   when no count was given or the count was not positive.
 *
   :pan and :contrast are the same command with different words, and were the
   same twenty lines each.  Both called sscanf twice -- once to see whether
   anything parsed and once to see whether the count did -- which is not
   needed: sscanf leaves an argument it did not reach alone, so setting the
   default first is enough. */
static int word_key(const char *rest, const char *const *names,
                    const char *keys, int letters, int *steps)
{
    char word[16] = {0};
    int  i;

    *steps = 1;
    if (sscanf(rest, "%15s %d", word, steps) < 1) return 0;
    if (*steps < 1) *steps = 1;
    for (i = 0; names[i]; i++)
        if (strcmp(word, names[i]) == 0) return keys[i];
    /* :pan takes the key itself as well as the word -- `pan l` is `pan
       right` -- and :contrast does not, because [ and ] are not words
       anybody would type after a command name. */
    if (letters && word[0] && !word[1])
        for (i = 0; names[i]; i++)
            if (word[0] == keys[i]) return keys[i];
    return 0;
}

/* "unknown colormap: virdis -- did you mean viridis?", and the backend
   twin.  One function because the two blocks had drifted a word apart
   already, and because the budget arithmetic -- what fits beside the
   echoed name in a status line -- is exactly the kind of expression that
   goes subtly wrong in a second copy. */
static int unknown_name(gty_app *a, const char *kind, const char *typed,
                        const char *const *names, int n, const char *more)
{
    char hint[160], shown[40];

    elide(shown, sizeof shown, typed, 32);
    status(a, "unknown %s: %s%s", kind, shown,
           suggest(hint, sizeof hint, typed, names, n,
                   78 - (int)sizeof "unknown : " - (int)strlen(kind)
                      - (int)strlen(shown), more));
    return -1;
}

/* The color scale: which ramp, and what range of values it spans.
   Not every color command -- :invert flips a ramp and :colors is
   about the terminal rather than the data -- so this is the four that
   decide what a color means.
 *
   Returns 0 or -1 as gty_app_command does, and 1 for a verb that is
   none of these.  Contiguous and in its original order, so this
   moved code rather than rearranging it. */
static int cmd_scale(gty_app *a, const char *verb, const char *rest)
{
    if (strcmp(verb, "cmap") == 0) {
        const gty_colormap *cm;

        /* Bare, it answers like the other setting commands do.  It used to
           fall through to "unknown colormap:" with nothing after the colon,
           which is a complaint about a name nobody typed. */
        if (!*rest) {
            status(a, "cmap %s%s   (:h display)", a->cmap->name,
                   a->invert ? ", inverted" : "");
            return 0;
        }
        if (strcmp(rest, "next") == 0) { handle_char(a, 'c', 0); return 0; }
        if (strcmp(rest, "prev") == 0) { handle_char(a, 'C', 0); return 0; }

        cm = gty_colormap_by_name(rest);
        if (!cm) {
            int nn;
            const char *const *names = cmap_names(&nn);

            return unknown_name(a, "colormap", rest, names, nn,
                                "(:h display)");
        }
        a->cmap = cm;
        a->dirty = 1;
        status(a, "cmap %s", cm->name);
        return 0;
    }
    if (strcmp(verb, "range") == 0) {
        double lo, hi;
        char *sp;

        /* Same rule, same fault: quoting the form at somebody who typed
           nothing is the refusal :ds and :band were fixed of.  The range
           is the one number on screen a script and a person both want
           back, and :auto already reports it in these words. */
        if (!*rest) {
            status(a, "range %.6g .. %.6g   (:range MIN MAX)",
                   a->vmin, a->vmax);
            return 0;
        }
        sp = strchr((char *)rest, ' ');
        if (!sp || parse_double(rest, &lo) != 0 || parse_double(sp + 1, &hi) != 0) {
            status(a, "usage: range MIN MAX");
            return -1;
        }
        if (hi <= lo) {
            status(a, "range: MAX must exceed MIN");
            return -1;
        }
        a->vmin = lo;
        a->vmax = hi;
        a->dirty = 1;
        return 0;
    }
    if (strcmp(verb, "auto") == 0) {
        double plo = a->clip_lo, phi = a->clip_hi;
        char  *sp2;

        /* "auto" uses the configured clip; "auto LO HI" names one, and
           remembers it, since somebody who wants 0 and 100 once usually
           wants them again. */
        if (*rest) {
            sp2 = strchr((char *)rest, ' ');
            if (!sp2 || parse_double(rest, &plo) != 0 ||
                parse_double(sp2 + 1, &phi) != 0 ||
                plo < 0.0 || phi > 100.0 || phi <= plo) {
                status(a, "usage: auto LOW HIGH   (percentiles, 0 to 100)");
                return -1;
            }
            a->clip_lo = plo;
            a->clip_hi = phi;
        }
        auto_range(a, plo, phi);
        a->dirty = 1;
        return 0;
    }
    if (strcmp(verb, "full") == 0) {
        if (a->ternary && a->nds > 2) ternary_full(a);
        else                          set_full_range(a);
        a->dirty = 1;
        return 0;
    }
    if (strcmp(verb, "spread") == 0) {
        const char *const *NAMES = SPREAD_NAMES;
        int i;

        if (!*rest) {
            status(a, "spread %s   (:spread linear | equal | log)",
                   NAMES[a->dist]);
            return 0;
        }
        for (i = 0; i < 3; i++) if (strcmp(rest, NAMES[i]) == 0) break;
        if (i == 3) { status(a, "spread linear | equal | log"); return -1; }

        /* An explicit choice supersedes an equal still waiting for its
           first frame; the equal branch below re-arms it if that is what
           was chosen again. */
        a->equal_pending = 0;

        if (i == GTY_DIST_LINEAR) {
            gty_render_tf_identity(a->tf);
        } else if (i == GTY_DIST_LOG) {
            /* Three decades, which is the span of a radiometric count grid
               and about as far as a ramp can be bent before the top end
               becomes one color. */
            gty_render_tf_log(a->tf, 3.0);
        } else {
            /* From the frame, once, exactly as `a` stretches to what is
               visible and then stays.  Headless, before any frame has been
               sized, there is nothing to equalize and saying so beats
               drawing one flat color. */
            float *vals = NULL;
            int    n = a->img.w * a->img.h, ok = 0;

            if (n > 0) vals = (float *)malloc((size_t)n * sizeof *vals);
            if (vals) {
                gty_render_values(vals, NULL, a->img.w, a->img.h, a->cache,
                                 a->raster, &a->view);
                ok = gty_render_tf_equal(a->tf, vals, n, a->vmin, a->vmax);
                free(vals);
            }
            if (!ok) {
                /* Asked before any frame exists -- a session loading, or a
                   --cmd in an interactive start -- there is nothing to
                   measure *yet*, which is different from nothing to
                   measure: honor it at the first frame instead of
                   quietly staying linear.  With a frame up and nothing
                   visible, refusing is still the honest answer. */
                if (a->img.w * a->img.h == 0) {
                    a->equal_pending = 1;
                    status(a, "spread equal -- measured at the first frame");
                    return 0;
                }
                gty_render_tf_identity(a->tf);
                status(a, "nothing on screen to spread; still %s",
                       NAMES[a->dist]);
                return -1;
            }
        }
        a->dist = (gty_dist)i;
        save_dataset(a);
        a->dirty = 1;
        status(a, "spread %s", NAMES[i]);
        return 0;
    }
    if (strcmp(verb, "invert") == 0) {
        int want = on_off(a, rest, a->invert);

        if (want < 0) { status(a, "invert on | off"); return -1; }
        if (want != a->invert) handle_char(a, 'i', 0);
        return 0;
    }
    if (strcmp(verb, "contrast") == 0) {
        static const char *const NAMES[] = { "narrow", "widen", "down",
                                             "up", 0 };
        int i, steps, key = word_key(rest, NAMES, "[]{}", 0, &steps);

        if (!key) {
            status(a, "usage: contrast narrow|widen|down|up [STEPS]");
            return -1;
        }
        /* Repeats, not a count: these keys have no count prefix, and each
           press moves the range by a fraction of what is left. */
        for (i = 0; i < steps; i++) handle_char(a, key, 0);
        a->dirty = 1;
        return 0;
    }
    return 1;
}

/* Where the view is: framed on the whole dataset, centered somewhere, or
   at a scale.  :pan and :normal are keys forwarded rather than a view
   set, and are further down.
 *
   Returns 0 or -1 as gty_app_command does, and 1 for a verb that is
   none of these.  Contiguous and in its original order, so this
   moved code rather than rearranging it. */
static int cmd_move(gty_app *a, const char *verb, const char *rest)
{
    if (strcmp(verb, "fit") == 0)   { set_jump(a); fit_view(a); after_move(a);
                                      return 0; }
    if (strcmp(verb, "goto") == 0) {
        double x, y, lon, lat;
        char *sp;

        /* Degrees are recognized by their hemisphere letters, which is what
           the readout prints -- so a position read off one screen can be
           pasted into another without a second command for the purpose. */
        if (gty_proj_parse_lonlat(rest, &lon, &lat) == 0) {
            if (gty_proj_from_lonlat(&a->proj, lon, lat, &x, &y) != 0) {
                status(a, "cannot place degrees: %s is not a system this knows",
                       a->raster->crs[0] ? a->raster->crs : "the file's CRS");
                return -1;
            }
            return goto_world(a, x, y);
        }

        sp = strchr((char *)rest, ' ');
        if (!sp) sp = strchr((char *)rest, ',');
        if (!sp || parse_double(rest, &x) != 0 || parse_double(sp + 1, &y) != 0) {
            status(a, "usage: goto X Y  or  goto 27.3S 147.3E");
            return -1;
        }
        return goto_world(a, x, y);
    }
    if (strcmp(verb, "zoom") == 0) {
        double z;
        char   what[16] = {0};
        int    steps = 1;

        /* The switch topic names :zoom among the five commands that say
           what they are when asked with no argument, and it was the one
           of the five that did not -- it quoted its own form instead.
           Spelled the way the status line and the marks panel spell it,
           because a command line that cannot read back what the display
           writes is two languages where the project claims one. */
        if (!*rest) {
            if (a->view.scale > 1.0)
                status(a, "zoom 1:%.3g   (:zoom N:1 | SCALE | in|out [N])",
                       a->view.scale);
            else
                status(a, "zoom %.3g:1   (:zoom N:1 | SCALE | in|out [N])",
                       1.0 / a->view.scale);
            return 0;
        }

        /* "zoom 4" is a scale; "zoom in 4" is four steps.  Both are the
           obvious reading of what was typed, so both work.  One sscanf:
           it leaves `steps` alone when only the word matched, and steps
           starts at 1, which is word_key's trick. */
        if (sscanf(rest, "%15s %d", what, &steps) >= 1 &&
            (strcmp(what, "in") == 0 || strcmp(what, "out") == 0)) {
            a->count = steps > 0 ? steps : 1;
            handle_char(a, what[1] == 'n' ? '=' : '-', 0);
            return 0;
        }
        /* "3:1" as well as "0.3333", because the status line prints the
           first and a command line that cannot read back what the display
           writes is two languages where the project claims one.  It matters
           more than tidiness here: the zooms that draw every sample the same
           height are whole numbers of pixels per sample, which is exactly
           what N:1 says and what 1/N does not -- and 3:1 is a third, which
           nobody types accurately. */
        if (strchr(rest, ':')) {
            double A, B;

            /* A colon commits to the ratio reading.  Falling back to the
               plain number when it does not parse took "3:0" as a scale of
               three, which is a silent answer to a question nobody asked. */
            if (sscanf(rest, "%lf : %lf", &A, &B) != 2 ||
                !isfinite(A) || !isfinite(B) || A <= 0 || B <= 0) {
                status(a, "usage: zoom N:1 or 1:N, with both above zero");
                return -1;
            }
            a->view.scale = B / A;
            after_move(a);
            a->fb_cell_w = 0;           /* absolute; the note below */
            if (a->view.scale != B / A) {
                status(a, "zoom %g:%g is out of range; using %g:1",
                       A, B, 1.0 / a->view.scale);
                return 0;
            }
            /* A whole number that is not one of the even ones is the trap
               this leaves behind.  3:1 on a 10x20 cell in sextant looks
               exactly as settled as 4:1 -- both are whole, both print
               without a decimal point -- and only one of them draws every
               sample the same height.  Said only when it was asked for by
               ratio and only when there is a better answer to name, so it
               cannot become a message that arrives on every zoom. */
            if (a->gfx && a->gfx->fixed_cell && B == 1.0 &&
                A == floor(A) && A >= 1.0) {
                int even = even_zoom(a->term.cell_w, a->term.cell_h,
                                     a->gfx->cell_w, a->gfx->cell_h);
                if (even && (int)A % even != 0)
                    status(a, "zoom %g:1; %d:1 is the even one on a %dx%d "
                              "cell", A, even, a->term.cell_w,
                           a->term.cell_h);
            }
            return 0;
        }
        if (parse_double(rest, &z) != 0 || z <= 0) {
            status(a, "usage: zoom SCALE or N:1, or zoom in|out [STEPS]");
            return -1;
        }
        a->view.scale = z;
        after_move(a);
        /* An explicit scale is absolute: samples per screen pixel of the
           display it lands on.  Clearing fb_cell_w makes the next layout
           adopt it as-is instead of applying the ground-per-cell
           correction -- which is for a view somebody was already looking
           at when the cell size moved, and which turned a session's or a
           --zoom's stated scale into stated-times-cell-ratio whenever the
           terminal's real cell arrived after startup. */
        a->fb_cell_w = 0;
        /* after_move clamps: not below one sample per screen pixel divided by
           256, and not more than eight times zoomed out from the fit, because
           a dataset drawn as a speck is not a view of anything.  Both are
           right and both were silent -- `--zoom 100000` quietly became 71.2,
           which is a different picture from the one that was asked for.
           Only said for an explicit scale.  The `=` and `-` keys reach the
           same limits and do not need telling: nothing happening when a key
           is pressed repeatedly is its own answer, and a message on every
           press would push the readout off the screen. */
        if (a->view.scale != z)
            status(a, "zoom %g is out of range; using %g", z, a->view.scale);
        return 0;
    }
    if (strcmp(verb, "pan") == 0) {
        static const char *const NAMES[] = { "left", "down", "up", "right", 0 };
        int steps, key = word_key(rest, NAMES, "hjkl", 1, &steps);

        if (!key) {
            status(a, "usage: pan left|down|up|right [STEPS]   (h j k l do too)");
            return -1;
        }
        /* A count, not a repeat: the motion keys take one, and a hundred
           columns of pan is one jump rather than a hundred frames. */
        a->count = steps;
        handle_char(a, key, 0);
        return 0;
    }
    if (strcmp(verb, "mark") == 0 || strcmp(verb, "jump") == 0) {
        int jump = verb[0] == 'j';

        if (!rest[0] || rest[1]) {
            status(a, "usage: %s KEY   (one character)", verb);
            return -1;
        }
        a->pending_op = jump ? '\'' : 'm';
        handle_char(a, (unsigned char)rest[0], 0);
        /* Jumping to a mark nobody set is a failure a script has to see;
           setting one cannot fail. */
        return jump && a->status[0] && strstr(a->status, "not set") ? -1 : 0;
    }
    if (strcmp(verb, "marks") == 0) {
        int i, n = 0;

        for (i = 0; i < GTY_NMARKS; i++)
            if (a->marks[i].set && i > ' ' && i <= '~') n++;
        if (!n) {
            status(a, "no marks set   (mKEY sets one)");
            return 0;
        }
        /* A panel, like the other three lists.
         *
           :ls, :layers and :messages all open one and this said its piece
           on the status line, which made it the odd one of four -- and it
           could only fit the letters.  A letter is not what a reader wants
           back: they set three marks on three anomalies an hour ago and
           the question is which is which, so the answer has to be where
           each one is.  Vim's :marks is a table for the same reason. */
        a->help_kind = GTY_HELP_MARKS;
        a->help_which = NULL;
        a->help_top = 0;
        render_help(a);
        panel_home(a);
        a->panel = GTY_PANEL_HELP;
        a->dirty = 1;
        a->status[0] = 0;
        return 0;
    }
    return 1;
}

/* The selection and the probe: a box, a line, and a reading taken
   somewhere the view is not.
 *
   Returns 0 or -1 as gty_app_command does, and 1 for a verb that is
   none of these.  Contiguous and in its original order, so this
   moved code rather than rearranging it. */
static int cmd_select(gty_app *a, const char *verb, const char *rest)
{
    if (strcmp(verb, "region") == 0 || strcmp(verb, "line") == 0) {
        int as_line = verb[0] == 'l';
        gty_mode want_mode = as_line ? GTY_MODE_LINE : GTY_MODE_REGION;
        int     want;

        /* Two corners, so a selection can be said as well as drawn.
         *
           Until this there was no form of the command that carried
           coordinates, and that is the whole reason a selection could not
           be written to a session: every other line of a session file is a
           command, and there was no command to write.  You could box an
           anomaly, write the session, come back, and the box was gone.

           The same two spellings :goto takes, for the same reason -- a
           position read off one screen pastes into another. */
        {
            double x0, y0, x1, y1, rx0, ry0, rx1, ry1;

            if (corners_of(a, rest, &x0, &y0, &x1, &y1) == 0) {
                gty_geotransform inv;

                if (gty_gt_invert(&a->raster->gt, &inv) != 0) {
                    status(a, "geotransform is not invertible");
                    return -1;
                }
                gty_gt_apply(&inv, x0, y0, &rx0, &ry0);
                gty_gt_apply(&inv, x1, y1, &rx1, &ry1);

                /* Near the raster, or refused by name.
                 *
                   region_move clamps the cursor it drives with hjkl;
                   corners typed rather than driven were the one way into
                   these fields that checked nothing, and numbers past the
                   edge are not merely useless -- they overflow.

                   `:region 1e308 1e308 -1e308 -1e308` is four finite
                   doubles, so parse_double is right to take them, and the
                   box they describe is 2e308 wide, which is not a double at
                   all.  The status line read "-- REGION -- 4000000000000
                   000068864...  nothing inside  inf x inf km": sixty-three
                   digits of a number nobody asked for and a size of
                   infinity, in a line 117 columns wide that the terminal
                   then cut.  The rule the rest of this file already keeps
                   -- an infinity is not a measurement -- had no site here.

                   Not "on the raster", which was tried first and is too
                   strict: a box drawn round a feature at the edge runs past
                   it, and this file's own test draws one 44 samples over
                   the right-hand side and checks the 200 it asked for.  A
                   whole raster of margin is past anything anybody means by
                   overshooting an edge, and it bounds every number the
                   status line then prints to three raster widths.

                   Not clamped, either.  Clamping is right for a box, which
                   selects the same samples once it is cut to the data, and
                   wrong for a line, whose endpoints are the transect: moved
                   one at a time they give a different bearing and a
                   different profile, reported as though it were the one
                   typed.  Refusing is one rule for both, and the message
                   carries the extent so the correction is on the screen
                   that refused it. */
                {
                    double mw = (double)a->raster->width;
                    double mh = (double)a->raster->height;

                    if (rx0 < -mw || rx0 > 2.0 * mw ||
                        rx1 < -mw || rx1 > 2.0 * mw ||
                        ry0 < -mh || ry0 > 2.0 * mh ||
                        ry1 < -mh || ry1 > 2.0 * mh) {
                        double ex0, ey0, ex1, ey1;

                        gty_gt_apply(&a->raster->gt, 0.0, 0.0, &ex0, &ey0);
                        gty_gt_apply(&a->raster->gt, mw, mh, &ex1, &ey1);
                        status(a, "%s is off %s, which covers %.10g..%.10g, "
                               "%.10g..%.10g", verb, a->raster->name,
                               GTY_MIN(ex0, ex1), GTY_MAX(ex0, ex1),
                               GTY_MIN(ey0, ey1), GTY_MAX(ey0, ey1));
                        return -1;
                    }
                }

                a->anchor_x = rx0; a->anchor_y = ry0;
                a->cur_x    = rx1; a->cur_y    = ry1;
                a->mode = want_mode;
                region_measure(a);
                a->dirty = 1;
                /* Ten figures, not six: a northing has seven digits, so
                   %.6g put every projected survey into scientific
                   notation -- "region from 550000 6.85e+06 to 650000
                   6.95e+06" for a place a person would write as
                   6850000.  Ten also hides the ulp of drift a world-to-
                   raster round trip leaves, so a corner typed as 442000
                   reads back as 442000 rather than 441999.99999999994. */
                status(a, "%s from %.10g %.10g to %.10g %.10g",
                       verb, x0, y0, x1, y1);
                return 0;
            }
        }

        want = on_off(a, rest, a->mode == want_mode);

        if (want < 0) { status(a, "%s on | off", verb); return -1; }

        if (want) {
            if (a->mode != want_mode) handle_char(a, as_line ? 'V' : 'v', 0);
        } else {
            /* Off is answered even when it was already off -- ":region off"
               with a line up used to succeed in silence, which reads as a
               command that did something.  It did do what was asked; now it
               also says so. */
            if (a->mode == want_mode) a->mode = GTY_MODE_MOVE;
            a->dirty = 1;
            status(a, "%s off", verb);
        }
        return 0;
    }
    if (strcmp(verb, "probe") == 0) {
        double px, py;
        char  *sp;

        if (!*rest || strcmp(rest, "centre") == 0 ||
            strcmp(rest, "center") == 0) {
            handle_char(a, 'x', 0);
            return 0;
        }
        sp = strchr((char *)rest, ' ');
        if (!sp) sp = strchr((char *)rest, ',');
        if (!sp || parse_double(rest, &px) != 0 ||
            parse_double(sp + 1, &py) != 0) {
            status(a, "usage: probe center   or   probe COL ROW");
            return -1;
        }
        /* A raster position, put where the readout looks: the screen pixel
           it currently occupies -- which may be off the screen, and that is
           allowed.  Clamping it into the view was the first version and was
           wrong twice over: asking about a position outside the view
           answered about the edge of it instead, and three different
           positions above the view all gave the same number.  A script
           asking about a place is asking about that place, not about the
           nearest one that happens to be visible. */
        {
            double sx, sy;
            gty_view_to_screen(&a->view, px, py, &sx, &sy);
            a->probe_sx = sx;
            a->probe_sy = sy;
            a->probe_from_mouse = 1;
            a->dirty = 1;
        }
        return 0;
    }
    return 1;
}

/* How the picture is composed, and what is drawn beside it.
 *
   Lifted out of gty_app_command, which had grown to 1,211 lines in one chain.
   Returns 0 or -1 as that function does, and 1 for a verb that is none of
   these, which sends the caller on down the chain.  The run is contiguous and
   in its original order, so this moved code rather than rearranging it. */
/* How many layers sit nowhere near the first one.
 *
 * A stack of datasets that do not overlap draws exactly one of them and
 * says nothing, which reads as the stack being broken rather than as the
 * two surveys being a thousand kilometers apart.  Measured rather than
 * guessed at: the extents either intersect or they do not, and a CRS
 * that is absent or unrecognized cannot be consulted -- a raster with no
 * CRS at all is admitted into any buffer by design (:h buffers), and this
 * is what that decision costs when the grids turn out to be unrelated.
 *
 * Against the first layer rather than against every pair, because the
 * message is one sentence and "which of these fifteen" is not a question
 * a status line can answer; :layers lists them, and the extents are in
 * :info. */
static int layers_adrift(const gty_app *a)
{
    gty_extent base;
    int i, n = 0;

    if (a->nds < 2) return 0;
    base = gty_gt_extent(&a->ds[0].raster->gt,
                        (double)a->ds[0].raster->width,
                        (double)a->ds[0].raster->height);
    for (i = 1; i < a->nds; i++) {
        const gty_raster *r = a->ds[i].raster;
        gty_extent e = gty_gt_extent(&r->gt, (double)r->width,
                                   (double)r->height);

        if (e.xmax <= base.xmin || e.xmin >= base.xmax ||
            e.ymax <= base.ymin || e.ymin >= base.ymax)
            n++;
    }
    return n;
}

/* Move the active layer to position `to` in the draw order, clamped to the
   stack.  One body for :layers up|down|top|bottom and for layer mode's j
   and k, so the undo rule cannot come to hold for one and not the other. */
static void layers_place(gty_app *a, int to)
{
    int from = a->cur;

    if (to < 0) to = 0;
    if (to >= a->nds) to = a->nds - 1;
    if (to == from) {
        status(a, "layer %d is already at the %s", from + 1,
               from == 0 ? "bottom" : "top");
        return;
    }
    save_dataset(a);
    {
        gty_dataset moved = a->ds[from];

        if (to > from)
            memmove(&a->ds[from], &a->ds[from + 1],
                    (size_t)(to - from) * sizeof a->ds[0]);
        else
            memmove(&a->ds[to + 1], &a->ds[to],
                    (size_t)(from - to) * sizeof a->ds[0]);
        a->ds[to] = moved;
        a->cur = a->altds = to;
    }
    /* The undo stacks pair settings with positions and the positions just
       changed meaning -- the :open and :close rule again.  A difference
       pairs by position too, so it re-dresses for whatever is next now. */
    a->n_undo = a->n_redo = 0;
    a->undo_skip = 1;
    if (a->diff) borrow_diff(a);
    a->dirty = 1;
    status(a, "layer %d of %d%s", a->cur + 1, a->nds,
           a->cur == a->nds - 1 ? "  (top)"
         : a->cur == 0          ? "  (bottom)" : "");
}

static int cmd_picture(gty_app *a, const char *verb, const char *rest)
{
    if (strcmp(verb, "layers") == 0) {
        int want;

        /* Bare, the list: which layers, in what order, drawn how -- the
           question the other composites answer on the status line, but a
           stack of sixteen does not fit one.
         *
           Not for `:layers?`, which asks whether the stack is on and
           should be answered in a word: a question that opened a panel
           would be the only one here with a side effect, and the answer
           it then gave was "layers is not a setting to ask about",
           which is false. */
        if (!*rest && !a->cmd_query) {
            a->help_which = NULL;
            a->help_kind = GTY_HELP_LAYERS;
            a->help_top = 0;
            render_help(a);
            panel_home(a);
            a->panel = GTY_PANEL_HELP;
            a->dirty = 1;
            return 0;
        }
        if (strcmp(rest, "hide") == 0 || strcmp(rest, "show") == 0) {
            int shown = rest[0] == 's', vis = 0, i;

            a->ds[a->cur].shown = shown;
            a->dirty = 1;
            for (i = 0; i < a->nds; i++)
                if (a->ds[i].shown) vis++;

            /* Naming the reason rather than refusing, the way :grid labels
               does a few hundred lines down: hiding a layer before
               stacking them is a reasonable order to work in, and the
               layer list shows the state either way.  What is not
               reasonable is a confident "layer 1 hidden" over a picture
               that did not change -- and that is what this said, because
               `shown` is read in exactly one place, render_stack, while
               the plain path renders a->raster without ever asking.  This
               branch also sits above the two-dataset refusal below, so it
               answered with one file open and no stack possible.
             *
               Two silences, not one: the other is a stack whose last
               visible layer has just gone, which leaves the background
               and nothing on it. */
            if (!a->stack)
                status(a, "layer %d %s -- the layers are not stacked "
                          "(:layers)", a->cur + 1,
                       shown ? "shown" : "hidden");
            else if (!vis)
                status(a, "layer %d hidden -- nothing is drawn now",
                       a->cur + 1);
            else
                status(a, shown
                       ? "layer %d shown"
                       : "layer %d hidden -- still active; tab moves on",
                       a->cur + 1);
            return 0;
        }
        if (strcmp(rest, "up") == 0 || strcmp(rest, "down") == 0 ||
            strcmp(rest, "top") == 0 || strcmp(rest, "bottom") == 0) {
            layers_place(a, rest[0] == 'u' ? a->cur + 1
                          : rest[0] == 'd' ? a->cur - 1
                          : rest[0] == 't' ? a->nds - 1 : 0);
            return 0;
        }
        /* A question is answerable with one dataset: whether the stack is
           on is a fact about this workspace, not a request to build one.
           The refusal belongs to setting it. */
        if (a->nds < 2 && !a->cmd_query && strcmp(rest, "off") != 0) {
            status(a, "stacked layers need two datasets open");
            return -1;
        }
        want = on_off(a, rest, a->stack);
        if (want < 0) {
            status(a, "layers [on|off|up|down|top|bottom|hide|show]");
            return -1;
        }
        if (want == a->stack) return 0;
        a->stack = want;
        if (want) {
            /* Exclusive with the pairwise composites, as they are with
               each other: a stack is every dataset at once, and a swipe
               or a difference is a statement about exactly two. */
            a->swipe = 0;
            a->blink = 0;
            a->ternary = 0;
            if (a->diff) { a->diff = 0; load_dataset(a); }
            {
                int adrift = layers_adrift(a);

                if (adrift)
                    status(a, "layers stacked, %d -- %d nowhere near the "
                              "first, so not drawn   (:h layers)",
                           a->nds, adrift);
                else
                    status(a, "layers stacked, %d of them -- tab picks the "
                              "active one   (:h layers)", a->nds);
            }
        } else {
            status(a, "layers off -- one dataset at a time again");
        }
        a->dirty = 1;
        return 0;
    }
    if (strcmp(verb, "ternary") == 0 || strcmp(verb, "rgb") == 0) {
        /* One composite, two sets of colors.  :rgb is the same three
           channels drawn in the primaries, for bands that are light --
           and it is a verb of its own rather than `:ternary rgb` because
           the person who wants it has three bands of a satellite scene
           and has never heard a color picture called a ternary. */
        int mode = verb[0] == 'r' ? GTY_COMPOSE_RGB : GTY_COMPOSE_TERNARY;
        int want = on_off(a, rest, a->ternary == mode);

        if (want < 0) { status(a, "%s on | off", verb); return -1; }
        if (want == (a->ternary == mode)) return 0;
        /* One file holding the picture whole -- an aerial photograph, a
           satellite's ready-made true color -- is three bands and one
           dataset.  The manual's answer was to open it three times and
           turn each copy to its band; this is that, done. */
        if (want && mode == GTY_COMPOSE_RGB && a->nds == 1 &&
            a->raster->nbands >= 3 && rgb_from_bands(a) != 0)
            return -1;
        /* Off is parsed before the dataset count is judged: refusing
           "ternary off" for want of three datasets left the flag set with
           no way to clear it.  Three, not two, for on: this is not a
           comparison, it is a composite, and the third channel is not
           optional -- two counts drawn as though they were three would be
           a picture of a survey nobody flew. */
        if (want && a->nds < 3) {
            /* "%d open", not "%d are open": with two datasets the longer
               spelling reached 79 columns against the window's 78. */
            if (mode == GTY_COMPOSE_RGB)
                status(a, "rgb needs three bands: one file with three, or "
                          "three files -- %d open", a->nds);
            else
                status(a, "ternary needs three datasets open -- "
                          "%d open (geotty k.gty th.gty u.gty)", a->nds);
            return -1;
        }
        if (want) {
            static const int THREE[3] = { 0, 1, 2 };
            const char *v = drawn_not_sampled(a, THREE, 3);

            if (v) {
                status(a, "%s samples a grid; %s is readings "
                          "-- try :layers or :swipe", verb, v);
                return -1;
            }
        }
        if (want) {
            /* Each channel keeps its own color range: three counts of
               different minerals in different units share no scale, and
               stretching them together would say potassium is scarce
               wherever thorium is plentiful.  Saving here is what makes the
               live range of the current dataset part of what is composed. */
            save_dataset(a);
            a->ternary = mode;
            a->diff = 0;
            a->swipe = 0;
            a->blink = 0;
            a->stack = 0;
            /* The same file three times says nothing by its name. */
            if (strcmp(a->ds[0].raster->path, a->ds[1].raster->path) == 0 &&
                strcmp(a->ds[1].raster->path, a->ds[2].raster->path) == 0)
                status(a, "%s: bands %d, %d and %d of %s as red, green, blue",
                       verb, a->ds[0].raster->band + 1,
                       a->ds[1].raster->band + 1, a->ds[2].raster->band + 1,
                       a->ds[0].raster->name);
            else
                status(a, "%s: %s red, %s green, %s blue   "
                          "(a stretches all three, tab picks one)", verb,
                       a->ds[0].raster->name, a->ds[1].raster->name,
                       a->ds[2].raster->name);
        } else {
            a->ternary = 0;
            load_dataset(a);
            status(a, "%s off", verb);
        }
        a->dirty = 1;
        return 0;
    }
    if (strcmp(verb, "cell") == 0) {
        double cw, ch;
        char  *sp2;

        if (!*rest) {
            /* Windows Terminal answers every geometry query from a fixed
               nominal 10x20 cell whatever font it is using -- measured by
               shrinking the font three times in a window that never moved
               and watching the answer not move either.  Somebody typing
               `:cell` because the picture looks soft is owed the fact that
               the number they are reading is not a measurement.  What to do
               about it -- which is mostly "nothing" -- is in `:h terminal`,
               because it does not fit on this line. */
            if (!gty_term_cell_forced(&a->term) && terminal_is_wt() &&
                a->term.cell_w == 10 && a->term.cell_h == 20)
                status(a, "cell 10x20 -- nominal, whatever the font  "
                          "(:h terminal)");
            else
                status(a, "cell %dx%d%s", a->term.cell_w, a->term.cell_h,
                       gty_term_cell_forced(&a->term) ? " (set by hand)"
                                                     : " (from the terminal)");
            return 0;
        }
        sp2 = strchr((char *)rest, 'x');
        if (!sp2) sp2 = strchr((char *)rest, ' ');
        if (!sp2 || parse_double(rest, &cw) != 0 ||
            parse_double(sp2 + 1, &ch) != 0 || cw < 2 || ch < 2) {
            status(a, "usage: cell WxH   (pixels per character cell)");
            return -1;
        }
        gty_term_force_cell(&a->term, (int)cw, (int)ch);
        /* Recorded as well as applied: --cell and :cell are the same
           decision by two routes, and only one of them was being
           remembered -- so a session written after :cell came back with
           the terminal's own cell and a picture at a different scale. */
        a->cfg_cell_w = (int)cw;
        a->cfg_cell_h = (int)ch;
        sync_cell_size(a);
        a->dirty = 1;
        status(a, "cell %dx%d", (int)cw, (int)ch);
        return 0;
    }
    if (strcmp(verb, "bar") == 0) {
        int want = on_off(a, rest, a->colorbar);

        if (want < 0) { status(a, "bar on | off"); return -1; }
        a->colorbar = want;
        a->dirty = 1;
        return 0;
    }
    if (strcmp(verb, "border") == 0) {
        int want = on_off(a, rest, a->border);

        if (want < 0) { status(a, "border on | off"); return -1; }
        a->border = want;
        a->dirty = 1;
        return 0;
    }
    /* Neither of these is refused for the dataset being the wrong kind.
       They are settings of the workspace, a session writes them down, and
       tab may be on its way to the dataset they are for.  But the reason
       nothing has changed is said. */
    if (strcmp(verb, "curve") == 0) {
        int want = on_off(a, rest, a->curve);

        if (want < 0) { status(a, "curve on | off"); return -1; }
        if (!a->cmd_query && want && a->raster->nbands < 2)
            status(a, "curve on -- but %.24s has one band, so none is drawn",
                   a->raster->name);
        else if (!a->cmd_query && want)
            status(a, "curve: the %d bands under the readout, first to last",
                   a->raster->nbands);
        else if (!a->cmd_query)
            status(a, "curve off");
        a->curve = want;
        a->dirty = 1;
        if (!want) {                      /* and its handle on the file */
            gty_drill_destroy(a->drill);
            a->drill = NULL;
        }
        return 0;
    }
    if (strcmp(verb, "wiggle") == 0) {
        const gty_vector *vec = gty_raster_vector(a->raster);
        int    want = on_off(a, rest, a->wiggle > 0.0);
        double pct = a->wiggle > 0.0 ? a->wiggle : 10.0;

        if (want < 0) {
            if (parse_double(rest, &pct) != 0 || pct < 0.5 || pct > 200.0) {
                status(a, "wiggle on | off | PERCENT of the window's height");
                return -1;
            }
            want = 1;
        }
        a->wiggle = want ? pct : 0.0;
        a->dirty = 1;
        if (a->cmd_query) {
            if (want) status(a, "wiggle %.4g", pct);
        } else if (!want)
            status(a, "wiggle off");
        else if (!vec || !vec->lines)
            status(a, "wiggle on -- but %.24s has no lines to draw it along",
                   a->raster->name);
        else
            status(a, "wiggle: the color range is %.4g%% of the window high",
                   pct);
        return 0;
    }
    if (strcmp(verb, "hist") == 0) {
        int want = on_off(a, rest, a->hist);

        if (want < 0) { status(a, "hist on | off"); return -1; }
        a->hist = want;
        a->dirty = 1;
        return 0;
    }
    if (strcmp(verb, "write") == 0) {
        char        werr[256] = {0};
        size_t      n = strlen(rest);
        const char *to;

        /* Two things answer to :w and the name decides which: FILE.png is
           the picture, as it always was, and anything else is the session
           -- the paths and the arrangement, written as commands.  Bare :w
           writes the session file already named, like vim's. */
        if (n > 4 && (strcmp(rest + n - 4, ".png") == 0 ||
                      strcmp(rest + n - 4, ".PNG") == 0)) {
            if (gty_app_write_png(a, rest, werr, sizeof werr) != 0) {
                status(a, "%s", werr);
                return -1;
            }
            status(a, "wrote %s  (%dx%d)", rest, a->img.w, a->img.h);
            return 0;
        }
        to = *rest ? rest : a->session_path;
        if (!*to) {
            status(a, "no session file yet -- :w FILE names one "
                      "(FILE.png for the picture)");
            return -1;
        }
        if (gty_session_write(a, to, werr, sizeof werr) != 0) {
            status(a, "%s", werr);
            return -1;
        }
        status(a, "wrote session %s -- geotty reopens it  (:h session)",
               to);
        return 0;
    }
    return 1;
}

/* What the dataset is, and which part of it is shown.
 *
   Lifted out of gty_app_command, which had grown to 1,211 lines in one chain.
   Returns 0 or -1 as that function does, and 1 for a verb that is none of
   these, which sends the caller on down the chain.  The run is contiguous and
   in its original order, so this moved code rather than rearranging it. */
static int cmd_meta(gty_app *a, const char *verb, const char *rest)
{
    if (strcmp(verb, "info") == 0) {
        a->help_which = NULL;
        a->help_kind = GTY_HELP_INFO;
        a->help_top = 0;
        render_help(a);
        panel_home(a);
        panel_home(a);
        a->panel = GTY_PANEL_HELP;
        a->dirty = 1;
        return 0;
    }
    if (strcmp(verb, "crs") == 0) {
        /* Two words, the two the manual teaches.  There were four synonyms
           for the first and a second word for the second, none documented,
           each a spelling somebody would have to discover by guessing --
           and a guess that works is worse than one that is corrected,
           because it gets typed into scripts. */
        int want_latlon = strcmp(rest, "latlon") == 0;

        if (!*rest) {
            status(a, "%s%s%s", a->raster->crs[0] ? a->raster->crs : "no CRS",
                   a->proj.kind != GTY_PROJ_NONE ? " -- " : "",
                   a->proj.kind != GTY_PROJ_NONE ? a->proj.name : "");
            return 0;
        }
        if (!want_latlon && strcmp(rest, "file") != 0) {
            status(a, "crs latlon | file");
            return -1;
        }
        if (set_readout(a, want_latlon) != 0) {
            status(a, "cannot show degrees: %s is not a system this knows",
                   a->raster->crs[0] ? a->raster->crs : "the file's CRS");
            return -1;
        }
        return 0;
    }
    if (strcmp(verb, "swapxy") == 0) {
        gty_vector *v = gty_raster_vector(a->raster);
        int        had_marks = 0, k;

        /* Only a survey read from columns.  A grid's axes are written in its
           geotransform and are not a guess, so there is nothing here to
           correct -- and silently transposing one would be the viewer
           inventing a georeference, which is the one thing it must never
           do. */
        if (!v) {
            status(a, "swapxy is for a survey read from columns; %s is a "
                      "grid", a->raster->name);
            return -1;
        }

        /* The cache first, and for the reason :band gives above: a reader
           thread may be inside read_tile, and this is about to change the
           raster's width, height and pyramid under it. */
        gty_cache_destroy(a->cache);
        a->cache = NULL;
        gty_vector_swap_xy(a->raster);
        a->cache = gty_cache_create(a->raster, a->cache_bytes, a->workers);

        /* Marks and a selection are raster positions, and every one of them
           now names a place that holds a different reading.  Dropped rather
           than carried or transposed: a mark that quietly moves is the kind
           of confident wrong answer this program exists not to give, and
           transposing them would be arithmetic nobody asked for on the
           strength of a guess about what a mark meant. */
        for (k = 0; k < GTY_NMARKS; k++)
            if (a->marks[k].set && k > ' ' && k <= '~') had_marks++;
        memset(a->marks, 0, sizeof a->marks);
        if (GTY_SELECTING(a)) a->mode = GTY_MODE_MOVE;

        fit_view(a);
        set_full_range(a);
        save_dataset(a);
        /* Structural, like :band: an undo snapshot pairs a view with a
           geometry that no longer exists. */
        a->n_undo = a->n_redo = 0;
        a->undo_skip = 1;
        a->dirty = 1;

        /* Which of the two readings is showing, not that something
           happened.  "swapped" alone leaves somebody who typed it twice
           with no idea which way round they are. */
        if (had_marks)
            status(a, "x and y %s; %d mark%s dropped",
                   v->swapped ? "swapped" : "back as the file has them",
                   had_marks, had_marks == 1 ? "" : "s");
        else
            status(a, "x and y %s",
                   v->swapped ? "swapped -- the survey reads the other way "
                                "round now"
                              : "back as the file has them");
        return 0;
    }
    if (strcmp(verb, "band") == 0) {
        int want;

        /* Asking always succeeds, whichever it is.  A one-band file
           answering "has one band" with a failure status made `--cmd
           band` exit 1 for a question, and a multi-band file fell to the
           bounds check below -- atoi("") is 0 -- and said "band must be
           between 1 and 3" to somebody who had named no band at all.  For
           a radiometric file whose three are potassium, thorium and
           uranium, which one is showing is the obvious thing to ask. */
        if (!*rest) {
            if (a->raster->nbands <= 1)
                status(a, "%s has one band", a->raster->name);
            else
                status(a, "band %d of %d   (:band N or NAME, Ctrl-N/P)",
                       a->raster->band + 1, a->raster->nbands);
            return 0;
        }
        if (a->raster->nbands <= 1) {
            status(a, "%s has one band", a->raster->name);
            return -1;
        }
        /* Radiometric data arrives as potassium, thorium and uranium, and
           looking at one after another is most of what is done with it --
           so next and previous wrap rather than stopping at the ends. */
        if (strcmp(rest, "next") == 0)
            want = (a->raster->band + 1) % a->raster->nbands + 1;
        else if (strcmp(rest, "prev") == 0)
            want = (a->raster->band + a->raster->nbands - 1)
                       % a->raster->nbands + 1;
        else if (rest[strspn(rest, "0123456789")]) {
            /* Not a number, so a name: `:cmap`, `:syntax`, `:gfx` and
               `:mode` all take one and this was the odd one out, for the
               command where names are most worth having. */
            int amb = 0;

            want = band_by_name(a->raster, rest, &amb);
            if (!want) {
                if (amb)
                    status(a, "\"%s\" names %d of the bands -- :i lists them",
                           rest, amb);
                else
                    status(a, "no band called \"%s\"  (:i lists them)", rest);
                return -1;
            }
        }
        else
            want = atoi(rest);

        /* Bands are numbered from one on the command line and in this
           command, because that is what every other tool does. */
        if (want < 1 || want > a->raster->nbands) {
            status(a, "band must be between 1 and %d", a->raster->nbands);
            return -1;
        }
        /* The cache goes first, and that ordering is the whole point: a
           reader thread may be inside read_tile at this moment, and the band
           it reads is a field of the raster.  gty_cache_destroy joins the
           workers, so after it nothing else is touching the raster -- and
           every cached tile is the wrong band anyway.  Giving the cache a way
           to discard its contents would be more machinery than remaking it. */
        gty_cache_destroy(a->cache);
        a->cache = NULL;
        if (gty_raster_select_band(a->raster, want - 1) != 0) {
            status(a, "cannot select band %d", want);
            a->cache = gty_cache_create(a->raster, a->cache_bytes, a->workers);
            return -1;
        }
        a->cache = gty_cache_create(a->raster, a->cache_bytes, a->workers);
        set_full_range(a);
        save_dataset(a);      /* the slot holds the new cache and range */
        /* save_dataset leaves the range alone while a difference is on --
           the live one is borrowed -- but the range just measured is the
           new band's own, and it is what :diff off must restore; and the
           difference itself is re-dressed, since its symmetric range was
           measured on the band that just left. */
        if (a->diff) {
            a->ds[a->cur].vmin = a->vmin;
            a->ds[a->cur].vmax = a->vmax;
            borrow_diff(a);
        }
        /* Structural, like :open and :close: the stacks' snapshots pair
           the old band's range with data it no longer describes.  :h undo
           already names :band among what is not covered. */
        a->n_undo = a->n_redo = 0;
        a->undo_skip = 1;
        a->dirty = 1;
        /* Named where the file names it.  A radiometric survey has four
           bands and "band 3 of 4" is not the question anybody has about
           them; :info has always said `thorium` here and this said a
           number, which is the wrong way round -- this is the command
           somebody types to go and look. */
        {
            const char *nm = gty_raster_band_name(a->raster, want - 1);

            if (nm && *nm)
                status(a, "band %d of %d, %s", want, a->raster->nbands, nm);
            else
                status(a, "band %d of %d", want, a->raster->nbands);
        }
        return 0;
    }
    if (strcmp(verb, "syntax") == 0) {
        int nkinds = (int)(sizeof KINDS / sizeof KINDS[0]), i;
        gty_dataset *d = &a->ds[a->cur];

        if (!*rest) {
            /* The list of kinds moved to the topic: with the name and
               the description already in the line it ran to 98 columns
               against a limit of 78, and a line that is cut has lost the
               part a reader was reading. */
            status(a, "syntax %s -- %s   (:h syntax)",
                   KINDS[d->kind].name, KINDS[d->kind].what);
            return 0;
        }
        for (i = 0; i < nkinds; i++)
            if (strcmp(rest, KINDS[i].name) == 0) break;
        if (i == nkinds) {
            status(a, "syntax generic | radiometric | magnetic | gravity");
            return -1;
        }

        d->kind = (gty_kind)i;
        /* The defaults are applied on the way in, not held as a rule: once
           set, the colormap and the range are the user's again, and changing
           them does not silently put the mode back. */
        if (KINDS[i].cmap) {
            const gty_colormap *cm = gty_colormap_by_name(KINDS[i].cmap);
            if (cm) a->cmap = cm;
        }
        if (KINDS[i].stretch) {
            double lo, hi, m;

            /* Through the one lookup that knows about both kinds of
               dataset, or this is right for a grid and silent for a
               survey -- which is what it was. */
            if (visible_percentiles(a, a->clip_lo, a->clip_hi, &lo, &hi)) {
                if (KINDS[i].signed_field) {
                    /* Zero in the middle, or a diverging ramp lies about
                       which side of nothing a value is on. */
                    m = GTY_MAX(fabs(lo), fabs(hi));
                    if (!(m > 0.0)) m = 1.0;
                    a->vmin = -m;
                    a->vmax = m;
                } else {
                    /* Counts are mostly background: opened whole, the
                       part being looked at gets a fifth of the ramp and
                       the rest goes on outliers.  Measured on the geodawn
                       spectrometer's corrected potassium -- the file
                       spans 1.264 to 7.262 and what is on screen spans
                       1.677 to 4.16. */
                    a->vmin = lo;
                    a->vmax = hi;
                }
            }
        }
        save_dataset(a);
        a->dirty = 1;
        status(a, "syntax %s -- %s", KINDS[i].name, KINDS[i].what);
        return 0;
    }
    return 1;
}

/* Puts a backend in and takes the old one out.
 *
 * Two callers now -- :gfx, and a capability reply that arrives after the
 * probe gave up -- and they must not disagree about what swapping a backend
 * involves.  Clearing first matters: an image protocol leaves its picture on
 * the terminal until told otherwise, and the backend that drew it is the only
 * one that knows how to remove it. */
static void use_backend(gty_app *a, gty_gfx *g)
{
    if (a->term_active) {
        a->gfx->clear(a->gfx, &a->out);
        gty_term_flush(&a->out);
    }
    a->gfx->destroy(a->gfx);
    a->gfx = g;
    sync_cell_size(a);
    a->dirty = 1;
}

/* The session: leaving it, driving it by the keys it would otherwise be
   given, the terminal it is drawn on, which mode the keys are in, and going
   back.  All of it is about the editor rather than about the data -- none of
   these commands would mean anything different if a different file were
   open.
 *
   :normal is the general case of a rule the whole command table follows --
   every key has a long form, and every long form presses the key.  One
   behavior with two spellings, a short one for the hands and a
   self-describing one for a script or a reader, rather than two
   implementations that drift. */
static int cmd_session(gty_app *a, const char *verb, const char *rest)
{
    if (strcmp(verb, "quit") == 0) {
        /* Quitting guards exactly what :w preserves: the serialized
           session, in every buffer.  Changed since it was last written --
           or since startup, if it never was -- and :q asks for the ! that
           means "discard".  What the session file does not carry, this
           does not interrogate: a selection, a probe, a panel cost no
           ceremony on the way out. */
        int d = a->cmd_bang ? -1 : gty_buffer_dirty_any(a);

        if (d >= 0 && d != a->curbuf) {
            status(a, "buffer %d has an unwritten session -- "
                      ":bu %d and :w, or :q! discards all", d + 1, d + 1);
            return -1;
        }
        if (d >= 0) {
            status(a, a->session_path[0]
                   ? "the session has changed -- :w writes it, :q! discards"
                   : "an unwritten session -- :w FILE keeps it, :q! discards");
            return -1;
        }
        a->quit = 1;
        return 0;
    }
    if (strcmp(verb, "wq") == 0) {
        char        werr[256] = {0};
        const char *to = *rest ? rest : a->session_path;

        if (!*to) {
            status(a, "no session file yet -- :wq FILE names one");
            return -1;
        }
        if (gty_session_write(a, to, werr, sizeof werr) != 0) {
            status(a, "%s", werr);
            return -1;
        }
        a->quit = 1;
        return 0;
    }
    if (strcmp(verb, "normal") == 0) {
        if (!*rest) { status(a, "usage: normal KEYS"); return -1; }
        run_keys(a, rest);
        return 0;
    }
    if (strcmp(verb, "gfx") == 0) {
        gty_gfx *g;

        /* With no argument, say which one is drawing and why -- "why is this
           terminal drawing blocks" is the commonest question there is about
           this program, and it should be answerable by typing the name of
           the thing that is doing it.  It used to hand "" to the factory,
           which returns quadrants, so :gfx silently *changed* the backend to
           the fallback.  Every other command with no argument reports. */
        if (!*rest) {
            const char *auto_name = auto_backend(a);

            if (strcmp(a->gfx->name, auto_name) == 0)
                status(a, "gfx %s -- chosen: sixel=%d name=%s   (:gfx NAME)",
                       a->gfx->name, a->caps.sixel,
                       a->caps.name[0] ? a->caps.name : "no reply");
            else
                status(a, "gfx %s -- asked for; %s is what it would choose "
                          "(:gfx auto)", a->gfx->name, auto_name);
            return 0;
        }
        /* And back to the automatic choice, which was unreachable once
           anything had been named: somebody who tries :gfx sextant and does
           not like it had no way back but to remember what they started
           with. */
        if (strcmp(rest, "auto") == 0) {
            g = gty_gfx_create(auto_backend(a));
            if (!g) return -1;
            a->gfx_explicit = 0;
            use_backend(a, g);
            status(a, "gfx %s, chosen automatically", g->name);
            return 0;
        }
        g = gty_gfx_create(rest);
        if (!g) {
            int nn;
            const char *const *names = gty_gfx_names(&nn);

            return unknown_name(a, "backend", rest, names, nn,
                                "(:h terminal)");
        }
        /* Named, so the automatic choice stops overriding it -- including
           when a capability reply turns up later. */
        a->gfx_explicit = 1;
        use_backend(a, g);
        /* A text backend cuts the character cell into a grid, and a cell
           that the grid does not divide has to be rounded -- so one row or
           column of subpixels comes out a pixel short of its neighbors, in
           every cell, at every zoom.  On the common 10x20 a sextant's thirds
           are 7/7/6 and the short band is fourteen per cent under its
           neighbors; on a 9x21 it is the columns, 5/4, which is twenty.
         *
           Those sizes are measured, not derived.  Photographed in WezTerm at
           seven font sizes -- one row of each single-band glyph, the ink
           counted:

               cell   18   20   22   24   28   39   43
               bands  6/6/6 7/7/6 8/7/7 8/8/8 10/9/9 13/13/13 15/14/14

           The remainder goes to the earliest bands there, but that order is
           the terminal's business and another may round the other way.  The
           *sizes* are not: a height of twenty cannot be three equal bands
           whoever draws it.  So the message below names the sizes and not
           which band gets which, which is the part that is true everywhere.
           An earlier version of this comment said 7/6/7 for a 10x20 cell,
           which was nobody's measurement.
         *
           Said for whichever backend is asked for, because it is not a
           property of any one of them: a 10x20 cell divides 2x2 exactly and
           2x3 not at all, and a 9x21 is the other way round -- quadrants are
           uneven in both axes there and sextants only in one.  Writing this
           for sextants alone, which is how it started, would have warned
           about the better of the two on that font.
         *
           Worth a line because the symptom is a picture that looks subtly
           wrong in a way nobody would think to blame on the font size, and
           the remedy -- a size whose cell the grid divides -- is not
           something anybody guesses. */
        {
            int uw = g->cell_w > 1 && a->term.cell_w % g->cell_w != 0;
            int uh = g->cell_h > 1 && a->term.cell_h % g->cell_h != 0;
            char cols[32], rows[32];

            split_sizes(cols, sizeof cols, a->term.cell_w, g->cell_w);
            split_sizes(rows, sizeof rows, a->term.cell_h, g->cell_h);

            /* And what to do about it, which is the part a reader can
               act on.  The sizes say what is wrong; a zoom says how to make
               it not matter without changing the font.
             *
               Offered only when following it would leave a picture.  N:1
               puts one sample every N subpixels, so a window this wide shows
               (cols * grid) / N samples across, and on a 9x17 cell -- which
               is what mintty gives here -- the smallest even zoom is 34:1
               for a sextant grid and that is four samples across eighty
               columns.  Arithmetically true and useless as advice, and
               advice that cannot be followed is worse than none, because it
               reads as the answer.  Sixteen samples is the floor: below that
               there is nothing to look at and the font size is the only
               lever left. */
            int even = even_zoom(a->term.cell_w, a->term.cell_h,
                                 g->cell_w, g->cell_h);
            int across = even ? a->term.cols * g->cell_w / even : 0;
            char fix[64];

            if (even && across >= 16)
                snprintf(fix, sizeof fix, "; :zoom %d:1 is even", even);
            else if (even)
                snprintf(fix, sizeof fix, "; no even zoom in reach");
            else
                fix[0] = 0;

            /* "not thirds" and "not halves" went when the advice arrived:
               the sizes already say the grid does not divide, and the line
               has to fit a narrow window.  Assembled, the longest of these
               is 70 columns on a 9x21 cell, against the 78 msgcheck allows
               -- and msgcheck cannot see it, because it measures the format
               string with the specifiers left in place and says so.  This
               ran to 94 before it was shortened. */
            if (uw && uh)
                status(a, "%s: a %dx%d cell gives cols %s, rows %s%s",
                       g->name, a->term.cell_w, a->term.cell_h, cols, rows,
                       fix);
            else if (uw)
                status(a, "%s: a %dx%d cell gives cols %s%s",
                       g->name, a->term.cell_w, a->term.cell_h, cols, fix);
            else if (uh)
                status(a, "%s: a %dx%d cell gives rows %s%s",
                       g->name, a->term.cell_w, a->term.cell_h, rows, fix);
            else
                status(a, "gfx %s", g->name);
        }
        /* Said after the confirmation so it replaces it: which backend is in
           use is in the warning too, and why it may not draw is the part
           worth the line. */
        warn_if_backend_is_blind(a);
        return 0;
    }
    if (strcmp(verb, "colors") == 0) {
        static const char *NAMES[] = { "true", "256", "16" };
        int i;

        if (!*rest) {
            status(a, "colors %s   (:colors true | 256 | 16)",
                   NAMES[gty_term_colors()]);
            return 0;
        }
        for (i = 0; i < 3; i++)
            if (strcmp(rest, NAMES[i]) == 0) break;
        if (i == 3) {
            status(a, "colors true | 256 | 16");
            return -1;
        }
        gty_term_set_colors(i);
        a->dirty = 1;
        /* Sixteen colors cannot hold a hue ramp: viridis collapses onto
           four unrelated hues and the structure goes with it, while a gray
           ramp lands on the four grays the terminal has and still reads.
           Measured by photograph, not assumed -- see docs/TESTING.md. */
        if (i == GTY_COLOR_16 && strcmp(a->cmap->name, "gray") != 0)
            status(a, "colors 16 -- :cmap gray reads better than a hue ramp "
                      "at this depth");
        else
            status(a, "colors %s", NAMES[i]);
        return 0;
    }
    if (strcmp(verb, "mode") == 0) {
        const char *const *NAMES = MODE_NAMES;
        static const char KEY[] = { 0, 'L', 'v', 'V', 'r' };
        int i;

        if (!*rest) {
            status(a, "mode %s   (:mode move | look | region | line | layers)",
                   NAMES[a->mode]);
            return 0;
        }
        for (i = 0; i < 5; i++) if (strcmp(rest, NAMES[i]) == 0) break;
        if (i == 5) {
            status(a, "mode move | look | region | line | layers");
            return -1;
        }

        /* Through the key, like every other long form here, so that entering
           a mode by name and by keystroke cannot come to mean two different
           things -- including v's switch that keeps the selection's ends
           when the other kind is up, which forcing move mode first used to
           throw away.  `move` is the absence of the others rather than a
           key of its own, which is why it is the one with no letter. */
        if (a->mode == (gty_mode)i) { status(a, "mode %s", NAMES[i]); return 0; }
        if (!KEY[i]) {
            a->mode = GTY_MODE_MOVE;
            a->dirty = 1;
            status(a, "mode move");
            return 0;
        }
        handle_char(a, KEY[i], 0);
        return 0;
    }
    if (strcmp(verb, "undo") == 0 || strcmp(verb, "redo") == 0) {
        int i, n = *rest ? atoi(rest) : 1;

        if (*rest && n < 1) { status(a, "usage: %s [N]", verb); return -1; }
        for (i = 0; i < n; i++) handle_char(a, verb[0] == 'u' ? 'u' : 'r',
                                            verb[0] == 'u' ? 0 : GTY_MOD_CTRL);
        /* Asking for more than there is is a failure a script has to see:
           "undo 5" that undid two did not do what it was told. */
        return strstr(a->status, "nothing to") ? -1 : 0;
    }
    return 1;
}

/* Every command belongs to exactly one group, so this is a lookup and not a
   chain: each returns 0 or -1 for a verb it owns and 1 for one it does not,
   and the order they are tried in cannot matter.
 *
   It read as a chain for a while -- eight of these calls threaded through
   nine hundred lines of inline command bodies, one of them nested inside
   another group, so that :grid was reached by way of cmd_picture and :swipe
   by way of :ternary.  Nothing depended on the order.  The verb has already
   been resolved against the table in help.c by the time any of these is
   called, and no two groups claim the same one.
 *
   A group is a group because its commands share state or a helper, not
   because a table wants short rows.  The four overlays at the end share
   neither, so they are four entries. */
static int (*const GROUPS[])(gty_app *, const char *, const char *) = {
    cmd_scale, cmd_move, cmd_dataset, cmd_picture, cmd_meta,
    cmd_select, cmd_diag, cmd_session, cmd_buffers,
    cmd_contour, cmd_grid, cmd_frame, cmd_hillshade,
};


int gty_app_command(gty_app *a, const char *line)
{
    char verb[32];
    /* On the stack, not static: this function calls itself to run the far
       side of a bar, and some commands call it to turn another one off, so a
       shared buffer would let an inner call rewrite the outer one's line. */
    char buf[GTY_CMDLEN];
    const char *rest;
    size_t n = 0;

    /* Several commands on one line, as vim spells it.  This is what makes a
       single --cmd worth writing: "cmap magma | auto 5 95 | hist on" reads
       like the sentence it is, rather than three flags that have to be kept
       in order by hand. */
    {
        const char *bar = bar_split(line);
        if (bar) {
            char head[GTY_CMDLEN];
            int  len = (int)(bar - line);
            int  rc;

            if (len > (int)sizeof head - 1) {
                status(a, "command is %d characters; the most is %d",
                       len, (int)sizeof head - 1);
                return -1;
            }
            memcpy(head, line, (size_t)len);
            head[len] = 0;
            unescape_bars(head);
            rc = gty_app_command(a, head);
            /* A failure stops the line.  Running the rest after something
               did not work would leave the view in a state nobody asked
               for and no message explaining it. */
            if (rc != 0) return rc;
            return gty_app_command(a, bar + 1);
        }
    }

    /* Into a buffer so the trailing whitespace can go.  Without this a
       command split off a bar arrives as "cmap magma " and the colormap
       "magma " is not one we have -- and the same is true of anything typed
       with a stray space at the end. */
    {
        int len;

        while (*line == ' ' || *line == ':') line++;
        /* A command longer than the buffer used to be quietly cut here, and
           the cut is invisible: `--keys` arrives as one `normal ...` line, so
           six hundred keystrokes with a `gg` at the end ran the six hundred
           and lost the `gg`, leaving the view somewhere nobody asked for with
           nothing said.  Refused rather than truncated -- half a command is
           not a smaller command, it is a different one. */
        if (strlen(line) >= sizeof buf) {
            status(a, "command is %zu characters; the most is %zu",
                   strlen(line), sizeof buf - 1);
            return -1;
        }
        snprintf(buf, sizeof buf, "%s", line);
        len = (int)strlen(buf);
        while (len > 0 && (buf[len - 1] == ' ' || buf[len - 1] == '	'))
            buf[--len] = 0;
        line = buf;
    }

    /* Every command, before it is resolved or run.  This is what makes a log
       reproducible: the status messages below say what happened, and without
       this there is nothing saying what was asked for -- and --keys arrives
       here as one "normal ..." line, so a scripted session records the whole
       keystroke sequence in one place. */
    gty_log("command: %s", line);

    /* The name ends where the argument begins, and an argument that cannot
       be part of a name needs no space in front of it.  vim's rule, and the
       one this program was missing: `:ds2` is dataset two, `:ds#` is the one
       before it, `:b2` is a buffer -- exactly as `:q!` is a quit and `:bar?`
       is a question, which the two blocks below take off the same way.
     *
       Reported from use: ":ds# (previous data set) does not work, :ds1 and
       :ds2 do not work.  I have to use more rigid syntax that does not feel
       so vim like, :ds 1 etc."
     *
       A digit and a # only.  No command in help.c's table contains either,
       so this can never cut a name in half, and the resolver below still
       sees a whole word.  `n > 0` so that a line beginning with one is left
       alone rather than becoming an empty verb. */
    while (line[n] && line[n] != ' ' && n < sizeof verb - 1) {
        if (n > 0 && (isdigit((unsigned char)line[n]) || line[n] == '#'))
            break;
        verb[n] = line[n];
        n++;
    }
    verb[n] = 0;
    rest = line + n;
    while (*rest == ' ') rest++;

    if (!*verb) return 0;

    /* vim's bang, for the one family that takes it: a trailing ! comes off
       the verb before resolution, so :q! resolves as quit does.  Recorded
       on the app rather than threaded through nine handler signatures;
       only the quit family reads it, and it reads it before any nested
       command could overwrite it. */
    a->cmd_bang = n > 1 && verb[n - 1] == '!';
    if (a->cmd_bang) verb[n - 1] = 0;

    /* vim's question mark: `:bar?` asks what the switch is instead of
       flipping it.  Off the verb here for the same reason the bang is,
       and refused with an argument -- `:bar? on` is two commands in one
       breath and neither of them is what was meant. */
    a->cmd_query = a->cmd_query_seen = a->cmd_query_value = 0;
    if (n > 1 && verb[n - 1] == '?') {
        verb[--n] = 0;
        if (*rest) {
            status(a, "%s? asks; drop the %s to set it", verb, rest);
            return -1;
        }
        a->cmd_query = 1;
        /* A question is about to be answered, so whatever is on the line
           is stale -- and the answer below is written only when nothing
           else has been said, which cannot be told apart from a message
           left by the command before this one otherwise. */
        a->status[0] = 0;
    }

    /* The British spelling of a command, taken as the command.
     *
       The manual was written in British English until 15 November 2026 and
       this was for the reader who typed `:colours` off the screen in front
       of them and was told "unknown command".  The manual is American now
       and agrees with the command, so the row is kept for the other reason
       it was always true: half the people who use this spell it that way,
       and session files written before the change may say it.
     *
       Normalized before resolution rather than added to the command table:
       an alias in that table would appear in the command list as though it
       were a second command, and would take a share of the abbreviation
       space that `:col` should hand to the real one.  A branch further down
       used to test for this spelling and could never be reached, because
       resolution rejects an unknown verb before any branch sees it.
     *
       A table of its own, small as it is, because check.ps1 compares the
       commands app.c dispatches against the ones the manual documents, and
       a lone strcmp here reads to that check exactly like a forty-fifth
       undocumented command. */
    {
        static const struct { const char *from, *to; } SPELLINGS[] = {
            { "colours", "colors" },
        };
        size_t s;

        for (s = 0; s < sizeof SPELLINGS / sizeof *SPELLINGS; s++)
            if (strcmp(verb, SPELLINGS[s].from) == 0) {
                snprintf(verb, sizeof verb, "%s", SPELLINGS[s].to);
                break;
            }
    }

    /* Abbreviations are resolved once, here, so every branch below can
       compare against the canonical spelling and no command has to remember
       its own short forms.  help.c owns which prefixes are allowed. */
    {
        const char       *amb[8];
        int               namb = 0;
        const gty_cmd_doc *cd = gty_cmd_resolve(verb, amb, &namb, 8);

        /* vim's `no` prefix: `:nobar` is `:bar off`.
         *
         * Tried only after the verb has failed to resolve on its own, which
         * is what keeps `:normal` -- whose own abbreviation is `:no` -- from
         * being read as "turn rmal off".  Anything that resolves keeps its
         * meaning; only a word that means nothing today gets a second
         * reading, so this can never take a spelling away from a command
         * that arrives later either.
         *
         * The argument is forced rather than checked: `:nobar on` is a
         * contradiction, and the message for it comes from the switch that
         * receives an argument it was not given.
         *
         * `!cd` and `namb == 0` say the same thing twice -- resolve sets
         * namb to one whenever it succeeds -- and both are kept because
         * either alone reads as an accident.  Neither is load-bearing on
         * its own, which is why the mutation that drops one is recorded
         * as an expected survivor rather than chased. */
        if (!cd && namb == 0 && n > 2 && verb[0] == 'n' && verb[1] == 'o') {
            const gty_cmd_doc *nd = gty_cmd_resolve(verb + 2, NULL, NULL, 0);

            /* Only for a command that is a switch, which the manual
               already says: the table's argument column reads "[on|off]"
               for exactly those, and check.ps1 keeps that column true.
               Asking the table rather than keeping a second list here is
               what stops the two drifting -- and it makes `:nozoom` say
               there is no such command, which is the truth, instead of
               handing zoom an "off" it has no use for. */
            if (nd && nd->args && strstr(nd->args, "on|off")) {
                if (*rest) {
                    status(a, "no%s means off; drop the %s", nd->name, rest);
                    return -1;
                }
                if (a->cmd_query) {
                    status(a, "no%s sets; %s? asks", nd->name, nd->name);
                    return -1;
                }
                cd = nd;
                rest = "off";
            }
        }

        if (!cd) {
            if (namb > 0) {
                /* The one place this sentence is composed; see
                   gty_help_ambiguity for why one candidate reads
                   differently from several. */
                char say[160];
                gty_help_ambiguity(say, (int)sizeof say, verb, amb, namb);
                status(a, "%s", say);
            } else {
                /* The same guess the colormap and backend names get: a
                   mistyped command is the commonest way to arrive here,
                   and the table is right there to compare against. */
                const char *names[64];
                const gty_cmd_doc *tbl;
                const char *near;
                int i, ncmd;

                tbl = gty_cmd_table(&ncmd);
                if (ncmd > (int)(sizeof names / sizeof names[0]))
                    ncmd = (int)(sizeof names / sizeof names[0]);
                for (i = 0; i < ncmd; i++) names[i] = tbl[i].name;
                near = gty_nearest_name(verb, names, ncmd);
                if (near)
                    status(a, "unknown command: %s -- did you mean %s?",
                           verb, near);
                else
                    status(a, "unknown command: %s   (:h commands)", verb);
            }
            return -1;
        }
        snprintf(verb, sizeof verb, "%s", cd->name);
    }

    /* Only the quit family takes a !: it means "discard the unwritten
       session", and a ! on anything else is a habit from an editor where
       more things need forcing.  Refused with words rather than silently
       stripped, so :fit! teaches rather than surprises. */
    if (a->cmd_bang && strcmp(verb, "quit") != 0 &&
        strcmp(verb, "wq") != 0 && strcmp(verb, "bdelete") != 0) {
        status(a, "%s takes no !   (:q! :wq! and :bd! do)", verb);
        return -1;
    }

    {
        size_t g;

        for (g = 0; g < sizeof GROUPS / sizeof *GROUPS; g++) {
            int rc = GROUPS[g](a, verb, rest);

            if (rc > 0) continue;
            /* A question about a switch is answered here, once, rather
               than in each of the fourteen commands that have one.  A
               question about a command with no switch in it is left
               alone: those already say what they are when asked with no
               argument, which is the same question spelled the older
               way.  A command that is neither -- `:fit?` -- says so, or
               the `?` would look like it had done something. */
            if (rc == 0 && a->cmd_query && !a->status[0]) {
                /* Only when the command said nothing itself.  :grid and
                   :swipe and :hillshade already answer in their own
                   words, and better ones -- a spacing, a fraction, where
                   the light is -- so a second line saying "on" after them
                   is not an answer, it is an echo.  Asked in this order
                   because the switch that says nothing is the common
                   case, not the exception. */
                if (a->cmd_query_seen)
                    status(a, "%s %s", verb,
                           a->cmd_query_value ? "on" : "off");
                else
                    status(a, "%s is not a setting to ask about", verb);
            }
            return rc;
        }
    }

    /* Unreachable: gty_cmd_resolve above rejects anything not in the table.
       Kept so that adding a command to help.c and forgetting to implement it
       says so rather than silently doing nothing. */
    status(a, "%s is documented but not implemented", verb);
    return -1;
}

/* ---------------------------------------------------------- region mode */

/* The selection, ordered, in raster samples. */
void region_box(const gty_app *a, double *x0, double *y0,
                       double *x1, double *y1)
{
    *x0 = GTY_MIN(a->anchor_x, a->cur_x);
    *x1 = GTY_MAX(a->anchor_x, a->cur_x);
    *y0 = GTY_MIN(a->anchor_y, a->cur_y);
    *y1 = GTY_MAX(a->anchor_y, a->cur_y);
}

/* Statistics over the box, at the level the screen is drawn from.
 *
 * Reading a finer level than the one being displayed would report numbers the
 * user cannot see, which is a good way to make someone doubt the picture. */
/* The values along the line, for the profile and for what is said about it.
   Sampled at the level the frame is drawn from, like everything else that
   reports numbers: a profile of finer data than the picture shows would be a
   different transect from the one drawn on it. */
int line_samples(gty_app *a, float *out, int n)
{
    return gty_render_sample_line(a->cache, a->raster,
                                 gty_view_level(&a->view, a->raster->nlevels),
                                 a->anchor_x, a->anchor_y, a->cur_x, a->cur_y,
                                 out, n);
}

void region_measure(gty_app *a)
{
    double x0, y0, x1, y1;

    if (a->mode == GTY_MODE_LINE) {
        static float s[GTY_PROFILE_MAX];
        /* One point per sample the line crosses, which is the number the
           status line already says it is.
         *
           It used to ask for GTY_PROFILE_MAX of them whatever the line was,
           so `n` counted points on a fixed two-thousand-point ruler and
           not readings.  On a masked survey that read
           "387 samples ... n=746": two counts of one line, disagreeing,
           with the smaller one first.  Neither was wrong on its own and
           together they were unreadable.
         *
           The plot is unaffected -- draw_profile asks for one point per
           screen column, which is what a plot wants and is a different
           question from what the statistics are averaging. */
        /* One point per sample at the level the frame is drawn from, not
           at level 0.
         *
           The comment above records making `n` readings rather than points
           on a fixed ruler, and it did so in level-0 samples -- which is
           the length the status line prints beside it, so the two agreed.
           They agree with each other and not with the data: zoomed out to
           level 2 a line of 1600 samples was read as 1601 points, four to
           every distinct reading there is, and the topic says two
           paragraphs earlier that the statistics "are read at the pyramid
           level the screen is drawn from".  A box has counted that way
           since sample_rect learned to; this is the same count. */
        int    lev = gty_view_level(&a->view, a->raster->nlevels);
        double dx = (a->cur_x - a->anchor_x) / (double)((int64_t)1 << lev);
        double dy = (a->cur_y - a->anchor_y) / (double)((int64_t)1 << lev);
        int want = (int)(sqrt(dx * dx + dy * dy) + 1.5);
        int n, i, got = 0;
        double sum = 0.0;

        /* No floor.  A line begins with its far end on its near one --
           that is what pressing V gives you -- and this used to raise the
           one point that asks for to two, so the sampler read the same
           point twice: "0 samples, 0 m ... n=2", a length of nothing beside
           a count of two, in the first status line anybody sees after
           pressing the key.  The region has said "0x0 ... n=1" for the same
           gesture since it was written.

           A floor of one was the first correction and it is unreachable:
           want is (int)(len + 1.5) and len is a distance, so it is one
           already.  Deleted rather than kept for symmetry -- the guard that
           does the work is in gty_render_sample_line, where the division by
           n - 1 is. */
        if (want > GTY_PROFILE_MAX) want = GTY_PROFILE_MAX;
        n = line_samples(a, s, want);

        memset(&a->vstats, 0, sizeof a->vstats);
        for (i = 0; i < n; i++) {
            if (!(s[i] == s[i])) continue;
            if (!got) a->vstats.min = a->vstats.max = s[i];
            if (s[i] < a->vstats.min) a->vstats.min = s[i];
            if (s[i] > a->vstats.max) a->vstats.max = s[i];
            sum += s[i];
            got++;
        }
        a->vstats.n = got;
        if (got) {
            a->vstats.mean = sum / got;
            a->vstats.lo = a->vstats.min;
            a->vstats.hi = a->vstats.max;
        }
        return;
    }

    region_box(a, &x0, &y0, &x1, &y1);
    if (!gty_render_stats(a->cache, a->raster,
                         gty_view_level(&a->view, a->raster->nlevels),
                         x0, y0, x1, y1, a->clip_lo, a->clip_hi, &a->vstats))
        a->vstats.n = 0;
}

/* The box, stretched on every channel of a ternary.
 *
 * `a` outside the mode already means all three (see ternary_auto); inside
 * it the mode's own prompt says "a stretches to it", and "it" is the
 * picture in the box, which is three datasets.  Stretching one of them
 * left the other two spanning whatever they last spanned, which is the
 * blue-and-pink survey again with a rectangle drawn on it.
 *
 * The box is in the current raster's samples, and the other two channels
 * are their own grids at their own cell sizes -- the Eagle radiometrics
 * happen to share one, but nothing says three channels must, and :layers
 * exists because they often do not.  So the corners go out to the ground
 * and back into each channel's pixels, and each is read at the level its
 * own view is drawn from.
 *
 * Returns how many channels were measured; 0 means say so rather than
 * changing anything. */
static int ternary_region_range(gty_app *a, int full)
{
    double x0, y0, x1, y1, gx0, gy0, gx1, gy1;
    int    c, done = 0;

    region_box(a, &x0, &y0, &x1, &y1);
    gty_gt_apply(&a->raster->gt, x0, y0, &gx0, &gy0);
    gty_gt_apply(&a->raster->gt, x1, y1, &gx1, &gy1);

    save_dataset(a);
    for (c = 0; c < 3; c++) {
        gty_dataset     *d = &a->ds[c];
        gty_geotransform inv;
        gty_view         v = a->view;
        gty_stats        st;
        double          ax, ay, bx, by, t;

        if (gty_gt_invert(&d->raster->gt, &inv) != 0) continue;
        gty_gt_apply(&inv, gx0, gy0, &ax, &ay);
        gty_gt_apply(&inv, gx1, gy1, &bx, &by);
        /* North-up grids put north at row zero, so the corner that was the
           top of the box is the smaller row in one file and could be the
           larger in another.  Ordered again on this side rather than
           assumed. */
        if (ax > bx) { t = ax; ax = bx; bx = t; }
        if (ay > by) { t = ay; ay = by; by = t; }
        relink(&v, a->raster, d->raster);
        if (!gty_render_stats(d->cache, d->raster,
                             gty_view_level(&v, d->raster->nlevels),
                             ax, ay, bx, by, d->clip_lo, d->clip_hi, &st))
            continue;
        if (st.n < 2) continue;
        d->vmin = full ? st.min : st.lo;
        d->vmax = full ? st.max : st.hi;
        widen_flat(&d->vmin, &d->vmax);
        done++;
    }
    load_dataset(a);
    return done;
}

/* `<` and `>` belong to the swipe and did nothing at all without one, which
   is the same silence `w` was given a message for: a key that cannot act says
   why, or the user is left deciding whether they pressed the wrong thing or
   the program is broken. */
static void no_swipe_line(gty_app *a)
{
    status(a, a->nds > 1 ? "no swipe line -- w splits the two datasets"
                         : "no swipe line; swipe needs two datasets open");
}

static void region_enter(gty_app *a, int as_line)
{
    double rx, ry;

    probe_view(a, &a->view, &rx, &ry);
    a->anchor_x = a->cur_x = rx;
    a->anchor_y = a->cur_y = ry;
    a->mode = as_line ? GTY_MODE_LINE : GTY_MODE_REGION;
    region_measure(a);
    a->dirty = 1;
}

/* Moves the cursor, and brings the view with it when it would leave.
 *
 * A step is a fortieth of the window rather than a tenth: drawing a box round
 * a feature is finer work than traveling, and a count is there for when it
 * is not -- 20l crosses half the screen. */
static void region_move(gty_app *a, double fx, double fy, int count)
{
    double n = count > 0 ? count : 1;
    double x0, y0, x1, y1, margin;

    a->cur_x += fx * a->view.w * a->view.scale * n / 40.0;
    a->cur_y += fy * a->view.h * gty_view_scale_y(&a->view) * n / 40.0;
    a->cur_x = GTY_CLAMP(a->cur_x, 0.0, (double)a->raster->width);
    a->cur_y = GTY_CLAMP(a->cur_y, 0.0, (double)a->raster->height);

    /* Follow the cursor rather than letting it walk off the edge. */
    gty_view_bounds(&a->view, &x0, &y0, &x1, &y1);
    margin = (x1 - x0) * 0.05;
    if (a->cur_x < x0 + margin) a->view.cx -= (x0 + margin) - a->cur_x;
    if (a->cur_x > x1 - margin) a->view.cx += a->cur_x - (x1 - margin);
    margin = (y1 - y0) * 0.05;
    if (a->cur_y < y0 + margin) a->view.cy -= (y0 + margin) - a->cur_y;
    if (a->cur_y > y1 - margin) a->view.cy += a->cur_y - (y1 - margin);
    gty_view_clamp(&a->view, a->raster->width, a->raster->height);

    region_measure(a);
    a->dirty = 1;
}

/* Keys while a region is selected.
 *
 * Deliberately few.  The value of the mode is select-then-operate, and every
 * key that does something unrelated to the selection is a key that makes
 * leaving the mode feel necessary before doing anything else. */
/* Look mode: the same four keys, working the color scale.
 *
 * hjkl are the best keys on the board and in the plain mode they pan, which
 * is right -- moving is what you do most.  But tuning a picture is what you
 * do next most, and it was reaching for [ ] { }, which are four keys nobody
 * has under their fingers and which say nothing about what they do.  So:
 * press L, and hjkl work the range instead.  Left and right narrow and widen
 * it, down and up shift it, which is where those directions already point.
 *
 * Only those five.  c, C, i, a, A, s, `:` and everything else fall through
 * and do what they always do, because a mode that captures keys it has no
 * meaning for is a mode you have to leave in order to work.  vim's visual
 * mode is the same shape: it changes what the motions mean and leaves the
 * rest alone.
 *
 * Returns 1 if it took the key. */
static int look_key(gty_app *a, int ch, int mods, int count)
{
    int i, n = count > 0 ? count : 1;

    if (mods & GTY_MOD_CTRL) return 0;

    switch (ch) {
    case 'h': for (i = 0; i < n; i++) scale_range(a, 1.0 / 1.25); break;
    case 'l': for (i = 0; i < n; i++) scale_range(a, 1.25);       break;
    case 'j': for (i = 0; i < n; i++) shift_range(a, -0.1);       break;
    case 'k': for (i = 0; i < n; i++) shift_range(a,  0.1);       break;
    /* Shift-D, not d: d already draws the histogram, and the histogram is
       exactly what somebody in this mode wants beside them while the colors
       move.  Taking it here would have been a mode swallowing the one key it
       should have left alone. */
    case 'D': {
        static const char *const NEXT[] = { "spread equal", "spread log",
                                            "spread linear" };
        gty_app_command(a, NEXT[a->dist]);
        return 1;
    }
    case 'L':
        a->mode = GTY_MODE_MOVE;
        status(a, "move");
        a->dirty = 1;
        return 1;
    default:
        return 0;
    }
    a->dirty = 1;
    return 1;
}

/* Leaving takes the panel down with the mode: r put both up as one thing,
   and a way out that left the list standing would need a second key to
   finish what one began. */
static void layer_mode_leave(gty_app *a)
{
    a->mode = GTY_MODE_MOVE;
    if (a->panel == GTY_PANEL_HELP && a->help_kind == GTY_HELP_LAYERS)
        a->panel = GTY_PANEL_NONE;
    a->dirty = 1;
    status(a, "move");
}

/* Layer mode: the stack is the thing the motions move.  j lowers the
   active layer, k raises it, a count travels further -- 2k raises it two
   -- and everything else keeps its meaning: tab still picks the layer,
   and the keys this mode does not define fall through.  Returns 1 if it
   took the key. */
static int layer_key(gty_app *a, int ch, int mods, int count)
{
    int n = count > 0 ? count : 1;

    if (mods & GTY_MOD_CTRL) return 0;

    switch (ch) {
    case 'j': layers_place(a, a->cur - n); return 1;
    case 'k': layers_place(a, a->cur + n); return 1;
    case 'r': case 'q':
        layer_mode_leave(a);
        return 1;
    default:
        return 0;
    }
}

static int region_key(gty_app *a, int ch, int mods, int count)
{
    double x0, y0, x1, y1;

    if (mods & GTY_MOD_CTRL) return 0;

    switch (ch) {
    case 'h': region_move(a, -1, 0, count); return 1;
    case 'l': region_move(a,  1, 0, count); return 1;
    case 'k': region_move(a, 0, -1, count); return 1;
    case 'j': region_move(a, 0,  1, count); return 1;

    case 'v': case 'V': case 'q':
        /* v while a line is up, or V while a box is, switches kind rather
           than clearing: it is the same question asked a different way, and
           having to clear and re-draw would be a small insult. */
        if ((ch == 'v' && a->mode == GTY_MODE_LINE) ||
            (ch == 'V' && a->mode == GTY_MODE_REGION)) {
            a->mode = a->mode == GTY_MODE_LINE ? GTY_MODE_REGION
                                              : GTY_MODE_LINE;
            region_measure(a);
            a->dirty = 1;
            status(a, a->mode == GTY_MODE_LINE ? "line" : "region");
            return 1;
        }
        status(a, a->mode == GTY_MODE_LINE ? "line cleared"
                                          : "region cleared");
        a->mode = GTY_MODE_MOVE;
        a->dirty = 1;
        return 1;

    case 'o':
        /* Swap which corner the cursor is on, so a box drawn the wrong way
           can be adjusted from the other end.  vim spells it the same. */
        { double t = a->anchor_x; a->anchor_x = a->cur_x; a->cur_x = t;
          t = a->anchor_y; a->anchor_y = a->cur_y; a->cur_y = t; }
        a->dirty = 1;
        return 1;

    case 'a':
    case 'A':
        /* The reason the mode exists: stretch to what is inside the box.
           `a` alone can only ever mean "what is on screen".  A is the
           box's full range where a is its percentiles.
         *
           The ternary branch is here, above the statistics, because
           a->vstats describes the current channel and the answer for
           three channels is three sets of statistics. */
        if (a->ternary && a->nds > 2) {
            int n = ternary_region_range(a, ch == 'A');

            if (n == 0) {
                status(a, "nothing measurable in the region");
                return 1;
            }
            a->dirty = 1;
            if (n < 3)
                status(a, "the region on %d of the three channels", n);
            else
                status(a, "the region's %s on all three channels",
                       ch == 'A' ? "full range" : "contrast");
            return 1;
        }
        if (ch == 'A') {
            if (a->vstats.n < 2) { status(a, "nothing measurable in the region"); return 1; }
            a->vmin = a->vstats.min;
            a->vmax = a->vstats.max;
            save_dataset(a);
            a->dirty = 1;
            status(a, "contrast %.6g .. %.6g, the region's full range",
                   a->vmin, a->vmax);
            return 1;
        }
        if (a->vstats.n < 2) { status(a, "nothing measurable in the region"); return 1; }
        a->vmin = a->vstats.lo;
        a->vmax = a->vstats.hi;
        if (widen_flat(&a->vmin, &a->vmax)) {
            save_dataset(a);
            a->dirty = 1;
            status(a, "every sample in the region is %.6g; the scale spans "
                      "%.6g to %.6g", a->vstats.lo, a->vmin, a->vmax);
            return 1;
        }
        save_dataset(a);
        a->dirty = 1;
        status(a, "contrast %.6g .. %.6g from %d samples in the region",
               a->vmin, a->vmax, a->vstats.n);
        return 1;

    case 'z': case '\r': case '\n':
        region_box(a, &x0, &y0, &x1, &y1);
        /* A line has no area, so zooming to it frames what it crosses --
           its bounding box, widened so a purely horizontal or vertical one
           is not a zero-height rectangle. */
        if (a->mode == GTY_MODE_LINE) {
            double pad = GTY_MAX(x1 - x0, y1 - y0) * 0.05 + 1.0;
            x0 -= pad; x1 += pad;
            y0 -= pad; y1 += pad;
        }
        if (x1 - x0 < 1e-9 || y1 - y0 < 1e-9) {
            status(a, "the region has no area");
            return 1;
        }
        set_jump(a);
        gty_view_frame(&a->view, x0, y0, x1, y1);
        gty_view_clamp_scale(&a->view, a->raster->width, a->raster->height);
        a->mode = GTY_MODE_MOVE;
        after_move(a);
        status(a, "zoomed to the region");
        return 1;

    default:
        return 0;
    }
}

/* ------------------------------------------------------------------ keys */

static void pan(gty_app *a, double fx, double fy, int count)
{
    double n = count > 0 ? count : 1;
    gty_view_pan_screen(&a->view, fx * a->view.w * n, fy * a->view.h * n);
    after_move(a);
}

static void zoom_center(gty_app *a, double factor, int count)
{
    int n = count > 0 ? count : 1;
    double sx = a->probe_from_mouse ? a->probe_sx : a->view.w * 0.5;
    double sy = a->probe_from_mouse ? a->probe_sy : a->view.h * 0.5;

    for (int i = 0; i < n; i++)
        gty_view_zoom_at(&a->view, factor, sx, sy,
                        a->raster->width, a->raster->height);
    after_move(a);
}

static void help_key(gty_app *a, int ch, int mods);

/* Which actions `.` will replay.  Everything that changes what is on screen,
   and nothing that opens something expecting a further keystroke: repeating a
   half-typed mark or a command prompt would replay an intention, not an
   action. */
static int is_repeatable(int ch, int mods)
{
    if (mods & GTY_MOD_CTRL) return ch == 'f' || ch == 'b';
    switch (ch) {
    case '.': case ':': case 'q':          /* the repeat itself, and exits  */
                                           /* q closes or explains itself;  */
                                           /* neither is worth replaying    */
    case 'v': case 'V':                    /* selections, not actions       */
    case 'm': case '\'': case 'g':          /* awaiting a second keystroke   */
    case 'I':                              /* a panel, dismissed by any key */
        return 0;
    default:
        return ch > 0x20;
    }
}

static void handle_pending(gty_app *a, int ch)
{
    int op = a->pending_op;
    a->pending_op = 0;

    if (op == 'g') {
        if (ch == 'g') { set_jump(a); fit_view(a); after_move(a); }
        else status(a, "g%c is not a command", ch);
        return;
    }
    if (op == 'm') {
        if (ch >= 0 && ch < GTY_NMARKS) {
            a->marks[ch].cx = a->view.cx;
            a->marks[ch].cy = a->view.cy;
            a->marks[ch].scale = a->view.scale;
            a->marks[ch].set = 1;
            status(a, "mark %c set", ch);
        }
        return;
    }
    if (op == '\'') {
        if (ch >= 0 && ch < GTY_NMARKS && a->marks[ch].set) {
            /* Copied before the view moves, and the mark is overwritten as
               part of moving: '' twice returns to where you started, which
               is what makes it a way of flicking between two places. */
            gty_mark to = a->marks[ch];

            set_jump(a);
            a->view.cx = to.cx;
            a->view.cy = to.cy;
            a->view.scale = to.scale;
            after_move(a);
            status(a, "jumped to mark %c", ch);
        } else {
            status(a, "mark %c is not set", ch);
        }
        return;
    }
}

static void handle_char(gty_app *a, int ch, int mods)
{
    int count = a->count;

    /* Layer mode outranks the panel it opened: the layers panel is up so
       the stack can be watched moving, and j, k and their counts must
       reach the stack rather than scroll a list. */
    if (a->mode == GTY_MODE_LAYER && !(mods & GTY_MOD_CTRL)) {
        if (ch >= '1' && ch <= '9') { a->count = a->count * 10 + (ch - '0'); return; }
        if (ch == '0' && a->count)  { a->count *= 10; return; }
        if (layer_key(a, ch, mods, count)) { a->count = 0; return; }
    }

    /* There is one panel and it takes every key while it is up.  There used
       to be two, and the metadata one swallowed the next keystroke whatever
       it was; one pager means one set of keys to learn and one place they
       are implemented. */
    if (a->panel) { help_key(a, ch, mods); return; }

    if (a->pending_op) { handle_pending(a, ch); a->count = 0; return; }

    if (ch >= '1' && ch <= '9') { a->count = a->count * 10 + (ch - '0'); return; }
    if (ch == '0' && a->count)  { a->count *= 10; return; }

    a->count = 0;
    a->status[0] = 0;

    /* `.` replays the last action, which is how far-travel works now that no
       key means "the same thing, but more".  A count on the `.` itself wins
       over the remembered one, as it does in vim: 3j then 10. moves ten. */
    if (ch == '.' && !(mods & GTY_MOD_CTRL)) {
        if (!a->rep_ch) { status(a, "nothing to repeat"); return; }
        ch    = a->rep_ch;
        mods  = a->rep_mods;
        count = count > 0 ? count : a->rep_count;
    } else if (is_repeatable(ch, mods)) {
        a->rep_ch    = ch;
        a->rep_mods  = mods;
        a->rep_count = count;
    }

    /* The region takes the keys it defines and leaves the rest alone, so
       zoom, colormap and : all still work while a box is up. */
    if (GTY_SELECTING(a) && region_key(a, ch, mods, count)) return;
    if (a->mode == GTY_MODE_LOOK && look_key(a, ch, mods, count)) return;

    if (mods & GTY_MOD_CTRL) {
        switch (ch) {
        case 'c': a->quit = 1; return;
        case 'l': a->dirty = 1; a->gfx->clear(a->gfx, &a->out); return;
        case 'f': pan(a, 0,  PAN_PAGE, count); return;
        case 'b': pan(a, 0, -PAN_PAGE, count); return;
        /* Ctrl rather than a letter: n and p already belong to :next and
           :prev, which move between files, and a key that meant something
           else by the same name would be worse than two keystrokes. */
        case 'n': gty_app_command(a, "band next"); return;
        case 'p': gty_app_command(a, "band prev"); return;
        /* Ctrl-R, as vim spells redo.  r alone is free and could have had
           it, but somebody who knows one of these keys knows both. */
        case 'r': do_redo(a); return;
        default:  return;
        }
    }

    switch (ch) {
    /* q closes what is open -- a panel, a selection -- and both of those are
       handled before this.  Reaching here means there was nothing to close,
       and the reason somebody pressed it is almost always that they wanted
       to leave, so say what leaves.
     *
       It used to quit outright.  One mistyped key ended a session that had
       taken a minute to arrange, from a program whose whole purpose is to be
       looked at; there is nothing to save, so what is lost is the view, and
       leaving is the one thing `u` cannot undo.  Saying nothing at all would
       be worse than
       either: a key that silently does nothing looks exactly like a program
       that has stopped responding, which is what the next three presses of
       it would be trying to find out. */
    case 'q': status(a, "q does not quit -- :q does"); break;

    /* Distance is a count -- 10j -- and `.` repeats.  There is deliberately
       no shifted pan key: shift changes what a key does here, it never means
       the same thing with a bigger number in it. */
    case 'h': pan(a, -PAN_STEP, 0, count); break;
    case 'l': pan(a,  PAN_STEP, 0, count); break;
    case 'k': pan(a, 0, -PAN_STEP, count); break;
    case 'j': pan(a, 0,  PAN_STEP, count); break;

    case '=': zoom_center(a, 1.0 / ZOOM_STEP, count); break;
    case '-': zoom_center(a, ZOOM_STEP, count); break;

    case 'g': a->pending_op = 'g'; break;
    case 'G': set_jump(a); a->view.scale = 1.0; after_move(a); break;
    case 's':
        /* Off, then lit color, then the light alone.  Three states on one
           key because they are three answers to one question -- "what does
           the surface look like" -- and the middle one is the one most
           sessions stop at.  A count sets the bearing instead: 45s lights it
           from the northeast, which is the adjustment a reader makes over and
           over while deciding whether a lineament is real. */
        if (count > 0) {
            char cmd[48];
            snprintf(cmd, sizeof cmd, "hillshade az %d", count % 360);
            gty_app_command(a, cmd);
            break;
        }
        a->shade = a->shade == GTY_SHADE_OFF   ? GTY_SHADE_BLEND
                 : a->shade == GTY_SHADE_BLEND ? GTY_SHADE_GRAY
                                              : GTY_SHADE_OFF;
        a->dirty = 1;
        shade_status(a);
        break;
    case 'S':
        /* Turns the light, by 45 degrees a press and a count of them at once.
           A different action from `s` rather than a louder one, which is what
           shift is for -- and it is the one hillshade control worth a key,
           because a feature running along the light disappears in it and the
           only way to know is to move the light. */
        {
            char cmd[48];
            /* Eight forty-fives is a full turn, so a count is taken modulo
               eight -- which is also what keeps 45 * count inside an int for
               a count somebody leant on the keyboard to produce. */
            int  n = (count > 0 ? count : 1) % 8;
            snprintf(cmd, sizeof cmd, "hillshade az %d",
                     ((int)a->shade_az + 45 * n) % 360);
            if (!a->shade) a->shade = GTY_SHADE_BLEND;
            gty_app_command(a, cmd);
        }
        break;
    case 'b':
        a->colorbar = !a->colorbar;
        a->dirty = 1;
        status(a, a->colorbar ? "color scale on" : "color scale off");
        break;
    case 'B':
        /* The alternate buffer, vim's ctrl-^ by a reachable key: B flips
           to where you last were, 2B goes to buffer 2.  Not "more b" --
           the rule that shift means something else, again. */
        if (count > 0) {
            char cmd[24];
            snprintf(cmd, sizeof cmd, "buffer %d", count);
            gty_app_command(a, cmd);
        } else if (a->bufs && a->altbuf != a->curbuf &&
                   a->bufs[a->altbuf].used) {
            gty_buffer_switch(a, a->altbuf);
            buffer_status(a);
        } else {
            status(a, "no alternate buffer   (:e FILE opens one; :h buffers)");
        }
        break;
    case 'd':
        a->hist = !a->hist;
        a->dirty = 1;
        status(a, a->hist ? "distribution on; gray bars are being clipped"
                          : "distribution off");
        break;
    case 'w':
        if (a->nds < 2) {
            status(a, "swipe needs two datasets open");
            break;
        }
        a->swipe = !a->swipe;
        if (a->swipe) a->blink = 0;
        a->dirty = 1;
        swipe_status(a);
        break;
    case 'f': gty_app_command(a, a->blink ? "blink off" : "blink on"); break;
    case 'P': gty_app_command(a, a->curve ? "curve off" : "curve on"); break;
    case 'W':
        gty_app_command(a, a->wiggle > 0.0 ? "wiggle off" : "wiggle on");
        break;
    case '<':
        if (a->swipe) {
            a->swipe_at -= 0.05 * (count > 0 ? count : 1);
            if (a->swipe_at < 0.02) a->swipe_at = 0.02;
            a->dirty = 1;
        } else no_swipe_line(a);
        break;
    case '>':
        if (a->swipe) {
            a->swipe_at += 0.05 * (count > 0 ? count : 1);
            if (a->swipe_at > 0.98) a->swipe_at = 0.98;
            a->dirty = 1;
        } else no_swipe_line(a);
        break;
    case 'I':
        gty_app_command(a, "info");
        break;
    case 'p':
        if (set_readout(a, !a->readout_latlon) != 0)
            status(a, a->raster->crs[0]
                       ? "%s is not a coordinate system this knows"
                       : "%sthe file does not say what its coordinates mean",
                   a->raster->crs);
        else
            status(a, a->readout_latlon
                       ? "position in degrees (%s)"
                       : "position in the file's own coordinates (%s)",
                   a->proj.name[0] ? a->proj.name : a->raster->crs);
        break;

    case 'c': a->cmap = gty_colormap_at(gty_colormap_index(a->cmap) + 1);
              status(a, "cmap %s", a->cmap->name); a->dirty = 1; break;
    case 'C': a->cmap = gty_colormap_at(gty_colormap_index(a->cmap) - 1);
              status(a, "cmap %s", a->cmap->name); a->dirty = 1; break;
    case 'i': a->invert = !a->invert; a->dirty = 1;
              status(a, "colormap %s", a->invert ? "inverted" : "normal"); break;

    case 'a': auto_range(a, a->clip_lo, a->clip_hi); a->dirty = 1; break;
    case 'A': set_full_range(a); a->dirty = 1; status(a, "full range"); break;
    case '[': scale_range(a, 1.0 / 1.25); a->dirty = 1; break;
    case ']': scale_range(a, 1.25); a->dirty = 1; break;
    case '{': shift_range(a, -0.1); a->dirty = 1; break;
    case '}': shift_range(a,  0.1); a->dirty = 1; break;

    case 'm':  a->pending_op = 'm'; break;
    case '\'': a->pending_op = '\''; break;

    case 'x': a->probe_from_mouse = 0; a->dirty = 1; break;

    case 'L':
        a->mode = GTY_MODE_LOOK;
        a->dirty = 1;
        status(a, "look: hjkl work the range, D spreads it, "
                  "L or Escape leaves");
        break;

    /* r, for reorder.  It asks for a second dataset the way w does, but
       not for :layers on -- the draw order is also tab's order, diff's
       pairing and ternary's channels, so moving it is meaningful with the
       stack off.  The layers panel comes up with the mode: the panel is
       live, so each move is watched happening. */
    case 'r':
        if (a->nds < 2) { status(a, "one dataset is the whole stack"); break; }
        a->mode = GTY_MODE_LAYER;
        a->help_which = NULL;
        a->help_kind = GTY_HELP_LAYERS;
        a->help_top = 0;
        render_help(a);
        panel_home(a);
        a->panel = GTY_PANEL_HELP;
        a->dirty = 1;
        status(a, "layers: j lowers, k raises, a count travels, "
                  "r or Escape leaves");
        break;

    case 'u': do_undo(a); break;

    case 'v':
        region_enter(a, 0);
        status(a, "region: hjkl sizes it, a stretches to it, z zooms to it, "
                  "v clears");
        break;
    case 'V':
        region_enter(a, 1);
        status(a, "line: hjkl moves the far end, the profile is along the "
                  "top, V clears");
        break;

    /* `?` opens the manual in most things, and does not here -- the help is
       `:h`, deliberately, because `?` is a search in vim and this program
       borrows vim's grammar rather than its bindings.  What it must not do is
       nothing: a key pressed with a clear intention and answered with silence
       leaves somebody deciding whether the program heard them.  So it says
       where the manual is instead of opening it. */
    case '?':
        status(a, "help is :h -- :h for the index, :h keys for these keys");
        break;

    case ':':
        enter_cmdline(a);
        break;

    default: break;
    }
}

/* Opens the `:` prompt.  Two keys reach it -- `:` in normal mode and `:`
   with a selection up -- and they were the same three assignments twice.
 *
   Clearing the history walk is the part that is not obvious: without it the
   first Up of a session recalls the second-newest line rather than the
   newest, because hist_at is left wherever the previous prompt stopped. */
static void enter_cmdline(gty_app *a)
{
    a->cmd_mode = 1;
    a->cmdlen = 0;
    a->cmdline[0] = 0;
    a->hist_at = a->hist_n;
    a->hist_seed[0] = 0;
    /* The prompt is on the status row and nothing above it moved.  Here
       rather than at the three keys that open it, so a fourth cannot be
       added without it. */
    a->status_dirty = 1;
    /* Cleared on the way in, because the row now shows the line and the
       message together: anything standing there is then something this
       editing session said -- Tab's list of candidates -- rather than
       whatever the last command left behind, which is not an answer to
       what is being typed now. */
    a->status[0] = 0;
}

/* The `:` history: what Up and Down walk through.
 *
 * Vim's rule, because it is the one that stops a long history being useless:
 * Up finds the newest line that *starts with what has been typed*, so `:c`
 * then Up walks the colormaps rather than everything.  With nothing typed
 * every line matches and it is a plain walk back.
 *
 * `dir` is -1 for Up and +1 for Down.  Returns 1 if the line changed. */
/* The half of completion that is the same wherever the words came from:
 * extend the line as far as the candidates agree, and where several do, say
 * which rather than choosing one.
 *
 * Shared by the path completer and the word completer because they were the
 * same twenty lines, with the same two traps waiting in them -- the count of
 * what did not fit, and the list that must be initialized because the loop
 * can break on its first pass.  A second copy is a second place for those to
 * come back. */
static void complete_offer(gty_app *a, char *at, const char *const *names,
                           int n)
{
    size_t common;
    int    i;

    if (n <= 0) return;
    common = strlen(names[0]);
    for (i = 1; i < n; i++) {
        size_t k = 0;
        while (k < common && names[i][k] == names[0][k]) k++;
        common = k;
    }
    if (common > strlen(at) &&
        (int)(at - a->cmdline) + (int)common < (int)sizeof a->cmdline - 1) {
        memcpy(at, names[0], common);
        at[common] = 0;
        a->cmdlen = (int)strlen(a->cmdline);
    }
    if (n > 1) {
        /* Names are long where commands are short -- three files in one
           survey directory are 106 columns between them, and the status line
           is 78.  What is dropped is counted rather than cut off in the
           middle, so a list that does not fit still says how much is
           missing.
         *
           Initialized because the loop can break on its first pass: one name
           too long for the room leaves nothing written, and the "+N more"
           after it would print whatever was on the stack -- into the status
           line, the --print messages ring and the log alike.  Two matches
           and one long survey name is all it takes, and the sanitizer cannot
           see it: an uninitialized read of stack is not out of bounds. */
        char list[96] = "";
        int  k = 0, shown = 0;

        for (i = 0; i < n; i++) {
            int want = (int)strlen(names[i]) + (i ? 1 : 0);

            if (k + want > 60) break;
            k += snprintf(list + k, sizeof list - (size_t)k, "%s%s",
                          i ? " " : "", names[i]);
            shown++;
        }
        if (shown < n)
            status(a, "%s%s+%d more", list, shown ? " " : "", n - shown);
        else
            status(a, "%s", list);
    }
}

/* ------------------------------------------------- what Tab can offer */

/* Where the words come from, for the verbs whose argument is a name rather
 * than a file.  Each fills `out` and returns how many it wrote.
 *
 * Reported from use: "We need a command to set the colorscheme directly.
 * This should be selection by name, with tab complete."  The command was
 * already there -- :cmap NAME, and :c NAME, since cmap allows one letter --
 * and Tab was not: complete_path fired for the five verbs whose argument is
 * a file and every other verb got silence, which reads as a broken key
 * rather than a key that does not apply.
 *
 * A table rather than a branch per verb, because the list is the thing worth
 * seeing at a glance: what a reader can Tab through is exactly what is
 * written here, and a verb missing from it is visible. */
typedef int (*arg_words)(gty_app *a, const char **out, int max);

static int copy_names(const char *const *from, int n,
                      const char **out, int max)
{
    int i, k = 0;

    for (i = 0; i < n && k < max; i++)
        if (from[i]) out[k++] = from[i];
    return k;
}

static int nul_terminated(const char *const *from, const char **out, int max)
{
    int k = 0;

    while (from[k] && k < max) { out[k] = from[k]; k++; }
    return k;
}

static int words_cmap(gty_app *a, const char **out, int max)
{
    int n;
    const char *const *names = cmap_names(&n);
    (void)a;
    return copy_names(names, n, out, max);
}

static int words_gfx(gty_app *a, const char **out, int max)
{
    int n;
    const char *const *names = gty_gfx_names(&n);
    (void)a;
    return copy_names(names, n, out, max);
}

static int words_spread(gty_app *a, const char **out, int max)
{
    (void)a;
    return nul_terminated(SPREAD_NAMES, out, max);
}

static int words_mode(gty_app *a, const char **out, int max)
{
    (void)a;
    return nul_terminated(MODE_NAMES, out, max);
}

static int words_syntax(gty_app *a, const char **out, int max)
{
    int i, n = (int)(sizeof KINDS / sizeof KINDS[0]), k = 0;
    (void)a;

    for (i = 0; i < n && k < max; i++) out[k++] = KINDS[i].name;
    return k;
}

static int words_crs(gty_app *a, const char **out, int max)
{
    static const char *const NAMES[] = { "latlon", "file", NULL };
    (void)a;
    return nul_terminated(NAMES, out, max);
}

/* Topics, and not the hidden ones.  They answer to their exact name on
   purpose -- `agent` is written for a program rather than a person -- and an
   offer is an advertisement, which is the same reason gty_help_nearest leaves
   them out of its suggestions. */
static int words_topic(gty_app *a, const char **out, int max)
{
    int n, i, k = 0;
    const gty_help_topic *t = gty_help_table(&n);
    const gty_help_word  *w;
    (void)a;

    for (i = 0; i < n && k < max; i++)
        if (!t[i].hidden) out[k++] = t[i].name;
    w = gty_help_words(&n);
    for (i = 0; i < n && k < max; i++) out[k++] = w[i].topic.name;
    return k;
}

static int words_ds(gty_app *a, const char **out, int max)
{
    int i, k = 0;

    for (i = 0; i < a->nds && k < max; i++) {
        const char *nm = dataset_name_at(a, i);
        if (nm) out[k++] = nm;
    }
    return k;
}

static int words_buffer(gty_app *a, const char **out, int max)
{
    int i, k = 0;

    if (!a->bufs) return 0;
    for (i = 0; i < GTY_MAX_BUFFERS && k < max; i++) {
        const char *nm = buffer_name_at(a, i);
        if (nm) out[k++] = nm;
    }
    return k;
}

static int words_band(gty_app *a, const char **out, int max)
{
    int i, k = 0;

    if (!a->raster) return 0;
    for (i = 0; i < a->raster->nbands && k < max; i++) {
        const char *nm = band_name_at(a->raster, i);
        if (nm) out[k++] = nm;
    }
    return k;
}

/* The verbs whose argument is a file.  Kept as its own list rather than a
   row in the table below, because the path completer reads a directory and
   splits on separators, which no word source does. */
static const char *const TAKES_FILE[] =
    { "edit", "open", "write", "wq", "log", NULL };

static const struct {
    const char *verb;
    const char *kind;      /* for "no colormap starts with ce" */
    arg_words   words;
} ARG_WORDS[] = {
    { "cmap",   "colormap",         words_cmap   },
    { "help",   "topic",            words_topic  },
    { "spread", "spread",           words_spread },
    { "gfx",    "backend",          words_gfx    },
    { "mode",   "mode",             words_mode   },
    { "syntax", "survey kind",      words_syntax },
    { "crs",    "coordinate word",  words_crs    },
    { "ds",     "dataset",          words_ds     },
    { "buffer", "buffer",           words_buffer },
    { "band",   "band",             words_band   },
};

/* Tab past the verb, where the argument is a file.
 *
 * `arg` is the path as typed; complete_arg has already decided that this
 * verb takes one.  The rest of the line is the path, spaces and all: every
 * command that gets here takes exactly one argument, and half the paths on
 * this system have a space in them -- refusing those would have been a
 * completion that gave up on Program Files.
 *
 * A directory completes with its separator, so Tab walks in without a
 * second key. */
static void complete_path(gty_app *a, char *arg)
{
    char  *base, dir[128], *names[16];
    size_t dlen;
    int    i, n;

    /* Split what has been typed into the directory to read and the part
       of a name to match.  Both separators, because a path typed at this
       prompt comes as often from a shell as from Explorer. */
    base = arg;
    for (i = 0; arg[i]; i++)
        if (arg[i] == '\\' || arg[i] == '/') base = arg + i + 1;
    dlen = (size_t)(base - arg);
    if (dlen >= sizeof dir) return;
    memcpy(dir, arg, dlen);
    dir[dlen] = 0;

    n = gty_dir_list(dir, base, names, 16);
    if (n == 0) {
        status(a, *base ? "nothing here starts with %s" : "nothing here",
               base);
        return;
    }
    if (n < 0) {
        status(a, "cannot read %s", dir[0] ? dir : "this directory");
        return;
    }

    complete_offer(a, base, (const char *const *)names, n);
    for (i = 0; i < n; i++) free(names[i]);
}

/* Tab past the verb: the one place that decides what the argument is.
 *
 * A completion that fires where it cannot help is worse than none -- it
 * makes Tab something to be careful of -- so `:zoom 2<Tab>` must not go
 * looking on disk for a file called 2.  The verb decides, through the
 * resolver rather than a prefix test of my own: :e and :ed and :edit are one
 * command, and a second rule for deciding that would drift from the one the
 * command line already uses.
 *
 * A verb in neither list says so.  Silence is what this used to do for
 * every verb but five, and silence from a key reads as the key being
 * broken rather than as the key not applying. */
static void complete_arg(gty_app *a)
{
    const gty_cmd_doc *cmd;
    char  *arg;
    size_t i;

    arg = strchr(a->cmdline, ' ');
    if (!arg) return;
    *arg = 0;
    cmd = gty_cmd_resolve(a->cmdline, NULL, NULL, 0);
    *arg = ' ';
    if (!cmd) return;
    arg++;

    for (i = 0; TAKES_FILE[i]; i++)
        if (strcmp(cmd->name, TAKES_FILE[i]) == 0) {
            complete_path(a, arg);
            return;
        }

    for (i = 0; i < sizeof ARG_WORDS / sizeof *ARG_WORDS; i++) {
        const char *all[128], *hit[128];
        int         n, k, nh = 0;
        size_t      plen = strlen(arg);

        if (strcmp(cmd->name, ARG_WORDS[i].verb) != 0) continue;
        n = ARG_WORDS[i].words(a, all, 128);
        for (k = 0; k < n; k++)
            if (strncmp(all[k], arg, plen) == 0) hit[nh++] = all[k];
        if (nh == 0) {
            status(a, "no %s starts with %s", ARG_WORDS[i].kind, arg);
            return;
        }
        complete_offer(a, arg, hit, nh);
        return;
    }
    status(a, "Tab has no names for :%s", cmd->name);
}

static int hist_walk(gty_app *a, int dir)
{
    int    i = a->hist_at;
    size_t seed;

    /* The first Up remembers what was being typed, so Down can give it back
       and so there is something to filter on.  Before the length is taken,
       not after: reading it first filtered on the *previous* walk's seed and
       let every line through on the first Up of a prompt. */
    if (a->hist_at == a->hist_n)
        snprintf(a->hist_seed, sizeof a->hist_seed, "%s", a->cmdline);
    seed = strlen(a->hist_seed);

    for (;;) {
        i += dir;
        if (i < 0) return 0;                    /* nothing older matches */
        if (i >= a->hist_n) {                    /* back to what was typed */
            a->hist_at = a->hist_n;
            snprintf(a->cmdline, sizeof a->cmdline, "%s", a->hist_seed);
            a->cmdlen = (int)strlen(a->cmdline);
            return 1;
        }
        if (strncmp(a->hist_line[i], a->hist_seed, seed) == 0) {
            a->hist_at = i;
            snprintf(a->cmdline, sizeof a->cmdline, "%s", a->hist_line[i]);
            a->cmdlen = (int)strlen(a->cmdline);
            return 1;
        }
    }
}

/* Keeps the line that was just run.
 *
 * Not the empty line, and not a repeat of the one before it: pressing Enter
 * twice on the same command is common and filling the history with it is how
 * a history stops being worth walking. */
static void hist_add(gty_app *a, const char *line)
{
    int i;

    if (!*line) return;
    if (a->hist_n > 0 && strcmp(a->hist_line[a->hist_n - 1], line) == 0) return;
    if (a->hist_n == GTY_NHISTORY) {
        for (i = 1; i < GTY_NHISTORY; i++)
            memcpy(a->hist_line[i - 1], a->hist_line[i], sizeof a->hist_line[0]);
        a->hist_n--;
    }
    snprintf(a->hist_line[a->hist_n], sizeof a->hist_line[0], "%s", line);
    a->hist_n++;
}

static void handle_cmdline(gty_app *a, const gty_input_event *ev)
{
    if (ev->kind == GTY_EV_SPECIAL) {
        if (ev->ch == GTY_K_ESC) {
            a->cmd_mode = 0;
            a->status[0] = 0;
            return;
        }
        if (ev->ch == GTY_K_BACKSPACE) {
            if (a->cmdlen == 0) {
                a->cmd_mode = 0;      /* backspace off an empty prompt */
                return;
            }
            a->hist_at = a->hist_n;      /* the walk is over; see hist_walk */
            /* And whatever Tab last answered is about a line that no longer
               exists.  See the note on the same line in the typing path. */
            a->status[0] = 0;
            /* One character, not one byte: a continuation byte on its own is
               not something the user typed and not something they can see. */
            while (a->cmdlen > 0) {
                unsigned char c = (unsigned char)a->cmdline[--a->cmdlen];
                a->cmdline[a->cmdlen] = 0;
                if ((c & 0xc0) != 0x80) break;
            }
            return;
        }
        /* A search borrows the editor and nothing that belongs to commands:
           the history is of commands and Tab completes their names.  Up
           gives back the last word looked for, which is the one piece of
           history a search has. */
        if (a->cmd_mode == 2) {
            if (ev->ch == GTY_K_UP && a->help_pat[0]) {
                snprintf(a->cmdline, sizeof a->cmdline, "%s", a->help_pat);
                a->cmdlen = (int)strlen(a->cmdline);
            }
            if (ev->ch != GTY_K_ENTER) return;
            a->cmd_mode = 0;
            a->status[0] = 0;
            /* An empty line looks for the last word again, as Vim's does. */
            if (a->cmdlen >= (int)sizeof a->help_pat) {
                status(a, "a search is at most %d characters",
                       (int)sizeof a->help_pat - 1);
            } else {
                if (a->cmdlen > 0)
                    snprintf(a->help_pat, sizeof a->help_pat, "%s",
                             a->cmdline);
                help_key(a, 'n', 0);
            }
            a->cmdlen = 0;
            a->cmdline[0] = 0;
            return;
        }
        if (ev->ch == GTY_K_UP || ev->ch == GTY_K_DOWN) {
            if (!hist_walk(a, ev->ch == GTY_K_UP ? -1 : 1) &&
                ev->ch == GTY_K_UP)
                status(a, a->hist_n ? "no earlier command starts with %s"
                                   : "nothing has been typed here yet",
                       a->hist_seed);
            return;
        }
        if (ev->ch == GTY_K_TAB) {
            const char *amb[12];
            int n;

            /* Past the verb, Tab completes the argument -- a path for the
               commands that name a file, and a name for the commands whose
               argument comes from a list this program can enumerate. */
            if (strchr(a->cmdline, ' ')) { complete_arg(a); return; }

            /* A trailing ? or ! is grammar, not part of the name: `:ba?`
               completes to `:bar?` and keeps the question.  Taken off,
               completed, put back -- which is cheaper than teaching the
               completer about a suffix, and keeps the one rule about what
               a command is called in one place.  Without it Tab answered
               "no command starts with bar?", which is true and no help. */
            {
                size_t len = strlen(a->cmdline);
                char   suffix = 0;

                if (len > 1 && (a->cmdline[len - 1] == '?' ||
                                a->cmdline[len - 1] == '!')) {
                    suffix = a->cmdline[len - 1];
                    a->cmdline[len - 1] = 0;
                }
                n = gty_cmd_complete(a->cmdline, (int)sizeof a->cmdline,
                                    amb, 12);
                if (suffix) {
                    len = strlen(a->cmdline);
                    if (len + 2 <= sizeof a->cmdline) {
                        a->cmdline[len] = suffix;
                        a->cmdline[len + 1] = 0;
                    }
                }
            }
            a->cmdlen = (int)strlen(a->cmdline);
            if (n == 0) {
                status(a, "no command starts with %s", a->cmdline);
            } else if (n > 1) {
                char list[160];
                int  i, k = 0;
                for (i = 0; i < n && k < (int)sizeof list - 12; i++)
                    k += snprintf(list + k, sizeof list - (size_t)k, "%s%s",
                                  i ? " " : "", amb[i]);
                status(a, "%s", list);
            }
            return;
        }
        if (ev->ch == GTY_K_ENTER) {
            a->cmd_mode = 0;
            a->status[0] = 0;
            hist_add(a, a->cmdline);
            gty_app_command(a, a->cmdline);
            a->cmdlen = 0;
            a->cmdline[0] = 0;
            return;
        }
        return;
    }
    /* The parser hands over a codepoint; the command line holds UTF-8,
       because that is what a path is here.  Without this, a file the program
       can open from the command line cannot be named at the : prompt. */
    if (ev->kind == GTY_EV_KEY && ev->ch >= 0x20 && ev->ch != 0x7f) {
        char  enc[4];
        int   n = 0, cp = ev->ch;

        if (cp < 0x80) {
            enc[n++] = (char)cp;
        } else if (cp < 0x800) {
            enc[n++] = (char)(0xc0 | (cp >> 6));
            enc[n++] = (char)(0x80 | (cp & 0x3f));
        } else if (cp < 0x10000) {
            enc[n++] = (char)(0xe0 | (cp >> 12));
            enc[n++] = (char)(0x80 | ((cp >> 6) & 0x3f));
            enc[n++] = (char)(0x80 | (cp & 0x3f));
        } else {
            enc[n++] = (char)(0xf0 | (cp >> 18));
            enc[n++] = (char)(0x80 | ((cp >> 12) & 0x3f));
            enc[n++] = (char)(0x80 | ((cp >> 6) & 0x3f));
            enc[n++] = (char)(0x80 | (cp & 0x3f));
        }
        a->hist_at = a->hist_n;          /* editing ends the walk */
        /* A completion's answer belongs to the line it was asked about.
         *
         * Tab writes the names a prefix could still become, and that list
         * stayed on the row while the line went on changing underneath it
         * -- so `:b` then Tab offered five commands, and typing `ar` left
         * all five sitting beside `:bar`, three of which it could no
         * longer be.  A stale answer is worse than none, because it reads
         * as a current one.  The next Tab writes a fresh list; until then
         * the row is the line and nothing else. */
        a->status[0] = 0;
        if (a->cmdlen + n < (int)sizeof a->cmdline) {
            memcpy(a->cmdline + a->cmdlen, enc, (size_t)n);
            a->cmdlen += n;
            a->cmdline[a->cmdlen] = 0;
        } else {
            /* Said, rather than dropped where nobody can see it.  This is
               the rule gty_app_command already states about a command longer
               than its buffer -- half a command is not a smaller command,
               it is a different one -- applied at the end that a person
               reaches, which is the end a paste reaches. */
            status(a, "the command line is full at %d characters",
                   (int)sizeof a->cmdline - 1);
        }
    }
}

static void handle_mouse(gty_app *a, const gty_input_event *ev)
{
    /* Cell coordinates are 1-based and the image starts at the top-left of
       the text area, so the pixel is the middle of that cell. */
    double sx = (ev->col - 0.5) * a->gfx->cell_w;
    double sy = (ev->row - 0.5) * a->gfx->cell_h;

    /* Rows past the bottom of the image are the status line. */
    if (sy >= a->view.h) return;

    switch (ev->mouse_kind) {
    case GTY_MOUSE_WHEEL:
        gty_view_zoom_at(&a->view, ev->wheel > 0 ? 1.0 / ZOOM_STEP : ZOOM_STEP,
                        sx, sy, a->raster->width, a->raster->height);
        after_move(a);
        break;
    case GTY_MOUSE_PRESS:
        a->drag_active = 1;
        a->drag_col = ev->col;
        a->drag_row = ev->row;
        break;
    case GTY_MOUSE_RELEASE:
        a->drag_active = 0;
        break;
    case GTY_MOUSE_MOVE:
        if (a->drag_active) {
            gty_view_pan_screen(&a->view,
                               (double)(a->drag_col - ev->col) * a->gfx->cell_w,
                               (double)(a->drag_row - ev->row) * a->gfx->cell_h);
            a->drag_col = ev->col;
            a->drag_row = ev->row;
            after_move(a);
        }
        break;
    default:
        break;
    }
    a->probe_from_mouse = 1;
    a->probe_sx = sx;
    a->probe_sy = sy;
    a->dirty = 1;
}

/* ------------------------------------------------------------------ undo */

/* A snapshot of everything `u` can put back.  See gty_undo in app.h for what
   is in it and what is deliberately not.
 *
   save_dataset first, because the fields the user changes most -- the
   colormap, the range, the inversion -- live in the working set and belong to
   a slot.  Copying the slots without that would snapshot the state as of the
   last time something else happened to sync them. */
static void undo_capture(gty_app *a, gty_undo *u)
{
    int i;

    save_dataset(a);
    memset(u, 0, sizeof *u);          /* padding too, so memcmp is meaningful */
    u->view = a->view;
    u->cur  = a->cur;
    for (i = 0; i < a->nds; i++) {
        u->ds[i].cmap           = a->ds[i].cmap;
        u->ds[i].vmin           = a->ds[i].vmin;
        u->ds[i].vmax           = a->ds[i].vmax;
        u->ds[i].clip_lo        = a->ds[i].clip_lo;
        u->ds[i].clip_hi        = a->ds[i].clip_hi;
        u->ds[i].invert         = a->ds[i].invert;
        u->ds[i].readout_latlon = a->ds[i].readout_latlon;
        u->ds[i].kind           = (int)a->ds[i].kind;
        u->ds[i].dist           = (int)a->ds[i].dist;
        u->ds[i].shown          = a->ds[i].shown;
        memcpy(u->ds[i].tf, a->ds[i].tf, sizeof u->ds[i].tf);
    }
    u->contour          = a->contour;
    u->contour_index    = a->contour_index;
    u->contour_base     = a->contour_base;
    u->contour_interval = a->contour_interval;
    u->grid             = a->grid;
    u->grid_label       = a->grid_label;
    u->grid_dx          = a->grid_dx;
    u->grid_dy          = a->grid_dy;
    u->grid_ox          = a->grid_ox;
    u->grid_oy          = a->grid_oy;
    u->frame            = a->frame;
    u->shade            = a->shade;
    u->shade_az         = a->shade_az;
    u->shade_alt        = a->shade_alt;
    u->shade_z          = a->shade_z;
    u->colorbar         = a->colorbar;
    u->border           = a->border;
    u->hist             = a->hist;
    u->ternary          = a->ternary;
    u->stack            = a->stack;
    u->diff             = a->diff;
    u->swipe            = a->swipe;
    u->swipe_at         = a->swipe_at;
    u->blink            = a->blink;
    u->curve            = a->curve;
    u->wiggle           = a->wiggle;
}

static void undo_apply(gty_app *a, const gty_undo *u)
{
    int i;

    for (i = 0; i < a->nds; i++) {
        a->ds[i].cmap           = u->ds[i].cmap;
        a->ds[i].vmin           = u->ds[i].vmin;
        a->ds[i].vmax           = u->ds[i].vmax;
        a->ds[i].clip_lo        = u->ds[i].clip_lo;
        a->ds[i].clip_hi        = u->ds[i].clip_hi;
        a->ds[i].invert         = u->ds[i].invert;
        a->ds[i].readout_latlon = u->ds[i].readout_latlon;
        a->ds[i].kind           = (gty_kind)u->ds[i].kind;
        a->ds[i].dist           = (gty_dist)u->ds[i].dist;
        a->ds[i].shown          = u->ds[i].shown;
        memcpy(a->ds[i].tf, u->ds[i].tf, sizeof a->ds[i].tf);
    }
    /* Only if it still exists.  A dataset can be closed after the snapshot
       was taken, and undoing must not select one that has gone. */
    if (u->cur >= 0 && u->cur < a->nds) a->cur = u->cur;
    load_dataset(a);

    a->view             = u->view;
    a->contour          = u->contour;
    a->contour_index    = u->contour_index;
    a->contour_base     = u->contour_base;
    a->contour_interval = u->contour_interval;
    a->grid             = u->grid;
    a->grid_label       = u->grid_label;
    a->grid_dx          = u->grid_dx;
    a->grid_dy          = u->grid_dy;
    a->grid_ox          = u->grid_ox;
    a->grid_oy          = u->grid_oy;
    a->frame            = u->frame;
    a->shade            = u->shade;
    a->shade_az         = u->shade_az;
    a->shade_alt        = u->shade_alt;
    a->shade_z          = u->shade_z;
    a->shade_z_used     = 0.0;        /* measured again from the new view */
    a->colorbar         = u->colorbar;
    a->border           = u->border;
    a->hist             = u->hist;
    a->ternary          = u->ternary;
    a->stack            = u->stack;
    a->diff             = u->diff;
    a->swipe            = u->swipe;
    a->swipe_at         = u->swipe_at;
    a->blink            = u->blink;
    a->curve            = u->curve;
    a->wiggle           = u->wiggle;
    /* Landing in a difference: the live fields were just loaded from the
       slot, which holds the dataset's own presentation on purpose, so the
       difference's borrowed dressing has to be put on again. */
    if (a->diff) borrow_diff(a);
    a->dirty            = 1;
}

/* Pushes onto a stack of GTY_NUNDO, dropping the oldest when it is full.
   Shared by both stacks because they are the same stack twice. */
static void undo_push(gty_undo *stack, int *n, const gty_undo *u)
{
    if (*n == GTY_NUNDO) {
        memmove(stack, stack + 1, (GTY_NUNDO - 1) * sizeof *stack);
        (*n)--;
    }
    stack[(*n)++] = *u;
}

/* Called after every event with the state from before it.
 *
 * A drag is one undo.  The press saves where the view was, the moves are
 * ignored, and the release compares against that -- so dragging across the
 * window is one press of `u` to put back rather than forty.  A click that
 * does not drag compares equal and pushes nothing. */
static void undo_note(gty_app *a, const gty_undo *before)
{
    const gty_undo *from = before;
    gty_undo        now;

    if (a->undo_skip) { a->undo_skip = 0; return; }

    if (a->drag_active) {
        if (!a->drag_saved) { a->drag_from = *before; a->drag_saved = 1; }
        return;
    }
    if (a->drag_saved) { from = &a->drag_from; a->drag_saved = 0; }

    undo_capture(a, &now);
    if (memcmp(from, &now, sizeof now) == 0) return;   /* nothing happened */
    undo_push(a->undo, &a->n_undo, from);
    a->n_redo = 0;              /* a new change forks away from any redo */
}

/* Undo and redo are one move in two directions: pop one stack, push the
   present onto the other, apply what was popped.  They were the same
   twelve lines twice, and the zero-remaining status chose a format with a
   %s and handed it an int -- "the oldest(null)" on this compiler, and
   undefined anywhere. */
static void undo_redo(gty_app *a, int redo)
{
    gty_undo  now;
    gty_undo *from  = redo ? a->redo    : a->undo;
    int     *nfrom = redo ? &a->n_redo : &a->n_undo;
    gty_undo *to    = redo ? a->undo    : a->redo;
    int     *nto   = redo ? &a->n_undo : &a->n_redo;

    if (*nfrom == 0) {
        status(a, "nothing to %s", redo ? "redo" : "undo");
        return;
    }
    undo_capture(a, &now);
    undo_push(to, nto, &now);
    undo_apply(a, &from[--*nfrom]);
    a->undo_skip = 1;
    if (*nfrom)
        status(a, "%s -- %d more, %s", redo ? "redo" : "undo", *nfrom,
               redo ? "u undoes" : "ctrl-r redoes");
    else
        status(a, redo ? "redo -- the newest" : "undo -- the oldest");
}

static void do_undo(gty_app *a) { undo_redo(a, 0); }
static void do_redo(gty_app *a) { undo_redo(a, 1); }

/* A capability reply that arrived after the probe stopped waiting.
 *
 * The probe asks three questions and waits 250 ms.  Over ssh, or on a
 * terminal that is slow to answer, the replies land a moment later -- in the
 * loop, where until now they fell through `default:` and were dropped.  The
 * effect was a viewer that had been told, in so many words, that the terminal
 * draws Sixel, and went on drawing quadrants for the rest of the session with
 * "terminal did not answer" on the status line.  Nothing the user could do
 * recovered it short of restarting geotty, and restarting geotty is what people do
 * instead of reporting a bug.
 *
 * Only when the backend was not named on the command line: --gfx is an
 * instruction, and an instruction does not expire because a reply turned up.
 * And only when the choice would actually change, so a terminal that answers
 * late and agrees says nothing.
 *
 * The color depth is asked again for the same reason: the terminal naming
 * itself is the only evidence that crosses ssh, and it is the evidence that
 * tells mintty from an xterm that really is sixteen colors. */
static void late_capability(gty_app *a, const gty_input_event *ev)
{
    const char *before = a->gfx->name, *want;
    gty_gfx     *g;

    if (ev->kind == GTY_EV_NAME) {
        snprintf(a->caps.name, sizeof a->caps.name, "%s", ev->text);
        a->caps.answered = 1;
        gty_log("event: terminal names itself %s, after the probe gave up",
               a->caps.name);
        if (gty_term_colors_from_name(a->caps.name)) {
            a->dirty = 1;
            gty_log("colors: truecolor, because the terminal says it is %s",
                   a->caps.name);
        }
    } else {
        a->caps.answered = 1;
        a->caps.sixel = ev->ok;
        gty_log("event: device attributes after the probe gave up, sixel=%d",
               ev->ok);
    }

    if (a->gfx_explicit) return;
    want = auto_backend(a);
    if (strcmp(want, before) == 0) return;

    g = gty_gfx_create(want);
    if (!g) return;
    use_backend(a, g);
    /* Said, because the picture is about to change under somebody who did
       not press anything, and a picture that changes by itself is alarming
       unless it says why. */
    status(a, "%s answered late; drawing with %s now",
           a->caps.name[0] ? a->caps.name : "the terminal", g->name);
}

static void dispatch_event(gty_app *a, const gty_input_event *ev)
{
    if (ev->kind == GTY_EV_PIXELSIZE) {
        gty_log("event: pixel size %dx%d", ev->px_w, ev->px_h);
        if (gty_term_set_pixel_size(&a->term, ev->px_w, ev->px_h)) a->dirty = 1;
        sync_cell_size(a);
        return;
    }
    /* Before the command line takes over: these are answers to questions
       geotty asked, not keys, and they arrive whenever the terminal gets round
       to them -- including in the middle of somebody typing a command. */
    if (ev->kind == GTY_EV_NAME || ev->kind == GTY_EV_DA) {
        late_capability(a, ev);
        return;
    }

    if (a->cmd_mode) {
        handle_cmdline(a, ev);
        /* The row alone, where the status line is what belongs on it.
         *
           Claimed unconditionally rather than only when nothing else
           changed: `dirty` wins in the run loop, so a command that redrew
           the picture is unaffected by the claim, and a comparison to
           detect that case was measured to change no behavior at all.
         *
           Where the row is not the status line's, the whole frame is: the
           manual writes its own footer there, and leaving the prompt with
           the panel up has to put the footer back rather than write a
           readout over it. */
        if (gty_status_wanted(a->panel, a->cmd_mode, a->status[0] != 0))
            a->status_dirty = 1;
        else
            a->dirty = 1;
        return;
    }

    switch (ev->kind) {
    case GTY_EV_KEY:
        handle_char(a, ev->ch, ev->mods);
        break;
    case GTY_EV_SPECIAL:
        switch (ev->ch) {
        /* Shift moves by a page -- a named unit, one whole screen -- rather
           than doing what the bare arrow does with a bigger number. */
        case GTY_K_LEFT:
            if (ev->mods & GTY_MOD_SHIFT) pan(a, -PAN_PAGE, 0, a->count);
            else                         handle_char(a, 'h', 0);
            break;
        case GTY_K_RIGHT:
            if (ev->mods & GTY_MOD_SHIFT) pan(a,  PAN_PAGE, 0, a->count);
            else                         handle_char(a, 'l', 0);
            break;
        case GTY_K_UP:
            if (ev->mods & GTY_MOD_SHIFT) pan(a, 0, -PAN_PAGE, a->count);
            else                         handle_char(a, 'k', 0);
            break;
        case GTY_K_DOWN:
            if (ev->mods & GTY_MOD_SHIFT) pan(a, 0,  PAN_PAGE, a->count);
            else                         handle_char(a, 'j', 0);
            break;
        case GTY_K_PGUP:  pan(a, 0, -PAN_PAGE, a->count); break;
        case GTY_K_PGDN:  pan(a, 0,  PAN_PAGE, a->count); break;
        /* Tab is the byte 0x09, which is also Ctrl-I; the parser resolves it
           to GTY_K_TAB before the Ctrl-letter rule, so this is where both
           spellings arrive. */
        case GTY_K_TAB:
            if (a->nds > 1) gty_app_command(a, "next");
            else            status(a, "only one dataset is open");
            break;
        case GTY_K_BACKTAB:
            if (a->nds > 1) gty_app_command(a, "prev");
            break;
        case GTY_K_HOME:  set_jump(a); fit_view(a); after_move(a); break;
        case GTY_K_ESC:
            /* Before the panel: layer mode and its panel went up as one
               thing, and Escape takes both down the same way.  Closing
               only the list would leave j and k still moving layers with
               nothing showing the order they move in. */
            if (a->mode == GTY_MODE_LAYER) { layer_mode_leave(a); break; }
            if (a->panel) { a->panel = GTY_PANEL_NONE; break; }
            /* Out of whatever mode this is, into the plain one.  One key
               for all of them, which is what makes a mode safe to be in:
               there is always the same way out. */
            if (a->mode != GTY_MODE_MOVE) { a->mode = GTY_MODE_MOVE; break; }
            a->count = 0; a->pending_op = 0; a->status[0] = 0;
            break;
        case GTY_K_ENTER:
            /* In a panel Enter follows the reference under the cursor.
               Through handle_char, which is where every other panel key
               arrives: it hands anything to help_key while a panel is up. */
            if (a->panel)             handle_char(a, GTY_K_ENTER, 0);
            else if (GTY_SELECTING(a)) handle_char(a, '\r', 0);
            break;
        default: break;
        }
        break;
    case GTY_EV_MOUSE:
        handle_mouse(a, ev);
        break;
    default:
        break;
    }
    /* Every key redraws.  There is no list of which keys change the picture
       and any such list would drift from the keys themselves -- the same
       argument the undo snapshot in handle_event is built on.
     *
       Unless the event asked for the bottom row alone, which opening the `:`
       prompt does: the prompt is on the status row and the picture above it
       has not moved.  enter_cmdline is the only thing outside the command
       line itself that claims that, and the run loop clears the claim as
       soon as it has drawn, so it cannot be left standing for a later key. */
    if (!a->status_dirty) a->dirty = 1;
}

/* Every event, with the state from before it kept so `u` can go back.
 *
 * Here rather than in the keys, because there is no list of which keys change
 * something and any such list would drift from the keys themselves.  A
 * snapshot before and a comparison after is the whole rule: a key that
 * changed nothing pushes nothing.  It costs a memcpy of a few hundred bytes
 * per keystroke, against a frame that costs milliseconds.
 *
 * A pixel-size reply is not something the user did, so it goes straight
 * through -- and so does everything that happens outside an event, which is
 * how a file reloading underneath the viewer stays off the undo stack. */
static void handle_event(gty_app *a, const gty_input_event *ev)
{
    gty_undo before;
    int     watch = a->nds > 0 && ev->kind != GTY_EV_PIXELSIZE;

    /* A skip left set by an unwrapped caller -- gty_app_command from a test
       or a session line -- must not swallow this event's own note. */
    a->undo_skip = 0;
    if (watch) undo_capture(a, &before);
    dispatch_event(a, ev);
    if (watch) undo_note(a, &before);
}

/* ------------------------------------------------- the panel's own cursor */

/* One line of the panel's wrapped text, and how long it is.
 *
 * The text is a flat buffer of newline-separated lines, so this walks it.
 * That is linear in the line number and is asked a handful of times per
 * keystroke, against a panel of a few thousand lines -- measured below the
 * resolution of the frame it is drawn in, and the alternative is an index to
 * rebuild every time the text is regenerated, which is every frame for the
 * live panels. */
const char *help_line(const gty_app *a, int i, int *len)
{
    const char *p = (const char *)a->help.data;
    const char *end = p + a->help.len;
    int         n = 0;

    *len = 0;
    if (i < 0) return NULL;
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        int         l  = nl ? (int)(nl - p) : (int)(end - p);

        if (n == i) { *len = l; return p; }
        n++;
        if (!nl) break;
        p = nl + 1;
    }
    return NULL;
}

/* A column is a byte offset and moves by whole characters.
 *
 * Bytes because that is what the yank copies and what the renderer measures
 * a prefix of; characters because half a character is not a position.  The
 * manual is ASCII, but a panel showing a file's own metadata is not: a survey
 * under a path with an accent in it puts one on this line. */
static int col_prev(const char *s, int i)
{
    if (i <= 0) return 0;
    i--;
    while (i > 0 && (s[i] & 0xc0) == 0x80) i--;
    return i;
}

static int col_next(const char *s, int len, int i)
{
    if (i >= len) return len;
    i++;
    while (i < len && (s[i] & 0xc0) == 0x80) i++;
    return i;
}

/* The cursor's column, clamped onto whatever line it is now on.
 *
 * Vim's rule, because it is the one that makes j and k usable in a table:
 * the column is remembered as far as the line allows and comes back when a
 * longer line arrives.  Here the memory is help_col itself and this only
 * reports where it lands, so nothing has to be written back on every motion. */
static int col_on(const gty_app *a, int line)
{
    const char *p;
    int         len, c;

    p = help_line(a, line, &len);
    if (!p || len == 0) return 0;
    if (a->help_col >= len) return col_prev(p, len);
    /* Onto a character boundary: a remembered column can land inside a
       multi-byte character on a line that did not have one there. */
    c = a->help_col;
    while (c > 0 && (p[c] & 0xc0) == 0x80) c--;
    return c;
}

void panel_home(gty_app *a)
{
    a->help_cur = a->help_top;
    a->help_col = 0;
    a->help_sel = -1;
    a->help_sel_col = 0;
    a->help_linewise = 0;
}

/* What y takes: the selection, or the cursor's line when there is none.
 *
 * Lines are the wrapped ones, which is to say the ones on the screen.  A
 * yank of what was read has to be what was read -- re-joining the paragraph
 * would hand back text nobody saw, and the wrap is where the reader's eye
 * broke it too. */
void help_yank_text(const gty_app *a, gty_buf *out)
{
    int lo = a->help_cur, hi = a->help_cur;
    int lo_col = 0, hi_col = 0;
    int i;

    if (a->help_sel >= 0) {
        lo = a->help_sel;
        hi = a->help_cur;
        lo_col = a->help_sel_col;
        hi_col = col_on(a, a->help_cur);
        if (lo > hi || (lo == hi && lo_col > hi_col)) {
            int t = lo; lo = hi; hi = t;
            t = lo_col; lo_col = hi_col; hi_col = t;
        }
    }
    if (a->help_sel < 0 || a->help_linewise) {
        for (i = lo; i <= hi; i++) {
            int         len;
            const char *p = help_line(a, i, &len);

            if (!p) break;
            gty_buf_append(out, p, (size_t)len);
            gty_buf_append(out, "\n", 1);
        }
        return;
    }
    for (i = lo; i <= hi; i++) {
        int         len;
        const char *p = help_line(a, i, &len);
        int         from = i == lo ? lo_col : 0;
        int         to   = i == hi ? hi_col : len;

        if (!p) break;
        /* Inclusive of the character under the cursor, which is what the
           block on screen covers -- vim's charwise visual, not a range that
           stops one short of the highlight. */
        if (i == hi) to = col_next(p, len, to);
        if (from > len) from = len;
        if (to > len) to = len;
        if (to > from) gty_buf_append(out, p + from, (size_t)(to - from));
        if (i != hi) gty_buf_append(out, "\n", 1);
    }
}

/* Puts it on the clipboard and says how much went.
 *
 * Said, because a copy is invisible: the picture does not change, and the
 * next paste is where a silent failure would surface -- as whatever was on
 * the clipboard before, which reads as the copy having worked. */
static void help_yank(gty_app *a)
{
    gty_buf txt;
    char   err[128];
    int    lines = 1;
    size_t i;

    memset(&txt, 0, sizeof txt);
    help_yank_text(a, &txt);
    gty_buf_append(&txt, "", 1);            /* the terminator, not content */
    for (i = 0; i + 1 < txt.len; i++)
        if (txt.data[i] == '\n' && i + 2 < txt.len) lines++;
    if (gty_clipboard_set((const char *)txt.data, err, sizeof err) != 0) {
        status(a, "cannot copy -- %s", err);
    } else {
        status(a, "yanked %d line%s, %zu characters", lines,
               lines == 1 ? "" : "s", txt.len - 1);
    }
    gty_buf_free(&txt);
    a->help_sel = -1;
    a->help_linewise = 0;
}

/* Keys while a panel is up.
 *
 * Reading, moving and copying, and nothing else: a help screen that quietly
 * changed the colormap because you pressed c to scroll would be a poor way
 * to learn what c does.  The motions are vim's plain ones -- no operators,
 * no counts beyond a repeat -- because what this is for is reaching a line
 * and taking it away, and every key that does more is a key that can do
 * something unexpected to the dataset behind the panel.
 *
 * This said "no search" until 15 November, on that argument, and the
 * argument did not cover it: a search moves the cursor and touches nothing
 * else, which is what every key here already does.  What it was really
 * keeping out was a second line editor, and / borrows the `:` one. */

/* Where `pat` starts on this line at or after `from`, or -1.
 *
 * `fold` is Vim's smartcase without the option: a pattern typed all in lower
 * case finds either, and one capital in it means the capitals were meant.
 * The manual is why -- "/g" should find the paragraph about G, and "/G"
 * should find the key and not every "g" in "image".  ASCII only; the manual
 * is ASCII, and folding a file's own accented metadata properly is a table
 * this program does not otherwise need. */
static int pat_on(const char *p, int len, int from, const char *pat,
                  int fold)
{
    int n = (int)strlen(pat), k, j;

    for (k = from < 0 ? 0 : from; k + n <= len; k++) {
        for (j = 0; j < n; j++) {
            unsigned char x = (unsigned char)p[k + j];

            if (fold && x >= 'A' && x <= 'Z') x = (unsigned char)(x + 32);
            if (x != (unsigned char)pat[j]) break;
        }
        if (j == n) return k;
    }
    return -1;
}

/* n and N: the next place the panel says it, or the one before.
 *
 * One pass over the text, noting as it goes the first match, the last, the
 * nearest either side of the cursor, and how many there are.  Not a walk
 * outward from the cursor through help_line, which is linear in the line
 * number and would make a miss in a long panel quadratic; and one pass is
 * what makes "3 of 7" free, which is the half of the answer that says
 * whether to keep pressing n.
 *
 * It looks along lines as they are on the screen.  A phrase the fill broke
 * across two lines is not found whole, and the manual says so (:h inspect):
 * the remedy is the rarer of its words. */
static void panel_find(gty_app *a, int dir)
{
    struct { int line, col, nth; } first, last, prev, next, hit;
    const char *pat = a->help_pat;
    const char *p = (const char *)a->help.data;
    const char *end = p + a->help.len;
    int cur = a->help_cur, col = col_on(a, a->help_cur);
    int fold = 1, total = 0, line = 0, wrapped, i;

    if (!pat[0]) {
        status(a, "nothing to look for yet -- / then a word, then Enter");
        return;
    }
    for (i = 0; pat[i]; i++)
        if (pat[i] >= 'A' && pat[i] <= 'Z') fold = 0;

    first.line = last.line = prev.line = next.line = -1;
    first.col = last.col = prev.col = next.col = 0;
    first.nth = last.nth = prev.nth = next.nth = 0;
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        int         len = nl ? (int)(nl - p) : (int)(end - p);
        int         k = -1;

        while ((k = pat_on(p, len, k + 1, pat, fold)) >= 0) {
            total++;
            if (first.line < 0) {
                first.line = line; first.col = k; first.nth = total;
            }
            last.line = line; last.col = k; last.nth = total;
            if (line < cur || (line == cur && k < col)) {
                prev.line = line; prev.col = k; prev.nth = total;
            }
            if (next.line < 0 && (line > cur || (line == cur && k > col))) {
                next.line = line; next.col = k; next.nth = total;
            }
        }
        line++;
        if (!nl) break;
        p = nl + 1;
    }
    if (total == 0) {
        /* And where else to look, when there is somewhere: / is this text
           and :h WORD is every topic, and somebody who has just missed with
           one wants the other. */
        if (a->help_kind == GTY_HELP_INDEX || a->help_kind == GTY_HELP_TOPIC ||
            a->help_kind == GTY_HELP_SEARCH)
            status(a, "%s is not in this text   (:h %s looks in every topic)",
                   pat, pat);
        else
            status(a, "%s is not in this text", pat);
        return;
    }
    hit = dir > 0 ? next : prev;
    wrapped = hit.line < 0;
    if (wrapped) hit = dir > 0 ? first : last;

    if (hit.line == cur && hit.col == col) {
        /* Round the whole text and back to the same place. */
        status(a, "/%s  the only one", pat);
    } else {
        status(a, "/%s  %d of %d%s", pat, hit.nth, total,
               !wrapped ? "" : dir > 0 ? "  -- from the top again"
                                       : "  -- from the end again");
    }
    a->help_cur = hit.line;
    a->help_col = hit.col;
}

/* The topic a line of the manual points at, if it points at one.
 *
 * Two shapes.  Prose says ":h motion", after a space or an opening bracket,
 * and a line may say it several times -- "(:h marks  :h undo)" -- so the one
 * taken is the one the cursor is on or before, and failing that the last on
 * the line: a cursor resting past every reference still means this line.
 * And the index and the search list say "    tu[tor]   A first lesson", where
 * the first word is the topic with its abbreviation bracket in it.
 *
 * A third shape is made by the panel itself.  Prose is filled to the window,
 * and the fill breaks at any space -- including the one inside ":h session",
 * so a line can end in ":h" with the topic at the head of the next.  Found
 * by the test that walks a chain of references: `:h buffers` at eighty
 * columns ends a line "not just this one's  (:h" and the chain stopped
 * there, at a reference that was plainly on the screen.  The word is taken
 * from the next line, which is where the reader's eye goes for it too.
 *
 * Returns 1 and the name, or 0.  The name is not checked here; the caller
 * resolves it, because "this is not a topic" and "this line names nothing"
 * are different things to tell somebody. */
static int help_ref_on(const gty_app *a, int at, int col,
                       char *out, int outsz)
{
    int         len = 0, i, n = 0, found = 0;
    const char *line = help_line(a, at, &len);

    if (!line) return 0;
    for (i = 0; i + 1 < len; i++) {
        const char *w = line;
        int         wl = len, j, e;

        if (line[i] != ':' || line[i + 1] != 'h') continue;
        if (i > 0 && line[i - 1] != ' ' && line[i - 1] != '(') continue;
        if (i + 2 == len) {
            /* The line ends here, so the word is on the next one. */
            w = help_line(a, at + 1, &wl);
            if (!w) continue;
            j = 0;
        } else if (line[i + 2] == ' ') {
            j = i + 3;
        } else {
            continue;                   /* :hillshade, :hist, :help */
        }
        while (j < wl && w[j] == ' ') j++;
        e = j;
        while (e < wl && ((w[e] >= 'a' && w[e] <= 'z') ||
                          (w[e] >= 'A' && w[e] <= 'Z') ||
                          (w[e] >= '0' && w[e] <= '9')))
            e++;
        if (e == j || e - j >= outsz) continue;
        memcpy(out, w + j, (size_t)(e - j));
        out[e - j] = 0;
        found = 1;
        /* On it, or it is the next one.  A word carried over from the
           line below ends past anything the cursor can be before. */
        if (w != line || col < e) return 1;
    }
    if (found) return 1;

    if (a->help_kind != GTY_HELP_INDEX && a->help_kind != GTY_HELP_SEARCH &&
        !(a->help_which &&
          strcmp(((const gty_help_topic *)a->help_which)->name, "words") == 0))
        return 0;
    i = 0;
    while (i < len && line[i] == ' ') i++;
    /* A row of either list is indented four; a heading or a sentence is
       not, and must not be read as a topic called "geotty" or "and". */
    if (i != 4) return 0;
    for (; i < len && line[i] != ' ' && n < outsz - 1; i++)
        if (line[i] != '[' && line[i] != ']') out[n++] = line[i];
    out[n] = 0;
    return n > 0;
}

/* Enter: go where this line points.  Ctrl-O: come back. */
static void help_follow(gty_app *a)
{
    char        name[32];
    int         kind = (int)a->help_kind;
    int         cur = a->help_cur, col = a->help_col, top = a->help_top;
    const void *which = a->help_which;
    char        find[sizeof a->help_find];
    const char *amb[4];
    int         namb = 0;

    memcpy(find, a->help_find, sizeof find);
    if (!help_ref_on(a, a->help_cur, col_on(a, a->help_cur),
                     name, (int)sizeof name)) {
        /* Said, because a key that does nothing reads as a key that is
           broken -- the rule Tab already follows. */
        status(a, "nothing to follow on this line -- Enter opens a "
                  ":h TOPIC the cursor is on");
        return;
    }
    /* Only a topic.  open_help falls back to a word search for anything
       else, which is right for somebody typing and wrong here: a line that
       names no topic should stay where it is rather than become a list. */
    if (!gty_help_resolve(name, amb, &namb, 4)) {
        status(a, "%s is not a topic   (:h for the index)", name);
        return;
    }
    if (open_help(a, name) != 0) return;

    if (a->nhelp_trail == (int)(sizeof a->help_trail /
                                sizeof a->help_trail[0])) {
        memmove(&a->help_trail[0], &a->help_trail[1],
                sizeof a->help_trail - sizeof a->help_trail[0]);
        a->nhelp_trail--;
    }
    a->help_trail[a->nhelp_trail].kind  = kind;
    a->help_trail[a->nhelp_trail].which = which;
    memcpy(a->help_trail[a->nhelp_trail].find, find, sizeof find);
    a->help_trail[a->nhelp_trail].cur = cur;
    a->help_trail[a->nhelp_trail].col = col;
    a->help_trail[a->nhelp_trail].top = top;
    a->nhelp_trail++;
}

static void help_back(gty_app *a)
{
    if (a->nhelp_trail == 0) {
        status(a, "nowhere to go back to -- Enter on a :h TOPIC goes "
                  "forward");
        return;
    }
    a->nhelp_trail--;
    a->help_kind  = a->help_trail[a->nhelp_trail].kind;
    a->help_which = a->help_trail[a->nhelp_trail].which;
    memcpy(a->help_find, a->help_trail[a->nhelp_trail].find,
           sizeof a->help_find);
    render_help(a);
    panel_home(a);
    /* The line it was left on.  Clamped by the caller's `moved` tail, since
       a window resized in between has wrapped the text differently. */
    a->help_cur = a->help_trail[a->nhelp_trail].cur;
    a->help_col = a->help_trail[a->nhelp_trail].col;
    a->help_top = a->help_trail[a->nhelp_trail].top;
    a->status[0] = 0;
}

static void help_key(gty_app *a, int ch, int mods)
{
    int rows = a->term.rows - 1;
    int page = a->term.rows - 2;
    int last_line = a->help_lines - 1;
    int last_top = a->help_lines - rows;
    int n = a->count > 0 ? a->count : 1;
    int len = 0;
    const char *cur;

    if (rows < 1) rows = 1;
    if (page < 1) page = 1;
    if (last_line < 0) last_line = 0;
    if (last_top < 0) last_top = 0;

    if (mods & GTY_MOD_CTRL) {
        if      (ch == 'f') a->help_cur += page * n;
        else if (ch == 'b') a->help_cur -= page * n;
        else if (ch == 'd') a->help_cur += page * n / 2;
        else if (ch == 'u') a->help_cur -= page * n / 2;
        else if (ch == 'o') {
            /* The text has changed under these, so they are taken again. */
            help_back(a);
            last_line = a->help_lines > 0 ? a->help_lines - 1 : 0;
            last_top = a->help_lines - rows;
            if (last_top < 0) last_top = 0;
        }
        else { a->count = 0; return; }
        a->count = 0;
        goto moved;
    }
    if (ch >= '1' && ch <= '9') { a->count = a->count * 10 + (ch - '0'); return; }
    if (ch == '0' && a->count)  { a->count *= 10; return; }

    switch (ch) {
    /* q closes what is open, and a selection is open before the panel is --
       the rule the region already follows, and the reason a bare q has never
       quit: leaving by accident is worse than one more keystroke. */
    case 'q': case GTY_K_ESC:
        if (a->help_sel >= 0) {
            a->help_sel = -1;
            a->help_linewise = 0;
            status(a, "selection cleared");
        } else {
            a->panel = GTY_PANEL_NONE;
        }
        /* A trail belongs to one reading.  Kept past a close, Ctrl-O in
           the next panel opened would go somewhere this one never was. */
        if (!a->panel) a->nhelp_trail = 0;
        break;

    case GTY_K_ENTER:
        help_follow(a);
        a->count = 0;
        a->dirty = 1;
        return;

    case 'j': a->help_cur += n; break;
    case 'k': a->help_cur -= n; break;
    case 'h': a->help_col = col_prev(help_line(a, a->help_cur, &len),
                                     col_on(a, a->help_cur));
              break;
    case 'l': cur = help_line(a, a->help_cur, &len);
              if (cur) a->help_col = col_next(cur, len ? len - 1 : 0,
                                              col_on(a, a->help_cur));
              break;
    case '0': a->help_col = 0; break;
    case '^': cur = help_line(a, a->help_cur, &len);
              if (cur) {
                  int i = 0;
                  while (i < len && cur[i] == ' ') i++;
                  a->help_col = i < len ? i : 0;
              }
              break;
    case '$': a->help_col = GTY_HELP_EOL; break;
    /* g and G take the column with them, as vim's do.  Leaving it where it
       was makes them Ctrl-Home rather than gg: "go to the top" that lands in
       the middle of the first line is not a place anybody asked for, and it
       makes the two keys the one pair whose result depends on what you were
       doing before them. */
    case 'G': a->help_cur = a->count > 0 ? a->count - 1 : last_line;
              a->help_col = 0;
              break;
    case 'g': a->help_cur = 0; a->help_col = 0; break;
    case 'H': a->help_cur = a->help_top; break;
    case 'M': a->help_cur = a->help_top + rows / 2; break;
    case 'L': a->help_cur = a->help_top + rows - 1; break;
    case 'w': cur = help_line(a, a->help_cur, &len);
              if (cur) {
                  int i = col_on(a, a->help_cur);
                  while (i < len && cur[i] != ' ') i++;
                  while (i < len && cur[i] == ' ') i++;
                  a->help_col = i < len ? i : (len ? len - 1 : 0);
              }
              break;
    case 'b': cur = help_line(a, a->help_cur, &len);
              if (cur) {
                  int i = col_on(a, a->help_cur);
                  while (i > 0 && cur[i - 1] == ' ') i--;
                  while (i > 0 && cur[i - 1] != ' ') i--;
                  a->help_col = i;
              }
              break;

    /* v and V, and pressing either again puts the selection down -- the same
       key ending what it started, which is how the region behaves and how
       vim does. */
    case 'v':
    case 'V':
        if (a->help_sel >= 0 && a->help_linewise == (ch == 'V')) {
            a->help_sel = -1;
            a->help_linewise = 0;
            status(a, "selection cleared");
        } else {
            if (a->help_sel < 0) {
                a->help_sel = a->help_cur;
                a->help_sel_col = col_on(a, a->help_cur);
            }
            a->help_linewise = ch == 'V';
            status(a, a->help_linewise
                        ? "selecting lines -- move, y copies"
                        : "selecting -- move, y copies, V for whole lines");
        }
        break;

    case 'y': help_yank(a); break;
    /* Y is yy, as vim spells it: the whole line whatever the column. */
    case 'Y': a->help_sel = a->help_cur;
              a->help_linewise = 1;
              help_yank(a);
              break;

    /* The manual stays up.  Reading it is exactly when the next thing you
       want to type is :h something-else, and closing it to take the command
       meant the screen vanished, the topic arrived, and anyone who wanted a
       third topic did the same dance again.  Vim keeps you in the help
       buffer for the same reason.  The command line is drawn over the
       manual's footer while it is being typed. */
    /* Out here rather than through the redraw below: the manual has not
       scrolled and the picture behind it has not moved, so the prompt costs
       the bottom row and nothing else.  See status_dirty in app.h. */
    case ':': enter_cmdline(a); a->count = 0; return;

    /* The same row and the same editor, with a different Enter.  2 is what
       says which; handle_cmdline comes back here with n when the line is
       entered, so the first hit and every later one are the same code. */
    case '/': enter_cmdline(a); a->cmd_mode = 2; a->count = 0; return;
    case 'n': panel_find(a, 1);  break;
    case 'N': panel_find(a, -1); break;
    default:  break;
    }
    a->count = 0;

moved:
    a->help_cur = GTY_CLAMP(a->help_cur, 0, last_line);
    /* The view follows the cursor rather than the other way round, so a
       motion off the bottom scrolls by exactly what it overshot. */
    if (a->help_cur < a->help_top) a->help_top = a->help_cur;
    if (a->help_cur > a->help_top + rows - 1)
        a->help_top = a->help_cur - rows + 1;
    a->help_top = GTY_CLAMP(a->help_top, 0, last_top);
    a->dirty = 1;
}

/* ------------------------------------------------------------------ setup */

/* Opens every file the command line named, and settles on the first.
 *
 * Out of gty_app_open, which had this loop and a hundred and fifty lines of
 * ordering after it -- and the ordering is the part worth reading, every
 * step of it commented with what it has to come before.  A seventy-line
 * digression in the middle of that is a digression.
 *
 * Returns -1 for anything that went wrong, having said why in `err` or on
 * the status line; the caller unwinds, because it is the one that knows what
 * has been taken so far. */
int open_datasets(gty_app *a, const gty_app_config *cfg,
                  char *err, int errsz)
{
    const char *paths[GTY_MAX_DATASETS];
    int n = 0, i;

    if (cfg->npaths > 0) {
        for (i = 0; i < cfg->npaths && n < GTY_MAX_DATASETS; i++)
            paths[n++] = cfg->paths[i];
    } else if (cfg->path) {
        paths[n++] = cfg->path;
    }
    if (n == 0) {
        snprintf(err, (size_t)errsz, "no dataset named");
        return -1;
    }

    for (i = 0; i < n; i++) {
        gty_dataset *d = &a->ds[i];

        d->raster = gty_raster_open(paths[i], err, errsz);
        if (!d->raster) return -1;
        /* Before the cache exists, so no reader thread can be in the
           middle of a tile while the band it reads changes underneath. */
        if ((cfg->band > 0 || cfg->band_asked) &&
            gty_raster_select_band(d->raster, cfg->band) != 0) {
            /* cfg->band is zero based -- main.c subtracts one, because
               bands are one based everywhere a person can see them.  The
               message has to add it back or it names a band nobody
               asked for: --band 9 used to be refused as band 8. */
            snprintf(err, (size_t)errsz,
                     "%s has %d band%s, so band %d is not there",
                     d->raster->name, d->raster->nbands,
                     d->raster->nbands == 1 ? "" : "s", cfg->band + 1);
            return -1;
        }
        /* One coordinate system per buffer.  Every view translation and
           every comparison -- swipe, difference, ternary -- assumes one
           shared ground, so a dataset in another system is refused with
           directions rather than compared into quiet nonsense.  A dataset
           with no system has nothing to disagree with and is admitted;
           see gty_buffer_admit_crs. */
        if (gty_buffer_admit_crs(a, d->raster) != 0) {
            snprintf(err, (size_t)errsz,
                     "%s is %s and this buffer is %s -- one system per "
                     "buffer; :e %s opens it in its own",
                     d->raster->name, d->raster->crs, a->crs, paths[i]);
            gty_raster_close(d->raster);
            d->raster = NULL;
            return -1;
        }
        d->cache = gty_cache_create(d->raster, a->cache_bytes, a->workers);
        d->clip_lo = 2.0;
        d->clip_hi = 98.0;
        a->nds = i + 1;
        /* What the file turned out to be, as opposed to what it is
           called.  Half of "why does this look wrong" is answered by the
           tiling and the level count alone. */
        gty_log("open: %s  %lldx%lld %s  %d band%s  %dx%d tiles  "
               "%d level%s  nodata=%s  crs=%s",
               d->raster->name,
               (long long)d->raster->width, (long long)d->raster->height,
               d->raster->dtname[0] ? d->raster->dtname
                                    : gty_dt_name(d->raster->dt),
               d->raster->nbands, d->raster->nbands == 1 ? "" : "s",
               d->raster->tile_w, d->raster->tile_h,
               d->raster->nlevels, d->raster->nlevels == 1 ? "" : "s",
               d->raster->has_nodata ? "yes" : "no",
               d->raster->crs[0] ? d->raster->crs : "(none)");
        /* A geotransform with no scale maps every sample to one point,
           so the readout would print the same plausible-looking pair of
           numbers wherever the cursor went, and a distance measured off
           the picture would be zero.  The samples are fine and the
           picture is fine; only the georeferencing is not, so this is
           said rather than refused. */
        {
            gty_geotransform inv;
            if (gty_gt_invert(&d->raster->gt, &inv) != 0) {
                status(a, "%s has no usable geotransform; positions and "
                          "distances will not mean anything",
                       d->raster->name);
                gty_log("open: %s has a geotransform that cannot be "
                       "inverted", d->raster->name);
            }
        }
    }
    a->cur = a->altds = 0;
    a->raster = a->ds[0].raster;
    a->cache = a->ds[0].cache;
    return 0;
}

/* The options that are commands.
 *
   --colors, --syntax, --hillshade, --diff, --ternary and --cmd are all
   spellings of something the `:` line can already do, so each is run through
   the same parser rather than reimplemented beside it: there is no second
   vocabulary to keep in step.  The order is the whole content of this
   function -- --cmd is last so that a command line can override anything the
   flags above it chose, and --diff has to be after the framebuffer has been
   sized, because turning the difference on composes a frame in order to have
   something to stretch the contrast to.
 *
   Returns 0, -1, or -2 for a command line that named something that does not
   exist; the caller turns those into the exit status, and the note at the
   foot of gty_app_open says why the two are told apart. */
/* A composite asked for as an option, refused the way its command is.
 *
   Returns non-zero when the option could not be honored, with err set --
   which gty_app_open turns into exit 1, the status the same refusal already
   had through --cmd.  "the line was fine and the work failed" is what that
   code means, and asking for a ternary image of one file is exactly that. */
static int composite_option(gty_app *a, const char *cmd, const char *opt,
                            char *err, int errsz)
{
    if (gty_app_command(a, cmd) == 0) return 0;
    snprintf(err, (size_t)errsz, "%s: %s", opt, a->status);
    return -1;
}

static int apply_options(gty_app *a, const gty_app_config *cfg,
                         char *err, int errsz)
{
    int c;

    if (cfg->colors_name) {
        char line[48];
        snprintf(line, sizeof line, "colors %s", cfg->colors_name);
        if (gty_app_command(a, line) != 0) {
            snprintf(err, (size_t)errsz, "--colors %s: try true, 256 or 16",
                     cfg->colors_name);
            return -2;
        }
    }
    if (cfg->syntax_name) {
        char line[64];
        snprintf(line, sizeof line, "syntax %s", cfg->syntax_name);
        if (gty_app_command(a, line) != 0) {
            snprintf(err, (size_t)errsz, "--syntax %s: %s", cfg->syntax_name,
                     a->status);
            return -2;
        }
    }
    if (cfg->hillshade) gty_app_command(a, "hillshade on");

    /* The composites, in the order they used to settle in: each of these
       clears the others, so the last one asked for wins, and that was
       ternary over diff over swipe.

       They were guarded -- `if (cfg->diff && a->nds > 1)` -- so an option
       that could not apply was skipped without a word.  `geotty one.tif
       --ternary` drew an ordinary picture, said nothing and exited 0, and a
       script was handed a PNG that is not the picture it asked for with no
       way to tell.  The commands refuse well already, and say how far short
       the situation falls -- "a ternary image needs three datasets open --
       1 open" -- so the guard was the only thing stopping them being asked.
       --swipe did not even go through its command; it set the flag. */
    if (cfg->swipe   && composite_option(a, "swipe on",   "--swipe",
                                         err, errsz)) return -1;
    if (cfg->diff    && composite_option(a, "diff on",    "--diff",
                                         err, errsz)) return -1;
    if (cfg->ternary && composite_option(a, "ternary on", "--ternary",
                                         err, errsz)) return -1;
    if (cfg->rgb     && composite_option(a, "rgb on",     "--rgb",
                                         err, errsz)) return -1;

    /* A session's own lines run before any --cmd, so the command line gets
       the last word over the file.  A line that fails stops the load and
       names itself, exactly as a --cmd does: a session that half-applies
       would look like the state it claims to be and not be it.  buf_busy
       holds the buffer commands off: a session line that opened another
       buffer would clobber the very replay running it. */
    a->buf_busy = 1;
    for (c = 0; c < cfg->nsession_cmds; c++)
        if (gty_app_command(a, cfg->session_cmds[c]) != 0) {
            snprintf(err, (size_t)errsz, "session line \"%.60s\": %s",
                     cfg->session_cmds[c],
                     a->status[0] ? a->status : "not understood");
            a->buf_busy = 0;
            return -1;
        }
    a->buf_busy = 0;

    /* Each one a step, as typing it would be.
     *
       Undo follows events, and --keys is sugar for :normal, which feeds the
       event path -- so a key pressed on the command line pushed a step and a
       command given beside it did not.  Interactively nothing showed,
       because every command arrives as the keys that typed it.  Through the
       options it did:

           geotty --keys j --cmd "cmap turbo" --keys u

       undid the pan *and* the colormap, because the snapshot taken before
       `j` still held viridis and nothing had recorded the change since.  One
       u, two things put back, and the undo topic promises "whatever the last
       key or command changed".

       The session's lines above are deliberately not wrapped: arriving in a
       saved arrangement is not a change to it, which is the rule
       gty_buffer_switch already follows.  The command line is the other case
       -- it is what this run asked for over the top of that -- and `u` after
       `geotty --hillshade survey.gty` should take the light off. */
    for (c = 0; c < cfg->ncmds; c++) {
        gty_undo before;
        int     watch = a->nds > 0;
        int     nu = a->n_undo, nr = a->n_redo;

        if (watch) undo_capture(a, &before);
        if (gty_app_command(a, cfg->cmds[c]) == 0) {
            /* Unless it kept its own books.  --keys is sugar for :normal,
               which feeds the event path, and every event there captures
               and notes for itself.  Noting it again out here pushed a
               second step for the same keystroke -- and undo_note clears
               the redo stack, so `--keys uu --keys ":redo 2"` undid twice
               and then had nothing to redo.  Detected by the counters
               moving rather than by the command's name: any command that
               reaches the event loop is in the same position, and a list
               of which ones do would drift from the ones that do. */
            if (watch && a->n_undo == nu && a->n_redo == nr)
                undo_note(a, &before);
            continue;
        }
        {
            /* The command is echoed so it is clear which of several failed,
               and clipped so that a long one does not bury the reason it
               failed under itself. */
            snprintf(err, (size_t)errsz, "--cmd %.60s%s: %s", cfg->cmds[c],
                     strlen(cfg->cmds[c]) > 60 ? ">" : "",
                     a->status[0] ? a->status : "not understood");
            return -1;
        }
    }
    return 0;
}

int gty_app_open(gty_app *a, const gty_app_config *cfg, char *err, int errsz)
{
    int cols, rows, w, h, workers;

    memset(a, 0, sizeof *a);
    a->undo = gty_xcalloc(GTY_NUNDO, sizeof *a->undo);
    a->redo = gty_xcalloc(GTY_NUNDO, sizeof *a->redo);
    /* Buffer 0 is this workspace; the others arrive by :e -- which may be
       a --cmd, so the array exists before the options run.  A buffer
       parked before the startup baseline is taken gets one at its first
       unpark instead; see buffer.c. */
    a->bufs = gty_xcalloc(GTY_MAX_BUFFERS, sizeof *a->bufs);
    a->bufs[0].used = 1;
    a->nbufs = 1;
    a->curbuf = a->altbuf = 0;
    /* Labels on unless turned off.  A grid with numbers on it says where
       things are; one without says only how far apart they are, which is
       half of what somebody turns a grid on to find out.  Set here rather
       than in whichever path first switches the grid on, so that turning
       them off stays off across a later :grid 1000. */
    a->grid_label = 1;

    /* Two readers keep the queue busy without turning disk access into a
       thread-count experiment; measurement can revise this. */
    workers = cfg->workers < 0 ? 0 : (cfg->workers > 0 ? cfg->workers : 2);
    a->cache_bytes = cfg->cache_bytes ? cfg->cache_bytes : 256u * 1024 * 1024;
    a->workers = workers;

    if (open_datasets(a, cfg, err, errsz) != 0) goto fail;

    /* Recognized or not, this is only ever used to translate a position for
       the readout.  An unrecognized system is not an error: the file's own
       coordinates are still correct and still shown. */
    if (a->raster->has_proj) a->proj = a->raster->proj;
    else                     gty_proj_from_crs(&a->proj, a->raster->crs);

    a->gfx = gty_gfx_create(cfg->gfx_name);
    if (!a->gfx) {
        char hint[160];
        int nn;
        const char *const *names = gty_gfx_names(&nn);
        snprintf(err, (size_t)errsz, "unknown graphics backend: %s%s",
                 cfg->gfx_name,
                 suggest(hint, sizeof hint, cfg->gfx_name, names, nn, 0, NULL));
        goto badvalue;
    }
    /* An explicit --gfx is an instruction, not a preference: only an
       unspecified backend is subject to the capability probe. */
    a->gfx_explicit = cfg->gfx_name && *cfg->gfx_name;

    a->cmap = gty_colormap_by_name(cfg->cmap_name ? cfg->cmap_name : "viridis");
    if (!a->cmap) {
        char hint[160];
        int nn;
        const char *const *names = cmap_names(&nn);
        snprintf(err, (size_t)errsz, "unknown colormap: %s%s", cfg->cmap_name,
                 suggest(hint, sizeof hint, cfg->cmap_name, names, nn, 0, NULL));
        goto badvalue;
    }

    /* Every dataset gets the colormap that was asked for and a contrast found
       from its own data.  Doing it here, once, means switching later is a
       copy rather than a scan -- and a scan would read tiles, which is not
       something a keystroke should do twice for the same file. */
    {
        int i;
        for (i = 0; i < a->nds; i++) { init_slot(a, i); stamp_slot(a, i); }
    }

    gty_term_defaults(&a->term);
    /* --cell here as well as in gty_app_attach_terminal, because a headless
       run never attaches one.  It was applied only there, so `--cell 9x21`
       was accepted, documented as overriding the terminal's answer, and
       silently ignored by every --print and --render -- which are the runs a
       script makes, and the ones where there is no terminal to have asked.
       Both calls are needed: gty_term_init resets the cell, so the answer has
       to be given again after it. */
    if (cfg->cell_w > 0 && cfg->cell_h > 0)
        gty_term_force_cell(&a->term, cfg->cell_w, cfg->cell_h);
    cols = cfg->cols > 0 ? cfg->cols : a->term.cols;
    rows = cfg->rows > 0 ? cfg->rows : a->term.rows;
    a->term.cols = cols;
    a->term.rows = rows;
    a->gfx->viewport(a->gfx, cols, rows - 1, &w, &h);

    /* On by default: a color picture of numbers with no scale beside it is
       a picture, and this is meant to be data. */
    a->colorbar = 1;
    a->border = 1;                        /* see gty_app.border in app.h */
    a->swipe_at = 0.5;
    /* Northwest and forty-five degrees, which is what every shaded-relief map
       since the nineteenth century has used.  It is a convention rather than
       a physical fact -- the sun is never in the north in the northern
       hemisphere -- and it exists because the eye reads a lit-from-above
       picture as raised and a lit-from-below one as sunken, and the top left
       is where "above" is on a page. */
    a->shade_az = 315.0;
    a->shade_alt = 45.0;
    a->shade_z = 0.0;                     /* from the data */
    a->swipe = 0;                         /* --swipe: apply_options */
    a->clip_lo = a->ds[0].clip_lo;
    a->clip_hi = a->ds[0].clip_hi;
    a->cfg_cell_w = cfg->cell_w;
    a->cfg_cell_h = cfg->cell_h;

    gty_input_init(&a->input);
    gty_view_init(&a->view, w, h);
    /* Before the fit, not after: the fit depends on the shape of a screen
       pixel, and a text backend's pixel is nothing like square. */
    sync_cell_size(a);
    /* A file has square pixels whatever backend was configured, and the pixel
       shape has to be settled before any scale is chosen from it -- otherwise
       an explicit --zoom would be quietly adjusted afterward. */
    if (cfg->render_to) gty_view_set_par(&a->view, 1.0);
    fit_view(a);
    /* Before the position, so that clamping sees the scale the caller asked
       for rather than the fitted one. */
    if (cfg->zoom > 0.0) {
        a->view.scale = cfg->zoom;
        gty_view_clamp_scale(&a->view, a->raster->width, a->raster->height);
        a->fb_cell_w = 0;               /* absolute; see :zoom */
        /* The same sentence :zoom says, for the same reason: a scale that was
           not honored is a different picture from the one asked for. */
        if (a->view.scale != cfg->zoom)
            status(a, "zoom %g is out of range; using %g",
                   cfg->zoom, a->view.scale);
    }
    if (cfg->have_goto) {
        goto_world(a, cfg->goto_x, cfg->goto_y);
    } else if (cfg->have_goto_ll) {
        double gx, gy;
        if (gty_proj_from_lonlat(&a->proj, cfg->goto_lon, cfg->goto_lat,
                                &gx, &gy) != 0) {
            snprintf(err, (size_t)errsz,
                     "cannot place degrees: %s is not a coordinate system "
                     "this knows",
                     a->raster->crs[0] ? a->raster->crs : "the file's CRS");
            goto fail;
        }
        goto_world(a, gx, gy);
        /* Opened at a named place, so the readout should be in the units it
           was named in. */
        a->readout_latlon = 1;
    }

    /* A headless render is measured in pixels, not in character cells: there
       is no terminal to have cells.  The view is set up for exactly the frame
       that will be written. */
    if (cfg->render_to) {
        int rw = cfg->render_w > 0 ? cfg->render_w : 1200;
        int rh = cfg->render_h > 0 ? cfg->render_h : 800;
        relayout_view(a, rw, rh);
    }

    /* Before anything is drawn, and before --syntax below picks a colormap,
       so the first frame is already in the right depth. */
    gty_term_detect_colors();
    if (gty_term_colors() == GTY_COLOR_16)
        gty_log("colors: sixteen, from TERM=%s COLORTERM=%s TERM_PROGRAM=%s "
               "-- the terminal may raise this when it names itself",
               getenv("TERM") ? getenv("TERM") : "(unset)",
               getenv("COLORTERM") ? getenv("COLORTERM") : "(unset)",
               getenv("TERM_PROGRAM") ? getenv("TERM_PROGRAM") : "(unset)");
    /* The loaded session's name, set before the options run so that a
       --cmd opening another buffer parks this one under it. */
    if (cfg->session_path)
        snprintf(a->session_path, sizeof a->session_path, "%s",
                 cfg->session_path);
    gty_session_stamp(a);
    {
        int rc = apply_options(a, cfg, err, errsz);
        if (rc != 0) { gty_app_close(a); return rc; }
    }
    /* The status line starts clean: a startup option is not a message, and
       nothing said while the options were being applied is news by the time
       there is a window to read it in.  Nothing is lost -- every message is
       kept in the ring `--print messages` writes out, which is where an
       answer to `--cmd cell` is to be read. */
    a->status[0] = 0;

    /* The state arrived at is the baseline :q measures change against --
       options and session lines included, which is why this comes last: a
       viewer opened, looked at and left alone quits without ceremony, and
       what --cmd set up is arrival, not alteration.  The session's name
       was taken before the options ran -- a --cmd may have moved to
       another buffer, and the name belongs to the workspace the file
       loaded into, not to whichever one the options left current. */
    gty_session_baseline(a);

    a->dirty = 1;
    return 0;

fail:
    /* Everything taken so far is given back.  The process is usually about to
       exit, but a test that opens a hundred bad files should not grow by a
       hundred rasters, and the sanitizer build is the reason to be sure. */
    gty_app_close(a);
    return -1;

    /* The same, for a command line that named something that does not exist.
     *
     * The manual promises a caller that 2 means "the command line was wrong
     * -- an unknown option, an unknown value" and 1 means "the command line
     * was fine and the work failed".  An unknown colormap is an unknown
     * value by that rule and by any other, and it was exiting 1 -- as were
     * an unknown backend, an unknown color depth and an unknown mode --
     * because all four are found after the application has been built and
     * everything from there was one status.  `--print nosuch`, which is the
     * same kind of mistake caught in the argument parser, exits 2.
     *
     * A program driving this one has nothing to go on but the status, so the
     * two kinds are told apart here rather than left to agree by accident. */
badvalue:
    gty_app_close(a);
    return -2;
}

/* Windows Terminal names itself in WT_SESSION and nowhere else.  It matters
   because TERM_PROGRAM is inherited by every child process: start Windows
   Terminal from a WezTerm shell and it arrives claiming to be WezTerm, and
   the iTerm2 protocol it does not implement draws a black screen.  A variable
   that says what terminal you are in is really saying what terminal you were
   in. */
static int terminal_is_wt(void)
{
    return getenv("WT_SESSION") != NULL;
}

/* Whether the terminal draws iTerm2 inline images.
 *
 * There is nothing to ask about the protocol itself -- a terminal that
 * ignores OSC 1337 stays silent, and silence is what success looks like too.
 * So the question becomes which terminal this is, and there are two ways to
 * find out.
 *
 * The good one is XTVERSION: `CSI > 0 q`, answered by the terminal with its
 * own name.  It is a reply to a question, so it describes the terminal on the
 * other end of the wire whatever the environment says, and it crosses an ssh
 * connection.  Measured through ConPTY: WezTerm answers "WezTerm 20240203-..."
 * and Windows Terminal does not answer at all.
 *
 * The fallback is TERM_PROGRAM, which is not a property of the terminal: it
 * is inherited by every child process, so it names the terminal you *were*
 * in -- start Windows Terminal from a WezTerm shell and it arrives claiming
 * to be WezTerm, and the iTerm2 protocol it does not implement draws a black
 * screen.  Hence the WT_SESSION check beside it, and hence preferring the
 * terminal's own answer whenever there is one. */
static int terminal_draws_osc_images(const gty_app *a)
{
    const char *prog;

    if (a->caps.name[0]) {
        /* It named itself, so believe it and stop guessing -- including when
           the name is one we do not recognize, which is a terminal that has
           told us it is not WezTerm rather than one we know nothing about. */
        return strncmp(a->caps.name, "WezTerm", 7) == 0 ||
               strncmp(a->caps.name, "iTerm2", 6) == 0;
    }

    prog = getenv("TERM_PROGRAM");
    return !terminal_is_wt() && prog &&
           (strcmp(prog, "WezTerm") == 0 || strcmp(prog, "iTerm.app") == 0);
}

/* The backend the automatic choice lands on here.  One function, so that what
   the viewer picks and what it suggests can never disagree.

   An advertised capability beats a guess from the environment: Sixel is
   announced in the device attributes, by the terminal itself, in reply to a
   question we asked -- there is nothing stale about it.

   Quadrants, not half-blocks, when it comes to characters.  Twice the pixels
   for the same cells, and measured at 158x43 cells they also cost less to
   send -- 74 KB and 0.49 ms against 145 KB and 0.65 -- because quantizing a
   cell to two colors makes long runs where exact per-subpixel color makes
   none.  The risk that used to argue for half-blocks belongs to sextants: the
   quadrants are Block Elements from Unicode 1.0, and Windows Terminal draws
   them (and tofus every sextant) in a photograph taken for this. */
const char *auto_backend(const gty_app *a)
{
    if (a->caps.sixel) return "sixel";
    if (terminal_draws_osc_images(a)) return "iterm";
    return "quadrant";
}

/* Says so when the backend in use is one the evidence says cannot draw here.
 *
 * This is only ever reached for a backend somebody named -- the automatic
 * choice picks a working one.  Naming a backend is allowed, and sometimes
 * right: the evidence is a device-attributes reply and an environment
 * variable, and both can be wrong.  But a blank window with a working status
 * line is the hardest kind of failure to attribute, and it looks identical to
 * a viewer that is broken.  So say what is known, and name the backend that
 * would draw. */
static void warn_if_backend_is_blind(gty_app *a)
{
    const char *name = a->gfx->name, *alt = auto_backend(a), *why = NULL;
    char whybuf[96], whobuf[32];

    /* A terminal that answered nothing taught us nothing.  Guessing from
       silence is how a working setup gets told it is broken. */
    if (!a->caps.answered) return;

    if (strcmp(name, "sixel") == 0 && !a->caps.sixel)
        /* Whose attributes, though.  On Windows the reply usually comes
           from ConPTY in a fraction of a millisecond, and ConPTY does not
           advertise Sixel whatever the terminal behind it can do -- WezTerm
           implements Sixel and never sees the question.  Saying "no Sixel in
           the device attributes" there is true of the attributes and wrong
           about the terminal, and sends the reader to the wrong project.
           The advice is the same either way, because ConPTY drops the DCS
           the picture would travel in; only the reason changes. */
        why = a->caps.da_local ? "the attributes came from ConPTY"
                               : "no Sixel in the device attributes";
    else if (strcmp(name, "iterm") == 0 && !terminal_draws_osc_images(a)) {
        /* Named, when the terminal named itself: "mintty has no iTerm2
           images" is a sentence somebody can act on, and "no iTerm2 images
           here" is one they have to work out.  The version is dropped -- it
           reads oddly in the middle of a sentence and changes nothing. */
        if (a->caps.name[0]) {
            size_t k = 0;
            while (a->caps.name[k] && a->caps.name[k] != ' ' &&
                   k < sizeof whobuf - 1) {
                whobuf[k] = a->caps.name[k];
                k++;
            }
            whobuf[k] = 0;
            snprintf(whybuf, sizeof whybuf, "%s has no iTerm2 images",
                     whobuf);
        } else {
            /* 86 columns with the remedy on the end, which an
               eighty-column window cuts off.  The honest short form: not
               that it cannot, but that it is not one we know can. */
            snprintf(whybuf, sizeof whybuf,
                     "not a terminal known to draw them");
        }
        why = whybuf;
    }

    if (!why || strcmp(alt, name) == 0) return;

    /* Short enough to survive an eighty-column window, which is where
       somebody is most likely to be reading it.  The long form is in the log
       and in `:h terminal`.
     *
     * Measured rather than eyeballed, because the part that gets clipped is
     * the end, and the end is the remedy.  "ConPTY does not forward APC, so
     * the terminal never sees it" made the line 92 columns and cost the
     * `:gfx iterm` that tells the reader what to do about it. */
    gty_log("gfx: %s may not draw -- %s; %s would draw", name, why, alt);
    status(a, "%s may not draw: %s -- :gfx %s", name, why, alt);
}

/* A dataset that will be slow to look at, said once when it is opened.
 *
 * Out of gty_app_attach_terminal, where it used to live and where only a
 * person could ever hear it.  A run with --render attaches no terminal,
 * so a program got the slowness and none of the sentence: the Arizona
 * ternary is 4629x4658 in one-row strips with no pyramid, and a fit view
 * of it reads all 361 tiles -- 90.2 MB resident, 0.69 s -- with nothing
 * said.  The comment below already argues the point: which backend was
 * chosen is a detail and this is not.
 */
void warn_about_the_dataset(gty_app *a)
{
    /* Said last so it is what the user sees: which backend was chosen is a
       detail, while a dataset that will be slow to look at is not.  The
       threshold is where it starts to matter -- below it the whole raster is
       a handful of tiles and the pyramid would save nothing. */
    if (a->raster->nlevels == 1 &&
        a->raster->width * a->raster->height >
            (int64_t)16 * a->raster->tile_w * a->raster->tile_h)
    {
        /* The remedy is the whole of this message, so it is what has to
           survive the clip -- and what threatens it is not the wording but
           the file name.  Written with the name in it twice this ran to 106
           columns before either was substituted, and 158 with a real one:
           GSQ_Cloncurry_2019_radiometrics_K_percent_filtered.gty is 54
           characters and that is an ordinary name for a survey.  At eighty
           columns the whole gdaladdo line went.
         *
           So the name is not in it.  The status line already carries the
           file name in its own field, and FILE is a word anybody can
           substitute; what could not be reconstructed is the flags and the
           levels, and those are what is kept.  The exact line, with the name
           filled in, goes to the log where there is room for it. */
        /* Unless there is a .ovr beside it that the reader would not use.
         *
           Then the advice above is worse than nothing: gdaladdo on a file
           that has a .ovr updates the .ovr, so somebody following it is
           sent round again if the thing is not a pyramid of this raster at
           all.  What has to be said is that the .ovr is wrong. */
        if (strstr(a->raster->detail, ".ovr ignored")) {
            gty_log("overviews: the .ovr beside %s does not fit it and is "
                   "ignored.  Remove it, and gdaladdo -r average %s 2 4 8 16 "
                   "makes one that does", a->raster->name, a->raster->name);
            status(a, "the .ovr beside this file does not fit it and is "
                      "ignored  (:h formats)");
        } else {
            gty_log("overviews: %s has none, so a zoomed-out view must read "
                   "the full-resolution data.  gdaladdo -r average %s "
                   "2 4 8 16", a->raster->name, a->raster->name);
            /* gdaladdo gives a TIFF a pyramid geotty reads.  A .grd or an .ers
               has nowhere to put one, so the command would run, or refuse,
               and change nothing here. */
            if (strstr(a->raster->detail, "TIFF"))
                status(a, "no overviews -- gdaladdo -r average FILE 2 4 8 16");
            else
                status(a, "no overviews, so a wide view reads every sample  "
                          "(:h formats)");
        }
    }

    /* Said after the pyramid advice, so that where a file earns both this
       is the one on screen.  A pyramid changes how long a frame takes; this
       changes whether the picture is the survey.
     *
       A delimited file with no header, whose two coordinate columns both
       fit inside ninety degrees, cannot be told apart by anything in it --
       pick_xy says so at length and takes the file's own order.  That is a
       guess, and until now it was said only in :info, which is the one
       place somebody who does not already suspect a problem will not look.

       Measured on data\south_africa: africa.xyz has a header and draws
       southern Africa; africa.ast is the same fourteen thousand gravity
       stations without one, and draws the country on its side.  The two
       looked equally confident, and the wrong one still does -- but it now
       says which it is.
     *
       It now also says what to do, which it could not before.  This message
       used to end at the symptom because there was nothing to name: no
       command reordered the columns, and a warning whose only advice is to
       go and use another program is a warning somebody stops reading.
       :swapxy is that command, and naming it is the whole difference
       between a limit and a remedy -- the numbers cannot settle which
       column is which, so the person looking at the picture is the only
       thing that can, and they need to be told they are allowed to.
     *
       Not said once the swap is on: it is the same guess either way round,
       and repeating the offer to somebody who has just taken it reads as
       though it did not work. */
    {
        const gty_vector *v = gty_raster_vector(a->raster);

        if (v && v->order_guessed && !v->swapped)
            status(a, "x and y were guessed; :swapxy if the survey is on "
                      "its side");
    }
}

int gty_app_attach_terminal(gty_app *a, char *err, int errsz)
{
    if (gty_term_init(&a->term) != 0) {
        /* Which one, and what it is instead.  "stdin/stdout is not a
           terminal" named both and blamed neither, which is no help at all
           to the commonest way of arriving here: running geotty directly and
           redirecting the output to capture it. */
        char why[200];

        gty_console_why(why, (int)sizeof why);
        snprintf(err, (size_t)errsz,
                 "%s -- run geotty in a terminal, or ask it a question instead: "
                 "--print WHAT writes an answer and --render FILE.png "
                 "writes a picture", why);
        return -1;
    }
    a->term_active = 1;

    /* Ask before drawing, so the backend is chosen from what the terminal
       says rather than from hope.  A viewer that renders nothing at all is
       far worse than one that falls back to half-blocks. */
    if (a->cfg_cell_w > 0 && a->cfg_cell_h > 0)
        gty_term_force_cell(&a->term, a->cfg_cell_w, a->cfg_cell_h);
    gty_term_probe(&a->term, &a->caps, 250);

    /* The color depth was decided from the environment before the terminal
       was attached, because the first frame has to be drawn in some depth.
       Now the terminal has named itself, which is better evidence and the
       only evidence that crosses ssh -- so ask again.  This can only raise
       the depth, and never over --colors.
     *
     * mintty is why: it is truecolor, hands a native program TERM=xterm
     * and no COLORTERM, and was therefore drawn in sixteen colors. */
    if (gty_term_colors_from_name(a->caps.name))
        gty_log("colors: truecolor, because the terminal says it is %s "
               "(TERM=%s said nothing)", a->caps.name,
               getenv("TERM") ? getenv("TERM") : "(unset)");
    if (!a->gfx_explicit) {
        /* Now that the terminal has answered, pick the backend properly.
           Until this point it is quadrants, which draw everywhere.
         *
           On Windows every console program's output passes through ConPTY,
           which forward unrecognized OSC but drops unrecognized DCS --
           measured, not assumed: the same Sixel bytes draw nothing whether
           this program writes them or `type` does.  The iTerm2 protocol is
           OSC, and it draws.  Which of the two is available depends on the
           ConPTY behind the terminal, so it is asked rather than guessed. */
        const char *prog = getenv("TERM_PROGRAM");
        int is_wt = terminal_is_wt();
        gty_gfx *g = gty_gfx_create(auto_backend(a));

        /* The reason, not just the answer.  "why is this terminal drawing
           blocks" is the single most common thing to have to work out from
           somebody else's machine, and every input to the decision is here. */
        gty_log("gfx: chose %s -- sixel=%d answered=%d "
               "name=%s TERM_PROGRAM=%s WT_SESSION=%s",
               g->name, a->caps.sixel, a->caps.answered,
               a->caps.name[0] ? a->caps.name : "(no reply)",
               prog ? prog : "(unset)", is_wt ? "set" : "(unset)");
        a->gfx->destroy(a->gfx);
        a->gfx = g;
        /* Sextants are half again as much detail as quadrants, and no
           terminal can be asked whether it has the glyphs -- so mention them
           rather than choose them, and do not mention them at all where they
           are known to fail. */
        /* Trimmed to fit: the whole line was 81 columns, and this tail is
           itself the suggestion, so clipping it loses the point of saying
           anything.  The number is kept because it is what makes sextants
           worth trying. */
        /* Only the fallback is worth saying.  A pixel backend that works
           needs no announcement -- it is what the user expected, :stats
           names it, and the status line is one line that the next keystroke
           takes away.  Characters instead of pixels is the case somebody
           has to be told about, because the picture looks different and the
           reason is not on screen. */
        if (!a->caps.sixel && !terminal_draws_osc_images(a)) {
            /* Offered only where they would be an improvement: not on
               Windows Terminal, which has no glyphs for them, and not on a
               cell the 2x3 grid does not divide, where the finer grid is
               bought with rows or columns of unequal size.  Conservative on
               purpose -- somebody can still ask for them, and is told what
               they are getting when they do. */
            const char *more = (is_wt || a->term.cell_w % 2 != 0 ||
                                a->term.cell_h % 3 != 0)
                               ? "" : " (:gfx sextant, 50% finer)";

            if (a->caps.answered)
                status(a, "no pixel graphics here; drawing with quadrants%s",
                       more);
            else
                status(a, "terminal did not answer; drawing with quadrants%s",
                       more);
        }
    } else {
        warn_if_backend_is_blind(a);
    }
    warn_about_the_dataset(a);
    sync_cell_size(a);
    if (!a->caps.px_w) gty_term_query_pixel_size();

    /* The viewport is deliberately left alone here.  gty_app_open has already
       fitted the dataset -- or centered it elsewhere, if --goto was given --
       and draw_frame is what notices the size has changed.  It has to see the
       view as it was in order to tell whether the dataset was framed whole,
       and resizing it here would answer that question wrongly for it. */
    a->dirty = 1;
    return 0;
}

void gty_app_close(gty_app *a)
{
    /* Before anything is torn down, while the numbers still exist. */
    log_stats(a);

    gty_buf_free(&a->help);
    free(a->dbuf);
    free(a->dtmp);
    free(a->tbuf);
    free(a->dcov);
    a->dbuf = a->dtmp = a->tbuf = NULL;
    a->dcov = NULL;
    a->dcap = 0;
    gty_drill_destroy(a->drill);
    a->drill = NULL;
    free(a->curve_v);
    a->curve_v = NULL;
    a->curve_n = a->curve_cap = 0;
    free(a->vbuf);
    free(a->shbuf);
    a->vbuf = a->shbuf = NULL;
    a->shcap = 0;
    free(a->undo);
    free(a->redo);
    a->undo = a->redo = NULL;
    a->n_undo = a->n_redo = 0;
    gty_buf_free(&a->session_base);
    /* The parked buffers' rasters and stacks; the live buffer's are the
       fields this function was already tearing down. */
    gty_buffer_free_parked(a);
    free(a->bufs);
    a->bufs = NULL;
    a->nbufs = 0;
    if (a->gfx) {
        if (a->term_active) {
            gty_buf_clear(&a->out);
            a->gfx->clear(a->gfx, &a->out);
            gty_term_flush(&a->out);
        }
        a->gfx->destroy(a->gfx);
        a->gfx = NULL;
    }
    if (a->term_active) {
        gty_term_shutdown(&a->term);
        a->term_active = 0;
    }
    gty_image_free(&a->img);
    gty_image_free(&a->scratch);
    gty_buf_free(&a->out);
    /* The live copies are aliases into the array, so the array is what gets
       closed and the aliases are only cleared. */
    {
        int i;
        for (i = 0; i < a->nds; i++) {
            gty_cache_destroy(a->ds[i].cache);
            a->ds[i].cache = NULL;
            gty_raster_close(a->ds[i].raster);
            a->ds[i].raster = NULL;
        }
        a->nds = 0;
    }
    a->cache = NULL;
    a->raster = NULL;
}

/* Fed in pieces, and drained between them.
 *
 * The parser's buffer is 256 bytes and, handed more than that at once, keeps
 * the tail and throws the head away -- which is the right answer for a
 * keyboard, where a burst that large is a stuck key or line noise and the
 * newest bytes are the ones that mean anything.
 *
 * It is exactly the wrong answer for a paste.  A terminal writes pasted text
 * to the pty as ordinary characters, the loop reads up to 4 KB in one call,
 * and a path pasted at :e then arrived with its beginning missing: 400
 * characters in, the first 144 gone, no message, and a plausible-looking
 * fragment of a path on the prompt.
 *
 * So the bytes go in at half a buffer at a time and the events come out
 * after each piece, which bounds what can be waiting: at most one unfinished
 * escape sequence, which is tens of bytes.  Nothing is dropped at any length,
 * and the overflow rule above still stands for the case it was written for --
 * a single feed larger than the buffer can now only come from a caller that
 * has one, and there is none. */
void gty_app_handle_input(gty_app *a, const void *bytes, int n)
{
    const char    *p = bytes;
    gty_input_event ev;
    int            off = 0;

    while (off < n) {
        int take = n - off;

        if (take > GTY_INPUT_BUF / 2) take = GTY_INPUT_BUF / 2;
        gty_input_feed(&a->input, p + off, take);
        off += take;
        while (gty_input_next(&a->input, &ev)) handle_event(a, &ev);
    }
}

void gty_app_idle(gty_app *a)
{
    gty_input_event ev;

    /* A bare ESC is only distinguishable from the start of a longer sequence
       by the pause that follows it. */
    if (gty_input_timeout(&a->input, &ev)) handle_event(a, &ev);
}

/* Whether a tile has landed for any dataset since this was last asked, and
 * how many every cache has thrown out.
 *
 * Every cache, because more than one may be on screen.  Asking the current
 * one alone left the right-hand side of a swipe as coarse as its first frame
 * until a key was pressed.  And every cache every time, with no stopping at
 * the first yes: asking is what resets the count. */
int arrivals_all(gty_app *a, int64_t *evictions)
{
    int i, any = 0;

    *evictions = 0;
    for (i = 0; i < a->nds; i++) {
        gty_cache_stats cs;

        if (!a->ds[i].cache) continue;
        if (gty_cache_take_arrivals(a->ds[i].cache)) any = 1;
        gty_cache_get_stats(a->ds[i].cache, &cs);
        *evictions += cs.evictions;
    }
    return any;
}

/* The other one's turn, when it is due.
 *
 * Not under a panel, which covers the picture, and not while a command is
 * being typed, where a whole frame twice a second would be drawn to blink
 * behind the prompt.  Drawn sharp: two frames this close together are
 * otherwise taken for movement, and a softened frame against a sharp one is
 * a difference that is not in the data. */
void blink_turn(gty_app *a, uint64_t now)
{
    if (!a->blink || a->nds < 2 || a->panel || a->cmd_mode) return;
    if (now - a->blink_ns < (uint64_t)a->blink * 1000000ull) return;
    a->blink_ns = now;
    a->blink_side = !a->blink_side;
    a->want_fine = 1;
    a->dirty = 1;
}

void gty_app_run(gty_app *a)
{
    char bytes[4096];

    while (!a->quit) {
        int64_t evictions;
        int     n;

        if (gty_term_poll_size(&a->term)) {
            gty_buf_clear(&a->out);
            a->gfx->clear(a->gfx, &a->out);
            gty_term_clear(&a->out);
            gty_term_flush(&a->out);
            a->dirty = 1;
        }
        if (a->dirty) {
            draw_frame(a);
            a->dirty = 0;
            a->status_dirty = 0;
            /* A spread equal asked before any frame existed is measured
               now that one does.  After the draw rather than before it:
               the first frame is what there is to measure. */
            if (a->equal_pending) {
                a->equal_pending = 0;
                gty_app_command(a, "spread equal");
            }
            /* A read that fails is filled with nodata so the frame can be
               drawn, and that substitution is invisible: a tile that could
               not be read looks exactly like a tile with nothing in it.  Say
               so the first time, and again only if it gets worse -- once per
               frame would bury everything else. */
            {
                gty_cache_stats cs;
                gty_cache_get_stats(a->cache, &cs);
                if (cs.failed > a->read_failures) {
                    a->read_failures = cs.failed;
                    status(a, "%lld tiles could not be read -- shown as "
                              "nodata, which they are not",
                           (long long)cs.failed);
                }
            }
            /* And the other end of the same idea: a frame that did not fully
               reach the terminal.  An image protocol discards a truncated
               payload whole, so the symptom is a picture that is missing or
               torn and nothing on screen to say the bytes are the reason. */
            {
                uint64_t dropped = gty_console_write_dropped();
                if (dropped > a->write_dropped) {
                    a->write_dropped = dropped;
                    status(a, "%llu bytes of a frame could not be written; "
                              "the picture may be torn or missing",
                           (unsigned long long)dropped);
                }
            }
        } else if (a->status_dirty) {
            draw_status_frame(a);
            a->status_dirty = 0;
        }

        /* A tile landing makes the last frame out of date.  While reads are
           outstanding, wake sooner so the picture visibly sharpens.
         *
           Unless it is not going to sharpen.  See `churn` in app.h: when the
           cache cannot hold the view, every redraw evicts what the next one
           needs and this loop never stops.  The count is of input-free
           frames that evicted something, which a viewport merely still
           loading does not do. */
        if (arrivals_all(a, &evictions)) {
            if (evictions > a->last_evictions) a->churn++;
            else                               a->churn = 0;
            a->last_evictions = evictions;

            if (a->churn < GTY_CHURN_MAX) {
                a->dirty = 1;
                a->last_activity_ns = gty_time_ns();
            } else if (!a->churn_said) {
                a->churn_said = 1;
                gty_log("cache: %lld evictions and no progress -- giving up "
                       "on refining this view", (long long)evictions);
                /* 72 columns.  The first draft ran to 106 and was cut at
                   "-- a l" in a 110-column window, which loses the remedy
                   and keeps the complaint -- the one way round that is no
                   use to anybody. */
                status(a, "the cache cannot hold this view -- it will not "
                          "sharpen; raise --cache MB");
            }
        }

        n = gty_console_read(bytes, sizeof bytes, a->pending ? 8 : 33);
        if (n > 0) {
            a->last_activity_ns = gty_time_ns();
            /* A new view may well fit where the last one did not. */
            a->churn = 0;
            a->churn_said = 0;
            gty_app_handle_input(a, bytes, n);
        } else {
            gty_app_idle(a);
        }

        if (a->curve && a->drill && gty_drill_news(a->drill)) a->dirty = 1;

        blink_turn(a, gty_time_ns());

        /* Twice a second, whether anything happened or not: a file rewritten
           while nobody is touching the keyboard is exactly the case this is
           for. */
        if (gty_time_ns() - a->watch_ns >= 500000000ull) {
            a->watch_ns = gty_time_ns();
            gty_app_check_files(a);
        }

        /* Whatever made the last frame coarse has stopped for long enough
           to believe it: draw it once more, sharp.  Timed from the last
           activity rather than counted in polls, because the poll interval
           itself changes -- it shortens while tiles are still arriving, and
           a settle measured in polls would then be four times too quick. */
        if (gty_want_refine(a->coarse_frame, a->dirty, gty_time_ns(),
                           a->last_activity_ns)) {
            a->want_fine = 1;
            a->dirty = 1;
        }
    }
}
