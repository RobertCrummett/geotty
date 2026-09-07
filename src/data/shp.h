/* shp.h -- ESRI shapefiles: points, lines and polygons.
 *
 * Geometry from the .shp, attributes from the .dbf beside it, the coordinate
 * system from the .prj beside that.  Only the first is required. */
#ifndef RV_SHP_H
#define RV_SHP_H

#include <stddef.h>
#include <stdint.h>

typedef struct rv_raster rv_raster;

int rv_shp_looks_like(const uint8_t *magic, size_t n);
rv_raster *rv_shp_open(const char *path, char *err, int errsz);

#endif /* RV_SHP_H */
