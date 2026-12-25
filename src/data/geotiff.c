#include "data/geotiff.h"

#include "util/log.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/flat.h"
#include "data/tiff.h"
#include "data/xml.h"
#include "platform/platform.h"
#include "util/inflate.h"
#include "util/jpeg.h"
#include "util/lerc.h"
#include "util/lzw.h"
#include "util/packbits.h"
#include "util/util.h"
#include "util/zstd.h"

/* The tile the raster model presents, whatever the file uses internally.  A
   stripped file can have strips as wide as the image, and a tiled one can use
   a block size of its own; both are gathered into this. */
#define OUT_TILE 256

/* Bounds on what a file may claim, so a corrupt one fails rather than
   allocates.  A 2 GB block is far past anything a writer produces. */
#define MAX_BLOCK_BYTES (1u << 31)

#define COMP_LERC 34887
#define COMP_ZSTD 50000

typedef struct {
    gty_tiff *t;              /* the file it is in: this one, or the .ovr */
    int      dir;             /* directory index in the TIFF          */
    int64_t  w, h;            /* pixel dimensions of this level       */
    int      tiled;
    int64_t  bw, bh;          /* block: tile size, or strip geometry  */
    int64_t  nbx, nby;
    uint64_t *off, *cnt;      /* per block, in file order             */
    int64_t   nblocks;

    int bits, fmt, spp, planar;
    int comp, predictor, swap;

    /* JPEG only.  The tables every block of this level shares, which a TIFF
       keeps once in a tag of their own instead of in each block, and
       whether the three components are luma and two color differences
       rather than red, green and blue -- which the TIFF says and the JPEG
       stream does not. */
    uint8_t *jtab;
    size_t   njtab;
    int      ycc;

    /* LERC only: what the stream was compressed with again, 0 for nothing. */
    int      lerc_add;
} level;

static void level_free(level *l)
{
    free(l->off);
    free(l->cnt);
    free(l->jtab);
    l->off = l->cnt = NULL;
    l->jtab = NULL;
}

#define MAX_BANDS 64

typedef struct {
    gty_tiff *t;
    gty_tiff *ovr;            /* the pyramid's own file, when it has one */
    level    lv[GTY_MAX_LEVELS];
    int      nlv;
    int      band;            /* which sample of a multi-sample pixel */
    /* Per band, from GDAL's metadata; a name, failing that, from what the
       photometric interpretation says the samples are. */
    double   scale[MAX_BANDS], offset[MAX_BANDS];
    char     name[MAX_BANDS][64];
} gt_impl;

static void seterr(char *err, int errsz, const char *fmt, ...)
{
    va_list ap;
    if (!err || errsz <= 0) return;
    va_start(ap, fmt);
    vsnprintf(err, (size_t)errsz, fmt, ap);
    va_end(ap);
}

/* ------------------------------------------------------------ geometry */

/* Whether a row is a run of bits rather than of 1, 2, 4 or 8-byte samples. */
static int packed(const level *l)
{
    return l->bits != 8 && l->bits != 16 && l->bits != 32 && l->bits != 64;
}

/* Bytes a sample, for a level that is not packed. */
static int sample_bytes(const level *l) { return l->bits / 8; }

/* A row starts on a byte whatever its samples do, so a row of twelve-bit
   ones is padded and everything downstream counts in rows. */
static uint64_t row_bytes(const level *l)
{
    return ((uint64_t)l->bw * (uint64_t)(l->planar == 2 ? 1 : l->spp) *
            (uint64_t)l->bits + 7) / 8;
}

/* Pixel data is stored in the file's byte order, and nothing has converted it
   on the way here: the container reader converts tag values, but a tile is
   read straight off the disk.  Every sample therefore passes through this. */
static void order_sample(const level *l, const uint8_t *src, uint8_t *dst)
{
    int n = l->bits / 8, i;

    if (!l->swap) {
        memcpy(dst, src, (size_t)n);
        return;
    }
    for (i = 0; i < n; i++) dst[i] = src[n - 1 - i];
}

/* Sixteen-bit floating point: five bits of exponent, ten of fraction. */
static float half(uint16_t v)
{
    int    e = (v >> 10) & 31, f = v & 1023;
    double m = e == 0  ? ldexp(f, -24)
             : e == 31 ? (f ? (double)NAN : (double)INFINITY)
             : ldexp(1024 + f, e - 25);

    return (float)(v & 0x8000 ? -m : m);
}

/* A sample of one to thirty-one bits, high end first whichever way round
   the file's bytes are.  Except twenty-four, which is three whole bytes in an
   order the specification leaves out: GDAL writes the high one first in a
   little-endian file and the low one first in a big-endian one, being this
   packing with libtiff's swab of byte triples over it.  Follow the writer
   there is. */
static float packed_sample(const level *l, const uint8_t *row, uint64_t index)
{
    uint64_t bit = index * (uint64_t)l->bits;
    uint64_t v = 0;
    int      need = (int)(bit & 7) + l->bits, have = 0;

    if (l->bits == 24 && l->swap) {
        row += index * 3;
        return (float)(row[0] | (uint32_t)row[1] << 8 | (uint32_t)row[2] << 16);
    }
    for (row += bit >> 3; have < need; have += 8) v = v << 8 | *row++;
    return (float)((v >> (have - need)) & (((uint64_t)1 << l->bits) - 1));
}

static float sample_at(const level *l, const uint8_t *raw)
{
    uint8_t p[8];

    order_sample(l, raw, p);
    switch (l->fmt) {
    case GTY_TIFF_FMT_FLOAT:
        if (l->bits == 16) { uint16_t v; memcpy(&v, p, 2); return half(v); }
        if (l->bits == 32) { float v;  memcpy(&v, p, 4); return v; }
        if (l->bits == 64) { double v; memcpy(&v, p, 8); return (float)v; }
        return 0.0f;
    case GTY_TIFF_FMT_INT:
        if (l->bits == 8)  return (float)*(const int8_t *)p;
        if (l->bits == 16) { int16_t v; memcpy(&v, p, 2); return (float)v; }
        if (l->bits == 32) { int32_t v; memcpy(&v, p, 4); return (float)v; }
        if (l->bits == 64) { int64_t v; memcpy(&v, p, 8); return (float)v; }
        return 0.0f;
    default:
        if (l->bits == 8)  return (float)*p;
        if (l->bits == 16) { uint16_t v; memcpy(&v, p, 2); return (float)v; }
        if (l->bits == 32) { uint32_t v; memcpy(&v, p, 4); return (float)v; }
        if (l->bits == 64) { uint64_t v; memcpy(&v, p, 8); return (float)v; }
        return 0.0f;
    }
}

/* Bytes one block occupies when uncompressed.  Strips at the bottom edge are
   short, and a reader that assumes otherwise walks off the end of the file. */
static uint64_t block_bytes(const level *l, int64_t by)
{
    int64_t h = l->bh;

    if (!l->tiled) {                    /* strips are clipped, tiles padded */
        if ((by + 1) * l->bh > l->h) h = l->h - by * l->bh;
    }
    return row_bytes(l) * (uint64_t)h;
}

/* --------------------------------------------------------------- levels */

/* What a sample is: how many, how wide, and how the bytes turn into a
   number.  Every refusal names the thing it will not read rather than
   the file, because the caller prints the file. */
