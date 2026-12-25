#include "data/vector.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/raster.h"
#include "platform/platform.h"
#include "util/util.h"

gty_vector *gty_vector_create(int64_t npts, int64_t nfeat, int nfields)
{
    gty_vector *v;

    if (npts <= 0 || nfeat <= 0 || nfields < 1) return NULL;
    if (nfields > GTY_VEC_MAXFIELDS) nfields = GTY_VEC_MAXFIELDS;

    v = gty_xcalloc(1, sizeof *v);
    v->x = gty_xcalloc((size_t)npts, sizeof *v->x);
    v->y = gty_xcalloc((size_t)npts, sizeof *v->y);
    v->val = gty_xcalloc((size_t)npts * (size_t)nfields, sizeof *v->val);
    v->feat = gty_xcalloc((size_t)nfeat, sizeof *v->feat);
    v->npts = npts;
    v->nfeat = nfeat;
    v->nfields = nfields;
    return v;
}

#define SAID_FEATURE 400
#define SAID_TOTAL   (32u << 20)

void gty_vector_say(gty_vector *v, int64_t feat, const char *key,
                    const char *value)
{
    char   s[SAID_FEATURE], val[160];
    size_t n, had, used;
    char  *was;

    if (!v || feat < 0 || feat >= v->nfeat || !key || !value) return;
    value += strspn(value, " \t\r\n");
    if (!*value || v->said_bytes >= SAID_TOTAL) return;
    gty_utf8_copy_str(val, sizeof val, value);
    for (n = strlen(val); n > 0 && (unsigned char)val[n - 1] <= ' '; n--) {}
    val[n] = 0;
    for (n = 0; val[n]; n++) if ((unsigned char)val[n] < ' ') val[n] = ' ';
    if (!v->said) v->said = gty_xcalloc((size_t)v->nfeat, sizeof *v->said);
    was = v->said[feat];
    had = was ? strlen(was) : 0;
    used = (size_t)snprintf(s, sizeof s, "%s%s=%s", had ? "  " : "", key, val);
    if (used >= sizeof s || had + used >= SAID_FEATURE) return;
    v->said[feat] = gty_xrealloc(was, had + used + 1);
    memcpy(v->said[feat] + had, s, used + 1);
    v->said_bytes += used + 1;
}

const char *gty_vector_said_at(const gty_vector *v, int64_t point)
{
    int64_t lo = 0, hi = v->nfeat;

    if (!v->said || point < 0) return NULL;
    /* Features stand in the order of their points. */
    while (hi - lo > 1) {
        int64_t mid = lo + (hi - lo) / 2;

        if (v->feat[mid].first <= point) lo = mid;
        else                             hi = mid;
    }
    return point < v->feat[lo].first + v->feat[lo].n ? v->said[lo] : NULL;
}

void gty_vector_free(gty_vector *v)
{
    int64_t i;

    if (!v) return;
    if (v->said)
        for (i = 0; i < v->nfeat; i++) free(v->said[i]);
    free(v->said);
    free(v->x);
    free(v->y);
    free(v->val);
    free(v->feat);
    gty_meta_free(v->meta);
    free(v);
}

float gty_vector_value(const gty_vector *v, int f, int64_t i)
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

void gty_vector_finish(gty_vector *v)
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
        const gty_vfeature *ft = &v->feat[k];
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
   instead; see gty_render_vector. */
static int vec_read_tile(gty_raster *r, int level, int64_t tx, int64_t ty,
                         float *dst)
{
    int64_t i, n = (int64_t)r->tile_w * r->tile_h;

    (void)level; (void)tx; (void)ty;
    for (i = 0; i < n; i++) dst[i] = (float)NAN;
    return 0;
}

static void vec_close(gty_raster *r)
{
    gty_vector_free(r->vec);
    r->vec = NULL;
}

static int vec_select_band(gty_raster *r, int band)
{
    if (!r->vec || band < 0 || band >= r->vec->nfields) return -1;
    r->vec->field = band;
    r->has_range = 1;
    r->vmin = r->vec->fmin[band];
    r->vmax = r->vec->fmax[band];
    return 0;
}

static const char *vec_band_name(const gty_raster *r, int band)
{
    if (!r->vec || band < 0 || band >= r->vec->nfields) return NULL;
    return r->vec->name[band];
}

static const gty_raster_ops VECTOR_OPS = {
    vec_read_tile, vec_close, vec_select_band, vec_band_name
};

gty_vector *gty_raster_vector(const gty_raster *r)
{
    return (r && r->ops == &VECTOR_OPS) ? r->vec : NULL;
}

/* The grid a survey's extent and spacing imply, stamped onto the raster face.
 *
 * Two callers: opening a survey, and :swapxy, which exchanges the coordinate
 * columns and so changes the extent under an already-open one.  Written once
 * because two copies of it is exactly how a swapped view would come to
 * disagree with a freshly opened one about where the same readings are --
 * and that disagreement would be silent, both pictures being plausible.
 *
 * Everything else the face carries -- the name, the CRS, the channels and
 * their ranges -- is unaffected by which column is which, so it is not
 * here. */
