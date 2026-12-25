/* flat.c -- the one reader behind every format that is a plain array.  See
 * flat.h for what that means and which formats are.
 *
 * There is no pyramid, because none of these formats has anywhere to keep
 * one.  A view zoomed out is drawn from full resolution, as it is for an ERS
 * grid or a GeoTIFF without overviews, and for the reason given there: a
 * pyramid built on the fly would read the whole file before the first frame.
 */
#include "data/flat.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "geo/proj.h"
#include "util/log.h"
#include "util/util.h"

#define OUT_TILE  256
#define MAX_BANDS 65536
#define NAME_LEN  48

/* A row of a tile is read in one piece while its samples are this close
   together, and one at a time beyond it.  The case it bounds is a pixel-
   interleaved file of thousands of bands, where the piece would be mostly
   other bands. */
#define GATHER 4096

/* What a text grid may be.  The same bound delimited text has, and for the
   same reason: it is parsed whole. */
#define TEXT_MAX (512ll * 1024 * 1024)

typedef struct {
    gty_file *f;
    float    *mem;
    gty_flat  g;
    int       size, swap;
    int       band;
    double    blank_from;
    char    (*name)[NAME_LEN];       /* per band, once one is named  */
    double  (*scale)[2];             /* per band, once one is scaled */
} flat_impl;

static const struct { const char *name; int size; } CELL[] = {
    { "uint8", 1 },  { "int8", 1 },   { "uint16", 2 },  { "int16", 2 },
    { "uint32", 4 }, { "int32", 4 },  { "uint64", 8 },  { "int64", 8 },
    { "float32", 4 }, { "float64", 8 }
};

int gty_cell_size(gty_cell c) { return CELL[c].size; }

/* ----------------------------------------------------------------- samples */

static double decode(gty_cell cell, const uint8_t *p)
{
    switch (cell) {
    case GTY_CELL_U8:  return p[0];
    case GTY_CELL_I8:  return *(const int8_t *)p;
    case GTY_CELL_U16: { uint16_t v; memcpy(&v, p, 2); return v; }
    case GTY_CELL_I16: { int16_t  v; memcpy(&v, p, 2); return v; }
    case GTY_CELL_U32: { uint32_t v; memcpy(&v, p, 4); return v; }
    case GTY_CELL_I32: { int32_t  v; memcpy(&v, p, 4); return v; }
    case GTY_CELL_U64: { uint64_t v; memcpy(&v, p, 8); return (double)v; }
    case GTY_CELL_I64: { int64_t  v; memcpy(&v, p, 8); return (double)v; }
    case GTY_CELL_F32: { float    v; memcpy(&v, p, 4); return v; }
    default:           { double   v; memcpy(&v, p, 8); return v; }
    }
}

static float sample(const gty_raster *r, const flat_impl *im, const uint8_t *p)
{
    uint8_t b[8] = { 0 };
    double  v;
    int     k;

    if (im->swap) {
        for (k = 0; k < im->size; k++) b[k] = p[im->size - 1 - k];
        p = b;
    }
    v = decode(im->g.cell, p);
    if (v >= im->blank_from) return (float)NAN;
    if (r->scaled) {
        /* Nodata is written in stored units, so it is asked first; see
           gty_raster_is_nodata for why the question is asked in float. */
        if (r->has_nodata && (float)v == (float)r->nodata) return (float)NAN;
        v = v * r->scale + r->offset;
    }
    return (float)v;
}

static int fetch(const flat_impl *im, void *dst, size_t n, int64_t at)
{
    if (im->mem) {
        memcpy(dst, (const uint8_t *)im->mem + at, n);
        return 0;
    }
    return gty_file_pread(im->f, dst, n, (uint64_t)at);
}