static int read_sample_format(gty_tiff *t, const gty_tiff_dir *d, int dir,
                              level *l, char *err, int errsz)
{
    uint64_t u, comp = 1;

    if (gty_tiff_uint(t, d, GTY_TIFF_ImageWidth, &u) != 0) {
        seterr(err, errsz, "directory %d has no image width", dir);
        return -1;
    }
    l->w = (int64_t)u;
    if (gty_tiff_uint(t, d, GTY_TIFF_ImageLength, &u) != 0) {
        seterr(err, errsz, "directory %d has no image length", dir);
        return -1;
    }
    l->h = (int64_t)u;
    /* An upper bound as well as a lower one.  A BigTIFF can declare a side
       near INT64_MAX, and `w + bw - 1` in the block count then overflows
       signed arithmetic -- undefined, and on this hardware a wrapped count
       that a later guard turns into a giant allocation.  2^40 samples a
       side is a petapixel row, three orders past the largest survey this
       has ever been pointed at, and it keeps every downstream product --
       count, offset, byte total -- inside int64 by construction. */
    if (l->w <= 0 || l->h <= 0 ||
        l->w > ((int64_t)1 << 40) || l->h > ((int64_t)1 << 40)) {
        seterr(err, errsz, "directory %d is %lldx%lld",
               dir, (long long)l->w, (long long)l->h);
        return -1;
    }

    if (gty_tiff_uint(t, d, GTY_TIFF_Compression, &comp) != 0) comp = 1;
    /* 8 is Deflate as the TIFF supplement defines it; 32946 is the older
       private tag for the same thing, and files in the wild use both.  5 is
       LZW, which is what an archive from before Deflate arrived contains.
       32773 is PackBits, which is what software that treats a grid as a
       picture writes -- every GeoTIFF of the USGS GeoDAWN survey is one. */
    /* 7 is JPEG, which is what an aerial photograph is delivered in: all
       six of the newest OpenAerialMap uploads on the day it was added. */
    if (comp != 1 && comp != 5 && comp != 7 && comp != 8 && comp != 32946 &&
        comp != 32773 && comp != COMP_LERC && comp != COMP_ZSTD) {
        /* By name where it has one.  "compression 50001" sends somebody to
           a search engine; "WebP" tells them what they have. */
        static const struct { unsigned id; const char *name; } KNOWN[] = {
            { 2, "CCITT fax" },     { 3, "CCITT fax" },   { 4, "CCITT fax" },
            { 6, "old-style JPEG" },
            { 34712, "JPEG 2000" }, { 34925, "LZMA" },
            { 50001, "WebP" },      { 50002, "JPEG XL" },
        };
        const char *name = NULL;
        size_t      k;

        for (k = 0; k < sizeof KNOWN / sizeof *KNOWN; k++)
            if (KNOWN[k].id == comp) name = KNOWN[k].name;
        if (name)
            seterr(err, errsz,
                   "%s compression (%llu) is not supported -- gdal_translate "
                   "-co COMPRESS=DEFLATE will make a readable copy",
                   name, (unsigned long long)comp);
        else
            seterr(err, errsz,
                   "compression %llu is not supported -- gdal_translate "
                   "-co COMPRESS=DEFLATE will make a readable copy",
                   (unsigned long long)comp);
        return -1;
    }
    l->comp = (int)comp;
    l->swap = gty_tiff_swapped(t);

    l->predictor = 1;
    if (gty_tiff_uint(t, d, GTY_TIFF_Predictor, &u) == 0) l->predictor = (int)u;
    if (l->predictor != 1 && l->predictor != 2 && l->predictor != 3) {
        seterr(err, errsz, "predictor %d", l->predictor);
        return -1;
    }

    if (gty_tiff_uint(t, d, GTY_TIFF_SamplesPerPixel, &u) == 0) l->spp = (int)u;
    if (gty_tiff_uint(t, d, GTY_TIFF_PlanarConfiguration, &u) == 0)
        l->planar = (int)u;
    if (l->spp < 1 || l->spp > MAX_BANDS) {
        seterr(err, errsz, "%d samples per pixel", l->spp);
        return -1;
    }

    /* BitsPerSample and SampleFormat carry one value per sample; this reads
       the first and requires the rest to match, since a raster of mixed
       sample types is not something the data model can describe. */
    {
        uint64_t bps[MAX_BANDS], fmts[MAX_BANDS];
        int64_t k, got;

        got = gty_tiff_uints(t, d, GTY_TIFF_BitsPerSample, bps,
                            l->spp);
        if (got < 1) {
            seterr(err, errsz, "directory %d has no bits per sample", dir);
            return -1;
        }
        l->bits = (int)bps[0];
        for (k = 1; k < got; k++)
            if ((int)bps[k] != l->bits) {
                seterr(err, errsz, "samples of differing width");
                return -1;
            }
        got = gty_tiff_uints(t, d, GTY_TIFF_SampleFormat, fmts,
                            l->spp);
        l->fmt = got >= 1 ? (int)fmts[0] : GTY_TIFF_FMT_UINT;
    }
    /* Any width up to 32 when the samples are unsigned: a mask is one bit, a
       classification four, a camera's count twelve.  A signed or floating
       one at an odd width, or a predictor over one, is not something found
       in a file and is refused rather than guessed at. */
    if (packed(l) &&
        (l->bits < 1 || l->bits > 32 || l->fmt == GTY_TIFF_FMT_INT ||
         l->predictor != 1)) {
        seterr(err, errsz, "%d bits per sample%s%s", l->bits,
               l->fmt == GTY_TIFF_FMT_INT ? ", signed" : "",
               l->predictor != 1 ? ", with a predictor" : "");
        return -1;
    }
    if (l->fmt == GTY_TIFF_FMT_FLOAT && l->bits != 16 && l->bits != 32 &&
        l->bits != 64) {
        seterr(err, errsz, "%d-bit floating point", l->bits);
        return -1;
    }
    if (l->fmt != GTY_TIFF_FMT_UINT && l->fmt != GTY_TIFF_FMT_INT &&
        l->fmt != GTY_TIFF_FMT_FLOAT) {
        seterr(err, errsz, "sample format %d", l->fmt);
        return -1;
    }
    if (packed(l) && gty_tiff_uint(t, d, GTY_TIFF_FillOrder, &u) == 0 &&
        u == 2) {
        seterr(err, errsz, "%d-bit samples with the bits of each byte "
               "reversed (FillOrder 2) -- gdal_translate makes a readable "
               "copy", l->bits);
        return -1;
    }
    return 0;
}

/* The grid the samples are stored in: tiles, or strips, which are tiles
   the width of the image and are clipped at the bottom rather than
   padded. */
static int read_block_geometry(gty_tiff *t, const gty_tiff_dir *d, int dir,
                               level *l, char *err, int errsz)
{
    uint64_t u;

    l->tiled = gty_tiff_find(d, GTY_TIFF_TileOffsets) != NULL;
    if (l->tiled) {
        if (gty_tiff_uint(t, d, GTY_TIFF_TileWidth, &u) != 0) {
            seterr(err, errsz, "tiled directory %d has no tile width", dir);
            return -1;
        }
        l->bw = (int64_t)u;
        if (gty_tiff_uint(t, d, GTY_TIFF_TileLength, &u) != 0) {
            seterr(err, errsz, "tiled directory %d has no tile length", dir);
            return -1;
        }
        l->bh = (int64_t)u;
    } else {
        l->bw = l->w;
        if (gty_tiff_uint(t, d, GTY_TIFF_RowsPerStrip, &u) != 0 || u == 0)
            u = (uint64_t)l->h;       /* the default is one strip */
        l->bh = (int64_t)u;
        if (l->bh > l->h) l->bh = l->h;
    }
    if (l->bw <= 0 || l->bh <= 0) {
        seterr(err, errsz, "directory %d has a %lldx%lld block",
               dir, (long long)l->bw, (long long)l->bh);
        return -1;
    }
    if (block_bytes(l, 0) > MAX_BLOCK_BYTES) {
        seterr(err, errsz, "directory %d has an implausible %lldx%lld block",
               dir, (long long)l->bw, (long long)l->bh);
        return -1;
    }

    l->nbx = (l->w + l->bw - 1) / l->bw;
    l->nby = (l->h + l->bh - 1) / l->bh;
    return 0;
}

/* Where the blocks are, and whether they are in the file at all.
 *
   Frees what it allocated when it refuses.  A failed read_level has to
   leave the level as empty as it was handed over -- the caller reads a
   candidate overview into one on the stack and drops it on any refusal
   -- and doing that at each exit is how the two copies of this cleanup
   came to exist. */
