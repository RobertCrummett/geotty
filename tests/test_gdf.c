/* test_gdf.c -- ASEG-GDF2 pairs, written here in the shapes they arrive in.
 *
 * The definitions are modelled on delivered files: the readings under a type
 * with no name, and under one called DATA whose records do not say DATA;
 * attributes split by commas and by colons; a definition whose widths are
 * not the widths of the data.
 */
#include "test.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app/app.h"
#include "data/gdf.h"
#include "data/raster.h"
#include "data/vector.h"
#include "util/util.h"

#define DFN "gty_gdf.dfn"
#define DAT "gty_gdf.dat"
#define PRJ "gty_gdf.prj"

static void put(const char *path, const char *s, size_t n)
{
    FILE *f = fopen(path, "wb");

    CHECK(f != NULL);
    if (!f) return;
    fwrite(s, 1, n, f);
    fclose(f);
}

static void puts_to(const char *path, const char *s) { put(path, s, strlen(s)); }

static gty_raster *load(const char *path, char *err)
{
    err[0] = 0;
    return gty_raster_open(path, err, 512);
}

static int channel(const gty_vector *v, const char *name)
{
    int i;

    for (i = 0; i < v->nfields; i++)
        if (strcmp(v->name[i], name) == 0) return i;
    return -1;
}

static void refused(const char *path, const char *a, const char *b)
{
    char        err[512];
    gty_raster *r = load(path, err);

    CHECK(r == NULL);
    if (r) { gty_raster_close(r); return; }
    if (!strstr(err, a) || !strstr(err, b)) printf("  said: %s\n", err);
    CHECK(strstr(err, a) != NULL);
    CHECK(strstr(err, b) != NULL);
}

/* The coordinate system a definition of these two columns comes to. */
static void crs_is(const char *x, const char *more, const char *want)
{
    char        d[1024], err[512];
    gty_raster *r;

    snprintf(d, sizeof d, "DEFN 1 ST=RECD,RT=;%s\nDEFN 2 ST=RECD,RT=;%s:F12.2"
             "\nDEFN 3 ST=RECD,RT=;END DEFN\n%s", x,
             strstr(x, "LON") ? "LAT" : "NORTH", more);
    puts_to(DFN, d);
    puts_to(DAT, "      141.50      -30.25\n      141.60      -30.75\n");
    r = load(DAT, err);
    CHECK(r != NULL);
    if (!r) { printf("  said: %s\n", err); return; }
    if (strcmp(r->crs, want) != 0)
        printf("  %s: \"%s\", not \"%s\"\n", x, r->crs, want);
    CHECK(strcmp(r->crs, want) == 0);
    if (!strncmp(want, "EPSG", 4)) CHECK(r->has_proj);
    gty_raster_close(r);
}

static const char MAIN_DFN[] =
    "DEFN   ST=RECD,RT=COMM;RT:A4;COMMENTS:A76\r\n"
    "DEFN 1 ST=RECD,RT=;LINE:I6:NULL=-99,NAME=Line number\r\n"
    "DEFN 2 ST=RECD,RT=;FID:F8.1:NAME=Fiducial; a comment; with semicolons\r\n"
    "DEFN 3 ST=RECD,RT=;EAST:F10.1:NULL=-99999.9,UNITS=m\r\n"
    "DEFN 4 ST=RECD,RT=;NORTH:F10.1:UNIT:metres:NULL=-99999.9:NAME=Northing\r\n"
    "DEFN 5 ST=RECD,RT=;5X;TYPE:A3;TMI:F9.2:UNITS=nT,NULL=-9999.00\r\n"
    "DEFN 6 ST=RECD,RT=;COND:3E10.2:NULL=-1.0E+00,UNITS=S/m\r\n"
    "DEFN 7 ST=RECD,RT=;END DEFN\r\n";

static double tmi(int i) { return -9000.25 + 10.5 * i; }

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

