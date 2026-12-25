/* test_looking.c -- the curve through every band, survey lines as traces, and
 * two datasets taking turns.
 *
 * What the three have in common is that each is easy to draw and easy to draw
 * wrong in a way that still looks like data: a curve read from the next
 * sample over, a trace leaning the wrong way, a survey drawn on its
 * neighbor's ground.  So the checks here are against numbers worked out from
 * the fixture, and against the same dataset drawn by itself.
 */
#include "test.h"

#include <stdlib.h>
#include <string.h>

#include "app/app.h"
#include "app/internal.h"
#include "data/drill.h"
#include "data/vector.h"
#include "platform/platform.h"
#include "render/render.h"
#include "util/util.h"

#define CUBE_W 300          /* wider than a tile, so tile and sample differ */
#define CUBE_H 270
#define CUBE_B 9
#define HOLE   (-999.0f)

static int put(const char *path, const void *p, size_t n)
{
    gty_file *f = gty_file_create(path);
    int       rc;

    if (!f) return -1;
    rc = gty_file_pwrite(f, p, n, 0);
    gty_file_close(f);
    return rc;
}

static float cube_at(int x, int y, int b)
{
    if (b == 4 && x < 10) return HOLE;
    return (float)(b * 1000 + x + y * 0.5);
}

/* An ENVI cube, because it is a header and an array and nothing else. */
static int write_cube(const char *base, int bands, float lift)
{
    char   path[64], hdr[512];
    size_t n = (size_t)CUBE_W * CUBE_H * bands, k = 0;
    float *v = malloc(n * sizeof *v);
    int    b, x, y, rc;

    if (!v) return -1;
    for (b = 0; b < bands; b++)
        for (y = 0; y < CUBE_H; y++)
            for (x = 0; x < CUBE_W; x++) v[k++] = cube_at(x, y, b) + lift;
    snprintf(path, sizeof path, "%s.img", base);
    rc = put(path, v, n * sizeof *v);
    free(v);
    snprintf(hdr, sizeof hdr,
             "ENVI\nsamples = %d\nlines = %d\nbands = %d\nheader offset = 0\n"
             "data type = 4\ninterleave = bsq\nbyte order = 0\n"
             "data ignore value = %g\n"
             "map info = {UTM, 1, 1, 500000, 7000000, 10, 10, 55, South, "
             "WGS-84}\n", CUBE_W, CUBE_H, bands, (double)HOLE + lift);
    snprintf(path, sizeof path, "%s.hdr", base);
    return rc != 0 ? rc : put(path, hdr, strlen(hdr));
}

static int open_two(gty_app *a, const char *one, const char *two, int workers)
{
    gty_app_config cfg;
    char           err[256];

    memset(&cfg, 0, sizeof cfg);
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 32u << 20;
    cfg.workers = workers;
    cfg.paths[0] = one;
    cfg.paths[1] = two;
    cfg.npaths = two ? 2 : 1;
    if (gty_app_open(a, &cfg, err, sizeof err) != 0) {
        printf("  FAIL open %s: %s\n", one, err);
        gty_test_fails++;
        return -1;
    }
    gty_image_resize(&a->img, a->view.w, a->view.h);
    return 0;
}

static uint8_t *snap(gty_app *a)
{
    size_t   n = (size_t)a->img.w * a->img.h * 3;
    uint8_t *p = malloc(n);

    gty_app_render(a);
    drain_all(a);
    gty_app_render(a);
    if (p) memcpy(p, a->img.rgb, n);
    return p;
}

static int same(const gty_app *a, const uint8_t *p, const uint8_t *q)
{
    return p && q && memcmp(p, q, (size_t)a->img.w * a->img.h * 3) == 0;
}

