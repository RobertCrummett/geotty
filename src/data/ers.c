#include "data/ers.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/flat.h"
#include "platform/platform.h"
#include "util/log.h"
#include "util/util.h"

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

/* A count or an offset.  Refused as -1 rather than cast when it is outside
   what a double holds exactly, since the cast itself would be undefined. */
static int64_t header_int(const hdr *h, const char *key, int64_t dflt)
{
    double x = hdr_num(h, key, (double)dflt);

    return x >= 0.0 && x < 9e15 ? (int64_t)x : -1;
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

static const struct {
    const char *name;
    gty_cell    cell;
} CELLS[] = {
    { "Unsigned8BitInteger",  GTY_CELL_U8  },
    { "Signed8BitInteger",    GTY_CELL_I8  },
    { "Unsigned16BitInteger", GTY_CELL_U16 },
    { "Signed16BitInteger",   GTY_CELL_I16 },
    { "Unsigned32BitInteger", GTY_CELL_U32 },
    { "Signed32BitInteger",   GTY_CELL_I32 },
    { "IEEE4ByteReal",        GTY_CELL_F32 },
    { "IEEE8ByteReal",        GTY_CELL_F64 }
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

/* What the header says the samples are, in the terms data/flat.h reads them
   in: one row of every band, then the next row. */
static int read_shape(const hdr *hd, const char *path, gty_flat *g,
                      int64_t *w, int64_t *h, int64_t *nb, char *err, int errsz)
{
    const char *v = hdr_find(hd, "RasterInfo.CellType");
    int         i;

    if (!v) {
        seterr(err, errsz,
               "%s: an ERS header with no RasterInfo.CellType -- nothing here "
               "says how wide a sample is, so nothing can be read",
               path);
        return -1;
    }
    for (i = 0; i < GTY_COUNT(CELLS) && !eqi(v, CELLS[i].name); i++) {}
    if (i == GTY_COUNT(CELLS)) {
        /* Naming the eight that do work is the whole message: the list is
           short enough to print and a wrong CellType is nearly always a
           misspelling of one of them. */
        char list[256];
        int  k = 0;

        for (i = 0; i < GTY_COUNT(CELLS); i++)
            k += snprintf(list + k, sizeof list - (size_t)k, "%s%s",
                          i ? ", " : "", CELLS[i].name);
        seterr(err, errsz, "%s: CellType %.40s is not one of: %s",
               path, v, list);
        return -1;
    }
    g->cell = CELLS[i].cell;
    g->off  = header_int(hd, "RasterInfo.HeaderOffset", 0);
    /* The file is written in one order and read on a machine with another.
       MSBFirst is what ER Mapper wrote on the workstations a lot of older
       survey data came off. */
    v = hdr_find(hd, "ByteOrder");
    g->big_endian = v && eqi(v, "MSBFirst");

    *w  = header_int(hd, "RasterInfo.NrOfCellsPerLine", 0);
    *h  = header_int(hd, "RasterInfo.NrOfLines", 0);
    *nb = header_int(hd, "RasterInfo.NrOfBands", 1);
    if (*w <= 0 || *h <= 0) {
        seterr(err, errsz,
               "%s: the header gives no usable size -- NrOfCellsPerLine %lld "
               "by NrOfLines %lld", path, (long long)*w, (long long)*h);
        return -1;
    }
    if (*nb < 1 || *nb > MAX_BANDS) {
        seterr(err, errsz, "%s: NrOfBands %lld is outside 1..%d",
               path, (long long)*nb, MAX_BANDS);
        return -1;
    }
    return gty_flat_layout(g, GTY_BIL, *w, *h, *nb, path, err, errsz);
}

/* The other half of the dataset.  Its name goes back in `dpath`, because the
   message about a short one names it. */
static gty_file *open_data(const char *path, const hdr *hd,
                           char *dpath, size_t dpathsz, char *err, int errsz)
{
    gty_file *f;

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
    }
    return f;
}

/* Everything the header says beyond where the samples are. */
static void fill_raster(gty_raster *r, const hdr *hd, int big_endian)
{
    const char *proj  = hdr_find(hd, "CoordinateSpace.Projection");
    const char *datum = hdr_find(hd, "CoordinateSpace.Datum");
    const char *ctype = hdr_find(hd, "CoordinateSpace.CoordinateType");
    int         i, epsg;

    if (hdr_has(hd, "RasterInfo.NullCellValue")) {
        r->has_nodata = 1;
        r->nodata = hdr_num(hd, "RasterInfo.NullCellValue", 0.0);
    }

    read_geo(hd, r);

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

    /* The channel names, which are the answer to the question a four-band
       radiometric grid actually raises -- which of these is thorium. */
    for (i = 0; i < hd->nbandnames; i++)
        gty_flat_name_band(r, i, hd->band[i], strlen(hd->band[i]));

    /* What :info says under "stored as".  The byte order is named only when
       it is the one that needed work, because "LSB first" on every line is a
       fact about the last forty years of hardware rather than about this
       file. */
    snprintf(r->detail, sizeof r->detail, "ER Mapper, band interleaved by "
             "line%s", big_endian ? ", MSB first" : "");
}

gty_raster *gty_ers_open(const char *path, char *err, int errsz)
{
    char       *text;
    hdr        *hd;
    gty_flat    g = { 0 };
    gty_file   *df = NULL;
    gty_raster *r = NULL;
    int64_t     w, h, nb;
    char        dpath[1024];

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

    if (read_shape(hd, path, &g, &w, &h, &nb, err, errsz) == 0)
        df = open_data(path, hd, dpath, sizeof dpath, err, errsz);
    if (df)
        r = gty_flat_raster(path, dpath, df, NULL, &g, w, h, (int)nb,
                            err, errsz);
    if (r) {
        gty_raster_beside(r, dpath);
        fill_raster(r, hd, g.big_endian && gty_cell_size(g.cell) > 1);
    }
    if (hd->dropped)
        gty_log("ers: %s has more than %d header entries; %d were not read",
               path, MAX_ENTRIES, hd->dropped);
    free(hd);
    return r;
}
