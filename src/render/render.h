/* render.h -- CPU renderer: tiles in, RGB framebuffer out.
 *
 * The interface is deliberately narrow (one call, no state) so that a GPU
 * renderer can be dropped in later with the same semantics.
 */
#ifndef GTY_RENDER_H
#define GTY_RENDER_H

#include <float.h>
#include <math.h>
#include <stdint.h>

#include "data/tilecache.h"
#include "render/colormap.h"
#include "ui/view.h"

typedef struct {
    uint8_t *rgb;      /* w * h * 3, row-major, top-left origin */
    /* One byte per pixel, non-zero where that pixel is a real sample.  Every
       renderer here fills it, and it is what gty_render_outline draws from:
       the boundary of a survey is ragged, so it cannot be got from the
       dataset's rectangle, and it cannot be got from the colors either --
       the first entry of the grays colormap is the background color. */
    uint8_t *have;     /* w * h                                 */
    int      w, h;
    size_t   cap;
} gty_image;

void gty_image_resize(gty_image *img, int w, int h);
void gty_image_free(gty_image *img);

typedef struct {
    const gty_colormap *cmap;
    double  vmin, vmax;
    /* Outside the dataset, and inside it with no reading.  The same color
       by default, and deliberately: the difference between "no survey here"
       and "survey here, nothing recorded" is not something a shade of gray
       can say, and two grays that nearly match read as a mistake.  Where the
       data stops is said by the outline instead, which draws a line. */
    uint8_t bg[3];
    uint8_t nodata_rgb[3];
    uint8_t loading_rgb[3]; /* nothing available at any level yet         */
    int     invert;
    /* A three-channel composite in plain red, green and blue rather than
       the ternary basis.  See gty_render_ternary. */
    int     primaries;
    /* How the range is spread over the ramp: GTY_CMAP_SIZE entries mapping
       the linear position of a value to the ramp entry it takes, or NULL
       for linear, which is the same thing as the identity and cheaper.
     *
       A lookup rather than a formula because the useful ones are not all
       formulas.  Equal-area is a cumulative histogram of what is on screen
       and has no closed form; logarithmic does, and putting both through one
       table means the renderer has one path and the color bar cannot fall
       out of step with the picture -- which it would, drawn from the ramp
       while the picture came from a formula. */
    const uint8_t *tf;
    /* Draw each line of a survey as a trace: how many framebuffer rows the
       range vmin..vmax covers, or 0 to draw the readings where they lie.
       See trace_of in vecdraw.c. */
    double  wiggle;
} gty_render_opts;

/* Where screen pixel (0, 0) lands in the samples of a pyramid level, and how
 * far one pixel steps.  Level-space coordinates: divide the raster coordinate
 * by 2^level.
 *
 * This exists so that the renderer and anything else that wants to know which
 * sample a pixel took compute the same number *the same way*.  They are the
 * same number in real arithmetic and not always the same double: the renderer
 * walks a row as origin + x*step, and the obvious way to answer for a point
 * -- take the raster coordinate and divide it down -- associates the
 * multiplications differently.  Within an ulp of a sample boundary the two
 * floors then differ by one, and the readout names the sample beside the one
 * that was drawn.  Measured before this existed: one screen column per zoom
 * step, out of eighty, constant all the way down the column and in both
 * directions.
 *
 * `iw` and `ih` are the image's dimensions, not the view's, because the image
 * is what the picture is centered on -- see render_core. */
void gty_render_pixel_origin(const gty_view *v, int level, int iw, int ih,
                            double *ox, double *oy,
                            double *step_x, double *step_y);

