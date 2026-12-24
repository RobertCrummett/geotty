/* gdb.h -- Geosoft Oasis montaj databases (.gdb).
 *
 * A GDB is not a raster.  It is a table: survey lines down one axis, channels
 * (columns) across the other, holding the points an aircraft or a ground crew
 * actually measured.  Nothing in it is on a grid.
 *
 * So this reader grids it, and says so.  Points are binned into cells, each
 * cell averaged, and cells no point fell in take the mean of their
 * neighbors, nearest ring first, within a short search radius -- past
 * which they stay empty, because
 * empty is what they are.  That is a quick look at a survey, not an
 * interpolation anybody should contour: the point of it is to see the
 * coverage and the anomalies at a glance and to read values off the lines.
 *
 * The format is undocumented.  This implementation follows the
 * reverse-engineering in resources/pygdb, which derived it by oracle-diffing
 * fixtures against Geosoft's own API; docs/GDB.md records what is relied on
 * and how much of it is verified.
 */
#ifndef GTY_GDB_H
#define GTY_GDB_H

#include "data/raster.h"

/* The first four bytes of every Geosoft database. */
#define GTY_GDB_MAGIC "!CBD"

/* Opens a .gdb, grids it, and presents the result as a raster.  Each numeric
   channel that is not one of the two coordinate channels becomes a band.
   On failure returns NULL and writes a message to err. */
gty_raster *gty_gdb_open(const char *path, char *err, int errsz);

/* Geosoft's "Speed" compression: a variant of LZRW1 (Ross Williams, 1991).
   Exposed for the test, which checks it against streams whose decompressed
   bytes are known.  Returns the number of bytes written, or -1 if the stream
   is malformed or would overrun dstcap. */
int64_t gty_gdb_speed_decompress(const void *src, size_t srclen, void *dst,
                                size_t dstcap);

#endif /* GTY_GDB_H */
