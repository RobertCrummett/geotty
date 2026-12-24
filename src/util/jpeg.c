#include "util/jpeg.h"

#include <stdlib.h>
#include <string.h>

/* Codes this long or shorter are decoded by one table lookup.  Nine bits
   covers nearly every code a real table assigns to a common symbol; the rest
   fall through to the walk by length. */
#define FAST 9

typedef struct {
    uint8_t  val[256];
    int      maxcode[17];       /* largest code of each length, or -1 */
    int      mincode[17];
    int      valptr[17];
    uint16_t fast[1 << FAST];   /* (length << 8) | symbol; 0 = not here */
    int      set;
} huff;

typedef struct {
    const uint8_t *p, *end;
    uint32_t acc;               /* the next bits, from the top */
    int      nacc;
    int      marker;            /* a marker was reached: zeros from here */
} bits;

typedef struct {
    int      hs, vs, tq, td, ta;
    int      pred;
    int      pw, ph;            /* the plane, in whole blocks */
    uint8_t *plane;
} comp;

typedef struct {
    uint16_t qt[4][64];
    int      qset[4];
    huff     dc[4], ac[4];
    int      w, h, ncomp, hmax, vmax, restart, framed;
    int      id[4];
    comp     c[4];
} jpeg;

/* Where the k-th coefficient of a block goes: the order they are sent in
   runs along the diagonals, low frequencies first. */
