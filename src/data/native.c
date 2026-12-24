#include "data/native.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "platform/platform.h"
#include "util/util.h"

#define DEFAULT_TILE 256

/* ------------------------------------------------- little-endian accessors */

/* The format is little-endian by definition; on the platforms geotty
   targets these compile away, but writing them out keeps the format readable
   from a hex dump and portable if that ever stops being true. */

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void put_u64(uint8_t *p, uint64_t v)
{
    put_u32(p, (uint32_t)v);
    put_u32(p + 4, (uint32_t)(v >> 32));
}

static void put_f64(uint8_t *p, double v)
{
    uint64_t b;
    memcpy(&b, &v, 8);
    put_u64(p, b);
}

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t get_u64(const uint8_t *p)
{
    return (uint64_t)get_u32(p) | ((uint64_t)get_u32(p + 4) << 32);
}

static double get_f64(const uint8_t *p)
{
    uint64_t b = get_u64(p);
    double v;
    memcpy(&v, &b, 8);
    return v;
}

/* Header field offsets; see docs/FORMAT.md. */
enum {
    H_MAGIC      = 0,    /* 8  */
    H_VERSION    = 8,    /* u32 */
    H_DATATYPE   = 12,   /* u32 */
    H_WIDTH      = 16,   /* i64 */
    H_HEIGHT     = 24,   /* i64 */
    H_TILE_W     = 32,   /* u32 */
    H_TILE_H     = 36,   /* u32 */
    H_GT         = 40,   /* 6 x f64 */
    H_NODATA     = 88,   /* f64 */
    H_HAS_NODATA = 96,   /* u8  */
    H_HAS_RANGE  = 97,   /* u8  */
    H_NLEVELS    = 100,  /* u32 */
    H_VMIN       = 104,  /* f64 */
    H_VMAX       = 112,  /* f64 */
    H_LEVELTAB   = 120,  /* u64 */
    H_CRS        = 128   /* 64 bytes, NUL padded */
};

#define LEVEL_REC 32     /* i64 w, i64 h, u64 offset, u64 reserved */

static uint64_t align_up(uint64_t v, uint64_t a) { return (v + a - 1) / a * a; }

static void seterr(char *err, int errsz, const char *fmt, ...)
{
    va_list ap;
    if (!err || errsz <= 0) return;
    va_start(ap, fmt);
    vsnprintf(err, (size_t)errsz, fmt, ap);
    va_end(ap);
}

/* ------------------------------------------------------------------ reader */

typedef struct {
    gty_file *f;
    uint64_t level_off[GTY_MAX_LEVELS];
    int      dtsize;
} native_impl;

static int native_read_tile(gty_raster *r, int level, int64_t tx, int64_t ty, float *dst)
{
    native_impl *im = r->impl;
    int64_t   n = (int64_t)r->tile_w * r->tile_h;
    int64_t   tiles_x = gty_raster_tiles_x(r, level);
    uint64_t  off = im->level_off[level] +
                    (uint64_t)((ty * tiles_x + tx) * n * im->dtsize);

    if (r->dt == GTY_DT_F32)
        return gty_file_pread(im->f, dst, (size_t)n * 4, off);

    /* float64 needs a scratch buffer.  Allocating per call keeps read_tile
       free of shared state, which matters once worker threads read tiles. */
    double *tmp = malloc((size_t)n * sizeof *tmp);
    if (!tmp) return -1;
    if (gty_file_pread(im->f, tmp, (size_t)n * 8, off) != 0) {
        free(tmp);
        return -1;
    }
    for (int64_t i = 0; i < n; i++) dst[i] = (float)tmp[i];
    free(tmp);
    return 0;
}

static void native_close(gty_raster *r)
{
    native_impl *im = r->impl;
    if (im) {
        gty_file_close(im->f);
        free(im);
    }
    free(r);
}

static const gty_raster_ops NATIVE_OPS = { native_read_tile, native_close, NULL,
                                      NULL };

