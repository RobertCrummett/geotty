/* test_ers.c -- the ER Mapper reader.
 *
 * Every fixture here is written by the test, header and data both.  That is
 * the point for this format more than for any other: an ERS dataset is two
 * files, and half of what the reader has to get right is what happens when
 * only one of them is present, or when the second is shorter than the first
 * says it should be.  Neither case can be produced by asking another program
 * for a well-formed file.
 *
 * The values stored are distinct in band, column and row, so a reader that
 * confuses any two of the three -- which is exactly what reading a
 * band-interleaved file as though it were band-sequential does -- is caught
 * by reading any sample at all rather than by reading the right one.
 */

#include "test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/ers.h"
#include "data/raster.h"
#include "geo/geo.h"
#include "platform/platform.h"

#define BASE   "scintilla_test_ers"
#define HDRF   BASE ".ers"

/* ------------------------------------------------------------- fixtures */

static void put_file(const char *path, const void *p, size_t n)
{
    FILE *f = fopen(path, "wb");

    if (!f) { printf("  cannot write %s\n", path); CHECK(0); return; }
    if (n) fwrite(p, 1, n, f);
    fclose(f);
}

/* A header of the shape ER Mapper writes: tabs for indentation, quoted
   strings for names, bare numbers for numbers, blocks that nest. */
static void put_header(const char *path, const char *outside,
                       const char *celltype, int64_t w, int64_t h, int nb,
                       const char *byteorder, const char *inside)
{
    char t[4096];

    snprintf(t, sizeof t,
             "DatasetHeader Begin\n"
             "\tVersion\t\t= \"5.5\"\n"
             "\tDataSetType\t= ERStorage\n"
             "\tDataType\t= Raster\n"
             "\tByteOrder\t= %s\n"
             "%s"
             "\tRasterInfo Begin\n"
             "\t\tCellType\t= %s\n"
             "\t\tNrOfLines\t= %lld\n"
             "\t\tNrOfCellsPerLine = %lld\n"
             "\t\tNrOfBands\t= %d\n"
             "%s"
             "\tRasterInfo End\n"
             "DatasetHeader End\n",
             byteorder, outside ? outside : "", celltype,
             (long long)h, (long long)w, nb, inside ? inside : "");
    put_file(path, t, strlen(t));
}

/* The value stored at (band, column, row).  No two of the three contribute
   the same amount, so any transposition changes the answer. */
static double cell_value(int b, int64_t x, int64_t y)
{
    return (double)(b * 100000 + (int)y * 1000 + (int)x);
}

/* Everything below writes a sample by copying the host's own representation,
   which is the little-endian one only on a little-endian machine.  Windows on
   x64 is the only platform this builds on today; when that changes, this is
   the check that will say so rather than a hundred mysterious value
   mismatches. */
static void check_host_is_little_endian(void)
{
    uint16_t probe = 1;

    CHECK(*(const uint8_t *)&probe == 1);
}

static int encode(uint8_t *p, const char *type, int msb, double v)
{
    uint8_t b[8];
    int     n, i;

    if (strcmp(type, "Unsigned8BitInteger") == 0) {
        b[0] = (uint8_t)v; n = 1;
    } else if (strcmp(type, "Signed8BitInteger") == 0) {
        int8_t t = (int8_t)v; memcpy(b, &t, 1); n = 1;
    } else if (strcmp(type, "Unsigned16BitInteger") == 0) {
        uint16_t t = (uint16_t)v; memcpy(b, &t, 2); n = 2;
    } else if (strcmp(type, "Signed16BitInteger") == 0) {
        int16_t t = (int16_t)v; memcpy(b, &t, 2); n = 2;
    } else if (strcmp(type, "Unsigned32BitInteger") == 0) {
        uint32_t t = (uint32_t)v; memcpy(b, &t, 4); n = 4;
    } else if (strcmp(type, "Signed32BitInteger") == 0) {
        int32_t t = (int32_t)v; memcpy(b, &t, 4); n = 4;
    } else if (strcmp(type, "IEEE4ByteReal") == 0) {
        float t = (float)v; memcpy(b, &t, 4); n = 4;
    } else {
        double t = v; memcpy(b, &t, 8); n = 8;
    }

    for (i = 0; i < n; i++) p[i] = (uint8_t)(msb ? b[n - 1 - i] : b[i]);
    return n;
}

/* Band interleaved by line: one row of every band, then the next row.  This
   is the whole of the format's layout, and writing it out here rather than
   calling anything of ours is what makes the reader's version of it a claim
   that can be wrong. */
