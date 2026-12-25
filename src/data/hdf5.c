/* hdf5.c -- enough of HDF5 to find the arrays in a file and read them.
 *
 * Written from the "HDF5 File Format Specification Version 3.0" (The HDF
 * Group), the NetCDF-4 notes on how dimensions and coordinates are kept in
 * one, and the HDF5 Dimension Scale Specification.
 *
 * An HDF5 file is a graph.  A superblock points at a root group, a group at
 * the objects in it, an object at the blocks that describe it, and nearly
 * every one of those pointers is an offset somebody else wrote down.  Two
 * rules keep that safe, and everything below leans on them:
 *
 *   - bytes are only reached through `span`, which knows where they end and
 *     answers zero past it, and through `block`, which will not read outside
 *     the file;
 *   - `block` counts.  A file that points in circles, or fans out into the
 *     same few blocks for ever, runs out of reads instead of running on.
 *
 * Checksums on metadata are not verified.  They would find a damaged file
 * sooner; they would not make reading one any safer, since a file made on
 * purpose has good ones.
 */
#include "data/hdf5.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/cf.h"
#include "platform/platform.h"
#include "util/inflate.h"
#include "util/util.h"

#define UNDEF UINT64_MAX

enum {
    OPEN_READS  = 400000,         /* blocks read while opening             */
    FIND_READS  = 64,             /* and while finding one chunk           */
    MAX_OBJECTS = 16384,
    MAX_META    = 16 << 20,       /* bytes in one block of metadata        */
    MAX_CHUNK   = 256 << 20,      /* and in one chunk of samples           */
    MAX_FILTERS = 8,
    MAX_DEPTH   = 16,             /* of a version 2 B-tree                 */
    MAX_STRINGS = 64,             /* of varying length, of one thing       */
    CACHE_SLOTS = 64,
    CACHE_BYTES = 128 << 20
};

/* ------------------------------------------------------- bytes and blocks */

typedef struct {
    gty_file *f;
    uint64_t  size, base;         /* of the file; and what offsets are from */
    int       so, sl;             /* bytes in an offset, and in a length    */
    int       reads;              /* left                                   */
} h5;

typedef struct { const uint8_t *p, *end; } span;

static uint64_t rd(const uint8_t *p, int n)
{
    uint64_t v = 0;

    while (n-- > 0) v = v << 8 | p[n];
    return v;
}

/* The next n bytes, or NULL and nothing left. */
static const uint8_t *take(span *s, size_t n)
{
    const uint8_t *p = s->p;

    if (n > (size_t)(s->end - s->p)) { s->p = s->end; return NULL; }
    s->p += n;
    return p;
}

static uint64_t num(span *s, int n)
{
    const uint8_t *p = take(s, (size_t)n);
    return p ? rd(p, n) : 0;
}

/* An offset, all ones being the format's way of saying there is none. */
static uint64_t offset(const uint8_t *p, int so)
{
    uint64_t v = rd(p, so);
    return so < 8 && v == (UINT64_C(1) << (8 * so)) - 1 ? UNDEF : v;
}

static uint64_t num_offset(const h5 *h, span *s)
{
    const uint8_t *p = take(s, (size_t)h->so);
    return p ? offset(p, h->so) : UNDEF;
}

/* n bytes at an offset, the caller's to free; NULL when they are not there. */
static uint8_t *block(h5 *h, uint64_t at, uint64_t n)
{
    uint8_t *b;

    if (h->reads-- <= 0) return NULL;
    if (at > h->size - h->base || n > h->size - h->base - at || n == 0)
        return NULL;
    b = malloc((size_t)n);
    if (!b) return NULL;
    if (gty_file_pread(h->f, b, (size_t)n, h->base + at) != 0) {
        free(b);
        return NULL;
    }
    return b;
}

/* The same, for a block that has to begin with a four-letter signature. */
static uint8_t *signed_block(h5 *h, uint64_t at, uint64_t n, const char *sig)
{
    uint8_t *b = n >= 4 && n <= MAX_META ? block(h, at, n) : NULL;

    if (b && memcmp(b, sig, 4) != 0) { free(b); b = NULL; }
    return b;
}

static int log2_of(uint64_t v)
{
    int n = 0;
    while (v >>= 1) n++;
    return n;
}

static int is_pow2(uint64_t v) { return v && !(v & (v - 1)); }

/* Bytes needed for any number up to v, as the format counts them. */
static int bytes_for(uint64_t v) { return log2_of(v) / 8 + 1; }

/* ---------------------------------------------------- B-trees, version 2 */

typedef struct {
    uint64_t root;
    int      type, nroot, depth;
    uint32_t node, rec;                 /* bytes in a node, and in a record */
    int      nsz;                       /* bytes in a count of records      */
    int      tsz[MAX_DEPTH + 1];        /* bytes in a count of everything
                                           below, by height                 */
} bt2;

static int bt2_open(h5 *h, uint64_t at, bt2 *t)
{
    uint8_t *b = signed_block(h, at, 16 + (uint64_t)h->so + 2, "BTHD");
    double   total;
    uint64_t most;
    int      u;

    if (!b) return -1;
    memset(t, 0, sizeof *t);
    t->type  = b[5];
    t->node  = (uint32_t)rd(b + 6, 4);
    t->rec   = (uint32_t)rd(b + 10, 2);
    t->depth = (int)rd(b + 12, 2);
    t->root  = offset(b + 16, h->so);
    t->nroot = (int)rd(b + 16 + h->so, 2);
    free(b);
    if (t->rec == 0 || t->node < 10 + t->rec || t->node > MAX_META ||
        t->depth > MAX_DEPTH)
        return -1;

    /* The width of the counts in a node is not written down: it follows from
       how many records could be below, worked out from the leaves up. */
    most   = (t->node - 10) / t->rec;
    t->nsz = bytes_for(most);
    total  = (double)most;
    for (u = 1; u <= t->depth; u++) {
        uint32_t ptr = (uint32_t)(h->so + t->nsz + t->tsz[u - 1]);

        if (t->node < 10 + ptr) return -1;
        most     = (t->node - 10 - ptr) / (t->rec + ptr);
        total    = ((double)most + 1.0) * total + (double)most;
        t->tsz[u] = total >= 18446744073709551615.0
                        ? 8 : bytes_for((uint64_t)total);
    }
    return 0;
}

static uint8_t *bt2_node(h5 *h, const bt2 *t, uint64_t at, int nrec, int depth)
{
    uint64_t ptr = (uint64_t)(h->so + t->nsz + (depth ? t->tsz[depth - 1] : 0));

    if (6 + (uint64_t)nrec * t->rec + (depth ? (uint64_t)(nrec + 1) * ptr : 0)
        > t->node)
        return NULL;
    return signed_block(h, at, t->node, depth ? "BTIN" : "BTLF");
}

/* The i-th child of a node, and how many records it has. */
static uint64_t bt2_child(const h5 *h, const bt2 *t, const uint8_t *b,
                          int nrec, int depth, int i, int *n)
{
    const uint8_t *p = b + 6 + (size_t)nrec * t->rec +
                       (size_t)i * (size_t)(h->so + t->nsz + t->tsz[depth - 1]);

    *n = (int)rd(p + h->so, t->nsz) & 0xffffff;
    return offset(p, h->so);
}

typedef void visitor(h5 *h, const uint8_t *rec, void *with);

static void bt2_visit(h5 *h, const bt2 *t, uint64_t at, int nrec, int depth,
                      visitor *fn, void *with)
{
    uint8_t *b;
    int      i;

    if (at == UNDEF || (nrec == 0 && depth == 0)) return;
    b = bt2_node(h, t, at, nrec, depth);
    if (!b) return;
    for (i = 0; i < nrec; i++) fn(h, b + 6 + (size_t)i * t->rec, with);
    for (i = 0; depth && i <= nrec; i++) {
        int      n;
        uint64_t c = bt2_child(h, t, b, nrec, depth, i, &n);

        bt2_visit(h, t, c, n, depth - 1, fn, with);
    }
    free(b);
}

/* ------------------------------------------------------------ the two heaps */

/* Where dense links and attributes are kept: blocks that double in size row
   by row, and an identifier that is an offset into all of them laid end to
   end. */
typedef struct {
    uint64_t root, start, maxdirect, huge;
    int      idlen, offsz, lensz, width, nrows, filtered;
} fheap;

static int fheap_open(h5 *h, uint64_t at, fheap *fh)
{
    span     s;
    int      bits;
    uint64_t maxobj;
    uint8_t *b = signed_block(h, at, (uint64_t)(22 + 12 * h->sl + 3 * h->so), "FRHP");

    if (!b) return -1;
    s.p = b + 5;
    s.end = b + 22 + 12 * h->sl + 3 * h->so;
    memset(fh, 0, sizeof *fh);
    fh->idlen    = (int)num(&s, 2);
    fh->filtered = num(&s, 2) != 0;
    (void)num(&s, 1);
    maxobj = num(&s, 4);
    (void)num(&s, h->sl);
    fh->huge = num_offset(h, &s);
    (void)take(&s, (size_t)(h->sl + h->so + 8 * h->sl));
    fh->width     = (int)num(&s, 2);
    fh->start     = num(&s, h->sl);
    fh->maxdirect = num(&s, h->sl);
    bits          = (int)num(&s, 2);
    (void)num(&s, 2);
    fh->root  = num_offset(h, &s);
    fh->nrows = (int)num(&s, 2);
    free(b);
    if (!is_pow2(fh->start) || !is_pow2(fh->maxdirect) || fh->width < 1 ||
        !is_pow2((uint64_t)fh->width) || fh->maxdirect < fh->start ||
        fh->maxdirect > UINT32_MAX || fh->start > UINT32_MAX ||
        bits < 1 || bits > 64 || fh->filtered)
        return -1;
    fh->offsz = (bits + 7) / 8;
    fh->lensz = GTY_MIN((log2_of(fh->maxdirect) + 7) / 8, bytes_for(maxobj));
    return 0;
}

/* An object too big for the heap's own blocks, which is an attribute over 4 kB
   -- a history, or a projection as WKT.  It is on its own in the file and a
   tree says where, by a number that is all the identifier has in it. */
typedef struct { uint64_t want, at, len; } hugeobj;