static int flat_read_tile(gty_raster *r, int level, int64_t tx, int64_t ty,
                          float *dst)
{
    const flat_impl *im = r->impl;
    const gty_flat  *g = &im->g;
    int64_t  x0 = tx * r->tile_w, y0 = ty * r->tile_h;
    int64_t  w = GTY_MIN(r->width - x0, r->tile_w);
    int64_t  h = GTY_MIN(r->height - y0, r->tile_h);
    int64_t  i, y, n = (int64_t)r->tile_w * r->tile_h;
    int      whole = g->col <= GATHER, bad = 0;
    uint8_t *raw;

    for (i = 0; i < n; i++) dst[i] = (float)NAN;
    if (level != 0) return -1;
    if (w <= 0 || h <= 0) return 0;

    raw = malloc(whole ? (size_t)((w - 1) * g->col + im->size) : 8);
    if (!raw) return -1;
    for (y = 0; y < h && !bad; y++) {
        int64_t at = g->off + im->band * g->band + (y0 + y) * g->row +
                     x0 * g->col;

        if (whole)
            bad = fetch(im, raw, (size_t)((w - 1) * g->col + im->size), at);
        for (i = 0; i < w && !bad; i++) {
            if (!whole) bad = fetch(im, raw, (size_t)im->size, at + i * g->col);
            if (!bad)
                dst[y * r->tile_w + i] =
                    sample(r, im, whole ? raw + i * g->col : raw);
        }
    }
    free(raw);
    return bad ? -1 : 0;
}

static void flat_close(gty_raster *r)
{
    flat_impl *im = r->impl;

    gty_file_close(im->f);
    free(im->mem);
    free(im->name);
    free(im->scale);
    free(im);
    free(r);
}

static int flat_select_band(gty_raster *r, int band)
{
    flat_impl *im = r->impl;

    if (band < 0 || band >= r->nbands) return -1;
    im->band = band;
    if (im->scale) {
        r->scale  = im->scale[band][0];
        r->offset = im->scale[band][1];
        r->scaled = r->scale != 1.0 || r->offset != 0.0;
    }
    return 0;
}

static const char *flat_band_name(const gty_raster *r, int band)
{
    const flat_impl *im = r->impl;

    return im->name ? im->name[band] : NULL;
}

static const gty_raster_ops FLAT_OPS = { flat_read_tile, flat_close,
                                         flat_select_band, flat_band_name };

/* ------------------------------------------------------------------ layout */

int gty_flat_layout(gty_flat *g, gty_interleave il, int64_t w, int64_t h,
                    int64_t nb, const char *path, char *err, int errsz)
{
    int64_t size = gty_cell_size(g->cell);

    /* Two thousand million a side keeps every product but one below 2^63
       without asking again: a row of every band is at most 2^50. */
    if (w < 1 || h < 1 || w > INT32_MAX || h > INT32_MAX) {
        snprintf(err, (size_t)errsz, "%s: the header gives no usable size -- "
                 "%lld columns by %lld rows", path, (long long)w, (long long)h);
        return -1;
    }
    if (nb < 1 || nb > MAX_BANDS) {
        snprintf(err, (size_t)errsz, "%s: the header says %lld bands, which "
                 "is outside 1..%d", path, (long long)nb, MAX_BANDS);
        return -1;
    }
    if (w > INT64_MAX / 16 / size / h / nb) {
        snprintf(err, (size_t)errsz, "%s: %lldx%lld in %lld bands is more "
                 "data than can be addressed -- the header is wrong", path,
                 (long long)w, (long long)h, (long long)nb);
        return -1;
    }
    g->col  = il == GTY_BIP ? size * nb : size;
    g->row  = il == GTY_BSQ ? size * w : size * w * nb;
    g->band = il == GTY_BSQ ? size * w * h : il == GTY_BIL ? size * w : size;
    return 0;
}

/* The bytes an array touches, first to last.  Padding comes from the header
   and is as untrustworthy as anything else in it, so each term is bounded
   before it is added: four of at most an eighth of the range cannot wrap. */
static int extent_of(const gty_flat *g, int64_t w, int64_t h, int nb,
                     int64_t *lo, int64_t *hi)
{
    const int64_t n[3] = { w - 1, h - 1, nb - 1 };
    const int64_t s[3] = { g->col, g->row, g->band };
    int i;

    if (g->off < 0 || g->off > INT64_MAX / 8) return -1;
    *lo = *hi = g->off;
    for (i = 0; i < 3; i++) {
        int64_t mag = s[i] < 0 ? -s[i] : s[i];

        if (n[i] > 0 && mag > INT64_MAX / 8 / n[i]) return -1;
        *(s[i] < 0 ? lo : hi) += n[i] * s[i];
    }
    *hi += gty_cell_size(g->cell);
    return *lo < 0 ? -1 : 0;
}

