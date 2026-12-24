/* packbits.h -- TIFF compression 32773.
 *
 * A run-length scheme from the Macintosh, and the whole of it fits in a
 * paragraph: a signed control byte n says either "the next n+1 bytes are
 * literal" for n in 0..127, or "repeat the next byte 1-n times" for n in
 * -1..-127.  -128 is skipped, which is the one thing about it worth
 * remembering.
 *
 * It is here because real data uses it.  Every one of the thirteen GeoTIFFs
 * in the USGS GeoDAWN airborne survey -- magnetics, radiometrics and
 * elevation, published 2023 -- is PackBits, and geotty refused all of them while
 * reading the Geosoft grids of the same survey happily.  It compresses a
 * float raster hardly at all, which is presumably why it is written by
 * software that treats a grid as a picture; that is not a reason not to read
 * it.
 */
#ifndef GTY_PACKBITS_H
#define GTY_PACKBITS_H

#include <stddef.h>
#include <stdint.h>

/* Decodes into dst.  Returns the number of bytes written, or -1 if the stream
   is malformed or would overrun dstcap.  Stops as soon as dstcap bytes exist,
   like the other decoders here: the output size is a tile, and it is known
   before the first byte is read. */
int64_t gty_packbits_decode(const void *src, size_t srclen, void *dst,
                           size_t dstcap);

#endif /* GTY_PACKBITS_H */
