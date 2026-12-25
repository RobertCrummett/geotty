/* envi.c -- ENVI rasters: a text header beside a file of bare samples.
 *
 * Written from the header description in the ENVI documentation ("ENVI Header
 * Files"), and checked against files GDAL writes.  The header is the word
 * ENVI and then `key = value` lines, where a value in braces may run over as
 * many lines as it likes; hyperspectral headers run to hundreds of kilobytes
 * of wavelengths that way.  This reads the keys that place a sample and
 * steps over the rest.
 */
#include "data/flat.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util/util.h"

#define HEADER_MAX (8u << 20)

typedef struct { const char *s; size_t n; } span;

enum { SAMPLES, LINES, BANDS, OFFSET, TYPE, INTERLEAVE, ORDER, IGNORED,
       MAPINFO, SYSTEM, NAMES, GAINS, OFFSETS, FILETYPE, PACKED, MAJOR, MINOR,
       NKEYS };

static const char *const KEY[NKEYS] = {
    "samples", "lines", "bands", "header offset", "data type", "interleave",
    "byte order", "data ignore value", "map info", "coordinate system string",
    "band names", "data gain values", "data offset values", "file type",
    "file compression", "major frame offsets", "minor frame offsets"
};

int gty_envi_looks_like(const void *head, size_t n)
{
    const char *p = head;

    return n >= 5 && memcmp(p, "ENVI", 4) == 0 &&
           (p[4] == '\n' || p[4] == '\r' || p[4] == ' ' || p[4] == '\t');
}

static span trimmed(const char *s, const char *e)
{
    span v;

    while (s < e && strchr(" \t\r\n", *s)) s++;
    while (e > s && strchr(" \t\r\n", e[-1])) e--;
    v.s = s;
    v.n = (size_t)(e - s);
    return v;
}

static void parse(const char *p, span v[NKEYS])
{
    memset(v, 0, NKEYS * sizeof *v);
    while (*p) {
        const char *eol = p + strcspn(p, "\r\n"), *eq, *s, *e;
        span        key;
        int         i;

        eq = memchr(p, '=', (size_t)(eol - p));
        if (!eq || *p == ';') {
            p = eol + strspn(eol, "\r\n");
            continue;
        }
        key = trimmed(p, eq);
        s = eq + 1 + strspn(eq + 1, " \t");
        if (*s == '{') {
            s++;
            e = s + strcspn(s, "}");
            p = *e ? e + 1 : e;
        } else {
            e = p = eol;
        }
        for (i = 0; i < NKEYS; i++)
            if (gty_flat_is(key.s, key.n, KEY[i])) v[i] = trimmed(s, e);
    }
}

/* The next item of a braced list, and whether there was one. */
static int item(span *list, span *out)
{
    const char *c;

    if (!list->n) return 0;
    c = memchr(list->s, ',', list->n);
    if (!c) c = list->s + list->n;
    *out = trimmed(list->s, c);
    list->n -= (size_t)(c - list->s);
    list->s = c;
    if (list->n) { list->s++; list->n--; }
    return 1;
}

static int64_t whole(span v, int64_t dflt)
{
    double d;

    if (!v.n) return dflt;
    if (gty_flat_num(v.s, v.n, &d) != 0 || !(fabs(d) < 1e15)) return -1;
    return (int64_t)d;
}

/* map info = {UTM, 1.000, 1.000, 500000.0, 4100000.0, 30.0, 30.0, 11, North,
 *             WGS-84, units=Meters}
 *
 * A tie point, a pixel size and a system.  The tie point's pixel is counted
 * from one and 1.0 is the *outer corner* of the first pixel, so its center is
 * 1.5; taking 1.0 for the center puts every survey half a pixel off. */
