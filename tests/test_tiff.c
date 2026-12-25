/* test_tiff.c -- the TIFF container parser.
 *
 * Every file here is built byte by byte in the test itself.  That is the point:
 * a fixture written by libtiff or GDAL would test our reader against one
 * writer's habits, while the parser has to survive both byte orders, both
 * container sizes, values stored inline and out of line, types used where a
 * different type was expected, and files that are simply wrong.  A builder is
 * also the only way to produce the malformed cases on purpose.
 */

#include "test.h"

#include <stdlib.h>
#include <string.h>

#include <math.h>
#include <stdio.h>

#include "data/geotiff.h"
#include "data/meta.h"
#include "data/raster.h"
#include "util/util.h"
#include "geo/proj.h"
#include "data/tiff.h"
#include "util/inflate.h"
#include "util/packbits.h"
#include "platform/platform.h"

#include "codec_fixtures.h"
#include "fixtures.h"

#define TMP_TIFF "gty_test_tmp.tif"

/* ------------------------------------------------------------- builder */

typedef struct {
    uint8_t *b;
    size_t   len, cap;
    int      big;        /* BigTIFF */
    int      msb;        /* big-endian file */
} twriter;

static void tw_need(twriter *w, size_t n)
{
    if (w->len + n > w->cap) {
        w->cap = (w->len + n) * 2 + 256;
        w->b = realloc(w->b, w->cap);
    }
}

static void tw_bytes(twriter *w, const void *p, size_t n)
{
    tw_need(w, n);
    memcpy(w->b + w->len, p, n);
    w->len += n;
}

