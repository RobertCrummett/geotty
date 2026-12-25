/* netcdf.h -- NetCDF classic files: CDF-1, CDF-2 and CDF-5.
 *
 * NetCDF-4 is HDF5 underneath and is hdf5.h's.  What the arrays mean is
 * cf.h's for both.
 */
#ifndef GTY_NETCDF_H
#define GTY_NETCDF_H

#include "data/raster.h"

/* On failure returns NULL and writes a message to err. */
gty_raster *gty_netcdf_open(const char *path, char *err, int errsz);

#endif /* GTY_NETCDF_H */
