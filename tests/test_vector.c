/* test_vector.c -- points and lines, and the column guessing behind them.
 *
 * Two halves.  The first builds fixtures whose right answer is known by
 * construction -- a value that encodes where it is, so that a reader mixing up
 * two columns is caught by any reading rather than by the one that happens to
 * differ.  The second is the guessing, which is the part that can be subtly
 * wrong: every case here is a file shape that turned up while writing it, and
 * three of them were wrong at the time.
 */
#include "test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app/app.h"
#include "app/internal.h"
#include "data/raster.h"
#include "data/vector.h"
#include "platform/platform.h"
#include "geo/geo.h"
#include "render/render.h"
#include "ui/view.h"

#define VFILE "gty_test_vec.csv"

static int write_text(const char *path, const char *body)
{
    FILE *f = fopen(path, "wb");

    if (!f) return -1;
    fputs(body, f);
    fclose(f);
    return 0;
}

/* A file that is not a table is refused, and the refusal says what the file
   is rather than what the search for a table came back with.
 *
   The pass that finds the shape starts at two columns on purpose: a file
   whose commonest line has one field is not a one-column table, it is a
   wider table with a header block.  So when it finds nothing, both
   counters are still zero -- and reporting them as they stood described
   ak_10km.ast of the Alaska compilation, half a million readings one to a
   line, as "0 columns of 0 rows".  Refusing it is right, because one
   column cannot say where a reading is.  Calling it empty is not.

   Both halves are here: a real one-column file must say one column and its
   real length, and an empty one must still say nothing, or the fix would
   be a constant that happens to read well in one case. */
/* A column of "no reading" markers is not a column of coordinates.
 *
   data/ak97_grd/ak_10km.grd is a USGS gdcnv grid: a line of title, then
   Fortran-formatted numbers with .99999968E+38 wherever there is no
   reading.  Every column of it parses as a number, two were taken for x
   and y, and geotty opened it -- 1001x1001, ":info" saying "x=column 1
   y=column 2 (projected)", a pixel 1e+35 meters across and an extent
   running to 1e+38.  A picture, a status line and exit 0, with every
   number in it nonsense.  Refusing is worse than reading it and much
   better than that.

   The bound is not tuned.  A meter coordinate on this planet does not pass
   1e7 in any projection anybody uses, a geocentric one reaches 6.4e6, and
   a degree reaches 180; 1e12 is five orders clear of the largest and
   twenty-six clear of the sentinel.

   Three cases, and the third is the one that keeps the rule narrow: a
   *channel* full of markers is ordinary -- a survey with gaps in one
   instrument is still a survey -- so only the two columns picked as
   position are held to this. */
static void test_markers_are_not_coordinates(void)
{
    char       err[256] = {0};
    gty_raster *r;
    char      *body = gty_xmalloc(64 * 1024);
    char      *p;
    int        i;

    /* Forty stations along each of ten lines, the lines a hundred meters
       apart and the stations twenty-five.  Not an arithmetic progression:
       a column that climbs by one fixed step every row is a fiducial, and
       pick_xy excludes those by name-blind means -- the first version of
       this fixture was three such columns and was refused, correctly, for
       having no coordinates in it at all. */
#define XX(i) (500000.0 + ((i) % 40) * 25.3 + ((i) / 40) * 3.1)
#define YY(i) (6000000.0 + ((i) / 40) * 120.7 + ((i) % 40) * 0.9)

    char northing[32];
#define NORTHING(i) (snprintf(northing, sizeof northing, "%.3f", YY(i)),                      northing)

    gty_test_group("a marker column is not a coordinate column");

    /* Positions with the gdcnv sentinel in every seventh row. */
    p = body;
    for (i = 0; i < 400; i++) {
        if (i % 7 == 0)
            p += snprintf(p, 64 * 1024 - (size_t)(p - body),
                          "0.99999968E+38 0.99999968E+38 %.3f\n", i * 0.1);
        else
            p += snprintf(p, 64 * 1024 - (size_t)(p - body),
                          "%.3f %.3f %.3f\n",
                          XX(i), YY(i), i * 0.1);
    }
    if (write_text(VFILE, body) != 0) { CHECK(0); free(body); return; }
    r = gty_raster_open(VFILE, err, sizeof err);
    CHECK(r == NULL);
    if (r) gty_raster_close(r);
    else {
        if (!strstr(err, "not coordinates")) printf("  said: %s\n", err);
        CHECK(strstr(err, "not coordinates") != NULL);
        /* Which column and what is in it, because the file is readable by
           something and that is what lets somebody convert it. */
        CHECK(strstr(err, "1e+38") != NULL);
        CHECK(strstr(err, "column") != NULL);
    }

    /* The same table without the markers opens, so the refusal is about
       them and not about the shape of the file. */
    p = body;
    for (i = 0; i < 400; i++)
        p += snprintf(p, 64 * 1024 - (size_t)(p - body), "%.3f %.3f %.3f\n",
                      XX(i), YY(i), i * 0.1);
    if (write_text(VFILE, body) == 0) {
        err[0] = 0;
        r = gty_raster_open(VFILE, err, sizeof err);
        CHECK(r != NULL);
        if (r) gty_raster_close(r);
        else printf("  said: %s\n", err);
    }

    /* Markers in the northing alone.  Refused too, but by pick_xy rather
       than by the bound: a column that is mostly one enormous value stops
       looking like a coordinate before anything asks how large it is.  So
       what is asserted here is the refusal and not its wording -- and the
       bound's own northing half is unreachable through this door, which
       markers_not_coordinates.py records rather than pretends otherwise. */
    p = body;
    for (i = 0; i < 400; i++)
        p += snprintf(p, 64 * 1024 - (size_t)(p - body), "%.3f %s %.3f\n",
                      XX(i),
                      i % 7 == 0 ? "0.99999968E+38" : NORTHING(i),
                      i * 0.1);
    if (write_text(VFILE, body) == 0) {
        err[0] = 0;
        r = gty_raster_open(VFILE, err, sizeof err);
        CHECK(r == NULL);
        if (r) gty_raster_close(r);
    }

    /* And a channel full of markers is ordinary: an instrument with gaps
       in it is still a survey, and only the two columns picked as position
       are held to the bound. */
    p = body;
    for (i = 0; i < 400; i++)
        p += snprintf(p, 64 * 1024 - (size_t)(p - body), "%.3f %.3f %s\n",
                      XX(i), YY(i),
                      i % 7 == 0 ? "0.99999968E+38" : "12.5");
    if (write_text(VFILE, body) == 0) {
        err[0] = 0;
        r = gty_raster_open(VFILE, err, sizeof err);
        CHECK(r != NULL);
        if (r) gty_raster_close(r);
        else printf("  said: %s\n", err);
    }

    free(body);
    remove(VFILE);
#undef XX
#undef YY
}