static void huge_one(h5 *h, const uint8_t *rec, void *with)
{
    hugeobj *g = with;

    if (rd(rec + h->so + h->sl, h->sl) != g->want) return;
    g->at  = offset(rec, h->so);
    g->len = rd(rec + h->so, h->sl);
}

static uint8_t *huge_get(h5 *h, const fheap *fh, const uint8_t *id, size_t *len)
{
    hugeobj g = { 0, UNDEF, 0 };
    bt2     t;

    if (fh->huge == UNDEF || bt2_open(h, fh->huge, &t) != 0 || t.type != 1 ||
        t.rec != (uint32_t)(h->so + 2 * h->sl))
        return NULL;
    g.want = rd(id + 1, GTY_MIN(fh->idlen - 1, h->sl));
    bt2_visit(h, &t, t.root, t.nroot, t.depth, huge_one, &g);
    if (g.at == UNDEF || g.len > MAX_META) return NULL;
    *len = (size_t)g.len;
    return block(h, g.at, g.len);
}

/* The bytes an identifier stands for. */
static uint8_t *fheap_get(h5 *h, const fheap *fh, const uint8_t *id, size_t *len)
{
    int      kind = id[0] >> 4 & 3, rows = fh->nrows, level;
    uint64_t off, n, at = fh->root, size = fh->start, rel;

    if (kind == 2) {
        uint8_t *b;

        *len = (size_t)(id[0] & 15) + 1;
        if (*len >= (size_t)fh->idlen) return NULL;
        b = gty_xmalloc(*len);
        memcpy(b, id + 1, *len);
        return b;
    }
    if (kind == 1) return huge_get(h, fh, id, len);
    if (kind != 0 || 1 + fh->offsz + fh->lensz > fh->idlen) return NULL;
    rel = off = rd(id + 1, fh->offsz);
    n = rd(id + 1 + fh->offsz, fh->lensz);

    for (level = 0; rows > 0; level++) {
        uint64_t wide = fh->start * (uint64_t)fh->width, first;
        int      row = rel < wide ? 0 : log2_of(rel / wide) + 1, col;
        int      direct = log2_of(fh->maxdirect) - log2_of(fh->start) + 2;
        uint8_t *b;

        if (row >= rows || row > 62 || level > 32) return NULL;
        size  = row ? fh->start << (row - 1) : fh->start;
        first = row ? wide << (row - 1) : 0;
        col   = (int)((rel - first) / size);
        b = signed_block(h, at, 5 + (uint64_t)h->so + (uint64_t)fh->offsz +
                         (uint64_t)(row * fh->width + col + 1) * (uint64_t)h->so,
                         "FHIB");
        if (!b) return NULL;
        at = offset(b + 5 + h->so + fh->offsz +
                    (size_t)(row * fh->width + col) * (size_t)h->so, h->so);
        free(b);
        if (at == UNDEF) return NULL;
        rel -= first + (uint64_t)col * size;
        rows = row < direct ? 0 : log2_of(size) - log2_of(wide) + 1;
    }
    if (rel >= size || n > size - rel || n == 0 || at == UNDEF) return NULL;
    *len = (size_t)n;
    return block(h, at + rel, n);
}

/* Where values of varying length are kept, the strings some writers use for
   attributes and the lists that tie a variable to its dimensions. */
static uint8_t *gheap_get(h5 *h, uint64_t at, uint32_t index, size_t *len)
{
    uint8_t *b = signed_block(h, at, 8 + (uint64_t)h->sl, "GCOL"), *got = NULL;
    uint64_t size;
    span     s;

    if (!b) return NULL;
    size = rd(b + 8, h->sl);
    free(b);
    b = signed_block(h, at, size, "GCOL");
    if (!b) return NULL;
    s.p = b;
    s.end = b + size;
    (void)take(&s, 8 + (size_t)h->sl);
    while (s.end - s.p >= 8 + h->sl) {
        uint32_t       i = (uint32_t)num(&s, 2);
        uint64_t       n;
        const uint8_t *p;

        (void)num(&s, 6);
        n = num(&s, h->sl);
        if (i == 0 || n > (uint64_t)(s.end - s.p)) break;
        p = take(&s, (size_t)n);
        if (i == index && p && n) {
            got = gty_xmalloc((size_t)n);
            memcpy(got, p, (size_t)n);
            *len = (size_t)n;
            break;
        }
        (void)take(&s, (size_t)((8 - n % 8) % 8));
    }
    free(b);
    return got;
}

/* ------------------------------------------------------ what an object says */

typedef struct {
    int         cls;                      /* as the format numbers them     */
    uint32_t    size;
    gty_nc_type type;                     /* NONE unless it is a number     */
    int         big;
    int         vstring, vref;            /* varying length: of text, or of
                                             references                     */
    const char *why;                      /* a number this does not read    */
} dtype;

typedef struct {
    int      nd;                          /* -1 for a null one              */
    int      over;                        /* had more dimensions than kept  */
    uint64_t dim[GTY_NC_MAXDIMS], max[GTY_NC_MAXDIMS];
} dspace;

typedef struct { char *name; uint64_t at, order; } h5link;

/* How a chunk is found.  The numbers are the format's own, but for the first:
   the version 1 B-tree every index was until 1.10. */
enum { IX_BT1 = 0, IX_SINGLE = 1, IX_NONE = 2, IX_FIXED = 3, IX_EXT = 4,
       IX_BT2 = 5 };

typedef struct {
    int      nd, cls;                     /* 0 compact, 1 contiguous,
                                             2 chunked, 3 virtual           */
    uint64_t at;
    uint8_t *compact;
    uint64_t nbytes;                      /* contiguous or compact          */
    uint64_t dim[GTY_NC_MAXDIMS], chunk[GTY_NC_MAXDIMS];
    uint64_t grid[GTY_NC_MAXDIMS];        /* chunks across, as the indexes
                                             that count them count them     */
    int      unlimited;                   /* which dimension is, or -1      */
    uint64_t cbytes;                      /* a chunk, unpacked              */
    uint32_t elem;
    int      index, whole_edges;          /* chunks over the edge are not
                                             filtered                       */
    uint64_t one_size;                    /* IX_SINGLE's                    */
    uint32_t one_mask;
    uint64_t ablock, nelem;               /* the arrays': first block, count */
    int      esz, page, nidx, minptr, minel, bits;
    bt2      tree;
    int      nf;
    struct { int id; uint32_t arg; } filter[MAX_FILTERS];
    uint8_t  fill[8];
    gty_nc_type type;
    int      big;
} h5_var;

typedef struct {
    dspace      space;
    dtype       type;
    h5_var      v;
    int         has_space, has_type, has_layout, is_group;
    char        why[128];
    uint64_t    scale[GTY_NC_MAXDIMS];    /* from DIMENSION_LIST            */
    gty_nc_att *att;
    int         natt, ranked;             /* they came in another order     */
    h5link     *link;
    int         nlink;
    uint64_t    sym_tree, sym_heap;       /* an old group's                 */
    uint64_t    lheap, ltree, aheap, atree;   /* dense links and attributes */
} object;

static void object_free(object *o)
{
    int i;

    for (i = 0; i < o->nlink; i++) free(o->link[i].name);
    gty_nc_free_atts(o->att, o->natt);
    free(o->link);
    free(o->v.compact);
}

static void say_why(object *o, const char *why)
{
    if (!o->why[0]) snprintf(o->why, sizeof o->why, "%s", why);
}

static void read_dspace(const h5 *h, span *s, dspace *d)
{
    int ver = (int)num(s, 1), nd = (int)num(s, 1), flags = (int)num(s, 1), i;

    memset(d, 0, sizeof *d);
    if (ver == 1) (void)take(s, 5);
    else if (num(s, 1) == 2) { d->nd = -1; return; }
    d->over = nd > GTY_NC_MAXDIMS;
    for (i = 0; i < nd; i++) {
        uint64_t n = num(s, h->sl);
        if (i < GTY_NC_MAXDIMS) d->dim[i] = d->max[i] = n;
    }
    for (i = 0; (flags & 1) && i < nd; i++) {
        const uint8_t *p = take(s, (size_t)h->sl);
        if (p && i < GTY_NC_MAXDIMS) d->max[i] = offset(p, h->sl);
    }
    d->nd = GTY_MIN(nd, GTY_NC_MAXDIMS);
}

static void read_dtype(span *s, dtype *t, int nested)
{
    uint32_t head = (uint32_t)num(s, 4), bits = head >> 8;
    int      ver = (int)(head >> 4 & 15);

    memset(t, 0, sizeof *t);
    t->cls  = (int)(head & 15);
    t->size = (uint32_t)num(s, 4);
    t->big  = (int)(bits & 1);
    if (t->cls == 0) {
        static const gty_nc_type T[2][4] = {
            { GTY_NC_U8, GTY_NC_U16, GTY_NC_U32, GTY_NC_U64 },
            { GTY_NC_I8, GTY_NC_I16, GTY_NC_I32, GTY_NC_I64 }
        };
        uint32_t shift = (uint32_t)num(s, 2), prec = (uint32_t)num(s, 2);

        if (is_pow2(t->size) && t->size <= 8 && !shift && prec == t->size * 8)
            t->type = T[bits >> 3 & 1][log2_of(t->size)];
        else
            t->why = "holds integers that do not fill their bytes";
    } else if (t->cls == 1) {
        const uint8_t *p = take(s, 12);
        static const uint8_t F4[12] = { 0, 0, 32, 0, 23, 8, 0, 23, 127, 0, 0, 0 };
        static const uint8_t F8[12] = { 0, 0, 64, 0, 52, 11, 0, 52, 255, 3, 0, 0 };
        uint32_t       sign = bits >> 8 & 255;

        if (p && t->size == 4 && !memcmp(p, F4, 12) && sign == 31 && !(bits & 64))
            t->type = GTY_NC_F32;
        else if (p && t->size == 8 && !memcmp(p, F8, 12) && sign == 63 && !(bits & 64))
            t->type = GTY_NC_F64;
        else
            t->why = "holds floats that are not IEEE 32- or 64-bit";
    } else if (t->cls == 4) {
        t->why = "holds bit fields";
    } else if (t->cls == 8 && !nested) {
        /* An enumeration is its base type and some names for the values. */
        dtype base;

        read_dtype(s, &base, 1);
        if (ver >= 1 && base.size == t->size) {
            t->type = base.type;
            t->big  = base.big;
            t->why  = base.why;
        }
    } else if (t->cls == 9 && !nested) {
        dtype base;

        read_dtype(s, &base, 1);
        t->vstring = (bits & 15) == 1;
        t->vref    = base.cls == 7;
    }
}

