/* geotiff.h -- a geotty raster backed by a TIFF file.
 *
 * The TIFF container is parsed by `data/tiff.c`; this turns one into the
 * single-band, tiled, pyramided raster the rest of the program understands.
 *
 * What it supports, and why the list is short on purpose: uncompressed data,
 * tiled or stripped, in any of the integer and floating types survey data
 * actually uses, with the reduced-resolution directories GDAL writes as
 * overviews.  Compression comes next; it needs an inflate, which is a piece of
 * work in its own right and is not on the way to proving the rest.
 */
#ifndef GTY_GEOTIFF_H
#define GTY_GEOTIFF_H

#include "data/raster.h"

/* Opens a TIFF as a raster.  On failure returns NULL and writes a message to
   err explaining what about the file is not supported, which matters more here
   than anywhere else: "unsupported" covers a lot of ground and the user needs
   to know which gdal_translate would fix it. */
gty_raster *gty_geotiff_open(const char *path, char *err, int errsz);

#endif /* GTY_GEOTIFF_H */
