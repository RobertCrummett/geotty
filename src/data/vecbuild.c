#include "data/vecbuild.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/raster.h"
#include "platform/platform.h"
#include "util/util.h"

/* Beyond any position on this planet in any unit; see gty_xyz_open, which has
   the argument for the number. */
#define VB_FAR 1e12

/* What the table of values may take.  Forty-eight columns over a file of
   short lines is the case that matters: the text is bounded and the table it
   describes is up to fifty times the size. */
#define VB_MAX_TABLE (4LL * 1024 * 1024 * 1024)

void gty_vb_free(gty_vecbuild *b)
{
    int i;

    free(b->x);
    free(b->y);
    free(b->z);
    free(b->feat);
    for (i = 0; i < b->nf; i++) free(b->col[i]);
    memset(b, 0, sizeof *b);
}

/* ----------------------------------------------------------- the geometry */

static void push(gty_vecbuild *b, double x, double y, double z)
{
    if (b->npts == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 1024;
        b->x = gty_xrealloc(b->x, (size_t)b->cap * sizeof *b->x);
        b->y = gty_xrealloc(b->y, (size_t)b->cap * sizeof *b->y);
        b->z = gty_xrealloc(b->z, (size_t)b->cap * sizeof *b->z);
    }
    if (fabs(x) <= VB_FAR && fabs(y) <= VB_FAR) b->placed++;
    else x = y = NAN;                      /* NaN fails the test above too */
    b->x[b->npts] = x;
    b->y[b->npts] = y;
    b->z[b->npts] = (float)z;
    b->npts++;
}

static void feature(gty_vecbuild *b)
{
    gty_vfeature *ft;

    if (b->nfeat == b->fcap) {
        b->fcap = b->fcap ? b->fcap * 2 : 256;
        b->feat = gty_xrealloc(b->feat, (size_t)b->fcap * sizeof *b->feat);
    }
    ft = &b->feat[b->nfeat++];
    ft->first = b->npts;
    ft->n = 0;
    ft->id = b->rec;
}

void gty_vb_point(gty_vecbuild *b, double x, double y, double z)
{
    /* A feature each, including the points of one multipoint.  Whether
       consecutive points are joined is one flag for the whole dataset, so a
       multipoint kept as one feature would be drawn as a path in any file
       that also holds a line. */
    feature(b);
    push(b, x, y, z);
    b->feat[b->nfeat - 1].n = 1;
    b->in_path = 0;
}

void gty_vb_path(gty_vecbuild *b)
{
    b->in_path = 0;
}

void gty_vb_vertex(gty_vecbuild *b, double x, double y, double z)
{
    /* The feature is made by its first vertex, so an empty path -- which
       every one of these formats allows -- leaves nothing behind. */
    if (!b->in_path) {
        feature(b);
        b->in_path = 1;
        b->paths = 1;
    }
    push(b, x, y, z);
    b->feat[b->nfeat - 1].n++;
}

/* ------------------------------------------------------------- the values */

int gty_vb_field(gty_vecbuild *b, const char *name)
{
    char cut[GTY_VEC_NAMELEN];
    int  i;

    gty_utf8_copy_str(cut, sizeof cut, name);
    for (i = 0; i < b->nf; i++)
        if (strcmp(b->name[i], cut) == 0) return i;
    if (b->nf >= GTY_VEC_MAXFIELDS) { b->dropped = 1; return -1; }
    memcpy(b->name[b->nf], cut, sizeof cut);
    return b->nf++;
}

/* Values [from, to) of one column.  Points between the last one written and
   `from` had no value in this field, and get NaN rather than nought. */
static void fill(gty_vecbuild *b, int f, int64_t from, int64_t to, double v)
{
    int64_t i;

    if (to > b->room[f]) {
        int64_t want = b->cap, all = 0;
        int     k;

        for (k = 0; k < b->nf; k++) all += b->room[k];
        if ((all + want) * (int64_t)sizeof(float) > VB_MAX_TABLE)
            b->too_big = 1;
        if (b->too_big) return;
        b->col[f] = gty_xrealloc(b->col[f], (size_t)want * sizeof(float));
        b->room[f] = want;
    }
    for (i = b->have[f]; i < from; i++) b->col[f][i] = (float)NAN;
    for (i = from; i < to; i++) b->col[f][i] = (float)v;
    if (to > b->have[f]) b->have[f] = to;
}

void gty_vb_set(gty_vecbuild *b, int field, double v)
{
    if (field < 0 || field >= b->nf) return;
    b->pend[field] = v;
    b->pending[field] = 1;
}