gty_raster *gty_native_open(const char *path, char *err, int errsz)
{
    uint8_t   hdr[GTY_NATIVE_HEADER_SIZE];
    uint8_t   rec[LEVEL_REC];
    gty_file  *f;
    gty_raster *r;
    native_impl *im;
    uint64_t  tab;
    int       i, nlevels;

    f = gty_file_open_read(path);
    if (!f) {
        {
            char why[160];
            gty_file_why(path, why, (int)sizeof why);
            seterr(err, errsz, "cannot open %s: %s", path, why);
        }
        return NULL;
    }
    if (gty_file_pread(f, hdr, sizeof hdr, 0) != 0) {
        seterr(err, errsz, "%s: too short to be a raster", path);
        gty_file_close(f);
        return NULL;
    }
    if (memcmp(hdr + H_MAGIC, GTY_NATIVE_MAGIC, 8) != 0) {
        seterr(err, errsz, "%s: not a geotty raster", path);
        gty_file_close(f);
        return NULL;
    }
    if (get_u32(hdr + H_VERSION) != GTY_NATIVE_VERSION) {
        seterr(err, errsz, "%s: unsupported version %u", path,
               get_u32(hdr + H_VERSION));
        gty_file_close(f);
        return NULL;
    }

    r  = gty_xcalloc(1, sizeof *r);
    im = gty_xcalloc(1, sizeof *im);
    im->f = f;

    r->width  = (int64_t)get_u64(hdr + H_WIDTH);
    r->height = (int64_t)get_u64(hdr + H_HEIGHT);
    r->tile_w = (int)get_u32(hdr + H_TILE_W);
    r->tile_h = (int)get_u32(hdr + H_TILE_H);
    r->dt     = (gty_datatype)get_u32(hdr + H_DATATYPE);
    /* The format stores one band and always has.  Saying so is not
       bookkeeping: nbands left at zero meant three call sites had to write
       `nbands > 0 ? nbands : 1` to compensate, and the log said "0 bands". */
    r->nbands = 1;
    for (i = 0; i < 6; i++) r->gt.a[i] = get_f64(hdr + H_GT + 8 * i);
    r->nodata     = get_f64(hdr + H_NODATA);
    r->has_nodata = hdr[H_HAS_NODATA] != 0;
    r->has_range  = hdr[H_HAS_RANGE] != 0;
    r->vmin       = get_f64(hdr + H_VMIN);
    r->vmax       = get_f64(hdr + H_VMAX);
    nlevels       = (int)get_u32(hdr + H_NLEVELS);
    tab           = get_u64(hdr + H_LEVELTAB);
    memcpy(r->crs, hdr + H_CRS, 63);
    r->crs[63] = 0;
    /* The whole path as well as the basename: the name is for the status
       line and the path is what opens the file a second time, which is what
       reloading a rewritten file needs. */
    gty_utf8_copy_str(r->name, sizeof r->name, gty_path_basename(path));
    snprintf(r->path, sizeof r->path, "%s", path);

    if (r->width <= 0 || r->height <= 0 || r->tile_w <= 0 || r->tile_h <= 0 ||
        r->dt >= GTY_DT_COUNT || nlevels < 1 || nlevels > GTY_MAX_LEVELS) {
        seterr(err, errsz, "%s: header is inconsistent", path);
        goto fail;
    }
    im->dtsize = gty_dt_size(r->dt);
    snprintf(r->dtname, sizeof r->dtname, "%s", gty_dt_name(r->dt));
    snprintf(r->detail, sizeof r->detail, "geotty raster v%d, tiles %dx%d",
             GTY_NATIVE_VERSION, r->tile_w, r->tile_h);

    gty_raster_derive_levels(r, nlevels);
    for (i = 0; i < nlevels; i++) {
        if (gty_file_pread(f, rec, sizeof rec, tab + (uint64_t)i * LEVEL_REC) != 0) {
            seterr(err, errsz, "%s: truncated level table", path);
            goto fail;
        }
        /* The pyramid geometry is derived, not trusted; the stored dimensions
           are a consistency check. */
        if ((int64_t)get_u64(rec) != r->lw[i] ||
            (int64_t)get_u64(rec + 8) != r->lh[i]) {
            seterr(err, errsz, "%s: level %d dimensions disagree", path, i);
            goto fail;
        }
        im->level_off[i] = get_u64(rec + 16);
    }

    /* A file shorter than its own layout is truncated, and opening it anyway
       is the worst of the options.  A read past the end fails, the cache fills
       the tile with NaN, and the renderer draws NaN as nodata -- so half a
       downloaded survey reads as a survey with a hole in it.  "No value was
       recorded here" is a statement about the ground; "these bytes never
       arrived" is a statement about the file, and a viewer that cannot tell
       them apart is worse than one that refuses. */
    {
        int64_t  size = gty_file_size(f);
        uint64_t need = 0;

        for (i = 0; i < nlevels; i++) {
            uint64_t end = im->level_off[i] +
                           (uint64_t)gty_raster_tile_count(r, i) *
                           (uint64_t)r->tile_w * (uint64_t)r->tile_h *
                           (uint64_t)im->dtsize;
            if (end > need) need = end;
        }
        if (size >= 0 && (uint64_t)size < need) {
            /* In the unit somebody would say it in.  This counted in
               megabytes whatever the number, so the two-kilobyte head of a
               survey read as "the file has 0.0 MB" -- true to one decimal
               place, and no help in telling an empty file from a nearly
               complete one.  ERS had the better version of this and now
               they share it. */
            char wants[32], has[32], missing[32];

            gty_human_bytes(wants, sizeof wants, (double)need);
            gty_human_bytes(has, sizeof has, (double)size);
            gty_human_bytes(missing, sizeof missing,
                           (double)(need - (uint64_t)size));
            seterr(err, errsz,
                   "%s: truncated -- %lldx%lld %s in %d levels needs "
                   "%s and the file has %s, so %s never arrived "
                   "(an interrupted copy or download looks like this)",
                   path, (long long)r->width, (long long)r->height, r->dtname,
                   nlevels, wants, has, missing);
            goto fail;
        }
    }

    r->ops  = &NATIVE_OPS;
    r->impl = im;
    return r;

fail:
    gty_file_close(f);
    free(im);
    free(r);
    return NULL;
}

