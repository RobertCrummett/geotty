#include "ui/view.h"

#include <math.h>

#include "util/util.h"

/* Beyond these the view is either pointless (a single pixel filling the
   screen) or numerically unpleasant. */
#define SC_SCALE_MIN (1.0 / 256.0)

void sc_view_init(sc_view *v, int w, int h)
{
    v->cx = v->cy = 0.0;
    v->scale = 1.0;
    v->par = 1.0;
    v->w = w > 0 ? w : 1;
    v->h = h > 0 ? h : 1;
}

double sc_view_scale_y(const sc_view *v)
{
    return v->scale * (v->par > 0.0 ? v->par : 1.0);
}

/* Chooses the scale that just contains a world region of world_w x world_h in
   the current viewport -- the same rule sc_view_fit applies to a dataset. */
static void contain(sc_view *v, double world_w, double world_h)
{
    double par = v->par > 0.0 ? v->par : 1.0;
    double sx = world_w / v->w;
    double sy = world_h / (v->h * par);

    v->scale = SC_MAX(sx, sy);
    if (v->scale < SC_SCALE_MIN) v->scale = SC_SCALE_MIN;
}

/* Records the shape of a screen pixel.  It does not move the view.
 *
 * It used to: it rescaled to contain what was on screen before, because the
 * app learns the real pixel shape after the first fit and leaving the scale
 * alone drew the dataset at 77% of the window on the sextant grid.  But
 * "contain" is a max, and a max is not a preservation -- it can only ever
 * grow the region, so the round trip between two pixel shapes did not come
 * back.  Worse, the caller changes the framebuffer size in the same breath
 * and this could not see that coming, so both halves adjusted the scale for
 * a geometry the other had not applied yet.  Switching from the iterm
 * backend to ansi magnified the picture ten times.
 *
 * The two callers know what should be preserved and this does not.  Both
 * refit a fitted view, which is the case the rescaling was written for, and
 * relayout_view holds the ground under a character cell for a view that was
 * zoomed. */
void sc_view_set_par(sc_view *v, double par)
{
    if (!(par > 0.0) || !isfinite(par)) return;
    v->par = par;
}

void sc_view_to_raster(const sc_view *v, double sx, double sy,
                       double *rx, double *ry)
{
    *rx = v->cx + (sx - v->w * 0.5) * v->scale;
    *ry = v->cy + (sy - v->h * 0.5) * sc_view_scale_y(v);
}

void sc_view_to_screen(const sc_view *v, double rx, double ry,
                       double *sx, double *sy)
{
    *sx = (rx - v->cx) / v->scale + v->w * 0.5;
    *sy = (ry - v->cy) / sc_view_scale_y(v) + v->h * 0.5;
}

void sc_view_fit(sc_view *v, int64_t rw, int64_t rh)
{
    double sx, sy;

    if (rw <= 0 || rh <= 0) return;
    sx = (double)rw / v->w;
    sy = (double)rh / (v->h * (v->par > 0.0 ? v->par : 1.0));
    v->scale = SC_MAX(sx, sy);
    if (v->scale < SC_SCALE_MIN) v->scale = SC_SCALE_MIN;
    v->cx = rw * 0.5;
    v->cy = rh * 0.5;
}

/* Frames an arbitrary rectangle of raster space, the same way sc_view_fit
   frames the whole dataset: the scale that just contains it, centred.
   A little margin, so the thing selected does not sit against the edge. */
void sc_view_frame(sc_view *v, double x0, double y0, double x1, double y1)
{
    double w = x1 - x0, h = y1 - y0, sx, sy;

    if (!(w > 0.0) || !(h > 0.0)) return;
    sx = w / v->w;
    sy = h / (v->h * (v->par > 0.0 ? v->par : 1.0));
    v->scale = SC_MAX(sx, sy) * 1.05;
    if (v->scale < SC_SCALE_MIN) v->scale = SC_SCALE_MIN;
    v->cx = (x0 + x1) * 0.5;
    v->cy = (y0 + y1) * 0.5;
}

/* The rule is the same one sc_view_fit uses, applied to the region on screen
   rather than to the dataset: choose the scale that just contains it.  Growing
   only one axis therefore leaves the scale alone and reveals more data along
   that axis, which is what a window getting wider should do; growing both
   rescales, which is what makes a fitted view stay fitted. */
void sc_view_resample(sc_view *v, int w, int h)
{
    if (w <= 0 || h <= 0 || v->w <= 0) return;
    v->scale *= (double)v->w / (double)w;
    v->w = w;
    v->h = h;
}

void sc_view_resize(sc_view *v, int w, int h)
{
    if (w <= 0 || h <= 0) return;
    v->w = w;
    v->h = h;
}

int sc_view_is_fit_scale(const sc_view *v, int64_t rw, int64_t rh)
{
    sc_view t = *v;

    if (rw <= 0 || rh <= 0) return 0;
    sc_view_fit(&t, rw, rh);
    return fabs(t.scale - v->scale) <= 1e-9 * t.scale;
}

