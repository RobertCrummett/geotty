#include "render/overlay.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/* ------------------------------------------------------------ contours */

/* Which band a value falls in.  Returned as a double rather than an integer
   because a raster of counts against an interval of a thousandth overflows
   every integer type there is, and the caller has to be able to see that it
   did before the answer becomes a subscript. */
static double band_of(double v, double base, double interval)
{
    return floor((v - base) / interval);
}

/* Pushes a pixel away from whatever it already is.  See the header for why
   this is not a colour. */
static void mark(sc_image *img, int x, int y, int strong)
{
    uint8_t *p;
    int      luma, i, towards, mix;

    if (x < 0 || y < 0 || x >= img->w || y >= img->h) return;
    p = img->rgb + ((size_t)y * img->w + x) * 3;

    /* Rec. 601 luma, which is close enough to decide "is this light or dark"
       and needs nothing wider than a byte times a constant. */
    luma = (p[0] * 77 + p[1] * 150 + p[2] * 29) >> 8;
    towards = luma < 72 ? 255 : 0;
    mix     = strong ? 85 : 55;              /* percent of the way there */

    for (i = 0; i < 3; i++)
        p[i] = (uint8_t)((p[i] * (100 - mix) + towards * mix) / 100);
}

int sc_draw_contours(sc_image *img, const float *vals,
                     const sc_contour_opts *c)
{
    int    w, h, x, y, any = 0;
    double lo = 0.0, hi = 0.0;

    if (!img || !img->rgb || !vals || !c) return 0;
    if (!(c->interval > 0.0)) return -1;
    w = img->w;
    h = img->h;
    if (w < 2 || h < 2) return 0;

    /* What is on screen decides whether the interval is sensible.  Asking
       the whole file would refuse an interval that is perfectly reasonable
       for the part being looked at, which is the part being contoured. */
    for (y = 0; y < h; y++) {
        const float *row = vals + (size_t)y * w;

        for (x = 0; x < w; x++) {
            double v = row[x];

            if (v != v) continue;                    /* NaN: no reading */
            if (!any) { lo = hi = v; any = 1; }
            else if (v < lo) lo = v;
            else if (v > hi) hi = v;
        }
    }
    if (!any) return 0;
    if ((hi - lo) / c->interval > (double)SC_CONTOUR_MAX) return -1;

    for (y = 0; y < h - 1; y++) {
        const float *row  = vals + (size_t)y * w;
        const float *next = row + w;

        for (x = 0; x < w - 1; x++) {
            double v = row[x], b, b2, level = 0.0;
            int    crossed = 0, strong = 0;

            if (v != v) continue;
            b = band_of(v, c->base, c->interval);

            /* Right and below.  Two of the four neighbours is enough: every
               boundary lies between some pair of adjacent pixels, and
               looking at all four would draw each one twice. */
            if (next[x] == next[x]) {
                b2 = band_of(next[x], c->base, c->interval);
                if (b2 != b) { crossed = 1; level = b > b2 ? b : b2; }
            }
            if (!crossed && row[x + 1] == row[x + 1]) {
                b2 = band_of(row[x + 1], c->base, c->interval);
                if (b2 != b) { crossed = 1; level = b > b2 ? b : b2; }
            }
            if (!crossed) continue;

            if (c->index_every > 1) {
                /* fmod rather than the operator, because the level is a
                   double for the reason band_of gives, and because a
                   negative level has to land on the same lines a positive
                   one does. */
                double m = fmod(level, (double)c->index_every);

                if (m < 0.0) m += (double)c->index_every;
                strong = (m < 0.5);
            }
            mark(img, x, y, strong);
        }
    }

    /* Levels rather than pixels: it is the number that tells the caller
       whether the interval it was given makes a readable picture. */
    return (int)((hi - lo) / c->interval) + 1;
}

/* ---------------------------------------------------------------- grid */

static void put(sc_image *img, int x, int y, const uint8_t rgb[3])
{
    uint8_t *p;

    if (x < 0 || y < 0 || x >= img->w || y >= img->h) return;
    p = img->rgb + ((size_t)y * img->w + x) * 3;
    p[0] = rgb[0];
    p[1] = rgb[1];
    p[2] = rgb[2];
}

/* Liang-Barsky against the framebuffer, a pixel in from the right and bottom
   so that the dark pass beside each pixel still lands on the picture. */