/* Three lines of eight, with values that touch: TMI fills its nine columns
   from the letters before it, and is null at 5; reading 9 has no easting. */
static size_t main_dat(char *out, int n)
{
    size_t at = 0;
    int    i;

    at += (size_t)sprintf(out + at, "COMM a survey of 1000 2000 3000\r\n");
    for (i = 0; i < n; i++) {
        char east[16];

        snprintf(east, sizeof east, "%10.1f",
                 i == 9 ? -99999.9 : 500000.0 + 25.0 * (i % 8));
        at += (size_t)sprintf(out + at, "%6d%8.1f%s%10.1f     %s%9.2f",
                              10010 + 10 * (i / 8), 100.0 + i, east,
                              6000000.0 + 200.0 * (i / 8),
                              i % 2 ? "B 2" : "ABC", i == 5 ? -9999.0 : tmi(i));
        at += (size_t)sprintf(out + at, "%6.2fD-02%10.2E%10s\r\n",
                              1.0 + i, 2.0 * i, i == 3 ? "**********" : "-1.0");
    }
    return at;
}

static void test_reading(void)
{
    static char dat[8192];
    const char *path[2] = { DFN, DAT };
    char        err[512];
    size_t      n = main_dat(dat, 24);
    int         p, i;

    gty_test_group("gdf: the columns the definition describes");
    puts_to(DFN, MAIN_DFN);
    put(DAT, dat, n);
    for (p = 0; p < 2; p++) {
        gty_raster *r = load(path[p], err);
        gty_vector *v;
        int         t, c1, c2, c3;

        CHECK(r != NULL);
        if (!r) { printf("  said: %s\n", err); continue; }
        v = gty_raster_vector(r);
        CHECK(v->npts == 24 && v->nfeat == 3 && v->lines);
        CHECK(strstr(r->detail, "ASEG-GDF2, 24 readings on 3 lines") != NULL);
        CHECK(strstr(r->detail, "wrong") == NULL);
        CHECK(v->nfields == 5);
        CHECK(channel(v, "LINE") < 0 && channel(v, "EAST") < 0);
        t  = channel(v, "TMI");
        c1 = channel(v, "COND[1]");
        c2 = channel(v, "COND[2]");
        c3 = channel(v, "COND[3]");
        CHECK(t >= 0 && c1 >= 0 && c2 >= 0 && c3 >= 0);
        CHECK(v->field == t);
        for (i = 0; i < 24; i++) {
            if (i == 9) CHECK(isnan(v->x[i]));
            else        CHECK_NEAR(v->x[i], 500000.0 + 25.0 * (i % 8), 1e-9);
            if (i != 9) CHECK_NEAR(v->y[i], 6000000.0 + 200.0 * (i / 8), 1e-9);
            if (i == 5) CHECK(isnan(gty_vector_value(v, t, i)));
            else CHECK_NEAR(gty_vector_value(v, t, i), tmi(i), 1e-3);
            CHECK_NEAR(gty_vector_value(v, c1, i), (1.0 + i) / 100.0, 1e-7);
            CHECK(isnan(gty_vector_value(v, c3, i)));
        }
        CHECK(v->feat[1].id == 10020 && v->feat[1].first == 8 &&
              v->feat[1].n == 8);
        CHECK(!r->crs[0] && !r->has_proj);
        is(told(r, "COMM"), "a survey of 1000 2000 3000");
        is(told(r, "FID"), "NAME=Fiducial");
        is(told(r, "COND[3]"), "NULL=-1.0E+00,UNITS=S/m");
        is(told(r, "text fields"), "TYPE");
        is(told(r, "END"), "");
        is(gty_meta_unit_of(r->meta, t), "nT");
        is(gty_meta_unit_of(r->meta, c2), "S/m");
        CHECK(gty_meta_unit_of(r->meta, channel(v, "FID")) == NULL);
        /* It changes along each line, so it is not the line's to say. */
        is(said(v, 0), "");
        CHECK(r->nbeside == 2 && strstr(r->beside[0], p ? ".dfn" : ".dat"));
        gty_raster_close(r);
    }

    /* Half a last record is not a reading, however well it parses. */
    put(DAT, dat, n - 60);
    {
        gty_raster *r = load(DAT, err);

        CHECK(r != NULL);
        if (r) {
            gty_vector *v = gty_raster_vector(r);

            CHECK(strstr(r->detail, "23 readings") != NULL);
            CHECK(strstr(r->detail, "truncated") != NULL);
            CHECK(v->npts == 24 && isnan(v->x[23]));
            CHECK(isnan(gty_vector_value(v, 0, 23)));
            gty_raster_close(r);
        }
    }
}

