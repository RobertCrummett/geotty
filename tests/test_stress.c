/* test_stress.c -- randomised and adversarial tests.
 *
 * The generator is a fixed-seed xorshift so a failure always reproduces.
 * These tests are the ones that catch tile-edge arithmetic, cache eviction
 * bugs and parser overruns; run them under the address sanitiser as well
 * (build.ps1 -Asan) and they check memory safety too. */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/rvr.h"
#include "data/tilecache.h"
#include "platform/platform.h"
#include "render/render.h"
#include "terminal/input.h"
#include "test.h"
#include "ui/view.h"
#include "util/util.h"

#define TMPFILE "rv_test_stress.rvr"

static uint64_t g_rng = 0x243f6a8885a308d3ull;

static uint64_t rnd(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 7;
    g_rng ^= g_rng << 17;
    return g_rng;
}

static int rnd_range(int lo, int hi)   /* inclusive */
{
    return lo + (int)(rnd() % (uint64_t)(hi - lo + 1));
}

static double rnd_unit(void)
{
    return (double)(rnd() >> 11) / (double)(1ull << 53);
}

/* ------------------------------------------------- pyramid correctness */

/* The value stored at (x, y), and whether it is a hole. */
static double cell_value(int64_t x, int64_t y, int *hole)
{
    *hole = (x % 17 == 3 && y % 13 == 5);
    return x * 0.5 - y * 0.25;
}

/* Builds the pyramid the writer should have produced, in float, so the
   comparison is exact rather than approximate. */
static float **build_reference(int64_t w, int64_t h, int nlevels,
                               const int64_t *lw, const int64_t *lh,
                               int has_nodata, double nodata)
{
    float **ref = rv_xcalloc((size_t)nlevels, sizeof *ref);

    ref[0] = rv_xmalloc((size_t)w * h * sizeof **ref);
    for (int64_t y = 0; y < h; y++) {
        for (int64_t x = 0; x < w; x++) {
            int hole;
            double v = cell_value(x, y, &hole);
            ref[0][y * w + x] =
                hole ? (float)(has_nodata ? nodata : NAN) : (float)v;
        }
    }

    for (int L = 1; L < nlevels; L++) {
        ref[L] = rv_xmalloc((size_t)lw[L] * lh[L] * sizeof **ref);
        for (int64_t y = 0; y < lh[L]; y++) {
            for (int64_t x = 0; x < lw[L]; x++) {
                double sum = 0;
                int cnt = 0;
                for (int dy = 0; dy < 2; dy++) {
                    for (int dx = 0; dx < 2; dx++) {
                        int64_t sx = 2 * x + dx, sy = 2 * y + dy;
                        float v;
                        if (sx >= lw[L - 1] || sy >= lh[L - 1]) continue;
                        v = ref[L - 1][sy * lw[L - 1] + sx];
                        if (isnan(v) || (has_nodata && (double)v == nodata))
                            continue;
                        sum += v;
                        cnt++;
                    }
                }
                ref[L][y * lw[L] + x] =
                    cnt ? (float)(sum / cnt)
                        : (float)(has_nodata ? nodata : NAN);
            }
        }
    }
    return ref;
}

static void free_reference(float **ref, int nlevels)
{
    for (int i = 0; i < nlevels; i++) free(ref[i]);
    free(ref);
}

/* Writes a raster of the given shape, then checks every sample of every
   pyramid level against the reference, including the padding outside the
   raster inside edge tiles. */
static void check_one_geometry(int64_t w, int64_t h, int tw, int th,
                               rv_datatype dt, int has_nodata)
{
    rv_rvr_spec spec;
    rv_rvr_writer *wr;
    rv_raster *r;
    char err[256] = {0};
    double *row;
    float *tile, **ref;
    const double nodata = -9999.0;
    int bad = 0;

    memset(&spec, 0, sizeof spec);
    spec.width = w;
    spec.height = h;
    spec.dt = dt;
    spec.tile_w = tw;
    spec.tile_h = th;
    spec.has_nodata = has_nodata;
    spec.nodata = nodata;
    rv_gt_identity(&spec.gt);

    wr = rv_rvr_create(TMPFILE, &spec, err, sizeof err);
    CHECK(wr != NULL);
    if (!wr) return;

    row = rv_xmalloc((size_t)w * sizeof *row);
    for (int64_t y = 0; y < h; y++) {
        for (int64_t x = 0; x < w; x++) {
            int hole;
            double v = cell_value(x, y, &hole);
            row[x] = hole ? (has_nodata ? nodata : NAN) : v;
        }
        if (rv_rvr_write_row(wr, row) != 0) bad = 1;
    }
    free(row);
    CHECK(!bad);
    CHECK(rv_rvr_finish(wr, err, sizeof err) == 0);

    r = rv_rvr_open(TMPFILE, err, sizeof err);
    CHECK(r != NULL);
    if (!r) return;
    CHECK(r->width == w && r->height == h);
    CHECK(r->tile_w == tw && r->tile_h == th);

    ref = build_reference(w, h, r->nlevels, r->lw, r->lh, has_nodata, nodata);
    tile = rv_xmalloc((size_t)tw * th * sizeof *tile);

    for (int L = 0; L < r->nlevels && !bad; L++) {
        for (int64_t ty = 0; ty < rv_raster_tiles_y(r, L) && !bad; ty++) {
            for (int64_t tx = 0; tx < rv_raster_tiles_x(r, L) && !bad; tx++) {
                if (rv_raster_read_tile(r, L, tx, ty, tile) != 0) { bad = 1; break; }
                for (int j = 0; j < th && !bad; j++) {
                    for (int i = 0; i < tw; i++) {
                        int64_t x = tx * tw + i, y = ty * th + j;
                        float got = tile[j * tw + i];
                        float want;

                        if (x >= r->lw[L] || y >= r->lh[L]) {
                            if (!rv_raster_is_nodata(r, got)) {
                                printf("  FAIL pad L%d (%lld,%lld) = %g\n", L,
                                       (long long)x, (long long)y, (double)got);
                                bad = 1;
                                break;
                            }
                            continue;
                        }
                        want = ref[L][y * r->lw[L] + x];
                        if (isnan(want) || (has_nodata && (double)want == nodata)) {
                            if (!rv_raster_is_nodata(r, got)) {
                                printf("  FAIL hole L%d (%lld,%lld) = %g\n", L,
                                       (long long)x, (long long)y, (double)got);
                                bad = 1;
                                break;
                            }
                        } else if (fabs((double)got - (double)want) > 1e-4) {
                            printf("  FAIL L%d (%lld,%lld) got %g want %g "
                                   "[%lldx%lld tile %dx%d]\n",
                                   L, (long long)x, (long long)y,
                                   (double)got, (double)want,
                                   (long long)w, (long long)h, tw, th);
                            bad = 1;
                            break;
                        }
                    }
                }
            }
        }
    }
    CHECK(!bad);

    free(tile);
    free_reference(ref, r->nlevels);
    rv_raster_close(r);
    remove(TMPFILE);
}

