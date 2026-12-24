/* grd.h -- Geosoft binary grids (.grd).
 *
 * A different format from the .gdb databases in gdb.h, and a much simpler
 * one: a 512-byte header of fixed fields, then the samples, row by row from
 * the south.  It is what Oasis montaj writes when it grids a survey, and what
 * the national compilations are published as -- the file this reader was
 * written against is NRCan's Abitibi magnetic residual, Open File 6563.
 *
 * The format has no magic number.  Its first field is an element size, so a
 * grid of 4-byte samples begins `04 04 00 00` -- 1028, the 4 with the
 * compression bit at 1024 set -- which is a number, not a signature.  That is
 * why gty_grd_looks_like reads forty bytes of header and asks whether all of
 * them are plausible together rather than comparing four.
 *
 * docs/GRD.md records the layout, what was checked against a real file, and
 * what was not.
 */
#ifndef GTY_GRD_H
#define GTY_GRD_H

#include <stddef.h>

#include "data/raster.h"

/* True when these bytes begin a Geosoft binary grid.  `n` is how many are
   available; anything less than 516 answers no, because the compressed form
   is only distinguishable from noise at offset 512. */
int gty_grd_looks_like(const void *head, size_t n);

/* Opens a .grd and presents it as a raster.  On failure returns NULL and
   writes a message to err. */
gty_raster *gty_grd_open(const char *path, char *err, int errsz);

#endif /* GTY_GRD_H */
