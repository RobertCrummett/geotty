/* test_netcdf.c -- NetCDF classic files, and what the CF conventions make of
 * the arrays in them.
 *
 * The files are written here, byte by byte, from the same specification the
 * reader was written from -- which proves the two agree and not that either is
 * right.  That was established once, outside the suite, against files the
 * NetCDF library and GMT wrote and GDAL and GMT read back; docs/FORMATS.md
 * has the numbers.
 */
#include "test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/cftime.h"
#include "data/meta.h"
#include "data/netcdf.h"
#include "data/raster.h"
#include "geo/geo.h"
#include "platform/platform.h"
#include "util/util.h"

#define NCF "gty_test.nc"

enum { BYTE = 1, CHAR = 2, SHORT = 3, INT = 4, FLOAT = 5, DOUBLE = 6 };

/* ---------------------------------------------------------- a small writer */

typedef struct { const char *name, *text; int type, n; double num[3]; } att;
typedef struct { const char *name; uint32_t len; } dim;     /* 0: unlimited */
typedef struct {
    const char *name;
    int         type, nd, dims[4];
    att         a[7];
    /* The sample at a flat index, in file order. */
    double    (*at)(int i);
} var;

static void put_be(gty_buf *b, uint64_t v, int n)
{
    while (n-- > 0) { char c = (char)(v >> (8 * n)); gty_buf_append(b, &c, 1); }
}

static void put_num(gty_buf *b, int type, double v)
{
    uint64_t u8;
    uint32_t u4;
    float    f = (float)v;

    switch (type) {
    case BYTE: case CHAR: put_be(b, (uint64_t)(int64_t)v & 0xff, 1); break;
    case SHORT:           put_be(b, (uint64_t)(int64_t)v & 0xffff, 2); break;
    case INT:             put_be(b, (uint64_t)(int64_t)v & 0xffffffffu, 4); break;
    case FLOAT:           memcpy(&u4, &f, 4); put_be(b, u4, 4); break;
    default:              memcpy(&u8, &v, 8); put_be(b, u8, 8); break;
    }
}

static int size_of(int type)
{
    static const int S[] = { 0, 1, 1, 2, 4, 4, 8 };
    return S[type];
}

static void pad(gty_buf *b, size_t n) { while (n++ % 4) gty_buf_append(b, "", 1); }

static void put_name(gty_buf *b, const char *s, int cnt)
{
    put_be(b, strlen(s), cnt);
    gty_buf_append(b, s, strlen(s));
    pad(b, strlen(s));
}

static void put_atts(gty_buf *b, const att *a, int cnt)
{
    int n = 0, i, k;

    while (n < 7 && a[n].name) n++;
    put_be(b, n ? 12 : 0, 4);
    put_be(b, (uint64_t)n, cnt);
    for (i = 0; i < n; i++) {
        put_name(b, a[i].name, cnt);
        put_be(b, (uint64_t)(a[i].text ? CHAR : a[i].type), 4);
        if (a[i].text) { put_name(b, a[i].text, cnt); continue; }
        put_be(b, (uint64_t)a[i].n, cnt);
        for (k = 0; k < a[i].n; k++) put_num(b, a[i].type, a[i].num[k]);
        pad(b, (size_t)(a[i].n * size_of(a[i].type)));
    }
}

/* The file's own, for whoever builds one next. */
static const att  NOTHING = { 0 };
static const att *global = &NOTHING;

/* Builds the file in memory.  `recs` is the length of the unlimited dimension
   and is written as the all-ones of a stream when negative. */
