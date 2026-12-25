/* esri.c -- Esri's plain grids: the ASCII grid, and the .bil and .flt pairs.
 *
 * Written from the ArcGIS documentation: "Esri ASCII raster format", "BIL,
 * BIP, and BSQ raster files" and "Float To Raster".
 *
 * All three are described by lines of a keyword and a value.  An ASCII grid
 * has its numbers straight after them; the others keep theirs in a second
 * file, and the lines are the whole of the .hdr.  So one parser reads the
 * lines, and whether numbers follow is what tells the two apart: a .flt's
 * header and an .asc cut off after its header are otherwise the same bytes.
 */
#include "data/flat.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util/util.h"

/* No header is this long.  An ASCII grid is, and only its start is wanted
   here. */
#define HEAD_MAX (64 * 1024)

enum { NROWS, NCOLS, NBANDS, NBITS, SKIPBYTES, BANDROW, TOTALROW, BANDGAP,
       XLL, YLL, XLLC, YLLC, CELLSIZE, DX, DY, ULX, ULY, XDIM, YDIM, NODATA,
       NODATA2, NKEYS };

static const char *const KEY[NKEYS] = {
    "nrows", "ncols", "nbands", "nbits", "skipbytes", "bandrowbytes",
    "totalrowbytes", "bandgapbytes", "xllcorner", "yllcorner", "xllcenter",
    "yllcenter", "cellsize", "dx", "dy", "ulxmap", "ulymap", "xdim", "ydim",
    "nodata_value", "nodata"
};

typedef struct {
    double  v[NKEYS];
    char    has[NKEYS];
    char    order[16], layout[8], pixel[16];
    int64_t data;            /* where the numbers start, or -1 for none */
} header;

/* Whether a line starts with a sample rather than a keyword. */
static int is_number(const char *s, size_t n)
{
    double d;

    return gty_flat_num(s, n, &d) == 0;
}

static void parse(const char *text, header *h)
{
    const char *p = text;

    memset(h, 0, sizeof *h);
    h->data = -1;
    while (*p) {
        const char *eol = p + strcspn(p, "\r\n"), *k, *v;
        size_t      kn, vn;
        int         i;

        k  = p + strspn(p, " \t");
        kn = strcspn(k, " \t\r\n");
        v  = k + kn + strspn(k + kn, " \t");
        vn = strcspn(v, " \t\r\n");
        if (kn && is_number(k, kn)) {
            h->data = k - text;
            return;
        }
        for (i = 0; i < NKEYS; i++)
            if (gty_flat_is(k, kn, KEY[i]) &&
                gty_flat_num(v, vn, &h->v[i]) == 0)
                h->has[i] = 1;
        if (gty_flat_is(k, kn, "byteorder"))
            snprintf(h->order, sizeof h->order, "%.*s", (int)GTY_MIN(vn, 15), v);
        if (gty_flat_is(k, kn, "layout"))
            snprintf(h->layout, sizeof h->layout, "%.*s", (int)GTY_MIN(vn, 7), v);
        if (gty_flat_is(k, kn, "pixeltype"))
            snprintf(h->pixel, sizeof h->pixel, "%.*s", (int)GTY_MIN(vn, 15), v);
        /* NOAA's own: 2_BYTE_INTEGER or 4_BYTE_FLOAT, on the ETOPO grids.
           Its integers are signed, there being seas in them. */
        if (gty_flat_is(k, kn, "numbertype") && vn > 7 &&
            isdigit((unsigned char)*v)) {
            h->has[NBITS] = 1;
            h->v[NBITS] = 8.0 * (*v - '0');
            h->pixel[0] = v[7] == 'F' ? 'F' : 'S';
            h->pixel[1] = 0;
        }
        p = eol + strspn(eol, "\r\n");
    }
}

/* Both dimensions, each at the start of a line with a number after it, before
   any line of numbers.  Prose and tables do not do that. */
int gty_esri_looks_like(const void *head, size_t n)
{
    char   text[1025];
    header h;

    if (n > sizeof text - 1) n = sizeof text - 1;
    memcpy(text, head, n);
    text[n] = 0;
    parse(text, &h);
    return h.has[NROWS] && h.has[NCOLS];
}

/* A header value as an integer; -1 for one that is not a usable count. */
static int64_t count(const header *h, int key, int64_t dflt)
{
    if (!h->has[key]) return dflt;
    if (!(h->v[key] >= 0.0 && h->v[key] < 1e15)) return -1;
    return (int64_t)h->v[key];
}

/* Where the grid is.  Three ways of saying it: the outer corner of the lower
 * left cell, the center of that cell, or -- in a .bil -- the center of the
 * *upper* left one.  Anything less than an origin and a cell size is left
 * unreferenced. */
