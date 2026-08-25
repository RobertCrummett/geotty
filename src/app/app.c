#include "app/app.h"
#include "app/help.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "platform/platform.h"
#include "util/log.h"
#include "util/png.h"
#include "util/util.h"

#define PAN_STEP      0.10   /* fraction of the viewport for h/j/k/l */
#define PAN_PAGE      1.00   /* a whole screen: Ctrl-F/B, PgUp/Dn, shift-arrow */
#define ZOOM_STEP     1.4142135623730951   /* one octave in two presses */

/* Sets the status line, keeps a copy, and mirrors it to the log.
 *
 * All three from one place on purpose.  A message worth showing the user is
 * worth having in a bug report, and worth being able to scroll back to after
 * the next keystroke has wiped the line. */
static void status(sc_app *a, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(a->status, sizeof a->status, fmt, ap);
    va_end(ap);

    if (!a->status[0]) return;
    snprintf(a->msg[a->nmsg % SC_NMSG], SC_MSGLEN, "%s", a->status);
    a->nmsg++;
    sc_log("status: %s", a->status);
}

/* ------------------------------------------------------------- inspection */

/* Raster coordinates currently being inspected. */
/* Where the readout is pointing, in the raster coordinates of a given view.
   The view is a parameter because while swiping there are two of them, one
   per side, and the answer has to come from the side the cursor is on. */
static void probe_view(const sc_app *a, const sc_view *v,
                       double *rx, double *ry)
{
    double sx = a->probe_from_mouse ? a->probe_sx : a->view.w * 0.5;
    double sy = a->probe_from_mouse ? a->probe_sy : a->view.h * 0.5;
    sc_view_to_raster(v, sx, sy, rx, ry);
}

/* ------------------------------------------------------------- contrast */

/* The colour range a dataset starts with, and what `A` goes back to.
 *
 * A file that records its own range is believed.  Most do not -- only our own
 * writer stores one -- and the placeholder that used to stand in, zero to one,
 * turned a GeoTIFF of counts per second into a solid yellow rectangle.  So the
 * range is estimated from the coarsest pyramid level instead, which is one
 * tile read on a file with overviews. */
static void set_full_range(sc_app *a)
{
    double lo, hi;

    if (a->raster->has_range && a->raster->vmax > a->raster->vmin) {
        a->vmin = a->raster->vmin;
        a->vmax = a->raster->vmax;
        return;
    }
    if (sc_raster_estimate_range(a->raster, &lo, &hi) == 0 && hi > lo) {
        a->vmin = lo;
        a->vmax = hi;
        return;
    }
    /* A raster that is entirely nodata, or one flat value.  Any range shows
       it equally well. */
    a->vmin = 0.0;
    a->vmax = 1.0;
}

/* Contrast from what is on screen, clipping a little off each end.
 *
 * Minimum to maximum is the obvious rule and the wrong one for real data: a
 * radiometric survey has spikes, edge artefacts and the occasional unflagged
 * value, and any one of them squeezes everything of interest into the middle
 * two colours of the ramp.  Two per cent off each end is what every GIS does
 * by default.  The extremes are still one keystroke away, and `:auto 0 100`
 * asks for them explicitly. */
