/* fixtures.h -- fixtures one suite builds and another needs.
 *
 * The suites are separate files in one binary, and nearly every fixture
 * belongs to exactly one of them.  This is for the exception: a format
 * whose writer is a few hundred lines of format knowledge, which a second
 * suite must not reimplement to get a file to open.
 *
 * .gty stores one band and always has, so a multi-band dataset can only be
 * a TIFF here -- and the TIFF builder lives in test_tiff.c, where the
 * format is being tested.  That left the band commands' interaction with
 * the difference and the undo stacks resting on reasoning rather than on a
 * fixture, which REVIEW.md recorded as open.  One function closes it
 * without moving the builder or copying it.
 */
#ifndef GTY_TESTS_FIXTURES_H
#define GTY_TESTS_FIXTURES_H

/* Writes a two-band GeoTIFF at `path`: 100x60, float samples, tiled, with
   a geotransform and nodata holes.  The second band is not merely
   different from the first, it is derived from it -- -v - 1000 -- so a
   reader that quietly returned band 0 for both would be caught by the
   values rather than by the count.
 *
   Returns 0, or -1 if the file could not be written.  The caller removes
   it. */
int fixture_two_band_tiff(const char *path);

/* The plainest TIFF there is, for tests about what a file *says* rather
   than how it is packed: little-endian, one uncompressed strip, `spp`
   samples to a pixel side by side, 8 or 16 unsigned bits each.  `px` is
   the strip as it goes on disk.  `meta` is GDAL's metadata tag (42112) and
   `nodata` its nodata tag (42113), either of them NULL to leave it out --
   which is the point of the fixture: the scale and offset a satellite band
   carries live in the first, and no file this suite could already write
   had one.

   Returns 0, or -1 if the file could not be written. */
int fixture_plain_tiff(const char *path, int w, int h, int spp, int bits,
                       const unsigned char *px, const char *meta,
                       const char *nodata);

#endif