/* ------------------------------------------------------------------ writer */

struct gty_native_writer {
    gty_file    *f;
    char        path[512];
    gty_native_spec spec;
    int         nlevels;
    int64_t     lw[GTY_MAX_LEVELS], lh[GTY_MAX_LEVELS];
    uint64_t    level_off[GTY_MAX_LEVELS];
    int         dtsize;

    int64_t tiles_x0;       /* tiles across at level 0                   */
    float  *rowbuf;         /* one level-0 tile row, tile-major          */
    int64_t rows_written;
    int64_t tile_row;       /* index of the tile row rowbuf holds        */

    double fill;            /* value written outside the raster          */
    double vmin, vmax;
    int    seen_value;
    int    failed;
};

static void writer_free(gty_native_writer *w)
{
    if (!w) return;
    gty_file_close(w->f);
    free(w->rowbuf);
    free(w);
}

static void fill_span(float *p, int64_t n, float v)
{
    for (int64_t i = 0; i < n; i++) p[i] = v;
}

/* Converts a run of floats to the on-disk type and writes it. */
static int write_samples(gty_native_writer *w, const float *src, int64_t n, uint64_t off)
{
    if (w->spec.dt == GTY_DT_F32)
        return gty_file_pwrite(w->f, src, (size_t)n * 4, off);

    double *tmp = malloc((size_t)n * sizeof *tmp);
    int rc;
    if (!tmp) return -1;
    for (int64_t i = 0; i < n; i++) tmp[i] = src[i];
    rc = gty_file_pwrite(w->f, tmp, (size_t)n * 8, off);
    free(tmp);
    return rc;
}

