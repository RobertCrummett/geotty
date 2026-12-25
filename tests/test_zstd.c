/* test_zstd.c -- Zstandard streams the reference encoder wrote.
 *
 * What they decode to is a formula, computed here and in
 * tools/mkcodecfixtures.py separately, so no part of the chain is this
 * decoder agreeing with itself.  Between them the streams use raw, RLE and
 * compressed blocks, one and four Huffman streams, weights sent both ways,
 * tables that are predefined, sent, repeated and a single code, repeat
 * offsets, and a second block that goes on using the first one's tree.
 */

#include "test.h"

#include <stdlib.h>
#include <string.h>

#include "util/zstd.h"

#include "codec_fixtures.h"

static uint32_t g_rand;

static uint32_t rnd(void)
{
    g_rand = (g_rand * 1103515245u + 12345u) & 0x7fffffffu;
    return g_rand >> 16;
}

static uint8_t skewed(void)
{
    uint32_t v = rnd();
    uint8_t  k = 0;

    while (k < 14 && !(v & 1)) { v >>= 1; k++; }
    return k;
}

/* The same bytes as data() in the generator. */
static void fill(int kind, uint8_t *out, size_t n)
{
    static const char *WORDS[8] = {
        "north ", "south ", "easting ", "gamma ", "of ", "potassium ",
        "thorium ", "uranium "
    };
    size_t i = 0;
    int    v = 1000;

    g_rand = (uint32_t)kind + 1;
    while (i < n) {
        switch (kind) {
        case 0: out[i++] = (uint8_t)rnd(); break;
        case 1: out[i++] = 7; break;
        case 2: out[i++] = (uint8_t)(65 + skewed()); break;
        case 3: {
            const char *w = WORDS[rnd() & 7];

            while (*w && i < n) out[i++] = (uint8_t)*w++;
            break;
        }
        case 4:
            v += (int)(rnd() % 7) - 3;
            out[i++] = (uint8_t)v;
            out[i++] = (uint8_t)(v >> 8);
            break;
        case 6: {
            static const size_t D[3] = { 17, 43, 91 };
            size_t d;
            int    left;

            while (i < 100) out[i++] = (uint8_t)rnd();
            d = D[rnd() % 3];
            for (left = 5 + (int)(rnd() % 6); left > 0 && i < n; left--, i++)
                out[i] = out[i - d];
            if (i < n) out[i++] = (uint8_t)rnd();
            break;
        }
        default:
            if (i < 1500 || i >= 131500) out[i] = (uint8_t)(65 + skewed());
            else                         out[i] = out[i - 1500];
            i++;
            break;
        }
    }
}

static const struct {
    const char    *what;
    const uint8_t *z;
    size_t         nz;
    int            kind;
    size_t         n;
    int            sum;             /* ends in a checksum */
} CASES[] = {
    { "noise",          ZS_NOISE,   sizeof ZS_NOISE,   0, 60,     1 },
    { "one byte",       ZS_SAME,    sizeof ZS_SAME,    1, 70000,  0 },
    { "few symbols",    ZS_FEW,     sizeof ZS_FEW,     2, 200,    0 },
    { "four streams",   ZS_FEW4,    sizeof ZS_FEW4,    2, 2400,   1 },
    { "words",          ZS_WORDS,   sizeof ZS_WORDS,   3, 3000,   1 },
    { "a profile",      ZS_PROFILE, sizeof ZS_PROFILE, 4, 1200,   0 },
    { "three offsets",  ZS_THREE,   sizeof ZS_THREE,   6, 600,    0 },
    { "two blocks",     ZS_TWO,     sizeof ZS_TWO,     5, 134000, 1 },
};
#define NCASES (sizeof CASES / sizeof *CASES)
#define BIGGEST 134000

static void test_zstd_streams(void)
{
    uint8_t *want = malloc(BIGGEST), *got = malloc(BIGGEST + 1);
    size_t   i;

    gty_test_group("zstd: streams the reference encoder wrote");
    for (i = 0; i < NCASES; i++) {
        int64_t n;

        fill(CASES[i].kind, want, CASES[i].n);
        got[CASES[i].n] = 0xee;
        n = gty_zstd_decode(CASES[i].z, CASES[i].nz, got, CASES[i].n);
        if (n != (int64_t)CASES[i].n)
            printf("  %s gave %lld\n", CASES[i].what, (long long)n);
        CHECK(n == (int64_t)CASES[i].n);
        CHECK(memcmp(got, want, CASES[i].n) == 0);
        CHECK(got[CASES[i].n] == 0xee);
        /* One byte less room is a refusal, not a shorter answer. */
        CHECK(gty_zstd_decode(CASES[i].z, CASES[i].nz, got,
                              CASES[i].n - 1) == -1);
    }
    free(want);
    free(got);
}

/* What goes round the blocks: frames end to end, frames to skip, a
   dictionary that is not here, a checksum that does not agree. */
