#include "render/render.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "util/util.h"

void gty_image_resize(gty_image *img, int w, int h)
{
    size_t need;

    if (w < 1) w = 1;
    if (h < 1) h = 1;
    need = (size_t)w * (size_t)h * 3;
    if (need > img->cap) {
        img->rgb = gty_xrealloc(img->rgb, need);
        img->have = gty_xrealloc(img->have, need / 3);
        img->cap = need;
    }
    img->w = w;
    img->h = h;
}

void gty_image_free(gty_image *img)
{
    free(img->rgb);
    free(img->have);
    img->rgb = NULL;
    img->have = NULL;
    img->w = img->h = 0;
    img->cap = 0;
}

float gty_render_sample(gty_tilecache *tc, gty_raster *r, int level,
                       int64_t lx, int64_t ly)
{
    const float *tile;

    if (level < 0 || level >= r->nlevels) return (float)NAN;
    if (lx < 0 || ly < 0 || lx >= r->lw[level] || ly >= r->lh[level])
        return (float)NAN;
    tile = gty_cache_get(tc, level, lx / r->tile_w, ly / r->tile_h);
    return tile[(ly % r->tile_h) * r->tile_w + (lx % r->tile_w)];
}

int gty_render_sample_try(gty_tilecache *tc, gty_raster *r, int level,
                         int64_t lx, int64_t ly, float *out)
{
    const float *tile;

    if (level < 0 || level >= r->nlevels ||
        lx < 0 || ly < 0 || lx >= r->lw[level] || ly >= r->lh[level]) {
        *out = (float)NAN;
        return 1;                       /* definitively outside, not pending */
    }
    tile = gty_cache_try(tc, level, lx / r->tile_w, ly / r->tile_h);
    if (!tile) return 0;
    *out = tile[(ly % r->tile_h) * r->tile_w + (lx % r->tile_w)];
    return 1;
}

/* ---------------------------------------------------------------- drawing */

/* Per-frame lookup state.
 *
 * Exactly one tile pointer is held at a time, because that is all the cache
 * protects from eviction.  Alongside it we remember, per level, the last tile
 * that was found to be missing: while a region is still loading that lets the
 * fallback skip straight to a coarser level without taking the cache lock on
 * every single pixel.  Remembering only the key and not a pointer keeps the
 * memo safe against eviction. */
typedef struct {
    int          cur_level;
    int64_t      cur_tx, cur_ty;
    const float *cur;

    int64_t miss_tx[GTY_MAX_LEVELS], miss_ty[GTY_MAX_LEVELS];
    int     miss_valid[GTY_MAX_LEVELS];
} lookup;

static void lookup_init(lookup *lk)
{
    memset(lk, 0, sizeof *lk);
    lk->cur_level = -1;
}

/* Finds the finest available level that can serve level-`base` coordinate
   (lx, ly), and reports how far the result is decimated relative to `base`.
 *
 * Finer levels are only taken if they are already resident; the coarsest
 * level is waited for.  That wait is bounded by construction: the pyramid is
 * built until the whole level fits in a single tile, so a frame blocks on at
 * most one tile read, ever.  In exchange every frame shows real data straight
 * away instead of a placeholder color. */
static const float *resolve(lookup *lk, gty_tilecache *tc, gty_raster *r,
                            int base, int64_t lx, int64_t ly, int *shift)
{
    const int tw = r->tile_w, th = r->tile_h;
    const int last = r->nlevels - 1;

    for (int k = 0; base + k <= last; k++) {
        int level = base + k;
        int64_t llx = lx >> k, lly = ly >> k;
        int64_t tx = llx / tw, ty = lly / th;
        const float *data;

        if (lk->cur && lk->cur_level == level &&
            lk->cur_tx == tx && lk->cur_ty == ty) {
            *shift = k;
            return lk->cur;
        }
        if (level < last && lk->miss_valid[level] &&
            lk->miss_tx[level] == tx && lk->miss_ty[level] == ty)
            continue;                        /* known missing; go coarser */

        data = level == last ? gty_cache_get(tc, level, tx, ty)
                             : gty_cache_try(tc, level, tx, ty);
        if (!data) {
            lk->miss_valid[level] = 1;
            lk->miss_tx[level] = tx;
            lk->miss_ty[level] = ty;
            continue;
        }
        lk->cur = data;
        lk->cur_level = level;
        lk->cur_tx = tx;
        lk->cur_ty = ty;
        *shift = k;
        return data;
    }
    return NULL;
}

/* Smallest screen x at or after `from` whose level-space coordinate reaches
   `target`.  Computed directly and then nudged, because getting this wrong by
   a pixel would tear the image at tile boundaries. */
static int x_reaching(double target, double x_origin, double step,
                      int from, int wmax)
{
    double xf = ceil((target - x_origin) / step);
    int x;

    if (!(xf > from)) x = from;
    else if (xf >= wmax) x = wmax;
    else x = (int)xf;

    /* The two walks are not the same kind of thing, and it took counting
       them to find out which was which.
     *
       Backward is correctness.  ceil answers "the first x whose coordinate
       reaches the target", which is the right question -- the target is an
       integer sample index, so floor(v) >= target exactly when v >= target
       -- but the division that answers it is not exact.  One step of error
       the wrong way and the run runs a pixel into the next tile, and that
       pixel is drawn from this tile at the same offset within it: a real
       sample of the right shape from a whole tile's width away.  Deleting
       this line draws 698 such pixels in the suite.
     *
       Forward is speed, and not much of it.  Ending a run early is harmless
       because the loop that called this recomputes lx and resolves the tile
       again for whatever is left, so an undershoot costs a resolve and not a
       wrong pixel; termination is held by the caller's `if (x_end <= x)`
       rather than by this.  Measured over the whole suite: 1,088,420
       tile-run resolves with it, 1,097,137 without -- 0.8%.  It is kept
       because 0.8% is still a saving and two lines is a small price, but it
       is an optimization and should be read as one, and it is the reason
       ceil above could be floor without any test noticing.  If this file
       ever needs to be smaller, this is a line that earns almost nothing. */
    while (x > from &&
           (double)gty_render_sample_at(x_origin, step, x - 1) >= target)
        x--;
    while (x < wmax &&
           (double)gty_render_sample_at(x_origin, step, x) < target)
        x++;
    return x;
}

/* Samples the visible view on a coarse grid, into `out` (at most `max`), and
   returns how many real values were found.  Both range functions share it:
   the grid is what makes the cost independent of the zoom, and taking the
   samples through the renderer's own progressive lookup is what keeps the
   answer about the pixels on screen rather than about pixels still loading. */
/* Samples a rectangle given in level-0 coordinates on a fixed 128x128 grid.
 *
 * One implementation for both callers: the contrast stretch, which passes the
 * view's bounds, and the region statistics, which pass a box the user drew.
 * A grid rather than every sample because this runs on a keystroke and the
 * answer -- a percentile, a mean -- does not improve with more than sixteen
 * thousand of them. */
static int sample_rect(gty_tilecache *tc, gty_raster *r, int level,
                       double x0, double y0, double x1, double y1,
                       float *out, int max)
{
    const double lscale = (double)((int64_t)1 << level);
    int nx, ny, n = 0;
    lookup lk;

    lookup_init(&lk);
    x0 /= lscale; y0 /= lscale;
    x1 /= lscale; y1 /= lscale;

    /* One point per sample the rectangle covers, up to 128 each way.
     *
     * It used to walk 128x128 whatever the rectangle was, so a box smaller
     * than that read every cell many times over and `n` counted points on
     * a fixed grid rather than readings: a 20x12 selection of 240 samples
     * reported n=16384, sixty-eight visits to each cell.  The region topic
     * says the count "is never more than the size beside it", which it was
     * by a factor of sixty-eight on every small box.
     *
     * This is the same fault region_measure records fixing for a line --
     * "it used to ask for GTY_PROFILE_MAX of them whatever the line was, so
     * `n` counted points on a fixed two-thousand-point ruler and not
     * readings" -- applied to the line path and not to this one.
     *
     * The cap stays, and stays undocumented no longer: a box wider than
     * 128 samples is read on a grid of 128, so its min and max are the
     * extremes of what was sampled and are biased inward.  Reading every
     * sample of a selection that can cover a whole survey would be done
     * again on every frame of a drag. */
    nx = (int)ceil(x1 - x0);
    ny = (int)ceil(y1 - y0);
    if (nx < 1)   nx = 1;
    if (ny < 1)   ny = 1;
    if (nx > 128) nx = 128;
    if (ny > 128) ny = 128;

    for (int j = 0; j < ny && n < max; j++) {
        for (int i = 0; i < nx && n < max; i++) {
            double fx = x0 + (x1 - x0) * (i + 0.5) / nx;
            double fy = y0 + (y1 - y0) * (j + 0.5) / ny;
            int64_t lx = (int64_t)floor(fx), ly = (int64_t)floor(fy);
            float value;
            int shift;
            const float *tile;

            if (lx < 0 || ly < 0 || lx >= r->lw[level] || ly >= r->lh[level])
                continue;
            tile = resolve(&lk, tc, r, level, lx, ly, &shift);
            if (!tile) continue;
            value = tile[((ly >> shift) % r->tile_h) * r->tile_w +
                         ((lx >> shift) % r->tile_w)];
            if (gty_raster_is_nodata(r, value)) continue;
            out[n++] = value;
        }
    }
    return n;
}

