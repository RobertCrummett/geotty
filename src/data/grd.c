#include "data/grd.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/flat.h"
#include "geo/proj.h"
#include "platform/platform.h"
#include "util/inflate.h"
#include "util/util.h"

/* The tile the raster model presents.  The file's own unit is a band of whole
   rows, which is not a tile shape; what that costs is measured in
   grd_read_tile. */
#define OUT_TILE 256

/* The fixed header, and where the samples begin. */
#define HEADER 512

/* Believable limits, so a wrong header is refused rather than allocated.  A
   grid of a million blocks at the twenty-one rows this writer uses would be
   twenty million rows, which is larger than anything published. */
enum { MAX_BLOCKS = 1 << 20 };

/* The compressed payload announces itself; the header does not. */
static const uint8_t CMAGIC[4]   = { 0xc7, 0xd8, 0xe7, 0xf8 };
static const uint8_t SENTINEL[8] = { 0x0f, 0x0e, 0xff, 0xfe,
                                     0x12, 0x34, 0x56, 0x78 };

/* Geosoft's no-data for 4-byte real samples.  Written as a float constant
   rather than as the bytes, because -1e32 is exactly representable to the
   same 0xf49dc5ae either way, and the constant is the one somebody can
   check against Geosoft's own documentation. */
#define DUMMY_F32 (-1.0e32f)

static void seterr(char *err, int errsz, const char *fmt, ...)
{
    va_list ap;
    if (!err || errsz <= 0) return;
    va_start(ap, fmt);
    vsnprintf(err, (size_t)errsz, fmt, ap);
    va_end(ap);
}

/* ------------------------------------------------------- little-endian */

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int32_t rds32(const uint8_t *p) { return (int32_t)rd32(p); }

