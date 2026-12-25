/* geotiff.h -- a geotty raster backed by a TIFF file.
 *
 * The TIFF container is parsed by `data/tiff.c`; this turns one into the
 * single-band, tiled, pyramided raster the rest of the program understands.
 *
 * What it supports: tiles or strips, plain or in any of the compressions
 * GDAL writes for grids and photographs, in the sample types survey data
 * uses, with a pyramid from the file's own directories or from the .ovr
 * beside it.  docs/FORMATS.md has the list, and what is refused.
 */
#ifndef GTY_GEOTIFF_H
#define GTY_GEOTIFF_H

#include "data/raster.h"

/* Opens a TIFF as a raster.  On failure returns NULL and writes a message to
   err explaining what about the file is not supported, which matters more here
   than anywhere else: "unsupported" covers a lot of ground and the user needs
   to know which gdal_translate would fix it. */
gty_raster *gty_geotiff_open(const char *path, char *err, int errsz);

/* The GeoKeys of a file, however the container keeps them: a GeoTIFF in tags,
   a LAS point cloud in records numbered after those tags. */
typedef struct {
    uint64_t keys[512];
    int64_t  nkeys;             /* entries, not shorts */
    double   dbl[256];
    int64_t  ndbl;
} gty_geokeys;

/* Settles nkeys once `got` shorts of the directory are in place.  Returns -1
   when there is not even a header. */
int gty_geokeys_count(gty_geokeys *g, int64_t got);

/* The system the keys name or describe.  Fills crs and *p, leaving crs empty
   when they name none; returns 1 when *p can be computed with. */
int gty_geokeys_crs(const gty_geokeys *g, char *crs, int crssz, gty_proj *p);

#endif /* GTY_GEOTIFF_H */
