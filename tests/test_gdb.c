/* test_gdb.c -- the Geosoft database reader, against databases we build here.
 *
 * The reader was written from the reverse-engineering in resources/pygdb, and
 * that repository's fixtures are the obvious thing to test against.  They are
 * not used: it is a clone of somebody else's work that happens to be on this
 * machine, it is not part of this project, and a suite that only passes on a
 * machine where it has been cloned is a suite that does not run.
 *
 * So the databases are built here, byte by byte, the way test_tiff.c builds
 * TIFFs.  That is the stronger test anyway -- every field is written on
 * purpose, so a check that fails names the field that broke -- and it is what
 * makes the three compression modes comparable: the same numbers, stored
 * three ways, must arrive identical.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/gdb.h"
#include "data/meta.h"
#include "data/raster.h"
#include "platform/platform.h"   /* gty_file_remove: gcc caught this, MSVC did not */
#include "test.h"
#include "util/deflate.h"
#include "util/log.h"
#include "util/util.h"

#define TMPGDB "gty_test.gdb"

/* ------------------------------------------------------- building a file */

/* The layout the reader looks for.  Only the fields it reads are written;
   everything else is left zero, which is exactly the point of testing against
   a file we control -- a reader that quietly depended on some other field
   would fail here and say so. */
enum {
    PAGE  = 1024,
    CHANS_MAX = 16,
    /* Where each region of the file starts.  Descriptors share a 128-byte
       alignment, which is what the line table is identified by. */
    OFF_CHANS = PAGE,
    OFF_LINES = PAGE * 2,
    OFF_REG   = PAGE * 4,
    OFF_DATA  = PAGE * 8
};

typedef struct {
    uint8_t *d;
    size_t   len, cap;
} blob;

static void blob_need(blob *b, size_t n)
{
    if (n <= b->cap) return;
    while (b->cap < n) b->cap = b->cap ? b->cap * 2 : 4096;
    b->d = gty_xrealloc(b->d, b->cap);
}

/* Writes at an absolute offset, zero-filling any gap.  A GDB is a heap of
   pages at fixed places rather than a stream, so the file is built by
   position. */
static void put(blob *b, size_t off, const void *p, size_t n)
{
    blob_need(b, off + n);
    if (off + n > b->len) {
        memset(b->d + b->len, 0, off + n - b->len);
        b->len = off + n;
    }
    memcpy(b->d + off, p, n);
}

static void put_i32(blob *b, size_t off, int32_t v)
{
    uint8_t t[4];

    t[0] = (uint8_t)v; t[1] = (uint8_t)(v >> 8);
    t[2] = (uint8_t)(v >> 16); t[3] = (uint8_t)(v >> 24);
    put(b, off, t, 4);
}

static void put_i16(blob *b, size_t off, int16_t v)
{
    uint8_t t[2];

    t[0] = (uint8_t)v; t[1] = (uint8_t)(v >> 8);
    put(b, off, t, 2);
}

static void put_f64(blob *b, size_t off, double v)
{
    put(b, off, &v, 8);
}

static void put_name(blob *b, size_t off, const char *s)
{
    char field[64];

    memset(field, 0, sizeof field);
    snprintf(field, sizeof field, "%s", s);
    put(b, off, field, sizeof field);
}

static void write_header(blob *b, int comp_type)
{
    put(b, 0, "!CBD", 4);
    put_i32(b, 88, 8);              /* lines_max                        */
    put_i32(b, 92, CHANS_MAX);      /* the stride a symbol id is packed with */
    put_i32(b, 100, PAGE);
    put_i32(b, 120, comp_type);
    /* Pad the header page so nothing later lands inside it. */
    put_i32(b, PAGE - 4, 0);
}

static void write_channel(blob *b, int index, const char *name, int type)
{
    size_t at = OFF_CHANS + (size_t)index * 128;

    put_name(b, at, name);
    put_i16(b, at + 76, (int16_t)type);
    put_f64(b, at + 100, 1.0);          /* the anchor every channel carries */
    put_i16(b, at + 110, 1);            /* one value per row                */
}

static void write_line(blob *b, int index, const char *name)
{
    size_t at = OFF_LINES + (size_t)index * 128;

    put_name(b, at, name);
    put_i16(b, at + 76, 100);           /* DB_CATEGORY_LINE_NORMAL          */
    put_i32(b, at + 127, 0);            /* and no 1.0 at +100               */
}

static void write_reg(blob *b, int index, const char *key, const char *val)
{
    size_t at = OFF_REG + (size_t)index * 256;
    size_t k = strlen(key), v = strlen(val);

    put(b, at, key, k + 1);
    put(b, at + k + 1, val, v + 1);
    put_i32(b, at + 252, 0);            /* pad the record out               */
}

/* One channel of one line, as doubles.  `mode` picks how it is stored:
   0 raw, 1 zlib, 2 Speed with verbatim chunks. */