static void test_geometries(void)
{
    static const struct { int64_t w, h; int tw, th; } fixed[] = {
        { 1, 1, 8, 8 },            /* smaller than one tile          */
        { 1, 1000, 16, 16 },       /* a single column                */
        { 1000, 1, 16, 16 },       /* a single row                   */
        { 8, 8, 8, 8 },            /* exactly one tile               */
        { 9, 9, 8, 8 },            /* one sample past a tile edge    */
        { 15, 17, 8, 8 },          /* odd dimensions all the way down */
        { 64, 64, 8, 32 },         /* non-square tiles               */
        { 33, 65, 32, 16 },        /* non-square, unaligned          */
        { 129, 7, 64, 64 },        /* far wider than tall            */
    };

    rv_test_group("stress: pyramid geometry");

    for (int i = 0; i < (int)(sizeof fixed / sizeof fixed[0]); i++)
        check_one_geometry(fixed[i].w, fixed[i].h, fixed[i].tw, fixed[i].th,
                           RV_DT_F32, i % 2);

    /* And a spread of random shapes. */
    for (int i = 0; i < 24; i++) {
        static const int tiles[] = { 8, 16, 32, 64 };
        int64_t w = rnd_range(1, 150);
        int64_t h = rnd_range(1, 150);
        int tw = tiles[rnd() % 4];
        int th = tiles[rnd() % 4];
        check_one_geometry(w, h, tw, th,
                           (rnd() & 1) ? RV_DT_F32 : RV_DT_F64,
                           (int)(rnd() & 1));
    }
}

/* ---------------------------------------------------------- cache fuzz */

static void test_cache_fuzz(void)
{
    rv_rvr_spec spec;
    rv_rvr_writer *wr;
    rv_raster *r;
    rv_tilecache *c;
    char err[256] = {0};
    double row[192];
    float *want, *got;
    int64_t per_tile;
    int bad = 0;

    rv_test_group("stress: cache under eviction");

    memset(&spec, 0, sizeof spec);
    spec.width = spec.height = 192;
    spec.dt = RV_DT_F32;
    spec.tile_w = spec.tile_h = 16;   /* 12x12 tiles at level 0 */
    rv_gt_identity(&spec.gt);

    wr = rv_rvr_create(TMPFILE, &spec, err, sizeof err);
    CHECK(wr != NULL);
    if (!wr) return;
    for (int y = 0; y < 192; y++) {
        for (int x = 0; x < 192; x++) row[x] = x * 1000.0 + y;
        rv_rvr_write_row(wr, row);
    }
    CHECK(rv_rvr_finish(wr, err, sizeof err) == 0);

    r = rv_rvr_open(TMPFILE, err, sizeof err);
    CHECK(r != NULL);
    if (!r) return;

    per_tile = (int64_t)r->tile_w * r->tile_h;
    want = rv_xmalloc((size_t)per_tile * sizeof *want);
    got  = rv_xmalloc((size_t)per_tile * sizeof *got);

    /* The minimum capacity is 8 tiles; ask for less to get exactly that. */
    c = rv_cache_create(r, 1, 0);

    for (int iter = 0; iter < 20000 && !bad; iter++) {
        int L = rnd_range(0, r->nlevels - 1);
        int64_t tx = rnd_range(0, (int)rv_raster_tiles_x(r, L) - 1);
        int64_t ty = rnd_range(0, (int)rv_raster_tiles_y(r, L) - 1);
        const float *p = rv_cache_get(c, L, tx, ty);

        memcpy(got, p, (size_t)per_tile * sizeof *got);
        if (rv_raster_read_tile(r, L, tx, ty, want) != 0) { bad = 1; break; }
        for (int64_t i = 0; i < per_tile; i++) {
            if (memcmp(&got[i], &want[i], sizeof(float)) != 0) {
                printf("  FAIL cache L%d tile %lld,%lld sample %lld: "
                       "%g vs %g\n", L, (long long)tx, (long long)ty,
                       (long long)i, (double)got[i], (double)want[i]);
                bad = 1;
                break;
            }
        }
    }
    CHECK(!bad);

    {
        rv_cache_stats st;
        rv_cache_get_stats(c, &st);
        CHECK(st.capacity == 8);
        CHECK(st.resident == 8);
        CHECK(st.evictions > 1000);          /* the workload does not fit */
        CHECK(st.hits + st.misses == 20000);
    }

    /* Deleting from the hash table must not strand entries: after all that
       eviction, every tile is still findable. */
    for (int64_t ty = 0; ty < rv_raster_tiles_y(r, 0); ty++) {
        for (int64_t tx = 0; tx < rv_raster_tiles_x(r, 0); tx++) {
            const float *p = rv_cache_get(c, 0, tx, ty);
            CHECK_NEAR((double)p[0], (tx * 16) * 1000.0 + ty * 16, 1e-3);
        }
    }

    free(want);
    free(got);
    rv_cache_destroy(c);
    rv_raster_close(r);
    remove(TMPFILE);
}

