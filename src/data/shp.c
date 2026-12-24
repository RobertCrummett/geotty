/* shp.c -- ESRI shapefiles: the points and lines a survey is delivered with.
 *
 * A shapefile is three files with one stem.  The .shp holds the geometry, the
 * .dbf holds a table of attributes with one row per shape, and the .prj holds
 * the coordinate system as WKT.  Only the first is required; a .shp with no
 * .dbf beside it still draws, it just has nothing to color by.
 *
 * The attributes are per shape, not per point, which is exactly right for what
 * these files carry: a flight-line shapefile has one record per line holding
 * the line number and the survey it belongs to, and a station shapefile has
 * one record per reading.  So a shape's numeric fields are given to every
 * point in it, and the whole thing lands in the same model a text file does.
 *
 * The geometry is big-endian in the header and little-endian in the records,
 * which is not a mistake in this reader.  It is in the specification.
 */
#include "data/shp.h"
#include "data/raster.h"

#include "geo/proj.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/vector.h"
#include "platform/platform.h"
#include "util/util.h"

#define SHP_MAGIC 9994

/* Shape types.  The Z and M variants put extra arrays after the XY ones, and
   since nothing here reads them the layout up to the XY array is all that
   matters -- which is why they share their plain counterparts' code. */
enum {
    SHP_NULL = 0, SHP_POINT = 1, SHP_POLYLINE = 3, SHP_POLYGON = 5,
    SHP_MULTIPOINT = 8,
    SHP_POINTZ = 11, SHP_POLYLINEZ = 13, SHP_POLYGONZ = 15,
    SHP_MULTIPOINTZ = 18,
    SHP_POINTM = 21, SHP_POLYLINEM = 23, SHP_POLYGONM = 25,
    SHP_MULTIPOINTM = 28
};