/* Words of a line where they are the same all along it, and of each reading
   where there are no lines. */
static void test_words(void)
{
    static const char LINED[] =
        "DEFN 1 ST=RECD,RT=;LINE:I4:NAME=Line; HOLE:A3; X:F4.0; Y:F4.0;"
        " V:F4.0:a UNITed kingdom,UNIT = m ,x\n"
        "PROJ: ours\n"
        "DEFN ST=RECD,RT=INFO;RT:A4;MORE:A20\n"
        "DEFN 2 ST=RECD,RT=;END DEFN\n";
    static const char LOOSE[] =
        "DEFN 1 ST=RECD,RT=;HOLE:A3; X:F4.0; Y:F4.0; V:F4.0\n"
        "DEFN 2 ST=RECD,RT=;END DEFN\n";
    char        err[512];
    gty_raster *r;

    gty_test_group("gdf: the columns of letters");
    puts_to(DFN, LINED);
    puts_to(DAT, "COMMtouching\nINFO more: of it\n"
                 "   1 DD   1   1   5\n   1 DD   2   1   6\n"
                 "   1 DD   3   1   7\n   2 A1   1   2   8\n"
                 "   2 A2   2   2   9\n   2 A2   3   2   3\n");
    r = load(DAT, err);
    CHECK(r != NULL);
    if (r) {
        gty_vector *v = gty_raster_vector(r);

        CHECK(v->nfeat == 2);
        is(said(v, 0), "HOLE=DD");
        is(said(v, 3), "");
        is(told(r, "COMM"), "touching");
        is(told(r, "INFO"), "more: of it");
        is(told(r, "PROJ"), "ours");
        is(gty_meta_unit_of(r->meta, channel(v, "V")), "m");
        gty_raster_close(r);
    } else printf("  said: %s\n", err);
    puts_to(DFN, LOOSE);
    puts_to(DAT, " DD   1   1   5\n EE   2   1   6\n      3   1   7\n"
                 " A1   1   2   8\n");
    r = load(DAT, err);
    CHECK(r != NULL);
    if (r) {
        gty_vector *v = gty_raster_vector(r);

        CHECK(v->nfeat == 4 && v->npts == 4 && !v->lines);
        is(said(v, 0), "HOLE=DD");
        is(said(v, 1), "HOLE=EE");
        is(said(v, 2), "");
        is(said(v, 3), "HOLE=A1");
        gty_raster_close(r);
    } else printf("  said: %s\n", err);
}

