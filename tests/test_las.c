/* test_las.c -- LAS point clouds, from fixtures laid out by hand.
 *
 * Every value in a fixture is computed from the number of its point, so a
 * reader that takes a field from the wrong offset, or the right one from the
 * wrong record, is caught at whichever point is asked.  The writer here is
 * written from the specification's tables and shares nothing with las.c.
 */
#include "test.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/las.h"
#include "data/raster.h"
#include "data/vector.h"
#include "util/util.h"

#define LFILE "gty_test.las"

typedef struct {
    uint8_t b[16384];
    size_t  n;
} image;

static void p16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void p32(uint8_t *p, uint32_t v) { p16(p, v & 0xffff); p16(p + 2, v >> 16); }

static void p64(uint8_t *p, uint64_t v)
{
    p32(p, (uint32_t)v);
    p32(p + 4, (uint32_t)(v >> 32));
}

static void pdbl(uint8_t *p, double d)
{
    uint64_t u;
    memcpy(&u, &d, sizeof u);
    p64(p, u);
}

static const int LEN[11] = { 20, 28, 26, 34, 57, 63, 30, 36, 38, 59, 67 };

/* The offsets of the specification's tables 7 to 17, written out again. */
static int time_at(int f) { return f == 0 || f == 2 ? -1 : f < 6 ? 20 : 22; }
static int rgb_at(int f)
{
    switch (f) {
    case 2: return 20;
    case 3: case 5: return 28;
    case 7: case 8: case 10: return 30;
    default: return -1;
    }
}

static int raw_x(int i) { return 100 * i - 300; }
static int raw_y(int i) { return 50 * (i % 3) + 7 * i; }
static int raw_z(int i) { return -40 + 9 * i; }
#define T0 312345678.0

static void header(image *m, int minor, int fmt, int npts)
{
    int hs = minor >= 4 ? 375 : minor == 3 ? 235 : 227;

    memset(m, 0, sizeof *m);
    memcpy(m->b, "LASF", 4);
    m->b[24] = 1;
    m->b[25] = (uint8_t)minor;
    p16(m->b + 94, (unsigned)hs);
    p32(m->b + 96, (uint32_t)hs);
    m->b[104] = (uint8_t)fmt;
    p16(m->b + 105, (unsigned)LEN[fmt]);
    p32(m->b + 107, (uint32_t)npts);
    pdbl(m->b + 131, 0.01); pdbl(m->b + 139, 0.02); pdbl(m->b + 147, 0.5);
    pdbl(m->b + 155, 500000.0);
    pdbl(m->b + 163, 6000000.0);
    pdbl(m->b + 171, 100.0);
    if (minor >= 4) p64(m->b + 247, (uint64_t)npts);
    m->n = (size_t)hs;
}

static void vlr(image *m, const char *user, int id, const void *body, int len)
{
    uint8_t *p = m->b + m->n;

    memcpy(p + 2, user, strlen(user));
    p16(p + 18, (unsigned)id);
    p16(p + 20, (unsigned)len);
    memcpy(p + 54, body, (size_t)len);
    m->n += 54 + (size_t)len;
    p32(m->b + 96, (uint32_t)m->n);
    m->b[100]++;
}

static void points(image *m, int fmt, int npts, int extra)
{
    int i, k, rl = LEN[fmt] + extra;

    p16(m->b + 105, (unsigned)rl);
    for (i = 0; i < npts; i++, m->n += (size_t)rl) {
        uint8_t *p = m->b + m->n;

        p32(p, (uint32_t)raw_x(i));
        p32(p + 4, (uint32_t)raw_y(i));
        p32(p + 8, (uint32_t)raw_z(i));
        p16(p + 12, (unsigned)(1000 + i));
        if (fmt < 6) {
            p[14] = (uint8_t)((i % 5 + 1) | (5 << 3) | 0x80);
            p[15] = (uint8_t)((i % 7) | 0x60);        /* flags above it */
            p[17] = 99;
            p16(p + 18, (unsigned)(70 + i));
        } else {
            p[14] = (uint8_t)((i % 5 + 9) | (15 << 4));
            p[15] = 0xff;
            p[16] = (uint8_t)(60 + i);                /* past five bits */
            p[17] = 99;
            p16(p + 20, (unsigned)(70 + i));
        }
        if (time_at(fmt) > 0) pdbl(p + time_at(fmt), T0 + 0.25 + i * 0.5);
        if (rgb_at(fmt) > 0)
            for (k = 0; k < 3; k++)
                p16(p + rgb_at(fmt) + 2 * k, (unsigned)(i * 3 + k * 20000));
        if (fmt == 8 || fmt == 10) p16(p + 36, (unsigned)(40000 + i));
        memset(p + LEN[fmt], 0xee, (size_t)extra);
    }
}