static void read_message(h5 *h, object *o, int type, int flags, span s);

/* A message may be a pointer to the same message in another object, which is
   how a named datatype is used.  Follows it for a datatype and gives up on
   the rest. */
static int shared_dtype(h5 *h, span *s, dtype *t);

/* `n` strings one after another, of either kind, joined by commas; NULL when
   there is nothing in them.  Those of varying length are each a length, and
   an address and an index in a global heap. */
static char *strings(h5 *h, const dtype *t, span s, uint64_t n, int *cut)
{
    gty_buf  b = { 0, 0, 0 };
    uint64_t i;

    for (i = 0; i < n && !*cut; i++) {
        const uint8_t *p;
        uint8_t       *g = NULL;
        size_t         len = 0;

        if (t->vstring) {
            uint64_t at;
            uint32_t ix;

            if (s.end - s.p < 8 + h->so) break;
            (void)num(&s, 4);
            at = num_offset(h, &s);
            ix = (uint32_t)num(&s, 4);
            /* Each costs a read of the heap it is in.  A list of names is
               dozens and not thousands. */
            if (i >= MAX_STRINGS) { *cut = 1; break; }
            p = g = at == UNDEF ? NULL : gheap_get(h, at, ix, &len);
        } else {
            p = take(&s, t->size);
            len = t->size;
        }
        if (p) {
            len = strnlen((const char *)p, len);
            while (len && p[len - 1] == ' ') len--;
            if (len && b.len) gty_buf_puts(&b, ", ");
            *cut = b.len + len > GTY_NC_MAXTEXT;
            gty_buf_append(&b, p, GTY_MIN(len, GTY_NC_MAXTEXT));
        }
        free(g);
    }
    if (!b.len) { gty_buf_free(&b); return NULL; }
    gty_buf_append(&b, "", 1);
    return b.data;
}

static void add_att(object *o, gty_nc_att *a)
{
    if (!o->ranked) a->order = (uint32_t)o->natt;
    if (o->natt % 32 == 0)
        o->att = gty_xrealloc(o->att, ((size_t)o->natt + 32) * sizeof *o->att);
    o->att[o->natt++] = *a;
}

static void read_att(h5 *h, object *o, span s, uint32_t order)
{
    int            ver = (int)num(&s, 1), flags = (int)num(&s, 1), pad;
    size_t         nn = (size_t)num(&s, 2), nt = (size_t)num(&s, 2);
    size_t         ns = (size_t)num(&s, 2);
    const uint8_t *name, *pt, *ps;
    span           st, ss;
    dtype          t;
    dspace         d;
    gty_nc_att     a;
    uint64_t       n = 1;
    int            i;

    if (ver < 1 || ver > 3) return;
    if (ver == 3) (void)num(&s, 1);
    if (ver == 1) flags = 0;                           /* reserved in it  */
    pad  = ver == 1 ? 7 : 0;
    name = take(&s, (nn + (size_t)pad) & ~(size_t)pad);
    pt   = take(&s, (nt + (size_t)pad) & ~(size_t)pad);
    ps   = take(&s, (ns + (size_t)pad) & ~(size_t)pad);
    if (!name || !pt || !ps || nn < 1 || (flags & 2)) return;
    st.p = pt; st.end = pt + nt;
    ss.p = ps; ss.end = ps + ns;
    if (flags & 1) { if (shared_dtype(h, &st, &t) != 0) return; }
    else           read_dtype(&st, &t, 0);
    read_dspace(h, &ss, &d);
    if (d.nd < 0 || d.over || t.size == 0) return;
    for (i = 0; i < d.nd; i++) {
        if (d.dim[i] > 65536) return;
        n *= d.dim[i];
        if (n > 65536) return;
    }

    memset(&a, 0, sizeof a);
    a.order = order;
    a.total = (int64_t)n;
    if (t.type != GTY_NC_NONE) {
        const uint8_t *p = n ? take(&s, (size_t)n * t.size) : NULL;

        if (!p) return;
        a.type = t.type;
        a.n = (int)GTY_MIN(n, GTY_NC_MAXNUMS);
        a.num = gty_xmalloc((size_t)a.n * sizeof *a.num);
        gty_nc_decode(t.type, t.big, p, t.size, a.n, a.num);
    } else if (t.cls == 3 || t.vstring) {
        a.type = GTY_NC_CHAR;
        a.text = strings(h, &t, s, n, &a.cut);
    } else if (t.vref) {
        /* Each value is a length, and an address and index in a global heap:
           one for each dimension. */
        for (i = 0; i < (int)n && i < GTY_NC_MAXDIMS; i++) {
            uint64_t at;
            uint32_t ix;
            size_t   len = 0;
            uint8_t *g;

            (void)num(&s, 4);
            at = num_offset(h, &s);
            ix = (uint32_t)num(&s, 4);
            if (at == UNDEF) break;
            g = gheap_get(h, at, ix, &len);
            if (!g) continue;
            if (len >= (size_t)h->so && nn >= 14 &&
                memcmp(name, "DIMENSION_LIST", 14) == 0)
                o->scale[i] = offset(g, h->so);
            free(g);
        }
    }
    if (!a.text && !a.num) return;
    a.name = gty_xcalloc(nn + 1, 1);
    memcpy(a.name, name, nn);
    add_att(o, &a);
}

static void add_link(object *o, const char *name, size_t n, uint64_t at,
                     uint64_t order)
{
    h5link *k;

    if (at == UNDEF || n == 0) return;
    if (o->nlink % 64 == 0)
        o->link = gty_xrealloc(o->link, ((size_t)o->nlink + 64) * sizeof *o->link);
    k = &o->link[o->nlink++];
    k->name = gty_xcalloc(n + 1, 1);
    memcpy(k->name, name, n);
    k->at    = at;
    k->order = order;
}

/* Hard links only.  A soft one is a second name for something that has a
   first, and an external one is another file. */
static void read_link(const h5 *h, object *o, span s)
{
    int            ver = (int)num(&s, 1), flags = (int)num(&s, 1), kind = 0;
    uint64_t       order = 0, n;
    const uint8_t *name;

    if (ver != 1) return;
    if (flags & 8)  kind = (int)num(&s, 1);
    if (flags & 4)  order = num(&s, 8);
    if (flags & 16) (void)num(&s, 1);
    n = num(&s, 1 << (flags & 3));
    if (kind != 0 || n > 1024) return;
    name = take(&s, (size_t)n);
    if (name) add_link(o, (const char *)name, (size_t)n, num_offset(h, &s), order);
}

static void read_filters(object *o, span s)
{
    /* The ones met in the wild, by the numbers they are registered under. */
    static const struct { int id; const char *name; } F[] = {
        { 4, "szip" }, { 5, "n-bit packing" }, { 6, "scale-offset packing" },
        { 307, "bzip2" }, { 32000, "LZF" }, { 32001, "Blosc" },
        { 32004, "LZ4" }, { 32008, "bitshuffle" }, { 32013, "ZFP" },
        { 32015, "Zstandard" }, { 32017, "SZ" }, { 32026, "Blosc2" }
    };
    int ver = (int)num(&s, 1), n = (int)num(&s, 1), i;

    if (ver == 1) (void)take(&s, 6);
    if ((ver != 1 && ver != 2) || n > MAX_FILTERS) {
        say_why(o, "is filtered in a way this does not know");
        return;
    }
    for (i = 0; i < n; i++) {
        int      id = (int)num(&s, 2), args;
        size_t   nn = ver == 1 || id >= 256 ? (size_t)num(&s, 2) : 0;
        uint32_t arg;

        (void)num(&s, 2);
        args = (int)num(&s, 2);
        if (ver == 1) nn = (nn + 7) & ~(size_t)7;
        (void)take(&s, nn);
        arg = args ? (uint32_t)num(&s, 4) : 0;
        if (args > 1) (void)take(&s, ((size_t)args - 1) * 4);
        if (ver == 1 && args % 2) (void)take(&s, 4);

        o->v.filter[i].id  = id;
        o->v.filter[i].arg = arg;
        if (id < 1 || id > 3) {
            const char *name = "a filter this does not know";
            size_t      k;

            for (k = 0; k < sizeof F / sizeof F[0]; k++)
                if (F[k].id == id) name = F[k].name;
            snprintf(o->why, sizeof o->why,
                     "is compressed with %s -- h5repack -f GZIP=4 IN OUT "
                     "rewrites it", name);
        }
    }
    o->v.nf = n;
}

/* The samples of an array small enough to be kept in its header. */
static void keep_compact(h5_var *v, span *s)
{
    const uint8_t *p = take(s, (size_t)v->nbytes);

    free(v->compact);
    v->compact = NULL;
    if (p && v->nbytes) {
        v->compact = gty_xmalloc((size_t)v->nbytes);
        memcpy(v->compact, p, (size_t)v->nbytes);
    }
}