static void build(gty_buf *out, int version, const dim *d, int nd,
                  const var *v, int nv, int recs)
{
    int      cnt = version == 5 ? 8 : 4, off = version == 1 ? 4 : 8;
    int      pass, i, k, r, nrec = 0, n = recs < 0 ? -recs : recs;
    uint64_t at[8] = { 0 };

    for (i = 0; i < nv; i++) nrec += v[i].nd > 0 && d[v[i].dims[0]].len == 0;

    /* Twice: the first time only to learn how long the header is. */
    for (pass = 0; pass < 2; pass++) {
        uint64_t next, bytes[8];

        gty_buf_clear(out);
        gty_buf_append(out, "CDF", 3);
        put_be(out, (uint64_t)version, 1);
        put_be(out, recs < 0 ? UINT64_MAX : (uint64_t)recs, cnt);
        put_be(out, 10, 4);
        put_be(out, (uint64_t)nd, cnt);
        for (i = 0; i < nd; i++) {
            put_name(out, d[i].name, cnt);
            put_be(out, d[i].len, cnt);
        }
        put_atts(out, global, cnt);
        put_be(out, 11, 4);
        put_be(out, (uint64_t)nv, cnt);
        for (i = 0; i < nv; i++) {
            uint64_t samples = 1;

            put_name(out, v[i].name, cnt);
            put_be(out, (uint64_t)v[i].nd, cnt);
            for (k = 0; k < v[i].nd; k++) {
                put_be(out, (uint64_t)v[i].dims[k], cnt);
                if (d[v[i].dims[k]].len) samples *= d[v[i].dims[k]].len;
            }
            put_atts(out, v[i].a, cnt);
            put_be(out, (uint64_t)v[i].type, 4);
            bytes[i] = samples * (uint64_t)size_of(v[i].type);
            put_be(out, (bytes[i] + 3) & ~(uint64_t)3, cnt);
            put_be(out, at[i], off);
        }
        next = out->len;
        for (k = 0; k < 2; k++)                    /* fixed, then records */
            for (i = 0; i < nv; i++) {
                int rec = v[i].nd > 0 && d[v[i].dims[0]].len == 0;

                if (rec != k) continue;
                at[i] = next;
                next += rec && nrec == 1 ? bytes[i]
                                         : (bytes[i] + 3) & ~(uint64_t)3;
            }
    }
    for (k = 0; k < 2; k++)
        for (r = 0; r < (k ? n : 1); r++)
            for (i = 0; i < nv; i++) {
                int rec = v[i].nd > 0 && d[v[i].dims[0]].len == 0;
                int j, samples = 1;

                if (rec != k) continue;
                for (j = 0; j < v[i].nd; j++)
                    if (d[v[i].dims[j]].len) samples *= (int)d[v[i].dims[j]].len;
                for (j = 0; j < samples; j++)
                    put_num(out, v[i].type, v[i].at(r * samples + j));
                if (!(rec && nrec == 1))
                    pad(out, (size_t)(samples * size_of(v[i].type)));
            }
}

static void put_file(const void *p, size_t n)
{
    FILE *f = fopen(NCF, "wb");

    if (!f) { CHECK(0); return; }
    if (n) fwrite(p, 1, n, f);
    fclose(f);
}

static gty_raster *open_built(int version, const dim *d, int nd, const var *v,
                              int nv, int recs, char *err)
{
    gty_buf     b = { 0, 0, 0 };
    gty_raster *r;

    build(&b, version, d, nd, v, nv, recs);
    put_file(b.data, b.len);
    gty_buf_free(&b);
    err[0] = 0;
    r = gty_raster_open(NCF, err, 512);
    if (!r && err[0] == 0) CHECK(0);
    return r;
}

/* The top-left tile, which is all any of these is. */
static float *tile_of(gty_raster *r)
{
    float *t = gty_xmalloc((size_t)r->tile_w * (size_t)r->tile_h * sizeof *t);
    CHECK(gty_raster_read_tile(r, 0, 0, 0, t) == 0);
    return t;
}

/* ---------------------------------------------------- a time by lat by lon */

#define NT 3
#define NY 4
#define NX 5
#define FILLED 27                             /* time 1, lat 1, lon 2 */

static double lat_at(int i)  { return -30.0 + 2.0 * i; }
static double lon_at(int i)  { return 100.0 + 0.5 * i; }
static double hour_at(int i) { return 6.0 * i; }
static double t_at(int i)    { return i == FILLED ? -9999 : 10 * i; }
static double flag_at(int i) { return i % 100; }
static double rec_at(int i)  { return i; }
static double zero_at(int i) { (void)i; return 0; }

static const dim TLL[] = { { "time", 0 }, { "lat", NY }, { "lon", NX } };

static const var CUBE[] = {
    { "lat", FLOAT, 1, { 1 }, { { "units", "degrees_north" } }, lat_at },
    { "lon", DOUBLE, 1, { 2 }, { { "units", "degrees_east" } }, lon_at },
    { "time", DOUBLE, 1, { 0 }, { { "units", "hours since 2001-01-01" } },
      hour_at },
    /* Fifteen bytes, so a reader that forgets the padding of a record is
       wrong from the second record on. */
    { "flag", BYTE, 2, { 0, 2 }, { { 0 } }, flag_at },
    { "t2m", SHORT, 3, { 0, 1, 2 },
      { { "scale_factor", NULL, DOUBLE, 1, { 0.5 } },
        { "add_offset", NULL, DOUBLE, 1, { -3.0 } },
        { "_FillValue", NULL, SHORT, 1, { -9999 } } }, t_at }
};

