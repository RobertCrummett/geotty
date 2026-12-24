#include "data/ers.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/platform.h"
#include "util/log.h"
#include "util/util.h"

/* The tile the raster model presents.  The file has no tiling of its own --
   it is one flat array -- so this is purely how much of it the cache holds at
   a time. */
#define OUT_TILE 256

/* Bounds on what a header may claim, so a wrong one is refused rather than
   believed.  None of these is a limit anybody will meet: the largest ERS
   header seen in the wild is a few kilobytes and the largest band count is
   the four channels of a radiometric survey. */
enum {
    MAX_HEADER_BYTES = 1 << 20,
    MAX_ENTRIES      = 512,
    MAX_KEY          = 96,
    MAX_VAL          = 160,
    MAX_DEPTH        = 8,
    MAX_BLOCK_NAME   = 40,
    MAX_BAND_NAMES   = 64,
    MAX_BAND_NAME    = 24,
    MAX_BANDS        = 4096
};

static void seterr(char *err, int errsz, const char *fmt, ...)
{
    va_list ap;
    if (!err || errsz <= 0) return;
    va_start(ap, fmt);
    vsnprintf(err, (size_t)errsz, fmt, ap);
    va_end(ap);
}

/* ------------------------------------------------------------ small string */

static int eqi(const char *a, const char *b)
{
    if (!a || !b) return 0;
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    return *a == *b;
}

static char *trim(char *s)
{
    char *e;

    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t')) e--;
    *e = 0;
    return s;
}

/* Values are quoted when they contain spaces and bare when they do not, and
   the same key is written both ways by different writers. */
static char *unquote(char *s)
{
    size_t n = strlen(s);

    if (n >= 2 && s[0] == '"' && s[n - 1] == '"') {
        s[n - 1] = 0;
        return s + 1;
    }
    return s;
}

/* A size in the unit somebody would use for it.
 *
 * Fixed megabytes are what the other readers print, and they are right for
 * the files those readers open.  An ERS grid is often small, and the same
 * sentence in megabytes came out as "needs 0.0 MB and has 0.0 MB, so 0.0 MB
 * never arrived" -- three numbers that between them say nothing at all. */
static int contains(const char *hay, size_t n, const char *needle)
{
    size_t m = strlen(needle), i;

    if (m > n) return 0;
    for (i = 0; i + m <= n; i++)
        if (memcmp(hay + i, needle, m) == 0) return 1;
    return 0;
}

/* ------------------------------------------------------------------ header */

/* The header is a tree of named blocks:
 *
 *     DatasetHeader Begin
 *         RasterInfo Begin
 *             CellInfo Begin
 *                 Xdimension = 80
 *             CellInfo End
 *         RasterInfo End
 *     DatasetHeader End
 *
 * It is flattened here into dotted keys -- RasterInfo.CellInfo.Xdimension --
 * because every question this reader asks of it is a question about one
 * value, and a tree would be a data structure kept alive for no other reason.
 * The outermost block is dropped from the key: it is DatasetHeader in every
 * file, and carrying it would put the same eleven characters in front of
 * every lookup below.
 */
typedef struct {
    char key[MAX_KEY];
    char val[MAX_VAL];
} hentry;

typedef struct {
    hentry e[MAX_ENTRIES];
    int    n;
    int    dropped;                                 /* entries that did not fit */
    char   band[MAX_BAND_NAMES][MAX_BAND_NAME];     /* channel names, in order  */
    int    nbandnames;
} hdr;

static void hdr_add(hdr *h, const char *key, const char *val)
{
    if (h->n >= MAX_ENTRIES) { h->dropped++; return; }
    snprintf(h->e[h->n].key, sizeof h->e[h->n].key, "%s", key);
    snprintf(h->e[h->n].val, sizeof h->e[h->n].val, "%s", val);
    h->n++;
}

/* The first entry with this key.  Repeated blocks -- BandId, one per channel
   -- do produce repeated keys; nothing below looks a repeated one up, because
   the band names are collected in order while parsing instead. */
static const char *hdr_find(const hdr *h, const char *key)
{
    int i;

    for (i = 0; i < h->n; i++)
        if (eqi(h->e[i].key, key)) return h->e[i].val;
    return NULL;
}

static int hdr_has(const hdr *h, const char *key)
{
    return hdr_find(h, key) != NULL;
}

/* An angle, written either as a decimal number or as degrees, minutes and
   seconds joined by colons -- "147:30:15.2".  The sign belongs to the whole
   angle and is written once, on the degrees, so "-27:30:0" is 27.5 degrees
   south rather than minus-27 degrees plus 30 minutes. */