void gty_vb_set_last(gty_vecbuild *b, int field, double v)
{
    if (field < 0 || field >= b->nf || b->npts < 1) return;
    fill(b, field, b->npts - 1, b->npts, v);
}

void gty_vb_end_record(gty_vecbuild *b)
{
    int i;

    /* Held until here because a file may put the values before the geometry
       or after it, and GeoJSON written by hand does both. */
    for (i = 0; i < b->nf; i++) {
        if (b->pending[i] && b->npts > b->rec_first)
            fill(b, i, b->rec_first, b->npts, b->pend[i]);
        b->pending[i] = 0;
    }
    b->rec_first = b->npts;
    b->in_path = 0;
    if (b->rec < INT32_MAX) b->rec++;
}

/* ------------------------------------------------------------- finishing */

/* Which field to show first: one that says something.
 *
 * The first column of a table exported from a GIS is its record number, and
 * after that come flags that hold one value throughout.  The first is a
 * picture of the order the file was written in and the second is one flat
 * color -- both are there to be chosen with :band, and neither is what
 * anybody opened the file to see. */
static int first_worth_showing(const gty_vector *v)
{
    int f, varies_at = -1;

    for (f = 0; f < v->nfields; f++) {
        const float *c = v->val + (size_t)f * (size_t)v->npts;
        double  prev = 0.0, step = 0.0;
        int64_t k, steps = 0;
        int     any = 0, even = 1;

        for (k = 0; k < v->npts; k++) {
            double d;

            if (!isfinite(c[k])) continue;
            if (!any) { prev = c[k]; any = 1; continue; }
            d = c[k] - prev;
            if (d == 0.0) continue;
            if (steps++ == 0) step = d;
            else if (d != step) { even = 0; break; }
            prev = c[k];
        }
        if (!steps) continue;
        if (varies_at < 0) varies_at = f;
        if (!even || steps < 2) return f;
    }
    return varies_at < 0 ? 0 : varies_at;
}

gty_raster *gty_vb_finish(gty_vecbuild *b, const char *path, const char *what,
                          const char *zname, const char *crs,
                          const char *note, char *err, int errsz)
{
    gty_vector *v;
    int64_t     i;
    int         f, nf, use_z = 0, table;

    if (b->too_big) {
        snprintf(err, (size_t)errsz,
                 "%s: %lld points with %d fields each is past what this holds "
                 "in memory -- ogr2ogr -select FIELD,FIELD keeps the ones "
                 "wanted", path, (long long)b->npts, b->nf);
        gty_vb_free(b);
        return NULL;
    }
    if (b->placed < 1) {
        snprintf(err, (size_t)errsz,
                 "%s: %s with no points, lines or polygons in it%s%s", path,
                 what, note[0] ? " -- " : "", note);
        gty_vb_free(b);
        return NULL;
    }

    /* Heights are a field if any of them is not nought: Google Earth and
       ogr2ogr both write ",0" after every position of a flat drawing. */
    for (i = 0; i < b->npts && !use_z; i++)
        use_z = isfinite(b->z[i]) && b->z[i] != 0.0f;
    if (b->nf >= GTY_VEC_MAXFIELDS && use_z) { use_z = 0; b->dropped = 1; }
    for (f = 0; f < b->nf && use_z; f++)
        if (strcmp(b->name[f], zname) == 0) use_z = 0;

    table = b->nf;
    nf = table + use_z;
    v = gty_vector_create(b->npts, b->nfeat, nf > 0 ? nf : 1);
    if (!v) {                             /* only for a count that is not one */
        snprintf(err, (size_t)errsz, "%s: could not be held in memory", path);
        gty_vb_free(b);
        return NULL;
    }
    memcpy(v->x, b->x, (size_t)b->npts * sizeof *v->x);
    memcpy(v->y, b->y, (size_t)b->npts * sizeof *v->y);
    memcpy(v->feat, b->feat, (size_t)b->nfeat * sizeof *v->feat);
    v->lines = b->paths;

    for (f = 0; f < table; f++) {
        float *dst = v->val + (size_t)f * (size_t)b->npts;

        memcpy(v->name[f], b->name[f], GTY_VEC_NAMELEN);
        if (b->have[f]) memcpy(dst, b->col[f],
                               (size_t)b->have[f] * sizeof *dst);
        for (i = b->have[f]; i < b->npts; i++) dst[i] = (float)NAN;
        free(b->col[f]);                 /* so the two are not held together */
        b->col[f] = NULL;
    }
    if (use_z) {
        gty_utf8_copy_str(v->name[table], GTY_VEC_NAMELEN, zname);
        memcpy(v->val + (size_t)table * (size_t)b->npts, b->z,
               (size_t)b->npts * sizeof *b->z);
    }
    if (nf == 0) snprintf(v->name[0], GTY_VEC_NAMELEN, "position");

    snprintf(v->crs, sizeof v->crs, "%s", crs);
    gty_vector_finish(v);
    v->field = first_worth_showing(v);
    snprintf(v->detail, sizeof v->detail,
             "%s, %lld point%s in %lld %s%s, %d field%s%s%s%s", what,
             (long long)b->npts, b->npts == 1 ? "" : "s",
             (long long)b->nfeat, b->paths ? "line" : "shape",
             b->nfeat == 1 ? "" : "s", nf, nf == 1 ? "" : "s", b->dropped ? " (more not read)" : "",
             note[0] ? " -- " : "", note);
    gty_vb_free(b);
    return gty_vector_as_raster(v, path, err, errsz);
}

