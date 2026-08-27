/* vector.h -- points and lines, viewed where they are rather than resampled.
 *
 * Every survey directory in this line of work holds grids and the measurements
 * they were made from side by side: flight lines, gravity stations, soil
 * samples.  rv used to name those "vector data rather than a raster" and stop,
 * which is true and no use -- the advice a reader wants there is not "convert
 * it first", because converting a line survey to a grid is interpolation, and
 * interpolation is the step somebody opening the raw data is trying to see
 * past.
 *
 * So they are drawn as what they are: a mark per reading, coloured by the same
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
 * wear an sc_raster face at all.
 */
#ifndef SC_VECTOR_H
#define SC_VECTOR_H

#include <stdint.h>

#include "geo/geo.h"
#include "geo/proj.h"

/* More columns than any survey deliverable has had, and small enough that the
   names and ranges are fixed arrays. */
#define SC_VEC_MAXFIELDS 48
#define SC_VEC_NAMELEN   32

typedef struct {
    int64_t first;      /* index of the first point */
    int32_t n;          /* how many */
    int32_t id;         /* the line number the file gave it, or -1 */
} sc_vfeature;

typedef struct sc_vector {
    double      *x, *y;         /* npts, in the file's own coordinates */
    float       *val;           /* nfields * npts, field-major */
    int64_t      npts;

    sc_vfeature *feat;
    int64_t      nfeat;

    int          nfields;
    char         name[SC_VEC_MAXFIELDS][SC_VEC_NAMELEN];
    double       fmin[SC_VEC_MAXFIELDS], fmax[SC_VEC_MAXFIELDS];
    int          field;         /* which one is being shown */

    /* Whether the features are paths or loose readings.  It decides whether
       consecutive points are joined, and nothing else. */
    int          lines;

    sc_extent    extent;
    /* The spacing between consecutive readings along a feature, in ground
       units.  It is what "one raster pixel" means for this dataset -- see
       sc_vector_as_raster -- so that fitting shows the survey and 1:1 shows
       one reading per screen pixel. */
    double       spacing;

    char         crs[64];
    sc_proj      proj;
    int          has_proj;

    /* Where the geometry came from, for :info.  "12,481 readings on 214
       lines" answers more questions than the file size does. */
    char         detail[96];

    /* Set when nothing in the file said which coordinate column is which
       and its own order was taken.  Both columns inside ninety degrees and
       no name to settle it: the survey may be on its side, and it looks
       exactly as confident either way.  Worth a word when the file opens,
       which is the only remedy there is -- see pick_xy in xyz.c. */
    int          order_guessed;
} sc_vector;

sc_vector *sc_vector_create(int64_t npts, int64_t nfeat, int nfields);
void       sc_vector_free(sc_vector *v);

/* Value of field `f` at point `i`, or NaN. */
float sc_vector_value(const sc_vector *v, int f, int64_t i);

/* Fills extent, per-field ranges and the nominal spacing from the points that
   are there.  Call once the arrays are filled; readers all end with it. */
void sc_vector_finish(sc_vector *v);

/* The sc_raster face.
 *
 * A vector dataset genuinely has an extent, a coordinate system, a name and a
 * set of channels -- everything sc_raster carries except samples on a grid.
 * So it wears one, whose read_tile answers NaN everywhere, and the picture
 * comes entirely from drawing the geometry.  That is not a conversion to a
 * raster: nothing is resampled and no value is invented.  It is the frame of
 * reference the view, the readout, the marks, the screenshot and the status
 * line already know how to talk about, and reusing it is what let this be a
 * renderer and a reader rather than a second program.
 *
 * The raster owns the vector and frees it.  Takes ownership even on failure.  */
struct sc_raster;
struct sc_raster *sc_vector_as_raster(sc_vector *v, const char *path,
                                      char *err, int errsz);

/* The geometry behind a dataset, or NULL if it is a real grid. */
struct sc_vector *sc_raster_vector(const struct sc_raster *r);

#endif /* SC_VECTOR_H */
