#include "util/zstd.h"

#include <stdlib.h>
#include <string.h>

/* Section numbers are RFC 8878's. */

#define MAX_BLOCK  (128u * 1024u)   /* 3.1.1.2.4 */
#define HUF_BITS   11               /* 4.2.1     */
#define MAX_LOG    9                /* the largest table of the three */

typedef struct {
    uint16_t base;
    uint8_t  sym, nbits;
} fse_cell;

typedef struct {
    fse_cell cell[1 << MAX_LOG];
    int      log;
    int      ready;         /* something is here for Repeat_Mode to repeat */
} fse_table;

enum { LL, OF, ML };        /* the order the tables are stored in */

typedef struct {
    fse_table seq[3];
    uint8_t   huf_sym[1 << HUF_BITS], huf_len[1 << HUF_BITS];
    int       huf_log;                          /* 0 until a tree is read */
    uint32_t  rep[3];
    uint8_t   lit[MAX_BLOCK];
} zstate;

static uint32_t le(const uint8_t *p, int n)
{
    uint32_t v = 0;
    int      i;

    for (i = 0; i < n; i++) v |= (uint32_t)p[i] << (8 * i);
    return v;
}

static int high_bit(uint32_t v)
{
    int n = -1;

    while (v) { v >>= 1; n++; }
    return n;
}

/* ------------------------------------------------- reading backward */

/* Entropy-coded data is read from its end toward its start.  `pos` counts
   the bits not yet read, and is allowed below zero: the format defines bits
   before the start as zeros, and a reader that has gone there says so by the
   sign, which is checked once per symbol rather than once per read. */
typedef struct {
    const uint8_t *p;
    size_t         n;
    int64_t        pos;
} backbits;

/* The last byte holds the end marker, its highest set bit. */
static int back_open(backbits *b, const uint8_t *p, size_t n)
{
    if (n == 0 || p[n - 1] == 0) return -1;
    b->p = p;
    b->n = n;
    b->pos = (int64_t)(n - 1) * 8 + high_bit(p[n - 1]);
    return 0;
}

/* The next `n` bits, at most 31, without taking them. */
static uint32_t back_peek(const backbits *b, int n)
{
    uint64_t v = 0;
    int64_t  at = b->pos - n;
    size_t   byte;
    int      pad = 0;

    if (b->pos <= 0) return 0;
    if (at < 0) { pad = (int)-at; at = 0; }
    byte = (size_t)(at >> 3);
    if (b->n - byte >= 8) {
        memcpy(&v, b->p + byte, 8);
    } else {
        size_t i;

        for (i = byte; i < b->n; i++) v |= (uint64_t)b->p[i] << (8 * (i - byte));
    }
    v = (v >> (at & 7)) & (((uint64_t)1 << (n - pad)) - 1);
    return (uint32_t)(v << pad);
}

static uint32_t back_take(backbits *b, int n)
{
    uint32_t v = back_peek(b, n);

    b->pos -= n;
    return v;
}

/* -------------------------------------------------------------- FSE */

/* 4.1.1: turns probabilities into the decoding table.  -1 is "less than
   one", which takes a single cell from the end. */
static void fse_build(fse_table *t, const int16_t *prob, int nsym, int log)
{
    int      size = 1 << log, step = (size >> 1) + (size >> 3) + 3;
    int      high = size, at = 0, s, i;
    uint16_t next[256];

    for (s = 0; s < nsym; s++) {
        next[s] = (uint16_t)(prob[s] < 0 ? 1 : prob[s]);
        if (prob[s] < 0) t->cell[--high].sym = (uint8_t)s;
    }
    for (s = 0; s < nsym; s++)
        for (i = 0; i < prob[s]; i++) {
            t->cell[at].sym = (uint8_t)s;
            do at = (at + step) & (size - 1); while (at >= high);
        }
    for (i = 0; i < size; i++) {
        uint32_t x = next[t->cell[i].sym]++;
        int      nb = log - high_bit(x);

        t->cell[i].nbits = (uint8_t)nb;
        t->cell[i].base = (uint16_t)((x << nb) - (uint32_t)size);
    }
    t->log = log;
    t->ready = 1;
}

