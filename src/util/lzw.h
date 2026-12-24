/* lzw.h -- the LZW variant TIFF uses.
 *
 * Not the same as GIF's, and the differences are exactly the ones that make a
 * decoder written from the wrong description produce plausible rubbish: the
 * codes are packed most significant bit first, and the code width grows one
 * code earlier than the algorithm would suggest.  That second one began as a
 * bug in an early encoder, was written into the specification, and is now what
 * every file in the world contains.
 *
 * It matters because Deflate is recent by the standards of survey archives.
 * A GeoTIFF from the 1990s or 2000s, or anything written by software that has
 * not been updated since, is LZW.
 */
#ifndef GTY_LZW_H
#define GTY_LZW_H

#include <stddef.h>
#include <stdint.h>

/* Decodes into dst.  Returns the number of bytes written, or -1 if the stream
   is malformed or would overrun dstcap.  Like the inflate here, the output
   size is known in advance -- a tile is a fixed number of samples -- so there
   is no allocation and no growing buffer. */
int64_t gty_lzw_decode(const void *src, size_t srclen, void *dst, size_t dstcap);

#endif /* GTY_LZW_H */
