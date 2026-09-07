/* xyz.h -- delimited text read as points or lines.
 *
 * CSV, TSV, whitespace-separated, with or without a header.  Which columns
 * hold the coordinates is worked out from the numbers rather than from their
 * names or their order; xyz.c says how, and why that can be done reliably. */
#ifndef RV_XYZ_H
#define RV_XYZ_H

#include <stddef.h>
#include <stdint.h>

typedef struct rv_raster rv_raster;

/* Text with enough digits in it to be a table.  Cheap, and deliberately
   last in the dispatcher: every binary format gets first refusal. */
int rv_xyz_looks_like(const uint8_t *magic, size_t n);

rv_raster *rv_xyz_open(const char *path, char *err, int errsz);

#endif /* RV_XYZ_H */