static void test_drill(void)
{
    char        err[256];
    float       v[CUBE_B + 3];
    gty_raster *r;
    int         threaded, b;

    gty_test_group("every band at one place");
    CHECK(write_cube("lk_cube", CUBE_B, 0.0f) == 0);
    r = gty_raster_open("lk_cube.img", err, sizeof err);
    CHECK(r != NULL);
    if (!r) return;

    for (threaded = 0; threaded < 2; threaded++) {
        gty_drill *d = gty_drill_create(threaded);

        gty_drill_ask(d, r, 1, 1, 0, 280, 261);
        gty_drill_wait(d);
        CHECK(gty_drill_read(d, v, CUBE_B + 3) == CUBE_B);
        for (b = 0; b < CUBE_B; b++) CHECK(v[b] == cube_at(280, 261, b));
        CHECK(gty_drill_read(d, v, 2) == 2);

        /* News once, and then not until there is some. */
        CHECK(gty_drill_news(d) == 1);
        CHECK(gty_drill_news(d) == 0);
        gty_drill_ask(d, r, 1, 1, 0, 280, 261);
        CHECK(gty_drill_news(d) == 0);

        /* A band with nothing there is a gap and not a number. */
        gty_drill_ask(d, r, 1, 1, 0, 3, 7);
        gty_drill_wait(d);
        CHECK(gty_drill_read(d, v, CUBE_B) == CUBE_B);
        for (b = 0; b < CUBE_B; b++)
            CHECK(b == 4 ? v[b] != v[b] : v[b] == cube_at(3, 7, b));

        /* Asked over and over, as a moving mouse asks: the last one is the
           one that is answered. */
        for (b = 0; b < 200; b++) gty_drill_ask(d, r, 1, 1, 0, b, b);
        gty_drill_wait(d);
        gty_drill_read(d, v, CUBE_B);
        for (b = 0; b < CUBE_B; b++) CHECK(v[b] == cube_at(199, 199, b));

        /* Outside, which the caller should not ask and must not crash. */
        gty_drill_ask(d, r, 1, 1, 0, CUBE_W, 0);
        gty_drill_wait(d);
        gty_drill_read(d, v, CUBE_B);
        CHECK(v[0] != v[0]);
        gty_drill_destroy(d);
    }

    /* The band the cache is drawing is nobody else's to change. */
    CHECK(r->band == 0);

    /* Written again, which only the stamp says. */
    {
        gty_drill *d = gty_drill_create(1);

        gty_drill_ask(d, r, 1, 1, 0, 20, 20);
        gty_drill_wait(d);
        CHECK(write_cube("lk_cube", CUBE_B, 0.25f) == 0);
        gty_drill_ask(d, r, 1, 2, 0, 20, 20);
        gty_drill_wait(d);
        gty_drill_read(d, v, CUBE_B);
        CHECK(v[1] == cube_at(20, 20, 1) + 0.25f);

        /* Thrown away with a question standing. */
        gty_drill_ask(d, r, 1, 2, 0, 21, 21);
        gty_drill_destroy(d);
    }
    gty_raster_close(r);
}

