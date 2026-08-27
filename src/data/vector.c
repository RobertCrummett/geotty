#include "data/vector.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/raster.h"
#include "platform/platform.h"
#include "util/util.h"

sc_vector *sc_vector_create(int64_t npts, int64_t nfeat, int nfields)
{
    sc_vector *v;

    if (npts <= 0 || nfeat <= 0 || nfields < 1) return NULL;
    if (nfields > SC_VEC_MAXFIELDS) nfields = SC_VEC_MAXFIELDS;

    v = sc_xcalloc(1, sizeof *v);
    v->x = sc_xcalloc((size_t)npts, sizeof *v->x);
    v->y = sc_xcalloc((size_t)npts, sizeof *v->y);
    v->val = sc_xcalloc((size_t)npts * (size_t)nfields, sizeof *v->val);
    v->feat = sc_xcalloc((size_t)nfeat, sizeof *v->feat);
    v->npts = npts;
    v->nfeat = nfeat;
    v->nfields = nfields;
    return v;
}

void sc_vector_free(sc_vector *v)
{
    if (!v) return;
    free(v->x);
    free(v->y);
    free(v->val);
    free(v->feat);
    free(v);
}

float sc_vector_value(const sc_vector *v, int f, int64_t i)
{
    if (!v || f < 0 || f >= v->nfields || i < 0 || i >= v->npts)
        return (float)NAN;
    return v->val[(size_t)f * (size_t)v->npts + (size_t)i];
}

/* The median of a sample, by insertion sort.
 *
 * A median rather than a mean, because one feature that jumps across the
 * survey -- a flight line joined to the next without a break, which is how
 * several published files are written -- drags a mean by orders of magnitude
 * and would set the working resolution from a gap rather than from the data.
 * Sorting at most this many is why it is an insertion sort. */
#define SPACING_SAMPLE 4096

static double median_of(double *d, int n)
{
    int i, j;

    if (n < 1) return 0.0;
    for (i = 1; i < n; i++) {
        double k = d[i];
        for (j = i - 1; j >= 0 && d[j] > k; j--) d[j + 1] = d[j];
        d[j + 1] = k;
    }
    return d[n / 2];
}

void sc_vector_finish(sc_vector *v)
{
    static double gap[SPACING_SAMPLE];
    int64_t i, k;
    int     f, ngap = 0;
    int     first = 1;

    if (!v) return;

    v->extent.xmin = v->extent.ymin = 0.0;
    v->extent.xmax = v->extent.ymax = 0.0;
    for (i = 0; i < v->npts; i++) {
        double x = v->x[i], y = v->y[i];
        if (!isfinite(x) || !isfinite(y)) continue;
        if (first) {
            v->extent.xmin = v->extent.xmax = x;
            v->extent.ymin = v->extent.ymax = y;
            first = 0;
        } else {
            if (x < v->extent.xmin) v->extent.xmin = x;
            if (x > v->extent.xmax) v->extent.xmax = x;
            if (y < v->extent.ymin) v->extent.ymin = y;
            if (y > v->extent.ymax) v->extent.ymax = y;
        }
    }

    for (f = 0; f < v->nfields; f++) {
        double lo = 0.0, hi = 0.0;
        int    any = 0;

        for (i = 0; i < v->npts; i++) {
            float s = v->val[(size_t)f * (size_t)v->npts + (size_t)i];
            if (!isfinite(s)) continue;
            if (!any) { lo = hi = (double)s; any = 1; }
            else if ((double)s < lo) lo = (double)s;
            else if ((double)s > hi) hi = (double)s;
        }
        v->fmin[f] = any ? lo : 0.0;
        v->fmax[f] = any ? hi : 1.0;
    }

    /* Spacing: the gap between consecutive readings along a feature, sampled
       across the whole file rather than taken from the first feature, which
       on a survey flown out and back is the shortest line there is. */
    for (k = 0; k < v->nfeat && ngap < SPACING_SAMPLE; k++) {
        const sc_vfeature *ft = &v->feat[k];
        int64_t step = ft->n > 64 ? ft->n / 64 : 1;

        for (i = 1; i < ft->n && ngap < SPACING_SAMPLE; i += step) {
            int64_t a = ft->first + i - 1, b = ft->first + i;
            double  dx = v->x[b] - v->x[a], dy = v->y[b] - v->y[a], d;

            if (!isfinite(dx) || !isfinite(dy)) continue;
            d = sqrt(dx * dx + dy * dy);
            if (d > 0.0) gap[ngap++] = d;
        }
    }
    v->spacing = median_of(gap, ngap);

    /* Loose readings have no along-feature gap to measure, and a survey of
       one point has no extent either.  A hundredth of the long side is a
       working resolution for both: fine enough that zooming in reaches
       individual stations, coarse enough that the pyramid is not absurd. */
    if (!(v->spacing > 0.0)) {
        double w = v->extent.xmax - v->extent.xmin;
        double h = v->extent.ymax - v->extent.ymin;
        double s = (w > h ? w : h) / 1000.0;
        v->spacing = s > 0.0 ? s : 1.0;
    }
    if (v->field < 0 || v->field >= v->nfields) v->field = 0;
}