static int sample_visible(gty_tilecache *tc, gty_raster *r, const gty_view *v,
                          float *out, int max)
{
    double x0, y0, x1, y1;

    gty_view_bounds(v, &x0, &y0, &x1, &y1);
    return sample_rect(tc, r, gty_view_level(v, r->nlevels),
                       x0, y0, x1, y1, out, max);
}

static int cmp_float(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}

int gty_render_visible_percentiles(gty_tilecache *tc, gty_raster *r,
                                  const gty_view *v, double plo, double phi,
                                  double *lo, double *hi)
{
    enum { MAXS = 128 * 128 };
    float *s = malloc(MAXS * sizeof *s);
    int    n, i0, i1;

    if (!s) return 0;
    n = sample_visible(tc, r, v, s, MAXS);
    if (n < 1) { free(s); return 0; }

    /* Sixteen thousand samples at most, sorted once per keystroke.  A
       histogram would avoid the sort and would also have to guess a bin
       width; at this size the sort is under a millisecond and exact. */
    qsort(s, (size_t)n, sizeof *s, cmp_float);

    if (plo < 0.0) plo = 0.0;
    if (phi > 100.0) phi = 100.0;
    i0 = (int)(plo / 100.0 * (n - 1) + 0.5);
    i1 = (int)(phi / 100.0 * (n - 1) + 0.5);
    if (i0 < 0) i0 = 0;
    if (i1 > n - 1) i1 = n - 1;
    if (i1 < i0) i1 = i0;

    *lo = s[i0];
    *hi = s[i1];
    /* A window of zero width would map every value to one color. */
    if (*hi <= *lo) *hi = *lo + (fabs(*lo) > 1e-9 ? fabs(*lo) * 1e-6 : 1e-9);
    free(s);
    return 1;
}

/* One sample, one color: normalize into the table, clamp, invert.
 *
 * `!(t >= 0)` rather than `t < 0`, because NaN answers false to both of the
 * obvious comparisons and would pass straight through a clamp written the
 * obvious way.  (int)NaN is INT_MIN on this hardware, and INT_MIN is a
 * colormap index that crashes -- which is exactly what a raster containing an
 * infinity used to do.
 *
 * There were two copies of this, one in the tile renderer and one in the
 * renderer that colors a buffer of values, the second carrying a comment
 * saying to go and read the first.  Mutating them found it: every guard here
 * matched twice, so none of them could be tested one at a time.  Then a
 * third grew in vecdraw.c, without the spread table -- so :spread log on a
 * line survey bent the color bar and left the points alone, a legend
 * disagreeing with its picture.  Exported so there is one copy to be wrong. */
void gty_render_color(uint8_t *px, const gty_colormap *cm, double value,
                      double vmin, double norm, int invert,
                      const uint8_t *tf)
{
    double t = (value - vmin) * norm;
    int    idx = !(t >= 0) ? 0
               : t > GTY_CMAP_SIZE - 1 ? GTY_CMAP_SIZE - 1 : (int)t;

    /* Before the inversion, not after: inverting is about which end of the
       ramp a value takes, and spreading is about where in the range it sits.
       Doing them the other way round makes an inverted equal-area picture
       the equalization of the wrong distribution. */
    if (tf)     idx = tf[idx];
    if (invert) idx = GTY_CMAP_SIZE - 1 - idx;
    px[0] = cm->rgb[idx][0];
    px[1] = cm->rgb[idx][1];
    px[2] = cm->rgb[idx][2];
}

/* See render.h.  The image dimensions define the center, not the view's, so
   an image that has not yet been resized to match is still centered rather
   than skewed. */
void gty_render_pixel_origin(const gty_view *v, int level, int iw, int ih,
                            double *ox, double *oy,
                            double *step_x, double *step_y)
{
    const double lscale = (double)((int64_t)1 << level);

    *step_x = v->scale / lscale;
    *step_y = gty_view_scale_y(v) / lscale;
    *ox = (v->cx / lscale) + (0.5 - iw * 0.5) * *step_x;
    *oy = (v->cy / lscale) + (0.5 - ih * 0.5) * *step_y;
}

/* ------------------------------------------------ spreading the range */

void gty_render_tf_identity(uint8_t *tf)
{
    int i;
    for (i = 0; i < GTY_CMAP_SIZE; i++) tf[i] = (uint8_t)i;
}

/* A ramp that gives the low end of the range most of the colors.
 *
 * Counts per second, activity, anything Poisson: the interesting structure is
 * near the bottom and a linear ramp spends most of its colors on a handful
 * of hot pixels.  `decades` is how many powers of ten the ramp covers; the
 * curve is log(1 + k*x) / log(1 + k) with k = 10^decades - 1, which is the
 * usual arrangement and has the merit of reaching both ends exactly. */
void gty_render_tf_log(uint8_t *tf, double decades)
{
    double k = pow(10.0, decades > 0.0 ? decades : 3.0) - 1.0;
    double d = log1p(k);
    int    i;

    for (i = 0; i < GTY_CMAP_SIZE; i++) {
        double x = (double)i / (GTY_CMAP_SIZE - 1);
        double y = log1p(k * x) / d;
        int    j = (int)(y * (GTY_CMAP_SIZE - 1) + 0.5);

        tf[i] = (uint8_t)(j < 0 ? 0 : j > GTY_CMAP_SIZE - 1
                                      ? GTY_CMAP_SIZE - 1 : j);
    }
}

/* Every ramp entry covering the same number of readings.
 *
 * The cumulative histogram of what is on screen, which is what "equal area"
 * means on a map: the colors are spread so that as much ground takes each
 * one.  It is the transform that shows structure in data whose values crowd
 * into part of their range -- most survey data -- and the transform that
 * lies most readily about magnitude, which is why the color bar has to be
 * drawn through it too.
 *
 * Built from the frame rather than the file, and only when asked, exactly as
 * `a` stretches to what is visible and then stays put.  A table rebuilt every
 * frame would make the colors change as you pan, which is the one thing a
 * legend must not do. */
int gty_render_tf_equal(uint8_t *tf, const float *vals, int n,
                       double vmin, double vmax)
{
    double span = vmax - vmin;
    int    hist[GTY_CMAP_SIZE];
    int    i, total = 0;
    long   run = 0;

    gty_render_tf_identity(tf);
    if (n <= 0 || !(span > 0.0)) return 0;

    for (i = 0; i < GTY_CMAP_SIZE; i++) hist[i] = 0;
    for (i = 0; i < n; i++) {
        double t;
        int    b;

        if (!(vals[i] == vals[i])) continue;          /* NaN: no reading */
        t = (vals[i] - vmin) / span * (GTY_CMAP_SIZE - 1);
        b = !(t >= 0) ? 0 : t > GTY_CMAP_SIZE - 1 ? GTY_CMAP_SIZE - 1 : (int)t;
        hist[b]++;
        total++;
    }
    /* Nothing to spread, or everything in one bin: the identity is the
       honest answer and the caller says so rather than drawing a picture
       that is all one color and calling it equalized. */
    if (total == 0) return 0;
    for (i = 0; i < GTY_CMAP_SIZE; i++) if (hist[i] == total) return 0;

    for (i = 0; i < GTY_CMAP_SIZE; i++) {
        /* Half the bin's own count, so a bin is placed at the middle of the
           band it occupies rather than at its top.  Without it the darkest
           values never reach the bottom of the ramp. */
        double c = (double)(run + hist[i] * 0.5) / total;
        int    j = (int)(c * (GTY_CMAP_SIZE - 1) + 0.5);

        run += hist[i];
        tf[i] = (uint8_t)(j < 0 ? 0 : j > GTY_CMAP_SIZE - 1
                                      ? GTY_CMAP_SIZE - 1 : j);
    }
    return 1;
}

