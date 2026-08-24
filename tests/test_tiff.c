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

#include "data/tiff.h"
#include "platform/platform.h"

#define TMP_TIFF "scintilla_test_tmp.tif"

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
    case SC_TIFF_BYTE: case SC_TIFF_ASCII: return 1;
    case SC_TIFF_SHORT:                    return 2;
    case SC_TIFF_LONG: case SC_TIFF_FLOAT: return 4;
    default:                               return 8;
    }
}

/* Encodes one value of `type` at the current position. */
static void tw_value(twriter *w, const tag_spec *t, int i)
{
    if (t->use_double) {
        if (t->type == SC_TIFF_DOUBLE) {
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
    sc_file *f = sc_file_create(TMP_TIFF);
    int ok;

    if (!f) return -1;
    ok = sc_file_pwrite(f, w->b, w->len, 0);
    sc_file_close(f);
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
        sc_tiff *t;
        const sc_tiff_dir *d;
        char err[256] = {0};
        uint64_t u[4];
        double dv[6];

        memset(&w, 0, sizeof w);
        w.big = BIG[k];
        w.msb = MSB[k];
        memset(tags, 0, sizeof tags);

        tags[0].tag = SC_TIFF_ImageWidth;
        tags[0].type = SC_TIFF_LONG;
        tags[0].count = 1;
        tags[0].u[0] = 1024;

        tags[1].tag = SC_TIFF_ImageLength;
        tags[1].type = SC_TIFF_SHORT;      /* small enough for a SHORT */
        tags[1].count = 1;
        tags[1].u[0] = 768;

        tags[2].tag = SC_TIFF_BitsPerSample;
        tags[2].type = SC_TIFF_SHORT;
        tags[2].count = 1;
        tags[2].u[0] = 32;

        /* Four LONGs: inline in BigTIFF only if they fit, which they do not,
           so this exercises the out-of-line path in every shape. */
        tags[3].tag = SC_TIFF_TileOffsets;
        tags[3].type = SC_TIFF_LONG;
        tags[3].count = 4;
        tags[3].u[0] = 100; tags[3].u[1] = 200;
        tags[3].u[2] = 300; tags[3].u[3] = 400;

        /* Six doubles: always out of line. */
        tags[4].tag = SC_TIFF_ModelTiepoint;
        tags[4].type = SC_TIFF_DOUBLE;
        tags[4].count = 6;
        tags[4].use_double = 1;
        tags[4].d[0] = 0.0;   tags[4].d[1] = 0.0;      tags[4].d[2] = 0.0;
        tags[4].d[3] = 500000.5; tags[4].d[4] = 6940000.25; tags[4].d[5] = 0.0;

        tags[5].tag = SC_TIFF_GdalNodata;
        tags[5].type = SC_TIFF_ASCII;
        tags[5].count = 6;
        tags[5].u[0] = '-'; tags[5].u[1] = '9'; tags[5].u[2] = '9';
        tags[5].u[3] = '9'; tags[5].u[4] = '9'; tags[5].u[5] = 0;

        build(&w, tags, 6, 0);
        CHECK(write_file(&w) == 0);
        free(w.b);

        t = sc_tiff_open(TMP_TIFF, err, sizeof err);
        CHECK(t != NULL);
        if (!t) continue;

        CHECK(sc_tiff_is_bigtiff(t) == w.big);
        CHECK(sc_tiff_ndirs(t) == 1);
        d = sc_tiff_dir_at(t, 0);
        CHECK(d != NULL && d->n == 6);

        CHECK(sc_tiff_uint(t, d, SC_TIFF_ImageWidth, &u[0]) == 0);
        CHECK(u[0] == 1024);
        CHECK(sc_tiff_uint(t, d, SC_TIFF_ImageLength, &u[0]) == 0);
        CHECK(u[0] == 768);

        /* A width stored as SHORT and one stored as LONG are the same
           number to a caller: the type is the writer's business. */
        CHECK(sc_tiff_double(t, d, SC_TIFF_ImageLength, &dv[0]) == 0);
        CHECK_NEAR(dv[0], 768.0, 0.0);

        CHECK(sc_tiff_count(d, SC_TIFF_TileOffsets) == 4);
        CHECK(sc_tiff_uints(t, d, SC_TIFF_TileOffsets, u, 4) == 4);
        CHECK(u[0] == 100 && u[1] == 200 && u[2] == 300 && u[3] == 400);

        CHECK(sc_tiff_doubles(t, d, SC_TIFF_ModelTiepoint, dv, 6) == 6);
        CHECK_NEAR(dv[3], 500000.5, 1e-9);
        CHECK_NEAR(dv[4], 6940000.25, 1e-9);

        {
            char s[32];
            CHECK(sc_tiff_string(t, d, SC_TIFF_GdalNodata, s, sizeof s) == 0);
            CHECK(strcmp(s, "-9999") == 0);
        }

        /* Absent tags say so rather than returning a stale value. */
        CHECK(sc_tiff_count(d, SC_TIFF_Compression) == 0);
        CHECK(sc_tiff_uint(t, d, SC_TIFF_Compression, &u[0]) == -1);
        CHECK(sc_tiff_find(d, SC_TIFF_Compression) == NULL);

        sc_tiff_close(t);
    }
    sc_file_remove(TMP_TIFF);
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
        sc_tiff *t;
        const sc_tiff_dir *d;
        char err[256] = {0};
        uint64_t u[2];

        memset(&w, 0, sizeof w);
        w.big = BIG[k];
        memset(tags, 0, sizeof tags);

        /* Two LONGs: eight bytes.  Inline in BigTIFF, out of line in classic
           TIFF, and the same two numbers either way. */
        tags[0].tag = SC_TIFF_StripOffsets;
        tags[0].type = SC_TIFF_LONG;
        tags[0].count = 2;
        tags[0].u[0] = 0x11223344u;
        tags[0].u[1] = 0x55667788u;

        /* Two SHORTs: four bytes, inline in both. */
        tags[1].tag = SC_TIFF_BitsPerSample;
        tags[1].type = SC_TIFF_SHORT;
        tags[1].count = 2;
        tags[1].u[0] = 16;
        tags[1].u[1] = 32;

        build(&w, tags, 2, 0);
        CHECK(write_file(&w) == 0);
        free(w.b);

        t = sc_tiff_open(TMP_TIFF, err, sizeof err);
        CHECK(t != NULL);
        if (!t) continue;
        d = sc_tiff_dir_at(t, 0);

        CHECK(sc_tiff_uints(t, d, SC_TIFF_StripOffsets, u, 2) == 2);
        CHECK(u[0] == 0x11223344u && u[1] == 0x55667788u);
        CHECK(sc_tiff_uints(t, d, SC_TIFF_BitsPerSample, u, 2) == 2);
        CHECK(u[0] == 16 && u[1] == 32);

        sc_tiff_close(t);
    }
    sc_file_remove(TMP_TIFF);
}

