/* jpeg.h -- baseline JPEG, as far as a TIFF needs it.  TIFF compression 7.
 *
 * Here because real data uses it: every one of the six most recent uploads
 * to OpenAerialMap on 15 November 2026 was a GeoTIFF whose tiles are JPEG,
 * and it is what orthophotographs are generally delivered in, because a
 * photograph compresses ten times smaller this way than any other.  geotty
 * refused all six while reading every satellite product it was shown
 * (docs/IMAGERY.md).
 *
 * What it reads is what libjpeg writes into a TIFF and nothing else:
 *
 *   - sequential DCT, Huffman coded, eight bits a sample (SOF0 and SOF1)
 *   - one to four components in a single interleaved scan
 *   - chroma subsampled by whole factors, which in practice is 2x2 or not
 *     at all
 *   - restart intervals
 *   - the tables in a stream of their own, handed over first: a TIFF keeps
 *     one copy in its JPEGTables tag and leaves them out of every tile
 *
 * Progressive, arithmetic-coded, lossless and twelve-bit JPEG are refused.
 * None of them is something a TIFF writer produces, and each is a decoder
 * of its own size.
 *
 * It is not a color converter and does not guess one.  What comes out is
 * the components the file stored, and the TIFF says what they are -- which
 * is the only place that knows; gty_jpeg_ycc_to_rgb is there for the answer
 * it usually gives.
 *
 * Subsampled chroma is replicated, not interpolated.  libjpeg smooths it by
 * default, so a decoded pixel can differ from GDAL's by a few counts at a
 * sharp color edge.  This is a viewer; the difference is below what a
 * terminal can show and is not below what somebody comparing numbers could
 * notice, so it is said here.
 */
#ifndef GTY_JPEG_H
#define GTY_JPEG_H

#include <stddef.h>
#include <stdint.h>

/* Decodes one image into `out`, which holds w * h * comps bytes, the
   components of each pixel side by side.
 *
   The size is the caller's, not the stream's: a tile's dimensions are known
   from the TIFF before a byte of it is read, so the frame header is checked
   against w, h and comps and anything else is refused.  That is what bounds
   every allocation in here by a number the container has already validated.
 *
   `tables` is an abbreviated stream holding quantization and Huffman tables
   to apply first, or NULL.
 *
   Returns 0, or -1 for a stream that is malformed, is not the size asked
   for, or is a kind of JPEG this does not read.  A stream that simply ends
   early decodes as far as it goes and the rest comes out flat, which is
   what every JPEG decoder does with a truncated file. */
int gty_jpeg_decode(const uint8_t *tables, size_t ntables,
                   const uint8_t *src, size_t n,
                   uint8_t *out, int w, int h, int comps);

/* Y, Cb, Cr to R, G, B in place, `npix` pixels of three bytes.  The JFIF
   matrix, full range, which is what a TIFF with photometric 6 means unless
   it says otherwise -- and the ones that say otherwise are video. */
void gty_jpeg_ycc_to_rgb(uint8_t *px, size_t npix);

#endif /* GTY_JPEG_H */