/* Reads a table description, forward.  Returns the bytes it took, or -1. */
static int64_t fse_read(fse_table *t, const uint8_t *p, size_t n,
                        int max_log, int max_sym)
{
    int16_t prob[256];
    size_t  bit = 4;
    int     log, left, nsym = 0;

/* At most ten bits, so three bytes hold them wherever they start.  Bits past
   the end read as zeros and are caught by the length test at the bottom. */
#define PEEK(nb) (((((bit >> 3) < n ? (uint32_t)p[bit >> 3] : 0) | \
                    ((bit >> 3) + 1 < n ? (uint32_t)p[(bit >> 3) + 1] << 8 : 0) | \
                    ((bit >> 3) + 2 < n ? (uint32_t)p[(bit >> 3) + 2] << 16 : 0)) \
                   >> (bit & 7)) & ((1u << (nb)) - 1))
    if (n == 0) return -1;
    log = (p[0] & 15) + 5;
    if (log > max_log) return -1;
    left = 1 << log;
    while (left > 0) {
        /* A value from 0 to left + 1.  The field is just wide enough for
           the largest, and the values that leaves spare are used to write
           the small ones a bit shorter. */
        int nb = high_bit((uint32_t)left + 1) + 1;
        int spare = (1 << nb) - 1 - (left + 1);
        int v = (int)PEEK(nb), low = v & ((1 << (nb - 1)) - 1);

        if (nsym > max_sym) return -1;
        if (low < spare) {
            v = low;
            bit += (size_t)nb - 1;
        } else {
            if (v >= 1 << (nb - 1)) v -= spare;
            bit += (size_t)nb;
        }
        prob[nsym++] = (int16_t)(v - 1);
        left -= v == 0 ? 1 : v - 1;
        if (v == 1) {
            uint32_t run;

            do {
                run = PEEK(2);
                bit += 2;
                if (nsym + (int)run > max_sym + 1) return -1;
                memset(prob + nsym, 0, run * sizeof *prob);
                nsym += (int)run;
            } while (run == 3);
        }
    }
#undef PEEK
    if (left < 0 || (bit + 7) / 8 > n) return -1;
    fse_build(t, prob, nsym, log);
    return (int64_t)((bit + 7) / 8);
}

/* ---------------------------------------------------------- literals */

/* 4.2.1: the tree, as a weight for every symbol but the last.  Returns the
   bytes it took, or -1. */
static int64_t huf_read(zstate *z, const uint8_t *p, size_t n)
{
    uint8_t  w[256];
    uint32_t total = 0, rest;
    int      nsym = 0, used, i, k, at = 0;

    if (n == 0) return -1;
    if (p[0] >= 128) {
        nsym = p[0] - 127;
        used = 1 + (nsym + 1) / 2;
        if ((size_t)used > n) return -1;
        for (i = 0; i < nsym; i++)
            w[i] = (uint8_t)(i & 1 ? p[1 + i / 2] & 15 : p[1 + i / 2] >> 4);
    } else {
        fse_table t;
        backbits  b;
        uint32_t  st[2];
        int64_t   head;

        used = 1 + p[0];
        if ((size_t)used > n) return -1;
        head = fse_read(&t, p + 1, p[0], 6, 255);
        if (head < 0 || back_open(&b, p + 1 + head, p[0] - (size_t)head) != 0)
            return -1;
        st[0] = back_take(&b, t.log);
        st[1] = back_take(&b, t.log);
        if (b.pos < 0) return -1;
        /* Two states take turns.  The one whose update runs off the start
           has given its last symbol, and the other has one still in it. */
        for (i = 0; ; i ^= 1) {
            const fse_cell *c = &t.cell[st[i]];

            if (nsym >= 254) return -1;
            w[nsym++] = c->sym;
            st[i] = c->base + back_take(&b, c->nbits);
            if (b.pos < 0) {
                w[nsym++] = t.cell[st[i ^ 1]].sym;
                break;
            }
        }
    }

    for (i = 0; i < nsym; i++) {
        if (w[i] > HUF_BITS) return -1;
        total += (1u << w[i]) >> 1;
    }
    if (total == 0) return -1;
    z->huf_log = high_bit(total) + 1;
    if (z->huf_log > HUF_BITS) { z->huf_log = 0; return -1; }
    /* The last weight is whatever completes the power of two, so what is
       missing has to be one itself. */
    rest = (1u << z->huf_log) - total;
    if (rest & (rest - 1)) { z->huf_log = 0; return -1; }
    w[nsym++] = (uint8_t)(high_bit(rest) + 1);

    for (k = 1; k <= z->huf_log; k++)
        for (i = 0; i < nsym; i++)
            if (w[i] == k) {
                int run = 1 << (k - 1);

                memset(z->huf_sym + at, i, (size_t)run);
                memset(z->huf_len + at, z->huf_log + 1 - k, (size_t)run);
                at += run;
            }
    return used;
}