gty_native_writer *gty_native_create(const char *path, const gty_native_spec *spec,
                             char *err, int errsz)
{
    gty_native_writer *w;
    uint64_t cur;
    int i;

    if (spec->width <= 0 || spec->height <= 0) {
        seterr(err, errsz, "raster dimensions must be positive");
        return NULL;
    }
    if (spec->dt >= GTY_DT_COUNT) {
        seterr(err, errsz, "unsupported datatype");
        return NULL;
    }

    w = gty_xcalloc(1, sizeof *w);
    w->spec = *spec;
    if (w->spec.tile_w <= 0) w->spec.tile_w = DEFAULT_TILE;
    if (w->spec.tile_h <= 0) w->spec.tile_h = DEFAULT_TILE;
    w->dtsize = gty_dt_size(w->spec.dt);
    snprintf(w->path, sizeof w->path, "%s", path);

    w->nlevels = spec->nlevels > 0
                     ? spec->nlevels
                     : gty_raster_auto_levels(spec->width, spec->height,
                                             w->spec.tile_w, w->spec.tile_h);
    if (w->nlevels > GTY_MAX_LEVELS) w->nlevels = GTY_MAX_LEVELS;

    w->lw[0] = spec->width;
    w->lh[0] = spec->height;
    for (i = 1; i < w->nlevels; i++) {
        w->lw[i] = (w->lw[i - 1] + 1) / 2;
        w->lh[i] = (w->lh[i - 1] + 1) / 2;
        if (w->lw[i] < 1) w->lw[i] = 1;
        if (w->lh[i] < 1) w->lh[i] = 1;
    }

    /* Every level has a known size, so the whole layout is fixed up front. */
    cur = align_up(GTY_NATIVE_HEADER_SIZE + (uint64_t)w->nlevels * LEVEL_REC,
                   GTY_NATIVE_DATA_ALIGN);
    for (i = 0; i < w->nlevels; i++) {
        int64_t tx = (w->lw[i] + w->spec.tile_w - 1) / w->spec.tile_w;
        int64_t ty = (w->lh[i] + w->spec.tile_h - 1) / w->spec.tile_h;
        w->level_off[i] = cur;
        cur += (uint64_t)tx * ty * w->spec.tile_w * w->spec.tile_h * w->dtsize;
    }

    w->tiles_x0 = (w->lw[0] + w->spec.tile_w - 1) / w->spec.tile_w;
    w->rowbuf = malloc((size_t)w->tiles_x0 * w->spec.tile_w * w->spec.tile_h *
                       sizeof *w->rowbuf);
    if (!w->rowbuf) {
        seterr(err, errsz, "cannot buffer a tile row (%lld tiles wide)",
               (long long)w->tiles_x0);
        free(w);
        return NULL;
    }

    w->fill = spec->has_nodata ? spec->nodata : NAN;
    fill_span(w->rowbuf, (int64_t)w->tiles_x0 * w->spec.tile_w * w->spec.tile_h,
              (float)w->fill);
    w->vmin = w->vmax = 0.0;

    w->f = gty_file_create(path);
    if (!w->f) {
        seterr(err, errsz, "cannot create %s", path);
        free(w->rowbuf);
        free(w);
        return NULL;
    }
    return w;
}

static int flush_tile_row(gty_native_writer *w)
{
    int64_t per_tile = (int64_t)w->spec.tile_w * w->spec.tile_h;
    int64_t n = w->tiles_x0 * per_tile;
    uint64_t off = w->level_off[0] +
                   (uint64_t)(w->tile_row * n * w->dtsize);

    if (write_samples(w, w->rowbuf, n, off) != 0) return -1;
    fill_span(w->rowbuf, n, (float)w->fill);
    w->tile_row++;
    return 0;
}

