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

#endif /* GTY_GEOTIFF_H */