static int huf_stream(const zstate *z, const uint8_t *p, size_t n,
                      uint8_t *out, size_t want)
{
    backbits b;
    size_t   i = 0;

    if (back_open(&b, p, n) != 0) return -1;
    /* Away from the start, four symbols to a load: at eleven bits each they
       fit in the fifty-seven one is sure to hold. */
    while (want - i >= 4 && b.pos >= 64) {
        size_t   byte = (size_t)((b.pos - 57) >> 3);
        int      have = (int)(b.pos - (int64_t)byte * 8), was = have, k;
        uint64_t w;

        memcpy(&w, b.p + byte, 8);
        for (k = 0; k < 4; k++) {
            uint32_t v = (uint32_t)(w >> (have - z->huf_log)) &
                         ((1u << z->huf_log) - 1);

            out[i++] = z->huf_sym[v];
            have -= z->huf_len[v];
        }
        b.pos -= was - have;
    }
    for (; i < want; i++) {
        uint32_t v = back_peek(&b, z->huf_log);

        out[i] = z->huf_sym[v];
        b.pos -= z->huf_len[v];
        if (b.pos < 0) return -1;
    }
    return b.pos == 0 ? 0 : -1;
}

/* 3.1.1.3.1.  Fills z->lit; returns the bytes the section took, or -1. */
static int64_t read_literals(zstate *z, const uint8_t *p, size_t n,
                             size_t *nlit)
{
    int      type, form, head;
    size_t   regen, comp, at;
    uint64_t h;

    if (n == 0) return -1;
    type = p[0] & 3;
    form = (p[0] >> 2) & 3;

    if (type < 2) {                             /* raw, or one byte repeated */
        head = form == 1 ? 2 : form == 3 ? 3 : 1;
        if ((size_t)head > n) return -1;
        regen = le(p, head) >> (head == 1 ? 3 : 4);
        comp = type == 0 ? regen : 1;
        if (regen > MAX_BLOCK || comp > n - (size_t)head) return -1;
        if (type == 0) memcpy(z->lit, p + head, regen);
        else           memset(z->lit, p[head], regen);
        *nlit = regen;
        return head + (int64_t)comp;
    }

    head = form < 2 ? 3 : form + 2;
    if ((size_t)head > n) return -1;
    h = le(p, head < 4 ? head : 4);
    if (head == 5) h |= (uint64_t)p[4] << 32;
    {
        int bits = form < 2 ? 10 : form == 2 ? 14 : 18;

        regen = (size_t)((h >> 4) & ((1u << bits) - 1));
        comp  = (size_t)((h >> (4 + bits)) & ((1u << bits) - 1));
    }
    if (regen > MAX_BLOCK || comp > n - (size_t)head) return -1;
    at = (size_t)head;
    n = at + comp;                              /* the end of this section */
    if (type == 2) {
        int64_t tree = huf_read(z, p + at, comp);

        if (tree < 0) return -1;
        at += (size_t)tree;
    } else if (z->huf_log == 0) {
        return -1;                              /* no tree to go on using */
    }
    if (form == 0) {
        if (huf_stream(z, p + at, n - at, z->lit, regen) != 0) return -1;
    } else {
        size_t part = (regen + 3) / 4, k, len;

        if (n - at < 6 || part * 3 > regen) return -1;
        p += at;
        n -= at;
        at = 6;
        for (k = 0; k < 4; k++) {
            len = k < 3 ? le(p + 2 * k, 2) : n - at;
            if (len > n - at) return -1;
            if (huf_stream(z, p + at, len, z->lit + k * part,
                           k < 3 ? part : regen - 3 * part) != 0)
                return -1;
            at += len;
        }
    }
    *nlit = regen;
    return head + (int64_t)comp;
}

