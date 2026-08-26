/* shp.h -- ESRI shapefiles: points, lines and polygons.
 *
 * Geometry from the .shp, attributes from the .dbf beside it, the coordinate
 * system from the .prj beside that.  Only the first is required. */
#ifndef SC_SHP_H
#define SC_SHP_H

#include <stddef.h>
#include <stdint.h>

typedef struct sc_raster sc_raster;

int sc_shp_looks_like(const uint8_t *magic, size_t n);
sc_raster *sc_shp_open(const char *path, char *err, int errsz);

#endif /* SC_SHP_H */