/* ------------------------------------------------------- cache with workers */

/* The same hammering as above, but with reader threads: values must still be
   exactly right, nothing may deadlock, and tearing down mid-flight must be
   clean.  Worth running under the address sanitiser. */
static void test_cache_async(void)
{
    rv_rvr_spec spec;
    rv_rvr_writer *wr;
    rv_raster *r;
    rv_tilecache *c;
    rv_cache_stats st;
    char err[256] = {0};
    double row[192];
    float *want, *got;
    int64_t per_tile;
    int bad = 0, arrivals = 0;

    rv_test_group("stress: cache with workers");

    memset(&spec, 0, sizeof spec);
    spec.width = spec.height = 192;
    spec.dt = RV_DT_F32;
    spec.tile_w = spec.tile_h = 16;
    rv_gt_identity(&spec.gt);

    wr = rv_rvr_create(TMPFILE, &spec, err, sizeof err);
    CHECK(wr != NULL);
    if (!wr) return;
    for (int y = 0; y < 192; y++) {
        for (int x = 0; x < 192; x++) row[x] = x * 1000.0 + y;
        rv_rvr_write_row(wr, row);
    }
    CHECK(rv_rvr_finish(wr, err, sizeof err) == 0);

    r = rv_rvr_open(TMPFILE, err, sizeof err);
    CHECK(r != NULL);
    if (!r) return;

    per_tile = (int64_t)r->tile_w * r->tile_h;
    want = rv_xmalloc((size_t)per_tile * sizeof *want);
    got  = rv_xmalloc((size_t)per_tile * sizeof *got);

    c = rv_cache_create(r, 64u * 1024, 3);

    /* Blocking reads must be correct even while three workers are busy. */
    for (int iter = 0; iter < 4000 && !bad; iter++) {
        int L = rnd_range(0, r->nlevels - 1);
        int64_t tx = rnd_range(0, (int)rv_raster_tiles_x(r, L) - 1);
        int64_t ty = rnd_range(0, (int)rv_raster_tiles_y(r, L) - 1);
        const float *p;

        /* Mix in speculative and non-blocking requests so the queue, the
           eviction path and the wait path all get exercised together. */
        rv_cache_prefetch(c, L, tx + 1, ty);
        if (rnd() & 1) (void)rv_cache_try(c, L, tx, ty);

        p = rv_cache_get(c, L, tx, ty);
        memcpy(got, p, (size_t)per_tile * sizeof *got);
        if (rv_raster_read_tile(r, L, tx, ty, want) != 0) { bad = 1; break; }
        if (memcmp(got, want, (size_t)per_tile * sizeof *got) != 0) {
            printf("  FAIL async cache L%d tile %lld,%lld\n", L,
                   (long long)tx, (long long)ty);
            bad = 1;
        }
        arrivals += rv_cache_take_arrivals(c);
    }
    CHECK(!bad);
    CHECK(arrivals > 0);

    rv_cache_drain(c);
    CHECK(rv_cache_pending(c) == 0);

    rv_cache_get_stats(c, &st);
    CHECK(st.loading == 0);
    CHECK(st.hits + st.misses > 4000);

    /* rv_cache_try on a cold key schedules work and says so. */
    {
        rv_tilecache *c2 = rv_cache_create(r, 1u << 20, 2);
        const float *p = rv_cache_try(c2, 0, 5, 5);
        CHECK(p == NULL);
        CHECK(rv_cache_pending(c2) >= 1);
        rv_cache_drain(c2);
        p = rv_cache_try(c2, 0, 5, 5);
        CHECK(p != NULL);
        if (p) CHECK_NEAR((double)p[0], 5 * 16 * 1000.0 + 5 * 16, 1e-3);
        rv_cache_destroy(c2);
    }

    /* Destroying with reads still queued must not hang. */
    {
        rv_tilecache *c3 = rv_cache_create(r, 1u << 20, 2);
        for (int64_t ty = 0; ty < rv_raster_tiles_y(r, 0); ty++)
            for (int64_t tx = 0; tx < rv_raster_tiles_x(r, 0); tx++)
                (void)rv_cache_try(c3, 0, tx, ty);
        rv_cache_destroy(c3);
        CHECK(1);
    }

    free(want);
    free(got);
    rv_cache_destroy(c);
    rv_raster_close(r);
    remove(TMPFILE);
}

