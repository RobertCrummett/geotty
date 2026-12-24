/* ers.h -- ER Mapper rasters: a text header beside a headerless binary file.
 *
 * The format that Australian radiometric surveys are actually delivered in,
 * which makes it the first external format after GeoTIFF worth reading
 * directly.  It is also the simplest possible container -- there is no
 * compression, no tiling and no overview mechanism -- so the whole reader is
 * a header parser plus an offset calculation.
 *
 * The one thing it does that no other format here does is keep the data in a
 * *separate file*: `survey.ers` describes `survey`.  Half of what this reader
 * has to be good at is saying so when only one of the two arrived.
 */
#ifndef GTY_ERS_H
#define GTY_ERS_H

#include <stddef.h>

#include "data/raster.h"

/* Whether the first `n` bytes of a file are an ER Mapper header.
 *
 * Sniffed rather than taken from the extension, like every other format here.
 * `*is_algorithm` comes back set for the other thing that lives in a .ers
 * file -- a saved ER Mapper processing algorithm -- which is not a raster and
 * is worth telling apart from one, because the two share a name, an extension
 * and an opening line. */
int gty_ers_looks_like(const void *head, size_t n, int *is_algorithm);

/* Opens an ERS header and the data file it describes.  On failure returns
   NULL and writes a message to err. */
gty_raster *gty_ers_open(const char *path, char *err, int errsz);

/* The header a raw data file belongs to, if one is sitting beside it:
   `survey` -> `survey.ers`.  Returns 0 and fills `out` when that file exists
   and is an ERS header, -1 otherwise.

   For the error path in raster.c: somebody who types the name of the data
   file has the whole dataset and one wrong argument, and telling them which
   name to use is the entire difference between a dead end and a working
   command. */
int gty_ers_header_beside(const char *datapath, char *out, int outsz);

#endif /* GTY_ERS_H */