static int read_block_table(gty_tiff *t, const gty_tiff_dir *d, int dir,
                            level *l, char *err, int errsz)
{
    int otag = l->tiled ? GTY_TIFF_TileOffsets : GTY_TIFF_StripOffsets;
    int ctag = l->tiled ? GTY_TIFF_TileByteCounts : GTY_TIFF_StripByteCounts;
    int64_t  per = l->planar == 2 ? l->spp : 1;
    int64_t  n;
    int64_t  size = gty_tiff_size(t), i, got;
    uint64_t worst = 0;
    int64_t  worst_i = -1;

    /* The multiply is guarded, not just the result: a hostile header can
       declare block counts whose product overflows int64 before any check
       sees it.  The bound itself gives nothing away -- tiff.c caps every
       tag's value list at 2^20 entries (MAX_VALUES), so a level needing
       more blocks than that could never read its offset table anyway. */
    if (per < 1 || l->nby > ((int64_t)1 << 20) / per ||
        l->nbx > ((int64_t)1 << 20) / (l->nby * per)) {
        seterr(err, errsz, "directory %d needs %lldx%lld blocks, "
               "more than a block table can hold",
               dir, (long long)l->nbx, (long long)l->nby);
        return -1;
    }
    n = l->nbx * l->nby * per;

    if ((int64_t)gty_tiff_count(d, otag) < n) {
        seterr(err, errsz, "directory %d lists %llu blocks, needs %lld",
               dir, (unsigned long long)gty_tiff_count(d, otag),
               (long long)n);
        return -1;
    }
    l->off = gty_xmalloc((size_t)n * sizeof *l->off);
    l->cnt = gty_xcalloc((size_t)n, sizeof *l->cnt);
    l->nblocks = n;
    got = gty_tiff_uints(t, d, otag, l->off, n);
    if (got != n) {
        seterr(err, errsz, "directory %d has unreadable block offsets", dir);
        goto fail;
    }
    /* Byte counts are not needed while everything is uncompressed, but
       reading them now is what will make a compressed file work later,
       and their absence is worth noticing either way. */
    (void)gty_tiff_uints(t, d, ctag, l->cnt, n);

    /* Do the blocks this directory points at actually exist?  A file cut
       short still has a complete header and a complete directory -- those
       live at the front -- so it opens, and then every read past the end
       fails, and a failed read becomes NaN, and NaN draws as nodata.  An
       interrupted download would read as a survey with a hole in it,
       which is a claim about the ground made out of a fact about the
       file.  Refuse, and say which block ran off the end.
       An offset of zero is GDAL's marker for a block that was never
       written -- a sparse file -- and is not a truncation. */
    for (i = 0; i < n; i++) {
        uint64_t bytes = l->cnt[i] ? l->cnt[i] : block_bytes(l, 0);
        uint64_t end;

        if (l->off[i] == 0) continue;
        end = l->off[i] + bytes;
        if (end > worst) { worst = end; worst_i = i; }
    }
    if (size >= 0 && worst > (uint64_t)size) {
        seterr(err, errsz,
               "directory %d is truncated -- block %lld of %lld ends "
               "at %.1f MB and the file is %.1f MB, so %.1f MB never "
               "arrived (an interrupted copy or download looks like "
               "this)",
               dir, (long long)worst_i, (long long)n,
               (double)worst / 1048576.0, (double)size / 1048576.0,
               (double)(worst - (uint64_t)size) / 1048576.0);
        goto fail;
    }
    return 0;

fail:
    free(l->off);
    free(l->cnt);
    l->off = l->cnt = NULL;
    l->nblocks = 0;
    return -1;
}

/* What LERC calls the samples this level says it has, or -1. */
static int lerc_type(const level *l)
{
    if (l->fmt == GTY_TIFF_FMT_FLOAT)
        return l->bits == 32 ? GTY_LERC_F32 : l->bits == 64 ? GTY_LERC_F64 : -1;
    if (l->bits == 64) return -1;
    return (l->bits == 8 ? GTY_LERC_I8 : l->bits == 16 ? GTY_LERC_I16
                                                       : GTY_LERC_I32) +
           (l->fmt == GTY_TIFF_FMT_UINT);
}

/* Fills `l` from one TIFF directory.  Returns 0, or -1 with a message
   saying which unsupported thing was found, having left the level as
   empty as it was handed over. */
static int read_level(gty_tiff *t, int dir, level *l, char *err, int errsz)
{
    const gty_tiff_dir *d = gty_tiff_dir_at(t, dir);

    memset(l, 0, sizeof *l);
    l->t = t;
    l->dir = dir;
    l->spp = 1;
    l->planar = 1;
    l->bits = 8;
    l->fmt = GTY_TIFF_FMT_UINT;

    if (read_sample_format(t, d, dir, l, err, errsz) != 0) return -1;
    if (read_block_geometry(t, d, dir, l, err, errsz) != 0) return -1;
    if (l->comp == 7) {
        uint64_t photo = 0;

        /* What the decoder reads, said here where there is a message to say
           it in rather than as a block that fails later and draws nothing. */
        if (l->bits != 8 || l->fmt != GTY_TIFF_FMT_UINT) {
            seterr(err, errsz, "JPEG with %d-bit samples -- only 8-bit is "
                   "read; gdal_translate -co COMPRESS=DEFLATE will make a "
                   "readable copy", l->bits);
            return -1;
        }
        if (l->bw > 65535 || l->bh > 65535 ||
            (l->planar != 2 && l->spp > 4) || l->predictor != 1) {
            seterr(err, errsz, "a JPEG layout this does not read "
                   "(%lldx%lld blocks, %d samples)",
                   (long long)l->bw, (long long)l->bh, l->spp);
            return -1;
        }
        (void)gty_tiff_uint(t, d, GTY_TIFF_PhotometricInterpretation, &photo);
        l->ycc = photo == 6 && l->spp == 3 && l->planar != 2;
    }
    if (l->comp == COMP_LERC) {
        uint64_t par[2] = { 4, 0 };

        /* The codec's version, then what was done to the stream after it.
           A file without the tag is one from before it was needed. */
        (void)gty_tiff_uints(t, d, GTY_TIFF_LercParameters, par, 2);
        if (par[0] < 3 || par[0] > 5 || par[1] > 2) {
            seterr(err, errsz, "LERC of a kind this does not read (2.%llu, "
                   "%llu) -- gdal_translate -co COMPRESS=DEFLATE will make "
                   "a readable copy", (unsigned long long)par[0],
                   (unsigned long long)par[1]);
            return -1;
        }
        if (packed(l) || lerc_type(l) < 0) {
            seterr(err, errsz, "LERC with %d-bit samples", l->bits);
            return -1;
        }
        l->lerc_add = (int)par[1];
        /* The codec does its own prediction and libtiff gives it none, so
           the tag means nothing here.  The byte order still does: libtiff
           turns samples round for a big-endian file before the codec sees
           them, and codes the turned ones as though they were values. */
        l->predictor = 1;
    }
    if (read_block_table(t, d, dir, l, err, errsz) != 0) return -1;
    if (l->comp == 7) {
        uint64_t n = gty_tiff_count(d, GTY_TIFF_JPEGTables);

        /* A few hundred bytes in every file seen; bounded all the same. */
        if (n > 0 && n <= (1u << 16)) {
            l->jtab = malloc((size_t)n + 1);
            if (l->jtab && gty_tiff_string(t, d, GTY_TIFF_JPEGTables,
                                          (char *)l->jtab, (int)n + 1) == 0) {
                l->njtab = (size_t)n;
            } else {
                free(l->jtab);
                l->jtab = NULL;
            }
        }
    }
    return 0;
}

/* --------------------------------------------------------------- reading */

/* Undoes a predictor, which is a reversible transform the writer applied to
   make the data compress better.  Both forms work along a row and stop at its
   end, so a decoded block has to be walked row by row.
 *
 * Predictor 2 stores the difference between neighboring samples of the same
 * channel.  Predictor 3 does the same to *bytes*, after splitting each row
 * into one plane per byte position -- which is what makes floating point
 * compress at all, since the exponent bytes of neighboring samples are
 * usually identical while the mantissa bytes are not. */
static void unpredict_row(const level *l, uint8_t *row, int64_t cols,
                          uint8_t *scratch)
{
    int      ss = sample_bytes(l);
    int64_t  stride = l->planar == 2 ? 1 : l->spp;
    int64_t  n = cols * stride;
    int64_t  i;

    if (l->predictor == 2) {
        for (i = stride; i < n; i++) {
            uint8_t a[8], b[8];
            uint8_t *cur = row + i * ss, *prev = row + (i - stride) * ss;

            order_sample(l, cur, a);
            order_sample(l, prev, b);
            switch (ss) {
            case 1: a[0] = (uint8_t)(a[0] + b[0]); break;
            case 2: {
                uint16_t x, y;
                memcpy(&x, a, 2); memcpy(&y, b, 2);
                x = (uint16_t)(x + y);
                memcpy(a, &x, 2);
                break;
            }
            case 4: {
                uint32_t x, y;
                memcpy(&x, a, 4); memcpy(&y, b, 4);
                x += y;
                memcpy(a, &x, 4);
                break;
            }
            default: {
                uint64_t x, y;
                memcpy(&x, a, 8); memcpy(&y, b, 8);
                x += y;
                memcpy(a, &x, 8);
                break;
            }
            }
            order_sample(l, a, cur);
        }
        return;
    }

    if (l->predictor == 3) {
        int64_t  total = n * ss;
        uint8_t *tmp = scratch;

        for (i = 1; i < total; i++) row[i] = (uint8_t)(row[i] + row[i - 1]);

        /* The planes hold the most significant byte of every sample, then the
           next, and so on, so a sample is reassembled big-endian first and
           then put into the order the rest of this file expects. */
        memcpy(tmp, row, (size_t)total);
        for (i = 0; i < n; i++) {
            uint8_t be[8];
            int k;
            for (k = 0; k < ss; k++) be[k] = tmp[(int64_t)k * n + i];
            /* Every sample here goes back through order_sample later, so
               what has to be written is the sample in the *file's* order --
               which is the plane order itself when the file is big-endian,
               and its reverse when it is not. */
            for (k = 0; k < ss; k++)
                row[i * ss + k] = l->swap ? be[k] : be[ss - 1 - k];
        }
    }
}

