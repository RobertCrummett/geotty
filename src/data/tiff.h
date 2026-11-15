/* tiff.h -- the TIFF container, with no imaging in it at all.
 *
 * Parses the header and the chain of image file directories, and answers
 * questions about tags.  It knows nothing about rasters, pixels, color or
 * geography: `data/geotiff.c` builds an rv raster on top of this, and
 * everything format-shaped that can be tested without an image lives here.
 *
 * Both byte orders and both container sizes are handled -- classic TIFF, whose
 * offsets are 32-bit, and BigTIFF, whose offsets are 64-bit.  Survey data
 * crosses the 4 GB line routinely, so BigTIFF is not an extra.
 *
 * Nothing is read eagerly except the directories themselves: a tag's value is
 * fetched when it is asked for.  A directory is a few hundred bytes; the
 * pixels are gigabytes, and belong to the tile cache rather than here.
 */
#ifndef RV_TIFF_H
#define RV_TIFF_H

#include <stddef.h>
#include <stdint.h>

/* TIFF field types.  The names are the ones the specification uses. */
enum {
    RV_TIFF_BYTE      = 1,
    RV_TIFF_ASCII     = 2,
    RV_TIFF_SHORT     = 3,
    RV_TIFF_LONG      = 4,
    RV_TIFF_RATIONAL  = 5,
    RV_TIFF_SBYTE     = 6,
    RV_TIFF_UNDEFINED = 7,
    RV_TIFF_SSHORT    = 8,
    RV_TIFF_SLONG     = 9,
    RV_TIFF_SRATIONAL = 10,
    RV_TIFF_FLOAT     = 11,
    RV_TIFF_DOUBLE    = 12,
    RV_TIFF_LONG8     = 16,
    RV_TIFF_SLONG8    = 17,
    RV_TIFF_IFD8      = 18
};

/* The tags this project has a use for.  Others parse fine and are ignored. */
enum {
    RV_TIFF_ImageWidth                = 256,
    RV_TIFF_ImageLength               = 257,
    RV_TIFF_BitsPerSample             = 258,
    RV_TIFF_Compression               = 259,
    RV_TIFF_PhotometricInterpretation = 262,
    RV_TIFF_StripOffsets              = 273,
    RV_TIFF_SamplesPerPixel           = 277,
    RV_TIFF_RowsPerStrip              = 278,
    RV_TIFF_StripByteCounts           = 279,
    RV_TIFF_PlanarConfiguration       = 284,
    RV_TIFF_Predictor                 = 317,
    RV_TIFF_JPEGTables                = 347,
    RV_TIFF_TileWidth                 = 322,
    RV_TIFF_TileLength                = 323,
    RV_TIFF_TileOffsets               = 324,
    RV_TIFF_TileByteCounts            = 325,
    RV_TIFF_SubIFD                    = 330,
    RV_TIFF_SampleFormat              = 339,
    RV_TIFF_NewSubfileType            = 254,

    RV_TIFF_ModelPixelScale           = 33550,
    RV_TIFF_ModelTiepoint             = 33922,
    RV_TIFF_ModelTransformation       = 34264,
    RV_TIFF_GeoKeyDirectory           = 34735,
    RV_TIFF_GeoDoubleParams           = 34736,
    RV_TIFF_GeoAsciiParams            = 34737,
    RV_TIFF_GdalMetadata              = 42112,
    RV_TIFF_GdalNodata                = 42113
};

/* SampleFormat values. */
enum {
    RV_TIFF_FMT_UINT  = 1,
    RV_TIFF_FMT_INT   = 2,
    RV_TIFF_FMT_FLOAT = 3
};

typedef struct {
    uint16_t tag;
    uint16_t type;
    uint64_t count;
    uint64_t off;      /* file offset of the values ...                  */
    uint8_t  inl[8];   /* ... unless they fit here, which small ones do  */
    int      is_inline;
} rv_tiff_entry;

typedef struct {
    rv_tiff_entry *ent;
    int            n;
} rv_tiff_dir;

typedef struct rv_tiff rv_tiff;

/* Opens and parses every directory in the chain.  On failure returns NULL and
   writes a message to err. */
rv_tiff *rv_tiff_open(const char *path, char *err, int errsz);
void     rv_tiff_close(rv_tiff *t);

int                rv_tiff_ndirs(const rv_tiff *t);
const rv_tiff_dir *rv_tiff_dir_at(const rv_tiff *t, int i);
int                rv_tiff_is_bigtiff(const rv_tiff *t);

/* Whether the file's byte order differs from this machine's.  Tag values are
   converted already; pixel data is not, because it is never read through this
   header -- so whoever reads it has to ask. */
int                rv_tiff_swapped(const rv_tiff *t);

/* The entry for `tag`, or NULL. */
const rv_tiff_entry *rv_tiff_find(const rv_tiff_dir *d, int tag);

/* How many values the tag holds; 0 if it is absent. */
uint64_t rv_tiff_count(const rv_tiff_dir *d, int tag);

/* Reads up to `max` values, converting whatever type the file used.  Returns
   the number read, or -1 if the tag is absent or unreadable.  The unsigned
   form refuses negative values rather than wrapping them. */
int64_t rv_tiff_uints(rv_tiff *t, const rv_tiff_dir *d, int tag,
                      uint64_t *out, int64_t max);
int64_t rv_tiff_doubles(rv_tiff *t, const rv_tiff_dir *d, int tag,
                        double *out, int64_t max);

/* Single-value convenience.  Return 0 on success. */
int rv_tiff_uint(rv_tiff *t, const rv_tiff_dir *d, int tag, uint64_t *out);
int rv_tiff_double(rv_tiff *t, const rv_tiff_dir *d, int tag, double *out);

/* Copies an ASCII tag, NUL-terminated and truncated to fit. */
int rv_tiff_string(rv_tiff *t, const rv_tiff_dir *d, int tag,
                   char *out, int outsz);

/* Raw file access, for the pixel data this header deliberately ignores. */
int rv_tiff_read(rv_tiff *t, void *buf, size_t n, uint64_t off);

/* The length of the file, so a reader can tell whether the blocks a directory
   points at are actually there.  Negative if it cannot be determined. */
int64_t rv_tiff_size(const rv_tiff *t);

#endif /* RV_TIFF_H */