/* ------------------------------------------------------------- the face */

/* Nothing on a grid, and it says so in the one way the renderer already
   understands.  Every pixel of the picture comes from drawing the geometry
   instead; see sc_render_vector. */
static int vec_read_tile(sc_raster *r, int level, int64_t tx, int64_t ty,
                         float *dst)
{
    int64_t i, n = (int64_t)r->tile_w * r->tile_h;

    (void)level; (void)tx; (void)ty;
    for (i = 0; i < n; i++) dst[i] = (float)NAN;
    return 0;
}

static void vec_close(sc_raster *r)
{
    sc_vector_free(r->vec);
    r->vec = NULL;
}

static int vec_select_band(sc_raster *r, int band)
{
    if (!r->vec || band < 0 || band >= r->vec->nfields) return -1;
    r->vec->field = band;
    r->has_range = 1;
    r->vmin = r->vec->fmin[band];
    r->vmax = r->vec->fmax[band];
    return 0;
}

static const char *vec_band_name(const sc_raster *r, int band)
{
    if (!r->vec || band < 0 || band >= r->vec->nfields) return NULL;
    return r->vec->name[band];
}

static const sc_raster_ops VECTOR_OPS = {
    vec_read_tile, vec_close, vec_select_band, vec_band_name
};

sc_vector *sc_raster_vector(const sc_raster *r)
{
    return (r && r->ops == &VECTOR_OPS) ? r->vec : NULL;
}

sc_raster *sc_vector_as_raster(sc_vector *v, const char *path,
                               char *err, int errsz)
{
    sc_raster *r;
    double     w, h, cell;
    int64_t    gw, gh;

    if (!v) return NULL;
    if (v->npts < 1 || v->nfeat < 1) {
        snprintf(err, (size_t)errsz, "%s: no readings in it", path);
        sc_vector_free(v);
        return NULL;
    }
    w = v->extent.xmax - v->extent.xmin;
    h = v->extent.ymax - v->extent.ymin;
    if (!(w > 0.0) && !(h > 0.0)) {
        /* Every reading at one place.  It is a real file and a real mistake,
           and a viewer cannot frame a point: fitting divides by the extent. */
        snprintf(err, (size_t)errsz,
                 "%s: every one of its %lld readings is at the same place, "
                 "so there is nothing to frame",
                 path, (long long)v->npts);
        sc_vector_free(v);
        return NULL;
    }

    /* One raster pixel is one reading apart on the ground, so that a fitted
       view frames the survey and 1:1 puts one reading in one screen pixel.
       Bounded because a survey a thousand kilometres across sampled every
       tenth of a metre would otherwise ask for a grid with more pixels than
       an int64 has, and the pyramid is built from these numbers. */
    cell = v->spacing;
    for (;;) {
        gw = (int64_t)((w > 0.0 ? w : cell) / cell) + 1;
        gh = (int64_t)((h > 0.0 ? h : cell) / cell) + 1;
        if (gw <= 1000000 && gh <= 1000000) break;
        cell *= 2.0;
    }
    if (gw < 2) gw = 2;
    if (gh < 2) gh = 2;

    r = sc_xcalloc(1, sizeof *r);
    r->width = gw;
    r->height = gh;
    r->tile_w = r->tile_h = 256;
    sc_raster_derive_levels(r,
        sc_raster_auto_levels(gw, gh, r->tile_w, r->tile_h));
    r->dt = SC_DT_F32;
    snprintf(r->dtname, sizeof r->dtname, "float32");
    r->has_nodata = 0;

    /* North up, origin at the top-left corner of the top-left pixel. */
    sc_gt_identity(&r->gt);
    r->gt.a[0] = v->extent.xmin;
    r->gt.a[1] = cell;
    r->gt.a[3] = v->extent.ymax;
    r->gt.a[5] = -cell;

    snprintf(r->crs, sizeof r->crs, "%s", v->crs);
    r->proj = v->proj;
    r->has_proj = v->has_proj;
    r->nbands = v->nfields;
    r->band = v->field;
    r->has_range = 1;
    r->vmin = v->fmin[v->field];
    r->vmax = v->fmax[v->field];
    sc_utf8_copy_str(r->name, sizeof r->name, sc_path_basename(path));
    snprintf(r->path, sizeof r->path, "%s", path);
    snprintf(r->detail, sizeof r->detail, "%s", v->detail);
    r->ops = &VECTOR_OPS;
    r->vec = v;
    return r;
}