int gty_native_write_row(gty_native_writer *w, const double *row)
{
    int64_t ly, x;
    int64_t per_tile;

    if (w->failed) return -1;
    if (w->rows_written >= w->lh[0]) return -1;

    ly = w->rows_written % w->spec.tile_h;
    per_tile = (int64_t)w->spec.tile_w * w->spec.tile_h;

    for (x = 0; x < w->lw[0]; x++) {
        int64_t tx = x / w->spec.tile_w;
        int64_t lx = x - tx * w->spec.tile_w;
        double  v = row[x];

        w->rowbuf[tx * per_tile + ly * w->spec.tile_w + lx] = (float)v;
        if (!isnan(v) && !(w->spec.has_nodata && v == w->spec.nodata)) {
            if (!w->seen_value) {
                w->vmin = w->vmax = v;
                w->seen_value = 1;
            } else {
                if (v < w->vmin) w->vmin = v;
                if (v > w->vmax) w->vmax = v;
            }
        }
    }

    w->rows_written++;
    if (ly == w->spec.tile_h - 1 || w->rows_written == w->lh[0]) {
        if (flush_tile_row(w) != 0) {
            w->failed = 1;
            return -1;
        }
    }
    return 0;
}

/* Reads one stored tile from an already-written level. */
static int read_back(gty_native_writer *w, int level, int64_t tx, int64_t ty, float *dst)
{
    int64_t per_tile = (int64_t)w->spec.tile_w * w->spec.tile_h;
    int64_t tiles_x = (w->lw[level] + w->spec.tile_w - 1) / w->spec.tile_w;
    int64_t tiles_y = (w->lh[level] + w->spec.tile_h - 1) / w->spec.tile_h;
    uint64_t off;

    if (tx < 0 || ty < 0 || tx >= tiles_x || ty >= tiles_y) {
        fill_span(dst, per_tile, (float)NAN);
        return 0;
    }
    off = w->level_off[level] + (uint64_t)((ty * tiles_x + tx) * per_tile * w->dtsize);

    if (w->spec.dt == GTY_DT_F32)
        return gty_file_pread(w->f, dst, (size_t)per_tile * 4, off);

    double *tmp = malloc((size_t)per_tile * sizeof *tmp);
    if (!tmp) return -1;
    if (gty_file_pread(w->f, tmp, (size_t)per_tile * 8, off) != 0) {
        free(tmp);
        return -1;
    }
    for (int64_t i = 0; i < per_tile; i++) dst[i] = (float)tmp[i];
    free(tmp);
    return 0;
}

/* Builds level L from level L-1.  Because tiles are the same size at every
   level and decimation is exactly two, output tile (tx, ty) is fed by source
   tiles (2tx + dx, 2ty + dy) and nothing else. */
static int build_level(gty_native_writer *w, int level, float *src[4], float *dst)
{
    int tw = w->spec.tile_w, th = w->spec.tile_h;
    int64_t per_tile = (int64_t)tw * th;
    int64_t tiles_x = (w->lw[level] + tw - 1) / tw;
    int64_t tiles_y = (w->lh[level] + th - 1) / th;
    int64_t tx, ty;
    int isnd = w->spec.has_nodata;
    double nd = w->spec.nodata;

    for (ty = 0; ty < tiles_y; ty++) {
        for (tx = 0; tx < tiles_x; tx++) {
            for (int q = 0; q < 4; q++)
                if (read_back(w, level - 1, 2 * tx + (q & 1), 2 * ty + (q >> 1),
                              src[q]) != 0)
                    return -1;

            for (int y = 0; y < th; y++) {
                for (int x = 0; x < tw; x++) {
                    int sy = y * 2, sx = x * 2;
                    double sum = 0.0;
                    int    cnt = 0;

                    for (int dy = 0; dy < 2; dy++) {
                        for (int dx = 0; dx < 2; dx++) {
                            int gx = sx + dx, gy = sy + dy;
                            int q = (gx >= tw) | ((gy >= th) << 1);
                            float v = src[q][(gy % th) * tw + (gx % tw)];
                            if (isnan(v) || (isnd && (double)v == nd)) continue;
                            sum += v;
                            cnt++;
                        }
                    }
                    dst[y * tw + x] = cnt ? (float)(sum / cnt)
                                          : (float)(isnd ? nd : NAN);
                }
            }

            if (write_samples(w, dst, per_tile,
                              w->level_off[level] +
                                  (uint64_t)((ty * tiles_x + tx) * per_tile *
                                             w->dtsize)) != 0)
                return -1;
        }
    }
    return 0;
}