/* One walk over the frame, writing either colors or values.
 *
 * Exactly one of `rgb` and `vals` is non-NULL.  The alternative -- a separate
 * function for values -- would have been seventy lines of duplicated tile
 * walking, and the walking is the part with the subtle rules in it: the
 * coarse-level fallback, and ending a run on the base-level tile boundary so
 * a view sharpens in one frame rather than one frame per tile.
 *
 * As values, anything that is not a real sample is NaN: outside the dataset,
 * nodata, or nothing loaded yet.  A caller differencing two rasters wants all
 * three treated the same way, and NaN is already how the raster model spells
 * "no value". */
static void render_core(uint8_t *rgb, uint8_t *have, float *vals,
                        uint8_t *cov, int iw, int ih, gty_tilecache *tc,
                        gty_raster *r, const gty_view *v,
                        const gty_render_opts *o)
{
    const int level = gty_view_level(v, r->nlevels);
    const int64_t lw = r->lw[level], lh = r->lh[level];
    const int tw = r->tile_w, th = r->tile_h;

    /* Level-space step per screen pixel, and the level-space coordinate of
       the center of screen pixel (0, 0).  Shared with the readout, so that
       the number in the status line comes from the sample this drew. */
    double step, step_y, x_origin, y_origin;

    const double span = rgb ? o->vmax - o->vmin : 0.0;
    const double norm = span != 0.0 ? (GTY_CMAP_SIZE - 1) / span : 0.0;
    const gty_colormap *cm = rgb ? o->cmap : NULL;
    const float  NOVALUE = (float)NAN;

    lookup lk;

    gty_render_pixel_origin(v, level, iw, ih, &x_origin, &y_origin,
                           &step, &step_y);
    lookup_init(&lk);
    /* Cleared once rather than written per pixel in the four places that
       produce no sample.  The one place that does produce one sets it. */
    if (have) memset(have, 0, (size_t)iw * (size_t)ih);

    for (int y = 0; y < ih; y++) {
        uint8_t *out = rgb ? rgb + (size_t)y * iw * 3 : NULL;
        uint8_t *hout = have ? have + (size_t)y * iw : NULL;
        float   *vout = vals ? vals + (size_t)y * iw : NULL;
        uint8_t *cout = cov ? cov + (size_t)y * iw : NULL;
        int64_t  ly = gty_render_sample_at(y_origin, step_y, y);
        int      x = 0;

        if (ly < 0 || ly >= lh) {
            for (int i = 0; i < iw; i++) {
                if (vout) { vout[i] = NOVALUE; continue; }
                out[i * 3 + 0] = o->bg[0];
                out[i * 3 + 1] = o->bg[1];
                out[i * 3 + 2] = o->bg[2];
            }
            continue;
        }

        /* Walk the row in runs that share one source tile.  At the level the
           view selects, one raster sample is roughly one screen pixel, so a
           run is most of a tile wide and the per-pixel work reduces to a
           lookup and a color. */
        while (x < iw) {
            int64_t lx = gty_render_sample_at(x_origin, step, x);
            const float *tile;
            const float *row;
            int shift, x_end;
            int64_t tx, run_end_lx;

            if (lx < 0 || lx >= lw) {
                /* Outside the dataset: fill to wherever that stops being so. */
                x_end = lx < 0 ? x_reaching(0, x_origin, step, x, iw) : iw;
                if (x_end <= x) x_end = x + 1;
                if (x_end > iw) x_end = iw;
                for (int i = x; i < x_end; i++) {
                    if (vout) { vout[i] = NOVALUE; continue; }
                    out[i * 3 + 0] = o->bg[0];
                    out[i * 3 + 1] = o->bg[1];
                    out[i * 3 + 2] = o->bg[2];
                }
                x = x_end;
                continue;
            }

            tile = resolve(&lk, tc, r, level, lx, ly, &shift);
            if (!tile) {
                /* Only reachable if even the coarsest level could not be
                   claimed, which needs a cache too small for one tile. */
                if (vout) {
                    vout[x] = NOVALUE;
                    if (cout) cout[x] = 1;      /* covered, just not here yet */
                } else {
                    out[x * 3 + 0] = o->loading_rgb[0];
                    out[x * 3 + 1] = o->loading_rgb[1];
                    out[x * 3 + 2] = o->loading_rgb[2];
                }
                x++;
                continue;
            }

            /* End the run at the base-level tile boundary, even when the
               sample came from a coarser tile that spans much more.  A
               coarse tile can cover the whole row, and stopping there would
               leave the finer tiles behind it unprobed, so the picture would
               take one frame per tile to sharpen instead of one frame. */
            tx = lx / tw;
            run_end_lx = (tx + 1) * (int64_t)tw;
            if (run_end_lx > lw) run_end_lx = lw;
            x_end = x_reaching((double)run_end_lx, x_origin, step, x, iw);
            if (x_end <= x) x_end = x + 1;
            if (x_end > iw) x_end = iw;

            row = tile + (((ly >> shift) % th) * (int64_t)tw);

            /* Two inner loops rather than one with a test in it.  The test
               would be perfectly predicted and cost almost nothing, but this
               is the hottest loop in the program and it is worth being able
               to read each version on its own. */
            if (vout) {
                for (int i = x; i < x_end; i++) {
                    int64_t slx = gty_render_sample_at(x_origin, step, i)
                                  >> shift;
                    float   value = row[slx % tw];

                    vout[i] = gty_raster_is_nodata(r, value) ? NOVALUE : value;
                    /* Covered even where the sample is nodata: the raster is
                       there and the reading is missing, which is a different
                       thing from the raster not being there. */
                    if (cout) cout[i] = 1;
                }
            } else {
                for (int i = x; i < x_end; i++) {
                    int64_t slx = gty_render_sample_at(x_origin, step, i)
                                  >> shift;
                    /* The base tile nests inside the resolved tile, so the
                       column within the resolved tile is just slx modulo the
                       width. */
                    float    value = row[slx % tw];
                    uint8_t *px = out + (size_t)i * 3;

                    if (gty_raster_is_nodata(r, value)) {
                        px[0] = o->nodata_rgb[0];
                        px[1] = o->nodata_rgb[1];
                        px[2] = o->nodata_rgb[2];
                        continue;
                    }
                    gty_render_color(px, cm, value, o->vmin, norm, o->invert,
                               o->tf);
                    if (hout) hout[i] = 1;
                }
            }
            x = x_end;
        }
    }
}

void gty_render(gty_image *img, gty_tilecache *tc, gty_raster *r,
               const gty_view *v, const gty_render_opts *o)
{
    render_core(img->rgb, img->have, NULL, NULL, img->w, img->h, tc, r, v, o);
}

void gty_render_values(float *dst, uint8_t *cov, int w, int h,
                      gty_tilecache *tc, gty_raster *r, const gty_view *v)
{
    render_core(NULL, NULL, dst, cov, w, h, tc, r, v, NULL);
}

void gty_render_from_values(gty_image *img, const float *vals,
                           const uint8_t *cov, const gty_render_opts *o)
{
    const double span = o->vmax - o->vmin;
    const double norm = span != 0.0 ? (GTY_CMAP_SIZE - 1) / span : 0.0;
    size_t i, n = (size_t)img->w * img->h;

    for (i = 0; i < n; i++) {
        uint8_t *px = img->rgb + i * 3;

        /* NaN fails every comparison, so it is the whole no-value test --
           but it does not say *why* there is no value, and two of the
           reasons are different pictures.  A place no raster covers is
           background; a place a raster covers and has no reading for is
           nodata.  Without `cov` they are the same color, and a difference
           of two surveys drew its whole margin as though the surveys were
           there and empty -- measured at (40,40,46) where the ordinary
           renderer puts (16,16,20). */
        img->have[i] = 0;
        if (cov && !cov[i]) {
            px[0] = o->bg[0];
            px[1] = o->bg[1];
            px[2] = o->bg[2];
            continue;
        }
        if (!(vals[i] == vals[i])) {
            px[0] = o->nodata_rgb[0];
            px[1] = o->nodata_rgb[1];
            px[2] = o->nodata_rgb[2];
            continue;
        }
        gty_render_color(px, o->cmap, vals[i], o->vmin, norm, o->invert, o->tf);
        img->have[i] = 1;
    }
}

