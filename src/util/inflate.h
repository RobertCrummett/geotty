/* inflate.h -- DEFLATE decompression (RFC 1951), and the zlib wrapper
 * around it (RFC 1950).
 *
 * Written rather than linked, for the reason the dependency policy gives: the
 * whole of it is a few hundred lines, it is completely specified, and it is
 * exactly testable.  Against that, zlib would be the project's first
 * third-party runtime dependency, on every platform, for a decoder we can
 * read in one sitting.
 *
 * It exists because most GeoTIFFs in the wild are compressed, and Deflate is
 * what a modern pipeline writes.  The same decoder covers a compressed .gty
 * later, if that ever becomes worth having.
 *
 * The output size is always known in advance here -- a TIFF tile is a fixed
 * number of samples -- so there is no growing buffer and no allocation: the
 * caller provides the destination and a stream that would overrun it is an
 * error rather than a reallocation.
 */
#ifndef GTY_INFLATE_H
#define GTY_INFLATE_H

#include <stddef.h>
#include <stdint.h>

/* Raw DEFLATE.  Returns the number of bytes written, or -1 if the stream is
   malformed, truncated, or larger than dstcap.
 *
   `used`, if given, comes back as where the stream ended -- which is not
   always where the buffer does, because a container may hand over a padded
   block with the compressed data somewhere inside it. */
int64_t gty_inflate(const void *src, size_t srclen, void *dst, size_t dstcap,
                   size_t *used);

/* A zlib stream: two header bytes, the deflate data, and an Adler-32 of the
   output, which is verified.
 *
 * There were two of these.  The plain one required the buffer to end exactly
 * where the stream does, so the checksum was its last four bytes; the padded
 * one found the end of the stream and read the checksum from there.  The
 * second is the general case -- when the buffer really does end with the
 * stream, it looks in the same place -- so the first was a second way to do
 * one thing, and one of the two callers had to know which.
 *
 * What is given up with it: a TIFF strip with bytes after its stream used to
 * be refused and is now read.  That was never a property of the data, only
 * of how the caller had sliced its buffer, and the checksum still says
 * whether the pixels arrived. */
int64_t gty_inflate_zlib(const void *src, size_t srclen, void *dst,
                        size_t dstcap);

/* Exposed for the checksum test; also used by the zlib wrapper. */
uint32_t gty_adler32(const void *data, size_t n);

#endif /* GTY_INFLATE_H */
