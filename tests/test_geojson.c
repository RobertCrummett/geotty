/* test_geojson.c -- the vector formats that are text: GeoJSON, WKT in a
 * table, KML and KMZ, GPX.
 *
 * One rule runs through the fixtures: x is never a plausible y.  Longitudes
 * are -116 and latitudes 36, so a reader that swaps the pair is caught by the
 * first position it gives, and every value says which record it belongs to.
 *
 * What a fixture written by this suite cannot show is that anybody else
 * writes the format this way.  That was checked once against ogr2ogr, and
 * docs/FORMATS.md has the numbers. */
#include "test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/raster.h"
#include "data/vecbuild.h"
#include "data/vector.h"
#include "platform/platform.h"
#include "util/deflate.h"
#include "util/util.h"

#define GFILE "gty_test_text_vector.bin"

static char g_err[512];

static gty_raster *open_bytes(const void *p, size_t n)
{
    FILE *f = fopen(GFILE, "wb");

    g_err[0] = 0;
    if (!f) return NULL;
    fwrite(p, 1, n, f);
    fclose(f);
    return gty_raster_open(GFILE, g_err, sizeof g_err);
}

/* Opens it, or fails and says why.  The caller closes. */
static gty_raster *opens(const char *text, gty_vector **v)
{
    gty_raster *r = open_bytes(text, strlen(text));

    CHECK(r != NULL);
    if (!r) printf("  said: %s\n", g_err);
    *v = r ? gty_raster_vector(r) : NULL;
    if (r) CHECK(*v != NULL);
    return r;
}

static void refuses(const char *text, const char *saying)
{
    gty_raster *r = open_bytes(text, strlen(text));

    CHECK(r == NULL);
    if (r) { gty_raster_close(r); return; }
    if (!strstr(g_err, saying)) printf("  said: %s\n", g_err);
    CHECK(strstr(g_err, saying) != NULL);
    CHECK(strstr(g_err, GFILE) != NULL);
}

static int field_named(const gty_vector *v, const char *name)
{
    int i;

    for (i = 0; i < v->nfields; i++)
        if (strcmp(v->name[i], name) == 0) return i;
    return -1;
}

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

/* What is said of the feature a point is in. */
static const char *said(const gty_vector *v, int64_t point)
{
    const char *s = gty_vector_said_at(v, point);

    return s ? s : "";
}

static const char *unit(const gty_raster *r, int band)
{
    const char *s = gty_meta_unit_of(r->meta, band);

    return s ? s : "";
}

/* Every feature's points, as "x,y x,y; x,y" -- so that a whole geometry is
   one comparison and a wrong one prints itself. */
static void shape_is(const gty_vector *v, const char *want)
{
    char    got[1024];
    size_t  n = 0;
    int64_t k, i;

    got[0] = 0;
    for (k = 0; k < v->nfeat; k++)
        for (i = 0; i < v->feat[k].n && n + 64 < sizeof got; i++)
            n += (size_t)snprintf(got + n, sizeof got - n, "%s%.6g,%.6g",
                                  i ? " " : k ? "; " : "",
                                  v->x[v->feat[k].first + i],
                                  v->y[v->feat[k].first + i]);
    if (strcmp(got, want) != 0) printf("  got  %s\n  want %s\n", got, want);
    CHECK(strcmp(got, want) == 0);
}

/* The short way of reading a number against the C library's, to the last bit,
   on both sides of where the short way stops being exact. */
static void test_numbers(void)
{
    static const char *const NOT[] = { "", ".", "-", "nan", "inf", "0x1f", "1e",
                                       "1 2", "1d5", "--1" };
    uint32_t s = 1;
    int      i, wrong = 0;
    double   d;

    gty_test_group("numbers as text");
    for (i = 0; i < 20000; i++) {
        char t[64];
        int  lead, k, n = 0;

        s = s * 1664525u + 1013904223u;
        lead = (int)(s >> 28);
        if (s & 0x100000) t[n++] = '-';
        for (k = 0; k <= lead; k++) {
            s = s * 1664525u + 1013904223u;
            t[n++] = (char)('0' + (s >> 24) % 10);
        }
        t[n++] = '.';
        for (k = (int)((s >> 16) % 26); k > 0; k--) {
            s = s * 1664525u + 1013904223u;
            t[n++] = (char)('0' + (s >> 24) % 10);
        }
        if (i % 7 == 0) { t[n++] = 'e'; t[n++] = '-'; t[n++] = '7'; }
        t[n] = 0;
        if (!gty_text_number(t, (size_t)n, &d) || d != strtod(t, NULL)) {
            if (!wrong++) printf("  %s read as %.17g\n", t, d);
        }
    }
    CHECK(wrong == 0);
    CHECK(gty_text_number(" +.5\r", 5, &d) && d == 0.5);
    CHECK(gty_text_number("5.", 2, &d) && d == 5.0);
    for (i = 0; i < (int)(sizeof NOT / sizeof NOT[0]); i++)
        CHECK(!gty_text_number(NOT[i], strlen(NOT[i]), &d));
}

#define FC(s) "{\"type\":\"FeatureCollection\",\"features\":[" s "]}"
#define FEAT(g, p) "{\"type\":\"Feature\",\"properties\":" p ",\"geometry\":" g "}"

