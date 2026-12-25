/* hdf5.h -- HDF5 files, and NetCDF-4, which is HDF5 with a discipline.
 *
 * As much of the format as such a file needs in order to be looked at.  What
 * its arrays mean is cf.h's business.
 */
#ifndef GTY_HDF5_H
#define GTY_HDF5_H

#include <stddef.h>

#include "data/raster.h"

/* True when these bytes begin an HDF5 file.  The signature may stand behind
   512 bytes of somebody else's, which is how MATLAB writes one, or 1024,
   which is how the weather satellites' ground segment does, or 2048; further
   in is allowed by the format and not looked for. */
int gty_hdf5_looks_like(const void *head, size_t n);

/* On failure returns NULL and writes a message to err. */
gty_raster *gty_hdf5_open(const char *path, char *err, int errsz);

#endif /* GTY_HDF5_H */