static void test_not_a_table(void)
{
    char       err[256] = {0};
    gty_raster *r;
    char      *body = gty_xmalloc(64 * 1024);
    char      *p = body;
    int        i;

    gty_test_group("a file that is not a table");

    for (i = 0; i < 400; i++)
        p += snprintf(p, 64 * 1024 - (size_t)(p - body), "%.2f\n", 9999.0);
    if (write_text(VFILE, body) != 0) { CHECK(0); free(body); return; }
    r = gty_raster_open(VFILE, err, sizeof err);
    CHECK(r == NULL);
    if (r) { gty_raster_close(r); }
    else {
        if (!strstr(err, "1 column of 400 rows"))
            printf("  said: %s\n", err);
        CHECK(strstr(err, "1 column of 400 rows") != NULL);
    }

    /* Nothing in it at all still counts nothing, so the numbers above are
       the file's and not a constant. */
    if (write_text(VFILE, "# only a comment\n") == 0) {
        err[0] = 0;
        r = gty_raster_open(VFILE, err, sizeof err);
        CHECK(r == NULL);
        if (r) gty_raster_close(r);
        else if (strstr(err, "no table in it"))
            CHECK(strstr(err, "0 columns of 0 rows") != NULL);
    }
    gty_file_remove(VFILE);
    free(body);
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

/* ------------------------------------------------- the columns it picks */

/* Each case is one file, written from scratch, and the columns its numbers
   ought to identify.  `x` and `y` are zero-based column indices; `lines` is
   whether the file should come out as paths rather than loose readings. */
static void one_guess(const char *what, const char *body,
                      const char *want_x, const char *want_y, int want_lines,
                      int64_t want_pts)
{
    char       err[256] = {0};
    gty_raster *r;
    gty_vector *v;

    if (write_text(VFILE, body) != 0) { CHECK(0); return; }
    r = gty_raster_open(VFILE, err, sizeof err);
    if (!r) {
        printf("  %s: %s\n", what, err);
        CHECK(0);
        gty_file_remove(VFILE);
        return;
    }
    v = gty_raster_vector(r);
    CHECK(v != NULL);
    if (v) {
        /* The detail string is where the choice is reported to the user, so
           it is what is checked: a reader that picked the right columns and
           told nobody is only half of what was wanted. */
        if (!strstr(v->detail, want_x) || !strstr(v->detail, want_y))
            printf("  %s: %s (wanted x=%s y=%s)\n",
                   what, v->detail, want_x, want_y);
        CHECK(strstr(v->detail, want_x) != NULL);
        CHECK(strstr(v->detail, want_y) != NULL);
        CHECK(v->lines == want_lines);
        /* Every row, and no more than every row.  A comment read as data, a
           header read as data, or a short line counted twice all show up
           here and nowhere else -- the coordinates come out right either
           way, because one bad row among six hundred moves nothing. */
        if (v->npts != want_pts)
            printf("  %s: %lld readings, wanted %lld\n", what,
                   (long long)v->npts, (long long)want_pts);
        CHECK(v->npts == want_pts);
        /* And what it shows first is a measurement.  A station or record
           number is a column of the file and may be selected, but coloring
           a survey by its row index is a picture of nothing. */
        {
            int f = v->field;
            double lo = v->fmin[f], hi = v->fmax[f];
            CHECK(f >= 0 && f < v->nfields);
            /* A counter spans exactly one unit per reading; nothing measured
               does.  This is the property, not the name. */
            if (v->npts > 8 && hi - lo > 0.0)
                CHECK(fabs((hi - lo) - (double)(v->npts - 1)) > 1e-6);
        }
    }
    gty_raster_close(r);
    gty_file_remove(VFILE);
}

/* A north-south flight survey, written three ways.  The numbers are identical
   every time; only the header and the column order move. */
static void survey_body(char *out, size_t n, int with_header, int shuffled)
{
    size_t k = 0;
    int    li, s;

    if (with_header)
        k += (size_t)snprintf(out + k, n - k,
                              shuffled ? "MAG,TC,LINE,E,N\n"
                                       : "LINE,E,N,MAG,TC\n");
    for (li = 0; li < 12; li++) {
        for (s = 0; s < 40; s++) {
            double e = 500000.0 + li * 200.0;
            double nn = 6500000.0 + s * 25.0;
            double mag = 52000.0 + 3.0 * s + 7.0 * li;
            double tc = 40.0 + (s % 11);
            int    line = 10010 + li * 10;

            if (k + 80 >= n) return;
            if (shuffled)
                k += (size_t)snprintf(out + k, n - k, "%.2f,%.2f,%d,%.1f,%.1f\n",
                                      mag, tc, line, e, nn);
            else
                k += (size_t)snprintf(out + k, n - k, "%d,%.1f,%.1f,%.2f,%.2f\n",
                                      line, e, nn, mag, tc);
        }
    }
}

/* A column that says what it is beats one that merely behaves like it.
 *
 * The pair is chosen by occupancy -- how well two columns fill a grid --
 * which is a statement about units and needs no names, and that is what
 * makes it work on a file that has none.  It is not enough when the file
 * does have them.
 *
 * Measured on a real spectrometer log: 34 columns, 291,433 readings,
 * flown east-west.  The winner was `Lon` against `radon`.  Latitude loses
 * there for the reason the survey exists -- flying east-west it takes one
 * value per line, 259 in all, while a radon count is continuous and fills
 * the grid better -- so the file opened twenty degrees tall with EPSG:4326
 * stamped on it and a gas measurement for a northing.
 *
 * The fixture is that survey in miniature: latitude constant along each
 * line, longitude running, and a measurement that varies freely.
 */
static void test_named_columns_win(void)
{
    static char body[40000];
    char        err[256] = {0};
    gty_raster  *r;
    char       *p = body;
    int         line, i;

    gty_test_group("a named coordinate pair beats a better-filling one");

    p += snprintf(p, sizeof body, "Lon,Lat,radon,fid\n");
    for (line = 0; line < 12; line++)
        for (i = 0; i < 60; i++)
            p += snprintf(p, sizeof body - (size_t)(p - body),
                          "%.6f,%.6f,%.4f,%d\n",
                          -118.0 + i * 0.01,          /* runs along a line */
                          37.90 + line * 0.002,       /* one value per line */
                          /* free-running, so it fills the grid better than
                             a latitude that takes twelve values */
                          (double)((i * 37 + line * 11) % 200) * 0.1,
                          line * 60 + i);

    if (write_text(VFILE, body) != 0) { CHECK(0); return; }
    r = gty_raster_open(VFILE, err, sizeof err);
    if (!r) printf("  refused: %s\n", err);
    CHECK(r != NULL);
    if (r) {
        const gty_vector *v = gty_raster_vector(r);

        if (!strstr(v->detail, "x=Lon y=Lat"))
            printf("  chose %s\n", v->detail);
        CHECK(strstr(v->detail, "x=Lon y=Lat") != NULL);
        CHECK(strstr(v->detail, "radon") == NULL);
        /* And what landed in y is a latitude, not a gas: twelve lines two
           thousandths apart is 0.022 degrees tall, not twenty. */
        {
            double  ymin = v->y[0], ymax = v->y[0];
            int64_t k;

            for (k = 1; k < v->npts; k++) {
                if (v->y[k] < ymin) ymin = v->y[k];
                if (v->y[k] > ymax) ymax = v->y[k];
            }
            CHECK(ymin >= 37.89 && ymax <= 37.93);
        }
        gty_raster_close(r);
    }
    gty_file_remove(VFILE);
}

/* Three lines so straight that the northing has three values in all. */
static void straight(char *out, size_t size, const char *header)
{
    size_t n = (size_t)snprintf(out, size, "%s\n", header);
    int    k, i;

    for (k = 0; k < 3; k++)
        for (i = 0; i < 40; i++)
            n += (size_t)snprintf(out + n, size - n,
                "%d,%d,%d,%d\n",
                500000 + i * 10, 7000000 + k * 100, k + 1, (k + 1) * 100 + i);
}

static void test_a_letter_is_a_name(void)
{
    static char body[8192];
    size_t      n;
    int         i;

    gty_test_group("columns named for an axis, and flown dead straight");
    straight(body, sizeof body, "x,y,line,mag");
    one_guess("x and y", body, "x=x ", "y=y ", 1, 120);
    straight(body, sizeof body, "easting (m),northing (m),line,mag");
    one_guess("words with units", body, "x=easting (m)", "y=northing (m)", 1,
              120);
    /* Even steps, and four of them. */
    one_guess("a short traverse",
              "name,lon,lat,v\na,1.5,50.1,3\nb,1.6,50.2,9\nc,1.7,50.15,4\n"
              "d,1.8,50.3,8\n", "x=lon", "y=lat", 0, 4);
    /* A name that only begins as an axis does is still held to moving. */
    n = (size_t)snprintf(body, sizeof body, "north_ref,X,Y,mag\n");
    for (i = 0; i < 200; i++)
        n += (size_t)snprintf(body + n, sizeof body - n, "%d,%d,%d,%d\n",
                              1000 + i, 500000 + (i * 37) % 211 * 10,
                              6000000 + (i * 53) % 199 * 10, (i * i) % 97);
    one_guess("a counter called north_ref", body, "x=X", "y=Y", 0, 200);
    /* And a component called X loses to a longitude. */
    n = (size_t)snprintf(body, sizeof body, "X,Y,Lat,Lon\n");
    for (i = 0; i < 200; i++)
        n += (size_t)snprintf(body + n, sizeof body - n, "%d,%d,%.2f,%.4f\n",
                              (i * 37) % 211, (i * 53) % 199,
                              40.0 + (i / 50) * 0.5, -110.0 + (i % 50) * 0.013);
    one_guess("X beside Lon", body, "x=Lon", "y=Lat", 0, 200);
}

static void test_text_metadata(void)
{
    char        err[256] = { 0 };
    gty_raster *r;
    gty_vector *v;

    gty_test_group("text: what is not a number");
    CHECK(write_text(VFILE,
        "A survey of the hills\n"
        "# flown 2019\n"
        "# -----\n"
        "East,North,Tmi,Rock,U (ppm)\n"
        "[m],[m],nT,,\n"
        "500000.5,7000000.2,51000.1,granite,1\n"
        "500010.7,7000003.2,51001.4,\"gneiss, banded\",2\n"
        "500021.7,7000009.2,<0.5,schist,3\n"
        "500031.7,7000011.2,51003.5,,5\n") == 0);
    r = gty_raster_open(VFILE, err, sizeof err);
    CHECK(r != NULL);
    if (r) {
        v = gty_raster_vector(r);
        CHECK(v->npts == 4 && v->nfields == 2);
        is(told(r, "heading"), "A survey of the hills");
        is(told(r, "comment"), "flown 2019");
        CHECK(gty_meta_count(r->meta) == 4);
        is(told(r, "text fields"), "Rock");
        is(told(r, "not numbers in Tmi"), "1, the first \"<0.5\"");
        is(unit(r, 0), "nT");
        is(unit(r, 1), "ppm");
        is(said(v, 0), "Rock=granite");
        is(said(v, 1), "Rock=gneiss, banded");
        is(said(v, 3), "");
        gty_raster_close(r);
    } else printf("  %s\n", err);

    /* A header behind a comment, as GMT and numpy write one, and a sentence
       of as many words, which is not. */
    CHECK(write_text(VFILE, "# lon lat mag\n10 40 5\n12 43 6\n11 41 9\n")
          == 0);
    r = gty_raster_open(VFILE, err, sizeof err);
    CHECK(r != NULL);
    if (r) {
        CHECK(strstr(r->detail, "x=lon y=lat") != NULL);
        is(gty_raster_vector(r)->name[0], "mag");
        CHECK(gty_raster_vector(r)->npts == 3);
        gty_raster_close(r);
    }
    CHECK(write_text(VFILE, "# lon then value\n10 40 5\n12 43 6\n11 41 9\n")
          == 0);
    r = gty_raster_open(VFILE, err, sizeof err);
    CHECK(r != NULL);
    if (r) {
        CHECK(strncmp(gty_raster_vector(r)->name[0], "column", 6) == 0);
        gty_raster_close(r);
    }

    /* A word is a line's where the whole line has it. */
    {
        static char body[8192];
        size_t      n = (size_t)snprintf(body, sizeof body,
                                         "line,x,y,v,date,pilot\n");
        int         i;

        for (i = 0; i < 120; i++)
            n += (size_t)snprintf(body + n, sizeof body - n,
                                  "%d,%d,%d,%d,2019/01/%02d,%s\n", i / 40,
                                  500000 + i % 40 * 10, 7000000 + i / 40 * 100,
                                  i * i % 83, i / 40 + 1, i % 2 ? "a" : "b");
        CHECK(write_text(VFILE, body) == 0);
        r = gty_raster_open(VFILE, err, sizeof err);
        CHECK(r != NULL);
        if (r) {
            v = gty_raster_vector(r);
            CHECK(v->nfeat == 3);
            is(said(v, 0), "date=2019/01/01");
            is(said(v, 119), "date=2019/01/03");
            gty_raster_close(r);
        }
    }
    gty_file_remove(VFILE);
}

static void test_column_guessing(void)
{
    static char body[200000];

    gty_test_group("which columns hold the coordinates");

    /* The same survey, named, unnamed and reordered.  If the guessing were
       reading the header or counting from the left, exactly one of these
       three would pass -- which is the point of writing all three. */
    survey_body(body, sizeof body, 1, 0);
    one_guess("named, in order", body, "x=E", "y=N", 1, 480);

    survey_body(body, sizeof body, 1, 1);
    one_guess("named, shuffled", body, "x=E", "y=N", 1, 480);

    survey_body(body, sizeof body, 0, 1);
    one_guess("unnamed, shuffled", body, "x=column 4", "y=column 5", 1, 480);

    /* The easting is constant along a north-south line, and so is the line
       number: they change equally rarely, so nothing about how often a column
       changes can tell them apart.  What can is the shape of the block --
       7,800 m of easting against 8,000 m of northing, where the line numbers
       span 390 of nothing.  This was wrong at first and picked the line
       number as x, which draws the survey twenty times too narrow. */
    survey_body(body, sizeof body, 1, 0);
    one_guess("a line number is not an easting", body, "x=E", "y=N", 1, 480);

    /* Degrees, loose stations, and a station number that must not be taken
       for a coordinate: it climbs by exactly one every row, which correlates
       perfectly with position and is not a position. */
    {
        char  *p = body;
        size_t n = sizeof body;
        int    i;

        p += snprintf(p, n, "STN,LON,LAT,BOUGUER\n");
        for (i = 0; i < 900; i++)
            p += snprintf(p, n - (size_t)(p - body),
                          "%d,%.6f,%.6f,%.3f\n", i + 1,
                          115.0 + (i % 30) * 0.01,
                          -31.0 + (i / 30) * 0.01,
                          -120.0 + 0.5 * (i % 17));
        one_guess("degrees, and a counter that is not a coordinate",
                  body, "x=LON", "y=LAT", 0, 900);
    }

    /* A column that repeats is not a line number unless what it groups is
       shaped like a line.
     *
       pick_line_column looks only at the column: an integer holding one
       value for a run of readings and then another.  A survey year does
       that, and so does a batch or a job number -- and each groups readings
       scattered over the whole survey rather than strung out along it.

       Found on stillwater_gravity_stations.csv, 168 published gravity
       stations whose Year column holds 2013, 2014 and 2020.  geotty called them
       three flight lines, the readout said "line 2020", and the picture was
       a spider-web of segments joining every station surveyed in the same
       year right across the map: 22,475 lit pixels at 800x500, of which
       16,241 were those segments.

       A flight line is thin, measured about its own long axis so the answer
       does not depend on which way it was flown.  On 22103_spec_a1.csv,
       291,433 readings on 280 real lines, the widest line is 0.0029; those
       year-groups are 0.2086 at their thinnest.  Both shapes are here, so
       the check cannot pass by refusing every grouping or by accepting
       every one. */
    {
        char  *p = body;
        int    i;

        /* Scattered stations, three years, each year everywhere. */
        p += snprintf(p, sizeof body, "STN,YEAR,LON,LAT,CBA\n");
        for (i = 0; i < 300; i++)
            p += snprintf(p, sizeof body - (size_t)(p - body),
                          "%d,%d,%.6f,%.6f,%.3f\n", i + 1,
                          2013 + i / 100,
                          115.0 + ((i * 37) % 100) * 0.02,
                          -31.0 + ((i * 53) % 100) * 0.02,
                          -120.0 + 0.5 * (i % 17));
        one_guess("a year that groups the whole survey is not a line",
                  body, "x=LON", "y=LAT", 0, 300);
    }
    {
        char  *p = body;
        int    i;

        /* The same size and the same number of groups, flown in lines:
           twenty stations along each of fifteen north-south traverses. */
        p += snprintf(p, sizeof body, "LINE,LON,LAT,MAG\n");
        for (i = 0; i < 300; i++)
            p += snprintf(p, sizeof body - (size_t)(p - body),
                          "%d,%.6f,%.6f,%.3f\n",
                          1000 + (i / 20) * 10,
                          115.0 + (i / 20) * 0.1,
                          -31.0 + (i % 20) * 0.01,
                          52000.0 + (i % 13));
        one_guess("and a thin one is", body, "x=LON", "y=LAT", 1, 300);
    }

    {
        char  *p = body;
        int    i;

        /* And one in between, which is where the threshold has to sit.  A
           batch elongated three to one has a minor-to-major spread near a
           third -- above the tenth this asks for, below the half that would
           let it pass -- and the real case is exactly here: the stillwater
           year-groups are 0.2086 at their thinnest.  Without this the
           threshold could be anything from a tenth to a whole and the two
           fixtures above would not notice. */
        p += snprintf(p, sizeof body, "BATCH,LON,LAT,CBA\n");
        for (i = 0; i < 300; i++)
            p += snprintf(p, sizeof body - (size_t)(p - body),
                          "%d,%.6f,%.6f,%.3f\n", 7 + i / 100,
                          115.0 + ((i * 37) % 100) * 0.03,
                          -31.0 + ((i * 53) % 100) * 0.01,
                          -120.0 + 0.5 * (i % 17));
        one_guess("nor a batch three times as long as it is wide",
                  body, "x=LON", "y=LAT", 0, 300);
    }

    /* Latitude before longitude, which is how half the world writes a
       coordinate.  The pair is the same either way round; which of the two
       is x is a separate question, and the only thing that can answer it is
       that a latitude fits inside ninety and a longitude here does not.
       Written second so that neither ordering is the one the code happens to
       fall into. */
    {
        char  *p = body;
        int    i;

        p += snprintf(p, sizeof body, "LAT,LON,GRAV\n");
        for (i = 0; i < 900; i++)
            p += snprintf(p, sizeof body - (size_t)(p - body),
                          "%.6f,%.6f,%.3f\n",
                          -31.0 + (i / 30) * 0.01,
                          115.0 + (i % 30) * 0.01,
                          -120.0 + 0.5 * (i % 17));
        one_guess("latitude written first", body, "x=LON", "y=LAT", 0, 900);
    }

    /* Both inside ninety, where the numbers have nothing to say.
     *
       The case above works because a longitude of 115 cannot be a latitude.
       A survey less than ninety degrees from its own meridian has no such
       tell: southern Africa is 12E..33E and 35S..17S, and both columns fit
       inside ninety however they are labeled.  The file's order then stood
       and the country was drawn on its side -- 11.9N 35.0W, which is in the
       Atlantic.
     *
       The names are the only evidence left, and they are good evidence.
       Consulted here and nowhere else: which two columns are the
       coordinates is still decided without them, and a name that disagrees
       with a value past ninety still loses, because a header can be wrong
       and a range cannot.
     *
       These are the real numbers, from the Southern Africa gravity survey
       of 1986 -- 14,559 stations, latitude first, as it arrives. */
    {
        char  *p = body;
        int    i;

        p += snprintf(p, sizeof body, "latitude,longitude,elev_m,obs_grav\n");
        for (i = 0; i < 900; i++)
            p += snprintf(p, sizeof body - (size_t)(p - body),
                          "%.5f,%.5f,%.2f,%.2f\n",
                          -34.996 + (i / 30) * 0.58,
                          11.9083 + (i % 30) * 0.69,
                          -1038.0 + i * 4.0,
                          978131.0 + (i % 97) * 16.0);
        one_guess("both inside ninety, and named", body,
                  "x=longitude", "y=latitude", 0, 900);
        /* Named, so nothing was guessed, and the note must not appear.
           Without this the note could be unconditional and every check
           above would still pass. */
        one_guess("a named pair says nothing about guessing", body,
                  "(degrees)", "x=longitude", 0, 900);
    }

    /* The same numbers with the names taken away, which is what the same
       survey's fixed-width .ast file is.  Nothing can tell the two apart
       then -- both fit inside ninety and neither has a name -- so the file's
       order stands and the picture is transposed.  Written down as a limit
       rather than left to be discovered: it is the honest answer, and the
       remedy is a header. */
    {
        char  *p = body;
        int    i;

        p += snprintf(p, sizeof body, "%s", "");
        for (i = 0; i < 900; i++)
            p += snprintf(p, sizeof body - (size_t)(p - body),
                          "%.5f %.5f %.2f %.2f\n",
                          -34.996 + (i / 30) * 0.58,
                          11.9083 + (i % 30) * 0.69,
                          -1038.0 + i * 4.0,
                          978131.0 + (i % 97) * 16.0);
        one_guess("both inside ninety, unnamed: the order stands", body,
                  "x=column 1", "y=column 2", 0, 900);
        /* And it says so.  The transposed picture is as confident-looking
           as a correct one, and its own extent -- a Southern Africa
           gravity survey placed in the Atlantic off Morocco -- is the only
           thing that gives it away, to somebody who already knows where
           the survey is.  Nothing in the file can settle the order, so
           naming the doubt is the whole of what can be done, and it is
           checked here as tightly as the columns are: the named case two
           blocks up must stay silent, or this says "guessed" about every
           file and means nothing. */
        one_guess("and the guess is named as a guess", body,
                  "degrees, order guessed", "x=column 1", 0, 900);
    }

    /* Two channels that are both smooth functions of position fill very
       little of the plane they span, and must never beat the coordinates.
       Here the channels are the *first* two columns, so a reader falling
       back on column order gets this wrong. */
    {
        char  *p = body;
        int    i;

        p += snprintf(p, sizeof body, "TC,RADAR,E,N\n");
        for (i = 0; i < 800; i++)
            p += snprintf(p, sizeof body - (size_t)(p - body),
                          "%.3f,%.3f,%.1f,%.1f\n",
                          40.0 + 25.0 * sin(i / 37.0),
                          80.0 + 10.0 * cos(i / 51.0),
                          500000.0 + (i % 40) * 200.0,
                          6500000.0 + (i / 40) * 200.0);
        one_guess("channels do not beat coordinates", body, "x=E", "y=N", 0, 800);
    }

    /* Tab-separated, no header, and a comment block on the front. */
    {
        char  *p = body;
        int    i;

        p += snprintf(p, sizeof body,
                      "# survey 2019\n# processed 2020-01-01\n");
        for (i = 0; i < 600; i++)
            p += snprintf(p, sizeof body - (size_t)(p - body),
                          "%.1f\t%.1f\t%.2f\n",
                          400000.0 + (i % 25) * 100.0,
                          7100000.0 + (i / 25) * 100.0,
                          12.0 + (i % 9));
        one_guess("tabs, comments, no header", body,
                  "x=column 1", "y=column 2", 0, 600);
    }
}

/* -------------------------------------------------- what it then reports */

/* A value that says where it is, so that a reader which mixes two columns is
   caught by every reading rather than by a lucky one. */
static void test_values_and_readout(void)
{
    static char body[120000];
    char        err[256] = {0};
    gty_app_config cfg;
    gty_app      a;
    char       *p = body;
    int         i;

    gty_test_group("a survey reports the reading under the cursor");

    p += snprintf(p, sizeof body, "LINE,E,N,VAL\n");
    for (i = 0; i < 600; i++) {
        double e = 500000.0 + (i % 20) * 100.0;
        double nn = 6500000.0 + (i / 20) * 100.0;
        /* east*1000 + north, both as offsets in units of 100 m */
        double val = (i % 20) * 1000.0 + (i / 20);
        p += snprintf(p, sizeof body - (size_t)(p - body),
                      "%d,%.1f,%.1f,%.1f\n", 100 + i / 20, e, nn, val);
    }
    if (write_text(VFILE, body) != 0) { CHECK(0); return; }

    memset(&cfg, 0, sizeof cfg);
    cfg.path = VFILE;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  would not open: %s\n", err);
        CHECK(0);
        gty_file_remove(VFILE);
        return;
    }

    CHECK(gty_raster_vector(a.raster) != NULL);
    /* Three channels would be four columns minus the two coordinates and the
       line number: one, and it is the one that is not a counter. */
    CHECK(a.raster->nbands == 1);

    /* The range comes from the readings, not from a grid of NaN -- a vector
       dataset's read_tile answers nothing at all, so a range taken from the
       tiles would be empty and every reading would draw in one color. */
    CHECK(a.vmax > a.vmin);
    CHECK(a.vmin <= 0.0 && a.vmax >= 19000.0);

    /* It draws.  `have` is what the outline and the diff read, and a picture
       with nothing marked in it is a picture of nothing. */
    gty_image_resize(&a.img, a.view.w, a.view.h);
    gty_app_render(&a);
    {
        int    k, marked = 0;
        size_t n = (size_t)a.img.w * a.img.h;
        for (k = 0; k < (int)n; k++) if (a.img.have[k]) marked++;
        if (marked < 20) printf("  only %d pixels drawn\n", marked);
        CHECK(marked >= 20);
    }

    /* The readout answers from the nearest reading, and says "--" where there
       is none.  Put the probe on a known station: at the fitted scale the
       survey fills the window, so the corner reading is near the corner. */
    {
        gty_readout ro;
        double     rx, ry, sx, sy;
        gty_geotransform inv;

        CHECK(gty_gt_invert(&a.raster->gt, &inv) == 0);
        /* Station 0 is at the north-west corner: e offset 0, n offset 0,
           which the file puts at the *bottom* of the extent, so its value is
           0 and it is at (xmin, ymin). */
        gty_gt_apply(&inv, 500000.0, 6500000.0, &rx, &ry);
        gty_view_to_screen(&a.view, rx, ry, &sx, &sy);
        a.probe_from_mouse = 1;
        a.probe_sx = sx;
        a.probe_sy = sy;
        probe_readout(&a, 1, &ro);
        if (!ro.have_value) printf("  corner station: %s\n", ro.valtxt);
        CHECK(ro.have_value);
        CHECK_NEAR(ro.value, 0.0, 1e-6);

        /* And a station four columns east and three north. */
        gty_gt_apply(&inv, 500400.0, 6500300.0, &rx, &ry);
        gty_view_to_screen(&a.view, rx, ry, &sx, &sy);
        a.probe_sx = sx;
        a.probe_sy = sy;
        probe_readout(&a, 1, &ro);
        CHECK(ro.have_value);
        CHECK_NEAR(ro.value, 4003.0, 1e-6);

        /* Far outside the survey there is no reading, and the readout must
           say so rather than name the nearest one a screen away.  Between
           two lines is exactly where a grid would have invented a number. */
        a.probe_sx = -500.0;
        a.probe_sy = -500.0;
        probe_readout(&a, 1, &ro);
        CHECK(!ro.have_value);
        CHECK(strcmp(ro.valtxt, "--") == 0);
    }

    /* `a` stretches to what is on screen.  On a vector dataset there are no
       tiles to resample, so this went through a different path -- and before
       it existed the key was silently a no-op, which is the worst way for a
       key to be broken. */
    {
        double lo = a.vmin, hi = a.vmax;

        CHECK(gty_app_command(&a, "goto 500900 6502400") == 0);
        CHECK(gty_app_command(&a, "zoom 0.2") == 0);
        gty_app_render(&a);
        CHECK(gty_app_command(&a, "auto 0 100") == 0);
        if (a.vmin == lo && a.vmax == hi)
            printf("  auto changed nothing: %g..%g\n", a.vmin, a.vmax);
        CHECK(a.vmin != lo || a.vmax != hi);
        CHECK(a.vmax > a.vmin);
    }

    gty_app_close(&a);
    gty_file_remove(VFILE);
}

