/* las.h -- LAS point clouds, versions 1.0 to 1.4, point formats 0 to 10.
 *
 * Opened as points: a return where the pulse landed, with what was recorded
 * about it as channels.  Compressed clouds (LAZ) are recognized and refused
 * by name. */
#ifndef GTY_LAS_H
#define GTY_LAS_H

#include <stddef.h>
#include <stdint.h>

typedef struct gty_raster gty_raster;

/* How many points are held and drawn.  A frame walks every one of them, at
   about 10 ms a million, and each costs up to 56 bytes; two million is what
   still pans, in a little over a hundred megabytes. */
#define GTY_LAS_MAX 2000000

int gty_las_looks_like(const uint8_t *magic, size_t n);

/* The other thing called .las: a well log, Log ASCII Standard. */
int gty_las_is_well_log(const uint8_t *magic, size_t n);

gty_raster *gty_las_open(const char *path, char *err, int errsz);

/* The same with the bound given, so that thinning can be tested on a file
   of ten points rather than one of two million. */
gty_raster *gty_las_open_max(const char *path, int64_t max,
                             char *err, int errsz);

#endif /* GTY_LAS_H */
