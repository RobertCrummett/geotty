/* test_lzw.c -- the LZW variant TIFF uses. */

#include "test.h"

#include <stdlib.h>
#include <string.h>

#include "util/lzw.h"

#include "lzw_fixtures.h"

#define N (LZW_W * LZW_H)

static void check_image(const uint8_t *in, size_t inlen, int smooth)
{
    uint8_t *out = malloc(N + 16);
    int64_t  n;
    int      x, y, bad = 0;

    n = gty_lzw_decode(in, inlen, out, N + 16);
    CHECK(n == N);
    if (n != N) { free(out); return; }

    for (y = 0; y < LZW_H; y++)
        for (x = 0; x < LZW_W; x++) {
            uint8_t want = smooth ? LZW_SMOOTH_AT(x, y) : LZW_RUNS_AT(x, y);
            if (out[y * LZW_W + x] != want) bad++;
        }
    CHECK(bad == 0);
    free(out);
}

static void test_lzw_images(void)
{
    check_image(LZW_SMOOTH_IN, sizeof LZW_SMOOTH_IN, 1);
    check_image(LZW_RUNS_IN, sizeof LZW_RUNS_IN, 0);
}

/* Decoding is parsing hostile input, and the failure modes that matter are
   the quiet ones: a table entry that points at itself, a code that has not
   been defined, output that does not fit. */
static void test_lzw_refuses_nonsense(void)
{
    uint8_t *out = malloc(N + 16);
    uint8_t *copy = malloc(sizeof LZW_SMOOTH_IN);
    size_t   len = sizeof LZW_SMOOTH_IN, k;

    /* A destination too small is an error rather than an overrun. */
    CHECK(gty_lzw_decode(LZW_SMOOTH_IN, len, out, 100) < 0);
    CHECK(gty_lzw_decode(LZW_SMOOTH_IN, len, out, 0) < 0);

    /* Truncation gives a short result, never a long one, and never a crash:
       a stream that simply stops is what a truncated file looks like. */
    for (k = 1; k < len; k += 37) {
        int64_t n = gty_lzw_decode(LZW_SMOOTH_IN, k, out, N + 16);
        CHECK(n <= N);
    }

    /* Damage anywhere in the stream.  Some of it decodes to something -- LZW
       has no checksum and a flipped bit is usually a legal code -- and what
       comes out can be longer than the original, since a corrupted code can
       name a longer string.  What must never happen is a write past the end
       of the buffer, which the sanitizer build checks, or a length beyond the
       one the caller allowed. */
    for (k = 0; k < len; k += 13) {
        int64_t n;
        memcpy(copy, LZW_SMOOTH_IN, len);
        copy[k] ^= 0x40;
        n = gty_lzw_decode(copy, len, out, N + 16);
        CHECK(n <= (int64_t)(N + 16));
    }

    /* An empty stream decodes to nothing, rather than to an error: a tile of
       no bytes is a broken file, but that is the caller's judgment. */
    CHECK(gty_lzw_decode(LZW_SMOOTH_IN, 0, out, N) == 0);

    free(copy);
    free(out);
}

void gty_tests_lzw(void)
{
    gty_test_group("lzw");
    test_lzw_images();
    test_lzw_refuses_nonsense();
}