/* A spread must bend the points, not just the legend.  Before this test
   existed the spread table stopped at the raster path: on a line survey
   :spread log re-drew the color bar and left every point linear, so the
   legend disagreed with the picture it was explaining.  The bar is turned
   off so the only pixels compared are readings. */
static void test_vector_spread(void)
{
    static char body[20000];
    char        err[256] = {0};
    gty_app_config cfg;
    gty_app      a;
    char       *p = body;
    int         i, changed = 0;
    uint8_t    *before;
    size_t      n;

    gty_test_group("a spread bends the points, not just the legend");

    p += snprintf(p, sizeof body, "LINE,E,N,VAL\n");
    for (i = 0; i < 200; i++) {
        double e = 500000.0 + (i % 20) * 100.0;
        double nn = 6500000.0 + (i / 20) * 100.0;

        /* A ramp, so a bent spread recolors nearly every reading. */
        p += snprintf(p, sizeof body - (size_t)(p - body),
                      "%d,%.1f,%.1f,%d\n", 100 + i / 20, e, nn, i);
    }
    if (write_text(VFILE, body) != 0) { CHECK(0); return; }

    memset(&cfg, 0, sizeof cfg);
    cfg.path = VFILE;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  would not open: %s\n", err);
        CHECK(0);
        gty_file_remove(VFILE);
        return;
    }

    CHECK(gty_app_command(&a, "bar off") == 0);
    gty_image_resize(&a.img, a.view.w, a.view.h);
    gty_app_render(&a);
    n = (size_t)a.img.w * a.img.h;
    before = (uint8_t *)malloc(n * 3);
    if (!before) { CHECK(0); goto out; }
    memcpy(before, a.img.rgb, n * 3);

    CHECK(gty_app_command(&a, "spread log") == 0);
    gty_app_render(&a);
    for (i = 0; i < (int)n; i++)
        if (a.img.have[i] &&
            memcmp(before + (size_t)i * 3, a.img.rgb + (size_t)i * 3, 3))
            changed++;
    if (!changed) printf("  spread log changed no drawn pixel\n");
    CHECK(changed > 0);
    free(before);