static double dms2dec(const char *s)
{
    double d = 0, m = 0, sec = 0;
    int    neg = 0;

    if (!s) return 0.0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-')      { neg = 1; s++; }
    else if (*s == '+') { s++; }

    if (sscanf(s, "%lf:%lf:%lf", &d, &m, &sec) < 1) return 0.0;
    d = d + m / 60.0 + sec / 3600.0;
    return neg ? -d : d;
}

static double hdr_angle(const hdr *h, const char *key, double dflt)
{
    const char *v = hdr_find(h, key);
    return v ? dms2dec(v) : dflt;
}

static double hdr_num(const hdr *h, const char *key, double dflt)
{
    const char *v = hdr_find(h, key);
    char       *end = NULL;
    double      x;

    if (!v || !*v) return dflt;
    x = strtod(v, &end);
    if (end == v) return dflt;
    return x;
}

static void path_join(char path[MAX_DEPTH][MAX_BLOCK_NAME], int depth,
                      const char *leaf, char *out, size_t outsz)
{
    size_t k = 0;
    int    i;

    out[0] = 0;
    for (i = 0; i < depth && i < MAX_DEPTH; i++) {
        int n;

        if (i == 0 && eqi(path[0], "DatasetHeader")) continue;
        n = snprintf(out + k, outsz - k, "%s%s", k ? "." : "", path[i]);
        if (n < 0 || (size_t)n >= outsz - k) { out[outsz - 1] = 0; return; }
        k += (size_t)n;
    }
    snprintf(out + k, outsz - k, "%s%s", k ? "." : "", leaf);
}

/* Parses in place; `text` is modified. */
static void hdr_parse(hdr *h, char *text)
{
    char path[MAX_DEPTH][MAX_BLOCK_NAME];
    char *p = text;
    int   depth = 0;

    memset(h, 0, sizeof *h);
    memset(path, 0, sizeof path);

    while (*p) {
        char *line = p, *end = p, *eq;

        while (*end && *end != '\n' && *end != '\r') end++;
        p = end;
        while (*p == '\n' || *p == '\r') p++;
        *end = 0;

        line = trim(line);
        if (!*line) continue;

        eq = strchr(line, '=');
        if (!eq) {
            /* "Name Begin" and "Name End" are the only lines here without an
               '=' that mean anything.  The vertex lists inside a RegionInfo
               block are bare numbers and fall through the same test, which is
               why this does not need to know that RegionInfo exists. */
            char *sp = strrchr(line, ' ');
            char *tab = strrchr(line, '\t');
            char *word;

            if (tab && (!sp || tab > sp)) sp = tab;
            if (!sp) continue;
            word = sp + 1;
            *sp = 0;
            if (eqi(word, "Begin")) {
                if (depth < MAX_DEPTH)
                    snprintf(path[depth], MAX_BLOCK_NAME, "%s", trim(line));
                depth++;
            } else if (eqi(word, "End")) {
                if (depth > 0) depth--;
            }
            continue;
        }

        *eq = 0;
        {
            char        full[MAX_KEY];
            const char *leaf = trim(line);
            char       *val  = unquote(trim(eq + 1));

            path_join(path, depth, leaf, full, sizeof full);
            hdr_add(h, full, val);

            /* The channel names, in the order the bands are stored.  Kept
               separately because they are the one thing in the file that
               repeats, and because they are what tells potassium from
               thorium in a survey that stores four grids in one array. */
            if (depth > 0 && depth <= MAX_DEPTH &&
                eqi(path[depth - 1], "BandId") && eqi(leaf, "Value") &&
                h->nbandnames < MAX_BAND_NAMES)
                snprintf(h->band[h->nbandnames++], MAX_BAND_NAME, "%s", val);
        }
    }
}

/* -------------------------------------------------------------- cell types */

enum { CELL_U8, CELL_I8, CELL_U16, CELL_I16, CELL_U32, CELL_I32,
       CELL_F32, CELL_F64 };

static const struct {
    const char *name;
    int         cell;
    int         size;
    const char *dtname;
} CELLS[] = {
    { "Unsigned8BitInteger",  CELL_U8,  1, "uint8"   },
    { "Signed8BitInteger",    CELL_I8,  1, "int8"    },
    { "Unsigned16BitInteger", CELL_U16, 2, "uint16"  },
    { "Signed16BitInteger",   CELL_I16, 2, "int16"   },
    { "Unsigned32BitInteger", CELL_U32, 4, "uint32"  },
    { "Signed32BitInteger",   CELL_I32, 4, "int32"   },
    { "IEEE4ByteReal",        CELL_F32, 4, "float32" },
    { "IEEE8ByteReal",        CELL_F64, 8, "float64" }
};