static void test_geojson_geometries(void)
{
    static const struct { const char *g, *want; int lines; } G[] = {
        { "{\"type\":\"MultiPoint\",\"coordinates\":[[-116,36],[-115,37]]}",
          "-116,36; -115,37", 0 },
        { "{\"type\":\"LineString\",\"coordinates\":[[-116,36],[-115,37]]}",
          "-116,36 -115,37", 1 },
        { "{\"type\":\"MultiLineString\",\"coordinates\":"
          "[[[-116,36],[-115,37]],[[-114,38],[-113,39]]]}",
          "-116,36 -115,37; -114,38 -113,39", 1 },
        { "{\"type\":\"Polygon\",\"coordinates\":"
          "[[[0,0],[9,0],[9,9],[0,0]],[[2,1],[3,1],[3,2],[2,1]]]}",
          "0,0 9,0 9,9 0,0; 2,1 3,1 3,2 2,1", 1 },
        { "{\"type\":\"MultiPolygon\",\"coordinates\":"
          "[[[[0,0],[9,0],[9,9],[0,0]]],[[[2,1],[3,1],[3,2],[2,1]]]]}",
          "0,0 9,0 9,9 0,0; 2,1 3,1 3,2 2,1", 1 },
        { "{\"type\":\"GeometryCollection\",\"geometries\":["
          "{\"type\":\"Point\",\"coordinates\":[-116,36]},"
          "{\"type\":\"LineString\",\"coordinates\":[[-114,38],[-113,39]]}]}",
          "-116,36; -114,38 -113,39", 1 },
        /* The members the other way about, and blanks wherever they may go. */
        { "{ \"coordinates\" : [ [ -116 , 36 ] ,\r\n[ -1.15e2 , 37.0 ] ] ,"
          " \"type\" : \"LineString\" }",
          "-116,36 -115,37", 1 },
    };
    size_t i;
    int    wrapped;

    gty_test_group("geojson geometries");
    for (i = 0; i < sizeof G / sizeof G[0]; i++)
        for (wrapped = 0; wrapped < 3; wrapped++) {
            char        text[1024];
            gty_vector *v;
            gty_raster *r;

            snprintf(text, sizeof text,
                     wrapped == 0 ? "%s"
                     : wrapped == 1 ? FEAT("%s", "null")
                                    : FC(FEAT("%s", "{}")), G[i].g);
            r = opens(text, &v);
            if (!r) continue;
            shape_is(v, G[i].want);
            CHECK(v->lines == G[i].lines);
            CHECK(strcmp(r->crs, "EPSG:4326") == 0);
            gty_raster_close(r);
        }

    /* The seventh type, which on its own has no extent to frame. */
    {
        gty_vector *v;
        gty_raster *r = opens(
            FC(FEAT("{\"type\":\"Point\",\"coordinates\":[-116,36]}", "{}") ","
               FEAT("null", "{\"a\":1}") ","
               FEAT("{\"type\":\"Point\",\"coordinates\":[]}", "{}") ","
               FEAT("{\"type\":\"Point\",\"coordinates\":[-115,37]}", "{}")),
            &v);
        if (r) {
            shape_is(v, "-116,36; -115,37");
            CHECK(v->lines == 0);
            /* A record with no geometry still counts, as a row does. */
            CHECK(v->feat[0].id == 0 && v->feat[1].id == 3);
            gty_raster_close(r);
        }
    }

    /* A multipoint beside a line is still points: whether points are joined
       is one flag for the dataset, and it is on here. */
    {
        gty_vector *v;
        gty_raster *r = opens("{\"type\":\"GeometryCollection\",\"geometries\":["
            "{\"type\":\"LineString\",\"coordinates\":[[-116,36],[-115,37]]},"
            "{\"type\":\"MultiPoint\",\"coordinates\":[[1,2],[3,4]]}]}", &v);
        if (r) {
            shape_is(v, "-116,36 -115,37; 1,2; 3,4");
            gty_raster_close(r);
        }
    }
}

static void test_geojson_fields(void)
{
    gty_vector *v;
    gty_raster *r;

    gty_test_group("geojson properties");
    /* `fid` counts and `flat` never moves, so neither is what to show first;
       `nT` comes after the geometry in one feature and before it in another;
       the text and the nested object are not channels. */
    r = opens(FC(
        "{\"type\":\"Feature\",\"properties\":{\"fid\":1,\"flat\":7,"
        "\"name\":\"L10 \\\"a\\\", }]\",\"nT\":-50,\"deep\":{\"nT\":9}},"
        "\"geometry\":{\"type\":\"LineString\",\"coordinates\":"
        "[[-116,36,100],[-115,37,200]]}},"
        "{\"geometry\":{\"type\":\"Point\",\"coordinates\":[-114,38]},"
        "\"properties\":{\"fid\":2,\"flat\":7,\"nT\":51.5,"
        "\"\\u00c9l\\u00e9v\\ud83d\\ude00\":3},\"type\":\"Feature\"},"
        "{\"type\":\"Feature\",\"properties\":{\"fid\":3,\"flat\":7,"
        "\"nT\":null},\"geometry\":{\"type\":\"Point\",\"coordinates\":"
        "[-113,39,300]}}"), &v);
    if (r) {
        int nt = field_named(v, "nT"), z = field_named(v, "z");
        int e = field_named(v, "\xc3\x89l\xc3\xa9v\xf0\x9f\x98\x80");

        CHECK(v->nfields == 5);
        CHECK(field_named(v, "name") < 0 && field_named(v, "deep") < 0);
        CHECK(nt >= 0 && r->band == nt);
        CHECK(gty_vector_value(v, nt, 0) == -50.0f);
        CHECK(gty_vector_value(v, nt, 1) == -50.0f);
        CHECK(gty_vector_value(v, nt, 2) == 51.5f);
        CHECK(isnan(gty_vector_value(v, nt, 3)));
        CHECK(e >= 0 && isnan(gty_vector_value(v, e, 0)));
        CHECK(gty_vector_value(v, e, 2) == 3.0f);
        CHECK(isnan(gty_vector_value(v, e, 3)));
        CHECK(z >= 0 && gty_vector_value(v, z, 1) == 200.0f);
        CHECK(isnan(gty_vector_value(v, z, 2)));
        CHECK(gty_vector_value(v, z, 3) == 300.0f);
        gty_raster_close(r);
    }

    /* Heights that are all nought are not a channel. */
    r = opens("{\"type\":\"LineString\",\"coordinates\":[[1,2,0],[3,4,0]]}", &v);
    if (r) {
        CHECK(field_named(v, "z") < 0);
        CHECK(field_named(v, "position") == 0);
        gty_raster_close(r);
    }

    /* More columns than there is room for, and the file still opens. */
    {
        gty_buf b = { 0 };
        int     i;

        gty_buf_puts(&b, "{\"type\":\"Feature\",\"properties\":{");
        for (i = 0; i < 60; i++) gty_buf_printf(&b, "\"f%d\":%d,", i, i);
        gty_buf_puts(&b, "\"last\":1},\"geometry\":{\"type\":\"LineString\","
                         "\"coordinates\":[[1,2,5],[3,4,6]]}}");
        r = open_bytes(b.data, b.len);
        CHECK(r != NULL);
        if (r) {
            CHECK(gty_raster_vector(r)->nfields == GTY_VEC_MAXFIELDS);
            CHECK(strstr(r->detail, "more not read") != NULL);
            gty_raster_close(r);
        }
        gty_buf_free(&b);
    }
}