gty_raster *gty_flat_raster(const char *path, const char *data, gty_file *f,
                            float *mem, const gty_flat *g, int64_t w,
                            int64_t h, int nb, char *err, int errsz)
{
    const uint16_t one = 1;
    const int      little = *(const uint8_t *)&one;
    gty_raster *r;
    flat_impl  *im;
    int64_t     lo, hi, have;

    have = mem ? w * h * (int64_t)sizeof *mem : gty_file_size(f);
    if (extent_of(g, w, h, nb, &lo, &hi) != 0) {
        snprintf(err, (size_t)errsz, "%s: the header places samples where no "
                 "file has any -- its offset or row length is wrong", path);
        goto fail;
    }
    /* A header survives a cut-off copy and every read past the end would be
       drawn as nodata, so a short file would show as a survey with a hole in
       it.  Refused instead, as everywhere else here. */
    if (hi > have) {
        char wants[32], has[32], missing[32];

        gty_human_bytes(wants, sizeof wants, (double)hi);
        gty_human_bytes(has, sizeof has, (double)have);
        gty_human_bytes(missing, sizeof missing, (double)(hi - have));
        snprintf(err, (size_t)errsz,
                 "%s: truncated -- %lldx%lld %s in %d band%s needs %s and %s "
                 "has %s, so %s never arrived (or the header is not this "
                 "file's)", path, (long long)w, (long long)h,
                 CELL[g->cell].name, nb, nb == 1 ? "" : "s", wants,
                 gty_path_basename(data), has, missing);
        goto fail;
    }

    r  = gty_xcalloc(1, sizeof *r);
    im = gty_xcalloc(1, sizeof *im);
    im->f          = f;
    im->mem        = mem;
    im->g          = *g;
    im->size       = gty_cell_size(g->cell);
    im->swap       = f && im->size > 1 && g->big_endian == little;
    im->blank_from = INFINITY;

    r->width  = w;
    r->height = h;
    r->tile_w = OUT_TILE;
    r->tile_h = OUT_TILE;
    r->nbands = nb;
    r->dt     = g->cell == GTY_CELL_F64 ? GTY_DT_F64 : GTY_DT_F32;
    snprintf(r->dtname, sizeof r->dtname, "%s", CELL[g->cell].name);
    gty_raster_derive_levels(r, 1);
    gty_gt_identity(&r->gt);
    gty_utf8_copy_str(r->name, sizeof r->name, gty_path_basename(path));
    snprintf(r->path, sizeof r->path, "%s", path);
    r->ops  = &FLAT_OPS;
    r->impl = im;
    gty_log("flat: %s in %s, %lldx%lld %s, %d bands, offset %lld, strides "
            "%lld %lld %lld%s", path, data, (long long)w, (long long)h,
            r->dtname, nb, (long long)g->off, (long long)g->col,
            (long long)g->row, (long long)g->band, im->swap ? ", swapped" : "");
    return r;

fail:
    gty_file_close(f);
    free(mem);
    return NULL;
}

void gty_flat_name_band(gty_raster *r, int band, const char *s, size_t n)
{
    flat_impl *im = r->impl;

    if (band < 0 || band >= r->nbands) return;
    if (!im->name) im->name = gty_xcalloc((size_t)r->nbands, NAME_LEN);
    gty_utf8_copy(im->name[band], NAME_LEN, s, n);
}

void gty_flat_scale_band(gty_raster *r, int band, double scale, double offset)
{
    flat_impl *im = r->impl;
    int        i;

    /* A scale of nothing would draw the whole band as one value. */
    if (band < 0 || band >= r->nbands || !isfinite(scale) || scale == 0.0 ||
        !isfinite(offset))
        return;
    if (!im->scale) {
        im->scale = gty_xcalloc((size_t)r->nbands, sizeof *im->scale);
        for (i = 0; i < r->nbands; i++) im->scale[i][0] = 1.0;
    }
    im->scale[band][0] = scale;
    im->scale[band][1] = offset;
    if (band == im->band) flat_select_band(r, band);
}

void gty_flat_blank_from(gty_raster *r, double v)
{
    ((flat_impl *)r->impl)->blank_from = v;
}

/* -------------------------------------------------------------------- text */

