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
#ifndef RV_RASTER_H
#define RV_RASTER_H

#include <stdint.h>

#include "geo/geo.h"
#include "geo/proj.h"

#define RV_MAX_LEVELS 24

typedef enum {
    RV_DT_F32 = 0,
    RV_DT_F64 = 1,
    RV_DT_COUNT
} rv_datatype;

int         rv_dt_size(rv_datatype dt);
const char *rv_dt_name(rv_datatype dt);

typedef struct rv_raster rv_raster;

typedef struct {
    /* Fills dst with tile_w * tile_h floats.  Samples outside the level are
       filled with NaN.  Returns 0 on success. */
    int  (*read_tile)(rv_raster *r, int level, int64_t tx, int64_t ty, float *dst);
    void (*close)(rv_raster *r);
    /* Chooses which band subsequent reads return.  NULL if the format has
       only ever one.  Returns 0 on success. */
    int  (*select_band)(rv_raster *r, int band);
    /* What the file calls a band, or NULL where it does not say -- which is
       most formats, and is why this is optional rather than a field.  A
       four-band radiometric grid is potassium, uranium, thorium and total
       count, and "band 3 of 4" is not the question anybody has. */
    const char *(*band_name)(const rv_raster *r, int band);
} rv_raster_ops;

/* The most companion files any format here has. */
#define RV_NBESIDE 2

struct rv_raster {
    int64_t width, height;                   /* level 0 dimensions          */
    int     nlevels;
    int64_t lw[RV_MAX_LEVELS];               /* per-level dimensions        */
    int64_t lh[RV_MAX_LEVELS];
    int     tile_w, tile_h;

    /* Samples reach the renderer as float whatever the file holds, so `dt`
       says only whether the source needed more than 32 bits.  `dtname` is what
       the file actually stores, because a status line that calls an 8-bit
       image "float32" is telling the user something untrue about their data. */
    rv_datatype     dt;
    char            dtname[16];
    int             has_nodata;
    double          nodata;
    /* What the file says a stored number means: value = stored * scale +
       offset.  Satellite products are the usual case -- reflectance kept as
       a sixteen-bit count -- and so is anything gdal_translate made from
       netCDF or HDF, where packing is the rule.  When `scaled` is set the
       reader has already applied it to every sample it hands over, and has
       applied the nodata test first, to the stored number, which is the
       number the nodata value is written in.  These describe the band being
       shown. */
    int             scaled;
    double          scale, offset;
    rv_geotransform gt;
    char            crs[64];

    /* A file may describe its projection in full rather than naming a code --
       and some describe systems that have no code.  When the reader can build
       one, this is it, and it takes precedence over looking up `crs`. */
    rv_proj         proj;
    int             has_proj;
    char            name[128];               /* for the status line         */
    /* Where it came from, as the user gave it.  Kept so that a raster can be
       opened again -- when the file it names has been written by something
       else and the picture on screen is of the old bytes.  The name above is
       the basename and cannot find the file a second time. */
    char            path[1024];
    /* And the other files it was read from, or would have been: an ERS
       header's data, a shapefile's .dbf and .prj, a Geosoft grid's .gi and
       .xml.  Named by the reader, because only the reader knows, and named
       even when absent -- a .prj that arrives later changes the dataset as
       surely as one that is rewritten. */
    char            beside[RV_NBESIDE][1024];
    int             nbeside;
    /* How the file stores what it stores, in the reader's own words: block
       geometry, compression, container.  Shown by :info, because the answer
       to "why is this slow" is usually in here. */
    char            detail[96];

    /* A dataset may hold several bands -- a radiometric survey is usually
       potassium, uranium, thorium and total count together -- but the viewer
       shows one at a time, because that is what a scalar raster is.  `band` is
       which one, and changing it invalidates every cached tile. */
    int    nbands;
    int    band;

    /* Value range reported by the file, if it knows one. */
    int    has_range;
    double vmin, vmax;

    const rv_raster_ops *ops;
    void                *impl;

    /* Points and lines, when that is what this dataset is.
     *
     * A vector dataset has everything above except samples on a grid: an
     * extent, a coordinate system, a name, and a channel per column.  So it
     * wears this struct, its read_tile answers NaN, and the picture is drawn
     * from the geometry here instead.  Nothing is resampled -- see vector.h
     * for why reusing the frame of reference is not the same as converting to
     * a raster.  NULL for a real grid, which is what rv_raster_vector asks. */
    struct rv_vector    *vec;
};

/* Fills lw/lh for `nlevels` levels by repeated halving (rounding up). */
void rv_raster_derive_levels(rv_raster *r, int nlevels);

/* Level count that halves until the whole level fits in about one tile. */
int rv_raster_auto_levels(int64_t w, int64_t h, int tile_w, int tile_h);

int64_t rv_raster_tiles_x(const rv_raster *r, int level);
int64_t rv_raster_tiles_y(const rv_raster *r, int level);
int64_t rv_raster_tile_count(const rv_raster *r, int level);

int  rv_raster_read_tile(rv_raster *r, int level, int64_t tx, int64_t ty, float *dst);
void rv_raster_close(rv_raster *r);

/* Records a companion file, for rv_raster_stamp to look at. */
void rv_raster_beside(rv_raster *r, const char *path);

/* rv_file_stamp for everything the dataset is made of, folded into one pair:
   it moves when any of the files does.  Returns -1 when the file that was
   opened is gone; a companion that is gone moves the stamp instead, since
   the dataset may still open without it. */
int rv_raster_stamp(const rv_raster *r, uint64_t *size, uint64_t *mtime);

/* Chooses the band subsequent reads return.  Returns 0 on success, -1 if the
   index is out of range or the format has only one band.  The caller is
   responsible for discarding cached tiles. */
int rv_raster_select_band(rv_raster *r, int band);

/* The file's own name for a band, or NULL if it has none. */
const char *rv_raster_band_name(const rv_raster *r, int band);

/* An estimate of the value range, for files that do not record one -- which
   is most of them, since only our own writer does.  It reads the coarsest
   pyramid level, and at most a bounded number of its tiles, so the cost does
   not grow with the dataset: on a file with overviews that is a single tile.
   Returns 0 if it found any real values, -1 if the raster is entirely
   missing. */
int rv_raster_estimate_range(rv_raster *r, double *vmin, double *vmax);

/* Opens whichever format the file turns out to be, chosen by what is in it
   rather than by what it is called: a raster arrives from somebody else's
   pipeline as often as not, and .tif, .tiff and no extension at all are the
   same file.  On failure returns NULL and writes a message to err. */
rv_raster *rv_raster_open(const char *path, char *err, int errsz);

/* A sample is missing if it is NaN (out of bounds, or an unset pixel) or
   equal to the declared nodata value. */
int rv_raster_is_nodata(const rv_raster *r, float v);

#endif /* RV_RASTER_H */
