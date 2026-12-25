/* tiff.h -- the TIFF container, with no imaging in it at all.
 *
 * Parses the header and the chain of image file directories, and answers
 * questions about tags.  It knows nothing about rasters, pixels, color or
 * geography: `data/geotiff.c` builds a geotty raster on top of this, and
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
#ifndef GTY_TIFF_H
#define GTY_TIFF_H

#include <stddef.h>
#include <stdint.h>

/* TIFF field types.  The names are the ones the specification uses. */
enum {
    GTY_TIFF_BYTE      = 1,
    GTY_TIFF_ASCII     = 2,
    GTY_TIFF_SHORT     = 3,
    GTY_TIFF_LONG      = 4,
    GTY_TIFF_RATIONAL  = 5,
    GTY_TIFF_SBYTE     = 6,
    GTY_TIFF_UNDEFINED = 7,
    GTY_TIFF_SSHORT    = 8,
    GTY_TIFF_SLONG     = 9,
    GTY_TIFF_SRATIONAL = 10,
    GTY_TIFF_FLOAT     = 11,
    GTY_TIFF_DOUBLE    = 12,
    GTY_TIFF_LONG8     = 16,
    GTY_TIFF_SLONG8    = 17,
    GTY_TIFF_IFD8      = 18
};

/* The tags this project has a use for.  Others parse fine and are ignored. */
enum {
    GTY_TIFF_ImageWidth                = 256,
    GTY_TIFF_ImageLength               = 257,
    GTY_TIFF_BitsPerSample             = 258,
    GTY_TIFF_Compression               = 259,
    GTY_TIFF_PhotometricInterpretation = 262,
    GTY_TIFF_FillOrder                 = 266,
    GTY_TIFF_Orientation               = 274,
    GTY_TIFF_StripOffsets              = 273,
    GTY_TIFF_SamplesPerPixel           = 277,
    GTY_TIFF_RowsPerStrip              = 278,
    GTY_TIFF_StripByteCounts           = 279,
    GTY_TIFF_PlanarConfiguration       = 284,
    GTY_TIFF_ResolutionUnit            = 296,
    GTY_TIFF_Predictor                 = 317,
    GTY_TIFF_ExtraSamples              = 338,
    GTY_TIFF_JPEGTables                = 347,
    GTY_TIFF_TileWidth                 = 322,
    GTY_TIFF_TileLength                = 323,
    GTY_TIFF_TileOffsets               = 324,
    GTY_TIFF_TileByteCounts            = 325,
    GTY_TIFF_SubIFD                    = 330,
    GTY_TIFF_SampleFormat              = 339,
    GTY_TIFF_NewSubfileType            = 254,

    GTY_TIFF_ModelPixelScale           = 33550,
    GTY_TIFF_ModelTiepoint             = 33922,
    GTY_TIFF_ModelTransformation       = 34264,
    GTY_TIFF_GeoKeyDirectory           = 34735,
    GTY_TIFF_GeoDoubleParams           = 34736,
    GTY_TIFF_GeoAsciiParams            = 34737,
    GTY_TIFF_GdalMetadata              = 42112,
    GTY_TIFF_GdalNodata                = 42113,
    GTY_TIFF_RPCCoefficient            = 50844,
    GTY_TIFF_LercParameters            = 50674
};

/* SampleFormat values. */
enum {
    GTY_TIFF_FMT_UINT  = 1,
    GTY_TIFF_FMT_INT   = 2,
    GTY_TIFF_FMT_FLOAT = 3
};

typedef struct {
    uint16_t tag;
    uint16_t type;
    uint64_t count;
    uint64_t off;      /* file offset of the values ...                  */
    uint8_t  inl[8];   /* ... unless they fit here, which small ones do  */
    int      is_inline;
} gty_tiff_entry;

typedef struct {
    gty_tiff_entry *ent;
    int            n;
} gty_tiff_dir;

typedef struct gty_tiff gty_tiff;

/* Opens and parses every directory in the chain.  On failure returns NULL and
   writes a message to err. */
gty_tiff *gty_tiff_open(const char *path, char *err, int errsz);
void     gty_tiff_close(gty_tiff *t);

int                gty_tiff_ndirs(const gty_tiff *t);
const gty_tiff_dir *gty_tiff_dir_at(const gty_tiff *t, int i);
int                gty_tiff_is_bigtiff(const gty_tiff *t);

/* Whether the file's byte order differs from this machine's.  Tag values are
   converted already; pixel data is not, because it is never read through this
   header -- so whoever reads it has to ask. */
int                gty_tiff_swapped(const gty_tiff *t);

/* The entry for `tag`, or NULL. */
const gty_tiff_entry *gty_tiff_find(const gty_tiff_dir *d, int tag);

/* How many values the tag holds; 0 if it is absent. */
uint64_t gty_tiff_count(const gty_tiff_dir *d, int tag);

/* Reads up to `max` values, converting whatever type the file used.  Returns
   the number read, or -1 if the tag is absent or unreadable.  The unsigned
   form refuses negative values rather than wrapping them. */
int64_t gty_tiff_uints(gty_tiff *t, const gty_tiff_dir *d, int tag,
                      uint64_t *out, int64_t max);
int64_t gty_tiff_doubles(gty_tiff *t, const gty_tiff_dir *d, int tag,
                        double *out, int64_t max);

/* Single-value convenience.  Return 0 on success. */
int gty_tiff_uint(gty_tiff *t, const gty_tiff_dir *d, int tag, uint64_t *out);
int gty_tiff_double(gty_tiff *t, const gty_tiff_dir *d, int tag, double *out);

/* Copies an ASCII tag, NUL-terminated and truncated to fit.  One typed as
   bytes will do: that is how XMP is stored, and what a careless writer does
   with the rest. */
int gty_tiff_string(gty_tiff *t, const gty_tiff_dir *d, int tag,
                   char *out, int outsz);

/* Raw file access, for the pixel data this header deliberately ignores. */
int gty_tiff_read(gty_tiff *t, void *buf, size_t n, uint64_t off);

/* The length of the file, so a reader can tell whether the blocks a directory
   points at are actually there.  Negative if it cannot be determined. */
int64_t gty_tiff_size(const gty_tiff *t);

#endif /* GTY_TIFF_H */
