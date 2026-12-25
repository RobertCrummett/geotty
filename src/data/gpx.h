/* gpx.h -- GPX waypoints, routes and tracks. */
#ifndef GTY_GPX_H
#define GTY_GPX_H

#include <stddef.h>
#include <stdint.h>

typedef struct gty_raster gty_raster;

int gty_gpx_looks_like(const uint8_t *magic, size_t n);

gty_raster *gty_gpx_open(const char *path, char *err, int errsz);

#endif /* GTY_GPX_H */
