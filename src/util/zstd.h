/* zstd.h -- Zstandard decompression, written from RFC 8878.
 *
 * GDAL has written ZSTD into GeoTIFFs since 2.3 and it is what a pipeline
 * that cares about speed picks, so a file arrives this way without anybody
 * having chosen it.  The reference library is far larger than this program
 * is; the format, once the encoder and the dictionaries are left out, is
 * two entropy coders and a copy loop.
 *
 * Read: every frame and block type, all four literal forms, all four ways a
 * table of sequence codes can be given, repeat offsets, several frames end to
 * end, skippable frames, and the optional checksum, which is verified.
 * Refused: a frame that names a dictionary, because the dictionary is not in
 * the file and there is nothing to guess it from.
 */
#ifndef GTY_ZSTD_H
#define GTY_ZSTD_H

#include <stddef.h>
#include <stdint.h>

/* Decodes into dst.  Returns the number of bytes written, or -1 if the
   stream is malformed, truncated, or larger than dstcap.  As with the other
   decoders here the size is known in advance, so nothing grows; the working
   tables, some 140 kB, are allocated and freed inside. */
int64_t gty_zstd_decode(const void *src, size_t srclen, void *dst,
                        size_t dstcap);

#endif /* GTY_ZSTD_H */
