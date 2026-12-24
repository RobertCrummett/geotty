/* deflate.h -- a small DEFLATE compressor, to make files worth keeping.
 *
 * The decoder in `inflate.h` exists because other people's files are
 * compressed.  This exists because ours should be: an exported view is
 * 1760x989 RGB, which is five megabytes of stored blocks and about a
 * megabyte compressed, and nobody wants to be sent the first one.
 *
 * It is deliberately a modest compressor -- fixed Huffman codes and a hash
 * chain of bounded length -- not a competitor to zlib's ratio.  What it has to
 * be is correct, small enough to read, and fast enough that exporting a view
 * feels instant.  The tests decompress its output with our own inflate, which
 * proves they agree, and separately check that zlib can read it too, which is
 * what proves the output is really DEFLATE and not merely self-consistent.
 */
#ifndef GTY_DEFLATE_H
#define GTY_DEFLATE_H

#include <stddef.h>
#include <stdint.h>

#include "util/util.h"

/* Appends a zlib stream (RFC 1950) of `src` to `out`. */
void gty_deflate_zlib(gty_buf *out, const void *src, size_t n);

/* A bound on what that will append, for reserving in advance.  Compression
   can enlarge incompressible input, and this covers the worst case. */
size_t gty_deflate_bound(size_t n);

#endif /* GTY_DEFLATE_H */