static void tw_u16(twriter *w, unsigned v)
{
    uint8_t p[2];
    if (w->msb) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
    else        { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
    tw_bytes(w, p, 2);
}

static void tw_u32(twriter *w, unsigned long v)
{
    uint8_t p[4];
    int i;
    for (i = 0; i < 4; i++)
        p[w->msb ? 3 - i : i] = (uint8_t)(v >> (8 * i));
    tw_bytes(w, p, 4);
}

/* ------------------------------------------ reaching back into what was
   written

   The three below index the first directory rather than append to it, which
   is what makes a fixture that is valid everywhere except the one field
   under test.  Entries are twelve bytes at 10, 22, 34...: tag, type, count,
   then either the values or where they are. */

static unsigned tw_get16(const twriter *w, size_t at)
{
    const uint8_t *p = w->b + at;
    return w->msb ? (unsigned)((p[0] << 8) | p[1])
                  : (unsigned)((p[1] << 8) | p[0]);
}

static void tw_put16(twriter *w, size_t at, unsigned v)
{
    uint8_t *p = w->b + at;
    p[w->msb ? 0 : 1] = (uint8_t)(v >> 8);
    p[w->msb ? 1 : 0] = (uint8_t)v;
}

static size_t tw_entry(const twriter *w, int tag)
{
    unsigned n = tw_get16(w, 8), i;

    for (i = 0; i < n; i++)
        if (tw_get16(w, 10 + (size_t)i * 12) == (unsigned)tag)
            return 10 + (size_t)i * 12;
    return 0;
}

/* The k'th short of a tag's value.  Two of them still fit inside the entry,
   which is where BitsPerSample and SampleFormat live for a two-band image. */
static int tw_patch_short(twriter *w, int tag, int k, unsigned v)
{
    size_t at = tw_entry(w, tag);

    if (!at) return -1;
    tw_put16(w, at + 8 + (size_t)k * 2, v);
    return 0;
}

/* How many values a tag claims to have. */
static int tw_patch_count(twriter *w, int tag, unsigned long n)
{
    size_t at = tw_entry(w, tag);
    uint8_t p[4];
    int     i;

    if (!at) return -1;
    for (i = 0; i < 4; i++)
        p[w->msb ? 3 - i : i] = (uint8_t)(n >> (8 * i));
    memcpy(w->b + at + 4, p, 4);
    return 0;
}

/* A tag's whole four-byte value field.  For a tag with one LONG in it that
   is the value itself rather than a pointer to it -- the TIFF rule that
   anything fitting in four bytes lives in the entry -- which is how a
   single-strip image stores its entire block table. */
static int tw_patch_long(twriter *w, int tag, unsigned long v)
{
    size_t at = tw_entry(w, tag);
    uint8_t p[4];
    int     i;

    if (!at) return -1;
    for (i = 0; i < 4; i++)
        p[w->msb ? 3 - i : i] = (uint8_t)(v >> (8 * i));
    memcpy(w->b + at + 8, p, 4);
    return 0;
}

static void tw_u64(twriter *w, uint64_t v)
{
    uint8_t p[8];
    int i;
    for (i = 0; i < 8; i++)
        p[w->msb ? 7 - i : i] = (uint8_t)(v >> (8 * i));
    tw_bytes(w, p, 8);
}

/* One tag, as the caller wants it stored.  `data` is already in file byte
   order for anything the builder does not encode itself. */
typedef struct {
    int      tag, type;
    uint64_t count;
    uint64_t u[8];       /* small integer values, encoded by the builder */
    double   d[8];       /* double values, encoded by the builder        */
    int      use_double;
    uint64_t big_off;    /* if non-zero, the value lives here already    */
} tag_spec;

static void write_header(twriter *w, uint64_t first_ifd)
{
    tw_bytes(w, w->msb ? "MM" : "II", 2);
    tw_u16(w, w->big ? 43 : 42);
    if (w->big) {
        tw_u16(w, 8);
        tw_u16(w, 0);
        tw_u64(w, first_ifd);
    } else {
        tw_u32(w, (unsigned long)first_ifd);
    }
}

static int type_bytes(int type)
{
    switch (type) {
    case GTY_TIFF_BYTE: case GTY_TIFF_ASCII: return 1;
    case GTY_TIFF_SHORT:                    return 2;
    case GTY_TIFF_LONG: case GTY_TIFF_FLOAT: return 4;
    default:                               return 8;
    }
}

/* Encodes one value of `type` at the current position. */
static void tw_value(twriter *w, const tag_spec *t, int i)
{
    if (t->use_double) {
        if (t->type == GTY_TIFF_DOUBLE) {
            uint64_t bits;
            double v = t->d[i];
            memcpy(&bits, &v, 8);
            tw_u64(w, bits);
        } else {                              /* RATIONAL: value over 1000 */
            tw_u32(w, (unsigned long)(t->d[i] * 1000.0));
            tw_u32(w, 1000);
        }
        return;
    }
    switch (type_bytes(t->type)) {
    case 1: { uint8_t b = (uint8_t)t->u[i]; tw_bytes(w, &b, 1); break; }
    case 2: tw_u16(w, (unsigned)t->u[i]); break;
    case 4: tw_u32(w, (unsigned long)t->u[i]); break;
    default: tw_u64(w, t->u[i]); break;
    }
}

/* Builds a whole one-directory file.  Values too big to sit in the entry are
   appended after the directory and referred to by offset, which is the case
   that a reader gets wrong most easily. */
static void build(twriter *w, const tag_spec *tags, int ntags, uint64_t next)
{
    size_t   entry = w->big ? 20u : 12u;
    size_t   inline_max = w->big ? 8u : 4u;
    uint64_t ifd_off, data_off;
    size_t   dir_bytes;
    int      i;

    w->len = 0;
    write_header(w, w->big ? 16u : 8u);
    ifd_off = w->len;
    dir_bytes = (w->big ? 8u : 2u) + (size_t)ntags * entry + (w->big ? 8u : 4u);
    data_off = ifd_off + dir_bytes;

    /* Directory. */
    if (w->big) tw_u64(w, (uint64_t)ntags); else tw_u16(w, (unsigned)ntags);
    for (i = 0; i < ntags; i++) {
        const tag_spec *t = &tags[i];
        size_t bytes = (size_t)t->count * (size_t)type_bytes(t->type);
        size_t before;

        tw_u16(w, (unsigned)t->tag);
        tw_u16(w, (unsigned)t->type);
        if (w->big) tw_u64(w, t->count); else tw_u32(w, (unsigned long)t->count);

        before = w->len;
        if (bytes <= inline_max) {
            uint64_t k;
            for (k = 0; k < t->count; k++) tw_value(w, t, (int)k);
            while (w->len - before < inline_max) {
                uint8_t z = 0;
                tw_bytes(w, &z, 1);
            }
        } else {
            if (w->big) tw_u64(w, data_off); else tw_u32(w, (unsigned long)data_off);
            data_off += bytes;
        }
    }
    if (w->big) tw_u64(w, next); else tw_u32(w, (unsigned long)next);

    /* Out-of-line values, in the order the entries referred to them. */
    for (i = 0; i < ntags; i++) {
        const tag_spec *t = &tags[i];
        size_t bytes = (size_t)t->count * (size_t)type_bytes(t->type);
        uint64_t k;

        if (bytes <= inline_max) continue;
        for (k = 0; k < t->count; k++) tw_value(w, t, (int)k);
    }
}

static int write_file(const twriter *w)
{
    gty_file *f = gty_file_create(TMP_TIFF);
    int ok;

    if (!f) return -1;
    ok = gty_file_pwrite(f, w->b, w->len, 0);
    gty_file_close(f);
    return ok;
}

/* ---------------------------------------------------------------- tests */

/* The same file in four shapes: two byte orders times classic and BigTIFF.
   Every one must parse identically, which is the whole reason the reader
   funnels its accessors through one place. */
static void test_tiff_shapes(void)
{
    static const int BIG[] = { 0, 0, 1, 1 };
    static const int MSB[] = { 0, 1, 0, 1 };
    int k;

    for (k = 0; k < 4; k++) {
        twriter w;
        tag_spec tags[6];
        gty_tiff *t;
        const gty_tiff_dir *d;
        char err[256] = {0};
        uint64_t u[4];
        double dv[6];

        memset(&w, 0, sizeof w);
        w.big = BIG[k];
        w.msb = MSB[k];
        memset(tags, 0, sizeof tags);

        tags[0].tag = GTY_TIFF_ImageWidth;
        tags[0].type = GTY_TIFF_LONG;
        tags[0].count = 1;
        tags[0].u[0] = 1024;

        tags[1].tag = GTY_TIFF_ImageLength;
        tags[1].type = GTY_TIFF_SHORT;      /* small enough for a SHORT */
        tags[1].count = 1;
        tags[1].u[0] = 768;

        tags[2].tag = GTY_TIFF_BitsPerSample;
        tags[2].type = GTY_TIFF_SHORT;
        tags[2].count = 1;
        tags[2].u[0] = 32;

        /* Four LONGs: inline in BigTIFF only if they fit, which they do not,
           so this exercises the out-of-line path in every shape. */
        tags[3].tag = GTY_TIFF_TileOffsets;
        tags[3].type = GTY_TIFF_LONG;
        tags[3].count = 4;
        tags[3].u[0] = 100; tags[3].u[1] = 200;
        tags[3].u[2] = 300; tags[3].u[3] = 400;

        /* Six doubles: always out of line. */
        tags[4].tag = GTY_TIFF_ModelTiepoint;
        tags[4].type = GTY_TIFF_DOUBLE;
        tags[4].count = 6;
        tags[4].use_double = 1;
        tags[4].d[0] = 0.0;   tags[4].d[1] = 0.0;      tags[4].d[2] = 0.0;
        tags[4].d[3] = 500000.5; tags[4].d[4] = 6940000.25; tags[4].d[5] = 0.0;

        tags[5].tag = GTY_TIFF_GdalNodata;
        tags[5].type = GTY_TIFF_ASCII;
        tags[5].count = 6;
        tags[5].u[0] = '-'; tags[5].u[1] = '9'; tags[5].u[2] = '9';
        tags[5].u[3] = '9'; tags[5].u[4] = '9'; tags[5].u[5] = 0;

        build(&w, tags, 6, 0);
        CHECK(write_file(&w) == 0);
        free(w.b);

        t = gty_tiff_open(TMP_TIFF, err, sizeof err);
        CHECK(t != NULL);
        if (!t) continue;

        CHECK(gty_tiff_is_bigtiff(t) == w.big);
        CHECK(gty_tiff_ndirs(t) == 1);
        d = gty_tiff_dir_at(t, 0);
        CHECK(d != NULL && d->n == 6);

        CHECK(gty_tiff_uint(t, d, GTY_TIFF_ImageWidth, &u[0]) == 0);
        CHECK(u[0] == 1024);
        CHECK(gty_tiff_uint(t, d, GTY_TIFF_ImageLength, &u[0]) == 0);
        CHECK(u[0] == 768);

        /* A width stored as SHORT and one stored as LONG are the same
           number to a caller: the type is the writer's business. */
        CHECK(gty_tiff_double(t, d, GTY_TIFF_ImageLength, &dv[0]) == 0);
        CHECK_NEAR(dv[0], 768.0, 0.0);

        CHECK(gty_tiff_count(d, GTY_TIFF_TileOffsets) == 4);
        CHECK(gty_tiff_uints(t, d, GTY_TIFF_TileOffsets, u, 4) == 4);
        CHECK(u[0] == 100 && u[1] == 200 && u[2] == 300 && u[3] == 400);

        CHECK(gty_tiff_doubles(t, d, GTY_TIFF_ModelTiepoint, dv, 6) == 6);
        CHECK_NEAR(dv[3], 500000.5, 1e-9);
        CHECK_NEAR(dv[4], 6940000.25, 1e-9);

        {
            char s[32];
            CHECK(gty_tiff_string(t, d, GTY_TIFF_GdalNodata, s, sizeof s) == 0);
            CHECK(strcmp(s, "-9999") == 0);
        }

        /* Absent tags say so rather than returning a stale value. */
        CHECK(gty_tiff_count(d, GTY_TIFF_Compression) == 0);
        CHECK(gty_tiff_uint(t, d, GTY_TIFF_Compression, &u[0]) == -1);
        CHECK(gty_tiff_find(d, GTY_TIFF_Compression) == NULL);

        gty_tiff_close(t);
    }
    gty_file_remove(TMP_TIFF);
}

/* Values that fit inside the entry are stored there, and the boundary is
   different in the two container sizes -- four bytes against eight.  Getting
   this wrong reads a file offset as data, or data as an offset, and it is the
   single easiest mistake to make in a TIFF reader. */
static void test_tiff_inline_boundary(void)
{
    static const int BIG[] = { 0, 1 };
    int k;

    for (k = 0; k < 2; k++) {
        twriter w;
        tag_spec tags[2];
        gty_tiff *t;
        const gty_tiff_dir *d;
        char err[256] = {0};
        uint64_t u[2];

        memset(&w, 0, sizeof w);
        w.big = BIG[k];
        memset(tags, 0, sizeof tags);

        /* Two LONGs: eight bytes.  Inline in BigTIFF, out of line in classic
           TIFF, and the same two numbers either way. */
        tags[0].tag = GTY_TIFF_StripOffsets;
        tags[0].type = GTY_TIFF_LONG;
        tags[0].count = 2;
        tags[0].u[0] = 0x11223344u;
        tags[0].u[1] = 0x55667788u;

        /* Two SHORTs: four bytes, inline in both. */
        tags[1].tag = GTY_TIFF_BitsPerSample;
        tags[1].type = GTY_TIFF_SHORT;
        tags[1].count = 2;
        tags[1].u[0] = 16;
        tags[1].u[1] = 32;

        build(&w, tags, 2, 0);
        CHECK(write_file(&w) == 0);
        free(w.b);

        t = gty_tiff_open(TMP_TIFF, err, sizeof err);
        CHECK(t != NULL);
        if (!t) continue;
        d = gty_tiff_dir_at(t, 0);

        CHECK(gty_tiff_uints(t, d, GTY_TIFF_StripOffsets, u, 2) == 2);
        CHECK(u[0] == 0x11223344u && u[1] == 0x55667788u);
        CHECK(gty_tiff_uints(t, d, GTY_TIFF_BitsPerSample, u, 2) == 2);
        CHECK(u[0] == 16 && u[1] == 32);

        gty_tiff_close(t);
    }
    gty_file_remove(TMP_TIFF);
}

/* Overviews arrive as further directories in the chain, so following it is
   not optional.  Both directories here hold one inline tag and nothing else,
   which is what lets the second be appended to the first unchanged: with no
   out-of-line values there are no offsets to relocate. */
static void test_tiff_chain(void)
{
    twriter  a, b;
    tag_spec ta[1], tb[1];
    gty_tiff *t;
    char     err[256] = {0};
    uint64_t u;

    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    memset(ta, 0, sizeof ta);
    memset(tb, 0, sizeof tb);

    ta[0].tag = GTY_TIFF_ImageWidth; ta[0].type = GTY_TIFF_LONG;
    ta[0].count = 1; ta[0].u[0] = 1024;
    tb[0].tag = GTY_TIFF_ImageWidth; tb[0].type = GTY_TIFF_LONG;
    tb[0].count = 1; tb[0].u[0] = 512;

    build(&a, ta, 1, 0);           /* measure the first directory ... */
    build(&a, ta, 1, a.len);       /* ... then point it at what follows */
    build(&b, tb, 1, 0);
    tw_bytes(&a, b.b + 8, b.len - 8);   /* the second file, minus its header */

    CHECK(write_file(&a) == 0);
    t = gty_tiff_open(TMP_TIFF, err, sizeof err);
    CHECK(t != NULL);
    if (t) {
        CHECK(gty_tiff_ndirs(t) == 2);
        CHECK(gty_tiff_uint(t, gty_tiff_dir_at(t, 0), GTY_TIFF_ImageWidth, &u) == 0);
        CHECK(u == 1024);
        CHECK(gty_tiff_uint(t, gty_tiff_dir_at(t, 1), GTY_TIFF_ImageWidth, &u) == 0);
        CHECK(u == 512);
        gty_tiff_close(t);
    }
    free(a.b);
    free(b.b);
    gty_file_remove(TMP_TIFF);
}

/* A file that is not a TIFF, or is a broken one, has to be refused rather than
   trusted.  Every case here once crashed a real reader somewhere. */
static void test_tiff_refuses_nonsense(void)
{
    char err[256];
    gty_file *f;
    uint8_t buf[64];
    gty_tiff *t;

    /* Not a TIFF at all. */
    memset(buf, 0, sizeof buf);
    memcpy(buf, "not a tiff, sorry", 17);
    f = gty_file_create(TMP_TIFF);
    CHECK(f != NULL);
    if (f) { gty_file_pwrite(f, buf, sizeof buf, 0); gty_file_close(f); }
    err[0] = 0;
    t = gty_tiff_open(TMP_TIFF, err, sizeof err);
    CHECK(t == NULL);
    CHECK(err[0] != 0);

    /* Right byte order, wrong magic. */
    memset(buf, 0, sizeof buf);
    buf[0] = 'I'; buf[1] = 'I'; buf[2] = 99; buf[3] = 0;
    f = gty_file_create(TMP_TIFF);
    if (f) { gty_file_pwrite(f, buf, sizeof buf, 0); gty_file_close(f); }
    CHECK(gty_tiff_open(TMP_TIFF, err, sizeof err) == NULL);

    /* A valid header whose directory offset points past the end. */
    memset(buf, 0, sizeof buf);
    buf[0] = 'I'; buf[1] = 'I'; buf[2] = 42; buf[3] = 0;
    buf[4] = 0xf0; buf[5] = 0xff; buf[6] = 0xff; buf[7] = 0x7f;
    f = gty_file_create(TMP_TIFF);
    if (f) { gty_file_pwrite(f, buf, sizeof buf, 0); gty_file_close(f); }
    CHECK(gty_tiff_open(TMP_TIFF, err, sizeof err) == NULL);

    /* An empty file. */
    f = gty_file_create(TMP_TIFF);
    if (f) gty_file_close(f);
    CHECK(gty_tiff_open(TMP_TIFF, err, sizeof err) == NULL);

    /* A file that does not exist. */
    gty_file_remove(TMP_TIFF);
    CHECK(gty_tiff_open(TMP_TIFF, err, sizeof err) == NULL);
}

/* ------------------------------------------------ a raster, end to end */

/* Everything above tests the container.  This builds a complete little image
   -- tiled, float, geolocated, with a hole in it -- and reads it back through
   the raster interface the rest of the program uses.  The fixtures written by
   GDAL that this was developed against cannot live in the repository, and a
   test that needs GDAL installed is a test that does not run. */

#define IMG_W 100
#define IMG_H  60
#define IMG_TW 32
#define IMG_TH 32
#define NODATA (-9999.0f)

/* How the image under test is stored.  The reader has to produce the same
   samples from every combination of these. */
typedef struct {
    int msb;         /* big-endian file                        */
    int deflate;     /* wrap each tile in a zlib stream         */
    int predictor;   /* 1 none, 3 floating point               */
    int spp;         /* samples per pixel; 0 means 1           */
    int geokeys;     /* describe a projection with no EPSG code; 2, and say
                        the tie point is a sample's center */
    /* Rows per strip, or 0 for tiles.  Strips are the other half of the
       format and were the untested half: they are the width of the image and
       the last one is short, where a tile is padded to a full block.  A
       reader that treats a strip as padded walks off the end of the file, and
       nothing here noticed until the clipping was deliberately removed and
       every check stayed green. */
    int strips;
    /* Run-length encode each block instead (TIFF 32773).  Last, because the
       cases above are positional and inserting a field in the middle of the
       struct quietly moves every one of them along -- which is what happened,
       and showed up as a case claiming zero samples per pixel. */
    int packbits;
    int zstd;        /* or a ZSTD frame of raw blocks */
} img_opts;

/* The projection the GeoKey case describes: an Albers with parameters that
   match no EPSG code, so the reader has no way to get them except out of the
   file. */
#define GK_LAT1  (-18.5)
#define GK_LAT2  (-36.25)
#define GK_LON0  (131.75)
#define GK_LAT0  (1.5)
#define GK_FE    (12345.0)
#define GK_FN    (67890.0)
#define GK_INVF  (298.257222101)

static float img_value(int x, int y)
{
    if (x >= 40 && x < 56 && y >= 8 && y < 24) return NODATA;
    return (float)(x * 0.5 + y * 10.0);
}

/* A second band, unmistakably different from the first: a reader that
   silently returns band 0 for both would pass a test where they were
   merely similar. */
static float img_value_b(int x, int y, int band)
{
    float v = img_value(x, y);
    if (band == 0 || v == NODATA) return v;
    return -v - 1000.0f;
}

/* A valid zlib stream made entirely of stored blocks.  No compressor is
   needed to produce one, which is the point: it exercises the whole
   decompression path -- header checks, block framing, the Adler-32 -- without
   the test having to contain an encoder.  util/inflate is tested against real
   compressed streams separately. */
static size_t zlib_store(uint8_t *dst, const uint8_t *src, size_t n)
{
    size_t pos = 0, off = 0;
    uint32_t ad;

    dst[pos++] = 0x78;              /* deflate, 32K window */
    dst[pos++] = 0x01;              /* check bits make 0x7801 divisible by 31 */
    do {
        size_t chunk = n - off < 65535u ? n - off : 65535u;
        int final = (off + chunk == n);

        dst[pos++] = (uint8_t)(final ? 1 : 0);
        dst[pos++] = (uint8_t)(chunk & 0xff);
        dst[pos++] = (uint8_t)(chunk >> 8);
        dst[pos++] = (uint8_t)(~chunk & 0xff);
        dst[pos++] = (uint8_t)((~chunk >> 8) & 0xff);
        memcpy(dst + pos, src + off, chunk);
        pos += chunk;
        off += chunk;
    } while (off < n);

    ad = gty_adler32(src, n);
    dst[pos++] = (uint8_t)(ad >> 24);
    dst[pos++] = (uint8_t)(ad >> 16);
    dst[pos++] = (uint8_t)(ad >> 8);
    dst[pos++] = (uint8_t)ad;
    return pos;
}

/* A ZSTD frame made of raw blocks, for the same reason: util/zstd is held to
   the reference encoder's streams in test_zstd.c, and what is wanted here is
   the path from a TIFF's block to it. */
static size_t zstd_store(uint8_t *dst, const uint8_t *src, size_t n)
{
    static const uint8_t HEAD[5] = { 0x28, 0xb5, 0x2f, 0xfd, 0xa0 };
    size_t pos = 5, off = 0;
    int    i;

    memcpy(dst, HEAD, 5);           /* one segment, a four-byte size */
    for (i = 0; i < 4; i++) dst[pos++] = (uint8_t)(n >> (8 * i));
    do {
        size_t   chunk = n - off < 65536u ? n - off : 65536u;
        unsigned h = (unsigned)chunk << 3 | (off + chunk == n);

        for (i = 0; i < 3; i++) dst[pos++] = (uint8_t)(h >> (8 * i));
        memcpy(dst + pos, src + off, chunk);
        pos += chunk;
        off += chunk;
    } while (off < n);
    return pos;
}

/* PackBits, applied forward: runs of three or more identical bytes become
   a repeat, everything else becomes literals in chunks of 128.  That is what
   an encoder does and it is enough to exercise both halves of the decoder --
   which is the point, since a fixture made only of literals would leave the
   repeat path untested and the repeat path is the one that fills memory. */
static size_t packbits_encode(uint8_t *dst, const uint8_t *src, size_t n)
{
    size_t i = 0, pos = 0;

    while (i < n) {
        size_t run = 1;

        while (i + run < n && run < 128 && src[i + run] == src[i]) run++;
        if (run >= 3) {
            dst[pos++] = (uint8_t)(int8_t)(1 - (int)run);
            dst[pos++] = src[i];
            i += run;
        } else {
            size_t lit = 0;
            while (i + lit < n && lit < 128) {
                /* Stop a literal run where a repeat worth encoding starts. */
                if (lit + 2 < n - i && src[i + lit] == src[i + lit + 1] &&
                    src[i + lit] == src[i + lit + 2])
                    break;
                lit++;
            }
            if (lit == 0) lit = 1;
            dst[pos++] = (uint8_t)(lit - 1);
            memcpy(dst + pos, src + i, lit);
            pos += lit;
            i += lit;
        }
    }
    return pos;
}

/* The floating point predictor, applied forward: split each row into one
   plane per byte position, most significant first, then store byte
   differences. */
static void predict3_row(uint8_t *row, int cols, int ss, int msb)
{
    uint8_t *tmp = malloc((size_t)cols * ss);
    int i, k;

    for (i = 0; i < cols; i++)
        for (k = 0; k < ss; k++)
            tmp[(size_t)k * cols + i] =
                row[(size_t)i * ss + (msb ? k : ss - 1 - k)];
    for (i = (int)((size_t)cols * ss) - 1; i > 0; i--)
        tmp[i] = (uint8_t)(tmp[i] - tmp[i - 1]);
    memcpy(row, tmp, (size_t)cols * ss);
    free(tmp);
}

/* The horizontal predictor, applied forward: each sample less the one before
   it in the same band, as whole words that wrap. */
static void predict2_row(uint8_t *row, int cols, int spp, int msb)
{
    int i, k;

    for (i = cols * spp - 1; i >= spp; i--) {
        uint32_t a = 0, b = 0;

        for (k = 0; k < 4; k++) {
            int at = msb ? 3 - k : k;

            a |= (uint32_t)row[i * 4 + at] << (8 * k);
            b |= (uint32_t)row[(i - spp) * 4 + at] << (8 * k);
        }
        a -= b;
        for (k = 0; k < 4; k++)
            row[i * 4 + (msb ? 3 - k : k)] = (uint8_t)(a >> (8 * k));
    }
}

/* Writes a tiled float32 GeoTIFF.  Offsets are computed rather than guessed:
   the directory is laid out first, then the values too big to sit in it, then
   the tiles. */
static int build_image(twriter *w, const img_opts *o)
{
    const int bw = o->strips ? IMG_W : IMG_TW;
    const int bh = o->strips ? o->strips : IMG_TH;
    const int ntx = (IMG_W + bw - 1) / bw;
    const int nty = (IMG_H + bh - 1) / bh;
    const int ntiles = ntx * nty;
    size_t tile_bytes;
    unsigned long ifd, data, tiles;
    unsigned long off_tileoff, off_tilecnt, off_scale, off_tie, off_nodata;
    int i, t;
    /* Twelve keys: the directory header, then the model type, what a
       coordinate marks, the user-defined code, the transform, and the
       parameters. */
    static const int NGK = 12;
    static const int NGD = 8;
    /* One tag fewer for strips: a rows-per-strip in place of a tile width
       and a tile length. */
    const int NTAGS = (o->geokeys ? 18 : 16) - (o->strips ? 1 : 0);
    const int spp = o->spp > 0 ? o->spp : 1;
    uint8_t *raw, *packed;
    unsigned long *toff, *tcnt;
    unsigned long at, off_gk = 0, off_gd = 0;

    tile_bytes = (size_t)bw * (size_t)bh * 4 * (size_t)spp;
    w->msb = o->msb;
    w->len = 0;
    write_header(w, 8);
    ifd = 8;
    data = ifd + 2 + (unsigned long)NTAGS * 12 + 4;

    off_tileoff = data;
    off_tilecnt = off_tileoff + (unsigned long)ntiles * 4;
    off_scale   = off_tilecnt + (unsigned long)ntiles * 4;
    off_tie     = off_scale + 24;
    off_nodata  = off_tie + 48;
    tiles       = off_nodata + 6;
    if (o->geokeys) {
        off_gk = tiles;
        off_gd = off_gk + (unsigned long)(4 + 4 * NGK) * 2;
        tiles  = off_gd + (unsigned long)NGD * 8;
    }

    tw_u16(w, (unsigned)NTAGS);
    /* tag, type, count, then either the value or where it lives. */
    #define SHORT_TAG(tg, v) do {                        \
        tw_u16(w, (unsigned)(tg)); tw_u16(w, GTY_TIFF_SHORT); \
        tw_u32(w, 1); tw_u16(w, (unsigned)(v)); tw_u16(w, 0); \
    } while (0)
    #define LONG_TAG(tg, v) do {                         \
        tw_u16(w, (unsigned)(tg)); tw_u16(w, GTY_TIFF_LONG);  \
        tw_u32(w, 1); tw_u32(w, (unsigned long)(v));         \
    } while (0)
    /* Per-sample tags carry one value per sample, and two shorts still fit
       inside the entry, so this stays an inline value either way. */
    #define SHORT2_TAG(tg, v) do {                               tw_u16(w, (unsigned)(tg)); tw_u16(w, GTY_TIFF_SHORT);         tw_u32(w, (unsigned long)spp);                               tw_u16(w, (unsigned)(v));                                    if (spp > 1) tw_u16(w, (unsigned)(v)); else tw_u16(w, 0);     } while (0)
    #define REF_TAG(tg, ty, ct, at) do {                 \
        tw_u16(w, (unsigned)(tg)); tw_u16(w, (unsigned)(ty)); \
        tw_u32(w, (unsigned long)(ct)); tw_u32(w, (unsigned long)(at)); \
    } while (0)

    LONG_TAG(GTY_TIFF_ImageWidth, IMG_W);
    LONG_TAG(GTY_TIFF_ImageLength, IMG_H);
    SHORT2_TAG(GTY_TIFF_BitsPerSample, 32);
    SHORT_TAG(GTY_TIFF_Compression,
              o->deflate ? 8 : o->packbits ? 32773 : o->zstd ? 50000 : 1);
    SHORT_TAG(GTY_TIFF_Predictor, o->predictor);
    SHORT_TAG(GTY_TIFF_SamplesPerPixel, spp);
    SHORT_TAG(GTY_TIFF_PlanarConfiguration, 1);
    if (o->strips) {
        SHORT_TAG(GTY_TIFF_RowsPerStrip, bh);
        REF_TAG(GTY_TIFF_StripOffsets, GTY_TIFF_LONG, ntiles, off_tileoff);
        REF_TAG(GTY_TIFF_StripByteCounts, GTY_TIFF_LONG, ntiles, off_tilecnt);
    } else {
        SHORT_TAG(GTY_TIFF_TileWidth, IMG_TW);
        SHORT_TAG(GTY_TIFF_TileLength, IMG_TH);
        REF_TAG(GTY_TIFF_TileOffsets, GTY_TIFF_LONG, ntiles, off_tileoff);
        REF_TAG(GTY_TIFF_TileByteCounts, GTY_TIFF_LONG, ntiles, off_tilecnt);
    }
    SHORT2_TAG(GTY_TIFF_SampleFormat, GTY_TIFF_FMT_FLOAT);
    REF_TAG(GTY_TIFF_ModelPixelScale, GTY_TIFF_DOUBLE, 3, off_scale);
    REF_TAG(GTY_TIFF_ModelTiepoint, GTY_TIFF_DOUBLE, 6, off_tie);
    REF_TAG(GTY_TIFF_GdalNodata, GTY_TIFF_ASCII, 6, off_nodata);
    SHORT_TAG(GTY_TIFF_PhotometricInterpretation, 1);
    if (o->geokeys) {
        REF_TAG(GTY_TIFF_GeoKeyDirectory, GTY_TIFF_SHORT, 4 + 4 * NGK, off_gk);
        REF_TAG(GTY_TIFF_GeoDoubleParams, GTY_TIFF_DOUBLE, NGD, off_gd);
    }
    #undef SHORT_TAG
    #undef SHORT2_TAG
    #undef LONG_TAG
    #undef REF_TAG
    tw_u32(w, 0);                      /* no further directory */

    if (w->len != data) return -1;     /* the layout must be exact */

    for (t = 0; t < ntiles; t++)
        tw_u32(w, (unsigned long)(tiles + (unsigned long)t * tile_bytes));
    for (t = 0; t < ntiles; t++)
        tw_u32(w, (unsigned long)tile_bytes);

    {   /* pixel scale, then the tie point that anchors it */
        static const double scale[3] = { 25.0, 25.0, 0.0 };
        static const double tie[6] = { 0, 0, 0, 500000.0, 6940000.0, 0 };
        uint64_t bits;
        for (i = 0; i < 3; i++) { memcpy(&bits, &scale[i], 8); tw_u64(w, bits); }
        for (i = 0; i < 6; i++) { memcpy(&bits, &tie[i], 8); tw_u64(w, bits); }
    }
    tw_bytes(w, "-9999", 6);

    if (o->geokeys) {
        const struct { int key, where, count, value; } GK[] = {
            { 1024, 0, 1, 1 },          /* projected            */
            { 1025, 0, 1, o->geokeys }, /* area, or point       */
            { 2057, GTY_TIFF_GeoDoubleParams, 1, 6 },   /* semi-major   */
            { 2059, GTY_TIFF_GeoDoubleParams, 1, 7 },   /* inverse flat */
            { 3072, 0, 1, 32767 },      /* user-defined code    */
            { 3075, 0, 1, 11 },         /* Albers equal area    */
            { 3078, GTY_TIFF_GeoDoubleParams, 1, 0 },
            { 3079, GTY_TIFF_GeoDoubleParams, 1, 1 },
            { 3080, GTY_TIFF_GeoDoubleParams, 1, 2 },
            { 3081, GTY_TIFF_GeoDoubleParams, 1, 3 },
            { 3082, GTY_TIFF_GeoDoubleParams, 1, 4 },
            { 3083, GTY_TIFF_GeoDoubleParams, 1, 5 }
        };
        static const double GD[8] = {
            GK_LAT1, GK_LAT2, GK_LON0, GK_LAT0, GK_FE, GK_FN,
            6378137.0, GK_INVF
        };
        int k;

        if (w->len != off_gk) return -1;
        tw_u16(w, 1); tw_u16(w, 1); tw_u16(w, 0);   /* version, revisions */
        tw_u16(w, (unsigned)NGK);
        for (k = 0; k < NGK; k++) {
            tw_u16(w, (unsigned)GK[k].key);
            tw_u16(w, (unsigned)GK[k].where);
            tw_u16(w, (unsigned)GK[k].count);
            tw_u16(w, (unsigned)GK[k].value);
        }
        if (w->len != off_gd) return -1;
        for (k = 0; k < NGD; k++) {
            uint64_t bits;
            memcpy(&bits, &GD[k], 8);
            tw_u64(w, bits);
        }
    }

    if (w->len != tiles) return -1;

    /* Tiles are encoded into a scratch buffer first, since a compressed one
       is not the size the directory guessed; the offsets and byte counts
       written above are patched afterward. */
    raw = malloc(tile_bytes);
    packed = malloc(tile_bytes * 2 + 1024);
    toff = malloc((size_t)ntiles * sizeof *toff);
    tcnt = malloc((size_t)ntiles * sizeof *tcnt);
    at = tiles;

    for (t = 0; t < ntiles; t++) {
        int tx = t % ntx, ty = t / ntx;
        int px, py;
        size_t nbytes;
        /* The one place the two block shapes differ. */
        int    rows = (o->strips && (ty + 1) * bh > IMG_H)
                          ? IMG_H - ty * bh : bh;
        size_t used = (size_t)bw * (size_t)rows * 4 * (size_t)spp;

        for (py = 0; py < rows; py++) {
            for (px = 0; px < bw; px++) {
                int band;
                for (band = 0; band < spp; band++) {
                    /* Tiles are padded, not clipped: the samples past the
                       edge are written and must not reach the caller. */
                    float v = img_value_b(tx * bw + px, ty * bh + py, band);
                    uint32_t b;
                    int k;
                    size_t off = ((size_t)(py * bw + px) * (size_t)spp +
                                  (size_t)band) * 4;
                    memcpy(&b, &v, 4);
                    for (k = 0; k < 4; k++)
                        raw[off + (size_t)(o->msb ? 3 - k : k)] =
                            (uint8_t)(b >> (8 * k));
                }
            }
            if (o->predictor == 3)
                predict3_row(raw + (size_t)py * bw * 4 * spp,
                             bw * spp, 4, o->msb);
            if (o->predictor == 2)
                predict2_row(raw + (size_t)py * bw * 4 * spp, bw, spp, o->msb);
        }

        if (o->packbits) {
            nbytes = packbits_encode(packed, raw, used);
            tw_bytes(w, packed, nbytes);
        } else if (o->zstd) {
            nbytes = zstd_store(packed, raw, used);
            tw_bytes(w, packed, nbytes);
        } else if (o->deflate) {
            nbytes = zlib_store(packed, raw, used);
            tw_bytes(w, packed, nbytes);
        } else {
            nbytes = used;
            tw_bytes(w, raw, nbytes);
        }
        toff[t] = at;
        tcnt[t] = (unsigned long)nbytes;
        at += (unsigned long)nbytes;
    }

    /* Patch the block table now the sizes are known.
     *
       A single-block image keeps its table in the directory entries rather
       than beside them, because one LONG fits in the four bytes an entry has
       for a value.  Writing it out of line instead produced a file whose
       block offset was the address of the block offset, and every sample in
       it came back wrong -- which is what the one-strip case here is for. */
    if (ntiles == 1) {
        CHECK(tw_patch_long(w, o->strips ? GTY_TIFF_StripOffsets
                                         : GTY_TIFF_TileOffsets, toff[0]) == 0);
        CHECK(tw_patch_long(w, o->strips ? GTY_TIFF_StripByteCounts
                                         : GTY_TIFF_TileByteCounts,
                            tcnt[0]) == 0);
    } else {
        twriter patch;
        int i2;

        memset(&patch, 0, sizeof patch);
        patch.msb = o->msb;
        for (i2 = 0; i2 < ntiles; i2++) tw_u32(&patch, toff[i2]);
        for (i2 = 0; i2 < ntiles; i2++) tw_u32(&patch, tcnt[i2]);
        memcpy(w->b + off_tileoff, patch.b, patch.len);
        free(patch.b);
    }

    free(raw);
    free(packed);
    free(toff);
    free(tcnt);
    return 0;
}

