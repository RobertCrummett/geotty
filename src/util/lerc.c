#include "util/lerc.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* The largest micro block the reference decoder accepts, a side.  Eight and
   sixteen are what is written. */
#define MAX_MICRO 32

#define HUF_BITS 12         /* codes no longer than this come from a table */

static const int SIZE[8] = { 1, 1, 2, 2, 4, 4, 4, 8 };

/* What is left to read.  A read past the end sets `bad` and gives zeros. */
typedef struct {
    const uint8_t *p, *end;
    int            bad;
} reader;

/* One blob: a header, and where its samples go. */
typedef struct {
    int            version, depth, micro, type;
    int64_t        nvalid;
    double         err, zmin, zmax;
    int            w, h;
    const uint8_t *mask;        /* one bit a pixel, first in the high bit */
    uint8_t       *dst;         /* sample 0 of pixel 0 ...                 */
    int            stride;      /* ... and samples from one pixel to next  */
} blob;

static const uint8_t *take(reader *r, size_t n)
{
    const uint8_t *p = r->p;

    if (r->bad || n > (size_t)(r->end - r->p)) { r->bad = 1; return NULL; }
    r->p += n;
    return p;
}

/* Little-endian, of 1 to 4 bytes. */
static uint32_t take_uint(reader *r, int n)
{
    const uint8_t *p = take(r, (size_t)n);
    uint32_t       v = 0;
    int            i;

    if (p) for (i = 0; i < n; i++) v |= (uint32_t)p[i] << (8 * i);
    return v;
}

static int take_int(reader *r) { return (int)take_uint(r, 4); }

/* Every type goes through double, which holds all of them exactly: the
   widest integer here is 32 bits. */
static double load(const uint8_t *p, int type)
{
    int16_t s; uint16_t us; int32_t i; uint32_t u; float f; double d;

    switch (type) {
    case GTY_LERC_I8:  return (double)(int8_t)p[0];
    case GTY_LERC_U8:  return (double)p[0];
    case GTY_LERC_I16: memcpy(&s, p, 2);  return s;
    case GTY_LERC_U16: memcpy(&us, p, 2); return us;
    case GTY_LERC_I32: memcpy(&i, p, 4);  return i;
    case GTY_LERC_U32: memcpy(&u, p, 4);  return u;
    case GTY_LERC_F32: memcpy(&f, p, 4);  return (double)f;
    default:           memcpy(&d, p, 8);  return d;
    }
}

static double take_value(reader *r, int type)
{
    const uint8_t *p = take(r, (size_t)SIZE[type]);

    return p ? load(p, type) : 0.0;
}

static void store(uint8_t *p, int type, double v)
{
    static const double LO[6] = { -128, 0, -32768, 0, -2147483648.0, 0 };
    static const double HI[6] = { 127, 255, 32767, 65535, 2147483647.0,
                                  4294967295.0 };
    int64_t i;
    float   f;

    if (type == GTY_LERC_F64) { memcpy(p, &v, 8); return; }
    if (type == GTY_LERC_F32) {
        /* A double past the largest float has no defined conversion. */
        f = v > 3.4028234663852886e38 ? INFINITY
          : v < -3.4028234663852886e38 ? -INFINITY : (float)v;
        memcpy(p, &f, 4);
        return;
    }
    /* A sound file never goes outside; a damaged one must still convert. */
    if (!(v >= LO[type])) v = LO[type];
    if (v > HI[type]) v = HI[type];
    i = (int64_t)v;
    memcpy(p, &i, (size_t)SIZE[type]);
}

static int valid(const blob *b, int64_t k)
{
    return (b->mask[k >> 3] >> (7 - (k & 7))) & 1;
}

static uint8_t *sample(const blob *b, int64_t k, int m)
{
    return b->dst + (k * b->stride + m) * SIZE[b->type];
}

/* ------------------------------------------------------ bit stuffing */

/* `n` numbers of `bits` bits, packed from the low end up.  The array takes
   a whole number of bytes. */
