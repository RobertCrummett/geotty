/* png.h -- minimal PNG writer, for protocols that want an image file. */
#ifndef GTY_PNG_H
#define GTY_PNG_H

#include <stdint.h>

#include "util/util.h"

/* Appends a complete truecolor PNG of the w*h*3 RGB buffer to out.  The
   deflate stream is stored (uncompressed), so the result is slightly larger
   than the pixels and costs almost nothing to produce. */
void gty_png_encode(gty_buf *out, const uint8_t *rgb, int w, int h);

/* Exact size gty_png_encode will append, for reserving in advance. */
size_t gty_png_size(int w, int h);

/* The same image as a *palette* PNG: one byte per pixel and a table of up to
   256 colors, instead of three bytes per pixel.
 *
 * Returns 0, or -1 without appending anything if the frame holds more than
 * 256 distinct colors -- in which case the caller wants gty_png_encode.
 *
 * Worth trying first for a frame from this program: the picture comes from a
 * 256-entry colormap and a handful of overlay colors, and a real 1760x989
 * frame with the color bar and the scale bar on it holds 251.  A third of the
 * bytes matters because a frame is dominated by the cost of writing it to the
 * terminal rather than by the cost of making it. */
int gty_png_encode_paletted(gty_buf *out, const uint8_t *rgb, int w, int h);

/* Exact upper bound on what gty_png_encode_paletted will append. */
size_t gty_png_paletted_size(int w, int h);

/* The same image, compressed.  For a file rather than for a terminal: it
   takes a few milliseconds per megapixel and comes out several times smaller,
   which is the right trade once for a file on disk and the wrong one sixty
   times a second. */
void gty_png_encode_compressed(gty_buf *out, const uint8_t *rgb, int w, int h);

#endif /* GTY_PNG_H */