/* The one fixture another suite needs; see fixtures.h for why.
 *
 * Everything it does is already here -- build_image writes two bands when
 * asked -- so this is a name and a path, not a second builder.  Plain
 * options deliberately: the interactive suite is testing what the band
 * commands do, and a byte order or a compressor it did not ask for would
 * make a failure there look like a reader failure. */
int fixture_plain_tiff(const char *path, int w, int h, int spp, int bits,
                       const unsigned char *px, const char *meta,
                       const char *nodata)
{
    /* Header, the directory, then the out-of-line values in the order the
       tags name them, then the strip. */
    unsigned char  ifd[2 + 12 * 12 + 4];
    unsigned char  hdr[8] = { 'I', 'I', 42, 0, 8, 0, 0, 0 };
    unsigned long  nbytes = (unsigned long)w * h * spp * (bits / 8);
    unsigned long  mlen = meta ? (unsigned long)strlen(meta) + 1 : 0;
    unsigned long  nlen = nodata ? (unsigned long)strlen(nodata) + 1 : 0;
    unsigned long  at = 8 + sizeof ifd;
    unsigned long  off_bits = at, off_meta, off_nodata, off_strip;
    unsigned char  bps[16];
    unsigned char *e = ifd + 2;
    int            n = 0, i;
    FILE          *f;

    if (spp > 8) return -1;
    for (i = 0; i < spp; i++) { bps[2 * i] = (unsigned char)bits; bps[2 * i + 1] = 0; }
    at += spp > 2 ? (unsigned long)spp * 2 : 0;
    off_meta = at;   at += mlen > 4 ? mlen : 0;
    off_nodata = at; at += nlen > 4 ? nlen : 0;
    off_strip = at;

#define PUT16(p, v) ((p)[0] = (unsigned char)((v) & 255), \
                     (p)[1] = (unsigned char)(((v) >> 8) & 255))
#define PUT32(p, v) (PUT16(p, (v) & 0xffff), PUT16((p) + 2, (v) >> 16))
#define TAG(tag, type, count, value) \
    (PUT16(e, tag), PUT16(e + 2, type), PUT32(e + 4, (unsigned long)(count)), \
     PUT32(e + 8, (unsigned long)(value)), e += 12, n++)

    memset(ifd, 0, sizeof ifd);
    TAG(256, 4, 1, w);
    TAG(257, 4, 1, h);
    if (spp > 2) TAG(258, 3, spp, off_bits);
    else         TAG(258, 3, spp, (unsigned long)bits | ((unsigned long)bits << 16));
    TAG(259, 3, 1, 1);
    TAG(262, 3, 1, spp >= 3 ? 2 : 1);
    TAG(273, 4, 1, off_strip);
    TAG(277, 3, 1, spp);
    TAG(278, 4, 1, h);
    TAG(279, 4, 1, nbytes);
    TAG(284, 3, 1, 1);
    if (meta) {
        if (mlen > 4) TAG(42112, 2, mlen, off_meta);
        else { TAG(42112, 2, mlen, 0); memcpy(e - 4, meta, mlen); }
    }
    if (nodata) {
        if (nlen > 4) TAG(42113, 2, nlen, off_nodata);
        else { TAG(42113, 2, nlen, 0); memcpy(e - 4, nodata, nlen); }
    }
    PUT16(ifd, n);
