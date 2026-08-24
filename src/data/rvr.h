/* rvr.h -- the native scintilla raster format.
 *
 * A deliberately dull container: fixed header, level table, tiled sample data.
 * It exists so that viewer engineering (tiling, caching, pyramids, bounded
 * memory) can be finished before file-format complexity arrives with GeoTIFF.
 *
 * See docs/FORMAT.md for the byte layout.
 */
#ifndef SC_RVR_H
#define SC_RVR_H

#include "data/raster.h"

#define SC_RVR_MAGIC        "SCINTRVR"
#define SC_RVR_VERSION      1
#define SC_RVR_HEADER_SIZE  256
#define SC_RVR_DATA_ALIGN   4096

/* Opens a .rvr file.  On failure returns NULL and writes a message to err. */
sc_raster *sc_rvr_open(const char *path, char *err, int errsz);

/* ------------------------------------------------------------------ writer */

/* The writer streams level 0 one raster row at a time, then builds the
   overview pyramid by reading its own output back tile by tile.  Peak memory
   is one level-0 tile row plus five tiles. */
typedef struct sc_rvr_writer sc_rvr_writer;

typedef struct {
    int64_t         width, height;
    sc_datatype     dt;
    int             tile_w, tile_h;   /* 0 selects the default, 256 */
    int             nlevels;          /* 0 selects automatically    */
    sc_geotransform gt;
    const char     *crs;              /* may be NULL                */
    int             has_nodata;
    double          nodata;
} sc_rvr_spec;

sc_rvr_writer *sc_rvr_create(const char *path, const sc_rvr_spec *spec,
                             char *err, int errsz);

/* Writes the next level-0 row (spec->width samples).  Rows must be supplied
   in order, top to bottom.  Returns 0 on success. */
int sc_rvr_write_row(sc_rvr_writer *w, const double *row);

/* Flushes, builds overviews, rewrites the header and closes.  The writer is
   freed either way.  Returns 0 on success. */
int sc_rvr_finish(sc_rvr_writer *w, char *err, int errsz);

#endif /* SC_RVR_H */