static void test_cube(void)
{
    static const int VERSION[] = { 1, 2, 5, 1 };
    char err[512];
    int  k, b, x, y;

    gty_test_group("netcdf: time by latitude by longitude");
    for (k = 0; k < 4; k++) {
        /* The last time round, the record count was never written back. */
        gty_raster *r = open_built(VERSION[k], TLL, 3, CUBE, 5,
                                   k == 3 ? -NT : NT, err);

        if (!r) { printf("  %s\n", err); CHECK(0); continue; }
        CHECK(r->width == NX && r->height == NY);
        CHECK(r->nbands == NT);
        CHECK(strcmp(r->dtname, "int16") == 0);
        CHECK(r->has_nodata && r->nodata == -9999.0);
        CHECK(r->scaled && r->scale == 0.5 && r->offset == -3.0);
        CHECK(strcmp(gty_raster_band_name(r, 0), "t2m 2001-01-01") == 0);
        CHECK(strcmp(gty_raster_band_name(r, 2), "t2m 2001-01-01T12:00") == 0);

        /* Latitude ascends in the file, so the file's last row is the top
           one; and a position is the center of its cell. */
        CHECK_NEAR(r->gt.a[0], 99.75, 1e-9);
        CHECK_NEAR(r->gt.a[1], 0.5, 1e-12);
        CHECK_NEAR(r->gt.a[3], -23.0, 1e-9);
        CHECK_NEAR(r->gt.a[5], -2.0, 1e-12);
        CHECK(gty_crs_is_geographic(r->crs));
        CHECK(r->has_proj && r->proj.kind == GTY_PROJ_LATLON);

        for (b = 0; b < NT; b++) {
            float *t;

            CHECK(gty_raster_select_band(r, b) == 0);
            t = tile_of(r);
            for (y = 0; y < NY; y++)
                for (x = 0; x < NX; x++) {
                    int   i = (b * NY + (NY - 1 - y)) * NX + x;
                    float v = t[y * r->tile_w + x];

                    if (i == FILLED) CHECK(v != v);
                    else             CHECK(v == (float)(10 * i * 0.5 - 3.0));
                }
            CHECK(t[NX] != t[NX]);             /* past the edge */
            free(t);
        }
        gty_raster_close(r);
    }
    gty_file_remove(NCF);
}

/* --------------------------------------------------------------- dates */

/* The first is NCEP's, whose own attribute says 0001/01/01; those beside a
   calendar's name were counted off a day at a time from the year 1 by a
   script that knows nothing of this code. */
static void test_dates(void)
{
    static const struct { double v; const char *units, *cal, *is; } T[] = {
        { -15769752, "hours since 1800-01-01 00:00:0.0", "", "0001-01-01" },
        { 1, "days since 1582-10-04", "standard", "1582-10-15" },
        { 1, "days since 1582-10-04", "proleptic_gregorian", "1582-10-05" },
        { 59, "days since 1900-01-01", "gregorian", "1900-03-01" },
        { 59, "days since 1900-01-01", "julian", "1900-02-29" },
        { 59, "days since 2000-01-01", "noleap", "2000-03-01" },
        { 59, "days since 2001-01-01", "366_day", "2001-02-29" },
        { 59, "days since 2001-01-01", "360_day", "2001-02-30" },
        { 722593.5, "days since 0001-1-1", "365_day", "1980-09-16T12:00" },
        { 0, "seconds since 2001-01-01T00:30:00 +01:00", "", "2000-12-31T23:30" },
        { 0.25, "minutes since 2001-01-01 00:00", "", "2001-01-01T00:00:15" },
        { 1.5, "sec since 2001-01-01 23:59:59Z", "", "2001-01-02T00:00:00.500" },
        { 1.0 / 3, "days since 2001-01-01", "", "2001-01-01T08:00" },
        /* The calendar's months, and only whole ones of them, but where all
           are alike. */
        { 5, "months since 1979-11-30", "", "1980-04-30" },
        { 3, "months since 1979-11-30", "", "" },
        { 0.5, "months since 1979-11-01", "", "" },
        { -131.5, "months since 1960-01-01", "360", "1949-01-16" },
        /* Nothing to go on. */
        { 1, "days since 0-0-0 00:00:0.0", "", "" },
        { 1, "days since 2001-02-29", "", "" },
        { 1, "days since 1900-02-29", "", "" },
        { 1, "days since 2000-02-29", "", "2000-03-01" },
        { 1, "days since 2001-01-01", "lunar", "" },
        { 1, "days", "", "" },
        { 1, "hPa since 2001-01-01", "", "" },
        { -1, "days since 0001-01-01", "", "" },
        { NAN, "days since 2001-01-01", "", "" },
        { 1e300, "days since 2001-01-01", "", "" }
    };
    char   s[48];
    size_t i;

    gty_test_group("netcdf: what a number of days since is");
    for (i = 0; i < sizeof T / sizeof T[0]; i++) {
        int ok;

        s[0] = 0;
        ok = gty_cf_time(T[i].v, 0.0, T[i].units, T[i].cal, s, sizeof s);
        if (ok != (T[i].is[0] != 0) || strcmp(s, T[i].is) != 0) {
            printf("  %g %s (%s): %s and not %s\n", T[i].v, T[i].units,
                   T[i].cal, s, T[i].is);
            CHECK(0);
        } else {
            CHECK(1);
        }
    }
    /* A float32 of a third of a day in a century's worth is minutes out. */
    CHECK(gty_cf_time((float)(36500 + 1.0 / 3), 36500 * 6e-8,
                      "days since 1900-01-01", "", s, sizeof s) == 1);
    CHECK(strcmp(s, "1999-12-08T08:00") == 0);
}