static int put(const image *m, size_t n)
{
    FILE *f = fopen(LFILE, "wb");

    if (!f) return -1;
    fwrite(m->b, 1, n, f);
    fclose(f);
    return 0;
}

static gty_raster *load(const image *m, int64_t max, char *err)
{
    err[0] = 0;
    if (put(m, m->n) != 0) return NULL;
    return max ? gty_las_open_max(LFILE, max, err, 512)
               : gty_raster_open(LFILE, err, 512);
}

static int channel(const gty_vector *v, const char *name)
{
    int i;

    for (i = 0; i < v->nfields; i++)
        if (strcmp(v->name[i], name) == 0) return i;
    return -1;
}

/* A refusal, and the words that have to be in it. */
static void refused(const image *m, const char *a, const char *b)
{
    char        err[512];
    gty_raster *r = load(m, 0, err);

    CHECK(r == NULL);
    if (r) { gty_raster_close(r); return; }
    if (!strstr(err, a) || !strstr(err, b)) printf("  said: %s\n", err);
    CHECK(strstr(err, a) != NULL);
    CHECK(strstr(err, b) != NULL);
}

static void test_formats(void)
{
    static image m;
    char err[512];
    int  fmt, i;

    gty_test_group("las: every point format");
    for (fmt = 0; fmt <= 10; fmt++) {
        int         minor = fmt >= 6 ? 4 : fmt >= 4 ? 3 : fmt >= 2 ? 2 : fmt;
        gty_raster *r;
        gty_vector *v;

        header(&m, minor, fmt, 8);
        points(&m, fmt, 8, fmt % 3);          /* and with extra bytes */
        r = load(&m, 0, err);
        CHECK(r != NULL);
        if (!r) { printf("  %d said: %s\n", fmt, err); continue; }
        v = gty_raster_vector(r);
        CHECK(v && v->npts == 8 && v->nfeat == 1 && v->lines == 0);
        CHECK(v->field == 0 && strcmp(v->name[0], "elevation") == 0);
        CHECK(!v->crs[0] && !v->has_proj);
        CHECK((channel(v, "gps time - 312345678") >= 0) == (time_at(fmt) > 0));
        CHECK((channel(v, "red") >= 0) == (rgb_at(fmt) > 0));
        CHECK((channel(v, "near infrared") >= 0) == (fmt == 8 || fmt == 10));
        for (i = 0; i < 8; i++) {
#define AT(nm) (double)gty_vector_value(v, channel(v, nm), i)
            CHECK_NEAR(v->x[i], 500000.0 + 0.01 * raw_x(i), 1e-6);
            CHECK_NEAR(v->y[i], 6000000.0 + 0.02 * raw_y(i), 1e-6);
            CHECK_NEAR(AT("elevation"), 100.0 + 0.5 * raw_z(i), 1e-4);
            CHECK_NEAR(AT("intensity"), 1000 + i, 0);
            CHECK_NEAR(AT("classification"), fmt < 6 ? i % 7 : 60 + i, 0);
            CHECK_NEAR(AT("return number"), i % 5 + (fmt < 6 ? 1 : 9), 0);
            CHECK_NEAR(AT("point source"), 70 + i, 0);
            if (time_at(fmt) > 0)
                CHECK_NEAR(AT("gps time - 312345678"), 0.25 + i * 0.5, 0);
            if (rgb_at(fmt) > 0) {
                CHECK_NEAR(AT("red"), i * 3, 0);
                CHECK_NEAR(AT("green"), i * 3 + 20000, 0);
                CHECK_NEAR(AT("blue"), i * 3 + 40000, 0);
            }
            if (fmt == 8 || fmt == 10)
                CHECK_NEAR(AT("near infrared"), 40000 + i, 0);
#undef AT
        }
        gty_raster_close(r);
    }
}