/* Which sample a pixel takes, from the origin and step gty_render_pixel_origin
 * gives.  One expression, in one place, because the renderer and the readout
 * have to agree about it -- which is the same reason the origin is shared.
 *
 * The nudge is the whole of it.  `origin + i * step` is a multiply and an
 * add, so its error is about one ulp of the result -- it does not grow with
 * i -- but one ulp is enough when a boundary lands on an integer, and the
 * intended arithmetic puts boundaries on integers all the time.  Three
 * subpixel rows to a sample is 120/40 exactly, and in doubles it is
 * 2.9999999999999996, so a boundary that should be at 39 arrives at
 * 38.99999999999999 and floor gives the sample before it.  That draws one
 * sample two bands tall where every other is three, and everything below it
 * moves up by a band: measured at a 10x20 cell, sextant, zoom 4:1, twice in
 * an 87-row picture, and visible.
 *
 * Nudging by a few ulps of the value moves a boundary only where it is
 * already within a few ulps, which is exactly the case that is wrong, and by
 * less than any distance the inputs can express.  It is not an epsilon
 * chosen to make a test pass: eight ulps of a level coordinate is under a
 * billionth of a sample at any raster this can open, and the alternative --
 * exact rational arithmetic for a step that comes from a double scale -- is
 * a great deal of machinery for the same answer.
 */
static inline int64_t gty_render_sample_at(double origin, double step,
                                             int i)
{
    double v = origin + (double)i * step;
    return (int64_t)floor(v + fabs(v) * 8.0 * DBL_EPSILON);
}


/* Builds one of those tables.
 *
 * `equal` needs the values it is to equalize: a cumulative histogram of the
 * samples on screen, so that each ramp entry covers the same number of
 * readings and the colors say where the data actually is.  NaN is skipped.
 * Returns 0 if there is nothing to equalize -- a view with no readings, or
 * one where every reading is the same number -- in which case the table is
 * left as the identity and the caller should say so.
 *
 * `log` needs nothing but its own shape.  Decades is how many powers of ten
 * the ramp spans; three is the usual choice for counts. */
int  gty_render_tf_equal(uint8_t *tf, const float *vals, int n,
                        double vmin, double vmax);
void gty_render_tf_log(uint8_t *tf, double decades);
void gty_render_tf_identity(uint8_t *tf);

/* One sample, one color: normalize into the table, clamp NaN-safely, spread,
   invert.  The single copy both renderers color through -- the tile walk in
   render.c and the point walk in vecdraw.c -- so a value gets one color
   whichever of them drew it.  `norm` is (GTY_CMAP_SIZE - 1) / (vmax - vmin),
   precomputed by the caller because both loops are hot. */
void gty_render_color(uint8_t *px, const gty_colormap *cm, double value,
                      double vmin, double norm, int invert,
                      const uint8_t *tf);

/* Draws the view into img, sampling the coarsest pyramid level that still
   has at least one sample per screen pixel.  Nearest neighbor: at the zoom
   levels a viewer actually uses, the pyramid has already done the averaging.
 *
 * Where the wanted tile is still loading it falls back to a coarser level, so
 * a cold view appears immediately as a blocky image and sharpens as tiles
 * land.  The one thing it waits for is the coarsest level, which the pyramid
 * guarantees is a single tile: that bounds the stall at one tile read per
 * frame and means real data is always drawn.  loading_rgb is used only if
 * even that cannot be obtained. */
void gty_render(gty_image *img, gty_tilecache *tc, gty_raster *r,
               const gty_view *v, const gty_render_opts *o);

/* The same walk, resampling into a float buffer instead of coloring it.
 *
 * Anything that is not a real sample is NaN -- outside the dataset, nodata,
 * or nothing loaded yet -- because a caller combining two rasters wants all
 * three treated the same way.  `dst` holds w*h floats.
 *
 * That is right for the arithmetic and wrong for the color: a place no
 * raster covers is background, and a place a raster covers with no reading
 * is nodata.  `cov`, if not NULL, records which -- 1 at every pixel this
 * raster covers, including the ones where the reading is missing, and *left
 * alone* elsewhere, so several rasters accumulate into one buffer the caller
 * has zeroed.  A difference is uncovered only where neither side is.
 *
 * This exists so that two datasets can be differenced at the same ground
 * position: resample each, subtract, then color the result. */
