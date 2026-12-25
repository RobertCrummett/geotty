/* test_hdf5.c -- HDF5, and NetCDF-4 inside it.
 *
 * Every file here was written by the HDF5 or NetCDF library
 * (tools/mkhdf5fixtures.py) and holds one array, row * 100 + column, kept in
 * as many ways as the format has.  So most of what follows is one check run
 * over many files, and what it checks is every sample.
 */
#include "test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/hdf5.h"
#include "data/meta.h"
#include "data/raster.h"
#include "geo/geo.h"
#include "platform/platform.h"
#include "util/inflate.h"
#include "util/util.h"

#include "hdf5_fixtures.h"

#define H5F "gty_test.h5"

static uint8_t *raw_of(const unsigned char *z, size_t zn, size_t n)
{
    uint8_t *b = gty_xmalloc(n);

    CHECK(gty_inflate_zlib(z, zn, b, n) == (int64_t)n);
    return b;
}
#define RAW(name) raw_of(name, sizeof name, name##_RAW)

static void put_file(const void *p, size_t n)
{
    FILE *f = fopen(H5F, "wb");

    if (!f) { CHECK(0); return; }
    fwrite(p, 1, n, f);
    fclose(f);
}

/* Takes the bytes and frees them. */
static gty_raster *open_raw(uint8_t *b, size_t n, char *err)
{
    put_file(b, n);
    free(b);
    err[0] = 0;
    return gty_raster_open(H5F, err, 512);
}

/* The value at a cell of the picture, whichever tile it is in. */
static float sample(gty_raster *r, int64_t x, int64_t y)
{
    static float t[256 * 256];

    if (gty_raster_read_tile(r, 0, x / 256, y / 256, t) != 0) return -12345.0f;
    return t[(y % 256) * r->tile_w + x % 256];
}

static int band_called(const gty_raster *r, const char *name)
{
    int i;

    for (i = 0; i < r->nbands; i++)
        if (strcmp(gty_raster_band_name(r, i), name) == 0) return i;
    return -1;
}

/* What the file says under this key, or "". */
static const char *said(const gty_raster *r, const char *key)
{
    int i;

    for (i = 0; i < gty_meta_count(r->meta); i++)
        if (strcmp(gty_meta_key(r->meta, i), key) == 0)
            return gty_meta_value(r->meta, i);
    return "";
}

/* How many cells of the band differ from `want`. */
static int wrong(gty_raster *r, float (*want)(int x, int y))
{
    float *t = gty_xmalloc((size_t)r->tile_w * (size_t)r->tile_h * sizeof *t);
    int    bad = 0, x, y;

    CHECK(gty_raster_read_tile(r, 0, 0, 0, t) == 0);
    for (y = 0; y < r->height; y++)
        for (x = 0; x < r->width; x++)
            bad += !(t[y * r->tile_w + x] == want(x, y));
    free(t);
    return bad;
}

static float plain(int x, int y) { return (float)(y * 100 + x); }
static float half(int x, int y)  { return plain(x, y) / 2; }
static float part(int x, int y)
{
    return y >= 4 && y < 9 && x >= 8 && x < 29 ? plain(x, y) : -5.0f;
}

/* -------------------------------------------------------- how it is kept */

static void test_old(void)
{
    char        err[512];
    gty_raster *r = open_raw(RAW(HDF5_OLD), HDF5_OLD_RAW, err);

    gty_test_group("hdf5: symbol tables and version 1 B-trees");
    if (!r) { printf("  %s\n", err); CHECK(0); return; }

    /* Three, although one of the groups holds a link back to the root. */
    CHECK(r->nbands == 3);
    CHECK(r->width == 30 && r->height == 20);

    /* Two bytes, high byte first, shuffled and packed and checked. */
    CHECK(gty_raster_select_band(r, band_called(r, "group/inner")) == 0);
    CHECK(strcmp(r->dtname, "int16") == 0);
    CHECK(r->scaled && r->scale == 0.5);
    CHECK(wrong(r, half) == 0);

    /* Mostly never written, which is the fill value and not zero. */
    CHECK(gty_raster_select_band(r, band_called(r, "part")) == 0);
    CHECK(wrong(r, part) == 0);

    CHECK(gty_raster_select_band(r, band_called(r, "whole")) == 0);
    CHECK(strcmp(r->dtname, "float32") == 0);
    CHECK(wrong(r, plain) == 0);

    /* Nothing in it says where it is. */
    CHECK(gty_gt_is_identity(&r->gt) && r->crs[0] == 0);
    gty_raster_close(r);
    gty_file_remove(H5F);
}