static void test_curve(void)
{
    gty_app  a;
    gty_buf  t;
    uint8_t *off, *on, *moved;

    gty_test_group("the curve through the bands");
    CHECK(write_cube("lk_cube", CUBE_B, 0.0f) == 0);
    CHECK(write_cube("lk_flat", 1, 0.0f) == 0);
    if (open_two(&a, "lk_cube.img", "lk_flat.img", 2) != 0) return;
    memset(&t, 0, sizeof t);

    CHECK(gty_app_command(&a, "zoom 1") == 0);
    CHECK(gty_app_command(&a, "goto 502005 6998995") == 0);
    CHECK(gty_app_print(&a, "curve", &t) == 0);
    gty_buf_append(&t, "", 1);
    {
        /* Against the fixture, at the sample the readout names. */
        gty_readout ro;
        char        want[256];
        int         b, k = 0, x, y;

        probe_readout(&a, 1, &ro);
        x = (int)floor(ro.rx);
        y = (int)floor(ro.ry);
        CHECK(ro.level == 0 && x > 190 && x < 210 && y > 90 && y < 110);
        for (b = 0; b < CUBE_B; b++)
            k += snprintf(want + k, sizeof want - (size_t)k, "%d %.9g\n",
                          b + 1, (double)cube_at(x, y, b));
        CHECK(strcmp((char *)t.data, want) == 0);

        /* Through the number the status line gives, on whichever band. */
        CHECK(gty_app_command(&a, "band 3") == 0);
        gty_buf_clear(&t);
        CHECK(gty_app_print(&a, "value", &t) == 0);
        gty_buf_append(&t, "", 1);
        CHECK(atof((char *)t.data) == (double)cube_at(x, y, 2));
    }

    /* Off the data, and on a hole in it, are two different answers. */
    CHECK(gty_app_command(&a, "probe 0 0") == 0);
    a.probe_from_mouse = 1;
    a.view.cx = -500.0;
    a.probe_sx = 0.0;
    gty_buf_clear(&t);
    CHECK(gty_app_print(&a, "curve", &t) == 0);
    gty_buf_append(&t, "", 1);
    CHECK(strncmp((char *)t.data, "1 --\n", 5) == 0);
    a.probe_from_mouse = 0;
    CHECK(gty_app_command(&a, "goto 500055 6998995") == 0);
    a.view.cx = 5.5;
    gty_buf_clear(&t);
    CHECK(gty_app_print(&a, "curve", &t) == 0);
    gty_buf_append(&t, "", 1);
    CHECK(strstr((char *)t.data, "\n5 nodata\n") != NULL);

    /* On the picture, with its line on the band being shown. */
    CHECK(gty_app_command(&a, "fit") == 0);
    CHECK(gty_app_command(&a, "bar off") == 0);
    gty_image_resize(&a.img, 400, 300);
    gty_view_resize(&a.view, 400, 300);
    off = snap(&a);
    CHECK(gty_app_command(&a, "curve on") == 0);
    gty_app_render(&a);
    gty_drill_wait(a.drill);
    on = snap(&a);
    CHECK(!same(&a, off, on));
    CHECK(a.curve_n == CUBE_B && a.curve_band == 2);
    {
        /* The plot spans 5 .. 394, so band 3 of 9 is a quarter of the way;
           its line is gray from the top of the box to the bottom. */
        int x = 5 + (int)(2.0 * 389 / 8 + 0.5), y, gray = 0;

        for (y = 6; y < 60; y++) {
            const uint8_t *p = a.img.rgb + ((size_t)y * a.img.w + x) * 3;
            gray += p[0] == 110 && p[1] == 110 && p[2] == 118;
        }
        CHECK(gray > 40);
    }

    /* A half-size frame draws what the full-size one measured. */
    {
        float keep = a.curve_v[1];

        a.frame_coarse = 1;
        a.view.cx += 20;
        gty_app_render(&a);
        CHECK(a.curve_v[1] == keep);
        a.frame_coarse = 0;
        gty_app_render(&a);
        gty_drill_wait(a.drill);
        gty_app_render(&a);
        CHECK(a.curve_v[1] == keep + 20);
        a.view.cx -= 20;
    }

    /* One band is a point, so the plot is not drawn for it, and the reason
       is said and nothing refused: tab may be on its way back. */
    CHECK(gty_app_command(&a, "ds 2") == 0);
    moved = snap(&a);
    CHECK(gty_app_command(&a, "curve off") == 0);
    free(on);
    on = snap(&a);
    CHECK(same(&a, moved, on));
    CHECK(gty_app_command(&a, "curve on") == 0);
    CHECK(strstr(a.status, "one band") != NULL);
    /* Nor does it take the histogram's place there. */
    CHECK(gty_app_command(&a, "hist on") == 0);
    free(on);
    on = snap(&a);
    CHECK(!same(&a, moved, on));
    CHECK(gty_app_command(&a, "hist off") == 0);

    /* Under a swipe it is the file the cursor is over. */
    CHECK(gty_app_command(&a, "swipe 0.5") == 0);
    a.probe_from_mouse = 1;
    a.probe_sy = a.view.h * 0.5;
    a.probe_sx = a.view.w * 0.75;
    gty_app_render(&a);
    CHECK(a.curve_n == CUBE_B);
    a.probe_sx = a.view.w * 0.25;
    gty_app_render(&a);
    CHECK(a.curve_n == 1);

    free(off);
    free(on);
    free(moved);
    gty_buf_free(&t);
    gty_app_close(&a);
}

/* Lines of readings, straight into the model. */
static gty_vector *lines_of(int nlines, int n)
{
    gty_vector *v = gty_vector_create((int64_t)nlines * n, nlines, 1);
    int         k;

    v->lines = 1;
    for (k = 0; k < nlines; k++) {
        v->feat[k].first = (int64_t)k * n;
        v->feat[k].n = n;
        v->feat[k].id = k;
    }
    return v;
}

