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
 * what a modern pipeline writes.  The same decoder covers a compressed .rvr
 * later, if that ever becomes worth having.
 *
 * The output size is always known in advance here -- a TIFF tile is a fixed
 * number of samples -- so there is no growing buffer and no allocation: the
 * caller provides the destination and a stream that would overrun it is an
 * error rather than a reallocation.
 */
#ifndef SC_INFLATE_H
#define SC_INFLATE_H

#include <stddef.h>
#include <stdint.h>

/* Raw DEFLATE.  Returns the number of bytes written, or -1 if the stream is
   malformed, truncated, or larger than dstcap. */
int64_t sc_inflate(const void *src, size_t srclen, void *dst, size_t dstcap);

/* A zlib stream: two header bytes, the deflate data, and an Adler-32 of the
   output.  The checksum is verified. */
int64_t sc_inflate_zlib(const void *src, size_t srclen, void *dst,
                        size_t dstcap);

/* Exposed for the checksum test; also used by the zlib wrapper. */
uint32_t sc_adler32(const void *data, size_t n);

#endif /* SC_INFLATE_H */