/* One LERC block, through whatever it was compressed with again. */
static int decode_lerc(const level *l, const uint8_t *src, size_t n,
                       uint8_t *out, uint64_t want)
{
    int      spp = l->planar == 2 ? 1 : l->spp;
    int      rows = (int)(want / row_bytes(l)), rc;
    size_t   room;
    uint8_t *mid;
    int64_t  got;

    if (l->bw > INT32_MAX) return -1;
    if (l->lerc_add == 0)
        return gty_lerc_decode(src, n, out, (int)l->bw, rows, spp,
                               lerc_type(l));
    /* The most a stream can be: the samples as they are, a mask, and a
       header for each sample when they come one after another. */
    room = (size_t)want + (size_t)(want / 4) + 1024 + 256 * (size_t)spp;
    mid = malloc(room);
    if (!mid) return -1;
    got = l->lerc_add == 1 ? gty_inflate_zlib(src, n, mid, room)
                           : gty_zstd_decode(src, n, mid, room);
    rc = got < 0 ? -1 : gty_lerc_decode(mid, (size_t)got, out, (int)l->bw,
                                        rows, spp, lerc_type(l));
    free(mid);
    return rc;
}

/* Reads one block and leaves it decompressed, a predictor still applied. */
static int load_block(const level *l, int64_t idx, uint8_t *out, uint64_t want)
{
    if (l->comp == 1)
        return gty_tiff_read(l->t, out, (size_t)want, l->off[idx]);

    {
        uint64_t n = l->cnt[idx];
        uint8_t *stored;
        int64_t  got;

        if (n == 0 || n > want + (want >> 1) + (1u << 20)) return -1;
        stored = malloc((size_t)n);
        if (!stored) return -1;
        if (gty_tiff_read(l->t, stored, (size_t)n, l->off[idx]) != 0) {
            free(stored);
            return -1;
        }
        if (l->comp == 7) {
            /* A block is a whole small JPEG, and its size is this block's:
               the width of a tile or of the image, and as many rows as
               `want` says, which for the last strip is fewer. */
            int comps = l->planar == 2 ? 1 : l->spp;
            int rows = (int)(want / ((uint64_t)l->bw * (uint64_t)comps));
            int rc = gty_jpeg_decode(l->jtab, l->njtab, stored, (size_t)n,
                                    out, (int)l->bw, rows, comps);

            free(stored);
            if (rc != 0) {
                gty_log("geotiff: block %lld is not a JPEG this reads, or is "
                       "damaged -- reported as nodata", (long long)idx);
                return -1;
            }
            if (l->ycc) gty_jpeg_ycc_to_rgb(out, (size_t)l->bw * (size_t)rows);
            return 0;
        }
        switch (l->comp) {
        case 5:
            got = gty_lzw_decode(stored, (size_t)n, out, (size_t)want);
            break;
        case 32773:
            got = gty_packbits_decode(stored, (size_t)n, out, (size_t)want);
            break;
        case COMP_ZSTD:
            got = gty_zstd_decode(stored, (size_t)n, out, (size_t)want);
            break;
        case COMP_LERC:
            got = decode_lerc(l, stored, (size_t)n, out, want) == 0
                      ? (int64_t)want : -1;
            break;
        default:
            got = gty_inflate_zlib(stored, (size_t)n, out, (size_t)want);
            break;
        }
        free(stored);
        if (got < 0) return -1;
        /* A stream that stops early is a damaged one.  It used to be zero
           filled, on the reasoning that the last strip of a stripped image is
           short -- but `want` already comes from block_bytes, which clips the
           last strip, so a conformant encoder's stream decodes to exactly
           this and anything less means the bytes are wrong.
           Zero is the worst possible filler: nought is a plausible reading,
           so a damaged block would appear as a flat plateau of real data.
           Failing the block instead makes it nodata, which the cache counts
           and the status line reports.  Logged either way, because "N tiles
           could not be read" is the right thing to say on screen and the
           wrong amount of detail to debug from.
           Measured before changing: none of the eleven GDAL encodings in
           tools/gdalcheck.ps1, overviews included, decodes short. */
        if ((uint64_t)got < want) {
            gty_log("geotiff: block %lld decoded %lld bytes of %llu -- "
                   "damaged, reported as nodata",
                   (long long)idx, (long long)got,
                   (unsigned long long)want);
            return -1;
        }
    }
    return 0;
}

/* Copies the part of block (bx, by) that falls inside the requested window. */
static int gather_block(const level *l, int band,
                        int64_t x0, int64_t y0, int tw, int th,
                        int64_t bx, int64_t by, float *dst)
{
    int64_t bpx = bx * l->bw, bpy = by * l->bh;
    int64_t rows = l->bh, cols = l->bw;
    int64_t x, y, sx, sy;
    int      ss = sample_bytes(l);
    int64_t  stride_samples = l->planar == 2 ? 1 : l->spp;
    int64_t  rb = (int64_t)row_bytes(l);
    uint8_t *raw;
    uint64_t bytes;
    int64_t  idx;

    if (!l->tiled && (by + 1) * l->bh > l->h) rows = l->h - by * l->bh;

    idx = (l->planar == 2 ? (int64_t)band * l->nbx * l->nby : 0) +
          by * l->nbx + bx;
    if (idx < 0 || idx >= l->nblocks) return -1;
    /* A block at offset zero was never written: GDAL's sparse file.  It is
       missing rather than damaged, and offset zero is the file's header,
       which read as samples is what an uncompressed one used to show. */
    if (l->off[idx] == 0) return 0;

    bytes = block_bytes(l, by);
    raw = malloc((size_t)bytes);
    if (!raw) return -1;
    if (load_block(l, idx, raw, bytes) != 0) {
        free(raw);
        return -1;
    }
    if (l->predictor != 1) {
        int64_t  rr;
        /* One scratch row for the whole block.  Allocating it per row cost
           more than the arithmetic did: a tile is 256 rows and a frame is
           fifty tiles, which was thirteen thousand allocations per frame. */
        uint8_t *scratch = l->predictor == 3
                               ? malloc((size_t)rb) : NULL;

        if (l->predictor == 3 && !scratch) {
            free(raw);
            return -1;
        }
        for (rr = 0; rr < rows; rr++)
            unpredict_row(l, raw + rr * rb, cols, scratch);
        free(scratch);
    }

    /* Intersection of the block with the window, in image coordinates. */
    for (y = 0; y < rows; y++) {
        sy = bpy + y;
        if (sy < y0 || sy >= y0 + th || sy >= l->h) continue;
        for (x = 0; x < cols; x++) {
            int64_t at = x * stride_samples + (l->planar == 2 ? 0 : band);
            sx = bpx + x;
            if (sx < x0 || sx >= x0 + tw || sx >= l->w) continue;
            dst[(sy - y0) * tw + (sx - x0)] = packed(l)
                ? packed_sample(l, raw + y * rb, (uint64_t)at)
                : sample_at(l, raw + y * rb + at * ss);
        }
    }
    free(raw);
    return 0;
}

static int gt_read_tile(gty_raster *r, int lvl, int64_t tx, int64_t ty,
                        float *dst)
{
    gt_impl *im = r->impl;
    const level *l;
    int64_t x0, y0, bx0, by0, bx1, by1, bx, by;
    int64_t i, n = (int64_t)r->tile_w * r->tile_h;

    if (lvl < 0 || lvl >= im->nlv) return -1;
    l = &im->lv[lvl];

    /* Anything the file does not cover stays missing rather than zero: a
       raster's edge is not a valley. */
    for (i = 0; i < n; i++) dst[i] = (float)NAN;

    x0 = tx * r->tile_w;
    y0 = ty * r->tile_h;
    if (x0 >= l->w || y0 >= l->h) return 0;

    bx0 = x0 / l->bw;
    by0 = y0 / l->bh;
    bx1 = (x0 + r->tile_w - 1) / l->bw;
    by1 = (y0 + r->tile_h - 1) / l->bh;
    if (bx1 >= l->nbx) bx1 = l->nbx - 1;
    if (by1 >= l->nby) by1 = l->nby - 1;

    for (by = by0; by <= by1; by++)
        for (bx = bx0; bx <= bx1; bx++)
            if (gather_block(l, im->band, x0, y0,
                             r->tile_w, r->tile_h, bx, by, dst) != 0)
                return -1;

    /* Nodata first, on the number as stored, then the scale.  The other
       order compares a reflectance with a count. */
    if (r->scaled) {
        float nd = (float)r->nodata;

        for (i = 0; i < n; i++) {
            float v = dst[i];

            if (v != v) continue;
            if (r->has_nodata && v == nd) dst[i] = (float)NAN;
            else dst[i] = (float)((double)v * r->scale + r->offset);
        }
    }
    return 0;
}

