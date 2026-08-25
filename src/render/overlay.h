/* overlay.h -- lines drawn over a finished picture.
 *
 * Contours and a coordinate grid.  Both are marks on top of the colours
 * rather than a different way of colouring, so both take a framebuffer that
 * is already drawn and change some of its pixels; neither knows anything
 * about tiles, files or the terminal.
 *
 * They differ in what they are drawn from, and the difference is worth being
 * clear about.  A contour follows the *data*, so it is computed from the
 * resampled values -- one per framebuffer pixel, which the renderer can
 * already produce for the hillshade.  A grid follows the *ground*, so it is
 * computed from geometry alone and never looks at a value: it is straight
 * lines whose positions come from the view, the geotransform and a local
 * frame.  That is why the grid is drawn geometrically and the contours per
 * pixel, and not because two people wrote them.
 */
#ifndef SC_OVERLAY_H
#define SC_OVERLAY_H

#include "geo/frame.h"
#include "geo/geo.h"
#include "render/render.h"
#include "ui/view.h"

/* ------------------------------------------------------------- contours */

typedef struct {
    double base;        /* a level that is always a contour               */
    double interval;    /* the step between them; must be positive        */
    int    index_every; /* every Nth line heavier; 0 for none             */
} sc_contour_opts;

/* Beyond this the picture is more line than data and the lines stop meaning
   anything individually.  The caller is told rather than shown. */
enum { SC_CONTOUR_MAX = 400 };

/* Draws the contours of `vals` -- img->w * img->h values, NaN where there is
 * none -- over the picture.
 *
 * Marching squares was not used, and the reason is worth recording: at one
 * value per framebuffer pixel the cell is the pixel, so the interpolated
 * crossing a marching-squares implementation computes lands inside the pixel
 * it would be drawn in.  It costs an order of magnitude more arithmetic to
 * produce the same pixels.  What is drawn instead is the boundary between
 * bands: a pixel whose band differs from the one right or below it is on a
 * contour.  That gives closed, one-pixel lines by construction, handles
 * saddles without a special case, and cannot produce a dangling end.
 *
 * The lines are not a fixed colour.  A contour has to be visible over
 * whatever is underneath it, and no single tone is: black vanishes into the
 * dark end of viridis and white into the light end of grey.  Each pixel is
 * pushed away from what it already is -- darkened when it is light, lightened
 * when it is dark -- which is legible on every colormap here and needs no
 * setting.
 *
 * Returns the number of distinct levels drawn, or -1 without drawing
 * anything when the interval is not positive or would put more than
 * SC_CONTOUR_MAX levels across the values on screen. */
int sc_draw_contours(sc_image *img, const float *vals,
                     const sc_contour_opts *c);

/* ----------------------------------------------------------------- grid */

typedef struct {
    double x0, y0;      /* a line runs through here, in frame coordinates */
    double dx, dy;      /* spacing; dy <= 0 means the same as dx          */
    int    label;       /* write the coordinate at the edge               */
} sc_grid_opts;

enum { SC_GRID_MAX = 400 };

/* Draws a coordinate grid over the picture.
 *
 * The positions come from `f`, which may be a local frame with a shifted
 * origin and turned axes, or the identity -- and then the grid is on the
 * file's own coordinates.  Nothing else changes between those two cases,
 * which is the point of doing it this way rather than giving the grid a
 * coordinate system of its own.
 *
 * Everything between a frame coordinate and a framebuffer pixel is affine, so
 * a grid line is straight on screen however the frame is turned and a line
 * needs only its two ends.  They are clipped before they are rasterised: a
 * line's ends are off the framebuffer by as much as the view is zoomed in,
 * and walking a Bresenham over those pixels to reject them one at a time
 * would cost more than the whole frame.
 *
 * Returns the number of lines drawn, or -1 without drawing anything when the
 * spacing is not positive or would put more than SC_GRID_MAX lines on the
 * screen. */
int sc_draw_grid(sc_image *img, const sc_view *v, const sc_geotransform *gt,
                 const sc_frame *f, const sc_grid_opts *g);

#endif /* SC_OVERLAY_H */