static void write_block(blob *b, int page, int line, int chan,
                        const double *vals, int n, int mode)
{
    size_t at = OFF_DATA + (size_t)page * PAGE;
    size_t raw_len = (size_t)n * 8;
    uint8_t *raw = gty_xmalloc(raw_len);
    int i;

    for (i = 0; i < n; i++) memcpy(raw + i * 8, &vals[i], 8);

    put(b, at, "\xcc\xcc\x00\xff", 4);
    put_i32(b, at + 12, line * CHANS_MAX + chan);
    put_i32(b, at + 24, (int32_t)raw_len);

    if (mode == 0) {
        put_i32(b, at + 28, 0);
        put_f64(b, at + 32, 1.0);
        put_i32(b, at + 40, n);
        put_i32(b, at + 44, 5);          /* GS_DOUBLE                       */
        put(b, at + 48, raw, raw_len);
    } else {
        gty_buf  packed;
        size_t  plen;

        memset(&packed, 0, sizeof packed);
        if (mode == 1) {
            gty_deflate_zlib(&packed, raw, raw_len);
            /* Padded, because a real block is.  The size in the page header
               counts the block prelude as well as the stream, so the stream
               does not end where the block does and its checksum is not the
               last four bytes of what the reader is handed.  Without this
               padding the test passes against a reader that assumes it is,
               and the first real file fails. */
            {
                /* An array rather than a string literal: MSVC pools a
                   literal that is all NUL with the empty string, so a
                   sixteen-byte read off one runs past a one-byte object.
                   AddressSanitizer caught it; nothing else would have. */
                static const uint8_t pad[16] = { 0 };
                gty_buf_append(&packed, pad, sizeof pad);
            }
            plen = packed.len;
        } else {
            /* A Speed chunk chain, with each chunk held verbatim.  That is a
               real encoding the format uses -- the writer falls back to it
               when compressing would not pay -- and it exercises the chunk
               walker without needing an encoder for LZRW1, which is tested
               directly below instead. */
            size_t done = 0;

            while (done < raw_len) {
                size_t  take = raw_len - done;
                uint8_t hdr[12];

                if (take > 4096) take = 4096;
                hdr[0] = (uint8_t)take;        hdr[1] = (uint8_t)(take >> 8);
                hdr[2] = (uint8_t)(take >> 16); hdr[3] = (uint8_t)(take >> 24);
                hdr[4] = (uint8_t)(take + 12); hdr[5] = (uint8_t)((take + 12) >> 8);
                hdr[6] = (uint8_t)((take + 12) >> 16);
                hdr[7] = (uint8_t)((take + 12) >> 24);
                memcpy(hdr + 8, "\xc3\xd2\xe1\xf0", 4);
                gty_buf_append(&packed, hdr, 12);
                gty_buf_append(&packed, raw + done, take);
                done += take;
            }
            plen = packed.len;
        }
        put_i32(b, at + 28, (int32_t)plen);
        put_f64(b, at + 40, 1.0);
        put_i32(b, at + 48, n);
        put_i32(b, at + 52, 5);
        put(b, at + 56, "\x0f\x0e\xff\xfe\x12\x34\x56\x78", 8);
        put_i32(b, at + 64, 1);
        put_i32(b, at + 68, mode == 1 ? 1 : 0);
        put(b, at + 72, packed.data, plen);
        gty_buf_free(&packed);
    }
    free(raw);
}

static void save(const blob *b, const char *path)
{
    FILE *f = fopen(path, "wb");

    if (!f) { printf("  cannot write %s\n", path); return; }
    fwrite(b->d, 1, b->len, f);
    fclose(f);
}

/* Two survey lines, ten readings each, on a regular ten-meter grid: line 0
   along y = 1000, line 1 along y = 1010.  The value is the easting, so every
   gridded cell has a value that says where it is and a wrong position is
   immediately visible as a wrong number. */
enum { NPTS = 10, ORIGIN_X = 500000, ORIGIN_Y = 7000000, STEP = 10 };

static void build(blob *b, int mode, int with_crs)
{
    double xs[NPTS], ys[NPTS], vs[NPTS];
    int    line, i;

    memset(b, 0, sizeof *b);
    write_header(b, mode == 0 ? 0 : (mode == 1 ? 2 : 1));

    write_channel(b, 0, "X", 5);
    write_channel(b, 1, "Y", 5);
    write_channel(b, 2, "mag", 5);
    write_line(b, 0, "L10");
    write_line(b, 1, "L20");

    if (with_crs) {
        write_reg(b, 0, "_PJ_IPJ", "IPJ_X:Y");
        write_reg(b, 1, "_PJ_NAME", "\"WGS 84 / UTM zone 55S\"");
        write_reg(b, 2, "_PJ_ELLIPSOID",
                  "\"WGS 84\",6378137,0.0818191908426215,0");
        write_reg(b, 3, "_PJ_PROJECTION",
                  "\"Transverse Mercator\",0,147,0.9996,500000,10000000");
        write_reg(b, 4, "_PJ_UNITS", "m,1");
        write_reg(b, 5, "_PJ_X", "X");
        write_reg(b, 6, "_PJ_Y", "Y");
    }

    for (line = 0; line < 2; line++) {
        for (i = 0; i < NPTS; i++) {
            xs[i] = ORIGIN_X + i * STEP;
            ys[i] = ORIGIN_Y + line * STEP;
            vs[i] = (double)i;              /* which sample along the line */
        }
        write_block(b, line * 3 + 0, line, 0, xs, NPTS, mode);
        write_block(b, line * 3 + 1, line, 1, ys, NPTS, mode);
        write_block(b, line * 3 + 2, line, 2, vs, NPTS, mode);
    }
}

/* --------------------------------------------------------------- checks */

/* One cell of the gridded raster, by grid position. */
static float cell(gty_raster *r, int64_t x, int64_t y)
{
    float  *tile = gty_xmalloc((size_t)r->tile_w * r->tile_h * sizeof *tile);
    float   v;

    gty_raster_read_tile(r, 0, x / r->tile_w, y / r->tile_h, tile);
    v = tile[(y % r->tile_h) * r->tile_w + (x % r->tile_w)];
    free(tile);
    return v;
}

/* The same database stored three ways has to read back as one database.
 * That is the property the format's own test suite is built around, and it
 * is the one that catches a decompressor that is subtly wrong: a Speed bug
 * that shifted every value by a byte would still produce numbers. */
