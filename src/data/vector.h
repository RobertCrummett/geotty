/* vector.h -- points and lines, viewed where they are rather than resampled.
 *
 * Every survey directory in this line of work holds grids and the measurements
 * they were made from side by side: flight lines, gravity stations, soil
 * samples.  geotty used to name those "vector data rather than a raster" and stop,
 * which is true and no use -- the advice a reader wants there is not "convert
 * it first", because converting a line survey to a grid is interpolation, and
 * interpolation is the step somebody opening the raw data is trying to see
 * past.
 *
 * So they are drawn as what they are: a mark per reading, colored by the same
 * ramp the grids use, at the position the file gives.  Nothing is gridded and
 * nothing is interpolated.
 *
 * The model is deliberately flat.  A vector dataset is one array of points, one
 * array of values per field, and a list of features that each name a run of
 * consecutive points.  A gravity survey is N features of one point; a flight
 * line survey is N features of a few thousand.  Drawing does not have to know
 * which -- a one-point feature draws a mark and a many-point one draws a mark
 * per point and joins them.
 *
 * Fields are bands.  A survey's columns -- potassium, uranium, thorium, total
 * count -- are exactly what `nbands` already means to the rest of the program,
 * so :band selects a channel here too, :info names it, and none of that had to
 * be written twice.  That correspondence is the reason a vector dataset can
 * wear an gty_raster face at all.
 */
#ifndef GTY_VECTOR_H
#define GTY_VECTOR_H

#include <stdint.h>

#include "data/meta.h"
#include "geo/geo.h"
#include "geo/proj.h"

/* More columns than any survey deliverable has had, and small enough that the
   names and ranges are fixed arrays. */
#define GTY_VEC_MAXFIELDS 48
#define GTY_VEC_NAMELEN   32

typedef struct {
    int64_t first;      /* index of the first point */
    int32_t n;          /* how many */
    int32_t id;         /* the line number the file gave it, or -1 */
} gty_vfeature;

typedef struct gty_vector {
    double      *x, *y;         /* npts, in the file's own coordinates */
    float       *val;           /* nfields * npts, field-major */
    int64_t      npts;

    gty_vfeature *feat;
    int64_t      nfeat;

    int          nfields;
    char         name[GTY_VEC_MAXFIELDS][GTY_VEC_NAMELEN];
    double       fmin[GTY_VEC_MAXFIELDS], fmax[GTY_VEC_MAXFIELDS];
    int          field;         /* which one is being shown */

    /* Whether the features are paths or loose readings.  It decides whether
       consecutive points are joined, and nothing else. */
    int          lines;

    gty_extent    extent;
    /* The spacing between consecutive readings along a feature, in ground
       units.  It is what "one raster pixel" means for this dataset -- see
       gty_vector_as_raster -- so that fitting shows the survey and 1:1 shows
       one reading per screen pixel. */
    double       spacing;

    char         crs[64];
    gty_proj      proj;
    int          has_proj;

    /* Where the geometry came from, for :info.  "12,481 readings on 214
       lines" answers more questions than the file size does. */
    char         detail[96];

    /* Units by field, and everything else the file says: meta.h.  Handed to
       the raster face when it is put on. */
    gty_meta     *meta;

    /* What the text columns say of each feature: "NAME=Arizona STUSPS=AZ".
       NULL until something is said.  Not a band, there being no color for
       it, and the first thing somebody pointing at a shape wants. */
    char       **said;
    size_t       said_bytes;

    /* Set when nothing in the file said which coordinate column is which
       and its own order was taken.  Both columns inside ninety degrees and
       no name to settle it: the survey may be on its side, and it looks
       exactly as confident either way.  Worth a word when the file opens --
       see pick_xy in xyz.c, which explains why no rule can settle it. */
    int          order_guessed;

    /* Whether :swapxy has been used, and so whether the columns are being
       read the other way round from the way the file has them.  Kept because
       it is what a session has to write down to bring the survey back the
       way it was left, and because :info should say when what is on screen
       is not the file's own order.  A second swap clears it: the state is
       which of the two readings is showing, not how many times it changed. */
    int          swapped;
} gty_vector;

gty_vector *gty_vector_create(int64_t npts, int64_t nfeat, int nfields);
void       gty_vector_free(gty_vector *v);

/* Value of field `f` at point `i`, or NaN. */
float gty_vector_value(const gty_vector *v, int f, int64_t i);

/* Adds "key=value" to what is said of a feature.  Bounded: a feature keeps the
   first few hundred bytes and a dataset the first 32 MB, and past that it is
   not kept. */
void        gty_vector_say(gty_vector *v, int64_t feat, const char *key,
                           const char *value);
/* What is said of the feature a point belongs to, or NULL. */
const char *gty_vector_said_at(const gty_vector *v, int64_t point);

/* Fills extent, per-field ranges and the nominal spacing from the points that
   are there.  Call once the arrays are filled; readers all end with it. */
void gty_vector_finish(gty_vector *v);

/* The gty_raster face.
 *
 * A vector dataset genuinely has an extent, a coordinate system, a name and a
 * set of channels -- everything gty_raster carries except samples on a grid.
 * So it wears one, whose read_tile answers NaN everywhere, and the picture
 * comes entirely from drawing the geometry.  That is not a conversion to a
 * raster: nothing is resampled and no value is invented.  It is the frame of
 * reference the view, the readout, the marks, the screenshot and the status
 * line already know how to talk about, and reusing it is what let this be a
 * renderer and a reader rather than a second program.
 *
 * The raster owns the vector and frees it.  Takes ownership even on failure.  */
struct gty_raster;
struct gty_raster *gty_vector_as_raster(gty_vector *v, const char *path,
                                      char *err, int errsz);

/* The geometry behind a dataset, or NULL if it is a real grid. */
struct gty_vector *gty_raster_vector(const struct gty_raster *r);

/* Exchange the two coordinate columns of an open survey, and re-derive the
   raster face from the extent that results.  The remedy for a headerless
   file whose columns cannot be told apart by anything in it; a no-op on a
   real grid, whose columns are not a guess.  Reads what is already in
   memory differently and writes nothing. */
void gty_vector_swap_xy(struct gty_raster *r);

#endif /* GTY_VECTOR_H */