/* Where a pixel of this color is, topmost or leftmost first. */
static int find(const gty_image *im, const uint8_t rgb[3], int *x, int *y)
{
    int i, n = 0;

    for (i = 0; i < im->w * im->h; i++)
        if (memcmp(im->rgb + (size_t)i * 3, rgb, 3) == 0) {
            if (!n) { *x = i % im->w; *y = i / im->w; }
            n++;
        }
    return n;
}

/* Draws two lines side by side with one high reading in the middle of each,
 * and says how far from its track each high one was drawn.
 *
 * `turn` swaps the axes, so the lines run north; the second is flown the
 * other way, and `drift` tilts it a little, as wind does. */
static void trace_offsets(double wiggle, int turn, double drift, double par,
                          double high, double off[2][2], int *drawn)
{
    enum { N = 101 };
    gty_vector     *v = lines_of(2, N);
    gty_raster     *r;
    gty_render_opts o;
    gty_image       im;
    gty_view        w;
    char            err[256];
    int             k, i;

    for (k = 0; k < 2; k++)
        for (i = 0; i < N; i++) {
            int    j = k ? N - 1 - i : i;
            double along = j * 10.0;
            double across = 300.0 + k * 400.0 + (k ? drift : -drift) * j;
            size_t p = (size_t)k * N + i;

            v->x[p] = turn ? across : along;
            v->y[p] = turn ? along : across;
            v->val[p] = j == 50 ? (float)high : 5.0f;
        }
    gty_vector_finish(v);
    r = gty_vector_as_raster(v, "lk", err, sizeof err);
    CHECK(r != NULL);

    memset(&im, 0, sizeof im);
    gty_image_resize(&im, 500, 400);
    memset(im.rgb, 0, (size_t)500 * 400 * 3);
    gty_view_init(&w, 500, 400);
    gty_view_set_par(&w, par);
    gty_view_fit(&w, r->width, r->height);
    w.scale *= 1.6;
    memset(&o, 0, sizeof o);
    o.cmap = gty_colormap_by_name("gray");
    o.vmin = 0.0;
    o.vmax = 10.0;                    /* so 5 lies on the track */
    o.wiggle = wiggle;
    gty_render_vector(&im, r, &w, &o, 0, im.w - 1);

    for (k = 0; k < 2; k++) {
        /* The tip, found by walking out from the track both ways. */
        double sx, sy, rx, ry;
        size_t p = (size_t)k * N + 50;
        int    s, best = 0;
        gty_geotransform inv;

        CHECK(gty_gt_invert(&r->gt, &inv) == 0);
        gty_gt_apply(&inv, v->x[p], v->y[p], &rx, &ry);
        gty_view_to_screen(&w, rx, ry, &sx, &sy);
        for (s = -60; s <= 60; s++) {
            int x = (int)floor(sx) + (turn ? s : 0);
            int y = (int)floor(sy) + (turn ? 0 : s);
            const uint8_t *q;

            if (x < 0 || y < 0 || x >= im.w || y >= im.h) continue;
            q = im.rgb + ((size_t)y * im.w + x) * 3;
            if (q[0] > 100 && abs(s) > abs(best)) best = s;
        }
        off[k][0] = turn ? best : 0;
        off[k][1] = turn ? 0 : best;
    }
    {
        static const uint8_t TRACK[3] = { 72, 72, 80 };
        int x, y;
        *drawn = find(&im, TRACK, &x, &y);
    }
    gty_image_free(&im);
    gty_raster_close(r);
}