out:
    gty_app_close(&a);
    gty_file_remove(VFILE);
}

/* A reading with no value is drawn in the nodata color, not colored as a
   value.  The distinction is the point of drawing the geometry -- "surveyed,
   nothing recorded" against "no survey here" -- and no fixture could see it
   before this one: the nodata color is black and so is gray's first entry,
   so a NaN pushed through the value mapping drew the same pixel.  Viridis
   starts far from black, which is what makes the wrong color visible. */
static void test_vector_nodata_reading(void)
{
    static char body[20000];
    char        err[256] = {0};
    gty_app_config cfg;
    gty_app      a;
    char       *p = body;
    int         i;

    gty_test_group("a reading with no value is drawn as nodata");

    p += snprintf(p, sizeof body, "LINE,E,N,VAL\n");
    for (i = 0; i < 200; i++) {
        double e = 500000.0 + (i % 20) * 100.0;
        double nn = 6500000.0 + (i / 20) * 100.0;

        /* The last station of the last line has no reading.  Last on
           purpose: a segment is drawn in the color of the station it
           arrives at, so any station with a successor has its pixel
           repainted in the successor's color, and only the final one
           keeps its own. */
        if (i == 199)
            p += snprintf(p, sizeof body - (size_t)(p - body),
                          "%d,%.1f,%.1f,\n", 100 + i / 20, e, nn);
        else
            p += snprintf(p, sizeof body - (size_t)(p - body),
                          "%d,%.1f,%.1f,%d\n", 100 + i / 20, e, nn, i);
    }
    if (write_text(VFILE, body) != 0) { CHECK(0); return; }

    memset(&cfg, 0, sizeof cfg);
    cfg.path = VFILE;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "viridis";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  would not open: %s\n", err);
        CHECK(0);
        gty_file_remove(VFILE);
        return;
    }

    CHECK(gty_app_command(&a, "bar off") == 0);
    gty_image_resize(&a.img, a.view.w, a.view.h);
    gty_app_render(&a);

    {
        gty_geotransform inv;
        double rx, ry, sx, sy;
        int    cx, cy;
        size_t at;

        CHECK(gty_gt_invert(&a.raster->gt, &inv) == 0);

        /* The unvalued station draws black -- the nodata color. */
        gty_gt_apply(&inv, 501900.0, 6500900.0, &rx, &ry);
        gty_view_to_screen(&a.view, rx, ry, &sx, &sy);
        cx = (int)floor(sx);
        cy = (int)floor(sy);
        CHECK(cx >= 0 && cx < a.img.w && cy >= 0 && cy < a.img.h);
        at = (size_t)cy * a.img.w + cx;
        /* have[] first, so black background cannot pass for a black mark. */
        CHECK(a.img.have[at] == 1);
        CHECK(a.img.rgb[at * 3 + 0] == 0 &&
              a.img.rgb[at * 3 + 1] == 0 &&
              a.img.rgb[at * 3 + 2] == 0);

        /* And a valued station does not, or this test would pass over a
           picture that failed to draw at all. */
        gty_gt_apply(&inv, 500000.0, 6500900.0, &rx, &ry);
        gty_view_to_screen(&a.view, rx, ry, &sx, &sy);
        cx = (int)floor(sx);
        cy = (int)floor(sy);
        CHECK(cx >= 0 && cx < a.img.w && cy >= 0 && cy < a.img.h);
        at = (size_t)cy * a.img.w + cx;
        CHECK(a.img.have[at] == 1);
        CHECK(a.img.rgb[at * 3 + 0] + a.img.rgb[at * 3 + 1] +
              a.img.rgb[at * 3 + 2] > 0);
    }

    gty_app_close(&a);
    gty_file_remove(VFILE);
}