static void put_data(const char *path, const char *type, int msb,
                     int64_t w, int64_t h, int nb, size_t lead)
{
    size_t   item = (size_t)encode((uint8_t[8]){0}, type, 0, 0.0);
    size_t   n = lead + (size_t)w * (size_t)h * (size_t)nb * item;
    uint8_t *buf = calloc(1, n ? n : 1);
    size_t   k = lead;
    int64_t  x, y;
    int      b;

    for (y = 0; y < h; y++)
        for (b = 0; b < nb; b++)
            for (x = 0; x < w; x++)
                k += (size_t)encode(buf + k, type, msb, cell_value(b, x, y));
    put_file(path, buf, n);
    free(buf);
}

static void clean(void)
{
    sc_file_remove(HDRF);
    sc_file_remove(BASE);
}

/* Every sample of every band, against what was written.  Counted rather than
   CHECKed one at a time: a transposed reader would otherwise print fourteen
   thousand identical failures and bury the one line that says which. */
static void check_samples(sc_raster *r, int64_t w, int64_t h, int nb)
{
    float  *tile = malloc((size_t)r->tile_w * (size_t)r->tile_h * sizeof *tile);
    int64_t tx, ty, i, j;
    int     b, wrong = 0, outside = 0, said = 0;

    if (!tile) { CHECK(0); return; }

    for (b = 0; b < nb; b++) {
        CHECK(sc_raster_select_band(r, b) == 0);
        for (ty = 0; ty < sc_raster_tiles_y(r, 0); ty++)
        for (tx = 0; tx < sc_raster_tiles_x(r, 0); tx++) {
            CHECK(sc_raster_read_tile(r, 0, tx, ty, tile) == 0);
            for (j = 0; j < r->tile_h; j++)
            for (i = 0; i < r->tile_w; i++) {
                int64_t x = tx * r->tile_w + i, y = ty * r->tile_h + j;
                float   got = tile[j * r->tile_w + i];

                /* Beyond the raster is missing, not zero: a tile is padded
                   and the padding is not a measurement of anything. */
                if (x >= w || y >= h) {
                    if (!isnan(got)) outside++;
                    continue;
                }
                if (got != (float)cell_value(b, x, y)) {
                    wrong++;
                    if (!said++)
                        printf("  band %d (%lld,%lld): %g, wanted %g\n",
                               b, (long long)x, (long long)y, (double)got,
                               cell_value(b, x, y));
                }
            }
        }
    }
    CHECK(wrong == 0);
    CHECK(outside == 0);
    free(tile);
    CHECK(sc_raster_select_band(r, 0) == 0);
}

/* ------------------------------------------------------------ the reader */

/* The layout, the bands and the edges, on a raster whose size is not a
   multiple of the tile so the padding is exercised too. */
static void test_ers_reads(void)
{
    const int64_t W = 70, H = 50;
    const int     NB = 4;
    sc_raster    *r;
    char          err[512] = {0};

    sc_test_group("ers: what the file says it holds");
    check_host_is_little_endian();

    put_header(HDRF, NULL, "IEEE4ByteReal", W, H, NB, "LSBFirst", NULL);
    put_data(BASE, "IEEE4ByteReal", 0, W, H, NB, 0);

    r = sc_raster_open(HDRF, err, sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); clean(); return; }

    CHECK(r->width == W);
    CHECK(r->height == H);
    CHECK(r->nbands == NB);
    CHECK(r->dt == SC_DT_F32);
    CHECK(strcmp(r->dtname, "float32") == 0);
    /* ERS has nowhere to put an overview, so there is exactly one level and
       the panel says "no overviews" rather than implying a pyramid. */
    CHECK(r->nlevels == 1);
    CHECK(strstr(r->detail, "band interleaved by line") != NULL);
    /* LSBFirst is every machine this runs on and is not worth a word. */
    CHECK(strstr(r->detail, "MSB") == NULL);

    check_samples(r, W, H, NB);

    /* Asking for a band that is not there changes nothing, rather than
       reading past the end of the file. */
    CHECK(sc_raster_select_band(r, NB) == -1);
    CHECK(sc_raster_select_band(r, -1) == -1);
    CHECK(r->band == 0);

    sc_raster_close(r);
    clean();
}

/* The other byte order.  ER Mapper wrote a great deal of data on big-endian
   workstations, and a survey read with the bytes the wrong way round does not
   look broken -- it looks like a survey of somewhere else. */
static void test_ers_byte_order(void)
{
    const int64_t W = 33, H = 17;
    sc_raster    *r;
    char          err[512] = {0};

    sc_test_group("ers: the byte order the file was written in");

    put_header(HDRF, NULL, "IEEE4ByteReal", W, H, 2, "MSBFirst", NULL);
    put_data(BASE, "IEEE4ByteReal", 1, W, H, 2, 0);

    r = sc_raster_open(HDRF, err, sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); clean(); return; }
    CHECK(strstr(r->detail, "MSB first") != NULL);
    check_samples(r, W, H, 2);
    sc_raster_close(r);
    clean();
}