static void test_types(void)
{
    char        err[512];
    gty_raster *r;
    int         k;
    static const struct { const char *rt, *lead, *dfn; } T[] = {
        /* Called DATA, and the records do not say so. */
        { "DATA", "",       "" },
        /* They do, and it is a column. */
        { "DATA", "DATA",   "RT:A4;" },
        /* They do, and it is not. */
        { "DATA", "DATA",   "" },
    };

    gty_test_group("gdf: a record type with a name");
    for (k = 0; k < GTY_COUNT(T); k++) {
        char d[512], b[512];

        snprintf(d, sizeof d,
                 "DEFN001ST=RECORD,RT=%s;%sX:f8.1\n"
                 "DEFN002ST=RECORD,RT=%s;Y:f8.1:UNIT=m\n"
                 "DEFN003ST=RECORD,RT=%s;K:f8.1\nDEFN004ST=RECD,RT=;END DEFN\n"
                 "DEFN 1 ST=RECD,RT=HEAD;RT:A4;NOTE:A9\n",
                 T[k].rt, T[k].dfn, T[k].rt, T[k].rt);
        snprintf(b, sizeof b, "HEAD 1 2 3\n%s     1.0     2.0     3.0\n"
                 "%s    11.0    12.0    13.0\n", T[k].lead, T[k].lead);
        puts_to(DFN, d);
        puts_to(DAT, b);
        r = load(DAT, err);
        CHECK(r != NULL);
        if (!r) { printf("  %d said: %s\n", k, err); continue; }
        CHECK(gty_raster_vector(r)->npts == 2);
        CHECK_NEAR(gty_raster_vector(r)->x[1], 11.0, 0);
        CHECK_NEAR(gty_raster_vector(r)->y[1], 12.0, 0);
        CHECK_NEAR(gty_vector_value(gty_raster_vector(r), 0, 1), 13.0, 0);
        CHECK(!gty_raster_vector(r)->lines);
        gty_raster_close(r);
    }
}

static void test_disagreement(void)
{
    char        err[512];
    gty_raster *r;

    gty_test_group("gdf: a definition whose widths are not the data's");
    /* DOI is defined three wide and written eight, as the USGS wrote it. */
    puts_to(DFN, "DEFN 1 ST=RECD,RT=;X:F8.1;Y:F8.1;DOI:F3.3;FLAG:I4;END DEFN\n");
    puts_to(DAT, "     1.0     2.0 203.080   1\n     5.0     7.0 104.090   0\n");
    r = load(DAT, err);
    CHECK(r != NULL);
    if (r) {
        gty_vector *v = gty_raster_vector(r);

        CHECK(strstr(r->detail, ".dfn widths wrong") != NULL);
        CHECK_NEAR(gty_vector_value(v, 0, 0), 203.08, 1e-4);
        CHECK_NEAR(gty_vector_value(v, 1, 0), 1.0, 0);
        CHECK_NEAR(gty_vector_value(v, 1, 1), 0.0, 0);
        gty_raster_close(r);
    }

    /* Too long, and the words do not count out either. */
    puts_to(DAT, "     1.0     2.0 203.080   1 9\n     5.0     7.0 1.090   0 9\n");
    refused(DAT, "30 characters", "defines 23 in 4 columns");

    /* The last column simply not written. */
    puts_to(DAT, "     1.0     2.0  9\n     5.0     7.0  8\n");
    r = load(DAT, err);
    CHECK(r != NULL);
    if (r) {
        gty_vector *v = gty_raster_vector(r);

        CHECK_NEAR(gty_vector_value(v, 0, 1), 8.0, 0);
        CHECK(isnan(gty_vector_value(v, 1, 1)));
        gty_raster_close(r);
    }
}

