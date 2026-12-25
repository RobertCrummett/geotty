/* surfer.c -- Golden Software Surfer's three grids, all of them called .grd.
 *
 * Written from the grid format descriptions in the Surfer help.  DSAA is
 * text, DSBB (Surfer 6) is 16-bit dimensions and float32, DSRB (Surfer 7) is
 * tagged sections and float64.  They share two habits that a raster reader
 * has to undo: the first row is the southernmost, and the limits are those of
 * the outer *nodes*, which are pixel centers, so the edge of the raster is
 * half a cell outside them.
 */
#include "data/flat.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "util/util.h"

#define BLANK 1.70141e38

int gty_surfer_looks_like(const void *head, size_t n)
{
    return n >= 4 && (memcmp(head, "DSAA", 4) == 0 ||
                      memcmp(head, "DSBB", 4) == 0 ||
                      memcmp(head, "DSRB", 4) == 0);
}

static uint32_t le(const uint8_t *p, int n)
{
    uint32_t v = 0;

    while (n--) v = v << 8 | p[n];
    return v;
}

static double lef64(const uint8_t *p)
{
    uint64_t u = (uint64_t)le(p + 4, 4) << 32 | le(p, 4);
    double   d;

    memcpy(&d, &u, 8);
    return d;
}

typedef struct {
    int64_t nx, ny, off;
    double  x0, y0, dx, dy;         /* the southwest node, and the spacing */
    double  blank;
    int     blank_is_exact;
    double  z0, z1;
    double  turned;                 /* degrees, and version 7 only         */
    int     traces;                 /* and faults, likewise                */
} surfer;

/* Limits to spacing.  One node has a position and no spacing, and is left
   unplaced rather than given one. */
static void from_limits(surfer *s, const double v[4])
{
    s->x0 = v[0];
    s->y0 = v[2];
    s->dx = s->nx > 1 ? (v[1] - v[0]) / (double)(s->nx - 1) : 0.0;
    s->dy = s->ny > 1 ? (v[3] - v[2]) / (double)(s->ny - 1) : 0.0;
}

/* DSAA, columns and rows, x limits, y limits, z limits, then the numbers. */
static int read_dsaa(const char *path, surfer *s, char *err, int errsz)
{
    char       *text = gty_flat_head(path, 4096, err, errsz);
    const char *p;
    double      v[8];
    int         i;

    if (!text) return -1;
    p = text + 4;
    for (i = 0; i < 8; i++) {
        size_t n;

        p += strspn(p, " \t\r\n");
        n = strcspn(p, " \t\r\n");
        if (!n || gty_flat_num(p, n, &v[i]) != 0) {
            snprintf(err, (size_t)errsz, "%s: a Surfer text grid whose header "
                     "stops or is not numbers -- after DSAA come the size and "
                     "the x, y and z limits", path);
            free(text);
            return -1;
        }
        p += n;
    }
    s->nx  = fabs(v[0]) < 1e9 ? (int64_t)v[0] : 0;
    s->ny  = fabs(v[1]) < 1e9 ? (int64_t)v[1] : 0;
    s->off = p - text;
    from_limits(s, v + 2);
    s->z0 = v[6];
    s->z1 = v[7];
    free(text);
    return 0;
}

static int read_dsbb(gty_file *f, surfer *s)
{
    uint8_t b[56];
    double  v[6];
    int     i;

    if (gty_file_pread(f, b, sizeof b, 0) != 0) return -1;
    s->nx  = (int16_t)le(b + 4, 2);
    s->ny  = (int16_t)le(b + 6, 2);
    s->off = 56;
    for (i = 0; i < 6; i++) v[i] = lef64(b + 8 + 8 * i);
    from_limits(s, v);
    s->z0 = v[4];
    s->z1 = v[5];
    return 0;
}

/* Sections of a four-byte tag, a four-byte length and that many bytes.  The
   grid section comes before the data one, and fault traces after it; anything
   newer is stepped over.  Sixty-four is a bound on a damaged file and not on a real
   one, which has three or four. */
