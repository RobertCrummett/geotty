/* wkt.h -- delimited text with a column of geometry in it.
 *
 * `ogr2ogr -f CSV -lco GEOMETRY=AS_WKT` writes this, and so does any database
 * asked for ST_AsText or ST_AsEWKT.  A table with an X and a Y in it is
 * xyz.c's. */
#ifndef GTY_WKT_H
#define GTY_WKT_H

#include <stddef.h>
#include <stdint.h>

typedef struct gty_raster gty_raster;

/* A column named WKT, or a field in the first kilobyte that begins the way a
   geometry does. */
int gty_wkt_looks_like(const uint8_t *magic, size_t n);

gty_raster *gty_wkt_open(const char *path, char *err, int errsz);

#endif /* GTY_WKT_H */
