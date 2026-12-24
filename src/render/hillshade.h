/* hillshade.h -- shaded relief.
 *
 * A surface lit by a low sun.  The gradient of the values makes a normal, the
 * normal is dotted with a light direction, and the result darkens or replaces
 * the color.  It is the oldest trick in terrain visualization and it works on
 * anything that varies smoothly across the ground, which includes most
 * potential-field and radiometric data -- where "relief" is a metaphor and the
 * program should say so rather than pretend otherwise.
 *
 * Two things about the geometry are deliberate and easy to get silently wrong.
 *
 * The gradient is taken over ground distance, not over samples, so the caller
 * hands over the ground spacing of a framebuffer pixel with its sign: how far
 * east one column is and how far north one row is.  A north-up raster has a
 * negative `north_per_row`, and using its magnitude instead would light the
 * picture from the opposite side without changing anything visible enough to
 * notice.
 *
 * And the vertical exaggeration `z` is the ratio of the value's units to the
 * ground's.  For a DEM in meters on a metric grid it is 1 and the slope is the
 * real slope.  For counts per second against meters, or for anything at all
 * against a geotransform in degrees, there is no such number: something has to
 * choose one, and whatever it chooses is a picture rather than a measurement.
 * gty_hillshade_auto_z chooses; the caller is expected to say which happened.
 */
#ifndef GTY_HILLSHADE_H
#define GTY_HILLSHADE_H

#include "render/render.h"

/* Where the samples are, in framebuffer pixels: exactly what
 * gty_render_pixel_origin produces for the frame that was drawn.
 *
 * The gradient has to be differenced between neighboring *samples*, and a
 * sample is not a whole number of pixels wide.  The first version took the
 * difference over a fixed integer number of pixels, rounded up from the
 * zoom, and that is right only when the zoom happens to be a whole number:
 * at 5.56 pixels to the sample the shade stepped on a lattice of 6 and the
 * colors stepped on a lattice of 5.56, so the two beat against each other
 * and every sample edge came out with a one-pixel rim of the neighbor's
 * shade beside it.  Reported as "the hillshade does not overlap precisely
 * with the underlying grid", which is exactly what it was.
 *
 * Given the lattice, the two taps are the pixels carrying the samples
 * either side, so every pixel of a sample gets the same gradient and the
 * shading changes where and only where the data does. */
typedef struct {
    double ox, oy;          /* level coordinate of the center of pixel 0  */
    double step_x, step_y;  /* samples per framebuffer pixel, per axis    */
} gty_lattice;

typedef struct {
    double azimuth;        /* degrees clockwise from north, where the light
                              comes FROM; 315 is the usual northwest      */
    double altitude;       /* degrees above the horizon                   */
    double z;              /* value units per ground unit                 */
    double east_per_col;   /* ground east per framebuffer column, signed  */
    double north_per_row;  /* ground north per framebuffer row, signed    */
} gty_light;

/* The ground spacing of a framebuffer pixel for a view of a raster.
 *
 * Fills `east_per_col` and `north_per_row`; the light and the exaggeration
 * belong to the caller and are not touched.  Where the samples are is the
 * caller's to say, in an gty_lattice.
 * `unit` gets a phrase naming what a ground unit turned out to be, which is
 * the part the program has to say out loud rather than leave assumed.
 *
 * Three cases, and the middle one is the reason this is a function with a
 * test rather than three lines at the call site.
 *
 * A projected grid is meters, the same meters the distance scale and the
 * extent readout already print.
 *
 * A geographic grid is degrees, and degrees are not a distance.  An
 * exaggeration computed against them is out by a factor of about a hundred
 * thousand, and out by *different* factors east and north, which tilts the
 * light rather than merely exaggerating it -- a plausible picture of a survey
 * nobody flew.  So the spacing is converted at the latitude in the middle of
 * the view, on a sphere of the mean Earth radius: 111195 m to the degree of
 * latitude and that times the cosine of the latitude to the degree of
 * longitude.  Against the ellipsoid that is within half a per cent, which
 * matters far less than the factor it removes.
 *
 * A file with no geotransform has no ground and no north.  The gradient is
 * per sample, and up the screen is taken to be north so that a northwest
 * light still arrives from the top left, where the eye expects it.
 *
 * The spacings are signed, and that is deliberate: a north-up geotransform
 * has a negative `north_per_row`, and taking its magnitude would light the
 * picture from the opposite side without changing anything visible enough to
 * notice. */
void gty_hillshade_geometry(gty_light *L, const gty_geotransform *gt,
                           const char *crs, const gty_view *v, int level,
                           char *unit, int unitsz);

/* The lit fraction for a surface with these ground gradients, in [0, 1].
 *
 * Zero is the terminator and everything beyond it: a surface facing away from
 * the light receives none, and a negative dot product is darkness rather than
 * a negative amount of light. */
double gty_hillshade(const gty_light *L, double dz_deast, double dz_dnorth);

/* Ground gradients at (x, y) of a w*h buffer of values, differencing against
 * the neighboring samples on `lat`.  Returns 0 -- and touches nothing --
 * when the sample itself has no value.
 *
 * Central differences over four neighbors rather than Horn's eight.  Two
 * reasons, and the second is the one that decided it: it is exact on a plane,
 * which is what makes a test with a known answer possible; and a missing
 * neighbor has one obvious answer, the one-sided difference, where a 3x3
 * kernel with holes in it needs a rule for each of eight absent weights.
 *
 * A sample with no neighbor at all along an axis reads as level along that
 * axis rather than as a cliff.  Nodata does not contaminate a gradient, and
 * the edge of the raster is the same case as the edge of a hole. */
int gty_hillshade_grad(const float *v, int w, int h, int x, int y,
                      const gty_lattice *lat, const gty_light *L,
                      double *dz_deast, double *dz_dnorth);

/* The lit fraction for every sample, or NaN where there is no value. */
void gty_hillshade_buffer(float *out, const float *v, int w, int h,
                         const gty_lattice *lat, const gty_light *L);

/* A vertical exaggeration chosen from the data: the one that puts the
 * `pct`-th percentile of the gradient magnitude at a 45-degree slope.
 *
 * This is what makes the shading legible on a raster whose values are not a
 * height -- counts per second, nanotesla, milligal -- where no honest z
 * exists.  It is a rendering decision and the number it lands on has to be
 * reported, which is why it is returned rather than applied.  Returns 0 when
 * the frame has no gradient to measure: nothing valid, or perfectly flat. */
double gty_hillshade_auto_z(const float *v, int w, int h,
                           const gty_lattice *lat, const gty_light *L,
                           double pct);

/* Multiplies the picture by the light.  Where the shade is NaN the pixel is
 * left as it was, which is what keeps the background, the nodata color and
 * the still-loading color looking like themselves. */
void gty_hillshade_blend(gty_image *img, const float *shade);

/* Replaces the picture with the light, as gray.  Same rule for NaN. */
void gty_hillshade_gray(gty_image *img, const float *shade);

#endif /* GTY_HILLSHADE_H */
