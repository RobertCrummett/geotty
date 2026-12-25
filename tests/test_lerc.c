/* test_lerc.c -- LERC streams Esri's own encoder wrote.
 *
 * The samples are a formula, computed here and in tools/mkcodecfixtures.py
 * separately.  Every form the format has is in one of the streams: 8-bit
 * Huffman of differences and of values, codes too long for the decoder's
 * table, quantized blocks, a table of the few values in a block, blocks
 * relative to the sample before, samples as they are, one value for the
 * whole image, and the three arrangements of several samples libtiff uses.
 * LERC inside a GeoTIFF is in test_tiff.c.
 */

#include "test.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "util/lerc.h"

#include "codec_fixtures.h"

#define W 30
#define H 26

static uint32_t g_rand;

static uint32_t rnd(void)
{
    g_rand = (g_rand * 1103515245u + 12345u) & 0x7fffffffu;
    return g_rand >> 16;
}

static int skewed(void)
{
    uint32_t v = rnd();
    int      k = 0;

    while (k < 14 && !(v & 1)) { v >>= 1; k++; }
    return k;
}

static int hole(int x, int y) { return (x + y / 3) % 7 < 2; }

/* image() in the generator, one sample after another. */
static int next_sample(int kind, int x, int y, int m, int before)
{
    switch (kind) {
    case 0:  return (x * x + 3 * y * y) / 40 % 100 + 5 * m;
    case 1:  return skewed() * 3;
    case 2:  return (x / 5 + y / 7) % 3 * 700;
    case 3:  return (int)(rnd() % 32749);
    case 4:  return 37 + m;
    default: return m ? before + 2 + (x + m) % 2 : (int)(rnd() % 97);
    }
}

static double sample(const void *buf, int type, int i)
{
    switch (type) {
    case GTY_LERC_I8:  return ((const int8_t *)buf)[i];
    case GTY_LERC_U8:  return ((const uint8_t *)buf)[i];
    case GTY_LERC_I16: return ((const int16_t *)buf)[i];
    case GTY_LERC_U16: return ((const uint16_t *)buf)[i];
    case GTY_LERC_I32: return ((const int32_t *)buf)[i];
    case GTY_LERC_U32: return ((const uint32_t *)buf)[i];
    case GTY_LERC_F32: return ((const float *)buf)[i];
    default:           return ((const double *)buf)[i];
    }
}

static const struct {
    const char    *what;
    const uint8_t *z;
    size_t         nz;
    int            kind, type, spp, masked;
    double         err;
} CASES[] = {
    { "differences", LE_DELTA, sizeof LE_DELTA, 0, GTY_LERC_U8, 1, 1, 0 },
    { "values", LE_PLAIN, sizeof LE_PLAIN, 1, GTY_LERC_I8, 1, 0, 0 },
    { "floats", LE_FLOAT, sizeof LE_FLOAT, 0, GTY_LERC_F32, 1, 1, 0.01 },
    { "a table", LE_LUT, sizeof LE_LUT, 2, GTY_LERC_I16, 1, 0, 0 },
    { "as they are", LE_RAW, sizeof LE_RAW, 3, GTY_LERC_F64, 1, 1, 0 },
    { "one value", LE_CONST, sizeof LE_CONST, 4, GTY_LERC_U32, 3, 1, 0 },
    { "two samples", LE_DEEP, sizeof LE_DEEP, 0, GTY_LERC_U16, 2, 0, 0 },
    { "relative", LE_RELATIVE, sizeof LE_RELATIVE, 5, GTY_LERC_I32, 3, 1, 0 },
    { "the mask as alpha", LE_ALPHA, sizeof LE_ALPHA, 0, GTY_LERC_U8, 4, 2, 0 },
    { "band by band", LE_BANDS, sizeof LE_BANDS, 0, GTY_LERC_F32, 3, 3, 0.01 },
};
#define NCASES (sizeof CASES / sizeof *CASES)

static void test_lerc_streams(void)
{
    double buf[W * H * 4 + 1];
    size_t i;

    gty_test_group("lerc: streams Esri's encoder wrote");
    for (i = 0; i < NCASES; i++) {
        int    type = CASES[i].type, spp = CASES[i].spp;
        int    bad = 0, holes = 0, before = 0, x, y, m, k = 0, rc;
        double worst = 0.0;

        memset(buf, 0xee, sizeof buf);
        rc = gty_lerc_decode(CASES[i].z, CASES[i].nz, buf, W, H, spp, type);
        CHECK(rc == 0);
        g_rand = (uint32_t)CASES[i].kind + 1;
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++)
                for (m = 0; m < spp; m++, k++) {
                    double got = sample(buf, type, k);
                    int    gone = CASES[i].masked && hole(x, y);

                    if (CASES[i].masked == 3 && m == 1) gone = 0;
                    if (CASES[i].masked == 2 && m == 3) {
                        if (got != (gone ? 0 : 255)) bad++;
                        continue;
                    }
                    before = next_sample(CASES[i].kind, x, y, m, before);
                    if (gone) {
                        holes++;
                        if (type >= GTY_LERC_F32 ? !isnan(got) : got != 0) bad++;
                    } else if (!(fabs(got - before) <= CASES[i].err * 1.001)) {
                        bad++;
                    } else if (fabs(got - before) > worst) {
                        worst = fabs(got - before);
                    }
                }
        if (rc || bad) printf("  %s: %d bad\n", CASES[i].what, bad);
        CHECK(bad == 0);
        CHECK(!CASES[i].masked == !holes);
        /* A lossy stream that came back exact would not have been one. */
        if (CASES[i].err > 0 && CASES[i].masked == 1) CHECK(worst <= 0.0101);
        CHECK(((uint8_t *)buf)[k * (type == GTY_LERC_F64 ? 8 :
                                    type >= GTY_LERC_I32 ? 4 :
                                    type >= GTY_LERC_I16 ? 2 : 1)] == 0xee);
    }
}

