/* test_grd.c -- Geosoft binary grids.
 *
 * Every fixture is written by the test, header and blocks both, because the
 * things worth checking are the ones a well-formed file cannot show: a block
 * table that points backward, a block that inflates short, a header that
 * claims a form of the format the reader refuses.
 *
 * The value stored at a cell is distinct in column and row and its sign says
 * which half of the grid it came from, so a reader that transposes, or that
 * forgets the file counts its rows from the south, is caught by reading any
 * sample rather than by reading the right one.
 */

#include "test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/grd.h"
#include "data/meta.h"
#include "data/raster.h"
#include "geo/geo.h"
#include "platform/platform.h"
#include "util/deflate.h"
#include "util/util.h"

#define GRDF "gty_test.grd"
#define GRDGI GRDF ".gi"

#define NE   5      /* columns                                    */
#define NV   7      /* rows -- not a multiple of RPB, so the last */
#define RPB  3      /* block is short, which is the case that     */
                    /* trips a reader that assumes whole blocks   */

#define DUMMY (-1.0e32f)

/* Distinct in both axes, and negative in the northern half so that a grid
   read upside down is wrong everywhere rather than wrong nowhere. */
static float cell_value(int x, int y)
{
    if (x == 1 && y == 2) return DUMMY;
    return (float)((y < NV / 2 ? -1 : 1) * (1000 * (y + 1) + (x + 1)));
}

/* ------------------------------------------------------------- fixtures */

static void put_file(const char *path, const void *p, size_t n)
{
    FILE *f = fopen(path, "wb");

    if (!f) { printf("  cannot write %s\n", path); CHECK(0); return; }
    if (n) fwrite(p, 1, n, f);
    fclose(f);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void put64(uint8_t *p, uint64_t v)
{
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}

static void putf64(uint8_t *p, double v)
{
    uint64_t u;
    memcpy(&u, &v, sizeof u);
    put64(p, u);
}

static void putf32(uint8_t *p, float v)
{
    uint32_t u;
    memcpy(&u, &v, sizeof u);
    put32(p, u);
}

typedef struct {
    int    es, sf, ne, nv, kx;
    double de, dv, x0, y0, rot, zbase, zmult;
} head_spec;

static head_spec plain(int compressed)
{
    head_spec h;

    h.es = 4 + (compressed ? 1024 : 0);
    h.sf = 2;
    h.ne = NE;
    h.nv = NV;
    h.kx = 1;
    h.de = 25.0;
    h.dv = 50.0;
    h.x0 = 1000.0;
    h.y0 = 2000.0;
    h.rot = h.zbase = 0.0;
    h.zmult = 1.0;
    return h;
}

static void put_head(uint8_t *p, const head_spec *h)
{
    memset(p, 0, 512);
    put32(p + 0, (uint32_t)h->es);
    put32(p + 4, (uint32_t)h->sf);
    put32(p + 8, (uint32_t)h->ne);
    put32(p + 12, (uint32_t)h->nv);
    put32(p + 16, (uint32_t)h->kx);
    putf64(p + 20, h->de);
    putf64(p + 28, h->dv);
    putf64(p + 36, h->x0);
    putf64(p + 44, h->y0);
    putf64(p + 52, h->rot);
    putf64(p + 60, h->zbase);
    putf64(p + 68, h->zmult);
}

/* The samples, bottom-up as the format stores them: file row 0 is the
   southernmost, which is raster row NV-1. */
static void put_rows(uint8_t *dst, int first, int rows)
{
    int r, x;

    for (r = 0; r < rows; r++)
        for (x = 0; x < NE; x++)
            putf32(dst + ((size_t)r * NE + x) * 4,
                   cell_value(x, NV - 1 - (first + r)));
}

/* A whole compressed grid.  `damage` picks a way to break it:
     0  none
     1  a block table that walks backward
     2  a block whose sentinel is wrong
     3  a block whose stream inflates short  */
static void write_compressed(const head_spec *h, int damage)
{
    gty_buf   out = { 0, 0, 0 };
    uint8_t  head[512 + 16];
    int      nb = (NV + RPB - 1) / RPB;
    uint64_t off[8];
    uint8_t  raw[RPB * NE * 4];
    int      b;

    put_head(head, h);
    put32(head + 512, 0xf8e7d8c7u);
    put32(head + 516, 2);
    put32(head + 520, (uint32_t)nb);
    put32(head + 524, RPB);

    gty_buf_append(&out, head, sizeof head);
    /* Room for the table; the offsets are not known until the blocks are. */
    for (b = 0; b < nb; b++) gty_buf_append(&out, "\0\0\0\0\0\0\0\0", 8);

    for (b = 0; b < nb; b++) {
        int rows = NV - b * RPB;
        int n;

        if (rows > RPB) rows = RPB;
        n = rows * NE * 4;
        put_rows(raw, b * RPB, rows);

        off[b] = out.len;
        gty_buf_append(&out, "\x0f\x0e\xff\xfe\x12\x34\x56\x78", 8);
        if (damage == 2 && b == 1) out.data[out.len - 1] = 0;
        gty_buf_append(&out, "\2\0\0\0\1\0\0\0", 8);
        /* One sample short, which inflates to less than the block owes. */
        gty_deflate_zlib(&out, raw, (size_t)(damage == 3 && b == 1 ? n - 4 : n));
    }

    if (damage == 1) { uint64_t t = off[0]; off[0] = off[1]; off[1] = t; }
    for (b = 0; b < nb; b++)
        put64((uint8_t *)out.data + sizeof head + b * 8, off[b]);

    put_file(GRDF, out.data, out.len);
    gty_buf_free(&out);
}

static void write_flat(const head_spec *h, int trunc)
{
    gty_buf  out = { 0, 0, 0 };
    uint8_t head[512];
    uint8_t raw[NV * NE * 4];

    put_head(head, h);
    put_rows(raw, 0, NV);
    gty_buf_append(&out, head, sizeof head);
    gty_buf_append(&out, raw, sizeof raw - (trunc ? 8u : 0u));
    put_file(GRDF, out.data, out.len);
    gty_buf_free(&out);
}

/* --------------------------------------------------------------- reading */

/* Every sample of the raster, through the tile interface the viewer uses. */
static void check_all_samples(gty_raster *r)
{
    float *tile;
    int    x, y;

    CHECK(r->width == NE);
    CHECK(r->height == NV);
    tile = malloc((size_t)r->tile_w * r->tile_h * sizeof *tile);
    if (!tile) { CHECK(0); return; }

    CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) == 0);
    for (y = 0; y < NV; y++)
        for (x = 0; x < NE; x++)
            CHECK(tile[y * r->tile_w + x] == cell_value(x, y));

    /* Outside the raster but inside the tile: NaN, not the last row again. */
    CHECK(tile[NE] != tile[NE]);
    free(tile);
}

