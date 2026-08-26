/* view.h -- viewport mathematics.
 *
 * Pure arithmetic: no raster, no terminal, no allocation.  Everything the
 * viewer does to navigate reduces to changing (cx, cy, scale) here, which
 * makes pan/zoom easy to test in isolation.
 *
 * Coordinate spaces:
 *   raster space  - continuous level-0 pixel coordinates, +x right, +y down.
 *   screen space  - framebuffer pixels, origin at the top-left of the viewport.
 *
 * `scale` is level-0 raster pixels per screen pixel: 1.0 is 1:1, 4.0 shows the
 * dataset decimated 4x (zoomed out), 0.25 magnifies 4x.
 *
 * A screen pixel is not always square.  A character cell is typically twice as
 * tall as it is wide, so the text backends, which subdivide a cell into a
 * small grid, produce pixels of whatever shape that grid leaves over.  `par`
 * is the physical height of a screen pixel divided by its width, and the y
 * scale is `scale * par`, which is what keeps a raster pixel square on the
 * glass rather than square in the framebuffer.  1.0 for real pixel graphics.
 */
#ifndef SC_VIEW_H
#define SC_VIEW_H

#include <stdint.h>

typedef struct {
    double cx, cy;   /* viewport centre, raster space           */
    double scale;    /* raster pixels per screen pixel, in x    */
    double par;      /* screen pixel height / width, physically */
    int    w, h;     /* viewport size, screen pixels            */
} sc_view;

void sc_view_init(sc_view *v, int w, int h);

/* Raster pixels per screen pixel down the y axis: scale * par. */
double sc_view_scale_y(const sc_view *v);

/* Sets the pixel aspect, ignoring values that are not positive and finite.
   The scale follows, so the region on screen stays on screen: a taller pixel
   covers more world per row, and leaving the scale alone would quietly shrink
   what the view frames. */
void sc_view_set_par(sc_view *v, double par);

/* Screen <-> raster mapping. */
void sc_view_to_raster(const sc_view *v, double sx, double sy,
                       double *rx, double *ry);
void sc_view_to_screen(const sc_view *v, double rx, double ry,
                       double *sx, double *sy);

/* Frames an arbitrary rectangle of raster space: the scale that just contains
   it, centred, with a little margin.  What zooming to a selected region is. */
void sc_view_frame(sc_view *v, double x0, double y0, double x1, double y1);

/* Frames the whole raster with a little margin. */
void sc_view_fit(sc_view *v, int64_t rw, int64_t rh);

/* Changes the viewport size, keeping the centre and the scale: a bigger window
   shows more of the dataset at the same magnification, which is what a window
   getting bigger should do, and what nothing else does to the view behind the
   user's back. */
void sc_view_resize(sc_view *v, int w, int h);

/* The other thing a change of viewport size can mean: keep the centre and
   keep what is framed, and let the magnification follow.  The same ground,
   drawn into fewer or more screen pixels.
 *
 * sc_view_resize is for the window changing size -- more window, more
 * dataset, same magnification.  This is for the framebuffer changing
 * resolution underneath a window that has not moved: the picture is to cover
 * the same cells and show the same ground, in coarser pixels.  Halving both
 * sides doubles the scale, and the pyramid level the renderer picks follows
 * it, which is most of why a coarse frame is cheap rather than merely small.
 *
 * The scale is taken from the width.  If the two sides are not reduced by
 * quite the same ratio -- integer division makes that likely -- the framed
 * height moves by the difference, which at these sizes is a fraction of a
 * row.  Nothing here is the view the user is told about: the caller renders
 * from a copy and keeps the original. */
void sc_view_resample(sc_view *v, int w, int h);

/* True when the view is exactly what sc_view_fit would produce for a raster of
   this size -- that is, when the user is looking at the whole dataset rather
   than at a part of it.  Derived rather than remembered, so no command has to
   know to clear a flag, and so it cannot go stale.

   The caller uses it to decide what a resize means: a view framing the whole
   dataset should still frame it afterwards, while a view zoomed into a feature
   should keep its magnification.  It is also what repairs the first fit, which
   is always made against a provisional viewport -- the terminal has not yet
   said how big a character cell is when the program starts. */
int sc_view_is_fit(const sc_view *v, int64_t rw, int64_t rh);

/* True when the *scale* is the one sc_view_fit would choose, wherever the
   view happens to be centred.

   This is the question a resize should ask, and asking the stricter one cost
   a real bug: pan once and the view is no longer a fit, so a later resize
   preserved its magnification instead of refitting -- and the first resize
   every session is the one that replaces the provisional character cell with
   the real one.  Pressing `j` in the first fifty milliseconds therefore left
   the dataset drawn at two thirds of the window for the rest of the session,
   photographed and measured in Windows Terminal.

   Keeping the magnification is right for a view zoomed into a feature.  It is
   wrong for a view showing the whole dataset that has merely been nudged, and
   what makes it wrong is the scale, not the centre. */
int sc_view_is_fit_scale(const sc_view *v, int64_t rw, int64_t rh);

/* Multiplies `scale` by `factor` (>1 zooms out) keeping the raster point
   currently under (sx, sy) fixed on screen.
 *
   Takes the raster size because it clamps the scale itself, and has to: a
   caller that clamped afterwards got a centre computed for a scale the view
   did not end up with, and the anchor slid by that difference every time.
   See the note on the definition. */
void sc_view_zoom_at(sc_view *v, double factor, double sx, double sy,
                     int64_t rw, int64_t rh);

/* Pans by a screen-pixel delta. */
void sc_view_pan_screen(sc_view *v, double dx, double dy);

/* Keeps the centre within one viewport of the dataset so the user cannot get
   lost in empty space. */
void sc_view_clamp(sc_view *v, int64_t rw, int64_t rh);

/* Clamps `scale` to a sane range for a raster of this size. */
void sc_view_clamp_scale(sc_view *v, int64_t rw, int64_t rh);

/* Overview level to sample from: the largest level whose 2^L decimation is
   still no coarser than the current scale.  Result is in [0, nlevels-1]. */
int sc_view_level(const sc_view *v, int nlevels);

/* Raster-space rectangle covered by the viewport (half-open, unclamped). */
void sc_view_bounds(const sc_view *v, double *x0, double *y0,
                    double *x1, double *y1);

#endif /* SC_VIEW_H */
