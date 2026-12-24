/* native.h -- geotty's own raster format.
 *
 * A deliberately dull container: fixed header, level table, tiled sample data.
 * It exists so that viewer engineering (tiling, caching, pyramids, bounded
 * memory) can be finished before file-format complexity arrives with GeoTIFF.
 *
 * See docs/FORMAT.md for the byte layout.
 */
#ifndef GTY_NATIVE_H
#define GTY_NATIVE_H

#include "data/raster.h"

#define GTY_NATIVE_MAGIC        "GEOTTYRS"
#define GTY_NATIVE_VERSION      1
#define GTY_NATIVE_HEADER_SIZE  256
#define GTY_NATIVE_DATA_ALIGN   4096

/* Opens a .gty file.  On failure returns NULL and writes a message to err. */
gty_raster *gty_native_open(const char *path, char *err, int errsz);

/* ------------------------------------------------------------------ writer */

/* The writer streams level 0 one raster row at a time, then builds the
   overview pyramid by reading its own output back tile by tile.  Peak memory
   is one level-0 tile row plus five tiles. */
typedef struct gty_native_writer gty_native_writer;

typedef struct {
    int64_t         width, height;
    gty_datatype     dt;
    int             tile_w, tile_h;   /* 0 selects the default, 256 */
    int             nlevels;          /* 0 selects automatically    */
    gty_geotransform gt;
    const char     *crs;              /* may be NULL                */
    int             has_nodata;
    double          nodata;
} gty_native_spec;

gty_native_writer *gty_native_create(const char *path, const gty_native_spec *spec,
                             char *err, int errsz);

/* Writes the next level-0 row (spec->width samples).  Rows must be supplied
   in order, top to bottom.  Returns 0 on success. */
int gty_native_write_row(gty_native_writer *w, const double *row);

/* Flushes, builds overviews, rewrites the header and closes.  The writer is
   freed either way.  Returns 0 on success. */
int gty_native_finish(gty_native_writer *w, char *err, int errsz);

#endif /* GTY_NATIVE_H */