void gty_render_ternary(gty_image *img, const gty_ternary_channel ch[3],
                       const gty_render_opts *o)
{
    const gty_colormap *basis[3];
    size_t n = (size_t)img->w * img->h, i;
    int    c, j0;

    for (c = 0; c < 3; c++) basis[c] = gty_colormap_ternary(c);

    for (i = 0; i < n; i++) {
        uint8_t *px = img->rgb + i * 3;
        int      sum[3] = {0, 0, 0};
        int      missing = 0;

        for (c = 0; c < 3; c++) {
            double span = ch[c].vmax - ch[c].vmin;
            double f;
            int    k, j;

            /* NaN fails every comparison, which is what catches it here. */
            if (!(ch[c].v[i] == ch[c].v[i])) { missing = 1; break; }
            f = span > 0 ? (ch[c].v[i] - ch[c].vmin) / span : 0.0;
            if (o->invert) f = 1.0 - f;
            if (f < 0) f = 0;
            if (f > 1) f = 1;
            k = (int)(f * (GTY_CMAP_SIZE - 1) + 0.5);
            /* The primaries, for a picture that is meant to look like the
               ground: three bands of a camera or a satellite are red, green
               and blue light, and drawing them through a basis balanced for
               three unrelated counts would tint a photograph.  The argument
               for the basis is about which channel *appears* to dominate,
               and in a photograph the eye's unequal sensitivity is already
               in the data -- it is what the bands were chosen to match. */
            if (o->primaries) { sum[c] += k * 255 / (GTY_CMAP_SIZE - 1); continue; }
            for (j = 0; j < 3; j++) sum[j] += basis[c]->rgb[k][j];
        }
        img->have[i] = !missing;
        if (missing) {
            px[0] = o->nodata_rgb[0];
            px[1] = o->nodata_rgb[1];
            px[2] = o->nodata_rgb[2];
            continue;
        }
        /* Clipped, not scaled.  Scaling the sum back down would make the
           brightness of one pixel depend on the other two channels, so a
           strong potassium reading would dim wherever thorium happened to be
           strong too -- and the whole point of the basis is that a channel
           reads the same whatever its neighbors do.  Ground that is high in
           all three is white, which is what a ternary image has always
           meant. */
        for (j0 = 0; j0 < 3; j0++)
            px[j0] = (uint8_t)(sum[j0] > 255 ? 255 : sum[j0]);
    }
}

/* How far a halo reaches, and why it is not the one pixel it used to be.
 *
 * A character cell in the mosaic backends is two framebuffer pixels wide and
 * three tall, so a glyph with a one-pixel halo still shares its cell with the
 * data behind it: three colors in a cell that can hold two.  Which one goes
 * is then whatever the arithmetic finds cheapest, and the arithmetic does not
 * know that two of the three are an overlay put there to be read.  Measured
 * over a sweep of seven zooms, two colormaps and two backends, the ink was
 * drawn in the color of the data in 153 cells and the halo in 70 -- which on
 * screen is a box around "5 km" that breaks open with the survey showing
 * through it, and a glyph whose middle alternates cell by cell into a
 * checkerboard.
 *
 * A cell holding an ink pixel reaches at most one pixel sideways and two up
 * or down from it, so a halo covering that three-by-five box guarantees the
 * cell holds ink and halo and nothing else.  Two colors, and the split has
 * nothing left to choose.  That is a property rather than an improvement:
 * the same sweep now reports none.
 *
 * The shape is the shape of a character cell, which is why it is taller than
 * it is wide.  On the pixel backends it is simply a slightly heavier halo,
 * and at the text scales those framebuffers use -- two and three -- it is
 * thinner than the strokes it backs. */
static const int HALO_OFF[14][2] = {
    {-1,-2}, {0,-2}, {1,-2},
    {-1,-1}, {0,-1}, {1,-1},
    {-1, 0},         {1, 0},
    {-1, 1}, {0, 1}, {1, 1},
    {-1, 2}, {0, 2}, {1, 2},
};
static const uint8_t HALO_RGB[3] = { 20, 20, 24 };

/* The 3x5 box of HALO_OFF, one row at a time: is there a sample within one
   pixel to either side of this one, on this row? */
static void outline_row(uint8_t *dst, const uint8_t *have, int w)
{
    int x;

    for (x = 0; x < w; x++) {
        uint8_t v = have[x];

        if (x > 0)     v |= have[x - 1];
        if (x + 1 < w) v |= have[x + 1];
        dst[x] = v;
    }
}

void gty_render_outline(gty_image *img, const uint8_t rgb[3])
{
    const int w = img->w, h = img->h;
    /* Five rows of the horizontal pass, indexed by row modulo five: the box
       is five tall, so five is every row that can still be wanted. */
    uint8_t *ring[5];
    uint8_t *mem;
    int      x, y, k;

    if (w <= 0 || h <= 0) return;

    /* The same answer as asking each empty pixel about its fourteen
       neighbors, arrived at the other way round, because that walk was
       three quarters of an ordinary frame -- 39.8 ms of a 2640x1419 one,
       where this header used to claim 0.6.  The box is separable: a pixel
       is next to data if some row within two of it has data within one
       column, so the columns are ORed once per pixel and the rows are ORed
       five at a time over that.  Two passes of one operation each instead
       of fourteen probes, and the fourteen were paid in full by every empty
       pixel with nothing near it, which on a zoomed-out survey is nearly
       all of them.
     *
       Only `have` is read and only empty pixels are written, so the line
       cannot grow into itself: a pixel painted here is never an input to a
       later one.  That was true of the old walk and has to stay true of
       this one, which is why the horizontal pass reads `have` and not the
       picture.
     *
       The reach is a halo's, and for the same reason.  This line says where
       the survey stops, and one pixel of it shared a character cell with
       both the data inside and the background outside -- three colors
       where two fit, and the line is the one with fewest pixels to defend
       itself.  Measured: on a gray ramp, where the data next to the line is
       nearly the color of the line, it was drawn as the data in 2 cells of
       a sweep of 836, the worse of them 46,128 away.  Two pixels covers the
       box any cell holding a sample can reach, so the line and the
       background never meet in one cell: 1 cell of 994, at 13,068.  What is
       left is not this line's to fix and is described where it is measured,
       in tests/test_interaction.c. */
    mem = gty_xmalloc((size_t)w * 5);
    for (k = 0; k < 5; k++) ring[k] = mem + (size_t)k * w;

    /* Rows -2 and -1 do not exist; rows 0 and 1 are wanted before the loop
       reaches them.  Priming what exists and leaving the rest zero is the
       whole of the edge handling. */
    memset(mem, 0, (size_t)w * 5);
    for (k = 0; k < 2 && k < h; k++)
        outline_row(ring[k % 5], img->have + (size_t)k * w, w);

    for (y = 0; y < h; y++) {
        const uint8_t *hv = img->have + (size_t)y * w;
        uint8_t       *px = img->rgb + (size_t)y * w * 3;
        const uint8_t *r0, *r1, *r2, *r3, *r4;

        /* The row two below, which this one is the last to want. */
        if (y + 2 < h)
            outline_row(ring[(y + 2) % 5], img->have + (size_t)(y + 2) * w, w);
        else
            memset(ring[(y + 2) % 5], 0, (size_t)w);

        r0 = y >= 2     ? ring[(y - 2) % 5] : NULL;
        r1 = y >= 1     ? ring[(y - 1) % 5] : NULL;
        r2 = ring[y % 5];
        r3 = y + 1 < h  ? ring[(y + 1) % 5] : NULL;
        r4 = y + 2 < h  ? ring[(y + 2) % 5] : NULL;

        for (x = 0; x < w; x++) {
            uint8_t near;

            if (hv[x]) continue;
            near = r2[x];
            if (r1) near |= r1[x];
            if (r3) near |= r3[x];
            if (r0) near |= r0[x];
            if (r4) near |= r4[x];
            if (!near) continue;
            px[x * 3 + 0] = rgb[0];
            px[x * 3 + 1] = rgb[1];
            px[x * 3 + 2] = rgb[2];
        }
    }
    free(mem);
}

/* A dark surround so the ramp reads against data of any color, and a light
   frame so it reads against the background too. */