/* Every cell type the format defines, and the name the status line gives it.
   A uint16 grid reported as float32 is a small lie that costs somebody an
   afternoon when they wonder why their integers have decimals. */
static void test_ers_cell_types(void)
{
    static const struct {
        const char *type;
        const char *dtname;
        int         wide;      /* needs more than 32 bits to hold */
    } T[] = {
        { "Unsigned8BitInteger",  "uint8",   0 },
        { "Signed8BitInteger",    "int8",    0 },
        { "Unsigned16BitInteger", "uint16",  0 },
        { "Signed16BitInteger",   "int16",   0 },
        { "Unsigned32BitInteger", "uint32",  0 },
        { "Signed32BitInteger",   "int32",   0 },
        { "IEEE4ByteReal",        "float32", 0 },
        { "IEEE8ByteReal",        "float64", 1 }
    };
    size_t k;

    sc_test_group("ers: every cell type");

    for (k = 0; k < sizeof T / sizeof T[0]; k++) {
        /* Small enough to survive a signed byte, so one fixture shape works
           for all eight: the point here is the decoding, not the range. */
        const int64_t W = 5, H = 3;
        sc_raster    *r;
        char          err[512] = {0};
        float        *tile;
        int           bad = 0;
        int64_t       x, y;

        put_header(HDRF, NULL, T[k].type, W, H, 1, "LSBFirst", NULL);
        {
            uint8_t buf[256];
            size_t  n = 0;

            for (y = 0; y < H; y++)
                for (x = 0; x < W; x++)
                    n += (size_t)encode(buf + n, T[k].type, 0,
                                        (double)(y * 5 + x));
            put_file(BASE, buf, n);
        }

        r = sc_raster_open(HDRF, err, sizeof err);
        if (!r) { printf("  %s: %s\n", T[k].type, err); CHECK(0); clean();
                  continue; }
        CHECK(strcmp(r->dtname, T[k].dtname) == 0);
        CHECK(r->dt == (T[k].wide ? SC_DT_F64 : SC_DT_F32));

        tile = malloc((size_t)r->tile_w * (size_t)r->tile_h * sizeof *tile);
        CHECK(sc_raster_read_tile(r, 0, 0, 0, tile) == 0);
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++)
                if (tile[y * r->tile_w + x] != (float)(y * 5 + x)) bad++;
        if (bad) printf("  %s: %d samples wrong\n", T[k].type, bad);
        CHECK(bad == 0);
        free(tile);
        sc_raster_close(r);
        clean();
    }
}

/* ---------------------------------------------------------------- geo */

