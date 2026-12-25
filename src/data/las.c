/* las.c -- LAS point clouds, as the ASPRS specifications describe them.
 *
 * Written from "LAS Specification 1.4 - R15" (ASPRS, 2019) and the 1.0 to
 * 1.3 documents before it.  Everything is little-endian.  A header; then
 * variable-length records, which is where the coordinate system is; then
 * point records, all of one length; then, in 1.4, more variable-length
 * records after the points.
 *
 * A cloud is points and nothing else -- no lines, no order that means
 * anything -- so it lands in the vector model as one feature holding all of
 * them, and what was recorded about each return becomes a channel.
 *
 * Too many points
 * ---------------
 *
 * A tile of airborne lidar is tens of millions of points and a delivery is
 * billions; the vector model holds everything and walks it every frame.  So
 * past GTY_LAS_MAX the file is thinned as it is read, by taking every Nth
 * record.  A regular stride and not a random sample, because it is
 * repeatable and can be stated in one phrase, which `detail` does: "every
 * 12th of 24000000 points".  What it cannot do is be fair about returns: a
 * pulse's returns are consecutive records, and a stride keeps whichever of
 * them it lands on.
 *
 * The points between are still read from the disk.  Seeking to each one was
 * the alternative and is only faster once the gap is hundreds of kilobytes,
 * since the operating system reads ahead through anything smaller -- which
 * at two million points is a file of half a terabyte.
 */
#include "data/las.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/geotiff.h"
#include "data/raster.h"
#include "data/tiff.h"
#include "data/vector.h"
#include "platform/platform.h"
#include "util/util.h"

#define HDR_MIN   227             /* 1.0 to 1.2; 235 in 1.3 and 375 in 1.4 */
#define HDR_14    375
#define VLR_HEAD  54
#define EVLR_HEAD 60
#define WKT_MAX   (1 << 20)
#define EVLR_MOST 1000            /* a count is a claim; nobody writes more */
#define CHUNK     (1 << 20)

/* A coordinate past this is damage, not a place: 1e12 is five orders beyond
   the largest meter coordinate on the planet.  xyz.c argues it. */
#define FAR_AWAY  1e12

/* What a point format holds and where, by format number.  Zero is "not in
   this one", which no real offset here can be. */
static const struct {
    uint8_t len, time, rgb, nir;
} FMT[11] = {
    { 20,  0,  0,  0 }, { 28, 20,  0,  0 }, { 26,  0, 20,  0 },
    { 34, 20, 28,  0 }, { 57, 20,  0,  0 }, { 63, 20, 28,  0 },
    { 30, 22,  0,  0 }, { 36, 22, 30,  0 }, { 38, 22, 30, 36 },
    { 59, 22,  0,  0 }, { 67, 22, 30, 36 }
};

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint64_t le64(const uint8_t *p)
{
    return le32(p) | ((uint64_t)le32(p + 4) << 32);
}

static double led(const uint8_t *p)
{
    uint64_t u = le64(p);
    double   d;

    memcpy(&d, &u, sizeof d);
    return d;
}

int gty_las_looks_like(const uint8_t *m, size_t n)
{
    return n >= 4 && memcmp(m, "LASF", 4) == 0;
}

/* Comments and blank lines may come first; the first section of every well
   log is ~Version, and nothing else begins that way. */
int gty_las_is_well_log(const uint8_t *m, size_t n)
{
    size_t i = 0;

    while (i < n) {
        while (i < n && (m[i] == ' ' || m[i] == '\t' || m[i] == '\r' ||
                         m[i] == '\n')) i++;
        if (i < n && m[i] == '#') {
            while (i < n && m[i] != '\n') i++;
            continue;
        }
        break;
    }
    return i + 1 < n && m[i] == '~' && (m[i + 1] == 'V' || m[i + 1] == 'v');
}

/* ------------------------------------------------- the coordinate system */

typedef struct {
    gty_geokeys *keys;            /* NULL until a directory is seen        */
    int64_t      nshort;
    char        *wkt;
    int          laz;             /* the compressor's own record is there  */
} las_crs;

/* One variable-length record: `body` is its first byte in the file and `len`
   has been checked to lie inside it. */
