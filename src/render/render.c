#include "render/render.h"

#include <math.h>
#include <string.h>

#include "util/util.h"

void sc_image_resize(sc_image *img, int w, int h)
{
    size_t need;

    if (w < 1) w = 1;
    if (h < 1) h = 1;
    need = (size_t)w * (size_t)h * 3;
    if (need > img->cap) {
        img->rgb = sc_xrealloc(img->rgb, need);
        img->cap = need;
    }
    img->w = w;
    img->h = h;
}

void sc_image_free(sc_image *img)
{
    free(img->rgb);
    img->rgb = NULL;
    img->w = img->h = 0;
    img->cap = 0;
}

float sc_render_sample(sc_tilecache *tc, sc_raster *r, int level,
                       int64_t lx, int64_t ly)
{
    const float *tile;

    if (level < 0 || level >= r->nlevels) return (float)NAN;
    if (lx < 0 || ly < 0 || lx >= r->lw[level] || ly >= r->lh[level])
        return (float)NAN;
    tile = sc_cache_get(tc, level, lx / r->tile_w, ly / r->tile_h);
    return tile[(ly % r->tile_h) * r->tile_w + (lx % r->tile_w)];
}

int sc_render_sample_try(sc_tilecache *tc, sc_raster *r, int level,
                         int64_t lx, int64_t ly, float *out)
{
    const float *tile;

    if (level < 0 || level >= r->nlevels ||
        lx < 0 || ly < 0 || lx >= r->lw[level] || ly >= r->lh[level]) {
        *out = (float)NAN;
        return 1;                       /* definitively outside, not pending */
    }
    tile = sc_cache_try(tc, level, lx / r->tile_w, ly / r->tile_h);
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

    int64_t miss_tx[SC_MAX_LEVELS], miss_ty[SC_MAX_LEVELS];
    int     miss_valid[SC_MAX_LEVELS];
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
 * away instead of a placeholder colour. */
static const float *resolve(lookup *lk, sc_tilecache *tc, sc_raster *r,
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

        data = level == last ? sc_cache_get(tc, level, tx, ty)
                             : sc_cache_try(tc, level, tx, ty);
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

    while (x > from && floor(x_origin + (x - 1) * step) >= target) x--;
    while (x < wmax && floor(x_origin + x * step) < target) x++;
    return x;
}

int sc_render_visible_range(sc_tilecache *tc, sc_raster *r, const sc_view *v,
                            double *lo, double *hi)
{
    const int level = sc_view_level(v, r->nlevels);
    const double lscale = (double)((int64_t)1 << level);
    const int N = 128;
    double x0, y0, x1, y1, mn = 0, mx = 0;
    int seen = 0;
    lookup lk;

    lookup_init(&lk);
    sc_view_bounds(v, &x0, &y0, &x1, &y1);
    x0 /= lscale; y0 /= lscale;
    x1 /= lscale; y1 /= lscale;

    for (int j = 0; j < N; j++) {
        for (int i = 0; i < N; i++) {
            double fx = x0 + (x1 - x0) * (i + 0.5) / N;
            double fy = y0 + (y1 - y0) * (j + 0.5) / N;
            int64_t lx = (int64_t)floor(fx), ly = (int64_t)floor(fy);
            float value;

            if (lx < 0 || ly < 0 || lx >= r->lw[level] || ly >= r->lh[level])
                continue;
            /* Same progressive lookup the renderer uses, so the range is
               taken from the pixels actually on screen and the answer never
               waits on disk. */
            {
                int shift;
                const float *tile = resolve(&lk, tc, r, level, lx, ly, &shift);
                if (!tile) continue;
                value = tile[((ly >> shift) % r->tile_h) * r->tile_w +
                             ((lx >> shift) % r->tile_w)];
            }
            if (sc_raster_is_nodata(r, value)) continue;
            if (!seen)           { mn = mx = value; seen = 1; }
            else if (value < mn) { mn = value; }
            else if (value > mx) { mx = value; }
        }
    }
    if (!seen) return 0;
    if (mx <= mn) mx = mn + 1e-9;
    *lo = mn;
    *hi = mx;
    return 1;
}

void sc_render(sc_image *img, sc_tilecache *tc, sc_raster *r,
               const sc_view *v, const sc_render_opts *o)
{
    const int level = sc_view_level(v, r->nlevels);
    const double lscale = (double)((int64_t)1 << level);
    const int64_t lw = r->lw[level], lh = r->lh[level];
    const int tw = r->tile_w, th = r->tile_h;

    /* Level-space step per screen pixel, and the level-space coordinate of
       the centre of screen pixel (0, 0).  The image dimensions define the
       centre, not the view's, so an image that has not yet been resized to
       match is still centred rather than skewed. */
    const double step = v->scale / lscale;
    const double step_y = sc_view_scale_y(v) / lscale;
    const double x_origin = (v->cx / lscale) + (0.5 - img->w * 0.5) * step;
    const double y_origin = (v->cy / lscale) + (0.5 - img->h * 0.5) * step_y;

    const double span = o->vmax - o->vmin;
    const double norm = span != 0.0 ? (SC_CMAP_SIZE - 1) / span : 0.0;
    const sc_colormap *cm = o->cmap;

    lookup lk;

    lookup_init(&lk);

    for (int y = 0; y < img->h; y++) {
        uint8_t *out = img->rgb + (size_t)y * img->w * 3;
        double   fy = y_origin + y * step_y;
        int64_t  ly = (int64_t)floor(fy);
        int      x = 0;

        if (ly < 0 || ly >= lh) {
            for (int i = 0; i < img->w; i++) {
                out[i * 3 + 0] = o->bg[0];
                out[i * 3 + 1] = o->bg[1];
                out[i * 3 + 2] = o->bg[2];
            }
            continue;
        }

        /* Walk the row in runs that share one source tile.  At the level the
           view selects, one raster sample is roughly one screen pixel, so a
           run is most of a tile wide and the per-pixel work reduces to a
           lookup and a colour. */
        while (x < img->w) {
            int64_t lx = (int64_t)floor(x_origin + x * step);
            const float *tile;
            const float *row;
            int shift, x_end;
            int64_t tx, run_end_lx;

            if (lx < 0 || lx >= lw) {
                /* Outside the dataset: fill to wherever that stops being so. */
                x_end = lx < 0 ? x_reaching(0, x_origin, step, x, img->w)
                               : img->w;
                if (x_end <= x) x_end = x + 1;
                if (x_end > img->w) x_end = img->w;
                for (int i = x; i < x_end; i++) {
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
                out[x * 3 + 0] = o->loading_rgb[0];
                out[x * 3 + 1] = o->loading_rgb[1];
                out[x * 3 + 2] = o->loading_rgb[2];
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
            x_end = x_reaching((double)run_end_lx, x_origin, step, x, img->w);
            if (x_end <= x) x_end = x + 1;
            if (x_end > img->w) x_end = img->w;

            row = tile + (((ly >> shift) % th) * (int64_t)tw);

            for (int i = x; i < x_end; i++) {
                int64_t slx = (int64_t)floor(x_origin + i * step) >> shift;
                /* The base tile nests inside the resolved tile, so the column
                   within the resolved tile is just slx modulo the width. */
                float   value = row[slx % tw];
                uint8_t *px = out + (size_t)i * 3;
                int idx;
                double t;

                if (sc_raster_is_nodata(r, value)) {
                    px[0] = o->nodata_rgb[0];
                    px[1] = o->nodata_rgb[1];
                    px[2] = o->nodata_rgb[2];
                    continue;
                }
                t = ((double)value - o->vmin) * norm;
                idx = (int)(t < 0 ? 0 : t > SC_CMAP_SIZE - 1 ? SC_CMAP_SIZE - 1 : t);
                if (o->invert) idx = SC_CMAP_SIZE - 1 - idx;
                px[0] = cm->rgb[idx][0];
                px[1] = cm->rgb[idx][1];
                px[2] = cm->rgb[idx][2];
            }
            x = x_end;
        }
    }
}

/* A dark surround so the ramp reads against data of any colour, and a light
   frame so it reads against the background too. */
static void fill_rect(sc_image *img, int x0, int y0, int w, int h,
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

void sc_render_colorbar(sc_image *img, const sc_render_opts *o)
{
    int bw, bh, pad, x0, y0, x;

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
    if (bw < 16 || img->w < 48 || img->h < 4 * bh) return;

    x0 = pad;
    y0 = img->h - bh - pad;
    if (y0 < 0) return;

    /* A frame only where there is resolution to spare.  On the sextant grid
       the whole framebuffer is 160x69, and a one-pixel border there is a
       third of the bar's height -- it stops being a frame and becomes the
       loudest thing on the screen. */
    if (bh >= 4) fill_rect(img, x0 - 1, y0 - 1, bw + 2, bh + 2, 200, 200, 204);

    for (x = 0; x < bw; x++) {
        int t = bw > 1 ? (x * 255) / (bw - 1) : 0;
        const uint8_t *c = o->cmap->rgb[o->invert ? 255 - t : t];

        fill_rect(img, x0 + x, y0, 1, bh, c[0], c[1], c[2]);
    }
}

void sc_render_prefetch(sc_tilecache *tc, sc_raster *r, const sc_view *v)
{
    const int level = sc_view_level(v, r->nlevels);
    const double lscale = (double)((int64_t)1 << level);
    const int tw = r->tile_w, th = r->tile_h;
    double x0, y0, x1, y1;
    int64_t tx0, ty0, tx1, ty1;

    sc_view_bounds(v, &x0, &y0, &x1, &y1);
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
            sc_cache_prefetch(tc, level, tx, ty);
        }
    }
}
