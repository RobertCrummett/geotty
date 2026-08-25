/* test_proj.c -- projections, against PROJ and against themselves. */

#include "test.h"

#include <math.h>
#include <string.h>

#include "geo/proj.h"

#include "proj_fixtures.h"

/* How far from PROJ we allow ourselves to be.  Snyder's series is good to a
   few millimetres inside a zone; a centimetre is a bound that would catch a
   real error while leaving room for the last digit of a double. */
#define TOL_M 0.01

static void test_proj_against_proj(void)
{
    int i;

    for (i = 0; i < PROJ_NREFS; i++) {
        const sc_proj_ref *r = &PROJ_REFS[i];
        sc_proj p;
        double  x = 0, y = 0, lon = 0, lat = 0;

        CHECK(sc_proj_from_epsg(&p, r->epsg) == 0);
        CHECK(p.kind != SC_PROJ_NONE);

        CHECK(sc_proj_from_lonlat(&p, r->lon, r->lat, &x, &y) == 0);
        if (fabs(x - r->x) > TOL_M || fabs(y - r->y) > TOL_M)
            printf("  %s (%.4f, %.4f): got %.4f %.4f, PROJ says %.4f %.4f\n",
                   r->name, r->lon, r->lat, x, y, r->x, r->y);
        CHECK(fabs(x - r->x) <= TOL_M);
        CHECK(fabs(y - r->y) <= TOL_M);

        /* And back.  A tenth of a microdegree is about a centimetre. */
        CHECK(sc_proj_to_lonlat(&p, r->x, r->y, &lon, &lat) == 0);
        CHECK(fabs(lon - r->lon) <= 1e-7);
        CHECK(fabs(lat - r->lat) <= 1e-7);
    }
}

/* A forward and inverse pair can be exact inverses of one another and both be
   wrong, which is why this is not the only test -- but a pair that does not
   round trip is definitely wrong, and this covers far more of each zone than
   the reference points do. */
static void test_proj_round_trip(void)
{
    static const int CODES[] = { 32756, 32633, 28355, 26910, 3857, 4326,
                                 2154, 3347, 3978, 5070, 3005, 3577 };
    int c;

    for (c = 0; c < (int)(sizeof CODES / sizeof CODES[0]); c++) {
        sc_proj p;
        int     i, j;
        double  worst = 0.0;

        CHECK(sc_proj_from_epsg(&p, CODES[c]) == 0);

        for (i = -20; i <= 20; i++) {
            for (j = -8; j <= 8; j++) {
                int    conic = p.kind == SC_PROJ_LCC || p.kind == SC_PROJ_AEA;
                double lon0 = p.kind == SC_PROJ_TM || conic ? p.lon0 : 0.0;
                /* A conic covers a continent, so it is swept across tens of
                   degrees; a transverse Mercator zone is six degrees wide and
                   is swept across that. */
                double lon = lon0 + i * (conic ? 1.2 : 0.15);
                double lat = conic ? (p.lat1 + p.lat2) / 2.0 + j * 1.7
                                   : j * 9.0;
                double x, y, lon2, lat2, dlon;

                if (fabs(lat) > 84.0) continue;
                if (sc_proj_from_lonlat(&p, lon, lat, &x, &y) != 0) continue;
                if (sc_proj_to_lonlat(&p, x, y, &lon2, &lat2) != 0) continue;

                dlon = fabs(lon2 - lon) * cos(lat * 3.14159265358979 / 180.0);
                if (dlon > worst) worst = dlon;
                if (fabs(lat2 - lat) > worst) worst = fabs(lat2 - lat);
            }
        }
        /* A microdegree is about ten centimetres. */
        CHECK(worst < 1e-6);
    }
}

