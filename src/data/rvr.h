/* rvr.h -- rv's own raster format.
 *
 * A deliberately dull container: fixed header, level table, tiled sample data.
 * It exists so that viewer engineering (tiling, caching, pyramids, bounded
 * memory) can be finished before file-format complexity arrives with GeoTIFF.
 *
 * See docs/FORMAT.md for the byte layout.
 */
#ifndef RV_RVR_H
#define RV_RVR_H

#include "data/raster.h"

#define RV_RVR_MAGIC        "SCINTRVR"
#define RV_RVR_VERSION      1
#define RV_RVR_HEADER_SIZE  256
#define RV_RVR_DATA_ALIGN   4096

/* Opens a .rvr file.  On failure returns NULL and writes a message to err. */
rv_raster *rv_rvr_open(const char *path, char *err, int errsz);

/* ------------------------------------------------------------------ writer */

/* The writer streams level 0 one raster row at a time, then builds the
   overview pyramid by reading its own output back tile by tile.  Peak memory
   is one level-0 tile row plus five tiles. */
typedef struct rv_rvr_writer rv_rvr_writer;

typedef struct {
    int64_t         width, height;
    rv_datatype     dt;
    int             tile_w, tile_h;   /* 0 selects the default, 256 */
    int             nlevels;          /* 0 selects automatically    */
    rv_geotransform gt;
    const char     *crs;              /* may be NULL                */
    int             has_nodata;
    double          nodata;
} rv_rvr_spec;

rv_rvr_writer *rv_rvr_create(const char *path, const rv_rvr_spec *spec,
                             char *err, int errsz);

/* Writes the next level-0 row (spec->width samples).  Rows must be supplied
   in order, top to bottom.  Returns 0 on success. */
int rv_rvr_write_row(rv_rvr_writer *w, const double *row);

/* Flushes, builds overviews, rewrites the header and closes.  The writer is
   freed either way.  Returns 0 on success. */
int rv_rvr_finish(rv_rvr_writer *w, char *err, int errsz);

#endif /* RV_RVR_H */
