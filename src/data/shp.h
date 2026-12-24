/* shp.h -- ESRI shapefiles: points, lines and polygons.
 *
 * Geometry from the .shp, attributes from the .dbf beside it, the coordinate
 * system from the .prj beside that.  Only the first is required. */
#ifndef GTY_SHP_H
#define GTY_SHP_H

#include <stddef.h>
#include <stdint.h>

typedef struct gty_raster gty_raster;

int gty_shp_looks_like(const uint8_t *magic, size_t n);
gty_raster *gty_shp_open(const char *path, char *err, int errsz);

#endif /* GTY_SHP_H */