/* ---------------------------------------------------------- input fuzz */

static void test_input_fuzz(void)
{
    rv_input in;
    rv_input_event ev;
    unsigned char buf[64];

    rv_test_group("stress: input parser");

    /* Random bytes must never hang, crash or read past the buffer. */
    for (int iter = 0; iter < 20000; iter++) {
        int n = rnd_range(1, (int)sizeof buf);
        int guard = 0;

        for (int i = 0; i < n; i++) {
            /* Bias towards escape sequence bytes so real sequences appear. */
            switch (rnd() % 4) {
            case 0:  buf[i] = 0x1b; break;
            case 1:  buf[i] = (unsigned char)"[<;0123456789ABCDHFMmt~O"[rnd() % 23]; break;
            default: buf[i] = (unsigned char)(rnd() & 0xff); break;
            }
        }
        rv_input_init(&in);
        rv_input_feed(&in, buf, n);
        while (rv_input_next(&in, &ev)) {
            if (++guard > 4 * (int)sizeof buf) break;
        }
        CHECK(guard <= 4 * (int)sizeof buf);
        rv_input_timeout(&in, &ev);
    }

    /* Feeding one byte at a time must produce the same events as one block. */
    {
        static const char script[] =
            "hjkl\x1b[A\x1b[1;5C\x1b[<0;12;34M:cmap magma\r"
            "\x1b[4;600;800t" "gg" "\xc3\xa9";
        rv_input_event bulk[64], drip[64];
        int nb = 0, nd = 0;

        rv_input_init(&in);
        rv_input_feed(&in, script, (int)sizeof script - 1);
        while (nb < 64 && rv_input_next(&in, &bulk[nb])) nb++;

        rv_input_init(&in);
        for (int i = 0; i < (int)sizeof script - 1; i++) {
            rv_input_feed(&in, script + i, 1);
            while (nd < 64 && rv_input_next(&in, &drip[nd])) nd++;
        }
        CHECK(nb == nd);
        if (nb == nd)
            for (int i = 0; i < nb; i++) {
                CHECK(bulk[i].kind == drip[i].kind);
                CHECK(bulk[i].ch == drip[i].ch);
                CHECK(bulk[i].mods == drip[i].mods);
            }
    }

    /* A sequence longer than the buffer must not overflow it. */
    {
        char big[4096];
        memset(big, '1', sizeof big);
        big[0] = 0x1b;
        big[1] = '[';
        rv_input_init(&in);
        rv_input_feed(&in, big, (int)sizeof big);
        while (rv_input_next(&in, &ev)) { }
        CHECK(1);   /* reaching here without a crash is the test */
    }
}

/* --------------------------------------------------------- view invariants */

static void test_view_fuzz(void)
{
    rv_view v;

    rv_test_group("stress: view invariants");

    for (int iter = 0; iter < 20000; iter++) {
        double rx, ry, sx, sy, px, py, factor;

        rv_view_init(&v, rnd_range(1, 4000), rnd_range(1, 4000));
        v.cx = (rnd_unit() - 0.5) * 1e6;
        v.cy = (rnd_unit() - 0.5) * 1e6;
        v.scale = pow(2.0, (rnd_unit() - 0.5) * 30.0);

        /* screen -> raster -> screen is the identity. */
        px = rnd_unit() * v.w;
        py = rnd_unit() * v.h;
        rv_view_to_raster(&v, px, py, &rx, &ry);
        rv_view_to_screen(&v, rx, ry, &sx, &sy);
        CHECK(fabs(sx - px) <= 1e-6 * (1 + fabs(px)));
        CHECK(fabs(sy - py) <= 1e-6 * (1 + fabs(py)));

        /* Zooming about a point leaves that point where it was. */
        factor = pow(2.0, (rnd_unit() - 0.5) * 6.0);
        rv_view_zoom_at(&v, factor, px, py, 10000, 10000);
        rv_view_to_screen(&v, rx, ry, &sx, &sy);
        CHECK(fabs(sx - px) <= 1e-5 * (1 + fabs(px)));
        CHECK(fabs(sy - py) <= 1e-5 * (1 + fabs(py)));

        /* Clamping always produces a finite, in-reach centre. */
        rv_view_clamp_scale(&v, 10000, 10000);
        rv_view_clamp(&v, 10000, 10000);
        CHECK(isfinite(v.cx) && isfinite(v.cy) && isfinite(v.scale));
        CHECK(v.scale > 0);
        CHECK(rv_view_level(&v, 12) >= 0 && rv_view_level(&v, 12) < 12);
    }

    /* Degenerate inputs are absorbed rather than propagated. */
    rv_view_init(&v, 0, 0);
    CHECK(v.w >= 1 && v.h >= 1);
    v.scale = 0.0;
    rv_view_clamp_scale(&v, 100, 100);
    CHECK(v.scale > 0);
    v.scale = NAN;
    rv_view_clamp_scale(&v, 100, 100);
    CHECK(isfinite(v.scale));
    v.cx = NAN; v.cy = NAN;
    rv_view_clamp(&v, 100, 100);
    CHECK(isfinite(v.cx) && isfinite(v.cy));
    rv_view_zoom_at(&v, 0.0, 1, 1, 100, 100);   /* refused, not applied */
    CHECK(isfinite(v.scale) && v.scale > 0);
    rv_view_zoom_at(&v, NAN, 1, 1, 100, 100);
    CHECK(isfinite(v.scale) && v.scale > 0);
    rv_view_fit(&v, 0, 0);                /* an empty raster changes nothing */
    CHECK(isfinite(v.scale));
}