static void read_layout(h5 *h, object *o, span s)
{
    h5_var *v = &o->v;
    int     ver = (int)num(&s, 1), nd, i, enc = 4, flags = 0;

    o->has_layout = 1;
    if (ver == 1 || ver == 2) {
        /* HDF5 1.6.2 and before, which is what the Aura satellite's products
           and KNMI's radar volumes are still written as.  The sizes here are
           the array's own again except when it is chunked, and a
           contiguous one does not say how long it is. */
        nd = (int)num(&s, 1);
        v->cls = (int)num(&s, 1);
        (void)take(&s, 5);
        if (v->cls != 0) v->at = num_offset(h, &s);
        if (v->cls > 2) {
            say_why(o, "is stored in a way this does not know");
            return;
        }
        if (v->cls != 2) {
            (void)take(&s, 4 * (size_t)nd);
            if (v->cls == 0) {
                v->nbytes = num(&s, 4);
                keep_compact(v, &s);
            }
            return;
        }
        if (nd < 2 || nd > GTY_NC_MAXDIMS + 1) {
            say_why(o, "is chunked in a way this does not know");
            return;
        }
        v->nd = nd - 1;
        for (i = 0; i < v->nd; i++) v->chunk[i] = num(&s, 4);
        v->elem = (uint32_t)num(&s, 4);
        v->index = IX_BT1;
        return;
    }
    if (ver < 3 || ver > 4) {
        char why[96];

        snprintf(why, sizeof why, "is stored in layout version %d, and this "
                 "reads 1 to 4 -- h5repack IN OUT rewrites it", ver);
        say_why(o, why);
        return;
    }
    v->cls = (int)num(&s, 1);
    if (v->cls == 0) {
        v->nbytes = num(&s, 2);
        keep_compact(v, &s);
        return;
    }
    if (v->cls == 1) {
        v->at     = num_offset(h, &s);
        v->nbytes = num(&s, h->sl);
        return;
    }
    if (v->cls == 3) {
        say_why(o, "is a virtual dataset, a view of arrays in other files");
        return;
    }
    if (v->cls != 2) { say_why(o, "is stored in a way this does not know"); return; }

    if (ver == 4) {
        flags = (int)num(&s, 1);
        v->whole_edges = flags & 1;
    }
    nd = (int)num(&s, 1) - 1;                /* the last is the sample size */
    if (ver == 3) v->at = num_offset(h, &s);
    else          enc = (int)num(&s, 1);
    if (nd < 1 || nd > GTY_NC_MAXDIMS || enc < 1 || enc > 8) {
        say_why(o, "is chunked in a way this does not know");
        return;
    }
    v->nd = nd;
    for (i = 0; i < nd; i++) v->chunk[i] = num(&s, enc);
    v->elem = (uint32_t)num(&s, enc);
    if (ver == 3) { v->index = IX_BT1; return; }

    v->index = (int)num(&s, 1);
    switch (v->index) {
    case IX_SINGLE:
        if (flags & 2) {
            v->one_size = num(&s, h->sl);
            v->one_mask = (uint32_t)num(&s, 4);
        }
        break;
    case IX_NONE:  break;
    case IX_FIXED: (void)take(&s, 1); break;    /* said again where they are */
    case IX_EXT:   (void)take(&s, 5); break;
    case IX_BT2:   (void)take(&s, 6); break;
    default:       say_why(o, "is indexed in a way this does not know"); return;
    }
    v->at = num_offset(h, &s);
}

static void read_fill(object *o, int type, span s)
{
    int            ver = 0, there = 1;
    uint64_t       n;
    const uint8_t *p;

    if (type == 5) {
        ver = (int)num(&s, 1);
        if (ver == 3) {
            there = (int)num(&s, 1) & 32;
        } else {
            (void)num(&s, 2);
            there = (int)num(&s, 1) || ver == 1;
        }
    }
    if (!there) return;
    n = num(&s, 4);
    if (n < 1 || n > 8) return;
    p = take(&s, (size_t)n);
    if (p) memcpy(o->v.fill, p, (size_t)n);
}

static void read_message(h5 *h, object *o, int type, int flags, span s)
{
    /* Only a datatype is worth following to where it is shared from. */
    if ((flags & 2) && type != 3) return;
    switch (type) {
    case 1:
        read_dspace(h, &s, &o->space);
        o->has_space = 1;
        break;
    case 2: {
        int f;

        (void)num(&s, 1);
        f = (int)num(&s, 1);
        if (f & 1) (void)num(&s, 8);
        o->lheap = num_offset(h, &s);
        o->ltree = num_offset(h, &s);
        o->is_group = 1;
        break;
    }
    case 3:
        if (!(flags & 2)) read_dtype(&s, &o->type, 0);
        else if (shared_dtype(h, &s, &o->type) != 0) break;
        o->has_type = 1;
        break;
    case 4: case 5: read_fill(o, type, s); break;
    case 6:         read_link(h, o, s); break;
    case 7:         say_why(o, "keeps its samples in another file"); break;
    case 8:         read_layout(h, o, s); break;
    case 11:        read_filters(o, s); break;
    case 12:        read_att(h, o, s, 0); break;
    case 17:
        o->sym_tree = num_offset(h, &s);
        o->sym_heap = num_offset(h, &s);
        o->is_group = 1;
        break;
    case 21: {
        int f;

        (void)num(&s, 1);
        f = (int)num(&s, 1);
        if (f & 1) (void)num(&s, 2);
        o->aheap = num_offset(h, &s);
        o->atree = num_offset(h, &s);
        break;
    }
    default: break;
    }
}

/* Every message of the object at `at`: those in its header, and those in the
   blocks the header was continued into.  With `only`, just messages of that
   type, and those not followed any further: the thing pointed at is not
   itself a pointer in any sound file, and in an unsound one it could go
   round for ever. */
static int read_header(h5 *h, uint64_t at, object *o, int only)
{
    struct { uint64_t at, n; } more[1024];
    int      nmore = 0, done = 0, v2, wide = 0, first = 1;   /* enough for
                                               any real header, and an end
                                               to one that has none        */
    uint8_t *b = block(h, at, 16);
    uint64_t n;

    if (!b) return -1;
    v2 = memcmp(b, "OHDR", 4) == 0;
    if (v2) {
        int f = b[5], skip = 6 + (f & 32 ? 16 : 0) + (f & 16 ? 4 : 0);
        int w = 1 << (f & 3);

        wide = f & 4;
        free(b);
        b = block(h, at, (uint64_t)(skip + w));
        if (!b) return -1;
        n  = rd(b + skip, w);
        at += (uint64_t)(skip + w);
    } else if (b[0] == 1) {
        n  = rd(b + 8, 4);
        at += 16;
    } else {
        free(b);
        return -1;
    }
    free(b);

    for (;;) {
        span s;

        if (n > MAX_META) return -1;
        b = n ? block(h, at, n) : NULL;
        if (b) {
            s.p = b;
            s.end = b + n;
            if (v2 && !first) {
                if (n < 8 || memcmp(b, "OCHK", 4) != 0) s.p = s.end;
                else { s.p += 4; s.end -= 4; }
            }
            while (s.end - s.p >= (v2 ? 4 : 8)) {
                int            type = (int)num(&s, v2 ? 1 : 2);
                size_t         len = (size_t)num(&s, 2);
                int            flags = (int)num(&s, 1);
                const uint8_t *p;
                span           m;

                if (!v2) (void)num(&s, 3);
                else if (wide) (void)num(&s, 2);
                p = take(&s, len);
                if (!p) break;
                m.p = p;
                m.end = p + len;
                if (type == 16) {
                    if (nmore < GTY_COUNT(more)) {
                        more[nmore].at = num_offset(h, &m);
                        more[nmore++].n = num(&m, h->sl);
                    }
                } else if (type && (only < 0 || (only == type && !(flags & 2)))) {
                    read_message(h, o, type, flags, m);
                }
            }
            free(b);
        }
        first = 0;
        if (done == nmore) return 0;
        at = more[done].at;
        n  = more[done].n;
        done++;
        if (at == UNDEF) return -1;
    }
}

static int shared_dtype(h5 *h, span *s, dtype *t)
{
    object   o;
    uint64_t at;
    int      ver = (int)num(s, 1), kind = (int)num(s, 1), ok;

    if (ver == 1) (void)take(s, 6);
    else if (ver == 3 && kind != 2) return -1;       /* in a heap of them */
    at = num_offset(h, s);
    memset(&o, 0, sizeof o);
    if (read_header(h, at, &o, 3) != 0) { object_free(&o); return -1; }
    ok = o.has_type;
    *t = o.type;
    object_free(&o);
    return ok ? 0 : -1;
}

/* ------------------------------------------------- groups and what is dense */

typedef struct { object *o; const fheap *fh; int links; } dense;

/* One record of either name index: the heap identifier is its first field in
   the attributes' tree and follows a hash in the links'. */
static void dense_one(h5 *h, const uint8_t *rec, void *with)
{
    dense   *d = with;
    size_t   n = 0;
    uint8_t *b = fheap_get(h, d->fh, rec + (d->links ? 4 : 0), &n);
    span     s;

    if (!b) return;
    s.p = b;
    s.end = b + n;
    /* The tree is in order of a hash.  The record has beside it which was
       made first, all ones or all the same where that was not kept. */
    if (d->links) read_link(h, d->o, s);
    else          read_att(h, d->o, s, (uint32_t)rd(rec + d->fh->idlen + 1, 4));
    free(b);
}

static void read_dense(h5 *h, object *o, uint64_t heap, uint64_t tree, int links)
{
    fheap fh;
    bt2   t;
    dense d;

    if (heap == UNDEF || tree == UNDEF) return;
    if (fheap_open(h, heap, &fh) != 0 || bt2_open(h, tree, &t) != 0) return;
    if (t.type != (links ? 5 : 8) || t.rec < (uint32_t)(fh.idlen + (links ? 4 : 5)))
        return;
    d.o = o;
    d.fh = &fh;
    d.links = links;
    bt2_visit(h, &t, t.root, t.nroot, t.depth, dense_one, &d);
}

/* A group from before 1.8: a B-tree of nodes of symbols, whose names are in
   a heap beside it. */
static void read_symbols(h5 *h, object *o, uint64_t at, const uint8_t *names,
                         size_t nnames, int level)
{
    uint8_t *b = signed_block(h, at, 8 + 2 * (uint64_t)h->so, "TREE");
    int      n, i, lv;

    if (!b) return;
    lv = b[5];
    n  = b[4] == 0 ? (int)rd(b + 6, 2) : 0;
    free(b);
    if (level >= 0 && lv != level - 1) return;
    if (n == 0) return;
    b = block(h, at + 8 + 2 * (uint64_t)h->so,
              (uint64_t)n * (uint64_t)(h->sl + h->so));
    if (!b) return;
    for (i = 0; i < n; i++) {
        uint64_t c = offset(b + (size_t)i * (size_t)(h->sl + h->so) + h->sl, h->so);
        uint8_t *g;
        span     s;
        int      k, nsym;

        if (c == UNDEF) continue;
        if (lv > 0) { read_symbols(h, o, c, names, nnames, lv); continue; }
        g = signed_block(h, c, 8, "SNOD");
        if (!g) continue;
        nsym = (int)rd(g + 6, 2);
        free(g);
        if (nsym == 0) continue;
        g = block(h, c + 8, (uint64_t)nsym * (uint64_t)(h->sl + h->so + 24));
        if (!g) continue;
        s.p = g;
        s.end = g + (size_t)nsym * (size_t)(h->sl + h->so + 24);
        for (k = 0; k < nsym; k++) {
            /* The specification calls the first of these an offset, and
               the library writes it as a length. */
            uint64_t name = num(&s, h->sl), to = num_offset(h, &s);
            uint64_t kind = num(&s, 4);

            (void)take(&s, 20);
            if (kind == 2 || name >= nnames) continue;         /* a soft link */
            add_link(o, (const char *)names + name,
                     strnlen((const char *)names + name, nnames - (size_t)name),
                     to, 0);
        }
        free(g);
    }
    free(b);
}