static void fill_rect(gty_image *img, int x0, int y0, int w, int h,
                      uint8_t r, uint8_t g, uint8_t b)
{
    int x, y;

    for (y = y0; y < y0 + h; y++) {
        if (y < 0 || y >= img->h) continue;
        for (x = x0; x < x0 + w; x++) {
            uint8_t *p;
            if (x < 0 || x >= img->w) continue;
            p = img->rgb + ((size_t)y * img->w + x) * 3;
            p[0] = r; p[1] = g; p[2] = b;
        }
    }
}

/* A five-pixel font: what a number, a distance or a unit is written in.
 *
 * Five pixels is the smallest height at which digits stay apart, and it is
 * chosen for the sextant grid: the whole framebuffer there is 69 pixels tall,
 * so a label has to fit in a fourteenth of it.  Pixel backends draw the same
 * glyphs at two or three times the size.
 *
 * Each glyph is five rows of three bits, most significant bit leftmost. */
static const struct { char c; uint8_t row[5]; } GLYPHS[] = {
    { '0', { 7, 5, 5, 5, 7 } },
    { '1', { 2, 6, 2, 2, 7 } },
    { '2', { 7, 1, 7, 4, 7 } },
    { '3', { 7, 1, 3, 1, 7 } },
    { '4', { 5, 5, 7, 1, 1 } },
    { '5', { 7, 4, 7, 1, 7 } },
    { '6', { 7, 4, 7, 5, 7 } },
    { '7', { 7, 1, 1, 2, 2 } },
    { '8', { 7, 5, 7, 5, 7 } },
    { '9', { 7, 5, 7, 1, 7 } },
    { '.', { 0, 0, 0, 0, 2 } },
    { '-', { 0, 0, 7, 0, 0 } },
    { '+', { 0, 2, 7, 2, 0 } },
    { 'e', { 0, 7, 5, 6, 3 } },
    /* The arm meets the stem through the crossbar, not across a corner.  It
       used to be { 4, 5, 6, 5, 5 }, whose second row is `x . x` -- and that
       right-hand pixel touches nothing orthogonally, so at a text scale of
       two on the sextant grid it is a lone two-by-two island floating beside
       the letter.  Photographed over the Abitibi magnetics it read as a
       checkerboard in the middle of "km", and it is the only glyph in the
       table with such a pixel; the full stop is the other and is one on
       purpose. */
    { 'k', { 4, 5, 7, 5, 5 } },
    { 'm', { 0, 0, 7, 7, 5 } },
    { 'd', { 1, 1, 3, 5, 7 } },
    { 'g', { 7, 5, 7, 1, 7 } },
    { 'n', { 0, 0, 6, 5, 5 } },
    { 'a', { 0, 3, 5, 5, 7 } },
    /* The rest of the letters came with units.  Only the ones above were here
       when the first unit was drawn, and degK came out as "deg": a missing
       letter leaves a gap, and at the end of a word nobody sees a gap. */
    { 'A', { 7, 5, 7, 5, 5 } },
    { 'B', { 7, 5, 6, 5, 7 } },
    { 'C', { 7, 4, 4, 4, 7 } },
    { 'D', { 6, 5, 5, 5, 6 } },
    { 'E', { 7, 4, 6, 4, 7 } },
    { 'F', { 7, 4, 6, 4, 4 } },
    { 'G', { 7, 4, 5, 5, 7 } },
    { 'H', { 5, 5, 7, 5, 5 } },
    { 'I', { 7, 2, 2, 2, 7 } },
    { 'J', { 1, 1, 1, 5, 7 } },
    { 'K', { 5, 5, 6, 5, 5 } },
    { 'L', { 4, 4, 4, 4, 7 } },
    { 'M', { 5, 7, 7, 5, 5 } },
    { 'N', { 7, 5, 5, 5, 5 } },
    { 'O', { 7, 5, 5, 5, 7 } },
    { 'P', { 7, 5, 7, 4, 4 } },
    { 'Q', { 7, 5, 5, 7, 1 } },
    { 'R', { 7, 5, 6, 5, 5 } },
    { 'S', { 7, 4, 7, 1, 7 } },
    { 'T', { 7, 2, 2, 2, 2 } },
    { 'U', { 5, 5, 5, 5, 7 } },
    { 'V', { 5, 5, 5, 7, 2 } },
    { 'W', { 5, 5, 7, 7, 5 } },
    { 'X', { 5, 7, 2, 7, 5 } },
    { 'Y', { 5, 5, 7, 2, 2 } },
    { 'Z', { 7, 3, 2, 6, 7 } },
    { 'b', { 4, 4, 7, 5, 7 } },
    { 'c', { 0, 0, 7, 4, 7 } },
    { 'f', { 3, 2, 7, 2, 2 } },
    { 'h', { 4, 4, 7, 5, 5 } },
    { 'i', { 0, 6, 2, 2, 7 } },
    { 'j', { 0, 1, 1, 5, 7 } },
    { 'l', { 6, 2, 2, 2, 7 } },
    { 'o', { 0, 0, 7, 5, 7 } },
    { 'p', { 0, 7, 5, 7, 4 } },
    { 'q', { 0, 7, 5, 7, 1 } },
    { 'r', { 0, 0, 7, 4, 4 } },
    { 's', { 0, 0, 3, 2, 6 } },
    { 't', { 2, 7, 2, 2, 3 } },
    { 'u', { 0, 0, 5, 5, 7 } },
    { 'v', { 0, 0, 5, 7, 2 } },
    { 'w', { 0, 0, 5, 7, 7 } },
    { 'x', { 0, 5, 7, 7, 5 } },
    { 'y', { 0, 5, 7, 1, 7 } },
    { 'z', { 0, 7, 3, 6, 7 } },
    { '/', { 1, 3, 2, 6, 4 } },
    { '^', { 2, 7, 5, 0, 0 } },
    { '_', { 0, 0, 0, 0, 7 } },
    { '(', { 3, 2, 2, 2, 3 } },
    { ')', { 6, 2, 2, 2, 6 } },
    { ' ', { 0, 0, 0, 0, 0 } }
};

#define GLYPH_W 3
#define GLYPH_H 5

static const uint8_t *glyph_for(char c)
{
    size_t i;

    for (i = 0; i < sizeof GLYPHS / sizeof GLYPHS[0]; i++)
        if (GLYPHS[i].c == c) return GLYPHS[i].row;
    return NULL;
}

int gty_render_can_write(const char *s)
{
    for (; *s; s++)
        if (!glyph_for(*s)) return 0;
    return 1;
}

int gty_render_text_width(const char *s, int scale)
{
    int n = 0;

    if (!s) return 0;
    while (*s) { n++; s++; }
    if (scale < 1) scale = 1;
    return n * (GLYPH_W + 1) * scale;
}

void gty_render_text(gty_image *img, int x, int y, int scale, const char *s,
                    const uint8_t rgb[3])
{
    if (!img || !img->rgb || !s) return;
    if (scale < 1) scale = 1;

    for (; *s; s++) {
        const uint8_t *g = glyph_for(*s);
        int row, col;

        if (g) {
            for (row = 0; row < GLYPH_H; row++)
                for (col = 0; col < GLYPH_W; col++)
                    if (g[row] & (1u << (GLYPH_W - 1 - col)))
                        fill_rect(img, x + col * scale, y + row * scale,
                                  scale, scale, rgb[0], rgb[1], rgb[2]);
        }
        x += (GLYPH_W + 1) * scale;
    }
}

/* A round number: 1, 2 or 5 times a power of ten, at or below `v`.  What a
   scale bar has to be, because "3.7 km" tells you nothing you can measure
   another distance against. */
static double nice_below(double v)
{
    double p = 1.0, m;

    if (!(v > 0.0)) return 0.0;
    while (v / p >= 10.0) p *= 10.0;
    while (v / p < 1.0)   p /= 10.0;
    m = v / p;
    return (m >= 5.0 ? 5.0 : m >= 2.0 ? 2.0 : 1.0) * p;
}

