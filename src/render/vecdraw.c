/* vecdraw.c -- points and lines drawn where they are.
 *
 * The other renderer walks the framebuffer and asks the data what is at each
 * pixel.  This one walks the data and puts each reading where it belongs,
 * which is the only way round that works when the readings are not on a grid.
 *
 * That difference is the whole reason a vector dataset is not converted to a
 * raster on the way in.  A grid has to answer "what is here" for every square
 * of ground, and a survey does not know: between two flight lines there is no
 * reading, and any grid has to invent one.  Drawing the readings themselves
 * shows where the aircraft went as well as what it measured, and the gaps stay
 * gaps.
 */
#include "render/render.h"

#include <math.h>
#include <string.h>

#include "data/vector.h"
#include "geo/geo.h"

/* A filled square of side 2*rad+1, clipped.  A square rather than a disc:
   at the radii this ever uses -- nought to four pixels -- a rasterized disc
   is a square with the corners chewed, and it costs a multiply per pixel to
   arrive at the same picture. */
static void mark(gty_image *img, int cx, int cy, int rad,
                 const uint8_t rgb[3], int lo, int hi)
{
    int x0 = cx - rad, x1 = cx + rad;
    int y0 = cy - rad, y1 = cy + rad;
    int x, y;

    if (x0 < lo) x0 = lo;
    if (x1 > hi) x1 = hi;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= img->w) x1 = img->w - 1;
    if (y1 >= img->h) y1 = img->h - 1;
    for (y = y0; y <= y1; y++) {
        uint8_t *row = img->rgb + (size_t)y * img->w * 3;
        uint8_t *hav = img->have ? img->have + (size_t)y * img->w : NULL;
        for (x = x0; x <= x1; x++) {
            memcpy(row + (size_t)x * 3, rgb, 3);
            if (hav) hav[x] = 1;
        }
    }
}

/* Bresenham, with both ends already in screen pixels.
 *
 * Not clipped against the window first.  A parametric clip would step only
 * the visible part, and this steps the whole segment testing each pixel --
 * so a line running far off both sides costs its full length.  The caller
 * drops any point further than SLACK outside the window before a segment is
 * ever formed, which bounds that; whether the remaining cost is worth forty
 * lines of Cohen-Sutherland has not been measured, and this says so rather
 * than implying it was. */
static void segment(gty_image *img, int x0, int y0, int x1, int y1,
                    const uint8_t rgb[3], int lo, int hi)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    long guard = (long)dx - (long)dy + 2;

    for (;;) {
        if (x0 >= lo && x0 <= hi && x0 >= 0 && x0 < img->w &&
            y0 >= 0 && y0 < img->h) {
            memcpy(img->rgb + ((size_t)y0 * img->w + x0) * 3, rgb, 3);
            if (img->have) img->have[(size_t)y0 * img->w + x0] = 1;
        }
        if (x0 == x1 && y0 == y1) break;
        if (--guard < 0) break;          /* cannot happen; not worth trusting */
        {
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }
}

/* How far apart two consecutive readings land on screen decides how big a
   reading should be drawn.  One raster pixel is one reading apart by
   construction (see gty_vector_as_raster), so the gap in screen pixels is
   1/scale, and a mark grows only once the readings have separated enough for
   single pixels to read as noise rather than as a line. */
static int mark_radius(const gty_view *v)
{
    double gap = v->scale > 0.0 ? 1.0 / v->scale : 1.0;
    int    r;

    if (gap <= 2.0) return 0;
    r = (int)((gap - 2.0) / 4.0);
    return r > 4 ? 4 : r;
}

/* World coordinates straight to screen pixels, in one affine map.
 *
 * Every reading goes through the same two transforms: the raster's inverse
 * geotransform to get a sample position, then the view to get a screen
 * pixel.  Both are affine, so their composition is one affine map, and doing
 * it as two costs a pair of divisions per reading that the composed form
 * does once for the frame.
 *
 * Measured on a million-reading survey at 1600x1000, with the pass timed on
 * its own by gtybench: 15.2 ms a frame as two transforms, 9.8 as one.  The
 * whole frame goes 16.6 to 11.2.  The picture does not change -- the two
 * forms are the same arithmetic reassociated -- and the four PNGs of the
 * four survey fixtures came back byte-identical across the change.
 *
 * The risk here is the algebra, not the speed: a composition written down
 * wrong moves every reading by the same amount, which reads as a survey
 * slightly out of place rather than as a bug, and every check in the vector
 * suite before this compared one frame against another drawn the same way.
 * So test_vector_positions asserts the drawn pixel against the two-step
 * mapping written out separately, at three zooms and under a screen pixel
 * that is not square; both ways of getting it nearly right are in
 * tools/mutations/one_map_from_world_to_screen.py and both are caught.
 *
 * Kept as a struct rather than six locals because two functions here want
 * it, and the second, gty_render_vector_at, is asked once per status line
 * rather than once per frame. */