static void test_grd_compressed(void)
{
    head_spec  h = plain(1);
    gty_raster *r;
    char       err[256] = { 0 };

    gty_test_group("grd: a compressed grid");

    write_compressed(&h, 0);
    r = gty_raster_open(GRDF, err, (int)sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }

    check_all_samples(r);
    CHECK(r->dt == GTY_DT_F32);
    CHECK(strcmp(r->dtname, "float32") == 0);
    CHECK(r->nlevels == 1);
    CHECK(r->nbands == 1);
    CHECK(r->has_nodata);
    CHECK(r->nodata == (double)DUMMY);
    /* The detail line is what :info shows; it should say how the file is
       laid out, since that is the answer to "why is this slow". */
    CHECK(strstr(r->detail, "Geosoft") != NULL);
    CHECK(strstr(r->detail, "deflate") != NULL);

    /* X0/Y0 are the center of the southwest sample, so the origin is half a
       cell west of it and the whole grid north. */
    CHECK_NEAR(r->gt.a[0], h.x0 - h.de / 2.0, 1e-9);
    CHECK_NEAR(r->gt.a[1], h.de, 1e-12);
    CHECK_NEAR(r->gt.a[3], h.y0 + (NV - 0.5) * h.dv, 1e-9);
    CHECK_NEAR(r->gt.a[5], -h.dv, 1e-12);
    CHECK(r->gt.a[2] == 0.0 && r->gt.a[4] == 0.0);

    gty_raster_close(r);
    gty_file_remove(GRDF);
}