/* ------------------------------------------------------------ render fuzz */

static void test_render_fuzz(void)
{
    rv_rvr_spec spec;
    rv_rvr_writer *wr;
    rv_raster *r;
    rv_tilecache *c;
    rv_image img;
    rv_view v;
    rv_render_opts o;
    char err[256] = {0};
    double row[100];

    rv_test_group("stress: renderer");

    memset(&spec, 0, sizeof spec);
    spec.width = spec.height = 100;
    spec.dt = RV_DT_F32;
    spec.tile_w = spec.tile_h = 16;
    spec.has_nodata = 1;
    spec.nodata = -1;
    rv_gt_identity(&spec.gt);

    wr = rv_rvr_create(TMPFILE, &spec, err, sizeof err);
    CHECK(wr != NULL);
    if (!wr) return;
    for (int y = 0; y < 100; y++) {
        for (int x = 0; x < 100; x++)
            row[x] = ((x ^ y) & 7) == 0 ? spec.nodata : x + y * 0.01;
        rv_rvr_write_row(wr, row);
    }
    CHECK(rv_rvr_finish(wr, err, sizeof err) == 0);

    r = rv_rvr_open(TMPFILE, err, sizeof err);
    CHECK(r != NULL);
    if (!r) return;
    c = rv_cache_create(r, 1, 0);          /* 8 tiles: force eviction mid-frame */

    memset(&img, 0, sizeof img);
    memset(&o, 0, sizeof o);
    o.bg[0] = 7; o.nodata_rgb[0] = 9;

    for (int iter = 0; iter < 400; iter++) {
        int w = rnd_range(1, 300), h = rnd_range(1, 200);
        size_t n = (size_t)w * h * 3;
        uint8_t *first;

        rv_image_resize(&img, w, h);
        rv_view_init(&v, w, h);
        v.cx = (rnd_unit() - 0.5) * 4000;
        v.cy = (rnd_unit() - 0.5) * 4000;
        v.scale = pow(2.0, (rnd_unit() - 0.5) * 24.0);
        o.cmap = rv_colormap_at((int)(rnd() % 5));
        o.vmin = (rnd_unit() - 0.5) * 200;
        o.vmax = o.vmin + rnd_unit() * 200;
        o.invert = (int)(rnd() & 1);

        /* Two fills, two renders: identical output means every byte of the
           framebuffer was written by the renderer and none was left over. */
        memset(img.rgb, 0x00, n);
        rv_render(&img, c, r, &v, &o);
        first = rv_xmalloc(n);
        memcpy(first, img.rgb, n);
        memset(img.rgb, 0xff, n);
        rv_render(&img, c, r, &v, &o);
        CHECK(memcmp(first, img.rgb, n) == 0);
        free(first);
    }

    /* Degenerate colour ranges must not divide by zero or wrap. */
    rv_image_resize(&img, 32, 32);
    rv_view_init(&v, 32, 32);
    v.cx = 50; v.cy = 50; v.scale = 1;
    o.cmap = rv_colormap_at(0);
    o.vmin = o.vmax = 5.0;
    rv_render(&img, c, r, &v, &o);
    CHECK(1);
    o.vmin = 10; o.vmax = -10;          /* inverted */
    rv_render(&img, c, r, &v, &o);
    CHECK(1);

    rv_image_free(&img);
    rv_cache_destroy(c);
    rv_raster_close(r);
    remove(TMPFILE);
}

/* --------------------------------------------------------- damaged files */

static void write_bytes(const char *path, const void *data, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite(data, 1, n, f);
    fclose(f);
}