static void test_geojson_words(void)
{
    gty_vector *v;
    gty_raster *r;
    gty_buf     b = { 0 };
    int         i;

    gty_test_group("geojson: what is not a number");
    r = opens("{\"type\":\"FeatureCollection\",\"bbox\":[1,2,3,4],"
              "\"name\":\"stations\",\"metadata\":{\"title\":\"A \\u00e9\","
              "\"n\":{\"deep\":[1, 2]},\"none\":null},\"features\":["
              "{\"type\":\"Feature\",\"id\":\"a1\",\"properties\":{"
              "\"rock\":\"schist\",\"ok\":true,\"tags\":[1,2],"
              "\"v (nT)\":3,\"Name\":\"Ak\"},\"geometry\":"
              "{\"type\":\"Point\",\"coordinates\":[1,2]}},"
              "{\"type\":\"Feature\",\"properties\":{\"rock\":\"lost\"},"
              "\"geometry\":null},"
              "{\"type\":\"Feature\",\"id\":7,\"properties\":{"
              "\"rock\":null,\"v (nT)\":4},\"geometry\":{\"type\":"
              "\"MultiLineString\",\"coordinates\":[[[1,2],[3,4]],"
              "[[5,6],[7,8]]]}}]}", &v);
    if (r) {
        /* The name first, whatever order the file has, since what is shown
           is cut at its end. */
        is(said(v, 0), "Name=Ak  id=a1  rock=schist  ok=true  tags=[1,2]");
        /* Both lines of the shape, and not the rock of the one before,
           which was nowhere. */
        is(said(v, 1), "id=7");
        is(said(v, 4), "id=7");
        is(told(r, "name"), "stations");
        is(told(r, "metadata/title"), "A \xc3\xa9");
        is(told(r, "metadata/n/deep"), "[1, 2]");
        is(told(r, "metadata/none"), "");
        is(told(r, "bbox"), "");
        is(told(r, "text fields"), "id, rock, ok, tags, Name");
        is(unit(r, field_named(v, "v (nT)")), "nT");
        gty_raster_close(r);
    }

    /* More numbers than there are channels: said, since not drawn. */
    gty_buf_puts(&b, "{\"type\":\"Feature\",\"geometry\":{\"type\":\"Point\","
                     "\"coordinates\":[1,2]},\"properties\":{");
    for (i = 0; i < 50; i++) gty_buf_printf(&b, "%s\"f%d\":%d.5", i ? "," : "",
                                            i, i);
    gty_buf_puts(&b, "}}");
    r = open_bytes(b.data, b.len);
    CHECK(r != NULL);
    if (r) {
        is(said(gty_raster_vector(r), 0), "f48=48.5  f49=49.5");
        is(told(r, "numbers past the first 48 fields"), "f48, f49");
        gty_raster_close(r);
    }
    gty_buf_free(&b);

    /* What a web page in a value comes to. */
    r = opens("{\"type\":\"Feature\",\"geometry\":{\"type\":\"Point\","
              "\"coordinates\":[1,2]},\"properties\":{\"d\":\"<style>p {x}"
              "</style><b>Fell</b>&nbsp;at 3&deg; &amp; &lt;b&gt; a < b > c\"}}",
              &v);
    if (r) {
        is(said(v, 0), "d=Fell at 3\xc2\xb0 & <b> a < b > c");
        gty_raster_close(r);
    }
}

static void test_geojson_sequences(void)
{
#define PT(x, y) FEAT("{\"type\":\"Point\",\"coordinates\":[" x "," y "]}", "{}")
    gty_vector *v;
    gty_raster *r;

    gty_test_group("geojson sequences");
    r = opens(PT("-116", "36") "\n" PT("-115", "37") "\r\n\n"
              PT("-114", "38") "\n", &v);
    if (r) {
        shape_is(v, "-116,36; -115,37; -114,38");
        CHECK(v->feat[2].id == 2);
        gty_raster_close(r);
    }
    r = opens("\x1e" PT("-116", "36") "\n\x1e" PT("-115", "37") "\n", &v);
    if (r) { shape_is(v, "-116,36; -115,37"); gty_raster_close(r); }

    /* What the separator is for: a record cut short, and the one after it
       read all the same.  Once in a number and once inside a string. */
    r = opens("\x1e" PT("-116", "36") "\n"
              "\x1e{\"type\":\"Feature\",\"geometry\":{\"type\":\"Point\","
              "\"coordinates\":[-1"
              "\x1e{\"type\":\"Feature\",\"prop"
              "\x1e" PT("-115", "37") "\n", &v);
    if (r) {
        shape_is(v, "-116,36; -115,37");
        CHECK(strstr(r->detail, "damaged at byte") != NULL);
        gty_raster_close(r);
    }
    r = opens("\xef\xbb\xbf\r\n" PT("-116", "36") PT("-115", "37"), &v);
    if (r) { shape_is(v, "-116,36; -115,37"); gty_raster_close(r); }
}