/* A comment line whose fields are numbers must not become a station.  The
   guess tests cover comments that precede the table; this is the one in the
   middle of it, shaped exactly like a row, which only the row loop's own
   is_comment guard rejects -- mutating that guard away was caught by
   nothing until the twin files below existed. */
/* A table Excel wrote, and a column name in French.
 *
 * The detector rejected any byte above 0x7e as "not text at all".  Two
 * ordinary files fall foul of that.  The first is anything saved from
 * Excel as "CSV UTF-8", which begins ef bb bf -- three high bytes at the
 * very front, so the file was refused at byte zero with "not a raster this
 * program reads" and an offer of gdal_translate for a table that is
 * perfectly good.  The second is any column called Élévation, or a units
 * row with a degree sign in it: this program opens a file called
 * aéroporté_données.gty and would not read the same letters inside one.
 *
 * The replacement is not "let high bytes through".  A byte above ASCII is
 * accepted only as part of a well-formed UTF-8 sequence, which makes the
 * test against binary stronger than it was -- invalid UTF-8 is now a
 * refusal where before it was merely a high byte that happened to pass
 * the digit ratio.
 */
static void test_text_above_ascii(void)
{
    static char body[20000];
    char        err[256] = {0};
    gty_raster  *r;
    char       *p;
    int         i;

    gty_test_group("a byte-order mark and an accented column");

    /* The rows, shared by all three files below. */
    {
        static char rows[19000];
        char *q = rows;

        for (i = 0; i < 120; i++)
            q += snprintf(q, sizeof rows - (size_t)(q - rows),
                          "%.1f,%.1f,%d\n",
                          500000.0 + (i % 20) * 100.0,
                          6500000.0 + (i / 20) * 100.0, i);

        /* Excel's "CSV UTF-8": ef bb bf, then the header. */
        p = body;
        p += snprintf(p, sizeof body, "\xef\xbb\xbf" "E,N,VAL\n%s", rows);
        if (write_text(VFILE, body) != 0) { CHECK(0); return; }
        r = gty_raster_open(VFILE, err, sizeof err);
        if (!r) printf("  with a BOM: %s\n", err);
        CHECK(r != NULL);
        if (r) {
            CHECK(gty_raster_vector(r)->npts == 120);
            /* And the mark is not part of the first column's name.  It
               would be if it were dropped from the sniff and not from the
               parse, and :info would show x= followed by three bytes
               nobody typed. */
            CHECK(strstr(gty_raster_vector(r)->detail,
                         "\xef\xbb\xbf") == NULL);
            CHECK(strstr(gty_raster_vector(r)->detail, "x=E ") != NULL);
            gty_raster_close(r);
        }

        /* A column name with an accent in it, and no mark. */
        p = body;
        p += snprintf(p, sizeof body, "E,N,\xc3\x89l\xc3\xa9vation\n%s", rows);
        if (write_text(VFILE, body) != 0) { CHECK(0); return; }
        r = gty_raster_open(VFILE, err, sizeof err);
        if (!r) printf("  with an accent: %s\n", err);
        CHECK(r != NULL);
        if (r) {
            CHECK(gty_raster_vector(r)->npts == 120);
            gty_raster_close(r);
        }

        /* And what must still be refused: bytes that are above ASCII and
           are not UTF-8 at all.  ff is not a lead byte in any sequence. */
        p = body;
        p += snprintf(p, sizeof body, "E,N,\xff\xfeVAL\n%s", rows);
        if (write_text(VFILE, body) != 0) { CHECK(0); return; }
        r = gty_raster_open(VFILE, err, sizeof err);
        if (r) {
            printf("  invalid UTF-8 was accepted as a table\n");
            gty_raster_close(r);
        }
        CHECK(r == NULL);
    }

    gty_file_remove(VFILE);
}

static void test_comment_is_not_a_row(void)
{
    static char body[20000];
    static char body2[20400];
    char        err[256] = {0};
    gty_raster  *r, *r2;
    char       *p = body;
    int         i;
    int64_t     npts;

    gty_test_group("a comment shaped like a row is not a row");

    p += snprintf(p, sizeof body, "LINE,E,N,VAL\n");
    for (i = 0; i < 120; i++)
        p += snprintf(p, sizeof body - (size_t)(p - body),
                      "%d,%.1f,%.1f,%d\n", 100 + i / 20,
                      500000.0 + (i % 20) * 100.0,
                      6500000.0 + (i / 20) * 100.0, i);

    if (write_text(VFILE, body) != 0) { CHECK(0); return; }
    r = gty_raster_open(VFILE, err, sizeof err);
    CHECK(r != NULL);
    if (!r) { gty_file_remove(VFILE); return; }
    npts = gty_raster_vector(r)->npts;
    CHECK(npts == 120);

    /* The same table with a comment dropped into the middle of it, its
       coordinates far outside the survey so that reading it as a station
       would move the extent as well as the count.  Mid-table on purpose:
       a comment before the header is rejected while the delimiter is
       being guessed, and only the row loop's own guard sees this one. */
    p = body2;
    p += snprintf(p, sizeof body2, "LINE,E,N,VAL\n");
    for (i = 0; i < 120; i++) {
        if (i == 60)
            p += snprintf(p, sizeof body2 - (size_t)(p - body2),
                          "# flagged,999000.0,9999000.0,777\n");
        p += snprintf(p, sizeof body2 - (size_t)(p - body2),
                      "%d,%.1f,%.1f,%d\n", 100 + i / 20,
                      500000.0 + (i % 20) * 100.0,
                      6500000.0 + (i / 20) * 100.0, i);
    }
    if (write_text(VFILE, body2) != 0) { CHECK(0); gty_raster_close(r); return; }
    r2 = gty_raster_open(VFILE, err, sizeof err);
    CHECK(r2 != NULL);
    if (r2) {
        CHECK(gty_raster_vector(r2)->npts == npts);
        CHECK(r2->width == r->width && r2->height == r->height);
        gty_raster_close(r2);
    }
    gty_raster_close(r);
    gty_file_remove(VFILE);
}

/* ----------------------------------------------------------- shapefiles */

#define SHPFILE "gty_test.shp"
#define DBFFILE "gty_test.dbf"
#define PRJFILE "gty_test.prj"

static void put_be32(uint8_t *p, int32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}