static int read_dsrb(gty_file *f, surfer *s)
{
    uint64_t at = 0;
    int      i, have = 0;

    for (i = 0; i < 64; i++) {
        uint8_t  t[8], b[72];
        uint32_t len;

        if (gty_file_pread(f, t, 8, at) != 0) break;    /* the end */
        len = le(t + 4, 4);
        at += 8;
        if (memcmp(t, "FLTI", 4) == 0) {
            if (len >= 4 && gty_file_pread(f, b, 4, at) == 0)
                s->traces = (int32_t)le(b, 4);
        } else if (s->off) {
            /* The samples are found, and nothing past them moves them. */
        } else if (memcmp(t, "DSRB", 4) == 0) {
            if (len < 4 || gty_file_pread(f, b, 4, at) != 0) return -1;
            s->blank_is_exact = le(b, 4) >= 2;
        } else if (memcmp(t, "GRID", 4) == 0) {
            if (len < 72 || gty_file_pread(f, b, 72, at) != 0) return -1;
            s->ny    = (int32_t)le(b, 4);
            s->nx    = (int32_t)le(b + 4, 4);
            s->x0    = lef64(b + 8);
            s->y0    = lef64(b + 16);
            s->dx    = lef64(b + 24);
            s->dy    = lef64(b + 32);
            s->z0    = lef64(b + 40);
            s->z1    = lef64(b + 48);
            s->turned = lef64(b + 56);
            s->blank = lef64(b + 64);
            have = 1;
        } else if (memcmp(t, "DATA", 4) == 0) {
            if (!have) return -1;
            s->off = (int64_t)at;       /* and on, for faults after them */
        }
        at += len;
    }
    return s->off ? 0 : -1;
}

gty_raster *gty_surfer_open(const char *path, char *err, int errsz)
{
    gty_file   *f = gty_file_open_read(path);
    float      *mem = NULL;
    uint8_t     magic[4];
    gty_flat    g = { GTY_CELL_F32, 0, 0, 0, 0, 0 };
    surfer      s = { 0 };
    gty_raster *r;
    const char *what = "text";

    s.blank = BLANK;
    if (!f || gty_file_pread(f, magic, 4, 0) != 0) {
        snprintf(err, (size_t)errsz, "%s: could not be read", path);
        goto fail;
    }
    if (magic[2] == 'A') {
        if (read_dsaa(path, &s, err, errsz) != 0) goto fail;
    } else {
        int seven = magic[2] == 'R';

        what = seven ? "version 7" : "version 6";
        if (seven) g.cell = GTY_CELL_F64;
        if ((seven ? read_dsrb(f, &s) : read_dsbb(f, &s)) != 0) {
            snprintf(err, (size_t)errsz, "%s: a Surfer grid that stops before "
                     "its samples -- the header is cut short or damaged",
                     path);
            goto fail;
        }
    }
    if (gty_flat_layout(&g, GTY_BSQ, s.nx, s.ny, 1, path, err, errsz) != 0)
        goto fail;
    if (magic[2] == 'A') {
        mem = gty_flat_read_text(f, (uint64_t)s.off, s.nx * s.ny, path,
                                 err, errsz);
        if (!mem) goto fail;
        gty_file_close(f);
        f = NULL;
        s.off = 0;
    }
    /* The last row stored is the top one. */
    g.off = s.off + (s.ny - 1) * g.row;
    g.row = -g.row;

    r = gty_flat_raster(path, path, f, mem, &g, s.nx, s.ny, 1, err, errsz);
    if (!r) return NULL;
    r->has_nodata = 1;
    r->nodata = s.blank;
    /* Surfer calls a node blank at or above the value, except that version 2
       of the binary form made it an equality. */
    if (!s.blank_is_exact) gty_flat_blank_from(r, s.blank);
    if (s.dx > 0.0 && s.dy > 0.0 && isfinite(s.dx) && isfinite(s.dy) &&
        isfinite(s.x0) && isfinite(s.y0)) {
        r->gt.a[0] = s.x0 - s.dx / 2;
        r->gt.a[1] = s.dx;
        r->gt.a[2] = 0;
        r->gt.a[3] = s.y0 + ((double)s.ny - 0.5) * s.dy;
        r->gt.a[4] = 0;
        r->gt.a[5] = -s.dy;
    }
    gty_flat_prj(r, path);
    snprintf(r->detail, sizeof r->detail, "Surfer grid, %s", what);
    if (mem) snprintf(r->dtname, sizeof r->dtname, "text");
    /* All that any of the three has room to say.  The limits are the whole
       grid's, where the range on screen may be an estimate. */
    if (isfinite(s.z0) && isfinite(s.z1) && s.z0 <= s.z1 && s.z1 < BLANK)
        gty_meta_addf(&r->meta, "z limits", "%.9g to %.9g", s.z0, s.z1);
    if (s.turned != 0.0 && isfinite(s.turned))
        gty_meta_addf(&r->meta, "rotation", "%g degrees, which is not applied",
                      s.turned);
    if (s.traces > 0)
        gty_meta_addf(&r->meta, "fault traces", "%d, which are not drawn",
                      s.traces);
    return r;

fail:
    gty_file_close(f);
    return NULL;
}