/* --------------------------------------------------------- sequences */

static const uint32_t LL_BASE[36] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 18, 20, 22, 24,
    28, 32, 40, 48, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768,
    65536
};
static const uint8_t LL_BITS[36] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 3, 3,
    4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16
};
static const uint32_t ML_BASE[53] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22,
    23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 37, 39, 41, 43, 47,
    51, 59, 67, 83, 99, 131, 259, 515, 1027, 2051, 4099, 8195, 16387, 32771,
    65539
};
static const uint8_t ML_BITS[53] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 7, 8, 9, 10,
    11, 12, 13, 14, 15, 16
};

/* 3.1.1.3.2.2: the distributions a block may use without sending any. */
static const int16_t LL_PROB[36] = {
    4, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 3, 2, 1, 1, 1, 1, 1, -1, -1, -1, -1
};
static const int16_t ML_PROB[53] = {
    1, 4, 3, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1,
    -1, -1, -1, -1, -1, -1
};
static const int16_t OF_PROB[29] = {
    1, 1, 1, 1, 1, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    -1, -1, -1, -1, -1
};

/* One of the three tables, given whichever way `mode` says.  Returns the
   bytes it took, or -1. */
static int64_t read_table(fse_table *t, int which, int mode,
                          const uint8_t *p, size_t n)
{
    static const struct {
        const int16_t *prob;
        int            nprob, log, max_log, max_sym;
    } K[3] = {
        { LL_PROB, 36, 6, 9, 35 },
        { OF_PROB, 29, 5, 8, 31 },
        { ML_PROB, 53, 6, 9, 52 },
    };

    switch (mode) {
    case 0:
        fse_build(t, K[which].prob, K[which].nprob, K[which].log);
        return 0;
    case 1:                             /* one code, for every sequence */
        if (n == 0 || p[0] > K[which].max_sym) return -1;
        memset(&t->cell[0], 0, sizeof t->cell[0]);
        t->cell[0].sym = p[0];
        t->log = 0;
        t->ready = 1;
        return 1;
    case 2:
        t->ready = 0;
        return fse_read(t, p, n, K[which].max_log, K[which].max_sym);
    default:
        return t->ready ? 0 : -1;
    }
}

/* 3.1.1.5: what an offset value refers to, and the history after it. */
static uint32_t resolve_offset(uint32_t rep[3], uint32_t v, uint32_t nlit)
{
    uint32_t off;

    if (v > 3) {
        off = v - 3;
        v = 3;
    } else {
        /* With no literals between, "the same offset again" would only have
           been a longer match, so the three meanings move along by one. */
        if (nlit == 0) v++;
        if (v == 1) return rep[0];
        off = v == 4 ? rep[0] - 1 : rep[v - 1];
    }
    if (v != 2) rep[2] = rep[1];
    rep[1] = rep[0];
    rep[0] = off;
    return off;
}

/* 3.1.1.3: one compressed block.  `start` is where this frame's output
   began, which a match may not reach behind.  Returns the new end of the
   output, or -1. */