typedef struct {
    double ax, bx, cx_;      /* sx = ax + bx*wx + cx_*wy */
    double ay, by, cy_;      /* sy = ay + by*wx + cy_*wy */
} world_to_screen;

static int w2s_build(world_to_screen *m, const gty_raster *r, const gty_view *v)
{
    gty_geotransform inv;
    double          sx, sy;

    if (gty_gt_invert(&r->gt, &inv) != 0) return -1;
    sx = v->scale;
    sy = gty_view_scale_y(v);
    if (!(sx > 0.0) || !(sy > 0.0)) return -1;

    /* rx = inv[0] + wx*inv[1] + wy*inv[2],  sx = (rx - v->cx)/sx + w/2 */
    m->ax  = (inv.a[0] - v->cx) / sx + v->w * 0.5;
    m->bx  = inv.a[1] / sx;
    m->cx_ = inv.a[2] / sx;
    m->ay  = (inv.a[3] - v->cy) / sy + v->h * 0.5;
    m->by  = inv.a[4] / sy;
    m->cy_ = inv.a[5] / sy;
    return 0;
}

static void w2s(const world_to_screen *m, double wx, double wy,
                double *sx, double *sy)
{
    *sx = m->ax + wx * m->bx + wy * m->cx_;
    *sy = m->ay + wx * m->by + wy * m->cy_;
}

/* How a line of a survey is drawn as a trace: which way a high value leans,
 * and how far.  The middle of the color range lies on the track, so the same
 * numbers that choose the colors choose the shape and `a` tunes both.
 *
 * Square to the line as a whole, from its first reading to its last, and not
 * to each step of it: a track wanders, and an offset that turned with every
 * wander would draw the pilot rather than the field.
 *
 * And the same way for every line, whichever way each was flown.  Alternate
 * lines are flown in opposite directions, so an offset to the left of travel
 * would turn every second trace over and an anomaly crossing three lines
 * would point three ways.  Any rule that picks a side has some bearing where
 * it changes its mind; `n . (0.92, -0.38)` puts that at a bearing of 067 or
 * 247 rather than at north, where lines are flown and where a degree of
 * drift would tip neighbors onto opposite sides. */
typedef struct {
    double ux, uy;          /* framebuffer pixels per unit of value */
    double mid, most;       /* and the furthest a value may be from mid */
} trace;

static int trace_of(trace *t, const gty_vector *vec, const gty_vfeature *ft,
                    const world_to_screen *m, const gty_view *v,
                    const gty_render_opts *o, const gty_image *img)
{
    double  par = v->scale > 0.0 ? gty_view_scale_y(v) / v->scale : 1.0;
    double  span = fabs(o->vmax - o->vmin), len, dx, dy, nx, ny, tall;
    double  ax, ay, bx, by;
    int64_t i = ft->first, j = ft->first + ft->n - 1;

    if (!(o->wiggle > 0.0) || !(span > 0.0) || !vec->lines) return 0;
    if (i < 0 || j >= vec->npts) return 0;
    while (i < j && !(isfinite(vec->x[i]) && isfinite(vec->y[i]))) i++;
    while (j > i && !(isfinite(vec->x[j]) && isfinite(vec->y[j]))) j--;
    if (i >= j) return 0;
    w2s(m, vec->x[i], vec->y[i], &ax, &ay);
    w2s(m, vec->x[j], vec->y[j], &bx, &by);

    /* A text cell's subpixel is not square, and square to the line has to
       mean square on the screen. */
    dx = bx - ax;
    dy = (by - ay) * par;
    len = sqrt(dx * dx + dy * dy);
    if (!(len > 0.0)) return 0;
    nx = -dy / len;
    ny = dx / len;
    if (nx * 0.92 - ny * 0.38 < 0.0) { nx = -nx; ny = -ny; }

    tall = o->wiggle * par;
    t->ux = nx * tall / span;
    t->uy = ny * tall / span / par;
    t->mid = (o->vmin + o->vmax) * 0.5;
    /* Far enough to leave the window, and no further: a spike should run off
       the edge, and 1e30 should not become an integer. */
    t->most = span * (img->w + img->h) / o->wiggle;
    return 1;
}