static void test_bad_files(void)
{
    char err[256];
    rv_raster *r;
    unsigned char hdr[512];

    rv_test_group("stress: damaged files");

    err[0] = 0;
    r = rv_rvr_open("no-such-file-anywhere.rvr", err, sizeof err);
    CHECK(r == NULL);
    CHECK(err[0] != 0);

    write_bytes(TMPFILE, "", 0);
    err[0] = 0;
    CHECK(rv_rvr_open(TMPFILE, err, sizeof err) == NULL);
    CHECK(err[0] != 0);

    write_bytes(TMPFILE, "SCINT", 5);
    CHECK(rv_rvr_open(TMPFILE, err, sizeof err) == NULL);

    memset(hdr, 0, sizeof hdr);
    memcpy(hdr, "NOTARVR!", 8);
    write_bytes(TMPFILE, hdr, sizeof hdr);
    CHECK(rv_rvr_open(TMPFILE, err, sizeof err) == NULL);

    /* Right magic, wrong version. */
    memset(hdr, 0, sizeof hdr);
    memcpy(hdr, RV_RVR_MAGIC, 8);
    hdr[8] = 99;
    write_bytes(TMPFILE, hdr, sizeof hdr);
    err[0] = 0;
    CHECK(rv_rvr_open(TMPFILE, err, sizeof err) == NULL);
    CHECK(strstr(err, "version") != NULL);

    /* Right magic and version, but a header full of zeros: dimensions,
       tile size and level count are all invalid. */
    memset(hdr, 0, sizeof hdr);
    memcpy(hdr, RV_RVR_MAGIC, 8);
    hdr[8] = RV_RVR_VERSION;
    write_bytes(TMPFILE, hdr, sizeof hdr);
    err[0] = 0;
    CHECK(rv_rvr_open(TMPFILE, err, sizeof err) == NULL);
    CHECK(strstr(err, "inconsistent") != NULL);

    /* A real file, truncated part way through the level table. */
    {
        rv_rvr_spec spec;
        rv_rvr_writer *wr;
        double row[64];
        FILE *f;
        long size;
        unsigned char *buf;

        memset(&spec, 0, sizeof spec);
        spec.width = spec.height = 64;
        spec.dt = RV_DT_F32;
        spec.tile_w = spec.tile_h = 16;
        rv_gt_identity(&spec.gt);
        wr = rv_rvr_create(TMPFILE, &spec, err, sizeof err);
        CHECK(wr != NULL);
        if (!wr) return;
        for (int y = 0; y < 64; y++) {
            for (int x = 0; x < 64; x++) row[x] = x;
            rv_rvr_write_row(wr, row);
        }
        CHECK(rv_rvr_finish(wr, err, sizeof err) == 0);

        /* Intact, it opens. */
        r = rv_rvr_open(TMPFILE, err, sizeof err);
        CHECK(r != NULL);
        if (r) rv_raster_close(r);

        f = fopen(TMPFILE, "rb");
        CHECK(f != NULL);
        if (!f) return;
        fseek(f, 0, SEEK_END);
        size = ftell(f);
        fseek(f, 0, SEEK_SET);
        buf = rv_xmalloc((size_t)size);
        CHECK(fread(buf, 1, (size_t)size, f) == (size_t)size);
        fclose(f);

        /* Cut it off inside the level table. */
        write_bytes(TMPFILE, buf, RV_RVR_HEADER_SIZE + 8);
        err[0] = 0;
        CHECK(rv_rvr_open(TMPFILE, err, sizeof err) == NULL);
        CHECK(strstr(err, "level table") != NULL);

        /* Corrupt a level dimension so it disagrees with the derived one. */
        buf[RV_RVR_HEADER_SIZE] ^= 0xff;
        write_bytes(TMPFILE, buf, (size_t)size);
        err[0] = 0;
        CHECK(rv_rvr_open(TMPFILE, err, sizeof err) == NULL);
        CHECK(strstr(err, "disagree") != NULL);
        buf[RV_RVR_HEADER_SIZE] ^= 0xff;

        /* Header intact but the sample data truncated away.  This must be
           refused, and the reason matters more than the refusal: reading it
           anyway fails per tile, the cache fills the tile with NaN, and the
           renderer draws NaN as nodata -- so half a downloaded survey would
           read as a survey with a hole in it.  The viewer would be making a
           statement about the ground out of a statement about the file. */
        write_bytes(TMPFILE, buf, RV_RVR_HEADER_SIZE + 32 * 8);
        err[0] = 0;
        CHECK(rv_rvr_open(TMPFILE, err, sizeof err) == NULL);
        CHECK(strstr(err, "truncated") != NULL);
        /* And it says how much is missing, because "truncated" alone does not
           distinguish a nearly complete copy from an empty one. */
        CHECK(strstr(err, "never arrived") != NULL);

        /* One byte short is short.  The check is a boundary and boundaries
           are where an off-by-one hides. */
        write_bytes(TMPFILE, buf, (size_t)size - 1);
        err[0] = 0;
        CHECK(rv_rvr_open(TMPFILE, err, sizeof err) == NULL);
        CHECK(strstr(err, "truncated") != NULL);

        /* Exactly long enough opens, and so does longer: the format says
           where the tiles end, not where the file does, and refusing trailing
           bytes would reject a file nothing is wrong with. */
        write_bytes(TMPFILE, buf, (size_t)size);
        err[0] = 0;
        r = rv_rvr_open(TMPFILE, err, sizeof err);
        CHECK(r != NULL);
        if (r) rv_raster_close(r);
        {
            unsigned char *longer = rv_xmalloc((size_t)size + 4096);
            memcpy(longer, buf, (size_t)size);
            memset(longer + size, 0xa5, 4096);
            write_bytes(TMPFILE, longer, (size_t)size + 4096);
            err[0] = 0;
            r = rv_rvr_open(TMPFILE, err, sizeof err);
            CHECK(r != NULL);
            if (r) rv_raster_close(r);
            free(longer);
        }
        free(buf);
    }

    remove(TMPFILE);
}

/* --------------------------------------------------- a read that fails */

/* A truncated file is now refused at the door, but a read can still fail
   after a file is open -- a network share that goes away, a disk error, a
   file replaced underneath us.  The cache must turn that into nodata rather
   than into whatever the pool happened to hold, and this is the only way left
   to reach that path: a raster whose reads simply fail. */
