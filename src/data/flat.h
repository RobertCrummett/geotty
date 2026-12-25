/* flat.h -- grids stored as one plain array, and the formats that are one.
 *
 * ENVI, the Esri .bil and .flt pairs, SRTM tiles, Surfer's three grids, the
 * Esri ASCII grid and ER Mapper's data file have nothing in common but this:
 * once the header is understood, the sample at (band, column, row) is at
 *
 *     off + band * BAND + column * COL + row * ROW
 *
 * for three byte strides.  So there is one reader of samples, in flat.c, and
 * each format is only the parser that works out those four numbers.  The
 * strides are signed where a format needs it: Surfer counts its rows from
 * the south, which is a negative ROW from an origin at the last one.  A
 * NetCDF classic variable is the same thing again, with the record size as
 * whichever stride the unlimited dimension is.
 *
 * Text grids are parsed once into memory and then are such an array too.
 */
#ifndef GTY_FLAT_H
#define GTY_FLAT_H

#include <stddef.h>
#include <stdint.h>

#include "data/raster.h"
#include "platform/platform.h"

typedef enum {
    GTY_CELL_U8, GTY_CELL_I8, GTY_CELL_U16, GTY_CELL_I16, GTY_CELL_U32,
    GTY_CELL_I32, GTY_CELL_U64, GTY_CELL_I64, GTY_CELL_F32, GTY_CELL_F64
} gty_cell;

typedef struct {
    gty_cell cell;
    int      big_endian;
    int64_t  off;               /* band 0, top-left sample                  */
    int64_t  col, row, band;    /* byte strides; `col` is positive, and     */
                                /* `row` is negative for a file that starts */
                                /* in the south                             */
} gty_flat;

typedef enum { GTY_BSQ, GTY_BIL, GTY_BIP } gty_interleave;

int gty_cell_size(gty_cell c);

/* The strides of an unpadded array, for `g->cell` as already set.  Returns -1
   with a message for a size that is not one.  A caller with padding to honor
   adjusts the strides afterward. */
int gty_flat_layout(gty_flat *g, gty_interleave il, int64_t w, int64_t h,
                    int64_t nb, const char *path, char *err, int errsz);

/* The raster over such an array.  `path` is what the user opened, `data` the
   file the samples are in.  Takes `f`, or `mem` when the samples are already
   in memory -- w*h floats in the machine's order -- and frees whichever it
   was given, on failure too.  Refuses an array that runs past the end of the
   file.  The caller then sets the geotransform, nodata, system and detail. */
gty_raster *gty_flat_raster(const char *path, const char *data, gty_file *f,
                            float *mem, const gty_flat *g, int64_t w,
                            int64_t h, int nb, char *err, int errsz);

/* Optional facts about it.  A band is named from `n` bytes that need not be
   terminated; a scale applies to stored numbers, after the nodata test; and
   `blank_from` marks every sample at or above a value as missing, which is
   Surfer's rule and not an equality. */
void gty_flat_name_band(gty_raster *r, int band, const char *s, size_t n);
void gty_flat_scale_band(gty_raster *r, int band, double scale, double offset);
void gty_flat_blank_from(gty_raster *r, double v);

/* `n` numbers of whitespace-separated text starting at `off`, or NULL with a
   message.  Bounded by the file: a number needs two bytes, so a header cannot
   ask for more memory than twice what the file occupies. */
float *gty_flat_read_text(gty_file *f, uint64_t off, int64_t n,
                          const char *path, char *err, int errsz);

/* The first `max` bytes of a file, NUL-terminated, or NULL with a message. */
char *gty_flat_head(const char *path, size_t max, char *err, int errsz);

/* Spans of a header: `s` runs for `n` bytes and is not terminated. */
int gty_flat_is(const char *s, size_t n, const char *word);
int gty_flat_num(const char *s, size_t n, double *out);

/* `path` with its extension replaced by `ext`, which may be empty. */
void gty_flat_ext(const char *path, const char *ext, char *out, size_t outsz);

/* Coordinate systems.  `gty_flat_epsg` answers 0 for a pair it does not know;
   `zone` is 0 for degrees and negative in the south. */
void gty_flat_wkt(gty_raster *r, const char *wkt);
void gty_flat_prj(gty_raster *r, const char *path);
int  gty_flat_epsg(int zone, const char *datum, size_t n);

/* ------------------------------------------------------------- the formats */

/* Each pair is opened by its header.  `data` is the other half when that is
   what the user named, and NULL when it is still to be found. */
int         gty_envi_looks_like(const void *head, size_t n);
gty_raster *gty_envi_open(const char *hdr, const char *data,
                          char *err, int errsz);

/* An Esri ASCII grid, or the header of a .bil or .flt: they begin alike. */
int         gty_esri_looks_like(const void *head, size_t n);
gty_raster *gty_esri_open(const char *hdr, const char *data,
                          char *err, int errsz);

int         gty_surfer_looks_like(const void *head, size_t n);
gty_raster *gty_surfer_open(const char *path, char *err, int errsz);

/* An SRTM tile is bare samples: its name is the only header it has.  Answers
   1 for the name alone and 2 for the name and a size a tile can be. */
int         gty_hgt_looks_like(const char *path, int64_t size);
gty_raster *gty_hgt_open(const char *path, char *err, int errsz);

#endif /* GTY_FLAT_H */