void gty_render_vector(gty_image *img, const gty_raster *r, const gty_view *v,
                      const gty_render_opts *o, int cx0, int cx1)
{
    static const uint8_t TRACK[3] = { 72, 72, 80 };
    const gty_vector *vec = gty_raster_vector(r);
    world_to_screen  m;
    double  span, norm;
    int     rad, f;
    int64_t k;
    /* Room to run off the edge before a segment is worth skipping: a line
       crossing the window has both ends outside it. */
    const int SLACK = 4096;

    if (!vec || !img->rgb || img->w < 1 || img->h < 1) return;
    /* The columns this call may write.  A swipe draws two datasets into one
       framebuffer, and a renderer that walks the data rather than the pixels
       cannot be stopped at the join by the loop bounds -- so it is told. */
    if (cx1 >= img->w) cx1 = img->w - 1;
    if (cx0 < 0) cx0 = 0;
    if (cx1 < cx0) return;
    if (w2s_build(&m, r, v) != 0) return;

    span = o->vmax - o->vmin;
    norm = span != 0.0 ? (GTY_CMAP_SIZE - 1) / span : 0.0;
    rad = mark_radius(v);
    f = vec->field;
    if (f < 0 || f >= vec->nfields) f = 0;

    for (k = 0; k < vec->nfeat; k++) {
        const gty_vfeature *ft = &vec->feat[k];
        int      have_prev = 0, px = 0, py = 0;
        int      have_track = 0, tx = 0, ty = 0, traced;
        int64_t  i;
        trace    tr;

        traced = trace_of(&tr, vec, ft, &m, v, o, img);
        for (i = 0; i < ft->n; i++) {
            int64_t idx = ft->first + i;
            double  sx, sy;
            uint8_t rgb[3];
            float   value;
            int     cx, cy, on;

            if (idx < 0 || idx >= vec->npts) break;
            if (!isfinite(vec->x[idx]) || !isfinite(vec->y[idx])) {
                have_prev = have_track = 0;
                continue;
            }
            w2s(&m, vec->x[idx], vec->y[idx], &sx, &sy);
            if (!isfinite(sx) || !isfinite(sy) ||
                sx < -SLACK || sx > img->w + SLACK ||
                sy < -SLACK || sy > img->h + SLACK) {
                have_prev = have_track = 0;
                continue;
            }
            cx = (int)floor(sx);
            cy = (int)floor(sy);
            if (traced) {
                /* The track under its trace, so that a flat line and a line
                   with no readings do not look alike, and so that there is
                   something to measure the wiggle from. */
                if (have_track)
                    segment(img, tx, ty, cx, cy, TRACK, cx0, cx1);
                tx = cx;
                ty = cy;
                have_track = 1;
            }

            /* A reading with no value in this channel is still a place the
               aircraft went, and saying so is the point of drawing the
               geometry: it is the difference between "no survey here" and
               "surveyed, nothing recorded". */
            value = gty_vector_value(vec, f, idx);
            if (isfinite(value))
                gty_render_color(rgb, o->cmap, (double)value, o->vmin, norm,
                                 o->invert, o->tf);
            else
                memcpy(rgb, o->nodata_rgb, 3);
            if (traced) {
                double d = (double)value - tr.mid;

                if (!isfinite(value)) { have_prev = 0; continue; }
                d = d > tr.most ? tr.most : d < -tr.most ? -tr.most : d;
                cx = (int)floor(sx + d * tr.ux);
                cy = (int)floor(sy + d * tr.uy);
                if (have_prev) segment(img, px, py, cx, cy, rgb, cx0, cx1);
                else           mark(img, cx, cy, 0, rgb, cx0, cx1);
                px = cx;
                py = cy;
                have_prev = 1;
                continue;
            }

            on = cx >= -rad && cx < img->w + rad &&
                 cy >= -rad && cy < img->h + rad;
            if (vec->lines && have_prev)
                segment(img, px, py, cx, cy, rgb, cx0, cx1);
            if (on) mark(img, cx, cy, rad, rgb, cx0, cx1);

            px = cx;
            py = cy;
            have_prev = 1;
        }
    }
}

/* The range of what is actually on screen, for the `a` key.
 *
 * The gridded path answers this by resampling the view and taking
 * percentiles of the result; there is nothing to resample here, so the
 * readings inside the window are collected instead.  Same idea, same
 * percentiles, and it is what makes `a` mean something on a survey whose
 * one hot line would otherwise set the range for the whole flight.
 *
 * Returns 0 when there is nothing in view to measure, and leaves the range
 * alone -- a window panned off the survey must not silently restretch to
 * the two readings clipping its corner. */