static int write_header(gty_native_writer *w)
{
    uint8_t hdr[GTY_NATIVE_HEADER_SIZE];
    uint8_t rec[LEVEL_REC];
    int i;

    memset(hdr, 0, sizeof hdr);
    memcpy(hdr + H_MAGIC, GTY_NATIVE_MAGIC, 8);
    put_u32(hdr + H_VERSION, GTY_NATIVE_VERSION);
    put_u32(hdr + H_DATATYPE, (uint32_t)w->spec.dt);
    put_u64(hdr + H_WIDTH, (uint64_t)w->lw[0]);
    put_u64(hdr + H_HEIGHT, (uint64_t)w->lh[0]);
    put_u32(hdr + H_TILE_W, (uint32_t)w->spec.tile_w);
    put_u32(hdr + H_TILE_H, (uint32_t)w->spec.tile_h);
    for (i = 0; i < 6; i++) put_f64(hdr + H_GT + 8 * i, w->spec.gt.a[i]);
    put_f64(hdr + H_NODATA, w->spec.nodata);
    hdr[H_HAS_NODATA] = (uint8_t)(w->spec.has_nodata != 0);
    hdr[H_HAS_RANGE]  = (uint8_t)(w->seen_value != 0);
    put_u32(hdr + H_NLEVELS, (uint32_t)w->nlevels);
    put_f64(hdr + H_VMIN, w->vmin);
    put_f64(hdr + H_VMAX, w->vmax);
    put_u64(hdr + H_LEVELTAB, GTY_NATIVE_HEADER_SIZE);
    if (w->spec.crs) {
        size_t n = strlen(w->spec.crs);
        if (n > 63) n = 63;
        memcpy(hdr + H_CRS, w->spec.crs, n);
    }
    if (gty_file_pwrite(w->f, hdr, sizeof hdr, 0) != 0) return -1;

    for (i = 0; i < w->nlevels; i++) {
        memset(rec, 0, sizeof rec);
        put_u64(rec, (uint64_t)w->lw[i]);
        put_u64(rec + 8, (uint64_t)w->lh[i]);
        put_u64(rec + 16, w->level_off[i]);
        if (gty_file_pwrite(w->f, rec, sizeof rec,
                           GTY_NATIVE_HEADER_SIZE + (uint64_t)i * LEVEL_REC) != 0)
            return -1;
    }
    return 0;
}

int gty_native_finish(gty_native_writer *w, char *err, int errsz)
{
    int64_t per_tile;
    float *pool = NULL, *src[4], *dst;
    int level, rc = -1;

    if (!w) return -1;
    if (w->failed) {
        seterr(err, errsz, "write failed earlier");
        goto out;
    }
    if (w->rows_written != w->lh[0]) {
        seterr(err, errsz, "only %lld of %lld rows written",
               (long long)w->rows_written, (long long)w->lh[0]);
        goto out;
    }

    per_tile = (int64_t)w->spec.tile_w * w->spec.tile_h;
    pool = malloc((size_t)per_tile * 5 * sizeof *pool);
    if (!pool) {
        seterr(err, errsz, "out of memory building overviews");
        goto out;
    }
    for (int i = 0; i < 4; i++) src[i] = pool + per_tile * i;
    dst = pool + per_tile * 4;

    for (level = 1; level < w->nlevels; level++) {
        if (build_level(w, level, src, dst) != 0) {
            seterr(err, errsz, "failed building overview level %d", level);
            goto out;
        }
    }

    if (write_header(w) != 0) {
        seterr(err, errsz, "failed writing header");
        goto out;
    }
    rc = 0;

out:
    free(pool);
    writer_free(w);
    return rc;
}