static void read_old_group(h5 *h, object *o)
{
    uint8_t *b = signed_block(h, o->sym_heap,
                              8 + 2 * (uint64_t)h->sl + (uint64_t)h->so, "HEAP");
    uint64_t n, at;

    if (!b) return;
    n  = rd(b + 8, h->sl);
    at = offset(b + 8 + 2 * h->sl, h->so);
    free(b);
    b = n <= MAX_META ? block(h, at, n) : NULL;
    if (!b) return;
    read_symbols(h, o, o->sym_tree, b, (size_t)n, -1);
    free(b);
}

static int by_rank(const void *a, const void *b)
{
    const gty_nc_att *x = a, *y = b;

    if (x->order != y->order) return x->order < y->order ? -1 : 1;
    return strcmp(x->name, y->name);
}

static int read_object(h5 *h, uint64_t at, object *o)
{
    memset(o, 0, sizeof *o);
    o->lheap = o->ltree = o->aheap = o->atree = UNDEF;
    if (read_header(h, at, o, -1) != 0) return -1;
    o->ranked = 1;
    read_dense(h, o, o->aheap, o->atree, 0);
    if (o->natt > 1) qsort(o->att, (size_t)o->natt, sizeof *o->att, by_rank);
    if (o->is_group) {
        read_dense(h, o, o->lheap, o->ltree, 1);
        if (o->sym_heap) read_old_group(h, o);
    }
    return 0;
}

/* ------------------------------------------------------------ finding a chunk */

typedef struct { uint64_t at, size; uint32_t mask; } place;

/* 1 and a place; 0 when nothing was ever written there; -1 on damage. */
static int find_bt1(h5 *h, const h5_var *v, const uint64_t *co, place *pl)
{
    uint64_t at = v->at;
    size_t   key = 8 + 8 * ((size_t)v->nd + 1), step = key + (size_t)h->so;
    int      level = -1;

    for (;;) {
        uint8_t *b = signed_block(h, at, 8 + 2 * (uint64_t)h->so, "TREE");
        int      n, lv, i, d, cmp = 0;

        if (!b) return -1;
        lv = b[5];
        n  = b[4] == 1 ? (int)rd(b + 6, 2) : -1;
        free(b);
        if (n < 0 || (level >= 0 && lv != level - 1)) return -1;
        if (n == 0) return 0;
        level = lv;
        b = block(h, at + 8 + 2 * (uint64_t)h->so, (uint64_t)n * step);
        if (!b) return -1;
        /* The last key not past the chunk wanted, in the order the offsets
           sort: slowest dimension first. */
        for (i = n - 1; i >= 0; i--) {
            for (d = 0, cmp = 0; d < v->nd && cmp == 0; d++) {
                uint64_t k = rd(b + (size_t)i * step + 8 + 8 * d, 8);
                uint64_t w = co[d] * v->chunk[d];
                cmp = k < w ? -1 : k > w;
            }
            if (cmp <= 0) break;
        }
        if (i < 0) { free(b); return 0; }
        pl->size = rd(b + (size_t)i * step, 4);
        pl->mask = (uint32_t)rd(b + (size_t)i * step + 4, 4);
        at = offset(b + (size_t)i * step + key, h->so);
        free(b);
        if (level == 0) {
            pl->at = at;
            return cmp == 0 && at != UNDEF;
        }
    }
}

static int find_bt2(h5 *h, const h5_var *v, const uint64_t *co, place *pl)
{
    const bt2 *t = &v->tree;
    uint64_t   at = t->root;
    int        n = t->nroot, depth = t->depth;
    int        ssz = v->nf ? (int)t->rec - h->so - 4 - 8 * v->nd : 0;
    size_t     where = (size_t)h->so + (v->nf ? (size_t)ssz + 4 : 0);

    for (; at != UNDEF; depth--) {
        uint8_t *b = bt2_node(h, t, at, n, depth);
        int      i, d;

        if (!b) return -1;
        for (i = 0; i < n; i++) {
            const uint8_t *p = b + 6 + (size_t)i * t->rec;
            int            cmp = 0;

            for (d = 0; d < v->nd && cmp == 0; d++) {
                uint64_t k = rd(p + where + 8 * d, 8);
                cmp = k < co[d] ? -1 : k > co[d];
            }
            if (cmp == 0) {
                pl->at   = offset(p, h->so);
                pl->size = v->nf ? rd(p + h->so, ssz) : v->cbytes;
                pl->mask = v->nf ? (uint32_t)rd(p + h->so + ssz, 4) : 0;
                free(b);
                return pl->at != UNDEF;
            }
            if (cmp > 0) break;
        }
        if (depth == 0) { free(b); return 0; }
        at = bt2_child(h, t, b, n, depth, i, &n);
        free(b);
    }
    return 0;
}

/* An element of either kind of array: an address, and with filters a size
   and a mask. */
static int element(h5 *h, const h5_var *v, uint64_t at, place *pl)
{
    uint8_t *b = block(h, at, (uint64_t)v->esz);

    if (!b) return -1;
    pl->at   = offset(b, h->so);
    pl->size = v->nf ? rd(b + h->so, v->esz - h->so - 4) : v->cbytes;
    pl->mask = v->nf ? (uint32_t)rd(b + v->esz - 4, 4) : 0;
    free(b);
    return pl->at != UNDEF;
}

static uint64_t pointer(h5 *h, uint64_t at)
{
    uint8_t *b = block(h, at, (uint64_t)h->so);
    uint64_t p = b ? offset(b, h->so) : UNDEF;

    free(b);
    return p;
}

/* Bit i of a map at `at`, highest first. */
static int bit_at(h5 *h, uint64_t at, uint64_t i)
{
    uint8_t *b = block(h, at + i / 8, 1);
    int      on = b && (b[0] & 0x80 >> i % 8);

    free(b);
    return on;
}

static int find_fixed(h5 *h, const h5_var *v, uint64_t i, place *pl)
{
    uint64_t at = v->ablock + 6 + (uint64_t)h->so, page = UINT64_C(1) << v->page;

    if (v->ablock == UNDEF) return 0;
    if (i >= v->nelem) return -1;
    if (v->nelem > page) {
        uint64_t pages = (v->nelem + page - 1) / page;

        if (!bit_at(h, at, i / page)) return 0;
        at += (pages + 7) / 8 + 4 + i / page * (page * (uint64_t)v->esz + 4);
        i %= page;
    }
    return element(h, v, at + i * (uint64_t)v->esz, pl);
}

/* The array that grows: a few elements in the index block itself, then blocks
   of them in rows, each row's blocks twice the size or twice the number of
   the row's before, the first rows pointed at from the index block and the
   rest through a block of their own. */
static int find_ext(h5 *h, const h5_var *v, uint64_t i, place *pl)
{
    uint64_t head = 6 + (uint64_t)h->so, so = (uint64_t)h->so;
    uint64_t esz = (uint64_t)v->esz, page = UINT64_C(1) << v->page;
    uint64_t at = v->ablock + head, n, b, off = (uint64_t)(v->bits + 7) / 8;
    int      row, rows_here = 2 * log2_of((uint64_t)v->minptr), k;

    if (v->ablock == UNDEF) return 0;
    if (i < (uint64_t)v->nidx) return element(h, v, at + i * esz, pl);
    at += (uint64_t)v->nidx * esz;
    i  -= (uint64_t)v->nidx;
    row = log2_of(i / (uint64_t)v->minel + 1);
    i  -= (uint64_t)v->minel * ((UINT64_C(1) << row) - 1);
    if (row + log2_of((uint64_t)v->minel) > 60) return -1;
    n = (uint64_t)v->minel << (row + 1) / 2;
    b = i / n;
    i %= n;
    if (row < rows_here) {
        for (k = 0; k < row; k++) b += UINT64_C(1) << k / 2;
        at = pointer(h, at + b * so);
    } else {
        uint64_t map = n > page ? (n / page + 7) / 8 : 0;

        at = pointer(h, at + (2 * ((uint64_t)v->minptr - 1) +
                              (uint64_t)(row - rows_here)) * so);
        if (at == UNDEF) return 0;
        at += head + off;
        /* Room is left for a whole number of bytes to each block and the bits
           are then written end to end regardless.  That is the library's
           doing and not in the specification; found by reading its files. */
        if (map && !bit_at(h, at, b * (n / page) + i / page)) return 0;
        at = pointer(h, at + (map << row / 2) + b * so);
    }
    if (at == UNDEF) return 0;
    at += head + off;
    if (n > page) {
        at += 4 + i / page * (page * esz + 4);
        i %= page;
    }
    return element(h, v, at + i * esz, pl);
}

static int find_chunk(h5 *h, const h5_var *v, const uint64_t *co, place *pl)
{
    uint64_t i = 0;
    int      d;

    if (v->at == UNDEF) return 0;
    if (v->index == IX_BT1) return find_bt1(h, v, co, pl);
    if (v->index == IX_BT2) return find_bt2(h, v, co, pl);
    /* The rest count the chunks, and the one that grows counts the dimension
       it grows along as the slowest, so that growing renumbers nothing. */
    if (v->index == IX_EXT) i = co[v->unlimited];
    for (d = 0; d < v->nd; d++)
        if (v->index != IX_EXT || d != v->unlimited)
            i = i * v->grid[d] + co[d];
    if (v->index == IX_FIXED) return find_fixed(h, v, i, pl);
    if (v->index == IX_EXT)   return find_ext(h, v, i, pl);
    pl->at   = v->at + i * v->cbytes;
    pl->size = v->index == IX_SINGLE && v->one_size ? v->one_size : v->cbytes;
    pl->mask = v->one_mask;
    return 1;
}