/* ------------------------------------------------------------- coordinates */

/* Whether a projection name ends in a zone number after `prefix`, and what
   the number is.  "MGA55" is zone 55 of the Map Grid of Australia; "NUTM11"
   is UTM zone 11 north. */
static int zone_after(const char *proj, const char *prefix, int *zone)
{
    size_t n = strlen(prefix);
    const char *p;
    long v;
    char *end = NULL;

    if (!proj) return 0;
    if (strlen(proj) <= n) return 0;
    for (p = proj; *prefix; p++, prefix++)
        if (tolower((unsigned char)*p) != tolower((unsigned char)*prefix))
            return 0;
    v = strtol(p, &end, 10);
    if (!end || end == p || *end) return 0;
    *zone = (int)v;
    return 1;
}

/* ER Mapper names its coordinate system rather than coding it: a projection
 * name like "MGA55" or "NUTM11" beside a datum name like "GDA94".  The pair
 * identifies an EPSG code exactly, for the systems gridded geophysics is
 * actually delivered in.
 *
 * Returns 0 when the pair is not one of them, and the caller then carries the
 * two names through verbatim.  Inventing a code from half a match would be
 * worse than saying nothing: a wrong code is a wrong position, silently.
 */
static int epsg_from_ers(const char *proj, const char *datum, const char *ctype)
{
    int z;

    if (!proj)  proj  = "";
    if (!datum) datum = "";
    if (!ctype) ctype = "";

    if (eqi(proj, "GEODETIC") || eqi(ctype, "LL") || eqi(ctype, "LATLONG")) {
        if (eqi(datum, "WGS84"))                        return 4326;
        if (eqi(datum, "GDA94"))                        return 4283;
        if (eqi(datum, "GDA2020"))                      return 7844;
        if (eqi(datum, "ETRS89") || eqi(datum, "EUREF89")) return 4258;
        if (eqi(datum, "NAD83"))                        return 4269;
        if (eqi(datum, "AGD66"))                        return 4202;
        if (eqi(datum, "AGD84"))                        return 4203;
        return 0;
    }
    if (zone_after(proj, "NUTM", &z) && z >= 1 && z <= 60) {
        if (eqi(datum, "WGS84"))                    return 32600 + z;
        if (eqi(datum, "NAD83") && z >= 1 && z <= 23)  return 26900 + z;
        if (eqi(datum, "ETRS89") && z >= 28 && z <= 38) return 25800 + z;
        return 0;
    }
    if (zone_after(proj, "SUTM", &z) && z >= 1 && z <= 60) {
        if (eqi(datum, "WGS84")) return 32700 + z;
        return 0;
    }
    /* The Australian grids, which is what the first datasets this program was
       written for are delivered in. */
    if (zone_after(proj, "MGA", &z)) {
        if (eqi(datum, "GDA94")   && z >= 48 && z <= 58) return 28300 + z;
        if (eqi(datum, "GDA2020") && z >= 46 && z <= 59) return 7800 + z;
        return 0;
    }
    if (zone_after(proj, "AMG", &z) && z >= 48 && z <= 58) {
        if (eqi(datum, "AGD66")) return 20200 + z;
        if (eqi(datum, "AGD84")) return 20300 + z;
        return 0;
    }
    return 0;
}

/* The mapping from raster to ground.
 *
 * ER Mapper writes it as a cell size and the coordinate of one nominated
 * cell, rather than as the corner of the raster -- so the origin has to be
 * walked back from that cell to the top-left one.  RegistrationCellX and
 * RegistrationCellY default to zero, which is the corner and is what almost
 * every file uses. */