void gty_render_values(float *dst, uint8_t *cov, int w, int h,
                      gty_tilecache *tc, gty_raster *r, const gty_view *v);

/* Colors a float buffer of img->w * img->h values: uncovered takes the
   background, covered-but-NaN takes the nodata color.  `cov` may be NULL,
   and then every NaN is nodata.  The other half of the pair above. */
void gty_render_from_values(gty_image *img, const float *vals,
                           const uint8_t *cov, const gty_render_opts *o);

/* One channel of a ternary image: the resampled values and the range that
   fills its ramp.  Three of these make a picture. */
typedef struct {
    const float *v;          /* img->w * img->h values, NaN where none */
    double       vmin, vmax;
} gty_ternary_channel;

/* Three channels into one picture, the way a radiometric survey is read.
 *
 * Potassium, thorium and uranium are three counts of the same ground, and the
 * question asked of them is which of the three dominates where -- so they are
 * shown at once, one per color, rather than three pictures side by side.
 *
 * The three ramps are not red, green and blue.  The eye is not equally
 * sensitive to the primaries: in CIELAB their lightnesses are 53, 88 and 32,
 * so a unit of thorium on the green channel arrives looking nearly three
 * times as strong as the same unit of uranium on the blue one, and which
 * mineral appears to dominate an image depends partly on which channel it was
 * assigned to.  Kovesi's basis colors for ternary images fix that: they
 * reach lightness 50, 46 and 44, within six of each other, so the picture
 * says what the data says.  See cet.c.
 *
 * A pixel needs all three channels to have a value.  Two counts and a hole is
 * not a ternary color, and drawing it as though the missing channel read
 * zero would invent a mineral deficit that the survey never measured -- the
 * same reason a difference against nothing is not zero. */
void gty_render_ternary(gty_image *img, const gty_ternary_channel ch[3],
                       const gty_render_opts *o);

/* Draws a line of `rgb` around every boundary between sample and no sample,
   from img->have, which the renderer above has just filled.
 *
 * On the empty side, so no reading is covered up by it -- and so the line is
 * outside the survey rather than eating into its edge.  One pixel wide: the
 * text backends fit a whole frame into a few hundred pixels, and two would be
 * a border rather than an edge.
 *
 * It draws round interior holes as well as round the outside, because both
 * are the same statement -- the survey stops here -- and a hole with no line
 * round it looks like ground that was measured as nothing.  A hole one pixel
 * across therefore comes out entirely as line, which is the right way round:
 * the alternative is a hole nobody can see.
 *
 * Costs 4.0 ms of a 2640x1419 frame.  It cost 39.8 -- three quarters of
 * the whole thing -- until the walk was turned inside out.
 *
 * That number replaces "0.6 ms of a 2640x1419 frame -- 14.3 against 13.7",
 * which stood here and does not reproduce.  Two methods agree on the new
 * one to within a tenth of a per cent: gtybench --border times the call
 * itself inside the frame, and running gtybench with and without the pass
 * differences it out the way the old note said it had.  39.77 timed,
 * 39.84 differenced, thirty frames each.  What changed between then and
 * now is not recorded anywhere; the fourteen-neighbor reach this walk has
 * today is the obvious suspect, and it is a suspect rather than an answer.
 *
 * What the cost follows is how much of the frame is empty, not how big the
 * frame is, because an empty pixel is the one that has to look around it.
 * At 1600x1200: 4.65 ms with the data filling the frame, 26.44 ms with the
 * same raster zoomed out to a corner of it.  A survey with holes in it
 * pays in the middle -- 17.7 ms for the Abitibi grid at fit, against a
 * frame that costs 8.9 without the pass.
 *
 * What fixed it was neither of those readings but the shape of the box.
 * Fourteen offsets in a 3x5 rectangle is a separable dilation: a pixel is
 * next to data if some row within two of it has data within one column, so
 * the columns can be ORed once per pixel and the rows five at a time over
 * that.  Two operations a pixel instead of fourteen probes -- and the
 * fourteen were paid in full by every empty pixel with nothing near it,
 * which on a zoomed-out survey is nearly all of them.
 *
 * Measured after, the same two ways: 17.55 ms to 2.16 at 1600x1200, 39.77
 * to 4.05 at 2640x1419, 26.44 to 2.20 with the raster zoomed into a corner
 * -- and the frame around it from 51.99 ms to 17.10, which is the
 * difference between nineteen frames a second and fifty-eight.  The cost
 * no longer follows how empty the frame is, because nothing asks any more:
 * 2.16 against 2.20 for a full frame and an almost empty one.
 *
 * The output is the same output.  Four views -- fit, zoomed in, zoomed
 * out, and a raster with no holes -- render byte-identical PNGs before and
 * after, which is the only claim worth making about a rewrite of something
 * that draws.
 *
 * Measured again where it is felt, which is not where it was measured.
 * On WezTerm at 1760x989 the warm render went from 16.1 ms to 11.8, 12.1
 * and 15.9 over three runs -- a real gain, and a smaller one than the
 * headless figures suggest, because a terminal frame is not its render.
 * The same frame spends 19 ms writing 2,269 KB down the pipe and 4 ms
 * encoding it, so the whole frame moved from about 35 ms to about 34.
 * The write is the largest part and the one nobody suspects, which is
 * what this project keeps saying and what this optimization has just
 * demonstrated against itself.
 *
 * Where the gain is whole is the headless path -- `--render`, sessions
 * rendered by a script, gtybench -- and on the text backends, whose frames
 * are a few hundred pixels and whose writes are correspondingly small.
 *
 * `:noborder` turns it off, which mattered more before this. */