int gty_flat_is(const char *s, size_t n, const char *word)
{
    size_t i;

    for (i = 0; i < n && word[i]; i++)
        if (tolower((unsigned char)s[i]) != tolower((unsigned char)word[i]))
            return 0;
    return i == n && !word[i];
}

/* A number that is the whole of the span.
 *
 * Up to fifteen digits and a power of ten that a double holds exactly are
 * divided once, which rounds as strtod does and is what almost every number
 * in a grid is: 1.4 s against 5.3 s to open an ASCII grid of 25 million cells.
 * Anything else goes to strtod, with the decimal comma some European exports
 * write turned into a point, and the not-a-number spellings of three C
 * libraries taken for what they mean. */
int gty_flat_num(const char *s, size_t n, double *out)
{
    static const double TEN[] = { 1, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8,
                                  1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15 };
    char    buf[64], *end;
    int64_t m = 0;
    size_t  i;
    int     neg, digits = 0, frac = -1;

    while (n && isspace((unsigned char)*s)) { s++; n--; }
    while (n && isspace((unsigned char)s[n - 1])) n--;
    if (!n || n >= sizeof buf) return -1;

    neg = *s == '-';
    for (i = neg; i < n; i++) {
        if (s[i] >= '0' && s[i] <= '9' && digits < 15) {
            m = m * 10 + (s[i] - '0');
            digits++;
            if (frac >= 0) frac++;
        } else if (s[i] == '.' && frac < 0) {
            frac = 0;
        } else {
            break;
        }
    }
    if (i == n && digits) {
        *out = (double)m / TEN[frac > 0 ? frac : 0];
        if (neg) *out = -*out;
        return 0;
    }

    for (i = 0; i < n; i++) buf[i] = (char)(s[i] == ',' ? '.' : s[i]);
    buf[n] = 0;
    if (strstr(buf, "#QNAN") || strstr(buf, "#IND") ||
        gty_flat_is(s + neg, n - (size_t)neg, "nan")) {
        *out = NAN;
        return 0;
    }
    *out = strtod(buf, &end);
    return end == buf || *end ? -1 : 0;
}

float *gty_flat_read_text(gty_file *f, uint64_t off, int64_t n,
                          const char *path, char *err, int errsz)
{
    enum { CHUNK = 1 << 16 };
    int64_t size = gty_file_size(f), got = 0;
    char   *buf, tok[64];
    size_t  len, i, k = 0;
    float  *v;

    if (size > TEXT_MAX) {
        char has[32];

        gty_human_bytes(has, sizeof has, (double)size);
        snprintf(err, (size_t)errsz, "%s: %s of text is past what this reads "
                 "whole -- gdal_translate -co TILED=YES %s out.tif makes one "
                 "that opens at any size", path, has, path);
        return NULL;
    }
    /* A digit and a space each, bar the last.  Asked before the allocation,
       which is what keeps a header's dimensions from choosing its size. */
    if (size < 0 || off > (uint64_t)size || n > (size - (int64_t)off + 1) / 2) {
        snprintf(err, (size_t)errsz, "%s: truncated -- the header promises "
                 "%lld numbers and there are not enough bytes here to write "
                 "them in", path, (long long)n);
        return NULL;
    }
    v   = malloc((size_t)n * sizeof *v);
    buf = malloc(CHUNK);
    if (!v || !buf) {
        snprintf(err, (size_t)errsz, "%s: out of memory for %lld numbers",
                 path, (long long)n);
        goto fail;
    }
    while (got < n) {
        len = (uint64_t)size - off < CHUNK ? (size_t)((uint64_t)size - off)
                                           : CHUNK;
        if (len && gty_file_pread(f, buf, len, off) != 0) {
            snprintf(err, (size_t)errsz, "%s: could not be read", path);
            goto fail;
        }
        off += len;
        /* The end of the file ends a number as a space does. */
        for (i = 0; got < n && (i < len || (!len && k)); i++) {
            int    c = len ? (unsigned char)buf[i] : ' ';
            double d;

            if (c > ' ') {
                if (k < sizeof tok) tok[k++] = (char)c;
                continue;
            }
            if (!k) continue;
            if (gty_flat_num(tok, k, &d) != 0) {
                snprintf(err, (size_t)errsz, "%s: number %lld of the grid is "
                         "\"%.*s\", which is not one -- the file is damaged",
                         path, (long long)got + 1, (int)GTY_MIN(k, 24), tok);
                goto fail;
            }
            v[got++] = (float)d;
            k = 0;
        }
        if (!len && got < n) {
            snprintf(err, (size_t)errsz, "%s: truncated -- the header "
                     "promises %lld numbers and the file stops after %lld",
                     path, (long long)n, (long long)got);
            goto fail;
        }
    }
    free(buf);
    return v;

fail:
    free(buf);
    free(v);
    return NULL;
}