static void test_traces(void)
{
    double off[2][2];
    int    track, k;

    gty_test_group("survey lines as traces");

    /* East and west: a high value goes up, on both, by half the range. */
    trace_offsets(80.0, 0, 0.0, 1.0, 10.0, off, &track);
    for (k = 0; k < 2; k++) CHECK_NEAR(off[k][1], -40.0, 1.0);
    trace_offsets(40.0, 0, 0.0, 1.0, 10.0, off, &track);
    for (k = 0; k < 2; k++) CHECK_NEAR(off[k][1], -20.0, 1.0);

    /* North and south, and each a degree off it in opposite directions: to
       the right, on both.  A rule that split at north would send one left.
       Not to the pixel: the tip of a tilted line's peak is a row off the
       row this looks along. */
    trace_offsets(80.0, 1, 0.17, 1.0, 10.0, off, &track);
    for (k = 0; k < 2; k++) CHECK(off[k][0] > 25.0 && off[k][0] < 42.0);
    trace_offsets(80.0, 1, -0.17, 1.0, 10.0, off, &track);
    for (k = 0; k < 2; k++) CHECK(off[k][0] > 25.0 && off[k][0] < 42.0);

    /* A pixel twice as tall as it is wide: the same height on the screen is
       the same rows up and twice the columns across. */
    trace_offsets(40.0, 0, 0.0, 2.0, 10.0, off, &track);
    CHECK_NEAR(off[0][1], -20.0, 1.0);
    trace_offsets(40.0, 1, 0.0, 2.0, 10.0, off, &track);
    CHECK_NEAR(off[0][0], 40.0, 1.0);

    /* The track is drawn under a trace that has left it, and not otherwise. */
    trace_offsets(80.0, 0, 0.0, 1.0, 10.0, off, &track);
    CHECK(track > 4);
    trace_offsets(0.0, 0, 0.0, 1.0, 10.0, off, &track);
    CHECK(track == 0);
    trace_offsets(0.0, 0, 0.0, 1.0, (double)NAN, off, &track);
    CHECK(track == 0);

    /* A value no picture could hold, and one that is not a value. */
    trace_offsets(80.0, 0, 0.0, 1.0, 1e30, off, &track);
    CHECK(track > 0);
    trace_offsets(80.0, 0, 0.0, 1.0, (double)NAN, off, &track);
    CHECK_NEAR(off[0][1], 0.0, 0.0);
}

static int write_survey(const char *path, double x0, double lift)
{
    gty_buf b;
    int     i, k, rc;

    memset(&b, 0, sizeof b);
    gty_buf_printf(&b, "x,y,line,mag\n");
    for (k = 0; k < 4; k++)
        for (i = 0; i < 100; i++)
            gty_buf_printf(&b, "%.1f,%d,%d,%.2f\n", x0 + i * 10.0,
                           7000000 + k * 250, k + 1, i + lift);
    rc = put(path, b.data, b.len);
    gty_buf_free(&b);
    return rc;
}

static void test_swipe_of_surveys(void)
{
    gty_app  a;
    uint8_t *both, *alone;
    int      x, y, lit = 0, wrong = 0;

    gty_test_group("a swipe puts each survey on its own ground");
    CHECK(write_survey("lk_a.csv", 500000.0, 0.0) == 0);
    CHECK(write_survey("lk_b.csv", 500330.0, 700.0) == 0);
    if (open_two(&a, "lk_a.csv", "lk_b.csv", -1) != 0) return;
    CHECK(gty_app_command(&a, "bar off") == 0);
    gty_image_resize(&a.img, 400, 300);
    gty_view_resize(&a.view, 400, 300);
    gty_app_command(&a, "fit");

    CHECK(gty_app_command(&a, "swipe 0.5") == 0);
    both = snap(&a);
    CHECK(gty_app_command(&a, "swipe off") == 0);

    /* The other one by itself, over the same ground. */
    {
        gty_view held, before = a.view;

        a.blink = 500;
        a.blink_side = 1;
        x = blink_show(&a, &held);
        CHECK(x == 0);
        alone = snap(&a);
        CHECK(a.view.cx != before.cx);     /* its own samples, its own place */
        blink_hide(&a, x, &held);
        CHECK(memcmp(&before, &a.view, sizeof before) == 0);
    }
    for (y = 0; y < 300; y++)
        for (x = 204; x < 400; x++) {
            const uint8_t *p = both + ((size_t)y * 400 + x) * 3;
            const uint8_t *q = alone + ((size_t)y * 400 + x) * 3;

            lit += q[0] || q[1] || q[2];
            wrong += memcmp(p, q, 3) != 0;
        }
    CHECK(lit > 200);
    CHECK(wrong == 0);
    free(both);
    free(alone);
    gty_app_close(&a);
}

