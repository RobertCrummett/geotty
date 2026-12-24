/* test_jpeg.c -- baseline JPEG, and a GeoTIFF whose tiles are JPEG.
 *
 * The streams are libjpeg's and so are the answers (jpeg_fixtures.h), so a
 * check here is this decoder against the one nearly every JPEG has been
 * through.  Luma and unsubsampled chroma have to agree to within one count,
 * which is the room two correct inverse transforms have to round
 * differently in.  Subsampled chroma is allowed more and the reason is in
 * jpeg.h: libjpeg smooths it and this replicates it.
 */

#include "test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/geotiff.h"
#include "data/raster.h"
#include "platform/platform.h"
#include "util/jpeg.h"

#include "jpeg_fixtures.h"

#define TMP_JPEG_TIFF "gty_test_jpeg.tif"

/* The largest difference between two buffers on one component of `comps`. */
static int worst(const uint8_t *a, const uint8_t *b, int npix, int comps,
                 int which)
{
    int i, w = 0;

    for (i = 0; i < npix; i++) {
        int d = (int)a[i * comps + which] - (int)b[i * comps + which];

        if (d < 0) d = -d;
        if (d > w) w = d;
    }
    return w;
}

static void test_jpeg_streams(void)
{
    uint8_t out[40 * 24 * 3], again[16 * 16 * 3];
    int     c, d;

    gty_test_group("jpeg: streams libjpeg wrote");

    /* One component. */
    memset(out, 0xee, sizeof out);
    CHECK(gty_jpeg_decode(NULL, 0, JPG_GRAY, sizeof JPG_GRAY,
                         out, 16, 16, 1) == 0);
    d = worst(out, JPG_GRAY_OUT, 256, 1, 0);
    if (d > 1) printf("  gray is off by %d\n", d);
    CHECK(d <= 1);
    /* And nothing written past it. */
    CHECK(out[256] == 0xee);

    /* The blocks a gentle picture never has: a flat one, which is sent as
       one coefficient and nothing else, and one that is the last of the
       sixty-four patterns alone, which is sent as "sixteen zeros" three
       times and then that coefficient. */
    CHECK(gty_jpeg_decode(NULL, 0, JPG_EDGE, sizeof JPG_EDGE,
                         out, 16, 16, 1) == 0);
    d = worst(out, JPG_EDGE_OUT, 256, 1, 0);
    if (d > 1) printf("  flat and checkerboard blocks are off by %d\n", d);
    CHECK(d <= 1);
    /* And the fixture is what it claims, or the check above is of nothing:
       the flat block is flat and the patterned one is not. */
    CHECK(JPG_EDGE_OUT[0] == JPG_EDGE_OUT[7 * 16 + 7]);
    CHECK(abs((int)JPG_EDGE_OUT[3 * 16 + 11] -
              (int)JPG_EDGE_OUT[3 * 16 + 12]) > 100);

    /* Three, none subsampled: every component to within one. */
    CHECK(gty_jpeg_decode(NULL, 0, JPG_444, sizeof JPG_444,
                         out, 16, 16, 3) == 0);
    for (c = 0; c < 3; c++) {
        d = worst(out, JPG_444_OUT, 256, 3, c);
        if (d > 1) printf("  4:4:4 component %d is off by %d\n", c, d);
        CHECK(d <= 1);
    }

    /* The same picture the way a TIFF keeps it: tables in one stream, the
       image in another with none.  Bit for bit what the whole one gave. */
    CHECK(gty_jpeg_decode(JPG_444_TABLES, sizeof JPG_444_TABLES,
                         JPG_444_REST, sizeof JPG_444_REST,
                         again, 16, 16, 3) == 0);
    CHECK(memcmp(out, again, sizeof again) == 0);
    /* Without its tables it is not a picture, and says so rather than
       decoding through whatever a table of zeros means. */
    CHECK(gty_jpeg_decode(NULL, 0, JPG_444_REST, sizeof JPG_444_REST,
                         again, 16, 16, 3) == -1);

    /* With its Huffman tables and no quantization table it is refused as
       well.  This one would not fail by itself: codes would decode and
       every coefficient would be multiplied by nothing. */
    {
        uint8_t only[sizeof JPG_444_TABLES];
        size_t  n = 2, p = 2;

        only[0] = 0xff;
        only[1] = 0xd8;
        while (p + 4 <= sizeof JPG_444_TABLES && JPG_444_TABLES[p] == 0xff &&
               JPG_444_TABLES[p + 1] != 0xd9) {
            size_t len = 2 + (size_t)((JPG_444_TABLES[p + 2] << 8) |
                                      JPG_444_TABLES[p + 3]);

            if (JPG_444_TABLES[p + 1] != 0xdb) {
                memcpy(only + n, JPG_444_TABLES + p, len);
                n += len;
            }
            p += len;
        }
        only[n++] = 0xff;
        only[n++] = 0xd9;
        /* Something was left out, and something was kept. */
        CHECK(n < sizeof JPG_444_TABLES && n > 100);
        CHECK(gty_jpeg_decode(only, n, JPG_444_REST, sizeof JPG_444_REST,
                             again, 16, 16, 3) == -1);
    }

    /* Chroma at half size, a height that is not a whole number of units,
       and a restart every two.  Luma to within one; chroma within what
       replicating instead of smoothing costs on a gentle slope. */
    CHECK(gty_jpeg_decode(NULL, 0, JPG_420, sizeof JPG_420,
                         out, 40, 24, 3) == 0);
    d = worst(out, JPG_420_OUT, 40 * 24, 3, 0);
    if (d > 1) printf("  4:2:0 luma is off by %d\n", d);
    CHECK(d <= 1);
    for (c = 1; c < 3; c++) {
        d = worst(out, JPG_420_OUT, 40 * 24, 3, c);
        if (d > 6) printf("  4:2:0 component %d is off by %d\n", c, d);
        CHECK(d <= 6);
    }

    /* The size is the caller's: a stream of another size, or another
       number of components, is refused rather than written somewhere it
       does not fit. */
    CHECK(gty_jpeg_decode(NULL, 0, JPG_GRAY, sizeof JPG_GRAY,
                         out, 16, 8, 1) == -1);
    CHECK(gty_jpeg_decode(NULL, 0, JPG_GRAY, sizeof JPG_GRAY,
                         out, 8, 16, 1) == -1);
    CHECK(gty_jpeg_decode(NULL, 0, JPG_GRAY, sizeof JPG_GRAY,
                         out, 16, 16, 3) == -1);
    CHECK(gty_jpeg_decode(NULL, 0, JPG_444, sizeof JPG_444,
                         out, 16, 16, 1) == -1);

    /* A kind of JPEG this does not read. */
    CHECK(gty_jpeg_decode(NULL, 0, JPG_PROGRESSIVE, sizeof JPG_PROGRESSIVE,
                         out, 40, 24, 3) == -1);
    /* And things that are not JPEG at all. */
    CHECK(gty_jpeg_decode(NULL, 0, JPG_GRAY_OUT, sizeof JPG_GRAY_OUT,
                         out, 16, 16, 1) == -1);
    CHECK(gty_jpeg_decode(NULL, 0, JPG_GRAY, 0, out, 16, 16, 1) == -1);
    CHECK(gty_jpeg_decode(NULL, 0, JPG_GRAY, 3, out, 16, 16, 1) == -1);
}