static void test_places(void)
{
    static const char ALBERS[] =
        "PROJCS[\"Ours\",GEOGCS[\"g\",DATUM[\"d\",SPHEROID[\"s\",6378137.0,"
        "298.257223563]],PRIMEM[\"Greenwich\",0.0],UNIT[\"Degree\","
        "0.0174532925199433]],PROJECTION[\"Albers\"],PARAMETER["
        "\"Central_Meridian\",-96.0],PARAMETER[\"Standard_Parallel_1\",29.5],"
        "PARAMETER[\"Standard_Parallel_2\",45.5],PARAMETER["
        "\"Latitude_Of_Origin\",23.0],UNIT[\"Meter\",1.0]],VERTCS[\"v\","
        "UNIT[\"Foot\",0.3048]]";

    gty_test_group("gdf: the coordinate system, from whatever states it");
    crs_is("EAST:F12.2:NAME=Easting (GDA94 MGA Zone 52)", "", "EPSG:28352");
    crs_is("EASTMGA56:F12.2:NAME=x", "note GDA2020\n", "EPSG:7856");
    crs_is("MGA_E:F12.2:NULL=-9.9,NAME=MGA94 zone 54", "", "EPSG:28354");
    crs_is("AMG66E:F12.2:NAME=East AMG66 zone 54", "", "EPSG:20254");
    /* A zone and no datum, and a datum and no zone, are neither enough. */
    crs_is("EASTMGA56:F12.2:NAME=x", "", "");
    crs_is("EAST:F12.2:NAME=GDA94 easting", "", "");
    crs_is("EAST:F12.2:NAME=MGA56", "GDA94 GDA2020\n", "");
    crs_is("LON:F12.2:NAME=Longitude (GDA94)", "", "EPSG:4283");
    crs_is("LON:F12.2:NAME=wgs84_long", "", "EPSG:4326");
    crs_is("LON:F12.2:NAME=Longitude", "", GTY_CRS_DEGREES);
    CHECK(gty_crs_is_geographic(GTY_CRS_DEGREES));
    crs_is("EAST:F12.2",
           "DEFN 1 ST=RECD,RT=PROJ;RT:A4\n"
           "DEFN 2 ST=RECD,RT=PROJ;COORDSYS:A30:NAME=projection name\n"
           "DEFN 3 ST=RECD,RT=PROJ;DATUM:A20\n"
           "PROJGDA94 / MGA zone 54           GDA94\n", "EPSG:28354");

    puts_to(PRJ, ALBERS);
    crs_is("EAST:F12.2:NAME=GDA94 MGA zone 54", "", "Ours");
    crs_is("LON:F12.2:NAME=GDA94 Longitude", "", "EPSG:4283");
    remove(PRJ);
}

/* Which columns say where, in two files as they were published: one whose
   longer names are the wrong way round, and one that gives the helicopter
   and the loop below it a position each. */
static void test_whose_position(void)
{
    char        err[512];
    gty_raster *r;

    gty_test_group("gdf: whose position");
    puts_to(DFN, "DEFN 1 ST=RECD,RT=;LAT_GDA94:F12.6:NAME=Easting\n"
                 "DEFN 2 ST=RECD,RT=;LONG_GDA94:F12.6:NAME=Northing\n"
                 "DEFN 3 ST=RECD,RT=;GRAV:F8.2\nDEFN 4 ST=RECD,RT=;END DEFN\n");
    puts_to(DAT, "  -32.220000  146.090000   10.00\n"
                 "  -32.210000  146.100000   11.00\n");
    r = load(DAT, err);
    CHECK(r != NULL);
    if (r) {
        CHECK_NEAR(gty_raster_vector(r)->x[0], 146.09, 1e-9);
        CHECK_NEAR(gty_raster_vector(r)->y[0], -32.22, 1e-9);
        CHECK(strcmp(r->crs, "EPSG:4283") == 0);
        gty_raster_close(r);
    } else printf("  said: %s\n", err);

    puts_to(DFN, "DEFN 1 ST=RECD,RT=;base_easting:F10.1\n"
                 "DEFN 2 ST=RECD,RT=;heli_northing:F12.1\n"
                 "DEFN 3 ST=RECD,RT=;heli_easting:F10.1:UNIT=m,COMMENT="
                 "Easting (GDA94, MGA Zone 55)\n"
                 "DEFN 4 ST=RECD,RT=;loop_easting:F10.1\n"
                 "DEFN 5 ST=RECD,RT=;loop_northing:F12.1\n"
                 "DEFN 6 ST=RECD,RT=;END DEFN\n");
    puts_to(DAT, "       1.0   6787473.8  237006.8  236999.5   6787474.4\n"
                 "       1.0   6787473.3  237019.2  237011.7   6787474.0\n");
    r = load(DAT, err);
    CHECK(r != NULL);
    if (r) {
        CHECK_NEAR(gty_raster_vector(r)->x[0], 237006.8, 1e-6);
        CHECK_NEAR(gty_raster_vector(r)->y[0], 6787473.8, 1e-6);
        CHECK(strcmp(r->crs, "EPSG:28355") == 0);
        gty_raster_close(r);
    } else printf("  said: %s\n", err);

    puts_to(DFN, "DEFN 1 ST=RECD,RT=;heli_longitude:F10.4\n"
                 "DEFN 2 ST=RECD,RT=;heli_latitude:F10.4\n"
                 "DEFN 3 ST=RECD,RT=;END DEFN\n");
    puts_to(DAT, "  144.3000  -29.0138\n  144.3001  -29.0138\n");
    r = load(DAT, err);
    CHECK(r != NULL);
    if (r) {
        CHECK_NEAR(gty_raster_vector(r)->x[0], 144.3, 1e-9);
        CHECK(gty_crs_is_geographic(r->crs));
        gty_raster_close(r);
    } else printf("  said: %s\n", err);
    puts_to(DFN, "DEFN 1 ST=RECD,RT=;heli_easting:F10.1\n"
                 "DEFN 2 ST=RECD,RT=;loop_northing:F12.1\n"
                 "DEFN 3 ST=RECD,RT=;END DEFN\n");
    refused(DAT, "no easting and northing", "heli_easting");
    remove(DFN);
    remove(DAT);
}