/* A block whose compressed payload will not decode.
 *
 * The reader's logical refusals -- a bad magic, a channel that is not
 * there, a page that points past the file -- have always been tested.  A
 * payload that is structurally fine and simply will not decompress had
 * never been fed to it, and REVIEW.md recorded that as a gap.  It is the
 * case a damaged file actually presents, and the one where the reader has
 * something interesting to say: it counts the blocks that failed and
 * blames itself or the file rather than blaming the survey for holding no
 * positions.
 *
 * Built by writing a good file and then breaking the payload bytes in
 * place, so that everything the reader checks before decompressing --
 * page headers, lengths, channel numbers -- is exactly what a real file
 * would have.  Corrupting the header instead would be caught earlier and
 * would test the earlier check twice.
 */
static void test_a_block_that_will_not_decode(void)
{
    static const char *MODE[] = { "", "Size (zlib)", "Speed (chunked)" };
    int mode;

    gty_test_group("a block that will not decode");

    /* Modes 1 and 2 only: an uncompressed block has nothing to fail at. */
    for (mode = 1; mode < 3; mode++) {
        blob       b;
        gty_raster *r;
        char       err[256] = {0};
        size_t     at;
        int        i;

        build(&b, mode, 0);

        /* The X channel of the first line, which is page 0.  Its payload
           begins at the block prelude's end; the bytes there are the
           compressed stream, and turning them into something that is not
           one is the whole of the fixture. */
        at = OFF_DATA + 72;
        for (i = 0; i < 32; i++) b.d[at + i] = (uint8_t)(0xA5 + i);

        save(&b, TMPGDB);
        free(b.d);

        r = gty_raster_open(TMPGDB, err, (int)sizeof err);
        /* Opened, not refused: one line of two still decodes, and a
           viewer that refuses a file it can mostly read is worse than one
           that draws what it has.  I expected a refusal when I wrote this
           and was wrong; what the reader does is better. */
        CHECK(r != NULL);
        if (!r) {
            printf("  %s said: %s\n", MODE[mode], err);
            gty_file_remove(TMPGDB);
            continue;
        }
        /* Half the survey: one line's positions are gone, so the grid is
           one row rather than two. */
        CHECK(r->height == 1);
        gty_raster_close(r);
        gty_file_remove(TMPGDB);
    }

    /* And when nothing decodes, it refuses -- with the sentence that
       blames the file or the reader rather than the survey.  Every X and
       Y block broken this time, which is what a truncated or wrongly
       written file looks like. */
    for (mode = 1; mode < 3; mode++) {
        blob       b;
        gty_raster *r;
        char       err[256] = {0};
        int        page, i;

        build(&b, mode, 0);
        /* Pages 0 and 1 of each line are X and Y; three channels a line,
           two lines. */
        for (page = 0; page < 6; page++) {
            if (page % 3 == 2) continue;          /* leave `mag` alone */
            for (i = 0; i < 32; i++)
                b.d[OFF_DATA + (size_t)page * PAGE + 72 + i] =
                    (uint8_t)(0xA5 + i);
        }
        save(&b, TMPGDB);
        free(b.d);

        r = gty_raster_open(TMPGDB, err, (int)sizeof err);
        CHECK(r == NULL);
        if (r) { gty_raster_close(r); gty_file_remove(TMPGDB); continue; }
        if (strstr(err, "would not decode") == NULL)
            printf("  %s said: %s\n", MODE[mode], err);
        /* The sentence for a damaged file, not the one for an intact and
           empty survey -- which would send somebody to look at their data
           instead of at their disk. */
        CHECK(strstr(err, "would not decode") != NULL);
        CHECK(strstr(err, "no positions at all") == NULL);
        CHECK(strstr(err, " of the ") != NULL);
        gty_file_remove(TMPGDB);
    }

    /* A Speed chunk that is discovered and then will not decode.
     *
     * The two cases above break the chunk header, which scan_page rejects
     * before read_block is ever called -- so they never reach the guard
     * that refuses a chain which stops short, and the mutation that
     * removes it came back uncaught.  This one leaves the magic alone, so
     * the block is found, and shortens the chunk's own length so the
     * walker breaks with nothing produced.  Discovery says yes and the
     * decode says no, which is the shape a truncated file has. */
    {
        blob       b;
        gty_raster *r;
        char       err[256] = {0};
        size_t     hdr;
        int        page;

        build(&b, 2, 0);
        for (page = 0; page < 6; page++) {
            if (page % 3 == 2) continue;          /* leave `mag` alone */
            hdr = OFF_DATA + (size_t)page * PAGE + 72;
            /* cs, the chunk's total size including its twelve-byte
               header.  Thirteen is past the reader's `cs <= 12` floor and
               far short of the eighty bytes the chunk claims to hold. */
            b.d[hdr + 4] = 13;
            b.d[hdr + 5] = b.d[hdr + 6] = b.d[hdr + 7] = 0;
        }
        save(&b, TMPGDB);
        free(b.d);

        r = gty_raster_open(TMPGDB, err, (int)sizeof err);
        CHECK(r == NULL);
        if (r) { gty_raster_close(r); gty_file_remove(TMPGDB); }
        else {
            if (strstr(err, "would not decode") == NULL)
                printf("  short chunk said: %s\n", err);
            CHECK(strstr(err, "would not decode") != NULL);
            CHECK(strstr(err, "no positions at all") == NULL);
            gty_file_remove(TMPGDB);
        }
    }
}