/* ------------------------------------------------------------ and reading it */

/* Fletcher's checksum over big-endian 16-bit words, as the filter stores it
   after the data.  The library folds its sums where this takes remainders, so
   the halves are compared as remainders too; and versions before 1.6.3 stored
   each half with its bytes exchanged, which the library still accepts. */
static int fletcher_ok(const uint8_t *p, size_t n, uint32_t said)
{
    uint64_t a = 0, b = 0;
    uint32_t swapped = (said & 0x00ff00ffu) << 8 | (said >> 8 & 0x00ff00ffu);
    size_t   i;

    for (i = 0; i < n; i += 2) {
        a += (uint64_t)p[i] << 8 | (i + 1 < n ? p[i + 1] : 0);
        b += a;
        if (i % 1024 == 0) { a %= 65535; b %= 65535; }
    }
    a %= 65535;
    b %= 65535;
    return ((said & 0xffff) % 65535 == a && (said >> 16) % 65535 == b) ||
           ((swapped & 0xffff) % 65535 == a && (swapped >> 16) % 65535 == b);
}

/* Undoes the filters of one chunk, last applied first.  Takes `b`; returns
   the samples, exactly v->cbytes of them, or NULL. */
static uint8_t *unfilter(const h5_var *v, uint8_t *b, size_t n, uint32_t mask)
{
    int i, k;

    for (i = v->nf - 1; i >= 0; i--) {
        uint8_t *out = NULL;

        if (mask >> i & 1) continue;
        if (v->filter[i].id == 3) {
            if (n < 4 || !fletcher_ok(b, n - 4, (uint32_t)rd(b + n - 4, 4)))
                goto bad;
            n -= 4;
            continue;
        }
        if (v->filter[i].id == 1) {
            /* What it inflates to is a chunk, and any checksum that was put
               on before it was compressed. */
            size_t want = (size_t)v->cbytes;

            for (k = 0; k < i; k++)
                if (v->filter[k].id == 3 && !(mask >> k & 1)) want += 4;
            out = malloc(want);
            if (!out || gty_inflate_zlib(b, n, out, want) != (int64_t)want) {
                free(out);
                goto bad;
            }
            n = want;
        } else {
            /* Every first byte, then every second one: put back together. */
            size_t sz = v->filter[i].arg, count, j, m;

            if (sz < 2) continue;
            count = n / sz;
            out = malloc(n);
            if (!out) goto bad;
            for (m = 0; m < sz && count; m++)
                for (j = 0; j < count; j++) out[j * sz + m] = b[m * count + j];
            memcpy(out + count * sz, b + count * sz, n - count * sz);
        }
        free(b);
        b = out;
    }
    if (n == v->cbytes) return b;
bad:
    free(b);
    return NULL;
}

/* Unpacked chunks, kept a little while.  A file that is one chunk to a
   picture, which many are, would otherwise be inflated whole for every tile. */
typedef struct {
    const h5_var *v;
    uint64_t      co[GTY_NC_MAXDIMS];
    uint8_t      *data;                   /* NULL: never written            */
    size_t        n;
    int           refs;
    uint64_t      used;
} chunk;

typedef struct {
    h5        h;
    gty_mutex lock;
    chunk    *slot[CACHE_SLOTS];
    size_t    held;
    uint64_t  clock;
} h5_file;

/* With the lock held. */
static void unref(chunk *c)
{
    if (--c->refs == 0) { free(c->data); free(c); }
}

static chunk *cached(h5_file *hf, const h5_var *v, const uint64_t *co)
{
    int i;

    for (i = 0; i < CACHE_SLOTS; i++) {
        chunk *c = hf->slot[i];

        if (c && c->v == v && memcmp(c->co, co, (size_t)v->nd * sizeof *co) == 0) {
            c->refs++;
            c->used = ++hf->clock;
            return c;
        }
    }
    return NULL;
}

/* A chunk, for the caller to unref; NULL when it cannot be had. */
static chunk *get_chunk(h5_file *hf, const h5_var *v, const uint64_t *co)
{
    h5     h = hf->h;
    place  pl = { 0, 0, 0 };
    chunk *c;
    int    rc, i, d;

    gty_mutex_lock(&hf->lock);
    c = cached(hf, v, co);
    gty_mutex_unlock(&hf->lock);
    if (c) return c;

    h.reads = FIND_READS;
    rc = find_chunk(&h, v, co, &pl);
    if (rc < 0) return NULL;
    c = gty_xcalloc(1, sizeof *c);
    c->v = v;
    c->refs = 1;
    memcpy(c->co, co, (size_t)v->nd * sizeof *co);
    if (rc) {
        uint32_t mask = pl.mask;

        if (v->whole_edges)
            for (d = 0; d < v->nd; d++)
                if ((co[d] + 1) * v->chunk[d] > v->dim[d]) {
                    mask = UINT32_MAX;
                    pl.size = v->cbytes;
                }
        c->data = pl.size <= MAX_CHUNK ? block(&h, pl.at, pl.size) : NULL;
        if (c->data) c->data = unfilter(v, c->data, (size_t)pl.size, mask);
        if (!c->data) { free(c); return NULL; }
        c->n = (size_t)v->cbytes;
    }

    /* Two threads may have wanted the same one and both unpacked it; the
       second copy is dropped with its last user. */
    gty_mutex_lock(&hf->lock);
    for (;;) {
        int old = -1, empty = -1;

        for (i = 0; i < CACHE_SLOTS; i++) {
            if (!hf->slot[i]) empty = i;
            else if (old < 0 || hf->slot[i]->used < hf->slot[old]->used) old = i;
        }
        if (empty >= 0 && (old < 0 || hf->held + c->n <= CACHE_BYTES)) {
            hf->slot[empty] = c;
            hf->held += c->n;
            c->refs++;
            c->used = ++hf->clock;
            break;
        }
        hf->held -= hf->slot[old]->n;
        unref(hf->slot[old]);
        hf->slot[old] = NULL;
    }
    gty_mutex_unlock(&hf->lock);
    return c;
}

/* The part of a chunk that lies in the box, into its place there. */
static void copy_chunk(const h5_var *v, const uint8_t *data, const uint64_t *co,
                       const int64_t *start, const int64_t *count, double *dst)
{
    int64_t lo[GTY_NC_MAXDIMS], hi[GTY_NC_MAXDIMS], at[GTY_NC_MAXDIMS];
    int     sz = gty_nc_type_size(v->type), nd = v->nd, d;

    for (d = 0; d < nd; d++) {
        int64_t o = (int64_t)(co[d] * v->chunk[d]);

        lo[d] = GTY_MAX(start[d], o);
        hi[d] = GTY_MIN(start[d] + count[d], (int64_t)v->dim[d]);
        if (hi[d] - o > (int64_t)v->chunk[d]) hi[d] = o + (int64_t)v->chunk[d];
        if (lo[d] >= hi[d]) return;
        at[d] = lo[d];
    }
    for (;;) {
        uint64_t from = 0, to = 0;

        for (d = 0; d < nd; d++) {
            from = from * v->chunk[d] +
                   (uint64_t)at[d] - co[d] * v->chunk[d];
            to = to * (uint64_t)count[d] + (uint64_t)(at[d] - start[d]);
        }
        gty_nc_decode(v->type, v->big, data + from * (uint64_t)sz, (size_t)sz,
                      hi[nd - 1] - lo[nd - 1], dst + to);
        for (d = nd - 2; d >= 0; d--) {
            if (++at[d] < hi[d]) break;
            at[d] = lo[d];
        }
        if (d < 0) return;
    }
}

static int h5_read(gty_nc *nc, const gty_nc_var *var, const int64_t *start,
                   const int64_t *count, double *dst)
{
    h5_file      *hf = nc->priv;
    const h5_var *v = var->priv;
    uint64_t      co[GTY_NC_MAXDIMS], first[GTY_NC_MAXDIMS], last[GTY_NC_MAXDIMS];
    int64_t       n = 1, i;
    double        fill;
    int           d;

    if (v->nd < 0) return -1;
    for (d = 0; d < v->nd; d++) {
        if (start[d] < 0 || count[d] < 1) return -1;
        n *= count[d];
    }
    if (v->cls == 1 && v->at != UNDEF) {
        uint64_t step[GTY_NC_MAXDIMS], s = (uint64_t)gty_nc_type_size(v->type);

        for (d = v->nd - 1; d >= 0; d--) {
            if ((uint64_t)start[d] + (uint64_t)count[d] > v->dim[d]) return -1;
            step[d] = s;
            s *= v->dim[d];
        }
        return gty_nc_read_box(nc->f, hf->h.base + v->at, v->type, v->big,
                               v->nd, step, start, count, dst);
    }

    /* Whatever nobody wrote, and whatever a variable shorter than its
       dimension does not reach, is the fill value. */
    gty_nc_decode(v->type, v->big, v->fill, 8, 1, &fill);
    for (i = 0; i < n; i++) dst[i] = fill;
    if (v->cls == 1) return 0;
    for (d = 0; d < v->nd; d++) {
        uint64_t end = GTY_MIN((uint64_t)start[d] + (uint64_t)count[d], v->dim[d]);

        if ((uint64_t)start[d] >= end) return 0;
        co[d] = first[d] = (uint64_t)start[d] / v->chunk[d];
        last[d] = (end - 1) / v->chunk[d];
    }
    if (v->cls == 0) {
        if (v->nd == 0) gty_nc_decode(v->type, v->big, v->compact, 1, 1, dst);
        else copy_chunk(v, v->compact, co, start, count, dst);
        return 0;
    }
    for (;;) {
        chunk *c = get_chunk(hf, v, co);

        if (!c) return -1;
        if (c->data) copy_chunk(v, c->data, co, start, count, dst);
        gty_mutex_lock(&hf->lock);
        unref(c);
        gty_mutex_unlock(&hf->lock);
        for (d = v->nd - 1; d >= 0; d--) {
            if (++co[d] <= last[d]) break;
            co[d] = first[d];
        }
        if (d < 0) return 0;
    }
}

static void h5_close(gty_nc *nc)
{
    h5_file *hf = nc->priv;
    int      i;

    for (i = 0; i < CACHE_SLOTS; i++) if (hf->slot[i]) unref(hf->slot[i]);
    for (i = 0; i < nc->nvars; i++) {
        h5_var *v = nc->var[i].priv;
        if (v) free(v->compact);
        free(v);
    }
    gty_mutex_destroy(&hf->lock);
    free(hf);
}

