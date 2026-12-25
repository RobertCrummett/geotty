#include "data/tiff.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "platform/platform.h"
#include "util/util.h"

/* A corrupt or hostile file must not be able to make this allocate without
   bound or walk forever.  These are far above anything real: GDAL writes a
   dozen entries and a handful of overview directories. */
#define MAX_ENTRIES 4096
#define MAX_DIRS      64
#define MAX_VALUES  (1u << 20)

struct gty_tiff {
    gty_file     *f;
    int          big;        /* BigTIFF: 64-bit offsets */
    int          swap;       /* file byte order differs from ours */
    gty_tiff_dir  dir[MAX_DIRS];
    int          ndirs;
};

static void seterr(char *err, int errsz, const char *fmt, ...)
{
    va_list ap;
    if (!err || errsz <= 0) return;
    va_start(ap, fmt);
    vsnprintf(err, (size_t)errsz, fmt, ap);
    va_end(ap);
}

/* ------------------------------------------------------- byte order */

static int host_is_little(void)
{
    const uint16_t one = 1;
    return *(const uint8_t *)&one == 1;
}

static uint16_t rd16(const gty_tiff *t, const uint8_t *p)
{
    uint16_t v = (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
    if (t->swap) v = (uint16_t)((v >> 8) | (v << 8));
    return v;
}

static uint32_t rd32(const gty_tiff *t, const uint8_t *p)
{
    uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                 ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    if (t->swap)
        v = ((v >> 24) & 0xff) | ((v >> 8) & 0xff00) |
            ((v << 8) & 0xff0000) | (v << 24);
    return v;
}

static uint64_t rd64(const gty_tiff *t, const uint8_t *p)
{
    uint64_t lo, hi;

    if (t->swap) {
        hi = rd32(t, p);
        lo = rd32(t, p + 4);
    } else {
        lo = rd32(t, p);
        hi = rd32(t, p + 4);
    }
    return lo | (hi << 32);
}

/* --------------------------------------------------------- field types */

static int type_size(int type)
{
    switch (type) {
    case GTY_TIFF_BYTE: case GTY_TIFF_ASCII:
    case GTY_TIFF_SBYTE: case GTY_TIFF_UNDEFINED:  return 1;
    case GTY_TIFF_SHORT: case GTY_TIFF_SSHORT:     return 2;
    case GTY_TIFF_LONG:  case GTY_TIFF_SLONG:
    case GTY_TIFF_FLOAT:                          return 4;
    case GTY_TIFF_RATIONAL: case GTY_TIFF_SRATIONAL:
    case GTY_TIFF_DOUBLE:
    case GTY_TIFF_LONG8: case GTY_TIFF_SLONG8:
    case GTY_TIFF_IFD8:                           return 8;
    default:                                     return 0;
    }
}

/* One value, as a double.  Every numeric type funnels through here, which is
   what lets a caller ask for a pixel scale without caring whether the writer
   stored it as DOUBLE, RATIONAL or SHORT. */
static double value_double(const gty_tiff *t, const uint8_t *p, int type)
{
    switch (type) {
    case GTY_TIFF_BYTE: case GTY_TIFF_UNDEFINED: case GTY_TIFF_ASCII:
        return (double)p[0];
    case GTY_TIFF_SBYTE:
        return (double)(int8_t)p[0];
    case GTY_TIFF_SHORT:
        return (double)rd16(t, p);
    case GTY_TIFF_SSHORT:
        return (double)(int16_t)rd16(t, p);
    case GTY_TIFF_LONG:
        return (double)rd32(t, p);
    case GTY_TIFF_SLONG:
        return (double)(int32_t)rd32(t, p);
    case GTY_TIFF_LONG8: case GTY_TIFF_IFD8:
        return (double)rd64(t, p);
    case GTY_TIFF_SLONG8:
        return (double)(int64_t)rd64(t, p);
    case GTY_TIFF_FLOAT: {
        uint32_t b = rd32(t, p);
        float    v;
        memcpy(&v, &b, 4);
        return (double)v;
    }
    case GTY_TIFF_DOUBLE: {
        uint64_t b = rd64(t, p);
        double   v;
        memcpy(&v, &b, 8);
        return v;
    }
    case GTY_TIFF_RATIONAL: {
        uint32_t n = rd32(t, p), d = rd32(t, p + 4);
        return d ? (double)n / (double)d : 0.0;
    }
    case GTY_TIFF_SRATIONAL: {
        int32_t n = (int32_t)rd32(t, p), d = (int32_t)rd32(t, p + 4);
        return d ? (double)n / (double)d : 0.0;
    }
    default:
        return 0.0;
    }
}

/* ------------------------------------------------------------ reading */

int64_t gty_tiff_size(const gty_tiff *t)
{
    return t ? gty_file_size(t->f) : -1;
}

int gty_tiff_read(gty_tiff *t, void *buf, size_t n, uint64_t off)
{
    return gty_file_pread(t->f, buf, n, off);
}

/* The bytes of a tag's values, read into `dst` (caller-sized).  Small values
   live inside the directory entry itself rather than at an offset, which is
   most of the ones that matter. */
static int entry_bytes(gty_tiff *t, const gty_tiff_entry *e, uint8_t *dst,
                       size_t n)
{
    if (e->is_inline) {
        if (n > sizeof e->inl) return -1;
        memcpy(dst, e->inl, n);
        return 0;
    }
    return gty_file_pread(t->f, dst, n, e->off);
}

/* --------------------------------------------------------- directories */

/* Reads one directory at `off`, returning the offset of the next, or 0. */
static int read_dir(gty_tiff *t, uint64_t off, gty_tiff_dir *d, uint64_t *next,
                    char *err, int errsz)
{
    uint8_t  hdr[8];
    uint8_t *raw;
    uint64_t count;
    size_t   esz = t->big ? 20u : 12u;
    int      i;

    if (gty_file_pread(t->f, hdr, t->big ? 8u : 2u, off) != 0) {
        seterr(err, errsz, "truncated at directory offset %llu",
               (unsigned long long)off);
        return -1;
    }
    count = t->big ? rd64(t, hdr) : (uint64_t)rd16(t, hdr);
    if (count == 0 || count > MAX_ENTRIES) {
        seterr(err, errsz, "directory claims %llu entries",
               (unsigned long long)count);
        return -1;
    }

    raw = gty_xmalloc((size_t)count * esz);
    if (gty_file_pread(t->f, raw, (size_t)count * esz,
                      off + (t->big ? 8u : 2u)) != 0) {
        seterr(err, errsz, "truncated directory");
        free(raw);
        return -1;
    }

    d->ent = gty_xcalloc((size_t)count, sizeof *d->ent);
    d->n   = (int)count;
    for (i = 0; i < d->n; i++) {
        const uint8_t *p = raw + (size_t)i * esz;
        gty_tiff_entry *e = &d->ent[i];
        int      ts;
        uint64_t bytes;

        e->tag  = rd16(t, p);
        e->type = rd16(t, p + 2);
        e->count = t->big ? rd64(t, p + 4) : (uint64_t)rd32(t, p + 4);

        ts = type_size(e->type);
        /* An unknown type is kept but has no readable value: skipping the
           entry entirely would hide it from anything that only wants to know
           whether the tag is present. */
        bytes = ts ? e->count * (uint64_t)ts : 0;
        if (ts && e->count > MAX_VALUES) {
            seterr(err, errsz, "tag %u claims %llu values",
                   (unsigned)e->tag, (unsigned long long)e->count);
            free(raw);
            return -1;
        }

        if (ts && bytes <= (t->big ? 8u : 4u)) {
            e->is_inline = 1;
            /* The value field starts after tag, type and count: 8 bytes in
               into a classic entry, 12 into a BigTIFF one. */
            memcpy(e->inl, p + (t->big ? 12 : 8), (size_t)bytes);
        } else {
            e->off = t->big ? rd64(t, p + 12) : (uint64_t)rd32(t, p + 8);
        }
    }
    free(raw);

    if (gty_file_pread(t->f, hdr, t->big ? 8u : 4u,
                      off + (t->big ? 8u : 2u) + (uint64_t)count * esz) != 0) {
        *next = 0;              /* a missing chain terminator is survivable */
        return 0;
    }
    *next = t->big ? rd64(t, hdr) : (uint64_t)rd32(t, hdr);
    return 0;
}

gty_tiff *gty_tiff_open(const char *path, char *err, int errsz)
{
    uint8_t  hdr[16];
    gty_tiff *t;
    uint64_t off;
    int      order, magic;

    t = gty_xcalloc(1, sizeof *t);
    t->f = gty_file_open_read(path);
    if (!t->f) {
        {
            char why[160];
            gty_file_why(path, why, (int)sizeof why);
            seterr(err, errsz, "cannot open %s: %s", path, why);
        }
        free(t);
        return NULL;
    }
    if (gty_file_pread(t->f, hdr, sizeof hdr, 0) != 0) {
        seterr(err, errsz, "%s: too short to be a TIFF", path);
        goto fail;
    }

    order = (hdr[0] << 8) | hdr[1];
    if (order == 0x4949)      t->swap = !host_is_little();
    else if (order == 0x4d4d) t->swap = host_is_little();
    else {
        seterr(err, errsz, "%s: not a TIFF", path);
        goto fail;
    }

    magic = rd16(t, hdr + 2);
    if (magic == 42) {
        t->big = 0;
        off = rd32(t, hdr + 4);
    } else if (magic == 43) {
        /* BigTIFF states its offset size, and only one value is defined.
           Checking it costs nothing and rules out a whole class of nonsense. */
        t->big = 1;
        if (rd16(t, hdr + 4) != 8 || rd16(t, hdr + 6) != 0) {
            seterr(err, errsz, "%s: unsupported BigTIFF offset size", path);
            goto fail;
        }
        off = rd64(t, hdr + 8);
    } else {
        seterr(err, errsz, "%s: not a TIFF (magic %d)", path, magic);
        goto fail;
    }

    while (off != 0 && t->ndirs < MAX_DIRS) {
        uint64_t next = 0;
        uint64_t prev = off;

        if (read_dir(t, off, &t->dir[t->ndirs], &next, err, errsz) != 0)
            goto fail;
        t->ndirs++;
        /* A file whose chain points backward or at itself would otherwise be
           walked until MAX_DIRS, which is a slow way of saying "corrupt". */
        if (next != 0 && next <= prev) break;
        off = next;
    }
    if (t->ndirs == 0) {
        seterr(err, errsz, "%s: no image directory", path);
        goto fail;
    }
    return t;

fail:
    gty_tiff_close(t);
    return NULL;
}

void gty_tiff_close(gty_tiff *t)
{
    int i;

    if (!t) return;
    for (i = 0; i < t->ndirs; i++) free(t->dir[i].ent);
    if (t->f) gty_file_close(t->f);
    free(t);
}

int gty_tiff_ndirs(const gty_tiff *t) { return t ? t->ndirs : 0; }
int gty_tiff_is_bigtiff(const gty_tiff *t) { return t ? t->big : 0; }
int gty_tiff_swapped(const gty_tiff *t) { return t ? t->swap : 0; }

const gty_tiff_dir *gty_tiff_dir_at(const gty_tiff *t, int i)
{
    if (!t || i < 0 || i >= t->ndirs) return NULL;
    return &t->dir[i];
}

const gty_tiff_entry *gty_tiff_find(const gty_tiff_dir *d, int tag)
{
    int i;

    if (!d) return NULL;
    for (i = 0; i < d->n; i++)
        if (d->ent[i].tag == (uint16_t)tag) return &d->ent[i];
    return NULL;
}

uint64_t gty_tiff_count(const gty_tiff_dir *d, int tag)
{
    const gty_tiff_entry *e = gty_tiff_find(d, tag);
    return e ? e->count : 0;
}

int64_t gty_tiff_doubles(gty_tiff *t, const gty_tiff_dir *d, int tag,
                        double *out, int64_t max)
{
    const gty_tiff_entry *e = gty_tiff_find(d, tag);
    uint8_t *buf;
    int64_t  n, i;
    int      ts;

    if (!e || max <= 0) return -1;
    ts = type_size(e->type);
    if (!ts) return -1;
    n = (int64_t)e->count < max ? (int64_t)e->count : max;
    if (n <= 0) return -1;

    buf = gty_xmalloc((size_t)n * (size_t)ts);
    if (entry_bytes(t, e, buf, (size_t)n * (size_t)ts) != 0) {
        free(buf);
        return -1;
    }
    for (i = 0; i < n; i++)
        out[i] = value_double(t, buf + i * ts, e->type);
    free(buf);
    return n;
}

int64_t gty_tiff_uints(gty_tiff *t, const gty_tiff_dir *d, int tag,
                      uint64_t *out, int64_t max)
{
    const gty_tiff_entry *e = gty_tiff_find(d, tag);
    uint8_t *buf;
    int64_t  n, i;
    int      ts;

    if (!e || max <= 0) return -1;
    ts = type_size(e->type);
    if (!ts) return -1;
    n = (int64_t)e->count < max ? (int64_t)e->count : max;
    if (n <= 0) return -1;

    buf = gty_xmalloc((size_t)n * (size_t)ts);
    if (entry_bytes(t, e, buf, (size_t)n * (size_t)ts) != 0) {
        free(buf);
        return -1;
    }
    for (i = 0; i < n; i++) {
        const uint8_t *p = buf + i * ts;
        switch (e->type) {
        case GTY_TIFF_BYTE: case GTY_TIFF_UNDEFINED: case GTY_TIFF_ASCII:
            out[i] = p[0];                       break;
        case GTY_TIFF_SHORT:  out[i] = rd16(t, p); break;
        case GTY_TIFF_LONG:   out[i] = rd32(t, p); break;
        case GTY_TIFF_LONG8:
        case GTY_TIFF_IFD8:   out[i] = rd64(t, p); break;
        default: {
            /* Signed and real types are allowed through the same door, since
               offsets are occasionally written with the wrong type, but a
               negative one is a broken file rather than a large number. */
            double v = value_double(t, p, e->type);
            if (v < 0.0) { free(buf); return -1; }
            out[i] = (uint64_t)v;
            break;
        }
        }
    }
    free(buf);
    return n;
}

int gty_tiff_uint(gty_tiff *t, const gty_tiff_dir *d, int tag, uint64_t *out)
{
    return gty_tiff_uints(t, d, tag, out, 1) == 1 ? 0 : -1;
}

int gty_tiff_double(gty_tiff *t, const gty_tiff_dir *d, int tag, double *out)
{
    return gty_tiff_doubles(t, d, tag, out, 1) == 1 ? 0 : -1;
}

int gty_tiff_string(gty_tiff *t, const gty_tiff_dir *d, int tag,
                   char *out, int outsz)
{
    const gty_tiff_entry *e = gty_tiff_find(d, tag);
    size_t n;

    if (!e || outsz <= 0) return -1;
    if (e->type != GTY_TIFF_ASCII && e->type != GTY_TIFF_UNDEFINED &&
        e->type != GTY_TIFF_BYTE) return -1;

    n = (size_t)e->count;
    if (n > (size_t)outsz - 1) n = (size_t)outsz - 1;
    if (entry_bytes(t, e, (uint8_t *)out, n) != 0) return -1;
    out[n] = 0;
    /* The count includes the writer's own terminator; trim any it left. */
    while (n > 0 && out[n - 1] == 0) out[--n] = 0;
    return 0;
}