static void test_ers_geo(void)
{
    sc_raster *r;
    char       err[512] = {0};

    sc_test_group("ers: where the file says it is");

    /* The ordinary case: a registration coordinate on the corner cell. */
    put_header(HDRF,
               "\tCoordinateSpace Begin\n"
               "\t\tDatum\t\t= \"GDA94\"\n"
               "\t\tProjection\t= \"MGA55\"\n"
               "\t\tCoordinateType\t= EN\n"
               "\t\tRotation\t= 0:0:0.0\n"
               "\tCoordinateSpace End\n",
               "IEEE4ByteReal", 10, 8, 1, "LSBFirst",
               "\t\tNullCellValue\t= -9999\n"
               "\t\tCellInfo Begin\n"
               "\t\t\tXdimension\t= 50\n"
               "\t\t\tYdimension\t= 25\n"
               "\t\tCellInfo End\n"
               "\t\tRegistrationCoord Begin\n"
               "\t\t\tEastings\t= 500000\n"
               "\t\t\tNorthings\t= 7000000\n"
               "\t\tRegistrationCoord End\n"
               "\t\tRegistrationCellX = 0\n"
               "\t\tRegistrationCellY = 0\n");
    put_data(BASE, "IEEE4ByteReal", 0, 10, 8, 1, 0);

    r = sc_raster_open(HDRF, err, sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); clean(); return; }
    CHECK_NEAR(r->gt.a[0], 500000.0, 1e-9);
    CHECK_NEAR(r->gt.a[1], 50.0, 1e-9);
    CHECK_NEAR(r->gt.a[2], 0.0, 1e-9);
    CHECK_NEAR(r->gt.a[3], 7000000.0, 1e-9);
    CHECK_NEAR(r->gt.a[4], 0.0, 1e-9);
    /* North is up and rows go down, which is the negative here and the one
       sign that turns a survey upside down when it is wrong. */
    CHECK_NEAR(r->gt.a[5], -25.0, 1e-9);
    CHECK(strcmp(r->crs, "EPSG:28355") == 0);
    CHECK(r->has_nodata && r->nodata == -9999.0);
    sc_raster_close(r);
    clean();

    /* The registration cell is not always the corner.  ER Mapper is naming
       the coordinate of one nominated cell, so the corner has to be walked
       back to -- and getting this wrong shifts the whole raster by however
       many cells the file nominated. */
    put_header(HDRF, NULL, "IEEE4ByteReal", 10, 8, 1, "LSBFirst",
               "\t\tCellInfo Begin\n"
               "\t\t\tXdimension\t= 50\n"
               "\t\t\tYdimension\t= 25\n"
               "\t\tCellInfo End\n"
               "\t\tRegistrationCoord Begin\n"
               "\t\t\tEastings\t= 500000\n"
               "\t\t\tNorthings\t= 7000000\n"
               "\t\tRegistrationCoord End\n"
               "\t\tRegistrationCellX = 3\n"
               "\t\tRegistrationCellY = 2\n");
    put_data(BASE, "IEEE4ByteReal", 0, 10, 8, 1, 0);

    r = sc_raster_open(HDRF, err, sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); clean(); return; }
    CHECK_NEAR(r->gt.a[0], 500000.0 - 3 * 50.0, 1e-9);
    CHECK_NEAR(r->gt.a[3], 7000000.0 + 2 * 25.0, 1e-9);
    sc_raster_close(r);
    clean();

    /* Degrees, written the way ER Mapper writes an angle: degrees, minutes
       and seconds, with one sign on the front for the whole thing. */
    put_header(HDRF,
               "\tCoordinateSpace Begin\n"
               "\t\tDatum\t\t= \"WGS84\"\n"
               "\t\tProjection\t= \"GEODETIC\"\n"
               "\t\tCoordinateType\t= LL\n"
               "\tCoordinateSpace End\n",
               "IEEE4ByteReal", 10, 8, 1, "LSBFirst",
               "\t\tCellInfo Begin\n"
               "\t\t\tXdimension\t= 0.001\n"
               "\t\t\tYdimension\t= 0.001\n"
               "\t\tCellInfo End\n"
               "\t\tRegistrationCoord Begin\n"
               "\t\t\tLongitude\t= 147:30:36\n"
               "\t\t\tLatitude\t= -27:15:0\n"
               "\t\tRegistrationCoord End\n");
    put_data(BASE, "IEEE4ByteReal", 0, 10, 8, 1, 0);

    r = sc_raster_open(HDRF, err, sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); clean(); return; }
    CHECK_NEAR(r->gt.a[0], 147.51, 1e-9);
    CHECK_NEAR(r->gt.a[3], -27.25, 1e-9);
    CHECK(strcmp(r->crs, "EPSG:4326") == 0);
    CHECK(sc_crs_is_geographic(r->crs));
    sc_raster_close(r);
    clean();

    /* No registration coordinate at all.  A cell size is not a position, and
       putting the raster at the origin of a projected system would draw an
       Australian survey in the Gulf of Guinea and print coordinates for it. */
    put_header(HDRF, NULL, "IEEE4ByteReal", 10, 8, 1, "LSBFirst",
               "\t\tCellInfo Begin\n"
               "\t\t\tXdimension\t= 50\n"
               "\t\t\tYdimension\t= 50\n"
               "\t\tCellInfo End\n");
    put_data(BASE, "IEEE4ByteReal", 0, 10, 8, 1, 0);
    r = sc_raster_open(HDRF, err, sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); clean(); return; }
    CHECK(sc_gt_is_identity(&r->gt));
    sc_raster_close(r);
    clean();

    /* A zero cell size is not a georeference either: it is a division by
       zero waiting in the inverse transform, and the readout would print
       inf for every position.  Same answer as no registration -- the data
       opens, unreferenced. */
    put_header(HDRF,
               "\tCoordinateSpace Begin\n"
               "\t\tDatum\t\t= \"WGS84\"\n"
               "\t\tProjection\t= \"NUTM55\"\n"
               "\t\tCoordinateType\t= EN\n"
               "\tCoordinateSpace End\n",
               "IEEE4ByteReal", 10, 8, 1, "LSBFirst",
               "\t\tCellInfo Begin\n"
               "\t\t\tXdimension\t= 0\n"
               "\t\t\tYdimension\t= 50\n"
               "\t\tCellInfo End\n"
               "\t\tRegistrationCoord Begin\n"
               "\t\t\tEastings\t= 500000\n"
               "\t\t\tNorthings\t= 6900000\n"
               "\t\tRegistrationCoord End\n");
    put_data(BASE, "IEEE4ByteReal", 0, 10, 8, 1, 0);
    r = sc_raster_open(HDRF, err, sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); clean(); return; }
    CHECK(sc_gt_is_identity(&r->gt));
    sc_raster_close(r);
    clean();
}