static void test_three_ways(void)
{
    static const char *MODE[] = { "uncompressed", "Size (zlib)",
                                  "Speed (chunked)" };
    double     first[NPTS * 2];
    int64_t    fw = 0, fh = 0;
    int        mode, i;

    gty_test_group("a database stored three ways reads back the same");

    for (mode = 0; mode < 3; mode++) {
        blob       b;
        gty_raster *r;
        char       err[256] = {0};
        int64_t    x, y;
        int        k = 0;

        build(&b, mode, 0);
        save(&b, TMPGDB);
        free(b.d);

        r = gty_raster_open(TMPGDB, err, (int)sizeof err);
        if (!r) {
            printf("  %s: %s\n", MODE[mode], err);
            CHECK(0);
            continue;
        }

        /* Ten samples ten meters apart on two lines ten meters apart: a
           ten-by-two grid at a ten-meter cell, which is the survey's own
           spacing rather than a number this reader invented. */
        CHECK(r->width == NPTS);
        CHECK(r->height == 2);
        CHECK(r->nbands == 1);            /* X and Y are position, not data */
        CHECK(strcmp(r->dtname, "float64") == 0);
        CHECK_NEAR(r->gt.a[1], (double)STEP, 1e-9);
        CHECK_NEAR(r->gt.a[5], -(double)STEP, 1e-9);
        /* The origin is half a cell out from the extreme reading, because a
           reading sits in the middle of its cell and not on the corner. */
        CHECK_NEAR(r->gt.a[0], ORIGIN_X - STEP * 0.5, 1e-6);
        CHECK_NEAR(r->gt.a[3], ORIGIN_Y + STEP + STEP * 0.5, 1e-6);

        for (y = 0; y < r->height; y++)
            for (x = 0; x < r->width; x++)
                if (k < NPTS * 2) first[k++] = mode == 0
                                             ? (double)cell(r, x, y)
                                             : (double)cell(r, x, y);

        if (mode == 0) {
            fw = r->width;
            fh = r->height;
            /* The value is the sample index along the line, so cell (i, *)
               must read i.  A transposed grid, an off-by-one in the binning
               or a coordinate channel read as the wrong column all show up
               here as a number that is not its own column. */
            for (x = 0; x < r->width; x++) {
                CHECK_NEAR((double)cell(r, x, 0), (double)x, 1e-6);
                CHECK_NEAR((double)cell(r, x, 1), (double)x, 1e-6);
            }
        } else {
            CHECK(r->width == fw && r->height == fh);
            for (i = 0; i < NPTS * 2; i++) {
                double v = (double)cell(r, i % NPTS, i / NPTS);
                if (!(fabs(v - first[i]) <= 1e-9)) {
                    printf("  %s: cell %d is %g, uncompressed had %g\n",
                           MODE[mode], i, v, first[i]);
                    CHECK(0);
                } else {
                    CHECK(1);
                }
            }
        }
        gty_raster_close(r);
    }
    remove(TMPGDB);
}

/* The coordinate system the file describes, rather than a code it does not
 * carry.  A GDB never names an EPSG number: it spells the projection out, so
 * the only way to read a position off one in degrees is to build the
 * projection from what the registry says. */
static void test_coordinate_system(void)
{
    blob       b;
    gty_raster *r;
    char       err[256] = {0};

    gty_test_group("the coordinate system a database spells out");

    build(&b, 0, 1);
    save(&b, TMPGDB);
    free(b.d);

    r = gty_raster_open(TMPGDB, err, (int)sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); remove(TMPGDB); return; }

    CHECK(strcmp(r->crs, "WGS 84 / UTM zone 55S") == 0);
    CHECK(r->has_proj == 1);

    /* Central meridian 147, false easting 500000, false northing 10000000:
       that is UTM zone 55 south, and the origin of the survey is on the
       central meridian by construction.  If the parameters were read in the
       wrong order this lands somewhere else entirely. */
    if (r->has_proj) {
        double lon = 0, lat = 0;

        CHECK(gty_proj_to_lonlat(&r->proj, (double)ORIGIN_X,
                                (double)ORIGIN_Y, &lon, &lat) == 0);
        CHECK_NEAR(lon, 147.0, 1e-6);
        CHECK_NEAR(lat, -27.1, 0.2);
    }

    gty_raster_close(r);
    remove(TMPGDB);
}

/* Which columns hold position, and which are readings. */
/* The log counts bands the way the reader of it does.
 *
   Everything a user types and reads numbers bands from one -- app.c says
   so where :band applies the rule, "because that is what every other tool
   does" -- and the log had the raster's own index.  A survey whose status
   line said "band 24 of 24, final_mag" was logged as "gridded band 23
   (final_mag)", so the one line naming what had just been read disagreed
   with every other line about which band it was.

   Both are checked: gridding on open is band one and the switch below is
   band two, so an off-by-one either way shows. */
static void test_the_log_counts_bands_from_one(void)
{
    static const char LOGNAME[] = "gty_test_gdblog.log";
    blob       b;
    gty_raster *r;
    char       err[256] = {0};

    gty_test_group("the log counts bands from one");

    build(&b, 0, 0);
    write_channel(&b, 3, "radar_alt", 5);
    {
        double alt[NPTS];
        int i;
        for (i = 0; i < NPTS; i++) alt[i] = 100.0 + i;
        write_block(&b, 6, 0, 3, alt, NPTS, 0);
        write_block(&b, 7, 1, 3, alt, NPTS, 0);
    }
    save(&b, TMPGDB);
    free(b.d);

    gty_file_remove(LOGNAME);
    gty_log_open(LOGNAME);

    r = gty_raster_open(TMPGDB, err, (int)sizeof err);
    if (!r) {
        printf("  %s\n", err);
        CHECK(0);
        gty_log_close();
        gty_file_remove(LOGNAME);
        remove(TMPGDB);
        return;
    }
    CHECK(gty_raster_select_band(r, 1) == 0);
    gty_raster_close(r);
    gty_log_close();

    {
        gty_file *f = gty_file_open_read(LOGNAME);
        static char buf[8192];
        int64_t     n;

        CHECK(f != NULL);
        if (f) {
            n = gty_file_size(f);
            if (n > (int64_t)sizeof buf - 1) n = (int64_t)sizeof buf - 1;
            CHECK(gty_file_pread(f, buf, (size_t)n, 0) == 0);
            buf[n] = 0;
            gty_file_close(f);

            CHECK(strstr(buf, "gridded band 1 (mag)") != NULL);
            CHECK(strstr(buf, "gridded band 2 (radar_alt)") != NULL);
            /* And never the index it used to print. */
            CHECK(strstr(buf, "gridded band 0") == NULL);
        }
    }

    gty_file_remove(LOGNAME);
    remove(TMPGDB);
}