void gty_render_outline(gty_image *img, const uint8_t rgb[3]);

/* Points and lines, drawn where they are.
 *
 * The gridded renderer walks the framebuffer and asks the data what is at
 * each pixel; this walks the data and puts each reading where it belongs,
 * which is the only way round that works when the readings are not on a
 * grid.  Draws over whatever is already in `img` -- for a vector dataset
 * that is the background gty_render leaves behind, since its read_tile
 * answers NaN everywhere.  See vecdraw.c.
 *
 * So the frame cost follows the number of readings and not the size of the
 * window, which is the opposite of every other renderer here and was worth
 * measuring rather than assuming.  Timed by rendering the same file at
 * 400x300 and at 1600x1200: sixteen times the pixels adds 26 ms at twenty
 * thousand readings and 33 ms at a million -- the same pixel cost either
 * way -- while the readings add about 36 ms per million at either size.
 * The parse is separate and much larger: 321 ms to open a million-reading
 * file, once.
 *
 * What that costs a user: a million-station survey spends more than the
 * 24 ms coarse threshold on the walk alone, so panning it draws at half
 * resolution the whole time.  That is the mechanism working -- the picture
 * stays responsive and softens -- but it means the threshold is reached by
 * the data rather than by the window, and no smaller window will get it
 * back.  A spatial index over the readings is the fix if one is ever
 * wanted; nothing here needs it yet. */
void gty_render_vector(gty_image *img, const gty_raster *r, const gty_view *v,
                      const gty_render_opts *o, int cx0, int cx1);

/* The range of the readings inside the view, for the `a` key.  Returns 0
   when there is nothing in view to measure, and then leaves lo/hi alone. */
/* The readings inside a rectangle of raster coordinates, subsampled to fit
   the buffer.  Returns how many were taken. */
int gty_render_vector_sample(const gty_raster *r, double x0, double y0,
                            double x1, double y1, float *out, int max);

int gty_render_vector_percentiles(const gty_raster *r, const gty_view *v,
                                 double plo, double phi,
                                 double *lo, double *hi);

/* The reading nearest (sx, sy) in screen pixels, within `within` of it, for
   the readout.  Returns 0 when nothing is that close, which is what stops
   the cursor reporting a station half the window away. */