static int unstuff(reader *r, uint32_t *out, uint32_t n, int bits)
{
    size_t         bytes = ((size_t)n * (size_t)bits + 7) / 8, i = 0;
    const uint8_t *p = take(r, bytes);
    uint64_t       acc = 0;
    int            have = 0;
    uint32_t       k;

    if (!p) return -1;
    for (k = 0; k < n; k++) {
        while (have < bits) { acc |= (uint64_t)p[i++] << have; have += 8; }
        out[k] = (uint32_t)(acc & (((uint64_t)1 << bits) - 1));
        acc >>= bits;
        have -= bits;
    }
    return 0;
}

/* An array of exactly `n` numbers with its own small header: either the
   numbers, or a table of the few distinct ones and an index each. */
static int read_array(reader *r, uint32_t *out, uint32_t n)
{
    uint32_t head = take_uint(r, 1), lut[255], i;
    int      bits = head & 31, wide = head >> 6, nlut, ibits = 0;

    if (wide == 3 || take_uint(r, wide == 0 ? 4 : 3 - wide) != n) return -1;
    if (!(head & 32)) {
        if (bits) return unstuff(r, out, n, bits);
        memset(out, 0, n * sizeof *out);
        return r->bad ? -1 : 0;
    }
    /* The table leaves out its first entry, which is always zero, but the
       count it gives does not. */
    nlut = (int)take_uint(r, 1) - 1;
    if (bits == 0 || nlut < 1) return -1;
    lut[0] = 0;
    if (unstuff(r, lut + 1, (uint32_t)nlut, bits) != 0) return -1;
    while (nlut >> ibits) ibits++;
    if (unstuff(r, out, n, ibits) != 0) return -1;
    for (i = 0; i < n; i++) {
        if (out[i] > (uint32_t)nlut) return -1;
        out[i] = lut[out[i]];
    }
    return 0;
}

/* ----------------------------------------------------------- Huffman */

/* Here bits run from the high end of each little-endian 32-bit word. */
typedef struct {
    const uint8_t *p;
    int64_t        pos, end;        /* bits */
} wordbits;

static uint32_t peek32(const wordbits *b)
{
    uint64_t v = 0;
    int64_t  at = (b->pos >> 5) * 4, n = b->end >> 3;
    int      k;

    for (k = 0; k < 2; k++, at += 4)
        if (at + 4 <= n)
            v |= (uint64_t)((uint32_t)b->p[at] | (uint32_t)b->p[at + 1] << 8 |
                            (uint32_t)b->p[at + 2] << 16 |
                            (uint32_t)b->p[at + 3] << 24) << (32 * (1 - k));
    return (uint32_t)((v << (b->pos & 31)) >> 32);
}

typedef struct {
    uint32_t code[256];
    uint8_t  len[256];
    int16_t  fast[1 << HUF_BITS];   /* the symbol, or -1 for a longer code */
} huffman;

static int huffman_read(reader *r, huffman *t, wordbits *b)
{
    uint32_t len[256];
    int      version = take_int(r), size = take_int(r);
    int      i0 = take_int(r), i1 = take_int(r), i;

    /* The range of symbols may run off the top of the table and on from the
       bottom, since the common ones are the small differences either side of
       nothing. */
    if (r->bad || version < 2 || size < 1 || size > 256 || i0 < 0 ||
        i0 >= size || i1 <= i0 || i1 - i0 > size)
        return -1;
    if (read_array(r, len, (uint32_t)(i1 - i0)) != 0) return -1;

    b->p = r->p;
    b->pos = 0;
    b->end = (int64_t)(r->end - r->p) * 8;
    memset(t->len, 0, sizeof t->len);
    memset(t->fast, 0xff, sizeof t->fast);
    for (i = i0; i < i1; i++) {
        int k = i < size ? i : i - size, n = (int)len[i - i0];

        if (n == 0) continue;
        if (n > 32 || b->pos + n > b->end) return -1;
        t->len[k] = (uint8_t)n;
        t->code[k] = peek32(b) >> (32 - n);
        b->pos += n;
        if (n <= HUF_BITS) {
            int at = (int)(t->code[k] << (HUF_BITS - n)), j;

            for (j = 0; j < 1 << (HUF_BITS - n); j++)
                t->fast[at + j] = (int16_t)k;
        }
    }
    b->pos = (b->pos + 31) & ~(int64_t)31;
    return 0;
}

