/* test_deflate.c -- the compressor, checked against our own decoder.
 *
 * Round-tripping through gty_inflate proves the two agree.  It does not prove
 * the output is DEFLATE: two halves written together can share a
 * misunderstanding and be perfectly consistent about it.  What settles that is
 * the fixtures in the other direction -- inflate reads streams zlib wrote --
 * plus the manual check recorded in TESTING.md, where zlib reads what this
 * writes.
 */

#include "test.h"

#include <stdlib.h>
#include <string.h>

#include "util/deflate.h"
#include "util/inflate.h"

static void roundtrip(const uint8_t *data, size_t n, const char *what)
{
    gty_buf   z;
    uint8_t *back;
    int64_t  got;

    memset(&z, 0, sizeof z);
    gty_buf_reserve(&z, gty_deflate_bound(n));
    gty_deflate_zlib(&z, data, n);

    /* Never larger than the bound it promised, or a caller that reserved in
       advance has already been overrun. */
    CHECK(z.len <= gty_deflate_bound(n));

    back = malloc(n ? n : 1);
    got = gty_inflate_zlib(z.data, z.len, back, n);
    if (got != (int64_t)n)
        printf("  %s: %d bytes in, decoded %lld\n", what, (int)n,
               (long long)got);
    CHECK(got == (int64_t)n);
    if (got == (int64_t)n) CHECK(memcmp(back, data, n) == 0);

    free(back);
    gty_buf_free(&z);
}

static void test_deflate_roundtrip(void)
{
    size_t   n = 200000;
    uint8_t *buf = malloc(n);
    size_t   i;
    uint32_t seed = 12345;

    /* A smooth image, which is what this compressor exists for. */
    for (i = 0; i < n; i++)
        buf[i] = (uint8_t)(100 + 40 * ((i / 601) % 3) + (i % 7));
    roundtrip(buf, n, "smooth");

    /* One value everywhere: the longest possible matches, and the case an
       unbounded match chain would grind on -- a raster's nodata region. */
    memset(buf, 0x5a, n);
    roundtrip(buf, n, "flat");

    /* Incompressible: the compressor must not enlarge it past its own bound. */
    for (i = 0; i < n; i++) {
        seed = seed * 1103515245u + 12345u;
        buf[i] = (uint8_t)(seed >> 16);
    }
    roundtrip(buf, n, "noise");

    /* Every byte value, so all three ranges of the fixed literal code are
       used -- 0-143 in eight bits, 144-255 in nine. */
    for (i = 0; i < n; i++) buf[i] = (uint8_t)i;
    roundtrip(buf, n, "ramp");

    /* Repetition at a distance that exercises the far end of the distance
       codes, well past the 32 KB the window allows nothing beyond. */
    for (i = 0; i < n; i++) buf[i] = (uint8_t)((i % 30011) % 251);
    roundtrip(buf, n, "long period");

    free(buf);

    /* Sizes around the boundaries: empty, shorter than a match, and one
       either side of a byte of output. */
    {
        static const uint8_t small[] = "abcdefghijklmnop";
        size_t k;
        for (k = 0; k <= sizeof small - 1; k++) roundtrip(small, k, "small");
    }
}

/* The whole point is that the output is smaller.  A compressor that round
   trips and compresses nothing would pass every test above. */
static void test_deflate_compresses(void)
{
    size_t   n = 120000;
    uint8_t *buf = malloc(n);
    gty_buf   z;
    size_t   i;

    for (i = 0; i < n; i++)
        buf[i] = (uint8_t)(80 + 30 * ((i / 997) % 4));

    memset(&z, 0, sizeof z);
    gty_deflate_zlib(&z, buf, n);
    /* Data this regular should come out an order of magnitude smaller; the
       bound is loose enough to survive a change of strategy but tight enough
       to catch compression silently stopping. */
    CHECK(z.len < n / 8);

    gty_buf_free(&z);
    free(buf);
}

void gty_tests_deflate(void)
{
    gty_test_group("deflate");
    test_deflate_roundtrip();
    test_deflate_compresses();
}
