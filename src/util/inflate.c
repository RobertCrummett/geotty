#include "util/inflate.h"

#include <string.h>

/* A canonical Huffman table, decoded the straightforward way: walk the code
 * one bit at a time, and at each length compare against the first code of that
 * length.  Faster schemes exist -- a lookup table over the next nine bits is
 * the usual one -- and none of them are needed here.  A tile of a raster is
 * tens of kilobytes and the frame budget is sixteen milliseconds; measure
 * before replacing this.
 */
#define MAX_BITS 15

typedef struct {
    uint16_t count[MAX_BITS + 1];   /* codes of each length      */
    uint16_t symbol[288];           /* symbols, ordered by code  */
} huff;

typedef struct {
    const uint8_t *src;
    size_t         len, pos;
    uint32_t       bits;            /* bit accumulator, LSB first */
    int            nbits;
    int            bad;
} bitreader;

static int getbit(bitreader *b)
{
    if (b->nbits == 0) {
        if (b->pos >= b->len) { b->bad = 1; return 0; }
        b->bits = b->src[b->pos++];
        b->nbits = 8;
    }
    b->nbits--;
    { int v = (int)(b->bits & 1u); b->bits >>= 1; return v; }
}

static int getbits(bitreader *b, int n)
{
    int v = 0, i;
    for (i = 0; i < n; i++) v |= getbit(b) << i;
    return v;
}

/* Builds the canonical code from a list of code lengths, which is all a
   DEFLATE stream ever transmits. */
static int huff_build(huff *h, const uint8_t *lengths, int n)
{
    uint16_t offs[MAX_BITS + 1];
    int      i, len, left;

    memset(h->count, 0, sizeof h->count);
    for (i = 0; i < n; i++) h->count[lengths[i]]++;
    h->count[0] = 0;

    /* An over-subscribed set of lengths cannot be a prefix code, and an
       under-subscribed one leaves codes undefined; both mean a broken
       stream.  A single-symbol code is the one legal incomplete case. */
    left = 1;
    for (len = 1; len <= MAX_BITS; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return -1;
    }

    offs[1] = 0;
    for (len = 1; len < MAX_BITS; len++)
        offs[len + 1] = (uint16_t)(offs[len] + h->count[len]);
    for (i = 0; i < n; i++)
        if (lengths[i]) h->symbol[offs[lengths[i]]++] = (uint16_t)i;
    return 0;
}