static uint64_t rd64(const uint8_t *p)
{
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

static double rdf64(const uint8_t *p)
{
    uint64_t u = rd64(p);
    double   d;
    memcpy(&d, &u, sizeof d);
    return d;
}

static float rdf32(const uint8_t *p)
{
    uint32_t u = rd32(p);
    float    f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static int finite_num(double v) { return v == v && v > -HUGE_VAL && v < HUGE_VAL; }

/* ------------------------------------------------------------- the header */

/* The 512-byte header, as far as this reader uses it:
 *
 *   0    int32   ES     element size in bytes, plus 1024 when compressed
 *   4    int32   SF     what the elements are: 2 is IEEE
 *   8    int32   NE     elements per vector -- columns
 *   12   int32   NV     vectors -- rows
 *   16   int32   KX     1 when vectors run along +x
 *   20   double  DE     spacing along a vector
 *   28   double  DV     spacing between vectors
 *   36   double  X0     center of the first element of the first vector
 *   44   double  Y0
 *   52   double  ROT    degrees, counterclockwise
 *   60   double  ZBASE  the value a stored zero means
 *   68   double  ZMULT  what a stored one is worth
 *
 * The rest says what the grid is rather than where: see head_words. */
typedef struct {
    int     esize, sf, compressed, kx;
    int64_t ne, nv;
    double  de, dv, x0, y0, rot, zbase, zmult;
} grd_head;

/* The coordinate system, out of the .gi beside the grid.
 *
 * A Geosoft grid does not carry its projection: the header has room for one
 * and every published grid leaves it empty, because Oasis montaj keeps the
 * projection in a companion .gi.  Saying nothing was the old behavior and
 * it was wrong in the way that matters -- the file pair says plainly what
 * the system is, ":I" said "no coordinate system recorded", and the two
 * disagreed in front of somebody who had the answer open in another window.
 *
 * The .gi is an OLE compound document, and this does not parse one.  What
 * it does is find Geosoft's own tag for the projection object and read the
 * name after it: a four-byte type marker stored back to front -- "IPJ "
 * written as " JPI" -- then a count, then a NUL-terminated name.  It occurs
 * once in a grid's .gi.
 *
 * Scanning rather than walking the directory is a deliberate trade and its
 * failure mode is the reason it is acceptable: a stream long enough to be
 * split across sectors could divide the tag or the name, and then the scan
 * finds nothing or finds something that does not validate.  Either way it
 * gives up and the grid is unreferenced, which is exactly where this
 * started.  It can lose a name; it cannot invent one.
 *
 * Fills `out` and returns 1, or returns 0 having touched nothing. */
static int gi_crs(const uint8_t *buf, size_t n, char *out, size_t outsz)
{
    static const char TAG[4] = { ' ', 'J', 'P', 'I' };
    size_t i;

    /* The name follows the tag and a four-byte count. */
    for (i = 0; i + 8 < n; i++) {
        size_t j, len;

        if (memcmp(buf + i, TAG, sizeof TAG) != 0) continue;
        for (j = i + 8; j < n && buf[j]; j++) {
            /* Printable ASCII only.  A name that is not is a name this did
               not find -- the tag matched something else, or the stream is
               fragmented and the bytes belong to two different places. */
            if (buf[j] < 0x20 || buf[j] > 0x7e) break;
            if (j - (i + 8) >= outsz - 1) break;
        }
        if (j >= n || buf[j]) continue;          /* ran on, or not printable */
        len = j - (i + 8);
        if (len == 0) continue;
        memcpy(out, buf + i + 8, len);
        out[len] = 0;
        return 1;
    }
    return 0;
}

/* A grid whose .xml was left behind has a name and no numbers, and the name
   is enough where it is one of EPSG's: "WGS 84 / UTM zone 11N", or a datum
   alone, which is degrees.  The name stays as the file has it. */
static void code_from_name(gty_raster *r)
{
    const char *cut = strstr(r->crs, " / UTM zone ");
    size_t      n = cut ? (size_t)(cut - r->crs) : strlen(r->crs);
    int         zone = 0, code;
    char        ns = 0, more = 0;

    if (cut && (sscanf(cut, " / UTM zone %2d%c%c", &zone, &ns, &more) != 2 ||
                zone < 1 || (ns != 'N' && ns != 'S'))) return;
    code = gty_flat_epsg(ns == 'S' ? -zone : zone, r->crs, n);
    r->has_proj = code && gty_proj_from_epsg(&r->proj, code) == 0;
}

/* The .gi itself, or NULL. */
static uint8_t *gi_load(const char *path, size_t *np)
{
    /* The whole file, and small: a grid's .gi is tens of kilobytes.  The cap
       is what stops a file that is not one from being read into memory
       because it happened to be named like it. */
    enum { GI_MAX = 1 << 20 };
    char     gipath[1024];
    gty_file *f;
    int64_t  size;
    uint8_t *buf;

    if (snprintf(gipath, sizeof gipath, "%s.gi", path) >= (int)sizeof gipath)
        return NULL;
    f = gty_file_open_read(gipath);
    if (!f) return NULL;
    size = gty_file_size(f);
    if (size < 16 || size > GI_MAX) { gty_file_close(f); return NULL; }
    buf = gty_xmalloc((size_t)size);
    if (gty_file_pread(f, buf, (size_t)size, 0) != 0) {
        free(buf);
        buf = NULL;
    }
    gty_file_close(f);
    *np = (size_t)size;
    return buf;
}

/* The registry in it: "REG " and "VV  " sixteen bytes apart, then records of
 * 256 bytes, each a key and a value with a NUL after both.  The compound
 * document cuts a stream into sectors of 64 bytes or more and puts others
 * between them, so a record is looked for at every 64 bytes from the first
 * and not only every 256; what is there has to be a name in capitals.  A
 * record's own padding is zeros, which are not one.
 *
 * Where the grid lies is left out, being on the screen already. */
static void gi_registry(const uint8_t *buf, size_t n, gty_meta **m)
{
    static const char REG[] = "REG ", VV[] = "VV  ";
    size_t i, k;

    for (i = 0; i + 32 < n; i++)
        if (memcmp(buf + i, REG, 4) == 0 && memcmp(buf + i + 16, VV, 4) == 0)
            break;
    for (i += 32; i < n; i += 64) {
        const char *key = (const char *)buf + i;
        size_t      room = GTY_MIN(n - i, (size_t)256), v;

        for (k = 0; k < room && (isupper(buf[i + k]) || isdigit(buf[i + k]) ||
                                 buf[i + k] == '_'); k++) {}
        if (k < 3 || k >= room || buf[i + k] || isdigit(buf[i]) ||
            strncmp(key, "LOC_", 4) == 0) continue;
        for (v = ++k; v < room && buf[i + v] >= 0x20; v++) {}
        if (v < room && !buf[i + v]) gty_meta_addn(m, key, key + k, v - k);
    }
}

/* What the header says after its numbers: a label, the name of a map, codes
 * for a projection and three units, and the statistics.  From Geosoft's
 * description of the format; the statistics agree with the registry of the
 * grids that have both, and no label or code has been seen filled in, so the
 * codes are given as they stand. */
static void head_words(const uint8_t *p, gty_meta **m)
{
    static const struct { int at; const char *name; } I[] = {
        { 140, "PROJ" }, { 144, "UNITX" }, { 148, "UNITY" }, { 152, "UNITZ" }
    }, F[] = {
        { 160, "ZMIN" }, { 164, "ZMAX" }, { 168, "ZMED" }, { 172, "ZMEAN" }
    };
    double v = rdf64(p + 176);
    int    i, n = rds32(p + 156);

    gty_meta_addn(m, "LABEL", (const char *)p + 76, 48);
    gty_meta_addn(m, "MAPNO", (const char *)p + 124, 16);
    for (i = 0; i < GTY_COUNT(I); i++)
        if (rds32(p + I[i].at) > 0)
            gty_meta_addf(m, I[i].name, "%d", rds32(p + I[i].at));
    /* A writer that has not looked says there are none, or minus one, and
       zero or the dummy for the rest. */
    if (n <= 0) return;
    /* The .gi has the same figures to twice the digits. */
    for (i = 0; i < gty_meta_count(*m); i++)
        if (strcmp(gty_meta_key(*m, i), "ZMIN") == 0) return;
    gty_meta_addf(m, "NVPTS", "%d", n);
    for (i = 0; i < GTY_COUNT(F); i++) {
        double x = rdf32(p + F[i].at);

        if (finite_num(x) && x > DUMMY_F32 && !(x == 0.0 && F[i].at == 168))
            gty_meta_addf(m, F[i].name, "%.9g", x);
    }
    if (finite_num(v) && v > 0.0) gty_meta_addf(m, "ZVAR", "%.9g", v);
}

/* And the parameters, out of the .xml beside the grid.
 *
 * The .gi gives a name and no numbers -- it is an OLE compound document and
 * what is read out of it above is a string, not a projection.  So a grid
 * said "NAD83 / *Lambert Conic Conformal (2SP)" and could not place a
 * single coordinate, which is the worst of both: a system named confidently
 * on the status line and a readout that would not answer in degrees.
 *
 * Geosoft writes an ISO 19139 metadata sidecar beside the grid as well, and
 * that one carries the whole thing as WKT:
 *
 *     <gco:CharacterString>PROJCS["Lambert_Conic_Conformal_2SP",
 *     GEOGCS["GCS_North_American_1983",DATUM[...
 *
 * Found by looking for PROJCS and reading to its matching bracket rather
 * than by parsing XML, for the same reason the .gi is scanned rather than
 * walked: the thing wanted is unambiguous, and a parser for the container
 * would be many times the size of what it is used for.  If the text is not
 * there, or does not name a projection this transforms, nothing is set and
 * the grid keeps the name the .gi gave it -- which is where this started.
 *
 * Fills `p` and returns 1, or returns 0 having touched nothing.
 */
static int xml_proj(const char *path, gty_proj *p)
{
    enum { XML_MAX = 4 << 20 };

    char     xpath[1024];
    gty_file *f;
    int64_t  size;
    char    *buf;
    char    *start;
    size_t   n, i;
    int      depth = 0, ok = 0;

    if (snprintf(xpath, sizeof xpath, "%s.xml", path) >= (int)sizeof xpath)
        return 0;
    f = gty_file_open_read(xpath);
    if (!f) return 0;
    size = gty_file_size(f);
    if (size < 16 || size > XML_MAX) { gty_file_close(f); return 0; }
    n = (size_t)size;
    buf = gty_xmalloc(n + 1);
    if (gty_file_pread(f, buf, n, 0) != 0) {
        gty_file_close(f);
        free(buf);
        return 0;
    }
    gty_file_close(f);
    buf[n] = 0;

    start = strstr(buf, "PROJCS[");
    if (!start) start = strstr(buf, "GEOGCS[");
    if (start) {
        for (i = (size_t)(start - buf); i < n; i++) {
            if (buf[i] == '[') depth++;
            else if (buf[i] == ']' && --depth == 0) {
                buf[i + 1] = 0;
                ok = gty_proj_from_wkt(p, start) == 0;
                break;
            }
        }
    }
    free(buf);
    return ok;
}

/* Reads the header and says whether every field in it is possible.  This is
   the whole of the format detection, so it is deliberately unforgiving: a
   field that could be anything identifies nothing. */
static int read_head(const uint8_t *p, grd_head *g)
{
    uint32_t es = rd32(p);

    g->compressed = (es & 1024u) != 0;
    g->esize      = (int)(es & 1023u);
    if (es != (uint32_t)g->esize + (g->compressed ? 1024u : 0u)) return 0;
    if (g->esize != 1 && g->esize != 2 && g->esize != 4 && g->esize != 8)
        return 0;

    g->sf = rds32(p + 4);
    if (g->sf < 0 || g->sf > 3) return 0;

    g->ne = rds32(p + 8);
    g->nv = rds32(p + 12);
    if (g->ne <= 0 || g->nv <= 0) return 0;

    g->kx = rds32(p + 16);
    if (g->kx != 1 && g->kx != -1) return 0;

    g->de    = rdf64(p + 20);
    g->dv    = rdf64(p + 28);
    g->x0    = rdf64(p + 36);
    g->y0    = rdf64(p + 44);
    g->rot   = rdf64(p + 52);
    g->zbase = rdf64(p + 60);
    g->zmult = rdf64(p + 68);
    if (!(g->de > 0.0) || !(g->dv > 0.0)) return 0;
    if (!finite_num(g->x0) || !finite_num(g->y0)) return 0;
    if (!(g->rot > -360.0 && g->rot < 360.0)) return 0;
    if (!finite_num(g->zbase) || !finite_num(g->zmult) || g->zmult == 0.0)
        return 0;
    return 1;
}

int gty_grd_looks_like(const void *head, size_t n)
{
    const uint8_t *p = head;
    grd_head       g;

    if (n < HEADER + 4) return 0;
    if (!read_head(p, &g)) return 0;
    /* A compressed grid does have a signature -- at 512, where its first
       block starts -- and requiring it makes that case certain.  An
       uncompressed one has nothing but the header, which is why the checks
       above are as tight as they are. */
    if (g.compressed) return memcmp(p + HEADER, CMAGIC, 4) == 0;
    return 1;
}

/* --------------------------------------------------------------- the reader */

typedef struct {
    gty_file  *f;
    int64_t   ne, nv;
    int       compressed;
    int       rpb;            /* rows per block                          */
    int       nblocks;
    uint64_t *off;            /* nblocks + 1 offsets; the last is the end */
    size_t    maxcomp;        /* largest block as stored                  */
} grd_impl;

static int64_t rows_in(const grd_impl *im, int b)
{
    int64_t left = im->nv - (int64_t)b * im->rpb;
    return left < im->rpb ? left : im->rpb;
}

/* One block: the sentinel, two int32s nothing here needs, then a zlib
   stream.  `want` is what it must inflate to, which is the whole point of
   checking it -- a block that decodes short would otherwise leave the rows
   after it holding whatever the buffer held before. */
static int load_block(const grd_impl *im, int b, uint8_t *comp, uint8_t *out,
                      size_t want)
{
    uint64_t at  = im->off[b];
    size_t   len = (size_t)(im->off[b + 1] - at);

    if (len < 16) return -1;
    if (gty_file_pread(im->f, comp, len, at) != 0) return -1;
    if (memcmp(comp, SENTINEL, sizeof SENTINEL) != 0) return -1;
    return gty_inflate_zlib(comp + 16, len - 16, out, want) ==
           (int64_t)want ? 0 : -1;
}

/* One tile.
 *
 * The file counts its rows from the south and the raster model counts from
 * the north, so a tile walks the file backward.  Blocks are therefore
 * visited in descending order and each one exactly once, which is why a
 * single block buffer is enough and no state has to survive the call --
 * read_tile runs on the cache's worker threads.
 *
 * A block is whole rows, so a 256-wide tile inflates the full width of the
 * grid and keeps 256 columns of it.  For the 774x645 file this was written
 * against, twelve tiles inflate 132 blocks -- 8.4 MB to keep 2 -- and drawing
 * the whole raster costs 47 ms more than reading the same samples flat: 106
 * ms against 59 for an ERS copy of it, ten whole runs of each.
 *
 * It is the wrong trade for a grid tens of thousands of columns wide, where a
 * tile would inflate a hundred times what it keeps.  The fix then is a tile
 * as wide as the grid and as tall as a block, which makes the two units the
 * same thing; it should wait for a file that shows the problem rather than be
 * guessed at now, because it also makes a tile megabytes and that has a cost
 * of its own in the cache. */
static int grd_read_tile(gty_raster *r, int level, int64_t tx, int64_t ty,
                         float *dst)
{
    grd_impl *im = r->impl;
    int64_t   n = (int64_t)r->tile_w * r->tile_h;
    int64_t   x0 = tx * r->tile_w, y0 = ty * r->tile_h;
    int64_t   w = r->width - x0, y, i;
    uint8_t  *buf = NULL, *comp = NULL;
    int       held = -1, rc = -1;

    for (i = 0; i < n; i++) dst[i] = (float)NAN;
    if (level != 0) return -1;                 /* no pyramid: see gty_grd_open */
    if (x0 >= r->width || y0 >= r->height) return 0;
    if (w > r->tile_w) w = r->tile_w;
    if (w <= 0) return 0;

    if (im->compressed) {
        buf  = malloc((size_t)im->rpb * (size_t)im->ne * 4u);
        comp = malloc(im->maxcomp);
    } else {
        buf = malloc((size_t)w * 4u);
    }
    if (!buf || (im->compressed && !comp)) goto done;

    for (y = 0; y < r->tile_h && y0 + y < r->height; y++) {
        int64_t        frow = r->height - 1 - (y0 + y);
        const uint8_t *p;

        if (im->compressed) {
            int b = (int)(frow / im->rpb);

            if (b != held) {
                size_t want = (size_t)rows_in(im, b) * (size_t)im->ne * 4u;

                if (load_block(im, b, comp, buf, want) != 0) goto done;
                held = b;
            }
            p = buf + ((frow % im->rpb) * im->ne + x0) * 4;
        } else {
            uint64_t at = HEADER + (uint64_t)(frow * im->ne + x0) * 4u;

            if (gty_file_pread(im->f, buf, (size_t)w * 4u, at) != 0) goto done;
            p = buf;
        }
        for (i = 0; i < w; i++)
            dst[y * r->tile_w + i] = rdf32(p + i * 4);
    }
    rc = 0;
done:
    free(buf);
    free(comp);
    return rc;
}

static void grd_close(gty_raster *r)
{
    grd_impl *im;

    if (!r) return;
    im = r->impl;
    if (im) {
        gty_file_close(im->f);
        free(im->off);
        free(im);
    }
    free(r);
}

static const gty_raster_ops GRD_OPS = { grd_read_tile, grd_close, NULL, NULL };

/* ----------------------------------------------------------------- opening */

/* The block table: nblocks 64-bit file offsets at 528, one per block, and
   every one of them checked.  A table that walks backward or off the end of
   the file is how a wrong header turns into a read of something else. */
static int read_table(grd_impl *im, gty_file *f, int64_t size,
                      const char *path, char *err, int errsz)
{
    uint8_t *tab;
    size_t   nbytes = (size_t)im->nblocks * 8u;
    int      i, ok = -1;

    tab = malloc(nbytes);
    if (!tab) return -1;
    if (gty_file_pread(f, tab, nbytes, HEADER + 16) != 0) {
        seterr(err, errsz, "%s: the block table is past the end of the file",
               path);
        goto done;
    }
    im->off = gty_xcalloc((size_t)im->nblocks + 1, sizeof *im->off);
    for (i = 0; i < im->nblocks; i++) im->off[i] = rd64(tab + i * 8);
    im->off[im->nblocks] = (uint64_t)size;

    for (i = 0; i < im->nblocks; i++) {
        if (im->off[i] < HEADER + 16 + nbytes ||
            im->off[i] + 16 > (uint64_t)size ||
            im->off[i] >= im->off[i + 1]) {
            seterr(err, errsz,
                   "%s: block %d of %d says it is at %llu, which is not "
                   "somewhere in this file after the one before it",
                   path, i + 1, im->nblocks, (unsigned long long)im->off[i]);
            goto done;
        }
        if (im->off[i + 1] - im->off[i] > im->maxcomp)
            im->maxcomp = (size_t)(im->off[i + 1] - im->off[i]);
    }
    ok = 0;
done:
    free(tab);
    return ok;
}

gty_raster *gty_grd_open(const char *path, char *err, int errsz)
{
    uint8_t    head[HEADER + 16];
    grd_head   g;
    grd_impl  *im = NULL;
    gty_raster *r = NULL;
    gty_file   *f;
    int64_t    size;

    f = gty_file_open_read(path);
    if (!f) {
        char why[160];
        gty_file_why(path, why, (int)sizeof why);
        seterr(err, errsz, "cannot open %s: %s", path, why);
        return NULL;
    }
    size = gty_file_size(f);
    if (size < (int64_t)sizeof head ||
        gty_file_pread(f, head, sizeof head, 0) != 0 || !read_head(head, &g)) {
        seterr(err, errsz, "%s: not a Geosoft grid -- the header is short or "
                           "holds impossible sizes", path);
        goto fail;
    }

    /* What this reader does not do, said plainly and with the file's own
       numbers in it.  Every one of these is a form of the format that no
       file to hand uses, and guessing at one would be a picture that looks
       right and is not.  docs/GRD.md says what each would take. */
    if (g.esize != 4 || g.sf != 2) {
        seterr(err, errsz,
               "%s: samples are %d bytes of type %d; only 4-byte IEEE floats "
               "(ES 4, SF 2) have been checked against a real grid",
               path, g.esize, g.sf);
        goto fail;
    }
    if (g.kx != 1) {
        seterr(err, errsz,
               "%s: KX %d -- the vectors run down the columns, and this reads "
               "grids whose vectors are rows", path, g.kx);
        goto fail;
    }
    if (g.rot != 0.0) {
        seterr(err, errsz,
               "%s: the grid is turned %g degrees, which this does not place",
               path, g.rot);
        goto fail;
    }
    if (g.zbase != 0.0 || g.zmult != 1.0) {
        seterr(err, errsz,
               "%s: samples are scaled (ZBASE %g, ZMULT %g) and the scaling "
               "has not been checked against a grid that uses it",
               path, g.zbase, g.zmult);
        goto fail;
    }
    if (g.ne > INT64_MAX / g.nv / 4) {
        seterr(err, errsz, "%s: %lldx%lld floats is more than can be "
                           "addressed -- the header is wrong",
               path, (long long)g.ne, (long long)g.nv);
        goto fail;
    }

    r  = gty_xcalloc(1, sizeof *r);
    im = gty_xcalloc(1, sizeof *im);
    r->impl = im;
    r->ops  = &GRD_OPS;
    im->f   = f;
    im->ne  = g.ne;
    im->nv  = g.nv;
    im->compressed = g.compressed;

    if (g.compressed) {
        int ver = rds32(head + HEADER + 4);

        im->nblocks = rds32(head + HEADER + 8);
        im->rpb     = rds32(head + HEADER + 12);
        if (memcmp(head + HEADER, CMAGIC, 4) != 0 || ver != 2) {
            seterr(err, errsz,
                   "%s: the compressed grid is version %d, and this reads "
                   "version 2", path, ver);
            goto fail;
        }
        if (im->nblocks <= 0 || im->nblocks > MAX_BLOCKS || im->rpb <= 0 ||
            (int64_t)(im->nblocks - 1) * im->rpb >= g.nv ||
            (int64_t)im->nblocks * im->rpb < g.nv) {
            seterr(err, errsz,
                   "%s: %d blocks of %d rows do not make the %lld rows the "
                   "header claims", path, im->nblocks, im->rpb,
                   (long long)g.nv);
            goto fail;
        }
        if (read_table(im, f, size, path, err, errsz) != 0) goto fail;
    } else if (size < HEADER + g.ne * g.nv * 4) {
        seterr(err, errsz,
               "%s: %lldx%lld floats need %lld bytes and the file holds %lld",
               path, (long long)g.ne, (long long)g.nv,
               (long long)(HEADER + g.ne * g.nv * 4), (long long)size);
        goto fail;
    }

    r->width  = g.ne;
    r->height = g.nv;
    r->tile_w = OUT_TILE;
    r->tile_h = OUT_TILE;
    r->nbands = 1;
    r->band   = 0;
    r->dt     = GTY_DT_F32;
    snprintf(r->dtname, sizeof r->dtname, "float32");

    /* One level.  A Geosoft grid has no overview mechanism, so a zoomed-out
       view is drawn from full resolution -- the same answer, and for the same
       reason, as ERS and an overview-less GeoTIFF.  `:h formats` says what to
       convert to when that is too slow. */
    gty_raster_derive_levels(r, 1);

    r->has_nodata = 1;
    r->nodata     = (double)DUMMY_F32;

    /* X0 and Y0 are the center of the first sample of the first vector, and
       the first vector is the southernmost -- so the origin is a corner
       walked half a cell out and the height of the grid up, and the rows are
       read back to front. */
    gty_gt_identity(&r->gt);
    r->gt.a[0] = g.x0 - g.de / 2.0;
    r->gt.a[1] = g.de;
    r->gt.a[2] = 0.0;
    r->gt.a[3] = g.y0 + ((double)g.nv - 0.5) * g.dv;
    r->gt.a[4] = 0.0;
    r->gt.a[5] = -g.dv;

    /* The header has room for a projection and every published grid leaves
       it empty; the coordinate system travels in the .gi beside the file
       instead, which is where this looks.  Nothing is guessed: either the
       companion names a system or the grid is unreferenced, and an
       unreferenced grid still pans, zooms and reads values. */
    r->crs[0] = 0;
    {
        size_t   gn = 0;
        uint8_t *gi = gi_load(path, &gn);

        if (gi) {
            gi_crs(gi, gn, r->crs, sizeof r->crs);
            gi_registry(gi, gn, &r->meta);
            free(gi);
        }
    }
    head_words(head, &r->meta);
    {
        char name[1024];

        if (snprintf(name, sizeof name, "%s.gi", path) < (int)sizeof name)
            gty_raster_beside(r, name);
        if (snprintf(name, sizeof name, "%s.xml", path) < (int)sizeof name)
            gty_raster_beside(r, name);
    }
    /* The .gi names the system; the .xml beside it spells the system out.
       With both, a Geosoft grid places a coordinate instead of only saying
       what it would have been placed in. */
    if (xml_proj(path, &r->proj)) {
        r->has_proj = 1;
        if (!r->crs[0])
            snprintf(r->crs, sizeof r->crs, "%s", r->proj.name);
    } else {
        code_from_name(r);
    }

    /* The whole path as well as the basename: the name is for the status
       line and the path is what opens the file a second time, which is what
       reloading a rewritten file needs. */
    gty_utf8_copy_str(r->name, sizeof r->name, gty_path_basename(path));
    snprintf(r->path, sizeof r->path, "%s", path);
    if (g.compressed)
        snprintf(r->detail, sizeof r->detail,
                 "Geosoft grid, %d blocks of %d rows, deflate",
                 im->nblocks, im->rpb);
    else
        snprintf(r->detail, sizeof r->detail, "Geosoft grid, uncompressed");
    return r;

fail:
    if (r) {
        free(im->off);
        free(im);
        free(r);
    }
    gty_file_close(f);
    return NULL;
}