static void read_geo(const hdr *h, gty_raster *r)
{
    double xdim, ydim, cx, cy, x0, y0;

    gty_gt_identity(&r->gt);

    if (hdr_has(h, "RasterInfo.RegistrationCoord.Eastings")) {
        x0 = hdr_num(h, "RasterInfo.RegistrationCoord.Eastings", 0.0);
        y0 = hdr_num(h, "RasterInfo.RegistrationCoord.Northings", 0.0);
    } else if (hdr_has(h, "RasterInfo.RegistrationCoord.MetersX")) {
        x0 = hdr_num(h, "RasterInfo.RegistrationCoord.MetersX", 0.0);
        y0 = hdr_num(h, "RasterInfo.RegistrationCoord.MetersY", 0.0);
    } else if (hdr_has(h, "RasterInfo.RegistrationCoord.Longitude")) {
        /* Degrees here, and written in either notation. */
        x0 = hdr_angle(h, "RasterInfo.RegistrationCoord.Longitude", 0.0);
        y0 = hdr_angle(h, "RasterInfo.RegistrationCoord.Latitude", 0.0);
    } else {
        /* No registration coordinate at all.  A cell size on its own is not
           a position, and putting the raster at the origin of a projected
           system would draw a survey in the Gulf of Guinea and print
           coordinates for it.  Leave it unreferenced and say so. */
        return;
    }

    xdim = hdr_num(h, "RasterInfo.CellInfo.Xdimension", 1.0);
    ydim = hdr_num(h, "RasterInfo.CellInfo.Ydimension", 1.0);
    /* A zero or negative cell is not a georeference, it is a division
       waiting in the inverse transform: the readout would print inf for
       every position.  Same answer as no registration at all -- the data
       still opens, unreferenced, and says so. */
    if (!(xdim > 0.0) || !(ydim > 0.0)) return;
    cx   = hdr_num(h, "RasterInfo.RegistrationCellX", 0.0);
    cy   = hdr_num(h, "RasterInfo.RegistrationCellY", 0.0);

    r->gt.a[0] = x0 - cx * xdim;
    r->gt.a[1] = xdim;
    r->gt.a[2] = 0.0;
    r->gt.a[3] = y0 + cy * ydim;
    r->gt.a[4] = 0.0;
    r->gt.a[5] = -ydim;
}

/* --------------------------------------------------------------- the paths */

static size_t dir_len(const char *p)
{
    const char *s = strrchr(p, '/');
    const char *b = strrchr(p, '\\');
    const char *e = (b > s) ? b : s;

    return e ? (size_t)(e - p + 1) : 0;
}

static int is_absolute(const char *p)
{
    if (p[0] == '/' || p[0] == '\\') return 1;
    if (p[0] && p[1] == ':') return 1;
    return 0;
}

/* Where the samples are.
 *
 * `DataFile` if the header names one, otherwise the header's own name with
 * the extension taken off -- survey.ers describes survey.  A named DataFile
 * is resolved against the directory the header is in now rather than the one
 * it was written in, and an absolute path in it is reduced to a filename for
 * the same reason: a header that has traveled carries somebody else's disk
 * layout, and following it would look for the data on a machine we are not
 * on. */
static void data_path(const char *hdrpath, const char *named,
                      char *out, size_t outsz)
{
    size_t dl = dir_len(hdrpath);

    if (named && *named) {
        const char *rel = is_absolute(named) ? named + dir_len(named) : named;
        snprintf(out, outsz, "%.*s%s", (int)dl, hdrpath, rel);
        return;
    }
    {
        const char *dot = strrchr(hdrpath + dl, '.');
        size_t      n = dot ? (size_t)(dot - hdrpath) : strlen(hdrpath);
        snprintf(out, outsz, "%.*s", (int)n, hdrpath);
    }
}

/* ------------------------------------------------------------------ reader */

typedef struct {
    gty_file *f;
    uint64_t data_off;
    int      cell;
    int      itemsize;
    int      swap;
    int      band;
    /* The channel names, in the order the bands are stored.  Copied out of
       the header because the header itself is freed at open: this is the one
       thing in it that the rest of the program keeps asking for. */
    char     name[MAX_BAND_NAMES][MAX_BAND_NAME];
    int      nnames;
} ers_impl;

static float decode(int cell, const uint8_t *p)
{
    switch (cell) {
    case CELL_U8:  return (float)p[0];
    case CELL_I8:  return (float)*(const int8_t *)p;
    case CELL_U16: { uint16_t v; memcpy(&v, p, 2); return (float)v; }
    case CELL_I16: { int16_t  v; memcpy(&v, p, 2); return (float)v; }
    case CELL_U32: { uint32_t v; memcpy(&v, p, 4); return (float)v; }
    case CELL_I32: { int32_t  v; memcpy(&v, p, 4); return (float)v; }
    case CELL_F32: { float    v; memcpy(&v, p, 4); return v; }
    default:       { double   v; memcpy(&v, p, 8); return (float)v; }
    }
}