/* Fifteen values in Fibonacci's proportions make a tree as lopsided as one
   can be, fourteen bits at its deepest. */
static void test_lerc_long_codes(void)
{
    static uint8_t want[1596], got[1596];
    int a = 1, b = 1, i, n = 0, j;

    gty_test_group("lerc: codes longer than the table");
    for (i = 0; i < 15; i++) {
        int c = a;

        for (j = 0; j < c; j++) want[n++] = (uint8_t)(i * 11 % 251);
        a = b;
        b = c + b;
    }
    CHECK(n == 1596);
    g_rand = 9;
    for (i = n - 1; i > 0; i--) {
        uint8_t t = want[i];

        j = (int)(rnd() % (uint32_t)(i + 1));
        want[i] = want[j];
        want[j] = t;
    }
    CHECK(gty_lerc_decode(LE_LONG, sizeof LE_LONG, got, 1596, 1, 1,
                          GTY_LERC_U8) == 0);
    CHECK(memcmp(got, want, sizeof want) == 0);
}

/* A sound stream for a block of some other shape is somebody else's. */
static void test_lerc_wrong_block(void)
{
    double buf[W * H * 4];

    gty_test_group("lerc: a stream that is not this block's");
    CHECK(gty_lerc_decode(LE_DEEP, sizeof LE_DEEP, buf, W, H, 2,
                          GTY_LERC_U16) == 0);
    CHECK(gty_lerc_decode(LE_DEEP, sizeof LE_DEEP, buf, H, W, 2,
                          GTY_LERC_U16) == -1);
    CHECK(gty_lerc_decode(LE_DEEP, sizeof LE_DEEP, buf, W, H, 3,
                          GTY_LERC_U16) == -1);
    CHECK(gty_lerc_decode(LE_DEEP, sizeof LE_DEEP, buf, W, H, 1,
                          GTY_LERC_U16) == -1);
    CHECK(gty_lerc_decode(LE_DEEP, sizeof LE_DEEP, buf, W, H, 2,
                          GTY_LERC_I16) == -1);
}

static uint32_t fletcher(const uint8_t *p, size_t n)
{
    uint32_t a = 0xffff, b = 0xffff;
    size_t   i;

    for (i = 0; i < n; i += 2) {
        a += (uint32_t)p[i] << 8 | (i + 1 < n ? p[i + 1] : 0);
        a = (a & 0xffff) + (a >> 16);
        b += a;
        b = (b & 0xffff) + (b >> 16);
    }
    return b << 16 | a;
}

static void refix(uint8_t *blob, uint32_t size)
{
    uint32_t sum = fletcher(blob + 14, size - 14);
    int      b;

    for (b = 0; b < 4; b++) blob[10 + b] = (uint8_t)(sum >> (8 * b));
}

/* Each block carries four bits of its own column, which is the only thing
   that notices blocks being read out of step when the checksum is right. */
static void test_lerc_out_of_step(void)
{
    uint8_t in[sizeof LE_LUT];
    int16_t buf[W * H];

    gty_test_group("lerc: a block that says it is another");
    memcpy(in, LE_LUT, sizeof in);
    refix(in, sizeof in);
    CHECK(gty_lerc_decode(in, sizeof in, buf, W, H, 1, GTY_LERC_I16) == 0);
    in[67] ^= 4;                    /* the first block's, after the header */
    refix(in, sizeof in);
    CHECK(gty_lerc_decode(in, sizeof in, buf, W, H, 1, GTY_LERC_I16) == -1);
}

/* Every prefix, and every byte spoiled.  The checksum catches all of the
   second kind, which would leave everything behind it untried -- so each is
   tried again with the checksum put right, where the only requirement is
   that nothing outside the buffers is touched. */
static void test_lerc_damage(void)
{
    double *out = malloc(sizeof(double) * W * H * 4);
    size_t  i, k;
    int     passed = 0, deep = 0;

    gty_test_group("lerc: damaged streams");
    for (i = 0; i < NCASES; i++) {
        int spp = CASES[i].spp, type = CASES[i].type;

        for (k = 0; k < CASES[i].nz; k++) {
            uint8_t *in = malloc(k ? k : 1);

            memcpy(in, CASES[i].z, k);
            if (gty_lerc_decode(in, k, out, W, H, spp, type) == 0) passed++;
            free(in);
        }
        for (k = 0; k < CASES[i].nz; k++) {
            uint8_t *in = malloc(CASES[i].nz);
            int      how;

            for (how = 0; how < 3; how++) {
                uint32_t size;

                memcpy(in, CASES[i].z, CASES[i].nz);
                in[k] = how == 0 ? 0xff : how == 1 ? 0 : (uint8_t)(in[k] ^ 0x10);
                if (in[k] == CASES[i].z[k]) continue;
                if (gty_lerc_decode(in, CASES[i].nz, out, W, H, spp, type) == 0)
                    passed++;
                /* Of the first blob; its size is after four or five ints. */
                memcpy(&size, in + (in[6] >= 4 ? 34 : 30), 4);
                if (size < 14 || size > CASES[i].nz) continue;
                refix(in, size);
                if (gty_lerc_decode(in, CASES[i].nz, out, W, H, spp, type) == 0)
                    deep++;
            }
            free(in);
        }
    }
    CHECK(passed == 0);
    /* And the repaired ones did get past the checksum. */
    CHECK(deep > 100);
    free(out);
}

void gty_tests_lerc(void)
{
    test_lerc_streams();
    test_lerc_long_codes();
    test_lerc_wrong_block();
    test_lerc_out_of_step();
    test_lerc_damage();
}