static void shape_raster(gty_raster *r, const gty_vector *v)
{
    double  w = v->extent.xmax - v->extent.xmin;
    double  h = v->extent.ymax - v->extent.ymin;
    double  cell = v->spacing;
    int64_t gw, gh;

    /* One place, as a pin out of Google Earth or a waypoint out of a
       receiver is: nothing to fit a window to, so the window is a hundred
       meters or so with the place in the middle. */
    if (!(w > 0.0) && !(h > 0.0)) {
        cell = gty_crs_is_geographic(v->crs) ||
               (v->has_proj && v->proj.kind == GTY_PROJ_LATLON) ? 1e-5 : 1.0;
        gw = gh = 101;
    } else

    /* One raster pixel is one reading apart on the ground, so that a fitted
       view frames the survey and 1:1 puts one reading in one screen pixel.
       Bounded because a survey a thousand kilometers across sampled every
       tenth of a meter would otherwise ask for a grid with more pixels than
       an int64 has, and the pyramid is built from these numbers. */
    for (;;) {
        gw = (int64_t)ceil((w > 0.0 ? w : cell) / cell) + 1;
        gh = (int64_t)ceil((h > 0.0 ? h : cell) / cell) + 1;
        if (gw <= 1000000 && gh <= 1000000) break;
        cell *= 2.0;
    }
    if (gw < 2) gw = 2;
    if (gh < 2) gh = 2;

    r->width  = gw;
    r->height = gh;
    r->tile_w = r->tile_h = 256;
    gty_raster_derive_levels(r,
        gty_raster_auto_levels(gw, gh, r->tile_w, r->tile_h));

    /* North up, with the first reading in the middle of the first pixel, as
       a grid's is.  It stood on the corner, where a view cannot be centered,
       so :goto to the end of a line stopped half a reading away and gave the
       neighbor's value. */
    gty_gt_identity(&r->gt);
    r->gt.a[0] = v->extent.xmin - (w > 0.0 || h > 0.0 ? 0.5 : 50.5) * cell;
    r->gt.a[1] = cell;
    r->gt.a[3] = v->extent.ymax + (w > 0.0 || h > 0.0 ? 0.5 : 50.5) * cell;
    r->gt.a[5] = -cell;
}

/* Exchange the two coordinate columns of an open survey.
 *
 * The remedy for the one ambiguity a delimited file cannot settle: two
 * coordinate columns both inside ninety degrees, no header to say which is
 * which, and no rule that can be read off the data -- pick_xy in xyz.c says
 * so at length and takes the file's own order.  Until this existed the
 * viewer could say the survey might be on its side and offer nothing to do
 * about it, which is a warning with no end to it.
 *
 * This reads the file differently.  It does not write one: the arrays are
 * the ones already in memory, the swap is two pointers, and the file on disk
 * is not opened again.  A viewer reinterpreting what it holds is the whole
 * of what a viewer does.
 *
 * gty_vector_finish is called rather than the extent being transposed by
 * hand, because it is what the readers end with and it recomputes every
 * derived quantity from the points -- extent, per-field ranges, and the
 * nominal spacing.  Spacing is invariant under the swap, being
 * sqrt(dx*dx + dy*dy), and the ranges are values rather than positions; the
 * extent is the one that changes.  Recomputing all three costs one pass and
 * removes the question of which of them needed it. */
void gty_vector_swap_xy(gty_raster *r)
{
    gty_vector *v = gty_raster_vector(r);
    double    *t;

    if (!v) return;
    t = v->x; v->x = v->y; v->y = t;
    v->swapped = !v->swapped;
    gty_vector_finish(v);
    shape_raster(r, v);
    r->vmin = v->fmin[v->field];
    r->vmax = v->fmax[v->field];
}

gty_raster *gty_vector_as_raster(gty_vector *v, const char *path,
                               char *err, int errsz)
{
    gty_raster *r;

    if (!v) return NULL;
    if (v->npts < 1 || v->nfeat < 1) {
        snprintf(err, (size_t)errsz, "%s: no readings in it", path);
        gty_vector_free(v);
        return NULL;
    }

    r = gty_xcalloc(1, sizeof *r);
    r->dt = GTY_DT_F32;
    snprintf(r->dtname, sizeof r->dtname, "float32");
    r->has_nodata = 0;
    shape_raster(r, v);

    snprintf(r->crs, sizeof r->crs, "%s", v->crs);
    r->proj = v->proj;
    r->has_proj = v->has_proj;
    r->nbands = v->nfields;
    r->band = v->field;
    r->has_range = 1;
    r->vmin = v->fmin[v->field];
    r->vmax = v->fmax[v->field];
    gty_utf8_copy_str(r->name, sizeof r->name, gty_path_basename(path));
    snprintf(r->path, sizeof r->path, "%s", path);
    snprintf(r->detail, sizeof r->detail, "%s", v->detail);
    r->ops = &VECTOR_OPS;
    r->meta = v->meta;
    v->meta = NULL;
    r->vec = v;
    return r;
}