/* Which scale the band being shown has. */
static void band_scaling(gty_raster *r)
{
    const gt_impl *im = r->impl;

    r->scale = im->scale[im->band];
    r->offset = im->offset[im->band];
    r->scaled = r->scale != 1.0 || r->offset != 0.0;
}

static void gt_close(gty_raster *r)
{
    gt_impl *im = r->impl;
    int i;

    if (im) {
        for (i = 0; i < im->nlv; i++) level_free(&im->lv[i]);
        gty_tiff_close(im->ovr);
        gty_tiff_close(im->t);
        free(im);
    }
    free(r);
}

/* The band is held in the level structures rather than read from the raster
   on every sample, so switching it is an assignment here rather than a branch
   in the inner loop. */
static int gt_select_band(gty_raster *r, int band)
{
    gt_impl *im = r->impl;

    if (band < 0 || band >= im->lv[0].spp) return -1;
    im->band = band;
    band_scaling(r);
    return 0;
}

static const char *gt_band_name(const gty_raster *r, int band)
{
    return ((const gt_impl *)r->impl)->name[band];
}

static const gty_raster_ops GT_OPS = { gt_read_tile, gt_close, gt_select_band,
                                     gt_band_name };

/* ------------------------------------------------------------------ geo */

/* GeoTIFF stores the mapping either as a scale plus a tie point, which is the
   common case and describes a north-up raster, or as a full six-parameter
   transform for a rotated one. */
static void read_geo(gty_tiff *t, const gty_tiff_dir *d, gty_raster *r)
{
    double m[16], s[3], tp[6];

    gty_gt_identity(&r->gt);

    if (gty_tiff_doubles(t, d, GTY_TIFF_ModelTransformation, m, 16) == 16) {
        r->gt.a[0] = m[3];  r->gt.a[1] = m[0];  r->gt.a[2] = m[1];
        r->gt.a[3] = m[7];  r->gt.a[4] = m[4];  r->gt.a[5] = m[5];
        return;
    }
    if (gty_tiff_doubles(t, d, GTY_TIFF_ModelPixelScale, s, 3) == 3 &&
        gty_tiff_doubles(t, d, GTY_TIFF_ModelTiepoint, tp, 6) == 6) {
        /* The tie point maps raster (i, j) to world (x, y); y decreases down
           the image, which is what the negative scale records. */
        r->gt.a[0] = tp[3] - tp[0] * s[0];
        r->gt.a[1] = s[0];
        r->gt.a[2] = 0.0;
        r->gt.a[3] = tp[4] + tp[1] * s[1];
        r->gt.a[4] = 0.0;
        r->gt.a[5] = -s[1];
    }
}

/* The GeoKey directory is a list of (key, location, count, value) shorts.  Two
   keys carry the EPSG code we want: one for projected systems and one for
   geographic ones.  Everything else in there describes the projection in
   detail, which is a job for the projection work in a later phase. */
/* The GeoKey directory is a list of (key, where, count, value) shorts: `where`
   is 0 when the value is the short itself, or the tag number of the array the
   value is indexed out of.  Doubles live in GeoDoubleParams and strings in
   GeoAsciiParams, which is why reading a projection out of a file means
   reading three tags rather than one. */
typedef gty_geokeys geokeys;

int gty_geokeys_count(gty_geokeys *g, int64_t got)
{
    if (got < 4) return -1;
    g->nkeys = (got - 4) / 4;
    if (g->nkeys > (int64_t)(g->keys[3])) g->nkeys = (int64_t)g->keys[3];
    return 0;
}

static int gk_load(gty_tiff *t, const gty_tiff_dir *d, geokeys *g)
{
    int64_t got = gty_tiff_uints(t, d, GTY_TIFF_GeoKeyDirectory, g->keys, 512);

    if (gty_geokeys_count(g, got) != 0) return -1;
    g->ndbl = gty_tiff_doubles(t, d, GTY_TIFF_GeoDoubleParams, g->dbl, 256);
    if (g->ndbl < 0) g->ndbl = 0;
    return 0;
}

/* A key whose value is a short.  Returns 0 when the key is present. */
static int gk_short(const geokeys *g, int key, uint64_t *out)
{
    int64_t i;

    for (i = 0; i < g->nkeys; i++) {
        const uint64_t *e = g->keys + 4 + i * 4;
        if ((int)e[0] == key && e[1] == 0) { *out = e[3]; return 0; }
    }
    return -1;
}

/* A key whose value is a double, indexed into GeoDoubleParams. */
static int gk_double(const geokeys *g, int key, double *out)
{
    int64_t i;

    for (i = 0; i < g->nkeys; i++) {
        const uint64_t *e = g->keys + 4 + i * 4;
        if ((int)e[0] != key) continue;
        if (e[1] != GTY_TIFF_GeoDoubleParams) continue;
        if ((int64_t)e[3] >= g->ndbl) return -1;
        *out = g->dbl[e[3]];
        return 0;
    }
    return -1;
}

/* The ellipsoid: spelled out if the file says so, otherwise implied by the
   datum or the geographic system it names, otherwise WGS 84 -- which is what
   a file that does not say is overwhelmingly likely to mean. */
static void gk_ellipsoid(const geokeys *g, double *a, double *f)
{
    uint64_t code;
    double   semi_major = 0, inv_flat = 0, semi_minor = 0;

    *a = 6378137.0;
    *f = 1.0 / 298.257223563;                 /* WGS 84 */

    if (gk_short(g, 2050, &code) == 0 || gk_short(g, 2048, &code) == 0) {
        if (code == 6269 || code == 4269 ||   /* NAD83  */
            code == 6283 || code == 4283 ||   /* GDA94  */
            code == 6258 || code == 4258 ||   /* ETRS89 */
            code == 1168 || code == 7844)     /* GDA2020 */
            *f = 1.0 / 298.257222101;         /* GRS 80 */
    }
    if (gk_double(g, 2057, &semi_major) == 0 && semi_major > 1e6) {
        *a = semi_major;
        if (gk_double(g, 2059, &inv_flat) == 0 && inv_flat > 1.0)
            *f = 1.0 / inv_flat;
        else if (gk_double(g, 2058, &semi_minor) == 0 && semi_minor > 1e6)
            *f = (semi_major - semi_minor) / semi_major;
    }
}

/* Builds a projection from the parameters the file carries, for a file whose
   system has no EPSG code or has one this does not know.  Only the two conics
   and transverse Mercator are handled, which are the transforms the rest of
   this can do. */
static int gk_projection(const geokeys *g, gty_proj *p)
{
    uint64_t trans = 0, unit = 0;
    double   a, f, m = 1.0, lon0 = 0, lat0 = 0, lat1 = 0, lat2 = 0;
    double   k0 = 1.0, x0 = 0, y0 = 0;
    int      rc;

    if (gk_short(g, 3075, &trans) != 0) return -1;   /* ProjCoordTrans */
    gk_ellipsoid(g, &a, &f);

    /* The keys come in two families -- "natural origin" and "false origin" --
       and which one a writer uses depends on the transform and on its mood.
       Take whichever is present. */
    if (gk_double(g, 3080, &lon0) != 0 &&             /* NatOriginLong  */
        gk_double(g, 3084, &lon0) != 0 &&             /* FalseOriginLong */
        gk_double(g, 3088, &lon0) != 0)               /* CenterLong      */
        return -1;
    if (gk_double(g, 3081, &lat0) != 0 &&             /* NatOriginLat   */
        gk_double(g, 3085, &lat0) != 0 &&             /* FalseOriginLat */
        gk_double(g, 3089, &lat0) != 0)               /* CenterLat      */
        lat0 = 0.0;
    if (gk_double(g, 3082, &x0) != 0) (void)gk_double(g, 3086, &x0);
    if (gk_double(g, 3083, &y0) != 0) (void)gk_double(g, 3087, &y0);
    if (gk_double(g, 3092, &k0) != 0) (void)gk_double(g, 3094, &k0);
    (void)gk_double(g, 3078, &lat1);
    (void)gk_double(g, 3079, &lat2);

    /* Feet.  The coordinates and the false origin are both in the unit the
       file names, and a state plane survey read as meters is somewhere else
       by a factor of three.  A unit that is neither known nor spelled out
       is a refusal: the parameters cannot be used without it. */
    if (gk_short(g, 3076, &unit) == 0 && unit != 0 && unit != 9001) {
        if (unit == 9002)      m = 0.3048;
        else if (unit == 9003) m = 1200.0 / 3937.0;
        else if (gk_double(g, 3077, &m) != 0 || !(m > 0.0)) return -1;
    }
    x0 *= m;
    y0 *= m;

    switch (trans) {
    case 1:      /* CT_TransverseMercator */
        rc = gty_proj_set(p, GTY_PROJ_TM, a, f, lon0, lat0, 0, 0, k0, x0, y0,
                          "transverse Mercator");
        break;
    case 8:      /* CT_LambertConfConic_2SP */
        if (lat1 == 0.0 && lat2 == 0.0) return -1;
        rc = gty_proj_set(p, GTY_PROJ_LCC, a, f, lon0, lat0, lat1, lat2,
                          1.0, x0, y0, "Lambert conformal conic");
        break;
    case 11:     /* CT_AlbersEqualArea */
        if (lat1 == 0.0 && lat2 == 0.0) return -1;
        rc = gty_proj_set(p, GTY_PROJ_AEA, a, f, lon0, lat0, lat1, lat2,
                          1.0, x0, y0, "Albers equal area");
        break;
    default:
        return -1;
    }
    p->unit = m;
    return rc;
}

