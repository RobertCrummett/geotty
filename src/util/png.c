/* png.c -- just enough PNG to hand a framebuffer to a terminal.
 *
 * The iTerm2 image protocol takes an image *file*, not raw pixels, so
 * something has to produce one.  A PNG is a signature, three chunks and two
 * checksums, and the compressed stream may legally consist entirely of stored
 * (uncompressed) deflate blocks -- so a complete, conformant encoder is about
 * a hundred lines and needs no zlib.
 *
 * Nothing here compresses.  The output is a little larger than the raw pixels
 * rather than smaller, which is the wrong trade for a file on disk and the
 * right one for a frame that has to be produced sixty times a second: a
 * terminal image is written once and read once, and the cost that matters is
 * the time to produce it.
 *
 * Bytes still matter, though, because the terminal has to read them: see
 * sc_png_encode_paletted, which sends a byte a pixel and a table of colours
 * instead of three bytes a pixel, for a third of the payload at about the
 * same price.  That is not compression -- it is not sending what was never
 * there.
 *
 * Two ways of making the paletted encoder faster were tried and neither
 * worked.  Both are written down because both look obviously right, and an
 * idea that looks obviously right gets tried again by whoever comes next.
 * The measurements are at 2640x1419 -- a real frame at a real terminal cell
 * -- where this encoder takes 15.1 ms.
 *
 * Keeping the two working buffers between frames rather than allocating
 * about 3.75 MB of each every time: 15.1 ms to 14.6.  Three per cent, and
 * the price is a pure function turning into one with state in it.  The
 * operating system is evidently better at handing back a page it has just
 * taken than the arithmetic suggests.
 *
 * Checking the previous pixel's colour before hashing, on the theory that a
 * colourmapped raster comes in runs: 15.1 ms to 16.5.  Worse.  A smooth ramp
 * over noisy data changes colour at nearly every pixel, so the extra compare
 * almost never hits and the branch never predicts.  The runs were assumed
 * and were not there.
 *
 * What that leaves is that the per-pixel work here is close to its floor for
 * this data, and the frame's real cost is elsewhere: writing the bytes, at
 * three fifths of the frame.  See gfx_iterm.c.
 */

#include "util/png.h"

#include <string.h>

#include "util/deflate.h"

#define STORED_MAX 65535        /* a deflate stored block cannot exceed this */

static uint32_t crc_table[8][256];
static int      crc_ready;

/* Slicing by eight.
 *
 * A byte-at-a-time CRC is one table lookup per byte, and a frame's IDAT is
 * five megabytes: measured at 7.3 ms of the 12.2 ms the iTerm2 backend spent
 * encoding a 1760x989 frame, which is most of a frame budget spent on a
 * checksum.  Consuming eight bytes per iteration off eight tables costs eight
 * lookups and one exclusive-or chain instead of eight dependent ones, and the
 * table is 8 KB rather than 1 KB.
 *
 * The bytes are assembled explicitly rather than loaded as a word, so this
 * says the same thing on either byte order.  The answer is checked against a
 * bit-by-bit reference in the test suite, which is what makes a rewrite of
 * something like this safe to do at all. */
static void crc_init(void)
{
    uint32_t n, k;

    for (n = 0; n < 256; n++) {
        uint32_t c = n;
        for (k = 0; k < 8; k++)
            c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
        crc_table[0][n] = c;
    }
    for (n = 0; n < 256; n++) {
        uint32_t c = crc_table[0][n];
        for (k = 1; k < 8; k++) {
            c = crc_table[0][c & 0xff] ^ (c >> 8);
            crc_table[k][n] = c;
        }
    }
    crc_ready = 1;
}