#undef TAG
#undef PUT32
#undef PUT16

    f = fopen(path, "wb");
    if (!f) return -1;
    fwrite(hdr, 1, sizeof hdr, f);
    fwrite(ifd, 1, sizeof ifd, f);
    if (spp > 2) fwrite(bps, 1, (size_t)spp * 2, f);
    if (mlen > 4) fwrite(meta, 1, mlen, f);
    if (nlen > 4) fwrite(nodata, 1, nlen, f);
    fwrite(px, 1, nbytes, f);
    return fclose(f) == 0 ? 0 : -1;
}

/* A stored number is not always the value.
 *
 * Satellite bands keep reflectance as a sixteen-bit count and say beside it
 * what the count means -- Sentinel-2 is stored x 0.0001 - 0.1, Landsat
 * x 0.0000275 - 0.2 -- and gdal_translate writes the same pair into
 * anything it makes from netCDF or HDF.  GDAL keeps it in tag 42112.  geotty
 * showed the count, so a readout taken beside another program's disagreed
 * by four orders of magnitude and nothing said why.
 *
 * The order is the part to get wrong.  Nodata is written in the stored
 * units, so it is tested first: Sentinel's nodata is 0 and its offset is
 * -0.1, which makes a stored 1000 a real reflectance of exactly zero.
 * Tested after the scale, every such pixel would be a hole. */
static void test_geotiff_scale_and_offset(void)
{
    static const char META[] =
        "<GDALMetadata>\n"
        "  <Item name=\"OVR_RESAMPLING_ALG\">AVERAGE</Item>\n"
        "  <Item name=\"OFFSET\" sample=\"0\" role=\"offset\">-0.1</Item>\n"
        "  <Item name=\"SCALE\" sample=\"0\" role=\"scale\">0.0001</Item>\n"
        "  <Item name=\"SCALE\" sample=\"1\" role=\"scale\">2</Item>\n"
        "</GDALMetadata>\n";
    /* Four pixels of two bands: a hole, a reflectance of exactly zero, an
       ordinary value, and one whose second band is the nodata number. */
    static const unsigned short V[4][2] = {
        { 0, 5 }, { 1000, 6 }, { 2568, 7 }, { 4000, 0 }
    };
    unsigned char px[2 * 2 * 2 * 2];
    char    err[256] = {0};
    gty_raster *r;
    float  *tile;
    int     i, k;

    gty_test_group("a geotiff's scale and offset");

    for (i = 0; i < 4; i++)
        for (k = 0; k < 2; k++) {
            px[(i * 2 + k) * 2]     = (unsigned char)(V[i][k] & 255);
            px[(i * 2 + k) * 2 + 1] = (unsigned char)(V[i][k] >> 8);
        }

    CHECK(fixture_plain_tiff(TMP_TIFF, 2, 2, 2, 16, px, META, "0") == 0);
    r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
    CHECK(r != NULL);
    if (!r) { printf("  (%s)\n", err); gty_file_remove(TMP_TIFF); return; }
    tile = malloc((size_t)r->tile_w * r->tile_h * sizeof *tile);

    CHECK(r->scaled);
    CHECK_NEAR(r->scale, 0.0001, 0.0);
    CHECK_NEAR(r->offset, -0.1, 0.0);
    /* Still what the file wrote, for :info to show. */
    CHECK(r->has_nodata);
    CHECK_NEAR(r->nodata, 0.0, 0.0);

    CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) == 0);
    CHECK(isnan(tile[0]));                              /* stored 0: a hole */
    CHECK_NEAR(tile[1], 0.0, 1e-7);                     /* stored 1000      */
    CHECK(!gty_raster_is_nodata(r, tile[1]));            /* and it is data   */
    CHECK_NEAR(tile[r->tile_w], 0.1568, 1e-6);          /* stored 2568      */
    CHECK_NEAR(tile[r->tile_w + 1], 0.3, 1e-6);

    /* The second band has a scale of its own and no offset. */
    CHECK(gty_raster_select_band(r, 1) == 0);
    CHECK(r->scaled);
    CHECK_NEAR(r->scale, 2.0, 0.0);
    CHECK_NEAR(r->offset, 0.0, 0.0);
    CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) == 0);
    CHECK_NEAR(tile[0], 10.0, 0.0);
    CHECK_NEAR(tile[r->tile_w], 14.0, 0.0);
    CHECK(isnan(tile[r->tile_w + 1]));
    /* And back: the first band's pair returns with it. */
    CHECK(gty_raster_select_band(r, 0) == 0);
    CHECK_NEAR(r->scale, 0.0001, 0.0);
    r->ops->close(r);

    /* No such tag, and the file is read as it always was -- including a
       stored value equal to the nodata being a hole. */
    CHECK(fixture_plain_tiff(TMP_TIFF, 2, 2, 2, 16, px, NULL, "0") == 0);
    r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
    CHECK(r != NULL);
    if (r) {
        CHECK(!r->scaled);
        CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) == 0);
        CHECK(gty_raster_is_nodata(r, tile[0]));
        CHECK_NEAR(tile[1], 1000.0, 0.0);
        r->ops->close(r);
    }

    /* A scale that is not a number, and a scale of zero, are no scale.
       Zero would flatten the band to its offset and say nothing. */
    {
        static const char *const BAD[] = {
            "<GDALMetadata><Item name=\"SCALE\" sample=\"0\" "
            "role=\"scale\">soon</Item></GDALMetadata>",
            "<GDALMetadata><Item name=\"SCALE\" sample=\"0\" "
            "role=\"scale\">0</Item></GDALMetadata>",
            "<GDALMetadata><Item name=\"SCALE\" sample=\"99\" "
            "role=\"scale\">3</Item></GDALMetadata>",
            "<GDALMetadata><Item name=\"SCALE\" sample=\"0\" "
            "role=\"scale\"",
        };

        for (i = 0; i < 4; i++) {
            CHECK(fixture_plain_tiff(TMP_TIFF, 2, 2, 2, 16, px, BAD[i],
                                     "0") == 0);
            r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
            CHECK(r != NULL);
            if (!r) continue;
            CHECK(!r->scaled);
            CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) == 0);
            CHECK_NEAR(tile[1], 1000.0, 0.0);
            r->ops->close(r);
        }
    }

    free(tile);
    gty_file_remove(TMP_TIFF);
}

/* A second directory on the end of a plain one-band byte TIFF: an overview
   `w` by `h`, every sample `value`.  The first directory's link is patched
   to point at it.  Returns 0 or -1. */
static int append_overview(const char *path, int w, int h, int value)
{
    unsigned char  ifd[2 + 12 * 9 + 4];
    unsigned char *e = ifd + 2;
    unsigned char  link[4];
    unsigned char *px;
    long           end, first_link = 8 + 2 + 12 * 10;
    int            n = 0;
    FILE          *f = fopen(path, "r+b");

    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    end = ftell(f);
    if (end & 1) { fputc(0, f); end++; }

#define PUT16(p, v) ((p)[0] = (unsigned char)((v) & 255), \
                     (p)[1] = (unsigned char)(((v) >> 8) & 255))
#define PUT32(p, v) (PUT16(p, (v) & 0xffff), PUT16((p) + 2, (v) >> 16))
#define TAG(tag, type, count, value) \
    (PUT16(e, tag), PUT16(e + 2, type), PUT32(e + 4, (unsigned long)(count)), \
     PUT32(e + 8, (unsigned long)(value)), e += 12, n++)
    memset(ifd, 0, sizeof ifd);
    TAG(254, 4, 1, 1);
    TAG(256, 4, 1, w);
    TAG(257, 4, 1, h);
    TAG(258, 3, 1, 8);
    TAG(259, 3, 1, 1);
    TAG(273, 4, 1, (unsigned long)end + sizeof ifd);
    TAG(277, 3, 1, 1);
    TAG(278, 4, 1, h);
    TAG(279, 4, 1, (unsigned long)w * h);
    PUT16(ifd, n);
    PUT32(link, (unsigned long)end);
#undef TAG
#undef PUT32
#undef PUT16

    px = malloc((size_t)w * h);
    if (!px) { fclose(f); return -1; }
    memset(px, value, (size_t)w * h);
    fwrite(ifd, 1, sizeof ifd, f);
    fwrite(px, 1, (size_t)w * h, f);
    free(px);
    fseek(f, first_link, SEEK_SET);
    fwrite(link, 1, 4, f);
    return fclose(f) == 0 ? 0 : -1;
}

/* An overview half the size, whichever way the half was rounded.
 *
 * An odd dimension has two halves.  geotty derives the larger, 5 -> 3, and so
 * did every writer it had met; GDAL's COG driver writes the smaller, 5 -> 2,
 * and a 2024 NAIP photograph written that way kept two of its six levels
 * here and took 24 seconds to draw whole.  Nothing in this suite had an
 * overview with an odd parent at all, which is how the rule went untested
 * in either direction.
 *
 * Short by one is used, with the column that is not there read as missing.
 * Long by one is not: nothing writes it. */
static void test_geotiff_overview_rounding(void)
{
    static const struct { int w, h, levels; const char *why; } CASES[] = {
        { 3, 3, 2, "rounded up, as geotty derives it" },
        { 2, 2, 2, "rounded down, as a COG has it" },
        { 3, 2, 2, "one each way" },
        { 4, 4, 1, "longer than half: not this file's overview" },
        { 3, 4, 1, "taller than half, and only taller" },
        { 1, 1, 1, "a quarter: not the next level" },
    };
    unsigned char px[25];
    char   err[256] = {0};
    size_t i;

    gty_test_group("an overview half the size, rounded either way");
    memset(px, 7, sizeof px);

    for (i = 0; i < sizeof CASES / sizeof *CASES; i++) {
        gty_raster *r;
        float     *tile;

        CHECK(fixture_plain_tiff(TMP_TIFF, 5, 5, 1, 8, px, NULL, NULL) == 0);
        CHECK(append_overview(TMP_TIFF, CASES[i].w, CASES[i].h, 9) == 0);
        r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
        CHECK(r != NULL);
        if (!r) { printf("  %s: %s\n", CASES[i].why, err); continue; }
        if (r->nlevels != CASES[i].levels)
            printf("  %s: %d levels\n", CASES[i].why, r->nlevels);
        CHECK(r->nlevels == CASES[i].levels);
        if (r->nlevels == 2) {
            /* Addressed as the derivation says, whatever the file holds. */
            CHECK(r->lw[1] == 3 && r->lh[1] == 3);
            tile = malloc((size_t)r->tile_w * r->tile_h * sizeof *tile);
            CHECK(gty_raster_read_tile(r, 1, 0, 0, tile) == 0);
            CHECK(tile[0] == 9.0f);
            CHECK(tile[r->tile_w + 1] == 9.0f);
            /* The third column and row: there when the file has them, and
               missing -- not zero, not a repeat -- when it does not. */
            if (CASES[i].w == 3) CHECK(tile[2] == 9.0f);
            else                 CHECK(isnan(tile[2]));
            if (CASES[i].h == 3) CHECK(tile[2 * r->tile_w] == 9.0f);
            else                 CHECK(isnan(tile[2 * r->tile_w]));
            free(tile);
        }
        r->ops->close(r);
    }
    gty_file_remove(TMP_TIFF);
}

int fixture_two_band_tiff(const char *path)
{
    twriter  w;
    img_opts o;
    gty_file *f;
    int      ok;

    memset(&w, 0, sizeof w);
    memset(&o, 0, sizeof o);
    o.spp = 2;
    o.predictor = 1;            /* none; zero is not a value the format has */
    if (build_image(&w, &o) != 0) { free(w.b); return -1; }

    f = gty_file_create(path);
    if (!f) { free(w.b); return -1; }
    ok = gty_file_pwrite(f, w.b, w.len, 0);
    gty_file_close(f);
    free(w.b);
    return ok;
}