static void auto_range(sc_app *a, double plo, double phi)
{
    double lo, hi;

    if (!sc_render_visible_percentiles(a->cache, a->raster, &a->view,
                                       plo, phi, &lo, &hi)) {
        status(a, a->pending ? "auto: still loading" : "auto: nothing visible");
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

static void shift_range(sc_app *a, double fraction)
{
    double span = a->vmax - a->vmin;
    a->vmin += span * fraction;
    a->vmax += span * fraction;
}

static void scale_range(sc_app *a, double factor)
{
    double mid = (a->vmin + a->vmax) * 0.5;
    double half = (a->vmax - a->vmin) * 0.5 * factor;
    if (half <= 0) half = 1e-12;
    a->vmin = mid - half;
    a->vmax = mid + half;
}

/* Switches the position readout between the file's own coordinates and
   degrees.  Refuses rather than shows nonsense when the system is not one we
   recognise: a wrong coordinate looks exactly like a right one. */
static int set_readout(sc_app *a, int latlon)
{
    if (latlon && a->proj.kind == SC_PROJ_NONE) return -1;
    a->readout_latlon = latlon;
    a->dirty = 1;
    return 0;
}

/* --------------------------------------------------------------- datasets */

static void save_dataset(sc_app *a)
{
    sc_dataset *d = &a->ds[a->cur];

    d->raster = a->raster;
    d->cache = a->cache;
    d->proj = a->proj;
    d->cmap = a->cmap;
    d->vmin = a->vmin;
    d->vmax = a->vmax;
    d->invert = a->invert;
    d->readout_latlon = a->readout_latlon;
    d->clip_lo = a->clip_lo;
    d->clip_hi = a->clip_hi;
}

static void load_dataset(sc_app *a)
{
    const sc_dataset *d = &a->ds[a->cur];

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
static void relink(sc_view *v, const sc_raster *from, const sc_raster *to)
{
    double wx, wy, px_from, px_to;
    sc_geotransform inv;

    if (!from || !to || from == to) return;
    px_from = sc_gt_pixel_width(&from->gt);
    px_to = sc_gt_pixel_width(&to->gt);
    if (!(px_from > 0.0) || !(px_to > 0.0)) return;

    /* An identity transform means the file said nothing about where it is. */
    if (sc_gt_is_identity(&from->gt) || sc_gt_is_identity(&to->gt)) return;
    if (sc_gt_invert(&to->gt, &inv) != 0) return;

    sc_gt_apply(&from->gt, v->cx, v->cy, &wx, &wy);
    sc_gt_apply(&inv, wx, wy, &v->cx, &v->cy);
    /* scale is raster pixels per screen pixel, and a raster pixel is a
       different size on the ground in each file. */
    v->scale *= px_from / px_to;
}

static int switch_dataset(sc_app *a, int to)
{
    sc_raster *from;

    if (to < 0 || to >= a->nds || to == a->cur) return -1;
    save_dataset(a);
    from = a->raster;
    a->cur = to;
    load_dataset(a);
    relink(&a->view, from, a->raster);
    sc_view_clamp_scale(&a->view, a->raster->width, a->raster->height);
    sc_view_clamp(&a->view, a->raster->width, a->raster->height);
    a->dirty = 1;
    return 0;
}

/* Which dataset the swipe shows on the right. */
static int swipe_other(const sc_app *a)
{
    return a->nds > 1 ? (a->cur + 1) % a->nds : a->cur;
}

static int swipe_column(const sc_app *a)
{
    int x = (int)(a->swipe_at * a->img.w + 0.5);

    if (x < 1) x = 1;
    if (x > a->img.w - 1) x = a->img.w - 1;
    return x;
}

/* --------------------------------------------------------------- geometry */

/* Keeps the backend's idea of a screen pixel and the view's idea of its shape
   in step.  A pixel backend takes the terminal's cell size; a text backend
   defines its own subcell grid and must keep it, or mouse coordinates would be
   scaled by the font instead of by the pixels a cell actually shows. */
static void sync_cell_size(sc_app *a)
{
    double pw, ph;

    sc_log("sync_cell_size: term cell %dx%d, gfx %s cell %dx%d%s",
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
    if (pw > 0.0) sc_view_set_par(&a->view, ph / pw);
}

static void fit_view(sc_app *a)
{
    sc_view_fit(&a->view, a->raster->width, a->raster->height);
}

static void after_move(sc_app *a)
{
    sc_view_clamp_scale(&a->view, a->raster->width, a->raster->height);
    sc_view_clamp(&a->view, a->raster->width, a->raster->height);
    a->dirty = 1;
}

static void goto_world(sc_app *a, double x, double y)
{
    sc_geotransform inv;

    if (sc_gt_invert(&a->raster->gt, &inv) != 0) {
        status(a, "geotransform is not invertible");
        return;
    }
    sc_gt_apply(&inv, x, y, &a->view.cx, &a->view.cy);
    after_move(a);
}

/* --------------------------------------------------------------- commands */

static int parse_double(const char *s, double *out)
{
    char *end;
    double v = strtod(s, &end);
    if (end == s) return -1;
    *out = v;
    return 0;
}

/* Folds `src` to `width` columns, breaking at spaces and keeping the
   indentation of the line being broken.
 *
 * Truncating instead would be four lines rather than thirty, and would lose
 * text silently in a narrow window -- which is the one situation where
 * somebody is most likely to be reading the help on a machine they do not
 * control. */
static void wrap_into(sc_buf *dst, const char *src, size_t len, int width)
{
    const char *p = src, *end = src + len;

    if (width < 8) width = 8;

    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        const char *stop = nl ? nl : end;
        int         indent = 0;

        while (p + indent < stop && p[indent] == ' ' && indent < width / 2)
            indent++;

        if (stop - p <= width) {
            sc_buf_append(dst, p, (size_t)(stop - p));
            sc_buf_append(dst, "\n", 1);
        } else {
            int first = 1;
            while (p < stop) {
                int avail = width - (first ? 0 : indent);
                const char *brk;

                if (!first) {
                    int k;
                    for (k = 0; k < indent; k++) sc_buf_append(dst, " ", 1);
                    while (p < stop && *p == ' ') p++;   /* no leading gap */
                }
                if (stop - p <= avail) {
                    sc_buf_append(dst, p, (size_t)(stop - p));
                    sc_buf_append(dst, "\n", 1);
                    break;
                }
                /* Back up to a space; if there is none, break mid-word
                   rather than overflowing. */
                brk = p + avail;
                while (brk > p && *brk != ' ') brk--;
                if (brk == p) brk = p + avail;

                sc_buf_append(dst, p, (size_t)(brk - p));
                sc_buf_append(dst, "\n", 1);
                p = brk;
                first = 0;
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
}

/* Renders the open topic into the panel buffer, wrapped to the window, and
 * counts the lines it came to.
 *
 * The text is generated rather than stored so that the help and the command
 * table cannot disagree; the cost is a few kilobytes of formatting, paid when
 * the panel opens or the window changes width. */
static void render_help(sc_app *a)
{
    sc_buf raw;
    int    width = a->term.cols - 2, i;

    if (width < 20) width = 20;

    memset(&raw, 0, sizeof raw);
    if (a->help_kind == SC_HELP_MESSAGES) {
        int first = a->nmsg > SC_NMSG ? a->nmsg - SC_NMSG : 0;

        sc_buf_printf(&raw, "  Messages\n\n");
        if (a->nmsg == 0)
            sc_buf_printf(&raw, "  nothing yet\n");
        for (i = first; i < a->nmsg; i++)
            sc_buf_printf(&raw, "  %s\n", a->msg[i % SC_NMSG]);
        if (sc_log_path())
            sc_buf_printf(&raw, "\n  also being written to %s\n",
                          sc_log_path());
        else
            sc_buf_printf(&raw, "\n  :log FILE writes these to a file too\n");
    } else if (a->help_which) {
        sc_help_render((const sc_help_topic *)a->help_which, &raw);
    } else {
        sc_help_render_index(&raw);
    }

    a->help.len = 0;
    wrap_into(&a->help, (const char *)raw.data, raw.len, width);
    sc_buf_free(&raw);

    a->help_width = width;
    a->help_lines = 0;
    for (i = 0; i < (int)a->help.len; i++)
        if (a->help.data[i] == '\n') a->help_lines++;
}

static int open_help(sc_app *a, const char *topic)
{
    const char *amb[12];
    int         namb = 0, i;

    a->help_top = 0;
    a->help_which = NULL;
    a->help_kind = SC_HELP_INDEX;

    if (!*topic) {
        /* the index */
    } else {
        const sc_help_topic *t = sc_help_resolve(topic, amb, &namb, 12);

        if (!t) {
            if (namb > 0) {
                char list[160];
                int  k = 0;
                for (i = 0; i < namb && k < (int)sizeof list - 12; i++)
                    k += snprintf(list + k, sizeof list - (size_t)k, "%s%s",
                                  i ? ", " : "", amb[i]);
                status(a, "no help for %s -- did you mean %s", topic, list);
            } else {
                status(a, "no help for %s   (:h for the index)", topic);
            }
            return -1;
        }
        a->help_which = t;
        a->help_kind = SC_HELP_TOPIC;
    }
    (void)i;

    render_help(a);
    a->panel = SC_PANEL_HELP;
    a->dirty = 1;
    a->status[0] = 0;
    return 0;
}

int sc_app_command(sc_app *a, const char *line)
{
    char verb[32];
    const char *rest;
    size_t n = 0;

    while (*line == ' ' || *line == ':') line++;
    while (line[n] && line[n] != ' ' && n < sizeof verb - 1) {
        verb[n] = line[n];
        n++;
    }
    verb[n] = 0;
    rest = line + n;
    while (*rest == ' ') rest++;

    if (!*verb) return 0;

    /* Abbreviations are resolved once, here, so every branch below can
       compare against the canonical spelling and no command has to remember
       its own short forms.  help.c owns which prefixes are allowed. */
    {
        const char       *amb[8];
        int               namb = 0;
        const sc_cmd_doc *cd = sc_cmd_resolve(verb, amb, &namb, 8);

        if (!cd) {
            if (namb > 0) {
                char list[160];
                int  i, k = 0;
                for (i = 0; i < namb && k < (int)sizeof list - 12; i++)
                    k += snprintf(list + k, sizeof list - (size_t)k, "%s%s",
                                  i ? ", " : "", amb[i]);
                status(a, "%s is ambiguous: %s", verb, list);
            } else {
                status(a, "unknown command: %s   (:h commands)", verb);
            }
            return -1;
        }
        snprintf(verb, sizeof verb, "%s", cd->name);
    }

    if (strcmp(verb, "quit") == 0) {
        a->quit = 1;
        return 0;
    }
    if (strcmp(verb, "cmap") == 0) {
        const sc_colormap *cm = sc_colormap_by_name(rest);
        if (!cm) {
            status(a, "unknown colormap: %s", rest);
            return -1;
        }
        a->cmap = cm;
        a->dirty = 1;
        status(a, "cmap %s", cm->name);
        return 0;
    }
    if (strcmp(verb, "range") == 0) {
        double lo, hi;
        char *sp = strchr((char *)rest, ' ');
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
    if (strcmp(verb, "full") == 0)  { set_full_range(a); a->dirty = 1; return 0; }
    if (strcmp(verb, "fit") == 0)   { fit_view(a); after_move(a); return 0; }
    if (strcmp(verb, "goto") == 0) {
        double x, y, lon, lat;
        char *sp;

        /* Degrees are recognised by their hemisphere letters, which is what
           the readout prints -- so a position read off one screen can be
           pasted into another without a second command for the purpose. */
        if (sc_proj_parse_lonlat(rest, &lon, &lat) == 0) {
            if (sc_proj_from_lonlat(&a->proj, lon, lat, &x, &y) != 0) {
                status(a, "cannot place degrees: %s is not a system this knows",
                       a->raster->crs[0] ? a->raster->crs : "the file's CRS");
                return -1;
            }
            goto_world(a, x, y);
            return 0;
        }

        sp = strchr((char *)rest, ' ');
        if (!sp) sp = strchr((char *)rest, ',');
        if (!sp || parse_double(rest, &x) != 0 || parse_double(sp + 1, &y) != 0) {
            status(a, "usage: goto X Y  or  goto 27.3S 147.3E");
            return -1;
        }
        goto_world(a, x, y);
        return 0;
    }
    if (strcmp(verb, "zoom") == 0) {
        double z;
        if (parse_double(rest, &z) != 0 || z <= 0) {
            status(a, "usage: zoom SCALE   (raster pixels per screen pixel)");
            return -1;
        }
        a->view.scale = z;
        after_move(a);
        return 0;
    }
    if (strcmp(verb, "gfx") == 0) {
        sc_gfx *g = sc_gfx_create(rest);
        if (!g) {
            status(a, "unknown backend: %s "
                      "(kitty, sixel, iterm, sextant or ansi)", rest);
            return -1;
        }
        if (a->term_active) {
            a->gfx->clear(a->gfx, &a->out);
            sc_term_flush(&a->out);
        }
        a->gfx->destroy(a->gfx);
        a->gfx = g;
        sync_cell_size(a);
        a->dirty = 1;
        status(a, "gfx %s", g->name);
        return 0;
    }
    if (strcmp(verb, "write") == 0) {
        char werr[256] = {0};

        if (!*rest) {
            status(a, "usage: write FILE.png");
            return -1;
        }
        if (sc_app_write_png(a, rest, werr, sizeof werr) != 0) {
            status(a, "%s", werr);
            return -1;
        }
        status(a, "wrote %s  (%dx%d)", rest, a->img.w, a->img.h);
        return 0;
    }
    if (strcmp(verb, "swipe") == 0) {
        if (a->nds < 2) {
            status(a, "swipe needs two datasets open");
            return -1;
        }
        if (strcmp(rest, "off") == 0)      a->swipe = 0;
        else if (strcmp(rest, "on") == 0)  a->swipe = 1;
        else if (!*rest)                   a->swipe = !a->swipe;
        else {
            double at;
            if (parse_double(rest, &at) != 0 || at < 0.0 || at > 1.0) {
                status(a, "swipe on | off | FRACTION");
                return -1;
            }
            a->swipe = 1;
            a->swipe_at = at;
        }
        a->dirty = 1;
        return 0;
    }
    if (strcmp(verb, "next") == 0 || strcmp(verb, "prev") == 0 ||
        strcmp(verb, "ds") == 0) {
        int to;

        if (a->nds < 2) {
            status(a, "only one dataset is open");
            return -1;
        }
        if (strcmp(verb, "ds") == 0) {
            double v;
            if (parse_double(rest, &v) != 0 || v < 1 || v > a->nds) {
                status(a, "dataset must be between 1 and %d", a->nds);
                return -1;
            }
            to = (int)v - 1;
        } else {
            int step = strcmp(verb, "next") == 0 ? 1 : a->nds - 1;
            to = (a->cur + step) % a->nds;
        }
        if (to == a->cur) return 0;
        switch_dataset(a, to);
        status(a, "%d/%d  %s", a->cur + 1, a->nds, a->raster->name);
        return 0;
    }
    if (strcmp(verb, "cell") == 0) {
        double cw, ch;
        char  *sp2;

        if (!*rest) {
            status(a, "cell %dx%d%s", a->term.cell_w, a->term.cell_h,
                   sc_term_cell_forced(&a->term) ? " (set by hand)"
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
        sc_term_force_cell(&a->term, (int)cw, (int)ch);
        sync_cell_size(a);
        a->dirty = 1;
        status(a, "cell %dx%d", (int)cw, (int)ch);
        return 0;
    }
    if (strcmp(verb, "bar") == 0) {
        if (strcmp(rest, "on") == 0)       a->colorbar = 1;
        else if (strcmp(rest, "off") == 0) a->colorbar = 0;
        else if (!*rest)                   a->colorbar = !a->colorbar;
        else { status(a, "bar on | off"); return -1; }
        a->dirty = 1;
        return 0;
    }
    if (strcmp(verb, "hist") == 0) {
        if (strcmp(rest, "on") == 0)       a->hist = 1;
        else if (strcmp(rest, "off") == 0) a->hist = 0;
        else if (!*rest)                   a->hist = !a->hist;
        else { status(a, "hist on | off"); return -1; }
        a->dirty = 1;
        return 0;
    }
    if (strcmp(verb, "info") == 0) {
        a->panel = SC_PANEL_INFO;
        a->dirty = 1;
        status(a, "any key returns");
        return 0;
    }
    if (strcmp(verb, "crs") == 0) {
        int want_latlon = strcmp(rest, "latlon") == 0 ||
                          strcmp(rest, "lonlat") == 0 ||
                          strcmp(rest, "degrees") == 0 ||
                          strcmp(rest, "wgs84") == 0;

        if (!*rest) {
            status(a, "%s%s%s", a->raster->crs[0] ? a->raster->crs : "no CRS",
                   a->proj.kind != SC_PROJ_NONE ? " -- " : "",
                   a->proj.kind != SC_PROJ_NONE ? a->proj.name : "");
            return 0;
        }
        if (!want_latlon && strcmp(rest, "file") != 0 &&
            strcmp(rest, "native") != 0) {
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
    if (strcmp(verb, "band") == 0) {
        int want = atoi(rest);

        if (a->raster->nbands <= 1) {
            status(a, "%s has one band", a->raster->name);
            return -1;
        }
        /* Bands are numbered from one on the command line and in this
           command, because that is what every other tool does. */
        if (want < 1 || want > a->raster->nbands) {
            status(a, "band must be between 1 and %d", a->raster->nbands);
            return -1;
        }
        /* The cache goes first, and that ordering is the whole point: a
           reader thread may be inside read_tile at this moment, and the band
           it reads is a field of the raster.  sc_cache_destroy joins the
           workers, so after it nothing else is touching the raster -- and
           every cached tile is the wrong band anyway.  Giving the cache a way
           to discard its contents would be more machinery than remaking it. */
        sc_cache_destroy(a->cache);
        a->cache = NULL;
        if (sc_raster_select_band(a->raster, want - 1) != 0) {
            status(a, "cannot select band %d", want);
            a->cache = sc_cache_create(a->raster, a->cache_bytes, a->workers);
            return -1;
        }
        a->cache = sc_cache_create(a->raster, a->cache_bytes, a->workers);
        set_full_range(a);
        save_dataset(a);      /* the slot holds the new cache and range */
        a->dirty = 1;
        status(a, "band %d of %d", want, a->raster->nbands);
        return 0;
    }
    if (strcmp(verb, "help") == 0) return open_help(a, rest);
    if (strcmp(verb, "messages") == 0) {
        a->help_which = NULL;
        a->help_kind = SC_HELP_MESSAGES;
        a->help_top = 0;
        render_help(a);
        /* Opened at the end, where the newest messages are, since that is
           what somebody asking to see them is looking for. */
        a->help_top = a->help_lines - (a->term.rows - 1);
        if (a->help_top < 0) a->help_top = 0;
        a->panel = SC_PANEL_HELP;
        a->dirty = 1;
        return 0;
    }
    if (strcmp(verb, "log") == 0) {
        if (*rest) {
            sc_log_open(rest);
            if (!sc_log_path()) {
                status(a, "cannot write %s", rest);
                return -1;
            }
            sc_log("log opened from the command line");
        }
        status(a, sc_log_path() ? "logging to %s"
                                : "not logging%s   (:h logging)",
               sc_log_path() ? sc_log_path() : "");
        return 0;
    }

    /* Unreachable: sc_cmd_resolve above rejects anything not in the table.
       Kept so that adding a command to help.c and forgetting to implement it
       says so rather than silently doing nothing. */
    status(a, "%s is documented but not implemented", verb);
    return -1;
}

/* ---------------------------------------------------------- region mode */

/* The selection, ordered, in raster samples. */
static void region_box(const sc_app *a, double *x0, double *y0,
                       double *x1, double *y1)
{
    *x0 = SC_MIN(a->anchor_x, a->cur_x);
    *x1 = SC_MAX(a->anchor_x, a->cur_x);
    *y0 = SC_MIN(a->anchor_y, a->cur_y);
    *y1 = SC_MAX(a->anchor_y, a->cur_y);
}

/* Statistics over the box, at the level the screen is drawn from.
 *
 * Reading a finer level than the one being displayed would report numbers the
 * user cannot see, which is a good way to make someone doubt the picture. */
static void region_measure(sc_app *a)
{
    double x0, y0, x1, y1;

    region_box(a, &x0, &y0, &x1, &y1);
    if (!sc_render_stats(a->cache, a->raster,
                         sc_view_level(&a->view, a->raster->nlevels),
                         x0, y0, x1, y1, a->clip_lo, a->clip_hi, &a->vstats))
        a->vstats.n = 0;
}

static void region_enter(sc_app *a)
{
    double rx, ry;

    probe_view(a, &a->view, &rx, &ry);
    a->anchor_x = a->cur_x = rx;
    a->anchor_y = a->cur_y = ry;
    a->visual = 1;
    region_measure(a);
    a->dirty = 1;
}

/* Moves the cursor, and brings the view with it when it would leave.
 *
 * A step is a fortieth of the window rather than a tenth: drawing a box round
 * a feature is finer work than travelling, and a count is there for when it
 * is not -- 20l crosses half the screen. */
static void region_move(sc_app *a, double fx, double fy, int count)
{
    double n = count > 0 ? count : 1;
    double x0, y0, x1, y1, margin;

    a->cur_x += fx * a->view.w * a->view.scale * n / 40.0;
    a->cur_y += fy * a->view.h * sc_view_scale_y(&a->view) * n / 40.0;
    a->cur_x = SC_CLAMP(a->cur_x, 0.0, (double)a->raster->width);
    a->cur_y = SC_CLAMP(a->cur_y, 0.0, (double)a->raster->height);

    /* Follow the cursor rather than letting it walk off the edge. */
    sc_view_bounds(&a->view, &x0, &y0, &x1, &y1);
    margin = (x1 - x0) * 0.05;
    if (a->cur_x < x0 + margin) a->view.cx -= (x0 + margin) - a->cur_x;
    if (a->cur_x > x1 - margin) a->view.cx += a->cur_x - (x1 - margin);
    margin = (y1 - y0) * 0.05;
    if (a->cur_y < y0 + margin) a->view.cy -= (y0 + margin) - a->cur_y;
    if (a->cur_y > y1 - margin) a->view.cy += a->cur_y - (y1 - margin);
    sc_view_clamp(&a->view, a->raster->width, a->raster->height);

    region_measure(a);
    a->dirty = 1;
}

/* Keys while a region is selected.
 *
 * Deliberately few.  The value of the mode is select-then-operate, and every
 * key that does something unrelated to the selection is a key that makes
 * leaving the mode feel necessary before doing anything else. */
static int region_key(sc_app *a, int ch, int mods, int count)
{
    double x0, y0, x1, y1;

    if (mods & SC_MOD_CTRL) return 0;

    switch (ch) {
    case 'h': region_move(a, -1, 0, count); return 1;
    case 'l': region_move(a,  1, 0, count); return 1;
    case 'k': region_move(a, 0, -1, count); return 1;
    case 'j': region_move(a, 0,  1, count); return 1;

    case 'v': case 'q':
        a->visual = 0;
        a->dirty = 1;
        status(a, "region cleared");
        return 1;

    case 'o':
        /* Swap which corner the cursor is on, so a box drawn the wrong way
           can be adjusted from the other end.  vim spells it the same. */
        { double t = a->anchor_x; a->anchor_x = a->cur_x; a->cur_x = t;
          t = a->anchor_y; a->anchor_y = a->cur_y; a->cur_y = t; }
        a->dirty = 1;
        return 1;

    case 'a':
        /* The reason the mode exists: stretch to what is inside the box.
           `a` alone can only ever mean "what is on screen". */
        if (a->vstats.n < 2) { status(a, "nothing measurable in the region"); return 1; }
        a->vmin = a->vstats.lo;
        a->vmax = a->vstats.hi;
        save_dataset(a);
        a->dirty = 1;
        status(a, "contrast %.6g .. %.6g from %d samples in the region",
               a->vmin, a->vmax, a->vstats.n);
        return 1;

    case 'A':
        if (a->vstats.n < 2) { status(a, "nothing measurable in the region"); return 1; }
        a->vmin = a->vstats.min;
        a->vmax = a->vstats.max;
        save_dataset(a);
        a->dirty = 1;
        status(a, "contrast %.6g .. %.6g, the region's full range",
               a->vmin, a->vmax);
        return 1;

    case 'z': case '\r': case '\n':
        region_box(a, &x0, &y0, &x1, &y1);
        if (x1 - x0 < 1e-9 || y1 - y0 < 1e-9) {
            status(a, "the region has no area");
            return 1;
        }
        sc_view_frame(&a->view, x0, y0, x1, y1);
        sc_view_clamp_scale(&a->view, a->raster->width, a->raster->height);
        a->visual = 0;
        after_move(a);
        status(a, "zoomed to the region");
        return 1;

    default:
        return 0;
    }
}

/* ------------------------------------------------------------------ keys */

static void pan(sc_app *a, double fx, double fy, int count)
{
    double n = count > 0 ? count : 1;
    sc_view_pan_screen(&a->view, fx * a->view.w * n, fy * a->view.h * n);
    after_move(a);
}

static void zoom_centre(sc_app *a, double factor, int count)
{
    int n = count > 0 ? count : 1;
    double sx = a->probe_from_mouse ? a->probe_sx : a->view.w * 0.5;
    double sy = a->probe_from_mouse ? a->probe_sy : a->view.h * 0.5;

    for (int i = 0; i < n; i++) sc_view_zoom_at(&a->view, factor, sx, sy);
    after_move(a);
}

static void handle_char(sc_app *a, int ch, int mods);
static void help_key(sc_app *a, int ch, int mods);

/* Which actions `.` will replay.  Everything that changes what is on screen,
   and nothing that opens something expecting a further keystroke: repeating a
   half-typed mark or a command prompt would replay an intention, not an
   action. */
static int is_repeatable(int ch, int mods)
{
    if (mods & SC_MOD_CTRL) return ch == 'f' || ch == 'b';
    switch (ch) {
    case '.': case ':': case 'q': case 'v': /* the repeat itself, and exits */
    case 'm': case '\'': case 'g':          /* awaiting a second keystroke   */
    case 'I':                              /* a panel, dismissed by any key */
        return 0;
    default:
        return ch > 0x20;
    }
}

static void handle_pending(sc_app *a, int ch)
{
    int op = a->pending_op;
    a->pending_op = 0;

    if (op == 'g') {
        if (ch == 'g') { fit_view(a); after_move(a); }
        else status(a, "g%c is not a command", ch);
        return;
    }
    if (op == 'm') {
        if (ch >= 0 && ch < SC_NMARKS) {
            a->marks[ch].cx = a->view.cx;
            a->marks[ch].cy = a->view.cy;
            a->marks[ch].scale = a->view.scale;
            a->marks[ch].set = 1;
            status(a, "mark %c set", ch);
        }
        return;
    }
    if (op == '\'') {
        if (ch >= 0 && ch < SC_NMARKS && a->marks[ch].set) {
            a->view.cx = a->marks[ch].cx;
            a->view.cy = a->marks[ch].cy;
            a->view.scale = a->marks[ch].scale;
            after_move(a);
            status(a, "jumped to mark %c", ch);
        } else {
            status(a, "mark %c is not set", ch);
        }
        return;
    }
}

static void handle_char(sc_app *a, int ch, int mods)
{
    int count = a->count;

    /* The metadata panel is a held key away from anything else, so it takes
       the next keystroke whatever it is -- including q, which should still
       quit.  The manual is different: it scrolls. */
    if (a->panel == SC_PANEL_HELP) { help_key(a, ch, mods); return; }
    if (a->panel) {
        a->panel = SC_PANEL_NONE;
        a->dirty = 1;
        if (ch != 'q') return;
    }

    if (a->pending_op) { handle_pending(a, ch); a->count = 0; return; }

    if (ch >= '1' && ch <= '9') { a->count = a->count * 10 + (ch - '0'); return; }
    if (ch == '0' && a->count)  { a->count *= 10; return; }

    a->count = 0;
    a->status[0] = 0;

    /* `.` replays the last action, which is how far-travel works now that no
       key means "the same thing, but more".  A count on the `.` itself wins
       over the remembered one, as it does in vim: 3j then 10. moves ten. */
    if (ch == '.' && !(mods & SC_MOD_CTRL)) {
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
    if (a->visual && region_key(a, ch, mods, count)) return;

    if (mods & SC_MOD_CTRL) {
        switch (ch) {
        case 'c': a->quit = 1; return;
        case 'l': a->dirty = 1; a->gfx->clear(a->gfx, &a->out); return;
        case 'f': pan(a, 0,  PAN_PAGE, count); return;
        case 'b': pan(a, 0, -PAN_PAGE, count); return;
        default:  return;
        }
    }

    switch (ch) {
    case 'q': a->quit = 1; break;

    /* Distance is a count -- 10j -- and `.` repeats.  There is deliberately
       no shifted pan key: shift changes what a key does here, it never means
       the same thing with a bigger number in it. */
    case 'h': pan(a, -PAN_STEP, 0, count); break;
    case 'l': pan(a,  PAN_STEP, 0, count); break;
    case 'k': pan(a, 0, -PAN_STEP, count); break;
    case 'j': pan(a, 0,  PAN_STEP, count); break;

    case '=': zoom_centre(a, 1.0 / ZOOM_STEP, count); break;
    case '-': zoom_centre(a, ZOOM_STEP, count); break;

    case 'g': a->pending_op = 'g'; break;
    case 'G': a->view.scale = 1.0; after_move(a); break;
    case 'b':
        a->colorbar = !a->colorbar;
        a->dirty = 1;
        status(a, a->colorbar ? "colour scale on" : "colour scale off");
        break;
    case 'd':
        a->hist = !a->hist;
        a->dirty = 1;
        status(a, a->hist ? "distribution on; grey bars are being clipped"
                          : "distribution off");
        break;
    case 'w':
        if (a->nds < 2) {
            status(a, "swipe needs two datasets open");
            break;
        }
        a->swipe = !a->swipe;
        a->dirty = 1;
        if (a->swipe)
            status(a, "swipe: %s | %s   < > moves the line",
                   a->ds[a->cur].raster->name,
                   a->ds[swipe_other(a)].raster->name);
        else
            status(a, "swipe off");
        break;
    case '<':
        if (a->swipe) {
            a->swipe_at -= 0.05 * (count > 0 ? count : 1);
            if (a->swipe_at < 0.02) a->swipe_at = 0.02;
            a->dirty = 1;
        }
        break;
    case '>':
        if (a->swipe) {
            a->swipe_at += 0.05 * (count > 0 ? count : 1);
            if (a->swipe_at > 0.98) a->swipe_at = 0.98;
            a->dirty = 1;
        }
        break;
    case 'I':
        a->panel = SC_PANEL_INFO;
        a->dirty = 1;
        status(a, "any key returns");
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

    case 'c': a->cmap = sc_colormap_at(sc_colormap_index(a->cmap) + 1);
              status(a, "cmap %s", a->cmap->name); a->dirty = 1; break;
    case 'C': a->cmap = sc_colormap_at(sc_colormap_index(a->cmap) - 1);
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

    case 'v':
        region_enter(a);
        status(a, "region: hjkl sizes it, a stretches to it, z zooms to it, "
                  "v clears");
        break;

    case ':':
        a->cmd_mode = 1;
        a->cmdlen = 0;
        a->cmdline[0] = 0;
        break;

    default: break;
    }
}

static void handle_cmdline(sc_app *a, const sc_input_event *ev)
{
    if (ev->kind == SC_EV_SPECIAL) {
        if (ev->ch == SC_K_ESC) {
            a->cmd_mode = 0;
            a->status[0] = 0;
            return;
        }
        if (ev->ch == SC_K_BACKSPACE) {
            if (a->cmdlen == 0) {
                a->cmd_mode = 0;      /* backspace off an empty prompt */
                return;
            }
            /* One character, not one byte: a continuation byte on its own is
               not something the user typed and not something they can see. */
            while (a->cmdlen > 0) {
                unsigned char c = (unsigned char)a->cmdline[--a->cmdlen];
                a->cmdline[a->cmdlen] = 0;
                if ((c & 0xc0) != 0x80) break;
            }
            return;
        }
        if (ev->ch == SC_K_TAB) {
            /* Completes the verb only.  Completing a filename would be a
               second, larger job -- the shell already does that for the
               command line, and :write is the only place it would help. */
            const char *amb[12];
            int n;

            if (strchr(a->cmdline, ' ')) return;   /* past the verb */
            n = sc_cmd_complete(a->cmdline, (int)sizeof a->cmdline, amb, 12);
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
        if (ev->ch == SC_K_ENTER) {
            a->cmd_mode = 0;
            a->status[0] = 0;
            sc_app_command(a, a->cmdline);
            a->cmdlen = 0;
            a->cmdline[0] = 0;
            return;
        }
        return;
    }
    /* The parser hands over a codepoint; the command line holds UTF-8,
       because that is what a path is here.  Without this, a file the program
       can open from the command line cannot be named at the : prompt. */
    if (ev->kind == SC_EV_KEY && ev->ch >= 0x20 && ev->ch != 0x7f) {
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
        if (a->cmdlen + n < (int)sizeof a->cmdline) {
            memcpy(a->cmdline + a->cmdlen, enc, (size_t)n);
            a->cmdlen += n;
            a->cmdline[a->cmdlen] = 0;
        }
    }
}

static void handle_mouse(sc_app *a, const sc_input_event *ev)
{
    /* Cell coordinates are 1-based and the image starts at the top-left of
       the text area, so the pixel is the middle of that cell. */
    double sx = (ev->col - 0.5) * a->gfx->cell_w;
    double sy = (ev->row - 0.5) * a->gfx->cell_h;

    /* Rows past the bottom of the image are the status line. */
    if (sy >= a->view.h) return;

    switch (ev->mouse_kind) {
    case SC_MOUSE_WHEEL:
        sc_view_zoom_at(&a->view, ev->wheel > 0 ? 1.0 / ZOOM_STEP : ZOOM_STEP,
                        sx, sy);
        after_move(a);
        break;
    case SC_MOUSE_PRESS:
        a->drag_active = 1;
        a->drag_col = ev->col;
        a->drag_row = ev->row;
        break;
    case SC_MOUSE_RELEASE:
        a->drag_active = 0;
        break;
    case SC_MOUSE_MOVE:
        if (a->drag_active) {
            sc_view_pan_screen(&a->view,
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

static void handle_event(sc_app *a, const sc_input_event *ev)
{
    if (ev->kind == SC_EV_PIXELSIZE) {
        sc_log("event: pixel size %dx%d", ev->px_w, ev->px_h);
        if (sc_term_set_pixel_size(&a->term, ev->px_w, ev->px_h)) a->dirty = 1;
        sync_cell_size(a);
        return;
    }
    if (a->cmd_mode) { handle_cmdline(a, ev); a->dirty = 1; return; }

    switch (ev->kind) {
    case SC_EV_KEY:
        handle_char(a, ev->ch, ev->mods);
        break;
    case SC_EV_SPECIAL:
        switch (ev->ch) {
        /* Shift moves by a page -- a named unit, one whole screen -- rather
           than doing what the bare arrow does with a bigger number. */
        case SC_K_LEFT:
            if (ev->mods & SC_MOD_SHIFT) pan(a, -PAN_PAGE, 0, a->count);
            else                         handle_char(a, 'h', 0);
            break;
        case SC_K_RIGHT:
            if (ev->mods & SC_MOD_SHIFT) pan(a,  PAN_PAGE, 0, a->count);
            else                         handle_char(a, 'l', 0);
            break;
        case SC_K_UP:
            if (ev->mods & SC_MOD_SHIFT) pan(a, 0, -PAN_PAGE, a->count);
            else                         handle_char(a, 'k', 0);
            break;
        case SC_K_DOWN:
            if (ev->mods & SC_MOD_SHIFT) pan(a, 0,  PAN_PAGE, a->count);
            else                         handle_char(a, 'j', 0);
            break;
        case SC_K_PGUP:  pan(a, 0, -PAN_PAGE, a->count); break;
        case SC_K_PGDN:  pan(a, 0,  PAN_PAGE, a->count); break;
        /* Tab is the byte 0x09, which is also Ctrl-I; the parser resolves it
           to SC_K_TAB before the Ctrl-letter rule, so this is where both
           spellings arrive. */
        case SC_K_TAB:
            if (a->nds > 1) sc_app_command(a, "next");
            else            status(a, "only one dataset is open");
            break;
        case SC_K_BACKTAB:
            if (a->nds > 1) sc_app_command(a, "prev");
            break;
        case SC_K_HOME:  fit_view(a); after_move(a); break;
        case SC_K_ESC:
            if (a->panel) { a->panel = SC_PANEL_NONE; break; }
            if (a->visual) { a->visual = 0; break; }
            a->count = 0; a->pending_op = 0; a->status[0] = 0;
            break;
        case SC_K_ENTER:
            if (a->visual) handle_char(a, '\r', 0);
            break;
        default: break;
        }
        break;
    case SC_EV_MOUSE:
        handle_mouse(a, ev);
        break;
    default:
        break;
    }
    a->dirty = 1;
}

/* ------------------------------------------------------------ status line */

/* How far across something is, on the ground, in a unit a person would use.
   Metres up to ten kilometres and kilometres past it; degrees stay degrees,
   because a fraction of a degree is what a geographic grid is measured in. */
static void format_extent(char *out, int outsz, const sc_raster *r,
                          double w, double h)
{
    if (sc_crs_is_geographic(r->crs))
        snprintf(out, (size_t)outsz, "%.4g x %.4g deg", w, h);
    else if (SC_MAX(w, h) >= 10000.0)
        snprintf(out, (size_t)outsz, "%.4g x %.4g km", w / 1000.0, h / 1000.0);
    else
        snprintf(out, (size_t)outsz, "%.4g x %.4g m", w, h);
}

static void draw_status(sc_app *a, sc_buf *out)
{
    char left[512];
    double rx, ry, wx, wy;
    float value;
    int level;
    int64_t lx, ly;
    char coord[96];
    char valtxt[48];
    int n;
    /* While swiping, the readout answers for the side the cursor is on --
       otherwise hovering over the right-hand image reports the left-hand
       file's value, which is the one thing a comparison must not do. */
    const sc_dataset *probe = &a->ds[a->cur];
    sc_view pv = a->view;

    if (a->swipe && a->nds > 1 && a->probe_from_mouse &&
        a->probe_sx >= swipe_column(a)) {
        probe = &a->ds[swipe_other(a)];
        relink(&pv, a->raster, probe->raster);
    }
    level = sc_view_level(&pv, probe->raster->nlevels);

    probe_view(a, &pv, &rx, &ry);
    sc_gt_apply(&probe->raster->gt, rx, ry, &wx, &wy);
    /* Either the file's own coordinates or the same place in degrees; which
       one is showing is named, because two pairs of numbers that both look
       plausible are worse than one. */
    if (a->readout_latlon) {
        double lon, lat;
        if (sc_proj_to_lonlat(&probe->proj, wx, wy, &lon, &lat) == 0)
            sc_proj_format_lonlat(coord, sizeof coord, lon, lat);
        else
            snprintf(coord, sizeof coord, "?");
    } else {
        sc_format_coord(coord, sizeof coord, probe->raster->crs, wx, wy);
    }

    lx = (int64_t)floor(rx / (double)((int64_t)1 << level));
    ly = (int64_t)floor(ry / (double)((int64_t)1 << level));
    if (rx < 0 || ry < 0 || rx >= probe->raster->width ||
        ry >= probe->raster->height)
        snprintf(valtxt, sizeof valtxt, "--");
    else if (!sc_render_sample_try(probe->cache, probe->raster, level,
                                   lx, ly, &value))
        snprintf(valtxt, sizeof valtxt, "...");
    else if (sc_raster_is_nodata(probe->raster, value))
        snprintf(valtxt, sizeof valtxt, "nodata");
    else
        snprintf(valtxt, sizeof valtxt, "%.6g", (double)value);

    sc_term_move(out, a->term.rows, 1);
    sc_term_reset_style(out);
    sc_term_clear_line(out);

    if (a->cmd_mode) {
        sc_buf_printf(out, ":%s", a->cmdline);
        return;
    }
    if (a->status[0]) {
        sc_buf_printf(out, "%.*s", a->term.cols, a->status);
        return;
    }

    /* A region on screen replaces the readout with what the region is: how
       big it is on the ground, and what is inside it.  The value under one
       cursor is the wrong thing to report when the user has just drawn a box
       around several million of them. */
    if (a->visual) {
        double x0, y0, x1, y1;
        char   dims[64], ground[48] = "";

        region_box(a, &x0, &y0, &x1, &y1);
        snprintf(dims, sizeof dims, "%.0fx%.0f", x1 - x0, y1 - y0);
        if (!sc_gt_is_identity(&a->raster->gt))
            format_extent(ground, sizeof ground, a->raster,
                          (x1 - x0) * sc_gt_pixel_width(&a->raster->gt),
                          (y1 - y0) * sc_gt_pixel_height(&a->raster->gt));

        /* Ordered by what is worth keeping when the window is narrow: the
           numbers first, the size next, the reminder of the keys last.  The
           first version put the ground extent first and an eighty-column
           terminal cut the statistics off entirely -- which are the reason
           anybody drew the box. */
        if (a->vstats.n < 1)
            snprintf(left, sizeof left, "region %s  nothing inside", dims);
        else
            snprintf(left, sizeof left,
                     "region %s  min %.5g  mean %.5g  max %.5g  n=%d%s%s"
                     "   a z o v",
                     dims, a->vstats.min, a->vstats.mean, a->vstats.max,
                     a->vstats.n, ground[0] ? "  " : "", ground);
        sc_buf_printf(out, "%.*s", a->term.cols, left);
        return;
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

    n = snprintf(left, sizeof left,
                 "%s  %lldx%lld %s%s  L%d 1:%.3g  %s = %s  [%.4g,%.4g] %s%s  %.1fms",
                 probe->raster->name,
                 (long long)probe->raster->width,
                 (long long)probe->raster->height,
                 probe->raster->dtname[0] ? probe->raster->dtname
                                          : sc_dt_name(probe->raster->dt),
                 band,
                 level, a->view.scale,
                 coord, valtxt,
                 probe->vmin, probe->vmax, probe->cmap->name,
                 probe->invert ? "!" : "",
                 a->frame_ms);
    if (a->pending > 0 && n > 0 && n < (int)sizeof left)
        snprintf(left + n, sizeof left - (size_t)n, "  loading %d", a->pending);
    sc_buf_printf(out, "%.*s", a->term.cols, left);
}

/* ------------------------------------------------------------ metadata */

/* Everything the file says about itself, on one screen.
 *
 * A panel rather than a line, and drawn instead of the image rather than over
 * it: text written into cells an inline image occupies is at the mercy of the
 * terminal's idea of what happens next, and a metadata display that sometimes
 * appears is worse than one that costs a keystroke to leave. */
static void draw_info(sc_app *a, sc_buf *out)
{
    const sc_raster *r = a->raster;
    sc_extent e = sc_gt_extent(&r->gt, (double)r->width, (double)r->height);
    int row = 2;
    char line[512];

    sc_term_clear(out);

    /* Nothing may be written onto the status row, so a window too short for
       the panel loses its last lines rather than its status line. */
    #define INFO(...) do {                                                if (row < a->term.rows) {                                             snprintf(line, sizeof line, __VA_ARGS__);                         sc_term_move(out, row, 3);                                        sc_buf_printf(out, "%.*s", a->term.cols - 4, line);           }                                                                 row++;                                                        } while (0)

    if (a->nds > 1) INFO("%s   (%d of %d open)", r->name, a->cur + 1, a->nds);
    else            INFO("%s", r->name);
    row++;
    INFO("  %lld x %lld  %s", (long long)r->width, (long long)r->height,
         r->dtname[0] ? r->dtname : sc_dt_name(r->dt));
    if (r->nbands > 1)
        INFO("  %d bands, showing %d", r->nbands, r->band + 1);
    INFO("  stored as %s", r->detail[0] ? r->detail : "(unrecorded)");
    INFO("  read in %dx%d tiles, %d pyramid level%s", r->tile_w, r->tile_h,
         r->nlevels, r->nlevels == 1 ? " (no overviews)" : "s");
    if (r->has_nodata) INFO("  nodata %g", r->nodata);
    else               INFO("  no nodata value");
    row++;

    INFO("  %s%s%s",
         r->crs[0] ? r->crs : "no coordinate system recorded",
         a->proj.kind != SC_PROJ_NONE ? "  --  " : "",
         a->proj.kind != SC_PROJ_NONE ? a->proj.name : "");
    INFO("  origin %.4f %.4f", r->gt.a[0], r->gt.a[3]);
    INFO("  pixel  %.6g x %.6g", sc_gt_pixel_width(&r->gt),
         sc_gt_pixel_height(&r->gt));
    if (!sc_gt_is_north_up(&r->gt))
        INFO("  rotated: [%g %g %g %g]", r->gt.a[1], r->gt.a[2],
             r->gt.a[4], r->gt.a[5]);
    INFO("  extent %.4f .. %.4f, %.4f .. %.4f",
         e.xmin, e.xmax, e.ymin, e.ymax);
    if (a->proj.kind != SC_PROJ_NONE) {
        double lo1, la1, lo2, la2;
        char   c1[64], c2[64];

        if (sc_proj_to_lonlat(&a->proj, e.xmin, e.ymin, &lo1, &la1) == 0 &&
            sc_proj_to_lonlat(&a->proj, e.xmax, e.ymax, &lo2, &la2) == 0) {
            sc_proj_format_lonlat(c1, sizeof c1, lo1, la1);
            sc_proj_format_lonlat(c2, sizeof c2, lo2, la2);
            INFO("         %s  ..  %s", c1, c2);
        }
    }
    row++;
    INFO("  showing [%.6g, %.6g] through %s%s", a->vmin, a->vmax,
         a->cmap->name, a->invert ? " inverted" : "");
    #undef INFO
}

/* The manual, scrolled.
 *
 * The text was rendered into a->help when the panel was opened; this walks it
 * and prints the visible window of lines.  Long lines are truncated rather
 * than wrapped: help.c wraps its bodies to 72 columns, so truncation only
 * bites in a window narrower than that, and a hard cut is easier to recognise
 * as "your window is too narrow" than a ragged rewrap would be. */
static void draw_help(sc_app *a, sc_buf *out)
{
    int         rows = a->term.rows - 1;   /* the status line keeps one */
    int         row = 1, line = 0;
    const char *p = (const char *)a->help.data;
    const char *end = p + a->help.len;

    if (rows < 1) rows = 1;
    sc_term_clear(out);

    /* The text was wrapped to this width when the topic was opened; a resize
       since then means doing it again. */
    if (a->help_width != a->term.cols - 2) render_help(a);

    while (p < end && row <= rows) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        size_t      len = nl ? (size_t)(nl - p) : (size_t)(end - p);

        if (line++ >= a->help_top) {
            /* Bounded by the line as well: %.*s given only a column count
               would run straight through the newline and print the next line
               too. */
            sc_term_move(out, row++, 1);
            sc_buf_printf(out, "%.*s", (int)len, p);
        }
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

        if (a->help_top + rows < a->help_lines)
            snprintf(foot, sizeof foot,
                     "  -- more --  j k scroll, Ctrl-F/B page, q closes  "
                     "(%d/%d)", a->help_top + rows, a->help_lines);
        else
            snprintf(foot, sizeof foot,
                     "  q closes   :h for the index");
        if (max < 0) max = 0;
        if (max > (int)strlen(foot)) max = (int)strlen(foot);
        sc_term_move(out, a->term.rows, 1);
        sc_buf_printf(out, "%.*s", max, foot);
    }
}

/* Keys while the manual is up.  Only scrolling and leaving: a help screen
   that quietly changed the colormap because you pressed c to scroll would be
   a poor way to learn what c does. */
static void help_key(sc_app *a, int ch, int mods)
{
    int page = a->term.rows - 2;
    int last = a->help_lines - (a->term.rows - 1);
    int n = a->count > 0 ? a->count : 1;

    if (page < 1) page = 1;
    if (last < 0) last = 0;

    if (mods & SC_MOD_CTRL) {
        if (ch == 'f') a->help_top += page * n;
        else if (ch == 'b') a->help_top -= page * n;
        a->count = 0;
        a->help_top = SC_CLAMP(a->help_top, 0, last);
        a->dirty = 1;
        return;
    }
    if (ch >= '1' && ch <= '9') { a->count = a->count * 10 + (ch - '0'); return; }
    if (ch == '0' && a->count)  { a->count *= 10; return; }

    switch (ch) {
    case 'q': case SC_K_ESC: a->panel = SC_PANEL_NONE; break;
    case 'j': a->help_top += n; break;
    case 'k': a->help_top -= n; break;
    case 'G': a->help_top = last; break;
    case 'g': a->help_top = 0; break;
    case ':': a->panel = SC_PANEL_NONE;
              a->cmd_mode = 1; a->cmdlen = 0; a->cmdline[0] = 0; break;
    default:  break;
    }
    a->count = 0;
    a->help_top = SC_CLAMP(a->help_top, 0, last);
    a->dirty = 1;
}

/* How the renderer is asked to draw, in one place.
 *
 * Two callers need it -- the frame on screen and the frame written to a file
 * -- and they were building it separately, which is a slow way of arranging
 * for an exported image to stop matching what the user was looking at. */
static void render_opts(const sc_app *a, sc_render_opts *o)
{
    memset(o, 0, sizeof *o);
    o->cmap = a->cmap;
    o->vmin = a->vmin;
    o->vmax = a->vmax;
    o->invert = a->invert;
    o->bg[0] = 16;  o->bg[1] = 16;  o->bg[2] = 20;
    o->nodata_rgb[0] = 40; o->nodata_rgb[1] = 40; o->nodata_rgb[2] = 46;
    o->loading_rgb[0] = 28; o->loading_rgb[1] = 28; o->loading_rgb[2] = 34;
}

/* The scales drawn onto a frame: what the colours mean, and how far it is
   across.  Both are labelled from here because only the app knows what the
   numbers are -- the value range it is showing, and whether the raster's
   world units are metres or degrees. */
static void draw_overlays(sc_app *a, const sc_render_opts *o)
{
    char lo[24], hi[24];
    double px;

    if (!a->colorbar) return;

    snprintf(lo, sizeof lo, "%.4g", a->vmin);
    snprintf(hi, sizeof hi, "%.4g", a->vmax);
    sc_render_colorbar(&a->img, o, lo, hi);

    /* One framebuffer pixel covers `scale` raster pixels, each of which is
       the geotransform's pixel size across.  A raster with no geotransform
       gets no distance scale rather than a meaningless one. */
    px = sc_gt_pixel_width(&a->raster->gt) * a->view.scale;
    if (px > 0.0 && a->raster->gt.a[1] != 1.0)
        sc_render_scalebar(&a->img, px,
                           !sc_crs_is_geographic(a->raster->crs));
}

/* The distribution of what is on screen -- or of what is inside the region,
 * if one is up, since that is then what the contrast keys are working on.
 *
 * Sampled per frame rather than cached, because a frame is only drawn when
 * something changed, and everything that changes the picture also changes
 * this.  Four thousand samples: enough for sixty-four bins, and a quarter of
 * what the stretch uses, because a shape does not need the precision a
 * percentile does. */
static void draw_histogram(sc_app *a)
{
    enum { MAXS = 64 * 64 };
    static float s[MAXS];
    double x0, y0, x1, y1, dmin, dmax;
    int    n, i;
    sc_render_opts o;

    if (!a->hist) return;

    if (a->visual) region_box(a, &x0, &y0, &x1, &y1);
    else           sc_view_bounds(&a->view, &x0, &y0, &x1, &y1);

    n = sc_render_sample_region(a->cache, a->raster,
                                sc_view_level(&a->view, a->raster->nlevels),
                                x0, y0, x1, y1, s, MAXS);
    if (n < 2) return;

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
    sc_render_histogram(&a->img, &o, s, n, dmin, dmax);
}

/* The selection box, in framebuffer pixels.
 *
 * Drawn after everything else and outside the colorbar's business, so it sits
 * on top of the picture rather than being resampled with it. */
static void draw_region(sc_app *a)
{
    double rx0, ry0, rx1, ry1, sx0, sy0, sx1, sy1;

    if (!a->visual) return;

    region_box(a, &rx0, &ry0, &rx1, &ry1);
    sc_view_to_screen(&a->view, rx0, ry0, &sx0, &sy0);
    sc_view_to_screen(&a->view, rx1, ry1, &sx1, &sy1);
    sc_render_rect(&a->img, (int)(sx0 + 0.5), (int)(sy0 + 0.5),
                   (int)(sx1 + 0.5), (int)(sy1 + 0.5));
}

/* Renders one dataset into a vertical band of the framebuffer.
 *
 * The band is a window onto the same view as everything else, so the sub-view
 * keeps the scale and shifts the centre by however far the band's middle is
 * from the frame's -- which is what makes two datasets drawn side by side
 * show the same ground rather than two views of it.
 *
 * Rendering into a scratch image and copying is a row memcpy per row.  The
 * alternative, teaching the renderer about destination rectangles, would
 * widen the one interface this program keeps deliberately narrow. */
static void render_band(sc_app *a, const sc_dataset *d, int x0, int w,
                        const sc_render_opts *base)
{
    sc_render_opts o = *base;
    sc_view v = a->view;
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

    sc_image_resize(&a->scratch, w, a->img.h);
    sc_render(&a->scratch, d->cache, d->raster, &v, &o);

    for (y = 0; y < a->img.h; y++)
        memcpy(a->img.rgb + ((size_t)y * a->img.w + x0) * 3,
               a->scratch.rgb + (size_t)y * w * 3, (size_t)w * 3);
}

/* ---------------------------------------------------------------- drawing */

static void draw_frame(sc_app *a)
{
    uint64_t t0 = sc_time_ns();
    int w, h;
    int img_rows = a->term.rows - 1;

    if (img_rows < 1) img_rows = 1;
    a->gfx->viewport(a->gfx, a->term.cols, img_rows, &w, &h);
    if (w != a->img.w || h != a->img.h) {
        sc_log("frame: %dx%d cells, cell %dx%d, image %dx%d",
               a->term.cols, a->term.rows, a->gfx->cell_w, a->gfx->cell_h,
               w, h);
        /* Whether the whole dataset was framed decides what a resize means,
           so ask before changing the size.  This is also what repairs the
           first fit: the first frame is always laid out against a provisional
           cell size, because the terminal has not answered the pixel query
           yet, and the answer arrives a few milliseconds later. */
        int was_fit = sc_view_is_fit(&a->view, a->raster->width,
                                     a->raster->height);

        sc_image_resize(&a->img, w, h);
        sc_view_resize(&a->view, a->img.w, a->img.h);
        if (was_fit) fit_view(a);
        sc_view_clamp_scale(&a->view, a->raster->width, a->raster->height);
        sc_view_clamp(&a->view, a->raster->width, a->raster->height);
    }

    sc_app_render(a);

    sc_buf_clear(&a->out);
    sc_term_home(&a->out);
    if (a->panel) {
        /* The image is not drawn at all while the panel is up, so whatever
           the backend left on screen has to go first. */
        a->gfx->clear(a->gfx, &a->out);
        if (a->panel == SC_PANEL_HELP) draw_help(a, &a->out);
        else                           draw_info(a, &a->out);
    } else {
        a->gfx->draw(a->gfx, &a->out, a->img.rgb, a->img.w, a->img.h);
    }
    /* The manual writes its own last line -- how far through it you are, and
       how to leave.  The dataset's status line would overwrite exactly that,
       which is how the first version of this shipped a help screen that
       stopped mid-sentence with no sign there was more. */
    if (a->panel != SC_PANEL_HELP) draw_status(a, &a->out);
    sc_term_flush(&a->out);

    a->frame_ms = (double)(sc_time_ns() - t0) / 1e6;

    /* Only the outliers.  Logging every frame would make the log useless and
       the logging itself measurable; a frame over two frame times is the one
       worth explaining, and it says what it was drawing at the time. */
    if (a->frame_ms > 33.0)
        sc_log("frame: %.1f ms, %dx%d, scale %.3f, level %d, %d tiles pending",
               a->frame_ms, a->img.w, a->img.h, a->view.scale,
               sc_view_level(&a->view, a->raster->nlevels), a->pending);
}

/* Draws the current view into the framebuffer and emits nothing.
 *
 * The frame on screen and the frame written to a file are the same picture,
 * and this is the one place that decides what it looks like -- which is how
 * an exported PNG stays a copy of what the user was looking at, swipe and
 * scales included, rather than a second implementation of it. */
void sc_app_render(sc_app *a)
{
    sc_render_opts o;

    render_opts(a, &o);
    if (a->swipe && a->nds > 1) {
        int split = swipe_column(a);
        int y;

        save_dataset(a);
        render_band(a, &a->ds[a->cur], 0, split, &o);
        render_band(a, &a->ds[swipe_other(a)], split, a->img.w - split, &o);
        /* A line, so the join is a comparison rather than a coincidence. */
        for (y = 0; y < a->img.h; y++) {
            uint8_t *p = a->img.rgb + ((size_t)y * a->img.w + split) * 3;
            p[0] = 235; p[1] = 235; p[2] = 238;
        }
    } else {
        sc_render(&a->img, a->cache, a->raster, &a->view, &o);
    }
    draw_overlays(a, &o);
    draw_histogram(a);
    draw_region(a);
    sc_render_prefetch(a->cache, a->raster, &a->view);
    a->pending = sc_cache_pending(a->cache);
}

/* --------------------------------------------------------------- export */

int sc_app_write_png(sc_app *a, const char *path, char *err, int errsz)
{
    sc_buf   png;
    sc_file *f;
    int      ok;

    if (!path || !*path) {
        snprintf(err, (size_t)errsz, "no file named");
        return -1;
    }
    if (a->img.w <= 0 || a->img.h <= 0) {
        snprintf(err, (size_t)errsz, "nothing has been drawn yet");
        return -1;
    }

    /* Rendered again rather than reusing the last frame, and drained first:
       what is on screen may still be sharpening, and a file keeps whatever it
       was given for ever. */
    sc_cache_drain(a->cache);
    sc_app_render(a);

    memset(&png, 0, sizeof png);
    sc_png_encode_compressed(&png, a->img.rgb, a->img.w, a->img.h);

    f = sc_file_create(path);
    if (!f) {
        snprintf(err, (size_t)errsz, "cannot write %s", path);
        sc_buf_free(&png);
        return -1;
    }
    ok = sc_file_pwrite(f, png.data, png.len, 0);
    sc_file_close(f);
    sc_buf_free(&png);
    if (ok != 0) {
        snprintf(err, (size_t)errsz, "cannot write %s", path);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ setup */

int sc_app_open(sc_app *a, const sc_app_config *cfg, char *err, int errsz)
{
    int cols, rows, w, h, workers;

    memset(a, 0, sizeof *a);

    /* Two readers keep the queue busy without turning disk access into a
       thread-count experiment; measurement can revise this. */
    workers = cfg->workers < 0 ? 0 : (cfg->workers > 0 ? cfg->workers : 2);
    a->cache_bytes = cfg->cache_bytes ? cfg->cache_bytes : 256u * 1024 * 1024;
    a->workers = workers;

    {
        const char *paths[SC_MAX_DATASETS];
        int n = 0, i;

        if (cfg->npaths > 0) {
            for (i = 0; i < cfg->npaths && n < SC_MAX_DATASETS; i++)
                paths[n++] = cfg->paths[i];
        } else if (cfg->path) {
            paths[n++] = cfg->path;
        }
        if (n == 0) {
            snprintf(err, (size_t)errsz, "no dataset named");
            return -1;
        }

        for (i = 0; i < n; i++) {
            sc_dataset *d = &a->ds[i];

            d->raster = sc_raster_open(paths[i], err, errsz);
            if (!d->raster) goto fail;
            /* Before the cache exists, so no reader thread can be in the
               middle of a tile while the band it reads changes underneath. */
            if (cfg->band > 0 &&
                sc_raster_select_band(d->raster, cfg->band) != 0) {
                snprintf(err, (size_t)errsz,
                         "%s has %d band%s, so band %d is not there",
                         d->raster->name, d->raster->nbands,
                         d->raster->nbands == 1 ? "" : "s", cfg->band);
                goto fail;
            }
            d->cache = sc_cache_create(d->raster, a->cache_bytes, workers);
            d->clip_lo = 2.0;
            d->clip_hi = 98.0;
            a->nds = i + 1;
            /* What the file turned out to be, as opposed to what it is
               called.  Half of "why does this look wrong" is answered by the
               tiling and the level count alone. */
            sc_log("open: %s  %lldx%lld %s  %d band%s  %dx%d tiles  "
                   "%d level%s  nodata=%s  crs=%s",
                   d->raster->name,
                   (long long)d->raster->width, (long long)d->raster->height,
                   d->raster->dtname[0] ? d->raster->dtname
                                        : sc_dt_name(d->raster->dt),
                   d->raster->nbands, d->raster->nbands == 1 ? "" : "s",
                   d->raster->tile_w, d->raster->tile_h,
                   d->raster->nlevels, d->raster->nlevels == 1 ? "" : "s",
                   d->raster->has_nodata ? "yes" : "no",
                   d->raster->crs[0] ? d->raster->crs : "(none)");
        }
        a->cur = 0;
        a->raster = a->ds[0].raster;
        a->cache = a->ds[0].cache;
    }

    /* Recognised or not, this is only ever used to translate a position for
       the readout.  An unrecognised system is not an error: the file's own
       coordinates are still correct and still shown. */
    if (a->raster->has_proj) a->proj = a->raster->proj;
    else                     sc_proj_from_crs(&a->proj, a->raster->crs);

    a->gfx = sc_gfx_create(cfg->gfx_name);
    if (!a->gfx) {
        snprintf(err, (size_t)errsz, "unknown graphics backend: %s",
                 cfg->gfx_name);
        goto fail;
    }
    /* An explicit --gfx is an instruction, not a preference: only an
       unspecified backend is subject to the capability probe. */
    a->gfx_explicit = cfg->gfx_name && *cfg->gfx_name;

    a->cmap = sc_colormap_by_name(cfg->cmap_name ? cfg->cmap_name : "viridis");
    if (!a->cmap) {
        snprintf(err, (size_t)errsz, "unknown colormap: %s", cfg->cmap_name);
        goto fail;
    }

    /* Every dataset gets the colormap that was asked for and a contrast found
       from its own data.  Doing it here, once, means switching later is a
       copy rather than a scan -- and a scan would read tiles, which is not
       something a keystroke should do twice for the same file. */
    {
        int i, keep = a->cur;

        for (i = 0; i < a->nds; i++) {
            a->cur = i;
            a->raster = a->ds[i].raster;
            a->cache = a->ds[i].cache;
            a->invert = 0;
            a->readout_latlon = 0;
            a->clip_lo = 2.0;
            a->clip_hi = 98.0;
            if (a->raster->has_proj) a->proj = a->raster->proj;
            else sc_proj_from_crs(&a->proj, a->raster->crs);
            set_full_range(a);
            save_dataset(a);
        }
        a->cur = keep;
        load_dataset(a);
    }

    sc_term_defaults(&a->term);
    cols = cfg->cols > 0 ? cfg->cols : a->term.cols;
    rows = cfg->rows > 0 ? cfg->rows : a->term.rows;
    a->term.cols = cols;
    a->term.rows = rows;
    a->gfx->viewport(a->gfx, cols, rows - 1, &w, &h);

    /* On by default: a colour picture of numbers with no scale beside it is
       a picture, and this is meant to be data. */
    a->colorbar = 1;
    a->swipe_at = 0.5;
    a->swipe = cfg->swipe && a->nds > 1;
    a->clip_lo = a->ds[0].clip_lo;
    a->clip_hi = a->ds[0].clip_hi;
    a->cfg_cell_w = cfg->cell_w;
    a->cfg_cell_h = cfg->cell_h;

    sc_input_init(&a->input);
    sc_view_init(&a->view, w, h);
    /* Before the fit, not after: the fit depends on the shape of a screen
       pixel, and a text backend's pixel is nothing like square. */
    sync_cell_size(a);
    /* A file has square pixels whatever backend was configured, and the pixel
       shape has to be settled before any scale is chosen from it -- otherwise
       an explicit --zoom would be quietly adjusted afterwards. */
    if (cfg->render_to) sc_view_set_par(&a->view, 1.0);
    fit_view(a);
    /* Before the position, so that clamping sees the scale the caller asked
       for rather than the fitted one. */
    if (cfg->zoom > 0.0) {
        a->view.scale = cfg->zoom;
        sc_view_clamp_scale(&a->view, a->raster->width, a->raster->height);
    }
    if (cfg->have_goto) {
        goto_world(a, cfg->goto_x, cfg->goto_y);
    } else if (cfg->have_goto_ll) {
        double gx, gy;
        if (sc_proj_from_lonlat(&a->proj, cfg->goto_lon, cfg->goto_lat,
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
        int was_fit = sc_view_is_fit(&a->view, a->raster->width,
                                     a->raster->height);

        sc_image_resize(&a->img, rw, rh);
        sc_view_resize(&a->view, a->img.w, a->img.h);
        if (was_fit) fit_view(a);
        sc_view_clamp_scale(&a->view, a->raster->width, a->raster->height);
        sc_view_clamp(&a->view, a->raster->width, a->raster->height);
    }

    /* Last, so a command sees the view the other options built and can
       override any of it.  Run through the same parser the `:` line uses --
       there is no second vocabulary to keep in step. */
    {
        int c;
        for (c = 0; c < cfg->ncmds; c++) {
            if (sc_app_command(a, cfg->cmds[c]) != 0) {
                snprintf(err, (size_t)errsz, "--cmd %s: %s", cfg->cmds[c],
                         a->status[0] ? a->status : "not understood");
                goto fail;
            }
        }
    }
    a->status[0] = 0;

    a->dirty = 1;
    return 0;

fail:
    /* Everything taken so far is given back.  The process is usually about to
       exit, but a test that opens a hundred bad files should not grow by a
       hundred rasters, and the sanitiser build is the reason to be sure. */
    sc_app_close(a);
    return -1;
}

int sc_app_attach_terminal(sc_app *a, char *err, int errsz)
{
    if (sc_term_init(&a->term) != 0) {
        snprintf(err, (size_t)errsz,
                 "stdin/stdout is not a terminal (run scintilla directly)");
        return -1;
    }
    a->term_active = 1;

    /* Ask before drawing.  A terminal that does not answer the graphics query
       will not show a Kitty image either, and a viewer that renders nothing
       at all is far worse than one that falls back to half-blocks. */
    if (a->cfg_cell_w > 0 && a->cfg_cell_h > 0)
        sc_term_force_cell(&a->term, a->cfg_cell_w, a->cfg_cell_h);
    sc_term_probe(&a->term, &a->caps, 250);
    if (!a->gfx_explicit && !a->caps.graphics &&
        strcmp(a->gfx->name, "kitty") == 0) {
        /* On Windows every console program's output passes through ConPTY,
           which forwards unrecognised OSC but drops unrecognised APC and DCS.
           Kitty is APC and Sixel is DCS, so both are lost before the terminal
           ever sees them -- measured, not assumed: the same Sixel bytes draw
           nothing whether our program writes them or `type` does.  The iTerm2
           protocol is OSC, and it draws.

           TERM_PROGRAM is the terminal naming itself, which is the closest
           thing to a capability query this protocol has: there is nothing to
           ask, because a terminal that ignores the sequence stays silent. */
        const char *prog = getenv("TERM_PROGRAM");
        /* Windows Terminal names itself here and nowhere else.  It matters
           because TERM_PROGRAM is inherited by every child process: start
           Windows Terminal from a WezTerm shell and it arrives claiming to be
           WezTerm, and the iTerm2 protocol it does not implement draws a
           black screen.  A variable that says what terminal you are in is
           really saying what terminal you were in. */
        int is_wt = getenv("WT_SESSION") != NULL;
        int osc_images = !is_wt && prog &&
                         (strcmp(prog, "WezTerm") == 0 ||
                          strcmp(prog, "iTerm.app") == 0);
        /* An advertised capability beats a guess from the environment.  Sixel
           is announced in the device attributes, by the terminal itself, in
           reply to a question we asked -- there is nothing stale about it. */
        sc_gfx *g = a->caps.sixel ? sc_gfx_sixel_create()
                  : osc_images    ? sc_gfx_iterm_create()
                                  : sc_gfx_ansi_create();
        /* The reason, not just the answer.  "why is this terminal drawing
           blocks" is the single most common thing to have to work out from
           somebody else's machine, and every input to the decision is here. */
        sc_log("gfx: chose %s -- sixel=%d answered=%d graphics=%d "
               "TERM_PROGRAM=%s WT_SESSION=%s",
               g->name, a->caps.sixel, a->caps.answered, a->caps.graphics,
               prog ? prog : "(unset)", is_wt ? "set" : "(unset)");
        a->gfx->destroy(a->gfx);
        a->gfx = g;
        /* Half-blocks are the safe last resort because nothing can tell us
           whether the terminal has sextant glyphs, but sextants are three
           times the detail for the same cost, so say so rather than let it go
           unused. */
        if (a->caps.sixel)
            status(a, "no Kitty graphics here; using Sixel");
        else if (osc_images)
            status(a, "no Kitty graphics here; using the iTerm2 protocol");
        else if (a->caps.answered)
            status(a, "no pixel graphics here; half-blocks "
                      "(:gfx sextant for 3x the detail)");
        else
            status(a, "terminal did not answer; half-blocks "
                      "(:gfx sextant for 3x the detail)");
    }
    /* Said last so it is what the user sees: which backend was chosen is a
       detail, while a dataset that will be slow to look at is not.  The
       threshold is where it starts to matter -- below it the whole raster is
       a handful of tiles and the pyramid would save nothing. */
    if (a->raster->nlevels == 1 &&
        a->raster->width * a->raster->height >
            (int64_t)16 * a->raster->tile_w * a->raster->tile_h)
        status(a, "%s has no overviews: zoomed-out views must read the "
                  "full-resolution data.  gdaladdo -r average %s 2 4 8 16",
               a->raster->name, a->raster->name);

    sync_cell_size(a);
    if (!a->caps.px_w) sc_term_query_pixel_size();

    /* The viewport is deliberately left alone here.  sc_app_open has already
       fitted the dataset -- or centred it elsewhere, if --goto was given --
       and draw_frame is what notices the size has changed.  It has to see the
       view as it was in order to tell whether the dataset was framed whole,
       and resizing it here would answer that question wrongly for it. */
    a->dirty = 1;
    return 0;
}

void sc_app_close(sc_app *a)
{
    sc_buf_free(&a->help);
    if (a->gfx) {
        if (a->term_active) {
            sc_buf_clear(&a->out);
            a->gfx->clear(a->gfx, &a->out);
            sc_term_flush(&a->out);
        }
        a->gfx->destroy(a->gfx);
        a->gfx = NULL;
    }
    if (a->term_active) {
        sc_term_shutdown(&a->term);
        a->term_active = 0;
    }
    sc_image_free(&a->img);
    sc_image_free(&a->scratch);
    sc_buf_free(&a->out);
    /* The live copies are aliases into the array, so the array is what gets
       closed and the aliases are only cleared. */
    {
        int i;
        for (i = 0; i < a->nds; i++) {
            sc_cache_destroy(a->ds[i].cache);
            a->ds[i].cache = NULL;
            sc_raster_close(a->ds[i].raster);
            a->ds[i].raster = NULL;
        }
        a->nds = 0;
    }
    a->cache = NULL;
    a->raster = NULL;
}

void sc_app_handle_input(sc_app *a, const void *bytes, int n)
{
    sc_input_event ev;

    sc_input_feed(&a->input, bytes, n);
    while (sc_input_next(&a->input, &ev)) handle_event(a, &ev);
}

void sc_app_idle(sc_app *a)
{
    sc_input_event ev;

    /* A bare ESC is only distinguishable from the start of a longer sequence
       by the pause that follows it. */
    if (sc_input_timeout(&a->input, &ev)) handle_event(a, &ev);
}

void sc_app_run(sc_app *a)
{
    char bytes[4096];

    while (!a->quit) {
        int n;

        if (sc_term_poll_size(&a->term)) {
            sc_buf_clear(&a->out);
            a->gfx->clear(a->gfx, &a->out);
            sc_term_clear(&a->out);
            sc_term_flush(&a->out);
            a->dirty = 1;
        }
        if (a->dirty) {
            draw_frame(a);
            a->dirty = 0;
        }

        /* A tile landing makes the last frame out of date.  While reads are
           outstanding, wake sooner so the picture visibly sharpens. */
        if (sc_cache_take_arrivals(a->cache)) a->dirty = 1;

        n = sc_console_read(bytes, sizeof bytes, a->pending ? 8 : 33);
        if (n > 0) sc_app_handle_input(a, bytes, n);
        else       sc_app_idle(a);
    }
}