static void take_record(gty_file *f, const uint8_t *user, unsigned id,
                        uint64_t body, uint64_t len, las_crs *c)
{
    uint8_t raw[2048];
    int     i;

    if (memcmp(user, "laszip encoded", 14) == 0 && id == 22204) c->laz = 1;
    if (memcmp(user, "LASF_Projection", 15) != 0) return;

    if (id == 2112 && len > 0 && len <= WKT_MAX) {
        char *s = gty_xmalloc((size_t)len + 1);

        if (gty_file_pread(f, s, (size_t)len, body) != 0) { free(s); return; }
        s[len] = 0;
        free(c->wkt);
        c->wkt = s;
        return;
    }
    if (id != GTY_TIFF_GeoKeyDirectory && id != GTY_TIFF_GeoDoubleParams)
        return;

    /* The GeoTIFF tags, one record each and with the same numbers.  Past
       the space for them they are cut, as the TIFF reader cuts them. */
    if (len > sizeof raw) len = sizeof raw;
    if (gty_file_pread(f, raw, (size_t)len, body) != 0) return;
    if (!c->keys) c->keys = gty_xcalloc(1, sizeof *c->keys);
    if (id == GTY_TIFF_GeoKeyDirectory) {
        c->nshort = GTY_MIN((int64_t)(len / 2), 512);
        for (i = 0; i < c->nshort; i++) c->keys->keys[i] = le16(raw + 2 * i);
    } else {
        c->keys->ndbl = GTY_MIN((int64_t)(len / 8), 256);
        for (i = 0; i < c->keys->ndbl; i++) c->keys->dbl[i] = led(raw + 8 * i);
    }
}

static void read_records(gty_file *f, uint64_t size, const uint8_t *h,
                         uint64_t points, las_crs *c)
{
    uint8_t  r[EVLR_HEAD];
    uint64_t at = le16(h + 94), len;
    uint32_t n = le32(h + 100), k;

    /* Bounded by where the points start, whatever the count claims: each
       turn moves on by at least a record's own header. */
    for (k = 0; k < n && at + VLR_HEAD <= points; k++) {
        if (gty_file_pread(f, r, VLR_HEAD, at) != 0) return;
        len = le16(r + 20);
        at += VLR_HEAD;
        if (len > points - at) return;
        take_record(f, r + 2, le16(r + 18), at, len, c);
        at += len;
    }

    /* And in 1.4, where a WKT is allowed to be put after the points. */
    if (h[25] < 4 || le16(h + 94) < HDR_14) return;
    at = le64(h + 235);
    n = le32(h + 243);
    if (at < points) return;
    for (k = 0; k < n && k < EVLR_MOST; k++) {
        if (at > size || size - at < EVLR_HEAD) return;
        if (gty_file_pread(f, r, EVLR_HEAD, at) != 0) return;
        len = le64(r + 20);
        at += EVLR_HEAD;
        if (len > size - at) return;
        take_record(f, r + 2, le16(r + 18), at, len, c);
        at += len;
    }
}

static void place(gty_vector *v, const uint8_t *h, las_crs *c)
{
    /* A flag in the header says which of the two is meant; without it, or
       without what it promises, whichever is there. */
    int wants_wkt = h[25] >= 4 && (le16(h + 6) & 0x10) != 0;

    if (c->wkt && (wants_wkt || !c->keys)) {
        v->has_proj = gty_proj_from_wkt_horizontal(&v->proj, c->wkt, v->crs,
                                                  (int)sizeof v->crs) == 0;
        if (v->crs[0]) return;
    }
    if (c->keys && gty_geokeys_count(c->keys, c->nshort) == 0)
        v->has_proj = gty_geokeys_crs(c->keys, v->crs, (int)sizeof v->crs,
                                      &v->proj);
}

/* ------------------------------------------------------------ the points */

/* Which channel holds what.  -1 where the format has none. */
typedef struct {
    int time, rgb, nir;
} channels;

static channels name_channels(gty_vector *v, int fmt)
{
    static const char *const RGB[3] = { "red", "green", "blue" };
    channels c = { -1, -1, -1 };
    int      n = 0, i;

    snprintf(v->name[n++], GTY_VEC_NAMELEN, "elevation");
    snprintf(v->name[n++], GTY_VEC_NAMELEN, "intensity");
    snprintf(v->name[n++], GTY_VEC_NAMELEN, "classification");
    snprintf(v->name[n++], GTY_VEC_NAMELEN, "return number");
    snprintf(v->name[n++], GTY_VEC_NAMELEN, "point source");
    if (FMT[fmt].time) c.time = n++;          /* named when its base is known */
    if (FMT[fmt].rgb) {
        c.rgb = n;
        for (i = 0; i < 3; i++)
            snprintf(v->name[n++], GTY_VEC_NAMELEN, "%s", RGB[i]);
    }
    if (FMT[fmt].nir) {
        c.nir = n;
        snprintf(v->name[n++], GTY_VEC_NAMELEN, "near infrared");
    }
    return c;
}

static int count_channels(int fmt)
{
    return 5 + (FMT[fmt].time ? 1 : 0) + (FMT[fmt].rgb ? 3 : 0) +
           (FMT[fmt].nir ? 1 : 0);
}