static void test_geotiff_one(const img_opts *o)
{
    twriter    w;
    gty_raster *r;
    char       err[256] = {0};
    float     *tile;
    int        x, y, bad = 0, holes = 0;

    memset(&w, 0, sizeof w);
    CHECK(build_image(&w, o) == 0);
    CHECK(write_file(&w) == 0);
    free(w.b);

    r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
    CHECK(r != NULL);
    if (!r) {
        printf("  (geotiff open said: %s)\n", err);
        gty_file_remove(TMP_TIFF);
        return;
    }

    CHECK(r->width == IMG_W && r->height == IMG_H);
    CHECK(r->dt == GTY_DT_F32);
    CHECK(strcmp(r->dtname, "float32") == 0);
    CHECK(r->nlevels == 1);
    CHECK(r->has_nodata);
    CHECK_NEAR(r->nodata, -9999.0, 0.0);

    /* North-up: origin at the tie point, y decreasing down the image. */
    CHECK_NEAR(r->gt.a[0], o->geokeys == 2 ? 499987.5 : 500000.0, 1e-9);
    CHECK_NEAR(r->gt.a[1], 25.0, 1e-12);
    CHECK_NEAR(r->gt.a[2], 0.0, 0.0);
    CHECK_NEAR(r->gt.a[3], o->geokeys == 2 ? 6940012.5 : 6940000.0, 1e-9);
    CHECK_NEAR(r->gt.a[4], 0.0, 0.0);
    CHECK_NEAR(r->gt.a[5], -25.0, 1e-12);

    tile = malloc((size_t)r->tile_w * r->tile_h * sizeof *tile);
    CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) == 0);

    /* One 256x256 output tile covers this whole image, which is the point:
       the file's 32x32 blocks are gathered into whatever the model asks for,
       and the tiles that fall off the right and bottom edges are padded in
       the file and must arrive as missing rather than as padding. */
    for (y = 0; y < r->tile_h; y++) {
        for (x = 0; x < r->tile_w; x++) {
            float got = tile[y * r->tile_w + x];

            if (x >= IMG_W || y >= IMG_H) {
                if (!isnan(got)) bad++;
                continue;
            }
            if (img_value(x, y) == NODATA) {
                holes++;
                if (!gty_raster_is_nodata(r, got)) bad++;
                continue;
            }
            if (got != img_value_b(x, y, r->band)) bad++;
        }
    }
    if (bad) printf("  (msb %d deflate %d pred %d spp %d gk %d strips %d:"
                    " %d bad)\n",
                    o->msb, o->deflate, o->predictor, o->spp, o->geokeys,
                    o->strips, bad);
    CHECK(bad == 0);
    CHECK(holes == 16 * 16);

    /* A projection that no EPSG code describes, read out of the file's own
       GeoKeys.  Every parameter is deliberately not a round number, so a
       reader that fell back to a default would be obvious. */
    if (o->geokeys) {
        CHECK(r->has_proj);
        CHECK(r->proj.kind == GTY_PROJ_AEA);
        CHECK_NEAR(r->proj.lon0, GK_LON0, 1e-12);
        CHECK_NEAR(r->proj.lat0, GK_LAT0, 1e-12);
        CHECK_NEAR(r->proj.lat1, GK_LAT1, 1e-12);
        CHECK_NEAR(r->proj.lat2, GK_LAT2, 1e-12);
        CHECK_NEAR(r->proj.x0, GK_FE, 1e-9);
        CHECK_NEAR(r->proj.y0, GK_FN, 1e-9);
        CHECK_NEAR(1.0 / r->proj.f, GK_INVF, 1e-9);
        CHECK_NEAR(r->proj.a, 6378137.0, 1e-6);
        /* And it transforms, which the parameters alone would not prove. */
        {
            double lon, lat, ex, no;
            CHECK(gty_proj_to_lonlat(&r->proj, GK_FE, GK_FN, &lon, &lat) == 0);
            CHECK(gty_proj_from_lonlat(&r->proj, lon, lat, &ex, &no) == 0);
            CHECK_NEAR(ex, GK_FE, 1e-4);
            CHECK_NEAR(no, GK_FN, 1e-4);
            /* The false origin is the origin: that point is lat0/lon0. */
            CHECK_NEAR(lon, GK_LON0, 1e-9);
            CHECK_NEAR(lat, GK_LAT0, 1e-9);
        }
    } else {
        CHECK(r->has_proj == 0);
    }

    /* A second band must be reachable and must be the other band -- a reader
       that quietly returns band 0 for every index passes nothing here. */
    CHECK(!strstr(r->detail, "ZSTD") == !o->zstd);
    CHECK(r->nbands == (o->spp > 0 ? o->spp : 1));
    if (r->nbands > 1) {
        int wrong = 0;

        CHECK(gty_raster_select_band(r, 1) == 0);
        CHECK(r->band == 1);
        CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) == 0);
        for (y = 0; y < IMG_H; y++)
            for (x = 0; x < IMG_W; x++) {
                float got = tile[y * r->tile_w + x];
                if (img_value(x, y) == NODATA) continue;
                if (got != img_value_b(x, y, 1)) wrong++;
            }
        CHECK(wrong == 0);
        CHECK(gty_raster_select_band(r, r->nbands) == -1);   /* out of range */
        CHECK(gty_raster_select_band(r, -1) == -1);
        CHECK(gty_raster_select_band(r, 0) == 0);
    } else {
        CHECK(gty_raster_select_band(r, 1) == -1);
    }

    free(tile);
    gty_raster_close(r);

    /* And the dispatcher finds it without being told what it is. */
    r = gty_raster_open(TMP_TIFF, err, sizeof err);
    CHECK(r != NULL);
    if (r) {
        double lo = 0, hi = 0;
        CHECK(r->width == IMG_W);
        /* The range has to be estimated: no TIFF records one.  Nodata must
           stay out of it, or every such file opens as one flat color. */
        CHECK(gty_raster_estimate_range(r, &lo, &hi) == 0);
        CHECK_NEAR(lo, 0.0, 1e-6);
        CHECK_NEAR(hi, img_value(IMG_W - 1, IMG_H - 1), 1e-6);
        gty_raster_close(r);
    }
    gty_file_remove(TMP_TIFF);
}

/* The same image, stored every way the reader claims to handle: both byte
   orders, raw and deflated, with and without the floating point predictor.
   Every one has to produce identical samples, which is the only claim that
   matters. */
static void test_geotiff_raster(void)
{
    static const img_opts CASES[] = {
        { 0, 0, 1, 1, 0, 0 , 0 },   /* little-endian, uncompressed           */
        { 1, 0, 1, 1, 0, 0 , 0 },   /* big-endian: samples must be swapped   */
        { 0, 1, 1, 1, 0, 0 , 0 },   /* deflated                              */
        { 0, 1, 3, 1, 0, 0 , 0 },   /* deflated, floating point predictor    */
        { 1, 1, 3, 1, 0, 0 , 0 },   /* and all three at once                 */
        { 0, 0, 1, 2, 0, 0 , 0 },   /* two bands, pixel-interleaved          */
        { 0, 1, 3, 2, 0, 0 , 0 },   /* two bands, compressed and predicted   */
        { 0, 0, 1, 1, 1, 0 , 0 },   /* a projection with no EPSG code     */
        { 1, 1, 3, 1, 1, 0 , 0 },   /* the same, big-endian and compressed */
        { 0, 0, 1, 1, 2, 0 , 0 },   /* its tie point a sample's center    */
        /* Strips.  16 into 60 leaves a last strip of 12 rows, which is the
           case a reader that assumes whole blocks reads past the end of. */
        { 0, 0, 1, 1, 0, 16 , 0 },
        { 1, 0, 1, 1, 0, 16 , 0 },  /* big-endian                          */
        { 0, 1, 3, 1, 0, 16 , 0 },  /* compressed and predicted            */
        { 0, 0, 1, 2, 0, 16 , 0 },  /* two bands                           */
        { 0, 0, 1, 1, 0, 60 , 0 },  /* one strip for the whole image       */
        /* PackBits, which is what every GeoTIFF of the USGS GeoDAWN
           airborne survey is written as.  Once tiled and once in strips of
           one row, which is how that survey stores it. */
        { 0, 0, 1, 1, 0, 0, 1 },
        { 0, 0, 1, 1, 0, 1, 1 },
        { 1, 0, 3, 2, 0, 8, 1 }, /* big-endian, predicted, two bands     */
        /* ZSTD, under each predictor and in both shapes of block.  The
           differencing one had never been through this fixture at all. */
        { 0, 0, 1, 1, 0, 0, 0, 1 },
        { 0, 0, 2, 2, 0, 0, 0, 1 },
        { 0, 0, 3, 1, 0, 16, 0, 1 },
        { 1, 0, 2, 2, 0, 16, 0, 1 },
        { 1, 0, 3, 1, 0, 0, 0, 1 },
    };
    int i;

    for (i = 0; i < (int)(sizeof CASES / sizeof CASES[0]); i++)
        test_geotiff_one(&CASES[i]);
}

/* ------------------------------------------------------- damaged files */

/* A GeoTIFF arrives from somebody else's pipeline, over somebody else's
   network, off somebody else's disk.  Every structural number in it -- how
   many directory entries, how many values a tag holds, where a tile lives,
   how big a block is -- is read from the file and used to index or allocate,
   so a reader that trusts them is one truncated download away from doing
   something unfortunate.
 *
 * This mutates a valid file at every part of its structure and requires only
 * that the reader survives: opening may succeed or fail, and reading may
 * return anything, but it may not crash, hang, or touch memory it does not
 * own.  Run under the address sanitizer, that last one is checked rather than
 * hoped for. */
static void test_geotiff_damaged(void)
{
    twriter  w;
    img_opts o;
    uint8_t *copy;
    size_t   n, k;
    int      opened = 0, refused = 0, cut_refused = 0;

    memset(&o, 0, sizeof o);
    o.spp = 1;
    o.predictor = 1;
    memset(&w, 0, sizeof w);
    CHECK(build_image(&w, &o) == 0);
    n = w.len;
    copy = malloc(n);

    /* Densely over the header and directory, where every structural number
       lives, and then sparsely through the pixel data. */
    for (k = 0; k < n; k += (k < 400 ? 1 : 997)) {
        char       err[256];
        gty_raster *r;

        memcpy(copy, w.b, n);
        copy[k] ^= 0xff;
        {
            gty_file *f = gty_file_create(TMP_TIFF);
            if (f) { gty_file_pwrite(f, copy, n, 0); gty_file_close(f); }
        }
        err[0] = 0;
        r = gty_raster_open(TMP_TIFF, err, sizeof err);
        if (!r) {
            refused++;
            CHECK(err[0] != 0);          /* a refusal has to say why */
            continue;
        }
        opened++;
        /* Whatever it decided the file was, reading has to stay inside it. */
        {
            float  *tile = malloc((size_t)r->tile_w * r->tile_h * sizeof *tile);
            int64_t ntx = gty_raster_tiles_x(r, 0);
            int64_t nty = gty_raster_tiles_y(r, 0);
            int     lv;

            if (tile) {
                for (lv = 0; lv < r->nlevels && lv < 3; lv++)
                    (void)gty_raster_read_tile(r, lv, 0, 0, tile);
                if (ntx > 0 && nty > 0)
                    (void)gty_raster_read_tile(r, 0, ntx - 1, nty - 1, tile);
                /* Out of range on purpose: the reader must clamp or refuse,
                   not index past the block table. */
                (void)gty_raster_read_tile(r, 0, ntx + 5, nty + 5, tile);
                (void)gty_raster_read_tile(r, -1, 0, 0, tile);
                (void)gty_raster_read_tile(r, r->nlevels + 3, 0, 0, tile);
                free(tile);
            }
            gty_raster_close(r);
        }
    }

    /* Truncation at every length, which is what an interrupted copy looks
       like -- and unlike a bit flip, it is a case a reader meets often.
       A cut file must never open and then report the missing bytes as
       nodata: the header and directory live at the front and survive the
       cut, so the file looks perfectly well formed, and every read past the
       end becomes NaN, and NaN draws as nodata.  That turns a fact about the
       file into a claim about the ground. */
    for (k = 0; k <= n; k += (k < 400 ? 7 : 1499)) {
        char       err[256];
        gty_raster *r;
        gty_file   *f = gty_file_create(TMP_TIFF);

        if (f) { if (k) gty_file_pwrite(f, w.b, k, 0); gty_file_close(f); }
        err[0] = 0;
        r = gty_raster_open(TMP_TIFF, err, sizeof err);
        if (r) {
            float *tile = malloc((size_t)r->tile_w * r->tile_h * sizeof *tile);
            if (tile) {
                (void)gty_raster_read_tile(r, 0, 0, 0, tile);
                free(tile);
            }
            gty_raster_close(r);
        } else if (strstr(err, "truncated")) {
            cut_refused++;
        }
    }

    /* One byte short is short, and it is the boundary the check is made of. */
    {
        char       err[256];
        gty_raster *r;
        gty_file   *f = gty_file_create(TMP_TIFF);

        if (f) { gty_file_pwrite(f, w.b, n - 1, 0); gty_file_close(f); }
        err[0] = 0;
        r = gty_raster_open(TMP_TIFF, err, sizeof err);
        CHECK(r == NULL);
        CHECK(strstr(err, "truncated") != NULL);
        /* It says the file, not just the directory: with four datasets on the
           command line, "directory 0 is truncated" names none of them. */
        CHECK(strstr(err, TMP_TIFF) != NULL);
        if (r) gty_raster_close(r);
    }

    /* And the whole file still opens, so the check is not simply refusing
       everything. */
    {
        char       err[256];
        gty_raster *r;
        gty_file   *f = gty_file_create(TMP_TIFF);

        if (f) { gty_file_pwrite(f, w.b, n, 0); gty_file_close(f); }
        err[0] = 0;
        r = gty_raster_open(TMP_TIFF, err, sizeof err);
        CHECK(r != NULL);
        if (r) gty_raster_close(r);
    }

    CHECK(cut_refused > 0);

    /* Both outcomes have to occur, or the test is measuring nothing: if
       everything were refused it would prove only that the magic number
       check works. */
    CHECK(refused > 0);
    CHECK(opened > 0);

    free(copy);
    free(w.b);
    gty_file_remove(TMP_TIFF);
}


/* What the program says when a file will not open.
 *
 * "cannot open survey.tif" tells somebody nothing they did not know.  Which
 * of the handful of reasons it is happens to be the whole content of the
 * message, so each one is checked by name. */
/* ------------------------------------------------------- what it refuses

   Every "the file says something I will not read" path in the GeoTIFF
   reader, made by building a valid image and changing one field of it.
 *
   None of these was covered until each guard was deleted in turn and the
   whole suite stayed green -- six of them, in a quarter of a million checks.
   A refusal nobody exercises is a refusal nobody knows is broken, and every
   one of these breaks quietly: a predictor left undone looks like noise,
   samples of two widths look like samples of one, and a block list one entry
   short reads whatever follows it in the file. */
/* How many tiles the image above has: four across and two down. */
#define NTX    ((IMG_W + IMG_TW - 1) / IMG_TW)
#define NTY    ((IMG_H + IMG_TH - 1) / IMG_TH)
#define NTILES (NTX * NTY)

/* A header can say anything; the arithmetic must survive it saying too
   much.  Two shapes: a BigTIFF whose side is past any survey, where the
   naive block count `(w + bw - 1) / bw` overflows int64 before a guard
   can read it, and a classic file whose modest tiles would need more
   block entries than a tag can carry, where nbx * nby is the product
   that overflows.  Both must refuse, not wrap. */