static int huffman_next(const huffman *t, wordbits *b)
{
    uint32_t v = peek32(b);
    int      k = t->fast[v >> (32 - HUF_BITS)];

    /* A long code is a rare symbol by construction, so it is looked for. */
    if (k < 0)
        for (k = 0; k < 256; k++)
            if (t->len[k] > HUF_BITS && v >> (32 - t->len[k]) == t->code[k])
                break;
    if (k == 256) return -1;
    b->pos += t->len[k];
    return b->pos > b->end ? -1 : k;
}

/* 8-bit samples, each as itself or as the difference from a neighbor. */
static int read_huffman(reader *r, const blob *b, int delta)
{
    int      bias = b->type == GTY_LERC_I8 ? 128 : 0;
    int      planes = delta ? b->depth : 1, each = delta ? 1 : b->depth;
    int      plane, x, y, m, rc = -1;
    wordbits bits;
    huffman *t = malloc(sizeof *t);

    if (!t || huffman_read(r, t, &bits) != 0) goto done;
    for (plane = 0; plane < planes; plane++) {
        uint8_t prev = 0;
        int64_t k = 0;

        for (y = 0; y < b->h; y++)
            for (x = 0; x < b->w; x++, k++) {
                if (!valid(b, k)) continue;
                for (m = 0; m < each; m++) {
                    int v = huffman_next(t, &bits);

                    if (v < 0) goto done;
                    v -= bias;
                    if (delta) {
                        /* From the left, else from above, else from the
                           last one there was.  Wraps, as the writer's did. */
                        if (!(x > 0 && valid(b, k - 1)) &&
                            y > 0 && valid(b, k - b->w))
                            prev = *sample(b, k - b->w, plane);
                        v = prev = (uint8_t)(v + prev);
                    }
                    *sample(b, k, plane + m) = (uint8_t)v;
                }
            }
    }
    rc = 0;
done:
    free(t);
    return rc;
}

/* ------------------------------------------------------------ blocks */

/* The type an offset is written in: the narrowest that holds it, named by
   how far down from the sample's own it is.  -1 where there is no such. */
static int offset_type(int type, int code)
{
    static const int8_t T[8][4] = {
        { 0, 0, 0, 0 },   { 1, 1, 1, 1 },    /* 8-bit: only itself */
        { 2, 1, 0, -1 },  { 3, 1, -1, -1 },
        { 4, 3, 2, 1 },   { 5, 3, 1, -1 },
        { 6, 2, 1, 1 },   { 7, 6, 4, 2 },
    };

    return T[type][code];
}

/* One micro block of one sample.  `x0` is checked against a few of its own
   bits kept in the header, which is how a decoder that has lost its place
   finds out. */
static int read_micro(reader *r, const blob *b, int x0, int y0, int m,
                      double zmax)
{
    uint32_t q[MAX_MICRO * MAX_MICRO], n = 0, i = 0;
    int      x1 = x0 + b->micro < b->w ? x0 + b->micro : b->w;
    int      y1 = y0 + b->micro < b->h ? y0 + b->micro : b->h;
    int      head = (int)take_uint(r, 1), kind = head & 3, x, y;
    int      relative = b->version >= 5 && (head & 4);
    int      check = b->version >= 5 ? 14 : 15;
    double   offset = 0.0;

    if (r->bad || ((head >> 2) & check) != ((x0 >> 3) & check)) return -1;
    if (relative && (m == 0 || kind == 0)) return -1;

    if (kind & 1) {
        int t = offset_type(relative && b->type < GTY_LERC_F32 ? GTY_LERC_I32
                                                               : b->type,
                            head >> 6);

        if (t < 0) return -1;
        offset = take_value(r, t);
    }
    if (kind == 1) {
        for (y = y0; y < y1; y++)
            for (x = x0; x < x1; x++)
                n += (uint32_t)valid(b, (int64_t)y * b->w + x);
        if (n == 0 || read_array(r, q, n) != 0) return -1;
    }
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            int64_t k = (int64_t)y * b->w + x;
            double  z = offset;

            if (!valid(b, k)) continue;
            if (kind == 0) {
                z = take_value(r, b->type);
            } else {
                if (kind == 1) z += q[i++] * (2.0 * b->err);
                /* Relative to the sample before it in the same pixel. */
                if (relative) z += load(sample(b, k, m - 1), b->type);
                /* Rounding to whole steps can overshoot the largest value
                   there was, and the writer relies on this to put it back. */
                if (kind != 2 && z > zmax) z = zmax;
            }
            store(sample(b, k, m), b->type, z);
        }
    return r->bad ? -1 : 0;
}

