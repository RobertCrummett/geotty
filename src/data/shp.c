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

#include "data/vecbuild.h"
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
    char   type;
} dbf_field;

/* A Census table has fifty columns and a Natural Earth one a hundred and
   seventy; what is past this is counted. */
#define MOST_SAID 256

/* What the letters above ASCII are.  EITHER is a table that does not say, and
   then each value is UTF-8 if it is well formed and Windows-1252 if it is not:
   accented Latin-1 is almost never sound UTF-8 by accident. */
enum { EITHER, UTF8, CP1252, UNKNOWN };

typedef struct {
    uint8_t   *raw;
    int64_t    size;
    int32_t    nrec;
    int        hlen, rlen;
    dbf_field  f[GTY_VEC_MAXFIELDS];
    int        nf;          /* numeric fields only */
    dbf_field  w[MOST_SAID];
    int        nw;          /* the rest: words, dates, logicals, and the
                               numbers there was no room for */
    int        enc;
    char       enc_said[80];
    char       unread[300]; /* fields whose contents are in another file */
    /* The table is shorter than its own header says.  Every field of every
       record past the cut reads as no value, which is right -- the value is
       not there -- and says nothing at all, which is not: the survey draws
       over a narrower range because half its line numbers went missing, and
       the range is the last thing a reader would distrust.  Measured on a
       twelve-line flight: the table cut in half left :info word for word
       identical and moved the range from [10010, 10120] to [10010, 10050]. */
    int        truncated;
} dbf;

/* `full` is that the value fills its field.  Only then can the last letter of
   it have been cut in the middle; a lone accent at the end of a shorter one is
   Latin-1, and French is full of them. */
static int is_utf8(const uint8_t *s, size_t n, int full)
{
    size_t i = 0, k, need;

    while (i < n) {
        need = s[i] < 0x80 ? 1 : s[i] >= 0xc2 && s[i] <= 0xdf ? 2
             : (s[i] & 0xf0) == 0xe0 ? 3 : s[i] >= 0xf0 && s[i] <= 0xf4 ? 4 : 0;
        if (!need) return 0;
        for (k = 1; k < need && i + k < n; k++)
            if ((s[i + k] & 0xc0) != 0x80) return 0;
        if (i + need > n && !full) return 0;
        i += need;
    }
    return 1;
}

/* The table's bytes as the UTF-8 everything here is shown in. */
static void to_utf8(int enc, const uint8_t *s, size_t n, int full,
                    char *out, size_t outsz)
{
    /* Windows-1252 where it is not Latin-1, from Microsoft's table. */
    static const uint16_t HIGH[32] = {
        0x20ac, 0, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6,
        0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017d, 0, 0, 0x2018, 0x2019,
        0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x02dc, 0x2122, 0x0161,
        0x203a, 0x0153, 0, 0x017e, 0x0178
    };
    size_t i, k = 0;

    if (enc != CP1252 && enc != UNKNOWN && is_utf8(s, n, full)) {
        /* Less the letter the field was too short for. */
        for (i = n; i > 0 && n - i < 3 && (s[i - 1] & 0xc0) == 0x80; i--) { }
        if (i > 0 && s[i - 1] >= 0xc0 &&
            n - i + 1 < (size_t)(s[i - 1] >= 0xf0 ? 4 : s[i - 1] >= 0xe0 ? 3 : 2))
            n = i - 1;
        gty_utf8_copy(out, outsz, (const char *)s, n);
        return;
    }
    for (i = 0; i < n && k + 4 < outsz; i++) {
        unsigned c = s[i];

        if (c >= 0x80 && enc == UNKNOWN) c = '?';
        else if (c >= 0x80 && c < 0xa0) c = HIGH[c - 0x80] ? HIGH[c - 0x80] : '?';
        if (c < 0x80) out[k++] = (char)c;
        else if (c < 0x800) {
            out[k++] = (char)(0xc0 | (c >> 6));
            out[k++] = (char)(0x80 | (c & 63));
        } else {
            out[k++] = (char)(0xe0 | (c >> 12));
            out[k++] = (char)(0x80 | ((c >> 6) & 63));
            out[k++] = (char)(0x80 | (c & 63));
        }
    }
    out[k] = 0;
}

/* The .cpg beside the table, which is one word and wins; then the byte of the
   header that names a code page, by dBASE's numbering. */
