#include "util/deflate.h"

#include <string.h>

#include "util/inflate.h"       /* for gty_adler32 */

/* Fixed Huffman codes only.  A dynamic block would compress a few per cent
 * better and costs a code-length optimizer to produce; on the images this
 * writes -- smooth rasters, where the win comes from matches rather than from
 * symbol frequencies -- the difference does not pay for the code.
 *
 * Matches are found through a hash of three bytes into a chain, walked to a
 * bounded depth.  Bounded, because the worst case for an unbounded chain is a
 * large area of one color, which is exactly what a raster's nodata region is.
 */
#define WINDOW    32768
#define MIN_MATCH 3
#define MAX_MATCH 258
#define HASH_BITS 15
#define HASH_SIZE (1 << HASH_BITS)
#define MAX_CHAIN 32

typedef struct {
    gty_buf  *out;
    uint32_t acc;               /* bits waiting to be written, LSB first */
    int      nbits;
} bitwriter;

static void bw_bits(bitwriter *w, unsigned code, int n)
{
    w->acc |= (uint32_t)code << w->nbits;
    w->nbits += n;
    while (w->nbits >= 8) {
        char b = (char)(w->acc & 0xff);
        gty_buf_append(w->out, &b, 1);
        w->acc >>= 8;
        w->nbits -= 8;
    }
}

/* Huffman codes are transmitted most significant bit first, while everything
   else in DEFLATE is least significant first.  This is the one place that
   distinction has to be honored. */
static void bw_huff(bitwriter *w, unsigned code, int n)
{
    int i;
    unsigned rev = 0;

    for (i = 0; i < n; i++) rev = (rev << 1) | ((code >> i) & 1u);
    bw_bits(w, rev, n);
}

static void bw_flush(bitwriter *w)
{
    if (w->nbits > 0) {
        char b = (char)(w->acc & 0xff);
        gty_buf_append(w->out, &b, 1);
        w->acc = 0;
        w->nbits = 0;
    }
}

/* The fixed literal/length code, straight from the specification: 0-143 in
   eight bits, 144-255 in nine, 256-279 in seven, 280-287 in eight. */
static void put_literal(bitwriter *w, int sym)
{
    if (sym < 144)      bw_huff(w, 0x30 + sym, 8);
    else if (sym < 256) bw_huff(w, 0x190 + sym - 144, 9);
    else if (sym < 280) bw_huff(w, sym - 256, 7);
    else                bw_huff(w, 0xc0 + sym - 280, 8);
}

static const uint16_t LEN_BASE[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59,
    67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const uint8_t LEN_EXTRA[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
    4, 4, 4, 4, 5, 5, 5, 5, 0
};
static const uint16_t DIST_BASE[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513,
    769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};
static const uint8_t DIST_EXTRA[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8,
    9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

static void put_match(bitwriter *w, int len, int dist)
{
    int i;

    for (i = 28; i > 0; i--) if (len >= LEN_BASE[i]) break;
    put_literal(w, 257 + i);
    bw_bits(w, (unsigned)(len - LEN_BASE[i]), LEN_EXTRA[i]);

    for (i = 29; i > 0; i--) if (dist >= DIST_BASE[i]) break;
    bw_huff(w, (unsigned)i, 5);          /* distances use a flat 5-bit code */
    bw_bits(w, (unsigned)(dist - DIST_BASE[i]), DIST_EXTRA[i]);
}

size_t gty_deflate_bound(size_t n)
{
    /* Worst case is every byte a nine-bit literal, plus headers. */
    return n + n / 8 + 128;
}

void gty_deflate_zlib(gty_buf *out, const void *src, size_t n)
{
    const uint8_t *s = src;
    bitwriter      w;
    int32_t       *head, *prev;
    size_t         i;
    uint32_t       ad;
    char           hdr[2];

    hdr[0] = 0x78;              /* deflate, 32K window */
    hdr[1] = 0x01;              /* check bits: 0x7801 is divisible by 31 */
    gty_buf_append(out, hdr, 2);

    memset(&w, 0, sizeof w);
    w.out = out;
    bw_bits(&w, 1, 1);          /* final block */
    bw_bits(&w, 1, 2);          /* fixed Huffman */

    head = gty_xmalloc(HASH_SIZE * sizeof *head);
    prev = gty_xmalloc(WINDOW * sizeof *prev);
    for (i = 0; i < HASH_SIZE; i++) head[i] = -1;

    i = 0;
    while (i < n) {
        int best_len = 0, best_dist = 0;
        uint32_t h;

        if (i + MIN_MATCH <= n) {
            h = ((uint32_t)s[i] << 10 ^ (uint32_t)s[i + 1] << 5 ^ s[i + 2]) &
                (HASH_SIZE - 1);
            {
                int32_t cand = head[h];
                int     chain = MAX_CHAIN;

                while (cand >= 0 && chain-- > 0) {
                    size_t d = i - (size_t)cand;
                    size_t len = 0;

                    if (d == 0 || d > WINDOW) break;
                    while (len < MAX_MATCH && i + len < n &&
                           s[cand + len] == s[i + len]) len++;
                    if ((int)len > best_len) {
                        best_len = (int)len;
                        best_dist = (int)d;
                        if (best_len >= MAX_MATCH) break;
                    }
                    cand = prev[(size_t)cand & (WINDOW - 1)];
                }
            }
            prev[i & (WINDOW - 1)] = head[h];
            head[h] = (int32_t)i;
        }

        if (best_len >= MIN_MATCH) {
            int k;
            put_match(&w, best_len, best_dist);
            /* Every position inside the match still has to enter the hash, or
               the next match cannot be found from inside it. */
            for (k = 1; k < best_len; k++) {
                size_t j = i + (size_t)k;
                if (j + MIN_MATCH <= n) {
                    uint32_t hh = ((uint32_t)s[j] << 10 ^
                                   (uint32_t)s[j + 1] << 5 ^ s[j + 2]) &
                                  (HASH_SIZE - 1);
                    prev[j & (WINDOW - 1)] = head[hh];
                    head[hh] = (int32_t)j;
                }
            }
            i += (size_t)best_len;
        } else {
            put_literal(&w, s[i]);
            i++;
        }
    }

    put_literal(&w, 256);       /* end of block */
    bw_flush(&w);
    free(head);
    free(prev);

    ad = gty_adler32(src, n);
    {
        char t[4];
        t[0] = (char)(ad >> 24); t[1] = (char)(ad >> 16);
        t[2] = (char)(ad >> 8);  t[3] = (char)ad;
        gty_buf_append(out, t, 4);
    }
}