static void test_bands(void)
{
    blob       b;
    gty_raster *r;
    char       err[256] = {0};

    gty_test_group("channels become bands, by name");

    build(&b, 0, 0);
    /* A fourth channel, so there is more than one band to choose between. */
    write_channel(&b, 3, "radar_alt", 5);
    {
        double alt[NPTS];
        int i;
        for (i = 0; i < NPTS; i++) alt[i] = 100.0 + i;
        write_block(&b, 6, 0, 3, alt, NPTS, 0);
        write_block(&b, 7, 1, 3, alt, NPTS, 0);
    }
    save(&b, TMPGDB);
    free(b.d);

    r = gty_raster_open(TMPGDB, err, (int)sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); remove(TMPGDB); return; }

    CHECK(r->nbands == 2);
    CHECK(gty_raster_band_name(r, 0) != NULL);
    if (gty_raster_band_name(r, 0))
        CHECK(strcmp(gty_raster_band_name(r, 0), "mag") == 0);
    if (gty_raster_band_name(r, 1))
        CHECK(strcmp(gty_raster_band_name(r, 1), "radar_alt") == 0);

    /* Switching band re-grids that channel, and the values change with it --
       otherwise a two-channel survey shows one channel twice. */
    CHECK_NEAR((double)cell(r, 3, 0), 3.0, 1e-6);
    CHECK(gty_raster_select_band(r, 1) == 0);
    CHECK_NEAR((double)cell(r, 3, 0), 103.0, 1e-6);
    CHECK(gty_raster_select_band(r, 0) == 0);
    CHECK_NEAR((double)cell(r, 3, 0), 3.0, 1e-6);

    gty_raster_close(r);
    remove(TMPGDB);
}

/* Geosoft's no-data values are part of the format rather than a convention,
 * and the first row of a channel is usually one of them.  A reader that took
 * them for readings would put -1e32 in the color range and make every real
 * value the same shade. */
static void test_dummies(void)
{
    blob       b;
    gty_raster *r;
    char       err[256] = {0};
    double     xs[NPTS], ys[NPTS], vs[NPTS];
    int        i;

    gty_test_group("Geosoft's no-data values are not readings");

    memset(&b, 0, sizeof b);
    write_header(&b, 0);
    write_channel(&b, 0, "X", 5);
    write_channel(&b, 1, "Y", 5);
    write_channel(&b, 2, "mag", 5);
    write_line(&b, 0, "L10");

    for (i = 0; i < NPTS; i++) {
        xs[i] = ORIGIN_X + i * STEP;
        ys[i] = ORIGIN_Y;
        vs[i] = 50.0;
    }
    /* The leading row a Geosoft writer emits, and one gap in the middle. */
    xs[0] = ys[0] = vs[0] = -1e32;
    vs[5] = -1e32;

    write_block(&b, 0, 0, 0, xs, NPTS, 0);
    write_block(&b, 1, 0, 1, ys, NPTS, 0);
    write_block(&b, 2, 0, 2, vs, NPTS, 0);
    save(&b, TMPGDB);
    free(b.d);

    r = gty_raster_open(TMPGDB, err, (int)sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); remove(TMPGDB); return; }

    /* Nine readings starting at x = 500010, so the grid is nine wide and its
       origin is not the dummy's -1e32. */
    CHECK(r->width == NPTS - 1);
    CHECK_NEAR(r->gt.a[0], ORIGIN_X + STEP - STEP * 0.5, 1e-6);
    {
        double lo = 0, hi = 0;
        CHECK(gty_raster_estimate_range(r, &lo, &hi) == 0);
        CHECK(lo > -1e30);
        CHECK_NEAR(lo, 50.0, 1e-6);
        CHECK_NEAR(hi, 50.0, 1e-6);
    }
    gty_raster_close(r);
    remove(TMPGDB);
}

/* What a database that cannot be drawn says about itself.  These are the
 * common shapes -- a table of computed columns with no survey positions in
 * it, and a file that is only a flight path -- and in both cases the useful
 * message names the channels the file does have. */
