/* test_inflate.c -- DEFLATE decompression.
 *
 * The fixtures were compressed by zlib and checked in; see
 * inflate_fixtures.h for why they are not generated here.
 */

#include "test.h"

#include <stdlib.h>
#include <string.h>

#include "util/inflate.h"

#include "inflate_fixtures.h"

#define CHECK_STREAM(name, zlib_wrapped)                                      \
    do {                                                                      \
        size_t   cap = sizeof name##_OUT;                                     \
        uint8_t *buf = malloc(cap ? cap : 1);                                 \
        int64_t  n = zlib_wrapped                                             \
                         ? sc_inflate_zlib(name##_IN, sizeof name##_IN,       \
                                           buf, cap)                          \
                         : sc_inflate(name##_IN, sizeof name##_IN, buf, cap); \
        CHECK(n == (int64_t)cap);                                             \
        if (n == (int64_t)cap)                                                \
            CHECK(memcmp(buf, name##_OUT, cap) == 0);                         \
        free(buf);                                                            \
    } while (0)

static void test_inflate_streams(void)
{
    CHECK_STREAM(Z_TEXT, 1);      /* dynamic Huffman, repeated phrases   */
    CHECK_STREAM(Z_STORED, 1);    /* level 0: stored blocks only         */
    CHECK_STREAM(Z_RUNS, 1);      /* a 1000-byte run: overlapping copies */
    CHECK_STREAM(Z_NOISE, 1);     /* incompressible                      */
    CHECK_STREAM(Z_FLOATS, 1);    /* what a compressed tile looks like   */
    CHECK_STREAM(R_TEXT, 0);      /* raw deflate, no zlib wrapper        */
    CHECK_STREAM(R_SMALL, 0);     /* small enough for the fixed tables   */
}

/* A decompressor is a parser of hostile input, so refusing bad input is as
   much of the job as decoding good input. */
static void test_inflate_refuses_nonsense(void)
{
    uint8_t  buf[4096];
    uint8_t *copy;
    size_t   n = sizeof Z_TEXT_IN;

    /* Truncation, at every length, must never be mistaken for success. */
    {
        size_t k;
        for (k = 1; k < n; k += 7) {
            int64_t r = sc_inflate_zlib(Z_TEXT_IN, k, buf, sizeof buf);
            CHECK(r < 0 || r == (int64_t)sizeof Z_TEXT_OUT);
        }
    }

    /* A destination too small is an error, not an overrun.  If this ever
       fails, the sanitiser build says so loudly rather than subtly. */
    CHECK(sc_inflate_zlib(Z_TEXT_IN, n, buf, 16) < 0);
    CHECK(sc_inflate_zlib(Z_RUNS_IN, sizeof Z_RUNS_IN, buf, 100) < 0);

    /* A corrupt zlib header. */
    copy = malloc(n);
    memcpy(copy, Z_TEXT_IN, n);
    copy[0] = 0x78 ^ 0x0f;                 /* compression method not 8 */
    CHECK(sc_inflate_zlib(copy, n, buf, sizeof buf) < 0);
    memcpy(copy, Z_TEXT_IN, n);
    copy[1] ^= 0x01;                       /* header check fails       */
    CHECK(sc_inflate_zlib(copy, n, buf, sizeof buf) < 0);
    memcpy(copy, Z_TEXT_IN, n);
    copy[1] |= 0x20;                       /* claims a dictionary      */
    CHECK(sc_inflate_zlib(copy, n, buf, sizeof buf) < 0);

    /* A corrupt Adler-32: the data decodes, and is still wrong. */
    memcpy(copy, Z_TEXT_IN, n);
    copy[n - 1] ^= 0xff;
    CHECK(sc_inflate_zlib(copy, n, buf, sizeof buf) < 0);

    /* Damage in the middle of the compressed data.  Some of these decode to
       something -- a bit flip can be a legal stream -- but none may run off
       the end of either buffer, which is what the sanitiser build checks. */
    {
        size_t k;
        for (k = 8; k < n - 4; k++) {
            memcpy(copy, Z_TEXT_IN, n);
            copy[k] ^= 0x55;
            (void)sc_inflate_zlib(copy, n, buf, sizeof buf);
        }
    }
    free(copy);

    /* Empty and near-empty input. */
    CHECK(sc_inflate_zlib(Z_TEXT_IN, 0, buf, sizeof buf) < 0);
    CHECK(sc_inflate(Z_TEXT_IN, 0, buf, sizeof buf) < 0);
    CHECK(sc_inflate_zlib(Z_TEXT_IN, 5, buf, sizeof buf) < 0);

    /* A reserved block type, in an otherwise valid first byte: final block,
       type 3. */
    {
        static const uint8_t bad[] = { 0x07, 0x00, 0x00, 0x00 };
        CHECK(sc_inflate(bad, sizeof bad, buf, sizeof buf) < 0);
    }
}

static void test_adler32(void)
{
    /* The value zlib documents for the empty string, and one computed from
       the definition for a short one. */
    CHECK(sc_adler32("", 0) == 1u);
    CHECK(sc_adler32("a", 1) == 0x00620062u);
    CHECK(sc_adler32("abc", 3) == 0x024d0127u);
    CHECK(sc_adler32("Wikipedia", 9) == 0x11E60398u);
}

void sc_tests_inflate(void)
{
    sc_test_group("inflate");
    test_inflate_streams();
    test_inflate_refuses_nonsense();
    test_adler32();
}