int gty_render_vector_at(const gty_raster *r, const gty_view *v,
                        double sx, double sy, double within,
                        float *value, int32_t *line);

/* Which reading that is, as an index into the survey's points, or -1. */
int64_t gty_render_vector_near(const gty_raster *r, const gty_view *v,
                               double sx, double sy, double within);

/* Draws the color scale into a corner of the framebuffer: the ramp the
   values are being mapped through, so a picture can be read as data rather
   than as a picture.  It goes in here rather than in the terminal layer
   because the framebuffer is what every backend draws, from Sixel
   down to half-blocks -- one implementation covers all of them.
 *
 * It scales itself to the framebuffer, which is 1760x989 for pixel graphics
 * and 160x69 for the sextant grid; a fixed size would be invisible on one and
 * cover a quarter of the other.  The numbers at its ends live in the status
 * line, since a framebuffer has no font. */
/* The rows at the foot of the picture a color bar would take, or 0 if it
   would not be drawn.  See gty_render_colorbar. */
int gty_render_colorbar_rows(const gty_image *img, int labeled);

void gty_render_colorbar(gty_image *img, const gty_render_opts *o,
                        const char *lo, const char *hi);

/* A distance scale: a bar of a round number of world units, labeled.
   `world_per_px` is how much of the world one framebuffer pixel covers and
   `unit` names it -- meters for a projected raster, degrees for a geographic
   one -- and the caller is the only thing that knows which. */
/* Text with a dark outline, legible over a picture of any color.  Plain
   gty_render_text is for text on ground this program chose; anything drawn
   over the data wants this one. */
void gty_render_text_halo(gty_image *img, int x, int y, int scale,
                         const char *s, const uint8_t rgb[3]);

/* `unit` is 1 for meters, 0 for degrees, -1 for a length nobody named. */
void gty_render_scalebar(gty_image *img, double world_per_px, int unit);

/* The smallest text this can draw and still be read: five pixels tall, and
   only the characters a number or a distance needs.  Exposed because the
   color scale and the distance scale both label themselves, and because a
   framebuffer is the only surface every backend shares. */
void gty_render_text(gty_image *img, int x, int y, int scale, const char *s,
                    const uint8_t rgb[3]);
/* Whether every character of `s` has a shape in the font.  One that has not
   is drawn as nothing, which can make another word of it. */
int  gty_render_can_write(const char *s);

int  gty_render_text_width(const char *s, int scale);

/* The text scale the two color-bar labels can be drawn at without touching,
   or 0 if even the smallest will not fit and neither should be drawn.
 *
 * A seam rather than an inline calculation because it is the whole of the bug
 * it exists for: the bar is a quarter of the frame and the numbers are
 * whatever the data needs, so at 400 pixels a range of 1.247e-05 to 85.82
 * came out as `1.247e-086.82` -- one wrong number rather than two right ones.
 * Pixels cannot tell two overlapping labels from one wide one, so the
 * decision is tested here instead of in the picture. */
int  gty_render_label_scale(const char *lo, const char *hi, int bw, int tscale);

/* Asks the cache to start on the ring of tiles just outside the viewport, so
   that panning does not wait for them.  Does nothing without workers. */
void gty_render_prefetch(gty_tilecache *tc, gty_raster *r, const gty_view *v);

/* Single-sample lookup, for the value readout.  Returns NaN outside the
   raster. */
float gty_render_sample(gty_tilecache *tc, gty_raster *r, int level,
                       int64_t lx, int64_t ly);

/* Non-blocking sample.  Returns 1 and stores the value (NaN outside the
   raster), or 0 if the tile is still loading. */
int gty_render_sample_try(gty_tilecache *tc, gty_raster *r, int level,
                         int64_t lx, int64_t ly, float *out);