int sc_view_is_fit(const sc_view *v, int64_t rw, int64_t rh)
{
    sc_view t = *v;

    if (rw <= 0 || rh <= 0) return 0;
    sc_view_fit(&t, rw, rh);
    return fabs(t.scale - v->scale) <= 1e-9 * t.scale &&
           fabs(t.cx - v->cx) <= 0.5 && fabs(t.cy - v->cy) <= 0.5;
}


void sc_view_pan_screen(sc_view *v, double dx, double dy)
{
    v->cx += dx * v->scale;
    v->cy += dy * sc_view_scale_y(v);
}

void sc_view_clamp_scale(sc_view *v, int64_t rw, int64_t rh)
{
    /* Zooming out until the dataset is a speck is not useful; allow at most
       8x beyond the fit-to-window scale. */
    double fit = SC_MAX((double)rw / v->w,
                        (double)rh / (v->h * (v->par > 0.0 ? v->par : 1.0)));
    double smax = SC_MAX(fit * 8.0, 1.0);

    if (!isfinite(v->scale) || v->scale < SC_SCALE_MIN) v->scale = SC_SCALE_MIN;
    if (v->scale > smax) v->scale = smax;
}

/* Zooms about a point, keeping the raster point under (sx, sy) where it is.
 *
 * The clamp is here rather than in the caller, and that is the whole of what
 * this function had wrong.  It multiplied the scale, computed a centre from
 * the multiplied scale, and left the caller to clamp -- so at either end of
 * the zoom range the centre belonged to a scale the view no longer had, and
 * the point under the cursor moved by the difference.  Every further click
 * at the limit moved it again: at the deepest zoom, one wheel click at a
 * fixed cell walked the ground under it by about a pixel a click, steadily,
 * for as long as the wheel was turned.
 *
 * It was invisible except on the text backends, which is why it lasted.  The
 * error is a fraction of a screen pixel; on the ansi backend a screen pixel
 * is a whole character cell, so the same fraction that iTerm2 hides in a
 * tenth of a cell is plainly there.  Reported from ansi, found by asking for
 * the ground under one cell after each of six wheel clicks and watching the
 * answer change. */
void sc_view_zoom_at(sc_view *v, double factor, double sx, double sy,
                     int64_t rw, int64_t rh)
{
    double rx, ry;

    if (!(factor > 0.0) || !isfinite(factor)) return;
    sc_view_to_raster(v, sx, sy, &rx, &ry);
    v->scale *= factor;
    sc_view_clamp_scale(v, rw, rh);
    v->cx = rx - (sx - v->w * 0.5) * v->scale;
    v->cy = ry - (sy - v->h * 0.5) * sc_view_scale_y(v);
}

/* Keeps the centre of the screen over the dataset.
 *
 * It used to allow half a screen of overshoot in each direction, which meant
 * the raster could be pushed entirely out of view: eight presses of `l` at the
 * fitted zoom left a black window, a readout saying `--`, and a selection
 * reporting "nothing inside", with nothing on screen to say what had happened
 * or that `gg` would undo it.
 *
 * The centre is the right thing to bound rather than the edges.  Bounding it
 * to the raster means the readout always has something to report, a quarter of
 * the window always holds data, and every corner of the raster can still be
 * brought to the middle of the screen -- which is all panning has to be able
 * to do.  What is given up is the ability to look at nothing, which is not a
 * thing a survey needs to be looked at against. */
void sc_view_clamp(sc_view *v, int64_t rw, int64_t rh)
{
    if (!isfinite(v->cx)) v->cx = rw * 0.5;
    if (!isfinite(v->cy)) v->cy = rh * 0.5;
    /* The centres of the first and last samples rather than the corners of
       the raster: a view centred exactly on the far corner is pointing at a
       coordinate the raster does not contain, and the readout would say `--`
       at the very limit of panning, which reads as having gone too far. */
    v->cx = SC_CLAMP(v->cx, 0.5, rw > 1 ? (double)rw - 0.5 : (double)rw * 0.5);
    v->cy = SC_CLAMP(v->cy, 0.5, rh > 1 ? (double)rh - 0.5 : (double)rh * 0.5);
}

int sc_view_level(const sc_view *v, int nlevels)
{
    int level;

    /* The finer axis decides: a level that is right for y can still be
       undersampling x, and the pyramid must not blur what the view shows. */
    double s = SC_MIN(v->scale, sc_view_scale_y(v));

    if (nlevels <= 1) return 0;
    if (!(s > 1.0)) return 0;
    level = (int)floor(log2(s));
    return SC_CLAMP(level, 0, nlevels - 1);
}

void sc_view_bounds(const sc_view *v, double *x0, double *y0,
                    double *x1, double *y1)
{
    sc_view_to_raster(v, 0, 0, x0, y0);
    sc_view_to_raster(v, v->w, v->h, x1, y1);
}