static int always_fails(rv_raster *r, int level, int64_t tx, int64_t ty,
                        float *dst)
{
    RV_UNUSED(r); RV_UNUSED(level); RV_UNUSED(tx); RV_UNUSED(ty);
    RV_UNUSED(dst);
    return -1;
}

static void stub_close(rv_raster *r) { RV_UNUSED(r); }

/* ------------------------------------------------- values a survey should
                                                       not have */

/* Infinities, and a raster with one flat value.
 *
 * An infinity is not a measurement -- it arrives from a division somewhere
 * upstream -- and one of them used to crash the renderer.  The range became
 * [-inf, inf], the normalised position of every sample came out NaN, and the
 * clamp that turns a position into a colormap index was written as two
 * comparisons: NaN answers false to both, so it passed through, and (int)NaN
 * is INT_MIN on this hardware.  A colormap indexed at INT_MIN is an
 * access violation, which is what it was.
 *
 * Two things had to be wrong at once, so both are fixed and both are tested:
 * the scan no longer lets a non-finite value into the range, and the clamp is
 * written so that NaN lands at zero rather than passing through. */
/* Written through a variable so the compiler does not fold it: MSVC refuses
   a literal division by zero at compile time, which is the usual way to spell
   an infinity in a test. */
static float inf_f(void)
{
    volatile float one = 1.0f, zero = 0.0f;
    return one / zero;
}

static void write_values(const char *path, const float *pattern, int n)
{
    rv_rvr_spec    spec;
    rv_rvr_writer *wr;
    char           err[256] = {0};
    double        *row;
    int64_t        x, y;
    const int64_t  W = 64, H = 64;

    memset(&spec, 0, sizeof spec);
    spec.width = W;
    spec.height = H;
    spec.dt = RV_DT_F32;
    spec.tile_w = spec.tile_h = 32;
    /* One level on purpose.  The range is estimated from the coarsest, and
       an overview averages 2x2 blocks -- which launders an infinity into a
       NaN beside a finite number, hiding the very thing under test.  Found
       by removing the fix and watching the test still pass. */
    spec.nlevels = 1;
    spec.crs = "EPSG:32755";
    spec.gt.a[0] = 100000.0; spec.gt.a[1] = 10.0; spec.gt.a[2] = 0;
    spec.gt.a[3] = 200000.0; spec.gt.a[4] = 0;    spec.gt.a[5] = -10.0;

    row = rv_xmalloc((size_t)W * sizeof *row);
    wr = rv_rvr_create(path, &spec, err, sizeof err);
    if (!wr) { printf("  setup failed: %s\n", err); free(row); return; }
    for (y = 0; y < H; y++) {
        for (x = 0; x < W; x++) row[x] = pattern[(y * W + x) % n];
        rv_rvr_write_row(wr, row);
    }
    rv_rvr_finish(wr, err, sizeof err);
    free(row);
}

static void render_it(const char *path, double *lo, double *hi)
{
    rv_raster    *r = rv_raster_open(path, NULL, 0);
    rv_tilecache *c;
    rv_image      img;
    rv_view       v;
    rv_render_opts o;

    CHECK(r != NULL);
    if (!r) return;

    *lo = *hi = 0.0;
    CHECK(rv_raster_estimate_range(r, lo, hi) == 0);

    c = rv_cache_create(r, 1 << 20, 0);
    memset(&img, 0, sizeof img);
    rv_image_resize(&img, 40, 40);
    rv_view_init(&v, img.w, img.h);
    rv_view_fit(&v, r->width, r->height);

    memset(&o, 0, sizeof o);
    o.cmap = rv_colormap_by_name("viridis");
    o.vmin = *lo;
    o.vmax = *hi;
    /* The crash was here: every pixel indexed the colormap at INT_MIN. */
    rv_render(&img, c, r, &v, &o);

    rv_image_free(&img);
    rv_cache_destroy(c);
    rv_raster_close(r);
}

static void test_infinities(void)
{
    double lo = 0, hi = 0;

    rv_test_group("stress: values a survey should not have");

    /* Infinities among real values: the range must be the real ones. */
    {
        float pat[4];
        pat[0] = 1.0f;
        pat[1] = 5.0f;
        pat[2] = inf_f();
        pat[3] = -inf_f();
        write_values(TMPFILE, pat, 4);
        render_it(TMPFILE, &lo, &hi);
        /* Finite at both ends is the whole of it.  Not the exact 1 and 5:
           the range is estimated from whichever pyramid level is cheapest,
           and an overview holds averages of the level below rather than the
           values written here. */
        CHECK(isfinite(lo) && isfinite(hi));
        CHECK(lo <= hi);
    }

    /* Nothing but infinities: no range at all rather than an infinite one. */
    {
        float pat[2];
        pat[0] = inf_f();
        pat[1] = -inf_f();
        write_values(TMPFILE, pat, 2);
        {
            rv_raster *r = rv_raster_open(TMPFILE, NULL, 0);
            double a = 0, b = 0;
            CHECK(r != NULL);
            if (r) {
                CHECK(rv_raster_estimate_range(r, &a, &b) != 0);
                rv_raster_close(r);
            }
        }
    }

    /* One flat value: the range comes back equal at both ends, and drawing
       it is not a special case. */
    {
        float pat[1];
        pat[0] = 42.0f;
        write_values(TMPFILE, pat, 1);
        render_it(TMPFILE, &lo, &hi);
        CHECK(lo == 42.0 && hi == 42.0);
    }

    /* And the largest floats there are, which are ordinary numbers and must
       not be mistaken for infinities. */
    {
        /* All one value, so an overview holds it too: alternating +3e38 and
           -3e38 averages to nothing and would prove only that averaging
           works. */
        float pat[1];
        pat[0] = 3.0e38f;
        write_values(TMPFILE, pat, 1);
        render_it(TMPFILE, &lo, &hi);
        CHECK(isfinite(lo) && isfinite(hi));
        CHECK(lo <= hi);
        /* And they were not thrown away as if they were infinities: an
           average of these is still enormous. */
        CHECK(hi > 1.0e30 && lo > 1.0e30);
    }

    remove(TMPFILE);
}