static void test_thinning(void)
{
    static image m;
    static const struct { int max, n; const char *say; } T[] = {
        { 10, 10, "LAS 1.2 format 0, 10 points" },
        { 9,   5, "every 2nd of 10 points" },
        { 5,   5, "every 2nd of 10 points" },
        { 4,   4, "every 3rd of 10 points" },
        { 1,   1, "every 10th of 10 points" },
    };
    char err[512];
    int  k, i;

    gty_test_group("las: a cloud past the bound is thinned, and says so");
    header(&m, 2, 0, 10);
    points(&m, 0, 10, 0);
    for (k = 0; k < GTY_COUNT(T); k++) {
        gty_raster *r = load(&m, T[k].max, err);
        gty_vector *v;
        int         stride = (10 + T[k].max - 1) / T[k].max;

        CHECK(r != NULL);
        if (!r) continue;
        v = gty_raster_vector(r);
        CHECK(v->npts == T[k].n);
        CHECK(strstr(r->detail, T[k].say) != NULL);
        for (i = 0; i < v->npts; i++)
            CHECK_NEAR(v->x[i], 500000.0 + 0.01 * raw_x(i * stride), 1e-6);
        gty_raster_close(r);
    }

    /* A file that stopped arriving keeps what did, and says so. */
    m.n -= 3 * 20 + 5;
    {
        gty_raster *r = load(&m, 0, err);
        CHECK(r != NULL);
        if (r) {
            CHECK(gty_raster_vector(r)->npts == 6);
            CHECK(strstr(r->detail, "6 points -- truncated, it claims 10"));
            gty_raster_close(r);
        }
    }
}

#define UTM11 "PROJCS[\"NAD83 / UTM zone 11N\",GEOGCS[\"NAD83\",DATUM[" \
    "\"North_American_Datum_1983\",SPHEROID[\"GRS 1980\",6378137," \
    "298.257222101,AUTHORITY[\"EPSG\",\"7019\"]],AUTHORITY[\"EPSG\"," \
    "\"6269\"]],PRIMEM[\"Greenwich\",0],UNIT[\"degree\"," \
    "0.0174532925199433],AUTHORITY[\"EPSG\",\"4269\"]],PROJECTION[" \
    "\"Transverse_Mercator\"],PARAMETER[\"latitude_of_origin\",0]," \
    "PARAMETER[\"central_meridian\",-117],PARAMETER[\"scale_factor\"," \
    "0.9996],PARAMETER[\"false_easting\",500000],PARAMETER[" \
    "\"false_northing\",0],UNIT[\"metre\",1,AUTHORITY[\"EPSG\",\"9001\"]]"
#define NAVD88FT ",VERT_CS[\"NAVD88 height (ftUS)\",VERT_DATUM[" \
    "\"North American Vertical Datum 1988\",2005],UNIT[\"US survey foot\"," \
    "0.304800609601219],AUTHORITY[\"EPSG\",\"6360\"]]]"

/* What the metadata says under a name, or "" for nothing. */
static const char *told(const gty_raster *r, const char *key)
{
    int i;

    for (i = 0; i < gty_meta_count(r->meta); i++)
        if (strcmp(gty_meta_key(r->meta, i), key) == 0)
            return gty_meta_value(r->meta, i);
    return "";
}

static void is(const char *got, const char *want)
{
    if (!got) got = "nothing";
    if (strcmp(got, want) != 0) printf("  said: %s\n  not:  %s\n", got, want);
    CHECK(strcmp(got, want) == 0);
}