void gty_render_scalebar(gty_image *img, double world_per_px, int unit)
{
    static const uint8_t INK[3] = { 235, 235, 238 };
    char   label[32];
    double want, len;
    int    px, bh, pad, x0, y0, tscale, tw;

    if (!img || !img->rgb || !(world_per_px > 0.0)) return;

    tscale = img->w >= 900 ? 3 : img->w >= 400 ? 2 : 1;
    bh = tscale;
    pad = img->w / 80;
    if (pad < 1) pad = 1;
    /* A distance bar with no number on it measures nothing, so unlike the
       color ramp this is all or nothing: if the label will not fit without
       taking a fifth of the frame, there is no scale bar. */
    if (img->w < 120 ||
        img->h < 5 * (bh + 2 * tscale + GLYPH_H * tscale + pad)) return;

    /* Aim for a fifth of the width, then round down to something readable. */
    want = (double)img->w / 5.0 * world_per_px;
    len = nice_below(want);
    if (!(len > 0.0)) return;
    px = (int)(len / world_per_px + 0.5);
    if (px < 8 || px > img->w / 2) return;

    if (unit > 0) {
        if (len >= 1000.0) snprintf(label, sizeof label, "%g km", len / 1000.0);
        else               snprintf(label, sizeof label, "%g m", len);
    } else {
        snprintf(label, sizeof label, unit ? "%g" : "%g deg", len);
    }

    tw = gty_render_text_width(label, tscale);
    x0 = img->w - pad - (px > tw ? px : tw);
    y0 = img->h - pad - GLYPH_H * tscale - 2 * tscale - bh;
    if (x0 < 0 || y0 < 0) return;

    /* The bar, with a tick at each end so its extent is unambiguous, on a
     * dark plate.
     *
     * Two tones, because one cannot be read over a picture whose colors are
     * the data: near-white ink over a gray colormap on bright ground is
     * invisible, and it was -- over a checkerboard the bar and half of "5 km"
     * simply were not there, while the same bar over dark ground read
     * perfectly.  Two tones with an edge between them read over anything,
     * which is what every paper map does and for the same reason.
     *
     * A plate rather than a halo, and that is a change from what this did.
     * A halo is the right answer for a label that floats over the picture --
     * a grid number, a contour value -- because it costs only the pixels the
     * glyph itself covers, and there are many of them scattered anywhere.
     * This is one small widget in one corner, and the halo was doing it no
     * favors: the dark it drew was the union of a halo around the bar and a
     * halo around each glyph, which is not a rectangle.  The space in "5 km"
     * is wider than the halo is deep, so a column of the survey ran straight
     * through the middle of what reads as a box, and the box's own edge came
     * out ragged where the glyphs ended.  Photographed at 3.57:1 over the
     * Abitibi magnetics: a purple stripe between the "5" and the "k", and
     * two more notched out of the right-hand end.
     *
     * The plate is one rectangle instead of forty-two, it occludes about a
     * third more of the survey than the halo did -- 30x14 pixels against 22x11
     * of union at a text scale of two -- and every character cell it touches
     * now holds either plate and ink or plate and data.  Never three, which
     * is what a cell cannot draw. */
    {
        int wide = px > tw ? px : tw;
        int lo_y = y0 - bh - 2;
        int hi_y = y0 + bh + 2 * tscale + GLYPH_H * tscale + 2;

        fill_rect(img, x0 - 1, lo_y, wide + 2, hi_y - lo_y,
                  HALO_RGB[0], HALO_RGB[1], HALO_RGB[2]);
    }
    fill_rect(img, x0, y0, px, bh, INK[0], INK[1], INK[2]);
    fill_rect(img, x0, y0 - bh, bh, bh * 3, INK[0], INK[1], INK[2]);
    fill_rect(img, x0 + px - bh, y0 - bh, bh, bh * 3, INK[0], INK[1], INK[2]);
    gty_render_text(img, x0, y0 + 2 * tscale + bh, tscale, label, INK);
}

/* The same text, outlined, so it reads over a picture whose colors are the
   data rather than a background chosen to suit it.
 *
 * A single tone cannot: near-white ink over the light end of a gray colormap
 * is not faint, it is absent.  Measured over an all-light picture, the scale
 * bar contributed no dark pixel at all to the corner it occupies, and a
 * photograph of it over a checkerboard showed the bar and half of "5 km"
 * simply missing wherever the ground was white.
 *
 * Two tones with an edge between them read over anything, which is what
 * every paper map does and for the same reason.  The diagonals are in the
 * halo too, or the diagonal of a glyph sits on the picture unbacked; how far
 * it reaches, and why that is two pixels and not one, is at HALO_OFF. */
void gty_render_text_halo(gty_image *img, int x, int y, int scale,
                         const char *s, const uint8_t rgb[3])
{
    int k;

    for (k = 0; k < 14; k++)
        gty_render_text(img, x + HALO_OFF[k][0], y + HALO_OFF[k][1], scale, s,
                       HALO_RGB);
    gty_render_text(img, x, y, scale, s, rgb);
}

int gty_render_label_scale(const char *lo, const char *hi, int bw,
                          int tscale)
{
    int ls = tscale < 1 ? 1 : tscale;

    if (!lo || !hi || bw <= 0) return 0;

    /* One character of gap at the chosen scale, so the two numbers are two
       numbers rather than a run of digits.  Smaller text first: a legible
       small number beats a large mangled one. */
    while (ls > 1 && gty_render_text_width(lo, ls) +
                     gty_render_text_width(hi, ls) +
                     (GLYPH_W + 1) * ls > bw)
        ls--;

    if (gty_render_text_width(lo, ls) + gty_render_text_width(hi, ls) +
        (GLYPH_W + 1) * ls > bw)
        return 0;      /* not even the smallest fits: draw neither */
    return ls;
}

/* How many rows at the foot of the picture the bar will take, or 0 if it
   would not be drawn at all.
 *
 * The geometry is worked out twice from one place rather than guessed at by
 * the caller: the grid asks this so it does not write a northing label into
 * rows the bar is about to cover, and a caller that guessed would be wrong
 * on the sextant grid, where the bar drops its labels and takes a third of
 * the height it takes here. */
int gty_render_colorbar_rows(const gty_image *img, int labeled)
{
    int bh, pad, tscale, labels;

    if (!img || !img->rgb) return 0;

    bh = img->h / 28;
    if (bh < 2) bh = 2;
    if (bh > 14) bh = 14;
    pad = img->w / 80;
    if (pad < 1) pad = 1;
    tscale = img->w >= 900 ? 3 : img->w >= 400 ? 2 : 1;
    labels = labeled &&
             img->h >= 5 * (bh + 2 * tscale + GLYPH_H * tscale + pad);
    if (img->w / 4 < 16 || img->w < 48 || img->h < 4 * bh + 2 * pad) return 0;

    return labels ? pad + GLYPH_H * tscale + 2 * tscale + bh + 1
                  : pad + bh + 1;
}

void gty_render_colorbar(gty_image *img, const gty_render_opts *o,
                        const char *lo, const char *hi)
{
    static const uint8_t INK[3] = { 235, 235, 238 };
    int bw, bh, pad, x0, y0, x, tscale, labels;

    if (!img || !img->rgb || !o || !o->cmap) return;

    /* A quarter of the width, capped, and a height that stays a visible band
       without becoming a block.  Below a certain size there is no room for a
       scale that could be read, so none is drawn. */
    bw = img->w / 4;
    if (bw > 240) bw = 240;
    bh = img->h / 28;
    if (bh < 2) bh = 2;
    if (bh > 14) bh = 14;
    pad = img->w / 80;
    if (pad < 1) pad = 1;
    tscale = img->w >= 900 ? 3 : img->w >= 400 ? 2 : 1;
    /* Labels only where they would not cost a fifth of the frame.  On the
       sextant grid the whole framebuffer can be 96x39, and three rows of
       legend under a thirteen-row picture is not a trade worth making -- the
       ramp still says which end is which, and the numbers are in the status
       line either way. */
    labels = lo && hi &&
             img->h >= 5 * (bh + 2 * tscale + GLYPH_H * tscale + pad);
    if (bw < 16 || img->w < 48 || img->h < 4 * bh + 2 * pad) return;

    x0 = pad;
    y0 = labels ? img->h - pad - GLYPH_H * tscale - 2 * tscale - bh
                : img->h - pad - bh;
    if (y0 < 1) return;

    /* A frame only where there is resolution to spare.  On the sextant grid
       the whole framebuffer is 160x69, and a one-pixel border there is a
       third of the bar's height -- it stops being a frame and becomes the
       loudest thing on the screen. */
    if (bh >= 4) fill_rect(img, x0 - 1, y0 - 1, bw + 2, bh + 2, 200, 200, 204);

    for (x = 0; x < bw; x++) {
        int t = bw > 1 ? (x * 255) / (bw - 1) : 0;
        const uint8_t *c;

        /* Through the same table the picture went through, in the same order
           -- spread, then invert.  A bar drawn straight from the ramp under
           an equal-area picture is a legend for a picture that is not on
           screen: it would put the middle color at the middle value, when
           the whole point of equalizing is that it is not there. */
        if (o->tf) t = o->tf[t];
        c = o->cmap->rgb[o->invert ? 255 - t : t];
        fill_rect(img, x0 + x, y0, 1, bh, c[0], c[1], c[2]);
    }

    /* The ends of the ramp, written under the ends of the ramp.  Without
       them the bar says which color is high and nothing about how high.
     *
     * They have to be checked against the width of the bar first.  The bar is
     * a quarter of the frame and the numbers are whatever the data needs, so
     * a narrow window and a wide number collide: at 400 pixels, a range of
     * 1.247e-05 to 85.82 came out as `1.247e-086.82`, which is not two
     * numbers overlapping so much as one wrong one.  Smaller text is tried
     * first, since a legible small number beats a large mangled one, and if
     * even the smallest will not fit then neither is drawn -- the ramp still
     * says which end is which and the status line still has both. */
    if (labels) {
        int ls = gty_render_label_scale(lo, hi, bw, tscale);

        if (ls > 0) {
            int tw = gty_render_text_width(hi, ls);
            int ty = y0 + bh + 2 * tscale;

            gty_render_text_halo(img, x0, ty, ls, lo, INK);
            gty_render_text_halo(img, x0 + bw - tw, ty, ls, hi, INK);
        }
    }
}