static int clip(double *x0, double *y0, double *x1, double *y1,
                double w, double h)
{
    double t0 = 0.0, t1 = 1.0;
    double dx = *x1 - *x0, dy = *y1 - *y0;
    double nx0 = *x0, ny0 = *y0;
    int    i;

    for (i = 0; i < 4; i++) {
        double p = (i == 0) ? -dx : (i == 1) ? dx : (i == 2) ? -dy : dy;
        double q = (i == 0) ? nx0 : (i == 1) ? (w - 1.0 - nx0)
                 : (i == 2) ? ny0 : (h - 1.0 - ny0);
        double r;

        if (p == 0.0) {
            if (q < 0.0) return 0;               /* parallel and outside */
            continue;
        }
        r = q / p;
        if (p < 0.0) { if (r > t1) return 0; if (r > t0) t0 = r; }
        else         { if (r < t0) return 0; if (r < t1) t1 = r; }
    }
    *x1 = nx0 + t1 * dx;
    *y1 = ny0 + t1 * dy;
    *x0 = nx0 + t0 * dx;
    *y0 = ny0 + t0 * dy;
    return 1;
}

/* The two tones sc_render_line uses, so that a grid line and a selection
   read as the same kind of mark rather than as two conventions. */
static void grid_line(sc_image *img, double fx0, double fy0,
                      double fx1, double fy1)
{
    static const uint8_t DARK[3]  = {  0,   0,   0};
    static const uint8_t LIGHT[3] = {235, 235, 238};
    int x0, y0, x1, y1, dx, sx, dy, sy, err, x, y;

    /* Not finite when the view is degenerate or the line is behind the
       projection; clipping a NaN silently draws the whole framebuffer. */
    if (fx0 != fx0 || fy0 != fy0 || fx1 != fx1 || fy1 != fy1) return;
    if (!clip(&fx0, &fy0, &fx1, &fy1, (double)img->w, (double)img->h)) return;

    x0 = (int)(fx0 + 0.5); y0 = (int)(fy0 + 0.5);
    x1 = (int)(fx1 + 0.5); y1 = (int)(fy1 + 0.5);
    dx =  abs(x1 - x0); sx = x0 < x1 ? 1 : -1;
    dy = -abs(y1 - y0); sy = y0 < y1 ? 1 : -1;
    err = dx + dy; x = x0; y = y0;

    for (;;) {
        int e2;

        put(img, x + 1, y + 1, DARK);
        put(img, x, y, LIGHT);
        if (x == x1 && y == y1) break;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x += sx; }
        if (e2 <= dx) { err += dx; y += sy; }
    }
}

/* Frame coordinates to framebuffer pixels: the whole chain, which is affine
   end to end and so keeps a straight line straight. */
static void frame_to_screen(const sc_view *v, const sc_geotransform *inv,
                            const sc_frame *f, double lx, double ly,
                            double *sx, double *sy)
{
    double wx, wy, col, row;

    sc_frame_to_file(f, lx, ly, &wx, &wy);
    sc_gt_apply(inv, wx, wy, &col, &row);
    sc_view_to_screen(v, col, row, sx, sy);
}

static void screen_to_frame(const sc_view *v, const sc_geotransform *gt,
                            const sc_frame *f, double sx, double sy,
                            double *lx, double *ly)
{
    double col, row, wx, wy;

    sc_view_to_raster(v, sx, sy, &col, &row);
    sc_gt_apply(gt, col, row, &wx, &wy);
    sc_frame_to_local(f, wx, wy, lx, ly);
}

/* The number a grid line stands for, written where the line meets the edge.
 *
 * A grid with no numbers on it is a set of lines: it says how far apart
 * things are and not where any of them is, which is half of what somebody
 * turns a grid on to find out.  The label goes at the edge rather than along
 * the line because that is where it does not cover the data.
 *
 * Drawn twice, dark then light, for the reason the lines are: no single tone
 * is legible over every colormap. */
static void grid_label(sc_image *img, double x, double y, double value)
{
    static const uint8_t LIGHT[3] = {235, 235, 238};
    char txt[32];
    int  ix, iy, wpx;

    /* A round coordinate is written out in full rather than in exponent
       form.  %g turns a northing of 6950000 into 6.95e+06, which is the one
       audience least likely to want it: a survey coordinate is read, copied
       and typed back, and nobody types 6.95e+06 into anything.  Anything
       that is not a whole number, or is too big to be one, falls back. */
    if (value == floor(value) && fabs(value) < 1e12)
        snprintf(txt, sizeof txt, "%.0f", value);
    else
        snprintf(txt, sizeof txt, "%.6g", value);
    wpx = sc_render_text_width(txt, 1);
    ix = (int)(x + 0.5);
    iy = (int)(y + 0.5);
    /* Kept whole rather than clipped: half a number is worse than none,
       because it reads as a different number. */
    if (ix < 1 || iy < 1 || ix + wpx + 1 >= img->w || iy + 8 >= img->h)
        return;
    /* Outlined, not shadowed.
     *
     * The lines above use two tones offset by a pixel, which is right for a
     * line: whichever tone the ground hides, the other one still draws a
     * line in the same place, and it reads as one mark.  A glyph has to keep
     * its shape, and a shadow gives it two -- over mid-grey both copies show
     * and the number reads embossed and doubled.  Photographed side by side
     * over the same ground before choosing.
     *
     * So: lines are two-toned, text is outlined, and every piece of text
     * drawn over the data goes through the same call. */
    sc_render_text_halo(img, ix, iy, 1, txt, LIGHT);
}