char *gty_flat_head(const char *path, size_t max, char *err, int errsz)
{
    gty_file *f = gty_file_open_read(path);
    int64_t   size;
    char     *text;

    if (!f) {
        char why[160];

        gty_file_why(path, why, (int)sizeof why);
        snprintf(err, (size_t)errsz, "cannot open %s: %s", path, why);
        return NULL;
    }
    size = gty_file_size(f);
    if (size < 0) size = 0;
    if ((uint64_t)size > max) size = (int64_t)max;
    text = gty_xmalloc((size_t)size + 1);
    if (size && gty_file_pread(f, text, (size_t)size, 0) != 0) {
        snprintf(err, (size_t)errsz, "%s: the header could not be read", path);
        free(text);
        text = NULL;
    } else {
        text[size] = 0;
    }
    gty_file_close(f);
    return text;
}

void gty_flat_ext(const char *path, const char *ext, char *out, size_t outsz)
{
    const char *base = gty_path_basename(path);
    const char *dot = strrchr(base, '.');
    int         n = (int)(dot ? (size_t)(dot - path) : strlen(path));

    snprintf(out, outsz, "%.*s%s", n, path, ext);
}

/* ------------------------------------------------------ coordinate systems */

/* The code of the whole system: the AUTHORITY directly inside the outermost
   bracket.  The last one in the text is not good enough -- a system without a
   code of its own ends in its unit's, and 9001 is the meter. */
static int outer_code(const char *wkt)
{
    int depth = 0, quoted = 0;

    for (; *wkt; wkt++) {
        if (*wkt == '"') quoted = !quoted;
        if (quoted) continue;
        if (*wkt == '[' || *wkt == '(') depth++;
        if (*wkt == ']' || *wkt == ')') depth--;
        if (depth == 1 && strncmp(wkt, "AUTHORITY[\"EPSG\",", 17) == 0) {
            wkt += 17;
            return atoi(*wkt == '"' ? wkt + 1 : wkt);
        }
    }
    return 0;
}

/* The code behind an Esri name.  Esri's WKT carries no codes, and its name for
 * a system -- WGS_1984_UTM_Zone_11N -- is no argument to another program.
 * The UTM and MGA families and plain degrees follow a pattern, so those are
 * translated, and only when the numbers beside the name compute the same
 * ground as the code does. */
static int esri_code(const char *name, size_t n, gty_proj *p)
{
    char     s[48], hemi = 0;
    int      zone = 0, code = 0;
    gty_proj q;

    if (n >= sizeof s) return 0;
    memcpy(s, name, n);
    s[n] = 0;
    if (strncmp(s, "GCS_", 4) == 0)
        code = gty_flat_epsg(0, s + 4, n - 4);
    else if (sscanf(s, "GDA_1994_MGA_Zone_%2d", &zone) == 1)
        code = 28300 + zone;
    else if (sscanf(s, "GDA_2020_MGA_Zone_%2d", &zone) == 1)
        code = 7800 + zone;
    else if (n > 8 && sscanf(s + 8, "_UTM_Zone_%2d%c", &zone, &hemi) == 2 &&
             zone > 0)
        code = gty_flat_epsg(hemi == 'S' ? -zone : zone, s, 8);
    if (!code || gty_proj_from_epsg(&q, code) != 0 || !gty_proj_same(p, &q))
        return 0;
    *p = q;                     /* the same system, with a name to show */
    return code;
}

void gty_flat_wkt(gty_raster *r, const char *wkt)
{
    const char *q = strchr(wkt, '"'), *e = q ? strchr(q + 1, '"') : NULL;
    int         code = outer_code(wkt);

    r->has_proj = gty_proj_from_wkt(&r->proj, wkt) == 0;
    if (code <= 0 && e && r->has_proj)
        code = esri_code(q + 1, (size_t)(e - q - 1), &r->proj);
    if (code > 0)
        snprintf(r->crs, sizeof r->crs, "EPSG:%d", code);
    else if (e)
        gty_utf8_copy(r->crs, sizeof r->crs, q + 1, (size_t)(e - q - 1));
}

