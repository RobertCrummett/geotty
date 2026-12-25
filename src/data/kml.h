/* kml.h -- KML, bare or zipped as KMZ. */
#ifndef GTY_KML_H
#define GTY_KML_H

#include <stddef.h>
#include <stdint.h>

typedef struct gty_raster gty_raster;

int gty_kml_looks_like(const uint8_t *magic, size_t n);

/* Whether a zip archive has a .kml in it.  Its first bytes are any other
   zip's, so this has to look at the list of what is inside. */
int gty_kmz_looks_like(const char *path);

/* Either kind. */
gty_raster *gty_kml_open(const char *path, char *err, int errsz);

#endif /* GTY_KML_H */