/* A download that stopped: what came is drawn, and :info says how much. */
static void test_geojson_cut(void)
{
    static const char TEXT[] =
        "{\"type\":\"FeatureCollection\",\"features\":["
        FEAT("{\"type\":\"LineString\",\"coordinates\":[[-117,35],[-116,36]]}",
             "{\"a\":1}") ","
        "{\"type\":\"Feature\",\"geometry\":{\"type\":\"LineString\","
        "\"coordinates\":[[-115,37],[-114,3";
    gty_vector *v;
    gty_raster *r;
    char        says[40];

    gty_test_group("geojson cut short");
    r = opens(TEXT, &v);
    if (!r) return;
    shape_is(v, "-117,35 -116,36; -115,37");
    snprintf(says, sizeof says, "cut short at byte %d", (int)sizeof TEXT - 1);
    CHECK(strstr(r->detail, says) != NULL);
    gty_raster_close(r);
}

static void test_geojson_crs(void)
{
#define CRSFC(c) "{\"type\":\"FeatureCollection\"," c "\"features\":["         \
        FEAT("{\"type\":\"LineString\",\"coordinates\":"                       \
             "[[500000,4000000],[500100,4000100]]}", "{}") "]}"
#define NAMED(n) "\"crs\":{\"type\":\"name\",\"properties\":{\"name\":\"" n "\"}},"
    static const struct { const char *text, *crs; } C[] = {
        { CRSFC(NAMED("urn:ogc:def:crs:EPSG::26911")), "EPSG:26911" },
        { CRSFC(NAMED("urn:ogc:def:crs:EPSG:6.18.3:26911")), "EPSG:26911" },
        { CRSFC(NAMED("EPSG:26911")), "EPSG:26911" },
        { CRSFC(NAMED("http://www.opengis.net/def/crs/EPSG/0/26911")),
          "EPSG:26911" },
        { CRSFC(NAMED("urn:ogc:def:crs:OGC:1.3:CRS84")), "EPSG:4326" },
        { CRSFC(NAMED("Mine grid 7")), "Mine grid 7" },
        { CRSFC("\"crs\":null,"), "" },
        /* No system named and nothing like degrees: not WGS 84, and not a
           guess at what else. */
        { CRSFC(""), "" },
    };
    size_t i;

    gty_test_group("geojson coordinate system");
    for (i = 0; i < sizeof C / sizeof C[0]; i++) {
        gty_vector *v;
        gty_raster *r = opens(C[i].text, &v);

        if (!r) continue;
        if (strcmp(r->crs, C[i].crs) != 0)
            printf("  case %d: \"%s\"\n", (int)i, r->crs);
        CHECK(strcmp(r->crs, C[i].crs) == 0);
        CHECK_NEAR(v->x[0], 500000.0, 0.0);
        gty_raster_close(r);
    }

    /* "crs": null is a file saying that it does not know, which is not the
       same as saying nothing, however like degrees the numbers look. */
    {
        gty_vector *v;
        gty_raster *r = opens("{\"type\":\"LineString\",\"crs\":null,"
                              "\"coordinates\":[[1.5,2],[3,4]]}", &v);
        if (r) { CHECK(r->crs[0] == 0); gty_raster_close(r); }
    }
}

static void test_geojson_refusals(void)
{
    gty_buf b = { 0 };
    int     i;

    gty_test_group("geojson refusals");
    refuses("{\"type\":\"Topology\",\"objects\":{},\"arcs\":[[[0,0],[1,1]]]}",
            "its type is Topology");
    refuses("{\"geometryType\":\"esriGeometryPoint\",\"features\":["
            "{\"geometry\":{\"x\":1,\"y\":2}}]}", "Esri JSON");
    refuses(FC(""), "GeoJSON with no points, lines or polygons");
    refuses("{\"type\":\"Point\",\"coordinates\":[1e999,2]}", "no points");
    refuses("{\"type\":\"Point\",\"coordinates\":[\"1\",2]}", "damaged");

    /* Brackets a million deep, in a place that is skipped and in the place
       that is read.  Neither may use the stack to follow them. */
    gty_buf_puts(&b, "{\"type\":\"Point\",\"x\":");
    for (i = 0; i < 1000000; i++) gty_buf_puts(&b, "[");
    CHECK(open_bytes(b.data, b.len) == NULL);
    gty_buf_clear(&b);
    for (i = 0; i < 200000; i++)
        gty_buf_puts(&b, "{\"type\":\"GeometryCollection\",\"geometries\":[");
    CHECK(open_bytes(b.data, b.len) == NULL);
    CHECK(strstr(g_err, "damaged") != NULL);
    gty_buf_free(&b);
}

