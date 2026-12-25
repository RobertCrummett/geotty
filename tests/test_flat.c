/* test_flat.c -- the plain arrays: ENVI, Esri, SRTM and Surfer.
 *
 * Every fixture is written here, header and samples both, from the format's
 * description and without calling anything of ours, so the reader's idea of
 * a layout is a claim that can be wrong.
 *
 * The value at a cell is distinct in band, column and row.  A reader that
 * transposes, that takes one interleave for another, or that forgets a file
 * starts in the south is then wrong at any sample rather than at one.
 */

#include "test.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/flat.h"
#include "data/meta.h"
#include "data/raster.h"
#include "platform/platform.h"

#define W  7
#define H  5
#define NB 3

static char g_err[512];

static void put_file(const char *path, const void *p, size_t n)
{
    FILE *f = fopen(path, "wb");

    if (!f) { printf("  cannot write %s\n", path); CHECK(0); return; }
    if (n) fwrite(p, 1, n, f);
    fclose(f);
}

static void put_text(const char *path, const char *s)
{
    put_file(path, s, strlen(s));
}

/* Small enough for a byte, and different for every one of the 105 cells. */
static double value(int b, int x, int y)
{
    return b * 40 + y * W + x + 1;
}

static size_t encode(uint8_t *p, gty_cell c, int big, double v)
{
    uint8_t b[8];
    size_t  n = 0, i;

#define PUT(T) do { T t = (T)v; n = sizeof t; memcpy(b, &t, n); } while (0)
    switch (c) {
    case GTY_CELL_U8:  PUT(uint8_t);  break;
    case GTY_CELL_I8:  PUT(int8_t);   break;
    case GTY_CELL_U16: PUT(uint16_t); break;
    case GTY_CELL_I16: PUT(int16_t);  break;
    case GTY_CELL_U32: PUT(uint32_t); break;
    case GTY_CELL_I32: PUT(int32_t);  break;
    case GTY_CELL_U64: PUT(uint64_t); break;
    case GTY_CELL_I64: PUT(int64_t);  break;
    case GTY_CELL_F32: PUT(float);    break;
    default:           PUT(double);   break;
    }
#undef PUT
    for (i = 0; i < n; i++) p[i] = b[big ? n - 1 - i : i];
    return n;
}

/* W x H x NB samples in one of the three orders.  Returns the length. */
static size_t array(uint8_t *p, gty_cell c, int big, gty_interleave il)
{
    size_t k = 0;
    int    b, x, y;

    if (il == GTY_BSQ)
        for (b = 0; b < NB; b++)
            for (y = 0; y < H; y++)
                for (x = 0; x < W; x++)
                    k += encode(p + k, c, big, value(b, x, y));
    else if (il == GTY_BIL)
        for (y = 0; y < H; y++)
            for (b = 0; b < NB; b++)
                for (x = 0; x < W; x++)
                    k += encode(p + k, c, big, value(b, x, y));
    else
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++)
                for (b = 0; b < NB; b++)
                    k += encode(p + k, c, big, value(b, x, y));
    return k;
}

static gty_raster *opened(const char *path)
{
    gty_raster *r;

    g_err[0] = 0;
    r = gty_raster_open(path, g_err, sizeof g_err);
    if (!r) printf("  %s\n", g_err);
    CHECK(r != NULL);
    return r;
}

static void refused(const char *path, const char *says)
{
    gty_raster *r;

    g_err[0] = 0;
    r = gty_raster_open(path, g_err, sizeof g_err);
    CHECK(r == NULL);
    if (!strstr(g_err, says)) printf("  %s\n    not: %s\n", g_err, says);
    CHECK(strstr(g_err, says) != NULL);
    CHECK(strstr(g_err, path) != NULL);
    gty_raster_close(r);
}

static float at(gty_raster *r, int64_t x, int64_t y)
{
    static float t[256 * 256];

    CHECK(r->tile_w == 256 && r->tile_h == 256);
    CHECK(gty_raster_read_tile(r, 0, x / 256, y / 256, t) == 0);
    return t[(y % 256) * 256 + x % 256];
}

/* How many of the samples are not what was written, padding included. */
static int wrong(gty_raster *r, int nb)
{
    static float t[256 * 256];
    int          b, x, y, bad = 0;

    if (r->width != W || r->height != H || r->nbands != nb) return -1;
    for (b = 0; b < nb; b++) {
        if (gty_raster_select_band(r, b) != 0) return -2;
        if (gty_raster_read_tile(r, 0, 0, 0, t) != 0) return -3;
        for (y = 0; y < 256; y++)
            for (x = 0; x < 256; x++) {
                float v = t[y * 256 + x];

                bad += x < W && y < H ? v != (float)value(b, x, y) : !isnan(v);
            }
    }
    return bad;
}

static void check_gt(const gty_raster *r, double x0, double dx, double y0,
                     double dy)
{
    CHECK_NEAR(r->gt.a[0], x0, 1e-9);
    CHECK_NEAR(r->gt.a[1], dx, 1e-12);
    CHECK_NEAR(r->gt.a[2], 0.0, 0.0);
    CHECK_NEAR(r->gt.a[3], y0, 1e-9);
    CHECK_NEAR(r->gt.a[4], 0.0, 0.0);
    CHECK_NEAR(r->gt.a[5], dy, 1e-12);
}

static void clean(void)
{
    static const char *const F[] = { "f.hdr", "f.img", "f.img.hdr", "f.bil",
        "f.bip", "f.bsq", "f.flt", "f.dem", "f.asc", "f.prj", "f.grd", "f.txt",
        "f.zip", "f", "f.xyz", "f.stx" };
    size_t i;

    for (i = 0; i < sizeof F / sizeof F[0]; i++) gty_file_remove(F[i]);
}

/* -------------------------------------------------------------------- envi */

