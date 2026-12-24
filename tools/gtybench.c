/* gtybench.c -- headless render benchmark and visual check.
 *
 * Renders frames the way the viewer does, without a terminal, so the
 * rendering path can be timed and inspected in isolation.  Writing a PPM is
 * the cheapest possible way to look at the result; convert it if you want
 * something else.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/raster.h"
#include "data/vector.h"
#include "data/tilecache.h"
#include "platform/platform.h"
#include "render/hillshade.h"
#include "render/overlay.h"
#include "render/render.h"
#include "terminal/gfx.h"
#include "terminal/term.h"
#include "ui/view.h"
#include "util/png.h"
#include "util/util.h"

static const char USAGE[] =
    "usage: gtybench [options] FILE   (any raster or survey geotty reads)\n"
    "\n"
    "  --size WxH      framebuffer size (default 1200x800)\n"
    "  --cells CxR     terminal size instead, in characters -- the\n"
    "                  framebuffer is worked out from the backend's own\n"
    "                  cell, which is the only way two backends can be\n"
    "                  compared honestly\n"
    "  --cell WxH      what a character cell is, in pixels, for a pixel\n"
    "                  backend under --cells (default 9x17)\n"
    "  --frames N      frames to render (default 30)\n"
    "  --center X,Y    view center in raster pixels (default: middle)\n"
    "  --zoom SCALE    raster pixels per screen pixel (default: fit)\n"
    "  --pan           pan between frames instead of redrawing the same\n"
    "                  view, turning back at the edges so it stays on data\n"
    "  --cmap NAME     colormap (default viridis)\n"
    "  --auto          contrast from the visible samples, not the whole file\n"
    "  --hillshade [gray]  light the surface, which is a second pass over\n"
    "                  the tiles and a gradient per pixel -- off by default\n"
    "                  and the reason this option exists is that it is not\n"
    "                  free\n"
    "  --contour N     contours every N, timed separately.  The cost in\n"
    "                  overlay.h could not be re-measured with anything\n"
    "                  in the tree, which is what this is for\n"
    "  --border        draw the line round the data and its holes, timed\n"
    "                  separately -- it probes up to fourteen neighbors\n"
    "                  per empty pixel, so what it costs follows how much\n"
    "                  of the frame is empty rather than how big it is\n"
    "  --shade-z N     vertical exaggeration; the default is measured from\n"
    "                  the frame, once, as the viewer does\n"
    "  --cache MB      tile cache budget (default 256)\n"
    "  --workers N     tile reader threads (default 0, synchronous)\n"
    "  --gfx BACKEND   also time encoding the frame: sixel, iterm,\n"
    "                  sextant, quadrant or ansi\n"
    "  --colors N      color depth for the text backends: true, 256 or 16\n"
    "  --ppm FILE      write the last frame\n"
    "  --png FILE      write the last frame as the PNG the iterm backend\n"
    "                  would send -- palette if it fits, truecolor if not\n";

static int parse_pair(const char *s, double *x, double *y)
{
    char *end;
    *x = strtod(s, &end);
    if (end == s || (*end != ',' && *end != ' ')) return -1;
    s = end + 1;
    *y = strtod(s, &end);
    return end == s ? -1 : 0;
}

/* Reads a WxH, and says so when it is not one.
 *
 * `--size bad` used to exit 2 and print nothing at all, which is the same
 * thing a program does when it has crashed quietly, and leaves the reader
 * looking at the wrong half of their command line.  --center next door had
 * always said what it wanted; this is that, three times over and in one
 * place, so the three cannot drift into describing the same thing three
 * ways. */
static int want_size(const char *opt, const char *s, int *w, int *h,
                     const char *eg);

static int parse_size(const char *s, int *w, int *h)
{
    char *end;
    *w = (int)strtol(s, &end, 10);
    if (end == s || (*end != 'x' && *end != 'X')) return -1;
    s = end + 1;
    *h = (int)strtol(s, &end, 10);
    return (end == s || *w <= 0 || *h <= 0) ? -1 : 0;
}

