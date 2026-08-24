/* raster.h -- the data model every file format adapts itself to.
 *
 * A raster is a single-band scalar grid with an overview pyramid.  Readers
 * expose it one tile at a time; nothing above this layer ever asks for the
 * whole image, which is what keeps memory bounded on datasets larger than RAM.
 *
 * Tiles are the same size at every level, and level L is level L-1 decimated
 * by two, so level-L tile (tx, ty) is exactly the 2x2 block of level-(L-1)
 * tiles at (2tx, 2ty).  That single invariant makes both pyramid construction
 * and level switching trivial.
 */
#ifndef SC_RASTER_H
#define SC_RASTER_H

#include <stdint.h>

#include "geo/geo.h"

#define SC_MAX_LEVELS 24

typedef enum {
    SC_DT_F32 = 0,
    SC_DT_F64 = 1,
    SC_DT_COUNT
} sc_datatype;

int         sc_dt_size(sc_datatype dt);
const char *sc_dt_name(sc_datatype dt);

typedef struct sc_raster sc_raster;

typedef struct {
    /* Fills dst with tile_w * tile_h floats.  Samples outside the level are
       filled with NaN.  Returns 0 on success. */
    int  (*read_tile)(sc_raster *r, int level, int64_t tx, int64_t ty, float *dst);
    void (*close)(sc_raster *r);
} sc_raster_ops;

struct sc_raster {
    int64_t width, height;                   /* level 0 dimensions          */
    int     nlevels;
    int64_t lw[SC_MAX_LEVELS];               /* per-level dimensions        */
    int64_t lh[SC_MAX_LEVELS];
    int     tile_w, tile_h;

    sc_datatype     dt;
    int             has_nodata;
    double          nodata;
    sc_geotransform gt;
    char            crs[64];
    char            name[128];               /* for the status line         */

    /* Value range reported by the file, if it knows one. */
    int    has_range;
    double vmin, vmax;

    const sc_raster_ops *ops;
    void                *impl;
};

/* Fills lw/lh for `nlevels` levels by repeated halving (rounding up). */
void sc_raster_derive_levels(sc_raster *r, int nlevels);

/* Level count that halves until the whole level fits in about one tile. */
int sc_raster_auto_levels(int64_t w, int64_t h, int tile_w, int tile_h);

int64_t sc_raster_tiles_x(const sc_raster *r, int level);
int64_t sc_raster_tiles_y(const sc_raster *r, int level);
int64_t sc_raster_tile_count(const sc_raster *r, int level);

int  sc_raster_read_tile(sc_raster *r, int level, int64_t tx, int64_t ty, float *dst);
void sc_raster_close(sc_raster *r);

/* An estimate of the value range, for files that do not record one -- which
   is most of them, since only our own writer does.  It reads the coarsest
   pyramid level, and at most a bounded number of its tiles, so the cost does
   not grow with the dataset: on a file with overviews that is a single tile.
   Returns 0 if it found any real values, -1 if the raster is entirely
   missing. */
int sc_raster_estimate_range(sc_raster *r, double *vmin, double *vmax);

/* Opens whichever format the file turns out to be, chosen by what is in it
   rather than by what it is called: a raster arrives from somebody else's
   pipeline as often as not, and .tif, .tiff and no extension at all are the
   same file.  On failure returns NULL and writes a message to err. */
sc_raster *sc_raster_open(const char *path, char *err, int errsz);

/* A sample is missing if it is NaN (out of bounds, or an unset pixel) or
   equal to the declared nodata value. */
int sc_raster_is_nodata(const sc_raster *r, float v);

#endif /* SC_RASTER_H */
