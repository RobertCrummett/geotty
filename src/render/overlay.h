/* overlay.h -- lines drawn over a finished picture.
 *
 * Contours and a coordinate grid.  Both are marks on top of the colors
 * rather than a different way of coloring, so both take a framebuffer that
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
#ifndef GTY_OVERLAY_H
#define GTY_OVERLAY_H

#include "geo/frame.h"
#include "geo/geo.h"
#include "render/render.h"
#include "ui/view.h"

/* ------------------------------------------------------------- contours */

typedef struct {
    double base;        /* a level that is always a contour               */
    double interval;    /* the step between them; must be positive        */
    int    index_every; /* every Nth line heavier; 0 for none             */
    /* The sample lattice in framebuffer pixels: how far apart neighboring
       raster samples are drawn, and where the center of the sample nearest
       the top-left corner lands.  Separate axes because a character cell is
       not square and the vertical scale carries that.  The caller knows the
       view; this file must not. */
    double stepx, stepy;
    double ox, oy;
    /* How many screen pixels one framebuffer pixel covers, or 0 for one.
     *
     * The threshold below is about what a person can see, and while the
     * view is moving the framebuffer is half size and drawn to the same
     * cell box -- so one of its pixels is two on the screen, and lines
     * two and a half framebuffer pixels apart are five apart to the eye.
     * Measuring the image rather than the screen dropped exactly those
     * lines, which is a flicker where a view between three and six pixels
     * per sample is panned.  Caught in a log, not by eye: the frame said
     * "half resolution while moving" and the contour said "2.5x2.5 px per
     * sample" five milliseconds later.
     *
     * The geometry does not use this.  A cell is still stepx framebuffer
     * pixels wide, because that is where the samples are. */
    double pixel_scale;
} gty_contour_opts;

/* Below this many pixels per sample nothing is drawn.
 *
 * A contour says where a surface crosses a value, and under a few pixels
 * per sample there is no room to say it: the lines land on each other,
 * cover the colors they annotate, and crawl about as the resampler
 * reassigns samples to pixels while the view moves.  Three was chosen by
 * looking at a magnetic survey -- at two the lines are a gray wash, at
 * three they read as lines, at four there is no doubt.  geotty says why
 * rather than drawing nothing silently. */
enum { GTY_CONTOUR_MIN_PX = 3 };

/* Beyond this the picture is more line than data and the lines stop meaning
   anything individually.  The caller is told rather than shown. */
enum { GTY_CONTOUR_MAX = 400 };