/* The file's bytes as they are, or reversed first.  Written this way round
   rather than as one path through a scratch buffer because the common case is
   a file in the machine's own order, and that case should not copy every
   sample somewhere before reading it. */
static float sample_at(const ers_impl *im, const uint8_t *p)
{
    if (!im->swap) return decode(im->cell, p);
    {
        uint8_t b[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
        int     k;

        for (k = 0; k < im->itemsize && k < 8; k++)
            b[k] = p[im->itemsize - 1 - k];
        return decode(im->cell, b);
    }
}

/* One tile, gathered a raster row at a time.
 *
 * The file is band-interleaved by line: one line of band 0, then the same
 * line of band 1, and so on, then the next line.  A band's row is therefore
 * contiguous and consecutive rows of one band are not, which is why this
 * reads a row per iteration rather than a block -- and why a tile costs
 * tile_h reads however small it is.  That is the storage layout's price and
 * not something a reader can avoid; the tile cache is what stops it being
 * paid twice. */
static int ers_read_tile(gty_raster *r, int level, int64_t tx, int64_t ty,
                         float *dst)
{
    ers_impl *im = r->impl;
    int64_t   n = (int64_t)r->tile_w * r->tile_h;
    int64_t   x0 = tx * r->tile_w, y0 = ty * r->tile_h;
    int64_t   w = r->width - x0, y, i;
    uint8_t  *raw;

    for (i = 0; i < n; i++) dst[i] = (float)NAN;
    if (level != 0) return -1;                 /* no pyramid: see gty_ers_open */
    if (x0 >= r->width || y0 >= r->height) return 0;
    if (w > r->tile_w) w = r->tile_w;
    if (w <= 0) return 0;

    raw = malloc((size_t)w * (size_t)im->itemsize);
    if (!raw) return -1;

    for (y = 0; y < r->tile_h && y0 + y < r->height; y++) {
        uint64_t off = im->data_off +
                       (uint64_t)((((y0 + y) * r->nbands) + im->band) *
                                  r->width + x0) * (uint64_t)im->itemsize;

        if (gty_file_pread(im->f, raw, (size_t)w * (size_t)im->itemsize,
                          off) != 0) {
            free(raw);
            return -1;
        }
        for (i = 0; i < w; i++)
            dst[y * r->tile_w + i] =
                sample_at(im, raw + i * (int64_t)im->itemsize);
    }
    free(raw);
    return 0;
}

static void ers_close(gty_raster *r)
{
    ers_impl *im;

    if (!r) return;
    im = r->impl;
    if (im) {
        gty_file_close(im->f);
        free(im);
    }
    free(r);
}

static int ers_select_band(gty_raster *r, int band)
{
    ers_impl *im = r->impl;

    if (band < 0 || band >= r->nbands) return -1;
    im->band = band;
    return 0;
}

/* A header may name some bands and not others, or name more than it stores.
   Anything not named answers NULL, which reads as "the file did not say". */
static const char *ers_band_name(const gty_raster *r, int band)
{
    const ers_impl *im = r->impl;

    if (band < 0 || band >= im->nnames) return NULL;
    return im->name[band];
}

static const gty_raster_ops ERS_OPS = { ers_read_tile, ers_close,
                                       ers_select_band, ers_band_name };

/* --------------------------------------------------------------- detection */

int gty_ers_looks_like(const void *head, size_t n, int *is_algorithm)
{
    const char *p = head;
    int         alg;

    if (is_algorithm) *is_algorithm = 0;
    if (!p) return 0;
    if (n > 4096) n = 4096;

    /* A .ers file holds one of two things.  A DatasetHeader describes a
       raster; an Algorithm describes a processing recipe, and shares the
       extension, the syntax and often the directory.  Telling them apart here
       is what lets the refusal say which one arrived. */
    alg = contains(p, n, "Algorithm Begin");
    if (is_algorithm) *is_algorithm = alg;
    if (alg) return 0;
    return contains(p, n, "DatasetHeader");
}

int gty_ers_header_beside(const char *datapath, char *out, int outsz)
{
    char     probe[1024];
    char     head[512];
    gty_file *f;
    int64_t  size;
    size_t   n;
    int      ok;

    if (!datapath || !*datapath) return -1;
    snprintf(probe, sizeof probe, "%s.ers", datapath);

    f = gty_file_open_read(probe);
    if (!f) return -1;
    size = gty_file_size(f);
    n = (size > 0 && (uint64_t)size < sizeof head) ? (size_t)size : sizeof head;
    ok = size > 0 && gty_file_pread(f, head, n, 0) == 0 &&
         gty_ers_looks_like(head, n, NULL);
    gty_file_close(f);
    if (!ok) return -1;

    snprintf(out, (size_t)outsz, "%s", probe);
    return 0;
}

/* -------------------------------------------------------------------- open */

/* The header file, whole, as a NUL-terminated string.
 *
 * It is text, and small -- a few kilobytes is the largest anybody has seen --
 * so reading all of it is simpler than streaming it, and the size check is
 * what says that out loud rather than assuming it. */
static char *read_header_text(const char *path, char *err, int errsz)
{
    gty_file *f = gty_file_open_read(path);
    int64_t  n;
    char    *text;

    if (!f) {
        char why[160];

        gty_file_why(path, why, (int)sizeof why);
        seterr(err, errsz, "cannot open %s: %s", path, why);
        return NULL;
    }
    n = gty_file_size(f);
    if (n <= 0 || n > MAX_HEADER_BYTES) {
        seterr(err, errsz,
               "%s: an ERS header of %.1f MB is not a header -- the samples "
               "belong in the data file beside it, not in this one",
               path, (double)(n < 0 ? 0 : n) / 1048576.0);
        gty_file_close(f);
        return NULL;
    }
    text = malloc((size_t)n + 1);
    if (!text) {
        seterr(err, errsz, "%s: out of memory reading the header", path);
        gty_file_close(f);
        return NULL;
    }
    if (gty_file_pread(f, text, (size_t)n, 0) != 0) {
        seterr(err, errsz, "%s: the header could not be read", path);
        gty_file_close(f);
        free(text);
        return NULL;
    }
    text[n] = 0;
    gty_file_close(f);
    return text;
}

/* What the header says the samples are.
 *
 * One struct rather than eight locals, because each of the three steps after
 * it -- the data file, the truncation check, the raster -- wants most of the
 * same fields, and passing them one at a time is how this file came to have a
 * two-hundred-and-fifty-line function with no seam anywhere in it. */
typedef struct {
    int64_t     w, h;
    int         nb;
    int         cell, csize;
    const char *dtname;
    uint64_t    data_off;
    uint64_t    need;            /* what the data file has to hold */
} ers_shape;

static int read_shape(const hdr *hd, const char *path, ers_shape *s,
                      char *err, int errsz)
{
    const char *v;
    int         i;

    /* All three come out of one row of CELLS and are read only after the
       `cell < 0` guard below has let the file through -- but nothing in the
       types says so, so both gcc and a reader have to take it on trust.  Set
       together here instead, which costs a line and makes the coupling
       something you can see rather than reconstruct. */
    s->cell   = -1;
    s->csize  = 0;
    s->dtname = "";
    v = hdr_find(hd, "RasterInfo.CellType");
    if (!v) {
        seterr(err, errsz,
               "%s: an ERS header with no RasterInfo.CellType -- nothing here "
               "says how wide a sample is, so nothing can be read",
               path);
        return -1;
    }
    for (i = 0; i < (int)(sizeof CELLS / sizeof CELLS[0]); i++)
        if (eqi(v, CELLS[i].name)) {
            s->cell   = CELLS[i].cell;
            s->csize  = CELLS[i].size;
            s->dtname = CELLS[i].dtname;
            break;
        }
    if (s->cell < 0) {
        /* Naming the eight that do work is the whole message: the list is
           short enough to print and a wrong CellType is nearly always a
           misspelling of one of them. */
        char list[256];
        int  k = 0;

        for (i = 0; i < (int)(sizeof CELLS / sizeof CELLS[0]); i++)
            k += snprintf(list + k, sizeof list - (size_t)k, "%s%s",
                          i ? ", " : "", CELLS[i].name);
        seterr(err, errsz, "%s: CellType %.40s is not one of: %s",
               path, v, list);
        return -1;
    }

    s->w  = (int64_t)hdr_num(hd, "RasterInfo.NrOfCellsPerLine", 0);
    s->h  = (int64_t)hdr_num(hd, "RasterInfo.NrOfLines", 0);
    s->nb = (int)hdr_num(hd, "RasterInfo.NrOfBands", 1);
    if (s->w <= 0 || s->h <= 0) {
        seterr(err, errsz,
               "%s: the header gives no usable size -- NrOfCellsPerLine %lld "
               "by NrOfLines %lld", path, (long long)s->w, (long long)s->h);
        return -1;
    }
    if (s->nb < 1 || s->nb > MAX_BANDS) {
        seterr(err, errsz, "%s: NrOfBands %d is outside 1..%d",
               path, s->nb, MAX_BANDS);
        return -1;
    }
    if ((uint64_t)s->w > UINT64_MAX / (uint64_t)s->h / (uint64_t)s->nb /
                         (uint64_t)s->csize) {
        seterr(err, errsz,
               "%s: %lldx%lld in %d bands of %s is more data than can be "
               "addressed -- the header is wrong",
               path, (long long)s->w, (long long)s->h, s->nb, s->dtname);
        return -1;
    }

    s->data_off = (uint64_t)hdr_num(hd, "RasterInfo.HeaderOffset", 0.0);
    s->need = s->data_off + (uint64_t)s->w * (uint64_t)s->h *
                            (uint64_t)s->nb * (uint64_t)s->csize;
    return 0;
}

/* The other half of the dataset, opened and checked to be long enough.  Its
   name goes back in `dpath` because the messages after this one name it. */
static gty_file *open_data(const char *path, const hdr *hd,
                          const ers_shape *s, char *dpath, size_t dpathsz,
                          char *err, int errsz)
{
    gty_file *f;
    int64_t  dsize;

    data_path(path, hdr_find(hd, "DataFile"), dpath, dpathsz);

    if (strcmp(dpath, path) == 0) {
        seterr(err, errsz,
               "%s: the header names itself as its own data file -- an ERS "
               "header describes a second file, and this name gives no way "
               "to work out which", path);
        return NULL;
    }

    f = gty_file_open_read(dpath);
    if (!f) {
        char why[160];

        gty_file_why(dpath, why, (int)sizeof why);
        /* The mistake this format invites, and the one worth being good at:
           ERS is two files and only one of them has a name people recognize,
           so it is the data file that gets left behind by a copy. */
        seterr(err, errsz,
               "%s: this is only the header -- the samples live in a separate "
               "file, and %s: %s.  Copy %s alongside it, or point DataFile in "
               "the header at where it went",
               path, dpath, why, gty_path_basename(dpath));
        return NULL;
    }

    dsize = gty_file_size(f);
    if (dsize >= 0 && (uint64_t)dsize < s->need) {
        char wants[32], has[32], missing[32];

        gty_human_bytes(wants, sizeof wants, (double)s->need);
        gty_human_bytes(has, sizeof has, (double)dsize);
        gty_human_bytes(missing, sizeof missing,
                    (double)(s->need - (uint64_t)dsize));
        seterr(err, errsz,
               "%s: truncated -- %lldx%lld %s in %d band%s needs %s and "
               "%s has %s, so %s never arrived (an interrupted copy or "
               "download looks like this)",
               path, (long long)s->w, (long long)s->h, s->dtname, s->nb,
               s->nb == 1 ? "" : "s", wants,
               gty_path_basename(dpath), has, missing);
        gty_file_close(f);
        return NULL;
    }
    return f;
}

/* Everything the rest of the program reads off a raster.  Nothing here can
   fail, which is what lets gty_ers_open below have no unwinding in it. */
static void fill_raster(gty_raster *r, ers_impl *im, const hdr *hd,
                        const ers_shape *s, const char *path)
{
    const char *v;
    int         i;

    im->data_off = s->data_off;
    im->cell     = s->cell;
    im->itemsize = s->csize;
    im->band     = 0;
    /* The file is written in one order and read on a machine with another.
       Everything geotty runs on today is little-endian, so MSBFirst is the
       case that needs the work -- and it is the one ER Mapper wrote on the
       workstations a lot of older survey data came off. */
    v = hdr_find(hd, "ByteOrder");
    im->swap = (v && eqi(v, "MSBFirst") && s->csize > 1);

    r->width   = s->w;
    r->height  = s->h;
    r->tile_w  = OUT_TILE;
    r->tile_h  = OUT_TILE;
    r->nbands  = s->nb;
    r->band    = 0;
    r->dt      = (s->cell == CELL_F64) ? GTY_DT_F64 : GTY_DT_F32;
    snprintf(r->dtname, sizeof r->dtname, "%s", s->dtname);

    /* One level.  ERS has no overview mechanism at all -- there is nowhere in
       the format to put one -- so a zoomed-out view is drawn from full
       resolution, exactly as it is for a GeoTIFF without overviews.  Building
       a pyramid on the fly was the alternative and is worse than it looks:
       the coarsest level would be a single tile covering the whole raster,
       and the range estimate taken at open would then read the entire file
       before the first frame.  `:h formats` says what to convert to instead. */
    gty_raster_derive_levels(r, 1);

    if (hdr_has(hd, "RasterInfo.NullCellValue")) {
        r->has_nodata = 1;
        r->nodata = hdr_num(hd, "RasterInfo.NullCellValue", 0.0);
    }

    read_geo(hd, r);

    {
        const char *proj  = hdr_find(hd, "CoordinateSpace.Projection");
        const char *datum = hdr_find(hd, "CoordinateSpace.Datum");
        const char *ctype = hdr_find(hd, "CoordinateSpace.CoordinateType");
        int         epsg;

        if (ctype && eqi(ctype, "RAW")) {
            /* The file says outright that its coordinates mean nothing. */
            r->crs[0] = 0;
        } else if ((epsg = epsg_from_ers(proj, datum, ctype)) != 0) {
            snprintf(r->crs, sizeof r->crs, "EPSG:%d", epsg);
        } else if (proj && *proj) {
            /* Not a pair we can turn into a code.  The two names are what the
               file said, and printing them is more use than printing nothing
               -- somebody who knows what AMG54 is can act on it, and nothing
               here has pretended to place the raster. */
            snprintf(r->crs, sizeof r->crs, "%.28s%s%.28s", proj,
                     (datum && *datum) ? " / " : "", (datum && *datum) ? datum : "");
        }
    }

    /* The whole path as well as the basename: the name is for the status
       line and the path is what opens the file a second time, which is what
       reloading a rewritten file needs. */
    gty_utf8_copy_str(r->name, sizeof r->name, gty_path_basename(path));
    snprintf(r->path, sizeof r->path, "%s", path);

    /* The channel names travel with the raster rather than with the header,
       which is freed by the caller.  They are the answer to the question a
       four-band radiometric grid actually raises -- which of these is
       thorium. */
    for (i = 0; i < hd->nbandnames && i < s->nb; i++)
        snprintf(im->name[i], sizeof im->name[i], "%s", hd->band[i]);
    im->nnames = (hd->nbandnames < s->nb) ? hd->nbandnames : s->nb;

    /* What :info says under "stored as": how the file stores what it stores,
       and nothing that is shown somewhere else.  The byte order is named only
       when it is the one that needed work, because "LSB first" on every line
       is a fact about the last forty years of hardware rather than about this
       file. */
    snprintf(r->detail, sizeof r->detail, "ER Mapper, band interleaved by "
             "line%s", im->swap ? ", MSB first" : "");
}

/* Read the header, believe as little of it as possible, find the file it
   describes, and only then build anything.  In that order there is one place
   that allocates the raster and nothing after it that can fail, so there is
   no unwinding here at all. */
gty_raster *gty_ers_open(const char *path, char *err, int errsz)
{
    char      *text;
    hdr       *hd;
    ers_shape  s;
    gty_file   *df;
    gty_raster *r;
    ers_impl  *im;
    char       dpath[1024];

    text = read_header_text(path, err, errsz);
    if (!text) return NULL;

    hd = malloc(sizeof *hd);
    if (!hd) {
        seterr(err, errsz, "%s: out of memory reading the header", path);
        free(text);
        return NULL;
    }
    /* hdr_add copies every key and value into hd, so the text has no reader
       after this line and no lifetime worth tracking through the rest. */
    hdr_parse(hd, text);
    free(text);

    df = NULL;
    if (read_shape(hd, path, &s, err, errsz) == 0)
        df = open_data(path, hd, &s, dpath, sizeof dpath, err, errsz);
    if (!df) {
        free(hd);
        return NULL;
    }

    r  = gty_xcalloc(1, sizeof *r);
    im = gty_xcalloc(1, sizeof *im);
    im->f = df;
    fill_raster(r, im, hd, &s, path);
    gty_raster_beside(r, dpath);
    r->ops  = &ERS_OPS;
    r->impl = im;

    if (hd->dropped)
        gty_log("ers: %s has more than %d header entries; %d were not read",
               path, MAX_ENTRIES, hd->dropped);
    gty_log("ers: %s -> %s, %lldx%lld %s, %d band%s, %s, offset %llu",
           path, dpath, (long long)s.w, (long long)s.h, s.dtname, s.nb,
           s.nb == 1 ? "" : "s", im->swap ? "MSB first" : "LSB first",
           (unsigned long long)s.data_off);

    free(hd);
    return r;
}
