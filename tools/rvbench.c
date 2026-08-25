/* rvbench.c -- headless render benchmark and visual check.
 *
 * Renders frames the way the viewer does, without a terminal, so the
 * rendering path can be timed and inspected in isolation.  Writing a PPM is
 * the cheapest possible way to look at the result; convert it if you want
 * something else.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/raster.h"
#include "data/tilecache.h"
#include "platform/platform.h"
#include "render/render.h"
#include "terminal/gfx.h"
#include "terminal/term.h"
#include "ui/view.h"
#include "util/png.h"
#include "util/util.h"

static const char USAGE[] =
    "usage: rvbench [options] FILE   (.rvr or .tif)\n"
    "\n"
    "  --size WxH      framebuffer size (default 1200x800)\n"
    "  --frames N      frames to render (default 30)\n"
    "  --centre X,Y    view centre in raster pixels (default: middle)\n"
    "  --zoom SCALE    raster pixels per screen pixel (default: fit)\n"
    "  --pan           pan between frames instead of redrawing the same view\n"
    "  --cmap NAME     colormap (default viridis)\n"
    "  --auto          contrast from the visible samples, not the whole file\n"
    "  --cache MB      tile cache budget (default 256)\n"
    "  --workers N     tile reader threads (default 0, synchronous)\n"
    "  --gfx BACKEND   also time encoding the frame: kitty, sixel, iterm,\n"
    "                  sextant, quadrant or ansi\n"
    "  --colors N      colour depth for the text backends: true, 256 or 16\n"
    "  --ppm FILE      write the last frame\n"
    "  --png FILE      write the last frame as the PNG the iterm backend\n"
    "                  would send -- palette if it fits, truecolour if not\n";

static int parse_pair(const char *s, double *x, double *y)
{
    char *end;
    *x = strtod(s, &end);
    if (end == s || (*end != ',' && *end != ' ')) return -1;
    s = end + 1;
    *y = strtod(s, &end);
    return end == s ? -1 : 0;
}

static int parse_size(const char *s, int *w, int *h)
{
    char *end;
    *w = (int)strtol(s, &end, 10);
    if (end == s || (*end != 'x' && *end != 'X')) return -1;
    s = end + 1;
    *h = (int)strtol(s, &end, 10);
    return (end == s || *w <= 0 || *h <= 0) ? -1 : 0;
}

int main(int argc, char **argv)
{
    const char *path = NULL, *ppm = NULL, *png_out = NULL, *cmap_name = "viridis";
    const char *gfx_name = NULL;
    const char *colors_name = NULL;
    int w = 1200, h = 800, frames = 30, pan = 0, autorange = 0, workers = 0;
    double zoom = 0.0, cx = -1, cy = -1;
    size_t cache_mb = 256;
    char err[256] = {0};

    sc_raster *r;
    sc_tilecache *c;
    sc_image img;
    sc_view v;
    sc_render_opts o;
    sc_cache_stats st;
    uint64_t t0, total = 0, worst = 0, first = 0, first_nowait = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--help") == 0) { fputs(USAGE, stdout); return 0; }
        else if (strcmp(a, "--size") == 0 && i + 1 < argc) {
            if (parse_size(argv[++i], &w, &h) != 0) return 2;
        }
        else if (strcmp(a, "--frames") == 0 && i + 1 < argc) frames = atoi(argv[++i]);
        else if (strcmp(a, "--zoom") == 0 && i + 1 < argc) zoom = atof(argv[++i]);
        else if (strcmp(a, "--centre") == 0 && i + 1 < argc) {
            if (parse_pair(argv[++i], &cx, &cy) != 0) {
                fprintf(stderr, "rvbench: --centre wants X,Y\n");
                return 2;
            }
        }
        else if (strcmp(a, "--pan") == 0) pan = 1;
        else if (strcmp(a, "--auto") == 0) autorange = 1;
        else if (strcmp(a, "--workers") == 0 && i + 1 < argc) {
            /* The same cap the cache applies, so the number this prints in
               its report is the number of threads that existed. */
            workers = atoi(argv[++i]);
            if (workers > SC_MAX_WORKERS) workers = SC_MAX_WORKERS;
        }
        else if (strcmp(a, "--cmap") == 0 && i + 1 < argc) cmap_name = argv[++i];
        else if (strcmp(a, "--cache") == 0 && i + 1 < argc) cache_mb = (size_t)atoi(argv[++i]);
        else if (strcmp(a, "--gfx") == 0 && i + 1 < argc) gfx_name = argv[++i];
        else if (strcmp(a, "--colors") == 0 && i + 1 < argc) colors_name = argv[++i];
        else if (strcmp(a, "--ppm") == 0 && i + 1 < argc) ppm = argv[++i];
        else if (strcmp(a, "--png") == 0 && i + 1 < argc) png_out = argv[++i];
        else if (a[0] == '-' && a[1]) { fprintf(stderr, "rvbench: unknown option %s\n", a); return 2; }
        else path = a;
    }
    if (!path) { fputs(USAGE, stderr); return 2; }

    r = sc_raster_open(path, err, sizeof err);
    if (!r) { fprintf(stderr, "rvbench: %s\n", err); return 1; }
    c = sc_cache_create(r, cache_mb * 1024 * 1024, workers);

    memset(&img, 0, sizeof img);
    sc_image_resize(&img, w, h);
    sc_view_init(&v, w, h);
    sc_view_fit(&v, r->width, r->height);
    if (zoom > 0) {
        v.scale = zoom;
        sc_view_clamp_scale(&v, r->width, r->height);
    }
    if (cx >= 0 && cy >= 0) {
        v.cx = cx;
        v.cy = cy;
    }

    memset(&o, 0, sizeof o);
    o.cmap = sc_colormap_by_name(cmap_name);
    if (!o.cmap) { fprintf(stderr, "rvbench: unknown colormap %s\n", cmap_name); return 1; }
    o.vmin = r->has_range ? r->vmin : 0.0;
    o.vmax = r->has_range ? r->vmax : 1.0;
    o.bg[0] = 16; o.bg[1] = 16; o.bg[2] = 20;
    o.nodata_rgb[0] = 40; o.nodata_rgb[1] = 40; o.nodata_rgb[2] = 46;

    if (autorange && !sc_render_visible_range(c, r, &v, &o.vmin, &o.vmax))
        fprintf(stderr, "rvbench: nothing visible to auto-scale\n");

    printf("%s  %lldx%lld %s  %d levels  tile %dx%d\n", r->name,
           (long long)r->width, (long long)r->height, sc_dt_name(r->dt),
           r->nlevels, r->tile_w, r->tile_h);
    printf("view %dx%d  scale %.4g  level %d  range [%.6g, %.6g]\n",
           w, h, v.scale, sc_view_level(&v, r->nlevels), o.vmin, o.vmax);

    for (int f = 0; f < frames; f++) {
        uint64_t dt;
        if (pan) sc_view_pan_screen(&v, w * 0.05, 0);
        t0 = sc_time_ns();
        sc_render(&img, c, r, &v, &o);
        /* The cold first frame is the one that matters: with workers it is
           what the user waits for before seeing anything at all. */
        if (f == 0) first_nowait = sc_time_ns() - t0;
        /* Asynchronous mode returns a coarse frame immediately; wait for the
           tiles and redraw so the timing covers the same work in both modes. */
        if (workers > 0) {
            sc_cache_drain(c);
            sc_render(&img, c, r, &v, &o);
        }
        dt = sc_time_ns() - t0;
        total += dt;
        if (f == 0) first = dt;
        if (dt > worst) worst = dt;
    }

    sc_cache_get_stats(c, &st);
    printf("%d frames: mean %.2f ms, worst %.2f ms\n", frames,
           (double)total / frames / 1e6, (double)worst / 1e6);
    printf("cold first frame: %.2f ms to something on screen, "
           "%.2f ms to fully resolved  (%d workers)\n",
           (double)first_nowait / 1e6, (double)first / 1e6, workers);
    printf("cache: %d/%d tiles resident (%.1f MB), %lld hits, %lld misses, "
           "%lld evictions\n",
           st.resident, st.capacity, st.bytes / 1048576.0,
           (long long)st.hits, (long long)st.misses, (long long)st.evictions);

    /* The renderer is only half the frame: the escape sequence that carries it
       has to be built too, and Sixel is much more work than the others. */
    if (gfx_name) {
        sc_gfx *g = sc_gfx_create(gfx_name);
        sc_buf b;
        uint64_t etotal = 0, eworst = 0;

        if (!g) { fprintf(stderr, "rvbench: unknown backend %s\n", gfx_name); return 1; }
        /* The text backends emit one SGR per colour change, so how many
           colours the stream is allowed to ask for changes both the time and
           the size.  A 256-colour terminal at the far end of an ssh session
           is the case worth being able to measure. */
        if (colors_name) {
            int d = strcmp(colors_name, "256") == 0 ? SC_COLOR_256
                  : strcmp(colors_name, "16") == 0  ? SC_COLOR_16
                  : strcmp(colors_name, "true") == 0 ? SC_COLOR_TRUE : -1;
            if (d < 0) {
                fprintf(stderr, "rvbench: --colors %s: try true, 256 or 16\n",
                        colors_name);
                return 1;
            }
            sc_term_set_colors(d);
        }
        memset(&b, 0, sizeof b);
        g->cell_w = 10;
        g->cell_h = 20;
        for (int f = 0; f < frames; f++) {
            uint64_t dt;
            sc_buf_clear(&b);
            t0 = sc_time_ns();
            g->draw(g, &b, img.rgb, img.w, img.h);
            dt = sc_time_ns() - t0;
            etotal += dt;
            if (dt > eworst) eworst = dt;
        }
        printf("%s encode: mean %.2f ms, worst %.2f ms, %.1f KB per frame\n",
               g->name, (double)etotal / frames / 1e6, (double)eworst / 1e6,
               b.len / 1024.0);
        sc_buf_free(&b);
        g->destroy(g);
    }

    /* The bytes the terminal would actually be handed, decodable by anything
       that reads a PNG.  Our own tests check this encoder against a decoder
       written beside it, which cannot catch a shared misunderstanding of the
       format; somebody else's decoder can. */
    if (png_out) {
        sc_buf b;
        FILE *fp = fopen(png_out, "wb");
        if (!fp) {
            fprintf(stderr, "rvbench: cannot write %s\n", png_out);
            return 1;
        }
        memset(&b, 0, sizeof b);
        if (sc_png_encode_paletted(&b, img.rgb, img.w, img.h) != 0)
            sc_png_encode(&b, img.rgb, img.w, img.h);
        fwrite(b.data, 1, b.len, fp);
        fclose(fp);
        printf("wrote %s (%.1f KB)\n", png_out, b.len / 1024.0);
        sc_buf_free(&b);
    }

    if (ppm) {
        FILE *fp = fopen(ppm, "wb");
        if (!fp) { fprintf(stderr, "rvbench: cannot write %s\n", ppm); return 1; }
        fprintf(fp, "P6\n%d %d\n255\n", img.w, img.h);
        fwrite(img.rgb, 1, (size_t)img.w * img.h * 3, fp);
        fclose(fp);
        printf("wrote %s\n", ppm);
    }

    sc_image_free(&img);
    sc_cache_destroy(c);
    sc_raster_close(r);
    return 0;
}