int gty_geokeys_crs(const gty_geokeys *g, char *crs, int crssz, gty_proj *p)
{
    uint64_t code, model = 0;

    crs[0] = 0;

    /* A code first, since it names the system as well as describing it.  The
       geographic one is believed only where nothing says there is a
       projection: a file whose projected system is user-defined (32767)
       still names the geographic system underneath it, and taking that for
       the answer read meters as degrees. */
    if (gk_short(g, 3072, &code) == 0) {
        if (code != 0 && code != 32767)
            snprintf(crs, (size_t)crssz, "EPSG:%llu",
                     (unsigned long long)code);
    } else if ((gk_short(g, 1024, &model) != 0 || model != 1) &&
               gk_short(g, 2048, &code) == 0 && code != 0 && code != 32767)
        snprintf(crs, (size_t)crssz, "EPSG:%llu", (unsigned long long)code);

    /* Then the parameters, which are used when the code is missing or is one
       we cannot look up.  A file that carries both and disagrees with itself
       is trusting its code, which is the reading everything else takes. */
    if (crs[0] && gty_proj_from_crs(p, crs) == 0) return 1;
    if (gk_projection(g, p) == 0) {
        if (!crs[0]) snprintf(crs, (size_t)crssz, "%s", p->name);
        return 1;
    }
    return 0;
}

/* ArcGIS spells a system it has no code for as WKT inside a citation:
   "ESRI PE String = PROJCS[...]".  Asked only when the keys describe nothing
   that can be computed with, and then only a name is taken over from them. */
static void crs_in_words(gty_tiff *t, const gty_tiff_dir *d, gty_raster *r)
{
    char  s[4096], had[sizeof r->crs];
    char *w, *end;

    if (gty_tiff_string(t, d, GTY_TIFF_GeoAsciiParams, s, sizeof s) != 0)
        return;
    w = strstr(s, "PROJCS[");
    if (!w) w = strstr(s, "GEOGCS[");
    if (!w) return;
    end = strchr(w, '|');
    if (end) *end = 0;
    memcpy(had, r->crs, sizeof had);
    gty_flat_wkt(r, w);
    if (had[0]) memcpy(r->crs, had, sizeof had);
}

/* What the heights are measured from.  Kept as a fact and not taken for the
   unit of the samples, which is what GDAL does: a file with a compound system
   may hold magnetics or a class number as easily as heights. */
static void read_vertical(const geokeys *g, gty_meta **m)
{
    static const struct { int key; const char *name; } K[] = {
        { 4096, "VerticalCSTypeGeoKey" }, { 4098, "VerticalDatumGeoKey" },
        { 4099, "VerticalUnitsGeoKey" }
    };
    uint64_t v;
    int      i;

    for (i = 0; i < GTY_COUNT(K); i++) {
        if (gk_short(g, K[i].key, &v) != 0 || v == 0 || v == 32767) continue;
        gty_meta_addf(m, K[i].name, "EPSG:%llu%s", (unsigned long long)v,
                      K[i].key != 4099 ? ""
                          : v == 9001  ? ", meters"
                          : v == 9002  ? ", feet"
                          : v == 9003  ? ", US survey feet" : "");
    }
}

static void read_crs(gty_tiff *t, const gty_tiff_dir *d, gty_raster *r)
{
    geokeys  g;
    uint64_t type;

    r->crs[0] = 0;
    r->has_proj = 0;
    if (gk_load(t, d, &g) != 0) return;
    /* GTRasterTypeGeoKey: 2 says a coordinate is a sample's center, where
       everything here means its outer corner.  The Copernicus elevation
       model and most of SRTM's descendants are published that way, and were
       half a sample to the southeast until this was read. */
    if (gk_short(&g, 1025, &type) == 0 && type == 2) {
        r->gt.a[0] -= 0.5 * (r->gt.a[1] + r->gt.a[2]);
        r->gt.a[3] -= 0.5 * (r->gt.a[4] + r->gt.a[5]);
    }
    r->has_proj = gty_geokeys_crs(&g, r->crs, (int)sizeof r->crs, &r->proj);
    if (!r->has_proj) crs_in_words(t, d, r);
}

/* -------------------------------------------------- in the file's own words */

/* Room for a description.  Values are cut far shorter than this, but a tag of
   XML has to be read whole to be read at all. */
#define MAX_TEXT (1 << 18)

/* GeoAsciiParams is every string there is with a bar after each.  The keys
   that index it say whose is whose. */
static void read_citations(gty_tiff *t, const gty_tiff_dir *d, gty_raster *r)
{
    static const struct { int key; const char *name; } K[] = {
        { 1026, "GTCitationGeoKey" },  { 2049, "GeogCitationGeoKey" },
        { 3073, "PCSCitationGeoKey" }, { 4097, "VerticalCitationGeoKey" }
    };
    gty_meta **m = &r->meta;
    geokeys    g;
    char       s[4096];
    uint64_t   type;
    int64_t    k;
    size_t     len;
    int        i;

    if (gk_load(t, d, &g) != 0) return;
    if (gk_short(&g, 1025, &type) == 0 && (type == 1 || type == 2))
        gty_meta_add(m, "AREA_OR_POINT", type == 1 ? "Area" : "Point");
    read_vertical(&g, m);
    if (gty_tiff_string(t, d, GTY_TIFF_GeoAsciiParams, s, sizeof s) != 0)
        return;
    len = strlen(s);
    for (k = 0; k < g.nkeys; k++) {
        const uint64_t *e = g.keys + 4 + k * 4;

        for (i = 0; i < GTY_COUNT(K); i++)
            if ((int)e[0] == K[i].key && e[1] == GTY_TIFF_GeoAsciiParams &&
                e[3] < len) {
                size_t n = GTY_MIN((size_t)e[2], len - (size_t)e[3]);

                while (n && s[e[3] + n - 1] == '|') n--;
                gty_meta_addn(m, K[i].name, s + e[3], n);
                /* A system with no code, made in a way this cannot compute,
                   still has a name.  The first line of it: some writers go
                   on to a whole definition. */
                if (!r->crs[0] && K[i].key != 4097 &&
                    strncmp(s + e[3], "unknown", 7) != 0 &&
                    strncmp(s + e[3], "unnamed", 7) != 0)
                    gty_utf8_copy(r->crs, sizeof r->crs, s + e[3],
                                  GTY_MIN(n, strcspn(s + e[3], "\r\n")));
            }
    }
}

/* The descriptive tags, in tag order.  A few hundred bytes in most files, and
   an XML document in some: a microscope's, or a government's. */
static void read_text(gty_tiff *t, const gty_tiff_dir *d, gty_meta **m)
{
    static const struct { int tag; const char *name; } T[] = {
        { 269, "DocumentName" }, { 270, "ImageDescription" }, { 271, "Make" },
        { 272, "Model" },        { 285, "PageName" },   { 305, "Software" },
        { 306, "DateTime" },     { 315, "Artist" },     { 316, "HostComputer" },
        { 700, "XMP" },          { 33432, "Copyright" },
        { 50909, "GEO_METADATA" }
    };
    char *s = gty_xmalloc(MAX_TEXT);
    int   i;

    for (i = 0; i < GTY_COUNT(T); i++) {
        if (gty_tiff_string(t, d, T[i].tag, s, MAX_TEXT) != 0) continue;
        if (s[strspn(s, " \t\r\n")] == '<') gty_meta_xml(m, s, strlen(s));
        else                                gty_meta_add(m, T[i].name, s);
    }
    free(s);
}

/* What the samples are and how they stand.  Said only where it is not the
   ordinary thing: one gray band, upright, at no particular resolution. */