int gty_flat_epsg(int zone, const char *datum, size_t n)
{
    char   d[24];
    size_t i, k = 0;
    int    z = abs(zone);

    /* WGS-84, WGS84, WGS_1984, NAD83, NAD_1983, "North America 1983" as ENVI
       has it and North_American_1983 as Esri does. */
    for (i = 0; i < n && k < sizeof d - 1; i++)
        if (isalnum((unsigned char)datum[i]))
            d[k++] = (char)toupper((unsigned char)datum[i]);
    d[k] = 0;
    if (z > 60) return 0;
    if (!strcmp(d, "WGS84") || !strcmp(d, "WGS1984"))
        return !zone ? 4326 : (zone > 0 ? 32600 : 32700) + z;
    if (!strcmp(d, "NAD83") || !strcmp(d, "NAD1983") ||
        !strcmp(d, "NORTHAMERICA1983") || !strcmp(d, "NORTHAMERICAN1983"))
        return !zone ? 4269 : zone > 0 && z <= 23 ? 26900 + z : 0;
    if (!strcmp(d, "NAD27") || !strcmp(d, "NAD1927") ||
        !strcmp(d, "NORTHAMERICA1927") || !strcmp(d, "NORTHAMERICAN1927"))
        return !zone ? 4267 : zone > 0 && z <= 22 ? 26700 + z : 0;
    return 0;
}

/* The .prj beside a grid.  Two unrelated things have that name: WKT, and the
 * older ARC/INFO form of a keyword to a line,
 *
 *     Projection    UTM
 *     Datum         WGS84
 *     Zone          36
 *     Yshift        10000000
 *
 * which GTOPO30 and the CGIAR copy of SRTM are both delivered with.  Of the
 * second only degrees and UTM become a code; the rest is shown by name. */
void gty_flat_prj(gty_raster *r, const char *path)
{
    char        name[1024], junk[64], *text;
    const char *p, *val[5] = { "", "", "", "", "" };
    size_t      len[5] = { 0 };
    static const char *const KEY[5] = { "projection", "datum", "zone",
                                        "yshift", "units" };
    double      zone = 0, shift = 0;
    int         i, code = 0;

    if (strcmp(path, "-") == 0) return;
    gty_flat_ext(path, ".prj", name, sizeof name);
    gty_raster_beside(r, name);
    text = gty_flat_head(name, 1 << 16, junk, sizeof junk);
    if (!text) return;

    if (strchr(text, '[')) {
        gty_flat_wkt(r, text);
        free(text);
        return;
    }
    for (p = text; *p; p += strcspn(p, "\r\n"), p += strspn(p, "\r\n")) {
        const char *k = p + strspn(p, " \t"), *v;
        size_t      kn = strcspn(k, " \t\r\n");

        v = k + kn + strspn(k + kn, " \t");
        for (i = 0; i < 5; i++)
            if (gty_flat_is(k, kn, KEY[i])) {
                val[i] = v;
                len[i] = strcspn(v, " \t\r\n");
            }
    }
    gty_flat_num(val[2], len[2], &zone);
    gty_flat_num(val[3], len[3], &shift);
    if (gty_flat_is(val[0], len[0], "geographic")) {
        if (gty_flat_is(val[4], len[4], "dd") || !len[4])
            code = gty_flat_epsg(0, val[1], len[1]);
    } else if (gty_flat_is(val[0], len[0], "utm") && fabs(zone) >= 1 &&
               fabs(zone) <= 60 &&
               (!len[4] || gty_flat_is(val[4], len[4], "meters"))) {
        code = gty_flat_epsg((int)(shift != 0.0 ? -fabs(zone) : zone),
                             val[1], len[1]);
    }
    if (code)
        snprintf(r->crs, sizeof r->crs, "EPSG:%d", code);
    else if (len[0])
        snprintf(r->crs, sizeof r->crs, "%.*s%s%.*s",
                 (int)GTY_MIN(len[0], 28), val[0], len[1] ? " / " : "",
                 (int)GTY_MIN(len[1], 28), val[1]);
    free(text);
}
