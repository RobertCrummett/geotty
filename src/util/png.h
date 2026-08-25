/* png.h -- minimal PNG writer, for protocols that want an image file. */
#ifndef SC_PNG_H
#define SC_PNG_H

#include <stdint.h>

#include "util/util.h"

/* Appends a complete truecolour PNG of the w*h*3 RGB buffer to out.  The
   deflate stream is stored (uncompressed), so the result is slightly larger
   than the pixels and costs almost nothing to produce. */
void sc_png_encode(sc_buf *out, const uint8_t *rgb, int w, int h);

/* Exact size sc_png_encode will append, for reserving in advance. */
size_t sc_png_size(int w, int h);

/* The same image, compressed.  For a file rather than for a terminal: it
   takes a few milliseconds per megapixel and comes out several times smaller,
   which is the right trade once for a file on disk and the wrong one sixty
   times a second. */
void sc_png_encode_compressed(sc_buf *out, const uint8_t *rgb, int w, int h);

#endif /* SC_PNG_H */