static void test_refusals(void)
{
    blob       b;
    gty_raster *r;
    char       err[256];

    gty_test_group("a database that cannot be drawn says why");

    /* No position channels at all. */
    memset(&b, 0, sizeof b);
    write_header(&b, 0);
    write_channel(&b, 0, "ramp", 5);
    write_channel(&b, 1, "noise", 5);
    write_line(&b, 0, "L10");
    {
        double v[NPTS];
        int i;
        for (i = 0; i < NPTS; i++) v[i] = i;
        write_block(&b, 0, 0, 0, v, NPTS, 0);
        write_block(&b, 1, 0, 1, v, NPTS, 0);
    }
    save(&b, TMPGDB);
    free(b.d);

    err[0] = 0;
    r = gty_raster_open(TMPGDB, err, (int)sizeof err);
    CHECK(r == NULL);
    CHECK(err[0] != 0);
    /* It must name what the file holds: "no position channels" alone sends
       somebody back to the file with nothing to look for. */
    CHECK(strstr(err, "ramp") != NULL);
    CHECK(strstr(err, "noise") != NULL);
    gty_raster_close(r);

    /* Position channels and nothing else. */
    memset(&b, 0, sizeof b);
    write_header(&b, 0);
    write_channel(&b, 0, "X", 5);
    write_channel(&b, 1, "Y", 5);
    write_line(&b, 0, "L10");
    {
        double xs[NPTS], ys[NPTS];
        int i;
        for (i = 0; i < NPTS; i++) { xs[i] = 500000 + i; ys[i] = 7000000; }
        write_block(&b, 0, 0, 0, xs, NPTS, 0);
        write_block(&b, 1, 0, 1, ys, NPTS, 0);
    }
    save(&b, TMPGDB);
    free(b.d);

    err[0] = 0;
    r = gty_raster_open(TMPGDB, err, (int)sizeof err);
    CHECK(r == NULL);
    CHECK(strstr(err, "X") != NULL && strstr(err, "Y") != NULL);
    CHECK(strstr(err, "flight path") != NULL);
    gty_raster_close(r);

    /* Something that starts like a database and is not one.  The message is
       compared rather than merely required to exist: with the length check
       taken out the file is still refused, by the read that follows it, so
       "some error happened" cannot tell the two apart. */
    {
        FILE *f = fopen(TMPGDB, "wb");
        int   k;

        /* Long enough to be dispatched here -- gty_raster_open refuses
           anything under eight bytes on its own -- and shorter than the 124
           bytes of header this reader needs, so it is this reader's length
           check that answers. */
        if (f) {
            fwrite("!CBD", 1, 4, f);
            for (k = 4; k < 104; k++) fputc(0, f);
            fclose(f);
        }
    }
    err[0] = 0;
    r = gty_raster_open(TMPGDB, err, (int)sizeof err);
    CHECK(r == NULL);
    CHECK(strstr(err, "too short") != NULL);
    gty_raster_close(r);

    /* A file long enough to read but not a database.  gty_raster_open picks a
       reader by the magic, so the only way to the magic check inside this one
       is to call it directly -- and until this existed, deleting that check
       changed no result in the suite. */
    {
        FILE *f = fopen(TMPGDB, "wb");
        int   k;

        if (f) {
            for (k = 0; k < 4096; k++) fputc((k * 7 + 1) & 0xff, f);
            fclose(f);
        }
        err[0] = 0;
        r = gty_gdb_open(TMPGDB, err, (int)sizeof err);
        CHECK(r == NULL);
        CHECK(strstr(err, "not a Geosoft database") != NULL);
        if (r) gty_raster_close(r);
    }

    /* A header that declares no channel capacity.  Every block's symbol id is
       a line number times that capacity plus a channel number, so without it
       nothing can be attributed to anything -- and the answer has to say so
       rather than grid whichever column the arithmetic lands on. */
    {
        double v[NPTS];
        int    i;

        memset(&b, 0, sizeof b);
        write_header(&b, 0);
        put_i32(&b, 92, 0);
        write_channel(&b, 0, "X", 5);
        write_channel(&b, 1, "Y", 5);
        write_line(&b, 0, "L10");
        for (i = 0; i < NPTS; i++) v[i] = 500000 + i;
        write_block(&b, 0, 0, 0, v, NPTS, 0);
        for (i = 0; i < NPTS; i++) v[i] = 7000000;
        write_block(&b, 1, 0, 1, v, NPTS, 0);
        save(&b, TMPGDB);
        free(b.d);

        err[0] = 0;
        r = gty_raster_open(TMPGDB, err, (int)sizeof err);
        CHECK(r == NULL);
        CHECK(strstr(err, "channel capacity") != NULL);
        if (r) gty_raster_close(r);
    }

    /* Positions that are all Geosoft's no-data value.  The channels are
       there, the blocks decode, and there is still nowhere to put anything;
       a reader that counted rows rather than readings would grid an empty
       extent and draw nothing, with no explanation. */
    {
        double v[NPTS];
        int    i;

        memset(&b, 0, sizeof b);
        write_header(&b, 0);
        write_channel(&b, 0, "X", 5);
        write_channel(&b, 1, "Y", 5);
        write_channel(&b, 2, "mag", 5);
        write_line(&b, 0, "L10");
        for (i = 0; i < NPTS; i++) v[i] = -1e32;
        write_block(&b, 0, 0, 0, v, NPTS, 0);
        write_block(&b, 1, 0, 1, v, NPTS, 0);
        for (i = 0; i < NPTS; i++) v[i] = i;
        write_block(&b, 2, 0, 2, v, NPTS, 0);
        save(&b, TMPGDB);
        free(b.d);

        err[0] = 0;
        r = gty_raster_open(TMPGDB, err, (int)sizeof err);
        CHECK(r == NULL);
        if (!strstr(err, "no-data"))
            printf("  all-dummy positions said: %s\n", err);
        CHECK(strstr(err, "no-data") != NULL);
        if (r) gty_raster_close(r);
    }

    /* Every reading at one place.  A survey that never moved has no extent,
       and a grid of no extent is a division by zero somewhere further on. */
    {
        double v[NPTS];
        int    i;

        memset(&b, 0, sizeof b);
        write_header(&b, 0);
        write_channel(&b, 0, "X", 5);
        write_channel(&b, 1, "Y", 5);
        write_channel(&b, 2, "mag", 5);
        write_line(&b, 0, "L10");
        for (i = 0; i < NPTS; i++) v[i] = 500000;
        write_block(&b, 0, 0, 0, v, NPTS, 0);
        for (i = 0; i < NPTS; i++) v[i] = 7000000;
        write_block(&b, 1, 0, 1, v, NPTS, 0);
        for (i = 0; i < NPTS; i++) v[i] = i;
        write_block(&b, 2, 0, 2, v, NPTS, 0);
        save(&b, TMPGDB);
        free(b.d);

        err[0] = 0;
        r = gty_raster_open(TMPGDB, err, (int)sizeof err);
        CHECK(r == NULL);
        if (!strstr(err, "same place"))
            printf("  a survey that never moved said: %s\n", err);
        CHECK(strstr(err, "same place") != NULL);
        if (r) gty_raster_close(r);
    }

    remove(TMPGDB);
}