static void envi_hdr(const char *path, int type, const char *il, int big,
                     const char *more)
{
    char t[2048];

    snprintf(t, sizeof t,
             "ENVI\ndescription = {\n  samples = 9999 is only a remark here,\n"
             "  and so is this}\nsamples = %d\nLines   = %d\nbands   = %d\n"
             "header offset = 0\nfile type = ENVI Standard\ndata type = %d\n"
             "interleave = %s\nbyte order = %d\n%s", W, H, NB, type, il, big,
             more);
    put_text(path, t);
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

static void test_envi_said(void)
{
    uint8_t     a[W * H * NB];
    gty_raster *r;
    int         i;

    gty_test_group("flat: what an ENVI header says besides");
    put_file("f.img", a, array(a, GTY_CELL_U8, 0, GTY_BSQ));
    envi_hdr("f.hdr", 1, "bsq", 0,
             "map info = {UTM, 1, 1, 500000, 6000000, 30, 20, 55, South,"
             " WGS-84, units=Meters}\n"
             "Wavelength Units = Nanometers\nwavelength = {\n 376.859985,\n"
             " 1250, 11450.5}\nbbl = {0, 1, 0}\ndata units = nT\n"
             "acquisition time = 2001-02-03T04:05:06Z\ncloud cover = 12\n");
    r = opened("f.img");
    if (r) {
        CHECK(strcmp(said(r, "description"),
                     "samples = 9999 is only a remark here, and so is this") == 0);
        CHECK(strcmp(said(r, "acquisition time"), "2001-02-03T04:05:06Z") == 0);
        CHECK(strcmp(said(r, "cloud cover"), "12") == 0);
        CHECK(strcmp(said(r, "Wavelength Units"), "Nanometers") == 0);
        CHECK(strcmp(said(r, "bbl"), "0 for band 1, 3") == 0);
        /* What was made use of is not said over again. */
        CHECK(!*said(r, "samples") && !*said(r, "Lines") && !*said(r, "map info"));
        CHECK(strcmp(gty_raster_band_name(r, 0), "wavelength 376.86 nm") == 0);
        CHECK(strcmp(gty_raster_band_name(r, 2), "wavelength 11450.5 nm") == 0);
        for (i = 0; i < NB; i++)
            CHECK(gty_raster_unit(r, i) && strcmp(gty_raster_unit(r, i), "nT") == 0);
        gty_raster_close(r);
    }

    /* Its own names are better, and a system that came to nothing is said. */
    envi_hdr("f.hdr", 1, "bsq", 0,
             "band names = {a, b, c}\nwavelength = {0.45, 0.55, 0.65}\n"
             "map info = {Albers, 1, 1, 0, 0, 1, 1, NAD83}\nbbl = {1, 1, 1}\n");
    r = opened("f.img");
    if (r) {
        CHECK(strcmp(gty_raster_band_name(r, 1), "b") == 0);
        CHECK(strcmp(said(r, "map info"), "Albers, 1, 1, 0, 0, 1, 1, NAD83") == 0);
        CHECK(strcmp(said(r, "bbl"), "1 for every band") == 0);
        CHECK(!gty_raster_unit(r, 0));
        gty_raster_close(r);
    }

    /* No unit is said, so none is made up. */
    envi_hdr("f.hdr", 1, "bsq", 0, "wavelength = {0.45, 0.55, 0.65}\n");
    r = opened("f.img");
    if (r) {
        CHECK(strcmp(gty_raster_band_name(r, 1), "wavelength 0.55") == 0);
        gty_raster_close(r);
    }
    clean();
}

static void test_esri_said(void)
{
    uint8_t     a[W * H * NB * 2];
    gty_raster *r;
    size_t      n = array(a, GTY_CELL_I16, 0, GTY_BIL);

    gty_test_group("flat: what an Esri header says besides");
    put_file("f.bil", a, n);
    put_text("f.hdr",
             "NROWS 5\r\nNCOLS 7\r\nNBANDS 3\r\nNBITS 16\r\nLAYOUT BIL\r\n"
             "BYTEORDER I\r\nULXMAP 0.5\r\nULYMAP 4.5\r\nXDIM 1\r\nYDIM 1\r\n\r\n"
             "DatabaseName  World Clim \r\nProjection GEOGRAPHIC\r\n"
             "Datum WGS84\r\nUnits m\r\n");
    put_text("f.stx", "1 -14.1050 22.6220 1.2865 6.8652\r\n"
                      "3 1 2 # 4 0 255\n9 1 2 3 4\nremark\n");
    r = opened("f.bil");
    if (r) {
        CHECK(strcmp(said(r, "DatabaseName"), "World Clim") == 0);
        CHECK(strcmp(said(r, "Datum"), "WGS84") == 0);
        CHECK(!*said(r, "NROWS") && !*said(r, "LAYOUT") && !*said(r, "BYTEORDER"));
        CHECK(gty_raster_unit(r, 2) && strcmp(gty_raster_unit(r, 2), "m") == 0);
        CHECK(strcmp(r->crs, "EPSG:4326") == 0);
        CHECK(strcmp(said(r, "statistics of band 1"),
                     "min -14.1050, max 22.6220, mean 1.2865, std 6.8652") == 0);
        CHECK(strcmp(said(r, "statistics of band 3"), "min 1, max 2, std 4") == 0);
        CHECK(!*said(r, "statistics of band 9"));
        CHECK(wrong(r, NB) == 0);
        gty_raster_close(r);
    }
    /* A .prj is believed over the header's two words. */
    put_text("f.prj", "Projection    GEOGRAPHIC\r\nDatum         NAD83\r\n"
                      "Units         DD\r\n");
    r = opened("f.bil");
    if (r) {
        CHECK(strcmp(r->crs, "EPSG:4269") == 0);
        gty_raster_close(r);
    }
    /* An ASCII grid's stop where its numbers start. */
    put_text("f.asc", "ncols 3\nnrows 1\ncreated by hand\n1 2 3\n");
    r = opened("f.asc");
    if (r) {
        CHECK(strcmp(said(r, "created"), "by hand") == 0);
        CHECK(gty_meta_count(r->meta) == 1 + 1);           /* and the .stx */
        gty_raster_close(r);
    }
    clean();
}

static void test_envi_layouts(void)
{
    static const struct { int code; gty_cell c; const char *name; } T[] = {
        { 1, GTY_CELL_U8, "uint8" },    { 2, GTY_CELL_I16, "int16" },
        { 3, GTY_CELL_I32, "int32" },   { 4, GTY_CELL_F32, "float32" },
        { 5, GTY_CELL_F64, "float64" }, { 12, GTY_CELL_U16, "uint16" },
        { 13, GTY_CELL_U32, "uint32" }, { 14, GTY_CELL_I64, "int64" },
        { 15, GTY_CELL_U64, "uint64" }
    };
    static const char *const IL[] = { "bsq", "BIL", "bip" };
    uint8_t     a[W * H * NB * 8];
    gty_raster *r;
    int         t, il, big;

    gty_test_group("flat: every ENVI type, order and interleave");
    for (t = 0; t < 9; t++)
        for (il = 0; il < 3; il++)
            for (big = 0; big < 2; big++) {
                put_file("f.img", a, array(a, T[t].c, big,
                                           (gty_interleave)il));
                envi_hdr("f.hdr", T[t].code, IL[il], big, "");
                r = opened("f.img");
                if (!r) continue;
                CHECK(wrong(r, NB) == 0);
                CHECK(strcmp(r->dtname, T[t].name) == 0);
                CHECK(!strstr(r->detail, "big-endian") == !(big && t));
                gty_raster_close(r);
            }
    clean();
}

static void test_envi_header(void)
{
    uint8_t     a[W * H * NB * 8 + 9];
    size_t      n;
    gty_raster *r;
    int         k;

    gty_test_group("flat: what an ENVI header says");
    memset(a, 0xee, 9);
    n = 9 + array(a + 9, GTY_CELL_I16, 0, GTY_BSQ);
    put_file("f.img", a, n);

    /* 1.5 is the middle of the first pixel, so the corner is half out. */
    envi_hdr("f.hdr", 2, "bsq", 0,
             "header offset = 9\n"
             "map info = {Geographic Lat/Lon, 1.5, 1.5, -120, 40, 0.5, 0.25,"
             " WGS-84, units=Degrees}\n"
             "data ignore value = 4\n"
             "band names = {\n K pct,\n U ppm,\n Th ppm}\n");
    for (k = 0; k < 2; k++) {
        r = opened(k ? "f.hdr" : "f.img");
        if (!r) continue;
        check_gt(r, -120.25, 0.5, 40.125, -0.25);
        CHECK(strcmp(r->crs, "EPSG:4326") == 0);
        CHECK(r->has_nodata && r->nodata == 4);
        CHECK(gty_raster_is_nodata(r, at(r, 3, 0)));
        CHECK(!r->scaled);
        CHECK(strcmp(gty_raster_band_name(r, 0), "K pct") == 0);
        CHECK(strcmp(gty_raster_band_name(r, 2), "Th ppm") == 0);
        CHECK(wrong(r, NB) == 0);
        /* What was opened, and the other half beside it. */
        CHECK(strcmp(r->path, k ? "f.hdr" : "f.img") == 0);
        CHECK(r->nbeside == 1 &&
              strcmp(r->beside[0], k ? "f.img" : "f.hdr") == 0);
        gty_raster_close(r);
    }

    /* The other name a header has, with the tie point at a corner inside. */
    gty_file_remove("f.hdr");
    envi_hdr("f.img.hdr", 2, "bsq", 0,
             "header offset = 9\n"
             "map info = {UTM, 3, 2, 500000, 6000000, 30, 20, 55, South,"
             " WGS-84, units=Meters}\n");
    for (k = 0; k < 2; k++) {
        r = opened(k ? "f.img.hdr" : "f.img");
        if (!r) continue;
        check_gt(r, 499940, 30, 6000020, -20);
        CHECK(strcmp(r->crs, "EPSG:32755") == 0);
        gty_raster_close(r);
    }
    gty_file_remove("f.img.hdr");

    /* A scale is per band, and nodata is asked of the stored number. */
    envi_hdr("f.hdr", 2, "bsq", 0,
             "header offset = 9\ndata ignore value = 4\n"
             "data gain values = {1, 0.5, 2}\n"
             "data offset values = {0, 3, -100}\n");
    r = opened("f.img");
    if (r) {
        CHECK(!r->scaled && at(r, 0, 0) == 1);
        CHECK(gty_raster_select_band(r, 1) == 0);
        CHECK(r->scaled && r->scale == 0.5 && r->offset == 3);
        CHECK(at(r, 0, 0) == 23.5f);
        CHECK(gty_raster_select_band(r, 2) == 0);
        CHECK(at(r, 2, 1) == (float)(value(2, 2, 1) * 2 - 100));
        CHECK(gty_raster_select_band(r, 0) == 0);
        CHECK(!r->scaled);
        gty_raster_close(r);
    }
    envi_hdr("f.hdr", 2, "bsq", 0,
             "header offset = 9\ndata ignore value = 4\n"
             "data gain values = {2, 2, 2}\n");
    r = opened("f.img");
    if (r) {
        CHECK(isnan(at(r, 3, 0)));
        CHECK(at(r, 1, 0) == 4.0f);       /* a value that lands on nodata */
        CHECK(!gty_raster_is_nodata(r, 4.0f));
        gty_raster_close(r);
    }
    clean();
}

static void test_envi_systems(void)
{
    static const struct { const char *more, *crs; } S[] = {
        { "map info = {UTM, 1, 1, 0, 0, 1, 1, 11, North, North America 1983}\n",
          "EPSG:26911" },
        { "map info = {UTM, 1, 1, 0, 0, 1, 1, 11, North, WGS-84, units=Feet}\n",
          "UTM / WGS-84" },
        { "map info = {Arbitrary, 1, 1, 0, 0, 1, 1, 0, North}\n", "" },
        { "map info = {Albers, 1, 1, 0, 0, 1, 1, NAD83}\n", "Albers / NAD83" },
        /* Esri's WKT has no codes in it; the name and the numbers agree. */
        { "coordinate system string = {PROJCS[\"WGS_1984_UTM_Zone_11N\","
          "GEOGCS[\"GCS_WGS_1984\",DATUM[\"D_WGS_1984\",SPHEROID["
          "\"WGS_1984\",6378137.0,298.257223563]],PRIMEM[\"Greenwich\",0.0],"
          "UNIT[\"Degree\",0.0174532925199433]],PROJECTION["
          "\"Transverse_Mercator\"],PARAMETER[\"False_Easting\",500000.0],"
          "PARAMETER[\"False_Northing\",0.0],PARAMETER[\"Central_Meridian\","
          "-117.0],PARAMETER[\"Scale_Factor\",0.9996],PARAMETER["
          "\"Latitude_Of_Origin\",0.0],UNIT[\"Meter\",1.0]]}\n", "EPSG:32611" },
        /* The same name over another meridian is not that system. */
        { "coordinate system string = {PROJCS[\"WGS_1984_UTM_Zone_11N\","
          "GEOGCS[\"GCS_WGS_1984\",DATUM[\"D_WGS_1984\",SPHEROID["
          "\"WGS_1984\",6378137.0,298.257223563]],PRIMEM[\"Greenwich\",0.0],"
          "UNIT[\"Degree\",0.0174532925199433]],PROJECTION["
          "\"Transverse_Mercator\"],PARAMETER[\"False_Easting\",500000.0],"
          "PARAMETER[\"False_Northing\",0.0],PARAMETER[\"Central_Meridian\","
          "-111.0],PARAMETER[\"Scale_Factor\",0.9996],PARAMETER["
          "\"Latitude_Of_Origin\",0.0],UNIT[\"Meter\",1.0,"
          "AUTHORITY[\"EPSG\",\"9001\"]]]}\n", "WGS_1984_UTM_Zone_11N" }
    };
    uint8_t     a[W * H * NB];
    gty_raster *r;
    size_t      i;

    gty_test_group("flat: the systems an ENVI header names");
    put_file("f.img", a, array(a, GTY_CELL_U8, 0, GTY_BSQ));
    for (i = 0; i < sizeof S / sizeof S[0]; i++) {
        envi_hdr("f.hdr", 1, "bsq", 0, S[i].more);
        r = opened("f.img");
        if (!r) continue;
        if (strcmp(r->crs, S[i].crs)) printf("  %d: %s\n", (int)i, r->crs);
        CHECK(strcmp(r->crs, S[i].crs) == 0);
        gty_raster_close(r);
    }

    /* A quarter turn puts the first row down the west side. */
    envi_hdr("f.hdr", 1, "bsq", 0,
             "map info = {Arbitrary, 3, 1, 100, 200, 2, 1, rotation=90}\n");
    r = opened("f.img");
    if (r) {
        double x, y;

        gty_gt_apply(&r->gt, 2, 0, &x, &y);
        CHECK_NEAR(x, 100, 1e-9);
        CHECK_NEAR(y, 200, 1e-9);
        gty_gt_apply(&r->gt, 3, 0, &x, &y);
        CHECK_NEAR(x, 100, 1e-9);
        CHECK_NEAR(y, 202, 1e-9);
        gty_gt_apply(&r->gt, 2, 1, &x, &y);
        CHECK_NEAR(x, 101, 1e-9);
        CHECK_NEAR(y, 200, 1e-9);
        gty_raster_close(r);
    }
    clean();
}

static void test_envi_refusals(void)
{
    uint8_t a[W * H * NB * 8];
    size_t  n = array(a, GTY_CELL_I16, 0, GTY_BSQ);

    gty_test_group("flat: what an ENVI header is refused for");
    put_file("f.img", a, n);
    envi_hdr("f.hdr", 6, "bsq", 0, "");
    refused("f.hdr", "complex");
    envi_hdr("f.hdr", 7, "bsq", 0, "");
    refused("f.hdr", "data type 7");
    envi_hdr("f.hdr", 2, "bqs", 0, "");
    refused("f.hdr", "\"bqs\"");
    envi_hdr("f.hdr", 2, "bsq", 0, "file compression = 1\n");
    refused("f.hdr", "gzip");
    envi_hdr("f.hdr", 2, "bsq", 0, "minor frame offsets = {0, 4}\n");
    refused("f.hdr", "minor frame offsets");
    envi_hdr("f.hdr", 2, "bsq", 0, "file type = TIFF\n");
    refused("f.hdr", "open the TIFF");
    envi_hdr("f.hdr", 2, "bsq", 0, "bands = 70000\n");
    refused("f.hdr", "bands");
    envi_hdr("f.hdr", 2, "bsq", 0, "samples = -7\n");
    refused("f.hdr", "no usable size");
    envi_hdr("f.hdr", 2, "bsq", 0, "samples = 2000000000\n"
             "lines = 2000000000\nbands = 60000\n");
    refused("f.hdr", "can be addressed");
    envi_hdr("f.hdr", 2, "bsq", 0, "header offset = 1\n");
    refused("f.hdr", "truncated");
    envi_hdr("f.hdr", 2, "bsq", 0, "header offset = 9e14\n");
    refused("f.hdr", "truncated");
    envi_hdr("f.hdr", 2, "bsq", 0, "header offset = -4\n");
    refused("f.hdr", "offset");
    envi_hdr("f.hdr", 2, "bsq", 0, "");
    gty_file_remove("f.img");
    refused("f.hdr", "only the header");
    CHECK(strstr(g_err, ".img") != NULL);
    clean();
}

/* The four ways a file of samples starts like something else. */
static void test_samples_that_look_like_something(void)
{
    static const uint8_t START[4][2] = { { 'I', 'I' }, { 'M', 'M' },
                                         { '2', '2' }, { 0xff, 0xfe } };
    uint8_t     a[1200];
    gty_raster *r;
    int         i;

    gty_test_group("flat: samples that begin like another format");
    put_text("f.hdr", "nrows 30\nncols 40\nnbits 8\nlayout bil\n");
    for (i = 0; i < 4; i++) {
        memset(a, START[i][1], sizeof a);
        a[0] = START[i][0];
        put_file("f.bil", a, sizeof a);
        r = opened("f.bil");
        if (!r) continue;
        CHECK(r->width == 40 && r->height == 30);
        CHECK(at(r, 0, 0) == START[i][0] && at(r, 39, 29) == START[i][1]);
        gty_raster_close(r);
    }
    /* A header does not speak for everything that shares its name. */
    memcpy(a, "PK\x03\x04", 4);
    put_file("f.zip", a, sizeof a);
    refused("f.zip", "zip archive");
    put_text("f.txt", "notes about the survey, and nothing that is a sample");
    refused("f.txt", "looks like text");
    /* But a name nobody has heard of, holding nothing recognizable, is. */
    memset(a, 200, sizeof a);
    put_file("f.xyz", a, sizeof a);
    r = opened("f.xyz");
    if (r) { CHECK(at(r, 5, 5) == 200); gty_raster_close(r); }
    clean();
}

/* -------------------------------------------------------------------- esri */

static void test_esri_pairs(void)
{
    uint8_t     a[4096], p[4096];
    size_t      n;
    gty_raster *r;
    int         b, y, k;

    gty_test_group("flat: an Esri header and its samples");
    memset(p, 0xee, sizeof p);

    /* BIL, each band row padded to 16 bytes, the row to 50, and 6 skipped.
       The nodata is negative and nothing says signed, so it is. */
    n = array(a, GTY_CELL_I16, 1, GTY_BIL);
    for (y = 0; y < H; y++)
        for (b = 0; b < NB; b++)
            memcpy(p + 6 + y * 50 + b * 16, a + (y * NB + b) * W * 2, W * 2);
    put_file("f.bil", p, 6 + H * 50);
    put_text("f.hdr",
             "BYTEORDER      M\r\nLAYOUT       BIL\r\nNROWS  5\r\nNCOLS  7\r\n"
             "NBANDS 3\r\nNBITS  16\r\nBANDROWBYTES 16\r\nTOTALROWBYTES 50\r\n"
             "SKIPBYTES 6\r\nNODATA -9999\r\nULXMAP -99.5\r\nULYMAP 39.75\r\n"
             "XDIM 1\r\nYDIM 0.5\r\n");
    put_text("f.prj", "Projection    GEOGRAPHIC\r\nDatum         WGS84\r\n"
                      "Zunits        METERS\r\nUnits         DD\r\n");
    for (k = 0; k < 2; k++) {
        r = opened(k ? "f.hdr" : "f.bil");
        if (!r) continue;
        CHECK(wrong(r, NB) == 0);
        CHECK(strcmp(r->dtname, "int16") == 0);
        CHECK(r->has_nodata && r->nodata == -9999);
        check_gt(r, -100, 1, 40, -0.5);
        CHECK(strcmp(r->crs, "EPSG:4326") == 0);
        CHECK(r->nbeside == 2);
        gty_raster_close(r);
    }

    /* Rows that cannot hold what they are said to. */
    put_text("f.hdr", "NROWS 5\nNCOLS 7\nNBANDS 3\nNBITS 16\nLAYOUT BIL\n"
                      "BANDROWBYTES 12\n");
    refused("f.hdr", "smaller than the samples");
    put_text("f.hdr", "NROWS 5\nNCOLS 7\nNBANDS 3\nNBITS 16\nLAYOUT BIL\n"
                      "TOTALROWBYTES 9e14\n");
    refused("f.hdr", "truncated");
    put_text("f.hdr", "NROWS 5\nNCOLS 7\nNBITS 4\nLAYOUT BIL\n");
    refused("f.hdr", "NBITS 4");
    put_text("f.hdr", "NROWS 5\nNCOLS 7\nLAYOUT BLI\n");
    refused("f.hdr", "LAYOUT BLI");
    clean();

    n = array(a, GTY_CELL_U8, 0, GTY_BIP);
    put_file("f.bip", a, n);
    put_text("f.hdr", "nrows 5\nncols 7\nnbands 3\nlayout bip\n");
    r = opened("f.bip");
    if (r) {
        CHECK(wrong(r, NB) == 0);
        CHECK(!r->has_nodata);
        CHECK(gty_gt_is_identity(&r->gt) && !r->crs[0]);
        gty_raster_close(r);
    }
    clean();

    /* BSQ with eleven bytes between bands. */
    array(a, GTY_CELL_F32, 0, GTY_BSQ);
    for (b = 0; b < NB; b++)
        memcpy(p + b * (W * H * 4 + 11), a + b * W * H * 4, W * H * 4);
    put_file("f.bsq", p, NB * (W * H * 4 + 11));
    put_text("f.hdr", "nrows 5\nncols 7\nnbands 3\nlayout bsq\nnbits 32\n"
                      "pixeltype float\nbandgapbytes 11\n");
    r = opened("f.bsq");
    if (r) { CHECK(wrong(r, NB) == 0); gty_raster_close(r); }
    clean();
}

static void test_esri_float(void)
{
    uint8_t     a[W * H * NB * 4];
    gty_raster *r;
    int         k;

    gty_test_group("flat: a .flt and its header");
    array(a, GTY_CELL_F32, 0, GTY_BSQ);
    put_file("f.flt", a, W * H * 4);
    put_text("f.hdr", "ncols 7\nnrows 5\nxllcorner 1000\nyllcorner 2000\n"
                      "cellsize 10\nNODATA_value 4\nbyteorder LSBFIRST\n");
    r = opened("f.flt");
    if (r) {
        CHECK(wrong(r, 1) == 0);
        CHECK(strcmp(r->dtname, "float32") == 0);
        CHECK(r->nodata == 4);
        check_gt(r, 1000, 10, 2050, -10);
        gty_raster_close(r);
    }
    array(a, GTY_CELL_F32, 1, GTY_BSQ);
    put_file("f.flt", a, W * H * 4);
    put_text("f.hdr", "ncols 7\nnrows 5\nxllcenter 1000\nyllcenter 2000\n"
                      "cellsize 10\nbyteorder MSBFIRST\n");
    r = opened("f.hdr");
    if (r) {
        CHECK(wrong(r, 1) == 0);
        CHECK(r->has_nodata && r->nodata == -9999);   /* the documented one */
        check_gt(r, 995, 10, 2045, -10);
        gty_raster_close(r);
    }
    /* The same header over integers, as NOAA gives its sea floor out. */
    for (k = 0; k < 3; k++) {
        static const gty_cell C[] = { GTY_CELL_I16, GTY_CELL_I32,
                                      GTY_CELL_F32 };
        static const char *const NAME[] = { "2_BYTE_INTEGER",
                                            "4_BYTE_INTEGER", "4_BYTE_FLOAT" };
        char h[256];

        put_file("f.flt", a, array(a, C[k], 0, GTY_BSQ) / NB);
        snprintf(h, sizeof h, "NCOLS 7\nNROWS 5\nXLLCORNER 1000\nYLLCORNER "
                 "2000\nCELLSIZE 10\nNODATA_VALUE -32768\nBYTEORDER LSBFIRST\n"
                 "NUMBERTYPE %s\nMIN_VALUE -10791\n", NAME[k]);
        put_text("f.hdr", h);
        r = opened("f.flt");
        if (!r) continue;
        CHECK(wrong(r, 1) == 0);
        CHECK(strcmp(r->dtname, k == 0 ? "int16" : k == 1 ? "int32"
                                                 : "float32") == 0);
        check_gt(r, 1000, 10, 2050, -10);
        gty_raster_close(r);
    }

    put_text("f.hdr", "ncols 7\nnrows 5\nxllcenter 1000\nyllcenter 2000\n"
                      "cellsize 10\nbyteorder VMS_FFLOAT\n");
    refused("f.hdr", "VAX");
    gty_file_remove("f.flt");
    put_text("f.hdr", "ncols 7\nnrows 5\nxllcenter 1000\nyllcenter 2000\n");
    refused("f.hdr", "a header and no samples");
    clean();
}

static void grid_text(char *t, size_t n, const char *head)
{
    int k = snprintf(t, n, "%s", head), x, y;

    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            k += snprintf(t + k, n - (size_t)k, "%g%c", value(0, x, y),
                          x == W - 1 ? '\n' : ' ');
}

static void test_esri_ascii(void)
{
    static const struct { const char *head; double x0, dx, y0, dy; } G[] = {
        { "ncols 7\nnrows 5\nxllcorner 1000\nyllcorner 2000\ncellsize 10\n",
          1000, 10, 2050, -10 },
        { "NCOLS 7\r\nNROWS 5\r\nXLLCENTER 1000\r\nYLLCENTER 2000\r\n"
          "CELLSIZE 10\r\nNODATA_VALUE 4\r\n", 995, 10, 2045, -10 },
        /* GDAL's form for a cell that is not square. */
        { "ncols 7\nnrows 5\nxllcorner 1000\nyllcorner 2000\ndx 10\ndy 4\n",
          1000, 10, 2020, -4 },
        /* The two axes need not agree about which they give. */
        { "nrows 5\nncols 7\nyllcenter 2000\nxllcorner 1000\ncellsize 10\n",
          1000, 10, 2045, -10 },
        { "ncols 7\nnrows 5\nxllcorner 1000,5\nyllcorner 2000\n"
          "cellsize 0,5\n", 1000.5, 0.5, 2002.5, -0.5 },
        { "ncols 7\nnrows 5\n", 0, 1, 0, 1 }
    };
    char        t[2048];
    gty_raster *r;
    size_t      i;

    gty_test_group("flat: the Esri ASCII grid");
    for (i = 0; i < sizeof G / sizeof G[0]; i++) {
        grid_text(t, sizeof t, G[i].head);
        put_text("f.asc", t);
        r = opened("f.asc");
        if (!r) continue;
        CHECK(wrong(r, 1) == 0);
        CHECK(r->has_nodata && r->nodata == (i == 1 ? 4 : -9999));
        check_gt(r, G[i].x0, G[i].dx, G[i].y0, G[i].dy);
        CHECK(strcmp(r->dtname, "text") == 0);
        gty_raster_close(r);
    }

    /* Rows wrapped where the writer liked, a last number with nothing after
       it, and the spellings numbers have. */
    put_text("f.asc", "ncols 3\nnrows 2\ncellsize 1\n"
                      "-1.5e3 +2\n1,25 nan\n\n-1.#IND\t 0.1");
    put_text("f.prj", "Projection UTM\nZone 36\nDatum WGS84\nUnits METERS\n"
                      "Yshift 10000000\n");
    r = opened("f.asc");
    if (r) {
        CHECK(at(r, 0, 0) == -1500 && at(r, 1, 0) == 2);
        CHECK(at(r, 2, 0) == 1.25f);
        CHECK(isnan(at(r, 0, 1)) && isnan(at(r, 1, 1)));
        CHECK(at(r, 2, 1) == 0.1f);
        CHECK(strcmp(r->crs, "EPSG:32736") == 0);
        CHECK(strcmp(r->beside[0], "f.prj") == 0);
        gty_raster_close(r);
    }

    put_text("f.asc", "ncols 3\nnrows 2\n1 2 3\n4 5.000\n");
    refused("f.asc", "stops after 5");
    put_text("f.asc", "ncols 3\nnrows 2\n1 2 3\n4 five 6\n");
    refused("f.asc", "number 5 of the grid is \"five\"");
    put_text("f.asc", "ncols 300000\nnrows 200000\n1 2 3\n4 5 6\n");
    refused("f.asc", "truncated");
    put_text("f.asc", "ncols 0\nnrows 2\n1 2 3\n4 5 6\n");
    refused("f.asc", "no usable size");
    clean();
}

/* The quick path has to be strtod exactly, not nearly. */
static void test_numbers(void)
{
    static const char *const BAD[] = { "", "-", ".", "1.2.3", "1e", "12a",
                                       "--1", " " };
    unsigned    seed = 7;
    char        s[64];
    double      d;
    int         i, bad = 0;

    gty_test_group("flat: reading a number");
    for (i = 0; i < 20000; i++) {
        unsigned a, b;

        seed = seed * 1103515245u + 12345u; a = seed >> 8;
        seed = seed * 1103515245u + 12345u; b = seed >> 8;
        snprintf(s, sizeof s, "%s%u.%0*u", i & 1 ? "-" : "", a >> (i % 24),
                 i % 10 + 1, b);
        if (gty_flat_num(s, strlen(s), &d) != 0 || d != strtod(s, NULL)) bad++;
    }
    CHECK(bad == 0);
    for (i = 0; i < 8; i++) CHECK(gty_flat_num(BAD[i], strlen(BAD[i]), &d) != 0);
    CHECK(gty_flat_num("123456789012345678", 18, &d) == 0 &&
          d == 123456789012345678.0);
    CHECK(gty_flat_num("1.70141e+38", 11, &d) == 0 && d == 1.70141e38);
    /* A span stops where it says, not where the digits do. */
    CHECK(gty_flat_num("1234", 2, &d) == 0 && d == 12);
}

/* --------------------------------------------------------------------- hgt */

static void test_hgt(void)
{
    static const struct { const char *name; double lon, lat; } T[] = {
        { "N37W122.hgt", -122, 37 }, { "S33E018.SRTMGL3.hgt", 18, -33 },
        { "s01_w079_3arc_v2.HGT", -79, -1 }, { "n00e000.hgt", 0, 0 }
    };
    const int   n = 1201;
    uint8_t    *a = calloc((size_t)n * (size_t)n, 2);
    gty_raster *r;
    int         x, y;
    size_t      i;

    gty_test_group("flat: SRTM tiles");
    if (!a) { CHECK(0); return; }
    for (y = 0; y < n; y++)
        for (x = 0; x < n; x++)
            encode(a + 2 * (y * n + x), GTY_CELL_I16, 1, y * 7 - x * 3);
    encode(a + 2 * (300 * n + 700), GTY_CELL_I16, 1, -32768);

    for (i = 0; i < sizeof T / sizeof T[0]; i++) {
        put_file(T[i].name, a, (size_t)n * (size_t)n * 2);
        r = opened(T[i].name);
        gty_file_remove(T[i].name);
        if (!r) continue;
        /* The corner *samples* are on the whole degrees. */
        check_gt(r, T[i].lon - 1 / 2400.0, 1 / 1200.0,
                 T[i].lat + 1 + 1 / 2400.0, -1 / 1200.0);
        CHECK(strcmp(r->crs, "EPSG:4326") == 0);
        /* Tiles past the first in each direction, and the last sample. */
        CHECK(at(r, 0, 0) == 0 && at(r, 1200, 0) == -3600);
        CHECK(at(r, 257, 513) == 513 * 7 - 257 * 3);
        CHECK(at(r, 1200, 1200) == 4800);
        CHECK(gty_raster_is_nodata(r, at(r, 700, 300)));
        CHECK(gty_raster_unit(r, 0) && strcmp(gty_raster_unit(r, 0), "m") == 0);
        gty_raster_close(r);
    }
    put_file("renamed.hgt", a, (size_t)n * (size_t)n * 2);
    r = opened("renamed.hgt");
    if (r) {
        CHECK(gty_gt_is_identity(&r->gt) && !r->crs[0]);
        CHECK(strstr(r->detail, "not placed") != NULL);
        gty_raster_close(r);
    }
    gty_file_remove("renamed.hgt");
    put_file("N37W122.hgt", a, (size_t)n * (size_t)n * 2 - 2);
    refused("N37W122.hgt", "1201 or 3601");
    put_file("N37W122.hgt", "PK\x03\x04zzzz", 8);
    refused("N37W122.hgt", "zip archive");
    gty_file_remove("N37W122.hgt");
    free(a);
}

/* ------------------------------------------------------------------ surfer */

/* The same grid in each form: W x H nodes from (1000, 2000), 10 by 4 apart,
   the first row stored being the southernmost.  One node is blank, and one
   holds a value above the blanking value, which counts as blank too. */
static double node(int x, int y)
{
    if (x == 2 && y == 1) return 1.70141e38;
    if (x == 3 && y == 1) return 2e38;
    return value(0, x, y);
}

static size_t surfer(uint8_t *p, int form, int version)
{
    size_t k = 0;
    int    x, y;

    if (form == 0) {
        k = (size_t)sprintf((char *)p, "DSAA\r\n7 5\r\n1000 1060\r\n"
                                       "2000 2016\r\n1 35\r\n");
    } else if (form == 1) {
        memcpy(p, "DSBB", 4);
        k = 4;
        k += encode(p + k, GTY_CELL_I16, 0, W);
        k += encode(p + k, GTY_CELL_I16, 0, H);
        k += encode(p + k, GTY_CELL_F64, 0, 1000);
        k += encode(p + k, GTY_CELL_F64, 0, 1060);
        k += encode(p + k, GTY_CELL_F64, 0, 2000);
        k += encode(p + k, GTY_CELL_F64, 0, 2016);
        k += encode(p + k, GTY_CELL_F64, 0, 1);
        k += encode(p + k, GTY_CELL_F64, 0, 35);
    } else {
        static const double D[8] = { 1000, 2000, 10, 4, 1, 35, 0, 1.70141e38 };

        memcpy(p, "DSRB\4\0\0\0", 8);
        k = 8 + encode(p + 8, GTY_CELL_I32, 0, version);
        /* A section nothing here knows, between the two that are wanted. */
        memcpy(p + k, "JUNK\5\0\0\0DATA!", 13);
        k += 13;
        memcpy(p + k, "GRID\110\0\0\0", 8);
        k += 8;
        k += encode(p + k, GTY_CELL_I32, 0, H);
        k += encode(p + k, GTY_CELL_I32, 0, W);
        for (x = 0; x < 8; x++) k += encode(p + k, GTY_CELL_F64, 0, D[x]);
        memcpy(p + k, "DATA", 4);
        k += 4;
        k += encode(p + k, GTY_CELL_I32, 0, W * H * 8);
    }
    for (y = H - 1; y >= 0; y--)
        for (x = 0; x < W; x++) {
            double v = node(x, y);

            if (form == 0)
                k += (size_t)sprintf((char *)p + k, "%g%s", v,
                                     x == W - 1 ? "\r\n\r\n" : " ");
            else
                k += encode(p + k, form == 1 ? GTY_CELL_F32 : GTY_CELL_F64, 0,
                            v);
        }
    return k;
}

static void test_surfer(void)
{
    uint8_t     p[2048];
    gty_raster *r;
    int         form, version, x, y, bad;

    gty_test_group("flat: Surfer's three grids");
    for (form = 0; form < 3; form++)
        for (version = 1; version < (form == 2 ? 3 : 2); version++) {
            put_file("f.grd", p, surfer(p, form, version));
            r = opened("f.grd");
            if (!r) continue;
            CHECK(r->width == W && r->height == H && r->nbands == 1);
            /* Nodes are centers: half a cell outside the limits. */
            check_gt(r, 995, 10, 2018, -4);
            for (bad = 0, y = 0; y < H; y++)
                for (x = 0; x < W; x++)
                    if (y != 1 || (x != 2 && x != 3))
                        bad += at(r, x, y) != (float)value(0, x, y);
            CHECK(bad == 0);
            CHECK(gty_raster_is_nodata(r, at(r, 2, 1)));
            /* At or above, except in version 2, which means exactly. */
            CHECK(gty_raster_is_nodata(r, at(r, 3, 1)) == (version == 1));
            CHECK(!r->crs[0]);
            CHECK(gty_meta_count(r->meta) == 1 &&
                  !strcmp(gty_meta_key(r->meta, 0), "z limits") &&
                  !strcmp(gty_meta_value(r->meta, 0), "1 to 35"));
            gty_raster_close(r);
        }

    /* A turned grid, with faults after its samples: neither is drawn, and
       both are said. */
    {
        size_t n = surfer(p, 2, 1);

        encode(p + 33 + 56, GTY_CELL_F64, 0, 30);
        memcpy(p + n, "FLTI\10\0\0\0\2\0\0\0\7\0\0\0", 16);
        put_file("f.grd", p, n + 16);
        r = opened("f.grd");
        if (r) {
            CHECK(gty_meta_count(r->meta) == 3);
            CHECK(!strcmp(gty_meta_value(r->meta, 1),
                          "30 degrees, which is not applied"));
            CHECK(!strcmp(gty_meta_value(r->meta, 2),
                          "2, which are not drawn"));
            gty_raster_close(r);
        }
    }

    put_text("f.grd", "DSAA\n1 2\n5 5\n0 1\n0 1\n8 9\n");
    r = opened("f.grd");
    if (r) {
        CHECK(at(r, 0, 0) == 9 && at(r, 0, 1) == 8);
        CHECK(gty_gt_is_identity(&r->gt));     /* one node has no spacing */
        gty_raster_close(r);
    }
    put_text("f.grd", "DSAA\n10 ten\n");
    refused("f.grd", "header");
    put_file("f.grd", p, 80);
    refused("f.grd", "stops before its samples");
    clean();
}

/* --------------------------------------------------------------- the core */

/* More bands than a row is gathered across, and more than one tile. */
static void test_wide_and_large(void)
{
    enum { N = 600, BW = 300, BH = 270 };
    uint8_t    *a = malloc(BW * BH);
    gty_raster *r;
    int         b, x, y, bad = 0;

    gty_test_group("flat: many bands, and more than one tile");
    if (!a) { CHECK(0); return; }
    for (y = 0; y < 3; y++)
        for (x = 0; x < 4; x++)
            for (b = 0; b < N; b++)
                encode(a + ((y * 4 + x) * N + b) * 8, GTY_CELL_F64, 0,
                       b * 100 + y * 10 + x);
    put_file("f.img", a, 4 * 3 * N * 8);
    put_text("f.hdr", "ENVI\nsamples = 4\nlines = 3\nbands = 600\n"
                      "data type = 5\ninterleave = bip\n");
    r = opened("f.img");
    if (r) {
        CHECK(gty_raster_select_band(r, 599) == 0);
        for (y = 0; y < 3; y++)
            for (x = 0; x < 4; x++)
                bad += at(r, x, y) != (float)(59900 + y * 10 + x);
        CHECK(bad == 0);
        gty_raster_close(r);
    }
    for (y = 0; y < BH; y++)
        for (x = 0; x < BW; x++) a[y * BW + x] = (uint8_t)(x * 3 + y * 5);
    put_file("f.img", a, BW * BH);
    put_text("f.hdr", "ENVI\nsamples = 300\nlines = 270\nbands = 1\n"
                      "data type = 1\ninterleave = bsq\n");
    r = opened("f.img");
    if (r) {
        CHECK(gty_raster_tile_count(r, 0) == 4);
        CHECK(at(r, 255, 255) == (255 * 8) % 256);
        CHECK(at(r, 256, 255) == (256 * 3 + 255 * 5) % 256);
        CHECK(at(r, 299, 269) == (299 * 3 + 269 * 5) % 256);
        CHECK(isnan(at(r, 300, 269)));
        gty_raster_close(r);
    }
    free(a);
    clean();
}

/* What no parser here asks for today and the next one might by mistake: rows
   that run backward out of the front of the array. */
static void test_backward(void)
{
    gty_flat    g = { GTY_CELL_F32, 0, 0, 4, -8, 0 };
    gty_raster *r;
    float      *m = malloc(6 * sizeof *m);
    int         i;

    gty_test_group("flat: rows stored from the south");
    if (!m) { CHECK(0); return; }
    for (i = 0; i < 6; i++) m[i] = (float)i;
    g.off = 16;
    r = gty_flat_raster("m", "m", NULL, m, &g, 2, 3, 1, g_err, sizeof g_err);
    CHECK(r != NULL);
    if (r) {
        CHECK(at(r, 0, 0) == 4 && at(r, 1, 1) == 3 && at(r, 0, 2) == 0);
        gty_raster_close(r);
    }
    m = calloc(6, sizeof *m);
    g.off = 8;
    r = gty_flat_raster("m", "m", NULL, m, &g, 2, 3, 1, g_err, sizeof g_err);
    CHECK(r == NULL);
    CHECK(strstr(g_err, "no file has any") != NULL);
}

/* Opens, reads every corner there is, and answers whether it opened.  What it
   is looking for is a crash, a hang or a message with nothing in it. */
static int survives(const char *path)
{
    static float t[256 * 256];
    gty_raster  *r;

    g_err[0] = 0;
    r = gty_raster_open(path, g_err, sizeof g_err);
    if (!r) {
        CHECK(g_err[0] != 0);
        return 0;
    }
    CHECK(r->width > 0 && r->height > 0 && r->nbands > 0);
    CHECK(gty_raster_select_band(r, r->nbands - 1) == 0);
    CHECK(gty_raster_read_tile(r, 0, 0, 0, t) == 0);
    CHECK(gty_raster_read_tile(r, 0, gty_raster_tiles_x(r, 0) - 1,
                               gty_raster_tiles_y(r, 0) - 1, t) == 0);
    gty_raster_close(r);
    return 1;
}

static void test_damage(void)
{
    static const uint8_t WITH[] = { 0xff, '9', '-', '\n' };
    static const char *const HEAD[] = {
        "ENVI\nsamples = 7\nlines = 5\nbands = 3\ndata type = 1\n"
        "interleave = bil\nband names = {a, b, c}\n"
        "data gain values = {1, 2, 3}\n"
        "map info = {UTM, 1, 1, 0, 0, 1, 1, 11, North, WGS-84}\n"
        "coordinate system string = {GEOGCS[\"a\",UNIT[\"b\",1]]}\n",
        "NROWS 5\nNCOLS 7\nNBANDS 3\nNBITS 8\nLAYOUT BIL\nBANDROWBYTES 7\n"
        "TOTALROWBYTES 21\nSKIPBYTES 0\nNODATA 4\nULXMAP 1\nULYMAP 1\n"
        "XDIM 1\nYDIM 1\n"
    };
    uint8_t whole[2048], hurt[2048], a[W * H * NB];
    size_t  n, i, turn = 0;
    int     form, opens = 0, refuses = 0;

    gty_test_group("flat: damaged files are refused or read, never worse");
    for (form = 0; form < 6; form++) {
        const char *path = form < 2 ? "f.hdr" : form == 5 ? "f.asc" : "f.grd";

        if (form < 2) {
            n = strlen(HEAD[form]);
            memcpy(whole, HEAD[form], n);
            put_file("f.bil", a, array(a, GTY_CELL_U8, 0, GTY_BIL));
        } else if (form < 5) {
            n = surfer(whole, form - 2, 1);
        } else {
            grid_text((char *)whole, sizeof whole, "ncols 7\nnrows 5\n"
                      "xllcorner 0\nyllcorner 0\ncellsize 1\n");
            n = strlen((char *)whole);
        }
        put_file(path, whole, n);
        CHECK(survives(path));

        for (i = 0; i < n; i++) {
            put_file(path, whole, i);
            if (survives(path)) opens++; else refuses++;
        }
        /* Every byte of a header and one in eleven of the samples, taking the
           replacements in turn.  In turn rather than all of them because a
           file just written costs the virus scanner some milliseconds, and
           all of them cost this suite forty seconds. */
        for (i = 0; i < n; i += i < 220 ? 1 : 11) {
            memcpy(hurt, whole, n);
            hurt[i] = WITH[turn++ % sizeof WITH];
            put_file(path, hurt, n);
            if (survives(path)) opens++; else refuses++;
        }
        /* And the samples of a pair, cut short under a whole header. */
        if (form < 2) {
            put_file(path, whole, n);
            for (i = 0; i < sizeof a; i++) {
                put_file("f.bil", a, i);
                CHECK(!survives(path));
            }
        }
        clean();
    }
    /* Both, or the loop above has been refusing at the door. */
    CHECK(opens > 500);
    CHECK(refuses > 500);
}

void gty_tests_flat(void)
{
    test_envi_layouts();
    test_envi_header();
    test_envi_systems();
    test_envi_refusals();
    test_samples_that_look_like_something();
    test_envi_said();
    test_esri_said();
    test_esri_pairs();
    test_esri_float();
    test_esri_ascii();
    test_numbers();
    test_hgt();
    test_surfer();
    test_wide_and_large();
    test_backward();
    test_damage();
}