/* The values below which `plo` and `phi` percent of the samples the view
   covers fall, found on a coarse grid rather than exhaustively: cheap
   enough for a keypress at any zoom.  Returns 1 if anything valid was
   visible, 0 otherwise (lo/hi untouched).
 *
 * Minimum and maximum are the wrong contrast for most real data: one hot
 * pixel, one unflagged spike, one edge artifact, and everything of interest
 * is squeezed into the middle two colors of the ramp.  Clipping a couple of
 * per cent off each end is what every GIS does by default and what makes a
 * radiometric survey legible.  Pass 0 and 100 to get the extremes back --
 * there used to be a second function for exactly that, duplicating most of
 * this one, with gtybench as its only caller outside the tests. */
int gty_render_visible_percentiles(gty_tilecache *tc, gty_raster *r,
                                  const gty_view *v, double plo, double phi,
                                  double *lo, double *hi);

/* Fills `out` with up to `max` samples of the rectangle, on the same coarse
   grid the contrast stretch uses.  Exposed because the histogram needs the
   samples themselves rather than a summary of them. */
int gty_render_sample_region(gty_tilecache *tc, gty_raster *r, int level,
                            double x0, double y0, double x1, double y1,
                            float *out, int max);

/* The distribution of those samples, drawn in the top-right corner.
 *
 * Each bar is colored by the colormap at the value it represents, and bars
 * outside the display range are gray -- so the picture says which colors are
 * in use and how much data is being clipped onto the ends of the ramp.  That
 * is the question `[` `]` `{` `}` are being pressed to answer, and until this
 * existed they were being pressed blind. */
void gty_render_histogram(gty_image *img, const gty_render_opts *o,
                         const float *values, int n,
                         double dmin, double dmax);

/* Samples `n` points evenly along a line given in level-0 coordinates.  A
   point with no value -- outside, nodata, or not loaded -- is NaN.  Returns
   how many were written, which is `n` or zero. */
int gty_render_sample_line(gty_tilecache *tc, gty_raster *r, int level,
                          double x0, double y0, double x1, double y1,
                          float *out, int n);

/* Draws those samples as a profile across the top of the frame.
 *
 * On its own vertical scale rather than the color range: a profile is read
 * for the shape of the variation along it, and clipping that to whatever the
 * picture happens to be stretched to would flatten the shape.  The line is
 * colored by the colormap, so a feature on the profile and the same feature
 * on the map are the same color and can be found by eye. */
void gty_render_profile(gty_image *img, const gty_render_opts *o,
                       const float *v, int n);

/* The same plot with the bands of one place across it instead of a distance,
   and a line down it at `band`, the one the map is showing.  A handful of
   values is joined by straight lines rather than drawn as steps, and a band
   with nothing there is a gap.  Drawn empty when no value has arrived yet,
   so that the box does not blink as the cursor moves. */
void gty_render_curve(gty_image *img, const gty_render_opts *o,
                      const float *v, int n, int band);

typedef struct {
    int    n;              /* valid samples found; 0 means nothing else is set */
    double min, max, mean;
    double lo, hi;         /* the percentiles that were asked for */
} gty_stats;

/* The same coarse scan over an arbitrary rectangle, in level-0 sample
   coordinates, plus the summary a person wants when they have drawn a box
   around something: how many samples, and what they are.
 *
 * `level` is which pyramid level to read, normally gty_view_level for what the
 * screen is showing -- statistics over a region should describe the data the
 * user is looking at, not silently read finer data they are not. */
int gty_render_stats(gty_tilecache *tc, gty_raster *r, int level,
                    double x0, double y0, double x1, double y1,
                    double plo, double phi, gty_stats *out);

/* A rectangle outline, drawn twice in contrasting colors one pixel apart so
   that it is visible against any colormap.  Coordinates are framebuffer
   pixels and may lie outside it; the parts that do are clipped. */
void gty_render_rect(gty_image *img, int x0, int y0, int x1, int y1);

/* A line between two framebuffer points, in the same two tones as the
   rectangle so that a line and a box read as the same kind of mark. */
void gty_render_line(gty_image *img, int x0, int y0, int x1, int y1);

#endif /* GTY_RENDER_H */