static void evlr(image *m, const char *user, int id, const void *body, int len)
{
    uint8_t *p = m->b + m->n;

    if (!m->b[243]) p64(m->b + 235, m->n);
    m->b[243]++;
    memcpy(p + 2, user, strlen(user));
    p16(p + 18, (unsigned)id);
    p64(p + 20, (uint64_t)len);
    memcpy(p + 28, "a long record", 13);
    memcpy(p + 60, body, (size_t)len);
    m->n += 60 + (size_t)len;
}

static void test_metadata(void)
{
    static image m;
    char         err[512];
    gty_raster  *r;
    gty_vector  *v;
    uint8_t      extra[192], names[32], keys[24];
    int          i;

    gty_test_group("las: the header and the records");
    header(&m, 2, 1, 5);
    p16(m.b + 4, 42);
    p16(m.b + 6, 1);
    p32(m.b + 8, 0x12345678);
    p16(m.b + 12, 0x9abc);
    p16(m.b + 14, 0xdef0);
    for (i = 0; i < 8; i++) m.b[16 + i] = (uint8_t)(0x10 + i);
    /* All thirty-two bytes, with no NUL to end them. */
    memcpy(m.b + 26, "A SENSOR WITH A THIRTY-TWO NAME!", 32);
    memcpy(m.b + 58, "a program", 9);
    p16(m.b + 90, 45);
    p16(m.b + 92, 2019);
    p32(m.b + 111, 3);
    p32(m.b + 119, 2);
    pdbl(m.b + 163, -0.0);
    for (i = 0; i < 6; i++) pdbl(m.b + 179 + 8 * i, i + 0.5);
    memset(names, 0, sizeof names);
    names[0] = 2;  memcpy(names + 1, "Ground", 6);
    names[16] = 9; memcpy(names + 17, "Water", 5);
    vlr(&m, "LASF_Spec", 0, names, 32);
    vlr(&m, "LASF_Spec", 3, "flown twice", 12);
    memset(extra, 0, sizeof extra);
    extra[2] = 9;
    memcpy(extra + 4, "pulse width", 11);
    memcpy(extra + 160, "in ns", 5);
    vlr(&m, "LASF_Spec", 4, extra, 192);
    vlr(&m, "ours", 9, "\001\002\003", 3);
    vlr(&m, "ours", 10, "<a><b>deep</b></a>", 18);
    points(&m, 1, 5, 0);
    r = load(&m, 0, err);
    CHECK(r != NULL);
    if (!r) { printf("  said: %s\n", err); return; }
    is(told(r, "File Source ID"), "42");
    is(told(r, "Global Encoding"), "0x0001, adjusted standard GPS time");
    is(told(r, "GUID"), "12345678-9abc-def0-1011-121314151617");
    is(told(r, "System Identifier"), "A SENSOR WITH A THIRTY-TWO NAME!");
    is(told(r, "Generating Software"), "a program");
    is(told(r, "File Creation"), "day 45 of 2019");
    is(told(r, "Scale"), "0.01 0.02 0.5");
    is(told(r, "Offset"), "500000 0 100");
    is(told(r, "Max"), "0.5 2.5 4.5");
    is(told(r, "Min"), "1.5 3.5 5.5");
    is(told(r, "Points by Return"), "3 of return 1, 2 of return 3");
    is(told(r, "record"), "LASF_Spec 0, 32 bytes");
    is(told(r, "class 2"), "Ground");
    is(told(r, "class 9"), "Water");
    is(told(r, "LASF_Spec 3"), "flown twice");
    is(told(r, "extra bytes/pulse width"), "float32, in ns, not drawn");
    is(told(r, "ours 9"), "");
    is(told(r, "b"), "deep");
    v = gty_raster_vector(r);
    is(gty_meta_unit_of(r->meta, 5), "s");
    CHECK(gty_meta_unit_of(r->meta, 0) == NULL && v->nfields == 6);
    gty_raster_close(r);

    /* 1.4 counts fifteen returns in eight bytes each, and may keep records
       after the points. */
    header(&m, 4, 6, 5);
    p64(m.b + 255 + 8 * 6, 5);
    p32(m.b + 111, 99);
    points(&m, 6, 5, 0);
    evlr(&m, "LASF_Spec", 3, "at the end", 10);
    r = load(&m, 0, err);
    CHECK(r != NULL);
    if (r) {
        is(told(r, "Points by Return"), "5 of return 7");
        is(told(r, "record"), "LASF_Spec 3, 10 bytes: a long record");
        is(told(r, "LASF_Spec 3"), "at the end");
        gty_raster_close(r);
    }

    /* The heights' own unit, by key and by name. */
    header(&m, 2, 0, 5);
    memset(keys, 0, sizeof keys);
    p16(keys, 1); p16(keys + 2, 1); p16(keys + 6, 2);
    p16(keys + 8, 4096);  p16(keys + 12, 1); p16(keys + 14, 5703);
    p16(keys + 16, 4099); p16(keys + 20, 1); p16(keys + 22, 9002);
    vlr(&m, "LASF_Projection", 34735, keys, 24);
    points(&m, 0, 5, 0);
    r = load(&m, 0, err);
    CHECK(r != NULL);
    if (r) {
        is(told(r, "vertical system"), "EPSG:5703");
        is(gty_meta_unit_of(r->meta, 0), "ft");
        gty_raster_close(r);
    }
    header(&m, 4, 6, 5);
    p16(m.b + 6, 16);
    vlr(&m, "LASF_Projection", 2112,
        "COMPD_CS[\"ours\"," UTM11 "]" NAVD88FT,
        (int)strlen("COMPD_CS[\"ours\"," UTM11 "]" NAVD88FT));
    points(&m, 6, 5, 0);
    r = load(&m, 0, err);
    CHECK(r != NULL);
    if (r) {
        is(told(r, "vertical system"), "NAVD88 height (ftUS)");
        is(gty_meta_unit_of(r->meta, 0), "US survey foot");
        is(told(r, "WKT"), "");
        gty_raster_close(r);
    }

    /* Hundreds of records are counted, not listed. */
    header(&m, 2, 0, 5);
    for (i = 0; i < 43; i++) vlr(&m, "many", i, "x", 1);
    points(&m, 0, 5, 0);
    r = load(&m, 0, err);
    CHECK(r != NULL);
    if (r) {
        is(told(r, "records not listed"), "3");
        is(told(r, "many 39"), "x");
        is(told(r, "many 40"), "");
        gty_raster_close(r);
    }

    /* libLAS's own record, where there is no other. */
    header(&m, 2, 0, 5);
    vlr(&m, "liblas", 2112, UTM11 "]", (int)strlen(UTM11 "]"));
    points(&m, 0, 5, 0);
    r = load(&m, 0, err);
    CHECK(r && r->has_proj);
    gty_raster_close(r);
}