/* The projection and datum are names in this format rather than codes, and
   the pair is what identifies the system.  A code invented from half a match
   would be a wrong position arrived at silently, so a pair that is not
   recognised has to come through as the two names. */
static void test_ers_projections(void)
{
    static const struct {
        const char *proj, *datum, *ctype, *want;
    } CASES[] = {
        { "MGA55",    "GDA94",   "EN", "EPSG:28355" },
        { "MGA55",    "GDA2020", "EN", "EPSG:7855"  },
        { "NUTM11",   "WGS84",   "EN", "EPSG:32611" },
        { "SUTM55",   "WGS84",   "EN", "EPSG:32755" },
        { "NUTM11",   "NAD83",   "EN", "EPSG:26911" },
        { "AMG55",    "AGD66",   "EN", "EPSG:20255" },
        { "AMG55",    "AGD84",   "EN", "EPSG:20355" },
        { "GEODETIC", "GDA94",   "LL", "EPSG:4283"  },
        { "GEODETIC", "GDA2020", "LL", "EPSG:7844"  },
        /* Real systems, wrong pairings, and things this does not know: the
           names come through and nothing has been guessed. */
        { "MGA55",    "WGS84",   "EN", "MGA55 / WGS84"      },
        { "LAMBERT",  "GDA94",   "EN", "LAMBERT / GDA94"    },
        { "NUTM99",   "WGS84",   "EN", "NUTM99 / WGS84"     },
        { "MGA55",    "",        "EN", "MGA55"              }
    };
    size_t k;

    sc_test_group("ers: naming a coordinate system rather than coding it");

    for (k = 0; k < sizeof CASES / sizeof CASES[0]; k++) {
        char       outside[512], err[512] = {0};
        sc_raster *r;

        snprintf(outside, sizeof outside,
                 "\tCoordinateSpace Begin\n"
                 "\t\tDatum\t\t= \"%s\"\n"
                 "\t\tProjection\t= \"%s\"\n"
                 "\t\tCoordinateType\t= %s\n"
                 "\tCoordinateSpace End\n",
                 CASES[k].datum, CASES[k].proj, CASES[k].ctype);
        put_header(HDRF, outside, "IEEE4ByteReal", 4, 4, 1, "LSBFirst", NULL);
        put_data(BASE, "IEEE4ByteReal", 0, 4, 4, 1, 0);

        r = sc_raster_open(HDRF, err, sizeof err);
        if (!r) { printf("  %s: %s\n", CASES[k].proj, err); CHECK(0); clean();
                  continue; }
        if (strcmp(r->crs, CASES[k].want) != 0)
            printf("  %s / %s: got \"%s\", wanted \"%s\"\n",
                   CASES[k].proj, CASES[k].datum, r->crs, CASES[k].want);
        CHECK(strcmp(r->crs, CASES[k].want) == 0);
        sc_raster_close(r);
        clean();
    }

    /* RAW says outright that the numbers mean nothing.  Carrying a system
       name for it would be worse than carrying none. */
    {
        char       err[512] = {0};
        sc_raster *r;

        put_header(HDRF,
                   "\tCoordinateSpace Begin\n"
                   "\t\tDatum\t\t= \"RAW\"\n"
                   "\t\tProjection\t= \"RAW\"\n"
                   "\t\tCoordinateType\t= RAW\n"
                   "\tCoordinateSpace End\n",
                   "IEEE4ByteReal", 4, 4, 1, "LSBFirst", NULL);
        put_data(BASE, "IEEE4ByteReal", 0, 4, 4, 1, 0);
        r = sc_raster_open(HDRF, err, sizeof err);
        if (r) {
            CHECK(r->crs[0] == 0);
            sc_raster_close(r);
        } else {
            printf("  RAW: %s\n", err);
            CHECK(0);
        }
        clean();
    }
}

/* What the file calls its channels.  "Band 3 of 4" is an index; the question
   somebody looking at a radiometric survey has is whether it is thorium. */