static void put_le32(uint8_t *p, int32_t v)
{
    p[0] = (uint8_t)v;         p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void put_led(uint8_t *p, double d)
{
    uint64_t u;
    int      i;

    memcpy(&u, &d, sizeof u);
    for (i = 0; i < 8; i++) p[i] = (uint8_t)(u >> (8 * i));
}

/* Two polylines of three points each, and a .dbf with two numeric fields.
 *
 * Written by hand rather than by tools/mkshp.py, because a test that needs a
 * generator to have been run is a test that quietly does not run.  Two fields
 * on purpose: with one, every field offset in the record is zero and the
 * arithmetic that finds the second is never exercised. */
static int write_shapefile(void)
{
    uint8_t buf[512];
    uint8_t dbf[512];
    FILE   *f;
    int     at, r, k, hlen, rlen;
    static const double XS[2][3] = { { 100.0, 110.0, 120.0 },
                                     { 100.0, 110.0, 120.0 } };
    static const double YS[2][3] = { { 200.0, 210.0, 220.0 },
                                     { 300.0, 310.0, 320.0 } };

    memset(buf, 0, sizeof buf);
    put_be32(buf, 9994);
    put_le32(buf + 28, 1000);
    put_le32(buf + 32, 3);                    /* PolyLine */
    put_led(buf + 36, 100.0);                 /* xmin ymin xmax ymax */
    put_led(buf + 44, 200.0);
    put_led(buf + 52, 120.0);
    put_led(buf + 60, 320.0);

    at = 100;
    for (r = 0; r < 2; r++) {
        int body = at + 8;
        int len  = 4 + 32 + 8 + 4 + 3 * 16;   /* type, box, counts, part, pts */

        put_be32(buf + at, r + 1);
        put_be32(buf + at + 4, len / 2);
        put_le32(buf + body, 3);
        put_led(buf + body + 4, XS[r][0]);
        put_led(buf + body + 12, YS[r][0]);
        put_led(buf + body + 20, XS[r][2]);
        put_led(buf + body + 28, YS[r][2]);
        put_le32(buf + body + 36, 1);         /* one part */
        put_le32(buf + body + 40, 3);         /* three points */
        put_le32(buf + body + 44, 0);         /* it starts at index 0 */
        for (k = 0; k < 3; k++) {
            put_led(buf + body + 48 + 16 * k, XS[r][k]);
            put_led(buf + body + 56 + 16 * k, YS[r][k]);
        }
        at = body + len;
    }
    put_be32(buf + 24, at / 2);               /* file length in 16-bit words */

    f = fopen(SHPFILE, "wb");
    if (!f) return -1;
    fwrite(buf, 1, (size_t)at, f);
    fclose(f);

    /* dBASE III: a 32-byte header, a 32-byte descriptor per field, 0x0d, then
       the records, each led by a deletion flag. */
    memset(dbf, ' ', sizeof dbf);
    memset(dbf, 0, 32);
    hlen = 32 + 2 * 32 + 1;
    rlen = 1 + 2 * 10;
    dbf[0] = 3;
    put_le32(dbf + 4, 2);                     /* two records */
    dbf[8] = (uint8_t)hlen; dbf[9] = (uint8_t)(hlen >> 8);
    dbf[10] = (uint8_t)rlen; dbf[11] = (uint8_t)(rlen >> 8);
    memset(dbf + 32, 0, 64);
    memcpy(dbf + 32, "LINE", 4);
    dbf[32 + 11] = 'N';
    dbf[32 + 16] = 10;
    memcpy(dbf + 64, "HEIGHT", 6);
    dbf[64 + 11] = 'N';
    dbf[64 + 16] = 10;
    dbf[96] = 0x0d;
    memcpy(dbf + hlen,            " ", 1);
    memcpy(dbf + hlen + 1,        "     10010", 10);
    memcpy(dbf + hlen + 11,       "        80", 10);
    memcpy(dbf + hlen + rlen,     " ", 1);
    memcpy(dbf + hlen + rlen + 1, "     10020", 10);
    memcpy(dbf + hlen + rlen + 11, "        95", 10);

    f = fopen(DBFFILE, "wb");
    if (!f) return -1;
    fwrite(dbf, 1, (size_t)(hlen + 2 * rlen), f);
    fclose(f);
    return 0;
}

/* A shapefile shorter than its header says.
 *
 * The header carries the file's length in sixteen-bit words and nothing
 * compared it with the file, so a transfer that stopped early opened as a
 * smaller survey: fewer lines, no word about why, and the shapes past the
 * cut simply absent.  That looks exactly like a survey that stopped
 * early, which is the reader's failure wearing the data's clothes -- the
 * same fault the Geosoft reader had for a block that would not decode.
 *
 * Said rather than refused: the shapes before the cut are real and worth
 * looking at, and what is wrong is the silence rather than the drawing.
 */
static void test_a_shapefile_cut_short(void)
{
    gty_raster *r;
    char       err[256] = {0};
    long       whole;

    gty_test_group("a shapefile cut short says so");

    if (write_shapefile() != 0) { CHECK(0); return; }

    /* Intact first: a note that is always there says nothing, so its
       absence is as much of a check as its presence. */
    r = gty_raster_open(SHPFILE, err, sizeof err);
    CHECK(r != NULL);
    if (!r) { gty_file_remove(SHPFILE); gty_file_remove(DBFFILE); return; }
    CHECK(strstr(r->detail, "truncated") == NULL);
    gty_raster_close(r);

    /* Then the same file with its tail cut off.  The header is left
       alone, so it still declares the whole length -- which is what a
       stopped copy leaves behind, and the only thing that makes the loss
       detectable at all. */
    {
        FILE   *f = fopen(SHPFILE, "rb");
        uint8_t buf[4096];
        size_t  n;

        CHECK(f != NULL);
        if (!f) return;
        n = fread(buf, 1, sizeof buf, f);
        whole = (long)n;
        fclose(f);
        CHECK(whole > 120);
        f = fopen(SHPFILE, "wb");
        CHECK(f != NULL);
        if (!f) return;
        /* Sixty bytes off the end: enough to lose the last shape and
           not so much that nothing is left, which would be a different
           refusal and would test that instead. */
        fwrite(buf, 1, (size_t)(whole - 60), f);
        fclose(f);
    }

    r = gty_raster_open(SHPFILE, err, sizeof err);
    /* Opened, not refused: half a survey is still a survey. */
    CHECK(r != NULL);
    if (r) {
        CHECK(strstr(r->detail, "truncated") != NULL);
        /* Both numbers, so a reader can see how much is gone rather than
           only that something is. */
        CHECK(strstr(r->detail, " of ") != NULL);
        gty_raster_close(r);
    }

    gty_file_remove(SHPFILE);
    gty_file_remove(DBFFILE);
}

/* And the table beside it, cut short on its own.
 *
 * Worse than a short .shp, because nothing in :info differed at all: the
 * geometry is whole, so the counts are right, and every attribute past
 * the cut reads as no value.  What moves is the color range -- measured
 * on a twelve-line flight, [10010, 10120] became [10010, 10050] -- and a
 * range is the last thing a reader would think to distrust.
 */
static void test_a_dbf_cut_short(void)
{
    gty_raster *r;
    char       err[256] = {0};

    gty_test_group("a table cut short says so");

    if (write_shapefile() != 0) { CHECK(0); return; }
    r = gty_raster_open(SHPFILE, err, sizeof err);
    CHECK(r != NULL);
    if (!r) { gty_file_remove(SHPFILE); gty_file_remove(DBFFILE); return; }
    CHECK(strstr(r->detail, "table is short") == NULL);
    gty_raster_close(r);

    /* The geometry untouched, the table cut: its header still counts the
       records it had, which is what makes the loss visible. */
    {
        FILE   *f = fopen(DBFFILE, "rb");
        uint8_t buf[4096];
        size_t  n;

        CHECK(f != NULL);
        if (!f) return;
        n = fread(buf, 1, sizeof buf, f);
        fclose(f);
        CHECK(n > 40);
        f = fopen(DBFFILE, "wb");
        CHECK(f != NULL);
        if (!f) return;
        fwrite(buf, 1, n - 20, f);
        fclose(f);
    }

    r = gty_raster_open(SHPFILE, err, sizeof err);
    CHECK(r != NULL);
    if (r) {
        CHECK(strstr(r->detail, "table is short") != NULL);
        gty_raster_close(r);
    }
    gty_file_remove(SHPFILE);
    gty_file_remove(DBFFILE);
}

static void test_shapefile(void)
{
    char       err[256] = {0};
    gty_raster *r;
    gty_vector *v;

    gty_test_group("a shapefile of flight lines");

    if (write_shapefile() != 0) { CHECK(0); return; }
    r = gty_raster_open(SHPFILE, err, sizeof err);
    if (!r) {
        printf("  %s\n", err);
        CHECK(0);
        gty_file_remove(SHPFILE);
        gty_file_remove(DBFFILE);
        return;
    }
    v = gty_raster_vector(r);
    CHECK(v != NULL);
    if (!v) { gty_raster_close(r); return; }

    CHECK(v->npts == 6);
    CHECK(v->nfeat == 2);
    CHECK(v->lines == 1);            /* polylines are paths, not dots */
    CHECK(r->nbands == 2);           /* the .dbf's numeric fields are bands */
    CHECK(strcmp(v->name[0], "LINE") == 0);
    CHECK(strcmp(v->name[1], "HEIGHT") == 0);

    /* The geometry, in the file's own order.  Checked point by point rather
       than by the extent, because an extent is right whichever way round the
       two coordinates of a point were read. */
    CHECK_NEAR(v->x[0], 100.0, 1e-9);
    CHECK_NEAR(v->y[0], 200.0, 1e-9);
    CHECK_NEAR(v->x[2], 120.0, 1e-9);
    CHECK_NEAR(v->y[2], 220.0, 1e-9);
    CHECK_NEAR(v->x[3], 100.0, 1e-9);
    CHECK_NEAR(v->y[3], 300.0, 1e-9);
    CHECK_NEAR(v->extent.xmin, 100.0, 1e-9);
    CHECK_NEAR(v->extent.ymax, 320.0, 1e-9);

    /* A shape's attributes belong to every point of it -- that is what makes
       a line-number field color a whole line. */
    CHECK_NEAR(gty_vector_value(v, 0, 0), 10010.0, 1e-6);
    CHECK_NEAR(gty_vector_value(v, 0, 2), 10010.0, 1e-6);
    CHECK_NEAR(gty_vector_value(v, 0, 3), 10020.0, 1e-6);
    /* The second field, which is where a wrong record offset shows up: with
       one field the offset is zero and any arithmetic passes. */
    CHECK_NEAR(gty_vector_value(v, 1, 0), 80.0, 1e-6);
    CHECK_NEAR(gty_vector_value(v, 1, 5), 95.0, 1e-6);

    /* Selecting a field moves the range with it, the way a band change does
       on a grid -- otherwise the second channel is drawn through the first
       one's ramp and reads as flat. */
    CHECK(gty_raster_select_band(r, 1) == 0);
    CHECK_NEAR(r->vmin, 80.0, 1e-6);
    CHECK_NEAR(r->vmax, 95.0, 1e-6);
    CHECK(gty_raster_select_band(r, 2) != 0);

    gty_raster_close(r);
    gty_file_remove(SHPFILE);
    gty_file_remove(DBFFILE);

    /* Without the .dbf it still opens: the geometry is the required half. */
    if (write_shapefile() == 0) {
        gty_file_remove(DBFFILE);
        err[0] = 0;
        r = gty_raster_open(SHPFILE, err, sizeof err);
        if (!r) printf("  no .dbf: %s\n", err);
        CHECK(r != NULL);
        if (r) {
            CHECK(gty_raster_vector(r) != NULL);
            CHECK(r->nbands == 1);
            gty_raster_close(r);
        }
        gty_file_remove(SHPFILE);
    }
}

/* --------------------------------------------------------- what it refuses */

/* A record may declare two billion points in a file of two hundred bytes.
   The first pass used to count the declaration, ask the allocator for
   gigabytes, and die -- a crash any hostile file could produce.  Points
   that are not in the file are not counted, so this opens as what it is:
   a shapefile with nothing in it, refused with words. */
#define CPGFILE "gty_test.cpg"

/* A table of the given fields, two records of them written out in full. */
static void write_dbf(const char *names, const char *types, const int *len,
                      int driver, const char *rows)
{
    uint8_t h[32 + 60 * 32 + 1];
    int     n = (int)strlen(types), i, rlen = 1, hlen = 32 + 32 * n + 1;
    FILE   *f = fopen(DBFFILE, "wb");

    memset(h, 0, sizeof h);
    h[0] = 3; h[1] = 119; h[2] = 7; h[3] = 4; h[29] = (uint8_t)driver;
    put_le32(h + 4, 2);
    for (i = 0; i < n; i++) {
        size_t k = strcspn(names, ",");

        memcpy(h + 32 + 32 * i, names, k);
        names += k + (names[k] == ',');
        h[32 + 32 * i + 11] = (uint8_t)types[i];
        h[32 + 32 * i + 16] = (uint8_t)len[i];
        rlen += len[i];
    }
    h[8] = (uint8_t)hlen;   h[9] = (uint8_t)(hlen >> 8);
    h[10] = (uint8_t)rlen;  h[11] = (uint8_t)(rlen >> 8);
    h[hlen - 1] = 0x0d;
    CHECK(f != NULL);
    if (!f) return;
    fwrite(h, 1, (size_t)hlen, f);
    fwrite(rows, 1, (size_t)(2 * rlen), f);
    fclose(f);
}

static void test_dbf_words(void)
{
    static const int LEN[] = { 6, 8, 1, 4, 10, 4 };
    static const char ROWS[] =
        " Andr\xe9 20190704T 1.50000000012 Ann"
        " abcde\xc3        ? 2.50000000013    ";
    static const char SOUND[] =
        " Andr\xc3\xa9""20190704T 1.50000000012 Ann"
        " abcde\xc3""00000000F 2.50000000013    ";
    static const struct { int driver; const char *cpg, *a, *b, *said; } E[] = {
        { 0x57, NULL, "Andr\xc3\xa9", "abcde\xc3\x83",
          "Windows-1252, from the .dbf header" },
        { 0, "ISO-8859-1\r\n", "Andr\xc3\xa9", "abcde\xc3\x83",
          "ISO-8859-1, from the .cpg" },
        { 0, NULL, "Andr\xc3\xa9", "abcde",
          "not given; read as UTF-8, or Windows-1252 where it is not" },
        { 0x57, "UTF-8", "Andr\xc3\xa9", "abcde", "UTF-8, from the .cpg" },
        { 0, "cp932", "Andr?", "abcde?",
          "cp932, from the .cpg; letters above ASCII shown as ?" },
        { 0x65, NULL, "Andr?", "abcde?", "code page 0x65 of the .dbf header; "
          "letters above ASCII shown as ?" }
    };
    char        err[256], want[200];
    gty_raster *r;
    gty_vector *v;
    int         i;

    gty_test_group("a shapefile's words");
    for (i = 0; i < 6; i++) {
        CHECK(write_shapefile() == 0);
        write_dbf("ROCK,FLOWN,OK,V,MEMO,NAME", "CDLNMC", LEN, E[i].driver,
                  ROWS);
        gty_file_remove(CPGFILE);
        if (E[i].cpg) CHECK(write_text(CPGFILE, E[i].cpg) == 0);
        r = gty_raster_open(SHPFILE, err, sizeof err);
        CHECK(r != NULL);
        if (!r) continue;
        v = gty_raster_vector(r);
        CHECK(v->nfields == 1 && gty_vector_value(v, 0, 5) == 2.5f);
        snprintf(want, sizeof want, "NAME=Ann  ROCK=%s  FLOWN=2019-07-04  OK=T",
                 E[i].a);
        is(said(v, 2), want);
        snprintf(want, sizeof want, "ROCK=%s", E[i].b);
        is(said(v, 3), want);
        is(told(r, "text encoding"), E[i].said);
        if (!i) {
            is(told(r, "table last updated"), "2019-07-04");
            is(told(r, "text fields"), "ROCK, FLOWN, OK, NAME");
            is(told(r, "fields kept in another file and not read"), "MEMO");
            is(told(r, "shape type"), "PolyLine");
        }
        gty_raster_close(r);
    }

    /* UTF-8 with nothing to say so, and a date of noughts. */
    gty_file_remove(CPGFILE);
    write_dbf("ROCK,FLOWN,OK,V,MEMO,NAME", "CDLNMC", LEN, 0, SOUND);
    r = gty_raster_open(SHPFILE, err, sizeof err);
    CHECK(r != NULL);
    if (r) {
        v = gty_raster_vector(r);
        is(said(v, 0), "NAME=Ann  ROCK=Andr\xc3\xa9  FLOWN=2019-07-04  OK=T");
        is(said(v, 5), "ROCK=abcde  OK=F");
        gty_raster_close(r);
    }

    /* Fifty numbers: two past the channels there are. */
    {
        char names[400] = "", types[51] = "", rows[400] = "";
        int  len[50], n = 0;

        for (i = 0; i < 50; i++) {
            len[i] = 2;
            types[i] = 'N';
            n += snprintf(names + n, sizeof names - (size_t)n, "%sF%d",
                          i ? "," : "", i);
        }
        for (n = 0; n < 2; n++)
            for (strcat(rows, " "), i = 0; i < 50; i++)
                snprintf(rows + strlen(rows), 4, "%2d", i + n);
        write_dbf(names, types, len, 0, rows);
        r = gty_raster_open(SHPFILE, err, sizeof err);
        CHECK(r != NULL);
        if (r) {
            v = gty_raster_vector(r);
            CHECK(v->nfields == 48);
            is(said(v, 0), "F48=48  F49=49");
            is(said(v, 3), "F48=49  F49=50");
            is(told(r, "numbers past the first 48 fields"), "F48, F49");
            is(told(r, "text fields"), "");
            gty_raster_close(r);
        }
    }
    gty_file_remove(SHPFILE);
    gty_file_remove(DBFFILE);
}

static void test_shapefile_hostile_counts(void)
{
    uint8_t    buf[256];
    FILE      *f;
    int        at, body, len;
    gty_raster *r;
    char       err[256] = {0};

    gty_test_group("a shapefile that lies about its size");

    memset(buf, 0, sizeof buf);
    put_be32(buf, 9994);
    put_le32(buf + 28, 1000);
    put_le32(buf + 32, 3);                    /* PolyLine */
    put_led(buf + 36, 0.0);  put_led(buf + 44, 0.0);
    put_led(buf + 52, 1.0);  put_led(buf + 60, 1.0);

    at = 100;
    body = at + 8;
    len = 4 + 32 + 4 + 4 + 4;         /* type, box, counts, one part index */
    put_be32(buf + at, 1);
    put_be32(buf + at + 4, len / 2);
    put_le32(buf + body, 3);
    put_le32(buf + body + 36, 1);             /* one part            */
    put_le32(buf + body + 40, 2000000000);    /* two billion points  */
    put_le32(buf + body + 44, 0);
    at = body + len;
    put_be32(buf + 24, at / 2);

    f = fopen(SHPFILE, "wb");
    if (!f) { CHECK(0); return; }
    fwrite(buf, 1, (size_t)at, f);
    fclose(f);

    r = gty_raster_open(SHPFILE, err, sizeof err);
    if (r) { printf("  it opened\n"); gty_raster_close(r); }
    CHECK(r == NULL);
    if (!strstr(err, "no points"))
        printf("  it said: %s\n", err);
    CHECK(strstr(err, "no points") != NULL);
    gty_file_remove(SHPFILE);
}

/* A .prj with heights in it: the code at the end of one is the heights' own,
   and the shapefile was named after it. */
static void test_a_prj_with_heights(void)
{
    static const char *const PRJ =
        "COMPD_CS[\"both\",PROJCS[\"UTM 13\",GEOGCS[\"g\",DATUM[\"d\","
        "SPHEROID[\"s\",6378137,298.257222101]],UNIT[\"degree\","
        "0.0174532925199433],AUTHORITY[\"EPSG\",\"4269\"]],PROJECTION["
        "\"Transverse_Mercator\"],PARAMETER[\"central_meridian\",-105],"
        "PARAMETER[\"scale_factor\",0.9996],PARAMETER[\"false_easting\","
        "500000],UNIT[\"metre\",1]%s],VERT_CS[\"NAVD88\",UNIT[\"foot\","
        "0.3048],AUTHORITY[\"EPSG\",\"5703\"]]]";
    static const char *const OWN[] = { ",AUTHORITY[\"EPSG\",\"26913\"]", "" };
    char wkt[1024], err[256] = {0};
    int  k;

    gty_test_group("a shapefile whose .prj has heights in it");
    for (k = 0; k < 2; k++) {
        gty_raster *r;

        if (write_shapefile() != 0) { CHECK(0); return; }
        snprintf(wkt, sizeof wkt, PRJ, OWN[k]);
        CHECK(write_text(PRJFILE, wkt) == 0);
        r = gty_raster_open(SHPFILE, err, sizeof err);
        CHECK(r != NULL);
        if (r) {
            const gty_vector *v = gty_raster_vector(r);

            CHECK(strcmp(v->crs, k ? "UTM 13" : "EPSG:26913") == 0);
            CHECK(v->has_proj && v->proj.kind == GTY_PROJ_TM);
            CHECK(v->proj.x0 == 500000);
            gty_raster_close(r);
        }
    }
    gty_file_remove(SHPFILE);
    gty_file_remove(DBFFILE);
    gty_file_remove(PRJFILE);
}

/* One pin saved out of Google Earth is a file people have.  It has no extent
   to fit, so the window is made around it. */
static void test_one_place(void)
{
    static const char *const KML =
        "<?xml version=\"1.0\"?><kml><Placemark><name>a</name><Point>"
        "<coordinates>-122.5,37.25,0</coordinates></Point></Placemark></kml>";
    static const char *const JSON =
        "{\"type\":\"Feature\",\"crs\":{\"type\":\"name\",\"properties\":{"
        "\"name\":\"EPSG:32610\"}},\"properties\":{\"v\":7},\"geometry\":{"
        "\"type\":\"Point\",\"coordinates\":[500000,4100000]}}";
    int k;

    gty_test_group("a file with one place in it");
    for (k = 0; k < 2; k++) {
        const char *path = k ? "gty_one.geojson" : "gty_one.kml";
        double      x = k ? 500000 : -122.5, y = k ? 4100000 : 37.25;
        double      cell = k ? 1.0 : 1e-5;
        char        err[256] = {0};
        gty_raster *r;

        if (write_text(path, k ? JSON : KML) != 0) { CHECK(0); continue; }
        r = gty_raster_open(path, err, sizeof err);
        CHECK(r != NULL);
        if (r) {
            CHECK(gty_raster_vector(r)->npts == 1);
            CHECK(r->width == 101 && r->height == 101);
            CHECK_NEAR(r->gt.a[1], cell, cell * 1e-9);
            CHECK_NEAR(r->gt.a[0] + 50.5 * r->gt.a[1], x, cell * 1e-3);
            CHECK_NEAR(r->gt.a[3] + 50.5 * r->gt.a[5], y, cell * 1e-3);
            gty_raster_close(r);
        } else printf("  %s\n", err);
        gty_file_remove(path);
    }
}

static void test_vector_refusals(void)
{
    char       err[256] = {0};
    gty_raster *r;

    gty_test_group("text that is not a survey");

    /* Every reading at one place.  The reason given is that no two columns
       look like coordinates, and that is the right one: a column with no
       range in it is not a coordinate, so the pair is never formed.  Where
       the geometry is not chosen by looking at it one place is a pin, and
       opens: see test_one_place. */
    if (write_text(VFILE, "X,Y,V\n1,1,5\n1,1,6\n1,1,7\n1,1,8\n") == 0) {
        err[0] = 0;
        r = gty_raster_open(VFILE, err, sizeof err);
        CHECK(r == NULL);
        if (!strstr(err, "look like coordinates")) printf("  %s\n", err);
        CHECK(strstr(err, "look like coordinates") != NULL);
        gty_file_remove(VFILE);
    } else CHECK(0);

    /* One column is not a table. */
    if (write_text(VFILE, "5\n6\n7\n8\n9\n10\n11\n12\n") == 0) {
        err[0] = 0;
        r = gty_raster_open(VFILE, err, sizeof err);
        CHECK(r == NULL);
        CHECK(err[0] != 0);
        gty_file_remove(VFILE);
    } else CHECK(0);

    /* Prose is not a table either, and must not be read as one.  It has
       digits in it, which is what the sniffer looks for. */
    if (write_text(VFILE,
                   "The survey was flown in 1998 over 240 line kilometers\n"
                   "at a nominal terrain clearance of 80 m and a line\n"
                   "spacing of 200 m, on 12 separate days in that year.\n")
        == 0) {
        err[0] = 0;
        r = gty_raster_open(VFILE, err, sizeof err);
        if (r) printf("  prose opened as a survey\n");
        CHECK(r == NULL);
        gty_file_remove(VFILE);
    } else CHECK(0);
}

/* Every reading is drawn where the two transforms say it is.
 *
 * gty_render_vector puts a reading on the screen through one affine map built
 * once a frame, because the two it composes -- the raster's inverse
 * geotransform, then the view -- are both affine, and doing them separately
 * costs a pair of divisions per reading.  On a million-reading survey that
 * was 15.2 ms a frame against 9.7 (gtybench, 1600x1000).
 *
 * The risk in that is not speed, it is algebra: a composition written down
 * wrong moves every reading by the same small amount, which looks like a
 * survey slightly out of place rather than like a bug, and nothing else here
 * would notice.  So this asserts the composed answer against the two-step
 * one, reading by reading, at three zooms -- and against the drawn pixel, so
 * it is the renderer's own arithmetic being checked and not a copy of it.
 *
 * Three zooms because the two forms differ by the divisions, and a scale of
 * exactly 1 hides a factor that is wrong by a scale.  Two of them frame the
 * whole survey and the third magnifies past it, so most readings are checked
 * at two scales and a handful at a third; the count at the end is what stops
 * a window that framed nothing from passing by skipping everything.
 */
static void test_vector_positions(void)
{
    static char body[16000];
    char        err[256] = {0};
    gty_app_config cfg;
    gty_app      a;
    char       *p = body;
    int         i, z, drawn = 0, edge = 0;
    static const char *ZOOM[] = { "zoom 6", "zoom 12", "zoom 0.5", "zoom 6" };
    /* The last pass is the same zoom under a screen pixel that is not
       square, which is what every text backend gives.  Without it the x and
       y scales are equal and a composition that divides the y row by the x
       scale draws the same picture -- a mutation of exactly that survived
       until this line existed.  1.7 rather than 2, so a factor that is out
       by a whole scale cannot land back on a pixel by luck. */
    static const double PAR[] = { 1.0, 1.0, 1.0, 1.7 };

    gty_test_group("a reading is drawn where the transforms put it");

    /* Widely spaced, so no two readings land in one pixel at any of the
       zooms below and a reading found at the wrong place cannot be excused
       as its neighbor. */
    p += snprintf(p, sizeof body, "LINE,E,N,VAL\n");
    for (i = 0; i < 100; i++)
        p += snprintf(p, sizeof body - (size_t)(p - body),
                      "%d,%.1f,%.1f,%d\n", 100 + i / 10,
                      500000.0 + (i % 10) * 400.0,
                      6500000.0 + (i / 10) * 400.0, i);

    if (write_text(VFILE, body) != 0) { CHECK(0); return; }

    memset(&cfg, 0, sizeof cfg);
    cfg.path = VFILE;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "viridis";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 200;
    cfg.rows = 100;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  would not open: %s\n", err);
        CHECK(0);
        gty_file_remove(VFILE);
        return;
    }
    CHECK(gty_app_command(&a, "bar off") == 0);
    gty_image_resize(&a.img, a.view.w, a.view.h);

    for (z = 0; z < (int)(sizeof ZOOM / sizeof ZOOM[0]); z++) {
        const gty_vector *vec = gty_raster_vector(a.raster);
        gty_geotransform  inv;
        int64_t          k;

        CHECK(gty_app_command(&a, ZOOM[z]) == 0);
        gty_view_set_par(&a.view, PAR[z]);
        CHECK(gty_app_command(&a, ZOOM[z]) == 0);   /* par moves the scale */
        gty_app_render(&a);
        if (!vec) { CHECK(0); break; }
        CHECK(gty_gt_invert(&a.raster->gt, &inv) == 0);

        for (k = 0; k < vec->npts; k++) {
            double rx, ry, sx, sy;
            int    cx, cy;

            /* The two-step form, written out here rather than called, so
               this is a second statement of the mapping and not the same
               one twice. */
            rx = inv.a[0] + vec->x[k] * inv.a[1] + vec->y[k] * inv.a[2];
            ry = inv.a[3] + vec->x[k] * inv.a[4] + vec->y[k] * inv.a[5];
            sx = (rx - a.view.cx) / a.view.scale + a.view.w * 0.5;
            sy = (ry - a.view.cy) / gty_view_scale_y(&a.view) + a.view.h * 0.5;
            cx = (int)floor(sx);
            cy = (int)floor(sy);
            if (cx < 0 || cx >= a.img.w || cy < 0 || cy >= a.img.h) continue;

            /* Not a reading sitting on a pixel boundary.
             *
               The two forms are the same arithmetic reassociated, so they
               agree to within an ulp and not exactly -- and a reading whose
               sx is 640.0000000000001 in one and 639.9999999999999 in the
               other floors to different pixels.  Left in, that makes this
               group's verdict depend on the compiler: the same source gave
               491,870 checks under MSVC /O2 and 491,880 under the address
               sanitizer, ten readings landing either side of a line.
               Nothing was wrong in either, and a check that can only be
               right by luck is not one.

               Excluded by construction rather than absorbed by a tolerance
               of a pixel, which is what this is really testing: a
               composition wrong by a constant moves every reading, and a
               tolerance of one pixel would forgive exactly that. */
            if (fabs(sx - floor(sx) - 0.5) > 0.5 - 1e-6 ||
                fabs(sy - floor(sy) - 0.5) > 0.5 - 1e-6) {
                edge++;
                continue;
            }

            /* Drawn, and drawn there.  `have` is set only where something
               was put, so an unset pixel at the predicted place means the
               reading went somewhere else. */
            drawn++;
            if (!a.img.have[(size_t)cy * a.img.w + cx])
                printf("  reading %lld (%.1f, %.1f) is not at %d,%d "
                       "under %s\n", (long long)k, vec->x[k], vec->y[k],
                       cx, cy, ZOOM[z]);
            CHECK(a.img.have[(size_t)cy * a.img.w + cx]);
        }
    }
    /* And the group measured something: a window that framed no reading
       would pass every check above by skipping all of them.  The readings
       on a boundary are counted separately so that "most of them were
       skipped" is visible rather than hidden inside the total. */
    if (drawn <= 100 || edge > drawn / 10)
        printf("  %d readings checked, %d skipped on a pixel boundary\n",
               drawn, edge);
    CHECK(drawn > 100);
    CHECK(edge <= drawn / 10);

    gty_app_close(&a);
    gty_file_remove(VFILE);
}

void gty_tests_vector(void)
{
    test_named_columns_win();
    test_column_guessing();
    test_a_letter_is_a_name();
    test_text_metadata();
    test_values_and_readout();
    test_vector_spread();
    test_vector_positions();
    test_vector_nodata_reading();
    test_text_above_ascii();
    test_comment_is_not_a_row();
    test_shapefile();
    test_dbf_words();
    test_a_shapefile_cut_short();
    test_a_dbf_cut_short();
    test_shapefile_hostile_counts();
    test_a_prj_with_heights();
    test_one_place();
    test_vector_refusals();
    test_markers_are_not_coordinates();
    test_not_a_table();
}