static void test_crs(void)
{
    static image m;
    static const char COMPOUND[] = "COMPD_CS[\"NAD83 / UTM zone 11N + NAVD88\","
        UTM11 ",AUTHORITY[\"EPSG\",\"26911\"]]" NAVD88FT;
    static const char NAMED[] = "COMPD_CS[\"ours\"," UTM11 "]" NAVD88FT;
    static const char WKT2[] = "COMPOUNDCRS[\"x\",PROJCRS[\"NAD83 / UTM zone "
        "11N\",BASEGEOGCRS[\"NAD83\",ID[\"EPSG\",4269]],CONVERSION[\"UTM\","
        "ID[\"EPSG\",16011]],ID[\"EPSG\",26911]],VERTCRS[\"v\","
        "ID[\"EPSG\",5703]]]";
    char        err[512];
    gty_raster *r;
    double      lon, lat;
    uint8_t     keys[80], dbl[56];

    gty_test_group("las: the coordinate system");

    /* GeoTIFF keys naming a code. */
    header(&m, 2, 0, 5);
    memset(keys, 0, sizeof keys);
    p16(keys, 1); p16(keys + 2, 1); p16(keys + 6, 2);
    p16(keys + 8, 1024);  p16(keys + 12, 1); p16(keys + 14, 1);
    p16(keys + 16, 3072); p16(keys + 20, 1); p16(keys + 22, 32755);
    vlr(&m, "LASF_Projection", 34735, keys, 24);
    vlr(&m, "somebody else", 34735, "junkjunk", 8);
    points(&m, 0, 5, 0);
    r = load(&m, 0, err);
    CHECK(r && strcmp(r->crs, "EPSG:32755") == 0 && r->has_proj);
    gty_raster_close(r);

    /* Keys spelling out a system with no code, in feet, over a geographic
       system that has one.  The reference position is from cs2cs. */
    header(&m, 2, 0, 5);
    {
        static const int K[][4] = {
            { 1024, 0, 1, 1 },     { 2048, 0, 1, 4326 }, { 3072, 0, 1, 32767 },
            { 3075, 0, 1, 8 },     { 3076, 0, 1, 9002 },
            { 3078, 34736, 1, 0 }, { 3079, 34736, 1, 1 },
            { 3085, 34736, 1, 2 }, { 3084, 34736, 1, 3 },
        };
        int i, j;

        memset(keys, 0, sizeof keys);
        p16(keys, 1); p16(keys + 2, 1); p16(keys + 6, GTY_COUNT(K));
        for (i = 0; i < GTY_COUNT(K); i++)
            for (j = 0; j < 4; j++)
                p16(keys + 8 + 8 * i + 2 * j, (unsigned)K[i][j]);
    }
    pdbl(dbl, 43.0); pdbl(dbl + 8, 45.5); pdbl(dbl + 16, 41.75);
    pdbl(dbl + 24, -120.5);
    vlr(&m, "LASF_Projection", 34735, keys, 80);
    vlr(&m, "LASF_Projection", 34736, dbl, 32);
    points(&m, 0, 5, 0);
    r = load(&m, 0, err);
    CHECK(r && r->has_proj && strcmp(r->crs, "Lambert conformal conic") == 0);
    if (r) {
        /* No false easting here, so 1312335.958 feet are taken off by hand. */
        CHECK(gty_proj_to_lonlat(&r->proj, 637012.24 - 400000.0 / 0.3048,
                                 849028.31, &lon, &lat) == 0);
        CHECK_NEAR(lon, -123.06954979, 1e-6);
        CHECK_NEAR(lat, 44.05024294, 1e-6);
        gty_raster_close(r);
    }

    /* A compound WKT: the horizontal code, and not the vertical one that is
       last in the text. */
    header(&m, 4, 6, 5);
    m.b[6] = 0x10;
    vlr(&m, "LASF_Projection", 2112, COMPOUND, (int)sizeof COMPOUND);
    points(&m, 6, 5, 0);
    r = load(&m, 0, err);
    CHECK(r && strcmp(r->crs, "EPSG:26911") == 0 && r->has_proj);
    gty_raster_close(r);

    /* The same with no code, where the last UNIT in the text is feet and
       belongs to the heights.  In the record that follows the points. */
    header(&m, 4, 6, 5);
    points(&m, 6, 5, 0);
    p64(m.b + 235, m.n);
    m.b[243] = 1;
    memcpy(m.b + m.n + 2, "LASF_Projection", 15);
    p16(m.b + m.n + 18, 2112);
    p64(m.b + m.n + 20, sizeof NAMED);
    memcpy(m.b + m.n + 60, NAMED, sizeof NAMED);
    m.n += 60 + sizeof NAMED;
    r = load(&m, 0, err);
    CHECK(r && strcmp(r->crs, "NAD83 / UTM zone 11N") == 0 && r->has_proj);
    if (r) {
        CHECK_NEAR(r->proj.unit, 1.0, 1e-12);
        CHECK_NEAR(r->proj.lon0, -117.0, 1e-12);
        gty_raster_close(r);
    }

    /* The later generation of WKT, by its code. */
    header(&m, 4, 6, 5);
    vlr(&m, "LASF_Projection", 2112, WKT2, (int)sizeof WKT2 - 1);
    points(&m, 6, 5, 0);
    r = load(&m, 0, err);
    CHECK(r && strcmp(r->crs, "EPSG:26911") == 0 && r->has_proj);
    gty_raster_close(r);
}