static int64_t compressed_block(zstate *z, const uint8_t *p, size_t n,
                                uint8_t *dst, size_t start, size_t made,
                                size_t cap)
{
    size_t        nlit = 0, lit = 0;
    uint32_t      nseq, i;
    int64_t       got = read_literals(z, p, n, &nlit);
    backbits      b = { 0 };
    uint32_t      st[3] = { 0 };
    int           k;

    if (got < 0) return -1;
    p += got;
    n -= (size_t)got;
    if (n == 0) return -1;
    if (p[0] < 128)      { nseq = p[0]; k = 1; }
    else if (p[0] < 255) { nseq = n < 2 ? 0 : ((p[0] - 128u) << 8) + p[1]; k = 2; }
    else                 { nseq = n < 3 ? 0 : le(p + 1, 2) + 0x7f00u; k = 3; }
    if ((size_t)k > n) return -1;
    p += k;
    n -= (size_t)k;

    if (nseq == 0) {
        if (n != 0) return -1;
    } else {
        int modes;

        if (n == 0 || (p[0] & 3)) return -1;
        modes = p[0];
        p++;
        n--;
        for (k = 0; k < 3; k++) {
            got = read_table(&z->seq[k], k, (modes >> (6 - 2 * k)) & 3, p, n);
            if (got < 0) return -1;
            p += got;
            n -= (size_t)got;
        }
        if (back_open(&b, p, n) != 0) return -1;
        for (k = 0; k < 3; k++) st[k] = back_take(&b, z->seq[k].log);
    }

    for (i = 0; i < nseq; i++) {
        const fse_cell *ll = &z->seq[LL].cell[st[LL]];
        const fse_cell *of = &z->seq[OF].cell[st[OF]];
        const fse_cell *ml = &z->seq[ML].cell[st[ML]];
        uint32_t ov = (1u << of->sym) + back_take(&b, of->sym);
        uint32_t mlen = ML_BASE[ml->sym] + back_take(&b, ML_BITS[ml->sym]);
        uint32_t llen = LL_BASE[ll->sym] + back_take(&b, LL_BITS[ll->sym]);
        uint32_t off;

        if (i + 1 < nseq) {
            st[LL] = ll->base + back_take(&b, ll->nbits);
            st[ML] = ml->base + back_take(&b, ml->nbits);
            st[OF] = of->base + back_take(&b, of->nbits);
        }
        if (b.pos < 0) return -1;
        off = resolve_offset(z->rep, ov, llen);

        if (llen > nlit - lit || (size_t)llen + mlen > cap - made) return -1;
        memcpy(dst + made, z->lit + lit, llen);
        lit += llen;
        made += llen;
        if (off == 0 || off > made - start) return -1;
        if (off >= mlen) {
            memcpy(dst + made, dst + made - off, mlen);
            made += mlen;
        } else {                /* the match runs into what it is writing */
            while (mlen--) { dst[made] = dst[made - off]; made++; }
        }
    }
    if (nseq > 0 && b.pos != 0) return -1;

    if (nlit - lit > cap - made) return -1;
    memcpy(dst + made, z->lit + lit, nlit - lit);
    return (int64_t)(made + (nlit - lit));
}

/* ---------------------------------------------------------- checksum */

/* XXH64 with a seed of zero, from its own published specification.  A frame
   keeps the low 32 bits. */
#define P1 0x9E3779B185EBCA87ull
#define P2 0xC2B2AE3D27D4EB4Full
#define P3 0x165667B19E3779F9ull
#define P4 0x85EBCA77C2B2AE63ull
#define P5 0x27D4EB2F165667C5ull

static uint64_t rotl(uint64_t v, int n) { return (v << n) | (v >> (64 - n)); }

static uint64_t le64(const uint8_t *p)
{
    return le(p, 4) | ((uint64_t)le(p + 4, 4) << 32);
}

static uint64_t xx_round(uint64_t acc, uint64_t v)
{
    return rotl(acc + v * P2, 31) * P1;
}

static uint32_t checksum(const uint8_t *p, size_t n)
{
    uint64_t h = P5;
    size_t   left = n;
    int      i;

    if (n >= 32) {
        uint64_t a[4] = { P1 + P2, P2, 0, 0 - P1 };

        for (; left >= 32; left -= 32, p += 32)
            for (i = 0; i < 4; i++) a[i] = xx_round(a[i], le64(p + 8 * i));
        h = rotl(a[0], 1) + rotl(a[1], 7) + rotl(a[2], 12) + rotl(a[3], 18);
        for (i = 0; i < 4; i++) h = (h ^ xx_round(0, a[i])) * P1 + P4;
    }
    h += n;
    for (; left >= 8; left -= 8, p += 8)
        h = rotl(h ^ xx_round(0, le64(p)), 27) * P1 + P4;
    if (left >= 4) {
        h = rotl(h ^ le(p, 4) * P1, 23) * P2 + P3;
        left -= 4;
        p += 4;
    }
    for (; left > 0; left--, p++) h = rotl(h ^ *p * P5, 11) * P1;
    h = (h ^ (h >> 33)) * P2;
    h = (h ^ (h >> 29)) * P3;
    return (uint32_t)(h ^ (h >> 32));
}

