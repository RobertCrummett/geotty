/* lerc.h -- LERC decompression, as a TIFF block holds it.
 *
 * Limited Error Raster Compression: a value is stored as a whole number of
 * steps above the smallest in its 8 x 8 neighborhood, and a step is twice
 * the error the writer was allowed.  Esri publishes the format; this is
 * written from the "LERC Byte Stream Specification" in github.com/Esri/lerc,
 * and where that is silent, from the reference decoder beside it, which is
 * under the Apache License 2.0.
 *
 * Read: codec versions 2.3, 2.4 and 2.5 -- 2.4 is what libtiff writes, and
 * so what GDAL does -- in every sample type, with the validity mask, the raw,
 * constant, block and 8-bit Huffman forms, and the checksum, which is
 * verified.  Not read: 2.2 and older, which pack bits the other way round,
 * and 2.6, whose lossless float form is a second format that no TIFF here
 * has been seen to use.
 */
#ifndef GTY_LERC_H
#define GTY_LERC_H

#include <stddef.h>
#include <stdint.h>

/* The numbers the format uses for its sample types. */
enum {
    GTY_LERC_I8, GTY_LERC_U8, GTY_LERC_I16, GTY_LERC_U16,
    GTY_LERC_I32, GTY_LERC_U32, GTY_LERC_F32, GTY_LERC_F64
};

/* Decodes a block of w x h pixels of `spp` samples into dst, interleaved and
   in this machine's byte order.  Returns 0, or -1 if the stream is damaged
   or describes a block of some other shape or type.
 *
   A pixel the mask leaves out is NaN in a floating type and zero in an
   integer one, which is what libtiff hands back.  A stream one sample short
   of an 8-bit image keeps the last sample, an alpha, as the mask itself;
   that too is libtiff's arrangement and is undone here. */
int gty_lerc_decode(const void *src, size_t srclen, void *dst,
                    int w, int h, int spp, int type);

#endif /* GTY_LERC_H */