static void test_refusals(void)
{
    static image m;
    static const char WELL[] = "# made by hand\r\n~Version information\r\n"
        " VERS. 2.0 : CWLS log ASCII standard\r\n~A\r\n 1.0 2.0 3.0\r\n";

    gty_test_group("las: what is refused, and in what words");

    header(&m, 4, 6, 5);
    points(&m, 6, 5, 0);
    m.b[104] |= 0x80;
    refused(&m, "LAZ", "laszip -i " LFILE);
    header(&m, 2, 1, 5);
    vlr(&m, "laszip encoded", 22204, "x", 1);
    points(&m, 1, 5, 0);
    refused(&m, "LAZ", "pdal translate");

    memset(&m, 0, sizeof m);
    memcpy(m.b, WELL, sizeof WELL - 1);
    m.n = sizeof WELL - 1;
    refused(&m, "well log", "not a LAS point cloud");

#define SPOIL(a, b, act) do { header(&m, 2, 0, 5); points(&m, 0, 5, 0);      \
                              act; refused(&m, a, b); } while (0)
    SPOIL("version 2.2", "1.0 to 1.4", m.b[24] = 2);
    SPOIL("point format 11", "0 to 10", m.b[104] = 11);
    SPOIL("needs 20 bytes", "says 19", p16(m.b + 105, 19));
    SPOIL("scales y by 0", "position", pdbl(m.b + 139, 0.0));
    SPOIL("cannot be a position", "scales x", pdbl(m.b + 131, 1e300));
    SPOIL("no points in it", "", p32(m.b + 107, 0));
    SPOIL("cannot be right", "points at", p32(m.b + 96, 0xfffffff0u));
    SPOIL("cannot be right", "100 bytes", p16(m.b + 94, 100));
    SPOIL("cut off inside its header", "", m.n = 200);
    SPOIL("cut off", "after its header", m.n = 227 + 19);