static void test_blink(void)
{
    gty_app  a;
    gty_view held, before;
    uint8_t *one, *two, *shown;
    char     line[1024];
    int      from;

    gty_test_group("two datasets taking turns");
    CHECK(write_cube("lk_cube", CUBE_B, 0.0f) == 0);
    CHECK(write_survey("lk_a.csv", 500000.0, 0.0) == 0);
    if (open_two(&a, "lk_cube.img", NULL, -1) != 0) return;
    CHECK(gty_app_command(&a, "blink on") != 0);        /* one is no pair */
    CHECK(gty_app_command(&a, "open lk_cube.img") == 0);
    CHECK(gty_app_command(&a, "band 5") == 0);
    CHECK(gty_app_command(&a, "cmap magma") == 0);
    two = snap(&a);
    CHECK(gty_app_command(&a, "ds 1") == 0);
    one = snap(&a);

    CHECK(gty_app_command(&a, "blink 0.1") != 0);       /* too fast to be safe */
    CHECK(gty_app_command(&a, "blink 11") != 0);
    CHECK(a.blink == 0);
    CHECK(gty_app_command(&a, "swipe on") == 0);
    CHECK(gty_app_command(&a, "blink 0.4") == 0);
    CHECK(a.blink == 400 && !a.swipe);
    CHECK(gty_app_command(&a, "blink?") == 0);
    CHECK(a.blink == 400);

    /* Its turn when it is due and not before. */
    a.blink_ns = 1000;
    a.dirty = a.want_fine = 0;
    blink_turn(&a, 1000 + 399999999ull);
    CHECK(a.blink_side == 0 && !a.dirty);
    blink_turn(&a, 1000 + 400000000ull);
    CHECK(a.blink_side == 1 && a.dirty && a.want_fine);
    a.cmd_mode = 1;
    blink_turn(&a, 1000 + 900000000ull);
    CHECK(a.blink_side == 1);
    a.cmd_mode = 0;

    /* The other one, in its own colors, scale bar and all; and then as if
       nothing had happened. */
    before = a.view;
    from = blink_show(&a, &held);
    CHECK(from == 0 && a.cur == 1);
    shown = snap(&a);
    CHECK(same(&a, shown, two));
    status_text(&a, line, sizeof line, 1, 0);
    blink_hide(&a, from, &held);
    CHECK(a.cur == 0 && a.raster == a.ds[0].raster && a.cache == a.ds[0].cache);
    CHECK(memcmp(&before, &a.view, sizeof before) == 0);
    free(shown);
    shown = snap(&a);
    CHECK(same(&a, shown, one));
    CHECK(!same(&a, one, two));

    /* A box is in the current dataset's samples, so it stays put. */
    gty_app_handle_input(&a, "v", 1);
    CHECK(blink_show(&a, &held) == -1);
    gty_app_handle_input(&a, "q", 1);

    /* Every other way of comparing two takes over from it. */
    CHECK(gty_app_command(&a, "diff on") == 0 && !a.blink);
    CHECK(gty_app_command(&a, "blink on") == 0 && a.blink == 500 && !a.diff);
    CHECK(gty_app_command(&a, "layers on") == 0 && !a.blink);
    CHECK(gty_app_command(&a, "blink on") == 0 && !a.stack);
    gty_app_handle_input(&a, "w", 1);
    CHECK(a.swipe && !a.blink);
    gty_app_handle_input(&a, "f", 1);
    CHECK(a.blink && !a.swipe);
    CHECK(gty_app_command(&a, "close") == 0 && !a.blink);

    free(one);
    free(two);
    free(shown);
    gty_app_close(&a);
}

static double printed(gty_app *a, const char *what)
{
    gty_buf t;
    double  v;

    memset(&t, 0, sizeof t);
    CHECK(gty_app_print(a, what, &t) == 0);
    gty_buf_append(&t, "", 1);
    v = atof((char *)t.data);
    gty_buf_free(&t);
    return v;
}

