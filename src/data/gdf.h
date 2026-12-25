/* gdf.h -- ASEG-GDF2: airborne survey line data, as Australia delivers it.
 *
 * Two text files.  The .dfn says what the columns are -- name, Fortran
 * format, units, null -- and the .dat holds them, fixed width and without a
 * header.  Either half opens the pair. */
#ifndef GTY_GDF_H
#define GTY_GDF_H

#include <stddef.h>
#include <stdint.h>

typedef struct gty_raster gty_raster;

/* A definition file: it begins with DEFN. */
int gty_gdf_looks_like(const uint8_t *magic, size_t n);

/* Whether `path`, whose first bytes these are, is the data half: text, with
   a definition file beside it that its records fit. */
int gty_gdf_is_data(const char *path, const uint8_t *magic, size_t n);

/* `path` is either half. */
gty_raster *gty_gdf_open(const char *path, char *err, int errsz);

#endif /* GTY_GDF_H */