static void place(gty_raster *r, const header *h)
{
    double dx, dy, x, y;

    if (h->has[ULX] && h->has[ULY]) {
        dx = h->v[XDIM];
        dy = h->v[YDIM];
        x  = h->v[ULX] - dx / 2;
        y  = h->v[ULY] + dy / 2;
    } else {
        dx = h->v[h->has[DX] ? DX : CELLSIZE];
        dy = h->v[h->has[DY] ? DY : CELLSIZE];
        if (!(h->has[XLL] || h->has[XLLC]) || !(h->has[YLL] || h->has[YLLC]))
            return;
        x = h->has[XLL] ? h->v[XLL] : h->v[XLLC] - dx / 2;
        y = (h->has[YLL] ? h->v[YLL] : h->v[YLLC] - dy / 2) +
            (double)r->height * dy;
    }
    if (!(dx > 0.0) || !(dy > 0.0) || !isfinite(dx) || !isfinite(dy) ||
        !isfinite(x) || !isfinite(y))
        return;
    r->gt.a[0] = x;
    r->gt.a[1] = dx;
    r->gt.a[2] = 0;
    r->gt.a[3] = y;
    r->gt.a[4] = 0;
    r->gt.a[5] = -dy;
}

static void set_nodata(gty_raster *r, const header *h, int defaulted)
{
    if (h->has[NODATA] || h->has[NODATA2]) {
        r->has_nodata = 1;
        r->nodata = h->v[h->has[NODATA] ? NODATA : NODATA2];
    } else if (defaulted) {
        /* Not a guess: the ASCII and .flt descriptions both say the line is
           optional and its value, when absent, is this. */
        r->has_nodata = 1;
        r->nodata = -9999;
    }
}

static gty_raster *open_ascii(const char *path, const header *h,
                              char *err, int errsz)
{
    gty_flat    g = { GTY_CELL_F32, 0, 0, 0, 0, 0 };
    int64_t     w = count(h, NCOLS, 0), rows = count(h, NROWS, 0);
    gty_file   *f;
    float      *mem;
    gty_raster *r;

    if (gty_flat_layout(&g, GTY_BSQ, w, rows, 1, path, err, errsz) != 0)
        return NULL;
    f = gty_file_open_read(path);
    mem = f ? gty_flat_read_text(f, (uint64_t)h->data, w * rows, path, err,
                                 errsz) : NULL;
    gty_file_close(f);
    if (!mem) return NULL;
    r = gty_flat_raster(path, path, NULL, mem, &g, w, rows, 1, err, errsz);
    if (!r) return NULL;
    place(r, h);
    set_nodata(r, h, 1);
    gty_flat_prj(r, path);
    snprintf(r->dtname, sizeof r->dtname, "text");
    snprintf(r->detail, sizeof r->detail, "Esri ASCII grid");
    return r;
}

/* What a sample is.  NBITS and PIXELTYPE say so in a .bil; a .flt is float32
 * and its header says nothing at all, so what gives it away is the extension,
 * or an origin written the ASCII grid's way.
 *
 * Without a PIXELTYPE integers are unsigned -- except that a header whose
 * nodata is negative has just said they are not.  GTOPO30 is the case: 16
 * bits, NODATA -9999 and no PIXELTYPE. */
static int cell_of(const header *h, const char *data, gty_cell *cell)
{
    const char *dot = strrchr(gty_path_basename(data), '.');
    int64_t     bits = count(h, NBITS, 0);
    int         kind = toupper((unsigned char)h->pixel[0]);
    double      nd = h->v[h->has[NODATA] ? NODATA : NODATA2];

    if (!kind && (bits == 0 || bits == 32) && !h->layout[0] &&
        (h->has[XLL] || h->has[XLLC] ||
         (dot && gty_flat_is(dot, strlen(dot), ".flt"))))
        kind = 'F';
    if (!bits) bits = kind == 'F' ? 32 : 8;
    if (!kind && nd < 0.0) kind = 'S';

    if (kind == 'F') {
        *cell = bits == 64 ? GTY_CELL_F64 : GTY_CELL_F32;
        return bits == 32 || bits == 64 ? 0 : -1;
    }
    *cell = bits == 8  ? (kind == 'S' ? GTY_CELL_I8  : GTY_CELL_U8)  :
            bits == 16 ? (kind == 'S' ? GTY_CELL_I16 : GTY_CELL_U16) :
                         (kind == 'S' ? GTY_CELL_I32 : GTY_CELL_U32);
    return bits == 8 || bits == 16 || bits == 32 ? 0 : -1;
}