static uint32_t crc32_of(const uint8_t *p, size_t n, uint32_t c)
{
    if (!crc_ready) crc_init();

    while (n >= 8) {
        uint32_t a = c ^ ((uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                          ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
        uint32_t b = (uint32_t)p[4] | ((uint32_t)p[5] << 8) |
                     ((uint32_t)p[6] << 16) | ((uint32_t)p[7] << 24);

        c = crc_table[7][ a        & 0xff] ^
            crc_table[6][(a >>  8) & 0xff] ^
            crc_table[5][(a >> 16) & 0xff] ^
            crc_table[4][(a >> 24) & 0xff] ^
            crc_table[3][ b        & 0xff] ^
            crc_table[2][(b >>  8) & 0xff] ^
            crc_table[1][(b >> 16) & 0xff] ^
            crc_table[0][(b >> 24) & 0xff];
        p += 8;
        n -= 8;
    }
    while (n--) c = crc_table[0][(c ^ *p++) & 0xff] ^ (c >> 8);
    return c;
}

static void put_be32(sc_buf *b, uint32_t v)
{
    uint8_t t[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16),
                     (uint8_t)(v >> 8),  (uint8_t)v };
    sc_buf_append(b, t, 4);
}

/* A chunk is length, type, data, then the CRC of type and data together. */
static void put_chunk(sc_buf *b, const char *type,
                      const uint8_t *data, size_t n)
{
    uint32_t c;

    put_be32(b, (uint32_t)n);
    sc_buf_append(b, type, 4);
    if (n) sc_buf_append(b, data, n);
    c = crc32_of((const uint8_t *)type, 4, 0xffffffffu);
    if (n) c = crc32_of(data, n, c);
    put_be32(b, c ^ 0xffffffffu);
}

/* Adler-32 in blocks.  65521 is prime and the sums cannot overflow 32 bits
   within 5552 bytes, so the two modulos come out of the inner loop entirely.
   That was once described here as making this cost nothing next to the memcpy
   beside it, which was optimism: measured by stubbing it out, it is 1.0 ms of
   the 6.5 a 1760x989 frame takes to encode for the iTerm2 backend. */
static void adler_update(uint32_t *pa, uint32_t *pb, const uint8_t *p, size_t n)
{
    uint32_t a = *pa, b = *pb;

    while (n) {
        size_t k = n < 5552 ? n : 5552;
        n -= k;
        /* Left as a byte at a time on purpose.  Unrolling sixteen at a time,
           which is what zlib does, was tried here and measured at 6.50-6.67 ms
           against 6.54 -- no change.  Nothing in this loop vectorises: each b
           depends on the a before it and each a on the byte before that, so
           the dependency chain is the floor and the loop bookkeeping was never
           the cost. */
        while (k--) { a += *p++; b += a; }
        a %= 65521;
        b %= 65521;
    }
    *pa = a;
    *pb = b;
}

void sc_png_encode(sc_buf *out, const uint8_t *rgb, int w, int h)
{
    static const uint8_t SIG[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    static const uint8_t FILTER_NONE = 0;
    const size_t row = (size_t)w * 3;
    const size_t raw = (row + 1) * (size_t)h;     /* a filter byte per row */
    uint8_t ihdr[13];
    uint8_t *idat;
    size_t   ip = 0, left = raw, col = 0;
    int      y = 0, need_filter = 1;
    uint32_t a = 1, b = 0;

    if (w <= 0 || h <= 0) return;

    sc_buf_append(out, SIG, sizeof SIG);

    ihdr[0] = (uint8_t)(w >> 24); ihdr[1] = (uint8_t)(w >> 16);
    ihdr[2] = (uint8_t)(w >> 8);  ihdr[3] = (uint8_t)w;
    ihdr[4] = (uint8_t)(h >> 24); ihdr[5] = (uint8_t)(h >> 16);
    ihdr[6] = (uint8_t)(h >> 8);  ihdr[7] = (uint8_t)h;
    ihdr[8]  = 8;    /* bits per channel                  */
    ihdr[9]  = 2;    /* colour type 2: truecolour RGB     */
    ihdr[10] = 0;    /* compression: deflate              */
    ihdr[11] = 0;    /* filter method 0                   */
    ihdr[12] = 0;    /* not interlaced                    */
    put_chunk(out, "IHDR", ihdr, sizeof ihdr);

    /* zlib header, then the filtered scanlines as stored deflate blocks, then
       the adler32 of the *uncompressed* data -- which is the scanlines, not
       the block headers interleaved with them. */
    idat = sc_xmalloc(2 + raw + (raw / STORED_MAX + 1) * 5 + 4);
    idat[ip++] = 0x78;      /* deflate, 32K window            */
    idat[ip++] = 0x01;      /* chosen so the pair divides 31  */

    while (left > 0) {
        size_t take = left < STORED_MAX ? left : STORED_MAX;
        size_t rem = take;

        idat[ip++] = (uint8_t)(take == left ? 1 : 0);   /* BFINAL, stored */
        idat[ip++] = (uint8_t)(take & 0xff);
        idat[ip++] = (uint8_t)(take >> 8);
        idat[ip++] = (uint8_t)(~take & 0xff);
        idat[ip++] = (uint8_t)((~take >> 8) & 0xff);

        while (rem > 0) {
            size_t chunk;

            if (need_filter) {
                idat[ip++] = FILTER_NONE;
                adler_update(&a, &b, &FILTER_NONE, 1);
                need_filter = 0;
                col = 0;
                rem--;
                continue;
            }
            chunk = row - col;
            if (chunk > rem) chunk = rem;
            memcpy(idat + ip, rgb + (size_t)y * row + col, chunk);
            adler_update(&a, &b, rgb + (size_t)y * row + col, chunk);
            ip += chunk;
            col += chunk;
            rem -= chunk;
            if (col == row) { need_filter = 1; y++; }
        }
        left -= take;
    }

    idat[ip++] = (uint8_t)(b >> 8);
    idat[ip++] = (uint8_t)b;
    idat[ip++] = (uint8_t)(a >> 8);
    idat[ip++] = (uint8_t)a;

    put_chunk(out, "IDAT", idat, ip);
    free(idat);

    put_chunk(out, "IEND", NULL, 0);
}

void sc_png_encode_compressed(sc_buf *out, const uint8_t *rgb, int w, int h)
{
    static const uint8_t SIG[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    const size_t row = (size_t)w * 3;
    uint8_t  ihdr[13];
    uint8_t *filtered;
    sc_buf   z;
    int      y;

    if (w <= 0 || h <= 0) return;

    sc_buf_append(out, SIG, sizeof SIG);
    ihdr[0] = (uint8_t)(w >> 24); ihdr[1] = (uint8_t)(w >> 16);
    ihdr[2] = (uint8_t)(w >> 8);  ihdr[3] = (uint8_t)w;
    ihdr[4] = (uint8_t)(h >> 24); ihdr[5] = (uint8_t)(h >> 16);
    ihdr[6] = (uint8_t)(h >> 8);  ihdr[7] = (uint8_t)h;
    ihdr[8]  = 8;
    ihdr[9]  = 2;
    ihdr[10] = 0;
    ihdr[11] = 0;
    ihdr[12] = 0;
    put_chunk(out, "IHDR", ihdr, sizeof ihdr);

    /* Filter type 1, "Sub": each byte less the one three back, which is the
       same channel of the pixel to its left.  It costs one pass and turns a
       smooth image into mostly small numbers, which is most of what a simple
       compressor can take advantage of. */
    filtered = sc_xmalloc((row + 1) * (size_t)h);
    for (y = 0; y < h; y++) {
        uint8_t       *d = filtered + (row + 1) * (size_t)y;
        const uint8_t *s2 = rgb + row * (size_t)y;
        size_t         i;

        d[0] = 1;
        for (i = 0; i < row; i++)
            d[1 + i] = (uint8_t)(s2[i] - (i >= 3 ? s2[i - 3] : 0));
    }

    memset(&z, 0, sizeof z);
    sc_buf_reserve(&z, sc_deflate_bound((row + 1) * (size_t)h));
    sc_deflate_zlib(&z, filtered, (row + 1) * (size_t)h);
    put_chunk(out, "IDAT", (const uint8_t *)z.data, z.len);
    sc_buf_free(&z);
    free(filtered);

    put_chunk(out, "IEND", NULL, 0);
}

/* ------------------------------------------------------------- palette */

/* A frame from this program comes from a 256-entry colormap plus a few fixed
   overlay colours, so it very nearly always fits a palette -- 251 distinct
   colours in a real 1760x989 frame with the bar and the scale on.  One byte a
   pixel instead of three is worth having because a frame costs far more to
   write to the terminal than to build.
 *
 * The hash is the one the Sixel backend uses, for the same reason: three
 * bytes of key, a multiply, and linear probing in a table that fits in L1. */
#define PAL_HASH 1024u          /* power of two, comfortably over 256 */

int sc_png_encode_paletted(sc_buf *out, const uint8_t *rgb, int w, int h)
{
    static const uint8_t SIG[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    static const uint8_t FILTER_NONE = 0;
    const size_t npx = (size_t)w * (size_t)h;
    const size_t raw = ((size_t)w + 1) * (size_t)h;   /* a filter byte a row */
    uint32_t hash[PAL_HASH];
    uint8_t  hval[PAL_HASH];
    uint8_t  pal[256][3];
    uint8_t  ihdr[13];
    uint8_t *idx, *idat;
    size_t   i, ip = 0, left, col = 0;
    int      npal = 0, y = 0, need_filter = 1;
    uint32_t a = 1, b = 0;

    if (w <= 0 || h <= 0) return -1;

    idx = sc_xmalloc(npx);
    memset(hash, 0, sizeof hash);

    for (i = 0; i < npx; i++) {
        const uint8_t *p = rgb + i * 3;
        uint32_t key = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
        uint32_t probe = (key * 2654435761u) & (PAL_HASH - 1);

        for (;;) {
            if (hash[probe] == 0) {
                if (npal >= 256) { free(idx); return -1; }   /* too many */
                hash[probe] = key + 1;      /* + 1, so 0 means empty */
                hval[probe] = (uint8_t)npal;
                pal[npal][0] = p[0];
                pal[npal][1] = p[1];
                pal[npal][2] = p[2];
                npal++;
                break;
            }
            if (hash[probe] == key + 1) break;
            probe = (probe + 1) & (PAL_HASH - 1);
        }
        idx[i] = hval[probe];
    }

    sc_buf_append(out, SIG, sizeof SIG);

    ihdr[0] = (uint8_t)(w >> 24); ihdr[1] = (uint8_t)(w >> 16);
    ihdr[2] = (uint8_t)(w >> 8);  ihdr[3] = (uint8_t)w;
    ihdr[4] = (uint8_t)(h >> 24); ihdr[5] = (uint8_t)(h >> 16);
    ihdr[6] = (uint8_t)(h >> 8);  ihdr[7] = (uint8_t)h;
    ihdr[8]  = 8;    /* bits per index                    */
    ihdr[9]  = 3;    /* colour type 3: palette            */
    ihdr[10] = 0;
    ihdr[11] = 0;
    ihdr[12] = 0;
    put_chunk(out, "IHDR", ihdr, sizeof ihdr);
    put_chunk(out, "PLTE", pal[0], (size_t)npal * 3);

    /* The same stored-deflate framing as the truecolour encoder, over one
       byte a pixel rather than three. */
    left = raw;
    idat = sc_xmalloc(2 + raw + (raw / STORED_MAX + 1) * 5 + 4);
    idat[ip++] = 0x78;
    idat[ip++] = 0x01;

    while (left > 0) {
        size_t take = left < STORED_MAX ? left : STORED_MAX;
        size_t rem = take;

        idat[ip++] = (uint8_t)(take == left ? 1 : 0);
        idat[ip++] = (uint8_t)(take & 0xff);
        idat[ip++] = (uint8_t)(take >> 8);
        idat[ip++] = (uint8_t)(~take & 0xff);
        idat[ip++] = (uint8_t)((~take >> 8) & 0xff);

        while (rem > 0) {
            size_t chunk;

            if (need_filter) {
                idat[ip++] = FILTER_NONE;
                adler_update(&a, &b, &FILTER_NONE, 1);
                need_filter = 0;
                col = 0;
                rem--;
                continue;
            }
            chunk = (size_t)w - col;
            if (chunk > rem) chunk = rem;
            memcpy(idat + ip, idx + (size_t)y * w + col, chunk);
            adler_update(&a, &b, idx + (size_t)y * w + col, chunk);
            ip += chunk;
            col += chunk;
            rem -= chunk;
            if (col == (size_t)w) { need_filter = 1; y++; }
        }
        left -= take;
    }

    idat[ip++] = (uint8_t)(b >> 8);
    idat[ip++] = (uint8_t)b;
    idat[ip++] = (uint8_t)(a >> 8);
    idat[ip++] = (uint8_t)a;

    put_chunk(out, "IDAT", idat, ip);
    free(idat);
    free(idx);

    put_chunk(out, "IEND", NULL, 0);
    return 0;
}

size_t sc_png_paletted_size(int w, int h)
{
    size_t raw = ((size_t)w + 1) * (size_t)h;
    return 8 + 25 + (12 + 256 * 3) + 12 + 12 + 2 + 4 +
           raw + (raw / STORED_MAX + 1) * 5;
}

size_t sc_png_size(int w, int h)
{
    size_t raw = ((size_t)w * 3 + 1) * (size_t)h;
    return 8 + 25 + 12 + 12 + 2 + 4 + raw + (raw / STORED_MAX + 1) * 5;
}