#undef SPOIL
}

/* Nothing here is asserted about what comes back, only that something does:
   no crash, no hang, and under the sanitizer no byte read that is not
   there.  And that a refusal says why. */
static void test_damage(void)
{
    static image m, bad;
    static const char W[] = "COMPD_CS[\"a\",GEOGCS[\"b\",AUTHORITY["
                            "\"EPSG\",\"4326\"]]]";
    char     err[512];
    size_t   n, i;
    int      k, opened = 0;
    uint32_t seed = 12345;

    gty_test_group("las: truncated and corrupted");
    header(&m, 4, 8, 6);
    vlr(&m, "LASF_Projection", 34735, "\1\0\1\0\0\0\1\0\0\14\0\0\1\0\1\0", 16);
    vlr(&m, "LASF_Projection", 34736, "\0\0\0\0\0\0\0\0", 8);
    points(&m, 8, 6, 0);
    p64(m.b + 235, m.n);
    m.b[243] = 1;
    memcpy(m.b + m.n + 2, "LASF_Projection", 15);
    p16(m.b + m.n + 18, 2112);
    p64(m.b + m.n + 20, sizeof W);
    memcpy(m.b + m.n + 60, W, sizeof W);
    m.n += 60 + sizeof W;

    for (n = 0; n < m.n; n++) {
        gty_raster *r;

        bad = m;
        bad.n = n;
        r = load(&bad, 0, err);
        CHECK(r != NULL || err[0]);
        if (r) { opened++; gty_raster_close(r); }
    }
    CHECK(opened > 100);
    /* Seven times this many were run once, under the sanitizer. */
    for (k = 0; k < 600; k++) {
        gty_raster *r;

        bad = m;
        for (i = 0; i < 1 + (size_t)k % 3; i++) {
            seed = seed * 1103515245u + 12345u;
            /* The header mostly, since that is where the claims are. */
            n = (seed >> 8) % (k % 4 ? 520 : (uint32_t)m.n);
            seed = seed * 1103515245u + 12345u;
            bad.b[n] = k % 2 ? 0xff : (uint8_t)(seed >> 16);
        }
        r = load(&bad, 0, err);
        CHECK(r != NULL || err[0]);
        gty_raster_close(r);
    }
}

void gty_tests_las(void)
{
    test_formats();
    test_thinning();
    test_metadata();
    test_crs();
    test_refusals();
    test_damage();
    remove(LFILE);
}