/* ------------------------------------------------------------ the text */

char *gty_text_slurp(const char *path, const char **text, size_t *len,
                     char *err, int errsz)
{
    gty_file *f = gty_file_open_read(path);
    int64_t   size;
    char     *buf;

    if (!f) {
        char why[160];
        gty_file_why(path, why, (int)sizeof why);
        snprintf(err, (size_t)errsz, "cannot open %s: %s", path, why);
        return NULL;
    }
    size = gty_file_size(f);
    if (size <= 0 || size > (int64_t)GTY_TEXT_MAX) {
        snprintf(err, (size_t)errsz,
                 "%s: %lld MB of text, and 512 is what this reads whole -- "
                 "ogr2ogr -spat XMIN YMIN XMAX YMAX cuts out a part", path,
                 (long long)(size / (1024 * 1024)));
        gty_file_close(f);
        return NULL;
    }
    buf = gty_xmalloc((size_t)size + 1);
    if (gty_file_pread(f, buf, (size_t)size, 0) != 0) {
        snprintf(err, (size_t)errsz, "%s: could not be read", path);
        gty_file_close(f);
        free(buf);
        return NULL;
    }
    gty_file_close(f);
    buf[size] = 0;
    *text = buf;
    *len = (size_t)size;
    if (size >= 3 && memcmp(buf, "\xef\xbb\xbf", 3) == 0) {
        *text += 3;
        *len -= 3;
    }
    return buf;
}

const char *gty_text_scan_number(const char *p, const char *end, double *out)
{
    static const double TEN[] = {
        1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
        1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22
    };
    const char *q = p;
    char       *stop;
    uint64_t    all = 0;
    int         digits = 0, places = 0;

    if (q < end && (*q == '-' || *q == '+')) q++;
    for (; q < end && *q >= '0' && *q <= '9'; q++, digits++)
        if (digits < 19) all = all * 10 + (uint64_t)(*q - '0');
    if (q < end && *q == '.')
        for (q++; q < end && *q >= '0' && *q <= '9'; q++, digits++, places++)
            if (digits < 19) all = all * 10 + (uint64_t)(*q - '0');
    if (!digits) return p;

    /* The ordinary number, exactly.  When the digits make an integer a double
       holds and the power of ten is one a double holds, the quotient is
       rounded once and so is the nearest double: what strtod answers, sooner.
       Opening a 93 MB GeoJSON of 6,979,331 points took 3.8 seconds through
       strtod and takes 2.0 with this in front of it.  Clinger, "How to read floating point numbers accurately". */
    if (digits <= 19 && all <= (1ULL << 53) && places <= 22 &&
        (q == end || (*q != 'e' && *q != 'E' && *q != 'x' && *q != 'X' &&
                      *q != 'd' && *q != 'D'))) {
        *out = (double)all / TEN[places];
        if (*p == '-') *out = -*out;
        return q;
    }
    if (q < end && (*q == 'e' || *q == 'E')) {
        const char *e = q + 1;

        if (e < end && (*e == '-' || *e == '+')) e++;
        if (e < end && *e >= '0' && *e <= '9') {
            while (e < end && *e >= '0' && *e <= '9') e++;
            q = e;
        }
    }
    *out = strtod(p, &stop);
    /* strtod knows spellings this does not -- 0x10 is sixteen to it -- and
       where the two disagree about the extent it is not a number here. */
    return stop == q ? q : p;
}

int gty_text_number(const char *s, size_t n, double *out)
{
    const char *end = s + n;

    while (s < end && (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n'))
        s++;
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' ||
                       end[-1] == '\n')) end--;
    return s < end && gty_text_scan_number(s, end, out) == end;
}