static void test_wkt(void)
{
    gty_vector *v;
    gty_raster *r;

    gty_test_group("wkt in a table");
    /* What ogr2ogr -lco GEOMETRY=AS_WKT writes, with a doubled quote and a
       line break in a text field. */
    r = opens("WKT,line,name,nT\n"
              "\"LINESTRING (-116 36,-115 37)\",10,\"a, \"\"b\"\"\nc\",-50\n"
              "\"POLYGON ((0 0,9 0,9 9,0 0),(2 1,3 1,3 2,2 1))\",20,x,\n"
              "\"MULTIPOINT ((1 2),(3 4))\",40,,\"51.5\"\n"
              "\"MULTIPOINT (5 6,7 8)\",41,,1\n"
              "\"MULTIPOLYGON (((0 0,5 0,5 5,0 0)),((1 1,2 1,2 2,1 1)))\",50,,2\n"
              "\"GEOMETRYCOLLECTION (POINT (1 2),LINESTRING (3 4,5 6))\",60,,3\n"
              "POINT EMPTY,70,,4\n", &v);
    if (r) {
        int nt = field_named(v, "nT"), line = field_named(v, "line");

        shape_is(v, "-116,36 -115,37; 0,0 9,0 9,9 0,0; 2,1 3,1 3,2 2,1; "
                    "1,2; 3,4; 5,6; 7,8; 0,0 5,0 5,5 0,0; 1,1 2,1 2,2 1,1; "
                    "1,2; 3,4 5,6");
        CHECK(v->nfields == 2 && nt >= 0 && line >= 0);
        CHECK(gty_vector_value(v, nt, 0) == -50.0f);
        CHECK(isnan(gty_vector_value(v, nt, 2)));
        CHECK(gty_vector_value(v, nt, 10) == 51.5f);
        CHECK(gty_vector_value(v, line, 9) == 20.0f);
        CHECK(r->crs[0] == 0);
        gty_raster_close(r);
    }

    /* EWKT, no header, not quoted, and separated by what the SRID ends in. */
    r = opens("1;SRID=26911;LINESTRING Z (500000 4000000 5,500100 4000100 6)\n"
              "2;srid=26911;point z (500050 4000050 7)\n", &v);
    if (r) {
        int z = field_named(v, "z");

        shape_is(v, "500000,4e+06 500100,4.0001e+06; 500050,4.00005e+06");
        CHECK(strcmp(r->crs, "EPSG:26911") == 0);
        CHECK(field_named(v, "column 1") == 0);
        CHECK(z == 1 && gty_vector_value(v, z, 2) == 7.0f);
        gty_raster_close(r);
    }

    /* The geometry last, after a tab; a third number that is a measure. */
    r = opens("# a comment, with a comma\nid\tgeom\n"
              "\t\n"
              "7\tLINESTRINGM(-116.25 36.5 99, -115.75 37.5 98)\n"
              "8\tPOINT ZM (-116.5 36.25 5 98)\n", &v);
    if (r) {
        int z = field_named(v, "z");

        shape_is(v, "-116.25,36.5 -115.75,37.5; -116.5,36.25");
        CHECK(isnan(gty_vector_value(v, z, 0)));
        CHECK(gty_vector_value(v, z, 2) == 5.0f);
        CHECK(strcmp(r->crs, "EPSG:4326") == 0);
        gty_raster_close(r);
    }

    refuses("WKT,a\n\"SRID=26911;POINT (1 2)\",1\n\"SRID=4326;POINT (3 4)\",1\n",
            "both EPSG:26911 and EPSG:4326");
    refuses("WKT,a\n\"CIRCULARSTRING (0 0,1 1,2 0)\",1\n",
            "CONVERT_TO_LINEAR");
    r = opens("WKT,a\n\"CIRCULARSTRING (0 0,1 1,2 0)\",1\n"
              "\"LINESTRING (0 0,1 1)\",1\n", &v);
    if (r) {
        shape_is(v, "0,0 1,1");
        CHECK(strstr(r->detail, "1 curve not drawn") != NULL);
        gty_raster_close(r);
    }
    r = opens("WKT,a\n\"LINESTRING (0 0,1 1)\",1\n\"LINESTRING (5 5,6 6,7 3", &v);
    if (r) {
        shape_is(v, "0,0 1,1; 5,5 6,6");
        CHECK(strstr(r->detail, "cut short") != NULL);
        gty_raster_close(r);
    }

    /* And a table of numbers is still xyz.c's, though it says "point". */
    r = opens("point,x,y,nT\n1,500000.5,4000000.5,1\n5,500100.5,4000300.5,2\n"
              "2,500200.5,4000100.5,7\n", &v);
    if (r) {
        CHECK(strstr(r->detail, "text, 3 readings") != NULL);
        gty_raster_close(r);
    }
}

static void test_wkt_words(void)
{
    gty_vector *v;
    gty_raster *r;

    gty_test_group("wkt: what is not a number");
    r = opens("# flown 2019\n"
              "#\n"
              "geom;rock;depth [m];code;an uncommonly long name for a column\n"
              "\"POINT (1 2)\";\"a \"\"b\"\" c\";3;007;1\n"
              "\"POINT (3 4)\";;4;12;2\n", &v);
    if (!r) return;
    is(told(r, "comment"), "flown 2019");
    is(told(r, "text fields"), "rock, code");
    is(said(v, 0), "rock=a \"b\" c  code=007");
    is(said(v, 1), "");
    is(unit(r, field_named(v, "depth [m]")), "m");
    /* The code is a number all the same, and can be colored by. */
    CHECK(gty_vector_value(v, field_named(v, "code"), 0) == 7.0f);
    gty_raster_close(r);
}

