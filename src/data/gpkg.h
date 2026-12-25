/* gpkg.h -- the points, lines and polygons of a GeoPackage.
 *
 * One file holds several layers, and one of them is a dataset here:
 * `survey.gpkg:flight` names it, and `survey.gpkg` alone is the first that
 * has anything to draw. */
#ifndef GTY_GPKG_H
#define GTY_GPKG_H

#include <stddef.h>
#include <stdint.h>

typedef struct gty_raster gty_raster;

int gty_gpkg_looks_like(const uint8_t *magic, size_t n);

/* How much of `path` is the database's own name, when the rest is a colon
   and a layer: 11 for "survey.gpkg:flight".  0 when it is not that, which
   includes any path that opens as it stands. */
size_t gty_gpkg_split(const char *path);

gty_raster *gty_gpkg_open(const char *path, char *err, int errsz);

#endif /* GTY_GPKG_H */