/* -------------------------------------------------------------- blob */

/* Fletcher's checksum over the big-endian 16-bit words of the blob. */
static uint32_t fletcher32(const uint8_t *p, size_t n)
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

/* The mask, run-length coded: a count and that many bytes, or minus a count
   and one byte to repeat. */
static int read_mask(reader *r, uint8_t *mask, size_t n)
{
    size_t at = 0;

    for (;;) {
        int            c = (int16_t)take_uint(r, 2);
        size_t         run = (size_t)(c < 0 ? -c : c);
        const uint8_t *p;

        if (r->bad) return -1;
        if (c == -32768) return at == n ? 0 : -1;
        p = take(r, c > 0 ? run : 1);
        if (!p || run > n - at) return -1;
        if (c > 0) memcpy(mask + at, p, run);
        else       memset(mask + at, *p, run);
        at += run;
    }
}

/* The samples, once the header and the mask are known. */
static int read_samples(reader *r, const blob *b)
{
    int64_t npix = (int64_t)b->w * b->h, k;
    double *range = NULL;
    int     x, y, m, same = b->zmin == b->zmax, rc = -1;

    range = malloc((size_t)b->depth * 2 * sizeof *range);
    if (!range) return -1;
    for (m = 0; m < b->depth; m++) {
        range[m] = b->zmin;
        range[b->depth + m] = b->zmax;
    }
    if (!same && b->version >= 4) {
        for (m = 0; m < 2 * b->depth; m++) range[m] = take_value(r, b->type);
        same = 1;
        for (m = 0; m < b->depth; m++)
            if (range[m] != range[b->depth + m]) same = 0;
    }
    if (r->bad) goto done;

    if (same) {                         /* one value, and nothing after it */
        for (k = 0; k < npix; k++)
            for (m = 0; m < b->depth && valid(b, k); m++)
                store(sample(b, k, m), b->type, range[m]);
        rc = 0;
        goto done;
    }
    if (take_uint(r, 1)) {              /* every sample as it is */
        for (k = 0; k < npix; k++) {
            const uint8_t *p;

            if (!valid(b, k)) continue;
            p = take(r, (size_t)b->depth * (size_t)SIZE[b->type]);
            if (!p) goto done;
            memcpy(sample(b, k, 0), p, (size_t)b->depth * (size_t)SIZE[b->type]);
        }
        rc = 0;
        goto done;
    }
    /* Only lossless 8-bit data has the choice of Huffman, and only then is
       there a byte to say which was made. */
    if (b->type <= GTY_LERC_U8 && b->err == 0.5) {
        uint32_t mode = take_uint(r, 1);

        if (r->bad || mode > 2 || (mode == 2 && b->version < 4)) goto done;
        if (mode) { rc = read_huffman(r, b, mode == 1); goto done; }
    }
    for (y = 0; y < b->h; y += b->micro)
        for (x = 0; x < b->w; x += b->micro)
            for (m = 0; m < b->depth; m++)
                if (read_micro(r, b, x, y, m, range[b->depth + m]) != 0)
                    goto done;
    rc = 0;
done:
    free(range);
    return rc;
}

/* Reads one blob's header and mask.  `mask` is carried from the blob before
   it when this one says it has the same.  Leaves `r` at the end of the blob
   and `in` on its samples. */