static const uint8_t ZZ[64] = {
     0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

/* cos(m * pi / 16) for m = 0..31.  Written out rather than computed on first
   use, because tiles are decoded on several threads and a table filled in
   lazily is a race, however harmless the values. */
static const double COS32[32] = {
    1, 0.98078528040323043, 0.92387953251128674, 0.83146961230254524,
    0.70710678118654757, 0.55557023301960229, 0.38268343236508984,
    0.19509032201612833, 0, -0.19509032201612819, -0.38268343236508973,
    -0.55557023301960196, -0.70710678118654746, -0.83146961230254535,
    -0.92387953251128674, -0.98078528040323043, -1, -0.98078528040323043,
    -0.92387953251128685, -0.83146961230254546, -0.70710678118654768,
    -0.55557023301960218, -0.38268343236509034, -0.19509032201612866, 0,
    0.1950903220161283, 0.38268343236509, 0.55557023301960184,
    0.70710678118654735, 0.83146961230254524, 0.92387953251128652,
    0.98078528040323032,
};

/* ------------------------------------------------------------- tables */

/* Builds the decoding tables from the sixteen counts and the symbols.
   Refuses a table that assigns more codes of a length than that length has,
   which is the one way a count list can be nonsense. */
static int huff_build(huff *h, const uint8_t *counts, const uint8_t *vals,
                      int nvals)
{
    int len, code = 0, k = 0, i;

    memset(h, 0, sizeof *h);
    memcpy(h->val, vals, (size_t)nvals);
    for (len = 1; len <= 16; len++) {
        h->mincode[len] = code;
        h->valptr[len] = k;
        for (i = 0; i < counts[len - 1]; i++, k++, code++) {
            if (len <= FAST) {
                int lo = code << (FAST - len), n = 1 << (FAST - len), j;

                if (lo + n > (1 << FAST)) return -1;
                for (j = 0; j < n; j++)
                    h->fast[lo + j] = (uint16_t)((len << 8) | h->val[k]);
            }
        }
        if (code > (1 << len)) return -1;
        h->maxcode[len] = counts[len - 1] ? code - 1 : -1;
        code <<= 1;
    }
    h->set = 1;
    return 0;
}

/* ---------------------------------------------------------------- bits */

/* Tops the accumulator up.  A data byte of FF is followed by a zero the
   encoder stuffed in so that no marker can appear by accident; FF followed
   by anything else is a marker, and from there the scan is over -- zeros are
   supplied, which decodes as flat blocks rather than as an error, and the
   marker is left where it is for whoever wants it. */
static void fill(bits *b)
{
    while (b->nacc <= 24) {
        unsigned c = 0;

        if (!b->marker) {
            if (b->p >= b->end) {
                b->marker = 1;
            } else if (*b->p != 0xff) {
                c = *b->p++;
            } else if (b->p + 1 < b->end && b->p[1] == 0) {
                c = 0xff;
                b->p += 2;
            } else {
                b->marker = 1;
            }
        }
        b->acc |= (uint32_t)c << (24 - b->nacc);
        b->nacc += 8;
    }
}

static void skip(bits *b, int n)
{
    b->acc <<= n;
    b->nacc -= n;
}

/* One symbol, or -1 for a run of bits that is no code in this table. */
static int symbol(bits *b, const huff *h)
{
    unsigned e, code;
    int      len;

    fill(b);
    e = h->fast[b->acc >> (32 - FAST)];
    if (e) {
        skip(b, (int)(e >> 8));
        return (int)(e & 255);
    }
    code = b->acc >> 16;
    for (len = FAST + 1; len <= 16; len++) {
        int c = (int)(code >> (16 - len));

        if (c <= h->maxcode[len]) {
            int i = h->valptr[len] + c - h->mincode[len];

            if (i < 0 || i > 255) return -1;
            skip(b, len);
            return h->val[i];
        }
    }
    return -1;
}

/* n more bits as a signed value: the top bit says which half of the range,
   so 0b0xx is negative.  n is at most 15 here. */
static int receive(bits *b, int n)
{
    int v;

    if (n == 0) return 0;
    fill(b);
    v = (int)(b->acc >> (32 - n));
    skip(b, n);
    if (v < (1 << (n - 1))) v -= (1 << n) - 1;
    return v;
}

/* --------------------------------------------------------------- blocks */

/* One 8x8 block: its coefficients read, multiplied back up and put where
   they belong.  Floats, so that a hostile table times a hostile value is a
   large number rather than undefined behavior. */
static int read_block(jpeg *j, bits *b, comp *c, float co[64])
{
    const huff     *dc = &j->dc[c->td], *ac = &j->ac[c->ta];
    const uint16_t *q = j->qt[c->tq];
    int             t, k, any = 0;

    memset(co, 0, 64 * sizeof co[0]);
    t = symbol(b, dc);
    if (t < 0 || t > 15) return -1;
    c->pred += receive(b, t);
    /* A sound stream keeps this within eleven bits.  Bounded so that a
       stream which is not cannot walk an int off its end one block at a
       time. */
    if (c->pred > (1 << 20)) c->pred = 1 << 20;
    if (c->pred < -(1 << 20)) c->pred = -(1 << 20);
    co[0] = (float)c->pred * (float)q[0];

    for (k = 1; k < 64; k++) {
        int rs = symbol(b, ac), r, s;

        if (rs < 0) return -1;
        r = rs >> 4;
        s = rs & 15;
        if (s == 0) {
            if (r != 15) break;             /* end of block */
            k += 15;                        /* sixteen zeros */
            continue;
        }
        k += r;
        if (k > 63) return -1;
        co[ZZ[k]] = (float)receive(b, s) * (float)q[k];
        any = 1;
    }
    return any;
}

/* The inverse transform, the plain way: rows then columns, each output a
   sum of eight cosines.  A thousand multiplications a block, which for a
   512-square tile is a few milliseconds, and it is the form whose rounding
   nobody has to take on trust.  A block with nothing but its first
   coefficient -- flat ground, sky, most of a subsampled chroma plane -- is
   one value and is written as one. */
static void idct_put(const float co[64], int flat, uint8_t *dst, int stride)
{
    float tmp[64];
    int   x, y, u, v;

    if (flat) {
        float f = co[0] / 8.0f + 128.5f;
        int   p = f < 0 ? 0 : f > 255 ? 255 : (int)f;

        for (y = 0; y < 8; y++) memset(dst + y * stride, p, 8);
        return;
    }
    for (v = 0; v < 8; v++)
        for (x = 0; x < 8; x++) {
            double s = co[v * 8] * 0.35355339059327373;

            for (u = 1; u < 8; u++)
                s += co[v * 8 + u] * 0.5 * COS32[((2 * x + 1) * u) & 31];
            tmp[v * 8 + x] = (float)s;
        }
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x++) {
            double s = tmp[x] * 0.35355339059327373;
            int    p;

            for (v = 1; v < 8; v++)
                s += tmp[v * 8 + x] * 0.5 * COS32[((2 * y + 1) * v) & 31];
            s += 128.5;
            p = s < 0 ? 0 : s > 255 ? 255 : (int)s;
            dst[y * stride + x] = (uint8_t)p;
        }
}

/* ---------------------------------------------------------------- scan */