/* The color conversion, at the corners of its range and through the gray
   axis, where it must change nothing. */
static void test_jpeg_color(void)
{
    uint8_t px[5 * 3] = {
        128, 128, 128,          /* mid gray */
          0, 128, 128,          /* black */
        255, 128, 128,          /* white */
         76,  85, 255,          /* red, as JFIF encodes it */
         29, 255, 107,          /* blue */
    };
    static const uint8_t WANT[5 * 3] = {
        128, 128, 128,   0, 0, 0,   255, 255, 255,   254, 0, 0,   0, 0, 254,
    };
    int i, bad = 0;

    gty_test_group("jpeg: luma and color differences to red, green and blue");
    gty_jpeg_ycc_to_rgb(px, 5);
    for (i = 0; i < 15; i++) {
        int d = (int)px[i] - (int)WANT[i];

        if (d < -1 || d > 1) {
            printf("  value %d is %d, wanted %d\n", i, px[i], WANT[i]);
            bad++;
        }
    }
    CHECK(bad == 0);
}

/* Damage.  A decoder that reads a photograph somebody else supplied is
   handed every byte of it, and the property is the one the other readers
   are held to: refuse or decode, never anything else.  Every prefix of
   every stream, and every single-byte change to the smallest. */
static void test_jpeg_damage(void)
{
    static const struct { const uint8_t *p; size_t n; int w, h, c; } S[] = {
        { JPG_GRAY, sizeof JPG_GRAY, 16, 16, 1 },
        { JPG_444,  sizeof JPG_444,  16, 16, 3 },
        { JPG_420,  sizeof JPG_420,  40, 24, 3 },
    };
    uint8_t  out[40 * 24 * 3 + 8];
    uint8_t *copy;
    size_t   i, k;
    int      v, refused = 0, decoded = 0, overrun = 0;

    gty_test_group("jpeg: damaged streams are refused or decoded");

    for (i = 0; i < sizeof S / sizeof *S; i++) {
        size_t full = (size_t)S[i].w * S[i].h * S[i].c;

        for (k = 0; k < S[i].n; k++) {
            memset(out + full, 0x5a, 8);
            if (gty_jpeg_decode(NULL, 0, S[i].p, k, out,
                               S[i].w, S[i].h, S[i].c) == 0) decoded++;
            else refused++;
            if (out[full] != 0x5a || out[full + 7] != 0x5a) overrun++;
        }
    }
    /* Both happen: a prefix that stops inside the scan decodes as far as
       it goes, and one that stops before it has nothing to decode.  If
       either count were zero this would be testing one path. */
    CHECK(refused > 0);
    CHECK(decoded > 0);

    copy = malloc(sizeof JPG_GRAY);
    for (k = 0; k < sizeof JPG_GRAY; k++)
        for (v = 0; v < 4; v++) {
            static const uint8_t WITH[4] = { 0x00, 0xff, 0x80, 0x01 };

            memcpy(copy, JPG_GRAY, sizeof JPG_GRAY);
            copy[k] ^= WITH[v] ? WITH[v] : (uint8_t)(copy[k] ? copy[k] : 1);
            memset(out + 256, 0x5a, 8);
            (void)gty_jpeg_decode(NULL, 0, copy, sizeof JPG_GRAY,
                                 out, 16, 16, 1);
            if (out[256] != 0x5a || out[263] != 0x5a) overrun++;
        }
    free(copy);
    CHECK(overrun == 0);
}