static void read_picture(gty_tiff *t, const gty_tiff_dir *d, gt_impl *im,
                         gty_meta **m)
{
    static const struct { int kind; const char *said, *band[4]; } P[] = {
        { 0, "white is zero",  { 0 } },
        { 2, "RGB",            { "red", "green", "blue" } },
        { 3, "a palette of colors, which is not used", { 0 } },
        { 4, "a mask",         { 0 } },
        { 5, "separated inks", { "cyan", "magenta", "yellow", "black" } },
        { 6, "YCbCr",          { "Y", "Cb", "Cr" } },
        { 8, "CIE L*a*b*",     { "L*", "a*", "b*" } }
    };
    static const struct { int tag; const char *name; } N[] = {
        { 280, "MinSampleValue" },  { 281, "MaxSampleValue" },
        { 282, "XResolution" },     { 283, "YResolution" },
        { 340, "SMinSampleValue" }, { 341, "SMaxSampleValue" }
    };
    uint64_t v, extra[MAX_BANDS];
    int64_t  n, k;
    int      spp = im->lv[0].spp, i, b, inks = 1;

    if (gty_tiff_uint(t, d, GTY_TIFF_PhotometricInterpretation, &v) == 0)
        for (i = 0; i < GTY_COUNT(P); i++) {
            const char *const *band = P[i].band;

            if (v != (uint64_t)P[i].kind) continue;
            gty_meta_add(m, "PhotometricInterpretation", P[i].said);
            /* A JPEG's color differences are red, green and blue by the time
               anybody sees a sample. */
            if (im->lv[0].ycc) band = P[1].band;
            for (b = 0; b < 4 && b < spp && band[b]; b++)
                snprintf(im->name[b], sizeof im->name[b], "%s", band[b]);
            inks = b;
        }
    /* What follows the color, of which a transparency is the only kind the
       file can name. */
    n = gty_tiff_uints(t, d, GTY_TIFF_ExtraSamples, extra, MAX_BANDS);
    if (inks < 1) inks = 1;
    for (k = 0; k < n && inks + k < spp; k++)
        if (extra[k] == 1 || extra[k] == 2)
            snprintf(im->name[inks + k], sizeof im->name[0], "alpha");
    if (spp > 1 && !im->name[0][0] && im->name[1][0])
        snprintf(im->name[0], sizeof im->name[0], "gray");

    if (gty_tiff_uint(t, d, GTY_TIFF_Orientation, &v) == 0 && v > 1 && v <= 8)
        gty_meta_addf(m, "Orientation", "%d, and drawn as stored", (int)v);
    for (i = 0; i < GTY_COUNT(N); i++) {
        double s[MAX_BANDS];
        char   line[256];
        int    at = 0;

        n = gty_tiff_doubles(t, d, N[i].tag, s, spp);
        for (k = 0; k < n && at < 200; k++)
            at += snprintf(line + at, sizeof line - (size_t)at, "%s%.9g",
                           k ? " " : "", s[k]);
        /* One, per nothing, is what a writer puts when it has no idea. */
        if (n < 1 || ((N[i].tag == 282 || N[i].tag == 283) && s[0] == 1.0))
            continue;
        gty_meta_add(m, N[i].name, line);
        if (N[i].tag == 283 &&
            gty_tiff_uint(t, d, GTY_TIFF_ResolutionUnit, &v) == 0)
            gty_meta_add(m, "ResolutionUnit", v == 2 ? "inch"
                                : v == 3 ? "centimeter" : "none");
    }
    /* A position that is there and cannot be used, which is otherwise a
       raster drawn in pixels with nothing to say why. */
    if (!gty_tiff_find(d, GTY_TIFF_ModelPixelScale) &&
        !gty_tiff_find(d, GTY_TIFF_ModelTransformation) &&
        gty_tiff_count(d, GTY_TIFF_ModelTiepoint) >= 6)
        gty_meta_addf(m, "ModelTiepoint", "%llu ground control points, which "
                      "are not applied -- gdalwarp makes a grid of them",
                      (unsigned long long)
                          (gty_tiff_count(d, GTY_TIFF_ModelTiepoint) / 6));
    if (gty_tiff_find(d, GTY_TIFF_RPCCoefficient))
        gty_meta_add(m, "RPCCoefficient", "a camera model, which is not "
                     "applied -- gdalwarp -rpc makes a grid of it");
}

/* What GDAL keeps in its own tag, 42112, which is a scrap of XML:
 *
 *     <Item name="SCALE" sample="0" role="scale">0.0001</Item>
 *     <Item name="OFFSET" sample="0" role="offset">-0.1</Item>
 *     <Item name="UNITTYPE" sample="0" role="unittype">nT</Item>
 *     <Item name="DESCRIPTION" sample="0" role="description">final</Item>
 *     <Item name="SURVEYED">1968</Item>
 *
 * `role` is what GDAL itself goes by and the name is decoration, so the role
 * is what is matched.  `sample` is the band, from zero.  The tag is gone over
 * twice, because an item about a band is filed under the band's name and the
 * name may come after it.
 *
 * GDAL escapes a value and then writes it out through something that escapes
 * it again, so "K & Th" is in the file as "K &amp;amp; Th" and is decoded
 * twice.  A value with a bare < in it after one was escaped once.
 *
 * A scale of zero or one that is not a number is refused, and leaves the
 * band as stored.  Zero would flatten it to its offset and say nothing. */
static void read_gdal(gty_tiff *t, const gty_tiff_dir *d, gt_impl *im,
                      gty_meta **m)
{
    char *xml = gty_xmalloc(MAX_TEXT);
    int   b, pass;

    for (b = 0; b < MAX_BANDS; b++) {
        im->scale[b] = 1.0;
        im->offset[b] = 0.0;
    }
    if (gty_tiff_string(t, d, GTY_TIFF_GdalMetadata, xml, MAX_TEXT) != 0)
        xml[0] = 0;
    for (pass = 0; pass < 2; pass++) {
        char    name[96] = "", role[16] = "", sample[16] = "";
        char    v[GTY_META_MAXVALUE * 2] = "", once[sizeof v];
        gty_xml x, again;
        int     tok, in = 0;

        gty_xml_init(&x, xml, strlen(xml));
        while ((tok = gty_xml_next(&x)) != GTY_XML_END) {
            char  *end = NULL;
            char   key[192];
            double num;

            if (tok == GTY_XML_OPEN) {
                in = gty_xml_is(&x, "Item");
                v[0] = role[0] = 0;
                if (!in) continue;
                gty_xml_attr(&x, "role", role, sizeof role);
                b = -1;
                if (gty_xml_attr(&x, "sample", sample, sizeof sample)) {
                    b = atoi(sample);
                    if (b < 0 || b >= im->lv[0].spp) in = 0;
                }
                if (!gty_xml_attr(&x, "name", name, sizeof name)) in = 0;
                continue;
            }
            if (!in) continue;
            if (tok == GTY_XML_TEXT) { gty_xml_text(&x, v, sizeof v); continue; }
            in = 0;
            if (strchr(v, '&') && !strchr(v, '<')) {
                memcpy(once, v, sizeof once);
                v[0] = 0;
                gty_xml_init(&again, once, strlen(once));
                if (gty_xml_next(&again) == GTY_XML_TEXT)
                    gty_xml_text(&again, v, sizeof v);
            }
            num = strtod(v, &end);
            if (end == v || !isfinite(num)) num = NAN;
            /* An item that names no band is about the first, as GDAL has it. */
            if (!strcmp(role, "scale") || !strcmp(role, "offset")) {
                if (b < 0) b = 0;
                if (isnan(num)) continue;
                if (role[0] == 'o') im->offset[b] = num;
                else if (num != 0.0) im->scale[b] = num;
            } else if (!strcmp(role, "unittype")) {
                gty_meta_unit(m, b < 0 ? 0 : b, v);
            } else if (!strcmp(role, "description")) {
                const char *s = v + strspn(v, " \t\r\n");

                if (*s) gty_utf8_copy_str(im->name[b < 0 ? 0 : b],
                                          sizeof im->name[0], s);
            } else if (!strcmp(role, "colorinterp")) {
                if (b >= 0 && !im->name[b][0] && strcmp(v, "Undefined") != 0 &&
                    strcmp(v, "Gray") != 0)
                    gty_utf8_copy_str(im->name[b], sizeof im->name[0], v);
            } else if (pass) {
                if (b < 0 || im->lv[0].spp == 1)
                    snprintf(key, sizeof key, "%s", name);
                else if (im->name[b][0])
                    snprintf(key, sizeof key, "%s/%s", im->name[b], name);
                else
                    snprintf(key, sizeof key, "band %d/%s", b + 1, name);
                gty_meta_add(m, key, v);
            }
        }
    }
    free(xml);
}

/* -------------------------------------------------------------- overviews */