typedef struct {
    double scale[3], offset[3];
    int    fmt;
    double t0;                    /* GPS time is given from here */
} decoder;

static void take_point(gty_vector *v, int64_t i, const uint8_t *p,
                       const decoder *d, const channels *c)
{
    size_t n = (size_t)v->npts;
    float *val = v->val + i;
    int    wide = d->fmt >= 6, k;

#define SET(field, x) (val[(size_t)(field) * n] = (float)(x))
    v->x[i] = (int32_t)le32(p)     * d->scale[0] + d->offset[0];
    v->y[i] = (int32_t)le32(p + 4) * d->scale[1] + d->offset[1];
    SET(0, (int32_t)le32(p + 8) * d->scale[2] + d->offset[2]);
    SET(1, le16(p + 12));
    /* Formats 6 and up gave the class a byte of its own.  Before that it is
       five bits, and the three above it are flags. */
    SET(2, wide ? p[16] : p[15] & 0x1f);
    SET(3, wide ? p[14] & 0x0f : p[14] & 0x07);
    SET(4, le16(p + (wide ? 20 : 18)));
    if (c->time >= 0) SET(c->time, led(p + FMT[d->fmt].time) - d->t0);
    if (c->rgb >= 0)
        for (k = 0; k < 3; k++)
            SET(c->rgb + k, le16(p + FMT[d->fmt].rgb + 2 * k));
    if (c->nir >= 0) SET(c->nir, le16(p + FMT[d->fmt].nir));
#undef SET
}

static int read_points(gty_file *f, gty_vector *v, uint64_t at, unsigned rl,
                       int64_t stride, decoder *d)
{
    channels c = name_channels(v, d->fmt);
    size_t   cap = (CHUNK / rl) * rl;
    uint8_t *buf;
    uint64_t have = 0, held = 0;  /* the span of the file in `buf` */
    uint64_t end = at + ((uint64_t)(v->npts - 1) * (uint64_t)stride + 1) * rl;
    int64_t  i;

    if (cap == 0) cap = rl;
    buf = gty_xmalloc(cap);
    for (i = 0; i < v->npts; i++) {
        uint64_t want = at + (uint64_t)i * (uint64_t)stride * rl;

        if (want >= have + held) {
            have = want;
            held = GTY_MIN((uint64_t)cap, end - want);
            if (gty_file_pread(f, buf, (size_t)held, have) != 0) {
                free(buf);
                return -1;
            }
        }
        if (i == 0 && c.time >= 0) {
            /* A float holds seven figures and an adjusted GPS time needs
               ten before the point, so stored whole every point of a flight
               line would have the same time.  Counted from the first
               record's whole second instead, and the name says from where. */
            double t = floor(led(buf + FMT[d->fmt].time));

            d->t0 = isfinite(t) && fabs(t) < 1e12 ? t : 0.0;
            snprintf(v->name[c.time], GTY_VEC_NAMELEN, "gps time - %.0f",
                     d->t0);
        }
        take_point(v, i, buf + (want - have), d, &c);
    }
    free(buf);
    return 0;
}

/* ------------------------------------------------------------------ open */

static const char *ordinal(int64_t n)
{
    if (n % 100 >= 11 && n % 100 <= 13) return "th";
    return n % 10 == 1 ? "st" : n % 10 == 2 ? "nd" : n % 10 == 3 ? "rd" : "th";
}