static void test_tiff_hostile_dimensions(void)
{
    gty_test_group("dimensions no survey has");

    /* BigTIFF, one directory, a side of 2^62. */
    {
        twriter    w;
        tag_spec   tags[3];
        gty_raster *r;
        char       err[256] = {0};

        memset(&w, 0, sizeof w);
        w.big = 1;
        memset(tags, 0, sizeof tags);
        tags[0].tag = GTY_TIFF_ImageWidth;
        tags[0].type = GTY_TIFF_LONG8;
        tags[0].count = 1;
        tags[0].u[0] = (uint64_t)1 << 62;
        tags[1].tag = GTY_TIFF_ImageLength;
        tags[1].type = GTY_TIFF_LONG8;
        tags[1].count = 1;
        tags[1].u[0] = 512;
        tags[2].tag = GTY_TIFF_BitsPerSample;
        tags[2].type = GTY_TIFF_SHORT;
        tags[2].count = 1;
        tags[2].u[0] = 32;
        build(&w, tags, 3, 0);
        CHECK(write_file(&w) == 0);
        free(w.b);

        r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
        if (r) { printf("  a 2^62 side opened\n"); gty_raster_close(r); }
        CHECK(r == NULL);
        /* Refused *for its dimensions*, not incidentally further down.
           Without the bound the same file still fails -- over a missing
           block table, after the arithmetic has already overflowed --
           and a test that accepted any refusal would call that caught. */
        if (!strstr(err, "4611686018427387904"))
            printf("  it said: %s\n", err);
        CHECK(strstr(err, "4611686018427387904") != NULL);
    }

    /* Classic, real 32x32 tiles, four billion columns of them. */
    {
        twriter    w;
        img_opts   o;
        gty_raster *r;
        char       err[256] = {0};

        memset(&o, 0, sizeof o);
        o.predictor = 1;
        o.spp = 1;
        memset(&w, 0, sizeof w);
        if (build_image(&w, &o) != 0) { CHECK(0); free(w.b); return; }
        CHECK(tw_patch_long(&w, GTY_TIFF_ImageWidth, 4000000000ul) == 0);
        CHECK(write_file(&w) == 0);
        free(w.b);

        r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
        if (r) {
            printf("  four billion columns opened\n");
            gty_raster_close(r);
        }
        CHECK(r == NULL);
        if (!strstr(err, "block table"))
            printf("  it said: %s\n", err);
        CHECK(strstr(err, "block table") != NULL);
    }
    remove(TMP_TIFF);
}

static void test_geotiff_refusals(void)
{
    static const struct {
        const char *why;
        int         spp;        /* the image to build */
        int         tag, k;
        unsigned    value;
        int         is_count;   /* patch how many values, not the value */
        const char *says;
    } CASE[] = {
        /* 7 stood here until JPEG was read.  A number with no name is
           still refused by its number... */
        { "an unsupported compression", 1,
          GTY_TIFF_Compression, 0, 77, 0, "compression 77 is not supported" },
        /* ... and one with a name, by the name: "50001" sends somebody to
           a search engine and "WebP" tells them what they have. */
        { "a compression that has a name", 1,
          GTY_TIFF_Compression, 0, 50001, 0, "WebP compression (50001)" },
        { "another, which is a different thing from JPEG", 1,
          GTY_TIFF_Compression, 0, 34712, 0, "JPEG 2000 compression" },
        /* JPEG itself is eight bits a sample, and a float raster claiming
           it is told so here rather than drawn as a field of nodata. */
        { "a JPEG of floats", 1,
          GTY_TIFF_Compression, 0, 7, 0, "JPEG with 32-bit samples" },
        { "a predictor nothing undoes", 1,
          GTY_TIFF_Predictor, 0, 4, 0, "predictor 4" },
        { "samples wider than a word and no whole number of them", 1,
          GTY_TIFF_BitsPerSample, 0, 40, 0, "40 bits per sample" },
        { "24-bit floating point, which nothing here writes", 1,
          GTY_TIFF_BitsPerSample, 0, 24, 0, "24-bit floating point" },
        { "samples of two different widths", 2,
          GTY_TIFF_BitsPerSample, 1, 16, 0, "differing width" },
        { "a sample format with no meaning", 1,
          GTY_TIFF_SampleFormat, 0, 4, 0, "sample format 4" },
        { "a block list shorter than the image", 1,
          GTY_TIFF_TileOffsets, 0, 0, 1, "needs" }
    };
    size_t i;

    gty_test_group("what a GeoTIFF will not be read as");

    for (i = 0; i < sizeof CASE / sizeof CASE[0]; i++) {
        twriter    w;
        img_opts   o;
        gty_raster *r;
        char       err[256] = { 0 };

        memset(&o, 0, sizeof o);
        o.predictor = 1;
        o.spp = CASE[i].spp;
        memset(&w, 0, sizeof w);
        if (build_image(&w, &o) != 0) { CHECK(0); free(w.b); continue; }

        if (CASE[i].is_count)
            CHECK(tw_patch_count(&w, CASE[i].tag,
                                 (unsigned long)(NTILES - 1)) == 0);
        else
            CHECK(tw_patch_short(&w, CASE[i].tag, CASE[i].k,
                                 CASE[i].value) == 0);

        CHECK(write_file(&w) == 0);
        free(w.b);

        r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
        if (r) {
            printf("  %s was opened anyway\n", CASE[i].why);
            gty_raster_close(r);
        }
        CHECK(r == NULL);
        if (!strstr(err, CASE[i].says))
            printf("  %s said: %s\n", CASE[i].why, err);
        CHECK(strstr(err, CASE[i].says) != NULL);
        /* And the file is named, because a script opening a hundred of them
           has to be told which one. */
        CHECK(strstr(err, TMP_TIFF) != NULL);
        gty_file_remove(TMP_TIFF);
    }
}

/* The decoder on its own, at the edges a whole file does not reach.
 *
   Real data is what put this here: thirteen GeoTIFFs of the GeoDAWN survey,
   every one of them PackBits, refused while the Geosoft grids of the same
   survey read.  Both now draw the same picture to the byte. */
static void test_packbits(void)
{
    uint8_t out[64];

    gty_test_group("PackBits");

    /* Literals: a control byte of n-1, then n bytes. */
    {
        static const uint8_t s[] = { 3, 'a', 'b', 'c', 'd' };
        CHECK(gty_packbits_decode(s, sizeof s, out, 4) == 4);
        CHECK(memcmp(out, "abcd", 4) == 0);
    }

    /* A repeat: 1-n as a signed byte, then the byte. */
    {
        static const uint8_t s[] = { 0xfa, 'z' };   /* -6 -> seven of them */
        CHECK(gty_packbits_decode(s, sizeof s, out, 7) == 7);
        CHECK(memcmp(out, "zzzzzzz", 7) == 0);
    }

    /* -128 does nothing.  Encoders do not write it and the specification
       reserves it; a decoder that read it as a run of 129 would turn a
       damaged stream into a plausible one. */
    {
        static const uint8_t s[] = { 0x80, 1, 'p', 'q' };
        CHECK(gty_packbits_decode(s, sizeof s, out, 2) == 2);
        CHECK(memcmp(out, "pq", 2) == 0);
    }

    /* Input that runs out with output still owed is a damaged stream. */
    {
        static const uint8_t s[] = { 3, 'a', 'b' };
        CHECK(gty_packbits_decode(s, sizeof s, out, 4) == -1);
        CHECK(gty_packbits_decode(s, 0, out, 1) == -1);
    }

    /* A run that overshoots what is left is clipped, not refused: encoders
       that treat each row as its own stream pad the last one. */
    {
        static const uint8_t s[] = { 0xf0, 'x' };   /* seventeen of them */
        CHECK(gty_packbits_decode(s, sizeof s, out, 4) == 4);
        CHECK(memcmp(out, "xxxx", 4) == 0);
    }

    /* Nothing owed, nothing read. */
    CHECK(gty_packbits_decode(NULL, 0, out, 0) == 0);
}

static void test_open_failures(void)
{
    char err[256];
    gty_raster *r;

    gty_test_group("why a file will not open");

    err[0] = 0;
    r = gty_raster_open("no_such_file_here.tif", err, sizeof err);
    CHECK(r == NULL);
    CHECK(strstr(err, "no such file") != NULL);

    /* A directory: every shell completes one as readily as a file, so this
       is the mistake people actually make. */
    err[0] = 0;
    r = gty_raster_open(".", err, sizeof err);
    CHECK(r == NULL);
    CHECK(strstr(err, "directory") != NULL);

    /* A reserved device name.  Windows keeps CON and NUL in every directory
       and opening one succeeds, so this used to open the console and block
       for ever waiting to read a raster out of the keyboard.  The test is
       that it returns at all; what it says is the second thing. */
    err[0] = 0;
    r = gty_raster_open("CON", err, sizeof err);
    CHECK(r == NULL);
    CHECK(strstr(err, "device") != NULL);

    err[0] = 0;
    r = gty_raster_open("NUL", err, sizeof err);
    CHECK(r == NULL);
    CHECK(strstr(err, "device") != NULL);

    /* Every message names the file, so a script opening a hundred of them
       says which one went wrong. */
    err[0] = 0;
    r = gty_raster_open("no_such_file_here.tif", err, sizeof err);
    CHECK(strstr(err, "no_such_file_here.tif") != NULL);

    /* A file that is not one of ours: what it appears to be, and what to do
       about it.  These are the files people in this line of work actually
       have on disk, and "not a raster" would send every one of them back to
       look at their command line rather than at the file. */
    {
        static const struct {
            const char *name;
            const char *head;
            size_t      n;
            const char *says;
            const char *advises;
        } CASES[] = {
            { "sniff_png.bin",  "\x89PNG\r\n\x1a\n",  8, "a PNG",
              "gdal_translate" },
            { "sniff_zip.bin",  "PK\x03\x04zzzz",       8, "zip archive",
              "unpack it first" },
            { "sniff_gz.bin",   "\x1f\x8bzzzzzz",       8, "gzip",
              "unpack it first" },
            { "sniff_html.bin", "<!DOCTYPE html>",       15, "HTML",
              NULL },
            { "sniff_exe.bin",  "MZ\x90\x00zzzz",        8, "Windows program",
              NULL },
            /* Not recognized, and not text: the bytes themselves are the
               most useful thing left to say -- and the converter is still
               worth offering, because an unknown binary may well be a format
               gdal reads and this one does not. */
            { "sniff_odd.bin",  "\x01\x02\x03\x04zzzz", 8, "starts 01 02 03 04",
              "gdal_translate" },
            /* Vector data.  geotty draws points and lines now, so a sound
               shapefile never reaches this table -- the dispatcher has
               already opened it.  What reaches it is a file that begins like
               a shapefile and does not continue like one, which is what a
               truncated download looks like, and saying so is more use than
               either "convert" or "unpack" would have been. */
            { "sniff_shp.bin",  "\x00\x00\x27\x0azzzz", 8, "shapefile",
              "arrived damaged" },
            /* Not a format: an encoding.  `>` in Windows PowerShell writes
               UTF-16LE and Excel's "Unicode Text (*.txt)" writes UTF-16
               tab-separated, so this is how a survey arrives from a
               spreadsheet by two ordinary routes -- and it used to be told
               "it starts ff fe" and offered a converter, which is the wrong
               tool for a file that is already a table.  The advice is only
               true because a UTF-8 table with a mark on the front now
               reads; before that it would have sent somebody in a circle. */
            { "sniff_u16le.bin", "\xff\xfex\0,\0y\0", 8, "UTF-16",
              "save it as UTF-8" },
            { "sniff_u16be.bin", "\xfe\xff\0x\0,\0y", 8, "UTF-16",
              "save it as UTF-8" },
            /* A TIFF behind a UTF-8 mark is not a file anybody wrote: it is
               what Windows PowerShell 5 makes of one on its way down a pipe,
               measured with gdal_translate /vsistdout/ on the left of the
               bar.  The converter just worked, so offering it again would
               send somebody round the loop; what helps is the name of the
               shell.  Both byte orders, because the mark does not care. */
            { "sniff_ps5_ii.bin", "\xef\xbb\xbfII*\0\x08\0\0\0", 11,
              "re-encoded", "PowerShell 7.4" },
            { "sniff_ps5_mm.bin", "\xef\xbb\xbfMM\0*\0\0\0\x08", 11,
              "re-encoded", "PowerShell 7.4" },
        };
        size_t i;

        for (i = 0; i < sizeof CASES / sizeof CASES[0]; i++) {
            FILE *fp = fopen(CASES[i].name, "wb");

            CHECK(fp != NULL);
            if (!fp) continue;
            fwrite(CASES[i].head, 1, CASES[i].n, fp);
            fclose(fp);

            err[0] = 0;
            r = gty_raster_open(CASES[i].name, err, sizeof err);
            CHECK(r == NULL);
            if (!strstr(err, CASES[i].says))
                printf("  %s: %s\n", CASES[i].name, err);
            CHECK(strstr(err, CASES[i].says) != NULL);
            CHECK(strstr(err, CASES[i].name) != NULL);
            if (CASES[i].advises)
                CHECK(strstr(err, CASES[i].advises) != NULL);
            else
                /* Nothing to suggest is better than a confident suggestion
                   that cannot work: gdal_translate on an executable. */
                CHECK(strstr(err, "gdal_translate") == NULL);
            gty_file_remove(CASES[i].name);
        }
    }
}

/* ------------------------------- one strip, stored as the caller says */

/* A whole little- or big-endian file of one strip, whose bytes the caller
   has already made.  `lerc` is the LercParameters pair, or NULL. */
typedef struct {
    int             w, h, spp, bits, fmt, comp, predictor, fill, msb;
    const uint64_t *lerc;
} strip_opts;

static void set_tag(tag_spec *t, int *n, int tag, int type, uint64_t v)
{
    memset(&t[*n], 0, sizeof *t);
    t[*n].tag = tag;
    t[*n].type = type;
    t[*n].count = 1;
    t[*n].u[0] = v;
    ++*n;
}

static int write_strip(const strip_opts *o, const uint8_t *px, size_t n)
{
    tag_spec tags[16];
    twriter  w;
    int      k = 0, i, at, rc;

    set_tag(tags, &k, GTY_TIFF_ImageWidth, GTY_TIFF_LONG, (uint64_t)o->w);
    set_tag(tags, &k, GTY_TIFF_ImageLength, GTY_TIFF_LONG, (uint64_t)o->h);
    set_tag(tags, &k, GTY_TIFF_BitsPerSample, GTY_TIFF_SHORT, 0);
    tags[k - 1].count = (uint64_t)o->spp;
    for (i = 0; i < o->spp; i++) tags[k - 1].u[i] = (uint64_t)o->bits;
    set_tag(tags, &k, GTY_TIFF_Compression, GTY_TIFF_SHORT, (uint64_t)o->comp);
    if (o->fill)
        set_tag(tags, &k, GTY_TIFF_FillOrder, GTY_TIFF_SHORT, (uint64_t)o->fill);
    at = k;
    set_tag(tags, &k, GTY_TIFF_StripOffsets, GTY_TIFF_LONG, 0);
    set_tag(tags, &k, GTY_TIFF_SamplesPerPixel, GTY_TIFF_SHORT, (uint64_t)o->spp);
    set_tag(tags, &k, GTY_TIFF_StripByteCounts, GTY_TIFF_LONG, n);
    if (o->predictor)
        set_tag(tags, &k, GTY_TIFF_Predictor, GTY_TIFF_SHORT,
                (uint64_t)o->predictor);
    set_tag(tags, &k, GTY_TIFF_SampleFormat, GTY_TIFF_SHORT, (uint64_t)o->fmt);
    if (o->lerc) {
        set_tag(tags, &k, GTY_TIFF_LercParameters, GTY_TIFF_LONG, o->lerc[0]);
        tags[k - 1].count = 2;
        tags[k - 1].u[1] = o->lerc[1];
    }

    memset(&w, 0, sizeof w);
    w.msb = o->msb;
    build(&w, tags, k, 0);          /* once to learn how long it is ... */
    tags[at].u[0] = w.len;
    build(&w, tags, k, 0);          /* ... and again to say so */
    tw_bytes(&w, px, n);
    rc = write_file(&w);
    free(w.b);
    return rc;
}