static void dbf_encoding(const char *path, dbf *d)
{
    int64_t  len = 0;
    uint8_t *cpg = slurp_beside(path, ".cpg", &len);
    char     word[40] = "", key[40];
    size_t   i, k = 0;
    int      id = d->raw[29];

    if (cpg) {
        gty_text_clean(word, sizeof word, (char *)cpg, (size_t)GTY_MIN(len, 200));
        free(cpg);
    }
    /* "ISO-8859-1", "ISO 88591", "ANSI 1252", "UTF-8", "65001". */
    for (i = 0; word[i]; i++) {
        char c = word[i];

        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) key[k++] = c;
    }
    key[k] = 0;
    if (key[0]) {
        d->enc = strcmp(key, "UTF8") == 0 || strcmp(key, "65001") == 0 ? UTF8
               : strstr(key, "1252") || strcmp(key, "ISO88591") == 0 ||
                 strcmp(key, "88591") == 0 || strcmp(key, "LATIN1") == 0 ||
                 strcmp(key, "ISO885915") == 0 ? CP1252
               : strcmp(key, "ASCII") == 0 || strcmp(key, "USASCII") == 0
                 ? EITHER : UNKNOWN;
        snprintf(d->enc_said, sizeof d->enc_said, "%s, from the .cpg%s", word,
                 d->enc == UNKNOWN ? "; letters above ASCII shown as ?" : "");
    } else if (id == 0x03 || id == 0x57 || id == 0x58 || id == 0x59) {
        d->enc = CP1252;
        snprintf(d->enc_said, sizeof d->enc_said,
                 "Windows-1252, from the .dbf header");
    } else if (id) {
        d->enc = UNKNOWN;
        snprintf(d->enc_said, sizeof d->enc_said, "code page 0x%02x of the "
                 ".dbf header; letters above ASCII shown as ?", id);
    } else {
        d->enc = EITHER;
        snprintf(d->enc_said, sizeof d->enc_said,
                 "not given; read as UTF-8, or Windows-1252 where it is not");
    }
}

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
    dbf_encoding(path, d);

    for (p = 32; p + 32 <= d->hlen && d->raw[p] != 0x0d; p += 32) {
        const uint8_t *fd = d->raw + p;
        int   type = fd[11], len = fd[16], k;
        char  nm[12], shown[GTY_VEC_NAMELEN];
        dbf_field *to = NULL;

        memcpy(nm, fd, 11);
        nm[11] = 0;
        for (k = 10; k >= 0 && (nm[k] == ' ' || nm[k] == 0); k--) nm[k] = 0;

        /* A .dbf field name is eleven bytes and the spec says ASCII, but
           nothing enforces that and this is where a name from a file becomes
           a name on the screen. */
        to_utf8(d->enc, (const uint8_t *)nm, strlen(nm), strlen(nm) >= 10,
                shown, sizeof shown);
        if ((type == 'N' || type == 'F') && d->nf < GTY_VEC_MAXFIELDS)
            to = &d->f[d->nf++];
        else if (strchr("CNFDL", type) && type) {
            if (d->nw < MOST_SAID) to = &d->w[d->nw];
            d->nw++;
        } else {
            gty_text_list(d->unread, sizeof d->unread, shown);
        }
        if (to) {
            memcpy(to->name, shown, sizeof shown);
            to->off = off;
            to->len = len;
            to->type = (char)type;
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

/* What the other columns of a record say.  Returns 0 when it is nothing: a
   blank field, a logical nobody answered, a row the table does not hold. */
static int dbf_words(const dbf *d, int32_t rec, const dbf_field *f,
                     char *out, size_t outsz)
{
    int64_t        at = (int64_t)d->hlen + (int64_t)rec * d->rlen + f->off;
    size_t         n = (size_t)f->len;
    const uint8_t *p;

    if (rec < 0 || rec >= d->nrec || at + (int64_t)n > d->size) return 0;
    p = d->raw + at;
    if (memchr(p, 0, n)) n = strlen((const char *)p);
    while (n > 0 && p[n - 1] <= ' ') n--;
    while (n > 0 && *p <= ' ') { p++; n--; }
    if (n == 0 || *p == '?' || (f->type != 'C' && *p == '*')) return 0;
    if (f->type == 'D' && n == 8) {
        if (memcmp(p, "00000000", 8) == 0) return 0;
        snprintf(out, outsz, "%.4s-%.2s-%.2s", p, p + 4, p + 6);
    } else {
        char s[300];

        to_utf8(d->enc, p, n, n == (size_t)f->len, s, sizeof s);
        gty_text_clean(out, outsz, s, strlen(s));
    }
    return out[0] != 0;
}

static void dbf_describe(const dbf *d, gty_meta **m)
{
    char list[900] = "";
    int  i;

    if (d->raw[2])
        gty_meta_addf(m, "table last updated", "%04d-%02d-%02d",
                      1900 + d->raw[1], d->raw[2], d->raw[3]);
    for (i = 0; i < d->nw && i < MOST_SAID; i++)
        if (d->w[i].type != 'N' && d->w[i].type != 'F')
            gty_text_list(list, sizeof list, d->w[i].name);
    gty_meta_add(m, "text fields", list);
    if (list[0]) gty_meta_add(m, "text encoding", d->enc_said);
    for (list[0] = 0, i = 0; i < d->nw && i < MOST_SAID; i++)
        if (d->w[i].type == 'N' || d->w[i].type == 'F')
            gty_text_list(list, sizeof list, d->w[i].name);
    gty_meta_add(m, "numbers past the first 48 fields", list);
    if (d->nw > MOST_SAID)
        gty_meta_addf(m, "fields not read", "%d more", d->nw - MOST_SAID);
    gty_meta_add(m, "fields kept in another file and not read", d->unread);
}

/* -------------------------------------------------------------- the prj */

static void read_prj(const char *path, gty_vector *v)
{
    int64_t  len = 0;
    uint8_t *wkt = slurp_beside(path, ".prj", &len);
    char    *q, *e;

    if (!wkt) return;
    /* The code that hangs off the system itself, and not one of its parts or
       of a vertical system beside it; else its name; and the parameters,
       which are what place a reading, since a .prj written by ESRI has no
       code at all. */
    v->has_proj = gty_proj_from_wkt_horizontal(&v->proj, (const char *)wkt,
                                               v->crs, (int)sizeof v->crs) == 0;
    /* A kind of system it does not know still has a name worth showing. */
    if (!v->crs[0] && (q = strchr((char *)wkt, '"')) != NULL &&
        (e = strchr(q + 1, '"')) != NULL && e - q - 1 < (int)sizeof v->crs)
        snprintf(v->crs, sizeof v->crs, "%.*s", (int)(e - q - 1), q + 1);
    /* All of it, when a name is as much as could be made of it. */
    if (!v->has_proj)
        gty_meta_addn(&v->meta, "prj", (const char *)wkt, (size_t)len);
    free(wkt);
}

/* What the header says that a drawing does not: whether these are outlines or
   lines, and the heights and measures that are in the file and not read. */
static void describe(const uint8_t *h, gty_meta **m)
{
    static const char *const KIND[] = { "Point", 0, "PolyLine", 0, "Polygon",
                                        0, 0, "MultiPoint" };
    int32_t type = le32(h + 32);
    int     base = type % 10;

    if (type < 1 || type > 28 || base < 1 || base > 8 || !KIND[base - 1])
        return;
    gty_meta_addf(m, "shape type", "%s%s", KIND[base - 1],
                  type > 20 ? "M" : type > 10 ? "Z" : "");
    if (type > 10 && type < 20 && (led(h + 68) != 0.0 || led(h + 76) != 0.0))
        gty_meta_addf(m, "Z", "%.10g to %.10g, not drawn", led(h + 68),
                      led(h + 76));
    /* Below -1e38 is the specification's "no data", and is what a writer with
       no measures puts here. */
    if (type > 10 && led(h + 84) > -1e38 &&
        (led(h + 84) != 0.0 || led(h + 92) != 0.0))
        gty_meta_addf(m, "M", "%.10g to %.10g, not drawn", led(h + 84),
                      led(h + 92));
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
        int64_t start = pi, feat = nfeat;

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
        if (nfeat > feat) {
            int pass;

            for (pass = 0; pass < 2; pass++)
                for (i = 0; i < d.nw && i < MOST_SAID; i++) {
                    char    s[300];
                    int64_t k;

                    if (gty_text_is_name(d.w[i].name) != !pass ||
                        !dbf_words(&d, rec, &d.w[i], s, sizeof s)) continue;
                    for (k = feat; k < nfeat; k++)
                        gty_vector_say(v, k, d.w[i].name, s);
                }
        }
        at = body + 2 * (int64_t)clen;
    }
    if (nfeat > 0) v->nfeat = nfeat;

    describe(buf, &v->meta);
    if (d.raw) dbf_describe(&d, &v->meta);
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
                     "shapefile, %lld point%s in %lld %s%s, %d field%s "
                     "-- truncated, %lld of %lld bytes",
                     (long long)npts, npts == 1 ? "" : "s",
                     (long long)v->nfeat, paths ? "line" : "shape",
                     v->nfeat == 1 ? "" : "s",
                     d.nf, d.nf == 1 ? "" : "s",
                     (long long)size, (long long)said);
        else if (d.truncated)
            snprintf(v->detail, sizeof v->detail,
                     "shapefile, %lld point%s in %lld %s%s, %d field%s "
                     "-- the .dbf table is short",
                     (long long)npts, npts == 1 ? "" : "s",
                     (long long)v->nfeat, paths ? "line" : "shape",
                     v->nfeat == 1 ? "" : "s",
                     d.nf, d.nf == 1 ? "" : "s");
        else
            snprintf(v->detail, sizeof v->detail,
                     "shapefile, %lld point%s in %lld %s%s, %d field%s",
                     (long long)npts, npts == 1 ? "" : "s",
                     (long long)v->nfeat, paths ? "line" : "shape",
                     v->nfeat == 1 ? "" : "s",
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
        if (r && name_beside(path, ".cpg", name, sizeof name))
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