static int decode_scan(jpeg *j, const uint8_t *p, const uint8_t *end)
{
    bits  b;
    float co[64];
    int   mcux = (j->w + 8 * j->hmax - 1) / (8 * j->hmax);
    int   mcuy = (j->h + 8 * j->vmax - 1) / (8 * j->vmax);
    int   mx, my, i, bx, by, left = j->restart;

    memset(&b, 0, sizeof b);
    b.p = p;
    b.end = end;
    for (i = 0; i < j->ncomp; i++) j->c[i].pred = 0;

    for (my = 0; my < mcuy; my++)
        for (mx = 0; mx < mcux; mx++) {
            /* A restart: the encoder padded to a byte, wrote a marker and
               began again from nothing, so a damaged stretch costs the
               blocks up to the next one and not the rest of the tile. */
            if (j->restart && left == 0) {
                b.acc = 0;
                b.nacc = 0;
                if (b.p + 1 < b.end && b.p[0] == 0xff &&
                    b.p[1] >= 0xd0 && b.p[1] <= 0xd7) {
                    b.p += 2;
                    b.marker = 0;
                }
                for (i = 0; i < j->ncomp; i++) j->c[i].pred = 0;
                left = j->restart;
            }
            left--;
            for (i = 0; i < j->ncomp; i++) {
                comp *c = &j->c[i];

                for (by = 0; by < c->vs; by++)
                    for (bx = 0; bx < c->hs; bx++) {
                        int any = read_block(j, &b, c, co);

                        if (any < 0) return -1;
                        idct_put(co, !any,
                                 c->plane +
                                     (size_t)(my * c->vs + by) * 8 * c->pw +
                                     (size_t)(mx * c->hs + bx) * 8,
                                 c->pw);
                    }
            }
        }
    return 0;
}

/* -------------------------------------------------------------- markers */

static int be16(const uint8_t *p) { return (p[0] << 8) | p[1]; }

/* Walks the segments of one stream.  With `scan` it stops at the scan and
   decodes it; without, it is the table stream and reaching the end is
   success.  Every length is checked against what is left before it is
   believed. */
static int parse(jpeg *j, const uint8_t *p, size_t n, int scan,
                 int w, int h, int comps)
{
    const uint8_t *end = p + n;

    if (n < 4 || p[0] != 0xff || p[1] != 0xd8) return -1;
    p += 2;
    for (;;) {
        int m, len, i;
        const uint8_t *s;

        while (p < end && *p != 0xff) p++;          /* stray bytes */
        while (p < end && *p == 0xff) p++;          /* fill */
        if (p >= end) return scan ? -1 : 0;
        m = *p++;
        if (m == 0xd9) return scan ? -1 : 0;
        if (m == 0xd8 || m == 0x01 || (m >= 0xd0 && m <= 0xd7)) continue;
        if (end - p < 2) return -1;
        len = be16(p);
        if (len < 2 || len > end - p) return -1;
        s = p + 2;
        p += len;

        if (m == 0xdb) {                            /* quantization */
            while (s < p) {
                int pq = s[0] >> 4, tq = s[0] & 15;

                if (tq > 3 || pq > 1 || p - s < 1 + 64 * (pq + 1)) return -1;
                s++;
                for (i = 0; i < 64; i++, s += pq + 1)
                    j->qt[tq][i] = (uint16_t)(pq ? be16(s) : s[0]);
                j->qset[tq] = 1;
            }
        } else if (m == 0xc4) {                     /* Huffman */
            while (s < p) {
                int tc = s[0] >> 4, th = s[0] & 15, total = 0;

                if (tc > 1 || th > 3 || p - s < 17) return -1;
                for (i = 0; i < 16; i++) total += s[1 + i];
                if (total > 256 || p - s < 17 + total) return -1;
                if (huff_build(tc ? &j->ac[th] : &j->dc[th], s + 1, s + 17,
                               total) != 0)
                    return -1;
                s += 17 + total;
            }
        } else if (m == 0xdd) {                     /* restart interval */
            if (len < 4) return -1;
            j->restart = be16(s);
        } else if (m == 0xc0 || m == 0xc1) {        /* the frame */
            if (len < 8 || s[0] != 8) return -1;
            j->h = be16(s + 1);
            j->w = be16(s + 3);
            j->ncomp = s[5];
            if (j->ncomp < 1 || j->ncomp > 4 || len < 8 + 3 * j->ncomp)
                return -1;
            /* The size is the caller's.  See the header. */
            if (j->w != w || j->h != h || j->ncomp != comps) return -1;
            j->hmax = j->vmax = 1;
            for (i = 0; i < j->ncomp; i++) {
                comp *c = &j->c[i];

                j->id[i] = s[6 + 3 * i];
                c->hs = s[7 + 3 * i] >> 4;
                c->vs = s[7 + 3 * i] & 15;
                c->tq = s[8 + 3 * i];
                if (c->hs < 1 || c->hs > 4 || c->vs < 1 || c->vs > 4 ||
                    c->tq > 3)
                    return -1;
                if (c->hs > j->hmax) j->hmax = c->hs;
                if (c->vs > j->vmax) j->vmax = c->vs;
            }
            /* Whole factors only: a component at two thirds of the width
               is legal JPEG and nothing writes it. */
            for (i = 0; i < j->ncomp; i++)
                if (j->hmax % j->c[i].hs || j->vmax % j->c[i].vs) return -1;
            j->framed = 1;
        } else if (m >= 0xc2 && m <= 0xcf) {
            /* Progressive, lossless, arithmetic.  Not read; see the header.
               (C4 and C8 are not frames and were dealt with above or are
               reserved.) */
            return -1;
        } else if (m == 0xda) {                     /* the scan */
            int mcux, mcuy, r;

            if (!scan || !j->framed) return -1;
            if (len < 6 + 2 * j->ncomp || s[0] != j->ncomp) return -1;
            for (i = 0; i < j->ncomp; i++) {
                comp *c = &j->c[i];

                if (s[1 + 2 * i] != j->id[i]) return -1;
                c->td = s[2 + 2 * i] >> 4;
                c->ta = s[2 + 2 * i] & 15;
                if (c->td > 3 || c->ta > 3 || !j->dc[c->td].set ||
                    !j->ac[c->ta].set || !j->qset[c->tq])
                    return -1;
            }
            mcux = (j->w + 8 * j->hmax - 1) / (8 * j->hmax);
            mcuy = (j->h + 8 * j->vmax - 1) / (8 * j->vmax);
            for (i = 0; i < j->ncomp; i++) {
                comp *c = &j->c[i];

                c->pw = mcux * c->hs * 8;
                c->ph = mcuy * c->vs * 8;
                c->plane = malloc((size_t)c->pw * c->ph);
                if (!c->plane) return -1;
            }
            r = decode_scan(j, p, end);
            return r;
        }
        /* Anything else -- an application segment, a comment -- is
           somebody's note to themselves. */
    }
}

