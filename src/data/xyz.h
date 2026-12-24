/* xyz.h -- delimited text read as points or lines.
 *
 * CSV, TSV, whitespace-separated, with or without a header.  Which columns
 * hold the coordinates is worked out from the numbers rather than from their
 * names or their order; xyz.c says how, and why that can be done reliably. */
#ifndef GTY_XYZ_H
#define GTY_XYZ_H

#include <stddef.h>
#include <stdint.h>

typedef struct gty_raster gty_raster;

/* Text with enough digits in it to be a table.  Cheap, and deliberately
   last in the dispatcher: every binary format gets first refusal. */
int gty_xyz_looks_like(const uint8_t *magic, size_t n);

gty_raster *gty_xyz_open(const char *path, char *err, int errsz);

#endif /* GTY_XYZ_H */