/* ------------------------------------------------------- making a variable */

/* Checks everything the samples are found by, so that reading can trust it.
   Leaves a reason in o->why when they cannot be had. */
static void settle(h5 *h, object *o)
{
    h5_var  *v = &o->v;
    uint64_t all = 1;
    int      d, nunlim = 0;

    v->type = o->type.type;
    v->big  = o->type.big;
    if (o->type.why) {
        say_why(o, o->type.why);
        v->type = GTY_NC_F32;             /* a number, so that it is named */
    }
    if (o->space.over) {
        char why[96];
        snprintf(why, sizeof why, "has more than the %d dimensions this reads",
                 GTY_NC_MAXDIMS);
        say_why(o, why);
    }
    if (o->why[0] || v->type == GTY_NC_NONE) return;

    if (v->cls == 2 && v->nd != o->space.nd) {
        say_why(o, "is chunked in other dimensions than it has");
        return;
    }
    v->nd = o->space.nd;
    v->unlimited = -1;
    for (d = 0; d < v->nd; d++) {
        v->dim[d] = o->space.dim[d];
        if (v->dim[d] > INT64_MAX / 16 || (v->dim[d] && all > (INT64_MAX / 16) / v->dim[d])) {
            say_why(o, "is larger than can be addressed");
            return;
        }
        if (v->dim[d]) all *= v->dim[d];
    }
    all *= o->type.size;

    if (v->cls != 2) {
        /* A compact one is a chunk that is the whole of it. */
        for (d = 0; d < v->nd; d++) v->chunk[d] = GTY_MAX(v->dim[d], 1);
        if (v->cls == 0 ? !v->compact || v->nbytes < all
                        : v->at != UNDEF && (v->at > h->size - h->base ||
                                             all > h->size - h->base - v->at))
            say_why(o, "is cut short -- it ends past the end of the file");
        return;
    }

    v->cbytes = o->type.size;
    for (d = 0; d < v->nd; d++) {
        uint64_t across = o->space.max[d];

        if (v->chunk[d] == 0 || v->chunk[d] > MAX_CHUNK) v->cbytes = UNDEF;
        if (v->cbytes > MAX_CHUNK || v->cbytes * v->chunk[d] > MAX_CHUNK) {
            char why[96];

            snprintf(why, sizeof why, "is in chunks over %d MB -- h5repack "
                     "-l CHUNK=256x256 IN OUT rewrites it", MAX_CHUNK >> 20);
            say_why(o, why);
            return;
        }
        v->cbytes *= v->chunk[d];
        if (across == UNDEF) { v->unlimited = d; nunlim++; across = v->dim[d]; }
        v->grid[d] = across / v->chunk[d] + (across % v->chunk[d] != 0);
    }
    if (v->elem != o->type.size) {
        say_why(o, "is in chunks of samples of another size");
        return;
    }
    if (v->at == UNDEF) return;                      /* nothing written yet */

    if (v->index == IX_BT2) {
        uint32_t least = (uint32_t)(h->so + 8 * v->nd) + (v->nf ? 5 : 0);

        if (bt2_open(h, v->at, &v->tree) != 0 || v->tree.rec < least ||
            v->tree.rec > least + 7 || v->tree.type != (v->nf ? 11 : 10))
            say_why(o, "has a damaged index");
    } else if (v->index == IX_FIXED || v->index == IX_EXT) {
        int      ext = v->index == IX_EXT;
        uint8_t *b = signed_block(h, v->at, (uint64_t)(ext ? 12 + 6 * h->sl + h->so
                                                           : 8 + h->sl + h->so),
                                  ext ? "EAHD" : "FAHD");
        int      least = h->so + (v->nf ? 5 : 0);

        if (b) {
            v->esz  = b[6];
            v->page = b[ext ? 11 : 7];
            if (ext) {
                v->bits   = b[7];
                v->nidx   = b[8];
                v->minel  = b[9];
                v->minptr = b[10];
                v->ablock = offset(b + 12 + 6 * h->sl, h->so);
            } else {
                v->nelem  = rd(b + 8, h->sl);
                v->ablock = offset(b + 8 + h->sl, h->so);
            }
        }
        if (!b || v->esz < least || v->esz > least + 7 || v->page > 32 ||
            (!v->nf && v->esz != least) ||
            (ext && (!is_pow2((uint64_t)v->minel) || v->bits > 64 ||
                     !is_pow2((uint64_t)v->minptr) || nunlim != 1)))
            say_why(o, "has a damaged index");
        free(b);
    }
}

/* "chunks 128x128, shuffle, deflate", for :info. */
static void describe(const h5_var *v, char *out, size_t n)
{
    static const char *const F[] = { "", "deflate", "shuffle", "fletcher32" };
    size_t at = 0;
    int    d;

    out[0] = 0;
    if (v->cls != 2) return;
    for (d = 0; d < v->nd && at < n; d++)
        at += (size_t)snprintf(out + at, n - at, "%s%llu", d ? "x" : ", chunks ",
                               (unsigned long long)v->chunk[d]);
    for (d = 0; d < v->nf && at < n; d++)
        at += (size_t)snprintf(out + at, n - at, ", %s", F[v->filter[d].id]);
}

/* ------------------------------------------------------------ the whole file */

typedef struct { uint64_t at; char *path; } todo;

/* What has to be remembered of a dataset until every other one is known. */
typedef struct {
    uint64_t at, scale[GTY_NC_MAXDIMS];
    uint64_t len[GTY_NC_MAXDIMS];
    int      nd, is_scale, bare, grows, dim;
} seen;

static int by_order(const void *a, const void *b)
{
    const h5link *x = a, *y = b;

    if (x->order != y->order) return x->order < y->order ? -1 : 1;
    return strcmp(x->name, y->name);
}

static const char *text_of(const object *o, const char *name)
{
    int i;
    for (i = 0; i < o->natt; i++)
        if (o->att[i].text && strcmp(o->att[i].name, name) == 0)
            return o->att[i].text;
    return "";
}

/* The text of a dataset of strings, as much of it as is in its first piece,
   which for anything anybody would read here is all of it. */
static char *said(h5_file *hf, const object *o, const h5_var *v)
{
    static const uint64_t first[GTY_NC_MAXDIMS] = { 0 };
    h5      *h = &hf->h;
    uint64_t n = 1, bytes;
    uint8_t *own = NULL;
    chunk   *c = NULL;
    char    *text = NULL;
    span     s = { NULL, NULL };
    int      d, cut = 0;

    for (d = 0; d < o->space.nd; d++) {
        uint64_t len = v->cls == 2 ? GTY_MIN(v->chunk[d], v->dim[d]) : v->dim[d];

        /* Rows of a chunk run on past the edge of the array. */
        if (d > 0 && v->cls == 2 && v->chunk[d] != v->dim[d]) return NULL;
        if (len > GTY_NC_MAXTEXT || n * len > GTY_NC_MAXTEXT) return NULL;
        n *= len;
    }
    bytes = n * o->type.size;
    if (o->space.nd < 0 || bytes == 0 || bytes > MAX_META) return NULL;
    if (v->cls == 0) {
        s.p = v->compact;
    } else if (v->cls == 1 && v->at != UNDEF) {
        s.p = own = block(h, v->at, bytes);
    } else if (v->cls == 2 && v->cbytes <= MAX_META) {
        c = get_chunk(hf, v, first);
        if (c) s.p = c->data;
    }
    if (s.p) {
        s.end = s.p + bytes;
        text = strings(h, &o->type, s, n, &cut);
    }
    free(own);
    if (c) {
        gty_mutex_lock(&hf->lock);
        unref(c);
        gty_mutex_unlock(&hf->lock);
    }
    return text;
}

static void add_var(gty_nc *nc, seen **list, uint64_t at, char *path, object *o,
                    h5_file *hf)
{
    gty_nc_var *v;
    seen       *s;
    int         d, text = o->type.cls == 3 || o->type.vstring;

    /* Strings are found the way numbers are, whatever is in them. */
    if (text) o->type.type = GTY_NC_U8;
    settle(&hf->h, o);
    if (nc->nvars % 64 == 0) {
        nc->var = gty_xrealloc(nc->var, ((size_t)nc->nvars + 64) * sizeof *nc->var);
        *list = gty_xrealloc(*list, ((size_t)nc->nvars + 64) * sizeof **list);
    }
    v = &nc->var[nc->nvars];
    s = &(*list)[nc->nvars++];
    memset(v, 0, sizeof *v);
    memset(s, 0, sizeof *s);

    s->at = at;
    s->nd = GTY_MAX(o->space.nd, 0);
    memcpy(s->scale, o->scale, sizeof s->scale);
    memcpy(s->len, o->space.dim, sizeof s->len);
    s->is_scale = strcmp(text_of(o, "CLASS"), "DIMENSION_SCALE") == 0;
    s->bare     = strncmp(text_of(o, "NAME"), "This is a netCDF dimension but not", 34) == 0;
    s->grows    = s->nd > 0 && o->space.max[0] == UNDEF;
    s->dim      = -1;

    v->name  = path;
    v->type  = o->v.type;
    v->ndims = s->nd;
    snprintf(v->why, sizeof v->why, "%s", o->why);
    v->priv  = gty_xmalloc(sizeof(h5_var));
    *(h5_var *)v->priv = o->v;
    if (!o->why[0]) describe(&o->v, v->stored, sizeof v->stored);
    if (o->v.cls == 2)
        v->lump = (uint32_t)GTY_MIN(o->v.cbytes, (uint64_t)MAX_CHUNK);
    if (text) {
        v->type = GTY_NC_NONE;
        v->what = "text";
        if (!o->why[0]) v->said = said(hf, o, v->priv);
    } else if (v->type == GTY_NC_NONE) {
        static const char *const WHAT[] = {
            NULL, NULL, "times", NULL, "bit fields", "opaque bytes", "records",
            "references", NULL, "lists", "arrays"
        };
        if (o->type.cls < GTY_COUNT(WHAT)) v->what = WHAT[o->type.cls];
    }
    v->att   = o->att;
    v->natts = o->natt;
    /* All of it handed on. */
    o->v.compact = NULL;
    o->att = NULL;
    o->natt = 0;
    for (d = 0; d < v->natts; d++)
        if (strcmp(v->att[d].name, "_Netcdf4Dimid") == 0) nc->netcdf = 1;
}