static void test_zstd_frames(void)
{
    static const uint8_t SKIP[12] = {
        0x53, 0x2a, 0x4d, 0x18, 4, 0, 0, 0, 'a', 'b', 'c', 'd'
    };
    uint8_t in[512], out[600], want[200];
    size_t  n = sizeof ZS_FEW, at = 0;

    gty_test_group("zstd: frames");
    fill(2, want, sizeof want);

    memcpy(in + at, SKIP, sizeof SKIP);  at += sizeof SKIP;
    memcpy(in + at, ZS_FEW, n);          at += n;
    memcpy(in + at, SKIP, sizeof SKIP);  at += sizeof SKIP;
    memcpy(in + at, ZS_FEW, n);          at += n;
    CHECK(gty_zstd_decode(in, at, out, sizeof out) == 400);
    CHECK(memcmp(out, want, 200) == 0 && memcmp(out + 200, want, 200) == 0);
    /* Bytes after the last frame are padding, as they are to the inflate. */
    memset(in + at, 0, 8);
    CHECK(gty_zstd_decode(in, at + 8, out, sizeof out) == 400);
    /* A skippable frame longer than what is left. */
    in[4] = 0xff;
    in[5] = 0xff;
    CHECK(gty_zstd_decode(in, at, out, sizeof out) == -1);
    /* Nothing but frames to skip is not data. */
    CHECK(gty_zstd_decode(SKIP, sizeof SKIP, out, sizeof out) == -1);
    CHECK(gty_zstd_decode(in, 0, out, sizeof out) == -1);

    /* The same frame asking for dictionary 7: one more byte of header. */
    memcpy(in, ZS_FEW, 5);
    in[4] |= 1;
    in[5] = 7;
    memcpy(in + 6, ZS_FEW + 5, n - 5);
    CHECK(gty_zstd_decode(in, n + 1, out, sizeof out) == -1);
    in[5] = 0;                          /* number none is no dictionary */
    CHECK(gty_zstd_decode(in, n + 1, out, sizeof out) == 200);

    /* A first block that says "the tree I had before".  It has no literals
       to decode with it, so that nothing else can be what refuses it. */
    {
        static const uint8_t TREELESS[14] = {
            0x28, 0xb5, 0x2f, 0xfd, 0x20, 0, 0x2d, 0, 0, 0x03, 0x40, 0, 1, 0
        };

        CHECK(gty_zstd_decode(TREELESS, sizeof TREELESS, out, sizeof out) == -1);
    }

    /* The checksum, and only the checksum, wrong. */
    memcpy(in, ZS_NOISE, sizeof ZS_NOISE);
    CHECK(gty_zstd_decode(in, sizeof ZS_NOISE, out, sizeof out) == 60);
    in[sizeof ZS_NOISE - 1] ^= 1;
    CHECK(gty_zstd_decode(in, sizeof ZS_NOISE, out, sizeof out) == -1);
}

/* Every prefix, and every byte spoiled three ways.  The input is copied to
   an allocation of its own exact size so that the address sanitizer sees a
   read one past it. */
static void test_zstd_damage(void)
{
    uint8_t *out = malloc(BIGGEST), *want = malloc(BIGGEST);
    size_t   i, k;
    int      short_ok = 0, sum_ok = 0;

    gty_test_group("zstd: damaged streams");
    for (i = 0; i < NCASES; i++) {
        fill(CASES[i].kind, want, CASES[i].n);
        for (k = 0; k < CASES[i].nz; k++) {
            uint8_t *in = malloc(k ? k : 1);

            memcpy(in, CASES[i].z, k);
            if (gty_zstd_decode(in, k, out, CASES[i].n) >= 0) short_ok++;
            free(in);
        }
        for (k = 0; k < CASES[i].nz; k++) {
            uint8_t *in = malloc(CASES[i].nz);
            int      how;

            for (how = 0; how < 3; how++) {
                int64_t n;

                memcpy(in, CASES[i].z, CASES[i].nz);
                in[k] = how == 0 ? 0xff : how == 1 ? 0 : (uint8_t)(in[k] ^ 0x10);
                if (in[k] == CASES[i].z[k]) continue;
                n = gty_zstd_decode(in, CASES[i].nz, out, CASES[i].n);
                CHECK(n >= -1 && n <= (int64_t)CASES[i].n);
                /* Past the header, which can turn the checksum off.  A few
                   bits in a stream mean nothing, so one that still gives
                   the right answer was not wrong. */
                if (CASES[i].sum && k > 8 && n >= 0 &&
                    memcmp(out, want, CASES[i].n) != 0)
                    sum_ok++;
            }
            free(in);
        }
    }
    CHECK(short_ok == 0);
    CHECK(sum_ok == 0);
    free(want);
    free(out);
}

void gty_tests_zstd(void)
{
    test_zstd_streams();
    test_zstd_frames();
    test_zstd_damage();
}