/* The coordinate system, out of the .gi beside the grid.
 *
 * A Geosoft grid leaves the projection space in its header empty and keeps
 * the system in a companion .gi, so geotty reported "no coordinate system
 * recorded" about a file pair that says plainly what the system is.
 * Reported from use, with the answer open in the accompanying XML.
 *
 * The fixture is not a real .gi -- that is an OLE compound document -- and
 * it does not need to be: what is read is Geosoft's own tag for the
 * projection object, "IPJ " stored back to front, a count, and the name.
 * The bytes here are those bytes, taken from a real grid's .gi, with the
 * surrounding document left out.
 */
static void write_gi(const char *name, int before_pad)
{
    gty_file *f = gty_file_create(GRDGI);
    uint8_t  b[512];
    size_t   n = 0, len = strlen(name);
    int      i;

    if (!f) { CHECK(0); return; }
    /* Something in front, so the tag is found rather than assumed to be
       first: in a real file it is twenty-four thousand bytes in. */
    for (i = 0; i < before_pad && n < sizeof b; i++) b[n++] = (uint8_t)(i * 7);
    b[n++] = ' '; b[n++] = 'J'; b[n++] = 'P'; b[n++] = 'I';
    b[n++] = 1; b[n++] = 0; b[n++] = 0; b[n++] = 0;      /* the count */
    if (n + len + 1 < sizeof b) {
        memcpy(b + n, name, len);
        n += len;
        b[n++] = 0;
    }
    /* And something after, the way the datum and ellipsoid follow. */
    while (n < sizeof b) b[n++] = 0;
    CHECK(gty_file_pwrite(f, b, n, 0) == 0);
    gty_file_close(f);
}