static void test_ers_band_names(void)
{
    sc_raster *r;
    char       err[512] = {0};

    sc_test_group("ers: the names the file gives its bands");

    put_header(HDRF, NULL, "IEEE4ByteReal", 6, 4, 4, "LSBFirst",
               "\t\tBandId Begin\n\t\t\tValue\t\t= \"Potassium\"\n"
               "\t\tBandId End\n"
               "\t\tBandId Begin\n\t\t\tValue\t\t= \"Uranium\"\n"
               "\t\tBandId End\n"
               "\t\tBandId Begin\n\t\t\tValue\t\t= \"Thorium\"\n"
               "\t\tBandId End\n"
               "\t\tBandId Begin\n\t\t\tValue\t\t= \"Total Count\"\n"
               "\t\tBandId End\n");
    put_data(BASE, "IEEE4ByteReal", 0, 6, 4, 4, 0);

    r = sc_raster_open(HDRF, err, sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); clean(); return; }

    /* In the order the bands are stored, which is the whole point: a list
       that came back sorted or reversed would name the wrong grid. */
    CHECK(sc_raster_band_name(r, 0) != NULL &&
          strcmp(sc_raster_band_name(r, 0), "Potassium") == 0);
    CHECK(sc_raster_band_name(r, 1) != NULL &&
          strcmp(sc_raster_band_name(r, 1), "Uranium") == 0);
    CHECK(sc_raster_band_name(r, 2) != NULL &&
          strcmp(sc_raster_band_name(r, 2), "Thorium") == 0);
    /* A quoted value with a space in it is one name, not two. */
    CHECK(sc_raster_band_name(r, 3) != NULL &&
          strcmp(sc_raster_band_name(r, 3), "Total Count") == 0);
    CHECK(sc_raster_band_name(r, 4) == NULL);
    CHECK(sc_raster_band_name(r, -1) == NULL);
    sc_raster_close(r);
    clean();

    /* A file that names nothing answers nothing, rather than answering
       "band 1" -- which would be the index dressed up as a name. */
    put_header(HDRF, NULL, "IEEE4ByteReal", 6, 4, 2, "LSBFirst", NULL);
    put_data(BASE, "IEEE4ByteReal", 0, 6, 4, 2, 0);
    r = sc_raster_open(HDRF, err, sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); clean(); return; }
    CHECK(sc_raster_band_name(r, 0) == NULL);
    sc_raster_close(r);
    clean();
}

/* The header is a small language, and the things that trip a parser are the
   things writers do differently from one another. */
static void test_ers_header_parsing(void)
{
    sc_raster *r;
    char       err[512] = {0};
    char       text[2048];

    sc_test_group("ers: headers written by different hands");

    /* Spaces rather than tabs, CRLF rather than LF, a value carrying an '='
       of its own, and a RegionInfo block full of bare numbers that are not
       assignments and must not be read as any. */
    snprintf(text, sizeof text,
             "DatasetHeader Begin\r\n"
             "    Version = \"5.5\"\r\n"
             "    Comments = \"scale=1, offset=0\"\r\n"
             "    ByteOrder = LSBFirst\r\n"
             "    RasterInfo Begin\r\n"
             "        CellType = IEEE4ByteReal\r\n"
             "        NrOfLines = 4\r\n"
             "        NrOfCellsPerLine = 6\r\n"
             "        NrOfBands = 2\r\n"
             "        RegionInfo Begin\r\n"
             "            RegionName = \"All\"\r\n"
             "            SubRegion Begin\r\n"
             "                0 0\r\n"
             "                6 0\r\n"
             "                6 4\r\n"
             "            SubRegion End\r\n"
             "        RegionInfo End\r\n"
             "        CellInfo Begin\r\n"
             "            Xdimension = 12.5\r\n"
             "            Ydimension = 12.5\r\n"
             "        CellInfo End\r\n"
             "        RegistrationCoord Begin\r\n"
             "            Eastings = 400000\r\n"
             "            Northings = 6000000\r\n"
             "        RegistrationCoord End\r\n"
             "    RasterInfo End\r\n"
             "DatasetHeader End\r\n");
    put_file(HDRF, text, strlen(text));
    put_data(BASE, "IEEE4ByteReal", 0, 6, 4, 2, 0);

    r = sc_raster_open(HDRF, err, sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); clean(); return; }
    CHECK(r->width == 6 && r->height == 4 && r->nbands == 2);
    /* The CellInfo inside RegionInfo's sibling block, not one confused by
       the vertex list that came before it. */
    CHECK_NEAR(r->gt.a[1], 12.5, 1e-12);
    CHECK_NEAR(r->gt.a[0], 400000.0, 1e-9);
    check_samples(r, 6, 4, 2);
    sc_raster_close(r);
    clean();

    /* HeaderOffset: the samples do not have to start at byte zero. */
    put_header(HDRF, NULL, "IEEE4ByteReal", 6, 4, 2, "LSBFirst",
               "\t\tHeaderOffset\t= 128\n");
    put_data(BASE, "IEEE4ByteReal", 0, 6, 4, 2, 128);
    r = sc_raster_open(HDRF, err, sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); clean(); return; }
    check_samples(r, 6, 4, 2);
    sc_raster_close(r);
    clean();

    /* DataFile names the other half explicitly, which is how a dataset whose
       two names do not match is put back together.  It sits at the top of the
       header rather than inside RasterInfo, which is where ER Mapper writes
       it and so where this looks. */
    put_header(HDRF, "\tDataFile\t= \"" BASE ".dat\"\n",
               "IEEE4ByteReal", 6, 4, 1, "LSBFirst", NULL);
    put_data(BASE ".dat", "IEEE4ByteReal", 0, 6, 4, 1, 0);
    r = sc_raster_open(HDRF, err, sizeof err);
    if (!r) { printf("  %s\n", err); CHECK(0); }
    else { check_samples(r, 6, 4, 1); sc_raster_close(r); }
    sc_file_remove(BASE ".dat");
    clean();
}