void gty_render_prefetch(gty_tilecache *tc, gty_raster *r, const gty_view *v)
{
    const int level = gty_view_level(v, r->nlevels);
    const double lscale = (double)((int64_t)1 << level);
    const int tw = r->tile_w, th = r->tile_h;
    double x0, y0, x1, y1;
    int64_t tx0, ty0, tx1, ty1;

    gty_view_bounds(v, &x0, &y0, &x1, &y1);
    tx0 = (int64_t)floor(x0 / lscale) / tw;
    ty0 = (int64_t)floor(y0 / lscale) / th;
    tx1 = (int64_t)floor(x1 / lscale) / tw;
    ty1 = (int64_t)floor(y1 / lscale) / th;

    /* One ring of tiles around the viewport: enough that a pan of less than a
       tile never waits, without speculating so far that it displaces what is
       actually on screen. */
    for (int64_t ty = ty0 - 1; ty <= ty1 + 1; ty++) {
        for (int64_t tx = tx0 - 1; tx <= tx1 + 1; tx++) {
            if (tx >= tx0 && tx <= tx1 && ty >= ty0 && ty <= ty1) continue;
            gty_cache_prefetch(tc, level, tx, ty);
        }
    }
}

/* ------------------------------------------------------ region statistics */

int gty_render_stats(gty_tilecache *tc, gty_raster *r, int level,
                    double x0, double y0, double x1, double y1,
                    double plo, double phi, gty_stats *out)
{
    enum { MAXS = 128 * 128 };
    float *s;
    int    n, i0, i1, i;
    double sum = 0.0;

    memset(out, 0, sizeof *out);
    if (x1 < x0) { double t = x0; x0 = x1; x1 = t; }
    if (y1 < y0) { double t = y0; y0 = y1; y1 = t; }

    s = malloc(MAXS * sizeof *s);
    if (!s) return 0;
    n = sample_rect(tc, r, level, x0, y0, x1, y1, s, MAXS);
    if (n < 1) { free(s); return 0; }

    qsort(s, (size_t)n, sizeof *s, cmp_float);
    for (i = 0; i < n; i++) sum += s[i];

    if (plo < 0.0) plo = 0.0;
    if (phi > 100.0) phi = 100.0;
    i0 = (int)(plo / 100.0 * (n - 1) + 0.5);
    i1 = (int)(phi / 100.0 * (n - 1) + 0.5);
    i0 = GTY_CLAMP(i0, 0, n - 1);
    i1 = GTY_CLAMP(i1, i0, n - 1);

    out->n    = n;
    out->min  = s[0];
    out->max  = s[n - 1];
    out->mean = sum / n;
    out->lo   = s[i0];
    out->hi   = s[i1];
    /* A window of zero width would map every value to one color. */
    if (out->hi <= out->lo)
        out->hi = out->lo + (fabs(out->lo) > 1e-9 ? fabs(out->lo) * 1e-6 : 1e-9);

    free(s);
    return 1;
}

/* ---------------------------------------------------------- selection box */

static void px(gty_image *img, int x, int y, const uint8_t rgb[3])
{
    uint8_t *p;
    if (x < 0 || y < 0 || x >= img->w || y >= img->h) return;
    p = img->rgb + ((size_t)y * img->w + x) * 3;
    p[0] = rgb[0]; p[1] = rgb[1]; p[2] = rgb[2];
}

static void outline(gty_image *img, int x0, int y0, int x1, int y1,
                    const uint8_t rgb[3])
{
    int x, y;
    for (x = x0; x <= x1; x++) { px(img, x, y0, rgb); px(img, x, y1, rgb); }
    for (y = y0; y <= y1; y++) { px(img, x0, y, rgb); px(img, x1, y, rgb); }
}

void gty_render_rect(gty_image *img, int x0, int y0, int x1, int y1)
{
    /* Two outlines, light inside dark.  One color cannot be seen against
       every colormap -- white vanishes on the top of viridis, black on the
       bottom of gray -- and a pair always has one half that shows. */
    static const uint8_t DARK[3]  = {  0,   0,   0};
    static const uint8_t LIGHT[3] = {255, 255, 255};
    int t;

    if (x1 < x0) { t = x0; x0 = x1; x1 = t; }
    if (y1 < y0) { t = y0; y0 = y1; y1 = t; }

    outline(img, x0 - 1, y0 - 1, x1 + 1, y1 + 1, DARK);
    outline(img, x0,     y0,     x1,     y1,     LIGHT);
}

/* -------------------------------------------------------------- histogram */

int gty_render_sample_region(gty_tilecache *tc, gty_raster *r, int level,
                            double x0, double y0, double x1, double y1,
                            float *out, int max)
{
    if (x1 < x0) { double t = x0; x0 = x1; x1 = t; }
    if (y1 < y0) { double t = y0; y0 = y1; y1 = t; }
    return sample_rect(tc, r, level, x0, y0, x1, y1, out, max);
}

void gty_render_histogram(gty_image *img, const gty_render_opts *o,
                         const float *values, int n, double dmin, double dmax)
{
    enum { MAXBIN = 64 };
    int    bin[MAXBIN];
    int    nbin, i, x, w, h, pad, x0, y0, peak = 0;
    double span;

    if (!img || !img->rgb || !o || !o->cmap || n < 2) return;
    if (!(dmax > dmin)) return;

    w = img->w / 4;
    if (w > 256) w = 256;
    h = img->h / 8;
    if (h > 96) h = 96;
    pad = img->w / 80;
    if (pad < 1) pad = 1;
    /* Below this there is no room for a shape, only for a smudge that would
       be mistaken for one. */
    if (w < 8 || h < 6) return;

    /* Never more bins than there are columns to draw them in.  The sextant
       grid gives a framebuffer of 160x69, where a fixed sixty-four bins would
       be four columns wide in total; the number of bins is a property of the
       space available, not a constant. */
    nbin = w < MAXBIN ? w : MAXBIN;

    memset(bin, 0, sizeof bin);
    span = dmax - dmin;
    for (i = 0; i < n; i++) {
        int b = (int)(((double)values[i] - dmin) / span * nbin);
        bin[GTY_CLAMP(b, 0, nbin - 1)]++;
    }
    for (i = 0; i < nbin; i++) if (bin[i] > peak) peak = bin[i];
    if (peak < 1) return;

    /* Top right: the color scale has the bottom left and the distance scale
       the bottom right, and a histogram over the busiest part of an image is
       worse than one over a corner of it. */
    x0 = img->w - pad - w;
    y0 = pad;

    fill_rect(img, x0 - 1, y0 - 1, w + 2, h + 2, 200, 200, 204);
    fill_rect(img, x0, y0, w, h, 20, 20, 26);

    for (x = 0; x < w; x++) {
        int b = x * nbin / w;
        /* Height on a square root, not linearly: a radiometric channel is
           mostly background, and a linear axis draws one spike and sixty
           flat bins.  The shape of the tail is the part being looked at. */
        int bh = (int)(sqrt((double)bin[b] / peak) * (h - 1) + 0.5);
        /* The value this bin holds, and the color the picture is giving it
           -- so the histogram says which colors are in use, not merely how
           many samples there are. */
        double v = dmin + (b + 0.5) / nbin * span;
        /* Guarded like the identical expression in gty_render_profile: every
           range producer enforces vmax > vmin today, and this divide should
           not be the thing that notices when one stops. */
        double t = o->vmax > o->vmin ? (v - o->vmin) / (o->vmax - o->vmin)
                                     : 0.0;
        const uint8_t *c;
        uint8_t gray[3] = { 90, 90, 96 };

        if (t < 0.0 || t > 1.0) {
            /* Outside the display range: these samples are being flattened
               onto one end of the ramp, and that is what the user is trying
               to see when they open this. */
            c = gray;
        } else {
            int idx = (int)(t * 255.0 + 0.5);
            idx = GTY_CLAMP(idx, 0, 255);
            c = o->cmap->rgb[o->invert ? 255 - idx : idx];
        }
        if (bh > 0) fill_rect(img, x0 + x, y0 + h - bh, 1, bh, c[0], c[1], c[2]);
    }
}