/* ------------------------------------------- what it says about itself */

static const char *said(const gty_raster *r, const char *key)
{
    int i;

    for (i = 0; i < gty_meta_count(r->meta); i++)
        if (strcmp(gty_meta_key(r->meta, i), key) == 0)
            return gty_meta_value(r->meta, i);
    return "";
}

static double level_at(int i) { return i ? 850 : 1000; }
static double name_at(int i)  { return "one two\0"[i]; }
static double seven_at(int i) { return 7 + i; }

static void test_said(void)
{
    static const dim D[] = { { "time", 2 }, { "level", 2 }, { "lat", NY },
                             { "lon", NX }, { "run", 1 }, { "len", 4 } };
    static const att G[] = {
        { "title", "A  title\nin two lines" },
        { "version", NULL, DOUBLE, 1, { 0.1 } },
        { "numbers", NULL, INT, 3, { 1, -2, 3 } }, { 0 }, { 0 }, { 0 }, { 0 }
    };
    static const var V[] = {
        { "lat", FLOAT, 1, { 2 }, { { "units", "degrees_north" } }, lat_at },
        { "lon", DOUBLE, 1, { 3 }, { { "units", "degrees_east" } }, lon_at },
        { "time", DOUBLE, 1, { 0 }, { { "units", "hours since 2001-01-01" } },
          hour_at },
        { "level", SHORT, 1, { 1 }, { { "units", "hPa" } }, level_at },
        { "nav_lat", SHORT, 2, { 2, 3 },
          { { "units", "degrees_north" }, { "scale_factor", NULL, DOUBLE, 1, { 2 } } },
          zero_at },
        { "a_variable_with_a_name_that_is_a_good_deal_longer_than_there_is_any_"
          "need_of_and_then_some_more_of_it_to_be_quite_sure", SHORT, 4,
          { 0, 1, 2, 3 },
          { { "units", "m s-1" }, { "long_name", "Wind" },
            { "missing_value", NULL, SHORT, 2, { -1, -2 } },
            { "scale_factor", NULL, DOUBLE, 1, { 2 } } }, zero_at },
        { "run", INT, 1, { 4 }, { { "units", "days since 2001-02-28" } },
          seven_at },
        { "names", CHAR, 2, { 1, 5 }, { { 0 } }, name_at }
    };
    char        err[512];
    const char *nm;
    gty_raster *r;
    int         i, k;

    gty_test_group("netcdf: what a file says about itself");
    global = G;
    r = open_built(1, D, 6, V, 8, 0, err);
    global = &NOTHING;
    if (!r) { printf("  %s\n", err); CHECK(0); return; }

    CHECK(strcmp(said(r, "title"), "A title in two lines") == 0);
    CHECK(strcmp(said(r, "version"), "0.1") == 0);
    CHECK(strcmp(said(r, "numbers"), "1, -2, 3") == 0);

    /* What is drawn has its unit, whichever band of it is on screen, and is
       not said again in a line of its own. */
    CHECK(r->nbands == 5);
    for (i = 0; i < 4; i++)
        CHECK(gty_raster_unit(r, i) && strcmp(gty_raster_unit(r, i), "m s-1") == 0);
    CHECK(strcmp(said(r, "nav_lat"), "") == 0);
    for (i = k = 0; i < gty_meta_count(r->meta); i++) {
        const char *key = gty_meta_key(r->meta, i);

        /* The end of a long key is the part that says what it is. */
        if (strcmp(gty_meta_value(r->meta, i), "Wind") == 0)
            k += strlen(key) > 10 && strcmp(key + strlen(key) - 10, "/long_name") == 0;
        CHECK(!strstr(gty_meta_key(r->meta, i), "scale_factor"));
        CHECK(!strstr(gty_meta_key(r->meta, i), "/units"));
    }
    CHECK(k == 1);

    /* And what is not drawn has one. */
    CHECK(strcmp(said(r, "lon"), "float64 [lon 5], 100, 100.5, 101, 101.5, 102 "
                                 "degrees_east") == 0);
    CHECK(strcmp(said(r, "level"), "int16 [level 2], 1000, 850 hPa") == 0);
    CHECK(strcmp(said(r, "run"), "2001-03-07 (7 days since 2001-02-28)") == 0);
    CHECK(strcmp(said(r, "names"), "one, two") == 0);

    /* However long the variable's name, the bands of it are told apart, and
       where each sample is comes last of all. */
    nm = gty_raster_band_name(r, 1);
    CHECK(strlen(nm) == 127);
    CHECK(strcmp(nm + 127 - 25, " 2001-01-01 level=850 hPa") == 0);
    nm = gty_raster_band_name(r, 2);
    CHECK(strstr(nm, " 2001-01-01T06:00 level=1000 hPa") != NULL);
    CHECK(strcmp(gty_raster_band_name(r, 4), "nav_lat") == 0);
    gty_raster_close(r);
    gty_file_remove(NCF);
}