/* A place asked for by name is the place that answers, at any zoom. */
static void test_goto(void)
{
    static const double ZOOM[] = { 0.01, 0.5, 1.0, 1.7, 2.0, 3.0 };
    gty_app  a;
    gty_buf  t;
    char     cmd[96], want[96], line[1024];
    int      i, k;

    gty_test_group("goto answers for the place it was given");
    CHECK(write_cube("lk_flat", 1, 0.0f) == 0);
    if (open_two(&a, "lk_flat.img", NULL, -1) != 0) return;
    a.raster->nlevels = 1;             /* the stored samples at every zoom */
    memset(&t, 0, sizeof t);
    for (i = 0; i < 6; i++)
        for (k = 0; k < 40; k++) {
            int x = k * 7, y = k * 5;

            snprintf(cmd, sizeof cmd, "zoom %g | goto %d %d", ZOOM[i],
                     500005 + x * 10, 6999995 - y * 10);
            CHECK(gty_app_command(&a, cmd) == 0);
            CHECK(printed(&a, "value") == (double)cube_at(x, y, 0));
            gty_buf_clear(&t);
            CHECK(gty_app_print(&a, "position", &t) == 0);
            gty_buf_append(&t, "", 1);
            CHECK(atof((char *)t.data) == 500005.0 + x * 10);
        }
    /* Zooming about it afterward does not move off it. */
    CHECK(gty_app_command(&a, "fit | goto 500505 6999495 | zoom 1") == 0);
    CHECK(printed(&a, "value") == (double)cube_at(50, 50, 0));

    /* Off every side of it a script is told so, not given the edge. */
    for (i = 0; i < 4; i++) {
        snprintf(cmd, sizeof cmd, "goto %d %d", i & 1 ? 0 : 999999999,
                 i & 2 ? 0 : 999999999);
        CHECK(gty_app_command(&a, cmd) == 0);
        for (k = 0; k < 2; k++) {
            gty_buf_clear(&t);
            CHECK(gty_app_print(&a, k ? "curve" : "value", &t) == 0);
            gty_buf_append(&t, "", 1);
            CHECK(strcmp((char *)t.data, k ? "1 --\n" : "--\n") == 0);
        }
    }
    gty_app_handle_input(&a, "l", 1);
    CHECK(printed(&a, "value") != 0.0);
    gty_app_close(&a);

    /* The ends of the lines of a survey, and the box round its readings. */
    CHECK(write_survey("lk_a.csv", 500000.0, 0.0) == 0);
    if (open_two(&a, "lk_a.csv", NULL, -1) != 0) return;
    CHECK(gty_app_command(&a, "zoom 1 | goto 500000 7000000") == 0);
    CHECK(printed(&a, "value") == 0.0);
    CHECK(gty_app_command(&a, "goto 500990 7000750") == 0);
    CHECK(printed(&a, "value") == 99.0);
    gty_buf_clear(&t);
    CHECK(gty_app_print(&a, "extent", &t) == 0);
    gty_buf_append(&t, "", 1);
    snprintf(want, sizeof want, "500000 7000000 500990 7000750\n");
    CHECK(strcmp((char *)t.data, want) == 0);
    gty_app_handle_input(&a, "V\x1b[Cll", 6);
    status_text(&a, line, sizeof line, 1, 0);
    CHECK(strstr(line, " m") != NULL);
    gty_app_close(&a);

    /* One value throughout; and coordinates that might be degrees. */
    {
        static const char ONE[] = "lon,lat,mag\n1.5,2,42\n1.63,2.02,42\n"
                                  "1.7,2.1,42\n1.8,2.2,42\n";

        CHECK(put("lk_a.csv", ONE, sizeof ONE - 1) == 0);
        if (open_two(&a, "lk_a.csv", NULL, -1) != 0) return;
        CHECK(a.vmin == 41.5 && a.vmax == 42.5);
        a.raster->crs[0] = 0;
        a.raster->has_proj = 0;
        CHECK(ground_unit(a.raster) == -1);
        snprintf(a.raster->crs, sizeof a.raster->crs, "EPSG:4326");
        CHECK(ground_unit(a.raster) == 0);
        snprintf(a.raster->crs, sizeof a.raster->crs, "EPSG:32755");
        CHECK(ground_unit(a.raster) == 1);
        a.raster->crs[0] = 0;
        a.raster->gt.a[0] = 500000.0;
        CHECK(ground_unit(a.raster) == 1);
        gty_app_close(&a);
    }
    gty_buf_free(&t);
}