/* Overviews arrive as further directories in the chain, so following it is
   not optional.  Both directories here hold one inline tag and nothing else,
   which is what lets the second be appended to the first unchanged: with no
   out-of-line values there are no offsets to relocate. */
static void test_tiff_chain(void)
{
    twriter  a, b;
    tag_spec ta[1], tb[1];
    sc_tiff *t;
    char     err[256] = {0};
    uint64_t u;

    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    memset(ta, 0, sizeof ta);
    memset(tb, 0, sizeof tb);

    ta[0].tag = SC_TIFF_ImageWidth; ta[0].type = SC_TIFF_LONG;
    ta[0].count = 1; ta[0].u[0] = 1024;
    tb[0].tag = SC_TIFF_ImageWidth; tb[0].type = SC_TIFF_LONG;
    tb[0].count = 1; tb[0].u[0] = 512;

    build(&a, ta, 1, 0);           /* measure the first directory ... */
    build(&a, ta, 1, a.len);       /* ... then point it at what follows */
    build(&b, tb, 1, 0);
    tw_bytes(&a, b.b + 8, b.len - 8);   /* the second file, minus its header */

    CHECK(write_file(&a) == 0);
    t = sc_tiff_open(TMP_TIFF, err, sizeof err);
    CHECK(t != NULL);
    if (t) {
        CHECK(sc_tiff_ndirs(t) == 2);
        CHECK(sc_tiff_uint(t, sc_tiff_dir_at(t, 0), SC_TIFF_ImageWidth, &u) == 0);
        CHECK(u == 1024);
        CHECK(sc_tiff_uint(t, sc_tiff_dir_at(t, 1), SC_TIFF_ImageWidth, &u) == 0);
        CHECK(u == 512);
        sc_tiff_close(t);
    }
    free(a.b);
    free(b.b);
    sc_file_remove(TMP_TIFF);
}

/* A file that is not a TIFF, or is a broken one, has to be refused rather than
   trusted.  Every case here once crashed a real reader somewhere. */
static void test_tiff_refuses_nonsense(void)
{
    char err[256];
    sc_file *f;
    uint8_t buf[64];
    sc_tiff *t;

    /* Not a TIFF at all. */
    memset(buf, 0, sizeof buf);
    memcpy(buf, "not a tiff, sorry", 17);
    f = sc_file_create(TMP_TIFF);
    CHECK(f != NULL);
    if (f) { sc_file_pwrite(f, buf, sizeof buf, 0); sc_file_close(f); }
    err[0] = 0;
    t = sc_tiff_open(TMP_TIFF, err, sizeof err);
    CHECK(t == NULL);
    CHECK(err[0] != 0);

    /* Right byte order, wrong magic. */
    memset(buf, 0, sizeof buf);
    buf[0] = 'I'; buf[1] = 'I'; buf[2] = 99; buf[3] = 0;
    f = sc_file_create(TMP_TIFF);
    if (f) { sc_file_pwrite(f, buf, sizeof buf, 0); sc_file_close(f); }
    CHECK(sc_tiff_open(TMP_TIFF, err, sizeof err) == NULL);

    /* A valid header whose directory offset points past the end. */
    memset(buf, 0, sizeof buf);
    buf[0] = 'I'; buf[1] = 'I'; buf[2] = 42; buf[3] = 0;
    buf[4] = 0xf0; buf[5] = 0xff; buf[6] = 0xff; buf[7] = 0x7f;
    f = sc_file_create(TMP_TIFF);
    if (f) { sc_file_pwrite(f, buf, sizeof buf, 0); sc_file_close(f); }
    CHECK(sc_tiff_open(TMP_TIFF, err, sizeof err) == NULL);

    /* An empty file. */
    f = sc_file_create(TMP_TIFF);
    if (f) sc_file_close(f);
    CHECK(sc_tiff_open(TMP_TIFF, err, sizeof err) == NULL);

    /* A file that does not exist. */
    sc_file_remove(TMP_TIFF);
    CHECK(sc_tiff_open(TMP_TIFF, err, sizeof err) == NULL);
}

void sc_tests_tiff(void)
{
    sc_test_group("tiff container");
    test_tiff_shapes();
    test_tiff_inline_boundary();
    test_tiff_chain();
    test_tiff_refuses_nonsense();
}