/* A range of 1e-317 to 1e-314 is integers read as doubles by whoever wrote it,
   and the picture is one color if it is believed. */
static void test_range(void)
{
    static const dim D[] = { { "y", 2 }, { "x", 3 } };
    var         v[] = { { "z", INT, 2, { 0, 1 },
                          { { "actual_range", NULL, DOUBLE, 2, { 0, 5 } } },
                          rec_at } };
    char        err[512];
    gty_raster *r = open_built(1, D, 2, v, 1, 0, err);

    gty_test_group("netcdf: a range that is not one");
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(r->has_range && r->vmax == 5);
    gty_raster_close(r);
    v[0].a[0].num[0] = 2.4e-317;
    v[0].a[0].num[1] = 1.1e-314;
    r = open_built(1, D, 2, v, 1, 0, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(!r->has_range);
    gty_raster_close(r);
    gty_file_remove(NCF);
}

/* ------------------------------------------------------ order and packing */


static void test_order(void)
{
    static const dim D[] = { { "row", 0 }, { "col", 3 } };
    static const var V[] = { { "b", BYTE, 2, { 0, 1 }, { { 0 } }, rec_at } };
    static const dim T[] = { { "lon", NX }, { "lat", NY }, { "band", 2 } };
    static const var W[] = {
        { "lat", DOUBLE, 1, { 1 }, { { "units", "degrees_north" } }, lat_at },
        { "lon", DOUBLE, 1, { 0 }, { { "units", "degrees_east" } }, lon_at },
        { "p", INT, 3, { 0, 1, 2 }, { { 0 } }, rec_at }
    };
    char        err[512];
    gty_raster *r;
    float      *t;
    int         x, y;

    gty_test_group("netcdf: the order samples come in");

    /* One record variable alone is packed with no padding.  Nothing says
       which way up it is, so the first row is the bottom one. */
    r = open_built(1, D, 2, V, 1, 4, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(gty_gt_is_identity(&r->gt));
    CHECK(strstr(r->detail, "not placed") != NULL);
    t = tile_of(r);
    for (y = 0; y < 4; y++)
        for (x = 0; x < 3; x++)
            CHECK(t[y * r->tile_w + x] == (float)((3 - y) * 3 + x));
    free(t);
    gty_raster_close(r);

    /* Longitude slowest and a band index fastest, which is how some
       satellite products really are laid out. */
    r = open_built(1, T, 3, W, 3, 0, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(r->width == NX && r->height == NY && r->nbands == 2);
    CHECK(strcmp(gty_raster_band_name(r, 1), "p band[1]") == 0);
    CHECK(gty_raster_select_band(r, 1) == 0);
    t = tile_of(r);
    for (y = 0; y < NY; y++)
        for (x = 0; x < NX; x++)
            CHECK(t[y * r->tile_w + x] ==
                  (float)((x * NY + (NY - 1 - y)) * 2 + 1));
    free(t);
    gty_raster_close(r);
    gty_file_remove(NCF);
}

/* -------------------------------------------------------- what is missing */

static double u_at(int i)
{
    static const double V[] = { -1, -2, 5, -128, 0, 9 };
    return V[i];
}
static double f_at(int i)
{
    static const double V[] = { 1, 9.9692099683868690e+36, 3, NAN, 5, -999 };
    return V[i];
}

static void test_missing(void)
{
    static const dim D[] = { { "y", 2 }, { "x", 3 } };
    static const var V[] = {
        { "u", BYTE, 2, { 0, 1 },
          { { "_Unsigned", "true" },
            { "_FillValue", NULL, BYTE, 1, { -1 } } }, u_at },
        { "f", FLOAT, 2, { 0, 1 }, { { 0 } }, f_at },
        { "g", FLOAT, 2, { 0, 1 },
          { { "missing_value", NULL, DOUBLE, 2, { -999, 3 } } }, f_at }
    };
    char        err[512];
    gty_raster *r = open_built(1, D, 2, V, 3, 0, err);
    float      *t;
    int         w;

    gty_test_group("netcdf: what counts as missing");
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    w = r->tile_w;

    /* Signed bytes that are meant as unsigned, the missing one with them.
       File row 0 is the bottom one. */
    t = tile_of(r);
    CHECK(t[w] != t[w]);
    CHECK(t[w + 1] == 254.0f);
    CHECK(t[w + 2] == 5.0f);
    CHECK(t[0] == 128.0f);
    free(t);

    /* Nothing declared, so the library's own fill is what is missing. */
    CHECK(gty_raster_select_band(r, 1) == 0);
    t = tile_of(r);
    CHECK(t[w] == 1.0f && t[w + 1] != t[w + 1] && t[w + 2] == 3.0f);
    CHECK(t[0] != t[0] && t[1] == 5.0f && t[2] == -999.0f);
    free(t);

    /* Something declared, so that is what is missing, and only that. */
    CHECK(gty_raster_select_band(r, 2) == 0);
    t = tile_of(r);
    CHECK(t[w + 1] > 9e36f && t[w + 2] != t[w + 2] && t[2] != t[2]);
    free(t);
    gty_raster_close(r);
    gty_file_remove(NCF);
}

/* --------------------------------------------------------------- placing */

static double uneven_at(int i)
{
    static const double V[] = { 0, 1, 2, 4 };
    return V[i];
}
static double wobble_at(int i) { return -30.0 + 2.0 * i + (i == 1 ? 0.05 : 0.0); }
static double down_at(int i)   { return 4000.0 - i; }
static double east_at(int i)   { return 300.0 + i; }

#define WKT "PROJCS[\"x\",GEOGCS[\"y\",DATUM[\"z\",SPHEROID[\"s\",6378137," \
    "298.257223563,AUTHORITY[\"EPSG\",\"7030\"]],AUTHORITY[\"EPSG\",\"6326\"]]]," \
    "PROJECTION[\"Transverse_Mercator\"],UNIT[\"metre\",1,AUTHORITY[\"EPSG\"," \
    "\"9001\"]]%s]"

static void test_placing(void)
{
    static const dim D[] = { { "lat", NY }, { "lon", NX } };
    var         v[4];
    char        err[512], wkt[512];
    gty_raster *r;
    float      *t;
    double      lon, lat;

    gty_test_group("netcdf: where it is on the ground");
    memset(v, 0, sizeof v);
    v[0] = CUBE[0]; v[0].dims[0] = 0;
    v[1] = CUBE[1]; v[1].dims[0] = 1;
    v[2].name = "z"; v[2].type = INT; v[2].nd = 2;
    v[2].dims[0] = 0; v[2].dims[1] = 1; v[2].at = rec_at;

    /* Uneven by a whole cell: drawn, the right way up, and not placed. */
    v[0].at = uneven_at;
    r = open_built(1, D, 2, v, 3, 0, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(gty_gt_is_identity(&r->gt));
    CHECK(r->crs[0] == 0 && !r->has_proj);
    CHECK(strstr(r->detail, "lat is not evenly spaced") != NULL);
    t = tile_of(r);
    CHECK(t[0] == (float)((NY - 1) * NX));
    free(t);
    gty_raster_close(r);

    /* Uneven by a fortieth of one, which a Gaussian grid is: placed. */
    v[0].at = wobble_at;
    r = open_built(1, D, 2, v, 3, 0, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(!gty_gt_is_identity(&r->gt));
    gty_raster_close(r);

    /* A projection in CF's own words, its coordinates in kilometers and its
       rows from the north, with a false easting in the same kilometers. */
    v[0].at = down_at;
    v[1].at = east_at;
    v[0].a[0].text = v[1].a[0].text = "km";
    v[2].a[0].name = "grid_mapping"; v[2].a[0].text = "crs";
    v[3].name = "crs"; v[3].type = INT; v[3].at = zero_at;
    {
        static const att A[] = {
            { "grid_mapping_name", "transverse_mercator" },
            { "longitude_of_central_meridian", NULL, DOUBLE, 1, { -117 } },
            { "scale_factor_at_central_meridian", NULL, DOUBLE, 1, { 0.9996 } },
            { "false_easting", NULL, DOUBLE, 1, { 500 } },
            { "semi_major_axis", NULL, DOUBLE, 1, { 6378137 } },
            { "inverse_flattening", NULL, DOUBLE, 1, { 298.257223563 } }
        };
        memcpy(v[3].a, A, sizeof A);
    }
    r = open_built(1, D, 2, v, 4, 0, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK_NEAR(r->gt.a[0], 299.5, 1e-9);
    CHECK_NEAR(r->gt.a[3], 4000.5, 1e-9);
    CHECK(strcmp(r->crs, "transverse_mercator") == 0);
    CHECK(r->has_proj && r->proj.unit == 1000.0);
    /* 300 km, 4000 km in UTM zone 11 north, as cs2cs has it. */
    CHECK(gty_proj_to_lonlat(&r->proj, 300, 4000, &lon, &lat) == 0);
    CHECK_NEAR(lon, -119.2223914, 1e-6);
    CHECK_NEAR(lat, 36.1240958, 1e-6);
    t = tile_of(r);
    CHECK(t[0] == 0.0f);
    free(t);
    gty_raster_close(r);

    /* Without a figure of the Earth it is named and not placed. */
    memset(&v[3].a[4], 0, 2 * sizeof v[3].a[4]);
    r = open_built(1, D, 2, v, 4, 0, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(strcmp(r->crs, "transverse_mercator") == 0 && !r->has_proj);
    gty_raster_close(r);

    /* Stereographic, about a pole and about somewhere else. */
    {
        static const att A[] = {
            { "grid_mapping_name", "stereographic" },
            { "longitude_of_projection_origin", NULL, DOUBLE, 1, { 20 } },
            { "latitude_of_projection_origin", NULL, DOUBLE, 1, { 90 } },
            { "scale_factor_at_projection_origin", NULL, DOUBLE, 1, { 0.9996 } },
            { "semi_major_axis", NULL, DOUBLE, 1, { 6378137 } },
            { "inverse_flattening", NULL, DOUBLE, 1, { 298.257223563 } }
        };
        memcpy(v[3].a, A, sizeof A);
    }
    r = open_built(1, D, 2, v, 4, 0, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(r->has_proj);
    CHECK(gty_proj_to_lonlat(&r->proj, 300, 4000, &lon, &lat) == 0);
    CHECK_NEAR(lon, -164.2891533, 1e-6);              /* cs2cs again */
    CHECK_NEAR(lat, 55.1456624, 1e-6);
    gty_raster_close(r);
    v[3].a[2].num[0] = 45;
    r = open_built(1, D, 2, v, 4, 0, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(r->has_proj);
    CHECK(gty_proj_to_lonlat(&r->proj, 300, 4000, &lon, &lat) == 0);
    CHECK_NEAR(lon, 33.51141340, 1e-7);
    CHECK_NEAR(lat, 79.49464999, 1e-7);
    gty_raster_close(r);

    /* A code, which has to be the system's own and not its datum's or its
       unit's -- the last one in the text is the unit's when the system has
       none. */
    v[0].a[0].text = v[1].a[0].text = "m";
    memset(v[3].a, 0, sizeof v[3].a);
    v[3].a[0].name = "spatial_ref"; v[3].a[0].text = wkt;
    snprintf(wkt, sizeof wkt, WKT, ",AUTHORITY[\"EPSG\",\"32611\"]");
    r = open_built(1, D, 2, v, 4, 0, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(strcmp(r->crs, "EPSG:32611") == 0);
    gty_raster_close(r);
    snprintf(wkt, sizeof wkt, WKT, "");
    r = open_built(1, D, 2, v, 4, 0, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(strncmp(r->crs, "EPSG", 4) != 0);
    gty_raster_close(r);
    gty_file_remove(NCF);
}

/* --------------------------------------------------- GMT's old one-D grids */

static double three_at(int i) { static const double V[] = { 4, 3 };  return V[i]; }
static double xr_at(int i)    { static const double V[] = { 10, 16 }; return V[i]; }
static double yr_at(int i)    { static const double V[] = { 0, 12 }; return V[i]; }

static void test_old_gmt(void)
{
    static const dim D[] = { { "side", 2 }, { "xysize", 12 } };
    var v[] = {
        { "x_range", DOUBLE, 1, { 0 }, { { 0 } }, xr_at },
        { "y_range", DOUBLE, 1, { 0 }, { { 0 } }, yr_at },
        { "dimension", INT, 1, { 0 }, { { 0 } }, three_at },
        { "z", FLOAT, 1, { 1 },
          { { "node_offset", NULL, INT, 1, { 0 } } }, rec_at }
    };
    char err[512];
    int  node;

    gty_test_group("netcdf: GMT's one-dimensional grids");
    for (node = 0; node < 2; node++) {
        gty_raster *r;
        float      *t;

        v[3].a[0].num[0] = node;
        r = open_built(1, D, 2, v, 4, 0, err);
        if (!r) { printf("  %s\n", err); CHECK(0); continue; }
        CHECK(r->width == 4 && r->height == 3);
        /* Four nodes from 10 to 16 are 2 apart and reach a half cell past
           each end; four pixels from 10 to 16 are 1.5 wide and do not. */
        CHECK_NEAR(r->gt.a[1], node ? 1.5 : 2.0, 1e-12);
        CHECK_NEAR(r->gt.a[0], node ? 10.0 : 9.0, 1e-12);
        CHECK_NEAR(r->gt.a[5], node ? -4.0 : -6.0, 1e-12);
        CHECK_NEAR(r->gt.a[3], node ? 12.0 : 15.0, 1e-12);
        t = tile_of(r);
        CHECK(t[0] == 0.0f && t[3] == 3.0f && t[r->tile_w] == 4.0f);
        free(t);
        gty_raster_close(r);
    }
    gty_file_remove(NCF);
}

/* ------------------------------------------------- how many, and refusals */

static void test_choosing(void)
{
    static const dim MANY[] = { { "step", 20000 }, { "y", 2 }, { "x", 2 } };
    static const var TWO[] = {
        { "a", BYTE, 3, { 0, 1, 2 }, { { 0 } }, zero_at },
        { "b", BYTE, 3, { 0, 1, 2 }, { { 0 } }, zero_at }
    };
    static const dim LIST[] = { { "n", 9 } };
    static const var LINE[] = { { "z", FLOAT, 1, { 0 }, { { 0 } }, rec_at } };
    var         v[3];
    char        err[512];
    gty_raster *r;
    gty_buf     b = { 0, 0, 0 };

    gty_test_group("netcdf: what is shown and what is refused");

    r = open_built(1, MANY, 3, TWO, 2, 0, err);
    if (!r) { printf("  %s\n", err); CHECK(0); return; }
    CHECK(r->nbands == 2 * 4999);
    CHECK(strcmp(gty_raster_band_name(r, 4999), "b step[0]") == 0);
    CHECK(strstr(r->detail, "the first 4999 of each") != NULL);
    gty_raster_close(r);

    /* The edges of cells are described by the coordinate they belong to and
       are not a picture, though they have two dimensions like one. */
    memset(v, 0, sizeof v);
    v[0] = CUBE[0]; v[0].dims[0] = 1;
    v[0].a[1].name = "bounds"; v[0].a[1].text = "lat_bnds";
    v[1].name = "lat_bnds"; v[1].type = DOUBLE; v[1].nd = 2;
    v[1].dims[0] = 1; v[1].dims[1] = 2; v[1].at = rec_at;
    r = open_built(1, TLL, 3, v, 2, 1, err);
    CHECK(r == NULL);
    CHECK(strstr(err, "no grid in it") != NULL);

    r = open_built(1, LIST, 1, LINE, 1, 0, err);
    CHECK(r == NULL);
    CHECK(strstr(err, "ogr2ogr -f CSV") != NULL);

    build(&b, 1, TLL, 3, CUBE, 5, NT);
    put_file(b.data, b.len - 4);
    r = gty_raster_open(NCF, err, (int)sizeof err);
    CHECK(r == NULL);
    CHECK(strstr(err, "t2m is cut short") != NULL);
    b.data[3] = 4;
    put_file(b.data, b.len);
    r = gty_raster_open(NCF, err, (int)sizeof err);
    CHECK(r == NULL);
    CHECK(strstr(err, "version") != NULL);
    gty_buf_free(&b);
    gty_file_remove(NCF);
}

/* ---------------------------------------------------------------- damage */

static void open_and_read(void)
{
    char        err[512] = { 0 };
    gty_raster *r = gty_netcdf_open(NCF, err, (int)sizeof err);

    if (r) {
        float *t = gty_xmalloc((size_t)r->tile_w * (size_t)r->tile_h * sizeof *t);
        (void)gty_raster_read_tile(r, 0, 0, 0, t);
        free(t);
        gty_raster_close(r);
    }
    /* Either answer will do.  No answer, or none given for a refusal, will
       not. */
    CHECK(r != NULL || err[0] != 0);
}

/* One file, held open and rewritten in place: making a new one for each of
   these thousands of openings took ten times as long. */
static void test_damage(void)
{
    gty_buf b = { 0, 0, 0 };
    size_t  i;
    FILE   *f;

    gty_test_group("netcdf: every prefix, and every byte wrong");
    build(&b, 1, TLL, 3, CUBE, 5, 1);
    f = fopen(NCF, "w+b");
    if (!f) { CHECK(0); gty_buf_free(&b); return; }
    for (i = 0; i < b.len; i++) {
        if (i) fwrite(b.data + i - 1, 1, 1, f);
        fflush(f);
        open_and_read();
    }
    for (i = 4; i < b.len; i++) {
        fseek(f, (long)i, SEEK_SET);
        fputc(i % 2 ? 0x7f : 0xff, f);
        fflush(f);
        open_and_read();
        fseek(f, (long)i, SEEK_SET);
        fputc(b.data[i], f);
    }
    fclose(f);
    gty_buf_free(&b);
    gty_file_remove(NCF);
}

void gty_tests_netcdf(void)
{
    test_cube();
    test_dates();
    test_said();
    test_range();
    test_order();
    test_missing();
    test_placing();
    test_old_gmt();
    test_choosing();
    test_damage();
}