/* Draws the contours of `vals` -- img->w * img->h values, NaN where there is
 * none -- over the picture.
 *
 * Marching squares over the sample lattice, not over the pixels.
 *
 * The first version marched the pixels and this header argued for it: at
 * one value per framebuffer pixel the cell is the pixel, so an interpolated
 * crossing lands inside the pixel it would be drawn in, and the arithmetic
 * buys nothing.  True at 1:1, truer zoomed out -- and it quietly assumed
 * the view is never zoomed in.  It usually is.  At ten pixels per sample
 * the value field is flat across each sample's footprint, so a band
 * boundary is a sample boundary, and what came out was a staircase of
 * ten-pixel steps along the cell edges: an outline of the grid rather than
 * of the surface.  Photographed on a magnetic survey and reported from
 * use.
 *
 * So the cells are samples, the crossings are interpolated along the cell
 * edges, and the segments between them are drawn as lines.  A contour
 * through the corner of four samples cuts the corner, which is what a
 * contour does.  The two ambiguous cases -- opposite corners above the
 * level, the other two below -- are resolved by the mean of the four,
 * which is the standard choice and the only one that cannot produce
 * segments that cross.
 *
 * The cells run one further out than the sample centers on every side, so
 * a contour meets the edge of the picture instead of stopping half a
 * sample inside it.  Their outer corners read the edge sample, which is
 * what a sample means -- the last thing known, covering the strip it sits
 * in.  It cannot invent data: the field is NaN where there is no reading,
 * so a cell reaching past the survey still has a NaN corner and is still
 * skipped whole.
 *
 * Nothing is drawn below GTY_CONTOUR_MIN_PX pixels per sample; see there.
 * That threshold is read against the frame being drawn, which while the
 * view is moving is half resolution and therefore half the pixels per
 * sample.  A view between three and six pixels per sample loses its
 * contours for the frames it is moving in and has them back when it
 * stops.  Argued rather than measured -- catching it needs a photograph
 * taken during a pan -- and left alone: the coarse frame genuinely cannot
 * show those lines, so drawing them anyway would be the wrong answer to a
 * flicker.
 *
 * Cost, and the command that produces it -- gtybench grew --contour so that
 * this paragraph could be re-run rather than believed:
 *
 *     build\gtybench.exe --size 1600x1000 --zoom 0.1 --frames 20 \
 *                       --contour 50 data\survey.gty
 *
 * On data/survey.gty at ten pixels per sample: the frame is 8.8 ms with
 * the contours off, and the lines add 6.8 ms at an interval of a hundred,
 * 6.9 ms at fifty, 6.9 ms at ten.  The floor is the min-max scan over
 * every pixel, which the pixel-marching version paid too, and it is most
 * of the cost -- tightening the interval from a hundred to ten adds a
 * tenth of a millisecond, because the levels are cheap next to the scan.
 *
 * The figures here before this said 27, 55 and 70 ms against a 99 ms
 * frame, measured "over a magnetic survey".  There is no such file in the
 * tree, and the baseline alone is eleven times what the same frame size
 * and zoom measure here, so the difference is the dataset or the machine
 * rather than these lines.  They are not reproducible from what was
 * written down, which is the whole reason the command is above.
 *
 * The lines are not a fixed color.  A contour has to be visible over
 * whatever is underneath it, and no single tone is: black vanishes into the
 * dark end of viridis and white into the light end of gray.  Each pixel is
 * pushed away from what it already is -- darkened when it is light, lightened
 * when it is dark -- which is legible on every colormap here and needs no
 * setting.
 *
 * Returns the number of distinct levels drawn; -1 without drawing anything
 * when the interval is not positive or would put more than GTY_CONTOUR_MAX
 * levels across the values on screen; -2 when the view is too far out for
 * a contour to mean anything.  The caller reports the two refusals
 * differently: a coarser interval is the remedy for one and zooming in is
 * the remedy for the other. */
int gty_draw_contours(gty_image *img, const float *vals,
                     const gty_contour_opts *c);

/* ----------------------------------------------------------------- grid */

typedef struct {
    double x0, y0;      /* a line runs through here, in frame coordinates */
    double dx, dy;      /* spacing; dy <= 0 means the same as dx          */
    int    label;       /* write the coordinate at the edge               */
    /* Rows at the foot of the picture already spoken for, so a label is
       not written into them.  The color bar sits there and is drawn
       afterward, so a northing label whose line crosses the left edge low
       enough came out as the first two digits of a number with the bar's
       own text over the rest -- a fragment, which is worse than either
       showing it or leaving it out.  Zero when nothing is reserved. */
    int    reserve_bottom;
} gty_grid_opts;

enum { GTY_GRID_MAX = 400 };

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
 * needs only its two ends.  They are clipped before they are rasterized: a
 * line's ends are off the framebuffer by as much as the view is zoomed in,
 * and walking a Bresenham over those pixels to reject them one at a time
 * would cost more than the whole frame.
 *
 * Returns the number of lines drawn, or -1 without drawing anything when the
 * spacing is not positive or would put more than GTY_GRID_MAX lines on the
 * screen. */
int gty_draw_grid(gty_image *img, const gty_view *v, const gty_geotransform *gt,
                 const gty_frame *f, const gty_grid_opts *g);

#endif /* GTY_OVERLAY_H */