/* ------------------------------------------------------------ frames */

/* 3.1.1.  Takes *pp past the frame and returns the new end of the output,
   or -1. */
static int64_t read_frame(zstate *z, const uint8_t **pp, const uint8_t *end,
                          uint8_t *dst, size_t made, size_t cap)
{
    const uint8_t *p = *pp + 4;
    size_t         start = made;
    uint64_t       size = 0;
    int            flags, single, idlen, szlen, last;

    if (p >= end) return -1;
    flags = *p++;
    single = (flags >> 5) & 1;
    if (flags & 8) return -1;                   /* reserved, must be zero */
    idlen = (flags & 3) == 3 ? 4 : flags & 3;
    szlen = flags >> 6 ? 1 << (flags >> 6) : single;
    if (end - p < (ptrdiff_t)(!single + idlen + szlen)) return -1;
    /* The window says how much history a decoder has to keep.  The whole
       output is in memory here, so there is nothing to size by it. */
    if (!single) p++;
    if (le(p, idlen) != 0) return -1;           /* wants a dictionary */
    p += idlen;
    if (szlen == 8) size = le64(p);
    else            size = le(p, szlen) + (szlen == 2 ? 256u : 0u);
    p += szlen;
    if (szlen && size > cap - made) return -1;

    /* A frame starts knowing nothing the last one knew. */
    z->huf_log = 0;
    z->seq[LL].ready = z->seq[OF].ready = z->seq[ML].ready = 0;
    z->rep[0] = 1;
    z->rep[1] = 4;
    z->rep[2] = 8;

    do {
        uint32_t h;
        size_t   n, took;
        int64_t  got;

        if (end - p < 3) return -1;
        h = le(p, 3);
        p += 3;
        last = h & 1;
        n = h >> 3;
        took = (h & 6) == 2 ? 1 : n;            /* RLE sends a single byte */
        if (took > (size_t)(end - p)) return -1;
        switch ((h >> 1) & 3) {
        case 0:
            if (n > cap - made) return -1;
            memcpy(dst + made, p, n);
            made += n;
            break;
        case 1:
            if (n > cap - made) return -1;
            memset(dst + made, *p, n);
            made += n;
            break;
        case 2:
            got = compressed_block(z, p, n, dst, start, made, cap);
            if (got < 0) return -1;
            made = (size_t)got;
            break;
        default:
            return -1;
        }
        p += took;
    } while (!last);

    if (szlen && made - start != size) return -1;
    if (flags & 4) {
        if (end - p < 4 || le(p, 4) != checksum(dst + start, made - start))
            return -1;
        p += 4;
    }
    *pp = p;
    return (int64_t)made;
}

int64_t gty_zstd_decode(const void *src, size_t srclen, void *dst,
                        size_t dstcap)
{
    const uint8_t *p = src, *end = p + srclen;
    zstate        *z;
    int64_t        made = 0;
    int            frames = 0;

    z = malloc(sizeof *z);
    if (!z) return -1;
    while (made >= 0 && end - p >= 4) {
        uint32_t magic = le(p, 4);

        if (magic == 0xFD2FB528u) {
            made = read_frame(z, &p, end, dst, (size_t)made, dstcap);
            frames++;
        } else if ((magic & 0xFFFFFFF0u) == 0x184D2A50u) {
            /* 3.1.2: somebody else's business, with its length on it. */
            if (end - p < 8 || le(p + 4, 4) > (size_t)(end - p) - 8) made = -1;
            else p += 8 + (size_t)le(p + 4, 4);
        } else {
            break;          /* padding after the data, as the inflate allows */
        }
    }
    free(z);
    return frames ? made : -1;
}