static void map_info(gty_raster *r, span list)
{
    span   it, name = { 0 }, datum = { 0 }, more[3] = { { 0 } };
    double v[6], rot = 0.0, c, s;
    int    i, k = 0, zone = 0, code, utm, degrees, meters = 1;

    if (!item(&list, &name)) return;
    for (i = 0; i < 6; i++)
        if (!item(&list, &it) || gty_flat_num(it.s, it.n, &v[i]) != 0 ||
            !isfinite(v[i]))
            return;
    while (item(&list, &it)) {
        if (it.n > 6 && gty_flat_is(it.s, 6, "units="))
            meters = gty_flat_is(it.s + 6, it.n - 6, "meters");
        else if (it.n > 9 && gty_flat_is(it.s, 9, "rotation="))
            gty_flat_num(it.s + 9, it.n - 9, &rot);
        else if (k < 3)
            more[k++] = it;
    }
    if (!(v[4] > 0.0) || !(v[5] > 0.0) || !isfinite(rot)) return;

    /* Counterclockwise in degrees, about the tie point.  The sense agrees with
       GDAL; for pixels that are not square GDAL scales the two off-diagonal
       terms by each other's size, which is not a rotation, and this does
       not. */
    c = rot != 0.0 ? cos(rot * 3.14159265358979323846 / 180.0) : 1.0;
    s = rot != 0.0 ? sin(rot * 3.14159265358979323846 / 180.0) : 0.0;
    r->gt.a[1] = c * v[4];
    r->gt.a[2] = s * v[5];
    r->gt.a[4] = s * v[4];
    r->gt.a[5] = -c * v[5];
    r->gt.a[0] = v[2] - (v[0] - 1.0) * r->gt.a[1] - (v[1] - 1.0) * r->gt.a[2];
    r->gt.a[3] = v[3] - (v[0] - 1.0) * r->gt.a[4] - (v[1] - 1.0) * r->gt.a[5];

    utm     = gty_flat_is(name.s, name.n, "utm");
    degrees = name.n >= 10 && gty_flat_is(name.s, 10, "geographic");
    datum   = more[utm ? 2 : 0];
    if (utm) {
        zone = (int)whole(more[0], 0);
        if (zone < 1 || zone > 60) return;
        if (gty_flat_is(more[1].s, more[1].n, "south")) zone = -zone;
    }
    code = degrees || (utm && meters) ? gty_flat_epsg(zone, datum.s, datum.n)
                                      : 0;

    /* The coordinate system string says it in full, has already been read,
       and is believed over this. */
    if (r->crs[0]) return;
    if (code)
        snprintf(r->crs, sizeof r->crs, "EPSG:%d", code);
    else if (!gty_flat_is(name.s, name.n, "arbitrary"))
        snprintf(r->crs, sizeof r->crs, "%.*s%s%.*s",
                 (int)GTY_MIN(name.n, 30), name.s, datum.n ? " / " : "",
                 (int)GTY_MIN(datum.n, 28), datum.n ? datum.s : "");
}

/* The file of samples: the header's name without .hdr, or with one of the
   extensions people give it. */
static gty_file *find_data(const char *hdr, char *out, size_t outsz)
{
    static const char *const EXT[] = { "", ".dat", ".img", ".bsq", ".bil",
                                       ".bip", ".raw", ".bin", ".envi" };
    int i;

    for (i = 0; i < GTY_COUNT(EXT); i++) {
        gty_file *f;

        gty_flat_ext(hdr, EXT[i], out, outsz);
        if (strcmp(out, hdr) == 0) continue;
        f = gty_file_open_read(out);
        if (f) return f;
    }
    gty_flat_ext(hdr, "", out, outsz);
    return NULL;
}