/* -------------------------------------------------------------- refusals */

/* Nothing here is a corrupt file in the usual sense: every one of these is a
   perfectly well-formed thing that is not the thing that was wanted, which is
   why the message has to say which. */
static void test_ers_refusals(void)
{
    sc_raster *r;
    char       err[512];
    char       text[1024];

    sc_test_group("ers: why a file will not open");

    /* The mistake the format invites.  Only one of the two files has a name
       anybody recognises, so it is the data half that gets left behind. */
    err[0] = 0;
    put_header(HDRF, NULL, "IEEE4ByteReal", 8, 8, 1, "LSBFirst", NULL);
    sc_file_remove(BASE);
    r = sc_raster_open(HDRF, err, sizeof err);
    CHECK(r == NULL);
    CHECK(strstr(err, "only the header") != NULL);
    CHECK(strstr(err, BASE) != NULL);
    CHECK(strstr(err, "no such file") != NULL);
    clean();

    /* And the other way round: the data half opened by name has no extension
       and no magic, so it looks like nothing at all -- when in fact the whole
       dataset is present and one argument is wrong. */
    err[0] = 0;
    put_header(HDRF, NULL, "IEEE4ByteReal", 8, 8, 1, "LSBFirst", NULL);
    put_data(BASE, "IEEE4ByteReal", 0, 8, 8, 1, 0);
    r = sc_raster_open(BASE, err, sizeof err);
    CHECK(r == NULL);
    if (r) sc_raster_close(r);
    CHECK(strstr(err, "data half") != NULL);
    CHECK(strstr(err, HDRF) != NULL);
    clean();

    /* Short.  The header survives a cut-off copy perfectly, so a truncated
       ERS looks entirely well formed and reads as a survey with a hole in
       it -- a claim about the ground made out of a fact about the file. */
    err[0] = 0;
    put_header(HDRF, NULL, "IEEE4ByteReal", 64, 64, 4, "LSBFirst", NULL);
    put_data(BASE, "IEEE4ByteReal", 0, 64, 20, 4, 0);
    r = sc_raster_open(HDRF, err, sizeof err);
    CHECK(r == NULL);
    if (r) sc_raster_close(r);
    CHECK(strstr(err, "truncated") != NULL);
    CHECK(strstr(err, "never arrived") != NULL);
    /* In a unit somebody would use.  The same sentence in fixed megabytes
       read "needs 0.0 MB and has 0.0 MB, so 0.0 MB never arrived". */
    CHECK(strstr(err, "0.0 MB") == NULL);
    CHECK(strstr(err, "kB") != NULL);
    clean();

    /* An ER Mapper algorithm: same extension, same syntax, not a raster.
       "Not a raster" would be true and useless -- the file is exactly what
       it claims to be. */
    err[0] = 0;
    snprintf(text, sizeof text,
             "Algorithm Begin\n\tVersion = \"5.5\"\n\tName = \"stretch\"\n"
             "Algorithm End\n");
    put_file(HDRF, text, strlen(text));
    r = sc_raster_open(HDRF, err, sizeof err);
    CHECK(r == NULL);
    CHECK(strstr(err, "algorithm") != NULL);
    clean();

    /* A cell type that is not one of the eight.  The list is short enough to
       print, and a wrong one is nearly always a misspelling of a right one. */
    err[0] = 0;
    put_header(HDRF, NULL, "IEEE4ByteFloat", 8, 8, 1, "LSBFirst", NULL);
    put_data(BASE, "IEEE4ByteReal", 0, 8, 8, 1, 0);
    r = sc_raster_open(HDRF, err, sizeof err);
    CHECK(r == NULL);
    CHECK(strstr(err, "IEEE4ByteFloat") != NULL);
    CHECK(strstr(err, "IEEE4ByteReal") != NULL);
    clean();

    /* No cell type at all: nothing says how wide a sample is. */
    err[0] = 0;
    snprintf(text, sizeof text,
             "DatasetHeader Begin\n\tRasterInfo Begin\n"
             "\t\tNrOfLines = 8\n\t\tNrOfCellsPerLine = 8\n"
             "\tRasterInfo End\nDatasetHeader End\n");
    put_file(HDRF, text, strlen(text));
    put_data(BASE, "IEEE4ByteReal", 0, 8, 8, 1, 0);
    r = sc_raster_open(HDRF, err, sizeof err);
    CHECK(r == NULL);
    /* The whole phrase, not the tag name: the message for a CellType that is
       not one of the eight also contains "CellType", so searching for that
       alone cannot tell a missing one from a misspelt one -- and did not,
       when the guard for the missing case was deleted to find out. */
    CHECK(strstr(err, "no RasterInfo.CellType") != NULL);
    clean();

    /* No size. */
    err[0] = 0;
    snprintf(text, sizeof text,
             "DatasetHeader Begin\n\tRasterInfo Begin\n"
             "\t\tCellType = IEEE4ByteReal\n"
             "\tRasterInfo End\nDatasetHeader End\n");
    put_file(HDRF, text, strlen(text));
    put_data(BASE, "IEEE4ByteReal", 0, 8, 8, 1, 0);
    r = sc_raster_open(HDRF, err, sizeof err);
    CHECK(r == NULL);
    CHECK(strstr(err, "NrOfLines") != NULL);
    clean();

    /* A band count that cannot be right.  Believing it would multiply into
       an offset calculation and read somewhere else in the file. */
    err[0] = 0;
    put_header(HDRF, NULL, "IEEE4ByteReal", 8, 8, 0, "LSBFirst", NULL);
    put_data(BASE, "IEEE4ByteReal", 0, 8, 8, 1, 0);
    r = sc_raster_open(HDRF, err, sizeof err);
    CHECK(r == NULL);
    CHECK(strstr(err, "NrOfBands") != NULL);
    clean();

    /* A header that names itself as its own data file.  There is then no
       second name to work from, and reading the text as samples would draw
       the header. */
    err[0] = 0;
    put_header(HDRF, "\tDataFile\t= \"" HDRF "\"\n",
               "IEEE4ByteReal", 8, 8, 1, "LSBFirst", NULL);
    r = sc_raster_open(HDRF, err, sizeof err);
    CHECK(r == NULL);
    CHECK(strstr(err, "itself") != NULL);
    clean();

    /* Every message names the file it is about, so a script opening a
       hundred of them says which one went wrong. */
    err[0] = 0;
    put_header(HDRF, NULL, "IEEE4ByteFloat", 8, 8, 1, "LSBFirst", NULL);
    r = sc_raster_open(HDRF, err, sizeof err);
    CHECK(r == NULL);
    CHECK(strstr(err, HDRF) != NULL);
    clean();
}