/* An aerial photograph as GDAL writes one: JPEG tiles holding luma and
   color differences, their tables in a tag, a transparency mask, and an
   overview of each.  R = 4x, G = 5y, B = 128.
 *
   The mask is the part that is not about JPEG.  It sits between the image
   and its overview, and the search for overviews stopped at the first
   directory that was not a halving -- so every photograph with a mask had
   one level, and OpenAerialMap's all have one. */
static void test_jpeg_geotiff(void)
{
    char       err[256] = {0};
    gty_raster *r;
    float     *tile;
    FILE      *f;
    int        band, x, y, wrong = 0, far = 0;

    gty_test_group("a geotiff whose tiles are jpeg");

    f = fopen(TMP_JPEG_TIFF, "wb");
    CHECK(f != NULL);
    if (!f) return;
    fwrite(TIF_JPEG_PHOTO, 1, sizeof TIF_JPEG_PHOTO, f);
    fclose(f);

    r = gty_geotiff_open(TMP_JPEG_TIFF, err, sizeof err);
    CHECK(r != NULL);
    if (!r) {
        printf("  (%s)\n", err);
        gty_file_remove(TMP_JPEG_TIFF);
        return;
    }
    CHECK(r->width == 64 && r->height == 48);
    CHECK(r->nbands == 3);
    CHECK(strcmp(r->dtname, "uint8") == 0);
    CHECK(strstr(r->detail, "JPEG") != NULL);
    /* The overview, past the mask. */
    if (r->nlevels != 2) printf("  %d levels\n", r->nlevels);
    CHECK(r->nlevels == 2);

    tile = malloc((size_t)r->tile_w * r->tile_h * sizeof *tile);
    for (band = 0; band < 3; band++) {
        CHECK(gty_raster_select_band(r, band) == 0);
        CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) == 0);
        for (y = 0; y < 48; y++)
            for (x = 0; x < 64; x++) {
                float got = tile[y * r->tile_w + x];
                int   want = band == 0 ? x * 4 : band == 1 ? y * 5 : 128;

                if (isnan(got)) { wrong++; continue; }
                /* Lossy, at quality 92 with the color at half size: a
                   gentle slope comes back within a few counts. */
                if (fabs(got - want) > 8) far++;
            }
        /* Past the image is missing, not the padding the last tiles hold. */
        CHECK(isnan(tile[64]));
        CHECK(isnan(tile[48 * r->tile_w]));
    }
    if (wrong || far)
        printf("  %d samples missing, %d more than 8 from the picture\n",
               wrong, far);
    CHECK(wrong == 0);
    CHECK(far == 0);

    /* The overview is a picture too: half the size, the same slopes. */
    CHECK(gty_raster_select_band(r, 0) == 0);
    if (r->nlevels == 2) {
        CHECK(gty_raster_read_tile(r, 1, 0, 0, tile) == 0);
        CHECK(fabs(tile[0] - 2) <= 10);
        CHECK(fabs(tile[20] - 162) <= 10);
        CHECK(fabs(tile[10 * r->tile_w + 31] - 250) <= 10);
    }
    free(tile);
    r->ops->close(r);

    /* A block that is not a JPEG is nodata, not a crash and not zeros:
       the first tile's bytes are overwritten and the file opened again. */
    {
        uint8_t *bad = malloc(sizeof TIF_JPEG_PHOTO);
        size_t   i, at = 0;

        memcpy(bad, TIF_JPEG_PHOTO, sizeof TIF_JPEG_PHOTO);
        /* Every tile begins with a start-of-image marker and then, having
           no tables of its own, the frame: FF D8 FF C0. */
        for (i = 0; i + 4 < sizeof TIF_JPEG_PHOTO && !at; i++)
            if (bad[i] == 0xff && bad[i + 1] == 0xd8 && bad[i + 2] == 0xff &&
                bad[i + 3] == 0xc0)
                at = i;
        CHECK(at > 0);
        bad[at + 3] = 0xc2;                 /* now it claims progressive */
        f = fopen(TMP_JPEG_TIFF, "wb");
        if (f) {
            fwrite(bad, 1, sizeof TIF_JPEG_PHOTO, f);
            fclose(f);
        }
        free(bad);
        r = gty_geotiff_open(TMP_JPEG_TIFF, err, sizeof err);
        CHECK(r != NULL);
        if (r) {
            tile = malloc((size_t)r->tile_w * r->tile_h * sizeof *tile);
            /* The whole read fails, which the cache turns into nodata and
               counts; what it must not do is hand back numbers. */
            CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) != 0);
            free(tile);
            r->ops->close(r);
        }
    }
    gty_file_remove(TMP_JPEG_TIFF);
}

void gty_tests_jpeg(void)
{
    test_jpeg_streams();
    test_jpeg_color();
    test_jpeg_damage();
    test_jpeg_geotiff();
}