static int32_t be32(const uint8_t *p)
{
    return (int32_t)(((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
                     ((uint32_t)p[2] << 8) | p[3]);
}

static int32_t le32(const uint8_t *p)
{
    return (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                     ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
}

static int16_t le16(const uint8_t *p)
{
    return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static double led(const uint8_t *p)
{
    double   d;
    uint64_t u = 0;
    int      i;

    for (i = 7; i >= 0; i--) u = (u << 8) | p[i];
    memcpy(&d, &u, sizeof d);
    return d;
}

static int is_point_type(int t)
{
    return t == SHP_POINT || t == SHP_POINTZ || t == SHP_POINTM;
}

static int is_multi_type(int t)
{
    return t == SHP_MULTIPOINT || t == SHP_MULTIPOINTZ || t == SHP_MULTIPOINTM;
}

static int is_path_type(int t)
{
    return t == SHP_POLYLINE || t == SHP_POLYLINEZ || t == SHP_POLYLINEM ||
           t == SHP_POLYGON  || t == SHP_POLYGONZ  || t == SHP_POLYGONM;
}

int gty_shp_looks_like(const uint8_t *m, size_t n)
{
    return n >= 32 && be32(m) == SHP_MAGIC && le32(m + 28) == 1000;
}

/* survey.shp -> survey.dbf.  Returns where the extension starts, or 0 when
   the name has none to replace. */
static size_t name_beside(const char *path, const char *ext,
                          char *name, size_t namesz)
{
    size_t i, dot = 0;

    snprintf(name, namesz, "%s", path);
    for (i = 0; name[i]; i++)
        if (name[i] == '.') dot = i;
        else if (name[i] == '/' || name[i] == '\\') dot = 0;
    if (!dot || dot + 5 >= namesz) return 0;
    memcpy(name + dot, ext, 5);
    return dot;
}

/* Reads a whole companion file, or returns NULL.  The .dbf and .prj are
   small next to the geometry -- a table of a few numbers per shape -- and
   reading them whole is what makes the parsing straight-line. */
static uint8_t *slurp_beside(const char *path, const char *ext, int64_t *len)
{
    char     name[1024];
    gty_file *f;
    uint8_t *buf;
    int64_t  size;
    size_t   i, dot = name_beside(path, ext, name, sizeof name);

    if (!dot) return NULL;
    f = gty_file_open_read(name);
    if (!f) {
        /* Shapefiles come off systems that do not agree about case, and a
           .SHP is routinely delivered beside a .DBF. */
        char up[1024];
        snprintf(up, sizeof up, "%s", name);
        for (i = dot; up[i]; i++)
            up[i] = (char)(up[i] >= 'a' && up[i] <= 'z' ? up[i] - 32 : up[i]);
        f = gty_file_open_read(up);
        if (!f) return NULL;
    }
    size = gty_file_size(f);
    if (size <= 0 || size > 256 * 1024 * 1024) { gty_file_close(f); return NULL; }
    buf = gty_xmalloc((size_t)size + 1);
    if (gty_file_pread(f, buf, (size_t)size, 0) != 0) {
        free(buf);
        gty_file_close(f);
        return NULL;
    }
    buf[size] = 0;
    gty_file_close(f);
    *len = size;
    return buf;
}

/* --------------------------------------------------------------- the dbf */

typedef struct {
    char   name[GTY_VEC_NAMELEN];
    int    off, len;
    int    numeric;
} dbf_field;

typedef struct {
    uint8_t   *raw;
    int64_t    size;
    int32_t    nrec;
    int        hlen, rlen;
    dbf_field  f[GTY_VEC_MAXFIELDS];
    int        nf;          /* numeric fields only */
    /* The table is shorter than its own header says.  Every field of every
       record past the cut reads as no value, which is right -- the value is
       not there -- and says nothing at all, which is not: the survey draws
       over a narrower range because half its line numbers went missing, and
       the range is the last thing a reader would distrust.  Measured on a
       twelve-line flight: the table cut in half left :info word for word
       identical and moved the range from [10010, 10120] to [10010, 10050]. */
    int        truncated;
} dbf;

static int dbf_load(const char *path, dbf *d)
{
    int off = 1, p;

    memset(d, 0, sizeof *d);
    d->raw = slurp_beside(path, ".dbf", &d->size);
    if (!d->raw) return -1;
    if (d->size < 33) { free(d->raw); d->raw = NULL; return -1; }

    d->nrec = le32(d->raw + 4);
    d->hlen = le16(d->raw + 8);
    d->rlen = le16(d->raw + 10);
    if (d->nrec < 0 || d->hlen < 33 || d->rlen < 1 ||
        (int64_t)d->hlen > d->size) {
        free(d->raw);
        d->raw = NULL;
        return -1;
    }

    /* What the header says the table weighs: its own length, plus a record
       for each one it counts.  Some writers append a 0x1a end marker and
       some do not, so a byte either way is not short. */
    if ((int64_t)d->hlen + (int64_t)d->nrec * d->rlen > d->size + 1)
        d->truncated = 1;

    for (p = 32; p + 32 <= d->hlen && d->raw[p] != 0x0d; p += 32) {
        const uint8_t *fd = d->raw + p;
        int   type = fd[11], len = fd[16], k;
        char  nm[12];

        memcpy(nm, fd, 11);
        nm[11] = 0;
        for (k = 10; k >= 0 && (nm[k] == ' ' || nm[k] == 0); k--) nm[k] = 0;

        if ((type == 'N' || type == 'F') && d->nf < GTY_VEC_MAXFIELDS) {
            /* A .dbf field name is eleven bytes and the spec says
               ASCII, but nothing enforces that and this is where a name
               from a file becomes a name on the screen. */
            gty_utf8_copy(d->f[d->nf].name, GTY_VEC_NAMELEN, nm, strlen(nm));
            d->f[d->nf].off = off;
            d->f[d->nf].len = len;
            d->f[d->nf].numeric = 1;
            d->nf++;
        }
        off += len;
    }
    if (off > d->rlen) d->rlen = off;
    return 0;
}

static double dbf_value(const dbf *d, int32_t rec, int fi)
{
    char  buf[64];
    char *endp;
    const uint8_t *p;
    int64_t at;
    int     n;
    double  v;

    if (!d->raw || rec < 0 || rec >= d->nrec || fi < 0 || fi >= d->nf)
        return NAN;
    at = (int64_t)d->hlen + (int64_t)rec * d->rlen + d->f[fi].off;
    n = d->f[fi].len;
    if (n <= 0 || n >= (int)sizeof buf) return NAN;
    if (at + n > d->size) return NAN;
    p = d->raw + at;
    memcpy(buf, p, (size_t)n);
    buf[n] = 0;
    v = strtod(buf, &endp);
    while (*endp == ' ') endp++;
    if (endp == buf || *endp) return NAN;
    return v;
}

/* -------------------------------------------------------------- the prj */

static void read_prj(const char *path, gty_vector *v)
{
    int64_t  len = 0;
    uint8_t *wkt = slurp_beside(path, ".prj", &len);
    char    *at;

    if (!wkt) return;
    /* The EPSG code if the WKT carries one -- it is the last AUTHORITY in the
       string, and it is what the projection layer can actually look up.  If
       it does not, the name is still worth having: the readout says which
       system the numbers are in even when it cannot transform them. */
    at = strstr((char *)wkt, "AUTHORITY[\"EPSG\",\"");
    while (at) {
        char *next = strstr(at + 1, "AUTHORITY[\"EPSG\",\"");
        if (!next) break;
        at = next;
    }
    if (at) {
        int code = atoi(at + 18);
        if (code > 0) snprintf(v->crs, sizeof v->crs, "EPSG:%d", code);
    }
    if (!v->crs[0]) {
        char *q = strchr((char *)wkt, '"');
        if (q) {
            char *e = strchr(q + 1, '"');
            if (e && e - q - 1 < (int)sizeof v->crs)
                snprintf(v->crs, sizeof v->crs, "%.*s",
                         (int)(e - q - 1), q + 1);
        }
    }
    /* And the parameters, which are what actually place a reading.  A .prj
       written by ESRI routinely carries no AUTHORITY at all -- the name and
       the numbers and nothing to look up -- so taking only the code meant a
       survey whose system was fully described sat there described and
       unplaceable.  The reader prefers the code itself when there is one,
       so this is not a second answer competing with the first. */
    if (gty_proj_from_wkt(&v->proj, (const char *)wkt) == 0)
        v->has_proj = 1;
    free(wkt);
}

/* ------------------------------------------------------------------ read */

gty_raster *gty_shp_open(const char *path, char *err, int errsz)
{
    gty_file   *f = NULL;
    uint8_t   *buf = NULL;
    dbf        d;
    gty_vector *v = NULL;
    int64_t    size, at, npts = 0, nfeat = 0, pi = 0;
    int        paths = 0, nf, i;
    int32_t    rec = 0;

    memset(&d, 0, sizeof d);

    f = gty_file_open_read(path);
    if (!f) {
        char why[160];
        gty_file_why(path, why, (int)sizeof why);
        snprintf(err, (size_t)errsz, "cannot open %s: %s", path, why);
        return NULL;
    }
    size = gty_file_size(f);
    if (size < 100 || size > 1024LL * 1024 * 1024) {
        snprintf(err, (size_t)errsz,
                 "%s: %lld bytes is not a shapefile this reads",
                 path, (long long)size);
        gty_file_close(f);
        return NULL;
    }
    buf = gty_xmalloc((size_t)size);
    if (gty_file_pread(f, buf, (size_t)size, 0) != 0) {
        snprintf(err, (size_t)errsz, "%s: could not be read", path);
        goto fail;
    }
    gty_file_close(f);
    f = NULL;

    if (!gty_shp_looks_like(buf, (size_t)size)) {
        snprintf(err, (size_t)errsz, "%s: not a shapefile", path);
        goto fail;
    }

    /* First pass: how many points, and how many features they fall into.  A
       shapefile has no count of either in its header -- only a file length --
       so the records are walked twice.  They are already in memory. */
    for (at = 100; at + 8 <= size; ) {
        int32_t clen = be32(buf + at + 4);
        int64_t body = at + 8;
        int32_t type;

        if (clen < 0 || body + 2 * (int64_t)clen > size) break;
        if (2 * (int64_t)clen < 4) { at = body + 2 * (int64_t)clen; continue; }
        type = le32(buf + body);

        /* The same fit tests the second pass applies, applied here first.
           This pass only sizes the allocation, and it used to count every
           point a record *declared* -- so a few hundred bytes declaring
           numPoints near INT32_MAX asked for gigabytes and died in the
           allocator.  A record the second pass will skip must add nothing
           here; counting is believing, and belief needs the points to be
           in the file. */
        if (is_point_type(type)) {
            npts++;
            nfeat++;
        } else if (is_multi_type(type) && 2 * (int64_t)clen >= 44) {
            int32_t n = le32(buf + body + 36);
            if (n > 0 && body + 40 + 16 * (int64_t)n <= size) {
                npts += n;
                nfeat++;
            }
        } else if (is_path_type(type) && 2 * (int64_t)clen >= 44) {
            int32_t nparts = le32(buf + body + 36);
            int32_t n = le32(buf + body + 40);
            if (n > 0 && nparts > 0 &&
                body + 44 + 4 * (int64_t)nparts + 16 * (int64_t)n <= size) {
                npts += n;
                nfeat += nparts;
                paths = 1;
            }
        }
        at = body + 2 * (int64_t)clen;
    }

    if (npts < 1) {
        snprintf(err, (size_t)errsz,
                 "%s: a shapefile with no points, lines or polygons in it",
                 path);
        goto fail;
    }

    dbf_load(path, &d);
    nf = d.nf > 0 ? d.nf : 1;

    v = gty_vector_create(npts, nfeat, nf);
    if (!v) {
        snprintf(err, (size_t)errsz, "%s: could not be held in memory", path);
        goto fail;
    }
    v->lines = paths;
    for (i = 0; i < nf && i < d.nf; i++)
        snprintf(v->name[i], GTY_VEC_NAMELEN, "%s", d.f[i].name);
    if (d.nf == 0) snprintf(v->name[0], GTY_VEC_NAMELEN, "position");

    /* Second pass: the geometry, and the shape's attributes copied down onto
       each of its points.  `rec` counts shapes rather than trusting the
       record number in the file, because a shapefile with a gap in its
       numbering would otherwise read the wrong row of the table. */
    nfeat = 0;
    for (at = 100; at + 8 <= size; rec++) {
        int32_t clen = be32(buf + at + 4);
        int64_t body = at + 8;
        int32_t type;
        int64_t start = pi;

        if (clen < 0 || body + 2 * (int64_t)clen > size) break;
        if (2 * (int64_t)clen < 4) { at = body + 2 * (int64_t)clen; continue; }
        type = le32(buf + body);

        if (is_point_type(type) && 2 * (int64_t)clen >= 20) {
            v->x[pi] = led(buf + body + 4);
            v->y[pi] = led(buf + body + 12);
            pi++;
            v->feat[nfeat].first = start;
            v->feat[nfeat].n = 1;
            v->feat[nfeat].id = rec;
            nfeat++;
        } else if (is_multi_type(type) && 2 * (int64_t)clen >= 44) {
            int32_t n = le32(buf + body + 36), k;
            int64_t pts = body + 40;

            if (n <= 0 || pts + 16 * (int64_t)n > size) goto next;
            for (k = 0; k < n; k++) {
                v->x[pi] = led(buf + pts + 16 * k);
                v->y[pi] = led(buf + pts + 16 * k + 8);
                pi++;
            }
            v->feat[nfeat].first = start;
            v->feat[nfeat].n = n;
            v->feat[nfeat].id = rec;
            nfeat++;
        } else if (is_path_type(type) && 2 * (int64_t)clen >= 44) {
            int32_t nparts = le32(buf + body + 36);
            int32_t n = le32(buf + body + 40), k, part;
            int64_t plist = body + 44;
            int64_t pts = plist + 4 * (int64_t)nparts;

            if (n <= 0 || nparts <= 0 || pts + 16 * (int64_t)n > size)
                goto next;
            for (k = 0; k < n; k++) {
                v->x[pi] = led(buf + pts + 16 * k);
                v->y[pi] = led(buf + pts + 16 * k + 8);
                pi++;
            }
            /* Parts are the rings or the segments of one shape, and they are
               separate features here: joining the last point of one to the
               first of the next would draw a line across the survey that is
               not in the file. */
            for (part = 0; part < nparts; part++) {
                int32_t p0 = le32(buf + plist + 4 * part);
                int32_t p1 = (part + 1 < nparts)
                           ? le32(buf + plist + 4 * (part + 1)) : n;

                if (p0 < 0 || p1 > n || p1 <= p0) continue;
                v->feat[nfeat].first = start + p0;
                v->feat[nfeat].n = p1 - p0;
                v->feat[nfeat].id = rec;
                nfeat++;
            }
        }
    next:
        /* The attributes of this shape, on every point it contributed. */
        if (d.nf > 0 && pi > start) {
            int64_t k;
            for (i = 0; i < d.nf; i++) {
                float val = (float)dbf_value(&d, rec, i);
                for (k = start; k < pi; k++)
                    v->val[(size_t)i * (size_t)npts + (size_t)k] = val;
            }
        }
        at = body + 2 * (int64_t)clen;
    }
    if (nfeat > 0) v->nfeat = nfeat;

    read_prj(path, v);
    gty_vector_finish(v);
    {
        /* The header's own length, in sixteen-bit words as the format
           counts them.  A file shorter than it says is a file that did not
           finish arriving, and the shapes past the cut are simply not
           there -- which looks exactly like a survey that stopped early.
         *
           Said in `detail`, which is what :info shows, rather than refused:
           the shapes before the cut are real and worth looking at, and a
           viewer that refuses a file it can mostly read is worse than one
           that says what is missing.  The same choice the Geosoft reader
           makes for a block that will not decode, for the same reason.
         *
           Only when it is short.  A file longer than its header claims is
           somebody's archive padding and has cost nobody anything. */
        int64_t said = (int64_t)be32(buf + 24) * 2;

        if (said > size)
            snprintf(v->detail, sizeof v->detail,
                     "shapefile, %lld point%s in %lld %s, %d field%s "
                     "-- truncated, %lld of %lld bytes",
                     (long long)npts, npts == 1 ? "" : "s",
                     (long long)v->nfeat, paths ? "lines" : "shapes",
                     d.nf, d.nf == 1 ? "" : "s",
                     (long long)size, (long long)said);
        else if (d.truncated)
            snprintf(v->detail, sizeof v->detail,
                     "shapefile, %lld point%s in %lld %s, %d field%s "
                     "-- the .dbf table is short",
                     (long long)npts, npts == 1 ? "" : "s",
                     (long long)v->nfeat, paths ? "lines" : "shapes",
                     d.nf, d.nf == 1 ? "" : "s");
        else
            snprintf(v->detail, sizeof v->detail,
                     "shapefile, %lld point%s in %lld %s, %d field%s",
                     (long long)npts, npts == 1 ? "" : "s",
                     (long long)v->nfeat, paths ? "lines" : "shapes",
                     d.nf, d.nf == 1 ? "" : "s");
    }

    free(d.raw);
    free(buf);
    {
        gty_raster *r = gty_vector_as_raster(v, path, err, errsz);
        char       name[1024];

        if (r && name_beside(path, ".dbf", name, sizeof name))
            gty_raster_beside(r, name);
        if (r && name_beside(path, ".prj", name, sizeof name))
            gty_raster_beside(r, name);
        return r;
    }

fail:
    gty_vector_free(v);
    free(d.raw);
    free(buf);
    if (f) gty_file_close(f);
    return NULL;
}
