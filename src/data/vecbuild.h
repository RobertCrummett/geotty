/* vecbuild.h -- a vector dataset put together one point at a time.
 *
 * A shapefile says how long each of its shapes is before giving it, so shp.c
 * counts, allocates once and fills.  Text does not: a GeoJSON polygon has as
 * many corners as there turn out to be before the bracket closes, and the
 * columns of the table are whatever names have been met by the end of the
 * file.  This is the part those readers -- geojson.c, wkt.c, kml.c, gpx.c --
 * would each have written for themselves.
 *
 * The order of use is: start a path or give a loose point, name the values
 * the record carries, end the record.  A record is what the file calls a
 * feature, a placemark or a row, and may hold several paths. */
#ifndef GTY_VECBUILD_H
#define GTY_VECBUILD_H

#include <stddef.h>
#include <stdint.h>

#include "data/vector.h"

struct gty_raster;

/* These formats are text and are read whole, for the reason xyz.c gives: the
   columns are not known until the last row.  The same bound as that one. */
#define GTY_TEXT_MAX (512u * 1024u * 1024u)

typedef struct {
    double       *x, *y;
    float        *z;            /* a height per point, NaN where none */
    int64_t       npts, cap;
    int64_t       placed;       /* of those, how many are somewhere */
    gty_vfeature *feat;
    int64_t       nfeat, fcap;
    int           paths;        /* any feature is a path */

    int           nf;
    int           dropped;      /* fields past GTY_VEC_MAXFIELDS */
    char          name[GTY_VEC_MAXFIELDS][GTY_VEC_NAMELEN];
    float        *col[GTY_VEC_MAXFIELDS];
    int64_t       have[GTY_VEC_MAXFIELDS], room[GTY_VEC_MAXFIELDS];
    double        pend[GTY_VEC_MAXFIELDS];
    uint8_t       pending[GTY_VEC_MAXFIELDS];

    int64_t       rec_first;    /* the first point of the record being read */
    int32_t       rec;
    int           in_path;
    int           too_big;
} gty_vecbuild;

void gty_vb_free(gty_vecbuild *b);

/* A point on its own, and a path: gty_vb_path, then the points along it.  An
   infinite or absurd coordinate is kept as a gap, so that the line breaks
   there rather than being joined across it. */
void gty_vb_point(gty_vecbuild *b, double x, double y, double z);
void gty_vb_path(gty_vecbuild *b);
void gty_vb_vertex(gty_vecbuild *b, double x, double y, double z);

/* The field of this name, made if it is new, or -1 when there are already as
   many as a dataset may have. */
int  gty_vb_field(gty_vecbuild *b, const char *name);

/* A value for every point of the record being read, and one for the point
   just given. */
void gty_vb_set(gty_vecbuild *b, int field, double v);
void gty_vb_set_last(gty_vecbuild *b, int field, double v);

void gty_vb_end_record(gty_vecbuild *b);

/* Turns what was collected into an open dataset, and empties the builder
   whether or not it worked.  `what` is the format's name, `zname` what to
   call the heights, `crs` the system or "", `note` a remark for :info or
   "". */
struct gty_raster *gty_vb_finish(gty_vecbuild *b, const char *path,
                                 const char *what, const char *zname,
                                 const char *crs, const char *note,
                                 char *err, int errsz);

/* The whole of a text file with a NUL after it, or NULL with the reason in
   err.  `text` is where it starts once a byte-order mark is stepped over;
   what is returned is what to free. */
char *gty_text_slurp(const char *path, const char **text, size_t *len,
                     char *err, int errsz);

/* A number that is all of [s, s+n) but for blanks around it.  Written the way
   these files write one, so "nan", "inf" and "0x1f" are words. */
int gty_text_number(const char *s, size_t n, double *out);

/* The number at the front of [p, end), and where it stops; p if there is
   none.  `end` must be readable. */
const char *gty_text_scan_number(const char *p, const char *end, double *out);

#endif /* GTY_VECBUILD_H */