static void test_failing_reads(void)
{
    static const rv_raster_ops OPS = { always_fails, stub_close, NULL, NULL };
    rv_raster     r;
    rv_tilecache *c;
    const float  *p;

    rv_test_group("stress: a read that fails");

    memset(&r, 0, sizeof r);
    r.width = r.height = 512;
    r.tile_w = r.tile_h = 256;
    r.nbands = 1;
    r.dt = RV_DT_F32;
    rv_raster_derive_levels(&r, 1);
    r.ops = &OPS;

    c = rv_cache_create(&r, 1 << 20, 0);
    p = rv_cache_get(c, 0, 0, 0);
    CHECK(p != NULL);
    /* Every sample, not just the first: a partial fill would leave the tail
       holding whatever the pool held before. */
    if (p) {
        int64_t i, bad = 0;
        for (i = 0; i < (int64_t)r.tile_w * r.tile_h; i++)
            if (!rv_raster_is_nodata(&r, p[i])) bad++;
        CHECK(bad == 0);
    }

    /* And the substitution is counted, because it is otherwise invisible:
       nodata drawn for a failed read looks exactly like nodata that is in the
       file.  The count is what lets the status line say so. */
    {
        rv_cache_stats st;
        rv_cache_get_stats(c, &st);
        CHECK(st.failed == 1);
        (void)rv_cache_get(c, 0, 1, 0);
        rv_cache_get_stats(c, &st);
        CHECK(st.failed == 2);
        rv_cache_reset_stats(c);
        rv_cache_get_stats(c, &st);
        CHECK(st.failed == 0);
    }
    rv_cache_destroy(c);
}

/* ------------------------------------------------------ large arithmetic */

/* No file is written here: the point is that the index arithmetic stays in
   64 bits for datasets far beyond what can be created on this machine. */
static void test_large_arithmetic(void)
{
    rv_raster r;
    int64_t tx, ty, per_tile, bytes;

    rv_test_group("stress: large dataset arithmetic");

    memset(&r, 0, sizeof r);
    r.width  = 1000000;           /* 10^12 samples, 4 TB at float32 */
    r.height = 1000000;
    r.tile_w = r.tile_h = 256;
    rv_raster_derive_levels(&r, rv_raster_auto_levels(r.width, r.height, 256, 256));

    CHECK(r.nlevels == 13);
    CHECK(r.lw[12] == 245 && r.lh[12] == 245);

    tx = rv_raster_tiles_x(&r, 0);
    ty = rv_raster_tiles_y(&r, 0);
    CHECK(tx == 3907 && ty == 3907);
    CHECK(rv_raster_tile_count(&r, 0) == 3907LL * 3907LL);

    /* The byte offset of the last tile must not wrap. */
    per_tile = (int64_t)r.tile_w * r.tile_h;
    bytes = rv_raster_tile_count(&r, 0) * per_tile * 4;
    CHECK(bytes > 4000000000000LL);
    CHECK(bytes / 4 / per_tile == rv_raster_tile_count(&r, 0));

    /* Level dimensions never collapse to zero, and always halve. */
    for (int L = 1; L < r.nlevels; L++) {
        CHECK(r.lw[L] >= 1 && r.lh[L] >= 1);
        CHECK(r.lw[L] == (r.lw[L - 1] + 1) / 2);
    }

    /* A viewport over such a raster picks a sane level. */
    {
        rv_view v;
        rv_view_init(&v, 1920, 1080);
        rv_view_fit(&v, r.width, r.height);
        CHECK(rv_view_level(&v, r.nlevels) == 9);
        CHECK(v.scale > 500 && v.scale < 1000);
    }

    /* The level cap is respected even for absurd sizes. */
    memset(&r, 0, sizeof r);
    r.width = r.height = (int64_t)1 << 40;
    r.tile_w = r.tile_h = 256;
    CHECK(rv_raster_auto_levels(r.width, r.height, 256, 256) <= RV_MAX_LEVELS);
    rv_raster_derive_levels(&r, 1000);
    CHECK(r.nlevels == RV_MAX_LEVELS);
}

/* ----------------------------------------------------------------- suite */

void rv_tests_stress(void)
{
    test_geometries();
    test_cache_fuzz();
    test_cache_async();
    test_input_fuzz();
    test_view_fuzz();
    test_render_fuzz();
    test_bad_files();
    test_infinities();
    test_failing_reads();
    test_large_arithmetic();
}
