#include "data/raster.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/geotiff.h"
#include "data/rvr.h"
#include "platform/platform.h"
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

int sc_raster_select_band(sc_raster *r, int band)
{
    if (!r || band < 0 || band >= r->nbands) return -1;
    if (band == r->band) return 0;
    if (!r->ops || !r->ops->select_band) return -1;
    if (r->ops->select_band(r, band) != 0) return -1;
    r->band = band;
    return 0;
}

/* Enough tiles to characterise a raster without reading it.  On a file with
   overviews the coarsest level is one tile and this never bites; on one
   without, it is the difference between a bounded estimate and reading
   everything. */
#define RANGE_TILES 16

int sc_raster_estimate_range(sc_raster *r, double *vmin, double *vmax)
{
    int      lv = r->nlevels - 1;
    int64_t  ntx = sc_raster_tiles_x(r, lv), nty = sc_raster_tiles_y(r, lv);
    int64_t  total = ntx * nty, step = 1;
    int64_t  n = (int64_t)r->tile_w * r->tile_h, i, k;
    float   *tile;
    double   lo = 0, hi = 0;
    int      any = 0;

    if (lv < 0 || ntx <= 0 || nty <= 0) return -1;
    if (total > RANGE_TILES) step = (total + RANGE_TILES - 1) / RANGE_TILES;

    tile = malloc((size_t)n * sizeof *tile);
    if (!tile) return -1;

    for (k = 0; k < total; k += step) {
        if (sc_raster_read_tile(r, lv, k % ntx, k / ntx, tile) != 0) continue;
        for (i = 0; i < n; i++) {
            float v = tile[i];
            if (sc_raster_is_nodata(r, v)) continue;
            /* An infinity is not a measurement, and one of them ruins the
               range for every real value beside it: the window becomes
               infinitely wide, every sample maps to the same colour, and the
               normalised position comes out NaN.  Skipped like nodata --
               which is what it is, arrived at by a division somewhere
               upstream rather than by a decision.  isfinite rather than a
               magnitude test: 3e38 is a perfectly good float32 and belongs in
               the range. */
            if (!isfinite(v)) continue;
            if (!any) { lo = hi = v; any = 1; }
            else if (v < lo) lo = v;
            else if (v > hi) hi = v;
        }
    }
    free(tile);
    if (!any) return -1;
    *vmin = lo;
    *vmax = hi;
    return 0;
}

/* Formats are told apart by their first bytes.  Extensions are a hint, not a
   fact -- a GeoTIFF may be called .tif, .tiff, .gtiff or nothing at all, and a
   file with the wrong extension should still open. */
sc_raster *sc_raster_open(const char *path, char *err, int errsz)
{
    uint8_t  magic[8];
    sc_file *f;
    int      got;

    f = sc_file_open_read(path);
    if (!f) {
        char why[160];
        sc_file_why(path, why, (int)sizeof why);
        snprintf(err, (size_t)errsz, "cannot open %s: %s", path, why);
        return NULL;
    }
    got = sc_file_pread(f, magic, sizeof magic, 0) == 0;
    sc_file_close(f);
    if (!got) {
        snprintf(err, (size_t)errsz, "%s: too short to be a raster", path);
        return NULL;
    }

    if (memcmp(magic, SC_RVR_MAGIC, 8) == 0)
        return sc_rvr_open(path, err, errsz);
    if ((magic[0] == 'I' && magic[1] == 'I') ||
        (magic[0] == 'M' && magic[1] == 'M'))
        return sc_geotiff_open(path, err, errsz);

    snprintf(err, (size_t)errsz,
             "%s: not a scintilla raster or a TIFF", path);
    return NULL;
}