static int add_dim(gty_nc *nc, const char *name, uint64_t len)
{
    gty_nc_dim *d;

    if (nc->ndims % 32 == 0)
        nc->dim = gty_xrealloc(nc->dim, ((size_t)nc->ndims + 32) * sizeof *nc->dim);
    d = &nc->dim[nc->ndims];
    d->name = gty_xcalloc(strlen(name) + 1, 1);
    memcpy(d->name, name, strlen(name));
    d->len = (int64_t)GTY_MIN(len, (uint64_t)INT64_MAX);
    d->coord = -1;
    return nc->ndims++;
}

/* Ties the variables together by their dimensions.  A dimension is a dataset
   that says it is a scale, and a variable refers to its scales by address.
   Where nothing is said, lengths are all there is: two arrays of one shape
   are then taken to lie over the same thing, which is what the NetCDF
   library makes of such a file too. */
static void tie_dimensions(gty_nc *nc, seen *s)
{
    int i, j, d, k, nscale;

    for (i = 0; i < nc->nvars; i++) {
        if (!s[i].is_scale || s[i].nd < 1) continue;
        s[i].dim = add_dim(nc, nc->var[i].name, s[i].len[0]);
        if (s[i].nd == 1 && !s[i].bare && nc->var[i].type != GTY_NC_NONE)
            nc->dim[s[i].dim].coord = i;
        /* A dimension kept as a dataset, not a variable at all. */
        if (s[i].bare) { nc->var[i].type = GTY_NC_NONE; nc->var[i].what = NULL; }
    }
    nscale = nc->ndims;
    for (i = 0; i < nc->nvars; i++)
        for (d = 0; d < s[i].nd; d++) {
            int found = -1;

            if (s[i].nd == 1 && s[i].dim >= 0) found = s[i].dim;
            for (j = 0; found < 0 && s[i].scale[d] && j < nc->nvars; j++) {
                if (s[j].dim < 0 || s[j].at != s[i].scale[d]) continue;
                /* One that grows may have outgrown some of the variables on
                   it, or not have been told how far they have grown. */
                if (s[j].grows)
                    nc->dim[s[j].dim].len = GTY_MAX(nc->dim[s[j].dim].len,
                        (int64_t)GTY_MIN(s[i].len[d], (uint64_t)INT64_MAX));
                else if (s[j].len[0] != s[i].len[d])
                    break;
                found = s[j].dim;
            }
            for (j = nscale; found < 0 && j < nc->ndims; j++) {
                if (nc->dim[j].len != (int64_t)s[i].len[d]) continue;
                for (k = 0; k < d; k++)
                    if (nc->var[i].dim[k] == j) break;
                if (k == d) found = j;
            }
            if (found < 0) {
                char name[24];

                snprintf(name, sizeof name, "dim%d", nc->ndims - nscale);
                found = add_dim(nc, name, s[i].len[d]);
            }
            nc->var[i].dim[d] = found;
        }
}

/* What is said of a group is kept as said of the file, under its path. */
static void keep_group(gty_nc *nc, const char *path, object *o)
{
    int i;

    if (!o->natt || nc->natts > MAX_OBJECTS) return;
    nc->att = gty_xrealloc(nc->att, (size_t)(nc->natts + o->natt) * sizeof *nc->att);
    for (i = 0; i < o->natt; i++) {
        gty_nc_att *a = &nc->att[nc->natts++];

        *a = o->att[i];
        if (*path) {
            size_t len = strlen(path) + strlen(a->name) + 2;
            char  *full = gty_xmalloc(len);

            snprintf(full, len, "%s/%s", path, a->name);
            free(a->name);
            a->name = full;
        }
    }
    o->natt = 0;
}

/* Visits every object that can be reached from the root by hard links, each
   once however many ways lead to it. */
static void walk(h5_file *hf, gty_nc *nc, uint64_t root, seen **list)
{
    h5       *h = &hf->h;
    todo     *q = gty_xcalloc(MAX_OBJECTS, sizeof *q);
    int       n = 0, i, k;

    q[n].at = root;
    q[n++].path = gty_xcalloc(1, 1);
    for (i = 0; i < n; i++) {
        object o;

        if (read_object(h, q[i].at, &o) != 0) { object_free(&o); free(q[i].path); continue; }
        if (i == 0 && text_of(&o, "_NCProperties")[0]) nc->netcdf = 1;
        if (!(o.has_space && o.has_type && o.has_layout))
            keep_group(nc, q[i].path, &o);
        if (o.is_group) {
            /* Links in the order they were made, where that was kept. */
            qsort(o.link, (size_t)o.nlink, o.link ? sizeof *o.link : 1, by_order);
            for (k = 0; k < o.nlink && n < MAX_OBJECTS; k++) {
                size_t len = strlen(q[i].path) + strlen(o.link[k].name) + 2;
                int    j;

                for (j = 0; j < n; j++) if (q[j].at == o.link[k].at) break;
                if (j < n || len > 1024) continue;
                q[n].at = o.link[k].at;
                q[n].path = gty_xmalloc(len);
                snprintf(q[n++].path, len, "%s%s%s", q[i].path,
                         q[i].path[0] ? "/" : "", o.link[k].name);
            }
        } else if (o.has_space && o.has_type && o.has_layout) {
            add_var(nc, list, q[i].at, q[i].path, &o, hf);
            q[i].path = NULL;
        }
        object_free(&o);
        free(q[i].path);
    }
    free(q);
}

static const uint8_t SIGNATURE[8] = { 0x89, 'H', 'D', 'F', '\r', '\n', 0x1a, '\n' };

/* How much of somebody else's may come first.  The format allows any power of
   two from 512 up. */
#define FURTHEST 2048

int gty_hdf5_looks_like(const void *head, size_t n)
{
    const uint8_t *p = head;
    size_t         at;

    for (at = 0; at + 8 <= n && at <= FURTHEST; at = at ? 2 * at : 512)
        if (memcmp(p + at, SIGNATURE, 8) == 0) return 1;
    return 0;
}

gty_raster *gty_hdf5_open(const char *path, char *err, int errsz)
{
    uint8_t   b[FURTHEST + 88] = { 0 };
    h5_file  *hf;
    h5       *h;
    gty_nc   *nc;
    gty_file *f = gty_file_open_read(path);
    seen     *list = NULL;
    uint64_t  root = UNDEF, eof = 0;
    const uint8_t *p = b;
    span      s;
    int       ver;

    if (!f) {
        char why[160];
        gty_file_why(path, why, (int)sizeof why);
        snprintf(err, (size_t)errsz, "cannot open %s: %s", path, why);
        return NULL;
    }
    hf = gty_xcalloc(1, sizeof *hf);
    gty_mutex_init(&hf->lock);
    nc = gty_xcalloc(1, sizeof *nc);
    nc->f     = f;
    nc->priv  = hf;
    nc->read  = h5_read;
    nc->close = h5_close;
    h = &hf->h;
    h->f     = f;
    h->size  = gty_file_size(f) > 0 ? (uint64_t)gty_file_size(f) : 0;
    h->reads = OPEN_READS;

    (void)gty_file_pread(f, b, (size_t)GTY_MIN(h->size, sizeof b), 0);
    while (memcmp(p, SIGNATURE, 8) != 0 && h->base < FURTHEST) {
        h->base = h->base ? 2 * h->base : 512;
        p = b + h->base;
    }
    ver = p[8];
    s.p = p + 9;
    s.end = b + sizeof b;
    if (memcmp(p, SIGNATURE, 8) != 0 || h->base >= h->size) {
        snprintf(err, (size_t)errsz, "%s: not an HDF5 file", path);
        goto fail;
    }
    if (ver > 3) {
        snprintf(err, (size_t)errsz,
                 "%s: HDF5 with superblock version %d, and this reads 0 to 3 -- "
                 "h5repack --high=v114 IN OUT rewrites it", path, ver);
        goto fail;
    }
    if (ver < 2) {
        (void)take(&s, 4);
        h->so = (int)num(&s, 1);
        h->sl = (int)num(&s, 1);
        (void)take(&s, (size_t)(ver == 1 ? 13 : 9));
    } else {
        h->so = (int)num(&s, 1);
        h->sl = (int)num(&s, 1);
        (void)num(&s, 1);
    }
    if (h->so < 2 || h->so > 8 || !is_pow2((uint64_t)h->so) ||
        h->sl < 2 || h->sl > 8 || !is_pow2((uint64_t)h->sl)) {
        snprintf(err, (size_t)errsz, "%s: a damaged HDF5 file -- its offsets "
                 "are %d bytes and its lengths %d", path, h->so, h->sl);
        goto fail;
    }
    /* The base address is where this superblock was found; a file that says
       otherwise has had something put in front of it, and everything in it
       is still measured from here. */
    (void)num_offset(h, &s);
    (void)num_offset(h, &s);
    eof = num_offset(h, &s);
    if (ver < 2) {
        if (num_offset(h, &s) != UNDEF) {
            snprintf(err, (size_t)errsz, "%s: one piece of an HDF5 file kept in "
                     "several -- h5repart makes one of them", path);
            goto fail;
        }
        (void)num(&s, h->sl);                /* of the root's name,  */
    }
    root = num_offset(h, &s);
    if (eof != UNDEF && eof > h->size) {
        char has[32], needs[32];

        gty_human_bytes(has, sizeof has, (double)h->size);
        gty_human_bytes(needs, sizeof needs, (double)eof);
        snprintf(err, (size_t)errsz, "%s: an HDF5 file cut short -- it should "
                 "be %s and is %s", path, needs, has);
        goto fail;
    }

    walk(hf, nc, root, &list);
    if (h->reads <= 0) {
        snprintf(err, (size_t)errsz, "%s: an HDF5 file whose parts point at "
                 "each other without end, or too many to list", path);
        goto fail;
    }
    tie_dimensions(nc, list);
    free(list);
    snprintf(nc->kind, sizeof nc->kind, "%s", nc->netcdf ? "NetCDF-4" : "HDF5");
    return gty_cf_open(nc, path, err, errsz);

fail:
    free(list);
    gty_nc_free(nc);
    return NULL;
}