gty_raster *gty_las_open_max(const char *path, int64_t max,
                             char *err, int errsz)
{
    uint8_t     h[HDR_14];
    gty_file   *f;
    gty_vector *v = NULL;
    las_crs     c;
    decoder     d;
    uint64_t    size, points, count, there;
    unsigned    hsize, rl;
    int64_t     stride, n;
    int         i, len;

    memset(&c, 0, sizeof c);
    memset(h, 0, sizeof h);
    f = gty_file_open_read(path);
    if (!f) {
        char why[160];
        gty_file_why(path, why, (int)sizeof why);
        snprintf(err, (size_t)errsz, "cannot open %s: %s", path, why);
        return NULL;
    }
    size = (uint64_t)gty_file_size(f);
    if (size < HDR_MIN ||
        gty_file_pread(f, h, (size_t)GTY_MIN(size, sizeof h), 0) != 0) {
        snprintf(err, (size_t)errsz,
                 "%s: a LAS point cloud cut off inside its header", path);
        goto fail;
    }
    hsize = le16(h + 94);
    points = le32(h + 96);
    rl = le16(h + 105);
    if (h[24] != 1 || h[25] > 4) {
        snprintf(err, (size_t)errsz,
                 "%s: LAS version %d.%d, and 1.0 to 1.4 are what is read",
                 path, h[24], h[25]);
        goto fail;
    }
    if (hsize < HDR_MIN || (h[25] >= 4 && hsize < HDR_14) ||
        points < hsize || points > size) {
        snprintf(err, (size_t)errsz,
                 "%s: a LAS header that cannot be right -- %u bytes long, "
                 "with the points at %llu of %llu", path, hsize,
                 (unsigned long long)points, (unsigned long long)size);
        goto fail;
    }
    read_records(f, size, h, points, &c);

    /* LAZ keeps the LAS header and sets the top bit of the point format. */
    if ((h[104] & 0x80) || c.laz) {
        snprintf(err, (size_t)errsz,
                 "%s: a LAZ point cloud, which is compressed LAS -- unpack "
                 "it first: laszip -i %s -o out.las, or pdal translate %s "
                 "out.las", path, path, path);
        goto fail;
    }
    d.fmt = h[104];
    if (d.fmt > 10) {
        snprintf(err, (size_t)errsz,
                 "%s: LAS point format %d, and 0 to 10 are what is defined",
                 path, d.fmt);
        goto fail;
    }
    if (rl < FMT[d.fmt].len) {
        snprintf(err, (size_t)errsz,
                 "%s: LAS point format %d needs %d bytes a point and the "
                 "header says %u", path, d.fmt, FMT[d.fmt].len, rl);
        goto fail;
    }
    d.t0 = 0.0;
    for (i = 0; i < 3; i++) {
        double reach;

        d.scale[i]  = led(h + 131 + 8 * i);
        d.offset[i] = led(h + 155 + 8 * i);
        reach = fabs(d.scale[i]) * 2147483648.0 + fabs(d.offset[i]);
        if (d.scale[i] == 0.0 || !(reach < FAR_AWAY)) {
            snprintf(err, (size_t)errsz,
                     "%s: the LAS header scales %c by %g from %g, which "
                     "cannot be a position", path, "xyz"[i], d.scale[i],
                     d.offset[i]);
            goto fail;
        }
    }

    /* 1.4 widened the count and leaves the old field zero when it must. */
    count = h[25] >= 4 ? le64(h + 247) : 0;
    if (count == 0) count = le32(h + 107);
    there = (size - points) / rl;
    if (count == 0 || there == 0) {
        snprintf(err, (size_t)errsz,
                 "%s: a LAS point cloud with no points %s", path,
                 count == 0 ? "in it" : "after its header -- it was cut off");
        goto fail;
    }
    n = (int64_t)GTY_MIN(count, there);
    if (max < 1) max = 1;
    stride = (n - 1) / max + 1;

    v = gty_vector_create((n - 1) / stride + 1, 1, count_channels(d.fmt));
    if (!v) {
        snprintf(err, (size_t)errsz, "%s: could not be held in memory", path);
        goto fail;
    }
    if (read_points(f, v, points, rl, stride, &d) != 0) {
        snprintf(err, (size_t)errsz, "%s: the points could not be read", path);
        goto fail;
    }
    v->feat[0].first = 0;
    v->feat[0].n = (int32_t)v->npts;
    v->feat[0].id = -1;
    place(v, h, &c);
    gty_vector_finish(v);
    {
        /* Neighbors in the file are not neighbors on the ground, so the gap
           between them says nothing.  What a point has to itself does. */
        double area = (v->extent.xmax - v->extent.xmin) *
                      (v->extent.ymax - v->extent.ymin);

        if (area > 0.0) v->spacing = sqrt(area / (double)v->npts);
    }

    len = snprintf(v->detail, sizeof v->detail, "LAS 1.%d format %d, ",
                   h[25], d.fmt);
    if (stride > 1)
        len += snprintf(v->detail + len, sizeof v->detail - (size_t)len,
                        "every %lld%s of ", (long long)stride, ordinal(stride));
    len += snprintf(v->detail + len, sizeof v->detail - (size_t)len,
                    "%lld point%s", (long long)n, n == 1 ? "" : "s");
    if (there < count)
        snprintf(v->detail + len, sizeof v->detail - (size_t)len,
                 " -- truncated, it claims %llu", (unsigned long long)count);

    free(c.keys);
    free(c.wkt);
    gty_file_close(f);
    return gty_vector_as_raster(v, path, err, errsz);

fail:
    gty_vector_free(v);
    free(c.keys);
    free(c.wkt);
    gty_file_close(f);
    return NULL;
}

gty_raster *gty_las_open(const char *path, char *err, int errsz)
{
    return gty_las_open_max(path, GTY_LAS_MAX, err, errsz);
}