/* Whether `l` is level `n` of a pyramid whose first level is `w` by `h`.
 *
 * The derived dimensions are what the renderer uses to address levels, so a
 * file whose overviews disagree with them would be sampled wrongly, and the
 * chain is stopped where it stops matching rather than misrepresented.
 *
 * Matching is to within one sample, short.  The derivation rounds an odd
 * dimension up and so did every overview this had met, until a 2024 NAIP
 * photograph -- 10070 x 12360, written by GDAL's COG driver -- whose levels
 * round *down*: 5035, then 2517 where the derivation says 2518.  Exact
 * matching stopped the chain there, two levels of six, and the whole
 * photograph took 24 seconds to draw from the 5035-wide one.  With the rest
 * used it takes under one.
 *
 * What the one sample costs: the last column and row of such a level are not
 * in the file and read as missing, which is half a sample of real ground at
 * the far edge; and a level 2517 wide drawn as though it were 2517.5 is
 * misplaced by at most that half sample, at a zoom where one sample is eight
 * or more of the original.  A level that is *longer* than derived is still
 * refused: nothing writes those, and reading past what the renderer will ask
 * for hides nothing useful. */
static int is_level(const level *l, int n, int64_t w, int64_t h)
{
    while (n-- > 0) {
        w = (w + 1) / 2;
        h = (h + 1) / 2;
    }
    return l->w <= w && l->w >= w - 1 && l->h <= h && l->h >= h - 1;
}

/* Takes directories of `t` from `first` on as further levels, for as long as
   they go on halving. */
static void add_levels(gt_impl *im, gty_tiff *t, int first)
{
    int i;

    /* Later directories are overviews when they halve.  Anything else -- a
       mask, a thumbnail, a second unrelated image -- is left alone. */
    for (i = first; i < gty_tiff_ndirs(t) && im->nlv < GTY_MAX_LEVELS; i++) {
        level    cand;
        char     ignored[128];
        uint64_t kind = 0;

        /* A transparency mask is not the end of the pyramid.  GDAL writes
           one after the image it belongs to, so a photograph with a mask
           goes image, mask, overview, overview ... mask, mask -- and
           stopping at the first directory that is not a halving stopped at
           the mask, with every overview still ahead.  Stepped over, by the
           bit that says what it is. */
        (void)gty_tiff_uint(t, gty_tiff_dir_at(t, i), GTY_TIFF_NewSubfileType,
                           &kind);
        if (kind & 4) continue;

        if (read_level(t, i, &cand, ignored, sizeof ignored) != 0) break;
        if (!is_level(&cand, im->nlv, im->lv[0].w, im->lv[0].h) ||
            cand.bits != im->lv[0].bits || cand.fmt != im->lv[0].fmt ||
            cand.spp != im->lv[0].spp) {
            level_free(&cand);
            break;
        }
        im->lv[im->nlv++] = cand;
    }
}

/* The pyramid in a file of its own, which is where gdaladdo -ro and ArcGIS
 * put one: FILE.tif.ovr, or FILE.ovr where the extension was replaced.
 *
 * Both names are recorded as companions whether they are there or not, since
 * running gdaladdo beside an open viewer is how the second one appears.
 *
 * What can be checked is the shape: the size of the first level, the sample
 * type, the band count.  A pyramid of some other raster, or of this one
 * before it was cut, fails that and is left alone with `said` saying so.
 * One of the same shape made from older samples cannot be told by looking.
 * It is used, as GDAL uses it, and `said` mentions that it is the older
 * file; to refuse it on a date would throw away the pyramid of every survey
 * whose files were copied in the wrong order. */
static void add_beside(gty_raster *r, gt_impl *im, const char *path,
                       char *said, int saidsz)
{
    char        side[2][sizeof r->path];
    const char *base = gty_path_basename(path), *dot = strrchr(base, '.');
    int         n = 1, i;

    if (strcmp(path, "-") == 0) return;          /* nothing is beside a pipe */
    snprintf(side[0], sizeof side[0], "%s.ovr", path);
    if (dot && dot != base) {
        snprintf(side[n], sizeof side[n], "%.*s.ovr", (int)(dot - path), path);
        /* An .ovr opened by its own name is not its own pyramid. */
        if (strcmp(side[n], path) != 0) n++;
    }
    for (i = 0; i < n; i++) gty_raster_beside(r, side[i]);

    /* A pyramid inside the file is the one to use, being the one that cannot
       have been separated from it. */
    for (i = 0; i < n && im->nlv == 1; i++) {
        uint64_t  size, mine, theirs;
        char      why[256];
        gty_tiff *t;

        if (gty_file_stamp(side[i], &size, &theirs) != 0) continue;
        t = gty_tiff_open(side[i], why, sizeof why);
        if (t) add_levels(im, t, 0);
        if (im->nlv == 1) {
            snprintf(said, (size_t)saidsz, ", .ovr ignored: %s",
                     t ? "does not fit" : "not a TIFF");
            gty_log("geotiff: %s is not a pyramid of %s -- ignored",
                    side[i], path);
            gty_tiff_close(t);
            continue;
        }
        im->ovr = t;
        snprintf(said, (size_t)saidsz, ", overviews in .ovr%s",
                 gty_file_stamp(path, &size, &mine) == 0 && mine > theirs
                     ? ", older" : "");
    }
}

/* ------------------------------------------------------------------ open */

static const char *comp_name(const level *l)
{
    switch (l->comp) {
    case 1:         return "uncompressed";
    case 5:         return "LZW";
    case 7:         return "JPEG";
    case 32773:     return "PackBits";
    case COMP_ZSTD: return "ZSTD";
    case COMP_LERC: return l->lerc_add == 1 ? "LERC, deflate"
                         : l->lerc_add == 2 ? "LERC, ZSTD" : "LERC";
    default:        return "deflate";
    }
}

gty_raster *gty_geotiff_open(const char *path, char *err, int errsz)
{
    gty_tiff   *t;
    gty_raster *r;
    gt_impl   *im;
    const gty_tiff_dir *d0;
    char       nodata[64], beside[48] = "";

    t = gty_tiff_open(path, err, errsz);
    if (!t) return NULL;

    r  = gty_xcalloc(1, sizeof *r);
    im = gty_xcalloc(1, sizeof *im);
    im->t = t;
    r->impl = im;
    r->ops = &GT_OPS;

    if (read_level(t, 0, &im->lv[0], err, errsz) != 0) goto fail;
    im->nlv = 1;

    add_levels(im, t, 1);
    add_beside(r, im, path, beside, sizeof beside);

    r->width  = im->lv[0].w;
    r->height = im->lv[0].h;
    r->tile_w = OUT_TILE;
    r->tile_h = OUT_TILE;
    r->nbands = im->lv[0].spp;
    r->band = 0;
    r->dt = (im->lv[0].fmt == GTY_TIFF_FMT_FLOAT && im->lv[0].bits == 64)
                ? GTY_DT_F64 : GTY_DT_F32;
    snprintf(r->dtname, sizeof r->dtname, "%s%d",
             im->lv[0].fmt == GTY_TIFF_FMT_FLOAT ? "float"
                 : im->lv[0].fmt == GTY_TIFF_FMT_INT ? "int" : "uint",
             im->lv[0].bits);
    gty_raster_derive_levels(r, im->nlv);

    d0 = gty_tiff_dir_at(t, 0);
    /* Nothing below here fails, which is what lets it add to r->meta. */
    read_text(t, d0, &r->meta);
    read_picture(t, d0, im, &r->meta);
    read_geo(t, d0, r);
    read_crs(t, d0, r);
    read_citations(t, d0, r);
    read_gdal(t, d0, im, &r->meta);
    band_scaling(r);
    if (gty_tiff_string(t, d0, GTY_TIFF_GdalNodata, nodata, sizeof nodata) == 0 &&
        nodata[0]) {
        char *end = NULL;
        double v = strtod(nodata, &end);
        if (end && end != nodata) {
            r->has_nodata = 1;
            r->nodata = v;
        }
    }
    /* The whole path as well as the basename: the name is for the status
       line and the path is what opens the file a second time, which is what
       reloading a rewritten file needs. */
    gty_utf8_copy_str(r->name, sizeof r->name, gty_path_basename(path));
    snprintf(r->path, sizeof r->path, "%s", path);
    snprintf(r->detail, sizeof r->detail, "%sTIFF, %s %lldx%lld, %s%s%s",
             gty_tiff_is_bigtiff(t) ? "Big" : "",
             im->lv[0].tiled ? "tiles" : "strips",
             (long long)im->lv[0].bw, (long long)im->lv[0].bh,
             comp_name(&im->lv[0]),
             im->lv[0].predictor == 2 ? ", differenced"
                 : im->lv[0].predictor == 3 ? ", float predictor" : "",
             beside);
    return r;

fail:
    /* Every message from here down names a directory and not a file, which
       reads fine with one dataset on the command line and not at all with
       four.  Prefixed once, rather than at each of the ten places that can
       set it. */
    if (err && errsz > 0 && err[0]) {
        char detail[256];
        snprintf(detail, sizeof detail, "%s", err);
        snprintf(err, (size_t)errsz, "%s: %s", path, detail);
    }
    gt_close(r);
    return NULL;
}
