#include "data/raster.h"

#include <math.h>
#include <string.h>

#include "util/util.h"

int sc_dt_size(sc_datatype dt)
{
    switch (dt) {
    case SC_DT_F32: return 4;
    case SC_DT_F64: return 8;
    default:        return 0;
    }
}

const char *sc_dt_name(sc_datatype dt)
{
    switch (dt) {
    case SC_DT_F32: return "float32";
    case SC_DT_F64: return "float64";
    default:        return "unknown";
    }
}

void sc_raster_derive_levels(sc_raster *r, int nlevels)
{
    int i;

    if (nlevels < 1) nlevels = 1;
    if (nlevels > SC_MAX_LEVELS) nlevels = SC_MAX_LEVELS;
    r->nlevels = nlevels;
    r->lw[0] = r->width;
    r->lh[0] = r->height;
    for (i = 1; i < nlevels; i++) {
        r->lw[i] = (r->lw[i - 1] + 1) / 2;
        r->lh[i] = (r->lh[i - 1] + 1) / 2;
        if (r->lw[i] < 1) r->lw[i] = 1;
        if (r->lh[i] < 1) r->lh[i] = 1;
    }
}

int sc_raster_auto_levels(int64_t w, int64_t h, int tile_w, int tile_h)
{
    int n = 1;

    while (n < SC_MAX_LEVELS && (w > tile_w || h > tile_h)) {
        w = (w + 1) / 2;
        h = (h + 1) / 2;
        n++;
    }
    return n;
}

int64_t sc_raster_tiles_x(const sc_raster *r, int level)
{
    return (r->lw[level] + r->tile_w - 1) / r->tile_w;
}

int64_t sc_raster_tiles_y(const sc_raster *r, int level)
{
    return (r->lh[level] + r->tile_h - 1) / r->tile_h;
}

int64_t sc_raster_tile_count(const sc_raster *r, int level)
{
    return sc_raster_tiles_x(r, level) * sc_raster_tiles_y(r, level);
}

int sc_raster_read_tile(sc_raster *r, int level, int64_t tx, int64_t ty, float *dst)
{
    int64_t n = (int64_t)r->tile_w * r->tile_h;

    if (level < 0 || level >= r->nlevels ||
        tx < 0 || ty < 0 ||
        tx >= sc_raster_tiles_x(r, level) || ty >= sc_raster_tiles_y(r, level)) {
        for (int64_t i = 0; i < n; i++) dst[i] = (float)NAN;
        return 0;
    }
    return r->ops->read_tile(r, level, tx, ty, dst);
}

void sc_raster_close(sc_raster *r)
{
    if (!r) return;
    if (r->ops && r->ops->close) r->ops->close(r);
}

int sc_raster_is_nodata(const sc_raster *r, float v)
{
    if (isnan(v)) return 1;
    return r->has_nodata && (double)v == r->nodata;
}