/* Samples that are not a whole number of bytes, and the three-byte one whose
   order the specification leaves out.  Packed here from the high end, with
   each row starting on a byte. */
static void test_geotiff_packed_samples(void)
{
    static const int BITS[] = { 1, 2, 4, 7, 12, 17, 24, 31 };
    enum { PW = 11, PH = 5 };
    size_t i;

    gty_test_group("samples of one to thirty-one bits");
    for (i = 0; i < sizeof BITS / sizeof *BITS; i++) {
        int spp;

        for (spp = 1; spp <= 2; spp++) {
            strip_opts  o = { 0 };
            uint8_t     px[PH * ((PW * 2 * 31 + 7) / 8)];
            uint32_t    want[PH][PW * 2];
            size_t      row = (size_t)(PW * spp * BITS[i] + 7) / 8;
            char        err[256] = { 0 }, name[16];
            gty_raster *r;
            float      *tile;
            int         x, y, b, bad = 0;

            memset(px, 0, sizeof px);
            for (y = 0; y < PH; y++)
                for (x = 0; x < PW * spp; x++) {
                    uint32_t v = (uint32_t)(x * 2654435761u + y * 40503u) >>
                                 (32 - BITS[i]);
                    int      at = x * BITS[i];

                    want[y][x] = v;
                    for (b = BITS[i] - 1; b >= 0; b--, at++)
                        if (v >> b & 1)
                            px[(size_t)y * row + at / 8] |=
                                (uint8_t)(0x80 >> (at % 8));
                }
            /* Two bands go in a big-endian file.  Only twenty-four bits is
               any different there, and that is low byte first. */
            o.msb = spp == 2;
            if (o.msb && BITS[i] == 24)
                for (b = 0; b < (int)row * PH; b += 3) {
                    uint8_t t = px[b];

                    px[b] = px[b + 2];
                    px[b + 2] = t;
                }
            o.w = PW;
            o.h = PH;
            o.spp = spp;
            o.bits = BITS[i];
            o.fmt = GTY_TIFF_FMT_UINT;
            o.comp = 1;
            CHECK(write_strip(&o, px, row * PH) == 0);
            r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
            CHECK(r != NULL);
            if (!r) { printf("  %d bits: %s\n", BITS[i], err); continue; }
            snprintf(name, sizeof name, "uint%d", BITS[i]);
            CHECK(strcmp(r->dtname, name) == 0);
            tile = malloc((size_t)r->tile_w * r->tile_h * sizeof *tile);
            for (b = 0; b < spp; b++) {
                CHECK(gty_raster_select_band(r, b) == 0);
                CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) == 0);
                for (y = 0; y < PH; y++)
                    for (x = 0; x < PW; x++)
                        if (tile[y * r->tile_w + x] !=
                            (float)want[y][x * spp + b])
                            bad++;
            }
            if (bad) printf("  %d bits, %d bands: %d bad\n", BITS[i], spp, bad);
            CHECK(bad == 0);
            free(tile);
            gty_raster_close(r);
        }
    }

    {   /* The ones that would have to be guessed at. */
        static const struct { int fmt, predictor, fill; const char *says; } NO[] = {
            { GTY_TIFF_FMT_INT,  0, 0, "12 bits per sample, signed" },
            { GTY_TIFF_FMT_UINT, 2, 0, "12 bits per sample, with a pred" },
            { GTY_TIFF_FMT_UINT, 0, 2, "FillOrder 2" },
        };
        static const uint8_t px[32] = { 0 };

        for (i = 0; i < sizeof NO / sizeof *NO; i++) {
            strip_opts  o = { 0 };
            char        err[256] = { 0 };
            gty_raster *r;

            o.w = o.h = 2;
            o.spp = 1;
            o.bits = 12;
            o.comp = 1;
            o.fmt = NO[i].fmt;
            o.predictor = NO[i].predictor;
            o.fill = NO[i].fill;
            CHECK(write_strip(&o, px, sizeof px) == 0);
            r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
            CHECK(r == NULL);
            if (r) gty_raster_close(r);
            CHECK(strstr(err, NO[i].says) != NULL);
        }
    }
    gty_file_remove(TMP_TIFF);
}

/* Sixteen-bit floating point, at the edges of its three kinds of number. */
static void test_geotiff_half(void)
{
    static const struct { unsigned bits; double v; } H[] = {
        { 0x3c00, 1.0 },      { 0xc000, -2.0 },     { 0x7bff, 65504.0 },
        { 0x0400, 6.103515625e-05 },                /* smallest normal   */
        { 0x0001, 5.9604644775390625e-08 },         /* smallest there is */
        { 0x83ff, -6.0975551605224609e-05 },        /* largest subnormal */
        { 0x3555, 0.333251953125 },                 { 0x0000, 0.0 },
    };
    enum { N = sizeof H / sizeof *H };
    int msb;

    gty_test_group("sixteen-bit floating point");
    for (msb = 0; msb < 2; msb++) {
        strip_opts  o = { 0 };
        uint8_t     px[(N + 2) * 2];
        char        err[256] = { 0 };
        gty_raster *r;
        float      *tile;
        int         i;

        for (i = 0; i < N + 2; i++) {
            unsigned v = i < N ? H[i].bits : i == N ? 0x7c00u : 0x7e00u;

            px[2 * i + msb] = (uint8_t)v;
            px[2 * i + !msb] = (uint8_t)(v >> 8);
        }
        o.w = N + 2;
        o.h = 1;
        o.spp = 1;
        o.bits = 16;
        o.comp = 1;
        o.msb = msb;
        o.fmt = GTY_TIFF_FMT_FLOAT;
        CHECK(write_strip(&o, px, sizeof px) == 0);
        r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
        CHECK(r != NULL);
        if (!r) { printf("  %s\n", err); continue; }
        tile = malloc((size_t)r->tile_w * r->tile_h * sizeof *tile);
        CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) == 0);
        for (i = 0; i < N; i++) CHECK(tile[i] == (float)H[i].v);
        CHECK(isinf(tile[N]) && tile[N] > 0);
        CHECK(isnan(tile[N + 1]));
        free(tile);
        gty_raster_close(r);
    }
    gty_file_remove(TMP_TIFF);
}

/* LERC in a TIFF: alone, inside a zlib stream and inside a ZSTD one, which
   the second LercParameters value says. */
static void test_geotiff_lerc(void)
{
    static const uint64_t PAR[] = { 0, 1, 2 };
    uint8_t     packed[2048];
    strip_opts  o = { 0 };
    gty_raster *r;
    float      *tile;
    char        err[256] = { 0 };
    size_t      i;

    gty_test_group("a geotiff in LERC");
    o.w = 30;
    o.h = 26;
    o.spp = 1;
    o.bits = 32;
    o.fmt = GTY_TIFF_FMT_FLOAT;
    o.comp = 34887;
    /* libtiff ignores a predictor on LERC, and so does this. */
    o.predictor = 3;
    for (i = 0; i < 3; i++) {
        uint64_t par[2] = { 4, 0 };
        size_t   n = sizeof LE_FLOAT;
        int      x, y, bad = 0;

        par[1] = PAR[i];
        o.lerc = par;
        if (i == 0) memcpy(packed, LE_FLOAT, n);
        else n = i == 1 ? zlib_store(packed, LE_FLOAT, n)
                        : zstd_store(packed, LE_FLOAT, n);
        CHECK(write_strip(&o, packed, n) == 0);
        r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
        CHECK(r != NULL);
        if (!r) { printf("  %s\n", err); continue; }
        CHECK(strstr(r->detail, i == 0 ? "LERC" : i == 1 ? "LERC, deflate"
                                                       : "LERC, ZSTD") != NULL);
        tile = malloc((size_t)r->tile_w * r->tile_h * sizeof *tile);
        CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) == 0);
        for (y = 0; y < 26; y++)
            for (x = 0; x < 30; x++) {
                float v = tile[y * r->tile_w + x];

                if ((x + y / 3) % 7 < 2) bad += !isnan(v);
                else bad += !(fabs(v - (x * x + 3 * y * y) / 40 % 100) < 0.0101);
            }
        CHECK(bad == 0);
        free(tile);
        gty_raster_close(r);
    }

    {   /* A codec version and a second stage nobody here reads, and a sample
           type LERC does not have. */
        uint64_t par[2] = { 6, 0 };

        o.lerc = par;
        for (i = 0; i < 3; i++) {
            if (i == 1) { par[0] = 4; par[1] = 3; }
            if (i == 2) { par[1] = 0; o.bits = 16; }
            CHECK(write_strip(&o, LE_FLOAT, sizeof LE_FLOAT) == 0);
            err[0] = 0;
            r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
            CHECK(r == NULL);
            if (r) gty_raster_close(r);
            CHECK(strstr(err, "LERC") != NULL);
        }
    }
    gty_file_remove(TMP_TIFF);
}

/* A strip whose offset is zero was never written.  Offset zero is also
   where the header is, and an uncompressed one was read from there. */
static void test_geotiff_sparse(void)
{
    static const uint8_t px[16] = { 0 };
    strip_opts  o = { 0 };
    char        err[256] = { 0 };
    twriter     w;
    gty_raster *r;
    gty_file   *f;
    float      *tile;

    gty_test_group("a block that was never written");
    o.w = o.h = 4;
    o.spp = 1;
    o.bits = 8;
    o.comp = 1;
    o.fmt = GTY_TIFF_FMT_UINT;
    CHECK(write_strip(&o, px, sizeof px) == 0);
    /* Read back, the one field changed, and put again. */
    memset(&w, 0, sizeof w);
    f = gty_file_open_read(TMP_TIFF);
    w.len = w.cap = (size_t)gty_file_size(f);
    w.b = malloc(w.len);
    CHECK(gty_file_pread(f, w.b, w.len, 0) == 0);
    gty_file_close(f);
    CHECK(tw_patch_long(&w, GTY_TIFF_StripOffsets, 0) == 0);
    CHECK(write_file(&w) == 0);
    free(w.b);
    r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
    CHECK(r != NULL);
    if (r) {
        tile = malloc((size_t)r->tile_w * r->tile_h * sizeof *tile);
        CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) == 0);
        CHECK(isnan(tile[0]) && isnan(tile[3 * r->tile_w + 3]));
        free(tile);
        gty_raster_close(r);
    }
    gty_file_remove(TMP_TIFF);
}

/* A pyramid in a file of its own.  The base is 5 x 5 of sevens and the
   level that fits it 3 x 3 of nines, so a tile says which it came from. */
static void test_geotiff_overviews_beside(void)
{
    static const char *SIDE = TMP_TIFF ".ovr", *SHORT = "gty_test_tmp.ovr";
    static const struct {
        const char *what;
        int         w, h, bits, use_short, levels;
        const char *says;
    } CASES[] = {
        { "FILE.tif.ovr", 3, 3, 8, 0, 2, "overviews in .ovr" },
        { "FILE.ovr", 3, 3, 8, 1, 2, "overviews in .ovr" },
        { "of some other raster", 4, 4, 8, 0, 1, ".ovr ignored: does not fit" },
        { "of another type", 3, 3, 16, 0, 1, ".ovr ignored: does not fit" },
    };
    unsigned char px[64], low[64];
    char          err[256] = { 0 };
    gty_raster   *r;
    size_t        i;
    uint64_t      s0 = 0, t0 = 0, s1 = 0, t1 = 0;

    gty_test_group("overviews in a file beside the image");
    memset(px, 7, sizeof px);
    memset(low, 9, sizeof low);
    CHECK(fixture_plain_tiff(TMP_TIFF, 5, 5, 1, 8, px, NULL, NULL) == 0);

    /* Neither is there, and both are watched for. */
    r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
    CHECK(r != NULL);
    if (!r) { printf("  %s\n", err); return; }
    CHECK(r->nlevels == 1);
    CHECK(strstr(r->detail, ".ovr") == NULL);
    CHECK(r->nbeside == 2);
    CHECK(strcmp(r->beside[0], SIDE) == 0);
    CHECK(strcmp(r->beside[1], SHORT) == 0);
    CHECK(gty_raster_stamp(r, &s0, &t0) == 0);
    CHECK(fixture_plain_tiff(SIDE, 3, 3, 1, 8, low, NULL, NULL) == 0);
    CHECK(gty_raster_stamp(r, &s1, &t1) == 0);
    CHECK(s0 != s1 || t0 != t1);
    gty_raster_close(r);
    gty_file_remove(SIDE);

    for (i = 0; i < sizeof CASES / sizeof *CASES; i++) {
        const char *side = CASES[i].use_short ? SHORT : SIDE;

        CHECK(fixture_plain_tiff(side, CASES[i].w, CASES[i].h, 1,
                                 CASES[i].bits, low, NULL, NULL) == 0);
        r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
        CHECK(r != NULL);
        if (r) {
            float *tile = malloc((size_t)r->tile_w * r->tile_h * sizeof *tile);

            if (r->nlevels != CASES[i].levels || !strstr(r->detail, CASES[i].says))
                printf("  %s: %d levels, %s\n", CASES[i].what, r->nlevels,
                       r->detail);
            CHECK(r->nlevels == CASES[i].levels);
            CHECK(strstr(r->detail, CASES[i].says) != NULL);
            CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) == 0);
            CHECK(tile[0] == 7.0f);
            if (r->nlevels == 2) {
                CHECK(r->lw[1] == 3 && r->lh[1] == 3);
                CHECK(gty_raster_read_tile(r, 1, 0, 0, tile) == 0);
                CHECK(tile[0] == 9.0f && tile[2 * r->tile_w + 2] == 9.0f);
            }
            free(tile);
            gty_raster_close(r);
        }
        gty_file_remove(side);
    }

    /* Of the right shape and written before the image was: used, since a
       copy made in the wrong order looks the same, and said. */
    CHECK(fixture_plain_tiff(SIDE, 3, 3, 1, 8, low, NULL, NULL) == 0);
    CHECK(gty_file_stamp(SIDE, &s0, &t0) == 0);
    for (i = 0, t1 = 0; i < 10000 && t1 <= t0; i++) {
        /* The clock files are stamped by moves in steps, so how many times
           round is not the same twice, and no check is counted here. */
        if (fixture_plain_tiff(TMP_TIFF, 5, 5, 1, 8, px, NULL, NULL) != 0 ||
            gty_file_stamp(TMP_TIFF, &s1, &t1) != 0)
            break;
    }
    CHECK(t1 > t0);
    r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
    CHECK(r != NULL);
    if (r) {
        CHECK(r->nlevels == 2);
        CHECK(strstr(r->detail, "overviews in .ovr, older") != NULL);
        gty_raster_close(r);
    }
    gty_file_remove(SIDE);

    /* Something by that name that is not a TIFF at all. */
    {
        gty_file *f = gty_file_create(SIDE);

        CHECK(f != NULL && gty_file_pwrite(f, "x", 1, 0) == 0);
        gty_file_close(f);
        r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
        CHECK(r != NULL);
        if (r) {
            CHECK(r->nlevels == 1);
            CHECK(strstr(r->detail, ".ovr ignored: not a TIFF") != NULL);
            gty_raster_close(r);
        }
        gty_file_remove(SIDE);
    }

    /* One inside wins over one outside, being the one that belongs. */
    CHECK(append_overview(TMP_TIFF, 3, 3, 8) == 0);
    CHECK(fixture_plain_tiff(SIDE, 3, 3, 1, 8, low, NULL, NULL) == 0);
    r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
    CHECK(r != NULL);
    if (r) {
        float *tile = malloc((size_t)r->tile_w * r->tile_h * sizeof *tile);

        CHECK(r->nlevels == 2);
        CHECK(gty_raster_read_tile(r, 1, 0, 0, tile) == 0);
        CHECK(tile[0] == 8.0f);
        CHECK(strstr(r->detail, ".ovr") == NULL);
        free(tile);
        gty_raster_close(r);
    }

    /* And an .ovr opened by name does not find itself. */
    r = gty_geotiff_open(SIDE, err, sizeof err);
    CHECK(r != NULL);
    if (r) {
        CHECK(r->nbeside == 1);
        CHECK(strcmp(r->beside[0], SIDE) != 0);
        gty_raster_close(r);
    }
    gty_file_remove(SIDE);
    gty_file_remove(TMP_TIFF);
}

