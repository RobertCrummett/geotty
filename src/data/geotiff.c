#include "data/geotiff.h"

#include "util/log.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/tiff.h"
#include "platform/platform.h"
#include "util/inflate.h"
#include "util/jpeg.h"
#include "util/lzw.h"
#include "util/packbits.h"
#include "util/util.h"

/* The tile the raster model presents, whatever the file uses internally.  A
   stripped file can have strips as wide as the image, and a tiled one can use
   a block size of its own; both are gathered into this. */
#define OUT_TILE 256

/* Bounds on what a file may claim, so a corrupt one fails rather than
   allocates.  A 2 GB block is far past anything a writer produces. */
#define MAX_BLOCK_BYTES (1u << 31)

typedef struct {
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
} level;

static void level_free(level *l)
{
    free(l->off);
    free(l->cnt);
    free(l->jtab);
    l->off = l->cnt = NULL;
    l->jtab = NULL;
}

#define GT_SCALED_BANDS 16

typedef struct {
    gty_tiff *t;
    level    lv[GTY_MAX_LEVELS];
    int      nlv;
    int      band;            /* which sample of a multi-sample pixel */
    /* Per band, from GDAL's metadata.  Sixteen, because that is more bands
       than any product that scales its samples has been seen to carry;
       a band past the end is read as stored, which :info then says. */
    double   scale[GT_SCALED_BANDS], offset[GT_SCALED_BANDS];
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

/* A raster the whole of whose data is one sample: everything below assumes
   sample size divides evenly, which every real type does. */
static int sample_bytes(const level *l) { return l->bits / 8; }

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

static float sample_at(const level *l, const uint8_t *raw)
{
    uint8_t p[8];

    order_sample(l, raw, p);
    switch (l->fmt) {
    case GTY_TIFF_FMT_FLOAT:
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
    int64_t w = l->bw, h = l->bh;

    if (!l->tiled) {                    /* strips are clipped, tiles padded */
        if ((by + 1) * l->bh > l->h) h = l->h - by * l->bh;
    }
    return (uint64_t)w * (uint64_t)h * (uint64_t)sample_bytes(l) *
           (uint64_t)(l->planar == 2 ? 1 : l->spp);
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
        comp != 32773) {
        /* By name where it has one.  "compression 50000" sends somebody to
           a search engine; "ZSTD" tells them what they have. */
        static const struct { unsigned id; const char *name; } KNOWN[] = {
            { 2, "CCITT fax" },     { 3, "CCITT fax" },   { 4, "CCITT fax" },
            { 6, "old-style JPEG" },
            { 34712, "JPEG 2000" }, { 34887, "LERC" },    { 34925, "LZMA" },
            { 50000, "ZSTD" },      { 50001, "WebP" },    { 50002, "JPEG XL" },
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
    if (l->spp < 1 || l->spp > 64) {
        seterr(err, errsz, "%d samples per pixel", l->spp);
        return -1;
    }

    /* BitsPerSample and SampleFormat carry one value per sample; this reads
       the first and requires the rest to match, since a raster of mixed
       sample types is not something the data model can describe. */
    {
        uint64_t bps[64], fmts[64];
        int64_t k, got;

        got = gty_tiff_uints(t, d, GTY_TIFF_BitsPerSample, bps,
                            l->spp < 64 ? l->spp : 64);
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
                            l->spp < 64 ? l->spp : 64);
        l->fmt = got >= 1 ? (int)fmts[0] : GTY_TIFF_FMT_UINT;
    }
    if (l->bits != 8 && l->bits != 16 && l->bits != 32 && l->bits != 64) {
        seterr(err, errsz, "%d bits per sample", l->bits);
        return -1;
    }
    if (l->fmt == GTY_TIFF_FMT_FLOAT && l->bits != 32 && l->bits != 64) {
        seterr(err, errsz, "%d-bit floating point", l->bits);
        return -1;
    }
    if (l->fmt != GTY_TIFF_FMT_UINT && l->fmt != GTY_TIFF_FMT_INT &&
        l->fmt != GTY_TIFF_FMT_FLOAT) {
        seterr(err, errsz, "sample format %d", l->fmt);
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

/* Fills `l` from one TIFF directory.  Returns 0, or -1 with a message
   saying which unsupported thing was found, having left the level as
   empty as it was handed over. */
static int read_level(gty_tiff *t, int dir, level *l, char *err, int errsz)
{
    const gty_tiff_dir *d = gty_tiff_dir_at(t, dir);

    memset(l, 0, sizeof *l);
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

/* Reads one block and leaves it decompressed and unpredicted. */
static int load_block(gty_tiff *t, const level *l, int64_t idx,
                      uint8_t *out, uint64_t want)
{
    if (l->comp == 1)
        return gty_tiff_read(t, out, (size_t)want, l->off[idx]);

    {
        uint64_t n = l->cnt[idx];
        uint8_t *packed;
        int64_t  got;

        if (n == 0 || n > want + (want >> 1) + (1u << 20)) return -1;
        packed = malloc((size_t)n);
        if (!packed) return -1;
        if (gty_tiff_read(t, packed, (size_t)n, l->off[idx]) != 0) {
            free(packed);
            return -1;
        }
        if (l->comp == 7) {
            /* A block is a whole small JPEG, and its size is this block's:
               the width of a tile or of the image, and as many rows as
               `want` says, which for the last strip is fewer. */
            int comps = l->planar == 2 ? 1 : l->spp;
            int rows = (int)(want / ((uint64_t)l->bw * (uint64_t)comps));
            int rc = gty_jpeg_decode(l->jtab, l->njtab, packed, (size_t)n,
                                    out, (int)l->bw, rows, comps);

            free(packed);
            if (rc != 0) {
                gty_log("geotiff: block %lld is not a JPEG this reads, or is "
                       "damaged -- reported as nodata", (long long)idx);
                return -1;
            }
            if (l->ycc) gty_jpeg_ycc_to_rgb(out, (size_t)l->bw * (size_t)rows);
            return 0;
        }
        got = l->comp == 5
                  ? gty_lzw_decode(packed, (size_t)n, out, (size_t)want)
                  : l->comp == 32773
                  ? gty_packbits_decode(packed, (size_t)n, out, (size_t)want)
                  : gty_inflate_zlib(packed, (size_t)n, out, (size_t)want);
        free(packed);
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
static int gather_block(gty_tiff *t, const level *l, int band,
                        int64_t x0, int64_t y0, int tw, int th,
                        int64_t bx, int64_t by, float *dst)
{
    int64_t bpx = bx * l->bw, bpy = by * l->bh;
    int64_t rows = l->bh, cols = l->bw;
    int64_t x, y, sx, sy;
    int      ss = sample_bytes(l);
    int64_t  stride_samples = l->planar == 2 ? 1 : l->spp;
    uint8_t *raw;
    uint64_t bytes;
    int64_t  idx;

    if (!l->tiled && (by + 1) * l->bh > l->h) rows = l->h - by * l->bh;

    idx = (l->planar == 2 ? (int64_t)band * l->nbx * l->nby : 0) +
          by * l->nbx + bx;
    if (idx < 0 || idx >= l->nblocks) return -1;

    bytes = block_bytes(l, by);
    raw = malloc((size_t)bytes);
    if (!raw) return -1;
    if (load_block(t, l, idx, raw, bytes) != 0) {
        free(raw);
        return -1;
    }
    if (l->predictor != 1) {
        int64_t  rr;
        int64_t  row_bytes = cols * (l->planar == 2 ? 1 : l->spp) *
                             sample_bytes(l);
        /* One scratch row for the whole block.  Allocating it per row cost
           more than the arithmetic did: a tile is 256 rows and a frame is
           fifty tiles, which was thirteen thousand allocations per frame. */
        uint8_t *scratch = l->predictor == 3
                               ? malloc((size_t)row_bytes) : NULL;

        if (l->predictor == 3 && !scratch) {
            free(raw);
            return -1;
        }
        for (rr = 0; rr < rows; rr++)
            unpredict_row(l, raw + rr * row_bytes, cols, scratch);
        free(scratch);
    }

    /* Intersection of the block with the window, in image coordinates. */
    for (y = 0; y < rows; y++) {
        sy = bpy + y;
        if (sy < y0 || sy >= y0 + th || sy >= l->h) continue;
        for (x = 0; x < cols; x++) {
            const uint8_t *p;
            sx = bpx + x;
            if (sx < x0 || sx >= x0 + tw || sx >= l->w) continue;
            p = raw + ((y * cols + x) * stride_samples +
                       (l->planar == 2 ? 0 : band)) * ss;
            dst[(sy - y0) * tw + (sx - x0)] = sample_at(l, p);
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
            if (gather_block(im->t, l, im->band, x0, y0,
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

    r->scale = 1.0;
    r->offset = 0.0;
    if (im->band < GT_SCALED_BANDS) {
        r->scale = im->scale[im->band];
        r->offset = im->offset[im->band];
    }
    r->scaled = r->scale != 1.0 || r->offset != 0.0;
}

static void gt_close(gty_raster *r)
{
    gt_impl *im = r->impl;
    int i;

    if (im) {
        for (i = 0; i < im->nlv; i++) level_free(&im->lv[i]);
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

/* The scale and offset GDAL keeps in its own tag.
 *
 * Tag 42112 is a scrap of XML, and the two items wanted look like
 *
 *     <Item name="SCALE" sample="0" role="scale">0.0001</Item>
 *     <Item name="OFFSET" sample="0" role="offset">-0.1</Item>
 *
 * `role` is what GDAL itself goes by and the name is decoration, so the
 * role is what is matched.  `sample` is the band, from zero.  Not an XML
 * parser: the tag is written by one program, in one shape, and the two
 * numbers are found by looking for that shape.  Anything that does not fit
 * it leaves the band as stored, which is what every file was before this.
 *
 * A scale of zero or one that is not a number is refused the same way.
 * Zero would flatten the band to its offset and say nothing. */
static void read_scaling(gty_tiff *t, const gty_tiff_dir *d, gt_impl *im)
{
    enum { XML_MAX = 1 << 16 };
    char *xml, *p, *gt;
    int   i;

    for (i = 0; i < GT_SCALED_BANDS; i++) {
        im->scale[i] = 1.0;
        im->offset[i] = 0.0;
    }
    xml = malloc(XML_MAX);
    if (!xml) return;
    if (gty_tiff_string(t, d, GTY_TIFF_GdalMetadata, xml, XML_MAX) != 0) {
        free(xml);
        return;
    }
    for (p = xml; (p = strstr(p, "<Item")) != NULL; p = gt + 1) {
        const char *s;
        char       *end = NULL;
        int         is_scale, band = 0;
        double      v;

        gt = strchr(p, '>');
        if (!gt) break;
        *gt = 0;
        is_scale = strstr(p, "role=\"scale\"") != NULL;
        if (!is_scale && !strstr(p, "role=\"offset\"")) continue;
        s = strstr(p, "sample=\"");
        if (s) band = atoi(s + 8);
        if (band < 0 || band >= GT_SCALED_BANDS) continue;
        v = strtod(gt + 1, &end);
        if (end == gt + 1 || !(v - v == 0.0)) continue;
        if (is_scale) { if (v != 0.0) im->scale[band] = v; }
        else          im->offset[band] = v;
    }
    free(xml);
}

static const gty_raster_ops GT_OPS = { gt_read_tile, gt_close, gt_select_band,
                                     NULL };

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

static void read_crs(gty_tiff *t, const gty_tiff_dir *d, gty_raster *r)
{
    geokeys g;

    r->crs[0] = 0;
    r->has_proj = 0;
    if (gk_load(t, d, &g) != 0) return;
    r->has_proj = gty_geokeys_crs(&g, r->crs, (int)sizeof r->crs, &r->proj);
}

/* -------------------------------------------------------------- overviews */

/* A directory is an overview if it says so, or -- for the writers that do not
   set the flag -- if it is roughly half the size of the one before it.  The
   raster model requires each level to be the previous one halved, so a chain
   that does not do that is stopped rather than misrepresented. */
static int is_halving(int64_t w, int64_t h, int64_t pw, int64_t ph)
{
    int64_t ew = (pw + 1) / 2, eh = (ph + 1) / 2;
    int64_t dw = w > ew ? w - ew : ew - w;
    int64_t dh = h > eh ? h - eh : eh - h;

    return dw <= 1 && dh <= 1;
}

/* ------------------------------------------------------------------ open */

gty_raster *gty_geotiff_open(const char *path, char *err, int errsz)
{
    gty_tiff   *t;
    gty_raster *r;
    gt_impl   *im;
    const gty_tiff_dir *d0;
    char       nodata[64];
    int        i;

    t = gty_tiff_open(path, err, errsz);
    if (!t) return NULL;

    r  = gty_xcalloc(1, sizeof *r);
    im = gty_xcalloc(1, sizeof *im);
    im->t = t;
    r->impl = im;
    r->ops = &GT_OPS;

    if (read_level(t, 0, &im->lv[0], err, errsz) != 0) goto fail;
    im->nlv = 1;

    /* Later directories are overviews when they halve.  Anything else -- a
       mask, a thumbnail, a second unrelated image -- is left alone. */
    for (i = 1; i < gty_tiff_ndirs(t) && im->nlv < GTY_MAX_LEVELS; i++) {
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
        if (!is_halving(cand.w, cand.h, im->lv[im->nlv - 1].w,
                        im->lv[im->nlv - 1].h) ||
            cand.bits != im->lv[0].bits || cand.fmt != im->lv[0].fmt ||
            cand.spp != im->lv[0].spp) {
            level_free(&cand);
            break;
        }
        im->lv[im->nlv++] = cand;
    }

    r->width  = im->lv[0].w;
    r->height = im->lv[0].h;
    r->tile_w = OUT_TILE;
    r->tile_h = OUT_TILE;
    r->nlevels = im->nlv;
    r->nbands = im->lv[0].spp;
    r->band = 0;
    r->dt = (im->lv[0].fmt == GTY_TIFF_FMT_FLOAT && im->lv[0].bits == 64)
                ? GTY_DT_F64 : GTY_DT_F32;
    snprintf(r->dtname, sizeof r->dtname, "%s%d",
             im->lv[0].fmt == GTY_TIFF_FMT_FLOAT ? "float"
                 : im->lv[0].fmt == GTY_TIFF_FMT_INT ? "int" : "uint",
             im->lv[0].bits);
    gty_raster_derive_levels(r, im->nlv);

    /* The derived dimensions are what the renderer uses to address levels, so
       a file whose overviews disagree with them would be sampled wrongly.
       Trust the derivation and stop the chain where it stops matching.

       Matching is to within one sample, short.  The derivation rounds an
       odd dimension up and so did every overview this had met, until a
       2024 NAIP photograph -- 10070 x 12360, written by GDAL's COG driver --
       whose levels round *down*: 5035, then 2517 where the derivation says
       2518.  Exact matching stopped the chain there, two levels of six,
       and the whole photograph took 24 seconds to draw from the 5035-wide
       one.  With the rest used it takes under one.

       What the one sample costs: the last column and row of such a level
       are not in the file and read as missing, which is half a sample of
       real ground at the far edge; and a level 2517 wide drawn as though
       it were 2517.5 is misplaced by at most that half sample, at a zoom
       where one sample is eight or more of the original.  A level that is
       *longer* than derived is still refused: nothing writes those, and
       reading past what the renderer will ask for hides nothing useful. */
    for (i = 1; i < r->nlevels; i++) {
        if (im->lv[i].w > r->lw[i] || im->lv[i].w < r->lw[i] - 1 ||
            im->lv[i].h > r->lh[i] || im->lv[i].h < r->lh[i] - 1) {
            r->nlevels = i;
            im->nlv = i;
            gty_raster_derive_levels(r, r->nlevels);
            break;
        }
    }

    d0 = gty_tiff_dir_at(t, 0);
    read_scaling(t, d0, im);
    band_scaling(r);
    read_geo(t, d0, r);
    read_crs(t, d0, r);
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
    snprintf(r->detail, sizeof r->detail, "%sTIFF, %s %lldx%lld, %s%s",
             gty_tiff_is_bigtiff(t) ? "Big" : "",
             im->lv[0].tiled ? "tiles" : "strips",
             (long long)im->lv[0].bw, (long long)im->lv[0].bh,
             im->lv[0].comp == 1 ? "uncompressed"
                 : im->lv[0].comp == 5 ? "LZW"
                 : im->lv[0].comp == 7 ? "JPEG"
                 : im->lv[0].comp == 32773 ? "PackBits" : "deflate",
             im->lv[0].predictor == 2 ? ", differenced"
                 : im->lv[0].predictor == 3 ? ", float predictor" : "");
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
