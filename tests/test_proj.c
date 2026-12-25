/* test_proj.c -- projections, against PROJ and against themselves. */

#include "test.h"

#include <math.h>
#include <string.h>

#include "geo/proj.h"

#include "proj_fixtures.h"

/* How far from PROJ we allow ourselves to be.  Snyder's series is good to a
   few millimeters inside a zone; a centimeter is a bound that would catch a
   real error while leaving room for the last digit of a double. */
#define TOL_M 0.01

static void test_proj_against_proj(void)
{
    int i;

    for (i = 0; i < PROJ_NREFS; i++) {
        const gty_proj_ref *r = &PROJ_REFS[i];
        gty_proj p;
        double  x = 0, y = 0, lon = 0, lat = 0;

        CHECK(gty_proj_from_epsg(&p, r->epsg) == 0);
        CHECK(p.kind != GTY_PROJ_NONE);

        /* The same system reached the other way.  A file in the wild is as
           likely to carry a description as a code, and the two must not be
           two implementations that can disagree -- so the description is
           held to the same reference numbers, at the same points, here
           rather than in a test of its own. */
        {
            gty_proj q;
            double  qx = 0, qy = 0;

            CHECK(gty_proj_from_proj4(&q, r->proj4, r->name) == 0);
            /* Not the same kind necessarily -- Web Mercator is recognized
               by code as itself and by description as the spherical
               Mercator it is defined to be, which is two names for one set
               of numbers.  The numbers are what has to agree. */
            CHECK(q.kind != GTY_PROJ_NONE);
            CHECK(gty_proj_from_lonlat(&q, r->lon, r->lat, &qx, &qy) == 0);
            CHECK(fabs(qx - r->x) <= TOL_M);
            CHECK(fabs(qy - r->y) <= TOL_M);
        }

        CHECK(gty_proj_from_lonlat(&p, r->lon, r->lat, &x, &y) == 0);
        if (fabs(x - r->x) > TOL_M || fabs(y - r->y) > TOL_M)
            printf("  %s (%.4f, %.4f): got %.4f %.4f, PROJ says %.4f %.4f\n",
                   r->name, r->lon, r->lat, x, y, r->x, r->y);
        CHECK(fabs(x - r->x) <= TOL_M);
        CHECK(fabs(y - r->y) <= TOL_M);

        /* And back.  A tenth of a microdegree is about a centimeter. */
        CHECK(gty_proj_to_lonlat(&p, r->x, r->y, &lon, &lat) == 0);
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
    static const int CODES[] = {
        32756, 32633, 28355, 26910, 3857, 4326,
        2154, 3347, 3978, 5070, 3005, 3577,
        /* One of each method added since, so a sweep across a whole zone
           covers them rather than only the five reference points each. */
        27700,       /* transverse Mercator with a latitude of origin */
        3395,        /* Mercator */
        3031, 3413,  /* polar stereographic, both poles */
        28992,       /* oblique stereographic, which is a different one */
        3035, 6933,  /* Lambert azimuthal, and cylindrical, equal area */
        26931, 3375, /* Hotine oblique Mercator, both variants of it */
        2056,        /* Swiss oblique Mercator */
        30200,       /* Cassini-Soldner */
        4087,        /* equidistant cylindrical */
        32166,       /* and one gridded in US survey feet */
        2048         /* and one whose axes run west and south */
    };
    int c;

    for (c = 0; c < (int)(sizeof CODES / sizeof CODES[0]); c++) {
        gty_proj p;
        int     i, j;
        double  worst = 0.0;

        CHECK(gty_proj_from_epsg(&p, CODES[c]) == 0);

        for (i = -20; i <= 20; i++) {
            for (j = -8; j <= 8; j++) {
                int    conic = p.kind == GTY_PROJ_LCC || p.kind == GTY_PROJ_AEA;
                int    polar = p.kind == GTY_PROJ_STEREO &&
                               fabs(fabs(p.lat0) - 90.0) < 1e-9;
                int    narrow = p.kind == GTY_PROJ_TM ||
                                p.kind == GTY_PROJ_CASS ||
                                p.kind == GTY_PROJ_STEREA ||
                                p.kind == GTY_PROJ_OMERC ||
                                p.kind == GTY_PROJ_SOMERC;
                double lon0 = narrow || conic || polar ? p.lon0 : 0.0;
                /* A conic covers a continent and is swept across tens of
                   degrees; a transverse Mercator zone is six degrees wide,
                   and Cassini and the obliques are narrower still.  A polar
                   system is swept all the way round and down from its pole,
                   which is the only sweep that means anything there. */
                double lon = polar ? i * 9.0
                                   : lon0 + i * (conic ? 1.2
                                                       : narrow ? 0.15 : 4.0);
                double lat = polar ? (p.lat0 > 0.0 ? 66.0 : -66.0) + j * 2.7
                           : conic ? (p.lat1 + p.lat2) / 2.0 + j * 1.7
                           : narrow ? p.lat0 + j * 0.9
                                    : j * 9.0;
                double x, y, lon2, lat2, dlon;

                if (fabs(lat) > 84.0) continue;
                if (gty_proj_from_lonlat(&p, lon, lat, &x, &y) != 0) continue;
                if (gty_proj_to_lonlat(&p, x, y, &lon2, &lat2) != 0) continue;

                /* Round the short way.  A polar system is swept all the
                   way round, so the sweep reaches the antimeridian, where
                   180 and -180 are one place and differ by 360 -- which no
                   earlier sweep here ever reached and which is not an error
                   in anything but the arithmetic of the comparison. */
                dlon = lon2 - lon;
                while (dlon > 180.0)  dlon -= 360.0;
                while (dlon < -180.0) dlon += 360.0;
                dlon = fabs(dlon) * cos(lat * 3.14159265358979 / 180.0);
                if (dlon > worst) worst = dlon;
                if (fabs(lat2 - lat) > worst) worst = fabs(lat2 - lat);
            }
        }
        /* A microdegree is about ten centimeters. */
        if (worst >= 1e-6)
            printf("  EPSG:%d (%s) round trip worst %.3g degrees\n",
                   CODES[c], p.name, worst);
        CHECK(worst < 1e-6);
    }
}

static void test_proj_recognition(void)
{
    gty_proj p;

    /* The forms a reader actually produces. */
    CHECK(gty_proj_from_crs(&p, "EPSG:32756") == 0);
    CHECK(p.kind == GTY_PROJ_TM);
    CHECK(strcmp(p.name, "UTM 56S") == 0);
    CHECK(gty_proj_from_crs(&p, "epsg:4326") == 0);
    CHECK(p.kind == GTY_PROJ_LATLON);
    CHECK(gty_proj_from_crs(&p, "3857") == 0);
    CHECK(p.kind == GTY_PROJ_WEBMERC);

    /* Zone arithmetic, at both ends and across the hemispheres. */
    CHECK(gty_proj_from_epsg(&p, 32601) == 0);
    CHECK(fabs(p.lon0 - (-177.0)) < 1e-12 && p.y0 == 0.0);
    CHECK(gty_proj_from_epsg(&p, 32660) == 0);   /* zone 60 north */
    CHECK(fabs(p.lon0 - 177.0) < 1e-12 && p.y0 == 0.0);
    CHECK(gty_proj_from_epsg(&p, 32760) == 0);   /* and 60 south, one apart */
    CHECK(fabs(p.lon0 - 177.0) < 1e-12 && p.y0 == 10000000.0);
    CHECK(gty_proj_from_epsg(&p, 32701) == 0);
    CHECK(fabs(p.lon0 - (-177.0)) < 1e-12 && p.y0 == 10000000.0);
    CHECK(gty_proj_from_epsg(&p, 28355) == 0);
    CHECK(fabs(p.lon0 - 147.0) < 1e-12 && p.y0 == 10000000.0);

    /* The conics come from a table rather than from arithmetic, so what is
       checked is that the table says what PROJ says. */
    CHECK(gty_proj_from_epsg(&p, 3577) == 0);
    CHECK(p.kind == GTY_PROJ_AEA);
    CHECK(fabs(p.lon0 - 132.0) < 1e-12);
    CHECK(fabs(p.lat1 - (-18.0)) < 1e-12 && fabs(p.lat2 - (-36.0)) < 1e-12);
    CHECK(gty_proj_from_epsg(&p, 2154) == 0);
    CHECK(p.kind == GTY_PROJ_LCC);
    CHECK(fabs(p.lat0 - 46.5) < 1e-12 && fabs(p.x0 - 700000.0) < 1e-9);

    /* Parameters, for a file that describes a projection with no code. */
    CHECK(gty_proj_set(&p, GTY_PROJ_LCC, 6378137.0, 1.0 / 298.257222101,
                      -95.0, 49.0, 49.0, 77.0, 1.0, 0.0, 0.0, "from a file")
          == 0);
    {
        gty_proj q;
        double  x1, y1, x2, y2;

        CHECK(gty_proj_from_epsg(&q, 3978) == 0);      /* the same thing */
        CHECK(gty_proj_from_lonlat(&p, -75.7, 45.4, &x1, &y1) == 0);
        CHECK(gty_proj_from_lonlat(&q, -75.7, 45.4, &x2, &y2) == 0);
        CHECK(fabs(x1 - x2) < 1e-6 && fabs(y1 - y2) < 1e-6);
    }
    /* Nonsense parameters are refused rather than producing NaN later. */
    CHECK(gty_proj_set(&p, GTY_PROJ_LCC, -1.0, 0.0, 0, 0, 10, 20, 1, 0, 0, "x")
          == -1);
    CHECK(gty_proj_set(&p, GTY_PROJ_NONE, 6378137.0, 0.0, 0, 0, 10, 20, 1, 0, 0,
                      "x") == -1);
    /* Two parallels that mirror each other describe no cone at all, and the
       transform has to fail rather than divide by zero. */
    CHECK(gty_proj_set(&p, GTY_PROJ_AEA, 6378137.0, 1.0 / 298.257222101,
                      0.0, 0.0, 30.0, -30.0, 1.0, 0.0, 0.0, "mirrored") == 0);
    {
        double x, y;
        CHECK(gty_proj_from_lonlat(&p, 0.0, 10.0, &x, &y) == -1);
    }

    /* Anything unrecognized has to say so.  Guessing a projection is worse
       than admitting ignorance: a wrong coordinate looks exactly like a right
       one.

       This used to name the British National Grid, which is the whole point
       of the change: it is recognized now, and so are six hundred others.
       The boundary has to be drawn somewhere a system really is beyond it,
       so it is drawn at Krovak -- a projection this deliberately does not
       transform, named in epsg.h among the five that fell off the list. */
    CHECK(gty_proj_from_epsg(&p, 27700) == 0);       /* British National Grid */
    CHECK(p.kind == GTY_PROJ_TM);
    CHECK(fabs(p.lat0 - 49.0) < 1e-12);             /* not at the equator */
    CHECK(gty_proj_from_epsg(&p, 5514) == -1);       /* Krovak: not this one */
    CHECK(p.kind == GTY_PROJ_NONE);
    CHECK(gty_proj_from_epsg(&p, 999999) == -1);     /* nor a code at all */
    CHECK(p.kind == GTY_PROJ_NONE);
    CHECK(gty_proj_from_crs(&p, "") == -1);
    CHECK(gty_proj_from_crs(&p, NULL) == -1);
    CHECK(gty_proj_from_crs(&p, "EPSG:") == -1);
    CHECK(gty_proj_from_crs(&p, "WGS 84 / UTM zone 56S") == -1);
    CHECK(gty_proj_from_crs(&p, "EPSG:32756x") == -1);

    /* And a system that is not recognized must not transform anything. */
    {
        double a = 0, b = 0;
        CHECK(gty_proj_to_lonlat(&p, 1.0, 2.0, &a, &b) == -1);
        CHECK(gty_proj_from_lonlat(&p, 1.0, 2.0, &a, &b) == -1);
    }
}

/* A system spelled out rather than named by a code.
 *
 * The table of codes is long and will never be long enough: a survey flown
 * in 1968 and reprocessed in 1994 arrives with a projection nobody assigned
 * a code to, or with a code from a register that no longer exists, and a
 * sidecar that spells the parameters out in full.  Reading the description
 * is what turns "six hundred systems" into "any system a file can describe",
 * and it is the half of this that historic data actually needs.
 *
 * Every number below came out of PROJ, the same way the reference table did.
 */
static void test_proj_from_description(void)
{
    gty_proj p;
    double  x = 0, y = 0, lon = 0, lat = 0;

    /* The WKT an ESRI .prj carries, verbatim, for a US State Plane zone
       gridded in survey feet.  Two things have to go right at once: the
       method has to be read out of PROJECTION[], and the false easting has
       to be understood as feet.  WKT states it in the file's own linear
       unit and a PROJ string states it in meters, which is the one place
       the two spellings genuinely disagree -- and getting it wrong puts the
       origin two million feet from where it belongs, which still looks
       exactly like a coordinate. */
    {
        static const char WKT[] =
            "PROJCS[\"NAD83 / California zone 1 (ftUS)\","
            "GEOGCS[\"NAD83\",DATUM[\"North_American_Datum_1983\","
            "SPHEROID[\"GRS 1980\",6378137,298.257222101,"
            "AUTHORITY[\"EPSG\",\"7019\"]],AUTHORITY[\"EPSG\",\"6269\"]],"
            "PRIMEM[\"Greenwich\",0],UNIT[\"degree\",0.0174532925199433]],"
            "PROJECTION[\"Lambert_Conformal_Conic_2SP\"],"
            "PARAMETER[\"latitude_of_origin\",39.3333333333333],"
            "PARAMETER[\"central_meridian\",-122],"
            "PARAMETER[\"standard_parallel_1\",41.6666666666667],"
            "PARAMETER[\"standard_parallel_2\",40],"
            "PARAMETER[\"false_easting\",6561666.667],"
            "PARAMETER[\"false_northing\",1640416.667],"
            "UNIT[\"US survey foot\",0.304800609601219]]";

        CHECK(gty_proj_from_wkt(&p, WKT) == 0);
        CHECK(p.kind == GTY_PROJ_LCC);
        CHECK(strstr(p.name, "California") != NULL);
        CHECK(fabs(p.unit - 0.304800609601219) < 1e-15);
        CHECK(gty_proj_from_lonlat(&p, -121.5, 40.5, &x, &y) == 0);
        /* In feet, because that is what the file is gridded in. */
        CHECK(fabs(x - 6700708.078205) < 0.05);
        CHECK(fabs(y - 2065824.321027) < 0.05);
        CHECK(gty_proj_to_lonlat(&p, x, y, &lon, &lat) == 0);
        CHECK(fabs(lon - (-121.5)) < 1e-7 && fabs(lat - 40.5) < 1e-7);
    }

    /* The same system as a PROJ string, where the false easting is meters.
       The two spellings must land on the same ground. */
    {
        gty_proj q;
        double  qx = 0, qy = 0;

        CHECK(gty_proj_from_proj4(&q,
                  "+proj=lcc +lat_0=39.3333333333333 +lon_0=-122 "
                  "+lat_1=41.6666666666667 +lat_2=40 +x_0=2000000.0001016 "
                  "+y_0=500000.0001016 +ellps=GRS80 +units=us-ft",
                  "California 1") == 0);
        CHECK(gty_proj_from_lonlat(&q, -121.5, 40.5, &qx, &qy) == 0);
        CHECK(fabs(qx - x) < 0.05 && fabs(qy - y) < 0.05);
    }

    /* Axes that run west and south, which is how the South African Lo belts
       are defined -- and what a Witwatersrand or Bushveld survey arrives in.
       Both coordinates come out negative of what a north-east grid would
       give, and a reader that ignored it would be in the right place
       mirrored twice, which is a place. */
    {
        CHECK(gty_proj_from_proj4(&p,
                  "+proj=tmerc +axis=wsu +lat_0=0 +lon_0=29 +k=1 +x_0=0 "
                  "+y_0=0 +ellps=WGS84", "Lo29") == 0);
        CHECK(p.south_orientated == 1);
        CHECK(gty_proj_from_lonlat(&p, 29.5, -26.0, &x, &y) == 0);
        CHECK(fabs(x - (-50059.251320)) < 0.01);
        CHECK(fabs(y - 2876930.325294) < 0.01);
        CHECK(gty_proj_to_lonlat(&p, x, y, &lon, &lat) == 0);
        CHECK(fabs(lon - 29.5) < 1e-7 && fabs(lat - (-26.0)) < 1e-7);
    }

    /* A description with no code at all still works, which is the point. */
    CHECK(gty_proj_from_proj4(&p, "+proj=stere +lat_0=-90 +lat_ts=-71 "
                                 "+lon_0=0 +datum=WGS84 +units=m",
                             "somebody's grid") == 0);
    CHECK(p.kind == GTY_PROJ_STEREO);
    CHECK(p.epsg == 0);
    {
        gty_proj q;
        double  qx, qy;

        /* And agrees with the code for the same thing. */
        CHECK(gty_proj_from_epsg(&q, 3031) == 0);
        CHECK(gty_proj_from_lonlat(&p, 12.0, -75.0, &x, &y) == 0);
        CHECK(gty_proj_from_lonlat(&q, 12.0, -75.0, &qx, &qy) == 0);
        CHECK(fabs(x - qx) < 1e-6 && fabs(y - qy) < 1e-6);
    }

    /* The same system as GDAL and as ESRI write it, without the code: one
       puts the true parallel where a center belongs, the other says which
       pole only in the method's name.  Coordinates are cs2cs's. */
    {
#define SP "GEOGCS[\"g\",DATUM[\"d\",SPHEROID[\"s\",6378137,298.257223563]]," \
           "UNIT[\"degree\",0.0174532925199433]],"
        static const char *const W[] = {
            "PROJCS[\"a\"," SP "PROJECTION[\"Polar_Stereographic\"],"
            "PARAMETER[\"latitude_of_origin\",-71],"
            "PARAMETER[\"central_meridian\",0],UNIT[\"metre\",1]]",
            "PROJCS[\"a\"," SP "PROJECTION[\"Stereographic_South_Pole\"],"
            "PARAMETER[\"Central_Meridian\",0.0],"
            "PARAMETER[\"Standard_Parallel_1\",-71.0],UNIT[\"Meter\",1.0]]",
        };
#undef SP
        int i;

        for (i = 0; i < 2; i++) {
            CHECK(gty_proj_from_wkt(&p, W[i]) == 0);
            CHECK(gty_proj_from_lonlat(&p, 12.0, -75.0, &x, &y) == 0);
            CHECK(fabs(x - 340722.1940) < 1e-3 && fabs(y - 1602971.8928) < 1e-3);
        }
    }

    /* And centered between the poles, against cs2cs again. */
    {
        static const double V[][4] = {
            {   3.0,  46.0,   445076.1570,   313058.9838 },
            {   8.0,  44.5,   838536.3889,   148825.1825 },
            {   6.0,   0.0,   730009.5685, -5048995.7001 },
            { 140.0, -30.0, 37061944.6373,  4915307.0615 },
        };
        double lo, la;
        int    i;

        CHECK(gty_proj_from_proj4(&p, "+proj=stere +lat_0=45 +lon_0=5 "
                  "+k=0.9999 +x_0=600000 +y_0=200000 +ellps=GRS80",
                  "oblique") == 0);
        for (i = 0; i < 4; i++) {
            CHECK(gty_proj_from_lonlat(&p, V[i][0], V[i][1], &x, &y) == 0);
            CHECK(fabs(x - V[i][2]) < 1e-3 && fabs(y - V[i][3]) < 1e-3);
            CHECK(gty_proj_to_lonlat(&p, x, y, &lo, &la) == 0);
            CHECK(fabs(lo - V[i][0]) < 1e-9 && fabs(la - V[i][1]) < 1e-9);
        }
        CHECK(gty_proj_from_proj4(&p, "+proj=stere +lat_0=0 +lon_0=5 "
                                      "+ellps=GRS80", "equatorial") == 0);
        CHECK(gty_proj_from_lonlat(&p, 4.0, 3.0, &x, &y) == 0);
        CHECK(fabs(x + 111246.9942) < 1e-3 && fabs(y - 331826.9277) < 1e-3);
    }

    /* Geographic, with no projection in the text at all. */
    CHECK(gty_proj_from_wkt(&p,
              "GEOGCS[\"GDA94\",DATUM[\"GDA94\","
              "SPHEROID[\"GRS 1980\",6378137,298.257222101]],"
              "PRIMEM[\"Greenwich\",0],UNIT[\"degree\",0.0174532925199433]]")
          == 0);
    CHECK(p.kind == GTY_PROJ_LATLON);
    CHECK(fabs(p.a - 6378137.0) < 1e-9);

    /* A projected system with a method and no parameters at all is refused,
       even though the method is one this transforms.  ESRI writes .prj
       files like that and leans on the AUTHORITY code for everything else
       -- data/flight.prj in this tree is one -- and reading the method
       alone would build a transverse Mercator on the Greenwich meridian
       with no false easting and report it as the survey's own system.
       Every parameter defaulting to zero gives coordinates that are
       perfectly well-formed and are two thousand kilometers away. */
    CHECK(gty_proj_from_wkt(&p,
              "PROJCS[\"WGS_1984_UTM_Zone_50S\",GEOGCS[\"GCS_WGS_1984\","
              "DATUM[\"D_WGS_1984\",SPHEROID[\"WGS_1984\",6378137.0,"
              "298.257223563]],PRIMEM[\"Greenwich\",0.0],"
              "UNIT[\"Degree\",0.0174532925199433]],"
              "PROJECTION[\"Transverse_Mercator\"]]") == -1);
    CHECK(p.kind == GTY_PROJ_NONE);
    /* The same text with its code is fine, because then there is something
       to look up -- which is how that file is meant to be read. */
    CHECK(gty_proj_from_wkt(&p,
              "PROJCS[\"WGS_1984_UTM_Zone_50S\",GEOGCS[\"GCS_WGS_1984\","
              "DATUM[\"D_WGS_1984\",SPHEROID[\"WGS_1984\",6378137.0,"
              "298.257223563]],PRIMEM[\"Greenwich\",0.0],"
              "UNIT[\"Degree\",0.0174532925199433]],"
              "PROJECTION[\"Transverse_Mercator\"],"
              "AUTHORITY[\"EPSG\",\"32750\"]]") == 0);
    CHECK(p.kind == GTY_PROJ_TM);
    CHECK(fabs(p.lon0 - 117.0) < 1e-12 && p.y0 == 10000000.0);

    /* And a description with parameters and no code at all is fine too,
       which is the case the Geosoft .xml sidecar beside an Abitibi grid
       carries -- a system fully described and never registered. */
    CHECK(gty_proj_from_wkt(&p,
              "PROJCS[\"Lambert_Conic_Conformal_2SP\","
              "GEOGCS[\"GCS_North_American_1983\","
              "DATUM[\"D_North_American_1983\","
              "SPHEROID[\"GRS_1980\",6378137,298.257222101]],"
              "PRIMEM[\"Greenwich\",0],UNIT[\"Degree\",0.01745329252]],"
              "PROJECTION[\"Lambert_Conformal_Conic\"],"
              "PARAMETER[\"False_Easting\",0],"
              "PARAMETER[\"False_Northing\",0],"
              "PARAMETER[\"Central_Meridian\",-96],"
              "PARAMETER[\"Standard_Parallel_1\",50],"
              "PARAMETER[\"Standard_Parallel_2\",70],"
              "PARAMETER[\"Latitude_Of_Origin\",40],"
              "UNIT[\"Meter\",1]]") == 0);
    CHECK(p.kind == GTY_PROJ_LCC);
    CHECK(gty_proj_to_lonlat(&p, 962346.875, 925896.875, &lon, &lat) == 0);
    /* Where PROJ puts that corner of the grid. */
    CHECK(fabs(lon - (-83.298497)) < 1e-5);
    CHECK(fabs(lat - 47.322360) < 1e-5);

    /* And what must not happen: a method this cannot transform is refused
       by name rather than read as the nearest thing on the list.  A wrong
       projection produces coordinates that look exactly like right ones,
       which is the whole reason there is a list. */
    CHECK(gty_proj_from_proj4(&p, "+proj=krovak +lat_0=49.5 +lon_0=42.5 "
                                 "+ellps=bessel", "Krovak") == -1);
    CHECK(p.kind == GTY_PROJ_NONE);
    CHECK(gty_proj_from_wkt(&p,
              "PROJCS[\"S-JTSK / Krovak\",GEOGCS[\"S-JTSK\","
              "DATUM[\"D\",SPHEROID[\"bessel\",6377397.155,299.1528128]]],"
              "PROJECTION[\"Krovak\"],UNIT[\"metre\",1]]") == -1);
    CHECK(p.kind == GTY_PROJ_NONE);

    /* Nor is a unit it cannot honor quietly taken as meters. */
    CHECK(gty_proj_from_proj4(&p, "+proj=tmerc +lon_0=0 +ellps=WGS84 "
                                 "+units=nosuch", "odd") == -1);

    /* Heights have a unit of their own, and it is not the grid's.  Inside
       the PROJCS, as a New Mexico lidar tile has it, and after it, as
       ArcGIS writes a .prj.  The position is cs2cs's. */
    {
#define NM(tail) "PROJCS[\"NM\",GEOGCS[\"g\",DATUM[\"d\"," \
            "SPHEROID[\"GRS 1980\",6378137,298.257222101]]," \
            "UNIT[\"degree\",0.0174532925199433]]," \
            "PROJECTION[\"Transverse_Mercator\"]," \
            "PARAMETER[\"latitude_of_origin\",31]," \
            "PARAMETER[\"central_meridian\",-106.25]," \
            "PARAMETER[\"scale_factor\",0.9999]," \
            "PARAMETER[\"false_easting\",1640416.667]," \
            "PARAMETER[\"false_northing\",0]," \
            "UNIT[\"US survey foot\",0.3048006096012192]" tail
        static const char *const W[] = {
            NM(",VERTCS[\"h\",VERT_DATUM[\"v\",2005],"
               "UNIT[\"US survey foot\",1.0]]]"),
            NM("],VERTCS[\"NAVD_1988\",VDATUM[\"v\"],"
               "PARAMETER[\"Vertical_Shift\",0.0],UNIT[\"Meter\",1.0]]"),
            /* and a height's code is not the system's */
            NM("],VERT_CS[\"v\",UNIT[\"metre\",1],"
               "AUTHORITY[\"EPSG\",\"32750\"]]"),
        };
#undef NM
        int i;

        for (i = 0; i < 3; i++) {
            CHECK(gty_proj_from_wkt(&p, W[i]) == 0);
            CHECK(gty_proj_to_lonlat(&p, 1694038.0, 1816491.0, &lon, &lat)
                  == 0);
            CHECK(fabs(lon - (-106.068731452)) < 1e-7 && fabs(lat - 35.992243926) < 1e-7);
        }
    }

    /* Rubbish in, refusal out. */
    CHECK(gty_proj_from_proj4(&p, "", NULL) == -1);
    CHECK(gty_proj_from_proj4(&p, "not a proj string", NULL) == -1);
    CHECK(gty_proj_from_wkt(&p, "") == -1);
    CHECK(gty_proj_from_wkt(&p, "PROJCS[") == -1);
    CHECK(gty_proj_from_wkt(&p, NULL) == -1);
}

static void test_proj_format(void)
{
    char   s[64];
    double lon, lat;

    gty_proj_format_lonlat(s, sizeof s, 151.2093, -33.8688);
    CHECK(strcmp(s, "33.86880S 151.20930E") == 0);
    gty_proj_format_lonlat(s, sizeof s, -0.1278, 51.5074);
    CHECK(strcmp(s, "51.50740N 0.12780W") == 0);

    /* What it prints has to read back: the readout is meant to be copied. */
    gty_proj_format_lonlat(s, sizeof s, 151.2093, -33.8688);
    CHECK(gty_proj_parse_lonlat(s, &lon, &lat) == 0);
    CHECK(fabs(lon - 151.2093) < 1e-5 && fabs(lat - (-33.8688)) < 1e-5);

    /* Either order, either case, commas or spaces. */
    CHECK(gty_proj_parse_lonlat("147.3E 27.3S", &lon, &lat) == 0);
    CHECK(fabs(lon - 147.3) < 1e-9 && fabs(lat - (-27.3)) < 1e-9);
    CHECK(gty_proj_parse_lonlat("27.3s,147.3e", &lon, &lat) == 0);
    CHECK(fabs(lon - 147.3) < 1e-9 && fabs(lat - (-27.3)) < 1e-9);
    CHECK(gty_proj_parse_lonlat("  51.5N   0.13W ", &lon, &lat) == 0);
    CHECK(fabs(lon - (-0.13)) < 1e-9 && fabs(lat - 51.5) < 1e-9);

    /* A pair of plain numbers is the file's own coordinates and must never be
       taken for degrees; that distinction is what lets one command accept
       both. */
    CHECK(gty_proj_parse_lonlat("530000 6977500", &lon, &lat) == -1);
    CHECK(gty_proj_parse_lonlat("530000,6977500", &lon, &lat) == -1);
    CHECK(gty_proj_parse_lonlat("27.3S", &lon, &lat) == -1);   /* half of one */
    CHECK(gty_proj_parse_lonlat("27.3S 33.1S", &lon, &lat) == -1);
    CHECK(gty_proj_parse_lonlat("", &lon, &lat) == -1);
    CHECK(gty_proj_parse_lonlat(NULL, &lon, &lat) == -1);
    CHECK(gty_proj_parse_lonlat("north south", &lon, &lat) == -1);
    CHECK(gty_proj_parse_lonlat("95.0N 10.0E", &lon, &lat) == -1);  /* no such */
}

/* The same ground spelled two ways is one system.
 *
   A label is not a system.  data/vector/area1_flight_path.prj says
   PROJCS["WGS_1984_UTM_Zone_11N", ... AUTHORITY["EPSG",32611]] and the
   Geosoft grid of the same survey says "WGS 84 / UTM zone 11N".  Both are
   UTM 11N on WGS 84 and neither string contains the other, so a buffer
   that compared labels refused to draw a survey's flight lines over its
   own magnetics.

   Neither of those two strings can be parsed into a projection, which is
   the point and was the first attempt's mistake: the parameters live in
   the file -- GeoTIFF keys, the .prj's WKT, the binary doubles of a .gi --
   and the reader has already turned them into an gty_proj.  So this
   compares projections built the way the readers build them, and asserts
   the strings are *not* parseable, since that is what makes asking them
   the wrong question. */
static void test_two_spellings_one_system(void)
{
    gty_proj a, b;
    int     i;

    gty_test_group("two spellings of one system");

    /* Neither name is a description; only the file's parameters are. */
    CHECK(gty_proj_from_crs(&a, "WGS 84 / UTM zone 11N") != 0);
    CHECK(gty_proj_from_crs(&b, "WGS_1984_UTM_Zone_11N") != 0);

    /* UTM 11N on WGS 84, twice, under two names. */
    CHECK(gty_proj_set(&a, GTY_PROJ_TM, 6378137.0, 1.0 / 298.257223563,
                      -117.0, 0.0, 0.0, 0.0, 0.9996, 500000.0, 0.0,
                      "WGS 84 / UTM zone 11N") == 0);
    CHECK(gty_proj_set(&b, GTY_PROJ_TM, 6378137.0, 1.0 / 298.257223563,
                      -117.0, 0.0, 0.0, 0.0, 0.9996, 500000.0, 0.0,
                      "WGS_1984_UTM_Zone_11N") == 0);
    CHECK(gty_proj_same(&a, &b) == 1);
    CHECK(strcmp(a.name, b.name) != 0);   /* and they really are two names */

    /* Written to the millimeter in one file and the meter in another is
       the same meridian: these numbers arrive as decimal text from four
       kinds of file. */
    b.lon0 = -117.0 + 1e-11;
    CHECK(gty_proj_same(&a, &b) == 1);
    b.lon0 = -117.0;

    /* Every parameter, one at a time, by an amount a file could mean.  A
       comparison that ignored any one of them would let two systems that
       put a reading in different places pass for one. */
    {
        struct { const char *what; double *p; double by; } vary[] = {
            { "semi-major axis", &b.a,     1.0     },
            { "flattening",      &b.f,     1e-6    },
            { "central meridian",&b.lon0,  0.5     },
            { "origin latitude", &b.lat0,  0.5     },
            { "first parallel",  &b.lat1,  0.5     },
            { "second parallel", &b.lat2,  0.5     },
            { "scale factor",    &b.k0,    1e-4    },
            { "false easting",   &b.x0,    1.0     },
            { "false northing",  &b.y0,    1.0     },
        };

        for (i = 0; i < (int)(sizeof vary / sizeof vary[0]); i++) {
            double keep = *vary[i].p;

            *vary[i].p = keep + vary[i].by;
            if (gty_proj_same(&a, &b))
                printf("  %s ignored\n", vary[i].what);
            CHECK(gty_proj_same(&a, &b) == 0);
            *vary[i].p = keep;
        }
        CHECK(gty_proj_same(&a, &b) == 1);   /* all put back */
    }

    /* Units and axis direction are part of the system, not decoration: a
       grid in US survey feet and the same grid in meters put a reading in
       two different places, and a south-orientated Lo belt counts the
       other way.  Zero unit reads as one meter. */
    a.unit = 0.0; b.unit = 1.0;
    CHECK(gty_proj_same(&a, &b) == 1);
    b.unit = 1200.0 / 3937.0;
    CHECK(gty_proj_same(&a, &b) == 0);
    b.unit = 1.0;
    b.south_orientated = 1;
    CHECK(gty_proj_same(&a, &b) == 0);
    b.south_orientated = 0;
    CHECK(gty_proj_same(&a, &b) == 1);

    /* A different method is a different system however well the numbers
       line up, and a system nobody recognized is not the same as another
       nobody recognized -- "unknown" is not a system two files can share. */
    b.kind = GTY_PROJ_LCC;
    CHECK(gty_proj_same(&a, &b) == 0);
    a.kind = b.kind = GTY_PROJ_NONE;
    CHECK(gty_proj_same(&a, &b) == 0);
    CHECK(gty_proj_same(&a, NULL) == 0);
}

/* A name is taken for a code only when it is the registry's own name, whole.
 *
 * This is what --print crs hands to cs2cs for a file that names its system
 * in words, so a near miss must answer 0: a code that is nearly right is a
 * position on the wrong ground, said with a number's confidence. */
static void test_code_from_a_name(void)
{
    gty_proj p;

    gty_test_group("a code from a system's name");

    CHECK(gty_proj_epsg_from_name("WGS 84 / UTM zone 11N") == 32611);
    CHECK(gty_proj_epsg_from_name("WGS 84 / UTM zone 55S") == 32755);
    CHECK(gty_proj_epsg_from_name("WGS 84 / UTM zone 1N") == 32601);
    CHECK(gty_proj_epsg_from_name("WGS 84 / UTM zone 60S") == 32760);
    /* From the table, and the answer builds the system it names. */
    CHECK(gty_proj_epsg_from_name("NAD27 / UTM zone 11N") == 26711);
    CHECK(gty_proj_from_epsg(&p, 26711) == 0);
    CHECK(strcmp(p.name, "NAD27 / UTM zone 11N") == 0);

    /* Not a zone, not a hemisphere, and not the whole name. */
    CHECK(gty_proj_epsg_from_name("WGS 84 / UTM zone 61N") == 0);
    CHECK(gty_proj_epsg_from_name("WGS 84 / UTM zone 0N") == 0);
    CHECK(gty_proj_epsg_from_name("WGS 84 / UTM zone 11X") == 0);
    CHECK(gty_proj_epsg_from_name("WGS 84 / UTM zone 11N (ft)") == 0);
    CHECK(gty_proj_epsg_from_name("WGS 84 / UTM zone 11") == 0);
    CHECK(gty_proj_epsg_from_name("NAD27 / UTM zone 11") == 0);
    CHECK(gty_proj_epsg_from_name("NAD83 / *Lambert Conic Conformal (2SP)") == 0);
    CHECK(gty_proj_epsg_from_name("") == 0);
    CHECK(gty_proj_epsg_from_name(NULL) == 0);
}

void gty_tests_proj(void)
{
    test_code_from_a_name();
    test_two_spellings_one_system();
    gty_test_group("projections");
    test_proj_recognition();
    test_proj_against_proj();
    test_proj_round_trip();
    test_proj_from_description();
    test_proj_format();
}
