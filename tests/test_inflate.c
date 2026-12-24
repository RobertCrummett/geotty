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
                         ? gty_inflate_zlib(name##_IN, sizeof name##_IN,       \
                                           buf, cap)                          \
                         : gty_inflate(name##_IN, sizeof name##_IN, buf, cap, NULL); \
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
            int64_t r = gty_inflate_zlib(Z_TEXT_IN, k, buf, sizeof buf);
            CHECK(r < 0 || r == (int64_t)sizeof Z_TEXT_OUT);
        }
    }

    /* A destination too small is an error, not an overrun.  If this ever
       fails, the sanitizer build says so loudly rather than subtly. */
    CHECK(gty_inflate_zlib(Z_TEXT_IN, n, buf, 16) < 0);
    CHECK(gty_inflate_zlib(Z_RUNS_IN, sizeof Z_RUNS_IN, buf, 100) < 0);

    /* A corrupt zlib header. */
    copy = malloc(n);
    memcpy(copy, Z_TEXT_IN, n);
    copy[0] = 0x78 ^ 0x0f;                 /* compression method not 8 */
    CHECK(gty_inflate_zlib(copy, n, buf, sizeof buf) < 0);
    memcpy(copy, Z_TEXT_IN, n);
    copy[1] ^= 0x01;                       /* header check fails       */
    CHECK(gty_inflate_zlib(copy, n, buf, sizeof buf) < 0);
    memcpy(copy, Z_TEXT_IN, n);
    copy[1] |= 0x20;                       /* claims a dictionary      */
    CHECK(gty_inflate_zlib(copy, n, buf, sizeof buf) < 0);

    /* A corrupt Adler-32: the data decodes, and is still wrong. */
    memcpy(copy, Z_TEXT_IN, n);
    copy[n - 1] ^= 0xff;
    CHECK(gty_inflate_zlib(copy, n, buf, sizeof buf) < 0);

    /* Damage in the middle of the compressed data.  Some of these decode to
       something -- a bit flip can be a legal stream -- but none may run off
       the end of either buffer, which is what the sanitizer build checks. */
    {
        size_t k;
        for (k = 8; k < n - 4; k++) {
            memcpy(copy, Z_TEXT_IN, n);
            copy[k] ^= 0x55;
            (void)gty_inflate_zlib(copy, n, buf, sizeof buf);
        }
    }
    free(copy);

    /* Empty and near-empty input. */
    CHECK(gty_inflate_zlib(Z_TEXT_IN, 0, buf, sizeof buf) < 0);
    CHECK(gty_inflate(Z_TEXT_IN, 0, buf, sizeof buf, NULL) < 0);
    CHECK(gty_inflate_zlib(Z_TEXT_IN, 5, buf, sizeof buf) < 0);

    /* A reserved block type, in an otherwise valid first byte: final block,
       type 3. */
    {
        static const uint8_t bad[] = { 0x07, 0x00, 0x00, 0x00 };
        CHECK(gty_inflate(bad, sizeof bad, buf, sizeof buf, NULL) < 0);
    }
}

/* Building a stream by hand, which the checked-in fixtures cannot do: every
   one of them is well-formed, and refusing the ones that are not is half of
   what a decoder is for.
 *
   Two header bytes that agree.  The check bits are the whole point of this
   helper: flipping a bit in byte 0 or byte 1 of a real stream also breaks
   that sum, so a test that does so cannot say which guard refused the
   result -- which is how the compression-method and preset-dictionary checks
   came to look tested while measuring nothing.  Deleting either of them left
   the suite green. */
static void zlib_header(uint8_t *p, int cmf, int fdict)
{
    int flg;

    for (flg = 0; flg < 256; flg++) {
        if (!!(flg & 0x20) != !!fdict) continue;
        if ((((unsigned)cmf << 8) | (unsigned)flg) % 31u == 0) break;
    }
    CHECK(flg < 256);
    p[0] = (uint8_t)cmf;
    p[1] = (uint8_t)flg;
}

/* `n` bytes as stored deflate blocks of at most `blk` each, wrapped in zlib
   with a correct Adler-32.  Returns the length written. */
static size_t stored_zlib(uint8_t *out, const uint8_t *data, size_t n,
                          size_t blk)
{
    size_t   at = 2, done = 0;
    uint32_t ad;

    zlib_header(out, 0x78, 0);
    do {
        size_t take = n - done < blk ? n - done : blk;

        out[at++] = (uint8_t)(done + take == n ? 1 : 0);   /* BFINAL, stored */
        out[at++] = (uint8_t)(take & 0xff);
        out[at++] = (uint8_t)(take >> 8);
        out[at++] = (uint8_t)(~take & 0xff);
        out[at++] = (uint8_t)((~take >> 8) & 0xff);
        memcpy(out + at, data + done, take);
        at += take;
        done += take;
    } while (done < n);

    ad = gty_adler32(data, n);
    out[at++] = (uint8_t)(ad >> 24);
    out[at++] = (uint8_t)(ad >> 16);
    out[at++] = (uint8_t)(ad >> 8);
    out[at++] = (uint8_t)ad;
    return at;
}