static gty_file *find_data(const char *hdr, char *out, size_t outsz)
{
    static const char *const EXT[] = { ".bil", ".bip", ".bsq", ".flt", ".dem",
                                       ".img", ".bin", ".raw", "" };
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

gty_raster *gty_esri_open(const char *hdr, const char *data,
                          char *err, int errsz)
{
    char          *text = gty_flat_head(hdr, HEAD_MAX, err, errsz);
    char           found[1024];
    header         h;
    gty_flat       g = { 0 };
    gty_interleave il;
    gty_raster    *r;
    gty_file      *f;
    int64_t        w, rows, nb, skip, own, total, gap;

    if (!text) return NULL;
    parse(text, &h);
    free(text);
    if (!data && h.data >= 0) return open_ascii(hdr, &h, err, errsz);

    if (data) {
        f = gty_file_open_read(data);
        snprintf(found, sizeof found, "%s", data);
    } else {
        f = find_data(hdr, found, sizeof found);
    }
    if (!f) {
        snprintf(err, (size_t)errsz, "%s: a header and no samples -- there is "
                 "no %s with .bil, .bip, .bsq, .flt, .dem, .img, .bin or .raw "
                 "beside it.  An ASCII grid cut short looks like this too",
                 hdr, gty_path_basename(found));
        return NULL;
    }

    if (cell_of(&h, found, &g.cell) != 0) {
        snprintf(err, (size_t)errsz, "%s: NBITS %g %s is not 8, 16 or 32, or "
                 "64 of FLOAT -- gdal_translate -ot Byte %s out.tif widens "
                 "it", hdr, h.v[NBITS], h.pixel, found);
        goto fail;
    }
    /* I and LSBFIRST are Intel's order; M, MSBFIRST and BIGENDIAN are not.
       Absent, it is the order of the machine that wrote it, and for thirty
       years that has been this one. */
    g.big_endian = toupper((unsigned char)h.order[0]) == 'M' ||
                   toupper((unsigned char)h.order[0]) == 'B';
    if (toupper((unsigned char)h.order[0]) == 'V') {
        snprintf(err, (size_t)errsz, "%s: BYTEORDER %s is VAX floating point, "
                 "which is not read", hdr, h.order);
        goto fail;
    }
    if (!h.layout[0] || gty_flat_is(h.layout, strlen(h.layout), "bil"))
        il = GTY_BIL;
    else if (gty_flat_is(h.layout, strlen(h.layout), "bip"))
        il = GTY_BIP;
    else if (gty_flat_is(h.layout, strlen(h.layout), "bsq"))
        il = GTY_BSQ;
    else {
        snprintf(err, (size_t)errsz, "%s: LAYOUT %s is not BIL, BIP or BSQ",
                 hdr, h.layout);
        goto fail;
    }
    w    = count(&h, NCOLS, 0);
    rows = count(&h, NROWS, 0);
    nb   = count(&h, NBANDS, 1);
    if (gty_flat_layout(&g, il, w, rows, nb, hdr, err, errsz) != 0) goto fail;

    /* Padding.  Each figure has a least value it can have, and one below it
       is a header that has been edited or belongs to another file. */
    skip  = count(&h, SKIPBYTES, 0);
    own   = count(&h, BANDROW, 0);
    gap   = count(&h, BANDGAP, 0);
    if (il == GTY_BIL && own && nb > 0) {
        if (own < g.band) goto padding;
        g.band = own;
        g.row  = own * nb;
    }
    total = count(&h, TOTALROW, 0);
    if (il != GTY_BSQ && total) {
        if (total < g.row) goto padding;
        g.row = total;
    }
    if (skip < 0 || gap < 0) goto padding;
    if (il == GTY_BSQ) g.band += gap;
    g.off = skip;

    r = gty_flat_raster(data ? data : hdr, found, f, NULL, &g, w, rows,
                        (int)nb, err, errsz);
    if (!r) return NULL;
    gty_raster_beside(r, data ? hdr : found);
    place(r, &h);
    set_nodata(r, &h, g.cell == GTY_CELL_F32 && !h.layout[0]);
    gty_flat_prj(r, hdr);
    snprintf(r->detail, sizeof r->detail, "Esri %s%s",
             il == GTY_BIP ? "BIP" : il == GTY_BSQ ? "BSQ" :
             !h.layout[0] && g.cell == GTY_CELL_F32 ? "float grid" : "BIL",
             g.big_endian && gty_cell_size(g.cell) > 1 ? ", big-endian" : "");
    return r;

padding:
    snprintf(err, (size_t)errsz, "%s: BANDROWBYTES, TOTALROWBYTES, SKIPBYTES "
             "or BANDGAPBYTES is smaller than the samples it has to hold",
             hdr);
fail:
    gty_file_close(f);
    return NULL;
}
