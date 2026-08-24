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

int sc_render_visible_range(sc_tilecache *tc, sc_raster *r, const sc_view *v,
                            double *lo, double *hi)
{
    const int level = sc_view_level(v, r->nlevels);
    const double lscale = (double)((int64_t)1 << level);
    const int N = 128;
    double x0, y0, x1, y1, mn = 0, mx = 0;
    int seen = 0;

    sc_view_bounds(v, &x0, &y0, &x1, &y1);
    x0 /= lscale; y0 /= lscale;
    x1 /= lscale; y1 /= lscale;

    for (int j = 0; j < N; j++) {
        for (int i = 0; i < N; i++) {
            double fx = x0 + (x1 - x0) * (i + 0.5) / N;
            double fy = y0 + (y1 - y0) * (j + 0.5) / N;
            float value = sc_render_sample(tc, r, level, (int64_t)floor(fx),
                                           (int64_t)floor(fy));
            if (sc_raster_is_nodata(r, value)) continue;
            if (!seen)              { mn = mx = value; seen = 1; }
            else if (value < mn)    { mn = value; }
            else if (value > mx)    { mx = value; }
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
    const double x_origin = (v->cx / lscale) + (0.5 - img->w * 0.5) * step;
    const double y_origin = (v->cy / lscale) + (0.5 - img->h * 0.5) * step;

    const double span = o->vmax - o->vmin;
    const double norm = span != 0.0 ? (SC_CMAP_SIZE - 1) / span : 0.0;
    const sc_colormap *cm = o->cmap;

    for (int y = 0; y < img->h; y++) {
        uint8_t *out = img->rgb + (size_t)y * img->w * 3;
        double   fy = y_origin + y * step;
        int64_t  ly = (int64_t)floor(fy);
        int64_t  cur_tx = -1, cur_ty = -1;
        const float *tile = NULL;
        int64_t  in_tile_y = 0;

        if (ly < 0 || ly >= lh) {
            for (int x = 0; x < img->w; x++) {
                out[x * 3 + 0] = o->bg[0];
                out[x * 3 + 1] = o->bg[1];
                out[x * 3 + 2] = o->bg[2];
            }
            continue;
        }
        cur_ty = ly / th;
        in_tile_y = ly - cur_ty * th;

        for (int x = 0; x < img->w; x++) {
            double  fx = x_origin + x * step;
            int64_t lx = (int64_t)floor(fx);
            uint8_t *px = out + (size_t)x * 3;
            int64_t tx;
            float   value;
            int     idx;
            double  t;

            if (lx < 0 || lx >= lw) {
                px[0] = o->bg[0];
                px[1] = o->bg[1];
                px[2] = o->bg[2];
                continue;
            }

            tx = lx / tw;
            if (tx != cur_tx || tile == NULL) {
                /* Fetching makes the tile most-recently-used, so the pointer
                   stays valid until the next fetch.  We only ever hold one. */
                tile = sc_cache_get(tc, level, tx, cur_ty);
                cur_tx = tx;
            }

            value = tile[in_tile_y * tw + (lx - tx * tw)];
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
    }
}