/* A survey opens on its first measurement, which here is the fifth channel,
   so `--band 1` is a request and not the default.  It used to be read as
   nothing having been asked. */
static void band_one_is_asked_for(void)
{
    static gty_app a;
    gty_app_config cfg;
    char           err[512];
    int            asked;

    for (asked = 0; asked < 2; asked++) {
        memset(&a, 0, sizeof a);
        memset(&cfg, 0, sizeof cfg);
        cfg.path = DAT;
        cfg.gfx_name = "ansi";
        cfg.cache_bytes = 1u << 20;
        cfg.cols = 80;
        cfg.rows = 25;
        cfg.workers = -1;
        cfg.band_asked = asked;
        CHECK(gty_app_open(&a, &cfg, err, sizeof err) == 0);
        CHECK(a.raster && a.raster->band == (asked ? 0 : 4));
        gty_app_close(&a);
    }
}

static void test_choices(void)
{
    static char b[65536];
    char        err[512];
    gty_raster *r;
    size_t      at = 0;
    int         i;

    gty_test_group("gdf: which columns, and which file");

    /* Projected before geographic, EASTING before a component called X. */
    puts_to(DFN, "DEFN ST=RECD,RT=;FLTLINE:A6;X:F6.1;Y:F6.1;LAT:F6.1;LON:F7.1;"
                 "EASTING:F6.1;NORTHING:F6.1;SPEC:60F3.0;K:F6.1;END DEFN\n");
    for (i = 0; i < 40; i++) {
        int j;

        /* One line number and readings all over: stations, not a line. */
        at += (size_t)sprintf(b + at, "L%-5d%6.1f%6.1f%6.1f%7.1f%6.1f%6.1f",
                              7 + i / 20, 1.0, 2.0, -30.0, 141.0,
                              (double)(i * 37 % 40), (double)(i * 23 % 40));
        for (j = 0; j < 60; j++) at += (size_t)sprintf(b + at, "%3d", j);
        at += (size_t)sprintf(b + at, "%6.1f\n", i * 0.5);
    }
    put(DAT, b, at);
    r = load("./" DAT, err);
    CHECK(r != NULL);
    if (!r) printf("  said: %s\n", err);
    else {
        gty_vector *v = gty_raster_vector(r);

        CHECK_NEAR(v->x[1], 37.0, 0);
        CHECK_NEAR(v->y[1], 23.0, 0);
        CHECK(!v->lines && v->nfeat == 2 && v->feat[1].id == 8);
        CHECK(v->nfields == GTY_VEC_MAXFIELDS);
        CHECK(strstr(r->detail, "48 of 65 channels") != NULL);
        /* K is behind the spectrum in the file and is kept all the same. */
        CHECK(channel(v, "K") == 4 && v->field == 4);
        CHECK(channel(v, "SPEC[1]") == 5);
        CHECK_NEAR(gty_vector_value(v, 47, 0), 42.0, 0);
        gty_raster_close(r);
    }

    band_one_is_asked_for();

    /* Renamed apart: the only definition there, and the records fit it. */
    remove("gty_gdf_other.asc");
    CHECK(rename(DAT, "gty_gdf_other.asc") == 0);
    r = load("gty_gdf_other.asc", err);
    CHECK(r && strstr(r->detail, "ASEG-GDF2") != NULL);
    gty_raster_close(r);
    refused(DFN, "ASEG-GDF2 definition", ".dat is not beside it");
    remove("gty_gdf_other.asc");

    /* And a table that merely sits beside one is still a table. */
    puts_to("gty_gdf.csv", "lon,lat,k\n141.25,-30.5,1\n141.5,-30.25,2\n"
                           "141.7,-30.75,3\n141.9,-30.5,9\n");
    r = load("gty_gdf.csv", err);
    CHECK(r && strncmp(r->detail, "text", 4) == 0);
    if (!r) printf("  said: %s\n", err);
    gty_raster_close(r);
    remove("gty_gdf.csv");

    puts_to(DFN, "DEFN ST=RECD,RT=;LINE:I6;TMI:F9.2;END DEFN\n");
    puts_to(DAT, "     1     2.00\n");
    refused(DAT, "no easting and northing", "LINE, TMI");
    remove(DFN);
    puts_to(DFN, "DEFN ST=RECD,RT=;E:9000F9.2;N:F9.2;END DEFN\n");
    refused(DAT, "no easting", "");
    puts_to(DFN, "DEFN ST=RECD,RT=;A:8000F9.2;E:F9.2;N:F9.2;END DEFN\n");
    refused(DAT, "longer than", "characters");
}

