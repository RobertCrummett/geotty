/* geojson.h -- GeoJSON (RFC 7946), one document or a sequence of them. */
#ifndef GTY_GEOJSON_H
#define GTY_GEOJSON_H

#include <stddef.h>
#include <stdint.h>

typedef struct gty_raster gty_raster;

/* The start of a JSON object.  Not of a GeoJSON one: a member may be any
   length and come in any order, so "type" need not be in the first kilobyte,
   and JSON that turns out to be something else is refused by name. */
int gty_geojson_looks_like(const uint8_t *magic, size_t n);

gty_raster *gty_geojson_open(const char *path, char *err, int errsz);

#endif /* GTY_GEOJSON_H */