/* Speed compression, on the example the format's documentation works through.
 *
 * A control word of 0xff00 is eight literals followed by eight copies: the
 * eight bytes of one double, then eight back-references each re-emitting the
 * value eight bytes back.  That is how a run of one repeated number is
 * stored, and it is also the case a decoder gets wrong by using memcpy --
 * the copy overlaps the end of the output it is reading from. */
static void test_speed(void)
{
    uint8_t stream[2 + 8 + 16];
    uint8_t out[72];
    double  want = 3.14159265358979;
    int     i;

    gty_test_group("Speed decompression");

    stream[0] = 0x00;                    /* low eight bits clear: literals */
    stream[1] = 0xff;                    /* high eight set: copies         */
    memcpy(stream + 2, &want, 8);
    for (i = 0; i < 8; i++) {
        /* offset 8, length 8: (c1 & 0x0f) + 1 == 8, and c2 == 8. */
        stream[10 + i * 2] = 0x07;
        stream[11 + i * 2] = 0x08;
    }

    CHECK(gty_gdb_speed_decompress(stream, sizeof stream, out, 72) == 72);
    for (i = 0; i < 9; i++) {
        double got;
        memcpy(&got, out + i * 8, 8);
        CHECK_NEAR(got, want, 0);
    }

    /* Stopping early is normal -- the last group of a real stream is only
       partly consumed -- but running out of input while the output is still
       short is not, and must be refused rather than padded. */
    CHECK(gty_gdb_speed_decompress(stream, sizeof stream, out, 16) == 16);
    CHECK(gty_gdb_speed_decompress(stream, 4, out, 72) == -1);

    /* A run, which is the case that actually overlaps.
     *
     * The example above has offset 8 and length 8, so the bytes being read
     * end exactly where the bytes being written begin and nothing overlaps --
     * which means it does not test what it looks like it tests.  A copy of
     * length 16 at offset 1 does: it repeats one byte sixteen times by
     * reading output that does not exist yet when the copy starts.  This is
     * the case a decoder gets wrong by reaching for memmove, and it is how
     * every constant channel in a real database is stored. */
    {
        uint8_t run[2 + 1 + 2];
        uint8_t got[17];
        int     j;

        run[0] = 0x02;                   /* item 0 literal, item 1 copy     */
        run[1] = 0x00;
        run[2] = 0x5a;
        run[3] = 0x0f;                   /* length (0x0f & 0x0f) + 1 == 16  */
        run[4] = 0x01;                   /* offset 1                        */
        CHECK(gty_gdb_speed_decompress(run, sizeof run, got, 17) == 17);
        for (j = 0; j < 17; j++) CHECK(got[j] == 0x5a);
    }

    /* A back-reference before the start of the output is corruption, and a
       decoder that allowed it would read whatever was in the buffer. */
    stream[0] = 0x01;                    /* first item is a copy            */
    CHECK(gty_gdb_speed_decompress(stream, sizeof stream, out, 72) == -1);

    /* A copy longer than the room left for it.
     *
       The length is four bits of a byte in the stream, so a damaged one can
       always ask for more than the block owes -- and the block size comes
       from the file too.  The copy is clipped to what is left rather than
       refused, because a stream whose last group overshoots is otherwise
       well formed and this is how it ends.  What must not happen is the
       sixteen bytes being written into a buffer with four left.

       Checked by the length coming back rather than by the overrun, which
       only the sanitizer build can see: without the clip the decoder returns
       twenty for a buffer of eight, and the canary here says the same thing
       in an ordinary build. */
    {
        uint8_t buf[24];
        int64_t got;
        int     j;

        memset(buf, 0xa5, sizeof buf);
        stream[0] = 0x10;                /* items 0..3 literal, item 4 copy */
        stream[1] = 0x00;
        stream[2] = 'A'; stream[3] = 'B'; stream[4] = 'C'; stream[5] = 'D';
        stream[6] = 0x0f;                /* length 16                       */
        stream[7] = 0x04;                /* offset 4                        */

        got = gty_gdb_speed_decompress(stream, sizeof stream, buf, 8);
        if (got != 8) printf("  a copy past the end returned %lld\n",
                             (long long)got);
        CHECK(got == 8);
        for (j = 8; j < (int)sizeof buf; j++) CHECK(buf[j] == 0xa5);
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

static int unit_is(const gty_raster *r, int band, const char *want)
{
    const char *u = gty_meta_unit_of(r->meta, band);

    return want ? u && strcmp(u, want) == 0 : u == NULL;
}

/* A registry with an owner: its page, and the symbol that says whose it is.
   Symbols are numbered blobs first and channels after, in one table. */
enum { BLOBS = 4 };

static void write_owned(blob *b, int slot, const char *owner,
                        const char *const (*kv)[2], int n)
{
    size_t at = OFF_DATA + (size_t)(10 + slot * 2) * PAGE;
    int    i;

    put_name(b, OFF_CHANS - (size_t)(BLOBS - slot) * 128, owner);
    put(b, at, "\xcc\xcc\x00\xff", 4);
    put_i32(b, at + 12, 8 * CHANS_MAX + slot);
    put(b, at + 96, "REG ", 4);
    put(b, at + 112, "VV  ", 4);
    put_i32(b, at + 120, -256);
    put_i32(b, at + 124, n);
    for (i = 0; i < n; i++) {
        size_t k = at + 128 + (size_t)i * 256, len = strlen(kv[i][0]) + 1;

        put(b, k, kv[i][0], len);
        put(b, k + len, kv[i][1], strlen(kv[i][1]) + 1);
        put_i32(b, k + 252, 0);
    }
}

static gty_raster *open_built(blob *b)
{
    char        err[256] = { 0 };
    gty_raster *r;

    save(b, TMPGDB);
    free(b->d);
    r = gty_raster_open(TMPGDB, err, (int)sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); }
    return r;
}

/* Units, labels and formulas belong to a channel, and which one is worked out
   through two tables.  Everything here is about landing on the right one. */
static void test_what_it_says(void)
{
    static const char *const MAG[][2] = {
        { "LABEL", "Total field" }, { "UNITS", "nT" },
        { "FORMULA", "raw - base" }
    };
    static const char *const XCH[][2] = { { "UNITS", "m" } };
    static const char *const LOST[][2] = { { "UNITS", "cps" } };
    static const char *const DB[][2] = { { "OWNER", "a survey" } };
    blob        b;
    gty_raster *r;

    gty_test_group("what a database says about its channels and lines");
    build(&b, 0, 0);
    put_i32(&b, 76, BLOBS);
    write_owned(&b, 0, "__6", MAG, 3);          /* 4 + 2: mag               */
    write_owned(&b, 1, "__4", XCH, 1);          /* X, which is not a band   */
    write_owned(&b, 2, "__99", LOST, 1);        /* no such channel          */
    write_owned(&b, 3, "__dbreg", DB, 1);
    write_channel(&b, 3, "clock", 5);
    put_i16(&b, OFF_CHANS + 3 * 128 + 84, 2);
    write_channel(&b, 4, "day", -11);
    put_f64(&b, OFF_LINES + 84, 2022.0 + 256.0 / 365.0);
    put_i32(&b, OFF_LINES + 96, 0);
    put_i32(&b, OFF_LINES + 100, 7);
    put_f64(&b, OFF_LINES + 128 + 84, 2024.0 + 60.0 / 366.0);
    put_i32(&b, OFF_LINES + 128 + 96, 2);
    put_i32(&b, OFF_LINES + 128 + 100, 12);
    r = open_built(&b);
    if (r) {
        CHECK(strcmp(gty_raster_band_name(r, 0), "mag") == 0);
        CHECK(unit_is(r, 0, "nT"));
        CHECK(unit_is(r, 1, NULL));
        CHECK(strcmp(said(r, "mag/LABEL"), "Total field") == 0);
        CHECK(strcmp(said(r, "mag/FORMULA"), "raw - base") == 0);
        CHECK(strcmp(said(r, "X/UNITS"), "m") == 0);
        CHECK(strcmp(said(r, "OWNER"), "a survey") == 0);
        CHECK(strcmp(said(r, "clock/format"), "time") == 0);
        CHECK(strstr(said(r, "day/type"), "text, 10 wide") != NULL);
        CHECK(strcmp(said(r, "lines"),
                     "2, L10 to L20, 1 of them tie lines") == 0);
        /* The day after the 256th, and the 61st of a leap year. */
        CHECK(strcmp(said(r, "flown"), "2022-09-14 to 2024-03-01") == 0);
        CHECK(strcmp(said(r, "flights"), "7 to 12") == 0);
        gty_raster_close(r);
    }

    /* A count nobody could have written is not believed. */
    build(&b, 0, 0);
    put_i32(&b, 76, BLOBS);
    write_owned(&b, 0, "__6", MAG, 3);
    put_i32(&b, OFF_DATA + 10 * PAGE + 124, 0x7fffffff);
    r = open_built(&b);
    if (r) {
        CHECK(!said(r, "mag/LABEL")[0]);
        CHECK(!said(r, "flown")[0]);            /* and no date was given */
        gty_raster_close(r);
    }
}

/* A unit that is not the meter: the system keeps its name and is not used.
   And the columns that hold position, when only the display pair names them. */
static void test_feet_and_position(void)
{
    blob        b;
    gty_raster *r;

    gty_test_group("positions in feet, and which columns they are");
    build(&b, 0, 1);
    write_reg(&b, 4, "_PJ_UNITS", "ft,0.3048");
    r = open_built(&b);
    if (r) {
        CHECK(!r->has_proj);
        CHECK(strcmp(r->crs, "WGS 84 / UTM zone 55S") == 0);
        gty_raster_close(r);
    }

    build(&b, 0, 0);
    write_channel(&b, 0, "P1", 5);
    write_channel(&b, 1, "P2", 5);
    write_reg(&b, 0, "DB_CHAN_X", "P1");
    write_reg(&b, 1, "DB_CHAN_Y", "P2");
    r = open_built(&b);
    if (r) {
        CHECK(r->nbands == 1);
        CHECK_NEAR(r->gt.a[0], ORIGIN_X, 2.0 * STEP);
        gty_raster_close(r);
    }
}

void gty_tests_gdb(void)
{
    test_what_it_says();
    test_feet_and_position();
    test_speed();
    test_three_ways();
    test_a_block_that_will_not_decode();
    test_coordinate_system();
    test_bands();
    test_the_log_counts_bands_from_one();
    test_dummies();
    test_refusals();
    remove(TMPGDB);
}