/* The stored form, and the header, which the fixtures reach only by accident.
 *
 * Seven guards in inflate.c could be deleted with the suite still green: the
 * stored length complement, the two stored bounds checks, the multi-block
 * loop, the compression method, the preset-dictionary bit, and the check that
 * the Adler-32 lies inside the buffer.  Four of those are memory safety.
 * They were not missing tests so much as missing a fixture that is wrong on
 * purpose, in one respect at a time. */
static void test_inflate_refuses_bad_stored_blocks(void)
{
    enum { DATA = 300, BLK = 128 };
    uint8_t data[DATA], z[512], out[512];
    size_t  n, i;

    for (i = 0; i < DATA; i++) data[i] = (uint8_t)(i * 7 + 3);

    /* The good case first, or none of the refusals below means anything --
       and deliberately more than one block, so that a decoder stopping at
       the first returns a third of the data.  Every stored fixture checked
       in is one block long, which is why nothing noticed. */
    CHECK(DATA > BLK * 2);
    n = stored_zlib(z, data, DATA, BLK);
    CHECK(gty_inflate_zlib(z, n, out, sizeof out) == (int64_t)DATA);
    CHECK(memcmp(out, data, DATA) == 0);

    /* The length and its complement must agree.  It is the only integrity a
       stored block has. */
    n = stored_zlib(z, data, DATA, BLK);
    z[5] ^= 0xff;                                    /* NLEN, low byte */
    CHECK(gty_inflate_zlib(z, n, out, sizeof out) < 0);

    /* A length that runs off the end of the input -- and only the input.
       Getting this one to measure anything took three tries and both of the
       failures are worth keeping.  65535 was the obvious number and it also
       overruns the *destination*, so that check refuses it first and the
       input check could be deleted with the test still passing.  400 fits in
       `out` and not in the stream -- and still measured nothing, because a
       stack array of 512 bytes has room for the read: going past `b.len` is
       not going past the allocation, so neither the result nor the address
       sanitizer could tell.  The buffer has to be exactly the size of the
       stream before the overrun is an overrun. */
    {
        uint8_t *tight;

        n = stored_zlib(z, data, DATA, BLK);
        tight = malloc(n);
        memcpy(tight, z, n);
        tight[3] = 0x90; tight[4] = 0x01;            /* LEN  = 400     */
        tight[5] = 0x6f; tight[6] = 0xfe;            /* NLEN agrees    */
        CHECK(400 < (int)sizeof out && 400 > (int)n);
        CHECK(gty_inflate_zlib(tight, n, out, sizeof out) < 0);
        free(tight);
    }

    /* And one that would run off the end of the destination. */
    n = stored_zlib(z, data, DATA, BLK);
    CHECK(gty_inflate_zlib(z, n, out, 10) < 0);

    /* The checksum has to be inside the buffer.  Two bytes short of it is a
       truncated stream, not four bytes to be read from past the end. */
    n = stored_zlib(z, data, DATA, BLK);
    CHECK(gty_inflate_zlib(z, n - 2, out, sizeof out) < 0);

    /* A compression method that is not deflate, with header bytes that still
       agree, so this is the only reason to refuse it. */
    n = stored_zlib(z, data, DATA, BLK);
    zlib_header(z, 0x77, 0);
    CHECK(gty_inflate_zlib(z, n, out, sizeof out) < 0);

    /* A window larger than 32K, likewise. */
    n = stored_zlib(z, data, DATA, BLK);
    zlib_header(z, 0x88, 0);
    CHECK(gty_inflate_zlib(z, n, out, sizeof out) < 0);

    /* And a preset dictionary, which we do not have and cannot get. */
    n = stored_zlib(z, data, DATA, BLK);
    zlib_header(z, 0x78, 1);
    CHECK(gty_inflate_zlib(z, n, out, sizeof out) < 0);

    /* The header the helper builds really is acceptable, or every check
       above passes because the header was wrong rather than the thing it
       names. */
    n = stored_zlib(z, data, DATA, BLK);
    CHECK(gty_inflate_zlib(z, n, out, sizeof out) == (int64_t)DATA);
}

static void test_adler32(void)
{
    /* The value zlib documents for the empty string, and one computed from
       the definition for a short one. */
    CHECK(gty_adler32("", 0) == 1u);
    CHECK(gty_adler32("a", 1) == 0x00620062u);
    CHECK(gty_adler32("abc", 3) == 0x024d0127u);
    CHECK(gty_adler32("Wikipedia", 9) == 0x11E60398u);
}

void gty_tests_inflate(void)
{
    gty_test_group("inflate");
    test_inflate_streams();
    test_inflate_refuses_nonsense();
    test_inflate_refuses_bad_stored_blocks();
    test_adler32();
}