static void test_indexes(void)
{
    static const char *const NAME[] = {
        "single", "fixed", "ext0", "ext1", "tree",
        "singlez", "fixedz", "ext0z", "ext1z", "treez", "implicit"
    };
    char        err[512];
    gty_raster *r = open_raw(RAW(HDF5_NEW), HDF5_NEW_RAW, err);
    size_t      i;

    gty_test_group("hdf5: every index a chunk can be found by");
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(r->nbands == (int)(sizeof NAME / sizeof NAME[0]));
    for (i = 0; i < sizeof NAME / sizeof NAME[0]; i++) {
        int bad;

        CHECK(gty_raster_select_band(r, band_called(r, NAME[i])) == 0);
        bad = wrong(r, plain);
        if (bad) printf("  %s: %d samples wrong\n", NAME[i], bad);
        CHECK(bad == 0);
    }
    gty_raster_close(r);

    /* An array of chunks long enough to be in pages, and with a page that
       nothing was ever written to. */
    r = open_raw(RAW(HDF5_PAGED), HDF5_PAGED_RAW, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(r->width == 40 && r->height == 33);
    CHECK(sample(r, 0, 0) == 0.0f);
    CHECK(sample(r, 39, 25) == 0.0f);
    CHECK(sample(r, 0, 26) == 2600.0f);
    CHECK(sample(r, 39, 32) == 3239.0f);
    gty_raster_close(r);

    /* The same of the kind that grows, 136,200 chunks along it: the map of
       which pages exist is packed there in a way the specification does not
       mention. */
    r = open_raw(RAW(HDF5_PAGED_EXT), HDF5_PAGED_EXT_RAW, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(sample(r, 136199, 0) == -1.0f);
    CHECK(sample(r, 136200, 0) == 136200.0f);
    CHECK(sample(r, 136229, 1) == 136329.0f);
    CHECK(sample(r, 136230, 1) == -1.0f);
    CHECK(sample(r, 0, 0) == -1.0f);
    gty_raster_close(r);

    /* And no chunks at all: in the header, behind 512 bytes of somebody
       else's. */
    r = open_raw(RAW(HDF5_BEHIND), HDF5_BEHIND_RAW, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(wrong(r, plain) == 0);
    gty_raster_close(r);
    gty_file_remove(H5F);
}

/* The nth layout message rewritten as HDF5 1.6.2 and before wrote it, which
   no library does any more.  It is the longer of the two for a chunked
   array and for a compact one, so it takes the room of the message after
   it, which is the time of writing. */
static void backdate(uint8_t *b, size_t n, int nth, int ver)
{
    static const uint8_t DIMS[8] = { 20, 0, 0, 0, 30, 0, 0, 0 };
    uint8_t m[32];
    size_t  i;

    for (i = 8; i + 1300 < n; i++)
        if (b[i - 8] == 8 && !b[i - 7] && !b[i - 3] && !b[i - 2] &&
            !b[i - 1] && b[i] == 3 && b[i + 1] < 3 && nth-- == 0) break;
    CHECK(i + 1300 < n);
    if (i + 1300 >= n) return;
    memcpy(m, b + i, sizeof m);
    CHECK(m[1] == 1 || b[i + b[i - 6] + (b[i - 5] << 8)] == 18);
    if (m[1] == 0) memmove(b + i + 20, b + i + 4, 1200);
    b[i] = (uint8_t)ver;
    b[i + 1] = 2;
    b[i + 2] = m[1];
    memset(b + i + 3, 0, 5);
    if (m[1] == 1) {
        memcpy(b + i + 8, m + 2, 8);
        memcpy(b + i + 16, DIMS, 8);
        return;
    }
    b[i - 6] += 16;
    if (m[1] == 2) {
        b[i + 1] = m[2];
        memcpy(b + i + 8, m + 3, 20);
        return;
    }
    memcpy(b + i + 8, DIMS, 8);
    memcpy(b + i + 16, m + 2, 2);
    memset(b + i + 18, 0, 2);
}

static void test_older_still(void)
{
    char        err[512];
    uint8_t    *b = RAW(HDF5_OLD), *more;
    gty_raster *r;
    size_t      by;

    gty_test_group("hdf5: layouts from before 1.6.3");
    backdate(b, HDF5_OLD_RAW, 2, 1);
    backdate(b, HDF5_OLD_RAW, 1, 2);
    backdate(b, HDF5_OLD_RAW, 0, 1);
    r = open_raw(b, HDF5_OLD_RAW, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(r->nbands == 3);
    CHECK(gty_raster_select_band(r, band_called(r, "group/inner")) == 0);
    CHECK(wrong(r, half) == 0);
    CHECK(gty_raster_select_band(r, band_called(r, "part")) == 0);
    CHECK(wrong(r, part) == 0);
    CHECK(gty_raster_select_band(r, band_called(r, "whole")) == 0);
    CHECK(wrong(r, plain) == 0);
    gty_raster_close(r);

    b = RAW(HDF5_BEHIND);
    backdate(b, HDF5_BEHIND_RAW, 0, 1);
    r = open_raw(b, HDF5_BEHIND_RAW, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(wrong(r, plain) == 0);
    gty_raster_close(r);

    /* Behind 1,024 bytes, where the weather satellites' XML goes, and 2,048;
       and behind 4,096, which is not looked for. */
    for (by = 1024; by <= 4096; by *= 2) {
        b = RAW(HDF5_BEHIND);
        more = gty_xcalloc(by - 512 + HDF5_BEHIND_RAW, 1);
        memcpy(more, "<?xml version=\"1.0\"?>", 21);
        memcpy(more + by, b + 512, HDF5_BEHIND_RAW - 512);
        free(b);
        r = open_raw(more, by - 512 + HDF5_BEHIND_RAW, err);
        CHECK((r != NULL) == (by <= 2048));
        if (!r) continue;
        CHECK(wrong(r, plain) == 0);
        gty_raster_close(r);
    }
    gty_file_remove(H5F);
}

/* -------------------------------------------------------------- NetCDF-4 */

static void test_netcdf4(void)
{
    char        err[512];
    gty_raster *r = open_raw(RAW(HDF5_NETCDF), HDF5_NETCDF_RAW, err);
    float      *t;
    int         x, y, bad = 0;

    gty_test_group("hdf5: a NetCDF-4 file");
    if (!r) { printf("  %s\n", err); CHECK(0); return; }

    /* Dimensions by reference through a global heap, and fifteen attributes
       in a fractal one.  The edges of the latitudes are not a picture. */
    CHECK(strncmp(r->detail, "NetCDF-4, chunks 1x9x16, shuffle, deflate", 41) == 0);
    CHECK(r->nbands == 2);
    CHECK(strcmp(gty_raster_band_name(r, 1), "t2m 2001-01-01T06:00") == 0);
    CHECK(gty_raster_unit(r, 1) && strcmp(gty_raster_unit(r, 1), "K") == 0);
    CHECK(strcmp(said(r, "lat/bounds"), "lat_bnds") == 0);
    CHECK_NEAR(r->gt.a[0], 9.75, 1e-9);
    CHECK_NEAR(r->gt.a[1], 0.5, 1e-9);
    CHECK_NEAR(r->gt.a[3], 19.0, 1e-9);
    CHECK_NEAR(r->gt.a[5], -2.0, 1e-9);
    CHECK(gty_crs_is_geographic(r->crs));
    CHECK(r->scaled && r->scale == 0.25);
    CHECK(r->has_nodata && r->nodata == 507.0);

    CHECK(gty_raster_select_band(r, 1) == 0);
    t = gty_xmalloc((size_t)r->tile_w * (size_t)r->tile_h * sizeof *t);
    CHECK(gty_raster_read_tile(r, 0, 0, 0, t) == 0);
    for (y = 0; y < 20; y++)
        for (x = 0; x < 30; x++)
            bad += t[y * r->tile_w + x] != (plain(x, 19 - y) + 5000) / 4;
    CHECK(bad == 0);
    CHECK(gty_raster_select_band(r, 0) == 0);
    CHECK(gty_raster_read_tile(r, 0, 0, 0, t) == 0);
    CHECK(t[14 * r->tile_w + 7] != t[14 * r->tile_w + 7]);
    CHECK(t[14 * r->tile_w + 8] == 127.0f);
    free(t);
    gty_raster_close(r);
    gty_file_remove(H5F);
}

/* ------------------------------------------- what it says about itself */

static int entry(const gty_raster *r, const char *key)
{
    int i;

    for (i = 0; i < gty_meta_count(r->meta); i++)
        if (strcmp(gty_meta_key(r->meta, i), key) == 0) return i;
    return -1;
}

static void test_described(void)
{
    static const char *const MADE[] = {
        "zulu", "yankee", "xray", "whiskey", "victor", "uniform", "tango",
        "sierra", "romeo", "quebec"
    };
    char        err[512], key[32];
    const char *s;
    gty_raster *r = open_raw(RAW(HDF5_DESCRIBED), HDF5_DESCRIBED_RAW, err);
    int         i;

    gty_test_group("hdf5: what a file says about itself");
    if (!r) { printf("  %s\n", err); CHECK(0); return; }

    /* Strings by themselves and in a row, of the file and of a group. */
    CHECK(strcmp(said(r, "Conventions"), "ODIM_H5/V2_3") == 0);
    CHECK(strcmp(said(r, "nodes"), "one, two, three") == 0);
    CHECK(strcmp(said(r, "what/source"), "WMO:10410") == 0);

    /* In the order they were made and not the one a heap has them in, which
       is that of a hash.  The ninth is over 4 kB and is kept outside it. */
    for (i = 0; i < 10; i++) {
        snprintf(key, sizeof key, "how/%s", MADE[i]);
        CHECK(entry(r, key) >= 0 && entry(r, key) == entry(r, "how/zulu") + i);
    }
    s = said(r, "how/romeo");
    CHECK(strncmp(s, "long wind wind", 14) == 0);
    CHECK(strlen(s) > 900 && strcmp(s + strlen(s) - 4, " ...") == 0);

    /* HDF-EOS's text, a group to an entry. */
    CHECK(strcmp(said(r, "StructMetadata.0/GRID_1"),
                 "GridName=\"g\", XDim=30") == 0);
    CHECK(strcmp(said(r, "StructMetadata.0/GRID_1/DataField_1"),
                 "DataFieldName=\"z\"") == 0);

    /* What is not a picture has its value here. */
    CHECK(strcmp(said(r, "alone"), "7") == 0);
    CHECK(strcmp(said(r, "row"), "int32 [3], 1, 2, 3") == 0);

    /* Q comes before R and a quality flag does not come before radiance. */
    CHECK(r->nbands == 2 && band_called(r, "Radiance") == 0);
    CHECK(band_called(r, "QF1") == 1);
    CHECK(gty_raster_unit(r, 0) && strcmp(gty_raster_unit(r, 0), "W m-2") == 0);
    CHECK(!gty_raster_unit(r, 1));
    CHECK(wrong(r, plain) == 0);
    gty_raster_close(r);
    gty_file_remove(H5F);
}

/* ---------------------------------------------------- refusals and damage */

static size_t find(const uint8_t *b, size_t n, const char *sig, int nth)
{
    size_t i, k = strlen(sig);

    for (i = 0; i + k <= n; i++)
        if (memcmp(b + i, sig, k) == 0 && nth-- == 0) return i;
    return 0;
}

static void test_refusals(void)
{
    char        err[512];
    uint8_t    *b;
    gty_raster *r;
    size_t      at, i;

    gty_test_group("hdf5: what it will not read");

    CHECK(open_raw(RAW(HDF5_PACKED), HDF5_PACKED_RAW, err) == NULL);
    CHECK(strstr(err, "z is compressed with scale-offset packing") != NULL);
    CHECK(strstr(err, "h5repack") != NULL);

    CHECK(open_raw(RAW(HDF5_OLD), HDF5_OLD_RAW - 100, err) == NULL);
    CHECK(strstr(err, "cut short") != NULL);

    b = RAW(HDF5_OLD);
    b[8] = 9;
    CHECK(open_raw(b, HDF5_OLD_RAW, err) == NULL);
    CHECK(strstr(err, "superblock version 9") != NULL);

    /* A group whose B-tree's child is the tree itself. */
    b = RAW(HDF5_OLD);
    at = find(b, HDF5_OLD_RAW, "TREE", 0);
    CHECK(at > 0);
    b[at + 5] = 1;
    memcpy(b + at + 32, &(uint64_t){ at }, 8);
    r = open_raw(b, HDF5_OLD_RAW, err);
    CHECK(r == NULL && err[0] != 0);

    /* A checksum that is wrong is a tile that is not drawn, rather than one
       drawn wrong. */
    r = open_raw(RAW(HDF5_OLD), HDF5_OLD_RAW, err);
    if (r) {
        static float t[256 * 256];
        FILE        *f;
        uint32_t     size = 0;

        gty_raster_close(r);
        b = RAW(HDF5_OLD);
        /* The last chunk with a zlib header.  Its four bytes of checksum come
           after the stream, and those are what is spoiled: the stream itself
           is guarded by a checksum of its own and would hide this one.  How
           long the chunk is stands 32 bytes before its address in the tree. */
        for (at = HDF5_OLD_RAW - 2; at > 0; at--)
            if (b[at] == 0x78 && b[at + 1] == 0xda) break;
        for (i = 32; i + 8 <= HDF5_OLD_RAW; i++)
            if (memcmp(b + i, &(uint64_t){ at }, 8) == 0)
                memcpy(&size, b + i - 32, 4);
        CHECK(size > 4 && at + size <= HDF5_OLD_RAW);
        f = fopen(H5F, "r+b");
        if (f && size > 4) {
            fseek(f, (long)(at + size - 1), SEEK_SET);
            fputc(b[at + size - 1] ^ 0x10, f);
        }
        if (f) fclose(f);
        free(b);
        r = gty_raster_open(H5F, err, (int)sizeof err);
        CHECK(r != NULL);
        if (r) {
            CHECK(gty_raster_select_band(r, band_called(r, "part")) == 0);
            CHECK(gty_raster_read_tile(r, 0, 0, 0, t) != 0);
            gty_raster_close(r);
        }
    } else CHECK(0);
    gty_file_remove(H5F);
}

static void open_and_read(void)
{
    char        err[512] = { 0 };
    gty_raster *r = gty_hdf5_open(H5F, err, (int)sizeof err);

    if (r) {
        (void)sample(r, 0, 0);
        gty_raster_close(r);
    }
    CHECK(r != NULL || err[0] != 0);
}

/* The signatures of the blocks are the map of where the structure is, and
   the bytes after them are the ones worth spoiling: the rest of the file is
   samples and space.  Every fourth is tried here and all of them, many times
   and in combination, were tried once under the address sanitizer
   (docs/FORMATS.md). */
static void spoil(uint8_t *b, size_t n, size_t eof_at)
{
    static const char *const SIG[] = {
        "\x89HDF", "TREE", "SNOD", "HEAP", "OHDR", "FRHP", "FHDB", "BTHD",
        "BTLF", "GCOL", "FAHD", "FADB", "EAHD", "EAIB"
    };
    FILE  *f = fopen(H5F, "w+b");
    size_t i, k;

    if (!f) { CHECK(0); free(b); return; }
    /* The end of file it claims is taken out, or every prefix is refused for
       the one reason. */
    memset(b + eof_at, 0, 8);
    for (i = 0; i < n; i += n / 60) {
        fwrite(b + i, 1, GTY_MIN(n / 60, n - i), f);
        fflush(f);
        open_and_read();
    }
    for (k = 0; k < sizeof SIG / sizeof SIG[0]; k++) {
        size_t at = find(b, n, SIG[k], 0), end = GTY_MIN(at + 80, n);

        if (at == 0 && k > 0) continue;
        for (i = at + 4 + k % 4; i < end; i += 4) {
            fseek(f, (long)i, SEEK_SET);
            fputc(i % 8 < 4 ? 0xff : b[i] ^ 1, f);
            fflush(f);
            open_and_read();
            fseek(f, (long)i, SEEK_SET);
            fputc(b[i], f);
        }
    }
    fclose(f);
    free(b);
    gty_file_remove(H5F);
}

static void test_damage(void)
{
    gty_test_group("hdf5: cut short, and spoiled");
    spoil(RAW(HDF5_OLD), HDF5_OLD_RAW, 40);
    spoil(RAW(HDF5_NEW), HDF5_NEW_RAW, 28);
    spoil(RAW(HDF5_NETCDF), HDF5_NETCDF_RAW, 40);
    spoil(RAW(HDF5_DESCRIBED), HDF5_DESCRIBED_RAW, 40);
}

void gty_tests_hdf5(void)
{
    test_old();
    test_indexes();
    test_older_still();
    test_netcdf4();
    test_described();
    test_refusals();
    test_damage();
}