gty_raster *gty_envi_open(const char *hdr, const char *data,
                          char *err, int errsz)
{
    static const struct { int code; gty_cell cell; } TYPES[] = {
        { 1, GTY_CELL_U8 },   { 2, GTY_CELL_I16 },  { 3, GTY_CELL_I32 },
        { 4, GTY_CELL_F32 },  { 5, GTY_CELL_F64 },  { 12, GTY_CELL_U16 },
        { 13, GTY_CELL_U32 }, { 14, GTY_CELL_I64 }, { 15, GTY_CELL_U64 }
    };
    static const char *const IL[3] = { "bsq", "bil", "bip" };
    static const char *const LAID[3] = { "band sequential",
        "band interleaved by line", "band interleaved by pixel" };
    char       *text = gty_flat_head(hdr, HEADER_MAX, err, errsz), found[1024];
    span        v[NKEYS], list, it;
    gty_flat    g = { 0 };
    gty_raster *r = NULL;
    gty_file   *f;
    int64_t     w, h, nb, type;
    int         i, il;

    if (!text) return NULL;
    parse(text, v);
    w    = whole(v[SAMPLES], 0);
    h    = whole(v[LINES], 0);
    nb   = whole(v[BANDS], 1);
    type = whole(v[TYPE], 0);
    g.off        = whole(v[OFFSET], 0);
    g.big_endian = whole(v[ORDER], 0) == 1;

    for (i = 0; i < GTY_COUNT(TYPES) && TYPES[i].code != type; i++) {}
    if (i == GTY_COUNT(TYPES)) {
        snprintf(err, (size_t)errsz, type == 6 || type == 9
                 ? "%s: ENVI data type %lld is complex numbers, and one value "
                   "is drawn here -- gdal_translate "
                   "DERIVED_SUBDATASET:AMPLITUDE:FILE out.tif takes the "
                   "magnitude"
                 : "%s: ENVI data type %lld is not one of 1, 2, 3, 4, 5, 12, "
                   "13, 14 or 15, so nothing says how wide a sample is",
                 hdr, (long long)type);
        goto done;
    }
    g.cell = TYPES[i].cell;
    for (il = 0; il < 3; il++)
        if (gty_flat_is(v[INTERLEAVE].s, v[INTERLEAVE].n, IL[il])) break;
    if (!v[INTERLEAVE].n && nb == 1) il = 0;
    if (il == 3) {
        snprintf(err, (size_t)errsz, "%s: interleave \"%.*s\" is not bsq, bil "
                 "or bip", hdr, (int)GTY_MIN(v[INTERLEAVE].n, 24),
                 v[INTERLEAVE].n ? v[INTERLEAVE].s : "");
        goto done;
    }
    /* Three ways of saying the samples are not a plain array after all.  Each
       would draw a sheared or meaningless picture rather than fail. */
    if (whole(v[PACKED], 0) != 0) {
        snprintf(err, (size_t)errsz, "%s: the samples are gzip-compressed "
                 "(file compression = 1) -- gdal_translate %s out.tif reads "
                 "them", hdr, data ? data : "FILE");
        goto done;
    }
    for (i = MAJOR; i <= MINOR; i++)
        for (list = v[i]; item(&list, &it); )
            if (whole(it, 0) != 0) {
                snprintf(err, (size_t)errsz, "%s: %s are set, and padding "
                         "between frames is not read", hdr, KEY[i]);
                goto done;
            }
    if (gty_flat_is(v[FILETYPE].s, GTY_MIN(v[FILETYPE].n, 4), "tiff")) {
        snprintf(err, (size_t)errsz, "%s: describes a TIFF -- open the TIFF, "
                 "which needs no header", hdr);
        goto done;
    }
    if (gty_flat_layout(&g, (gty_interleave)il, w, h, nb, hdr, err, errsz) != 0)
        goto done;

    if (data) {
        f = gty_file_open_read(data);
        snprintf(found, sizeof found, "%s", data);
    } else {
        f = find_data(hdr, found, sizeof found);
    }
    if (!f) {
        snprintf(err, (size_t)errsz, "%s: this is only the header -- the "
                 "samples are a separate file, and there is no %s, with or "
                 "without .dat, .img, .bsq, .bil, .bip, .raw, .bin or .envi",
                 hdr, gty_path_basename(found));
        goto done;
    }
    r = gty_flat_raster(data ? data : hdr, found, f, NULL, &g, w, h, (int)nb,
                        err, errsz);
    if (!r) goto done;
    gty_raster_beside(r, data ? hdr : found);

    if (v[IGNORED].n &&
        gty_flat_num(v[IGNORED].s, v[IGNORED].n, &r->nodata) == 0)
        r->has_nodata = 1;
    for (list = v[NAMES], i = 0; i < r->nbands && item(&list, &it); i++)
        gty_flat_name_band(r, i, it.s, it.n);
    {
        span gain = v[GAINS], off = v[OFFSETS], a, b;

        for (i = 0; i < r->nbands; i++) {
            double k = 1.0, o = 0.0;
            int    any = 0;

            if (item(&gain, &a)) any |= gty_flat_num(a.s, a.n, &k) == 0;
            if (item(&off, &b))  any |= gty_flat_num(b.s, b.n, &o) == 0;
            if (!any) break;
            gty_flat_scale_band(r, i, k, o);
        }
    }
    if (v[SYSTEM].n) {
        char *wkt = gty_xmalloc(v[SYSTEM].n + 1);

        memcpy(wkt, v[SYSTEM].s, v[SYSTEM].n);
        wkt[v[SYSTEM].n] = 0;
        gty_flat_wkt(r, wkt);
        free(wkt);
    }
    map_info(r, v[MAPINFO]);
    snprintf(r->detail, sizeof r->detail, "ENVI, %s%s", LAID[il],
             g.big_endian && gty_cell_size(g.cell) > 1 ? ", big-endian" : "");

done:
    free(text);
    return r;
}