static int read_header(reader *r, reader *in, blob *b, uint8_t *mask,
                       int first)
{
    const uint8_t *start = r->p;
    size_t         nmask = ((size_t)b->w * (size_t)b->h + 7) / 8;
    int64_t        npix = (int64_t)b->w * b->h, k, count = 0;
    uint32_t       sum;
    int            size, maskbytes;
    const uint8_t *magic = take(r, 6);

    if (!magic || memcmp(magic, "Lerc2 ", 6) != 0) return -1;
    b->version = take_int(r);
    if (b->version < 3 || b->version > 5) return -1;
    sum = take_uint(r, 4);
    if (take_int(r) != b->h || take_int(r) != b->w) return -1;
    b->depth = b->version >= 4 ? take_int(r) : 1;
    b->nvalid = take_int(r);
    b->micro = take_int(r);
    size = take_int(r);
    if (take_int(r) != b->type) return -1;
    b->err = take_value(r, GTY_LERC_F64);
    b->zmin = take_value(r, GTY_LERC_F64);
    b->zmax = take_value(r, GTY_LERC_F64);
    maskbytes = take_int(r);
    if (r->bad || b->depth < 1 || b->nvalid < 0 || b->nvalid > npix ||
        b->micro < 1 || b->micro > MAX_MICRO || !(b->err >= 0.0) ||
        size < r->p - start || size > r->end - start || maskbytes < 0)
        return -1;
    if (fletcher32(start + 14, (size_t)size - 14) != sum) return -1;

    in->p = r->p;
    in->end = r->p = start + size;
    in->bad = 0;
    if (b->nvalid == 0 || b->nvalid == npix) {
        if (maskbytes) return -1;
        memset(mask, b->nvalid ? 0xff : 0, nmask);
    } else if (maskbytes) {
        reader m = { in->p, NULL, 0 };

        if (!take(in, (size_t)maskbytes)) return -1;
        m.end = in->p;
        if (read_mask(&m, mask, nmask) != 0) return -1;
    } else if (first) {
        return -1;
    }
    b->mask = mask;
    for (k = 0; k < npix; k++) count += valid(b, k);
    return count == b->nvalid ? 0 : -1;
}

int gty_lerc_decode(const void *src, size_t srclen, void *dst,
                    int w, int h, int spp, int type)
{
    reader   r = { src, (const uint8_t *)src + srclen, 0 }, in;
    int64_t  npix = (int64_t)w * h, k;
    int      at = 0, alpha = 0, m, rc = -1;
    uint8_t *mask;
    blob     b;

    if (w < 1 || h < 1 || spp < 1 || type < 0 || type > GTY_LERC_F64)
        return -1;
    mask = malloc((size_t)(npix + 7) / 8);
    if (!mask) return -1;

    /* One blob of every sample, or a blob for each: libtiff writes the
       second when the samples of a pixel are not all missing together. */
    while (at < spp) {
        memset(&b, 0, sizeof b);
        b.w = w;
        b.h = h;
        b.type = type;
        b.stride = spp;
        b.dst = (uint8_t *)dst + at * SIZE[type];
        if (read_header(&r, &in, &b, mask, at == 0) != 0) goto done;
        alpha = at == 0 && spp > 1 && b.depth == spp - 1 &&
                type == GTY_LERC_U8 && r.p == r.end;
        if (!alpha && b.depth != spp && b.depth != 1) goto done;
        if (at > 0 && b.depth != 1) goto done;
        if (b.nvalid && read_samples(&in, &b) != 0) goto done;

        for (k = 0; k < npix; k++) {
            int ok = valid(&b, k);

            for (m = 0; m < b.depth && !ok; m++)
                store(sample(&b, k, m), type,
                      type >= GTY_LERC_F32 ? (double)NAN : 0.0);
            if (alpha) *sample(&b, k, b.depth) = ok ? 255 : 0;
        }
        at += alpha ? spp : b.depth;
    }
    rc = 0;
done:
    free(mask);
    return rc;
}