static void test_proj_recognition(void)
{
    sc_proj p;

    /* The forms a reader actually produces. */
    CHECK(sc_proj_from_crs(&p, "EPSG:32756") == 0);
    CHECK(p.kind == SC_PROJ_TM);
    CHECK(strcmp(p.name, "UTM 56S") == 0);
    CHECK(sc_proj_from_crs(&p, "epsg:4326") == 0);
    CHECK(p.kind == SC_PROJ_LATLON);
    CHECK(sc_proj_from_crs(&p, "3857") == 0);
    CHECK(p.kind == SC_PROJ_WEBMERC);

    /* Zone arithmetic, at both ends and across the hemispheres. */
    CHECK(sc_proj_from_epsg(&p, 32601) == 0);
    CHECK(fabs(p.lon0 - (-177.0)) < 1e-12 && p.y0 == 0.0);
    CHECK(sc_proj_from_epsg(&p, 32660) == 0);   /* zone 60 north */
    CHECK(fabs(p.lon0 - 177.0) < 1e-12 && p.y0 == 0.0);
    CHECK(sc_proj_from_epsg(&p, 32760) == 0);   /* and 60 south, one apart */
    CHECK(fabs(p.lon0 - 177.0) < 1e-12 && p.y0 == 10000000.0);
    CHECK(sc_proj_from_epsg(&p, 32701) == 0);
    CHECK(fabs(p.lon0 - (-177.0)) < 1e-12 && p.y0 == 10000000.0);
    CHECK(sc_proj_from_epsg(&p, 28355) == 0);
    CHECK(fabs(p.lon0 - 147.0) < 1e-12 && p.y0 == 10000000.0);

    /* The conics come from a table rather than from arithmetic, so what is
       checked is that the table says what PROJ says. */
    CHECK(sc_proj_from_epsg(&p, 3577) == 0);
    CHECK(p.kind == SC_PROJ_AEA);
    CHECK(fabs(p.lon0 - 132.0) < 1e-12);
    CHECK(fabs(p.lat1 - (-18.0)) < 1e-12 && fabs(p.lat2 - (-36.0)) < 1e-12);
    CHECK(sc_proj_from_epsg(&p, 2154) == 0);
    CHECK(p.kind == SC_PROJ_LCC);
    CHECK(fabs(p.lat0 - 46.5) < 1e-12 && fabs(p.x0 - 700000.0) < 1e-9);

    /* Parameters, for a file that describes a projection with no code. */
    CHECK(sc_proj_set(&p, SC_PROJ_LCC, 6378137.0, 1.0 / 298.257222101,
                      -95.0, 49.0, 49.0, 77.0, 1.0, 0.0, 0.0, "from a file")
          == 0);
    {
        sc_proj q;
        double  x1, y1, x2, y2;

        CHECK(sc_proj_from_epsg(&q, 3978) == 0);      /* the same thing */
        CHECK(sc_proj_from_lonlat(&p, -75.7, 45.4, &x1, &y1) == 0);
        CHECK(sc_proj_from_lonlat(&q, -75.7, 45.4, &x2, &y2) == 0);
        CHECK(fabs(x1 - x2) < 1e-6 && fabs(y1 - y2) < 1e-6);
    }
    /* Nonsense parameters are refused rather than producing NaN later. */
    CHECK(sc_proj_set(&p, SC_PROJ_LCC, -1.0, 0.0, 0, 0, 10, 20, 1, 0, 0, "x")
          == -1);
    CHECK(sc_proj_set(&p, SC_PROJ_NONE, 6378137.0, 0.0, 0, 0, 10, 20, 1, 0, 0,
                      "x") == -1);
    /* Two parallels that mirror each other describe no cone at all, and the
       transform has to fail rather than divide by zero. */
    CHECK(sc_proj_set(&p, SC_PROJ_AEA, 6378137.0, 1.0 / 298.257222101,
                      0.0, 0.0, 30.0, -30.0, 1.0, 0.0, 0.0, "mirrored") == 0);
    {
        double x, y;
        CHECK(sc_proj_from_lonlat(&p, 0.0, 10.0, &x, &y) == -1);
    }

    /* Anything unrecognised has to say so.  Guessing a projection is worse
       than admitting ignorance: a wrong coordinate looks exactly like a right
       one. */
    CHECK(sc_proj_from_epsg(&p, 27700) == -1);      /* British National Grid */
    CHECK(p.kind == SC_PROJ_NONE);
    CHECK(sc_proj_from_crs(&p, "") == -1);
    CHECK(sc_proj_from_crs(&p, NULL) == -1);
    CHECK(sc_proj_from_crs(&p, "EPSG:") == -1);
    CHECK(sc_proj_from_crs(&p, "WGS 84 / UTM zone 56S") == -1);
    CHECK(sc_proj_from_crs(&p, "EPSG:32756x") == -1);

    /* And a system that is not recognised must not transform anything. */
    {
        double a = 0, b = 0;
        CHECK(sc_proj_to_lonlat(&p, 1.0, 2.0, &a, &b) == -1);
        CHECK(sc_proj_from_lonlat(&p, 1.0, 2.0, &a, &b) == -1);
    }
}

static void test_proj_format(void)
{
    char   s[64];
    double lon, lat;

    sc_proj_format_lonlat(s, sizeof s, 151.2093, -33.8688);
    CHECK(strcmp(s, "33.86880S 151.20930E") == 0);
    sc_proj_format_lonlat(s, sizeof s, -0.1278, 51.5074);
    CHECK(strcmp(s, "51.50740N 0.12780W") == 0);

    /* What it prints has to read back: the readout is meant to be copied. */
    sc_proj_format_lonlat(s, sizeof s, 151.2093, -33.8688);
    CHECK(sc_proj_parse_lonlat(s, &lon, &lat) == 0);
    CHECK(fabs(lon - 151.2093) < 1e-5 && fabs(lat - (-33.8688)) < 1e-5);

    /* Either order, either case, commas or spaces. */
    CHECK(sc_proj_parse_lonlat("147.3E 27.3S", &lon, &lat) == 0);
    CHECK(fabs(lon - 147.3) < 1e-9 && fabs(lat - (-27.3)) < 1e-9);
    CHECK(sc_proj_parse_lonlat("27.3s,147.3e", &lon, &lat) == 0);
    CHECK(fabs(lon - 147.3) < 1e-9 && fabs(lat - (-27.3)) < 1e-9);
    CHECK(sc_proj_parse_lonlat("  51.5N   0.13W ", &lon, &lat) == 0);
    CHECK(fabs(lon - (-0.13)) < 1e-9 && fabs(lat - 51.5) < 1e-9);

    /* A pair of plain numbers is the file's own coordinates and must never be
       taken for degrees; that distinction is what lets one command accept
       both. */
    CHECK(sc_proj_parse_lonlat("530000 6977500", &lon, &lat) == -1);
    CHECK(sc_proj_parse_lonlat("530000,6977500", &lon, &lat) == -1);
    CHECK(sc_proj_parse_lonlat("27.3S", &lon, &lat) == -1);   /* half of one */
    CHECK(sc_proj_parse_lonlat("27.3S 33.1S", &lon, &lat) == -1);
    CHECK(sc_proj_parse_lonlat("", &lon, &lat) == -1);
    CHECK(sc_proj_parse_lonlat(NULL, &lon, &lat) == -1);
    CHECK(sc_proj_parse_lonlat("north south", &lon, &lat) == -1);
    CHECK(sc_proj_parse_lonlat("95.0N 10.0E", &lon, &lat) == -1);  /* no such */
}

void sc_tests_proj(void)
{
    sc_test_group("projections");
    test_proj_recognition();
    test_proj_against_proj();
    test_proj_round_trip();
    test_proj_format();
}