/* The readings inside a rectangle, into a caller's buffer.
 *
 * Reservoir-free: every reading is tested, and once the buffer is full it
 * takes every Nth.  A survey of two million readings is one pass of
 * arithmetic and no allocation, and a regular subsample of a survey stands
 * for the survey -- the readings are in flight order, not in value order.
 *
 * The rectangle is in raster coordinates, which is what gty_view_bounds and
 * a region both give, so the same call serves a whole view and a selection
 * inside one.
 *
 * Lifted out of gty_render_vector_percentiles when the histogram turned out
 * to want the same readings: the gridded path samples tiles for both and
 * there was nothing here for the second caller to use.
 *
 * Returns how many were taken. */
int gty_render_vector_sample(const gty_raster *r, double x0, double y0,
                            double x1, double y1, float *out, int max)
{
    const gty_vector *vec = gty_raster_vector(r);
    gty_geotransform  inv;
    int64_t i, seen = 0;
    int     n = 0, f;

    if (!vec || !out || max < 1) return 0;
    if (gty_gt_invert(&r->gt, &inv) != 0) return 0;

    f = vec->field;
    if (f < 0 || f >= vec->nfields) f = 0;

    for (i = 0; i < vec->npts; i++) {
        double rx, ry;
        float  s;

        if (!isfinite(vec->x[i]) || !isfinite(vec->y[i])) continue;
        gty_gt_apply(&inv, vec->x[i], vec->y[i], &rx, &ry);
        if (rx < x0 || rx > x1 || ry < y0 || ry > y1) continue;
        s = vec->val[(size_t)f * (size_t)vec->npts + (size_t)i];
        if (!isfinite(s)) continue;
        seen++;
        if (n < max) out[n++] = s;
        else if (seen % (seen / max + 1) == 0) out[seen % max] = s;
    }
    return n;
}

int gty_render_vector_percentiles(const gty_raster *r, const gty_view *v,
                                 double plo, double phi,
                                 double *lo, double *hi)
{
    enum { NBIN = 4096 };
    static float keep[NBIN];
    double x0, y0, x1, y1;
    int    n, i0, i1, j, k;

    gty_view_bounds(v, &x0, &y0, &x1, &y1);
    n = gty_render_vector_sample(r, x0, y0, x1, y1, keep, NBIN);
    if (n < 2) return 0;

    for (j = 1; j < n; j++) {              /* insertion sort, n <= 4096 */
        float key = keep[j];
        for (k = j - 1; k >= 0 && keep[k] > key; k--) keep[k + 1] = keep[k];
        keep[k + 1] = key;
    }
    i0 = (int)(plo / 100.0 * (n - 1) + 0.5);
    i1 = (int)(phi / 100.0 * (n - 1) + 0.5);
    if (i0 < 0) i0 = 0;
    if (i1 > n - 1) i1 = n - 1;
    if (i1 < i0) i1 = i0;
    *lo = (double)keep[i0];
    *hi = (double)keep[i1];
    return 1;
}

/* The reading nearest a place, within `within` screen pixels of it.
 *
 * The readout cannot ask the grid what is under the cursor, because there is
 * no grid.  It asks this instead, and gets "--" past the edge of the tolerance
 * rather than the value of a station half the window away -- which is what a
 * nearest-neighbor search with no limit would answer, confidently. */
int64_t gty_render_vector_near(const gty_raster *r, const gty_view *v,
                               double sx, double sy, double within)
{
    const gty_vector *vec = gty_raster_vector(r);
    world_to_screen  m;
    double  best = within * within;
    int64_t i, hit = -1;

    if (!vec) return -1;
    if (w2s_build(&m, r, v) != 0) return -1;

    for (i = 0; i < vec->npts; i++) {
        double px, py, ex, ey, d;

        if (!isfinite(vec->x[i]) || !isfinite(vec->y[i])) continue;
        w2s(&m, vec->x[i], vec->y[i], &px, &py);
        ex = px - sx;
        ey = py - sy;
        d = ex * ex + ey * ey;
        if (d <= best) { best = d; hit = i; }
    }
    return hit;
}

int gty_render_vector_at(const gty_raster *r, const gty_view *v,
                        double sx, double sy, double within,
                        float *value, int32_t *line)
{
    const gty_vector *vec = gty_raster_vector(r);
    int64_t hit = gty_render_vector_near(r, v, sx, sy, within);
    int     f, k;

    if (hit < 0) return 0;
    f = vec->field;
    if (f < 0 || f >= vec->nfields) f = 0;
    *value = gty_vector_value(vec, f, hit);
    *line = -1;
    for (k = 0; k < (int)vec->nfeat; k++)
        if (hit >= vec->feat[k].first &&
            hit < vec->feat[k].first + vec->feat[k].n) {
            *line = vec->feat[k].id;
            break;
        }
    return 1;
}