/* What the file said about itself, by key, or "" for nothing. */
static const char *said(const gty_raster *r, const char *key)
{
    int i;

    for (i = 0; i < gty_meta_count(r->meta); i++)
        if (strcmp(gty_meta_key(r->meta, i), key) == 0)
            return gty_meta_value(r->meta, i);
    return "";
}

static int unit_is(const gty_raster *r, int band, const char *want)
{
    const char *u = gty_meta_unit_of(r->meta, band);

    return want ? u && strcmp(u, want) == 0 : u == NULL;
}

/* A two-by-two raster of bytes with whatever tags the caller wants beside the
   ones it needs.  Tags in order, values little-endian and out of line past
   four bytes, as the format has it. */
typedef struct { int tag, type, count; const void *data; int size; } word_tag;

static void le_put(unsigned char *p, unsigned v, int n)
{
    int i;

    for (i = 0; i < n; i++) p[i] = (unsigned char)(v >> (8 * i));
}

static gty_raster *with_tags(int photometric, int spp, const word_tag *x, int nx)
{
    static unsigned char f[16384];
    unsigned char *e = f + 10;
    unsigned       at = 1024, base[10], tags = 0;
    int            i, k = 0;
    char           err[256] = { 0 };
    gty_raster    *r;
    FILE          *o;
    static const int T[10] = { 256, 257, 258, 259, 262, 273, 277, 278, 279, 284 };

    memset(f, 0, sizeof f);
    memcpy(f, "II*\0\10\0\0\0", 8);
    base[0] = base[1] = base[7] = 2;
    base[2] = 512;                      /* the depths, out of line */
    base[3] = base[9] = 1;
    base[4] = (unsigned)photometric;
    base[5] = 600;
    base[6] = (unsigned)spp;
    base[8] = 4u * (unsigned)spp;
    for (i = 0; i < 8; i++) le_put(f + 512 + 2 * i, 8, 2);
    for (i = 0; i < 10 || k < nx; tags++, e += 12) {
        if (k < nx && (i == 10 || x[k].tag < T[i])) {
            le_put(e, (unsigned)x[k].tag, 2);
            le_put(e + 2, (unsigned)x[k].type, 2);
            le_put(e + 4, (unsigned)x[k].count, 4);
            if (x[k].size <= 4) memcpy(e + 8, x[k].data, (size_t)x[k].size);
            else {
                le_put(e + 8, at, 4);
                memcpy(f + at, x[k].data, (size_t)x[k].size);
                at += (unsigned)x[k].size + (x[k].size & 1);
            }
            k++;
            continue;
        }
        le_put(e, (unsigned)T[i], 2);
        le_put(e + 2, T[i] == 258 ? 3 : 4, 2);
        le_put(e + 4, T[i] == 258 ? (unsigned)spp : 1, 4);
        le_put(e + 8, T[i] == 258 && spp <= 2 ? 0x80008u : base[i], 4);
        i++;
    }
    le_put(f + 8, tags, 2);
    o = fopen(TMP_TIFF, "wb");
    if (!o) { CHECK(0); return NULL; }
    fwrite(f, 1, at, o);
    fclose(o);
    r = gty_geotiff_open(TMP_TIFF, err, sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); }
    gty_file_remove(TMP_TIFF);
    return r;
}

#define TEXT_TAG(tag, s) { tag, 2, (int)sizeof s, s, (int)sizeof s }

static int band_is(gty_raster *r, int band, const char *want)
{
    const char *s = gty_raster_band_name(r, band);

    return want ? s && strcmp(s, want) == 0 : !s || !s[0];
}

static void test_geotiff_words(void)
{
    static const char ITEMS[] =
        "<GDALMetadata>"
        "<Item name=\"SURVEYED\">1968 &amp;amp; 1969</Item>"
        "<Item name=\"MEAN\" sample=\"0\">4</Item>"
        "<Item name=\"MEAN\" sample=\"1\">5</Item>"
        "<Item name=\"MEAN\" sample=\"9\">6</Item>"
        "<Item name=\"UNITTYPE\" sample=\"0\" role=\"unittype\">nT</Item>"
        "<Item name=\"DESCRIPTION\" sample=\"0\" role=\"description\">final"
        "</Item></GDALMetadata>";
    static const char XMP[] = "<x><rights>free to use</rights></x>";
    static const unsigned char DPI[8] = { 44, 1, 0, 0, 1, 0, 0, 0 };
    static const unsigned char VOID_RES[8] = { 1, 0, 0, 0, 1, 0, 0, 0 };
    static const unsigned char TURNED[2] = { 6, 0 }, INCH[2] = { 2, 0 },
                               ALPHA[4] = { 2, 0, 0, 0 };
    const word_tag WORDS[] = {
        TEXT_TAG(270, "Total field,\n 200 m lines"),
        TEXT_TAG(271, "GG"),
        { 274, 3, 1, TURNED, 2 }, { 282, 5, 1, DPI, 8 }, { 283, 5, 1, DPI, 8 },
        { 296, 3, 1, INCH, 2 },
        TEXT_TAG(305, "a program"), TEXT_TAG(306, "1998:03:04 05:06:07"),
        { 700, 1, (int)sizeof XMP - 1, XMP, (int)sizeof XMP - 1 },
        TEXT_TAG(33432, "nobody"), TEXT_TAG(42112, ITEMS)
    };
    const word_tag VOID_TAG[] = {
        { 282, 5, 1, VOID_RES, 8 }, { 338, 3, 1, ALPHA, 2 }
    };
    gty_raster *r;

    gty_test_group("a geotiff in its own words");
    r = with_tags(1, 2, WORDS, GTY_COUNT(WORDS));
    if (r) {
        CHECK(strcmp(said(r, "ImageDescription"),
                     "Total field, 200 m lines") == 0);
        CHECK(strcmp(said(r, "Make"), "GG") == 0);          /* inline */
        CHECK(strcmp(said(r, "Software"), "a program") == 0);
        CHECK(strcmp(said(r, "DateTime"), "1998:03:04 05:06:07") == 0);
        CHECK(strcmp(said(r, "Copyright"), "nobody") == 0);
        CHECK(strcmp(said(r, "Orientation"), "6, and drawn as stored") == 0);
        CHECK(strcmp(said(r, "XResolution"), "300") == 0);
        CHECK(strcmp(said(r, "ResolutionUnit"), "inch") == 0);
        CHECK(!said(r, "XMP")[0]);
        CHECK(strcmp(said(r, "SURVEYED"), "1968 & 1969") == 0);
        /* Filed under a name that the tag only gives further down. */
        CHECK(strcmp(said(r, "final/MEAN"), "4") == 0);
        CHECK(strcmp(said(r, "band 2/MEAN"), "5") == 0);
        CHECK(!said(r, "band 10/MEAN")[0]);
        CHECK(!said(r, "PhotometricInterpretation")[0]);
        CHECK(band_is(r, 0, "final") && band_is(r, 1, NULL));
        CHECK(unit_is(r, 0, "nT") && unit_is(r, 1, NULL));
        {
            int i, found = 0;

            for (i = 0; i < gty_meta_count(r->meta); i++)
                found += strcmp(gty_meta_value(r->meta, i), "free to use") == 0;
            CHECK(found == 1);
        }
        gty_raster_close(r);
    }

    r = with_tags(2, 4, VOID_TAG, 2);
    if (r) {
        CHECK(band_is(r, 0, "red") && band_is(r, 1, "green") &&
              band_is(r, 2, "blue") && band_is(r, 3, "alpha"));
        CHECK(!said(r, "XResolution")[0]);      /* one, per nothing */
        CHECK(strcmp(said(r, "PhotometricInterpretation"), "RGB") == 0);
        gty_raster_close(r);
    }
    r = with_tags(1, 2, VOID_TAG, 2);
    if (r) {
        CHECK(band_is(r, 0, "gray") && band_is(r, 1, "alpha"));
        gty_raster_close(r);
    }
}

/* GeoKeys: the citations, by the keys that index them; what the heights are
   measured from; and a system spelled out in a citation. */
static void test_geotiff_citations(void)
{
    static const char ASCII[] =
        "A grid|ESRI PE String = PROJCS[\"Mine\",GEOGCS[\"GCS_WGS_1984\","
        "DATUM[\"D_WGS_1984\",SPHEROID[\"WGS_1984\",6378137.0,298.257223563]],"
        "PRIMEM[\"Greenwich\",0.0],UNIT[\"Degree\",0.0174532925199433]],"
        "PROJECTION[\"Transverse_Mercator\"],PARAMETER[\"False_Easting\",500000.0],"
        "PARAMETER[\"False_Northing\",0.0],PARAMETER[\"Central_Meridian\",-116.0],"
        "PARAMETER[\"Scale_Factor\",0.9996],PARAMETER[\"Latitude_Of_Origin\",0.0],"
        "UNIT[\"Meter\",1.0]]|";
    unsigned char keys[4 * 2 * 7];
    unsigned      k[] = {
        1, 1, 0, 6,      1024, 0, 1, 1,   1025, 0, 1, 2,
        1026, 34737, 7, 0,   3073, 34737, sizeof ASCII - 8, 7,
        4096, 0, 1, 5703,    4099, 0, 1, 9003
    };
    word_tag      t[4];
    gty_raster   *r;
    int           i;

    gty_test_group("a geotiff's citations");
    for (i = 0; i < GTY_COUNT(k); i++) le_put(keys + 2 * i, k[i], 2);
    t[0] = (word_tag){ 34735, 3, GTY_COUNT(k), keys, (int)sizeof keys };
    t[1] = (word_tag)TEXT_TAG(34737, ASCII);
    r = with_tags(1, 1, t, 2);
    if (r) {
        double lon = 0, lat = 0;

        CHECK(strcmp(said(r, "AREA_OR_POINT"), "Point") == 0);
        CHECK(strcmp(said(r, "GTCitationGeoKey"), "A grid") == 0);
        CHECK(strncmp(said(r, "PCSCitationGeoKey"), "ESRI PE", 7) == 0);
        CHECK(strcmp(said(r, "VerticalCSTypeGeoKey"), "EPSG:5703") == 0);
        CHECK(strcmp(said(r, "VerticalUnitsGeoKey"),
                     "EPSG:9003, US survey feet") == 0);
        CHECK(unit_is(r, 0, NULL));             /* heights, not the samples */
        CHECK(r->has_proj);
        gty_proj_to_lonlat(&r->proj, 500000, 0, &lon, &lat);
        CHECK_NEAR(lon, -116.0, 1e-9);
        CHECK(r->crs[0] != 0);
        gty_raster_close(r);
    }

    /* A citation past the end of the text it indexes is not read. */
    le_put(keys + 2 * 15, 60000, 2);
    le_put(keys + 2 * 14, 60000, 2);
    r = with_tags(1, 1, t, 2);
    if (r) {
        CHECK(!said(r, "GTCitationGeoKey")[0]);
        CHECK(said(r, "PCSCitationGeoKey")[0]);
        gty_raster_close(r);
    }
}

void gty_tests_tiff(void)
{
    test_geotiff_words();
    test_geotiff_citations();
    test_open_failures();
    gty_test_group("tiff container");
    test_tiff_shapes();
    test_tiff_inline_boundary();
    test_tiff_chain();
    test_tiff_refuses_nonsense();
    test_geotiff_raster();
    test_packbits();
    test_geotiff_refusals();
    test_tiff_hostile_dimensions();
    test_geotiff_damaged();
    test_geotiff_scale_and_offset();
    test_geotiff_overview_rounding();
    test_geotiff_overviews_beside();
    test_geotiff_packed_samples();
    test_geotiff_half();
    test_geotiff_lerc();
    test_geotiff_sparse();
}