/* ----------------------------------------------------------- profile */

int gty_render_sample_line(gty_tilecache *tc, gty_raster *r, int level,
                          double x0, double y0, double x1, double y1,
                          float *out, int n)
{
    const double lscale = (double)((int64_t)1 << level);
    lookup lk;
    int    i;

    /* One is a length too.  A line begins with its far end on its near one
       -- pressing V is exactly that -- and refusing to sample it left the
       caller with no readings for a point that has one, which reached the
       status line as "nothing along it" over a reading of -93.9.  The
       region has always answered n=1 for the same gesture.  The guard was
       here for the division below and not for anything else. */
    if (n < 1) return 0;
    lookup_init(&lk);

    for (i = 0; i < n; i++) {
        double  t = n > 1 ? (double)i / (n - 1) : 0.0;
        double  fx = (x0 + (x1 - x0) * t) / lscale;
        double  fy = (y0 + (y1 - y0) * t) / lscale;
        int64_t lx = (int64_t)floor(fx), ly = (int64_t)floor(fy);
        const float *tile;
        int     shift;
        float   value;

        out[i] = (float)NAN;
        if (lx < 0 || ly < 0 || lx >= r->lw[level] || ly >= r->lh[level])
            continue;
        tile = resolve(&lk, tc, r, level, lx, ly, &shift);
        if (!tile) continue;
        value = tile[((ly >> shift) % r->tile_h) * r->tile_w +
                     ((lx >> shift) % r->tile_w)];
        if (gty_raster_is_nodata(r, value)) continue;
        out[i] = value;
    }
    return n;
}

/* What a column of the plot shows, when there are fewer values than columns.
 *
 * Halfway between two bands is drawn as halfway between their values, which
 * is a line joining two readings and claims no more than that.  Beside a gap
 * there is nothing to join to, so the band keeps the few columns nearest it:
 * a lone band between two empty ones would otherwise not appear at all. */
static float between(const float *v, int n, double at)
{
    int    i = (int)at;
    double t = at - i;

    if (i >= n - 1) return v[n - 1];
    if (v[i] == v[i] && v[i + 1] == v[i + 1])
        return (float)(v[i] + (v[i + 1] - v[i]) * t);
    if (t < 0.1) return v[i];
    if (t > 0.9) return v[i + 1];
    return (float)NAN;
}

/* `band` is negative for a profile along the ground. */
static void plot(gty_image *img, const gty_render_opts *o,
                 const float *v, int n, int band)
{
    static const uint8_t INK[3] = { 235, 235, 238 };
    int    x, w, h, pad, x0, y0, i, prev = -1, any = 0;
    double lo = 0.0, hi = 0.0, span;

    if (!img || !img->rgb || !o || !o->cmap || n < 2) return;

    pad = img->w / 80;
    if (pad < 1) pad = 1;
    w = img->w - 2 * pad;
    h = img->h / 5;
    if (h > 160) h = 160;
    /* Small is still useful -- a sparkline says where the peaks are -- but
       below this it is a smudge that would be read as data.  The same floor
       the distribution uses, and for the same reason: the sextant grid gives
       a framebuffer of 160x69 and it should still get one. */
    if (w < 24 || h < 6) return;
    x0 = pad;
    y0 = pad;

    for (i = 0; i < n; i++) {
        if (!(v[i] == v[i])) continue;
        if (!any) { lo = hi = v[i]; any = 1; continue; }
        if (v[i] < lo) lo = v[i];
        if (v[i] > hi) hi = v[i];
    }
    if (!any && band < 0) return;
    /* Its own vertical scale, not the color range: a profile is read for
       the shape of the variation along it, and clipping that to whatever the
       picture happens to be stretched to would flatten the shape. */
    span = hi - lo;
    if (!(span > 0.0)) span = 1.0;

    fill_rect(img, x0 - 1, y0 - 1, w + 2, h + 2, 200, 200, 204);
    fill_rect(img, x0, y0, w, h, 20, 20, 26);
    if (band >= 0)
        fill_rect(img, x0 + (int)((double)band * (w - 1) / (n - 1) + 0.5), y0,
                  1, h, 110, 110, 118);
    if (!any) return;

    for (x = 0; x < w; x++) {
        double at = (double)x * (n - 1) / (w - 1);
        int   i0 = (int)(at + 0.5);
        float value = band >= 0 && n < w ? between(v, n, at)
                                         : v[i0 < n ? i0 : n - 1];
        int   yv, idx;
        double t;
        const uint8_t *c;

        if (!(value == value)) { prev = -1; continue; }

        yv = (int)((1.0 - ((double)value - lo) / span) * (h - 1) + 0.5);
        yv = GTY_CLAMP(yv, 0, h - 1);

        /* Colored by the colormap, so a point on the profile and the same
           point on the map are the same color and can be found by eye. */
        t = (o->vmax > o->vmin) ? ((double)value - o->vmin) /
                                  (o->vmax - o->vmin) : 0.5;
        idx = (int)(GTY_CLAMP(t, 0.0, 1.0) * 255.0 + 0.5);
        c = o->cmap->rgb[o->invert ? 255 - idx : idx];

        /* Join to the previous sample, or a steep section reads as a row of
           unconnected dots rather than as a slope. */
        if (prev >= 0) {
            int step = yv > prev ? 1 : -1, y;
            for (y = prev; y != yv; y += step)
                fill_rect(img, x0 + x, y0 + y, 1, 1, c[0], c[1], c[2]);
        }
        fill_rect(img, x0 + x, y0 + yv, 1, 1, c[0], c[1], c[2]);
        prev = yv;
    }

    /* The ends of its own scale, since they are not the color scale's. */
    if (h >= 24 && img->w >= 400) {
        char txt[24];
        int  ts = img->w >= 900 ? 2 : 1;

        snprintf(txt, sizeof txt, "%.4g", hi);
        gty_render_text_halo(img, x0 + 2, y0 + 2, ts, txt, INK);
        snprintf(txt, sizeof txt, "%.4g", lo);
        gty_render_text_halo(img, x0 + 2, y0 + h - GLYPH_H * ts - 2, ts, txt,
                            INK);
    }
}

void gty_render_profile(gty_image *img, const gty_render_opts *o,
                       const float *v, int n)
{
    plot(img, o, v, n, -1);
}

void gty_render_curve(gty_image *img, const gty_render_opts *o,
                      const float *v, int n, int band)
{
    plot(img, o, v, n, band < 0 ? 0 : band >= n ? n - 1 : band);
}

void gty_render_line(gty_image *img, int x0, int y0, int x1, int y1)
{
    /* The same two-tone outline the selection box uses, so a line and a box
       read as the same kind of mark.  Bresenham, drawn twice: the dark pass
       one pixel below and right, which is enough to separate it from the
       data underneath at any colormap. */
    static const uint8_t DARK[3]  = {  0,   0,   0};
    static const uint8_t LIGHT[3] = {255, 255, 255};
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, x = x0, y = y0;

    if (!img || !img->rgb) return;

    for (;;) {
        int e2;

        px(img, x + 1, y + 1, DARK);
        px(img, x, y, LIGHT);
        if (x == x1 && y == y1) break;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x += sx; }
        if (e2 <= dx) { err += dx; y += sy; }
    }
}