static int huff_decode(bitreader *b, const huff *h)
{
    int code = 0, first = 0, index = 0, len;

    for (len = 1; len <= MAX_BITS; len++) {
        code |= getbit(b);
        if (b->bad) return -1;
        {
            int count = h->count[len];
            if (code - first < count) return h->symbol[index + (code - first)];
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
    }
    return -1;
}

/* Length and distance codes, straight from the specification's tables. */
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

typedef struct {
    uint8_t *dst;
    size_t   cap, len;
} outbuf;

static int emit(outbuf *o, int byte)
{
    if (o->len >= o->cap) return -1;
    o->dst[o->len++] = (uint8_t)byte;
    return 0;
}

static int inflate_block(bitreader *b, outbuf *o, const huff *lit,
                         const huff *dist)
{
    for (;;) {
        int sym = huff_decode(b, lit);

        if (sym < 0) return -1;
        if (sym < 256) {
            if (emit(o, sym) != 0) return -1;
        } else if (sym == 256) {
            return 0;                          /* end of block */
        } else {
            int len, d, i;
            size_t from;

            sym -= 257;
            if (sym >= 29) return -1;
            len = LEN_BASE[sym] + getbits(b, LEN_EXTRA[sym]);
            d = huff_decode(b, dist);
            if (d < 0 || d >= 30) return -1;
            d = DIST_BASE[d] + getbits(b, DIST_EXTRA[d]);
            if (b->bad) return -1;
            if ((size_t)d > o->len) return -1;  /* before the start of output */
            from = o->len - (size_t)d;
            /* Overlapping copies are not just legal, they are the point: a run
               of one byte is encoded as distance 1 and a long length. */
            for (i = 0; i < len; i++)
                if (emit(o, o->dst[from + (size_t)i]) != 0) return -1;
        }
    }
}

static void fixed_tables(huff *lit, huff *dist)
{
    uint8_t lengths[288];
    int i;

    for (i = 0; i < 144; i++) lengths[i] = 8;
    for (; i < 256; i++)      lengths[i] = 9;
    for (; i < 280; i++)      lengths[i] = 7;
    for (; i < 288; i++)      lengths[i] = 8;
    huff_build(lit, lengths, 288);

    for (i = 0; i < 30; i++) lengths[i] = 5;
    huff_build(dist, lengths, 30);
}

/* The dynamic block header: a Huffman code for the code lengths, then the
   code lengths themselves, run-length encoded with that code. */
static int dynamic_tables(bitreader *b, huff *lit, huff *dist)
{
    static const uint8_t ORDER[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    uint8_t lengths[288 + 32];
    huff    clen;
    int     hlit, hdist, hclen, i, n;

    hlit  = getbits(b, 5) + 257;
    hdist = getbits(b, 5) + 1;
    hclen = getbits(b, 4) + 4;
    if (b->bad || hlit > 286 || hdist > 30) return -1;

    memset(lengths, 0, 19);
    for (i = 0; i < hclen; i++) lengths[ORDER[i]] = (uint8_t)getbits(b, 3);
    if (b->bad || huff_build(&clen, lengths, 19) != 0) return -1;

    n = 0;
    while (n < hlit + hdist) {
        int sym = huff_decode(b, &clen), rep, val;

        if (sym < 0) return -1;
        if (sym < 16) {
            lengths[n++] = (uint8_t)sym;
            continue;
        }
        if (sym == 16) {
            if (n == 0) return -1;             /* nothing to repeat */
            val = lengths[n - 1];
            rep = 3 + getbits(b, 2);
        } else if (sym == 17) {
            val = 0;
            rep = 3 + getbits(b, 3);
        } else {
            val = 0;
            rep = 11 + getbits(b, 7);
        }
        if (b->bad || n + rep > hlit + hdist) return -1;
        while (rep-- > 0) lengths[n++] = (uint8_t)val;
    }
    if (lengths[256] == 0) return -1;          /* no end-of-block code */
    if (huff_build(lit, lengths, hlit) != 0) return -1;
    if (huff_build(dist, lengths + hlit, hdist) != 0) return -1;
    return 0;
}

int64_t sc_inflate(const void *src, size_t srclen, void *dst, size_t dstcap)
{
    bitreader b;
    outbuf    o;
    int       final;

    memset(&b, 0, sizeof b);
    b.src = src;
    b.len = srclen;
    o.dst = dst;
    o.cap = dstcap;
    o.len = 0;

    do {
        int type;

        final = getbit(&b);
        type = getbits(&b, 2);
        if (b.bad) return -1;

        if (type == 0) {                       /* stored */
            unsigned len, nlen;

            b.nbits = 0;                       /* stored blocks are aligned */
            if (b.pos + 4 > b.len) return -1;
            len  = (unsigned)b.src[b.pos] | ((unsigned)b.src[b.pos + 1] << 8);
            nlen = (unsigned)b.src[b.pos + 2] | ((unsigned)b.src[b.pos + 3] << 8);
            b.pos += 4;
            if ((len ^ 0xffffu) != nlen) return -1;
            if (b.pos + len > b.len) return -1;
            if (o.len + len > o.cap) return -1;
            memcpy(o.dst + o.len, b.src + b.pos, len);
            o.len += len;
            b.pos += len;
        } else if (type == 1 || type == 2) {
            huff lit, dist;

            if (type == 1) fixed_tables(&lit, &dist);
            else if (dynamic_tables(&b, &lit, &dist) != 0) return -1;
            if (inflate_block(&b, &o, &lit, &dist) != 0) return -1;
        } else {
            return -1;                         /* reserved block type */
        }
    } while (!final);

    return b.bad ? -1 : (int64_t)o.len;
}

uint32_t sc_adler32(const void *data, size_t n)
{
    const uint8_t *p = data;
    uint32_t a = 1, b = 0;
    size_t   i;

    for (i = 0; i < n; i++) {
        a += p[i];
        if (a >= 65521u) a -= 65521u;
        b += a;
        if (b >= 65521u) b -= 65521u;
    }
    return (b << 16) | a;
}

int64_t sc_inflate_zlib(const void *src, size_t srclen, void *dst,
                        size_t dstcap)
{
    const uint8_t *p = src;
    int64_t        n;
    uint32_t       want;

    if (srclen < 6) return -1;
    /* CM must be 8 (deflate), the window must be no larger than 32K, the two
       header bytes must agree, and a preset dictionary we do not have makes
       the stream undecodable. */
    if ((p[0] & 0x0f) != 8) return -1;
    if ((p[0] >> 4) > 7) return -1;
    if (((uint32_t)p[0] << 8 | p[1]) % 31u != 0) return -1;
    if (p[1] & 0x20) return -1;

    n = sc_inflate(p + 2, srclen - 2 - 4, dst, dstcap);
    if (n < 0) return -1;

    want = ((uint32_t)p[srclen - 4] << 24) | ((uint32_t)p[srclen - 3] << 16) |
           ((uint32_t)p[srclen - 2] << 8) | (uint32_t)p[srclen - 1];
    if (sc_adler32(dst, (size_t)n) != want) return -1;
    return n;
}