static void test_damage(void)
{
    static char dat[8192], bad[8192], def[2048];
    char        err[512];
    size_t      n = main_dat(dat, 6), k, m = sizeof MAIN_DFN - 1;
    uint32_t    seed = 99;
    int         i, j, opened = 0;
    gty_raster *r;

    gty_test_group("gdf: truncated and corrupted");
    puts_to(DFN, MAIN_DFN);
    for (k = 0; k < n; k++) {
        put(DAT, dat, k);
        r = load(DAT, err);
        CHECK(r != NULL || err[0]);
        if (r) { opened++; gty_raster_close(r); }
    }
    CHECK(opened > 100);
    put(DAT, dat, n);
    for (k = 0; k < m; k++) {
        put(DFN, MAIN_DFN, k);
        r = load(k % 2 ? DAT : DFN, err);
        CHECK(r != NULL || err[0]);
        gty_raster_close(r);
    }
    /* Five times this many were run once, under the sanitizer. */
    for (i = 0; i < 600; i++) {
        memcpy(bad, dat, n);
        memcpy(def, MAIN_DFN, m);
        for (j = 0; j < 1 + i % 4; j++) {
            static const char SPITE[] = "9;:\n\0 =,-X";

            seed = seed * 1103515245u + 12345u;
            if (i % 3) def[(seed >> 8) % m] = SPITE[(seed >> 4) % 11];
            else       bad[(seed >> 8) % n] = SPITE[(seed >> 4) % 11];
        }
        put(DFN, def, m);
        put(DAT, bad, n);
        r = load(i % 2 ? DAT : DFN, err);
        CHECK(r != NULL || err[0]);
        gty_raster_close(r);
    }
}

void gty_tests_gdf(void)
{
    test_reading();
    test_words();
    test_types();
    test_disagreement();
    test_places();
    test_whose_position();
    test_choices();
    test_damage();
    remove(DFN);
    remove(DAT);
}