/* Where a segment crosses a horizontal or vertical line, if it does. */
static int cross_at(double a0, double b0, double a1, double b1, double at,
                    double *other)
{
    double d = a1 - a0, s;

    if (d == 0.0) return 0;
    s = (at - a0) / d;
    if (s < 0.0 || s > 1.0) return 0;
    *other = b0 + s * (b1 - b0);
    return 1;
}

int sc_draw_grid(sc_image *img, const sc_view *v, const sc_geotransform *gt,
                 const sc_frame *f, const sc_grid_opts *g)
{
    sc_geotransform inv;
    double lxmin = 0.0, lxmax = 0.0, lymin = 0.0, lymax = 0.0, dy;
    double cx[4], cy[4];
    int    i, k, kmin, kmax, drawn = 0, label;
    double want;

    if (!img || !img->rgb || !v || !gt || !f || !g) return 0;
    if (!(g->dx > 0.0)) return -1;
    if (img->w < 2 || img->h < 2) return 0;
    if (sc_gt_invert(gt, &inv) != 0) return 0;
    dy = g->dy > 0.0 ? g->dy : g->dx;

    /* All four corners, because a turned frame does not put the extremes of
       its own axes at any fixed pair of them. */
    cx[0] = 0.0;            cy[0] = 0.0;
    cx[1] = img->w - 1.0;   cy[1] = 0.0;
    cx[2] = 0.0;            cy[2] = img->h - 1.0;
    cx[3] = img->w - 1.0;   cy[3] = img->h - 1.0;

    for (i = 0; i < 4; i++) {
        double lx, ly;

        screen_to_frame(v, gt, f, cx[i], cy[i], &lx, &ly);
        if (lx != lx || ly != ly) return 0;        /* a degenerate view */
        if (i == 0) { lxmin = lxmax = lx; lymin = lymax = ly; }
        else {
            if (lx < lxmin) lxmin = lx;
            if (lx > lxmax) lxmax = lx;
            if (ly < lymin) lymin = ly;
            if (ly > lymax) lymax = ly;
        }
    }

    /* Counted before anything is drawn, so that a spacing much too fine for
       the view is refused rather than half drawn.  In floating point,
       because the count is what overflows first when the spacing is small
       and the extent is large. */
    want = (lxmax - lxmin) / g->dx + (lymax - lymin) / dy + 2.0;
    if (!(want >= 0.0) || want > (double)SC_GRID_MAX) return -1;

    /* Labels only while they can be read.  Past about this many lines they
       are closer together than the digits are wide, and a row of numbers
       running into each other is worse than a grid with none. */
    label = g->label && want <= 40.0;

    kmin = (int)floor((lxmin - g->x0) / g->dx);
    kmax = (int)ceil ((lxmax - g->x0) / g->dx);
    for (k = kmin; k <= kmax; k++) {
        double lx = g->x0 + (double)k * g->dx, sx0, sy0, sx1, sy1;

        frame_to_screen(v, &inv, f, lx, lymin, &sx0, &sy0);
        frame_to_screen(v, &inv, f, lx, lymax, &sx1, &sy1);
        grid_line(img, sx0, sy0, sx1, sy1);
        if (label) {
            double at;

            if (cross_at(sy0, sx0, sy1, sx1, 3.0, &at))
                grid_label(img, at + 2.0, 3.0, lx);
        }
        drawn++;
    }

    kmin = (int)floor((lymin - g->y0) / dy);
    kmax = (int)ceil ((lymax - g->y0) / dy);
    for (k = kmin; k <= kmax; k++) {
        double ly = g->y0 + (double)k * dy, sx0, sy0, sx1, sy1;

        frame_to_screen(v, &inv, f, lxmin, ly, &sx0, &sy0);
        frame_to_screen(v, &inv, f, lxmax, ly, &sx1, &sy1);
        grid_line(img, sx0, sy0, sx1, sy1);
        if (label) {
            double at;

            if (cross_at(sx0, sy0, sx1, sy1, 3.0, &at))
                grid_label(img, 3.0, at + 2.0, ly);
        }
        drawn++;
    }

    return drawn;
}