static void test_grd_crs_from_gi(void)
{
    head_spec  h = plain(1);
    gty_raster *r;
    char       err[256] = { 0 };

    gty_test_group("grd: the system in the .gi beside it");

    write_compressed(&h, 0);

    /* Without the companion, unreferenced -- which is what the header on
       its own can honestly say. */
    gty_file_remove(GRDGI);
    r = gty_raster_open(GRDF, err, (int)sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(r->crs[0] == 0);
    gty_raster_close(r);

    /* With it, the name the companion carries.  Not a code: nothing here
       turns this into EPSG, and printing what the file said is more use
       than printing nothing -- the ERS reader takes the same line for the
       same reason. */
    write_gi("NAD83 / *Lambert Conic Conformal (2SP)", 96);
    r = gty_raster_open(GRDF, err, (int)sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(strcmp(r->crs, "NAD83 / *Lambert Conic Conformal (2SP)") == 0);
    gty_raster_close(r);

    /* A companion that is not one leaves the grid unreferenced rather than
       naming something it found by accident.  This one has the tag and
       then bytes no name is made of.
     *
       Padded past the reader's size floor on purpose.  The first version
       of this fixture was twelve bytes, which the reader refuses before
       it looks at anything -- so it passed while measuring the floor
       rather than the bytes, and the mutation that accepts control
       characters went unnoticed.  Found by running it. */
    {
        gty_file *f = gty_file_create(GRDGI);
        uint8_t  b[64];
        size_t   n = 0;

        if (f) {
            b[n++] = ' '; b[n++] = 'J'; b[n++] = 'P'; b[n++] = 'I';
            b[n++] = 1; b[n++] = 0; b[n++] = 0; b[n++] = 0;
            b[n++] = 0x01; b[n++] = 0x02; b[n++] = 0x03; b[n++] = 0;
            while (n < 48) b[n++] = 0;
            CHECK(gty_file_pwrite(f, b, n, 0) == 0);
            gty_file_close(f);
        }
        r = gty_raster_open(GRDF, err, (int)sizeof err);
        if (!r) { printf("  %s\n", err); CHECK(0); return; }
        CHECK(r->crs[0] == 0);
        gty_raster_close(r);
    }

    /* A tag with nothing after it is not a name, and does not stop the
       search.
     *
       Two tags, the first empty and the second real, because with one tag
       an empty name cannot be told from no name at all: both leave the
       field empty and the check would pass either way.  It was written
       with one tag first and the mutation that accepts an empty name went
       unnoticed, which is what a second tag is for -- an empty hit that
       ends the scan loses the name that follows it. */
    {
        gty_file    *f = gty_file_create(GRDGI);
        const char *real = "WGS 84 / UTM zone 55S";
        uint8_t     b[128];
        size_t      n = 0, len = strlen(real);

        if (f) {
            b[n++] = ' '; b[n++] = 'J'; b[n++] = 'P'; b[n++] = 'I';
            b[n++] = 1; b[n++] = 0; b[n++] = 0; b[n++] = 0;
            while (n < 24) b[n++] = 0;           /* the first name, empty */
            b[n++] = ' '; b[n++] = 'J'; b[n++] = 'P'; b[n++] = 'I';
            b[n++] = 1; b[n++] = 0; b[n++] = 0; b[n++] = 0;
            memcpy(b + n, real, len);
            n += len;
            b[n++] = 0;
            while (n < sizeof b) b[n++] = 0;
            CHECK(gty_file_pwrite(f, b, n, 0) == 0);
            gty_file_close(f);
        }
        r = gty_raster_open(GRDF, err, (int)sizeof err);
        if (!r) { printf("  %s\n", err); CHECK(0); return; }
        CHECK(strcmp(r->crs, real) == 0);
        gty_raster_close(r);
    }

    /* And a name longer than the field is dropped rather than cut: half a
       projection name is not a projection name. */
    {
        char big[128];

        memset(big, 'X', sizeof big - 1);
        big[sizeof big - 1] = 0;
        write_gi(big, 8);
        r = gty_raster_open(GRDF, err, (int)sizeof err);
        if (!r) { printf("  %s\n", err); CHECK(0); return; }
        CHECK(r->crs[0] == 0);
        gty_raster_close(r);
    }

    gty_file_remove(GRDGI);
    gty_file_remove(GRDF);
}

static void test_grd_flat(void)
{
    head_spec  h = plain(0);
    gty_raster *r;
    char       err[256] = { 0 };

    gty_test_group("grd: an uncompressed grid");

    write_flat(&h, 0);
    r = gty_raster_open(GRDF, err, (int)sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    check_all_samples(r);
    CHECK(strstr(r->detail, "uncompressed") != NULL);
    gty_raster_close(r);
    gty_file_remove(GRDF);
}

/* ------------------------------------------------------------- detection */

static void test_grd_detection(void)
{
    head_spec h = plain(1);
    uint8_t   buf[512 + 16];

    gty_test_group("grd: told apart by its header");

    put_head(buf, &h);
    put32(buf + 512, 0xf8e7d8c7u);
    CHECK(gty_grd_looks_like(buf, sizeof buf) == 1);

    /* Not enough of the file to be sure of anything. */
    CHECK(gty_grd_looks_like(buf, 64) == 0);

    /* Compressed and the payload does not say so: the header alone is not
       enough, and this is the case that keeps the guess honest. */
    put32(buf + 512, 0x12345678u);
    CHECK(gty_grd_looks_like(buf, sizeof buf) == 0);

    /* Fields that cannot be true.  Each is restored before the next, so a
       check that passes for the wrong reason shows up as its neighbor
       failing. */
    {
        static const struct { int at; uint32_t bad; } BAD[] = {
            { 0,  3 },          /* element size 3                       */
            { 0,  2048 },       /* a bit above the compression flag     */
            { 4,  9 },          /* type code out of range               */
            { 8,  0 },          /* no columns                           */
            { 12, 0xffffffffu },/* negative rows                        */
            { 16, 7 }           /* KX is 1 or -1                        */
        };
        size_t i;

        for (i = 0; i < sizeof BAD / sizeof BAD[0]; i++) {
            put_head(buf, &h);
            put32(buf + 512, 0xf8e7d8c7u);
            put32(buf + BAD[i].at, BAD[i].bad);
            CHECK(gty_grd_looks_like(buf, sizeof buf) == 0);
        }
    }

    /* Nonsense in the numbers, which is what a file of some other format
       looks like when it is read as this one. */
    put_head(buf, &h);
    put32(buf + 512, 0xf8e7d8c7u);
    putf64(buf + 20, 0.0);                       /* a spacing of nothing */
    CHECK(gty_grd_looks_like(buf, sizeof buf) == 0);
    put_head(buf, &h);
    put32(buf + 512, 0xf8e7d8c7u);
    putf64(buf + 68, 0.0);                       /* a multiplier of zero */
    CHECK(gty_grd_looks_like(buf, sizeof buf) == 0);

    /* And a file that is plainly something else is left to the reader that
       does know it, or to the message about unknown formats. */
    memcpy(buf, "\x89PNG\r\n\x1a\n", 8);
    CHECK(gty_grd_looks_like(buf, sizeof buf) == 0);
}

/* -------------------------------------------------------------- refusals */

/* Each of these is a form of the format that no file to hand uses.  The
   reader refuses them by name rather than guessing, and the message has to
   carry the file's own numbers -- that is the whole reason for refusing
   rather than drawing something plausible. */
static void test_grd_refusals(void)
{
    gty_test_group("grd: what it will not guess at");

    {
        static const struct {
            const char *why;
            int         field;      /* offset in the header */
            uint32_t    i32;
            double      f64;
            const char *says;
        } CASE[] = {
            { "two-byte samples", 0, 2 + 1024, 0.0, "2 bytes" },
            { "integer samples",  4, 1,        0.0, "SF 2"    },
            { "column vectors",  16, 0xffffffffu, 0.0, "KX"   },
            { "a turned grid",   52, 0,        30.0, "turned" },
            { "scaled samples",  68, 0,        2.0,  "ZMULT"  }
        };
        size_t i;

        for (i = 0; i < sizeof CASE / sizeof CASE[0]; i++) {
            head_spec  h = plain(1);
            char       err[256] = { 0 };
            gty_raster *r;
            uint8_t   *p;

            write_compressed(&h, 0);
            /* Patch the field in the file that was just written, so
               everything else about it is exactly the file that works. */
            {
                long  n;
                FILE *fp = fopen(GRDF, "r+b");

                if (!fp) { CHECK(0); continue; }
                fseek(fp, 0, SEEK_END);
                n = ftell(fp);
                p = malloc((size_t)n);
                fseek(fp, 0, SEEK_SET);
                if (!p || fread(p, 1, (size_t)n, fp) != (size_t)n) {
                    CHECK(0); fclose(fp); free(p); continue;
                }
                if (CASE[i].f64 != 0.0) putf64(p + CASE[i].field, CASE[i].f64);
                else                    put32(p + CASE[i].field, CASE[i].i32);
                fseek(fp, 0, SEEK_SET);
                fwrite(p, 1, (size_t)n, fp);
                fclose(fp);
                free(p);
            }
            r = gty_grd_open(GRDF, err, (int)sizeof err);
            if (r) {
                printf("  %s was opened anyway\n", CASE[i].why);
                gty_raster_close(r);
            }
            CHECK(r == NULL);
            if (!strstr(err, CASE[i].says))
                printf("  %s said: %s\n", CASE[i].why, err);
            CHECK(strstr(err, CASE[i].says) != NULL);
            gty_file_remove(GRDF);
        }
    }

    /* A file cut short is refused rather than drawn with a hole in it. */
    {
        head_spec  h = plain(0);
        char       err[256] = { 0 };
        gty_raster *r;

        write_flat(&h, 1);
        r = gty_grd_open(GRDF, err, (int)sizeof err);
        if (r) gty_raster_close(r);
        CHECK(r == NULL);
        CHECK(strstr(err, "the file holds") != NULL);
        gty_file_remove(GRDF);
    }

    /* A block table that walks backward: refused at open, because a table
       is cheap to check and a bad one would otherwise be found halfway
       through a frame. */
    {
        head_spec  h = plain(1);
        char       err[256] = { 0 };
        gty_raster *r;

        write_compressed(&h, 1);
        r = gty_grd_open(GRDF, err, (int)sizeof err);
        if (r) gty_raster_close(r);
        CHECK(r == NULL);
        CHECK(strstr(err, "block") != NULL);
        gty_file_remove(GRDF);
    }
}

/* A block that is damaged rather than mis-placed cannot be found until it is
   read, so the failure has to arrive as a failed tile.  What must not happen
   is a tile of stale buffer contents presented as samples. */
static void test_grd_bad_block(void)
{
    static const struct { int damage; const char *why; } CASE[] = {
        { 2, "a wrong sentinel" }, { 3, "a stream that inflates short" }
    };
    size_t i;

    gty_test_group("grd: a block that does not decode");

    for (i = 0; i < sizeof CASE / sizeof CASE[0]; i++) {
        head_spec  h = plain(1);
        char       err[256] = { 0 };
        gty_raster *r;
        float     *tile;

        write_compressed(&h, CASE[i].damage);
        r = gty_grd_open(GRDF, err, (int)sizeof err);
        if (!r) { printf("  %s\n", err); CHECK(0); continue; }

        tile = malloc((size_t)r->tile_w * r->tile_h * sizeof *tile);
        if (!tile) { CHECK(0); gty_raster_close(r); continue; }
        if (gty_raster_read_tile(r, 0, 0, 0, tile) == 0)
            printf("  %s was read as a good tile\n", CASE[i].why);
        CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) != 0);
        free(tile);
        gty_raster_close(r);
        gty_file_remove(GRDF);
    }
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

/* The header after its numbers, and the registry of the .gi. */
static void test_grd_words(void)
{
    head_spec   h = plain(0);
    gty_raster *r;
    char        err[256] = { 0 };
    uint8_t     b[2048], head[512];
    gty_file   *f;
    FILE       *o;

    gty_test_group("grd: what it says about itself");
    write_flat(&h, 0);
    r = gty_raster_open(GRDF, err, (int)sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(gty_meta_count(r->meta) == 0);        /* zeros say nothing */
    gty_raster_close(r);

    put_head(head, &h);
    memset(head + 76, 'L', 48);                 /* full, so no NUL ends it */
    memcpy(head + 124, "sheet 4", 7);
    put32(head + 156, 34);
    putf32(head + 160, -7.5f);
    putf32(head + 164, 12.0f);
    putf32(head + 168, DUMMY);
    o = fopen(GRDF, "r+b");
    if (!o) { CHECK(0); return; }
    CHECK(fwrite(head, 1, sizeof head, o) == sizeof head);
    fclose(o);
    r = gty_raster_open(GRDF, err, (int)sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(strlen(said(r, "LABEL")) == 48);
    CHECK(strcmp(said(r, "MAPNO"), "sheet 4") == 0);
    CHECK(strcmp(said(r, "NVPTS"), "34") == 0);
    CHECK(strcmp(said(r, "ZMIN"), "-7.5") == 0);
    CHECK(!said(r, "ZMED")[0]);                 /* the dummy */
    gty_raster_close(r);

    /* A record, a sector of somebody else's, and a record after it. */
    memset(b, 0, sizeof b);
    memcpy(b + 96, "REG ", 4);
    memcpy(b + 112, "VV  ", 4);
    memcpy(b + 128, "ZMIN\0-7.25", 11);
    memcpy(b + 384, "not a record", 12);
    memcpy(b + 448, "LOC_DX\0" "25", 10);
    memcpy(b + 704, "RENDER\0" "3", 9);
    f = gty_file_create(GRDGI);
    if (!f) { CHECK(0); return; }
    CHECK(gty_file_pwrite(f, b, sizeof b, 0) == 0);
    gty_file_close(f);
    r = gty_raster_open(GRDF, err, (int)sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(strcmp(said(r, "ZMIN"), "-7.25") == 0);
    CHECK(strcmp(said(r, "RENDER"), "3") == 0);
    CHECK(!said(r, "LOC_DX")[0]);
    CHECK(!said(r, "ZMAX")[0]);                 /* the header's, not mixed in */
    gty_raster_close(r);

    /* A name EPSG has numbers for places the grid by itself. */
    write_gi("WGS 84 / UTM zone 55S", 8);
    r = gty_raster_open(GRDF, err, (int)sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(r->has_proj);
    if (r->has_proj) {
        double lon = 0, lat = 0;

        gty_proj_to_lonlat(&r->proj, 500000, 7000000, &lon, &lat);
        CHECK_NEAR(lon, 147.0, 1e-9);
        CHECK(lat < -27.0 && lat > -27.3);
    }
    gty_raster_close(r);
    gty_file_remove(GRDGI);
    gty_file_remove(GRDF);
}

void gty_tests_grd(void)
{
    test_grd_words();
    test_grd_detection();
    test_grd_compressed();
    test_grd_crs_from_gi();
    test_grd_flat();
    test_grd_refusals();
    test_grd_bad_block();
}