/* Sniffing, which is what decides that any of the above happens at all. */
static void test_ers_detection(void)
{
    static const char DS[] = "DatasetHeader Begin\n\tVersion = \"5.5\"\n";
    static const char AL[] = "Algorithm Begin\n\tName = \"x\"\n";
    static const char NO[] = "ncols 40\nnrows 30\n";
    int alg;

    sc_test_group("ers: telling a header from everything else");

    CHECK(sc_ers_looks_like(DS, sizeof DS - 1, &alg) == 1);
    CHECK(alg == 0);

    /* An algorithm is not a raster, and saying which it is not is the whole
       content of the message it produces. */
    CHECK(sc_ers_looks_like(AL, sizeof AL - 1, &alg) == 0);
    CHECK(alg == 1);

    CHECK(sc_ers_looks_like(NO, sizeof NO - 1, &alg) == 0);
    CHECK(alg == 0);

    /* A buffer shorter than the word it is looking for must not read past
       the end of it. */
    CHECK(sc_ers_looks_like(DS, 4, &alg) == 0);
    CHECK(sc_ers_looks_like("", 0, &alg) == 0);
    CHECK(sc_ers_looks_like(DS, sizeof DS - 1, NULL) == 1);

    /* The header is found by its first line rather than its first byte:
       a writer that puts a comment or a blank line above it still produces
       an ERS, and eight bytes of magic would have missed it. */
    {
        char pad[512];

        snprintf(pad, sizeof pad, "\n\n%s", DS);
        CHECK(sc_ers_looks_like(pad, strlen(pad), &alg) == 1);
    }

    /* And the pairing test that the error path leans on. */
    {
        char out[512];

        put_header(HDRF, NULL, "IEEE4ByteReal", 4, 4, 1, "LSBFirst", NULL);
        CHECK(sc_ers_header_beside(BASE, out, (int)sizeof out) == 0);
        CHECK(strstr(out, HDRF) != NULL);
        sc_file_remove(HDRF);
        CHECK(sc_ers_header_beside(BASE, out, (int)sizeof out) == -1);
        CHECK(sc_ers_header_beside("no_such_thing_at_all", out,
                                   (int)sizeof out) == -1);
    }
}

void sc_tests_ers(void)
{
    test_ers_detection();
    test_ers_reads();
    test_ers_byte_order();
    test_ers_cell_types();
    test_ers_geo();
    test_ers_projections();
    test_ers_band_names();
    test_ers_header_parsing();
    test_ers_refusals();
}