int gty_jpeg_decode(const uint8_t *tables, size_t ntables,
                   const uint8_t *src, size_t n,
                   uint8_t *out, int w, int h, int comps)
{
    jpeg *j;
    int   rc = -1, i, x, y;

    if (w < 1 || h < 1 || w > 65535 || h > 65535 || comps < 1 || comps > 4)
        return -1;
    j = calloc(1, sizeof *j);
    if (!j) return -1;

    if (tables && ntables && parse(j, tables, ntables, 0, w, h, comps) != 0)
        goto done;
    j->framed = 0;
    if (parse(j, src, n, 1, w, h, comps) != 0) goto done;

    for (y = 0; y < h; y++)
        for (i = 0; i < comps; i++) {
            const comp    *c = &j->c[i];
            const uint8_t *row = c->plane +
                                 (size_t)(y * c->vs / j->vmax) * c->pw;
            uint8_t       *o = out + ((size_t)y * w) * comps + i;

            if (c->hs == j->hmax) {
                for (x = 0; x < w; x++) o[(size_t)x * comps] = row[x];
            } else {
                for (x = 0; x < w; x++)
                    o[(size_t)x * comps] = row[x * c->hs / j->hmax];
            }
        }
    rc = 0;

done:
    for (i = 0; i < 4; i++) free(j->c[i].plane);
    free(j);
    return rc;
}

void gty_jpeg_ycc_to_rgb(uint8_t *px, size_t npix)
{
    size_t i;

    for (i = 0; i < npix; i++, px += 3) {
        double yy = px[0], cb = px[1] - 128.0, cr = px[2] - 128.0;
        double r = yy + 1.402 * cr + 0.5;
        double g = yy - 0.344136 * cb - 0.714136 * cr + 0.5;
        double b = yy + 1.772 * cb + 0.5;

        px[0] = (uint8_t)(r < 0 ? 0 : r > 255 ? 255 : r);
        px[1] = (uint8_t)(g < 0 ? 0 : g > 255 ? 255 : g);
        px[2] = (uint8_t)(b < 0 ? 0 : b > 255 ? 255 : b);
    }
}