static const char KML[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!-- <Point><coordinates>9,9</coordinates></Point> -->\n"
    "<kml xmlns=\"http://www.opengis.net/kml/2.2\" xmlns:gx=\"x>y\">"
    "<Document><name>a &amp; b</name>\n"
    "<Placemark><name>one</name><ExtendedData>"
    "<Data name=\"K &lt;40>\"><displayName>9</displayName>"
    "<value> 1.5 </value></Data>"
    "<SchemaData><SimpleData name=\"line\">10</SimpleData>"
    "<SimpleData name=\"who\">me</SimpleData></SchemaData></ExtendedData>\n"
    "<LineString><tessellate>1</tessellate><coordinates>\n"
    "  -116,36,100\n  -115,37,200 </coordinates></LineString></Placemark>\n"
    "<Placemark><MultiGeometry><Point><coordinates>-114, 38"
    "</coordinates></Point><Polygon>"
    "<outerBoundaryIs><LinearRing><coordinates>0,0 9,0 9,9 0,0</coordinates>"
    "</LinearRing></outerBoundaryIs><innerBoundaryIs><LinearRing>"
    "<coordinates><![CDATA[2,1 3,1 3,2 2,1]]></coordinates></LinearRing>"
    "</innerBoundaryIs></Polygon></MultiGeometry></Placemark>\n"
    "<Placemark><gx:Track><when>2010-05-28T02:02:09Z</when>"
    "<gx:coord>-113 39 300</gx:coord><gx:coord>-112 40 400</gx:coord>"
    "</gx:Track></Placemark>\n"
    "<GroundOverlay><gx:LatLonQuad><coordinates>7,7 8,7 8,8 7,8</coordinates>"
    "</gx:LatLonQuad></GroundOverlay></Document></kml>\n";

static const char KML_SHAPE[] =
    "-116,36 -115,37; -114,38; 0,0 9,0 9,9 0,0; 2,1 3,1 3,2 2,1; "
    "-113,39 -112,40";

static void check_kml(gty_raster *r)
{
    gty_vector *v = r ? gty_raster_vector(r) : NULL;
    int         k, line, z;

    CHECK(v != NULL);
    if (!v) { printf("  said: %s\n", g_err); return; }
    shape_is(v, KML_SHAPE);
    k = field_named(v, "K <40>");
    line = field_named(v, "line");
    z = field_named(v, "altitude");
    CHECK(v->nfields == 3 && k >= 0 && line >= 0 && z >= 0);
    CHECK(gty_vector_value(v, k, 1) == 1.5f);
    CHECK(isnan(gty_vector_value(v, k, 2)));
    CHECK(gty_vector_value(v, line, 0) == 10.0f);
    CHECK(gty_vector_value(v, z, 1) == 200.0f);
    CHECK(isnan(gty_vector_value(v, z, 2)));
    CHECK(gty_vector_value(v, z, v->npts - 1) == 400.0f);
    CHECK(strcmp(r->crs, "EPSG:4326") == 0);
}

static void put16(gty_buf *b, unsigned v)
{
    char c[2];

    c[0] = (char)v;
    c[1] = (char)(v >> 8);
    gty_buf_append(b, c, 2);
}

static void put32(gty_buf *b, unsigned long v)
{
    put16(b, (unsigned)(v & 0xffff));
    put16(b, (unsigned)(v >> 16));
}

static void zip_entry(gty_buf *z, gty_buf *dir, const char *name, int method,
                      const void *p, size_t n, size_t full)
{
    unsigned long at = (unsigned long)z->len;
    unsigned      nn = (unsigned)strlen(name);

    /* Sizes left at nought in front, as a writer that streams leaves them:
       the list at the end is where they are. */
    gty_buf_append(z, "PK\003\004", 4);
    put16(z, 20); put16(z, 8); put16(z, (unsigned)method);
    put32(z, 0); put32(z, 0); put32(z, 0); put32(z, 0);
    put16(z, nn); put16(z, 3);
    gty_buf_append(z, name, nn);
    gty_buf_append(z, "xyz", 3);
    gty_buf_append(z, p, n);

    gty_buf_append(dir, "PK\001\002", 4);
    put16(dir, 20); put16(dir, 20); put16(dir, 8);
    put16(dir, (unsigned)method);
    put32(dir, 0); put32(dir, 0);
    put32(dir, (unsigned long)n); put32(dir, (unsigned long)full);
    put16(dir, nn); put16(dir, 0); put16(dir, 0);
    put16(dir, 0); put16(dir, 0); put32(dir, 0);
    put32(dir, at);
    gty_buf_append(dir, name, nn);
}

static void make_kmz(gty_buf *z, const char *kml, int method, size_t full)
{
    gty_buf dir = { 0 }, packed = { 0 };
    unsigned long at;

    zip_entry(z, &dir, "files/icon.png", 0, "nothing", 7, 7);
    if (method == 8) {
        gty_deflate_zlib(&packed, kml, strlen(kml));
        /* Zip holds the bare stream: two bytes before it and four after are
           zlib's. */
        zip_entry(z, &dir, "doc.KML", 8, packed.data + 2, packed.len - 6,
                  full);
    } else {
        zip_entry(z, &dir, "doc.KML", method, kml, strlen(kml), full);
    }
    at = (unsigned long)z->len;
    gty_buf_append(z, dir.data, dir.len);
    gty_buf_append(z, "PK\005\006", 4);
    put32(z, 0);
    put16(z, 2); put16(z, 2);
    put32(z, (unsigned long)dir.len); put32(z, at);
    put16(z, 4);
    gty_buf_append(z, "note", 4);
    gty_buf_free(&dir);
    gty_buf_free(&packed);
}

static void test_kml(void)
{
    gty_raster *r;
    gty_buf     z = { 0 };

    gty_test_group("kml and kmz");
    r = open_bytes(KML, sizeof KML - 1);
    check_kml(r);
    gty_raster_close(r);

    make_kmz(&z, KML, 8, sizeof KML - 1);
    r = open_bytes(z.data, z.len);
    check_kml(r);
    gty_raster_close(r);
    gty_buf_clear(&z);
    make_kmz(&z, KML, 0, sizeof KML - 1);
    r = open_bytes(z.data, z.len);
    check_kml(r);
    gty_raster_close(r);

    /* Four gigabytes promised by two kilobytes, and a method that is not
       Deflate. */
    gty_buf_clear(&z);
    make_kmz(&z, KML, 8, 400u * 1024 * 1024);
    CHECK(open_bytes(z.data, z.len) == NULL);
    CHECK(strstr(g_err, "damaged") != NULL);
    gty_buf_clear(&z);
    make_kmz(&z, KML, 12, sizeof KML - 1);
    CHECK(open_bytes(z.data, z.len) == NULL);
    CHECK(strstr(g_err, "other than Deflate") != NULL);
    gty_buf_free(&z);

    refuses("<kml><NetworkLink><Link><href>http://x/y.kml</href></Link>"
            "</NetworkLink></kml>", "1 network link not followed");
    refuses("<?xml version=\"1.0\"?><gml><Point/></gml>", "XML");

    /* Cut inside a number: -115,3 is not a place on this line. */
    r = open_bytes("<kml><LineString><coordinates>-117,35 -116,36 -115,3", 53);
    CHECK(r != NULL);
    if (r) {
        shape_is(gty_raster_vector(r), "-117,35 -116,36");
        CHECK(strstr(r->detail, "cut short") != NULL);
        gty_raster_close(r);
    }
}

static void test_kml_words(void)
{
    gty_vector *v;
    gty_raster *r;
    int         i, k;

    gty_test_group("kml: names, descriptions and times");
    r = opens("<kml><Document><name>Wells</name>"
              "<description><![CDATA[<b>Drilled</b> &amp; logged]]>"
              "</description><atom:author><atom:name>A survey</atom:name>"
              "</atom:author><Style id=\"s\"><name>not this</name></Style>"
              "<ExtendedData><Data name=\"batch\"><value>12</value></Data>"
              "</ExtendedData><Schema><SimpleField name=\"d\">"
              "<displayName>Depth to rock</displayName></SimpleField></Schema>"
              "<Folder><name>North</name><Placemark><TimeSpan><begin>2001"
              "</begin><end>2003</end></TimeSpan><description>dry</description>"
              "<name>W1</name><ExtendedData><Data name=\"id\"><value>0021"
              "</value></Data><Data name=\"rock\"><value>tuff</value></Data>"
              "</ExtendedData><Point><coordinates>1,2</coordinates></Point>"
              "</Placemark></Folder>"
              "<Placemark><gx:Track><when>2010-05-28</when>"
              "<gx:coord>3 4 0</gx:coord><when>2010-05-29</when>"
              "<gx:coord>4 5 0</gx:coord></gx:Track></Placemark>"
              "<NetworkLink><name>more</name><Link><href>http://x/y.kml</href>"
              "</Link></NetworkLink></Document></kml>", &v);
    if (!r) return;
    is(told(r, "name"), "Wells");
    /* Once: a style's name is not another of the document's. */
    for (i = k = 0; i < gty_meta_count(r->meta); i++)
        k += strcmp(gty_meta_key(r->meta, i), "name") == 0;
    CHECK(k == 1);
    is(told(r, "description"), "Drilled & logged");
    is(told(r, "author/name"), "A survey");
    is(told(r, "Folder/name"), "North");
    is(told(r, "NetworkLink/name"), "more");
    is(told(r, "NetworkLink/href"), "http://x/y.kml");
    is(told(r, "d/displayName"), "Depth to rock");
    /* The document's own data is not the first placemark's. */
    is(told(r, "batch"), "12");
    CHECK(field_named(v, "batch") < 0);
    is(said(v, 0), "name=W1  begin=2001  end=2003  description=dry  id=0021"
                   "  rock=tuff");
    is(said(v, 1), "when=2010-05-28 to 2010-05-29");
    CHECK(gty_vector_value(v, field_named(v, "id"), 0) == 21.0f);
    gty_raster_close(r);
}

static const char GPX[] =
    "<?xml version='1.0'?>\n<!DOCTYPE gpx [ <!ENTITY a \"<b></b>"
    "<wpt lat='5' lon='5'/>\"> ]>\n"
    "<gpx version=\"1.1\" xmlns:t=\"u\">\n"
    "<metadata><bounds minlat=\"1\" minlon=\"2\"/></metadata>\n"
    "<wpt lat=\"36\" lon=\"-116\"><ele>100</ele><name>17</name></wpt>\n"
    "<wpt lon='-115.5' lat='36.5'/>\n"
    "<rte><number>4</number><rtept lat=\"37\" lon=\"-115\"/>"
    "<rtept lat=\"38\" lon=\"-114\"><ele>150</ele></rtept></rte>\n"
    "<trk><trkseg>"
    "<trkpt lat=\"39\" lon=\"-113\"><ele>200</ele><time>2020-01-01T00:00:00Z"
    "</time><extensions><t:TPX><t:depth>3.5</t:depth></t:TPX></extensions>"
    "</trkpt><trkpt lat=\"40\" lon=\"-112\"><ele>300</ele></trkpt></trkseg>"
    "<trkseg><trkpt lat=\"41\" lon=\"-111\"><ele>400</ele></trkpt>"
    "<trkpt lat=\"42\" lon=\"-110\"/><trkpt lat=\"x\" lon=\"-1\"/></trkseg>"
    "</trk></gpx>\n";

static void test_gpx(void)
{
    gty_vector *v;
    gty_raster *r;

    gty_test_group("gpx");
    r = opens(GPX, &v);
    if (r) {
        int ele = field_named(v, "ele"), depth = field_named(v, "depth");

        shape_is(v, "-116,36; -115.5,36.5; -115,37 -114,38; "
                    "-113,39 -112,40; -111,41 -110,42");
        /* The route's <number> is a channel along the route; a waypoint
           called 17 is only called that. */
        CHECK(v->nfields == 3 && ele >= 0 && depth >= 0 && r->band == ele);
        CHECK(gty_vector_value(v, field_named(v, "number"), 3) == 4.0f);
        CHECK(isnan(gty_vector_value(v, field_named(v, "number"), 4)));
        CHECK(gty_vector_value(v, ele, 0) == 100.0f);
        CHECK(isnan(gty_vector_value(v, ele, 1)));
        CHECK(gty_vector_value(v, ele, 3) == 150.0f);
        CHECK(gty_vector_value(v, ele, 6) == 400.0f);
        CHECK(isnan(gty_vector_value(v, ele, 7)));
        CHECK(gty_vector_value(v, depth, 4) == 3.5f);
        CHECK(isnan(gty_vector_value(v, depth, 5)));
        /* Two segments, one track. */
        CHECK(v->feat[3].id == v->feat[4].id);
        CHECK(v->feat[2].id != v->feat[3].id);
        CHECK(strcmp(r->crs, "EPSG:4326") == 0);
        gty_raster_close(r);
    }
    refuses("<gpx version=\"1.1\"><metadata/></gpx>", "GPX with no points");

    /* A root tag longer than the kilobyte the format is told by. */
    {
        gty_buf b = { 0 };
        int     i;

        gty_buf_puts(&b, "<gpx version=\"1.1\"");
        for (i = 0; i < 100; i++)
            gty_buf_printf(&b, " xmlns:n%d=\"http://example.com/%d\"", i, i);
        gty_buf_puts(&b, "><wpt lat=\"1\" lon=\"2\"/><wpt lat=\"3\" "
                         "lon=\"4\"/></gpx>");
        r = open_bytes(b.data, b.len);
        CHECK(r != NULL);
        if (r) {
            shape_is(gty_raster_vector(r), "2,1; 4,3");
            gty_raster_close(r);
        }
        gty_buf_free(&b);
    }
}

static void test_gpx_words(void)
{
    gty_vector *v;
    gty_raster *r;

    gty_test_group("gpx: names and times");
    r = opens("<gpx version=\"1.1\" creator=\"a logger\"><metadata>"
              "<name>Loop</name><author><name>A club</name></author>"
              "<copyright author=\"them\"><year>2020</year></copyright>"
              "<link href=\"http://x/\"/><time>2020-01-01T00:00:00Z</time>"
              "</metadata>"
              "<wpt lat=\"1\" lon=\"2\"><time>2020-01-02</time><name>17</name>"
              "<sym>Dot</sym></wpt>"
              "<rte><name>R</name><rtept lat=\"1\" lon=\"3\"><name>gate</name>"
              "</rtept><rtept lat=\"2\" lon=\"3\"><name>top</name></rtept></rte>"
              "<trk><name>T</name><type>hike</type><trkseg>"
              "<trkpt lat=\"3\" lon=\"3\"><time>08:00</time></trkpt>"
              "<trkpt lat=\"x\" lon=\"3\"><ele>900</ele></trkpt>"
              "<trkpt lat=\"4\" lon=\"3\"><time>09:00</time><ele>5</ele></trkpt>"
              "</trkseg></trk></gpx>", &v);
    if (!r) return;
    is(told(r, "creator"), "a logger");
    is(told(r, "name"), "Loop");
    is(told(r, "author/name"), "A club");
    is(told(r, "copyright"), "them");
    is(told(r, "copyright/year"), "2020");
    is(told(r, "link"), "http://x/");
    is(told(r, "time"), "2020-01-01T00:00:00Z");
    is(said(v, 0), "name=17  time=2020-01-02  sym=Dot");
    is(said(v, 1), "name=R  points=gate, top");
    is(said(v, 3), "name=T  type=hike  time=08:00 to 09:00");
    /* A point that is nowhere has no height to give the whole track. */
    CHECK(isnan(gty_vector_value(v, field_named(v, "ele"), 3)));
    CHECK(gty_vector_value(v, field_named(v, "ele"), 4) == 5.0f);
    gty_raster_close(r);
}

/* Whatever is left of a file, and whatever has been written over it, either
   opens as something with readings in it or says which file and why. */
static void sound(const void *p, size_t n)
{
    gty_raster *r = open_bytes(p, n);

    if (r) {
        gty_vector *v = gty_raster_vector(r);

        if (v) {
            int64_t k, sum = 0;

            for (k = 0; k < v->nfeat; k++) {
                if (v->feat[k].first < 0 || v->feat[k].n < 1 ||
                    v->feat[k].first + v->feat[k].n > v->npts) sum = -1;
            }
            CHECK(sum == 0);
            CHECK(v->nfields >= 1 && v->field < v->nfields);
        }
        gty_raster_close(r);
    } else {
        CHECK(strstr(g_err, GFILE) != NULL);
    }
}

static void test_damage(void)
{
    /* Short, because every byte of each is two files written and opened. */
    static const char JSON[] =
        "{\"crs\":{\"properties\":{\"name\":\"EPSG:26911\"}},"
        "\"type\":\"LineString\",\"coordinates\":[[1,2],[3,4]]}\n" FEAT("{\"type\":\"Polygon\",\"coordinates\":"
             "[[[0,0,1],[9,0],[0,0]]]}", "{\"b\\u00e9\":-2.5e1,\"c\":\"d\"}");
    static const char TABLE[] =
        "WKT,line,name\n\"POLYGON ((0 0,5 0,0 0))\",1,\"a\"\"b\"\n"
        "SRID=26911;GEOMETRYCOLLECTION Z (POINT Z (1 2 3)),2,c\n";
    static const char DOC[] =
        "<kml><!--c--><Placemark><Data name=\"K&lt;\"><value>1</value></Data>"
        "<Point><coordinates>-114, 38</coordinates></Point><Track><coord>"
        "-113 39 3</coord></Track></Placemark></kml>";
    static const char LOG[] =
        "<?xml?><!DOCTYPE g [ <!E> ]><gpx><wpt lat='3' lon='-1'><ele>1</ele>"
        "</wpt><trk><trkseg><trkpt lat=\"9\" lon=\"-3\"/></trkseg></trk></gpx>";
    /* Bytes that mean something to one of the parsers, and three that mean
       nothing to any. */
    static const char BYTES[] = "\"{}[]<>()/&,;:\n \x1e\0\xff" "9";
    gty_buf z = { 0 };
    struct { const char *p; size_t n; } F[5];
    size_t  i, k;

    gty_test_group("text vectors, truncated and overwritten");
    make_kmz(&z, DOC, 8, sizeof DOC - 1);
    F[0].p = JSON; F[0].n = sizeof JSON - 1;
    F[1].p = TABLE; F[1].n = sizeof TABLE - 1;
    F[2].p = DOC; F[2].n = sizeof DOC - 1;
    F[3].p = LOG; F[3].n = sizeof LOG - 1;
    F[4].p = z.data; F[4].n = z.len;
    for (i = 0; i < 5; i++) {
        char *copy = gty_xmalloc(F[i].n);

        for (k = 0; k < F[i].n; k++) sound(F[i].p, k);
        memcpy(copy, F[i].p, F[i].n);
        for (k = i % 2; k < F[i].n; k += 2) {
            copy[k] = BYTES[k * 7 % (sizeof BYTES - 1)];
            sound(copy, F[i].n);
            copy[k] = F[i].p[k];
        }
        free(copy);
    }
    gty_buf_free(&z);
}

void gty_tests_geojson(void)
{
    test_numbers();
    test_geojson_geometries();
    test_geojson_fields();
    test_geojson_words();
    test_geojson_sequences();
    test_geojson_cut();
    test_geojson_crs();
    test_geojson_refusals();
    test_wkt();
    test_wkt_words();
    test_kml();
    test_kml_words();
    test_gpx();
    test_gpx_words();
    test_damage();
    gty_file_remove(GFILE);
}