static int want_size(const char *opt, const char *s, int *w, int *h,
                     const char *eg)
{
    if (parse_size(s, w, h) == 0 && *w > 0 && *h > 0) return 0;
    fprintf(stderr, "gtybench: %s %s: wants WxH, like %s\n", opt, s, eg);
    return -1;
}

int main(int argc, char **argv)
{
    const char *path = NULL, *ppm = NULL, *png_out = NULL, *cmap_name = "viridis";
    const char *gfx_name = NULL;
    const char *colors_name = NULL;
    int w = 1200, h = 800, frames = 30, pan = 0, autorange = 0, workers = 0;
    int pan_dir = 1;
    int shade = 0;               /* 0 off, 1 blended, 2 gray */
    double shade_z = 0.0;        /* 0: measure one, as the viewer does */
    float *vals = NULL, *shbuf = NULL;
    gty_light   light;
    gty_lattice shade_lat = {0.0, 0.0, 1.0, 1.0};
    char  unit[96] = "";
    uint64_t shade_total = 0;
    int      border = 0;         /* the line round the data; see --border */
    uint64_t border_total = 0;
    double   contour = 0.0;      /* interval between lines; 0 is off       */
    uint64_t contour_total = 0;
    int      contour_levels = 0;
    uint64_t vector_total = 0;   /* the readings, when the file is a survey */
    /* Not a color anywhere else either: every colormap here is built to
       read against a dark background and none of them ends white. */
    static const uint8_t WHITE[3] = { 255, 255, 255 };
    /* A terminal, rather than a framebuffer.  Zero means none was asked for. */
    int cells_c = 0, cells_r = 0, cell_w = 9, cell_h = 17;
    double zoom = 0.0, cx = -1, cy = -1;
    size_t cache_mb = 256;
    char err[256] = {0};

    gty_raster *r;
    gty_tilecache *c;
    gty_image img;
    gty_view v;
    gty_render_opts o;
    gty_cache_stats st;
    uint64_t t0, total = 0, worst = 0, first = 0, first_nowait = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--help") == 0) { fputs(USAGE, stdout); return 0; }
        else if (strcmp(a, "--size") == 0 && i + 1 < argc) {
            if (want_size(a, argv[++i], &w, &h, "1200x800") != 0) return 2;
        }
        else if (strcmp(a, "--frames") == 0 && i + 1 < argc) frames = atoi(argv[++i]);
        else if (strcmp(a, "--zoom") == 0 && i + 1 < argc) zoom = atof(argv[++i]);
        else if (strcmp(a, "--center") == 0 && i + 1 < argc) {
            if (parse_pair(argv[++i], &cx, &cy) != 0) {
                fprintf(stderr, "gtybench: --center wants X,Y\n");
                return 2;
            }
        }
        else if (strcmp(a, "--pan") == 0) pan = 1;
        else if (strcmp(a, "--border") == 0) border = 1;
        else if (strcmp(a, "--contour") == 0 && i + 1 < argc)
            contour = atof(argv[++i]);
        else if (strcmp(a, "--auto") == 0) autorange = 1;
        else if (strcmp(a, "--hillshade") == 0) {
            shade = 1;
            if (i + 1 < argc && (strcmp(argv[i + 1], "gray") == 0 ||
                                 strcmp(argv[i + 1], "grey") == 0)) {
                shade = 2;
                i++;
            }
        }
        else if (strcmp(a, "--shade-z") == 0 && i + 1 < argc)
            shade_z = atof(argv[++i]);
        else if (strcmp(a, "--workers") == 0 && i + 1 < argc) {
            /* The same cap the cache applies, so the number this prints in
               its report is the number of threads that existed. */
            workers = atoi(argv[++i]);
            if (workers > GTY_MAX_WORKERS) workers = GTY_MAX_WORKERS;
        }
        else if (strcmp(a, "--cmap") == 0 && i + 1 < argc) cmap_name = argv[++i];
        else if (strcmp(a, "--cache") == 0 && i + 1 < argc) cache_mb = (size_t)atoi(argv[++i]);
        else if (strcmp(a, "--cells") == 0 && i + 1 < argc) {
            if (want_size(a, argv[++i], &cells_c, &cells_r, "200x50") != 0)
                return 2;
        }
        else if (strcmp(a, "--cell") == 0 && i + 1 < argc) {
            if (want_size(a, argv[++i], &cell_w, &cell_h, "9x17") != 0)
                return 2;
        }
        else if (strcmp(a, "--gfx") == 0 && i + 1 < argc) gfx_name = argv[++i];
        else if (strcmp(a, "--colors") == 0 && i + 1 < argc) colors_name = argv[++i];
        else if (strcmp(a, "--ppm") == 0 && i + 1 < argc) ppm = argv[++i];
        else if (strcmp(a, "--png") == 0 && i + 1 < argc) png_out = argv[++i];
        else if (a[0] == '-' && a[1]) { fprintf(stderr, "gtybench: unknown option %s\n", a); return 2; }
        else path = a;
    }
    if (!path) { fputs(USAGE, stderr); return 2; }

    /* A terminal size is turned into a framebuffer here, before anything is
       sized, because the answer depends on which backend is being timed.
     *
     * This exists because the obvious comparison is wrong and wrong in the
     * alarming direction.  Timed at the same framebuffer the text backends
     * look four to nine times dearer than the pixel one -- and that
     * comparison has no meaning, because a text backend's framebuffer is
     * cells times its subcell grid.  1200x800 is a six-hundred-column
     * terminal for quadrant and a twelve-hundred-column one for `ansi`.  At
     * the same *terminal* the order reverses and the margin is an order of
     * magnitude the other way.  See "The text backends, and a comparison
     * that is backward" in docs/ROADMAP.md.
     *
     * A pixel backend's cell is the terminal's own and there is no terminal
     * here to ask, so it is assumed and said out loud below. */
    if (cells_c > 0 && cells_r > 0) {
        int cw = cell_w, ch = cell_h;

        if (gfx_name) {
            gty_gfx *probe = gty_gfx_create(gfx_name);
            if (!probe) {
                fprintf(stderr, "gtybench: unknown backend %s\n", gfx_name);
                return 1;
            }
            if (probe->fixed_cell) { cw = probe->cell_w; ch = probe->cell_h; }
            probe->destroy(probe);
        }
        w = cells_c * cw;
        h = cells_r * ch;
        printf("%dx%d cells at %dx%d px  ->  framebuffer %dx%d\n",
               cells_c, cells_r, cw, ch, w, h);
    }

    r = gty_raster_open(path, err, sizeof err);
    if (!r) { fprintf(stderr, "gtybench: %s\n", err); return 1; }
    c = gty_cache_create(r, cache_mb * 1024 * 1024, workers);

    memset(&img, 0, sizeof img);
    gty_image_resize(&img, w, h);
    gty_view_init(&v, w, h);
    gty_view_fit(&v, r->width, r->height);
    if (zoom > 0) {
        v.scale = zoom;
        gty_view_clamp_scale(&v, r->width, r->height);
    }
    if (cx >= 0 && cy >= 0) {
        v.cx = cx;
        v.cy = cy;
    }

    memset(&o, 0, sizeof o);
    o.cmap = gty_colormap_by_name(cmap_name);
    if (!o.cmap) { fprintf(stderr, "gtybench: unknown colormap %s\n", cmap_name); return 1; }
    o.vmin = r->has_range ? r->vmin : 0.0;
    o.vmax = r->has_range ? r->vmax : 1.0;
    o.bg[0] = 16; o.bg[1] = 16; o.bg[2] = 20;
    o.nodata_rgb[0] = 40; o.nodata_rgb[1] = 40; o.nodata_rgb[2] = 46;

    if (autorange &&
        !gty_render_visible_percentiles(c, r, &v, 0, 100, &o.vmin, &o.vmax))
        fprintf(stderr, "gtybench: nothing visible to auto-scale\n");

    printf("%s  %lldx%lld %s  %d levels  tile %dx%d\n", r->name,
           (long long)r->width, (long long)r->height, gty_dt_name(r->dt),
           r->nlevels, r->tile_w, r->tile_h);
    printf("view %dx%d  scale %.4g  level %d  range [%.6g, %.6g]\n",
           w, h, v.scale, gty_view_level(&v, r->nlevels), o.vmin, o.vmax);

    /* The shading needs a value per framebuffer pixel and a lit fraction per
       framebuffer pixel, which is what the viewer allocates too. */
    /* The contours want the same value-per-pixel field the shading does,
       and only one of the two need allocate it. */
    if (contour > 0.0 && !shade)
        vals = gty_xmalloc((size_t)w * h * sizeof *vals);
    if (shade) {
        vals = gty_xmalloc((size_t)w * h * sizeof *vals);
        shbuf = gty_xmalloc((size_t)w * h * sizeof *shbuf);
        light.azimuth = 315.0;
        light.altitude = 45.0;
        light.z = shade_z;
        gty_hillshade_geometry(&light, &r->gt, r->crs, &v,
                              gty_view_level(&v, r->nlevels), unit, sizeof unit);
        gty_render_pixel_origin(&v, gty_view_level(&v, r->nlevels), w, h,
                               &shade_lat.ox, &shade_lat.oy,
                               &shade_lat.step_x, &shade_lat.step_y);
        if (!(light.z > 0.0)) {
            /* Measured once, off the first frame, exactly as the viewer
               measures it -- and not counted in the per-frame time, because
               the viewer does not pay it per frame either. */
            gty_render_values(vals, NULL, w, h, c, r, &v);
            light.z = gty_hillshade_auto_z(vals, w, h, &shade_lat, &light, 90.0);
        }
        printf("hillshade %s  light 315/45  z %.4g  %.3g px/sample  %s\n",
               shade == 2 ? "gray" : "blended", light.z,
               shade_lat.step_x > 0.0 ? 1.0 / shade_lat.step_x : 0.0, unit);
    }

    for (int f = 0; f < frames; f++) {
        uint64_t dt;
        if (pan) {
            /* Turned back at the edge rather than allowed to keep going.
             *
             * This used to pan five percent of the width east every frame
             * with nothing to stop it, so at the fit zoom -- where the
             * raster is about half the framebuffer wide -- it walked clean
             * off the dataset after ten frames and the rest of the run
             * measured an empty screen.  It reported that as a result: sixel
             * "1.3 KB per frame" against 697 KB for a real one, and an
             * encode time to match.  A benchmark that quietly starts
             * measuring nothing is worse than one that refuses.
             *
             * The center is kept on the raster rather than merely overlapping
             * it, so at least half of every frame is data. */
            gty_view_pan_screen(&v, pan_dir * w * 0.05, 0);
            if (v.cx < 0)                  { v.cx = 0;               pan_dir = 1; }
            if (v.cx > (double)r->width)   { v.cx = (double)r->width; pan_dir = -1; }
        }
        t0 = gty_time_ns();
        gty_render(&img, c, r, &v, &o);
        /* The cold first frame is the one that matters: with workers it is
           what the user waits for before seeing anything at all. */
        if (f == 0) first_nowait = gty_time_ns() - t0;
        /* Asynchronous mode returns a coarse frame immediately; wait for the
           tiles and redraw so the timing covers the same work in both modes. */
        if (workers > 0) {
            gty_cache_drain(c);
            gty_render(&img, c, r, &v, &o);
        }
        /* Timed inside the frame, and separately, because the whole point
           of measuring it is to know what the shading costs rather than
           what a shaded frame costs. */
        if (border) {
            /* Timed inside the frame and separately, for the same reason
               the shading is: what a bordered frame costs is not what the
               border costs.  Measuring the two together is how a claim of
               "0.6 ms" can sit in a header without anybody being able to
               reproduce it. */
            uint64_t b0 = gty_time_ns();

            gty_render_outline(&img, WHITE);
            border_total += gty_time_ns() - b0;
        }
        /* Timed inside the frame and separately, for the same reason the
           border and the shading are.  The min-max scan over every pixel is
           part of what the lines cost and is counted; reading the values is
           counted only when the shading has not already paid for them, so
           the number answers "what do the contours add to this picture".

           The lattice is filled the way draw_marks fills it -- the overlay
           marches samples and cannot ask a view for them, so the step and
           the first sample center are handed over.  pixel_scale is 1: this
           is not a coarse frame. */
        if (contour > 0.0) {
            gty_contour_opts co;
            uint64_t        c0;
            double          col, row;

            memset(&co, 0, sizeof co);
            co.interval = contour;
            co.stepx = v.scale > 0.0 ? 1.0 / v.scale : 0.0;
            co.stepy = gty_view_scale_y(&v) > 0.0
                     ? 1.0 / gty_view_scale_y(&v) : 0.0;
            gty_view_to_raster(&v, 0.0, 0.0, &col, &row);
            gty_view_to_screen(&v, floor(col) + 0.5, floor(row) + 0.5,
                              &co.ox, &co.oy);
            co.pixel_scale = 1.0;

            c0 = gty_time_ns();
            if (!shade) gty_render_values(vals, NULL, w, h, c, r, &v);
            contour_levels = gty_draw_contours(&img, vals, &co);
            contour_total += gty_time_ns() - c0;
        }
        if (shade) {
            uint64_t s0 = gty_time_ns();

            gty_render_values(vals, NULL, w, h, c, r, &v);
            gty_hillshade_buffer(shbuf, vals, w, h, &shade_lat, &light);
            if (shade == 2) gty_hillshade_gray(&img, shbuf);
            else            gty_hillshade_blend(&img, shbuf);
            shade_total += gty_time_ns() - s0;
        }
        /* The readings themselves, for a survey.
         *
           gty_render walks the framebuffer and asks the data what is at each
           pixel, which for a vector-backed raster draws the grid
           gty_vector_as_raster synthesizes to give the view something to
           frame.  That is not what the viewer puts on screen: draw.c
           follows it with gty_render_vector, which walks the readings.

           So handed a survey this measured the wrong renderer and said
           nothing -- 1.39 ms a frame for a million readings, a thousand
           times too fast to be the pass that transforms every one of them.
           The comment on --pan above already says that "a benchmark that
           quietly starts measuring nothing is worse than one that refuses".
           Same fault, one screen down.

           Timed separately for the reason the contours and the border are:
           what a survey frame costs is not what drawing the readings costs,
           and the open item this exists to settle -- gty_render_vector walks
           every reading each frame -- is the second number. */
        if (gty_raster_vector(r)) {
            uint64_t v0 = gty_time_ns();

            gty_render_vector(&img, r, &v, &o, 0, img.w - 1);
            vector_total += gty_time_ns() - v0;
        }
        dt = gty_time_ns() - t0;
        total += dt;
        if (f == 0) first = dt;
        if (dt > worst) worst = dt;
    }

    gty_cache_get_stats(c, &st);
    printf("%d frames: mean %.2f ms, worst %.2f ms\n", frames,
           (double)total / frames / 1e6, (double)worst / 1e6);
    if (shade)
        printf("  of which shading: %.2f ms a frame\n",
               (double)shade_total / frames / 1e6);
    if (border)
        printf("  of which the border: %.2f ms a frame\n",
               (double)border_total / frames / 1e6);
    if (gty_raster_vector(r))
        printf("  of which the %lld readings: %.2f ms a frame\n",
               (long long)gty_raster_vector(r)->npts,
               (double)vector_total / frames / 1e6);
    if (contour > 0.0)
        printf("  of which contours every %g: %.2f ms a frame, %s\n",
               contour, (double)contour_total / frames / 1e6,
               contour_levels == -1 ? "refused, interval too fine"
               : contour_levels == -2 ? "refused, too far out to draw"
               : "drawn");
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
        gty_gfx *g = gty_gfx_create(gfx_name);
        gty_buf b;
        uint64_t etotal = 0, eworst = 0;

        if (!g) { fprintf(stderr, "gtybench: unknown backend %s\n", gfx_name); return 1; }
        /* The text backends emit one SGR per color change, so how many
           colors the stream is allowed to ask for changes both the time and
           the size.  A 256-color terminal at the far end of an ssh session
           is the case worth being able to measure. */
        if (colors_name) {
            int d = strcmp(colors_name, "256") == 0 ? GTY_COLOR_256
                  : strcmp(colors_name, "16") == 0  ? GTY_COLOR_16
                  : strcmp(colors_name, "true") == 0 ? GTY_COLOR_TRUE : -1;
            if (d < 0) {
                fprintf(stderr, "gtybench: --colors %s: try true, 256 or 16\n",
                        colors_name);
                return 1;
            }
            gty_term_set_colors(d);
        }
        memset(&b, 0, sizeof b);
        g->cell_w = 10;
        g->cell_h = 20;
        for (int f = 0; f < frames; f++) {
            uint64_t dt;
            gty_buf_clear(&b);
            t0 = gty_time_ns();
            g->draw(g, &b, img.rgb, img.w, img.h);
            dt = gty_time_ns() - t0;
            etotal += dt;
            if (dt > eworst) eworst = dt;
        }
        printf("%s encode: mean %.2f ms, worst %.2f ms, %.1f KB per frame\n",
               g->name, (double)etotal / frames / 1e6, (double)eworst / 1e6,
               b.len / 1024.0);
        gty_buf_free(&b);
        g->destroy(g);
    }

    /* The bytes the terminal would actually be handed, decodable by anything
       that reads a PNG.  Our own tests check this encoder against a decoder
       written beside it, which cannot catch a shared misunderstanding of the
       format; somebody else's decoder can. */
    if (png_out) {
        gty_buf b;
        FILE *fp = fopen(png_out, "wb");
        if (!fp) {
            fprintf(stderr, "gtybench: cannot write %s\n", png_out);
            return 1;
        }
        memset(&b, 0, sizeof b);
        if (gty_png_encode_paletted(&b, img.rgb, img.w, img.h) != 0)
            gty_png_encode(&b, img.rgb, img.w, img.h);
        fwrite(b.data, 1, b.len, fp);
        fclose(fp);
        printf("wrote %s (%.1f KB)\n", png_out, b.len / 1024.0);
        gty_buf_free(&b);
    }

    /* Whatever the view was told to do, the frame that came out may hold
       nothing -- a --center outside the raster, a --zoom past the end, a pan
       that got away.  Every number above would still be printed, and would
       still look like a measurement.  One pass over the last frame is cheap
       insurance against believing them. */
    {
        size_t np = (size_t)img.w * img.h, k;
        const uint8_t *p0 = img.rgb;
        int varied = 0;

        for (k = 1; k < np; k++)
            if (img.rgb[k * 3] != p0[0] || img.rgb[k * 3 + 1] != p0[1] ||
                img.rgb[k * 3 + 2] != p0[2]) { varied = 1; break; }
        if (!varied)
            printf("WARNING: the last frame is one color (%d,%d,%d) -- "
                   "nothing was drawn, so the times above measure an empty "
                   "screen\n", p0[0], p0[1], p0[2]);
    }

    if (ppm) {
        FILE *fp = fopen(ppm, "wb");
        if (!fp) { fprintf(stderr, "gtybench: cannot write %s\n", ppm); return 1; }
        fprintf(fp, "P6\n%d %d\n255\n", img.w, img.h);
        fwrite(img.rgb, 1, (size_t)img.w * img.h * 3, fp);
        fclose(fp);
        printf("wrote %s\n", ppm);
    }

    gty_image_free(&img);
    gty_cache_destroy(c);
    gty_raster_close(r);
    return 0;
}