/* What is kept: by undo, by a session, and by a buffer left and returned to. */
static void test_kept(void)
{
    gty_app a;
    gty_buf t;
    char    err[256];

    gty_test_group("curve, wiggle and blink are kept");
    CHECK(write_survey("lk_a.csv", 500000.0, 0.0) == 0);
    CHECK(write_survey("lk_b.csv", 500330.0, 700.0) == 0);
    if (open_two(&a, "lk_a.csv", "lk_b.csv", -1) != 0) return;
    memset(&t, 0, sizeof t);

    gty_app_handle_input(&a, "P", 1);
    CHECK(a.curve == 1);
    gty_app_handle_input(&a, "W", 1);
    CHECK(a.wiggle == 10.0);
    gty_app_handle_input(&a, "f", 1);
    CHECK(a.blink == 500);
    gty_app_handle_input(&a, "u", 1);
    CHECK(a.blink == 0 && a.wiggle == 10.0);
    gty_app_handle_input(&a, "u", 1);
    CHECK(a.wiggle == 0.0 && a.curve == 1);
    gty_app_handle_input(&a, "u", 1);
    CHECK(a.curve == 0);
    gty_app_handle_input(&a, "\x12\x12\x12", 3);
    CHECK(a.curve && a.wiggle == 10.0 && a.blink == 500);

    CHECK(gty_app_command(&a, "wiggle 0.1") != 0);
    CHECK(gty_app_command(&a, "wiggle 12.5") == 0);
    CHECK(gty_app_command(&a, "wiggle?") == 0);
    CHECK(strcmp(a.status, "wiggle 12.5") == 0);
    CHECK(gty_app_command(&a, "blink 0.7") == 0);
    gty_session_text(&a, &t);
    gty_buf_append(&t, "", 1);
    CHECK(strstr((char *)t.data, "\ncurve on\n") != NULL);
    CHECK(strstr((char *)t.data, "\nwiggle 12.5\n") != NULL);
    CHECK(strstr((char *)t.data, "\nblink 0.69999999999999996\n") != NULL);

    /* A new buffer starts plain, and the old one is as it was. */
    CHECK(write_cube("lk_flat", 1, 0.0f) == 0);
    CHECK(gty_buffer_open(&a, "lk_flat.img", err, sizeof err) == 0);
    CHECK(!a.curve && a.wiggle == 0.0 && !a.blink);
    /* On where it cannot apply: allowed, and said. */
    CHECK(gty_app_command(&a, "wiggle on") == 0);
    CHECK(strstr(a.status, "no lines") != NULL);
    CHECK(gty_app_command(&a, "wiggle off") == 0);
    CHECK(gty_buffer_switch(&a, 0) == 0);
    CHECK(a.curve && a.wiggle == 12.5 && a.blink == 700);

    gty_buf_free(&t);
    gty_app_close(&a);
}

/* A swipe draws from two caches, and a tile landing in either is news. */
static void test_both_caches(void)
{
    gty_app a;
    int64_t ev;

    gty_test_group("tiles landing for the other side of a swipe");
    CHECK(write_cube("lk_cube", CUBE_B, 0.0f) == 0);
    CHECK(write_cube("lk_flat", 1, 0.0f) == 0);
    if (open_two(&a, "lk_cube.img", "lk_flat.img", 2) != 0) return;
    CHECK(gty_app_command(&a, "swipe 0.5") == 0);
    drain_all(&a);
    arrivals_all(&a, &ev);
    CHECK(arrivals_all(&a, &ev) == 0);

    /* The right-hand one alone. */
    gty_cache_destroy(a.ds[1].cache);
    a.ds[1].cache = gty_cache_create(a.ds[1].raster, 8u << 20, 2);
    gty_app_render(&a);
    drain_all(&a);
    CHECK(pending_all(&a) == 0);
    gty_cache_take_arrivals(a.cache);
    CHECK(arrivals_all(&a, &ev) == 1);
    CHECK(arrivals_all(&a, &ev) == 0);
    gty_app_close(&a);
}

void gty_tests_looking(void)
{
    static const char *const MADE[] = {
        "lk_cube.img", "lk_cube.hdr", "lk_flat.img", "lk_flat.hdr",
        "lk_a.csv", "lk_b.csv"
    };
    int i;

    test_drill();
    test_curve();
    test_traces();
    test_swipe_of_surveys();
    test_blink();
    test_goto();
    test_kept();
    test_both_caches();
    for (i = 0; i < (int)(sizeof MADE / sizeof MADE[0]); i++) remove(MADE[i]);
}
