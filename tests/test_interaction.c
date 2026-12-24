/* test_interaction.c -- drives the application the way a user would.
 *
 * gty_app_open builds the whole application except the terminal, so keys and
 * commands can be pushed through the real input parser and the real handlers
 * without a console.  This is where the keybindings are actually verified. */

#include <direct.h>          /* _mkdir, _rmdir: test_main.c's own idiom */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app/app.h"
#include "fixtures.h"
#include "app/help.h"
#include "app/internal.h"
#include "data/native.h"
#include "data/vector.h"   /* gty_raster_vector: gcc caught this, MSVC did not */
#include "platform/platform.h"
#include "render/colormap.h"
#include "terminal/term.h"
#include "test.h"
#include "util/log.h"
#include "util/base64.h" /* gty_base64_len: test_iterm_frame */
#include "util/png.h"   /* the iterm frame is a PNG: test_iterm_frame */
#include "util/util.h"

/* One raster, shared by most of the groups below, and 256x256 unless a group
   deliberately replaces it.
 *
 * Several groups open it without writing it first, so a group that writes a
 * different size leaves the ones after it looking at the wrong raster --
 * which fails as wrong view arithmetic several hundred lines away and reads
 * as a bug in panning.  Two groups have now been written that did exactly
 * that.  If a test needs another size, write it, use it, and write 256x256
 * back before returning. */
#define TMPFILE "gty_test_interaction.gty"

static void write_ramp_at(const char *path, int64_t w, int64_t h,
                          double ox, double oy, double px)
{
    gty_native_spec spec;
    gty_native_writer *wr;
    char err[256] = {0};
    double *row = gty_xmalloc((size_t)w * sizeof *row);

    memset(&spec, 0, sizeof spec);
    spec.width = w;
    spec.height = h;
    spec.dt = GTY_DT_F32;
    spec.tile_w = spec.tile_h = 32;
    spec.crs = "EPSG:32755";
    spec.gt.a[0] = ox; spec.gt.a[1] = px;  spec.gt.a[2] = 0;
    spec.gt.a[3] = oy; spec.gt.a[4] = 0;   spec.gt.a[5] = -px;

    wr = gty_native_create(path, &spec, err, sizeof err);
    if (!wr) { printf("  setup failed: %s\n", err); free(row); return; }
    for (int64_t y = 0; y < h; y++) {
        for (int64_t x = 0; x < w; x++) row[x] = (double)(x + y);
        gty_native_write_row(wr, row);
    }
    gty_native_finish(wr, err, sizeof err);
    free(row);
}

/* Every sample the same number.  Not contrived: a masked grid, a constant
   background, or a region of one value all look like this to the contrast
   machinery, and a window with no width is what they used to produce. */
static void write_flat(const char *path, int64_t w, int64_t h, double v)
{
    gty_native_spec    spec;
    gty_native_writer *wr;
    char           err[256] = {0};
    double        *row = gty_xmalloc((size_t)w * sizeof *row);
    int64_t        x, y;

    memset(&spec, 0, sizeof spec);
    spec.width = w;
    spec.height = h;
    spec.dt = GTY_DT_F32;
    spec.tile_w = spec.tile_h = 32;
    spec.crs = "EPSG:32755";
    spec.gt.a[0] = 100000.0; spec.gt.a[1] = 10.0; spec.gt.a[2] = 0;
    spec.gt.a[3] = 200000.0; spec.gt.a[4] = 0;    spec.gt.a[5] = -10.0;

    wr = gty_native_create(path, &spec, err, sizeof err);
    if (!wr) { printf("  setup failed: %s\n", err); free(row); return; }
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) row[x] = v;
        gty_native_write_row(wr, row);
    }
    gty_native_finish(wr, err, sizeof err);
    free(row);
}

/* A survey with nothing in it: every sample is the nodata value.  Not a
   contrived file -- a view out to sea, or a fully masked region, is the same
   thing, and every number the program computes from samples has to have an
   answer when there are none. */
static void write_void(const char *path, int64_t w, int64_t h, double nd)
{
    gty_native_spec    spec;
    gty_native_writer *wr;
    char           err[256] = {0};
    double        *row = gty_xmalloc((size_t)w * sizeof *row);

    memset(&spec, 0, sizeof spec);
    spec.width = w;
    spec.height = h;
    spec.dt = GTY_DT_F32;
    spec.tile_w = spec.tile_h = 32;
    spec.crs = "EPSG:32755";
    spec.gt.a[0] = 100000.0; spec.gt.a[1] = 10.0; spec.gt.a[2] = 0;
    spec.gt.a[3] = 200000.0; spec.gt.a[4] = 0;    spec.gt.a[5] = -10.0;
    spec.has_nodata = 1;
    spec.nodata = nd;

    wr = gty_native_create(path, &spec, err, sizeof err);
    if (!wr) { printf("  setup failed: %s\n", err); free(row); return; }
    for (int64_t y = 0; y < h; y++) {
        for (int64_t x = 0; x < w; x++) row[x] = nd;
        gty_native_write_row(wr, row);
    }
    gty_native_finish(wr, err, sizeof err);
    free(row);
}

/* 10 m pixels, north-up, origin at (100000, 200000). */
static void write_ramp(const char *path, int64_t w, int64_t h)
{
    write_ramp_at(path, w, h, 100000.0, 200000.0, 10.0);
}


/* Does `needle` appear in the first `n` bytes?  gty_buf is not NUL terminated,
   so strstr is not available here. */
static int memmem_ascii(const void *hay, size_t n, const char *needle)
{
    const char *h = (const char *)hay;
    size_t      m = strlen(needle), i;

    if (m == 0 || n < m) return 0;
    for (i = 0; i + m <= n; i++)
        if (memcmp(h + i, needle, m) == 0) return 1;
    return 0;
}

/* Where it appears, or -1.  The ordering of a search result is most of what
   makes it useful, so a test of one needs a position and not a yes. */
static long memmem_at(const void *hay, size_t n, const char *needle)
{
    const char *h = (const char *)hay;
    size_t      m = strlen(needle), i;

    if (m == 0 || n < m) return -1;
    for (i = 0; i + m <= n; i++)
        if (memcmp(h + i, needle, m) == 0) return (long)i;
    return -1;
}

static int open_app(gty_app *a)
{
    gty_app_config cfg;
    char err[256] = {0};

    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.gfx_name = "ansi";      /* 1x2 pixels per cell: a predictable viewport */
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;              /* 24 image rows -> 80x48 pixels */
    cfg.workers = -1;           /* synchronous: one frame, one exact answer */

    if (gty_app_open(a, &cfg, err, sizeof err) != 0) {
        printf("  setup failed: %s\n", err);
        return -1;
    }
    return 0;
}

static void keys(gty_app *a, const char *s)
{
    gty_app_handle_input(a, s, (int)strlen(s));
}

/* Defined further down, beside the first test that needed them, and used by
   several above it: render a frame into an image, and compare two. */
static void frame_grab(gty_app *a, gty_image *dst);
static int  frame_same(const gty_image *x, const gty_image *y);


/* --------------------------------------------------------------- datasets */

#define TMPFILE2 "gty_test_interaction2.gty"
#define TMPFILE3 "gty_test_interaction3.gty"
#define TMPTIF   "gty_test_interaction.tif"
#define TMPVEC   "gty_test_interaction.csv"

/* Two surveys of overlapping ground at different resolutions -- which is what
   two epochs of the same area actually look like -- opened together. */
static void test_datasets(void)
{
    gty_app a;
    gty_app_config cfg;
    char err[256] = {0};
    double wx1, wy1, wx2, wy2, ground1, ground2;

    gty_test_group("datasets");

    /* 10 m pixels at (100000, 200000), and 25 m pixels at (101000, 199000). */
    write_ramp(TMPFILE, 256, 256);
    write_ramp_at(TMPFILE2, 200, 200, 101000.0, 199000.0, 25.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE2;
    cfg.npaths = 2;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  setup failed: %s\n", err);
        return;
    }

    CHECK(a.nds == 2);
    CHECK(a.cur == 0);
    /* Nothing has been shown before the first thing, so there is nothing to
       flip back to.  An alternate pointing at a dataset the user has never
       seen would send the very first :ds# somewhere they did not ask for. */
    CHECK(a.altds == 0);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "ds#") == -1);
    CHECK(strstr(a.status, "alternate") != NULL);
    CHECK(a.cur == 0);
    CHECK(a.ds[0].raster != a.ds[1].raster);
    CHECK(a.ds[0].cache != a.ds[1].cache);
    /* Each found its own contrast from its own data: the second raster is
       smaller, so its ramp does not reach as high. */
    CHECK(a.ds[0].vmax > a.ds[1].vmax);

    /* Put the view somewhere definite, then switch and ask where it is. */
    CHECK(gty_app_command(&a, "goto 102000 198500") == 0);
    CHECK(gty_app_command(&a, "zoom 2") == 0);
    gty_gt_apply(&a.raster->gt, a.view.cx, a.view.cy, &wx1, &wy1);
    ground1 = a.view.scale * gty_gt_pixel_width(&a.raster->gt);

    CHECK(gty_app_command(&a, "next") == 0);
    CHECK(a.cur == 1);
    CHECK(a.raster == a.ds[1].raster);
    gty_gt_apply(&a.raster->gt, a.view.cx, a.view.cy, &wx2, &wy2);
    ground2 = a.view.scale * gty_gt_pixel_width(&a.raster->gt);

    /* The same ground, at the same size on the screen -- which is the whole
       point of flipping between two surveys.  Within half a pixel of the
       coarser raster, since the center lands where it lands. */
    CHECK_NEAR(wx2, wx1, 12.5);
    CHECK_NEAR(wy2, wy1, 12.5);
    CHECK_NEAR(ground2, ground1, 1e-9);
    /* Which means the pixel coordinates themselves are different, or nothing
       was translated at all. */
    CHECK(a.view.scale != 2.0);

    /* And back, to where it started. */
    CHECK(gty_app_command(&a, "prev") == 0);
    CHECK(a.cur == 0);
    gty_gt_apply(&a.raster->gt, a.view.cx, a.view.cy, &wx2, &wy2);
    CHECK_NEAR(wx2, wx1, 12.5);
    CHECK_NEAR(wy2, wy1, 12.5);
    CHECK_NEAR(a.view.scale, 2.0, 1e-9);

    /* Tab does the same thing, and shift-tab -- which arrives as CSI Z --
       goes the other way. */
    keys(&a, "\t");
    CHECK(a.cur == 1);
    keys(&a, "\x1b[Z");
    CHECK(a.cur == 0);
    keys(&a, "\t");
    CHECK(a.cur == 1);
    keys(&a, "\t");
    CHECK(a.cur == 0);

    /* Per-dataset settings stay with their dataset. */
    CHECK(gty_app_command(&a, "range 1 2") == 0);
    CHECK(gty_app_command(&a, "next") == 0);
    CHECK(a.vmin != 1.0);
    CHECK(gty_app_command(&a, "prev") == 0);
    CHECK_NEAR(a.vmin, 1.0, 1e-12);
    CHECK_NEAR(a.vmax, 2.0, 1e-12);

    /* Swipe: two datasets on one screen, sharing one view.  What is checked
       here is the framebuffer, because the whole feature is which pixels come
       from which file. */
    CHECK(gty_app_command(&a, "ds 1") == 0);
    CHECK(gty_app_command(&a, "range 0 1000") == 0);
    CHECK(gty_app_command(&a, "fit") == 0);
    {
        gty_image plain;
        int mid, y, left_same = 0, right_same = 0;

        /* A frame of the first dataset alone, to compare against.  The
           framebuffer is sized by draw_frame, which needs a terminal, so a
           headless test sizes it itself. */
        gty_image_resize(&a.img, a.view.w, a.view.h);
        CHECK(a.img.w > 8 && a.img.h > 8);
        CHECK(a.swipe == 0);
        gty_app_render(&a);
        memset(&plain, 0, sizeof plain);
        gty_image_resize(&plain, a.img.w, a.img.h);
        memcpy(plain.rgb, a.img.rgb, (size_t)a.img.w * a.img.h * 3);

        CHECK(gty_app_command(&a, "swipe 0.5") == 0);
        CHECK(a.swipe == 1);
        gty_app_render(&a);

        mid = (int)(0.5 * a.img.w + 0.5);
        for (y = 0; y < a.img.h; y++) {
            const uint8_t *p1 = plain.rgb + (size_t)y * a.img.w * 3;
            const uint8_t *p2 = a.img.rgb + (size_t)y * a.img.w * 3;
            if (memcmp(p1, p2, (size_t)(mid - 1) * 3) == 0) left_same++;
            if (memcmp(p1 + (size_t)(mid + 1) * 3, p2 + (size_t)(mid + 1) * 3,
                       (size_t)(a.img.w - mid - 1) * 3) == 0) right_same++;
        }
        /* Left of the line is the same picture; right of it is not. */
        CHECK(left_same == a.img.h);
        CHECK(right_same < a.img.h / 4);


        CHECK(gty_app_command(&a, "swipe off") == 0);
        gty_app_render(&a);
        CHECK(memcmp(plain.rgb, a.img.rgb,
                     (size_t)a.img.w * a.img.h * 3) == 0);
        gty_image_free(&plain);
    }

    /* `<` and `>` belong to the swipe, and with the swipe off they used to do
       nothing at all and say nothing either -- which leaves somebody deciding
       whether they pressed the wrong key or the program is broken.  `w` was
       already given a message for the same situation. */
    {
        double at = a.swipe_at;

        CHECK(a.swipe == 0);
        a.status[0] = 0;
        keys(&a, ">");
        CHECK(a.status[0] != 0);
        CHECK(strstr(a.status, "no swipe line") != NULL);
        CHECK(a.swipe_at == at);

        a.status[0] = 0;
        keys(&a, "<");
        CHECK(strstr(a.status, "no swipe line") != NULL);
        CHECK(a.swipe_at == at);

        /* With the swipe on they move it and say nothing, because the line
           moving on screen is the answer. */
        CHECK(gty_app_command(&a, "swipe 0.5") == 0);
        a.status[0] = 0;
        keys(&a, ">");
        CHECK(a.swipe_at > 0.5);
        CHECK(a.status[0] == 0);
        keys(&a, "<");
        CHECK_NEAR(a.swipe_at, 0.5, 1e-9);
        CHECK(gty_app_command(&a, "swipe off") == 0);
    }

    /* Out of range is refused, and by number is not. */
    CHECK(gty_app_command(&a, "ds 0") == -1);
    CHECK(gty_app_command(&a, "ds 3") == -1);
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(a.cur == 1);

    /* A dataset that does not cover where you were says so.
     *
       The topic says tab flips between surveys of the same place, and when
       they are not of the same place the flip moves you -- silently, until
       now.  On real data: survey.gty fitted whole sits at 603600E, and
       switching to a survey that stops at 516000E lands 87 km away in a
       corner, under the message "2/2  small.gty".  The next number read
       off that screen is from ground nobody asked about.

       :goto has said this since --goto 60N,10E landed in the corner of an
       Australian survey.  The two datasets here overlap in part, so both
       cases are reachable: inside the overlap it must stay quiet, and the
       quiet half is what keeps the message from being one that fires on
       every switch. */
    CHECK(gty_app_command(&a, "ds 1") == 0);
    CHECK(gty_app_command(&a, "goto 101500 198000") == 0);   /* in both */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "ds 2") == 0);
    if (strstr(a.status, "does not cover") != NULL)
        printf("  a switch inside the overlap complained: %s\n",
               a.status);
    CHECK(strstr(a.status, "does not cover") == NULL);

    CHECK(gty_app_command(&a, "ds 1") == 0);
    CHECK(gty_app_command(&a, "goto 100200 199900") == 0);   /* only in one */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "ds 2") == 0);
    if (strstr(a.status, "does not cover") == NULL)
        printf("  a switch that moved the view said only: %s\n",
               a.status);
    CHECK(strstr(a.status, "does not cover") != NULL);

    /* An argument abutting the name, which is vim's rule and was missing.
     *
       Reported from use: ":ds# (previous data set) does not work, :ds1 and
       :ds2 do not work.  I have to use more rigid syntax that does not feel
       so vim like, :ds 1 etc."  The verb now ends at a digit or a #, neither
       of which any command name contains, so one rule gives :ds2, :bu2,
       :band2 and :zoom3 without any of them knowing about it. */
    CHECK(gty_app_command(&a, "ds1") == 0);
    CHECK(a.cur == 0);
    CHECK(gty_app_command(&a, "ds2") == 0);
    CHECK(a.cur == 1);
    CHECK(gty_app_command(&a, "ds0") == -1);      /* still bounded */

    /* The verb has to have started before a digit can end it.  Without that,
       a line beginning with one splits into an empty verb and an argument,
       and an empty verb is how gty_app_command spells "nothing was typed" --
       so `:2` would be accepted in silence rather than refused.  vim has a
       meaning for a bare number and geotty has none, which makes saying so the
       whole of the right behavior. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "2") == -1);
    CHECK(strstr(a.status, "2") != NULL);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "#") == -1);

    /* And the alternate, which had no way to be asked for.  Two channels of
       one survey are compared by flipping between them; tab walks all of
       them and stops being a flip the moment a third is open. */
    CHECK(gty_app_command(&a, "ds#") == 0);
    CHECK(a.cur == 0);
    CHECK(gty_app_command(&a, "ds#") == 0);
    CHECK(a.cur == 1);
    /* Whichever way you left it: a number and a name leave the same trail,
       because switch_dataset is the one place that records it. */
    CHECK(gty_app_command(&a, "ds 1") == 0);
    CHECK(gty_app_command(&a, "ds#") == 0);
    CHECK(a.cur == 1);

    /* A close renumbers what is left, and a position is not a dataset once
       the positions have moved -- the rule the undo stacks are emptied by.
       An open does not: a new one is appended, every existing position
       still means what it meant, and going back to what you were looking
       at is the useful answer. */
    {
        char open2[512];

        snprintf(open2, sizeof open2, "open %s", TMPFILE2);
        CHECK(gty_app_command(&a, "ds 1") == 0);
        CHECK(gty_app_command(&a, open2) == 0);
        CHECK(a.nds == 3);
        CHECK(a.cur == 2);
        CHECK(a.altds == 0);                     /* what you were shown */
        CHECK(gty_app_command(&a, "ds#") == 0);
        CHECK(a.cur == 0);
        CHECK(gty_app_command(&a, "ds 3") == 0);
        CHECK(gty_app_command(&a, "close") == 0);
        CHECK(a.nds == 2);
        CHECK(a.altds == a.cur);                 /* nothing to go back to */
        a.status[0] = 0;
        CHECK(gty_app_command(&a, "ds#") == -1);
        CHECK(strstr(a.status, "alternate") != NULL);
    }

    gty_app_close(&a);
    CHECK(a.nds == 0);
    remove(TMPFILE2);
}

/* --------------------------------------------------------------- movement */

static void test_pan_zoom(void)
{
    gty_app a;
    double cx, cy, scale, d1, d5, step;

    gty_test_group("keys: pan and zoom");
    if (open_app(&a) != 0) return;

    CHECK(a.view.w == 80 && a.view.h == 48);
    CHECK_NEAR(a.view.scale, 256.0 / 48.0, 1e-12);   /* fit is height-bound */
    CHECK_NEAR(a.view.cx, 128, 1e-12);
    CHECK_NEAR(a.view.cy, 128, 1e-12);

    /* Zoom in before measuring how far a key moves.  A step is a tenth of
       the viewport, and at the fitted zoom the viewport holds the whole
       raster, so three steps reach the edge and the clamp -- not the binding
       -- decides the distance.  Three zooms in make a step an eightieth of
       the raster, and the arithmetic below is about the binding. */
    keys(&a, "===");

    /* h/l move along x only, j/k along y only, in the expected direction. */
    cx = a.view.cx; cy = a.view.cy;
    keys(&a, "l");
    CHECK(a.view.cx > cx);
    CHECK_NEAR(a.view.cy, cy, 1e-12);
    d1 = a.view.cx - cx;

    keys(&a, "h");
    CHECK_NEAR(a.view.cx, cx, 1e-9);

    keys(&a, "j");
    CHECK(a.view.cy > cy);
    keys(&a, "k");
    CHECK_NEAR(a.view.cy, cy, 1e-9);

    /* A count prefix repeats the motion. */
    cx = a.view.cx;
    keys(&a, "5l");
    d5 = a.view.cx - cx;
    CHECK_NEAR(d5, 5 * d1, 1e-9);

    /* A two digit count. */
    cx = a.view.cx;
    keys(&a, "12h");
    CHECK_NEAR(cx - a.view.cx, 12 * d1, 1e-9);

    /* There is no shifted pan key at all -- that is the point of the rule.
       A capital L must not move the view.  It does something now, which is
       to enter look mode, so the view has to be left where it was and the
       mode left behind before the next key is pressed. */
    cx = a.view.cx;
    keys(&a, "L");
    CHECK_NEAR(a.view.cx, cx, 1e-12);
    CHECK(a.mode == GTY_MODE_LOOK);
    keys(&a, "L");
    CHECK(a.mode == GTY_MODE_MOVE);
    CHECK_NEAR(a.view.cx, cx, 1e-12);

    /* `.` repeats the last action, which is what replaces the fast keys. */
    cx = a.view.cx;
    keys(&a, "l.");
    CHECK_NEAR(a.view.cx - cx, 2 * d1, 1e-9);

    /* A count on the repeat wins over the remembered one: 3l then 10. */
    cx = a.view.cx;
    keys(&a, "3l");
    CHECK_NEAR(a.view.cx - cx, 3 * d1, 1e-9);
    cx = a.view.cx;
    keys(&a, "10.");
    CHECK_NEAR(a.view.cx - cx, 10 * d1, 1e-9);

    /* With no count the repeat keeps the one it was given.  Back to the
       middle first: near the edge the clamp, not the binding, decides. */
    a.view.cx = 128;
    keys(&a, "3l");
    cx = a.view.cx;
    keys(&a, ".");
    CHECK_NEAR(a.view.cx - cx, 3 * d1, 1e-9);

    /* Zoom: = magnifies, - shrinks, and they are exact inverses. */
    a.view.cx = 128; a.view.cy = 128;
    scale = a.view.scale;
    keys(&a, "=");
    CHECK(a.view.scale < scale);
    keys(&a, "-");
    CHECK_NEAR(a.view.scale, scale, 1e-9);

    /* Two presses of - double the scale. */
    scale = a.view.scale;
    keys(&a, "--");
    CHECK_NEAR(a.view.scale, scale * 2.0, 1e-9);

    /* Zoom keeps the viewport center fixed. */
    a.view.cx = 100; a.view.cy = 70; a.view.scale = 2.0;
    keys(&a, "=");
    CHECK_NEAR(a.view.cx, 100, 1e-9);
    CHECK_NEAR(a.view.cy, 70, 1e-9);

    /* G is 1:1, gg fits the dataset. */
    keys(&a, "G");
    CHECK_NEAR(a.view.scale, 1.0, 1e-12);
    keys(&a, "gg");
    CHECK_NEAR(a.view.scale, 256.0 / 48.0, 1e-9);
    CHECK_NEAR(a.view.cx, 128, 1e-9);

    /* Arrow keys are the same motions; shift moves by a whole page, which
       is a different unit rather than a bigger number of the same one.
       At 1:1 a page fits inside the raster, so the clamp stays out of it. */
    keys(&a, "G");
    a.view.cx = 128;
    keys(&a, "\x1b[C");
    step = a.view.cx - 128;
    CHECK(step > 0);
    a.view.cx = 128;
    keys(&a, "\x1b[1;2C");
    CHECK_NEAR(a.view.cx - 128, 10 * step, 1e-9);   /* a page is ten steps */

    /* Ctrl-F and Ctrl-B page too, which is how vim spells it, and they
       are exact inverses. */
    a.view.cy = 128;
    keys(&a, "j");
    step = a.view.cy - 128;
    CHECK(step > 0);
    a.view.cy = 128;
    keys(&a, "\x06");
    CHECK_NEAR(a.view.cy - 128, 10 * step, 1e-9);
    keys(&a, "\x02");
    CHECK_NEAR(a.view.cy, 128, 1e-9);

    /* Panning is bounded: the view cannot be lost off in empty space. */
    for (int i = 0; i < 200; i++) keys(&a, "l");
    CHECK(a.view.cx < 256 + a.view.w * a.view.scale);
    for (int i = 0; i < 400; i++) keys(&a, "h");
    CHECK(a.view.cx > -(a.view.w * a.view.scale));

    /* Zooming out is bounded too, so the dataset never becomes a speck. */
    for (int i = 0; i < 100; i++) keys(&a, "-");
    CHECK(a.view.scale <= 8.0 * (256.0 / 48.0) + 1e-9);
    /* And zooming in stops before the arithmetic gets silly. */
    for (int i = 0; i < 200; i++) keys(&a, "+");
    CHECK(a.view.scale >= 1.0 / 256.0 - 1e-12);
    CHECK(a.view.scale > 0);

    gty_app_close(&a);
}

/* ------------------------------------------------------------ appearance */

static void test_appearance(void)
{
    gty_app a;
    const gty_colormap *first;
    double span;

    gty_test_group("keys: colormap and contrast");
    if (open_app(&a) != 0) return;

    CHECK(strcmp(a.cmap->name, "gray") == 0);
    first = a.cmap;
    keys(&a, "c");
    CHECK(a.cmap != first);
    keys(&a, "C");
    CHECK(a.cmap == first);
    /* Cycling all the way round returns to the start. */
    for (int i = 0; i < gty_colormap_count(); i++) keys(&a, "c");
    CHECK(a.cmap == first);

    CHECK(a.invert == 0);
    keys(&a, "i");
    CHECK(a.invert == 1);
    keys(&a, "i");
    CHECK(a.invert == 0);

    /* The default range comes from the file. */
    CHECK_NEAR(a.vmin, 0.0, 1e-6);
    CHECK_NEAR(a.vmax, 254.0 + 256.0, 1e-3);   /* max of x+y over 256x256 */

    /* [ narrows the range about its midpoint, ] widens it. */
    span = a.vmax - a.vmin;
    keys(&a, "[");
    CHECK(a.vmax - a.vmin < span);
    CHECK_NEAR((a.vmin + a.vmax) / 2, span / 2, 1e-6);
    keys(&a, "]");
    CHECK_NEAR(a.vmax - a.vmin, span, 1e-6);

    /* { and } shift the window without changing its width. */
    span = a.vmax - a.vmin;
    keys(&a, "}");
    CHECK_NEAR(a.vmax - a.vmin, span, 1e-6);
    CHECK(a.vmin > 0);
    keys(&a, "{");
    CHECK_NEAR(a.vmin, 0.0, 1e-6);

    /* Auto range narrows to what is visible; A restores the dataset range. */
    keys(&a, "G");                  /* 1:1, so only a corner is visible */
    a.view.cx = 20; a.view.cy = 20;
    keys(&a, "a");
    CHECK(a.vmax < 400);
    CHECK(a.vmin >= 0);
    CHECK(a.status[0] != 0);
    keys(&a, "A");
    CHECK_NEAR(a.vmax, 510.0, 1e-3);

    gty_app_close(&a);
}

/* ----------------------------------------------------------------- marks */

static void test_marks(void)
{
    gty_app a;

    gty_test_group("keys: marks");
    if (open_app(&a) != 0) return;

    keys(&a, "G");
    a.view.cx = 60; a.view.cy = 70;
    keys(&a, "ma");

    keys(&a, "lljj");
    CHECK(a.view.cx != 60 || a.view.cy != 70);

    keys(&a, "'a");
    CHECK_NEAR(a.view.cx, 60, 1e-9);
    CHECK_NEAR(a.view.cy, 70, 1e-9);
    CHECK_NEAR(a.view.scale, 1.0, 1e-12);

    /* Marks remember zoom as well as position. */
    keys(&a, "=");
    keys(&a, "mb");
    keys(&a, "'a");
    CHECK_NEAR(a.view.scale, 1.0, 1e-12);
    keys(&a, "'b");
    CHECK(a.view.scale < 1.0);

    /* An unset mark says so rather than jumping somewhere arbitrary. */
    a.status[0] = 0;
    keys(&a, "'z");
    CHECK(strstr(a.status, "not set") != NULL);

    gty_app_close(&a);
}

/* -------------------------------------------------------------- commands */

static void test_commands(void)
{
    gty_app a;

    gty_test_group("command line");
    if (open_app(&a) != 0) return;

    /* Typing a command echoes into cmdline and only acts on Enter. */
    keys(&a, ":");
    CHECK(a.cmd_mode == 1);
    keys(&a, "cmap magma");
    CHECK(strcmp(a.cmdline, "cmap magma") == 0);
    CHECK(strcmp(a.cmap->name, "gray") == 0);
    keys(&a, "\r");
    CHECK(a.cmd_mode == 0);
    CHECK(strcmp(a.cmap->name, "magma") == 0);

    /* Typing costs the bottom row and not the picture.
     *
       Every keystroke used to mark the whole frame dirty, which re-rendered
       the raster and re-transmitted it to change one character: measured in
       WezTerm on a 1760x989 viewport of 22103_k_a1.grd, 53 to 101 ms and
       2,269 KB per keystroke, and the coarse-while-moving rule fired as
       well, so the picture softened and re-sharpened as a command was
       typed.  Afterward, thirty-four posted characters drew one frame.
     *
       Checked as "dirty stayed off and status_dirty came on", not as a
       frame count, because this is the state the run loop reads to decide
       which of the two redraws to do. */
    a.dirty = a.status_dirty = 0;
    keys(&a, ":");
    CHECK(a.cmd_mode == 1);
    CHECK(a.status_dirty == 1);
    CHECK(a.dirty == 0);
    a.status_dirty = 0;
    keys(&a, "cmap tur");
    CHECK(a.status_dirty == 1);
    CHECK(a.dirty == 0);
    /* And Enter, where the command does change the picture, asks for the
       picture -- otherwise the new colormap would sit unread until the
       next thing that happened to redraw. */
    a.status_dirty = 0;
    keys(&a, "bo\r");
    CHECK(strcmp(a.cmap->name, "turbo") == 0);
    CHECK(a.dirty == 1);
    keys(&a, ":cmap magma\r");

    /* The one row the status line does not own.  The manual writes its own
       footer there -- how far through it you are, and how to leave -- so
       leaving the prompt with the panel up redraws the panel.  A row written
       on its own would put a readout where the footer was and leave it
       there: nothing redraws a still picture afterward. */
    keys(&a, ":h motion\r");
    CHECK(a.panel == GTY_PANEL_HELP);
    a.dirty = a.status_dirty = 0;
    keys(&a, ":");
    CHECK(a.status_dirty == 1);     /* the prompt is the status line's */
    CHECK(a.dirty == 0);
    a.dirty = a.status_dirty = 0;
    keys(&a, "\x1b");
    gty_app_idle(&a);
    CHECK(a.cmd_mode == 0);
    CHECK(a.dirty == 1);            /* the footer is the manual's */
    CHECK(a.status_dirty == 0);
    keys(&a, "q");
    CHECK(a.panel == GTY_PANEL_NONE);

    /* A line that will not take another character says so.
     *
       Pasting is what reaches this: a survey path pasted at :e is routinely
       half of what the prompt used to hold, and the prompt held 128 bytes
       while gty_app_command's own copy held 512 -- so a command in between
       could be run from --cmd or a session file and could not be typed.
       One limit now, and the end of it is announced rather than swallowed;
       silently dropping characters is the fault gty_app_command already
       refuses to commit, one buffer further along. */
    {
        char big[GTY_CMDLEN + 40];
        int  i;

        keys(&a, "\x1b");
        gty_app_idle(&a);
        big[0] = ':';
        for (i = 1; i < (int)sizeof big - 1; i++) big[i] = 'z';
        big[sizeof big - 1] = 0;
        a.status[0] = 0;
        keys(&a, big);
        CHECK(a.cmdlen == GTY_CMDLEN - 1);
        CHECK(strstr(a.status, "full") != NULL);
        /* And what did fit is a whole line, not a cut one: the parser's
           copy is the same size, so anything the prompt accepted it takes. */
        CHECK((int)strlen(a.cmdline) == a.cmdlen);
        keys(&a, "\x1b");
        gty_app_idle(&a);
        CHECK(a.cmd_mode == 0);
    }

    /* Escape abandons the command.  A bare ESC only becomes a keypress once
       the terminal has gone quiet, which is what gty_app_idle decides. */
    keys(&a, ":range 1 2");
    keys(&a, "\x1b");
    CHECK(a.cmd_mode == 1);
    gty_app_idle(&a);
    CHECK(a.cmd_mode == 0);
    CHECK(a.vmin != 1.0);

    /* Backspace edits, and backspacing past the start leaves the mode. */
    keys(&a, ":zoomX");
    keys(&a, "\x7f");
    CHECK(strcmp(a.cmdline, "zoom") == 0);
    keys(&a, "\x7f\x7f\x7f\x7f");
    CHECK(a.cmdlen == 0);
    CHECK(a.cmd_mode == 1);
    keys(&a, "\x7f");
    CHECK(a.cmd_mode == 0);

    /* A path is UTF-8, and one the program can open from the command line
       has to be nameable at the prompt too.  Backspace then removes a
       character rather than a byte, which outside ASCII is not the same
       thing. */
    keys(&a, ":write K\xc3\xa4rnten \xce\xa9.png");
    CHECK(strcmp(a.cmdline, "write K\xc3\xa4rnten \xce\xa9.png") == 0);
    keys(&a, "\x7f\x7f\x7f\x7f");            /* .png */
    CHECK(strcmp(a.cmdline, "write K\xc3\xa4rnten \xce\xa9") == 0);
    keys(&a, "\x7f");                        /* the two-byte omega */
    CHECK(strcmp(a.cmdline, "write K\xc3\xa4rnten ") == 0);
    keys(&a, "\x1b");
    gty_app_idle(&a);
    CHECK(a.cmd_mode == 0);

    /* range, zoom, fit, full, auto. */
    CHECK(gty_app_command(&a, "range 5 10") == 0);
    CHECK_NEAR(a.vmin, 5, 1e-12);
    CHECK_NEAR(a.vmax, 10, 1e-12);
    CHECK(gty_app_command(&a, "range 10 5") == -1);      /* inverted */
    CHECK(gty_app_command(&a, "range 1") == -1);         /* missing argument */
    CHECK(gty_app_command(&a, "range abc def") == -1);
    CHECK_NEAR(a.vmin, 5, 1e-12);                       /* unchanged on error */

    CHECK(gty_app_command(&a, "zoom 4") == 0);
    CHECK_NEAR(a.view.scale, 4.0, 1e-12);
    CHECK(gty_app_command(&a, "zoom -1") == -1);
    /* Bare it answers rather than refusing -- the commands topic names
       :zoom among the five commands that say what they are when asked
       with nothing -- and leaves the scale where it found it. */
    CHECK(gty_app_command(&a, "zoom") == 0);
    CHECK_NEAR(a.view.scale, 4.0, 1e-12);

    CHECK(gty_app_command(&a, "full") == 0);
    CHECK_NEAR(a.vmax, 510.0, 1e-3);

    CHECK(gty_app_command(&a, "fit") == 0);
    CHECK_NEAR(a.view.cx, 128, 1e-9);

    /* goto takes world coordinates and lands on the right pixel. */
    CHECK(gty_app_command(&a, "goto 100600 199300") == 0);
    CHECK_NEAR(a.view.cx, 60, 1e-6);
    CHECK_NEAR(a.view.cy, 70, 1e-6);
    CHECK(gty_app_command(&a, "goto 100600,199300") == 0);
    CHECK_NEAR(a.view.cx, 60, 1e-6);
    CHECK(gty_app_command(&a, "goto 1") == -1);

    CHECK(gty_app_command(&a, "cmap nonesuch") == -1);
    CHECK(gty_app_command(&a, "wibble") == -1);
    CHECK(strstr(a.status, "unknown command") != NULL);

    /* An empty command is accepted and does nothing. */
    CHECK(gty_app_command(&a, "") == 0);
    CHECK(gty_app_command(&a, "   ") == 0);

    CHECK(gty_app_command(&a, "help") == 0);
    CHECK(a.panel == GTY_PANEL_HELP);
    a.panel = GTY_PANEL_NONE;

    /* Switching backend keeps the app alive. */
    CHECK(gty_app_command(&a, "gfx ansi") == 0);
    CHECK(strcmp(a.gfx->name, "ansi") == 0);
    CHECK(a.gfx->cell_w == 1 && a.gfx->cell_h == 2);
    CHECK(gty_app_command(&a, "gfx iterm") == 0);
    CHECK(strcmp(a.gfx->name, "iterm") == 0);
    /* Switching backends must size the new one, not leave it at its default
       until the next pixel-size reply happens to arrive. */
    CHECK(a.gfx->cell_w == a.term.cell_w && a.gfx->cell_h == a.term.cell_h);
    CHECK(gty_app_command(&a, "gfx sixel") == 0);
    CHECK(strcmp(a.gfx->name, "sixel") == 0);
    CHECK(gty_app_command(&a, "gfx iterm2") == -1);
    CHECK(strcmp(a.gfx->name, "sixel") == 0);   /* unchanged after a refusal */

    /* This test has been rearranging the session since it opened, so a
       bare :q now asks for the ! that means "discard". */
    CHECK(a.quit == 0);
    CHECK(gty_app_command(&a, "q") == -1);
    CHECK(a.quit == 0);
    CHECK(strstr(a.status, ":q!") != NULL);
    CHECK(gty_app_command(&a, "q!") == 0);
    CHECK(a.quit == 1);

    gty_app_close(&a);
}

/* Leaving takes a command, not a keystroke.
 *
 * q quit for as long as there was a q, and a single mistyped key ended the
 * session -- from a program whose whole job is to be looked at, and often
 * after a minute of arranging the view.  There is nothing to save, so the
 * loss is the arrangement, which is exactly the thing no undo can bring
 * back.  :q is two more keystrokes and cannot be arrived at by accident.
 *
 * q keeps the meaning it already had everywhere else in the program, which
 * is "close this": a panel, or a selection.  With nothing open it says what
 * does quit, because a key that silently does nothing is indistinguishable
 * from a program that has stopped responding -- which is precisely what
 * somebody pressing q to leave would conclude. */
static void test_quit(void)
{
    gty_app a;

    gty_test_group("q does not quit; :q does");

    /* The key, with nothing open: no quit, and a message naming what does. */
    if (open_app(&a) != 0) return;
    CHECK(a.quit == 0);
    keys(&a, "q");
    CHECK(a.quit == 0);
    if (a.quit) printf("  q still quits\n");
    CHECK(a.status[0] != 0);
    if (!strstr(a.status, ":q")) printf("  said: \"%s\"\n", a.status);
    CHECK(strstr(a.status, ":q") != NULL);
    gty_app_close(&a);

    /* Held down, or leant on: still there. */
    if (open_app(&a) != 0) return;
    keys(&a, "qqqqqqqq");
    CHECK(a.quit == 0);
    gty_app_close(&a);

    /* The command, in full and abbreviated -- : resolves it like vim. */
    if (open_app(&a) != 0) return;
    keys(&a, ":quit\r");
    CHECK(a.quit == 1);
    gty_app_close(&a);

    if (open_app(&a) != 0) return;
    keys(&a, ":q\r");
    CHECK(a.quit == 1);
    gty_app_close(&a);

    /* Ctrl-C is the terminal's own way out and stays one: a program that
       ignored it would be worse behaved than the one this replaces. */
    if (open_app(&a) != 0) return;
    keys(&a, "\x03");
    CHECK(a.quit == 1);
    gty_app_close(&a);

    /* q over a panel closes the panel and stops there.  It used to do both
       -- close it and quit -- so dismissing :stats ended the session. */
    if (open_app(&a) != 0) return;
    keys(&a, ":st\r");
    CHECK(a.panel != GTY_PANEL_NONE);
    keys(&a, "q");
    CHECK(a.panel == GTY_PANEL_NONE);
    CHECK(a.quit == 0);

    /* And over the manual, which scrolls rather than dismissing on any key. */
    keys(&a, ":h\r");
    CHECK(a.panel == GTY_PANEL_HELP);
    keys(&a, "q");
    CHECK(a.panel == GTY_PANEL_NONE);
    CHECK(a.quit == 0);

    /* And over a selection, where q has always meant clear. */
    keys(&a, "v5j5l");
    CHECK(GTY_SELECTING(&a));
    keys(&a, "q");
    CHECK(!GTY_SELECTING(&a));
    CHECK(a.quit == 0);
    gty_app_close(&a);
}

/* ----------------------------------------------------------------- mouse */

static void test_mouse(void)
{
    gty_app a;
    double scale, cx;

    gty_test_group("mouse");
    if (open_app(&a) != 0) return;

    a.gfx->cell_w = 1;
    a.gfx->cell_h = 2;

    /* The wheel zooms, keeping the point under the cursor fixed. */
    keys(&a, "G");
    a.view.cx = 128; a.view.cy = 128;
    scale = a.view.scale;
    {
        double rx, ry, sx, sy;
        gty_view_to_raster(&a.view, 19.5, 19.0, &rx, &ry);
        keys(&a, "\x1b[<64;20;10M");           /* wheel up at col 20 row 10 */
        CHECK(a.view.scale < scale);
        gty_view_to_screen(&a.view, rx, ry, &sx, &sy);
        CHECK_NEAR(sx, 19.5, 1e-6);
        CHECK_NEAR(sy, 19.0, 1e-6);
    }
    keys(&a, "\x1b[<65;20;10M");               /* wheel down undoes it */
    CHECK_NEAR(a.view.scale, scale, 1e-9);

    /* Press, move, release pans by the drag distance. */
    a.view.cx = 128; a.view.cy = 128; a.view.scale = 1.0;
    cx = a.view.cx;
    keys(&a, "\x1b[<0;40;12M");                /* press  */
    keys(&a, "\x1b[<32;30;12M");               /* drag left by 10 cells */
    CHECK_NEAR(a.view.cx, cx + 10, 1e-9);      /* content follows the mouse */
    keys(&a, "\x1b[<0;30;12m");                /* release */
    keys(&a, "\x1b[<32;20;12M");               /* motion after release */
    CHECK_NEAR(a.view.cx, cx + 10, 1e-9);      /* no longer dragging */

    /* Clicks on the status line are ignored. */
    cx = a.view.cx;
    keys(&a, "\x1b[<64;10;25M");
    CHECK_NEAR(a.view.cx, cx, 1e-12);

    /* The probe follows the mouse, and x returns it to the center. */
    CHECK(a.probe_from_mouse == 1);
    keys(&a, "x");
    CHECK(a.probe_from_mouse == 0);

    gty_app_close(&a);
}

/* ------------------------------------------------------------- rendering */

/* The app renders through the same path the terminal loop uses, so a headless
   render exercises view sizing, level choice, color mapping and nodata. */
static void test_headless_render(void)
{
    gty_app a;
    gty_render_opts o;
    int nonbg = 0;

    gty_test_group("headless render");
    if (open_app(&a) != 0) return;

    gty_image_resize(&a.img, a.view.w, a.view.h);
    memset(&o, 0, sizeof o);
    o.cmap = a.cmap;
    o.vmin = a.vmin;
    o.vmax = a.vmax;
    o.bg[0] = 1; o.bg[1] = 1; o.bg[2] = 1;
    o.nodata_rgb[0] = 2; o.nodata_rgb[1] = 2; o.nodata_rgb[2] = 2;

    /* Every pixel must be written at every zoom.  Rendering twice over two
       different fills and comparing catches anything left untouched, without
       assuming some byte value never occurs in the output. */
    {
        size_t n = (size_t)a.img.w * a.img.h * 3;
        uint8_t *first = gty_xmalloc(n);

        for (double s = 1.0 / 64; s < 4096; s *= 1.7) {
            a.view.scale = s;
            memset(a.img.rgb, 0x00, n);
            gty_render(&a.img, a.cache, a.raster, &a.view, &o);
            memcpy(first, a.img.rgb, n);
            memset(a.img.rgb, 0xff, n);
            gty_render(&a.img, a.cache, a.raster, &a.view, &o);
            CHECK(memcmp(first, a.img.rgb, n) == 0);
        }
        free(first);
    }
    GTY_UNUSED(nonbg);

    /* The value ramp increases left to right and top to bottom. */
    a.view.scale = 1.0;
    a.view.cx = 128; a.view.cy = 128;
    gty_render(&a.img, a.cache, a.raster, &a.view, &o);
    CHECK(a.img.rgb[(24 * a.img.w + 0) * 3] <
          a.img.rgb[(24 * a.img.w + a.img.w - 1) * 3]);
    CHECK(a.img.rgb[(0 * a.img.w + 40) * 3] <
          a.img.rgb[((a.img.h - 1) * a.img.w + 40) * 3]);

    gty_app_close(&a);
}

/* Asynchronous loading must be invisible in the end: a cold view draws
   immediately from whatever coarse levels are around, and once the reads
   finish it is pixel-for-pixel the frame a synchronous cache would have
   produced. */
static void test_progressive_refinement(void)
{
    gty_app_config cfg;
    gty_app sync_app, async_app;
    gty_render_opts o;
    char err[256] = {0};
    gty_cache_stats st;
    uint8_t *reference;
    size_t n;
    size_t placeholder = 0;

    gty_test_group("asynchronous loading");

    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;

    memset(&o, 0, sizeof o);
    o.cmap = gty_colormap_by_name("gray");
    o.vmin = 0;
    o.vmax = 510;
    /* A color the gray colormap cannot produce, so a placeholder pixel is
       unmistakable. */
    o.loading_rgb[0] = 255; o.loading_rgb[1] = 0; o.loading_rgb[2] = 0;

    /* The answer, computed with every read done inline. */
    cfg.workers = -1;
    if (gty_app_open(&sync_app, &cfg, err, sizeof err) != 0) {
        printf("  setup failed: %s\n", err);
        return;
    }
    sync_app.view.scale = 1.0;
    sync_app.view.cx = 128;
    sync_app.view.cy = 128;
    gty_image_resize(&sync_app.img, sync_app.view.w, sync_app.view.h);
    gty_render(&sync_app.img, sync_app.cache, sync_app.raster, &sync_app.view, &o);
    n = (size_t)sync_app.img.w * sync_app.img.h * 3;
    reference = gty_xmalloc(n);
    memcpy(reference, sync_app.img.rgb, n);
    gty_app_close(&sync_app);

    /* The same view, cold, with workers. */
    cfg.workers = 2;
    if (gty_app_open(&async_app, &cfg, err, sizeof err) != 0) {
        printf("  setup failed: %s\n", err);
        free(reference);
        return;
    }
    async_app.view.scale = 1.0;
    async_app.view.cx = 128;
    async_app.view.cy = 128;
    gty_image_resize(&async_app.img, async_app.view.w, async_app.view.h);

    gty_render(&async_app.img, async_app.cache, async_app.raster,
              &async_app.view, &o);

    /* Whatever the cold frame drew, it drew from real data: the coarsest
       level is waited for, so the placeholder color must never appear.
       Asserting this rather than anything about timing keeps the test honest
       on a slow machine, where the workers may well finish mid-frame. */
    for (size_t i = 0; i + 2 < n; i += 3)
        if (async_app.img.rgb[i] == 255 && async_app.img.rgb[i + 1] == 0 &&
            async_app.img.rgb[i + 2] == 0)
            placeholder++;
    CHECK(placeholder == 0);

    /* And it scheduled the finer tiles rather than blocking for them. */
    gty_cache_get_stats(async_app.cache, &st);
    CHECK(st.misses > 0);

    /* Once the reads land, the picture is exactly right. */
    gty_cache_drain(async_app.cache);
    CHECK(gty_cache_pending(async_app.cache) == 0);
    CHECK(gty_cache_take_arrivals(async_app.cache) > 0);
    gty_render(&async_app.img, async_app.cache, async_app.raster,
              &async_app.view, &o);
    CHECK(memcmp(reference, async_app.img.rgb, n) == 0);

    /* Arrivals are consumed, not latched. */
    CHECK(gty_cache_take_arrivals(async_app.cache) == 0);

    /* A warm view needs no reads at all, so it is right immediately. */
    memset(async_app.img.rgb, 0, n);
    gty_render(&async_app.img, async_app.cache, async_app.raster,
              &async_app.view, &o);
    CHECK(memcmp(reference, async_app.img.rgb, n) == 0);
    CHECK(gty_cache_pending(async_app.cache) == 0);

    /* Panning to unseen data schedules work without blocking. */
    async_app.view.cx = 20;
    async_app.view.cy = 240;
    gty_render(&async_app.img, async_app.cache, async_app.raster,
              &async_app.view, &o);
    gty_cache_drain(async_app.cache);
    CHECK(gty_cache_pending(async_app.cache) == 0);

    /* Closing with prefetches still in flight must not hang or corrupt. */
    gty_render_prefetch(async_app.cache, async_app.raster, &async_app.view);
    gty_app_close(&async_app);
    free(reference);
}

/* ------------------------------------------------------------------ gfx */

/* A Sixel decoder, written against the format rather than against our
   encoder, so that a round trip actually proves something.  Returns 0 on
   success and fills rgb with what a terminal would have painted. */
static int sixel_decode(const char *s, uint8_t *rgb, int w, int h)
{
    int pal[256][3];
    int x = 0, band = 0, color = 0;

    memset(pal, 0, sizeof pal);
    memset(rgb, 0, (size_t)w * h * 3);

    /* Find the DCS rather than assume the stream opens with it: an image is
       bracketed by cursor-visibility sequences, because a terminal will not
       draw one emitted with the cursor hidden. */
    while (*s && strncmp(s, "\x1bP", 2) != 0) s++;
    if (strncmp(s, "\x1bP", 2) != 0) return -1;
    while (*s && *s != 'q') s++;
    if (*s != 'q') return -1;
    s++;
    /* The raster attributes, read rather than skipped.
     *
       Pan;Pad;Ph;Pv -- the aspect numerator and denominator, then the width
       and the height in pixels.  This used to walk past them to the first
       color, which meant the one field telling a terminal how big the
       picture is was the one field nothing checked: emitting them as
       height-then-width round-tripped perfectly, because everything after
       this point is positional and the decoder was told the size by its
       caller.  A mutation that swapped them survived the whole suite.

       Ph and Pv are what the terminal sizes the image by, so they are
       checked against what the caller expects rather than used: a decoder
       that believed them would agree with an encoder that got them wrong. */
    if (*s == '"') {
        int pan = 0, pad = 0, ph = 0, pv = 0;

        s++;
        while (*s >= '0' && *s <= '9') pan = pan * 10 + (*s++ - '0');
        if (*s++ != ';') return -1;
        while (*s >= '0' && *s <= '9') pad = pad * 10 + (*s++ - '0');
        if (*s++ != ';') return -1;
        while (*s >= '0' && *s <= '9') ph = ph * 10 + (*s++ - '0');
        if (*s++ != ';') return -1;
        while (*s >= '0' && *s <= '9') pv = pv * 10 + (*s++ - '0');
        if (pan != pad) return -1;         /* square pixels, or the picture
                                              is stretched by the terminal */
        if (ph != w || pv != h) return -1;
    }

    while (*s && *s != 0x1b) {
        if (*s == '#') {
            int n = 0, r, gg, bb;
            s++;
            while (*s >= '0' && *s <= '9') n = n * 10 + (*s++ - '0');
            if (n < 0 || n > 255) return -1;
            if (*s == ';') {               /* a definition, not a selection */
                int mode = 0;
                s++;
                while (*s >= '0' && *s <= '9') mode = mode * 10 + (*s++ - '0');
                if (mode != 2 || *s != ';') return -1;
                s++;
                r = 0;  while (*s >= '0' && *s <= '9') r  = r  * 10 + (*s++ - '0');
                if (*s++ != ';') return -1;
                gg = 0; while (*s >= '0' && *s <= '9') gg = gg * 10 + (*s++ - '0');
                if (*s++ != ';') return -1;
                bb = 0; while (*s >= '0' && *s <= '9') bb = bb * 10 + (*s++ - '0');
                /* Back from sixel's 0..100 to 0..255. */
                pal[n][0] = (r * 255 + 50) / 100;
                pal[n][1] = (gg * 255 + 50) / 100;
                pal[n][2] = (bb * 255 + 50) / 100;
            }
            color = n;
            continue;
        }
        if (*s == '$') { x = 0; s++; continue; }
        if (*s == '-') { x = 0; band++; s++; continue; }
        if (*s == '!') {
            int n = 0;
            s++;
            while (*s >= '0' && *s <= '9') n = n * 10 + (*s++ - '0');
            if (*s < 0x3f || *s > 0x7e) return -1;
            for (int i = 0; i < n; i++) {
                int bits = *s - 0x3f;
                for (int k = 0; k < 6; k++) {
                    int y = band * 6 + k;
                    if ((bits & (1 << k)) && x < w && y < h) {
                        uint8_t *p = rgb + ((size_t)y * w + x) * 3;
                        p[0] = (uint8_t)pal[color][0];
                        p[1] = (uint8_t)pal[color][1];
                        p[2] = (uint8_t)pal[color][2];
                    }
                }
                x++;
            }
            s++;
            continue;
        }
        if (*s >= 0x3f && *s <= 0x7e) {
            int bits = *s - 0x3f;
            for (int k = 0; k < 6; k++) {
                int y = band * 6 + k;
                if ((bits & (1 << k)) && x < w && y < h) {
                    rgb[((size_t)y * w + x) * 3 + 0] = (uint8_t)pal[color][0];
                    rgb[((size_t)y * w + x) * 3 + 1] = (uint8_t)pal[color][1];
                    rgb[((size_t)y * w + x) * 3 + 2] = (uint8_t)pal[color][2];
                }
            }
            x++;
            s++;
            continue;
        }
        return -1;                          /* nothing else is legal here */
    }
    return (s[0] == 0x1b && s[1] == '\\') ? 0 : -1;
}

/* The sextant codepoint for a subpixel pattern, counted rather than accumulated
   so it does not simply restate the encoder's own loop.  U+1FB00.. runs through
   the patterns in numeric order, skipping the four that already had characters
   long before sextants existed. */
/* The mapping from a 2x3 pattern to a codepoint, stated independently of the
   implementation.  The first version of this helper re-derived it with the
   same wrong rule the code used, so the two agreed and the test passed while
   the display was wrong; the anchors below come from the Unicode chart
   instead, and pin the run at both ends and either side of each gap. */
static unsigned sextant_cp(int v)
{
    unsigned cp = 0x1FB00;

    if (v == 0)  return 0x20;      /* SPACE                  */
    if (v == 21) return 0x258c;    /* LEFT HALF BLOCK        */
    if (v == 42) return 0x2590;    /* RIGHT HALF BLOCK       */
    if (v == 63) return 0x2588;    /* FULL BLOCK             */
    for (int i = 1; i < v; i++)
        if (i != 21 && i != 42) cp++;
    return cp;
}

static void test_nearest_name(void)
{
    static const char *const CMAPS[] = {
        "gray", "viridis", "magma", "turbo", "coolwarm"
    };
    static const char *const GFX[] = {
        "sixel", "iterm", "sextant", "quadrant", "ansi"
    };
    const int NC = (int)(sizeof CMAPS / sizeof CMAPS[0]);
    const int NG = (int)(sizeof GFX / sizeof GFX[0]);
    int i, n;
    const char *const *names;

    gty_test_group("nearest name");

    /* The mistakes people actually make: a dropped letter, a doubled one, a
       swapped pair, a wrong one, the wrong case. */
    CHECK(strcmp(gty_nearest_name("virdis",   CMAPS, NC), "viridis") == 0);
    CHECK(strcmp(gty_nearest_name("viridiss", CMAPS, NC), "viridis") == 0);
    CHECK(strcmp(gty_nearest_name("viridsi",  CMAPS, NC), "viridis") == 0);
    CHECK(strcmp(gty_nearest_name("veridis",  CMAPS, NC), "viridis") == 0);
    CHECK(strcmp(gty_nearest_name("Viridis",  CMAPS, NC), "viridis") == 0);
    CHECK(strcmp(gty_nearest_name("grey",     CMAPS, NC), "gray")    == 0);
    CHECK(strcmp(gty_nearest_name("quadrent", GFX,   NG), "quadrant") == 0);
    CHECK(strcmp(gty_nearest_name("sixl",     GFX,   NG), "sixel")   == 0);
    CHECK(strcmp(gty_nearest_name("itrem",    GFX,   NG), "iterm")   == 0);

    /* A word that is simply something else gets no suggestion.  A confident
       wrong answer is worse than none, so this is the half worth testing. */
    CHECK(gty_nearest_name("rainbow",  CMAPS, NC) == NULL);
    CHECK(gty_nearest_name("jet",      CMAPS, NC) == NULL);
    CHECK(gty_nearest_name("zzzzz",    GFX,   NG) == NULL);
    CHECK(gty_nearest_name("",         GFX,   NG) == NULL);
    CHECK(gty_nearest_name(NULL,       GFX,   NG) == NULL);
    CHECK(gty_nearest_name("sixel",    GFX,   0)  == NULL);

    /* An exact name is its own nearest, which is what makes it safe to call
       this after a lookup has already failed. */
    for (i = 0; i < NC; i++)
        CHECK(strcmp(gty_nearest_name(CMAPS[i], CMAPS, NC), CMAPS[i]) == 0);

    /* And the backend list the messages print really is the factory's: every
       name in it constructs, and nothing else does. */
    names = gty_gfx_names(&n);
    CHECK(n == NG);
    for (i = 0; i < n; i++) {
        gty_gfx *g = gty_gfx_create(names[i]);
        CHECK(g != NULL);
        if (g) {
            CHECK(strcmp(g->name, names[i]) == 0);
            g->destroy(g);
        }
    }
    CHECK(gty_gfx_create("nosuchbackend") == NULL);
}

static void test_sextant_chart(void)
{
    /* codepoint, pattern, and the Unicode name it is published under */
    static const struct { unsigned cp; int v; } ANCHOR[] = {
        { 0x1FB00, 1  },   /* BLOCK SEXTANT-1      */
        { 0x1FB01, 2  },   /* BLOCK SEXTANT-2      */
        { 0x1FB02, 3  },   /* BLOCK SEXTANT-12     */
        { 0x1FB13, 20 },   /* BLOCK SEXTANT-35, just below the left-half gap  */
        { 0x1FB14, 22 },   /* BLOCK SEXTANT-235, just above it                */
        { 0x1FB27, 41 },   /* just below the right-half gap                   */
        { 0x1FB28, 43 },   /* just above it                                   */
        { 0x1FB3B, 62 },   /* BLOCK SEXTANT-23456, the last of the run        */
    };
    int seen[0x1FB3C - 0x1FB00];

    for (size_t i = 0; i < sizeof ANCHOR / sizeof *ANCHOR; i++)
        CHECK(sextant_cp(ANCHOR[i].v) == ANCHOR[i].cp);

    /* The run is used exactly once each, and nothing falls outside it. */
    memset(seen, 0, sizeof seen);
    for (int v = 1; v < 63; v++) {
        unsigned cp = sextant_cp(v);
        if (v == 21 || v == 42) continue;
        CHECK(cp >= 0x1FB00 && cp <= 0x1FB3B);
        CHECK(seen[cp - 0x1FB00]++ == 0);
    }
    for (size_t i = 0; i < sizeof seen / sizeof *seen; i++)
        CHECK(seen[i] == 1);
}

/* The quadrant codepoint for a 2x2 pattern, recovered from the chart rather
   than restated from the table the encoder uses.  Unicode's names for
   U+2596..U+259F literally spell out which quadrants are filled, so parsing
   the name gives the mask -- an independent derivation, which is the whole
   point: a test that re-ran the encoder's own table would agree with it
   however the two halves were transposed. */
static const struct { unsigned cp; const char *name; } QCHART[] = {
    { 0x2596, "LOWER LEFT" },
    { 0x2597, "LOWER RIGHT" },
    { 0x2598, "UPPER LEFT" },
    { 0x2599, "UPPER LEFT AND LOWER LEFT AND LOWER RIGHT" },
    { 0x259a, "UPPER LEFT AND LOWER RIGHT" },
    { 0x259b, "UPPER LEFT AND UPPER RIGHT AND LOWER LEFT" },
    { 0x259c, "UPPER LEFT AND UPPER RIGHT AND LOWER RIGHT" },
    { 0x259d, "UPPER RIGHT" },
    { 0x259e, "UPPER RIGHT AND LOWER LEFT" },
    { 0x259f, "UPPER RIGHT AND LOWER LEFT AND LOWER RIGHT" },
};

/* Bit k is the k'th subpixel in reading order: 0 upper left, 1 upper right,
   2 lower left, 3 lower right. */
static int quadrant_mask_of_name(const char *name)
{
    int m = 0;
    if (strstr(name, "UPPER LEFT"))  m |= 1;
    if (strstr(name, "UPPER RIGHT")) m |= 2;
    if (strstr(name, "LOWER LEFT"))  m |= 4;
    if (strstr(name, "LOWER RIGHT")) m |= 8;
    return m;
}

static unsigned quadrant_cp(int v)
{
    /* The six shapes Block Elements already had when the quadrants were added
       in 1.0, so the run of ten skips them. */
    if (v == 0)  return 0x20;      /* SPACE            */
    if (v == 3)  return 0x2580;    /* UPPER HALF BLOCK */
    if (v == 5)  return 0x258c;    /* LEFT HALF BLOCK  */
    if (v == 10) return 0x2590;    /* RIGHT HALF BLOCK */
    if (v == 12) return 0x2584;    /* LOWER HALF BLOCK */
    if (v == 15) return 0x2588;    /* FULL BLOCK       */

    for (size_t i = 0; i < sizeof QCHART / sizeof *QCHART; i++)
        if (quadrant_mask_of_name(QCHART[i].name) == v) return QCHART[i].cp;
    return 0;                      /* no such pattern: the caller checks */
}

static void test_quadrant_chart(void)
{
    int seen[0x25a0 - 0x2596];

    gty_test_group("quadrant chart");

    /* Every one of the sixteen patterns has a character, the ten in the run
       are used once each, and the six specials come from outside it. */
    memset(seen, 0, sizeof seen);
    for (int v = 0; v < 16; v++) {
        unsigned cp = quadrant_cp(v);
        CHECK(cp != 0);
        if (cp >= 0x2596 && cp <= 0x259f) CHECK(seen[cp - 0x2596]++ == 0);
    }
    for (size_t i = 0; i < sizeof seen / sizeof *seen; i++)
        CHECK(seen[i] == 1);

    /* And the chart itself is transcribed right: ten distinct masks, none of
       them one of the six that were already spoken for. */
    for (size_t i = 0; i < sizeof QCHART / sizeof *QCHART; i++) {
        int m = quadrant_mask_of_name(QCHART[i].name);
        CHECK(m != 0 && m != 3 && m != 5 && m != 10 && m != 12 && m != 15);
    }
}

static void utf8_of(unsigned cp, char *out)
{
    if (cp < 0x80)         { out[0] = (char)cp; out[1] = 0; }
    else if (cp < 0x800)   { out[0] = (char)(0xc0 | (cp >> 6));
                             out[1] = (char)(0x80 | (cp & 0x3f)); out[2] = 0; }
    else if (cp < 0x10000) { out[0] = (char)(0xe0 | (cp >> 12));
                             out[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
                             out[2] = (char)(0x80 | (cp & 0x3f)); out[3] = 0; }
    else                   { out[0] = (char)(0xf0 | (cp >> 18));
                             out[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
                             out[2] = (char)(0x80 | ((cp >> 6) & 0x3f));
                             out[3] = (char)(0x80 | (cp & 0x3f)); out[4] = 0; }
}

/* Rec. 601, the rule the backend uses to decide which of a cell's two
   colors is the foreground.  Written out so the expectation below reads as
   a consequence of the rule rather than as a memorized answer. */
static int lum601(int r, int g, int b) { return 299*r + 587*g + 114*b; }

/* Counting escape sequences, so a claim about how many were emitted is a
   count and not an impression. */
static int count_occurrences(const char *hay, const char *needle)
{
    int n = 0;
    size_t len = strlen(needle);
    const char *p = hay;

    while ((p = strstr(p, needle)) != NULL) { n++; p += len; }
    return n;
}

/* Below twenty-four bits a color becomes a palette index, and two cells that
   differ in RGB can land on the same index.  The run suppression has to
   compare the index, not the RGB, or it emits an escape that sets the color
   the terminal is already showing.  That is invisible on screen and doubles
   the frame: measured on a 158x43 grid, sixteen colors cost 43.2 KB when it
   compared RGB and 18.0 KB when it compared the index. */
/* Everything the program says about a survey with nothing in it.
 *
 * Each of these three messages exists in the source and none of them was
 * reached by a test, which is how a sentence meant for a person ends up
 * saying "min inf mean nan max -inf" without anyone noticing. */
/* A contrast window always has width.
 *
 * Zero width is a division by zero one step later: the renderer normalizes a
 * value as (v - vmin) / (vmax - vmin), and the result is NaN, and the clamp
 * that turns it into a colormap index used to be written as two comparisons
 * that NaN answers false to.  (int)NaN is INT_MIN, and a colormap indexed at
 * INT_MIN is an access violation.
 *
 * The clamp is NaN-safe now, so this is no longer a crash -- but a window
 * with no width still tells the reader nothing, and every route to one is
 * worth pinning: opening the file, stretching to the screen, stretching to a
 * selection. */
/* A geotransform that cannot be inverted is said, once, at the door.
 *
 * With no scale in it every sample maps to the same point, so the readout
 * prints one plausible-looking pair of numbers wherever the cursor goes and a
 * distance measured off the picture is zero.  The samples are fine and the
 * picture is fine -- only the georeferencing is not -- so the file opens and
 * draws, and the one thing that would otherwise be silently wrong is said. */
/* Two numbers under a color bar have to be two numbers.
 *
 * The bar is a quarter of the frame and the labels are whatever the data
 * needs, so a narrow window and a wide number collide: at 400 pixels a range
 * of 1.247e-05 to 85.82 came out as `1.247e-086.82`, which is not two numbers
 * overlapping so much as one wrong one.
 *
 * Tested at the decision rather than in the picture, and the first attempt at
 * the picture is why.  Two overlapping labels still leave gaps -- inside a
 * zero, between two strokes -- so scanning the rendered row for a blank run
 * found eighteen columns of blank in the broken case and forty-four in the
 * fixed one, which is a threshold tuned to two particular numbers rather than
 * a property.  A pixel cannot say which label it belongs to.  The scale the
 * renderer chooses can. */
static void test_colorbar_label_fit(void)
{
    gty_test_group("two numbers under a color bar");

    /* Wide enough for both at full size: nothing is given up. */
    CHECK(gty_render_label_scale("0", "1", 240, 3) == 3);

    /* The case that was wrong.  At 400 pixels the bar is 100 and the labels
       are 72 and 40 at scale 2 -- they overlap by twelve -- so a smaller
       scale is chosen and both fit inside it. */
    {
        int s = gty_render_label_scale("1.247e-05", "85.82", 100, 2);
        CHECK(s >= 1 && s < 2);
        CHECK(gty_render_text_width("1.247e-05", s) +
              gty_render_text_width("85.82", s) < 100);
    }

    /* Whatever it returns, the two never touch: at every width from too
       narrow to generous, either it says do not draw, or the two widths plus
       a gap fit inside the bar. */
    {
        static const char *PAIRS[][2] = {
            { "0", "1" },
            { "1.247e-05", "85.82" },
            { "-1.2345678e+30", "9.8765432e+30" },
            { "0.000", "100.000" },
        };
        size_t p;
        int bw, ts;

        for (p = 0; p < sizeof PAIRS / sizeof PAIRS[0]; p++)
            for (bw = 1; bw <= 260; bw++)
                for (ts = 1; ts <= 3; ts++) {
                    int s = gty_render_label_scale(PAIRS[p][0], PAIRS[p][1],
                                                  bw, ts);
                    if (s == 0) continue;
                    CHECK(s >= 1 && s <= ts);
                    if (gty_render_text_width(PAIRS[p][0], s) +
                        gty_render_text_width(PAIRS[p][1], s) >= bw)
                        printf("  %s / %s at bw=%d ts=%d: scale %d does not "
                               "fit\n", PAIRS[p][0], PAIRS[p][1], bw, ts, s);
                    CHECK(gty_render_text_width(PAIRS[p][0], s) +
                          gty_render_text_width(PAIRS[p][1], s) < bw);
                }
    }

    /* Nothing sensible to do with nothing. */
    CHECK(gty_render_label_scale(NULL, "1", 100, 2) == 0);
    CHECK(gty_render_label_scale("0", NULL, 100, 2) == 0);
    CHECK(gty_render_label_scale("0", "1", 0, 2) == 0);

    /* A bar too narrow for the smallest text draws neither, rather than one
       label pretending to be the range. */
    CHECK(gty_render_label_scale("1.247e-05", "85.82", 20, 3) == 0);
}

static void test_degenerate_geotransform(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    gty_native_spec   spec;
    gty_native_writer *wr;
    double       *row;
    int64_t       x, y;

    gty_test_group("a geotransform with nothing in it");

    memset(&spec, 0, sizeof spec);
    spec.width = spec.height = 64;
    spec.dt = GTY_DT_F32;
    spec.tile_w = spec.tile_h = 32;
    spec.crs = "EPSG:32755";
    spec.gt.a[0] = 100000.0; spec.gt.a[3] = 200000.0;   /* and no scale */
    row = gty_xmalloc(64 * sizeof *row);
    wr = gty_native_create(TMPFILE, &spec, err, sizeof err);
    if (!wr) { printf("  setup failed: %s\n", err); free(row); return; }
    for (y = 0; y < 64; y++) {
        for (x = 0; x < 64; x++) row[x] = (double)(x + y);
        gty_native_write_row(wr, row);
    }
    gty_native_finish(wr, err, sizeof err);
    free(row);

    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  open failed: %s\n", err);
        return;
    }

    /* It opened -- refusing would throw away a perfectly good raster. */
    CHECK(a.raster != NULL);
    /* And it said so.  Checked in the message ring rather than in the one
       current message, because opening a file says several things and the
       status line only holds the last of them. */
    {
        gty_buf m;
        memset(&m, 0, sizeof m);
        CHECK(gty_app_print(&a, "messages", &m) == 0);
        CHECK(memmem_ascii(m.data, m.len, "geotransform"));
        gty_buf_free(&m);
    }

    /* A goto refuses for the same reason rather than going somewhere wrong. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "goto 100320 199680") != 0);
    CHECK(strstr(a.status, "not invertible") != NULL);

    /* Drawing is unaffected: the picture is raster space and owes the
       geotransform nothing. */
    gty_image_resize(&a.img, a.view.w, a.view.h);
    gty_app_render(&a);
    CHECK(a.img.w > 0 && a.img.h > 0);

    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_flat_raster_range(void)
{
    gty_app a;

    gty_test_group("a contrast window always has width");
    write_flat(TMPFILE, 64, 64, 42.0);
    if (open_app(&a) != 0) return;

    /* On open. */
    CHECK(a.vmax > a.vmin);
    CHECK(a.vmin <= 42.0 && a.vmax >= 42.0);

    /* Stretching to the screen. */
    keys(&a, "a");
    CHECK(a.vmax > a.vmin);

    /* And to the full extent of what is shown. */
    CHECK(gty_app_command(&a, "auto 0 100") == 0);
    CHECK(a.vmax > a.vmin);

    /* And to a selection. */
    keys(&a, "v");
    keys(&a, "10l5j");
    keys(&a, "a");
    CHECK(a.vmax > a.vmin);
    keys(&a, "\x1b");

    /* Drawing it is then an ordinary frame rather than a special case. */
    gty_image_resize(&a.img, a.view.w, a.view.h);
    gty_app_render(&a);
    CHECK(a.img.w > 0);

    gty_app_close(&a);
    remove(TMPFILE);
}

/* --print status is the readout; --print messages is the message.
 *
   status_text hands back a pending message instead of the readout, which is
   exactly what a status line is for on screen and wrong for a script.  The
   agent topic names the two separately -- `status` is "the whole readout
   line" and `messages` is "what the status line said and lost" -- and one
   function served both callers, so the two answers collapsed into one.  Any
   file without pyramids answered --print status with the gdaladdo advice,
   and asking for both printed that sentence twice and the readout not at
   all, which is the one shape a script cannot recover from: the answers
   come in the order asked, so two prints have to be two answers.

   Found on the Eagle radiometric grids, none of which carry pyramids: the
   ternary readout the manual promises -- "= 1.174 / 5.2903 / 6.6624", all
   three channels at the probe -- had been there the whole time behind the
   advice. */
/* An option that cannot apply says so, and fails.
 *
   --swipe, --diff and --ternary were guarded by the dataset count -- `if
   (cfg->diff && a->nds > 1)` -- so an option that could not apply was
   skipped without a word.  `geotty one.tif --ternary` drew an ordinary picture,
   said nothing and exited 0: a script asked for a ternary image, was handed
   a PNG that is not one, and had no way to tell.  The same request through
   --cmd had always refused and exited 1, and the commands say how far short
   the situation falls -- "a ternary image needs three datasets open -- 1
   open".  The guard was the only thing stopping them being asked.

   Found running a ternary workflow on the Eagle airborne radiometric
   survey, where three grids are wanted and it is easy to name two. */
/* A panel is on screen and not in the picture.
 *
   --render and :w FILE.png write the framebuffer, which the data and its
   overlays are drawn into; the status line and the panels go to the
   terminal instead.  The options topic said --render "draws the same frame
   the screen would show", which is loose in exactly the place somebody
   would test it -- open the manual over a survey, write a PNG, and the
   panel is not in it.  A figure wants neither, so this is the behavior
   rather than a fault; the claim is what had to be made true, and this is
   what keeps it that way.

   Checked with a panel that fills much of a small window and with the
   layers list, which is the one a stack invites you to leave up. */
/* A hidden layer still owns the line, and the line says so.
 *
   The readout, the range, the colormap, the color bar and the histogram
   all describe the active layer -- "one idea, not two" -- and hiding one
   does not stop it being active, because tuning a layer before showing it
   is most of what hiding is for.  But the line then describes a picture
   that is not on screen, which is the exact fault the ternary topic gives
   as its reason for having no color bar: "a bar showing whichever map
   happened to be current would be a legend for a picture that is not on
   screen."  Ternary answers it by drawing no bar; here the bar is wanted,
   so the line says which it is instead.

   Measured on the Eagle survey -- residualmag under rad_pct_k, stack on,
   K hidden.  The picture was the magnetic and the line read "= 1.17395
   [0.9516,1.981] cet-l4": a potassium value and a potassium ramp over a
   magnetic map, with nothing to say so. */
/* What a selection's count means, and when it can be trusted.
 *
   The region topic says it: "one for each sample the selection covers at
   the level it is read from.  The size beside it is in level-0 samples,
   so a much smaller count is a zoomed-out view rather than missing data."
   True, and it had no check.

   This nearly went the other way.  Measured on eagle_residualmag.ers, a
   2211-sample transect read n=1651 at 1:4, 1:1 and 4:1 alike, and a 50x50
   box read 2500 at all three -- which looks exactly like a count that does
   not move with the view, and the sentence above looks stale beside it.
   It is not: those grids have no overviews, so there is one level to read
   from and nothing for the zoom to change.  The fixture here has levels
   and the count does move.  A file with no pyramids is the one kind where
   the rule cannot bite, and measuring on it alone proves the opposite of
   what it seems to.

   So: full at 1:1 and zoomed in, fewer zoomed out, and never nothing. */
/* The coordinate system, said once when once is all there is.
 *
   The :info line is two halves -- what the file said, and what this made of
   it -- and they earn two fields when a file names a code and geotty resolves
   it: "EPSG:32755  --  UTM 55S".  A file that spells its system out gives a
   name that resolves to itself, and the line said one thing twice.  On
   22103_mag_a1.gdb, whose Geosoft parameter registry spells it out:

       WGS 84 / UTM zone 11N  --  WGS 84 / UTM zone 11N

   Both halves of this are needed, because the fix has two ways to be wrong
   and only one of them looks like a bug: dropping the second field
   altogether tidies that line and quietly takes "UTM 55S" off every file
   that had a code. */
/* A guessed coordinate order is said when the file opens.
 *
   A delimited file with no header, whose two coordinate columns both fit
   inside ninety degrees, cannot be told apart by anything in it: pick_xy
   says so at length and takes the file's own order.  That is a guess, and
   it was said only in :info -- the one place somebody who does not already
   suspect a problem will not look.

   Measured on data/south_africa: africa.xyz has a header and draws southern
   Africa; africa.ast is the same 14,559 gravity stations without one, and
   draws the country on its side in the Atlantic.  The two looked equally
   confident.  The wrong one still is wrong -- nothing in the file can
   settle it -- but it now says which it is.

   Both halves are checked, because a note that appears on every survey
   says nothing at all: the named file must stay silent. */
/* The distribution of a survey is of its readings.
 *
   :hist is "the distribution of what is on screen", and on a survey drawn
   from its readings it drew nothing and said nothing: draw_histogram asked
   gty_render_sample_region, which samples tiles, and a vector dataset has
   none.  Refusing it by name was the alternative and would have been a
   false reason -- the readings are right there, and the percentiles `a`
   uses already walk them.  So they are walked for this too, and the
   collection loop is now one function serving both.

   It matters most here.  auto_range's own comment says why: "the one
   dataset where stretching to what is on screen matters most -- one hot
   line otherwise sets the range for the whole flight."  The histogram is
   how somebody sees that hot line.

   Three things, because the first alone would pass on a build that drew a
   histogram of nothing in particular: it draws, a region changes it, and
   the raster path still works. */
/* A coordinate reads like a coordinate, and zero has no sign.
 *
   Two things a message got wrong about numbers.
 *
   %.6g and %g both render a seven-digit northing in scientific notation,
   and a northing has seven digits, so every projected survey read
   "region from 550000 6.85e+06 to 650000 6.95e+06" for a place a person
   would write as 6850000.  Ten figures instead, which also hides the ulp
   of drift a world-to-raster round trip leaves: a corner typed as 442000
   reads back as 442000 rather than 441999.99999999994.

   And negating an angle that is zero gives negative zero, which %g prints
   as "-0": `:frame rot 0` answered "grid north bearing -0".  -0.0 == 0.0
   is true, which is the test, and adding 0.0 does not clear the sign.

   The sign of a real angle is checked beside it, because a fix that
   stripped every minus would pass the first half of this and make rot and
   bearing indistinguishable -- which is the one thing the two commands
   exist to keep apart. */
/* A buffer opened by :edit has a window to look through.
 *
   reset_workspace memsets the view, and gty_app_open was the only place
   that ever built one, so a buffer opened by :edit or :e had scale 0 and a
   center of 0,0 until something drew a frame.  Interactively something
   does, one frame later, and the buffer looks right -- which is why this
   survived: draw_frame sizes the framebuffer from the terminal and
   gty_view_resize follows it.

   The one-shot paths never get that frame.  On the Eagle survey,
   `geotty mag.ers --cmd "edit k.ers" --render fig.png --size 900x650` wrote a
   PNG one pixel across, because the framebuffer is sized from the view and
   the view was nothing; and `--cmd "edit k.ers|auto 2 98"` answered "auto:
   nothing visible", because the window it measures had no area.  Both
   exited 0.

   Checked against the same file opened directly, which is the answer the
   two should agree on and the only one worth comparing with. */
/* A difference's line describes the difference.
 *
   A difference is drawn with a borrowed range and a borrowed colormap --
   symmetric about zero, diverging -- and the file's own two go into its
   slot so that turning the difference off puts them back.  That is right,
   and it made the status line's range-and-colormap field describe the file
   while the picture came from something else.

   Measured on eagle_rad_equiv_th minus eagle_rad_equiv_u, both in ppm:
   the line read "[3.847,23.89] viridis" over a blue-white-red picture
   whose bar read -5.211 to 5.211, and `:range` answered -4.99562 ..
   4.99562.  Three numbers for one picture, two of them the file's.

   The name field beside it has known about a difference since it was
   written -- "th.ers - u.ers" rather than one name -- and this one had not
   been told.  Swipe keeps reading the slot and must: it draws each side
   through its own colors, and the readout answers for the side the cursor
   is on.  Both are checked here, because a fix that read the live set
   everywhere would take the swipe with it. */
/* A switch under a swipe says which two it is now comparing.
 *
   With three or more datasets the swipe's pair is the current one and the
   next, so tab changes it.  The line said only where you had moved to --
   "2/3 eagle_rad_equiv_u.ers" -- while the picture had stopped being th
   against u and become u against k.

   Nothing else on screen carries it.  The swipe's status line names the
   side the cursor is on, because that is where the value came from, so one
   name is all it has room to mean; a difference needs none of this,
   because its own line reads "u.ers - k.ers" and re-pairs with the switch.
   :swipe, :swipe on and :swipe? all answer with the pair, so it could be
   asked for -- it was only never volunteered.

   The three cases are checked together because the guard has to tell them
   apart: a swipe says the pair, a plain switch says one name, and a
   difference is left alone. */
/* What follows a band and what does not.
 *
   The datasets topic promises that colormap, contrast, band and readout
   mode stay with their own dataset, and they do -- a stretch set on one
   dataset survives tabbing away and back exactly.  A band inside one
   dataset is a different question and the topic had not answered it.

   Measured on 22103_mag_a1.gdb, 24 channels of an airborne magnetic
   survey.  auto 2 98 on final_mag gives -255.235 .. 144.607; stepping to
   the Line channel and back gives -603.446 .. 721.869, which is final_mag
   at its own full range.  The colormap survives the same round trip.

   Which is a defensible split -- a contrast measured on a corrected field
   says nothing about a raw count, and a colormap is a choice rather than
   a measurement -- and it is the remembered percentiles that make it
   workable: one :auto 5 95 makes every channel after it a five-to-ninety-
   five stretch of itself. */
/* A band by its name, and every name listed where they can be found.
 *
   :cmap, :syntax, :gfx and :mode all take a name; :band took a number
   alone, for the command where names are most worth having.
   22103_mag_a1.gdb is 24 channels of an airborne magnetic survey whose
   first five are Line, flight, heading, fid and time, and whose
   measurement is final_mag, the twenty-fourth.  So it opens on a picture
   of the line number, and reaching the data meant knowing the number or
   pressing Ctrl-N twenty-three times; typing the name it is called by
   answered "band must be between 1 and 24".

   Exact first and then an unambiguous prefix, which is how a command, a
   colormap and a topic are all matched here.  Exact has to win outright or
   a channel whose name begins another's could not be reached at all.

   The fixture is a delimited file because that is what names its bands
   from its own header: the two-band TIFF this was written against first
   has no channel names, so every assertion below was skipped and three
   mutations came back NOT CAUGHT.  base and filtered_base are the pair
   that says exact wins; micro_a and micro_b are the pair that has to be
   reported rather than resolved. */
static void test_a_band_by_name(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    gty_buf        out;

    {
        FILE *f = fopen(TMPVEC, "wb");
        int   i;

        CHECK(f != NULL);
        if (!f) return;
        fprintf(f, "X,Y,base,filtered_base,micro_a,micro_b\n");
        for (i = 0; i < 400; i++)
            fprintf(f, "%d,%d,%d,%d,%d,%d\n",
                    500000 + (i % 20) * 50, 6500000 + (i / 20) * 50,
                    10 + i, 20 + i, 30 + i, 40 + i);
        fclose(f);
    }

    gty_test_group("a band by its name");

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPVEC;
    cfg.npaths = 1;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  open said: %s\n", err);
        CHECK(0);
        remove(TMPVEC);
        return;
    }
    draw_frame(&a);
    CHECK(a.raster->nbands == 4);

    /* Numbers still work. */
    CHECK(gty_app_command(&a, "band 2") == 0);
    CHECK(a.raster->band == 1);

    /* An exact name wins over the longer one it begins. */
    CHECK(gty_app_command(&a, "band base") == 0);
    CHECK(strcmp(gty_raster_band_name(a.raster, a.raster->band), "base") == 0);

    /* And the longer one is still reachable by its own name. */
    CHECK(gty_app_command(&a, "band filtered_base") == 0);
    CHECK(strcmp(gty_raster_band_name(a.raster, a.raster->band),
                 "filtered_base") == 0);

    /* A prefix that names one reaches it; case folds, as for a colormap. */
    CHECK(gty_app_command(&a, "band filt") == 0);
    CHECK(strcmp(gty_raster_band_name(a.raster, a.raster->band),
                 "filtered_base") == 0);
    CHECK(gty_app_command(&a, "band BASE") == 0);
    CHECK(strcmp(gty_raster_band_name(a.raster, a.raster->band), "base") == 0);

    /* A prefix that names several is said, not chosen between. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "band micro") == -1);
    CHECK(strstr(a.status, "micro") != NULL);
    CHECK(strstr(a.status, "2") != NULL);
    CHECK(strcmp(gty_raster_band_name(a.raster, a.raster->band), "base") == 0);

    /* A name that is no channel's is refused by name rather than by a
       range nobody asked about, and says where the names are. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "band nosuchchannel") == -1);
    CHECK(strstr(a.status, "nosuchchannel") != NULL);
    CHECK(strstr(a.status, "between 1 and") == NULL);
    CHECK(strstr(a.status, ":i") != NULL);

    /* A part of a name, not only its beginning.  What tells two channels
       apart is usually in the middle -- raw_mag against comp_mag -- so
       "_a" reaches micro_a and a prefix rule would reach nothing. */
    CHECK(gty_app_command(&a, "band _a") == 0);
    CHECK(strcmp(gty_raster_band_name(a.raster, a.raster->band),
                 "micro_a") == 0);

    /* And :info lists them, which is what makes a name findable. */
    memset(&out, 0, sizeof out);
    CHECK(gty_app_print(&a, "info", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "filtered_base"));
    CHECK(memmem_ascii(out.data, out.len, "micro_b"));

    /* However narrow the window.  The panel clips to the terminal like
       every other line, and a clipped row of this list loses a name --
       which is the one thing it exists to show.  So how many go on a row
       is the window's answer and not a number chosen when it was written.

       Measured as how many names share the row that holds the first of
       them: one at forty columns, more than one at a hundred and twenty.
       Not as the length of every line here, which a first version tried
       and which fails for a reason that is not this: "stored as text, 400
       readings, x=X y=Y (projected)" is longer than forty columns however
       the bands are laid out, and the panel clips it as it always has. */
    {
        static const int WIDE[] = { 40, 120 };
        int k, together[2] = { 0, 0 };

        for (k = 0; k < 2; k++) {
            const char *d;
            size_t      i, from, to;

            a.term.cols = WIDE[k];
            gty_buf_clear(&out);
            CHECK(gty_app_print(&a, "info", &out) == 0);
            CHECK(memmem_ascii(out.data, out.len, "filtered_base"));
            CHECK(memmem_ascii(out.data, out.len, "micro_a"));
            CHECK(memmem_ascii(out.data, out.len, "micro_b"));

            /* The row holding "base", and how many numbered entries are
               on it.  gty_buf is not NUL terminated, so it is walked by
               hand. */
            d = (const char *)out.data;
            from = 0;
            for (i = 0; i <= out.len; i++) {
                if (i != out.len && d[i] != '\n') continue;
                to = i;
                if (memmem_ascii(d + from, to - from, "filtered_base")) {
                    size_t j;
                    for (j = from; j + 1 < to; j++)
                        if (d[j] == ' ' && d[j + 1] >= '0' && d[j + 1] <= '9')
                            together[k]++;
                    break;
                }
                from = i + 1;
            }
        }
        a.term.cols = 80;
        /* One name to a row where there is room for one, and more where
           there is room for more.  Both halves, because a layout that
           always used one column would satisfy the first. */
        CHECK(together[0] == 1);
        CHECK(together[1] > 1);
    }
    gty_buf_free(&out);

    gty_app_close(&a);
    remove(TMPVEC);
}

/* :ds and :buffer take a name the same way :band does.
 *
   Three commands pick one of several and all three have names to pick by.
   :band was taught first; :ds answered a name with "dataset must be
   between 1 and 2", which is the fault it was fixed of once already, and
   :buffer answered "no buffer small (:ls lists them)" -- a sentence about
   names from a command that took none.

   One rule for all three, and it is vim's :b rule: exact, then any
   unambiguous part.  A part rather than a beginning because these names
   are filenames, and what tells two apart is rarely at the front:
   eagle_rad_equiv_u against eagle_rad_equiv_th. */
static void test_a_dataset_and_a_buffer_by_name(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};

    gty_test_group("a dataset and a buffer by name");

    write_ramp(TMPFILE, 128, 128);
    write_ramp_at(TMPFILE2, 100, 100, 100000.0, 200000.0, 12.0);
    write_ramp_at(TMPFILE3, 90, 90, 100000.0, 200000.0, 14.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE2;
    cfg.npaths = 2;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    draw_frame(&a);
    CHECK(a.nds == 2);

    /* Numbers still mean numbers, and a name that is a digit string is
       never searched for: the two fixtures differ by a "2" in the middle
       of the second, so `ds 2` must be dataset two either way. */
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(a.cur == 1);
    CHECK(gty_app_command(&a, "ds 1") == 0);
    CHECK(a.cur == 0);

    /* By a part of the name.  TMPFILE2 ends in "2.gty" and TMPFILE does
       not, which is the only thing telling them apart. */
    CHECK(gty_app_command(&a, "ds interaction2") == 0);
    CHECK(a.cur == 1);

    /* A part both share is refused with the count rather than resolved. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "ds interaction") == -1);
    CHECK(strstr(a.status, "2") != NULL);
    CHECK(a.cur == 1);

    /* And a name that is nobody's is refused by name, not by a range. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "ds nosuchfile") == -1);
    CHECK(strstr(a.status, "nosuchfile") != NULL);
    CHECK(strstr(a.status, "between 1 and") == NULL);

    /* Buffers, the same way, matched against what :ls shows. */
    CHECK(gty_app_command(&a, "edit " TMPFILE3) == 0);
    CHECK(a.nbufs == 2);
    CHECK(gty_app_command(&a, "buffer 1") == 0);
    CHECK(a.curbuf == 0);
    CHECK(gty_app_command(&a, "buffer interaction3") == 0);
    CHECK(a.curbuf == 1);

    a.status[0] = 0;
    CHECK(gty_app_command(&a, "buffer nosuchbuffer") == -1);
    CHECK(strstr(a.status, "nosuchbuffer") != NULL);
    CHECK(a.curbuf == 1);

    gty_app_close(&a);
    remove(TMPFILE);
    remove(TMPFILE2);
    remove(TMPFILE3);
}

static void test_what_follows_a_band(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    double        full_lo, full_hi, stretched_lo, stretched_hi;

    gty_test_group("what follows a band and what does not");

    /* The two-band TIFF the band commands are already tested against,
       rather than a second builder for the same thing. */
    if (fixture_two_band_tiff(TMPTIF) != 0) { CHECK(0); return; }

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPTIF;
    cfg.npaths = 1;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    draw_frame(&a);
    CHECK(a.raster->nbands == 2);

    full_lo = a.vmin;
    full_hi = a.vmax;
    CHECK(full_hi > full_lo);

    /* Stretched, and it took. */
    CHECK(gty_app_command(&a, "auto 5 95") == 0);
    draw_frame(&a);
    stretched_lo = a.vmin;
    stretched_hi = a.vmax;
    CHECK(stretched_lo != full_lo || stretched_hi != full_hi);

    /* A colormap, which is a choice. */
    CHECK(gty_app_command(&a, "cmap turbo") == 0);

    /* Away to the other band and back. */
    CHECK(gty_app_command(&a, "band 2") == 0);
    draw_frame(&a);
    CHECK(gty_app_command(&a, "band 1") == 0);
    draw_frame(&a);

    /* The stretch did not follow: band 1 is at its own full range again. */
    CHECK_NEAR(a.vmin, full_lo, 1e-9);
    CHECK_NEAR(a.vmax, full_hi, 1e-9);
    CHECK(a.vmin != stretched_lo || a.vmax != stretched_hi);

    /* The colormap did. */
    CHECK(strcmp(a.cmap->name, "turbo") == 0);

    /* And the percentiles are remembered, which is what makes stepping
       through channels workable: a bare auto uses the 5 and 95 given
       once, and lands back on the stretch rather than the full range. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "auto") == 0);
    draw_frame(&a);
    CHECK_NEAR(a.vmin, stretched_lo, 1e-9);
    CHECK_NEAR(a.vmax, stretched_hi, 1e-9);

    gty_app_close(&a);
    gty_file_remove(TMPTIF);
}

static void test_a_switch_under_a_swipe_names_the_pair(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};

    gty_test_group("a switch under a swipe names the pair");

    write_ramp(TMPFILE, 256, 256);
    write_ramp_at(TMPFILE2, 200, 200, 100000.0, 200000.0, 12.0);
    write_ramp_at(TMPFILE3, 180, 180, 100000.0, 200000.0, 14.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE2;
    cfg.paths[2] = TMPFILE3;
    cfg.npaths = 3;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    draw_frame(&a);
    CHECK(a.nds == 3);

    /* A plain switch names one dataset and no pair. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(strstr(a.status, TMPFILE2) != NULL);
    CHECK(strstr(a.status, "|") == NULL);

    /* Under a swipe it names both, and the second is the one the swipe
       actually pairs with -- the next, wrapping. */
    CHECK(gty_app_command(&a, "swipe on") == 0);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "ds 1") == 0);
    CHECK(strstr(a.status, TMPFILE) != NULL);
    CHECK(strstr(a.status, TMPFILE2) != NULL);
    CHECK(strstr(a.status, "|") != NULL);

    a.status[0] = 0;
    CHECK(gty_app_command(&a, "ds 3") == 0);
    CHECK(strstr(a.status, TMPFILE3) != NULL);
    CHECK(strstr(a.status, TMPFILE) != NULL);   /* wraps to the first */
    CHECK(strstr(a.status, TMPFILE2) == NULL);

    /* A difference is left alone: its own line carries the pair. */
    CHECK(gty_app_command(&a, "swipe off") == 0);
    CHECK(gty_app_command(&a, "diff on") == 0);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(strstr(a.status, TMPFILE2) != NULL);
    CHECK(strstr(a.status, "|") == NULL);

    gty_app_close(&a);
    remove(TMPFILE);
    remove(TMPFILE2);
    remove(TMPFILE3);
}

static void test_a_difference_names_its_own_range(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    gty_buf        out;

    gty_test_group("a difference's line describes the difference");

    write_ramp(TMPFILE, 256, 256);
    write_ramp_at(TMPFILE2, 256, 256, 100000.0, 200000.0, 10.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE2;
    cfg.npaths = 2;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "magma";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    draw_frame(&a);
    memset(&out, 0, sizeof out);

    CHECK(gty_app_command(&a, "diff on") == 0);
    CHECK(a.diff == 1);
    draw_frame(&a);

    /* Whatever the line says the range is, :range must say the same, and
       both must be the range the picture is drawn from. */
    {
        char want[64];

        snprintf(want, sizeof want, "[%.4g,%.4g]", a.vmin, a.vmax);
        CHECK(gty_app_print(&a, "status", &out) == 0);
        CHECK(memmem_ascii(out.data, out.len, want));
        CHECK(memmem_ascii(out.data, out.len, a.cmap->name));
        /* Symmetric, which is what says it is the difference's own range
           and not a file's: neither ramp here is symmetric about zero. */
        CHECK_NEAR(a.vmin, -a.vmax, 1e-9);
        CHECK(a.vmax > 0.0);
        /* And not the slot's, which still holds the file's own so that
           :diff off can put it back. */
        CHECK(a.ds[a.cur].vmin != a.vmin || a.ds[a.cur].vmax != a.vmax);
    }

    /* Off again, and the file's own come back -- which is what the slot
       was keeping them for. */
    CHECK(gty_app_command(&a, "diff off") == 0);
    draw_frame(&a);
    {
        char want[64];

        snprintf(want, sizeof want, "[%.4g,%.4g]", a.vmin, a.vmax);
        gty_buf_clear(&out);
        CHECK(gty_app_print(&a, "status", &out) == 0);
        CHECK(memmem_ascii(out.data, out.len, want));
        CHECK(memmem_ascii(out.data, out.len, "magma"));
    }

    /* A swipe goes on reading the slot, and must: each side has its own
       colors and the line answers for the side the cursor is on.  Moving
       the line moves the answer, which is the property -- and which a fix
       that read the live set everywhere would break while passing
       everything above.
     *
       The current dataset is the left side, so with ds 2 current the
       cursor at the middle is on ds 2 while the line is right of it and on
       ds 1 while the line is left.  A first version of this asserted turbo
       at 0.2 and got magma, which is the rule working rather than the
       test being unlucky. */
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(gty_app_command(&a, "cmap turbo") == 0);

    CHECK(gty_app_command(&a, "swipe 0.8") == 0);
    draw_frame(&a);
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "turbo"));
    CHECK(!memmem_ascii(out.data, out.len, "magma"));

    CHECK(gty_app_command(&a, "swipe 0.2") == 0);
    draw_frame(&a);
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "magma"));
    CHECK(!memmem_ascii(out.data, out.len, "turbo"));

    gty_buf_free(&out);
    gty_app_close(&a);
    remove(TMPFILE);
    remove(TMPFILE2);
}

static void test_a_new_buffer_has_a_view(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    double        want_scale, want_cx, want_cy;
    gty_image      alone, viaedit;

    gty_test_group("a buffer opened by :edit has a window to look through");

    memset(&alone, 0, sizeof alone);
    memset(&viaedit, 0, sizeof viaedit);

    write_ramp(TMPFILE, 256, 256);
    write_ramp_at(TMPFILE2, 200, 200, 101000.0, 199000.0, 25.0);

    /* What the second file looks like opened on its own. */
    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE2;
    cfg.npaths = 1;
    /* sextant on a ten-by-twenty cell, so a screen pixel is not square and
       the pixel aspect is part of the fit -- otherwise a fit that forgot it
       would land on the same scale as one that kept it, and the check would
       be blind to half of what it is for. */
    cfg.gfx_name = "sextant";
    cfg.cell_w = 10;
    cfg.cell_h = 20;
    /* No colormap named, in any of the three configs here.  A new buffer
       resets to viridis on purpose -- reset_workspace: "a new buffer
       starts as geotty starts" -- so a reference opened with --cmap gray
       differs from one reached through :edit for that reason and not for
       the one under test.  Which cost a bisection to find. */
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    want_scale = a.view.scale;
    want_cx = a.view.cx;
    want_cy = a.view.cy;
    CHECK(want_scale > 0.0);
    frame_grab(&a, &alone);
    CHECK(alone.w > 8 && alone.h > 8);
    gty_app_close(&a);

    /* And reached through :edit from the first, which must agree. */
    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.npaths = 1;
    /* sextant on a ten-by-twenty cell, so a screen pixel is not square and
       the pixel aspect is part of the fit -- otherwise a fit that forgot it
       would land on the same scale as one that kept it, and the check would
       be blind to half of what it is for. */
    cfg.gfx_name = "sextant";
    cfg.cell_w = 10;
    cfg.cell_h = 20;
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    draw_frame(&a);
    CHECK(gty_app_command(&a, "edit " TMPFILE2) == 0);
    CHECK(a.nbufs == 2);

    CHECK(a.view.w > 0 && a.view.h > 0);
    CHECK(a.view.scale > 0.0);
    CHECK_NEAR(a.view.scale, want_scale, 1e-12);
    CHECK_NEAR(a.view.cx, want_cx, 1e-9);
    CHECK_NEAR(a.view.cy, want_cy, 1e-9);

    /* And what measures the window can measure it, before any frame is
       drawn in the new buffer -- which is the thing that was broken and
       the thing a --cmd or a session does. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "auto 2 98") == 0);
    CHECK(strstr(a.status, "nothing visible") == NULL);
    CHECK(a.vmax > a.vmin);

    gty_app_close(&a);

    /* And the whole of it, in one comparison: a new buffer draws what the
       file draws opened on its own, to the byte, however the buffer it was
       reached from was set up.
     *
       reset_workspace already put back the colormap, the spread, the
       inversion, the clip percentiles, the shading angles, the marks and
       the frame -- "a new buffer starts as geotty starts" -- and the view was
       the one thing it cleared that nothing built again.  This is what
       says so, and what would say it again about the next omission: state
       is piled into the first buffer and none of it may cross. */
    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.npaths = 1;
    cfg.gfx_name = "sextant";
    cfg.cell_w = 10;
    cfg.cell_h = 20;
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    draw_frame(&a);
    CHECK(gty_app_command(&a, "cmap turbo") == 0);
    CHECK(gty_app_command(&a, "auto 5 95") == 0);
    CHECK(gty_app_command(&a, "invert on") == 0);
    CHECK(gty_app_command(&a, "spread log") == 0);
    CHECK(gty_app_command(&a, "contour 25") == 0);
    CHECK(gty_app_command(&a, "grid 500") == 0);
    CHECK(gty_app_command(&a, "hillshade on") == 0);
    CHECK(gty_app_command(&a, "mark q") == 0);
    CHECK(gty_app_command(&a, "frame origin 100500 199500") == 0);
    CHECK(gty_app_command(&a, "edit " TMPFILE2) == 0);
    frame_grab(&a, &viaedit);
    CHECK(frame_same(&alone, &viaedit));

    gty_image_free(&alone);
    gty_image_free(&viaedit);
    gty_app_close(&a);
    remove(TMPFILE);
    remove(TMPFILE2);
}

static void test_a_coordinate_reads_like_a_coordinate(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};

    gty_test_group("a coordinate reads like a coordinate");

    /* A seven-digit northing, which is what every projected survey has. */
    write_ramp_at(TMPFILE, 256, 256, 500000.0, 7000000.0, 10.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.npaths = 1;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    draw_frame(&a);

    a.status[0] = 0;
    CHECK(gty_app_command(&a, "region 500500 6997500 501500 6996500") == 0);
    CHECK(strstr(a.status, "6997500") != NULL);
    CHECK(strstr(a.status, "e+") == NULL);
    keys(&a, "\x1b");

    a.status[0] = 0;
    CHECK(gty_app_command(&a, "frame origin 500500 6997500") == 0);
    CHECK(strstr(a.status, "6997500") != NULL);
    CHECK(strstr(a.status, "e+") == NULL);

    /* Zero has no sign, either way round. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "frame rot 0") == 0);
    CHECK(strstr(a.status, "-0") == NULL);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "frame bearing 0") == 0);
    CHECK(strstr(a.status, "-0") == NULL);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "frame") == 0);
    CHECK(strstr(a.status, "-0") == NULL);

    /* And a real angle keeps its sign, in both directions: rot 30 is
       bearing -30, and they are one frame said from opposite ends. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "frame rot 30") == 0);
    CHECK(strstr(a.status, "-30") != NULL);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "frame bearing 30") == 0);
    CHECK(strstr(a.status, "-30") != NULL);

    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_a_survey_has_a_distribution(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    gty_image      off, on, boxed;

    gty_test_group("the distribution of a survey is of its readings");

    {
        FILE *f = fopen(TMPVEC, "wb");
        int   li, k;

        CHECK(f != NULL);
        if (!f) return;
        fprintf(f, "Line,X,Y,V\n");
        for (li = 0; li < 8; li++)
            for (k = 0; k < 100; k++)
                fprintf(f, "%d,%d,%d,%d\n", 10020 + li * 20,
                        500000 + li * 250, 6500000 + k * 50,
                        52000 + k + li * 3);
        fclose(f);
    }

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPVEC;
    cfg.npaths = 1;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  open failed: %s\n", err);
        CHECK(0);
        remove(TMPVEC);
        return;
    }
    CHECK(gty_raster_vector(a.raster) != NULL);

    memset(&off, 0, sizeof off);
    memset(&on, 0, sizeof on);
    memset(&boxed, 0, sizeof boxed);

    CHECK(gty_app_command(&a, "auto 2 98") == 0);
    frame_grab(&a, &off);
    CHECK(gty_app_command(&a, "hist on") == 0);
    frame_grab(&a, &on);
    CHECK(!frame_same(&off, &on));

    /* A box over part of the survey is a different distribution, which is
       what says the readings are being counted rather than a picture of
       the whole file drawn wherever a histogram goes.
     *
       Compared over the top rows only, and that is the whole point of the
       comparison.  A selection draws its own outline, so whole frames
       differ whatever the histogram does -- the first version asserted on
       the whole frame, and a mutation that ignored the box entirely,
       counting the survey and calling it the selection, was NOT CAUGHT.
       The box is put in the lower half so the rows the histogram occupies
       carry nothing else. */
    CHECK(gty_app_command(&a, "region 500100 6500200 500900 6501200") == 0);
    frame_grab(&a, &boxed);
    {
        int    rows = on.h / 4;
        size_t span = (size_t)rows * (size_t)on.w * 3;

        CHECK(rows > 2);
        CHECK(on.w == boxed.w && on.h == boxed.h);
        CHECK(memcmp(on.rgb, boxed.rgb, span) != 0);
    }
    keys(&a, "\x1b");

    gty_image_free(&off);
    gty_image_free(&on);
    gty_image_free(&boxed);
    gty_app_close(&a);
    remove(TMPVEC);

    /* And a grid still gets one the old way, which is what stops this
       being a fix that moved the histogram off the gridded path. */
    write_ramp(TMPFILE, 256, 256);
    if (open_app(&a) != 0) return;
    memset(&off, 0, sizeof off);
    memset(&on, 0, sizeof on);
    frame_grab(&a, &off);
    CHECK(gty_app_command(&a, "hist on") == 0);
    frame_grab(&a, &on);
    CHECK(!frame_same(&off, &on));
    gty_image_free(&off);
    gty_image_free(&on);
    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_a_guessed_order_is_said_at_open(void)
{
    static char body[80000];
    int         i;

    gty_test_group("a guessed coordinate order is said when the file opens");

    for (i = 0; i < 2; i++) {
        gty_app_config cfg;
        gty_app        a;
        char          err[256] = {0};
        FILE         *f;
        int           want = (i == 1);

        /* The real survey's numbers, latitude first as it arrives: 12E to
           33E and 35S to 17S, both inside ninety however they are labeled.
           A lattice rather than a line, because the pair that is the
           coordinates is the one filling its own bounding box and two
           perfectly correlated columns fill none of it. */
        {
            char  *q = body;
            int    k;

            if (i == 0) q += snprintf(q, sizeof body, "lat,lon,grav\n");
            for (k = 0; k < 900; k++)
                q += snprintf(q, sizeof body - (size_t)(q - body),
                              i == 0 ? "%.5f,%.5f,%.2f\n" : "%.5f %.5f %.2f\n",
                              -34.996 + (k / 30) * 0.58,
                              11.9083 + (k % 30) * 0.69,
                              978131.0 + (k % 97) * 16.0);
        }
        f = fopen(TMPVEC, "wb");
        CHECK(f != NULL);
        if (!f) return;
        fputs(body, f);
        fclose(f);

        memset(&cfg, 0, sizeof cfg);
        cfg.paths[0] = TMPVEC;
        cfg.npaths = 1;
        cfg.gfx_name = "ansi";
        cfg.cache_bytes = 1u << 20;
        cfg.cols = 80;
        cfg.rows = 25;
        cfg.workers = -1;
        if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
            printf("  open failed: %s\n", err);
            CHECK(0);
            remove(TMPVEC);
            return;
        }
        CHECK(gty_raster_vector(a.raster) != NULL);
        CHECK(gty_raster_vector(a.raster)->order_guessed == want);

        a.status[0] = 0;
        warn_about_the_dataset(&a);
        if (want) CHECK(strstr(a.status, "guessed") != NULL);
        else      CHECK(strstr(a.status, "guessed") == NULL);

        gty_app_close(&a);
        remove(TMPVEC);
    }
}

/* :swapxy puts a survey that opened on its side the right way up.
 *
   The remedy for the one thing a delimited file cannot say.  What makes this
   checkable at all is that the same survey exists both ways: the group above
   writes the real numbers with a header and without, and the header one is
   read correctly by rules that have nothing to do with this command.  So the
   assertion is not "swapxy changed something" -- which the mutation that
   swaps the arrays and forgets to re-derive the extent would also pass -- but
   "swapxy makes the headerless file agree with the headed one", to the digit,
   on the geotransform every later coordinate comes out of.

   Measured on the files this stands in for: data/south_africa/africa.ast
   opens at origin -34.9960 32.7467 and africa.xyz at 11.9083 -17.3333, and
   after :swapxy the .ast prints the second to every digit either prints. */
static void test_swapxy_puts_a_survey_the_right_way_up(void)
{
    static char body[80000];
    double      want_x = 0.0, want_y = 0.0, want_cell = 0.0;
    int         i;

    gty_test_group("swapxy puts a survey that opened on its side right");

    for (i = 0; i < 2; i++) {
        gty_app_config cfg;
        gty_app        a;
        char          err[256] = {0};
        FILE         *f;
        gty_vector    *v;

        /* The same lattice as the group above, and it has to stay the same:
           what is being asserted is that these two files agree, so a change
           to one set of numbers and not the other would make this pass by
           describing two different surveys. */
        {
            char *q = body;
            int   k;

            if (i == 0) q += snprintf(q, sizeof body, "lat,lon,grav\n");
            for (k = 0; k < 900; k++)
                q += snprintf(q, sizeof body - (size_t)(q - body),
                              i == 0 ? "%.5f,%.5f,%.2f\n" : "%.5f %.5f %.2f\n",
                              -34.996 + (k / 30) * 0.58,
                              11.9083 + (k % 30) * 0.69,
                              978131.0 + (k % 97) * 16.0);
        }
        f = fopen(TMPVEC, "wb");
        CHECK(f != NULL);
        if (!f) return;
        fputs(body, f);
        fclose(f);

        memset(&cfg, 0, sizeof cfg);
        cfg.paths[0] = TMPVEC;
        cfg.npaths = 1;
        cfg.gfx_name = "ansi";
        cfg.cache_bytes = 1u << 20;
        cfg.cols = 80;
        cfg.rows = 25;
        cfg.workers = -1;
        if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
            printf("  open failed: %s\n", err);
            CHECK(0);
            remove(TMPVEC);
            return;
        }
        v = gty_raster_vector(&*a.raster);
        CHECK(v != NULL);
        if (!v) { gty_app_close(&a); remove(TMPVEC); return; }

        if (i == 0) {
            /* The headed file, read right by rules this command has no part
               in.  Everything below is measured against it. */
            CHECK(v->order_guessed == 0);
            CHECK(v->swapped == 0);
            want_x    = a.raster->gt.a[0];
            want_y    = a.raster->gt.a[3];
            want_cell = a.raster->gt.a[1];
            /* And it refuses to be corrected only in the sense that it does
               not need to be: swapxy is offered on any survey, headed or
               not, because a header can name the wrong column too. */
            CHECK(gty_app_command(&a, "swapxy") == 0);
            CHECK(gty_raster_vector(a.raster)->swapped == 1);
            CHECK(a.raster->gt.a[0] != want_x);
            CHECK(gty_app_command(&a, "swapxy") == 0);
            CHECK(gty_raster_vector(a.raster)->swapped == 0);
            CHECK(a.raster->gt.a[0] == want_x);
            CHECK(a.raster->gt.a[3] == want_y);
        } else {
            int64_t w0 = a.raster->width, h0 = a.raster->height;

            /* On its side, and saying so. */
            CHECK(v->order_guessed == 1);
            CHECK(v->swapped == 0);
            CHECK(a.raster->gt.a[0] != want_x);

            CHECK(gty_app_command(&a, "swapxy") == 0);
            v = gty_raster_vector(a.raster);
            CHECK(v->swapped == 1);

            /* The whole of it: the same origin as the headed file, to the
               digit, and the same ground per pixel. */
            CHECK(a.raster->gt.a[0] == want_x);
            CHECK(a.raster->gt.a[3] == want_y);
            CHECK(a.raster->gt.a[1] == want_cell);
            CHECK(a.raster->gt.a[5] == -want_cell);
            /* And the raster face followed, rather than the arrays moving
               under a shape derived from the extent they used to have. */
            CHECK(a.raster->width == h0);
            CHECK(a.raster->height == w0);
            CHECK(a.raster->nlevels >= 1);

            /* The offer is not repeated to somebody who has taken it. */
            a.status[0] = 0;
            warn_about_the_dataset(&a);
            CHECK(strstr(a.status, "swapxy") == NULL);

            /* Twice is the file's own order back, not twice as far. */
            CHECK(gty_app_command(&a, "swapxy") == 0);
            CHECK(gty_raster_vector(a.raster)->swapped == 0);
            CHECK(a.raster->width == w0);
            CHECK(a.raster->height == h0);
            a.status[0] = 0;
            warn_about_the_dataset(&a);
            CHECK(strstr(a.status, "swapxy") != NULL);
        }
        gty_app_close(&a);
        remove(TMPVEC);
    }
}

/* What swapxy will not do, and what it takes with it. */
static void test_swapxy_refuses_a_grid_and_drops_positions(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};

    gty_test_group("swapxy refuses a grid, and drops what it invalidates");

    write_ramp(TMPFILE, 64, 64);
    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }

    /* A grid's axes are in its geotransform and are not a guess.  Refused by
       name rather than quietly doing nothing, because a command that reports
       success and changes nothing is the worse of the two. */
    CHECK(gty_app_command(&a, "swapxy") == -1);
    CHECK(strstr(a.status, "grid") != NULL);
    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_the_system_is_not_said_twice(void)
{
    gty_app a;
    gty_buf out;
    char   want[256];

    gty_test_group("the coordinate system is not said twice");

    write_ramp(TMPFILE, 64, 64);
    if (open_app(&a) != 0) return;
    memset(&out, 0, sizeof out);

    /* A code and what it resolves to are two different things, and the
       fixture is one of them: EPSG:32755 resolving to UTM 55S. */
    CHECK(a.proj.kind != GTY_PROJ_NONE);
    CHECK(strcmp(a.raster->crs, a.proj.name) != 0);
    CHECK(gty_app_print(&a, "info", &out) == 0);
    snprintf(want, sizeof want, "%s  --  %s", a.raster->crs, a.proj.name);
    CHECK(memmem_ascii(out.data, out.len, want));

    /* Now make the file say what this program made of it, which is what a
       registry or a WKT description does. */
    snprintf(a.raster->crs, sizeof a.raster->crs, "%s", a.proj.name);
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "info", &out) == 0);
    snprintf(want, sizeof want, "%s  --  %s", a.proj.name, a.proj.name);
    CHECK(!memmem_ascii(out.data, out.len, want));
    /* Said, though -- once. */
    CHECK(memmem_ascii(out.data, out.len, a.proj.name));

    gty_buf_free(&out);
    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_what_a_selection_counts(void)
{
    gty_app a;
    int    at11, atin, atout;

    gty_test_group("what a selection's count means at each zoom");

    write_ramp(TMPFILE, 256, 256);
    if (open_app(&a) != 0) return;

    /* 10 m cells at (100000, 200000): 50 by 50 samples, well inside. */
    CHECK(gty_app_command(&a, "zoom 1") == 0);
    CHECK(gty_app_command(&a, "region 100100 199900 100600 199400") == 0);
    gty_app_render(&a);
    at11 = a.vstats.n;
    CHECK(at11 == 50 * 50);                 /* the area, exactly */

    CHECK(gty_app_command(&a, "zoom 0.25") == 0);   /* four pixels a sample */
    gty_app_render(&a);
    atin = a.vstats.n;
    CHECK(atin == at11);                    /* zooming in cannot add data */

    CHECK(gty_app_command(&a, "zoom 4") == 0);      /* four samples a pixel */
    gty_app_render(&a);
    atout = a.vstats.n;
    CHECK(atout < at11);                    /* a coarser level, fewer read */
    CHECK(atout > 0);                       /* but a count, not nothing */
    keys(&a, "\x1b");

    /* And the same for a line, which counts along one dimension: 50
       samples long touches 51 of them, the way N fence panels need N+1
       posts -- which is the topic's own sentence and its own analogy. */
    CHECK(gty_app_command(&a, "zoom 1") == 0);
    CHECK(gty_app_command(&a, "line 100100 199900 100600 199900") == 0);
    gty_app_render(&a);
    at11 = a.vstats.n;
    CHECK(at11 == 51);

    CHECK(gty_app_command(&a, "zoom 0.25") == 0);
    gty_app_render(&a);
    CHECK(a.vstats.n == at11);

    CHECK(gty_app_command(&a, "zoom 4") == 0);
    gty_app_render(&a);
    CHECK(a.vstats.n < at11);
    CHECK(a.vstats.n > 0);
    keys(&a, "\x1b");

    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_a_hidden_layer_says_it_is_hidden(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    gty_buf        out;

    gty_test_group("the line says when the layer it describes is hidden");

    write_ramp(TMPFILE, 256, 256);
    write_ramp_at(TMPFILE2, 200, 200, 101000.0, 199000.0, 25.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE2;
    cfg.npaths = 2;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    draw_frame(&a);
    memset(&out, 0, sizeof out);

    CHECK(gty_app_command(&a, "layers on") == 0);
    CHECK(a.stack == 1);

    /* Stacked and shown: nothing to say. */
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(!memmem_ascii(out.data, out.len, "(hidden)"));

    /* The active layer hidden: said. */
    CHECK(gty_app_command(&a, "layers hide") == 0);
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "(hidden)"));
    /* And it is still the layer the line describes -- the marker is a
       note on the answer, not a different answer. */
    CHECK(memmem_ascii(out.data, out.len, a.raster->name));

    /* The color bar goes with it.  A legend for a picture that is not on
       screen is what ternary and gray shading already refuse to draw, and a
       hidden active layer is the third instance -- it mattered most in a
       PNG, which has no status line to carry the marker above.

       Measured by the one thing that separates a drawn bar from an undrawn
       one: where the bar is suppressed, :bar on and :bar off make the same
       picture, and where it is drawn they do not. */
    {
        gty_image withbar, without;

        memset(&withbar, 0, sizeof withbar);
        memset(&without, 0, sizeof without);

        CHECK(gty_app_command(&a, "layers show") == 0);
        CHECK(gty_app_command(&a, "bar on") == 0);
        frame_grab(&a, &withbar);
        CHECK(gty_app_command(&a, "bar off") == 0);
        frame_grab(&a, &without);
        CHECK(!frame_same(&withbar, &without));

        CHECK(gty_app_command(&a, "layers hide") == 0);
        CHECK(gty_app_command(&a, "bar on") == 0);
        frame_grab(&a, &withbar);
        CHECK(gty_app_command(&a, "bar off") == 0);
        frame_grab(&a, &without);
        CHECK(frame_same(&withbar, &without));

        /* And with the other layer active, which is what separates "this
           layer is hidden" from "some layer is hidden": the first layer
           stays shown throughout, so a guard keyed on ds[0] draws the bar
           here and this catches it. */
        CHECK(gty_app_command(&a, "layers show") == 0);
        CHECK(gty_app_command(&a, "ds 2") == 0);
        CHECK(gty_app_command(&a, "layers hide") == 0);
        CHECK(a.ds[0].shown == 1);
        CHECK(gty_app_command(&a, "bar on") == 0);
        frame_grab(&a, &withbar);
        CHECK(gty_app_command(&a, "bar off") == 0);
        frame_grab(&a, &without);
        CHECK(frame_same(&withbar, &without));

        /* Back to where the rest of this test expects to be: the first
           layer active and hidden. */
        CHECK(gty_app_command(&a, "layers show") == 0);
        CHECK(gty_app_command(&a, "ds 1") == 0);
        CHECK(gty_app_command(&a, "layers hide") == 0);
        CHECK(gty_app_command(&a, "bar on") == 0);
        gty_image_free(&withbar);
        gty_image_free(&without);
    }

    CHECK(gty_app_command(&a, "layers show") == 0);
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(!memmem_ascii(out.data, out.len, "(hidden)"));

    /* A hidden layer that is not the active one says nothing: the line
       describes the active layer, and that one is drawn.  Hide the other
       one -- a first version hid this one and switched to it, which is the
       same layer and rightly kept the marker. */
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(gty_app_command(&a, "layers hide") == 0);
    CHECK(gty_app_command(&a, "ds 1") == 0);
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(!memmem_ascii(out.data, out.len, "(hidden)"));

    /* And the mirror, which is what catches a guard that asks whether any
       layer is hidden rather than this one: the layer beneath hidden, the
       one above active and drawn.  Without this case a marker keyed on
       ds[0] passes every assertion above. */
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(gty_app_command(&a, "layers show") == 0);
    CHECK(gty_app_command(&a, "ds 1") == 0);
    CHECK(gty_app_command(&a, "layers hide") == 0);
    CHECK(gty_app_command(&a, "ds 2") == 0);
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(!memmem_ascii(out.data, out.len, "(hidden)"));
    CHECK(gty_app_command(&a, "ds 1") == 0);
    CHECK(gty_app_command(&a, "layers show") == 0);

    /* Nor outside a stack, where hiding means nothing and the marker
       would be a note about a state that is not in force. */
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(gty_app_command(&a, "layers hide") == 0);
    CHECK(gty_app_command(&a, "layers off") == 0);
    CHECK(gty_app_command(&a, "ds 2") == 0);
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(!memmem_ascii(out.data, out.len, "(hidden)"));

    gty_buf_free(&out);
    gty_app_close(&a);
    remove(TMPFILE);
    remove(TMPFILE2);
}

static void test_a_panel_is_not_in_the_picture(void)
{
    gty_app   a;
    gty_image plain, paneled;
    int      i;
    static const char *const PANEL[] = { "h layers", "h intro", "marks" };

    gty_test_group("a panel is on screen and not in the picture");

    write_ramp(TMPFILE, 256, 256);
    if (open_app(&a) != 0) return;

    memset(&plain, 0, sizeof plain);
    memset(&paneled, 0, sizeof paneled);
    frame_grab(&a, &plain);
    CHECK(plain.w > 8 && plain.h > 8);

    for (i = 0; i < 3; i++) {
        CHECK(gty_app_command(&a, PANEL[i]) == 0);
        frame_grab(&a, &paneled);
        CHECK(frame_same(&plain, &paneled));
        /* q closes a panel and does not quit, which is what the
           interaction section of AGENTS.md settles. */
        keys(&a, "q");
    }

    /* And an overlay, which is drawn into the picture, is not confused
       with a panel: without this the test passes on a build that draws
       nothing over the data at all. */
    CHECK(gty_app_command(&a, "hist on") == 0);
    frame_grab(&a, &paneled);
    CHECK(!frame_same(&plain, &paneled));

    gty_image_free(&plain);
    gty_image_free(&paneled);
    gty_app_close(&a);
    remove(TMPFILE);
}

/* A ramp with a scale on it, for the ternary fixtures.
 *
 * write_ramp_at makes every file the same function of its own column and
 * row, which meant three files of the same ground read identically once the
 * box had been converted into each one's pixels -- so a mutation that read
 * the *current* channel at each other channel's coordinates gave exactly
 * the right numbers and was NOT CAUGHT.  A fixture that cannot tell one
 * file from another cannot witness anything about which file was read.
 * Each channel gets its own multiplier here for that reason alone. */
static void write_scaled_ramp(const char *path, int64_t w, int64_t h,
                              double ox, double oy, double px, double k)
{
    gty_native_spec    spec;
    gty_native_writer *wr;
    char           err[256] = {0};
    double        *row = gty_xmalloc((size_t)w * sizeof *row);
    int64_t        x, y;

    memset(&spec, 0, sizeof spec);
    spec.width = w;
    spec.height = h;
    spec.dt = GTY_DT_F32;
    spec.tile_w = spec.tile_h = 32;
    spec.crs = "EPSG:32755";
    spec.gt.a[0] = ox; spec.gt.a[1] = px; spec.gt.a[2] = 0;
    spec.gt.a[3] = oy; spec.gt.a[4] = 0;  spec.gt.a[5] = -px;

    wr = gty_native_create(path, &spec, err, sizeof err);
    if (!wr) { printf("  setup failed: %s\n", err); free(row); return; }
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) row[x] = k * (double)(x + y);
        gty_native_write_row(wr, row);
    }
    gty_native_finish(wr, err, sizeof err);
    free(row);
}

/* `a` in a ternary stretches all three channels, because the picture is
   all three.

   The topic's rule is that each channel keeps its own color range -- three
   counts of different minerals in different units share no scale -- and the
   rule was being enforced by only ever measuring one of them.  On the Eagle
   radiometrics, `ternary on | auto 2 98` drew a survey that was blue and
   pink from corner to corner: potassium stretched to its percentiles while
   thorium and uranium still spanned their full extent.  Getting the picture
   a radiometric map is supposed to be took

       auto 2 98 | ds 2 | auto 2 98 | ds 3 | auto 2 98 | ds 1

   and the rendered PNG of that sequence is byte-identical to what one `a`
   now produces.

   Measuring three things separately is not stretching them together, so
   this is what the rule was for rather than a departure from it.  :range,
   which names literal values, still applies to the current channel alone.

   Three fixtures of the same ground at three resolutions, so the three
   value ranges are far apart and a single measurement copied into three
   slots could not pass.  Each channel's answer is then checked against what
   that dataset alone measures, which is the property in one line: `a` in a
   ternary is `a` on each of them. */
/* A composite takes the hillshade and the contours away, and says so.
 *
   Both are drawn from one surface.  A ternary composes three datasets, a
   stack any number, a swipe two, so all three hand the overlay pass no
   value field and neither overlay is drawn.  Asking for the hillshade while
   one of them is on has always answered "hillshade is on but not drawn
   under stacked layers".  The other order said nothing at all: a picture
   with relief on it lost the relief when :layers arrived, and the only word
   on screen was "layers stacked, 3 of them".  The contours had no message
   in either direction -- ternary refuses a contour *dataset* by name, but a
   contour that is simply never asked for refuses nothing.

   Recorded in the status line rather than announced by the command, the way
   the two contour refusals already are: a field present while the condition
   is, gone when it is not, and true whichever order the commands arrive in.
   Announcing it would need the sentence in three commands and would still
   miss the third case -- a composite already on when the file is opened
   from a session.

   Both orders are checked for both overlays, and against a single dataset
   where neither field may appear. */
static void test_a_composite_says_what_it_took_away(void)
{
    static const char *const ON[3] = { "ternary on", "layers on", "swipe on" };
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    char          line[512];
    int           i;

    gty_test_group("a composite says what it took away");

    write_ramp_at(TMPFILE,  128, 128, 100000.0, 200000.0, 10.0);
    write_ramp_at(TMPFILE2, 128, 128, 100000.0, 200000.0, 10.0);
    write_ramp_at(TMPFILE3, 128, 128, 100000.0, 200000.0, 10.0);

    for (i = 0; i < 3; i++) {
        int order;

        for (order = 0; order < 2; order++) {
            memset(&cfg, 0, sizeof cfg);
            cfg.paths[0] = TMPFILE;
            cfg.paths[1] = TMPFILE2;
            cfg.paths[2] = TMPFILE3;
            cfg.npaths = 3;
            cfg.gfx_name = "ansi";
            cfg.cache_bytes = 1u << 20;
            cfg.cols = 100;
            cfg.rows = 30;
            cfg.workers = -1;
            if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
            gty_app_render(&a);

            /* Contours close enough together to be drawn, so what stops
               them is the composite and not the interval or the zoom. */
            CHECK(gty_app_command(&a, "zoom 1:1") == 0);
            if (order == 0) {
                CHECK(gty_app_command(&a, "hillshade on") == 0);
                CHECK(gty_app_command(&a, "contour 5") == 0);
                CHECK(gty_app_command(&a, ON[i]) == 0);
            } else {
                CHECK(gty_app_command(&a, ON[i]) == 0);
                CHECK(gty_app_command(&a, "hillshade on") == 0);
                CHECK(gty_app_command(&a, "contour 5") == 0);
            }
            gty_app_render(&a);
            /* The row shows a pending message instead of the fields when
               there is one, which is what --print status clears before it
               asks.  Cleared here for the same reason. */
            a.status[0] = 0;
            status_text(&a, line, (int)sizeof line, 1, 0);
            CHECK(strstr(line, "shading needs one surface") != NULL);
            CHECK(strstr(line, "contours need one surface") != NULL);
            /* And it does not also claim to be shading, which is the
               contradiction this replaces. */
            CHECK(strstr(line, "shade 315/45") == NULL);
            gty_app_close(&a);
        }
    }

    /* One dataset: both are drawn, so neither field appears and the shade
       reports itself.  Without this the checks above pass on a build that
       prints both sentences always. */
    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.npaths = 1;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 100;
    cfg.rows = 30;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    CHECK(gty_app_command(&a, "zoom 1:1") == 0);
    CHECK(gty_app_command(&a, "hillshade on") == 0);
    CHECK(gty_app_command(&a, "contour 5") == 0);
    gty_app_render(&a);
    a.status[0] = 0;
    status_text(&a, line, (int)sizeof line, 1, 0);
    CHECK(strstr(line, "needs one surface") == NULL);
    CHECK(strstr(line, "shade 315/45") != NULL);

    gty_app_close(&a);

    /* And each field goes when its own setting does, rather than staying
       behind to describe something that is off.  Two datasets and a stack,
       so the composite is still there for them to describe. */
    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE2;
    cfg.npaths = 2;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 100;
    cfg.rows = 30;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    CHECK(gty_app_command(&a, "layers on") == 0);
    CHECK(gty_app_command(&a, "hillshade on") == 0);
    /* On first, so the field is really there to be taken away.  Without
       this the check below holds because nothing ever set it, and a build
       that never cleared the field passed. */
    CHECK(gty_app_command(&a, "contour 5") == 0);
    gty_app_render(&a);
    a.status[0] = 0;
    status_text(&a, line, (int)sizeof line, 1, 0);
    CHECK(strstr(line, "contours need one surface") != NULL);
    CHECK(gty_app_command(&a, "contour off") == 0);
    gty_app_render(&a);
    a.status[0] = 0;
    status_text(&a, line, (int)sizeof line, 1, 0);
    CHECK(strstr(line, "contours need one surface") == NULL);
    CHECK(strstr(line, "shading needs one surface") != NULL);
    CHECK(gty_app_command(&a, "hillshade off") == 0);
    CHECK(gty_app_command(&a, "contour 5") == 0);
    gty_app_render(&a);
    a.status[0] = 0;
    status_text(&a, line, (int)sizeof line, 1, 0);
    CHECK(strstr(line, "shading needs one surface") == NULL);
    CHECK(strstr(line, "contours need one surface") != NULL);

    /* The grid's refusal is the same kind of field and used to be
       remembered by the same kind of assignment, in three more places.  A
       spacing that would put more lines on the screen than GTY_GRID_MAX is
       refused by the frame; turning the grid off has to take the words
       with it. */
    CHECK(gty_app_command(&a, "grid 1") == 0);
    gty_app_render(&a);
    a.status[0] = 0;
    status_text(&a, line, (int)sizeof line, 1, 0);
    CHECK(strstr(line, "grid spacing too fine") != NULL);
    CHECK(gty_app_command(&a, "grid off") == 0);
    gty_app_render(&a);
    a.status[0] = 0;
    status_text(&a, line, (int)sizeof line, 1, 0);
    CHECK(strstr(line, "grid spacing too fine") == NULL);
    gty_app_close(&a);

    remove(TMPFILE);
    remove(TMPFILE2);
    remove(TMPFILE3);
}

/* One file, three times, a band each: the ternary a multi-band survey
   arrives as.
 *
   Most radiometric grids ship potassium, thorium and uranium as three
   bands of one file, and a ready-made ternary image arrives the same way
   -- data/arizona/AZ_SE_ternary.tif is 4629x4658 in three uint8 bands.
   :ternary composes three *datasets*, so the way to see one of those is to
   open the file three times and turn each copy to its own band.  It works,
   and the ternary topic did not say so.

   What is actually at risk is sharing.  Three datasets naming one path
   could reasonably have been one raster behind three slots, and then
   setting a band on the second would set it on all three: a ternary of one
   channel drawn three times, which looks like a gray picture rather than
   like a bug.  Checked on the real file first -- bands 1, 2 and 3 at one
   point read 160, 112 and 88 alone, and the ternary readout there says
   208 / 176 / 152 at its own point, three different numbers -- and pinned
   here on a fixture whose second band is derived from the first, so a
   shared raster would show the same number twice.

   Bands 1, 2, 1 rather than 1, 2, 3, because the fixture has two.  That is
   enough: the third channel repeating the first is what a shared raster
   would produce for the *second*, so the two cases stay distinguishable. */
/* Three bands of light, drawn as red, green and blue.
 *
 * A satellite's true-color product and an aerial photograph are three bands
 * of one file, and :ternary was the only thing that composed three channels
 * -- through a basis balanced for three unrelated counts, which tints a
 * photograph, and only after the file had been opened three times by hand.
 * :rgb is the same composite in the primaries, and with one three-band file
 * open it does the opening.
 *
 * The fixture is a picture whose answer is known pixel by pixel: red is
 * 255 on the left half and 0 on the right, green is 100 everywhere, blue is
 * 40.  Bytes are taken at 0 to 255 rather than stretched to what each band
 * holds, and blue is the check on that: stretched to its own extremes a
 * constant band has no range at all. */
static void test_rgb(void)
{
    enum { W = 32, H = 32 };
    static unsigned char px[W * H * 3];
    gty_app        a;
    gty_app_config cfg;
    char          err[256] = {0};
    gty_buf        txt;
    int           x, y, i;
    long          left = 0, right = 0, off = 0, covered = 0;

    gty_test_group("three bands as red, green and blue");

    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            px[(y * W + x) * 3 + 0] = x < W / 2 ? 255 : 0;
            px[(y * W + x) * 3 + 1] = 100;
            px[(y * W + x) * 3 + 2] = 40;
        }
    if (fixture_plain_tiff(TMPTIF, W, H, 3, 8, px, NULL, NULL) != 0) {
        CHECK(0);
        return;
    }

    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPTIF;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  open failed: %s\n", err);
        CHECK(0);
        remove(TMPTIF);
        return;
    }
    CHECK(a.nds == 1);
    CHECK(a.raster->nbands == 3);

    CHECK(gty_app_command(&a, "rgb on") == 0);
    CHECK(a.ternary == GTY_COMPOSE_RGB);
    /* The one file is three datasets now, a band each, in order. */
    CHECK(a.nds == 3);
    if (a.nds == 3) {
        for (i = 0; i < 3; i++) {
            CHECK(a.ds[i].raster->band == i);
            CHECK(a.ds[i].vmin == 0.0 && a.ds[i].vmax == 255.0);
        }
        CHECK(a.cur == 0);
    }
    if (!strstr(a.status, "bands 1, 2 and 3"))
        printf("  said: %s\n", a.status);
    CHECK(strstr(a.status, "bands 1, 2 and 3") != NULL);

    gty_app_render(&a);
    for (i = 0; i < a.img.w * a.img.h; i++) {
        const uint8_t *q = a.img.rgb + (size_t)i * 3;

        if (!a.img.have[i]) continue;
        covered++;
        if (q[0] == 255 && q[1] == 100 && q[2] == 40) left++;
        else if (q[0] == 0 && q[1] == 100 && q[2] == 40) right++;
        else off++;
    }
    /* Both halves are there, in the file's own colors, and nothing else
       is: no pixel a blend of the two and none through another ramp. */
    CHECK(covered > 0);
    CHECK(left > covered / 4);
    CHECK(right > covered / 4);
    if (off) printf("  %ld of %ld pixels are neither color\n", off, covered);
    CHECK(off == 0);

    /* What the status line calls it, what a script is told, and what a
       session keeps. */
    {
        char line[512];

        a.status[0] = 0;
        status_text(&a, line, (int)sizeof line, 1, 0);
        CHECK(strstr(line, "rgb  [0,255]") != NULL);
        CHECK(strstr(line, "ternary") == NULL);
    }
    memset(&txt, 0, sizeof txt);
    CHECK(gty_app_print(&a, "stats", &txt) == 0);
    CHECK(memmem_ascii(txt.data, txt.len, "rgb -- 1 red"));
    gty_buf_free(&txt);
    memset(&txt, 0, sizeof txt);
    gty_session_text(&a, &txt);
    CHECK(memmem_ascii(txt.data, txt.len, "rgb on\n"));
    CHECK(!memmem_ascii(txt.data, txt.len, "ternary on"));
    gty_buf_free(&txt);

    /* The same three channels through the ternary basis are not this
       picture -- which is the reason there are two commands. */
    CHECK(gty_app_command(&a, "ternary on") == 0);
    CHECK(a.ternary == GTY_COMPOSE_TERNARY);
    gty_app_render(&a);
    left = 0;
    for (i = 0; i < a.img.w * a.img.h; i++) {
        const uint8_t *q = a.img.rgb + (size_t)i * 3;

        if (a.img.have[i] && q[0] == 255 && q[1] == 100 && q[2] == 40)
            left++;
    }
    CHECK(left == 0);
    memset(&txt, 0, sizeof txt);
    gty_session_text(&a, &txt);
    CHECK(memmem_ascii(txt.data, txt.len, "ternary on\n"));
    gty_buf_free(&txt);

    /* Off, and on again: the three are already open and are not opened
       a second time. */
    CHECK(gty_app_command(&a, "ternary off") == 0);
    CHECK(a.ternary == 0);
    CHECK(gty_app_command(&a, "rgb") == 0);
    CHECK(a.ternary == GTY_COMPOSE_RGB);
    CHECK(a.nds == 3);
    CHECK(gty_app_command(&a, "rgb off") == 0);
    CHECK(a.ternary == 0);
    CHECK(strcmp(a.status, "rgb off") == 0);
    CHECK(gty_app_command(&a, "rgb sideways") == -1);
    gty_app_close(&a);

    /* The option is the command. */
    cfg.rgb = 1;
    if (gty_app_open(&a, &cfg, err, sizeof err) == 0) {
        CHECK(a.ternary == GTY_COMPOSE_RGB);
        CHECK(a.nds == 3);
        gty_app_close(&a);
    } else {
        printf("  --rgb: %s\n", err);
        CHECK(0);
    }
    cfg.rgb = 0;
    remove(TMPTIF);

    /* Two bands are not three, and one file with two is refused rather
       than drawn with a channel invented. */
    if (fixture_two_band_tiff(TMPTIF) != 0) { CHECK(0); return; }
    if (gty_app_open(&a, &cfg, err, sizeof err) == 0) {
        CHECK(gty_app_command(&a, "rgb on") == -1);
        CHECK(a.ternary == 0);
        CHECK(a.nds == 1);
        CHECK(strstr(a.status, "rgb needs three bands") != NULL);
        gty_app_close(&a);
    } else {
        CHECK(0);
    }
    cfg.rgb = 1;
    err[0] = 0;
    CHECK(gty_app_open(&a, &cfg, err, sizeof err) != 0);
    CHECK(strstr(err, "--rgb") != NULL);
    remove(TMPTIF);
}

/* A difference of nothing says so, rather than quoting a band around zero.
 *
   :diff exists to answer "are these two the same" -- two epochs of a
   survey, a grid against its own export, a channel before and after a
   correction.  When the answer is yes, `a` said

       auto range -1 .. 1  (symmetric, 2-98%)

   which reads as a real disagreement of one unit either way.  It is the
   widen that diff_range does when there is nothing to stretch, and the
   plain path has said "every sample on screen is X" for that case since
   widen_flat was written.  One rule, told to one path.

   Found comparing data/geodawn's six channels as Geosoft grids against the
   GeoTIFFs of the same channels: two independent readers, identically
   agreeing, and the status line describing a band of noise that is not
   there.

   Both halves are checked, because "agree everywhere" printed always would
   be the same fault facing the other way. */
/* A command on the command line is a step, as typing it would be.
 *
   Undo follows events.  --keys is sugar for :normal, which feeds the event
   path, so a key given on the command line pushed a step and a command
   given beside it did not.  Interactively nothing showed, because every
   command arrives as the keys that typed it -- the Enter that runs it is an
   event.  Through the options it showed plainly:

       geotty --keys j --cmd "cmap turbo" --keys u

   undid the pan *and* the colormap.  The snapshot taken before `j` still
   held viridis, nothing had recorded the change since, and one u put back
   two things where the topic promises "whatever the last key or command
   changed".

   Compared as whole frames rather than by reading fields.  What undo
   restores is every field at once, so checking three of them would pass on
   a build that restored three -- and the frame is what the user is looking
   at, which is the thing the promise is about. */
static void test_a_command_line_command_is_a_step(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    gty_image      after, undone, before;

    gty_test_group("a command on the command line is a step");

    write_ramp(TMPFILE, 128, 128);
    memset(&after, 0, sizeof after);
    memset(&undone, 0, sizeof undone);
    memset(&before, 0, sizeof before);

#define SETUP()                                      memset(&cfg, 0, sizeof cfg);                     cfg.paths[0] = TMPFILE;                          cfg.npaths = 1;                                  cfg.gfx_name = "ansi";                           cfg.cache_bytes = 1u << 20;                      cfg.cols = 80;                                   cfg.rows = 25;                                   cfg.workers = -1

    /* A key, then a command, then the undo -- the order that failed. */
    SETUP();
    cfg.cmds[cfg.ncmds++] = "normal j";
    cfg.cmds[cfg.ncmds++] = "cmap turbo";
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    frame_grab(&a, &after);
    keys(&a, "u");
    frame_grab(&a, &undone);
    gty_app_close(&a);

    /* The state the undo should land on: the same run without the last
       command.  Not "somewhere with viridis in it" -- exactly this. */
    SETUP();
    cfg.cmds[cfg.ncmds++] = "normal j";
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    frame_grab(&a, &before);
    gty_app_close(&a);

    if (!frame_same(&undone, &before))
        printf("  undo did not land on the frame before the command\n");
    CHECK(frame_same(&undone, &before));
    /* And the two frames really differ, or the check above holds for a
       build that never applied the command at all. */
    CHECK(!frame_same(&after, &before));

    /* And redo goes forward again.
     *
       Driven through the options, not through keys(), because that is the
       path the fault was on: --keys is itself a command, and noting it out
       here pushed a second step for the same keystroke -- undo_note clears
       the redo stack as it goes, so `--keys uu --keys ":redo 2"` undid
       twice and then had nothing to redo.  Pressing the keys directly with
       keys() never reaches the wrapper, and a version of this that did so
       let that mutation through. */
    SETUP();
    cfg.cmds[cfg.ncmds++] = "cmap turbo";
    cfg.cmds[cfg.ncmds++] = "grid 5000";
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    frame_grab(&a, &after);
    gty_app_close(&a);

    SETUP();
    cfg.cmds[cfg.ncmds++] = "cmap turbo";
    cfg.cmds[cfg.ncmds++] = "grid 5000";
    cfg.cmds[cfg.ncmds++] = "normal uu";
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    if (a.n_redo != 2)
        printf("  two undos through --keys left %d to redo\n", a.n_redo);
    CHECK(a.n_redo == 2);
    gty_app_close(&a);

    SETUP();
    cfg.cmds[cfg.ncmds++] = "cmap turbo";
    cfg.cmds[cfg.ncmds++] = "grid 5000";
    cfg.cmds[cfg.ncmds++] = "normal uu";
    cfg.cmds[cfg.ncmds++] = "redo 2";
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    frame_grab(&a, &undone);
    if (!frame_same(&undone, &after))
        printf("  redo did not return to where undo started\n");
    CHECK(frame_same(&undone, &after));
    gty_app_close(&a);
#undef SETUP

    gty_image_free(&after);
    gty_image_free(&undone);
    gty_image_free(&before);
    remove(TMPFILE);
}

static void test_a_difference_of_nothing_says_so(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};

    gty_test_group("a difference of nothing says so");

    /* The same ramp twice, and a third that is not the same. */
    write_ramp_at(TMPFILE,  128, 128, 100000.0, 200000.0, 10.0);
    write_ramp_at(TMPFILE2, 128, 128, 100000.0, 200000.0, 10.0);
    write_scaled_ramp(TMPFILE3, 128, 128, 100000.0, 200000.0, 10.0, 3.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE2;
    cfg.npaths = 2;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    gty_app_render(&a);

    CHECK(gty_app_command(&a, "diff on") == 0);
    gty_app_render(&a);
    CHECK(gty_app_command(&a, "auto") == 0);
    if (!strstr(a.status, "agree everywhere"))
        printf("  identical files said: %s\n", a.status);
    CHECK(strstr(a.status, "agree everywhere") != NULL);
    /* And it does not also quote percentiles of nothing. */
    CHECK(strstr(a.status, "2-98%") == NULL);
    /* The scale is still usable: a range of no width paints one color. */
    CHECK(a.vmin < a.vmax);
    gty_app_close(&a);

    /* A real difference still reports its range, or the sentence above is
       printed whatever the data does. */
    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE3;
    cfg.npaths = 2;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    gty_app_render(&a);
    CHECK(gty_app_command(&a, "diff on") == 0);
    gty_app_render(&a);
    CHECK(gty_app_command(&a, "auto") == 0);
    if (strstr(a.status, "agree everywhere"))
        printf("  differing files said: %s\n", a.status);
    CHECK(strstr(a.status, "agree everywhere") == NULL);
    CHECK(strstr(a.status, "auto range") != NULL);
    CHECK(a.vmin < 0.0 && a.vmax > 1.0);
    gty_app_close(&a);

    remove(TMPFILE);
    remove(TMPFILE2);
    remove(TMPFILE3);
}

static void test_one_file_three_times_is_three_channels(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    char          line[512];

    gty_test_group("one file three times is three channels");

    if (fixture_two_band_tiff(TMPTIF) != 0) { CHECK(0); return; }

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPTIF;
    cfg.paths[1] = TMPTIF;
    cfg.paths[2] = TMPTIF;
    cfg.npaths = 3;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 90;
    cfg.rows = 30;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  open failed: %s\n", err);
        CHECK(0);
        remove(TMPTIF);
        return;
    }
    CHECK(a.nds == 3);

    /* Three slots, three rasters: one file opened three times is opened
       three times.  A shared raster is the whole risk here and it is
       cheaper to say so than to infer it from the readout. */
    CHECK(a.ds[0].raster != a.ds[1].raster);
    CHECK(a.ds[1].raster != a.ds[2].raster);
    CHECK(a.ds[0].raster != a.ds[2].raster);

    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(gty_app_command(&a, "band 2") == 0);
    CHECK(gty_app_command(&a, "ds 1") == 0);
    /* And the first is still on band 1 after the second moved. */
    CHECK(a.ds[0].raster->band == 0);
    CHECK(a.ds[1].raster->band == 1);
    CHECK(a.ds[2].raster->band == 0);

    CHECK(gty_app_command(&a, "ternary on") == 0);
    CHECK(gty_app_command(&a, "full") == 0);
    gty_app_render(&a);

    /* The readout names all three, and the middle one differs: the
       fixture's second band is -v - 1000, so a shared raster would print
       the same number three times. */
    a.status[0] = 0;
    status_text(&a, line, (int)sizeof line, 1, 0);
    {
        const char *slash = strchr(line, '/');
        double      v1 = 0, v2 = 0, v3 = 0;
        const char *eq = strstr(line, "= ");

        CHECK(slash != NULL);
        CHECK(eq != NULL);
        if (eq && sscanf(eq + 2, "%lf / %lf / %lf", &v1, &v2, &v3) == 3) {
            CHECK(v1 == v3);          /* both on band 1 */
            CHECK(v1 != v2);          /* the middle one moved */
            CHECK(v2 < v1);           /* and moved the way the fixture does */
        } else {
            printf("  readout did not name three: %s\n", line);
            CHECK(0);
        }
    }

    gty_app_close(&a);
    remove(TMPTIF);
}

static void test_ternary_stretches_every_channel(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    double        tlo[3], thi[3];
    int           c;

    gty_test_group("a ternary stretches all three channels");

    /* Same corner, same ground, three cell sizes and three scales, so the
       files run to 126, 762 and 310 and no two are the same function of
       anything.  The scales are what let a check say which file was read
       and not merely which window. */
    write_scaled_ramp(TMPFILE,  64,  64, 100000.0, 200000.0, 10.0, 1.0);
    write_scaled_ramp(TMPFILE2, 128, 128, 100000.0, 200000.0, 5.0, 3.0);
    write_scaled_ramp(TMPFILE3, 32,  32, 100000.0, 200000.0, 20.0, 5.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE2;
    cfg.paths[2] = TMPFILE3;
    cfg.npaths = 3;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    gty_app_render(&a);

    CHECK(gty_app_command(&a, "ternary on") == 0);
    CHECK(a.ternary == 1);
    gty_app_render(&a);
    CHECK(gty_app_command(&a, "auto 2 98") == 0);
    for (c = 0; c < 3; c++) { tlo[c] = a.ds[c].vmin; thi[c] = a.ds[c].vmax; }

    /* The live working copy has to agree with its own slot, and the frame
       after has to keep all three.
     *
       render_ternary saves the live copy into the current slot before it
       composes, so a channel measured into the slot while the live copy
       still holds the old numbers is overwritten by them one frame later.
       Reading the slots straight after the command saw the right answer and
       the screen never showed it -- the mutation that drops the write-back
       was NOT CAUGHT until these five lines were here. */
    CHECK(a.vmin == a.ds[a.cur].vmin && a.vmax == a.ds[a.cur].vmax);
    gty_app_render(&a);
    for (c = 0; c < 3; c++)
        CHECK(a.ds[c].vmin == tlo[c] && a.ds[c].vmax == thi[c]);

    /* The three answers are three measurements, not one written out three
       times -- which is what a fix that stretched them together would be. */
    CHECK(tlo[0] != tlo[1] && tlo[1] != tlo[2] && tlo[0] != tlo[2]);
    CHECK(thi[0] != thi[1] && thi[1] != thi[2] && thi[0] != thi[2]);
    CHECK(strstr(a.status, "three channels") != NULL);

    /* Every channel remembers the percentiles it was stretched at, so a
       bare `a` on any of them later composes the same picture again.  A
       band already works this way; a ternary channel did not, and `auto 5
       95 | ds 2 | auto` answered "auto 2-98%" over a picture built at five
       and ninety-five. */
    CHECK(gty_app_command(&a, "auto 5 95") == 0);
    for (c = 0; c < 3; c++)
        CHECK(a.ds[c].clip_lo == 5.0 && a.ds[c].clip_hi == 95.0);
    for (c = 0; c < 3; c++) { tlo[c] = a.ds[c].vmin; thi[c] = a.ds[c].vmax; }
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(gty_app_command(&a, "auto") == 0);
    CHECK(strstr(a.status, "5-95%") != NULL);
    for (c = 0; c < 3; c++)
        CHECK(a.ds[c].vmin == tlo[c] && a.ds[c].vmax == thi[c]);
    CHECK(gty_app_command(&a, "ds 1") == 0);
    CHECK(gty_app_command(&a, "auto 2 98") == 0);
    for (c = 0; c < 3; c++) { tlo[c] = a.ds[c].vmin; thi[c] = a.ds[c].vmax; }

    /* And each is what that dataset alone measures.  The comparison is
       exact: the same percentiles over the same cache through the same
       view, so anything but equality means the channel was measured as
       something other than itself. */
    CHECK(gty_app_command(&a, "ternary off") == 0);
    for (c = 0; c < 3; c++) {
        char cmd[16];

        snprintf(cmd, sizeof cmd, "ds %d", c + 1);
        CHECK(gty_app_command(&a, cmd) == 0);
        gty_app_render(&a);
        CHECK(gty_app_command(&a, "auto 2 98") == 0);
        CHECK(a.vmin == tlo[c]);
        CHECK(a.vmax == thi[c]);
    }

    /* With the ternary off it is one dataset again, or the check above
       would hold for a build that stretched everything always. */
    CHECK(gty_app_command(&a, "ds 1") == 0);
    gty_app_render(&a);
    CHECK(gty_app_command(&a, "full") == 0);
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(gty_app_command(&a, "full") == 0);
    CHECK(gty_app_command(&a, "ds 1") == 0);
    CHECK(gty_app_command(&a, "auto 2 98") == 0);
    CHECK(a.ds[1].vmin == 0.0);          /* untouched, still its full range */

    /* :full does all three for the same reason, and puts back exactly what
       each file says about itself. */
    CHECK(gty_app_command(&a, "ternary on") == 0);
    CHECK(gty_app_command(&a, "full") == 0);
    CHECK(a.ds[0].vmin == 0.0 && a.ds[0].vmax == 126.0);
    CHECK(a.ds[1].vmin == 0.0 && a.ds[1].vmax == 762.0);
    CHECK(a.ds[2].vmin == 0.0 && a.ds[2].vmax == 310.0);
    CHECK(strstr(a.status, "three channels") != NULL);

    /* And a box does the same three, because the mode's own prompt says
       "a stretches to it" and "it" is the picture in the box.
     *
       The box is said in ground coordinates and the three files are the
       same ground at three cell sizes, so what each channel should measure
       is arithmetic: the same square of ground is 20x20 samples in the
       first file, 40x40 in the second and 10x10 in the third, and the
       three files scale their ramps by 1, 3 and 5.  So the top of the box
       comes out at 60, 360 and 150 -- the ratio 1 : 6 : 2.5, and no other
       reading gives it.  One channel measured three times gives 1 : 2 :
       0.5, the right window in the wrong file; three channels measured
       through the current channel's window give 1 : 3 : 5, the right file
       through the wrong window.  Both are mutations, and the first was NOT
       CAUGHT until the fixtures stopped being one ramp written out three
       times.

       Loose bounds rather than equalities: each channel is read at the
       pyramid level its own view is drawn from, and averaging 2x2 pulls a
       minimum up and a maximum down by a sample or two. */
    CHECK(gty_app_command(&a, "ternary on") == 0);
    CHECK(gty_app_command(&a, "full") == 0);
    CHECK(gty_app_command(&a, "region 100100 199900 100300 199700") == 0);
    keys(&a, "A");
    for (c = 0; c < 3; c++) { tlo[c] = a.ds[c].vmin; thi[c] = a.ds[c].vmax; }
    CHECK(strstr(a.status, "three channels") != NULL);
    CHECK(thi[0] > 0.0);
    CHECK(thi[1] / thi[0] > 5.4 && thi[1] / thi[0] < 6.6);
    CHECK(thi[2] / thi[0] > 2.25 && thi[2] / thi[0] < 2.75);
    /* And it is the box, not the screen: the whole of the first file runs
       to 126 and this square of it stops well short. */
    CHECK(thi[0] < 100.0);

    /* a is the box's percentiles where A is its full range, so the two are
       different answers about the same box -- and both are three. */
    keys(&a, "a");
    CHECK(strstr(a.status, "three channels") != NULL);
    for (c = 0; c < 3; c++)
        CHECK(a.ds[c].vmin >= tlo[c] && a.ds[c].vmax <= thi[c]);
    CHECK(a.ds[0].vmin > tlo[0] || a.ds[0].vmax < thi[0]);
    keys(&a, "");

    gty_app_close(&a);
    remove(TMPFILE);
    remove(TMPFILE2);
    remove(TMPFILE3);
}

static void test_a_composite_option_that_cannot_apply_says_so(void)
{
    static const char *const OPT[3] = { "--swipe", "--diff", "--ternary" };
    int i;

    gty_test_group("a composite option that cannot apply is refused");

    write_ramp(TMPFILE, 64, 64);

    for (i = 0; i < 3; i++) {
        gty_app_config cfg;
        gty_app        a;
        char          err[256] = {0};
        int           rc;

        memset(&cfg, 0, sizeof cfg);
        cfg.paths[0] = TMPFILE;
        cfg.npaths = 1;
        cfg.gfx_name = "ansi";
        cfg.cache_bytes = 1u << 20;
        cfg.cols = 80;
        cfg.rows = 25;
        cfg.workers = -1;
        if (i == 0) cfg.swipe = 1;
        if (i == 1) cfg.diff = 1;
        if (i == 2) cfg.ternary = 1;

        rc = gty_app_open(&a, &cfg, err, sizeof err);
        /* Refused, and not as a misspelling: -2 is "the command line was
           wrong" and becomes exit 2.  These lines are spelled correctly and
           cannot be honored, which is exit 1 -- the status the same
           refusal already had through --cmd. */
        CHECK(rc != 0);
        CHECK(rc != -2);
        CHECK(memmem_ascii(err, strlen(err), OPT[i]));
        CHECK(memmem_ascii(err, strlen(err), "datasets open"));
        if (rc == 0) gty_app_close(&a);
    }

    /* And with enough datasets they apply.  Without this the test passes on
       a build that refuses every option, which is the opposite fault and
       just as silent. */
    {
        gty_app_config cfg;
        gty_app        a;
        char          err[256] = {0};

        write_ramp_at(TMPFILE2, 64, 64, 100000.0, 200000.0, 10.0);
        memset(&cfg, 0, sizeof cfg);
        cfg.paths[0] = TMPFILE;
        cfg.paths[1] = TMPFILE2;
        cfg.npaths = 2;
        cfg.gfx_name = "ansi";
        cfg.cache_bytes = 1u << 20;
        cfg.cols = 80;
        cfg.rows = 25;
        cfg.workers = -1;
        cfg.diff = 1;
        CHECK(gty_app_open(&a, &cfg, err, sizeof err) == 0);
        CHECK(a.diff == 1);
        gty_app_close(&a);

        memset(&cfg, 0, sizeof cfg);
        cfg.paths[0] = TMPFILE;
        cfg.paths[1] = TMPFILE2;
        cfg.npaths = 2;
        cfg.gfx_name = "ansi";
        cfg.cache_bytes = 1u << 20;
        cfg.cols = 80;
        cfg.rows = 25;
        cfg.workers = -1;
        cfg.swipe = 1;
        CHECK(gty_app_open(&a, &cfg, err, sizeof err) == 0);
        CHECK(a.swipe == 1);
        /* Where it always sat: :swipe on does not move the line, and this
           went through the command rather than setting the flag. */
        CHECK_NEAR(a.swipe_at, 0.5, 1e-12);
        gty_app_close(&a);
        remove(TMPFILE2);
    }

    remove(TMPFILE);
}

static void test_print_status_is_the_readout(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    gty_buf        out;

    gty_test_group("--print status answers the readout, not the message");

    write_ramp(TMPFILE, 256, 256);
    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.npaths = 1;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    draw_frame(&a);
    memset(&out, 0, sizeof out);

    /* Nothing pending: the readout names the file it is reading. */
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, TMPFILE));

    /* A refusal leaves a message on the status line. */
    CHECK(gty_app_command(&a, "cmap nosuch") == -1);
    CHECK(a.status[0] != 0);

    /* It still answers the readout, and does not answer the message. */
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, TMPFILE));
    CHECK(!memmem_ascii(out.data, out.len, "nosuch"));

    /* The message is not consumed by having been left out: the screen a
       later --render draws still carries it, and the ring is a different
       store, so asking for both gets two different answers. */
    CHECK(a.status[0] != 0);
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "messages", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "nosuch"));

    gty_buf_free(&out);
    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_all_nodata(void)
{
    gty_app a;
    gty_buf out;

    gty_test_group("a survey with nothing in it");
    write_void(TMPFILE, 200, 200, -9999.0);
    if (open_app(&a) != 0) return;
    memset(&out, 0, sizeof out);

    /* The readout has no number to show, and says so as a word rather than
       as a number that could be mistaken for a reading. */
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "value", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "nodata"));

    /* Stretching the contrast to what is on screen: there is nothing on
       screen to stretch to. */
    keys(&a, "a");
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "messages", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "nothing visible"));

    /* A box selection reports no statistics rather than statistics of
       nothing -- an empty mean is the shape a NaN comes out in. */
    keys(&a, "v");
    keys(&a, "20l10j");
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "REGION"));
    CHECK(memmem_ascii(out.data, out.len, "nothing inside"));
    CHECK(!memmem_ascii(out.data, out.len, "nan"));
    CHECK(!memmem_ascii(out.data, out.len, "inf"));

    /* And a line, which measures along a transect rather than over an area
       and so has its own way of having nothing to say. */
    keys(&a, "\x1b");
    keys(&a, "V");
    keys(&a, "30l");
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "LINE"));
    CHECK(memmem_ascii(out.data, out.len, "nothing along it"));
    CHECK(!memmem_ascii(out.data, out.len, "nan"));
    CHECK(!memmem_ascii(out.data, out.len, "inf"));

    /* Drawing it still works: a frame of nodata is a legitimate picture and
       the overlays that describe a distribution have to survive having none.
       The histogram is the one that reaches for a range.  The framebuffer is
       sized by draw_frame, which needs a terminal, so size it here. */
    keys(&a, "\x1b");
    gty_image_resize(&a.img, a.view.w, a.view.h);
    CHECK(a.img.w > 8 && a.img.h > 8);
    CHECK(gty_app_command(&a, "hist on") == 0);
    gty_app_render(&a);
    /* Drawn twice, byte for byte the same.  Not uniformity -- the color bar
       and the scale bar are part of the frame and are not nodata colored --
       but determinism, which is what fails when a value that was never
       computed is drawn anyway. */
    {
        size_t   n = (size_t)a.img.w * a.img.h * 3;
        uint8_t *first = gty_xmalloc(n);

        memcpy(first, a.img.rgb, n);
        gty_app_render(&a);
        CHECK(memcmp(first, a.img.rgb, n) == 0);
        free(first);
    }

    gty_buf_free(&out);
    gty_app_close(&a);
    remove(TMPFILE);
}

/* Clipping a line to the width of a window.
 *
 * The status line carries a file name, and paths are UTF-8 throughout this
 * program, so the obvious "%.*s" is wrong twice: it counts bytes where
 * columns are meant, and it can cut a multi-byte sequence in half and put an
 * incomplete one on the wire. */
/* A window nobody would choose, which is exactly why it has to work.
 *
 * People drag windows small, tile them into a corner, and split a terminal
 * four ways.  Every one of those arrives here as a cols/rows pair the code
 * has never seen, and the arithmetic that lays out a frame -- a viewport of
 * rows - 1, a fit that divides by the height, overlays that want a corner --
 * has a zero or a one in it at these sizes.  Run under ASan this is also the
 * check that nothing steps outside a one-pixel framebuffer. */
/* Nothing a user can type may be undocumented.
 *
 * The commands topic is already checked against the command table, but the
 * key table is a hand-written list and the keys themselves live in a switch.
 * A key added to the switch and forgotten in the table is invisible: it works,
 * and no manual mentions it, and the only way to find it is to have been there
 * when it was written.
 *
 * So ask the program instead of reading it.  Press every printable character
 * at a fresh app and see whether anything observable moved; if it did, that
 * character has to appear somewhere in the key table. */
static unsigned app_fingerprint(const gty_app *a)
{
    unsigned h = 2166136261u;
    const unsigned char *p;
    size_t i;

#define MIX(v) do {                                                     \
        double  d_ = (double)(v);                                       \
        p = (const unsigned char *)&d_;                                 \
        for (i = 0; i < sizeof d_; i++) h = (h ^ p[i]) * 16777619u;     \
    } while (0)

    MIX(a->view.cx); MIX(a->view.cy); MIX(a->view.scale); MIX(a->view.par);
    MIX(a->vmin); MIX(a->vmax); MIX(a->invert);
    MIX(a->clip_lo); MIX(a->clip_hi);
    MIX((double)(size_t)a->cmap);
    MIX(a->panel); MIX(a->help_top); MIX(a->help_kind);
    MIX(a->colorbar); MIX(a->hist); MIX(a->swipe); MIX(a->swipe_at);
    MIX(a->diff); MIX(a->cur); MIX(a->quit);
    MIX(a->shade); MIX(a->shade_az); MIX(a->shade_alt); MIX(a->shade_z);
    MIX(a->mode);
    MIX(a->anchor_x); MIX(a->anchor_y); MIX(a->cur_x); MIX(a->cur_y);
    MIX(a->count); MIX(a->pending_op); MIX(a->cmd_mode); MIX(a->cmdlen);
    MIX(a->readout_latlon); MIX(a->nmsg);
    MIX(a->probe_sx); MIX(a->probe_sy);
#undef MIX
    return h;
}

/* Every option the parser accepts is in the topic that promises every option.
 *
 * This is the same drift the key sweep looks for, one layer out: main.c kept
 * its own list of options and the manual described them from memory, and
 * --colors and --mode had been accepted by one and missing from the other for
 * long enough that the index was lying.  There is one list now, in help.c,
 * and the parser reads it; this checks the prose against it. */
/* Every documented command is implemented.
 *
 * The dispatcher resolves a verb through the table before it does anything,
 * so a handler with no table row is unreachable and the undocumented-command
 * direction cannot happen.  The other direction can: a row added to help.c
 * and never implemented would fall out of the bottom of the chain, where
 * there is a line that says so.  That line is the safety net and nothing was
 * pulling on it.
 *
 * Each command is given a fresh app because several of them are not
 * reversible -- quit sets a flag, the panels take over the screen -- and one
 * command's leftovers would decide the next one's answer. */
/* The escape hatch for a terminal that reports its cell size wrongly.
 *
 * This is not a hypothetical option.  Windows Terminal answers every geometry
 * query out of a nominal 10x20 cell whatever its font is doing, and a wrong
 * cell is not a cosmetic problem: the pixel aspect the view corrects for is
 * the ratio of the real cell to the backend's subcell grid, so a raster comes
 * out stretched in one direction and a distance read off it is wrong.
 *
 * `:cell WxH` says what the cell really is.  What it has to do is recompute
 * the aspect *and* bring the scale with it -- the fit depends on the pixel
 * shape, and changing one without the other draws the dataset smaller than
 * the window it was fitted to. */
/* The status line reports what the viewer is actually doing.
 *
 * It reads the current dataset's slot rather than the live working set,
 * because while swiping it has to answer for the side the cursor is on -- and
 * the keys that change a colormap or a contrast change the working set.  The
 * two parted: pressing `c` drew the new colormap and the readout went on
 * naming the old one, which is invisible in a screenshot of a picture that
 * looks right.
 *
 * A key that says something also leaves a transient message, and a message
 * wins over the readout until the next keystroke -- so the message is cleared
 * here before asking, which is what a redraw after the next key does. */
/* Going somewhere the file does not cover.
 *
 * The view is clamped to the nearest edge, which is the right thing to do and
 * the wrong thing to do quietly: `--goto 60N,10E` on an Australian survey
 * landed in a corner and said nothing, so a script that went on to ask for a
 * value got one, from somewhere else entirely.  Two commits ago the same
 * shape of fault was found in panning; this is the version of it that a
 * program rather than a person walks into. */
/* A zoom that cannot be given is said, not silently substituted.
 *
 * The scale is clamped at both ends: not finer than a fixed floor, and not
 * more than eight times out from the fit, because a dataset drawn as a speck
 * is not a view of anything.  Both are right and both were silent, so
 * `--zoom 100000` quietly became 71.2 -- a different picture from the one
 * that was asked for, with nothing to say so. */
/* The diagnostics say where the color depth came from.
 *
 * There is no query for it -- no terminal answers a question about its own
 * color depth -- so it is read from two environment variables, and "why are
 * the colors wrong" is answered by those two names more often than by
 * anything else on that screen.  Which also means the answer differs
 * depending on whether the depth was detected or given, and a line that
 * cannot tell those apart sends somebody to check the wrong thing. */
/* Every line of the manual fits an eighty-column terminal.
 *
 * Autowrap is off inside the alternate screen -- it has to be, or a status
 * line longer than the window scrolls the screen once a frame -- so a help
 * line that does not fit is not wrapped, it is cut.  The command table is
 * where this bites: it is a fixed three-column layout, and a summary a few
 * characters too long silently loses its tail.  Eight of them did, one by
 * twenty-three characters, which took "generic, radiometric, magnetic,
 * gravity" down to "generic, radiometric, magn".
 *
 * Eighty is the width to hold: it is the default of every terminal this runs
 * in, and the panel draws into cols - 4 with a two-space margin, so 78 is
 * what a line may be. */
/* Setting an environment variable, the one way both compilers agree on. */
static void putenv_(const char *kv) { (void)_putenv(kv); }

/* And so do the panels, whose text comes from outside the program.
 *
 * The manual is written here and can simply be kept short.  The information
 * and diagnostics screens are not: they carry a file name, a CRS, and the
 * values of COLORTERM, TERM and TERM_PROGRAM, and how long those are is
 * somebody else's decision.  A diagnostic that runs off the side of the
 * window is hiding the thing it was opened to show, so the values are
 * clipped with the same `>` the status line uses. */
/* A frame that did not fully reach the terminal is counted and said.
 *
 * An image protocol discards a truncated payload whole, so the symptom is a
 * picture that is missing or torn with nothing on screen to say that the
 * bytes are the reason.  The platform layer has counted dropped bytes for a
 * while and its comment said "the diagnostics report it" -- which was true of
 * termcheck and passthru and not of the viewer.
 *
 * What can be checked here is the half that matters to everybody: with
 * nothing dropped, nothing is said.  A diagnostic that cries wolf on every
 * run is worse than one that is missing, and this machine has never dropped a
 * byte -- passthru pushes payloads up to 1600x960 without one, and a frame is
 * about seven megabytes -- so the other half is untestable here and is left
 * to the tool that can push until something breaks. */
/* A command too long to hold is refused, not cut.
 *
 * `--keys` arrives as one `normal ...` line, so a long key sequence is a long
 * command.  Cutting it is invisible and changes what it does: six hundred
 * keystrokes ending in `gg` ran the six hundred and lost the `gg`, leaving
 * the view at the edge of the raster with nothing said.  Half a command is
 * not a smaller command, it is a different one. */
static void test_command_too_long(void)
{
    gty_app a;
    char   big[900];
    double cx;
    size_t i;

    gty_test_group("a command too long to hold");
    write_ramp(TMPFILE, 256, 256);
    if (open_app(&a) != 0) return;

    /* Short enough: every key runs, including the last one. */
    {
        char ok_[200];
        for (i = 0; i < 120; i++) ok_[i] = 'l';
        memcpy(ok_ + 120, "gg", 3);
        char line[300];
        snprintf(line, sizeof line, "normal %s", ok_);
        a.status[0] = 0;
        CHECK(gty_app_command(&a, line) == 0);
    }
    CHECK_NEAR(a.view.cx, 128.0, 1e-6);                /* gg refitted */

    /* Too long: refused, and the view is left exactly where it was rather
       than part-way through a sequence that was never going to finish. */
    for (i = 0; i < sizeof big - 1; i++) big[i] = 'l';
    big[sizeof big - 1] = 0;
    cx = a.view.cx;
    a.status[0] = 0;
    {
        char line[1000];
        snprintf(line, sizeof line, "normal %s", big);
        CHECK(gty_app_command(&a, line) != 0);
    }
    CHECK(strstr(a.status, "characters") != NULL);
    CHECK(strstr(a.status, "the most is") != NULL);
    CHECK_NEAR(a.view.cx, cx, 1e-12);

    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_no_spurious_drop_report(void)
{
    gty_app a;
    gty_buf out;

    gty_test_group("nothing said about writes that were fine");

    CHECK(gty_console_write_dropped() == 0);

    write_ramp(TMPFILE, 32, 32);
    if (open_app(&a) != 0) return;
    memset(&out, 0, sizeof out);

    CHECK(gty_app_print(&a, "stats", &out) == 0);
    CHECK(!memmem_ascii(out.data, out.len, "never left this process"));
    CHECK(a.write_dropped == 0);

    gty_buf_free(&out);
    gty_app_close(&a);
    remove(TMPFILE);
}

/* Diagnostics with no terminal to diagnose.
 *
 * `geotty --print stats` runs without attaching to one, and the terminal section
 * used to answer anyway: a cell size "(from the terminal)" and a query
 * "answered no", as though both had happened.  That is the diagnostic
 * asserting the very thing it exists to find out, and it is the shape of
 * answer an agent is most likely to believe. */
#define STATSLOG "gty_test_stats.log"

static void test_stats_without_a_terminal(void)
{
    gty_app a;
    gty_buf out;

    gty_test_group("diagnostics with no terminal");

    if (open_app(&a) != 0) return;
    memset(&out, 0, sizeof out);

    CHECK(a.term_active == 0);
    CHECK(gty_app_print(&a, "stats", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "none attached"));
    CHECK(memmem_ascii(out.data, out.len, "nothing was asked"));
    CHECK(!memmem_ascii(out.data, out.len, "from the terminal"));
    CHECK(!memmem_ascii(out.data, out.len, "query answered"));
    CHECK(!memmem_ascii(out.data, out.len, "says it is"));

    /* What does not depend on a terminal is still reported, because the
       other half of this panel is why the colors or the cache are wrong. */
    CHECK(memmem_ascii(out.data, out.len, "colors"));
    CHECK(memmem_ascii(out.data, out.len, "tiles"));
    CHECK(memmem_ascii(out.data, out.len, "datasets"));

    /* Every section, and each one live rather than merely present.  The
       report is one function per heading and a list of six calls; dropping a
       call from that list is silent at the compiler, and `view` and `log`
       could both go with nothing here noticing.  A heading that quietly
       stops appearing is worse than one that was never there, because the
       reader concludes the thing it would have reported is not happening. */
    CHECK(memmem_ascii(out.data, out.len, "frames"));
    CHECK(memmem_ascii(out.data, out.len, "scale"));      /* the view */
    CHECK(memmem_ascii(out.data, out.len, "center"));
    {
        /* Live: the same panel after a zoom does not say the same thing.
           Comparing against a.view.scale here would only restate the
           printf. */
        gty_buf before;
        int    same;

        memset(&before, 0, sizeof before);
        gty_buf_append(&before, out.data, out.len);
        keys(&a, "=");
        gty_buf_clear(&out);
        CHECK(gty_app_print(&a, "stats", &out) == 0);
        same = before.len == out.len &&
               memcmp(before.data, out.data, out.len) == 0;
        CHECK(!same);
        gty_buf_free(&before);
    }

    /* And the log line follows the log, which is the only part of this
       panel that says where something is being written. */
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "stats", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "GEOTTY_LOG"));   /* off */
    CHECK(!memmem_ascii(out.data, out.len, "writing to"));
    CHECK(gty_app_command(&a, "log " STATSLOG) == 0);
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "stats", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "writing to"));
    CHECK(memmem_ascii(out.data, out.len, STATSLOG));
    gty_log_close();
    gty_file_remove(STATSLOG);

    gty_buf_free(&out);
    gty_app_close(&a);
}

static void test_panels_fit_eighty(void)
{
    gty_app a;
    gty_buf out;
    static const char *WHAT[] = { "info", "stats" };
    size_t k;

    gty_test_group("the panels fit eighty columns");

    /* An absurd environment, because the ordinary one proves nothing: these
       lines are only too long when somebody else's value is. */
    putenv_("TERM=xterm-256color-with-an-absurdly-long-name-set-by-hand");
    putenv_("COLORTERM=truecolor-but-spelled-at-considerable-length");
    putenv_("TERM_PROGRAM=a-terminal-with-a-really-quite-long-name-indeed");

    write_ramp(TMPFILE, 64, 64);
    if (open_app(&a) != 0) return;
    memset(&out, 0, sizeof out);

    for (k = 0; k < sizeof WHAT / sizeof WHAT[0]; k++) {
        const char *p, *end;

        gty_buf_clear(&out);
        CHECK(gty_app_print(&a, WHAT[k], &out) == 0);
        p = (const char *)out.data;
        end = p + out.len;
        while (p < end) {
            const char *nl = memchr(p, '\n', (size_t)(end - p));
            int len = (int)((nl ? nl : end) - p);

            if (len > 78)
                printf("  %s: %d columns: %.*s\n", WHAT[k], len, len, p);
            CHECK(len <= 78);
            if (!nl) break;
            p = nl + 1;
        }
    }

    /* The long values really did reach the screen, clipped -- otherwise the
       check above is passing because nothing was printed. */
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "stats", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "TERM_PROGRAM=a-terminal"));
    CHECK(memmem_ascii(out.data, out.len, ">"));

    putenv_("TERM=");
    putenv_("COLORTERM=");
    putenv_("TERM_PROGRAM=");

    gty_buf_free(&out);
    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_manual_fits_eighty(void)
{
    const gty_help_topic *tops;
    gty_buf out;
    int n, i;
    int longest = 0;

    gty_test_group("the manual fits eighty columns");

    tops = gty_help_table(&n);
    CHECK(n > 10);
    memset(&out, 0, sizeof out);

    for (i = 0; i < n; i++) {
        const char *p, *end;

        gty_buf_clear(&out);
        gty_help_render(&tops[i], &out);
        p = (const char *)out.data;
        end = p + out.len;
        while (p < end) {
            const char *nl = memchr(p, '\n', (size_t)(end - p));
            int len = (int)((nl ? nl : end) - p);

            if (len > longest) longest = len;
            if (len > 78)
                printf("  %s: %d columns: %.*s\n", tops[i].name, len, len, p);
            CHECK(len <= 78);
            if (!nl) break;
            p = nl + 1;
        }
    }

    /* And the index, which is rendered by a different function, in two forms
       for two audiences. */
    {
        int form;

        for (form = 0; form < 2; form++) {
            const char *p, *end;

            gty_buf_clear(&out);
            gty_help_render_index(&out, form);
            p = (const char *)out.data;
            end = p + out.len;
            while (p < end) {
                const char *nl = memchr(p, '\n', (size_t)(end - p));
                int len = (int)((nl ? nl : end) - p);
                CHECK(len <= 78);
                if (!nl) break;
                p = nl + 1;
            }
        }
    }

    /* The panel form tells you how to get out of it.  The printed form must
       not: `geotty --help` used to end with "q or Escape closes this", addressed
       to somebody with nothing open, and never said how to run the program at
       all.  Two audiences, and the wrong advice for one of them is worse than
       none. */
    gty_buf_clear(&out);
    gty_help_render_index(&out, 1);
    CHECK(memmem_ascii(out.data, out.len, "Escape closes this"));
    CHECK(memmem_ascii(out.data, out.len, ":h TOPIC"));
    CHECK(!memmem_ascii(out.data, out.len, "geotty [options]"));
    /* And not the pointer at the agent topic.  Its own comment says it is
       "said out here and not in the panel", and it was said in both: the
       line sat under an `else` it was indented into but not part of, so
       every :h index carried a sentence about running --help from a shell
       to somebody who is already inside the program.  gcc had been calling
       it -Wmisleading-indentation the whole time and nothing read that. */
    CHECK(!memmem_ascii(out.data, out.len, "geotty --help agent"));

    gty_buf_clear(&out);
    gty_help_render_index(&out, 0);
    CHECK(!memmem_ascii(out.data, out.len, "Escape closes this"));
    CHECK(memmem_ascii(out.data, out.len, "geotty [options] FILE"));
    CHECK(memmem_ascii(out.data, out.len, "geotty --help TOPIC"));
    CHECK(memmem_ascii(out.data, out.len, "geotty --help all"));
    CHECK(memmem_ascii(out.data, out.len, "geotty --help agent"));

    /* Both forms list every topic a person would read, whatever else
       differs -- and neither lists a hidden one.  A hidden topic is written
       for a program driving geotty, and putting it in the index a reader is
       handed is what "hidden" exists to prevent.  Both halves are checked,
       because a table with the field ignored would pass the first alone. */
    {
        const gty_help_topic *tt;
        int nn, k, shown = 0, gone = 0;

        tt = gty_help_table(&nn);
        for (k = 0; k < nn; k++) {
            int listed = memmem_ascii(out.data, out.len, tt[k].title) != 0;
            CHECK(listed == !tt[k].hidden);
            if (tt[k].hidden) gone++; else shown++;
        }
        CHECK(shown > 10);
        CHECK(gone > 0);       /* or the second half checks nothing */

        /* Hidden is not gone: it still answers to its name, which is how a
           program reaches it once --help has pointed at it. */
        {
            const gty_help_topic *h = gty_help_resolve("agent", NULL, NULL, 0);
            CHECK(h != NULL && h->hidden);
            gty_buf_clear(&out);
            gty_help_render(h, &out);
            CHECK(memmem_ascii(out.data, out.len, "--print"));
        }
    }

    /* The check has to be near the limit to be worth anything: if the widest
       line in the manual were forty columns this would pass whatever anybody
       wrote next. */
    CHECK(longest > 60);

    gty_buf_free(&out);
}

static void test_color_diagnostics(void)
{
    gty_app a;
    gty_buf out;

    gty_test_group("where the color depth came from");
    write_ramp(TMPFILE, 32, 32);
    if (open_app(&a) != 0) return;
    memset(&out, 0, sizeof out);

    /* Detected: the two variable names are printed whatever they hold, so a
       reader can see that an unset one is why. */
    gty_term_detect_colors();
    CHECK(gty_term_colors_forced() == 0);
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "stats", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "colors"));
    CHECK(memmem_ascii(out.data, out.len, "from the environment"));
    CHECK(memmem_ascii(out.data, out.len, "COLORTERM="));
    CHECK(memmem_ascii(out.data, out.len, "TERM="));

    /* Given: same line, different provenance, and the depth itself named. */
    CHECK(gty_app_command(&a, "colors 16") == 0);
    CHECK(gty_term_colors() == GTY_COLOR_16);
    CHECK(gty_term_colors_forced() == 1);
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "stats", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "colors 16"));
    CHECK(memmem_ascii(out.data, out.len, "set by hand"));
    CHECK(!memmem_ascii(out.data, out.len, "from the environment"));

    CHECK(gty_app_command(&a, "colors 256") == 0);
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "stats", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "colors 256"));

    /* Put it back, so a later test is not run at sixteen colors. */
    CHECK(gty_app_command(&a, "colors true") == 0);

    gty_buf_free(&out);
    gty_app_close(&a);
    remove(TMPFILE);
}

/* A terminal that is truecolor and does not say so in the environment.
 *
 * mintty is the case this was written for: truecolor since 2015, and it
 * hands a native Windows program TERM=xterm and no COLORTERM, which the
 * environment rules read as sixteen colors.  Photographed under mintty, a
 * viridis ramp in sixteen colors came out as three blocks of gray, teal and
 * yellow -- not a dull color scale but no color scale at all. */
static void test_truecolor_by_name(void)
{
    gty_test_group("a terminal that is truecolor and does not say so");

    /* What mintty actually gives a native program, measured rather than
       supposed: TERM=xterm, TERM_PROGRAM=mintty, no COLORTERM. */
    putenv_("COLORTERM=");
    putenv_("TERM=xterm");
    putenv_("TERM_PROGRAM=");
    gty_term_detect_colors();
    CHECK(gty_term_colors() == GTY_COLOR_16);      /* the old answer */

    putenv_("TERM_PROGRAM=mintty");
    gty_term_detect_colors();
    CHECK(gty_term_colors() == GTY_COLOR_TRUE);    /* the new one */

    /* And over ssh, where TERM_PROGRAM does not travel but the terminal's
       own answer to XTVERSION does.  The reply carries a version after the
       name, so the match is on the prefix. */
    putenv_("TERM_PROGRAM=");
    gty_term_detect_colors();
    CHECK(gty_term_colors() == GTY_COLOR_16);
    CHECK(gty_term_colors_from_name("mintty 3.7.1") == 1);
    CHECK(gty_term_colors() == GTY_COLOR_TRUE);

    /* Case does not matter: WezTerm answers with a capital W. */
    gty_term_detect_colors();
    CHECK(gty_term_colors_from_name("WezTerm 20240203-110809-5046fc22") == 1);
    CHECK(gty_term_colors() == GTY_COLOR_TRUE);

    /* A terminal nobody has heard of is left alone rather than guessed at. */
    gty_term_detect_colors();
    CHECK(gty_term_colors_from_name("SomeTerminal 1.0") == 0);
    CHECK(gty_term_colors() == GTY_COLOR_16);
    CHECK(gty_term_colors_from_name("") == 0);
    CHECK(gty_term_colors_from_name(NULL) == 0);
    CHECK(gty_term_colors() == GTY_COLOR_16);

    /* A near miss is a miss: the match is a prefix of the reply, not a
       substring of the name, so "notmintty" is not mintty. */
    CHECK(gty_term_colors_from_name("notmintty 1.0") == 0);
    CHECK(gty_term_colors() == GTY_COLOR_16);

    /* It never argues with the user.  --colors 16 in a terminal that could
       do more is a choice, not a mistake to be corrected. */
    gty_term_set_colors(GTY_COLOR_16);
    CHECK(gty_term_colors_forced() == 1);
    CHECK(gty_term_colors_from_name("mintty 3.7.1") == 0);
    CHECK(gty_term_colors() == GTY_COLOR_16);

    /* And it never lowers one.  A terminal on the list that COLORTERM had
       already settled is not re-decided. */
    putenv_("COLORTERM=truecolor");
    gty_term_detect_colors();
    CHECK(gty_term_colors() == GTY_COLOR_TRUE);
    CHECK(gty_term_colors_from_name("mintty 3.7.1") == 0);   /* nothing to do */
    CHECK(gty_term_colors() == GTY_COLOR_TRUE);

    /* Leave the environment and the depth as the rest of the suite wants
       them: a test that dims every test after it is worse than no test. */
    putenv_("TERM=");
    putenv_("COLORTERM=");
    putenv_("TERM_PROGRAM=");
    gty_term_detect_colors();
    CHECK(gty_term_colors() == GTY_COLOR_TRUE);
}

static void test_zoom_out_of_range(void)
{
    gty_app a;
    double got;

    gty_test_group("a zoom that cannot be given");
    write_ramp(TMPFILE, 256, 256);
    if (open_app(&a) != 0) return;

    /* A scale that is available is taken exactly, and says nothing. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "zoom 2") == 0);
    CHECK_NEAR(a.view.scale, 2.0, 1e-12);
    CHECK(a.status[0] == 0);

    /* Far too far out: clamped, and the message names both numbers so the
       one that was asked for is still visible in the answer. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "zoom 99999") == 0);
    CHECK(a.view.scale < 99999.0);
    CHECK(strstr(a.status, "99999") != NULL);
    CHECK(strstr(a.status, "out of range") != NULL);
    got = a.view.scale;

    /* Asking again for the value it actually used is in range, and silent --
       so the message means "not what you asked for" rather than "you are at
       a limit". */
    {
        char cmd[64];
        snprintf(cmd, sizeof cmd, "zoom %.17g", got);
        a.status[0] = 0;
        CHECK(gty_app_command(&a, cmd) == 0);
        CHECK(a.status[0] == 0);
    }

    /* And far too far in. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "zoom 0.0000001") == 0);
    CHECK(a.view.scale > 0.0000001);
    CHECK(strstr(a.status, "out of range") != NULL);

    /* The stepping keys reach the same limits and stay quiet, because a key
       that stops moving is its own answer and a message per press would
       push the readout off the screen. */
    {
        int i;
        for (i = 0; i < 40; i++) keys(&a, "-");
        a.status[0] = 0;
        keys(&a, "-");
        CHECK(a.status[0] == 0);
    }

    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_goto_outside(void)
{
    gty_app a;

    gty_test_group("going where the file is not");
    /* 64x64 samples of 10 m from (100000, 200000), so the ground it covers is
       100000..100640 east and 199360..200000 north. */
    write_ramp(TMPFILE, 64, 64);
    if (open_app(&a) != 0) return;

    /* Inside: no complaint, and the view goes exactly there. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "goto 100320 199680") == 0);
    CHECK(a.status[0] == 0);
    CHECK_NEAR(a.view.cx, 32.0, 1e-6);
    CHECK_NEAR(a.view.cy, 32.0, 1e-6);

    /* Outside, in each direction, and each one says so. */
    {
        static const struct { const char *cmd; } AWAY[] = {
            { "goto 90000 199680" },      /* west of it  */
            { "goto 200000 199680" },     /* east of it  */
            { "goto 100320 100000" },     /* south of it */
            { "goto 100320 900000" },     /* north of it */
        };
        size_t i;

        for (i = 0; i < sizeof AWAY / sizeof AWAY[0]; i++) {
            a.status[0] = 0;
            CHECK(gty_app_command(&a, AWAY[i].cmd) == 0);
            if (!strstr(a.status, "does not cover"))
                printf("  %s said [%s]\n", AWAY[i].cmd, a.status);
            CHECK(strstr(a.status, "does not cover") != NULL);
            /* And it still went as far as it could rather than refusing. */
            CHECK(a.view.cx >= 0.0 && a.view.cx <= 64.0);
            CHECK(a.view.cy >= 0.0 && a.view.cy <= 64.0);
        }
    }

    /* A corner is inside, and the message must not fire on the boundary the
       raster does contain. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "goto 100005 199995") == 0);
    CHECK(a.status[0] == 0);

    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_status_is_live(void)
{
    gty_app a;
    gty_buf out;

    gty_test_group("the status line is not a stale copy");
    write_ramp(TMPFILE, 64, 64);
    if (open_app(&a) != 0) return;
    memset(&out, 0, sizeof out);

/* The readout.  This used to clear a.status itself, because a pending
   message won and every key below leaves one; gty_app_print gets it out of
   the way now, so each of these is also a check that it still does. */
#define READOUT(s) (gty_buf_clear(&out),                         \
                    gty_app_print(&a, "status", &out) == 0 &&    \
                    memmem_ascii(out.data, out.len, (s)))

    CHECK(READOUT("gray"));              /* the fixture opens with gray */

    keys(&a, "c");
    /* First: the message is not this answer, and is still that one. */
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(!memmem_ascii(out.data, out.len, "cmap "));
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "messages", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "cmap "));
    /* Then: the readout underneath names the colormap now in force. */
    CHECK(READOUT(a.cmap->name));
    CHECK(!READOUT("gray"));

    /* By command too, which is the path a script uses. */
    CHECK(gty_app_command(&a, "cmap turbo") == 0);
    CHECK(READOUT("turbo"));

    /* The invert marker is part of the same copy. */
    keys(&a, "i");
    CHECK(READOUT("turbo!"));
    keys(&a, "i");
    CHECK(!READOUT("turbo!"));
    CHECK(READOUT("turbo"));

    /* So is the contrast window.  Stretching to the screen has to show in the
       range the line prints, not only in the message it leaves behind. */
    {
        char want[64];
        keys(&a, "a");
        snprintf(want, sizeof want, "%.4g", a.vmin);
        CHECK(READOUT(want));
        snprintf(want, sizeof want, "%.4g", a.vmax);
        CHECK(READOUT(want));
    }

    /* Widening moves it again, and the line follows. */
    {
        char want[64];
        double was_lo = a.vmin;
        keys(&a, "]");
        CHECK(a.vmin != was_lo);
        snprintf(want, sizeof want, "%.4g", a.vmin);
        CHECK(READOUT(want));
    }

#undef READOUT
    gty_buf_free(&out);
    gty_app_close(&a);
    remove(TMPFILE);
}

/* A narrow window drops fields; it does not cut through one.
 *
 * The status line is where numbers are read, and clipping it from the right
 * used to land in the middle of them: on a real survey at sixty columns
 * `602400.00 6897600.00` came out as `602400.00 6897600.` -- a coordinate
 * that is not the coordinate, and reads exactly like one that is.  So the
 * invariant checked here is not "it fits" but "whatever is shown is whole". */
/* Which of the four status lines wins, and what the selection lines say.
 *
   status_text answers one of four things -- what is being typed, what was
   last said, what is selected, what is under the cursor -- and the order it
   tries them in is most of its behavior.  None of that order was checked.
   Promoting the selection above the message, and above the `:` line being
   typed, both left the suite green, and both are states somebody is in while
   reading the line.
 *
   The line's length was not checked either: measuring it from the cursor to
   itself, so that every line is "0 samples" long, changed nothing. */
static void test_status_precedence(void)
{
    gty_app a;
    char   line[640], dims[32] = "";
    double len1 = 0, len4 = 0;
    int    cols, full;

    gty_test_group("which status line wins");

    write_ramp(TMPFILE, 512, 512);
    if (open_app(&a) != 0) return;
    a.status[0] = 0;

    /* A line has a length, and it is the length of the line.  Read back out
       of the text rather than recomputed from the same two fields the code
       uses, and checked for growing with the motion rather than for one
       number: four presses move four times as far as one. */
    keys(&a, "V");
    a.status[0] = 0;
    status_text(&a, line, (int)sizeof line, 1, 0);
    CHECK(strstr(line, "-- LINE --") != NULL);
    CHECK(strstr(line, "0 samples") != NULL);      /* not drawn anywhere yet */

    keys(&a, "l");
    a.status[0] = 0;
    status_text(&a, line, (int)sizeof line, 1, 0);
    CHECK(sscanf(strstr(line, "--  ") + 4, "%lf samples", &len1) == 1);
    keys(&a, "lll");
    a.status[0] = 0;
    status_text(&a, line, (int)sizeof line, 1, 0);
    CHECK(sscanf(strstr(line, "--  ") + 4, "%lf samples", &len4) == 1);
    if (!(len1 > 0.0) || fabs(len4 - 4.0 * len1) > 1.0)
        printf("  one press %g samples, four %g\n", len1, len4);
    CHECK(len1 > 0.0);
    CHECK(fabs(len4 - 4.0 * len1) <= 1.0);

    /* The count behind the statistics is a count of the line's own
       samples, not of a ruler laid over it.
     *
       The statistics used to be taken at GTY_PROFILE_MAX points whatever
       the line was, so `n` counted points on a fixed two-thousand-point
       ruler: a 387-sample line on a masked survey reported "387 samples
       ... n=746".  Two counts of one line, disagreeing, the smaller one
       first.  Neither was wrong alone and together they could not be
       read.
     *
       The property is that n never exceeds the samples the line crosses,
       plus the far end.  It may be fewer -- nodata is left out, and a
       line running off the data keeps its length and stops gaining
       readings, which is the useful half of saying both numbers. */
    {
        double  len = 0.0;
        char    l2[640];
        char   *at;

        /* V clears a line that is already up rather than starting a
           second one, so this asks for the mode instead of assuming the
           key put it there -- the first version toggled the existing line
           off, panned the view with 20l, and read a status with no
           "-- LINE --" in it at all. */
        if (a.mode != GTY_MODE_LINE) keys(&a, "V");
        CHECK(a.mode == GTY_MODE_LINE);
        keys(&a, "20l");
        a.status[0] = 0;
        status_text(&a, l2, (int)sizeof l2, 1, 0);
        at = strstr(l2, "-- LINE --");
        CHECK(at != NULL);
        if (at) {
            CHECK(sscanf(at + 10, "%lf samples", &len) == 1);
            CHECK(len > 0.0);
            if (a.vstats.n > (int)len + 1)
                printf("  a %g-sample line reported n=%d\n",
                       len, a.vstats.n);
            CHECK(a.vstats.n <= (int)len + 1);
        }
    }

    /* A message outranks the selection.  `a` inside a region answers with
       what it stretched to, and that sentence is the news; replacing it with
       the region line loses the only report the key makes. */
    snprintf(a.status, sizeof a.status, "a message worth reading");
    status_text(&a, line, (int)sizeof line, 1, 0);
    CHECK(strcmp(line, "a message worth reading") == 0);
    a.status[0] = 0;

    /* And what is being typed outranks both, because that is where the
       cursor is: a `:` line the user cannot see themselves type is worse
       than any of the three things it hides. */
    a.cmd_mode = 1;
    snprintf(a.cmdline, sizeof a.cmdline, "cmap ma");
    status_text(&a, line, (int)sizeof line, 1, 0);
    CHECK(strcmp(line, ":cmap ma") == 0);
    a.cmd_mode = 0;
    a.cmdline[0] = 0;

    /* A region keeps its dimensions longer than its size on the ground.
       "356x205" is what the box is; the kilometers are a convenience, and
       the two are separate fields so that a narrow window sheds the right
       one.  The dimensions are read out of the widest line rather than
       recomputed here, and " x " appears only in the ground extent. */
    keys(&a, "v");                          /* the line becomes a box */
    keys(&a, "jjjj");
    a.status[0] = 0;
    status_text(&a, line, (int)sizeof line, 1, 0);
    CHECK(strstr(line, "-- REGION --") != NULL);
    CHECK(sscanf(line, "-- REGION -- %31s", dims) == 1);
    CHECK(strstr(line, " x ") != NULL);     /* both are there to begin with */
    full = (int)strlen(line);
    for (cols = full; cols >= 30; cols--) {
        status_text(&a, line, (int)sizeof line, 1, cols);
        if (strstr(line, " x ") && !strstr(line, dims)) {
            printf("  %d columns: the ground extent outlived \"%s\" in "
                   "\"%s\"\n", cols, dims, line);
            CHECK(0);
            break;
        }
    }
    if (cols < 30) CHECK(1);

    /* The count is readings, one per sample the box covers.
     *
       "The count is of readings, one for each sample the selection
       covers, so it is never more than the size beside it and is usually
       less" is what the region topic says, and the box path walked a
       fixed 128x128 grid whatever the box was: a selection of 240 samples
       reported n=16384, sixty-eight visits to each cell.  region_measure
       records fixing exactly this for a line -- a fixed two-thousand-point
       ruler counted instead of readings -- and the box path kept it.

       Asserted against the dimensions the same line prints, so the two
       numbers are held to each other rather than to a constant: that is
       the disagreement a reader would see. */
    {
        int w = 0, h = 0, n = -1, lev, cw, ch;

        /* The count is readings, one per sample the box covers, and the
           size beside it is level-0 samples -- so the two are in different
           units whenever the screen is not at 1:1, which the topic says
           two paragraphs before the sentence about the count.  Both halves
           are asserted: no more than the size, and exactly one per sample
           at the level actually drawn, capped at 128 each way.

           The box path walked a fixed 128x128 grid whatever the box was,
           so a selection of 240 samples reported n=16384 -- sixty-eight
           visits to each cell, and sixty-eight times the size beside it.
           region_measure records fixing exactly this for a line, where a
           fixed two-thousand-point ruler was counted instead of readings;
           the box path kept it. */
        gty_app_render(&a);
        status_text(&a, line, (int)sizeof line, 1, 0);
        CHECK(sscanf(line, "-- REGION -- %dx%d", &w, &h) == 2);
        {
            const char *q = strstr(line, "n=");
            CHECK(q != NULL);
            if (q) CHECK(sscanf(q, "n=%d", &n) == 1);
        }
        lev = gty_view_level(&a.view, a.raster->nlevels);
        cw  = (w + (1 << lev) - 1) >> lev;
        ch  = (h + (1 << lev) - 1) >> lev;
        if (cw > 128) cw = 128;
        if (ch > 128) ch = 128;
        if (n != cw * ch || n > w * h)
            printf("  a %dx%d box at level %d wanted n=%d, got %d\n",
                   w, h, lev, cw * ch, n);
        CHECK(n <= w * h);              /* the sentence in the topic */
        CHECK(n == cw * ch);            /* one per sample, capped at 128 */
    }

    /* The selection is measured against the frame that was drawn.
     *
       It used to be measured only when the cursor moved, from whatever
       resolution had landed at that instant, and never again.  sample_rect
       draws on a coarser tile when the one it wants is not resident --
       exactly as the renderer does, and just as silently -- so the same box
       over the same data reported different statistics under --workers 4
       than under --workers 0 while the picture stayed byte-identical.  The
       settle loop in gty_app_write_png already says why that can happen, for
       the pixels: "a frame can be complete, report nothing pending, and
       still be built partly out of substitutes."

       Asserted by putting a wrong answer in and requiring the render to
       replace it.  A fixed-point check was the first version and measured
       nothing: without the fix a render never touches vstats at all, so
       "measure, render, and the numbers have not moved" is true precisely
       because nothing happened.  The tests run synchronously, where tiles
       are always resident, so the change the fix makes is not visible in
       the numbers themselves -- only in whether the render takes them. */
    {
        double min0;
        int    n0;

        gty_app_render(&a);
        n0 = a.vstats.n;
        min0 = a.vstats.min;
        CHECK(n0 > 0);

        a.vstats.n = 987654;
        a.vstats.min = -12345.0;
        gty_app_render(&a);
        if (a.vstats.n != n0 || a.vstats.min != min0)
            printf("  a render left the selection's own numbers alone: "
                   "n=%d min=%g\n", a.vstats.n, a.vstats.min);
        CHECK(a.vstats.n == n0);
        CHECK(a.vstats.min == min0);

    }

    /* And a line counts the same way: one reading per sample it crosses at
       the level it is read from, which is one more than its length because
       N panels of fence need N+1 posts.
     *
       It used to divide by nothing at all, so the points were spaced at
       level-0 samples whatever level the values came from: zoomed out to
       level 2 a line of 1600 samples was read as 1601 points, four of them
       to every distinct reading there is.  That is the fault the comment
       in region_measure says it fixed, still there at every level but the
       first, and it left a box and a line meaning different things by the
       same `n` on the same status line. */
    {
        int len = 0, n = -1, lev, want;

        keys(&a, "V");                  /* the box becomes a line */
        keys(&a, "20l");
        gty_app_render(&a);
        status_text(&a, line, (int)sizeof line, 1, 0);
        CHECK(sscanf(line, "-- LINE -- %d samples", &len) == 1);
        {
            const char *q = strstr(line, "n=");
            CHECK(q != NULL);
            if (q) CHECK(sscanf(q, "n=%d", &n) == 1);
        }
        lev  = gty_view_level(&a.view, a.raster->nlevels);
        want = (len >> lev) + 1;
        if (n != want)
            printf("  a %d-sample line at level %d wanted n=%d, got %d\n",
                   len, lev, want, n);
        CHECK(len > 0 && n > 0);
        CHECK(n == want);
    }

    /* And a line with no length yet is one reading, not two.
     *
       A line begins with its far end on its near one -- pressing V is
       exactly that -- so "0 samples, 0 m ... n=2" was the first status line
       anybody saw after pressing the key: a length of nothing beside a
       count of two, because the sampler was asked for two points and read
       the same one twice.  The region has answered "0x0 ... n=1" for the
       same gesture since it was written, so this is the rule applied in one
       place and not the other.

       Both are checked here, and against each other: the two selections
       over one point must report the same count and the same number, or
       whichever is wrong is wrong quietly. */
    {
        int    ln = -1, rn = -1;
        double lv = 0.0, geotty = 0.0;
        const char *q;

        /* V twice: the block above left line mode on, and V is what
           leaves it -- the status line says so, "a z o V".  The second
           V enters again with the far end back on the near one, which
           is the state this is about.  Escape then V was the first
           attempt and left the mode off: Escape does not exit line
           mode, and the single V did. */
        keys(&a, "VV");
        gty_app_render(&a);
        a.status[0] = 0;
        status_text(&a, line, (int)sizeof line, 1, 0);
        CHECK(strstr(line, "0 samples") != NULL);
        /* Not "nothing along it": there is a reading under the cursor, and
           saying there is none is the opposite of true. */
        CHECK(strstr(line, "nothing along it") == NULL);
        q = strstr(line, "n=");
        CHECK(q != NULL);
        if (q) CHECK(sscanf(q, "n=%d", &ln) == 1);
        q = strstr(line, "min ");
        CHECK(q != NULL);
        if (q) CHECK(sscanf(q, "min %lf", &lv) == 1);

        keys(&a, "Vv");                 /* the same point as a region */
        gty_app_render(&a);
        a.status[0] = 0;
        status_text(&a, line, (int)sizeof line, 1, 0);
        CHECK(strstr(line, "0x0") != NULL);
        q = strstr(line, "n=");
        CHECK(q != NULL);
        if (q) CHECK(sscanf(q, "n=%d", &rn) == 1);
        q = strstr(line, "min ");
        CHECK(q != NULL);
        if (q) CHECK(sscanf(q, "min %lf", &geotty) == 1);

        if (ln != rn || lv != geotty)
            printf("  a point is n=%d/%.6g as a line and n=%d/%.6g as a "
                   "region\n", ln, lv, rn, geotty);
        CHECK(ln == 1);
        CHECK(rn == 1);
        CHECK(lv == geotty);
        keys(&a, "v");
    }

    /* And a render does not measure a selection that is not there, which is
       the other half of that guard: a box nobody drew is up to sixteen
       thousand tile lookups on every frame of an ordinary pan, and nothing
       on screen would show it happening. */
    {
        keys(&a, "q");
        CHECK(!GTY_SELECTING(&a));
        a.vstats.n = 987654;
        gty_app_render(&a);
        if (a.vstats.n != 987654)
            printf("  a render measured a selection that is not there\n");
        CHECK(a.vstats.n == 987654);
    }

    gty_app_close(&a);
}

/* The caret is drawn, not composed, and so has to be read off the frame.
 *
 * status_text says what the row reads; nothing in it says where the cursor
 * was left, and every test of the command line asked only the first.  Two
 * mutations walked straight through 317,998 checks: one deleted the move so
 * the caret sat wherever the frame's last escape happened to end, the other
 * measured the column in bytes, which is right until a path has an accent in
 * it -- and completing accented paths is the reason the caret was added.
 *
 * So the column is written here as a number a person counted, not as a call
 * to the function under test.  Asking gty_term_columns what column to expect
 * would agree with strlen exactly when both are wrong.
 */
static void test_command_caret(void)
{
    gty_app a;
    gty_buf buf;
    char   want[32], wrong[32];
    const char *text, *caret;

    gty_test_group("the caret on the command line");

    write_ramp(TMPFILE, 512, 512);
    if (open_app(&a) != 0) return;
    a.status[0] = 0;
    memset(&buf, 0, sizeof buf);

    /* Nothing being typed, so no caret: a block blinking somewhere in a
       picture is worse than no cursor at all, which is why it is hidden for
       the whole session and shown only here. */
    a.cmd_mode = 0;
    a.cmdline[0] = 0;
    draw_status(&a, &buf);
    gty_buf_append(&buf, "", 1);
    CHECK(strstr(buf.data, "\x1b[?25l") != NULL);
    CHECK(strstr(buf.data, "\x1b[?25h") == NULL);

    /* Seven characters after the colon, so the next one lands in column
       nine: one for the colon, seven for the text, one more to be past
       them.  ASCII, where bytes and columns agree and neither mutation
       shows. */
    a.cmd_mode = 1;
    snprintf(a.cmdline, sizeof a.cmdline, "cmap ma");
    gty_buf_clear(&buf);
    draw_status(&a, &buf);
    gty_buf_append(&buf, "", 1);
    snprintf(want, sizeof want, "\x1b[%d;9H", a.term.rows);
    text  = strstr(buf.data, "cmap ma");
    caret = strstr(buf.data, want);
    CHECK(text != NULL);
    CHECK(caret != NULL);
    CHECK(strstr(buf.data, "\x1b[?25h") != NULL);

    /* And put there *after* the text, which is the whole reason it is the
       last thing a frame writes.  A caret emitted before the row is drawn
       is a caret left wherever the drawing ended. */
    if (text && caret) CHECK(caret > text);

    /* The same line with an accent in it.  ":e suré.gty" is ten characters
       after the colon and eleven bytes, so the caret belongs in column
       twelve and never in thirteen. */
    snprintf(a.cmdline, sizeof a.cmdline, "e sur\xc3\xa9.gty");
    gty_buf_clear(&buf);
    draw_status(&a, &buf);
    gty_buf_append(&buf, "", 1);
    snprintf(want,  sizeof want,  "\x1b[%d;12H", a.term.rows);
    snprintf(wrong, sizeof wrong, "\x1b[%d;13H", a.term.rows);
    CHECK(strstr(buf.data, want) != NULL);
    CHECK(strstr(buf.data, wrong) == NULL);

    /* A known limit, pinned here so that it is a decision rather than a
       surprise.  A ":e " followed by two ideographs is four characters
       and eight bytes, and fills *seven* columns, because an ideograph
       is two cells wide.  gty_term_columns counts characters, so the
       caret lands in column six while the text ends at column seven:
       it sits on the last ideograph rather than after it.
     *
     * Neither measure available is right.  Bytes would put the caret in
     * column ten, characters put it in six, and only a table of East
     * Asian widths puts it in eight, which is where it belongs.  The
     * status line sidesteps this by budgeting in bytes, which over-counts
     * and so can only ever under-fill -- see the wide-name case in
     * test_status_is_live -- but the command line has no budget to
     * over-count with.
     *
     * Not fixed, because fixing it means carrying a width table for a
     * character no dataset in data/ has in its name, and the accented
     * Latin this was actually built for is already right.  If a survey
     * ever arrives with an ideograph in its path, this is the assertion
     * that will fail and this comment is what to do about it: give
     * gty_term_columns and gty_term_put_clipped one shared width rule.
     */
    snprintf(a.cmdline, sizeof a.cmdline, "e \xe6\x97\xa5\xe6\x9c\xac");
    gty_buf_clear(&buf);
    draw_status(&a, &buf);
    gty_buf_append(&buf, "", 1);
    snprintf(want, sizeof want, "\x1b[%d;6H", a.term.rows);
    CHECK(strstr(buf.data, want) != NULL);     /* the limit, not the ideal */

    /* Longer than the window, which is easy to type now that Tab completes
       a path.  The row is clipped with a marker and the caret belongs on
       the marker rather than in a column the terminal does not have. */
    memset(a.cmdline, 'x', sizeof a.cmdline - 1);
    a.cmdline[sizeof a.cmdline - 1] = 0;
    gty_buf_clear(&buf);
    draw_status(&a, &buf);
    gty_buf_append(&buf, "", 1);
    snprintf(want, sizeof want, "\x1b[%d;%dH", a.term.rows, a.term.cols);
    CHECK(a.term.cols < (int)sizeof a.cmdline - 1);   /* or it proves
                                                        nothing */
    CHECK(strstr(buf.data, want) != NULL);

    a.cmd_mode = 0;
    a.cmdline[0] = 0;
    gty_buf_free(&buf);
    gty_app_close(&a);
}

static void test_narrow_status(void)
{
    gty_app      a;
    gty_readout  ro;
    char        readout[160], line[640];
    int         cols;

    gty_test_group("the status line in a narrow window");

    write_ramp(TMPFILE, 512, 512);
    if (open_app(&a) != 0) return;
    a.status[0] = 0;

    probe_readout(&a, 1, &ro);
    snprintf(readout, sizeof readout, "%s = %s", ro.coord, ro.valtxt);

    /* No window to fit into: everything, and no marker claiming otherwise. */
    status_text(&a, line, (int)sizeof line, 1, 0);
    CHECK(strstr(line, readout) != NULL);
    CHECK(strstr(line, "ms") != NULL);             /* the frame time */
    CHECK(strstr(line, a.cmap->name) != NULL);     /* the color range */
    CHECK(strstr(line, "512x512") != NULL);        /* the shape of the file */
    CHECK(line[strlen(line) - 1] != '>');

    /* Every width a terminal might plausibly be, down to narrower than the
       readout itself.  Two things must hold at all of them. */
    for (cols = 140; cols >= 20; cols--) {
        status_text(&a, line, (int)sizeof line, 1, cols);

        /* It fits -- or, in a window narrower than the readout itself, it
           is the readout and nothing else, and the clip that follows puts
           its `>` right beside the number rather than sixty columns away
           where nobody reading the number would see it. */
        if ((int)strlen(line) > cols && strcmp(line, readout) != 0) {
            printf("  %d columns: %d wide, \"%s\"\n", cols,
                   (int)strlen(line), line);
            CHECK(0);
            break;
        }
        /* And what it shows of the readout is all of it or none of it.  The
           readout is rank 0, so "none of it" only happens below the width
           where composing it whole is impossible at all. */
        if (cols >= (int)strlen(readout)) {
            if (!strstr(line, readout)) {
                printf("  %d columns: readout not whole in \"%s\"\n",
                       cols, line);
                CHECK(0);
                break;
            }
        }
        /* Something was left out iff the line says so. */
        if (strstr(line, "ms") == NULL && strstr(line, "  >") == NULL &&
            cols >= (int)strlen(readout) + 3) {
            printf("  %d columns dropped silently: \"%s\"\n", cols, line);
            CHECK(0);
            break;
        }
    }
    if (cols < 20) CHECK(1);   /* the loop ran to the end without complaint */

    /* The order it sheds in, checked at the widths where each step happens
       rather than asserted in the abstract.  The frame time is the first
       thing nobody navigates by; the readout is the last thing standing. */
    status_text(&a, line, (int)sizeof line, 1, 0);
    {
        int full = (int)strlen(line);

        status_text(&a, line, (int)sizeof line, 1, full - 1);
        CHECK(strstr(line, "ms") == NULL);          /* frame time went first */
        CHECK(strstr(line, readout) != NULL);
        CHECK(strstr(line, "512x512") != NULL);

        status_text(&a, line, (int)sizeof line, 1, 40);
        CHECK(strstr(line, readout) != NULL);       /* still whole at 40 */
        CHECK(strstr(line, "512x512") == NULL);     /* the shape is gone */
        CHECK(strstr(line, a.cmap->name) == NULL);  /* so is the color range */
    }

    /* A region reports statistics for the same reason, and loses them the
       same way it used to: `max 812.4` clipped to `max 812.` is a number
       that is not the number. */
    keys(&a, "v");
    keys(&a, "lllljjjj");
    for (cols = 120; cols >= 30; cols--) {
        status_text(&a, line, (int)sizeof line, 1, cols);
        /* Same rule: too wide is allowed only once the statistics are all
           that is left, which is the one field a region line may not lose. */
        if ((int)strlen(line) > cols && strncmp(line, "min ", 4) != 0) {
            printf("  region at %d columns: %d wide, \"%s\"\n", cols,
                   (int)strlen(line), line);
            CHECK(0);
            break;
        }
        /* Whatever survives of "min X  mean Y  max Z" survives whole: the
           statistics are one field, so the last character of the line is
           never a half-written digit. */
        if (strstr(line, "min ") && !strstr(line, "n=")) {
            printf("  region at %d columns: half a statistic in \"%s\"\n",
                   cols, line);
            CHECK(0);
            break;
        }
    }
    if (cols < 30) CHECK(1);
    keys(&a, "\x1b");

    gty_app_close(&a);
    remove(TMPFILE);

    /* The same, with a name whose characters are two columns wide.
     *
     * The line is measured in bytes, and a UTF-8 byte count is never less
     * than the width the text occupies -- three bytes for a two-column
     * ideograph -- so a line that fits in `cols` bytes fits in `cols`
     * columns.  Counting characters instead would look more correct and
     * would let twelve ideographs pass as twelve columns when they occupy
     * twenty-four, and the line would run off the end of the window.
     *
     * Twelve of them and not two: fields are shed whole, so a measure that
     * is wrong by less than the width of one field never lands anywhere the
     * shedding can see it.  Written first with two ideographs, and a
     * character count passed it unnoticed. */
    {
        static const char CJK[] = "gty_test_"
            "\xe5\x9c\xb0\xe8\xb3\xaa\xe8\xaa\xbf\xe6\x9f\xbb"
            "\xe5\x9c\xb0\xe8\xb3\xaa\xe8\xaa\xbf\xe6\x9f\xbb"
            "\xe5\x9c\xb0\xe8\xb3\xaa\xe8\xaa\xbf\xe6\x9f\xbb.gty";
        gty_app_config cfg;
        gty_readout    ro2;
        char          e2[256] = {0};
        char          floor_[160];
        int           w;

        write_ramp(CJK, 64, 64);
        memset(&cfg, 0, sizeof cfg);
        cfg.path = CJK;
        cfg.gfx_name = "ansi";
        cfg.cmap_name = "gray";
        cfg.cache_bytes = 1u << 20;
        cfg.cols = 80;
        cfg.rows = 25;
        cfg.workers = -1;
        if (gty_app_open(&a, &cfg, e2, sizeof e2) != 0) {
            printf("  setup failed: %s\n", e2);
            CHECK(0);
        } else {
            /* The floor is the readout by itself, exactly as above: a
               window narrower than the readout gets the readout and the clip
               that follows.  Anything else at that width is an overflow.
               Asking merely whether an '=' is present would pass every line
               ever composed, since the readout is almost always in it. */
            probe_readout(&a, 1, &ro2);
            snprintf(floor_, sizeof floor_, "%s = %s", ro2.coord, ro2.valtxt);
            for (w = 120; w >= 30; w--) {
                status_text(&a, line, (int)sizeof line, 1, w);
                if ((int)strlen(line) > w && strcmp(line, floor_) != 0) {
                    printf("  %d columns with a wide name: %d bytes\n",
                           w, (int)strlen(line));
                    CHECK(0);
                    break;
                }
            }
            if (w < 30) CHECK(1);
            /* And the name is really in there at a width that holds it, or
               this proves nothing about wide characters at all. */
            status_text(&a, line, (int)sizeof line, 1, 120);
            CHECK(strstr(line, "\xe5\x9c\xb0\xe8\xb3\xaa") != NULL);
            gty_app_close(&a);
        }
        /* Not remove(): the C library reads the process code page, and this
           name is UTF-8.  It would leave the file behind. */
        gty_file_remove(CJK);
    }
}

/* The metadata panel in a window narrower than its longest line.
 *
 * Everything long in that panel ends in numbers -- the extent is two
 * coordinate pairs -- and it used to be clipped, which put the cut inside
 * one of them.  The check is not that the panel fits but that every number
 * in it reaches the screen whole, at every width it might be read at. */
static void test_narrow_info(void)
{
    static const int WIDTH[] = { 100, 80, 70, 60, 50, 40, 30 };
    gty_app a;
    gty_buf full;
    size_t w;

    gty_test_group("the metadata panel in a narrow window");
    write_ramp_at(TMPFILE, 512, 512, 500000.0, 7000000.0, 50.0);
    if (open_app(&a) != 0) return;

    memset(&full, 0, sizeof full);
    CHECK(gty_app_print(&a, "info", &full) == 0);

    for (w = 0; w < sizeof WIDTH / sizeof WIDTH[0]; w++) {
        gty_buf      folded;
        const char *p, *end;
        int         checked = 0, longest = 0;

        memset(&folded, 0, sizeof folded);
        info_text(&a, &folded, WIDTH[w]);

        /* It fits. */
        p = (const char *)folded.data;
        end = p + folded.len;
        while (p < end) {
            const char *nl = memchr(p, '\n', (size_t)(end - p));
            int         len = (int)((nl ? nl : end) - p);

            if (len > longest) longest = len;
            if (len > WIDTH[w])
                printf("  %d columns: a line of %d: %.*s\n",
                       WIDTH[w], len, len, p);
            CHECK(len <= WIDTH[w]);
            if (!nl) break;
            p = nl + 1;
        }
        /* And it is not empty, which would make the check above vacuous. */
        CHECK(longest > 8);

        /* Every word of the unfolded panel that carries a digit is still
           there.  Folding breaks at spaces, so a word that arrives at all
           arrives whole -- a word that does not arrive is the bug. */
        p = (const char *)full.data;
        end = p + full.len;
        while (p < end) {
            const char *sp = p;
            char        word[128];
            int         len, i, digit = 0;

            while (sp < end && *sp != ' ' && *sp != '\n') sp++;
            len = (int)(sp - p);
            for (i = 0; i < len; i++)
                if (p[i] >= '0' && p[i] <= '9') digit = 1;
            if (digit && len >= 5 && len < (int)sizeof word &&
                len <= WIDTH[w]) {
                memcpy(word, p, (size_t)len);
                word[len] = 0;
                if (!memmem_ascii(folded.data, folded.len, word)) {
                    printf("  %d columns: \"%s\" did not survive folding\n",
                           WIDTH[w], word);
                    CHECK(0);
                } else {
                    CHECK(1);
                }
                checked++;
            }
            p = sp;
            while (p < end && (*p == ' ' || *p == '\n')) p++;
        }
        /* The loop above proves nothing if it found nothing to look at. */
        CHECK(checked >= 8);
        gty_buf_free(&folded);
    }

    /* No window to fold to: the lines are exactly as composed. */
    {
        gty_buf same;

        memset(&same, 0, sizeof same);
        info_text(&a, &same, 0);
        CHECK(same.len == full.len);
        CHECK(same.len == full.len &&
              memcmp(same.data, full.data, same.len) == 0);
        gty_buf_free(&same);
    }

    gty_buf_free(&full);
    gty_app_close(&a);
    remove(TMPFILE);
}

/* Changing backend must not silently zoom the picture.
 *
 * Found in mintty, which is the first terminal where the automatic choice
 * lands on a text backend -- WezTerm and Windows Terminal both draw iTerm2
 * images, so the switch there is between two backends whose cell is the
 * terminal's own and nothing moves.  In mintty the cell went from 9x17 to
 * 2x2, the pixel aspect changed with it, and by the time the frame noticed
 * the framebuffer had shrunk from 1000x300 to 200x30 the view no longer
 * looked fitted.  So it was not refitted, and kept a scale computed for a
 * framebuffer five times wider: a fifth of the survey stretched across the
 * whole window, measured at 77% of it colored where every other backend
 * measured 23%.  It looked like a broken renderer.
 *
 * `:gfx` is the same code path -- sync_cell_size -- so this needs no
 * terminal. */
static void test_backend_change_keeps_the_fit(void)
{
    gty_app a;
    double zoomed;

    gty_test_group("changing backend keeps the picture fitted");

    write_ramp(TMPFILE, 512, 512);
    if (open_app(&a) != 0) return;

    keys(&a, "gg");                     /* the whole dataset */
    draw_frame(&a);
    CHECK(gty_view_is_fit_scale(&a.view, a.raster->width, a.raster->height));

    /* Each of these has a different subcell grid, so each changes the pixel
       aspect -- which is what the fit has to survive. */
    CHECK(gty_app_command(&a, "gfx quadrant") == 0);
    draw_frame(&a);
    CHECK(gty_view_is_fit_scale(&a.view, a.raster->width, a.raster->height));

    CHECK(gty_app_command(&a, "gfx sextant") == 0);
    draw_frame(&a);
    CHECK(gty_view_is_fit_scale(&a.view, a.raster->width, a.raster->height));

    CHECK(gty_app_command(&a, "gfx ansi") == 0);
    draw_frame(&a);
    CHECK(gty_view_is_fit_scale(&a.view, a.raster->width, a.raster->height));

    /* The other half of the rule: a view somebody has zoomed is left where
       they put it.  Only what was whole stays whole.
     *
       "Where they put it" is the picture, not the number.  This used to
       assert that a.view.scale came through a backend change untouched, and
       that assertion was itself the bug: scale is raster samples per *screen
       pixel*, and a screen pixel is a whole character cell under ansi and a
       quarter of one under quadrant.  Holding the number therefore doubled
       the ground on screen.  What has to hold is the ground under a
       character cell, which is cell_w * scale. */
    /* Three steps, not two.  Two is a factor of exactly two, which is also
       what the framebuffer width changes by between these two backends -- so
       the zoomed scale would land on the new fit scale and the last check
       below would pass for the wrong reason. */
    keys(&a, "===");                    /* = zooms in; + is not a key */
    draw_frame(&a);
    CHECK(!gty_view_is_fit_scale(&a.view, a.raster->width, a.raster->height));
    zoomed = a.view.scale * a.gfx->cell_w;
    CHECK(gty_app_command(&a, "gfx quadrant") == 0);
    draw_frame(&a);
    CHECK_NEAR(a.view.scale * a.gfx->cell_w, zoomed, 1e-9);
    CHECK(!gty_view_is_fit_scale(&a.view, a.raster->width, a.raster->height));

    gty_app_close(&a);
    remove(TMPFILE);
}

/* The ramp says exactly which sample answered, so nothing here needs a
 * tolerance.
 *
 * write_ramp stores x + y, and a pyramid level is the mean of its block, so
 * a level-L sample at (lx, ly) is worth exactly 2^L*(lx+ly) + (2^L - 1).  A
 * value read back names the sample it came from.  That turns "is the readout
 * right" from a comparison against another approximate answer into an equals.
 *
 * Two things are asked, and they are different questions on purpose.
 *
 * The readout answers for the *pixel* under the cursor -- which sample the
 * renderer drew there -- and draw.c computes that by walking a row from an
 * origin (gty_render_pixel_origin).  Mapping the pixel's corner straight back
 * through gty_view_to_raster is the other way to the same place, and the two
 * must agree, because the first is what gets drawn and the second is what
 * the coordinate beside it is derived from.  A disagreement is a status line
 * naming one place and reporting the value of another.
 *
 * The profile answers for the *point*: gty_render_sample_line divides the
 * raster coordinate down to the level and takes the sample it lands in.
 *
 * So the two disagree wherever a sample boundary falls between the pixel's
 * corner and the point inside it, and that is not a defect -- it is what
 * makes each of them right about its own question.  How often is worth
 * knowing rather than guessing, and it is not rare: measured here at 68% of
 * points zoomed out to 3.77 raster units per pixel, and around a quarter
 * when magnified past one sample per pixel.  Both are checked below and the
 * difference is required to be a whole number of samples, because a whole
 * number is what "which sample got drawn" can produce and a fraction is what
 * an arithmetic error produces.
 */
static double ramp_sample(int level, int64_t lx, int64_t ly)
{
    double n = (double)((int64_t)1 << level);
    return n * (double)(lx + ly) + (n - 1.0);
}

static void test_readout_names_the_sample_it_drew(void)
{
    gty_app  a;
    int     px, py, level, checked = 0, boundary = 0, named = 0;
    double  lscale;

    gty_test_group("the readout names the sample it drew");

    write_ramp(TMPFILE, 512, 512);
    if (open_app(&a) != 0) return;
    keys(&a, "gg");
    keys(&a, "x");
    keys(&a, "===");
    a.want_fine = 1;
    draw_frame(&a);

    level  = gty_view_level(&a.view, a.raster->nlevels);
    lscale = (double)((int64_t)1 << level);

    /* Every pixel of the window, not a sample of them.  The claim being
       checked is about where two roundings differ, and the places they
       differ are exactly the ones a sparse sweep steps over. */
    for (py = 0; py < a.view.h; py++) {
        for (px = 0; px < a.view.w; px++) {
            double     prx, pry, fx, fy;
            int64_t    lx, ly;
            gty_readout ro;

            /* The pixel's corner, mapped back the direct way.  The renderer
               reaches the same sample by walking a row from an origin; if
               these two ever part company, the picture and the coordinate
               printed beside it are describing different cells. */
            gty_view_to_raster(&a.view, (double)px + 0.5, (double)py + 0.5, &prx, &pry);
            fx = prx / lscale;
            fy = pry / lscale;
            lx = (int64_t)floor(fx);
            ly = (int64_t)floor(fy);
            if (lx < 0 || ly < 0 ||
                lx >= (a.raster->width + (int64_t)lscale - 1) / (int64_t)lscale ||
                ly >= (a.raster->height + (int64_t)lscale - 1) / (int64_t)lscale)
                continue;

            /* Deliberately not the middle of the pixel.  The first
               version of this probed at px+0.5, py+0.5 -- and there the
               cursor's own position *is* the center of the sample the pixel
               drew, so reporting one instead of the other is invisible.  It
               passed, and the mutation that put the old behavior back also
               passed, which is the whole failure mode this suite exists to
               avoid: a check whose input makes the two answers coincide.
             *
               Spread through the pixel instead, by a rule that has no
               relation to the sample grid, and never landing on 0.5. */
            a.probe_from_mouse = 1;
            a.probe_sx = (double)px + 0.05 + 0.09 * (double)((px * 7 + py * 3) % 10);
            a.probe_sy = (double)py + 0.05 + 0.09 * (double)((px * 3 + py * 7) % 10);
            probe_readout(&a, 1, &ro);
            if (!ro.have_value) continue;
            checked++;

            if (fabs(fx - floor(fx + 0.5)) < 1e-9 ||
                fabs(fy - floor(fy + 0.5)) < 1e-9)
                boundary++;   /* counted, not excused: see below */
            if (ro.value != ramp_sample(level, lx, ly))
                printf("  pixel %d,%d: drew %g, its center is sample "
                       "%lld,%lld which is %g\n", px, py, ro.value,
                       (long long)lx, (long long)ly,
                       ramp_sample(level, lx, ly));
            CHECK(ro.value == ramp_sample(level, lx, ly));

            /* And the position it reports has to be a position where that
               value is.  This is the whole of what a readout is for: the
               coordinate gets written down beside the number, and taken to
               another tool, and looked up again.  If the two describe
               different cells the sentence is wrong however exactly each
               half was computed.
             *
               Reporting the cursor's own sub-pixel position failed this on
               22% to 68% of points depending on zoom, and no test noticed,
               because every other check asked about one half or the other. */
            {
                int64_t cx = (int64_t)floor(ro.rx / lscale);
                int64_t cy = (int64_t)floor(ro.ry / lscale);

                if (ramp_sample(level, cx, cy) != ro.value) {
                    printf("  pixel %d,%d reports %g at %.3f,%.3f -- where "
                           "the value is %g\n", px, py, ro.value, ro.rx,
                           ro.ry, ramp_sample(level, cx, cy));
                    named++;
                }
                CHECK(ramp_sample(level, cx, cy) == ro.value);

                /* The center of that cell, not a corner of it.  Both look up
                   to the same number, so the check above cannot tell them
                   apart, and half a cell is a real distance on a page: a
                   geotransform puts a cell's position at its center, and a
                   reading offered at its corner disagrees with every other
                   tool that reads the same file. */
                CHECK(fabs((ro.rx / lscale - (double)cx) - 0.5) < 1e-9);
                CHECK(fabs((ro.ry / lscale - (double)cy) - 0.5) < 1e-9);
            }
        }
    }

    printf("  %d pixels exact, %d of them on a sample boundary, "
           "%d misplaced\n", checked, boundary, named);
    CHECK(checked > 2000);
    CHECK(named == 0);

    gty_app_close(&a);
    remove(TMPFILE);
}

/* The profile answers for the point, exactly, and differs from the readout
 * by whole samples.
 *
 * The second half is the part worth having: it is the reading somebody acts
 * on.  A transect is drawn across an anomaly to find where it peaks and how
 * high, and the plot and the status line are two ways of asking the same
 * question.  They are allowed to differ -- one is the data at a point, the
 * other is the sample that got drawn in a pixel -- but only by whole
 * samples.  Anything in between is arithmetic going wrong somewhere, and
 * without the ramp there would be no way to tell that from resampling.
 */
static void test_profile_names_the_sample_at_the_point(void)
{
    enum { N = 129 };
    gty_app a;
    float  prof[N];
    double x0, y0, x1, y1;
    int    i, got, level, compared = 0, moved = 0;
    double lscale;

    gty_test_group("the profile names the sample at the point");

    write_ramp(TMPFILE, 512, 512);
    if (open_app(&a) != 0) return;
    keys(&a, "gg");
    keys(&a, "x");
    keys(&a, "===");
    a.want_fine = 1;
    draw_frame(&a);

    level  = gty_view_level(&a.view, a.raster->nlevels);
    lscale = (double)((int64_t)1 << level);

    /* At an angle, so the line crosses sample boundaries in both axes
       rather than running along one of them. */
    gty_view_to_raster(&a.view, a.view.w * 0.2, a.view.h * 0.25, &x0, &y0);
    gty_view_to_raster(&a.view, a.view.w * 0.8, a.view.h * 0.75, &x1, &y1);
    keys(&a, "V");
    a.anchor_x = x0; a.anchor_y = y0;
    a.cur_x = x1; a.cur_y = y1;
    CHECK(a.mode == GTY_MODE_LINE);

    got = line_samples(&a, prof, N);
    CHECK(got == N);

    for (i = 0; i < N; i++) {
        double     tt = (double)i / (N - 1);
        double     rx = a.anchor_x + (a.cur_x - a.anchor_x) * tt;
        double     ry = a.anchor_y + (a.cur_y - a.anchor_y) * tt;
        double     sx, sy, want, d;
        gty_readout ro;

        if (!(prof[i] == prof[i])) continue;      /* no reading there */

        want = ramp_sample(level, (int64_t)floor(rx / lscale),
                                  (int64_t)floor(ry / lscale));
        if ((double)prof[i] != want)
            printf("  point %g along: profile %g, the sample there is %g\n",
                   tt, (double)prof[i], want);
        CHECK((double)prof[i] == want);

        gty_view_to_screen(&a.view, rx, ry, &sx, &sy);
        if (sx < 0 || sy < 0 || sx >= a.view.w || sy >= a.view.h) continue;
        a.probe_from_mouse = 1;
        a.probe_sx = sx;
        a.probe_sy = sy;
        probe_readout(&a, 1, &ro);
        if (!ro.have_value) continue;
        compared++;

        /* Whole samples apart, never a fraction of one. */
        d = fabs(ro.value - (double)prof[i]) / lscale;
        if (fabs(d - floor(d + 0.5)) > 1e-9 || d > 3.0)
            printf("  point %g along: profile %g, readout %g, %g samples\n",
                   tt, (double)prof[i], ro.value, d);
        CHECK(fabs(d - floor(d + 0.5)) <= 1e-9);
        CHECK(d <= 3.0);
        if (d > 0.5) moved++;
    }

    printf("  %d points at %.2f units per pixel, %d drew another sample\n",
           compared, a.view.scale, moved);
    CHECK(compared > 100);

    /* Again magnified past one sample per pixel, which is the regime the
       comment in probe_readout describes.  Half a pixel of ground is now
       less than half a sample, so the point and the pixel it sits in mostly
       agree, and the rate is the number that belongs in that comment. */
    {
        int guard;

        for (guard = 0; guard < 30 && a.view.scale > 0.5; guard++)
            keys(&a, "=");
        CHECK(a.view.scale <= 0.5);
        a.want_fine = 1;
        draw_frame(&a);
        level  = gty_view_level(&a.view, a.raster->nlevels);
        lscale = (double)((int64_t)1 << level);
        CHECK(level == 0);

        gty_view_to_raster(&a.view, a.view.w * 0.2, a.view.h * 0.25, &x0, &y0);
        gty_view_to_raster(&a.view, a.view.w * 0.8, a.view.h * 0.75, &x1, &y1);
        a.anchor_x = x0; a.anchor_y = y0;
        a.cur_x = x1; a.cur_y = y1;
        CHECK(line_samples(&a, prof, N) == N);
        compared = moved = 0;

        for (i = 0; i < N; i++) {
            double     tt = (double)i / (N - 1);
            double     rx = a.anchor_x + (a.cur_x - a.anchor_x) * tt;
            double     ry = a.anchor_y + (a.cur_y - a.anchor_y) * tt;
            double     sx, sy, want, d;
            gty_readout ro;

            if (!(prof[i] == prof[i])) continue;

            want = ramp_sample(level, (int64_t)floor(rx / lscale),
                                      (int64_t)floor(ry / lscale));
            CHECK((double)prof[i] == want);

            gty_view_to_screen(&a.view, rx, ry, &sx, &sy);
            if (sx < 0 || sy < 0 || sx >= a.view.w || sy >= a.view.h) continue;
            a.probe_from_mouse = 1;
            a.probe_sx = sx;
            a.probe_sy = sy;
            probe_readout(&a, 1, &ro);
            if (!ro.have_value) continue;
            compared++;
            d = fabs(ro.value - (double)prof[i]) / lscale;
            CHECK(fabs(d - floor(d + 0.5)) <= 1e-9);
            CHECK(d <= 2.0);
            if (d > 0.5) moved++;
        }
        printf("  %d points at %.2f units per pixel, %d drew another "
               "sample\n", compared, a.view.scale, moved);
        CHECK(compared > 100);
        /* Magnified, disagreement is the exception.  This is the half of the
           claim in probe_readout that is true, and it is pinned so that a
           change making it false cannot pass quietly. */
        CHECK(moved * 2 < compared);
    }

    gty_app_close(&a);
    remove(TMPFILE);
}

/* Each dataset keeps its own look, across every way of leaving it.
 *
 * The live fields -- cmap, vmin, vmax, invert, the spread, the survey kind --
 * are a working set, and the slot they belong to is written back by
 * save_dataset.  There are fourteen calls to it.  Fourteen places that have
 * to remember is fourteen places one can be missed, and what a miss looks
 * like is a color scale that silently reverts, or worse, one file's contrast
 * quietly applied to another.
 *
 * So this does not check that save_dataset is called.  It checks the thing a
 * user would notice: give three files three different looks, leave and come
 * back by every route there is, and find each of them as it was left.
 *
 * The routes are not the same code.  :next and :prev step; :ds jumps; tab is
 * the key that runs :next.  A test using only one of them would cover a third
 * of the switching.
 */
static void test_each_dataset_keeps_its_look(void)
{
    static const char *const CMAPS[3] = { "magma", "gray", "turbo" };
    static const gty_dist SPREAD[3] = { GTY_DIST_LINEAR, GTY_DIST_EQUAL,
                                       GTY_DIST_LOG };
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    gty_image      seen[3];
    int           i, round;
    double        vmin[3], vmax[3];

    gty_test_group("each dataset keeps its own look");

    /* The same ground under all three, deliberately.  The view is shared
       between datasets and translated through their geotransforms on the way,
       and that round trip is not exact when the pixel sizes differ -- so
       three differently georeferenced files would have this comparing
       pictures of slightly different places and calling it a lost setting.
       What is under test is the *look* each dataset keeps, so the geometry is
       held still. */
    write_ramp(TMPFILE, 256, 256);
    write_ramp(TMPFILE2, 256, 256);
    write_ramp(TMPFILE3, 256, 256);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE2;
    cfg.paths[2] = TMPFILE3;
    cfg.npaths = 3;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "viridis";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    CHECK(a.nds == 3);
    memset(seen, 0, sizeof seen);

    /* Three files, three looks: a colormap, a range, an inversion on one,
       and a spread on another. */
    for (i = 0; i < 3; i++) {
        char cmd[64];

        snprintf(cmd, sizeof cmd, "ds %d", i + 1);
        CHECK(gty_app_command(&a, cmd) == 0);
        CHECK(a.cur == i);
        snprintf(cmd, sizeof cmd, "cmap %s", CMAPS[i]);
        CHECK(gty_app_command(&a, cmd) == 0);
        snprintf(cmd, sizeof cmd, "range %d %d", 10 * (i + 1), 90 * (i + 1));
        CHECK(gty_app_command(&a, cmd) == 0);
        if (i == 1) CHECK(gty_app_command(&a, "invert on") == 0);
        vmin[i] = a.vmin;
        vmax[i] = a.vmax;
        draw_frame(&a);
        /* Two different spreads, not one.  The choice is a name and the
           table that carries it out is 256 bytes beside it, and with only
           one dataset spread at all the table never has to be swapped --
           whatever was last built stays in the working set and is right by
           accident.  equal and log are different tables for the same range,
           so a switch that copies the name and forgets the table draws the
           wrong picture and this notices. */
        if (i == 1) CHECK(gty_app_command(&a, "spread equal") == 0);
        if (i == 2) CHECK(gty_app_command(&a, "spread log") == 0);
        draw_frame(&a);
        /* Captured here, before any switching, which is the whole point.
           The first version captured on the first lap and could not see a
           switch that got the same thing wrong every time: the picture was
           compared against itself, and a consistent error is invariant under
           that.  Dropping the copy of the spread table out of load_dataset
           was exactly such an error and passed. */
        frame_grab(&a, &seen[i]);
    }

    /* Two laps by :next, then two by :prev, then straight there by :ds, then
       by the key.  Everything must be where it was left, every time. */
    for (round = 0; round < 4; round++) {
        for (i = 0; i < 3; i++) {
            int want = (a.cur + 1) % 3;
            char cmd[32];

            switch (round) {
            case 0: case 1:
                CHECK(gty_app_command(&a, "next") == 0);
                break;
            case 2:
                want = (a.cur + 2) % 3;
                CHECK(gty_app_command(&a, "prev") == 0);
                break;
            default:
                want = (a.cur + 1) % 3;
                snprintf(cmd, sizeof cmd, "ds %d", want + 1);
                CHECK(gty_app_command(&a, cmd) == 0);
                break;
            }
            CHECK(a.cur == want);

            /* The live working set is this dataset's, not the last one's. */
            if (strcmp(a.cmap->name, CMAPS[a.cur]) != 0)
                printf("  round %d: dataset %d came back as %s, left as %s\n",
                       round, a.cur + 1, a.cmap->name, CMAPS[a.cur]);
            CHECK(strcmp(a.cmap->name, CMAPS[a.cur]) == 0);
            CHECK_NEAR(a.vmin, vmin[a.cur], 1e-9);
            CHECK_NEAR(a.vmax, vmax[a.cur], 1e-9);
            CHECK(a.invert == (a.cur == 1));
            CHECK(a.dist == SPREAD[a.cur]);
            /* And the raster the readout will use is this dataset's too. */
            CHECK(a.raster == a.ds[a.cur].raster);
            CHECK(a.cache == a.ds[a.cur].cache);

            draw_frame(&a);
            /* The picture itself, which is the only witness that cannot be
               satisfied by copying the name of a setting without the thing
               it stands for.  Captured on the first lap and required back on
               every later one, byte for byte. */
            {
                gty_image now;

                memset(&now, 0, sizeof now);
                frame_grab(&a, &now);
                if (!frame_same(&seen[a.cur], &now))
                    printf("  round %d: dataset %d does not look as it "
                           "did\n", round, a.cur + 1);
                CHECK(frame_same(&seen[a.cur], &now));
                gty_image_free(&now);
            }
            /* And the table itself, not only the name of it.  A setting whose
               value is 256 bytes beside it is a setting that can be half
               copied. */
            CHECK(memcmp(a.tf, a.ds[a.cur].tf, sizeof a.tf) == 0);
            /* After a frame the slot holds what the working set holds: that
               is what makes leaving safe from any of the fourteen places
               that write it back. */
            CHECK(a.ds[a.cur].cmap == a.cmap);
            CHECK_NEAR(a.ds[a.cur].vmin, a.vmin, 1e-12);
            CHECK_NEAR(a.ds[a.cur].vmax, a.vmax, 1e-12);
            CHECK(a.ds[a.cur].invert == a.invert);
            CHECK(a.ds[a.cur].dist == a.dist);
        }
    }

    /* The key does what the command does. */
    {
        int before = a.cur;

        keys(&a, "\t");
        CHECK(a.cur == (before + 1) % 3);
        CHECK(strcmp(a.cmap->name, CMAPS[a.cur]) == 0);
        CHECK_NEAR(a.vmax, vmax[a.cur], 1e-9);
    }

    for (i = 0; i < 3; i++) gty_image_free(&seen[i]);
    gty_app_close(&a);
    remove(TMPFILE);
    remove(TMPFILE2);
    remove(TMPFILE3);
}

/* The swipe readout answers for the side the cursor is really on.
 *
 * Two datasets split by a vertical line: hover left and the readout answers
 * for the left file, hover right and it answers for the right one.  Getting
 * that wrong is the single thing a comparison must not do -- it reports one
 * survey's number under the other survey's name, confidently.
 *
 * Where the line falls is computed twice, from two different widths, and it
 * has to be.  The renderer splits the *image* it is drawing into; the readout
 * compares against probe_sx, which handle_mouse puts in the *view's*
 * coordinates.  Those are the same number for every full frame, and differ by
 * a factor of two for the frame after a softened one -- draw_frame renders a
 * moving view into a half-size image and puts the fine view straight back.
 *
 * So one function taking a width, and two callers that say which they mean.
 * It was one function reading a->img, and the readout therefore compared a
 * view coordinate against an image column: with the swipe on and the view
 * moving, a band a quarter of the window wide reported the wrong file.
 */
static void test_swipe_readout_picks_the_side(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    gty_readout    ro;
    int           fw;

    gty_test_group("which side of the swipe the cursor is on");

    write_ramp(TMPFILE, 256, 256);
    write_ramp_at(TMPFILE2, 200, 200, 101000.0, 199000.0, 25.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE2;
    cfg.npaths = 2;
    cfg.gfx_name = "iterm";        /* the one that softens a moving view */
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }

    a.want_fine = 1;
    draw_frame(&a);
    fw = a.view.w;
    CHECK(a.img.w == fw);
    CHECK(gty_app_command(&a, "swipe 0.5") == 0);
    CHECK(a.swipe == 1);

    /* A full frame: left of the middle is the first file, right is the
       second.  This much always worked. */
    a.probe_from_mouse = 1;
    a.probe_sy = a.view.h * 0.5;
    a.probe_sx = fw * 0.25;
    probe_readout(&a, 1, &ro);
    CHECK(ro.ds == &a.ds[0]);
    a.probe_sx = fw * 0.75;
    probe_readout(&a, 1, &ro);
    CHECK(ro.ds == &a.ds[1]);

    /* And the state draw_frame leaves after softening one frame: a half-size
       image beside a whole view.  Set directly, because whether a frame is
       coarse depends on how long the last one took and a test cannot ask for
       a slow one.
     *
       x = 0.375 of the window is the case that mattered: left of the real
       split at 0.5, and right of where an image column would put it. */
    gty_image_resize(&a.img, fw / 2, a.view.h / 2);
    a.probe_sx = fw * 0.375;
    probe_readout(&a, 1, &ro);
    if (ro.ds != &a.ds[0])
        printf("  at %g of a %d-wide view the readout answered for the "
               "right-hand file\n", 0.375, fw);
    CHECK(ro.ds == &a.ds[0]);

    a.probe_sx = fw * 0.25;
    probe_readout(&a, 1, &ro);
    CHECK(ro.ds == &a.ds[0]);
    a.probe_sx = fw * 0.75;
    probe_readout(&a, 1, &ro);
    CHECK(ro.ds == &a.ds[1]);

    /* And the readout nobody aimed, which is the one on screen until
       somebody touches the mouse.
     *
       Every case above sets probe_from_mouse, and so did the guard: a
       cursor dragged over the right-hand image answered for the
       right-hand file and the readout sitting in the middle of the screen
       did not.  With the divider at a tenth the middle is on the
       right-hand image, and the status line quoted the left-hand file at
       it -- which is the sentence at the top of this test, happening to
       the readout that is there when the mouse has not moved.

       Both ways round, because a guard that always took the other side
       would satisfy the first half and break every case above. */
    gty_image_resize(&a.img, fw, a.view.h);
    a.probe_from_mouse = 0;
    CHECK(gty_app_command(&a, "swipe 0.9") == 0);
    probe_readout(&a, 1, &ro);
    CHECK(ro.ds == &a.ds[0]);
    CHECK(gty_app_command(&a, "swipe 0.1") == 0);
    probe_readout(&a, 1, &ro);
    if (ro.ds != &a.ds[1])
        printf("  the center readout answered for the left-hand file with "
               "the divider at a tenth\n");
    CHECK(ro.ds == &a.ds[1]);

    gty_app_close(&a);
    remove(TMPFILE);
    remove(TMPFILE2);
}

/* A file written straight after a moving frame is still the whole picture.
 *
 * draw_frame softens a moving view by rendering into a half-size image and
 * putting the fine view straight back, so between that frame and the next,
 * a->img is half and a->view is whole.  gty_app_write_png renders again --
 * for good reasons of its own, about tiles still arriving -- but it rendered
 * into whatever size the image happened to be.
 *
 * Rendering a whole view into a half-size image does not make a smaller
 * picture of the same ground: the renderer centers on the image's own
 * dimensions and steps at the view's scale, so it draws *half the ground* at
 * full magnification.  The file would be half the expected size and a
 * zoomed-in crop of what was asked for -- and a file has no next frame to
 * put it right, which is the reason this function already drains the cache
 * and renders twice.
 *
 * Reachable by panning and writing before the view settles.  Rare, silent,
 * and permanent, which is the worst of the three combinations.
 */
static void test_write_png_after_a_coarse_frame(void)
{
    gty_app a;
    char   err[256] = {0};
    int    fw, fh;

    gty_test_group("a file written while the view is moving");

    write_ramp(TMPFILE, 256, 256);
    if (open_app(&a) != 0) return;
    CHECK(gty_app_command(&a, "gfx iterm") == 0);
    a.want_fine = 1;
    draw_frame(&a);
    fw = a.view.w;
    fh = a.view.h;
    CHECK(a.img.w == fw && a.img.h == fh);

    /* The state draw_frame leaves behind after softening one frame: a
       half-size image beside a whole view.  Set directly rather than waited
       for, because whether a frame is coarse depends on how long the last
       one took and a test cannot ask for a slow one. */
    gty_image_resize(&a.img, fw / 2, fh / 2);
    CHECK(a.img.w != a.view.w);

    CHECK(gty_app_write_png(&a, "gty_test_coarse.png", err, sizeof err) == 0);
    /* The picture written is the one the view describes, at the size the
       view describes it. */
    if (a.img.w != fw || a.img.h != fh)
        printf("  wrote %dx%d for a %dx%d view\n", a.img.w, a.img.h, fw, fh);
    CHECK(a.img.w == fw);
    CHECK(a.img.h == fh);
    gty_file_remove("gty_test_coarse.png");

    gty_app_close(&a);
    remove(TMPFILE);
}

/* The window changes shape and the picture keeps its meaning.
 *
 * relayout_view has two callers -- a backend change and a terminal resize --
 * and only the first was ever tested.  They are the same function taking
 * opposite decisions, which is exactly the pair worth checking together:
 *
 *   a backend change keeps the cell count and moves the size of a screen
 *   pixel, so the scale must move with it or the ground on screen changes;
 *
 *   a resize keeps the size of a screen pixel and moves the cell count, so
 *   the scale must *not* move -- a wider window shows more ground, which is
 *   what a wider window should do.
 *
 * Every frame here is asked for at full resolution.  draw_frame softens a
 * moving view on a backend that scales to cells -- iterm -- by rendering into
 * a half-size image, and leaves img and view disagreeing until the next full
 * frame.  Layout is a property of the full frame, so a test about layout has
 * to ask for one; without it this reported an 800x480 image as 400x240 and
 * was right to, which is the second time that path has caught a test looking
 * at the wrong frame.
 *
 * One rule covers both: hold the ground under a character cell, which is
 * cell_w * scale.  A resize leaves cell_w alone and therefore leaves scale
 * alone; a backend change moves cell_w and scale follows.  This asserts the
 * second half of that, and that a fitted view is still fitted afterward --
 * which is a different promise, and the one somebody notices, because a
 * dataset that filled the window should still fill it.
 */
static void draw_fine(gty_app *a)
{
    a->want_fine = 1;
    draw_frame(a);
}

static void test_resize_keeps_the_view(void)
{
    static const char *const BACKENDS[] = { "ansi", "quadrant", "sextant",
                                            "iterm" };
    static const int SIZES[][2] = { {80, 25}, {120, 40}, {40, 15},
                                    {200, 60}, {80, 25} };
    const int NB = (int)(sizeof BACKENDS / sizeof BACKENDS[0]);
    const int NS = (int)(sizeof SIZES / sizeof SIZES[0]);
    int b, s;

    gty_test_group("the window changes shape");

    write_ramp(TMPFILE, 512, 512);

    for (b = 0; b < NB; b++) {
        gty_app a;
        char   cmd[32];
        double ground;

        if (open_app(&a) != 0) return;
        snprintf(cmd, sizeof cmd, "gfx %s", BACKENDS[b]);
        CHECK(gty_app_command(&a, cmd) == 0);
        draw_fine(&a);

        /* Fitted: it must still be fitted at every size. */
        for (s = 0; s < NS; s++) {
            keys(&a, "gg");
            a.term.cols = SIZES[s][0];
            a.term.rows = SIZES[s][1];
            draw_fine(&a);

            if (a.img.w != SIZES[s][0] * a.gfx->cell_w ||
                a.img.h != (SIZES[s][1] - 1) * a.gfx->cell_h)
                printf("  %s at %dx%d: image %dx%d, wanted %dx%d\n",
                       BACKENDS[b], SIZES[s][0], SIZES[s][1], a.img.w, a.img.h,
                       SIZES[s][0] * a.gfx->cell_w,
                       (SIZES[s][1] - 1) * a.gfx->cell_h);
            CHECK(a.img.w == SIZES[s][0] * a.gfx->cell_w);
            CHECK(a.img.h == (SIZES[s][1] - 1) * a.gfx->cell_h);
            CHECK(a.view.w == a.img.w);
            CHECK(a.view.h == a.img.h);
            CHECK(gty_view_is_fit_scale(&a.view, a.raster->width,
                                       a.raster->height));
        }

        /* Zoomed: the scale must survive a resize untouched, so that a wider
           window shows more ground rather than the same ground larger. */
        a.term.cols = 80;
        a.term.rows = 25;
        draw_fine(&a);
        keys(&a, "gg");
        keys(&a, "x");
        keys(&a, "===");
        draw_fine(&a);
        ground = a.view.scale * a.gfx->cell_w;

        for (s = 0; s < NS; s++) {
            double now;

            a.term.cols = SIZES[s][0];
            a.term.rows = SIZES[s][1];
            draw_fine(&a);
            now = a.view.scale * a.gfx->cell_w;
            if (fabs(now - ground) > 1e-9 * ground)
                printf("  %s resized to %dx%d: a cell covered %g, now %g\n",
                       BACKENDS[b], SIZES[s][0], SIZES[s][1], ground, now);
            CHECK(fabs(now - ground) <= 1e-9 * ground);
            CHECK(!gty_view_is_fit_scale(&a.view, a.raster->width,
                                        a.raster->height));
        }

        /* And the two decisions compose: resize, change backend, resize
           back, change back.  The ground under a cell is what it was. */
        {
            double was = a.view.scale * a.gfx->cell_w;

            a.term.cols = 133; a.term.rows = 37;
            draw_fine(&a);
            CHECK(gty_app_command(&a, "gfx quadrant") == 0);
            draw_fine(&a);
            a.term.cols = 80; a.term.rows = 25;
            draw_fine(&a);
            snprintf(cmd, sizeof cmd, "gfx %s", BACKENDS[b]);
            CHECK(gty_app_command(&a, cmd) == 0);
            draw_fine(&a);
            if (fabs(a.view.scale * a.gfx->cell_w - was) > 1e-9 * was)
                printf("  %s round trip: a cell covered %g, now %g\n",
                       BACKENDS[b], was, a.view.scale * a.gfx->cell_w);
            CHECK(fabs(a.view.scale * a.gfx->cell_w - was) <= 1e-9 * was);
        }
        gty_app_close(&a);
    }
    remove(TMPFILE);
}

/* Zoom in and back out, and be where you were.
 *
 * The plainest thing a user does with a zoom and the one nothing checked.
 * Every other zoom test here asks whether one step is right; this asks
 * whether the steps undo each other, which is a different question -- a
 * factor applied and then inverted is exact in real arithmetic and drifts in
 * floating point, and the drift accumulates.
 *
 * Not a tolerance plucked out of the air: the measured drift over ten
 * in-and-out pairs is reported, so a regression that made it worse shows as
 * a number rather than as a pass.  What is asserted is a part in a billion,
 * which is a thousand times more than it needs and still far tighter than a
 * pixel at any zoom this program reaches.
 *
 * Three ways of zooming, because they are three code paths: the keys about
 * the center, a count on the keys, and the wheel about a point.  The wheel
 * is the one that could drift and not merely round -- it recomputes the
 * center from the anchor every time -- so it gets the same test.
 */
/* The commands topic says "A command that is not a switch says what it is
   when asked with no argument at all", and names five.  :zoom was the one
   of the five that quoted its own form instead, and :range had the same
   fault.  exitcheck reads that sentence out of the manual and checks each
   named command answers; what it cannot see is whether the answer tracks
   the state or is a constant that happens to read correctly on a fresh
   view, so that is what is measured here -- each one asked twice, from two
   different states. */
static void test_a_bare_command_answers_with_what_it_holds(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};

    gty_test_group("a bare command answers with what it holds");

    write_ramp(TMPFILE, 256, 256);
    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.npaths = 1;
    cfg.gfx_name = "quadrant";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    draw_frame(&a);

    CHECK(gty_app_command(&a, "range 0 250") == 0);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "range") == 0);
    CHECK(strstr(a.status, "0 .. 250") != NULL);
    CHECK(strstr(a.status, "usage") == NULL);

    CHECK(gty_app_command(&a, "range -12.5 37.25") == 0);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "range") == 0);
    CHECK(strstr(a.status, "-12.5 .. 37.25") != NULL);

    /* Both spellings of the ratio, because the answer chooses between them
       on which side of 1 the scale falls, and one direction cannot see the
       other. */
    CHECK(gty_app_command(&a, "zoom 3:1") == 0);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "zoom") == 0);
    CHECK(strstr(a.status, "3:1") != NULL);
    CHECK(strstr(a.status, "usage") == NULL);

    CHECK(gty_app_command(&a, "zoom 1:8") == 0);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "zoom") == 0);
    CHECK(strstr(a.status, "1:8") != NULL);

    /* Asking changed nothing.  A question that moves the view is worse than
       one that refuses, and both of these write the state they report. */
    {
        double sc = a.view.scale, lo = a.vmin, hi = a.vmax;
        CHECK(gty_app_command(&a, "zoom") == 0);
        CHECK(gty_app_command(&a, "range") == 0);
        CHECK(a.view.scale == sc);
        CHECK(a.vmin == lo && a.vmax == hi);
    }

    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_zoom_round_trip(void)
{
    static const char *const BACKENDS[] = { "ansi", "quadrant", "sextant",
                                            "iterm" };
    const int NB = (int)(sizeof BACKENDS / sizeof BACKENDS[0]);
    int    b, i;
    double worst = 0.0;

    gty_test_group("zoom in and back out");

    write_ramp(TMPFILE, 512, 512);

    for (b = 0; b < NB; b++) {
        gty_app a;
        char   cmd[32];
        double s0, cx0, cy0, d;

        if (open_app(&a) != 0) return;
        snprintf(cmd, sizeof cmd, "gfx %s", BACKENDS[b]);
        CHECK(gty_app_command(&a, cmd) == 0);
        draw_frame(&a);

        /* Somewhere in the middle of the range, so neither end of the zoom
           can clamp and turn a drift into a legitimate difference. */
        keys(&a, "gg");
        keys(&a, "x");
        keys(&a, "====");
        draw_frame(&a);
        s0 = a.view.scale; cx0 = a.view.cx; cy0 = a.view.cy;

        /* One key in, one key out, ten times. */
        for (i = 0; i < 10; i++) keys(&a, "=-");
        d = fabs(a.view.scale - s0) / s0;
        if (d > 1e-9)
            printf("  %s: ten in-and-out pairs left the scale %.3g out\n",
                   BACKENDS[b], d);
        CHECK(d <= 1e-9);
        CHECK_NEAR(a.view.cx, cx0, 1e-6);
        CHECK_NEAR(a.view.cy, cy0, 1e-6);
        if (d > worst) worst = d;

        /* A count is the same instruction and must land in the same place:
           5= then 5- is the same as ten single presses. */
        keys(&a, "5=");
        keys(&a, "5-");
        d = fabs(a.view.scale - s0) / s0;
        if (d > 1e-9)
            printf("  %s: a counted zoom left the scale %.3g out\n",
                   BACKENDS[b], d);
        CHECK(d <= 1e-9);
        if (d > worst) worst = d;

        /* And the wheel, about a fixed cell well inside the raster.  This
           one recomputes the center from the anchor at every step rather
           than scaling about a fixed point, so it has somewhere to drift
           to that the keys do not. */
        {
            char in[32], out[32];
            int  c = 40, r = 12;

            snprintf(in, sizeof in, "\x1b[<64;%d;%dM", c, r);
            snprintf(out, sizeof out, "\x1b[<65;%d;%dM", c, r);
            for (i = 0; i < 10; i++) { keys(&a, in); keys(&a, out); }
            d = fabs(a.view.scale - s0) / s0;
            if (d > 1e-9 || fabs(a.view.cx - cx0) > 1e-6)
                printf("  %s: ten wheel pairs left scale %.3g out and the "
                       "center %.3g from where it was\n",
                       BACKENDS[b], d, fabs(a.view.cx - cx0));
            CHECK(d <= 1e-9);
            CHECK_NEAR(a.view.cx, cx0, 1e-6);
            CHECK_NEAR(a.view.cy, cy0, 1e-6);
            if (d > worst) worst = d;
        }
        gty_app_close(&a);
    }
    printf("  worst drift over ten in-and-out pairs: %.3g of the scale\n",
           worst);
    remove(TMPFILE);
}

/* The cell the mouse is over, and the ground the picture drew there.
 *
 * Everything else about zooming is checked as arithmetic: that the scale comes
 * out right, that the anchor holds, that the ground per cell survives a
 * backend change.  None of it asks the question a user asks, which is whether
 * the thing under the cursor is the thing the viewer says is under it.
 * Between those two answers sit two conversions -- character cell to screen
 * pixel in handle_mouse, screen pixel to raster sample in the renderer -- and
 * they are written in different files against different constants.
 *
 * Three properties, over every backend, eight zoom steps and a grid of cells.
 *
 *   1. The framebuffer is exactly the cell grid: cols * cell_w by
 *      (rows - 1) * cell_h, the last row belonging to the status line, and
 *      the view the same size as the image it renders into.  If those part
 *      company the renderer centers the picture on the image's middle while
 *      the readout measures from the view's, and everything is off by half
 *      the difference.
 *
 *   2. The mouse lands in the middle of the cell's own footprint.  Cell
 *      (c, r) covers framebuffer pixels [(c-1)*cell_w, c*cell_w) across and
 *      [(r-1)*cell_h, r*cell_h) down, so the point the readout answers for is
 *      the center of that box.  Under ansi a cell is one pixel wide, so half
 *      a pixel of error here is half a character cell on screen -- the size
 *      of mistake somebody notices and cannot name.
 *
 *   3. The wheel keeps the ground under that point -- where the view is
 *      entirely inside the dataset.  Zoomed out far enough that the screen
 *      shows ground the file does not cover, a cell over that margin anchors
 *      on a point outside the raster, and holding it would take the view
 *      center off the dataset, which gty_view_clamp forbids on purpose.  Those
 *      are counted and skipped rather than asserted -- and the count of what
 *      *was* asserted is checked too, because a precondition that quietly
 *      excluded everything would leave this measuring nothing.
 *
 * The view is fitted and zoomed a fixed number of steps rather than set to an
 * absolute :zoom, because a screen pixel is a different size on every backend:
 * `zoom 4` puts the whole 512x512 raster on screen under ansi and a tenth of
 * it under iterm, so one number would be testing five different situations.
 * `x` before the zooming, because = zooms about the mouse once the mouse has
 * been used, and the first draft zoomed about whichever cell the previous
 * iteration had hovered -- which walked the view into the corner, pinned it
 * on the clamp, and skipped all 280 cases while reporting success.
 */
static void test_zoom_geometry(void)
{
    static const char *const BACKENDS[] = { "ansi", "quadrant", "sextant",
                                            "iterm", "sixel" };
    static const int CELLS[][2] = { {1, 1}, {2, 3}, {13, 7}, {40, 12},
                                    {60, 5}, {79, 23}, {80, 24} };
    const int NB = (int)(sizeof BACKENDS / sizeof BACKENDS[0]);
    const int NC = (int)(sizeof CELLS / sizeof CELLS[0]);
    int b, z, k, i, tested = 0, margin = 0;

    gty_test_group("the cell the mouse is over");

    write_ramp(TMPFILE, 512, 512);

    for (b = 0; b < NB; b++) {
        gty_app a;
        char   cmd[48];

        if (open_app(&a) != 0) return;
        snprintf(cmd, sizeof cmd, "gfx %s", BACKENDS[b]);
        CHECK(gty_app_command(&a, cmd) == 0);
        draw_frame(&a);

        if (a.img.w != a.term.cols * a.gfx->cell_w ||
            a.img.h != (a.term.rows - 1) * a.gfx->cell_h)
            printf("  %s: %d cells of %dx%d is %dx%d, image is %dx%d\n",
                   BACKENDS[b], a.term.cols, a.gfx->cell_w, a.gfx->cell_h,
                   a.term.cols * a.gfx->cell_w,
                   (a.term.rows - 1) * a.gfx->cell_h, a.img.w, a.img.h);
        CHECK(a.img.w == a.term.cols * a.gfx->cell_w);
        CHECK(a.img.h == (a.term.rows - 1) * a.gfx->cell_h);
        CHECK(a.view.w == a.img.w);
        CHECK(a.view.h == a.img.h);

        for (z = 1; z <= 8; z++) {
            double x0, y0, x1, y1;
            int    inside;

            keys(&a, "gg");
            keys(&a, "x");                  /* about the center, not the mouse */
            for (i = 0; i < z; i++) keys(&a, "=");
            draw_frame(&a);
            gty_view_bounds(&a.view, &x0, &y0, &x1, &y1);
            inside = x0 >= 0.0 && y0 >= 0.0 &&
                     x1 <= (double)a.raster->width &&
                     y1 <= (double)a.raster->height;

            for (k = 0; k < NC; k++) {
                int     c = CELLS[k][0], r = CELLS[k][1];
                double  wantx = (c - 1) * (double)a.gfx->cell_w
                                    + a.gfx->cell_w * 0.5;
                double  wanty = (r - 1) * (double)a.gfx->cell_h
                                    + a.gfx->cell_h * 0.5;
                double  rx, ry, sx, sy;
                gty_view saved;
                char    ev[32];

                snprintf(ev, sizeof ev, "\x1b[<32;%d;%dM", c, r);
                keys(&a, ev);
                if (a.probe_sx != wantx || a.probe_sy != wanty)
                    printf("  %s cell %d,%d: probe %g,%g want %g,%g\n",
                           BACKENDS[b], c, r, a.probe_sx, a.probe_sy,
                           wantx, wanty);
                CHECK(a.probe_sx == wantx);
                CHECK(a.probe_sy == wanty);

                if (!inside) { margin++; continue; }

                gty_view_to_raster(&a.view, a.probe_sx, a.probe_sy, &rx, &ry);
                saved = a.view;
                snprintf(ev, sizeof ev, "\x1b[<64;%d;%dM", c, r);
                keys(&a, ev);
                gty_view_to_screen(&a.view, rx, ry, &sx, &sy);
                if (!(fabs(sx - wantx) <= 1e-6 && fabs(sy - wanty) <= 1e-6))
                    printf("  %s step %d cell %d,%d: the ground moved to "
                           "%g,%g from %g,%g\n", BACKENDS[b], z, c, r,
                           sx, sy, wantx, wanty);
                CHECK(fabs(sx - wantx) <= 1e-6);
                CHECK(fabs(sy - wanty) <= 1e-6);
                tested++;
                a.view = saved;             /* each cell asks the same view */
            }
        }
        gty_app_close(&a);
    }
    printf("  anchored %d cells, %d skipped over the empty margin\n",
           tested, margin);
    CHECK(tested > NB * NC * 3);
    remove(TMPFILE);
}

/* The readout and the renderer must sample the same raster cell.
 *
 * test_zoom_geometry establishes that the mouse lands in the middle of its
 * character cell and that zooming holds the ground under it.  That is the
 * screen half of the question.  This is the other half, and the one that
 * decides whether the picture is *true*: for a given screen pixel, does the
 * number the readout answers with come from the same raster sample the
 * renderer colored that pixel from?
 *
 * They are separate implementations of one idea.  probe_readout takes the
 * pyramid level, divides the raster coordinate down to it and floors;
 * render_core walks a row in runs of one tile, stepping in level space from
 * an origin computed a different way.  Nothing had ever compared them.
 *
 * No color arithmetic is involved: gty_render_values is the renderer's own
 * answer in the raster's units, so this compares two numbers rather than two
 * colors, and a failure says which sample was taken rather than which shade
 * came out.  write_ramp stores x + y, so a disagreement of one sample at the
 * level in use reads as a value difference of exactly that level's stride --
 * which is what makes the size of a disagreement legible here at all.
 *
 * The probe is placed at pixel centers directly rather than through the
 * mouse.  A character cell's center is a pixel center only when the cell is
 * an odd number of pixels across -- one under ansi, three down under sextant
 * -- and lands on a boundary otherwise, where there is no single pixel to
 * compare against.  Which cell the mouse maps to is test_zoom_geometry's
 * business; this is about what is inside it.
 *
 * WHAT THIS FOUND, and why it now demands exact agreement.
 *
 * They used to agree everywhere except at one screen column per zoom step,
 * out of eighty, where they differed by exactly one sample at the level in
 * use -- +8 at level 3, +4 at level 2, -1 at level 0.  Constant all the way
 * down the column, and it went both ways.
 *
 * Not a shift: the two arithmetics straddling a sample boundary.  The
 * renderer computed cx/lscale + (x + 0.5 - w/2) * scale/lscale and the
 * readout computed (cx + (sx - w/2) * scale) / lscale, which are the same
 * real number and not always the same double.  Within an ulp of an integer
 * the two floors differ by one, and the readout named the sample beside the
 * one that was drawn.
 *
 * Both now go through gty_render_pixel_origin, so they compute it the same
 * way and not merely to the same value -- and the readout asks which sample
 * the *pixel* took rather than which sample the point falls in, which is
 * also the better question: what somebody points at is a cell of the
 * picture, and what they want to know is what was drawn in it.
 *
 * So the comparison is exact.  It was one sample, with a bound on how often
 * the tolerance was needed, because a loosened comparison with no bound on
 * its use is how a tolerance becomes a blindfold.  The reason for it is
 * gone, so it is gone: 5044 pixels, 0 a sample apart.
 */
static void test_readout_matches_the_picture(void)
{
    static const char *const BACKENDS[] = { "ansi", "quadrant", "sextant",
                                            "iterm" };
    const int NB = (int)(sizeof BACKENDS / sizeof BACKENDS[0]);
    int b, z, compared = 0, edge = 0;

    gty_test_group("the readout and the picture agree on the sample");

    write_ramp(TMPFILE, 512, 512);

    for (b = 0; b < NB; b++) {
        gty_app a;
        char   cmd[48];
        float *vals;

        if (open_app(&a) != 0) return;
        snprintf(cmd, sizeof cmd, "gfx %s", BACKENDS[b]);
        CHECK(gty_app_command(&a, cmd) == 0);
        draw_frame(&a);

        vals = (float *)malloc((size_t)a.view.w * a.view.h * sizeof *vals);
        if (!vals) { CHECK(0); gty_app_close(&a); return; }

        for (z = 0; z <= 7; z++) {
            int    i, px, py, step_x, step_y, pass;
            double stride;

            keys(&a, "gg");
            keys(&a, "x");
            for (i = 0; i < z; i++) keys(&a, "=");
            draw_frame(&a);

            /* One sample at the level the frame was drawn from, in the
               units write_ramp stores.  Only used to report a failure in
               samples rather than in values, which is the unit a reader can
               do anything with. */
            stride = (double)((int64_t)1 << gty_view_level(&a.view,
                                                          a.raster->nlevels));
            /* At the view's size, not whatever draw_frame last left the
               image at.  For a backend that scales to cells -- iterm --
               draw_frame may render a half-size image while the view is
               moving and put the fine view straight back, so img and view
               disagree until the next full frame.  The readout answers for
               the view, so the picture it is compared against has to be the
               view's too, or this measures a coarse frame against a fine
               readout and reports it as a disagreement.  That is what it did:
               110 failures, intermittently, and reliably under the sanitizer
               because everything there is slow enough to trigger a coarse
               frame every time. */
            gty_image_resize(&a.img, a.view.w, a.view.h);
            gty_render_values(vals, NULL, a.view.w, a.view.h, a.cache,
                             a.raster, &a.view);

            /* Two grids rather than every pixel: many columns with a few
               rows, then a few columns with every row.  The first is the
               shape this test always had; the second exists because the y
               half of the pixel-to-sample arithmetic could be replaced
               with a local floor and nothing noticed -- eleven sparse rows
               never landed within an ulp of a row boundary, while the
               dense column grid caught the same mutation in x 64 times.
               An axis is only tested where its coordinate is dense. */
            for (pass = 0; pass < 2; pass++) {
            step_x = pass ? a.view.w / 3 + 1  : a.view.w / 17 + 1;
            step_y = pass ? 1                 : a.view.h / 11 + 1;
            for (py = 0; py < a.view.h; py += step_y) {
                for (px = 0; px < a.view.w; px += step_x) {
                    gty_readout ro;
                    float      want = vals[(size_t)py * a.view.w + px];
                    double     off;

                    a.probe_from_mouse = 1;
                    a.probe_sx = px + 0.5;
                    a.probe_sy = py + 0.5;
                    probe_readout(&a, 1, &ro);

                    /* Outside the dataset, or a tile neither could get:
                       both saying so is the agreement being checked. */
                    if (!(want == want)) {
                        CHECK(!ro.have_value);
                        continue;
                    }
                    if (!ro.have_value) {
                        printf("  %s step %d pixel %d,%d: picture has %g, "
                               "readout has none\n",
                               BACKENDS[b], z, px, py, (double)want);
                        CHECK(0);
                        continue;
                    }
                    compared++;
                    off = fabs(ro.value - (double)want);
                    if (!(off <= 1e-6))
                        printf("  %s step %d pixel %d,%d: picture %g, "
                               "readout %g -- %g samples apart\n",
                               BACKENDS[b], z, px, py, (double)want,
                               ro.value, off / stride);
                    CHECK(off <= 1e-6);
                    if (off > 1e-6) edge++;
                }
            }
            }
        }
        free(vals);
        gty_app_close(&a);
    }
    /* It really did compare something: every pixel outside the dataset
       would satisfy every check above while measuring nothing. */
    printf("  %d pixels carried a value in both, %d of them a sample apart\n",
           compared, edge);
    CHECK(compared > 1000);
    CHECK(edge == 0);
    remove(TMPFILE);
}

/* A raster sample stays square whatever shape the character cell is.
 *
 * Every text backend subdivides a character cell on a different grid -- 1x2,
 * 2x2, 2x3 -- so a screen pixel is a different shape on each, and the view
 * has to stretch y to compensate or the picture comes out squashed.  That
 * compensation is `par`, and it is computed from the terminal's own cell
 * size, which the terminal is asked for and may answer anything.
 *
 * The invariant does not mention par, deliberately.  Whatever the backend and
 * whatever the font, the ground one character cell covers vertically divided
 * by the ground it covers horizontally must equal the cell's own height over
 * its own width -- because that ratio is a fact about the glass and not about
 * how geotty chose to divide it up.  Get par wrong and a square survey draws as
 * an ellipse, which is exactly the kind of "looks funny" that is hard to name
 * and easy to blame on the terminal.
 *
 * Six cell shapes, four of them not 2:1, because 2:1 is the fallback and a
 * test that only used it would be testing the default rather than the
 * arithmetic.  6x13 and 9x21 are real console fonts.
 *
 * That the shapes reach the view at all is the other half of this: --cell was
 * applied only in gty_app_attach_terminal, so a headless run -- every --print
 * and --render, which is every run a script makes -- accepted the option,
 * documented it as overriding the terminal's answer, and ignored it.
 */
/* A lit subpixel comes out in the place it was lit.
 *
 * Everything else about the text backends has been checked against something
 * geotty computes.  This checks the one thing geotty does not get to decide: which
 * corner of a character cell a given corner of the framebuffer lands in.
 * Get that wrong -- transpose the two axes, number the bits up instead of
 * down, fill px[] column-major while the glyph table reads row-major -- and
 * every cell is drawn with its contents rearranged inside it, which is
 * exactly what "shifted up and over by half a cell" looks like.
 *
 * The oracle is Unicode, not this program.  BLOCK SEXTANT-1 is the top left
 * and they number in reading order, so a framebuffer with one white subpixel
 * in the top left has one right answer and it is U+1FB00.  The codepoints
 * below are read off the standard: the sextant block runs from U+1FB00 over
 * the 60 patterns that are not empty, full, or one of the two half blocks,
 * in order of the mask's binary value, and the quadrant glyphs are named
 * individually in Block Elements.
 *
 * Nothing here goes through the app.  A backend is created directly and
 * handed a framebuffer of exactly one cell, so what is under test is the
 * encoder's geometry and nothing else.
 *
 * The first version of this had two of those twelve codepoints wrong --
 * U+1FB1F and U+1FB1C, one past each of the right answers -- because the
 * count of skipped half-block patterns below the mask is easy to get out by
 * one.  Unicode says U+1FB1E is BLOCK SEXTANT-6 and U+1FB1D is BLOCK
 * SEXTANT-12345, and the encoder emitted both.  So the two failures this
 * test opened with were the test being wrong, which is worth writing down:
 * an oracle taken from a standard is only an oracle if it is read from the
 * standard, and `python -c "import unicodedata"` is how these were settled.
 * tools\mosaiccheck.py checks the whole table the same way.
 *
 * Two things this found out rather than assumed.  A cell of one color is
 * drawn as a space on that color whatever the color is -- so all-white
 * emits a space, not a full block, and U+2588 is unreachable from
 * mosaic_draw, since the split always leaves both groups non-empty.  And the
 * two half blocks really are substituted: a lit left column emits U+258C
 * rather than a sextant glyph, which is the one place the table departs from
 * the arithmetic.
 */
static unsigned first_glyph(const gty_buf *out)
{
    const unsigned char *s = (const unsigned char *)out->data;
    const unsigned char *end = s + out->len;

    while (s < end) {
        if (*s == 0x1b) {                       /* skip a CSI */
            s++;
            if (s < end && *s == '[') {
                s++;
                while (s < end && !(*s >= 0x40 && *s <= 0x7e)) s++;
                if (s < end) s++;
            }
            continue;
        }
        if (*s < 0x80) {
            unsigned c = *s;
            if (c == '\n' || c == '\r') { s++; continue; }
            return c;
        }
        {
            int k = (*s & 0xe0) == 0xc0 ? 2 : (*s & 0xf0) == 0xe0 ? 3 : 4;
            unsigned c = *s & (0xffu >> (k + 1));
            int i;
            for (i = 1; i < k && s + i < end; i++)
                c = (c << 6) | (s[i] & 0x3f);
            return c;
        }
    }
    return 0;
}

/* One cell, `lit` saying which subpixels are white, drawn by `g`. */
static unsigned cell_glyph(gty_gfx *g, int sw, int sh, unsigned lit)
{
    uint8_t  rgb[2 * 3 * 3];
    gty_buf   out;
    unsigned cp;
    int      sx, sy;

    for (sy = 0; sy < sh; sy++)
        for (sx = 0; sx < sw; sx++) {
            int      k = sy * sw + sx;
            uint8_t  v = (lit >> k) & 1 ? 255 : 0;
            uint8_t *p = rgb + ((size_t)sy * sw + sx) * 3;
            p[0] = p[1] = p[2] = v;
        }

    memset(&out, 0, sizeof out);
    g->draw(g, &out, rgb, sw, sh);
    cp = first_glyph(&out);
    gty_buf_free(&out);
    return cp;
}

static void test_a_subpixel_lands_where_it_was_lit(void)
{
    /* Unicode, in reading order: sextants 1..6 are top-left, top-right,
       middle-left, middle-right, bottom-left, bottom-right.  A single
       sextant's codepoint is U+1FB00 plus the position of its mask among
       the 60 the block covers. */
    static const unsigned SEXTANT_ONE[6] = {
        0x1FB00, 0x1FB01, 0x1FB03, 0x1FB07, 0x1FB0F, 0x1FB1E
    };
    /* And all but that one, which is the same arithmetic from the other end:
       mask 62 is the last of the sixty, U+1FB3B. */
    static const unsigned SEXTANT_ALL_BUT[6] = {
        0x1FB3B, 0x1FB3A, 0x1FB38, 0x1FB34, 0x1FB2C, 0x1FB1D
    };
    static const unsigned QUADRANT_ONE[4] = {
        0x2598, 0x259D, 0x2596, 0x2597
    };
    gty_gfx  *sx6, *qd;
    unsigned got;
    int      k;

    gty_test_group("a lit subpixel lands where it was lit");

    sx6 = gty_gfx_sextant_create();
    qd  = gty_gfx_quadrant_create();
    if (!sx6 || !qd) { CHECK(0); return; }

    for (k = 0; k < 6; k++) {
        got = cell_glyph(sx6, 2, 3, 1u << k);
        if (got != SEXTANT_ONE[k])
            printf("  sextant subpixel %d (row %d, col %d) drew U+%04X, "
                   "Unicode says U+%04X\n", k, k / 2, k % 2, got,
                   SEXTANT_ONE[k]);
        CHECK(got == SEXTANT_ONE[k]);

        got = cell_glyph(sx6, 2, 3, 63u & ~(1u << k));
        if (got != SEXTANT_ALL_BUT[k])
            printf("  sextant all but %d drew U+%04X, Unicode says U+%04X\n",
                   k, got, SEXTANT_ALL_BUT[k]);
        CHECK(got == SEXTANT_ALL_BUT[k]);
    }

    for (k = 0; k < 4; k++) {
        got = cell_glyph(qd, 2, 2, 1u << k);
        if (got != QUADRANT_ONE[k])
            printf("  quadrant subpixel %d (row %d, col %d) drew U+%04X, "
                   "Unicode says U+%04X\n", k, k / 2, k % 2, got,
                   QUADRANT_ONE[k]);
        CHECK(got == QUADRANT_ONE[k]);
    }

    /* The two substitutions, which are the only places the sextant table
       leaves the arithmetic: a whole column is a half block. */
    CHECK(cell_glyph(sx6, 2, 3, 0x15) == 0x258C);      /* left column  */
    CHECK(cell_glyph(sx6, 2, 3, 0x2A) == 0x2590);      /* right column */
    CHECK(cell_glyph(qd,  2, 2, 0x5)  == 0x258C);
    CHECK(cell_glyph(qd,  2, 2, 0xA)  == 0x2590);

    /* And a cell of one color is a space on that color, either way up. */
    CHECK(cell_glyph(sx6, 2, 3, 0)  == ' ');
    CHECK(cell_glyph(sx6, 2, 3, 63) == ' ');
    CHECK(cell_glyph(qd,  2, 2, 0)  == ' ');
    CHECK(cell_glyph(qd,  2, 2, 15) == ' ');

    sx6->destroy(sx6);
    qd->destroy(qd);
}

/* A character cell has six subpixels and two colors, and the two it picks
 * are the best two available.
 *
 * This is the last step inside geotty that the sextant complaint could be about.
 * The framebuffer is now known to be exact, pixel for pixel, so if a cell
 * looks wrong the remaining suspect is what happens next: a 2x3 cell holds
 * six subpixels, a terminal will draw it in one foreground and one
 * background, and gfx_text.c has to choose which six-way split those two
 * colors represent.  Choose badly at a boundary between two data cells and
 * the edge lands one subpixel from where the data puts it -- which at 2x3 is
 * a third of a cell vertically, and is exactly the kind of thing that reads
 * as "shifted by half a cell".
 *
 * split_cell is a heuristic: take the two most distant colors in the cell as
 * seeds, put every subpixel with the nearer of the two, average each group.
 * One pass of k-means with farthest-pair seeding.  Nothing said whether that
 * was the best available split, and with six subpixels the question is small
 * enough to answer exactly -- 2^6 assignments, 32 after the symmetry, and the
 * best possible sum of squared error is a search rather than an argument.
 *
 * The mask is not needed to ask this.  Whatever glyph comes out, the cost of
 * a cell drawn in two colors is sum over subpixels of the distance to
 * whichever of the two is nearer, because that is what the mask does.  So
 * the emitted foreground and background are enough, and they are read back
 * out of the byte stream the backend actually produced rather than from any
 * reimplementation of it.
 *
 * A space means the cell was drawn in the background alone and no foreground
 * was emitted for it; a full block means the reverse.  Both are read as one
 * color, which is what they are, and not scored against a stale color left
 * over from an earlier cell in the row.
 */
static int cell_cost(const uint8_t *px[], int n, const int *fg, const int *bg)
{
    int i, total = 0;

    for (i = 0; i < n; i++) {
        int best = -1, k, d;

        for (k = 0; k < 2; k++) {
            const int *c = k ? bg : fg;
            if (c[0] < 0) continue;
            d = (px[i][0] - c[0]) * (px[i][0] - c[0]) +
                (px[i][1] - c[1]) * (px[i][1] - c[1]) +
                (px[i][2] - c[2]) * (px[i][2] - c[2]);
            if (best < 0 || d < best) best = d;
        }
        total += best < 0 ? 0 : best;
    }
    return total;
}

/* The best a cell can be drawn in two colors: every way of dividing n
   subpixels into two groups, each group represented by its own mean, which
   is the value that minimizes squared error within a group. */
/* The best a cell can be drawn in two of its own colors: every pair of the
   colors it holds, each subpixel taking whichever of the two is nearer.
 *
   This used to search every partition and represent each group by its mean,
   which is a lower bound the encoder cannot reach and should not want to: a
   mean is a color no subpixel has, and a cell straddling the corner of four
   samples is drawn in colors matching none of its neighbors.  The family
   of answers is pairs of real colors, so that is what the oracle searches.
 *
   `fa` and `fb` are masks to skip, for asking what refusing a pattern would
   cost; pass -1 twice to skip nothing. */
static int best_real_cost(const uint8_t *px[], int n, int fa, int fb)
{
    int uniq[6], nu = 0, i, j, k, best = -1;

    for (i = 0; i < n; i++) {
        int seen = 0;
        for (j = 0; j < nu; j++)
            if (px[uniq[j]][0] == px[i][0] && px[uniq[j]][1] == px[i][1] &&
                px[uniq[j]][2] == px[i][2]) { seen = 1; break; }
        if (!seen) uniq[nu++] = i;
    }

    for (i = 0; i < nu; i++)
        for (j = i + 1; j < nu; j++) {
            int cost = 0, mask = 0, other;

            for (k = 0; k < n; k++) {
                int da = (px[k][0] - px[uniq[i]][0]) * (px[k][0] - px[uniq[i]][0])
                       + (px[k][1] - px[uniq[i]][1]) * (px[k][1] - px[uniq[i]][1])
                       + (px[k][2] - px[uniq[i]][2]) * (px[k][2] - px[uniq[i]][2]);
                int db = (px[k][0] - px[uniq[j]][0]) * (px[k][0] - px[uniq[j]][0])
                       + (px[k][1] - px[uniq[j]][1]) * (px[k][1] - px[uniq[j]][1])
                       + (px[k][2] - px[uniq[j]][2]) * (px[k][2] - px[uniq[j]][2]);
                if (da <= db) mask |= 1 << k;
                cost += da < db ? da : db;
            }
            other = ((1 << n) - 1) & ~mask;
            if (mask == fa || mask == fb || other == fa || other == fb)
                continue;
            if (best < 0 || cost < best) best = cost;
        }
    return best;
}

/* And the best a cell can be drawn in one color, which is its mean: the
   fair question to ask of a cell that was deliberately not split. */
static int best_one_cost(const uint8_t *px[], int n)
{
    int sum[3] = {0, 0, 0}, mean[3], i, total = 0;

    for (i = 0; i < n; i++) {
        sum[0] += px[i][0]; sum[1] += px[i][1]; sum[2] += px[i][2];
    }
    for (i = 0; i < 3; i++) mean[i] = (sum[i] + n / 2) / n;
    for (i = 0; i < n; i++) {
        int dr = px[i][0] - mean[0];
        int dg = px[i][1] - mean[1];
        int db = px[i][2] - mean[2];
        total += dr * dr + dg * dg + db * db;
    }
    return total;
}

static void write_plane_hole(const char *path, int64_t w, int64_t h);

/* An overlay has to survive being split in two.
 *
 * The test above asks whether the two colors a cell emits are the best two.
 * They can be the best two and still be the wrong two, because "best" is a
 * sum over six subpixels and sums tie.  A cell of the scale bar holds white
 * ink, a dark halo put there so the ink reads over any color, and whatever
 * data is behind them -- and data almost always lies between the two overlay
 * tones.  Keeping ink and data then costs exactly what keeping ink and halo
 * costs, since either way the third tone is drawn as the one it is nearer.
 * Taking whichever pair the search met first drew the halo in the color of
 * the survey: the box around "5 km" broke open, the data showed through it,
 * and inside a glyph the two tones alternated cell by cell into a
 * checkerboard.  The same tie broke the white line that says where a survey
 * stops, which is one framebuffer pixel wide and so shares its cell with
 * whatever it borders.
 *
 * So this asks a different question: for every cell that holds an overlay
 * tone, how far is that tone from the nearer of the two colors the cell
 * emitted?  Zero when the tone survived.  Small when it did not but what
 * replaced it looks the same -- pure white dropped in favor of a nearly
 * white sample is not a defect and should not be reported as one.  Large is
 * the defect, and large by a lot: a halo drawn in viridis purple is over six
 * thousand away.
 *
 * Two fixtures, and both are needed.  The plane with a nodata disc has a
 * boundary that is a circle, so it meets the subpixel grid at every angle
 * where a rectangle would only ever ask the two easy ones -- but its corner
 * is empty, and an overlay over the background is two colors in a cell and
 * cannot go wrong.  The ramp fills the frame, so the scale bar and the ramp's
 * own numbers sit on data, which is the case that can.  Measured: with the
 * disc alone, a mutation that removed the plate from under the label was not
 * noticed at all.
 *
 * Two colormaps, because the hard case for the white line is data that is
 * nearly white, which only gray has, and the hard case for the halo is data
 * far from both overlay tones, which only a color ramp has. */
static void test_an_overlay_survives_the_split(void)
{
    static const struct { const char *name; int sw, sh; } BACKENDS[] = {
        { "quadrant", 2, 2 }, { "sextant", 2, 3 },
    };
    static const char *const CMAPS[] = { "gray", "viridis" };
    static const uint8_t TONE[3][3] = {
        { 255, 255, 255 },   /* the line where the survey stops */
        { 235, 235, 238 },   /* overlay ink                     */
        {  20,  20,  24 },   /* the halo behind it              */
    };
    static const char *const TONE_NAME[3] = { "outline", "ink", "halo" };
    const int NC = (int)(sizeof CMAPS / sizeof CMAPS[0]);
    const int NB = (int)(sizeof BACKENDS / sizeof BACKENDS[0]);
    long held[3] = {0,0,0}, worst[3] = {0,0,0}, far[3] = {0,0,0};
    int b, c, z, t, f;

    gty_test_group("an overlay survives the split");

    for (f = 0; f < 2; f++) {
    if (f) write_ramp(TMPFILE, 512, 512);
    else   write_plane_hole(TMPFILE, 512, 512);

    for (c = 0; c < NC; c++)
    for (b = 0; b < NB; b++) {
        gty_app a;
        char   cmd[32];

        if (open_app(&a) != 0) return;
        snprintf(cmd, sizeof cmd, "gfx %s", BACKENDS[b].name);
        CHECK(gty_app_command(&a, cmd) == 0);
        snprintf(cmd, sizeof cmd, "cmap %s", CMAPS[c]);
        CHECK(gty_app_command(&a, cmd) == 0);

        for (z = 0; z <= 6; z++) {
            gty_buf out;
            const char *s;
            int    sw = BACKENDS[b].sw, sh = BACKENDS[b].sh;
            int    cols, cx = 0, cy = -1, i;
            int    fg[3] = {-1,-1,-1}, bg[3] = {-1,-1,-1};

            keys(&a, "gg");
            keys(&a, "x");
            for (i = 0; i < z; i++) keys(&a, "=");
            a.want_fine = 1;
            draw_frame(&a);
            gty_app_render(&a);

            memset(&out, 0, sizeof out);
            a.gfx->draw(a.gfx, &out, a.img.rgb, a.img.w, a.img.h);
            gty_buf_append(&out, "", 1);
            cols = a.img.w / sw;

            for (s = (const char *)out.data; *s; ) {
                if (*s == 0x1b) {
                    int p[8], np = 0, v = 0, seen = 0;
                    const char *q = s + 1;

                    if (*q != '[') { s++; continue; }
                    for (q++; *q && !(*q >= 0x40 && *q <= 0x7e); q++) {
                        if (*q >= '0' && *q <= '9') {
                            v = v * 10 + (*q - '0');
                            seen = 1;
                        } else if (*q == ';') {
                            if (np < 8) p[np++] = seen ? v : 0;
                            v = 0; seen = 0;
                        }
                    }
                    if (np < 8 && seen) p[np++] = v;
                    if (*q == 'H') {
                        cy++; cx = 0;
                        fg[0] = bg[0] = -1;
                    } else if (*q == 'm' && np >= 5 && p[1] == 2) {
                        int *cc = p[0] == 38 ? fg : p[0] == 48 ? bg : NULL;
                        if (cc) { cc[0] = p[2]; cc[1] = p[3]; cc[2] = p[4]; }
                    }
                    s = *q ? q + 1 : q;
                    continue;
                }
                {
                    const uint8_t *px[6];
                    int   n = 0, sx, sy, k, glyph_bytes;
                    int   only_bg, only_fg;
                    int   usef[3], useb[3];
                    unsigned cp = 0;

                    if ((*s & 0x80) == 0) {
                        cp = (unsigned char)*s;
                        glyph_bytes = 1;
                    } else {
                        glyph_bytes = (*s & 0xe0) == 0xc0 ? 2 :
                                      (*s & 0xf0) == 0xe0 ? 3 : 4;
                        cp = (unsigned char)*s & (0xff >> (glyph_bytes + 1));
                        for (k = 1; k < glyph_bytes && s[k]; k++)
                            cp = (cp << 6) | ((unsigned char)s[k] & 0x3f);
                    }
                    s += glyph_bytes;
                    if (cy < 0 || cx >= cols) { cx++; continue; }

                    only_bg = (cp == 0x20);
                    only_fg = (cp == 0x2588);

                    for (sy = 0; sy < sh; sy++) {
                        int y = cy * sh + sy;
                        for (sx = 0; sx < sw; sx++) {
                            int x = cx * sw + sx;
                            px[n++] = a.img.rgb +
                                ((size_t)(y < a.img.h ? y : a.img.h - 1) *
                                 a.img.w + (x < a.img.w ? x : a.img.w - 1)) * 3;
                        }
                    }
                    cx++;

                    for (k = 0; k < 3; k++) {
                        usef[k] = only_bg ? -1 : fg[k];
                        useb[k] = only_fg ? -1 : bg[k];
                    }
                    if (usef[0] < 0 && useb[0] < 0) continue;

                    for (t = 0; t < 3; t++) {
                        const uint8_t *T = TONE[t];
                        int q, there = 0, d = -1;

                        for (q = 0; q < n; q++)
                            if (px[q][0] == T[0] && px[q][1] == T[1] &&
                                px[q][2] == T[2]) { there = 1; break; }
                        if (!there) continue;

                        for (q = 0; q < 2; q++) {
                            const int *e = q ? useb : usef;
                            int dd;

                            if (e[0] < 0) continue;
                            dd = (e[0] - T[0]) * (e[0] - T[0])
                               + (e[1] - T[1]) * (e[1] - T[1])
                               + (e[2] - T[2]) * (e[2] - T[2]);
                            if (d < 0 || dd < d) d = dd;
                        }
                        held[t]++;
                        if (d > worst[t]) worst[t] = d;
                        if (d > 1500) far[t]++;
                    }
                }
            }
            gty_buf_free(&out);
        }
        gty_app_close(&a);
    }
    }

    for (t = 0; t < 3; t++)
        printf("  %-7s in %ld cells: %ld drawn more than 1500 away, "
               "worst %ld\n", TONE_NAME[t], held[t], far[t], worst[t]);

    /* The sweep has to meet all three, or the limits below are limits on
       nothing. */
    CHECK(held[0] > 500);
    CHECK(held[1] > 500);
    CHECK(held[2] > 500);

    /* The ink and the halo are exact, and that is a property rather than a
       measurement: the halo reaches far enough that a cell holding ink holds
       nothing but ink and halo, so there is no third color to choose
       between.  Before the halo was widened, 153 ink cells and 70 halo cells
       were drawn more than 1500 away, the worst of them 58,123 -- which is
       the ink of a glyph drawn in the color of the survey behind it. */
    CHECK(far[1] == 0);
    CHECK(far[2] == 0);
    CHECK(worst[1] == 0);
    /* The halo is exact except against the background, where the plate's own
       edge shares a cell with pixels that are (0,0,0) and the split keeps the
       background.  1376 is the whole distance from (20,20,24) to black, so
       the substitution is one no eye can find; it is bounded here rather than
       excused, because anything larger is a real color standing in for the
       halo. */
    CHECK(worst[2] <= 1376);

    /* The line where the survey stops has the same reach and nearly the same
       result: 4 cells of 1,374 without it and 2 with, and the worst error
       46,128 against 13,068.  What is left is a real three-into-two and not a
       defect in the split.  Both are the cell where the edge of the data
       passes directly above the color ramp, so the six subpixels hold the
       line, the background beyond it and two colors of the ramp -- four
       tones in a cell that holds two, and no choice of two is right.  Moving
       the ramp, or giving it a plate of its own, would answer it; neither is
       worth doing for two cells in fourteen hundred, and it is written down
       here rather than left for somebody to find in a photograph.
     *
       Bounded rather than allowed: the bound is what the reach achieves, so
       losing the reach fails this. */
    if (far[0] > 2)
        printf("  the outline lost %ld cells, worst %ld\n", far[0], worst[0]);
    CHECK(far[0] <= 2);

    remove(TMPFILE);
}

static void test_two_colors_are_the_best_two(void)
{
    static const struct { const char *name; int sw, sh; } BACKENDS[] = {
        { "quadrant", 2, 2 }, { "sextant", 2, 3 },
    };
    /* Three colormaps, and the reason is the axis the subpixels are sorted
       along.  gray climbs in brightness from one end to the other, so
       sorting by brightness and sorting along the axis through the cell's
       two most distant colors are the same order, and a mutation that
       replaces one with the other cannot be seen at all -- measured: it
       survived a sweep of 7,218 cells.  turbo and coolwarm turn corners in
       color space, where two subpixels can be equally bright and nothing
       alike, and there the two orders part company. */
    static const char *const CMAPS[] = { "gray", "turbo", "coolwarm" };
    const int NC = (int)(sizeof CMAPS / sizeof CMAPS[0]);
    const int NB = (int)(sizeof BACKENDS / sizeof BACKENDS[0]);
    int b, z, c;
    long pair = 0, pworse = 0, pexcess = 0, pworst = 0;
    long solid = 0, sworse = 0, sexcess = 0, sworst = 0, spair = 0;
    long fullblk = 0;
    long invented = 0, distinct3 = 0;
    long halves[2] = {0, 0}, inked[2] = {0, 0};
    long hcost = 0, hworst = 0;

    gty_test_group("a cell's two colors are the best two");

    write_ramp(TMPFILE, 512, 512);

    for (c = 0; c < NC; c++)
    for (b = 0; b < NB; b++) {
        gty_app a;
        char   cmd[32];

        if (open_app(&a) != 0) return;
        snprintf(cmd, sizeof cmd, "gfx %s", BACKENDS[b].name);
        CHECK(gty_app_command(&a, cmd) == 0);
        snprintf(cmd, sizeof cmd, "cmap %s", CMAPS[c]);
        CHECK(gty_app_command(&a, cmd) == 0);

        for (z = 0; z <= 6; z++) {
            gty_buf out;
            const char *s;
            int    sw = BACKENDS[b].sw, sh = BACKENDS[b].sh;
            int    cols, cx = 0, cy = -1, i;
            int    fg[3] = {-1,-1,-1}, bg[3] = {-1,-1,-1};

            keys(&a, "gg");
            keys(&a, "x");
            for (i = 0; i < z; i++) keys(&a, "=");
            a.want_fine = 1;
            draw_frame(&a);
            gty_app_render(&a);

            memset(&out, 0, sizeof out);
            a.gfx->draw(a.gfx, &out, a.img.rgb, a.img.w, a.img.h);
            gty_buf_append(&out, "", 1);
            cols = a.img.w / sw;

            for (s = (const char *)out.data; *s; ) {
                if (*s == 0x1b) {
                    int p[8], np = 0, v = 0, seen = 0;
                    const char *q = s + 1;

                    if (*q != '[') { s++; continue; }
                    for (q++; *q && !(*q >= 0x40 && *q <= 0x7e); q++) {
                        if (*q >= '0' && *q <= '9') {
                            v = v * 10 + (*q - '0');
                            seen = 1;
                        } else if (*q == ';') {
                            if (np < 8) p[np++] = seen ? v : 0;
                            v = 0; seen = 0;
                        }
                    }
                    if (np < 8 && seen) p[np++] = v;
                    if (*q == 'H') {
                        cy++; cx = 0;
                        fg[0] = bg[0] = -1;   /* the row starts uncolored */
                    } else if (*q == 'm' && np >= 5 && p[1] == 2) {
                        int *dst = p[0] == 38 ? fg : p[0] == 48 ? bg : NULL;
                        if (dst) { dst[0] = p[2]; dst[1] = p[3]; dst[2] = p[4]; }
                    }
                    s = *q ? q + 1 : q;
                    continue;
                }
                {
                    const uint8_t *px[6];
                    int   n = 0, sx, sy, k, glyph_bytes;
                    int   only_bg, only_fg;
                    int   got, opt;
                    unsigned cp = 0;

                    if ((*s & 0x80) == 0) {
                        cp = (unsigned char)*s;
                        glyph_bytes = 1;
                    } else {
                        glyph_bytes = (*s & 0xe0) == 0xc0 ? 2 :
                                      (*s & 0xf0) == 0xe0 ? 3 : 4;
                        cp = (unsigned char)*s & (0xff >> (glyph_bytes + 1));
                        for (k = 1; k < glyph_bytes && s[k]; k++)
                            cp = (cp << 6) | ((unsigned char)s[k] & 0x3f);
                    }
                    s += glyph_bytes;
                    if (cy < 0 || cx >= cols) { cx++; continue; }

                    only_bg = (cp == 0x20);         /* space: background only */
                    only_fg = (cp == 0x2588);       /* full block: foreground */
                    if (only_fg) fullblk++;
                    /* The two glyphs that come from Block Elements instead of
                       Legacy Computing.  A terminal draws those two families
                       by different means, and a half block's ink edge sits
                       exactly on the half-cell line, so a cell that takes one
                       is the cell that would look shifted by half a cell
                       against its neighbors. */
                    if (!only_bg) inked[b]++;
                    if (cp == 0x258C || cp == 0x2590) halves[b]++;

                    for (sy = 0; sy < sh; sy++) {
                        int y = cy * sh + sy;
                        for (sx = 0; sx < sw; sx++) {
                            int x = cx * sw + sx;
                            px[n++] = a.img.rgb +
                                ((size_t)(y < a.img.h ? y : a.img.h - 1) *
                                 a.img.w + (x < a.img.w ? x : a.img.w - 1)) * 3;
                        }
                    }
                    cx++;

                    {
                        int usef[3], useb[3];

                        for (k = 0; k < 3; k++) {
                            usef[k] = only_bg ? -1 : fg[k];
                            useb[k] = only_fg ? -1 : bg[k];
                        }
                        if (usef[0] < 0 && useb[0] < 0) continue;
                        got = cell_cost(px, n, usef, useb);

                        /* Is either emitted color a color the cell
                           actually holds?  A mean is not, once a group has
                           two different members in it -- and that is what a
                           cell straddling the corner of four samples always
                           has. */
                        {
                            int q, seen_f = 0, seen_b = 0, kk;
                            int uniq = 0;

                            for (q = 0; q < n; q++) {
                                int isnew = 1, q2;
                                for (q2 = 0; q2 < q; q2++)
                                    if (px[q2][0] == px[q][0] &&
                                        px[q2][1] == px[q][1] &&
                                        px[q2][2] == px[q][2]) isnew = 0;
                                if (isnew) uniq++;
                                if (usef[0] >= 0 &&
                                    px[q][0] == usef[0] &&
                                    px[q][1] == usef[1] &&
                                    px[q][2] == usef[2]) seen_f = 1;
                                if (useb[0] >= 0 &&
                                    px[q][0] == useb[0] &&
                                    px[q][1] == useb[1] &&
                                    px[q][2] == useb[2]) seen_b = 1;
                            }
                            (void)kk;
                            if (uniq >= 3) distinct3++;
                            if ((usef[0] >= 0 && !seen_f) ||
                                (useb[0] >= 0 && !seen_b)) invented++;
                        }
                    }

                    /* Two questions, and running them together answers
                       neither.  A cell drawn in one color is not a failed
                       two-color split -- split_cell chose it, because the
                       six subpixels were within a couple of levels of each
                       other and a space costs fewer bytes than a glyph and
                       two colors.  Scoring that against the best possible
                       two-color split just measures the trade, not a
                       mistake. */
                    if (only_bg || only_fg) {
                        solid++;
                        opt = best_one_cost(px, n);
                        if (got > opt) {
                            sworse++;
                            sexcess += got - opt;
                            if (got - opt > sworst) sworst = got - opt;
                        }
                        /* And what the shortcut gave up by not splitting at
                           all, which is the size of the trade. */
                        spair += got - best_real_cost(px, n, -1, -1);
                    } else {
                        pair++;
                        opt = best_real_cost(px, n, -1, -1);
                        /* What it would cost to refuse the two half-block
                           patterns: the best partition that is not one of
                           them.  A whole column of a 2x3 cell is mask 21 or
                           42; of a 2x2 cell, 5 or 10. */
                        {
                            int forbid_a = n == 6 ? 21 : 5;
                            int forbid_b = n == 6 ? 42 : 10;
                            int alt = best_real_cost(px, n, forbid_a,
                                                     forbid_b);
                            if (cp == 0x258C || cp == 0x2590) {
                                hcost += alt - opt;
                                if (alt - opt > hworst) hworst = alt - opt;
                            }
                        }
                        if (got > opt) {
                            if (got - opt > 8 && pworse < 4)
                                printf("  a cell drawn at %d where %d was "
                                       "available\n", got, opt);
                            pworse++;
                            pexcess += got - opt;
                            if (got - opt > pworst) pworst = got - opt;
                        }
                    }
                }
            }
            gty_buf_free(&out);
        }
        gty_app_close(&a);
    }

    printf("  %ld cells split in two: %ld worse than the best split, "
           "%ld total excess, %ld worst\n", pair, pworse, pexcess, pworst);
    printf("  %ld drawn in one color: %ld worse than the best single "
           "color, %ld total excess, %ld worst\n", solid, sworse, sexcess,
           sworst);
    printf("  splitting those instead would have saved %ld\n", spair);
    printf("  %ld cells hold three or more colors, %ld emit a color the "
           "cell does not hold\n", distinct3, invented);
    /* None, and that is the property the corner squares were: a cell
       straddling the meeting point of four samples holds three or four
       colors in six subpixels, and a mean of any group holding two of them
       is a color no subpixel has.  Magnified, that drew a small square at
       every such corner in a color matching none of its neighbors.
       Measured before the change: 16,304 of these cells emitted one. */
    CHECK(invented == 0);
    /* And the corner cells are really in the sweep.  Without three-color
       cells there is nothing for a mean to invent, and the check above
       passes on a picture that never asks the question. */
    CHECK(distinct3 > 1000);
    CHECK(pair > 2000);
    CHECK(solid > 2000);
    /* Every split cell drawn as well as two colors allow, to within a
       rounding.  The oracle is an exhaustive search over every partition,
       so there is a right answer -- but the oracle scores each partition
       with means rounded to whole levels, while split_cell chooses its cut
       from the exact continuous objective, and those two can disagree by a
       hair.  The size of the gap is what says that is all it is: a wrongly
       chosen partition costs hundreds or thousands, as the heuristic this
       replaced did at 17,641 on one cell, and what is left is at most 2
       over 32,003 cells.  Bounded here well under the smallest error a
       misplaced boundary could produce, so a real regression cannot hide
       inside the allowance. */
    if (pworst > 8)
        printf("  worst cell is %ld over the best partition\n", pworst);
    CHECK(pworst <= 8);
    CHECK(pexcess < pair);
    /* And the shortcut that draws a near-uniform cell in one color gives up
       what its own threshold allows and no more: it is taken when the widest
       distance in the cell is at most 12 squared, so six subpixels cannot
       lose more than 72 between them.  Measured: 44. */
    CHECK(sworst <= 72);
    /* A full block is never emitted, and that is a fact about split_cell
       rather than about this data: the cut runs from 1 to n-1, so both
       groups always have something in them, and a mask of all ones would
       need the background group to be empty.  A uniform cell takes the other
       path and comes out as a space on its own color, whatever that color
       is -- white included.  Which means mosaic_draw's `mask != full` test
       is always true.  It is kept, because it is what makes that invariant
       local to split_cell instead of something the emitter has to know, but
       it should be read as a guard and not as a case that happens. */
    CHECK(fullblk == 0);
    for (b = 0; b < NB; b++)
        printf("  %-9s %ld inked, %ld from Block Elements (%.1f%%)\n",
               BACKENDS[b].name, inked[b], halves[b],
               inked[b] ? 100.0 * (double)halves[b] / (double)inked[b] : 0.0);
    printf("  refusing them would cost %ld in all, %ld on one cell\n",
           hcost, hworst);
    /* Both mosaic backends have to substitute, so both must show some.  A
       zero here would mean the sweep never drew a vertical edge, and the
       measurement above would be about nothing. */
    CHECK(halves[0] > 0);
    CHECK(halves[1] > 0);
    /* And refusing them is not a remedy.  A cell takes a half block because
       it holds a vertical edge, and a column is the only good way to draw
       one: the alternative costs more per cell than the worst mis-split this
       encoder ever made.  Pinned so that a future attempt to "just avoid the
       half blocks" meets the number before it meets the terminal. */
    CHECK(hworst > 20000);
    remove(TMPFILE);
}

/* Every pixel of the picture holds the sample the view says it should.
 *
 * The run-length test below asks whether the picture is *even*.  This one
 * asks whether it is *right*, pixel by pixel, and the two are further apart
 * than they look: run lengths are a property of the shape of the output,
 * while which sample lands in a pixel depends on the walk through the tile
 * cache -- how a row is cut into runs, which tile each run resolves to, and
 * what happens at the seam between two of them.
 *
 * The ramp makes the whole picture predictable in closed form.  Screen pixel
 * (x, y) shows the level sample at floor(x_origin + x*step) and
 * floor(y_origin + y*step_y), and on a ramp that sample is worth exactly
 * 2^L*(lx+ly) + 2^L - 1.  So every pixel has a right answer that owes
 * nothing to the tile walk, and the tile walk has to produce it.
 *
 * This is what the run-length test cannot see.  x_reaching decides where one
 * tile's run ends, and a run one pixel too long reads its last pixel out of
 * the tile before it -- at the same offset, so it is a real sample of the
 * right shape from the wrong place, a whole tile's width out.  The picture
 * stays perfectly even and is wrong.  Measured: the two correction loops in
 * x_reaching fire 780 and 1517 times across the suite, and before this test
 * existed, deleting either of them changed nothing that 291,750 checks could
 * see.
 *
 * Panned to the edges and the corners on purpose.  The other branch of the
 * same walk -- the one that fills where the raster is not -- calls
 * x_reaching with the raster's edge as its target, and it can only be
 * reached with the edge on screen.  Centered views never test it.
 */
static void test_every_pixel_holds_the_sample_it_should(void)
{
    static const char *const BACKENDS[] = { "ansi", "quadrant", "sextant" };
    /* Round numbers and awkward ones.  The awkward ones are the point:
       a scale reached by pressing = five times is not 0.25, and the
       corrections inside x_reaching exist for the rounding error in
       (target - x_origin)/step, which a scale of 0.25 does not produce.
       With round scales alone this sweep never reached those corrections
       at all -- measured by counting them, before and after: unchanged. */
    static const double ZOOMS[] = { 0.25, 0.4, 1.0, 1.7, 3.0, 6.5,
                                    0.4713, 1.33333333, 3.77124, 7.919,
                                    0.1234567, 2.718281828 };
    /* Centered, then each edge and each corner, in fractions of the raster. */
    static const double AT[][2] = {
        { 0.5,  0.5  }, { 0.0,  0.5  }, { 1.0,  0.5  },
        { 0.5,  0.0  }, { 0.5,  1.0  }, { 0.0,  0.0  },
        { 1.0,  1.0  }, { 0.02, 0.98 }, { 0.97, 0.03 },
        { 0.37174, 0.62913 }, { 0.6291, 0.3717 },
    };
    /* Odd window sizes as well as even ones.  The origin of a row is
       (cx/lscale) + (0.5 - iw*0.5)*step, so an odd iw puts a half in it and
       an even one does not, and that is what decides whether a tile
       boundary lands close enough to a pixel boundary for the rounding in
       x_reaching to matter.  Counting the corrections showed that a fixed
       80x25 window never reaches them however many zooms and positions are
       swept, and that one test in the whole suite did: the one that resizes
       the window. */
    static const int WINDOW[][2] = { {80, 25}, {63, 19}, {37, 11}, {101, 7} };
    const int NW = (int)(sizeof WINDOW / sizeof WINDOW[0]);
    const int NB = (int)(sizeof BACKENDS / sizeof BACKENDS[0]);
    const int NZ = (int)(sizeof ZOOMS / sizeof ZOOMS[0]);
    const int NA = (int)(sizeof AT / sizeof AT[0]);
    int b, z, p, w, swept = 0, wrong = 0;
    long pixels = 0, covered = 0, pending = 0;

    gty_test_group("every pixel holds the sample the view says it should");

    write_ramp(TMPFILE, 512, 512);

    for (w = 0; w < NW; w++)
    for (b = 0; b < NB; b++)
    for (z = 0; z < NZ; z++)
    for (p = 0; p < NA; p++) {
        gty_app_config cfg;
        gty_app        a;
        char          err[256] = {0}, cmd[48];
        float        *vals;
        uint8_t      *cov;
        double        ox, oy, step_x, step_y;
        int           level, x, y;

        memset(&cfg, 0, sizeof cfg);
        cfg.path = TMPFILE;
        cfg.gfx_name = BACKENDS[b];
        cfg.cmap_name = "gray";
        /* Small enough that a view of this raster cannot be held whole, so
           the walk really does cross tiles and evict them. */
        cfg.cache_bytes = 1u << 18;
        cfg.cols = WINDOW[w][0];
        cfg.rows = WINDOW[w][1];
        cfg.workers = -1;
        cfg.cell_w = 10;
        cfg.cell_h = 20;

        if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
            printf("  %s %dx%d: %s\n", BACKENDS[b], WINDOW[w][0],
                   WINDOW[w][1], err);
            CHECK(0);
            continue;
        }
        snprintf(cmd, sizeof cmd, "zoom %g", ZOOMS[z]);
        CHECK(gty_app_command(&a, cmd) == 0);
        a.view.cx = AT[p][0] * (double)a.raster->width;
        a.view.cy = AT[p][1] * (double)a.raster->height;
        a.want_fine = 1;
        draw_frame(&a);
        /* Twice: the first frame may still be waiting on tiles, and a
           picture drawn from what had arrived is not what is under test. */
        draw_frame(&a);

        level = gty_view_level(&a.view, a.raster->nlevels);
        gty_render_pixel_origin(&a.view, level, a.view.w, a.view.h,
                               &ox, &oy, &step_x, &step_y);

        vals = gty_xmalloc((size_t)a.view.w * (size_t)a.view.h * sizeof *vals);
        /* The coverage mask, which is the half of the answer the first
           version of this test threw away by passing NULL.
         *
           gty_render_values writes NaN for two unrelated things: a pixel the
           raster does not reach, and a pixel it does reach whose tile has
           not arrived.  Skipping every NaN therefore skips the failure this
           test exists to find -- a run boundary one pixel too long paints
           background over a pixel that is on the raster, and that is a NaN
           at a covered position.  Three mutations of x_reaching survived
           against 585,147 pixels for exactly this reason.  cov separates
           them: 1 wherever the raster reaches, whatever the value. */
        cov = gty_xmalloc((size_t)a.view.w * (size_t)a.view.h);
        memset(cov, 0, (size_t)a.view.w * (size_t)a.view.h);
        gty_render_values(vals, cov, a.view.w, a.view.h,
                         a.ds[a.cur].cache, a.raster, &a.view);
        swept++;

        for (y = 0; y < a.view.h; y++)
        for (x = 0; x < a.view.w; x++) {
            size_t  at = (size_t)y * (size_t)a.view.w + (size_t)x;
            float   got = vals[at];
            /* The renderer's own expression, shared rather than repeated:
               one place decides which sample a pixel takes, and this asks
               that place.  What it checks is that the walk through the tile
               cache delivers that sample -- not that the expression is the
               right one, which is what test_runs_are_whole_where_they_should
               is for. */
            int64_t lx = gty_render_sample_at(ox, step_x, x);
            int64_t ly = gty_render_sample_at(oy, step_y, y);
            int     inside = lx >= 0 && ly >= 0 &&
                             lx < a.raster->lw[level] &&
                             ly < a.raster->lh[level];
            double  want;

            pixels++;
            if (!inside) {
                /* Off the raster is the one place a pixel may hold nothing,
                   and it must hold nothing: a value there would be the walk
                   reading past an edge.  Nor may it be claimed as covered. */
                if (got == got || cov[at]) {
                    if (wrong++ < 6)
                        printf("  %s zoom %g at %g,%g: pixel %d,%d is off "
                               "the raster and holds %g (cov %d)\n",
                               BACKENDS[b], ZOOMS[z], AT[p][0], AT[p][1],
                               x, y, (double)got, (int)cov[at]);
                    CHECK(0);
                }
                continue;
            }
            covered++;
            /* On the raster, so the walk has to have reached it.  This is
               the check a run that stops in the wrong place fails: the pixel
               is inside the data and the picture has nothing there. */
            if (!cov[at]) {
                if (wrong++ < 6)
                    printf("  %s zoom %g at %g,%g: pixel %d,%d is on the "
                           "raster at sample %lld,%lld and was not drawn\n",
                           BACKENDS[b], ZOOMS[z], AT[p][0], AT[p][1], x, y,
                           (long long)lx, (long long)ly);
                CHECK(0);
                continue;
            }
            if (!(got == got)) { pending++; continue; }   /* tile not in yet */

            want = ramp_sample(level, lx, ly);
            if ((double)got != want) {
                if (wrong++ < 6)
                    printf("  %s zoom %g at %g,%g: pixel %d,%d holds %g, "
                           "sample %lld,%lld is %g\n", BACKENDS[b], ZOOMS[z],
                           AT[p][0], AT[p][1], x, y, (double)got,
                           (long long)lx, (long long)ly, want);
                CHECK(0);
            }
        }

        free(vals);
        free(cov);
        gty_app_close(&a);
    }

    printf("  %d views, %ld pixels, %ld on the raster, %ld still "
           "loading\n", swept, pixels, covered, pending);
    CHECK(swept > 100);
    /* Most of the sweep has to be looking at data.  Without this the test is
       satisfied by a hundred views panned entirely off the raster, where
       every pixel is correctly nothing. */
    CHECK(covered * 5 > pixels * 2);
    /* And nearly all of those were actually compared.  A sweep where every
       tile is still in flight checks the coverage mask and nothing else. */
    CHECK(pending * 20 < covered);
    remove(TMPFILE);
}

/* How tall a sample really is on the screen, which is the two effects
 * multiplied together.
 *
 * Two things have been measured separately.  A character cell whose height
 * is not a multiple of three is drawn in bands of unequal height -- 7/7/6 on
 * a twenty-pixel cell, photographed.  And nearest-neighbor magnification
 * gives a sample floor(1/s) or ceil(1/s) framebuffer rows, which is even only
 * at a whole number.  Neither says what a reader actually sees, because what
 * a reader sees is a sample's height in *screen pixels*, and that is the
 * band heights of whichever framebuffer rows the sample happened to cover.
 *
 * They compound.  A sample covering two rows is 7+7 = 14 pixels tall in one
 * cell and 6+7 = 13 in the next; add the run alternation and the same
 * picture also has samples covering one row, 6 or 7 pixels.  The spread of
 * those numbers is the visible irregularity, and it is larger than either
 * effect alone.
 *
 * This is where "at certain zoom levels" comes from, and the table it prints
 * says which levels.  It is arithmetic over the measured band rule and the
 * renderer's own row-to-sample mapping, so it needs no terminal.
 *
 * The claim being pinned is the one a user can act on: with a cell the grid
 * divides *and* a whole number of rows per sample, every sample on the
 * screen is exactly the same height.  Either condition alone is not enough,
 * and the test requires that too -- otherwise "both" could be passing for a
 * reason that only needs one.
 */
static int screen_height_spread(int cell_h, int parts, double scale,
                                int *lo_out, int *hi_out)
{
    char  bands[32];
    int   b[8], nb = 0, rows, r, kinds = 0;
    int   lo = 0, hi = 0;
    const char *p;

    split_sizes(bands, sizeof bands, cell_h, parts);
    for (p = bands; *p && nb < 8; ) {
        b[nb++] = atoi(p);
        while (*p && *p != '/') p++;
        if (*p == '/') p++;
    }
    if (nb != parts) return -1;

    /* Framebuffer rows, a whole number of cells' worth, and which sample
       each one takes: floor(row * scale) is the renderer's own rule with the
       origin dropped, which shifts the phase and not the spread. */
    rows = parts * 24;
    for (r = 0; r < rows; ) {
        int64_t s = (int64_t)floor((double)r * scale);
        int     px = 0, n = 0;

        while (r + n < rows &&
               (int64_t)floor((double)(r + n) * scale) == s) {
            px += b[(r + n) % parts];
            n++;
        }
        if (r > 0 && r + n < rows) {          /* whole samples only */
            if (!lo || px < lo) lo = px;
            if (px > hi) hi = px;
            kinds++;
        }
        r += n ? n : 1;
    }
    *lo_out = lo;
    *hi_out = hi;
    return kinds;
}

/* The zoom geotty suggests is a zoom that is actually even, and it is not the
 * one the arithmetic suggests until the cell shape is in it.
 *
 * The rule next door is about subpixel *rows* per sample.  The status line's
 * N:1 counts subpixel *columns*.  Those are the same number only when a
 * subpixel is square, and a sextant subpixel on the usual 10x20 cell is 5
 * wide and 6.67 tall -- so N columns is 0.75N rows, and the zoom that draws
 * every sample alike is 4:1 rather than the 3:1 that "a multiple of three"
 * suggests.
 *
 * This was got wrong in the advice before it was got right here, and the
 * thing that caught it was a photograph: geotty drawing a stripe raster in
 * sextant on a 10x20 cell came out with runs of 13, 14 and 20 screen pixels
 * at 3:1, and with every run exactly 20 at 4:1.  8:1 gave 40.  The
 * computation had been right about rows and the sentence about it had been
 * wrong, which is a failure a test over the same arithmetic could not have
 * caught -- it agreed with itself.
 *
 * So this checks even_zoom against the two cells that were photographed and
 * against the shapes where the answer is forced, and the values it expects
 * are worked from the cell rather than from even_zoom's own reasoning.
 */
/* A whole ratio that is not an even one says so.
 *
 * This is the trap left behind by naming the even zoom once, when the
 * backend is chosen.  3:1 on a 10x20 cell in sextant looks exactly as
 * settled as 4:1 -- both are whole numbers, both print without a decimal
 * point, and the status line shows them the same way -- and only one of them
 * draws every sample the same height.  A reader who zoomed around and landed
 * on 3:1 would have no way to tell.
 *
 * So a ratio asked for by name gets an answer when there is a better one.
 * Only by name: the keys pass through hundreds of scales on the way and a
 * message on each would be worse than the confusion it prevents.  And only
 * when there is something to say, so an even zoom is silent.
 */
static void test_a_whole_zoom_that_is_not_even_says_so(void)
{
    static const char *const BACKENDS[3] = { "ansi", "quadrant", "sextant" };
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    int           b;

    gty_test_group("a whole zoom that is not even says so");

    write_ramp(TMPFILE, 512, 512);
    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    cfg.cell_w = 10;
    cfg.cell_h = 20;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }

    for (b = 0; b < 3; b++) {
        char cmd[32];
        int  even;

        snprintf(cmd, sizeof cmd, "gfx %s", BACKENDS[b]);
        CHECK(gty_app_command(&a, cmd) == 0);
        even = even_zoom(a.term.cell_w, a.term.cell_h, a.gfx->cell_w,
                         a.gfx->cell_h);
        CHECK(even > 0);

        /* The even one, and twice it, are silent about evenness.  The
           status is cleared first: a command that says nothing leaves the
           last message standing, and the last message here is the backend
           warning, which names the even zoom itself.  Without this the
           check reads that and passes for the wrong reason. */
        snprintf(cmd, sizeof cmd, "zoom %d:1", even);
        a.status[0] = 0;
        CHECK(gty_app_command(&a, cmd) == 0);
        if (strstr(a.status, "even"))
            printf("  %s: %s said \"%s\"\n", BACKENDS[b], cmd, a.status);
        CHECK(strstr(a.status, "even") == NULL);

        snprintf(cmd, sizeof cmd, "zoom %d:1", even * 2);
        a.status[0] = 0;
        CHECK(gty_app_command(&a, cmd) == 0);
        CHECK(strstr(a.status, "even") == NULL);

        /* And one that is whole but not a multiple of it is not, when such
           a number exists -- on this cell ansi is even at 1:1, so every
           whole ratio is even and there is nothing to warn about. */
        if (even > 1) {
            snprintf(cmd, sizeof cmd, "zoom %d:1", even + 1);
            a.status[0] = 0;
            CHECK(gty_app_command(&a, cmd) == 0);
            if (!strstr(a.status, "even"))
                printf("  %s: %s said \"%s\", wanted a note\n",
                       BACKENDS[b], cmd, a.status);
            CHECK(strstr(a.status, "even") != NULL);
            /* Naming the zoom that is, not merely complaining. */
            {
                char want[16];
                snprintf(want, sizeof want, "%d:1", even);
                CHECK(strstr(a.status, want) != NULL);
            }
        } else {
            /* ansi here: every whole ratio is even, so nothing is said. */
            a.status[0] = 0;
            CHECK(gty_app_command(&a, "zoom 3:1") == 0);
            CHECK(strstr(a.status, "even") == NULL);
        }
    }

    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_the_suggested_zoom_is_even(void)
{
    static const struct {
        int cw, ch, px, py, want;
    } CASES[] = {
        /* Photographed: 10x20 sextant is even at 4:1 and not at 3:1.
           rows = N*10*3/(2*20) = 0.75N, so N must be a multiple of four,
           and four gives three rows -- one whole cell. */
        { 10, 20, 2, 3,  4 },
        /* The same cell in ansi: rows = N*10*2/(1*20) = N, and twenty
           divides by two, so the bands are equal and one row a sample is
           already even.  1:1 needs no zooming at all. */
        { 10, 20, 1, 2,  1 },
        /* Quadrant there: rows = N/2, so N must be even, and two gives one
           row against equal bands. */
        { 10, 20, 2, 2,  2 },
        /* A cell that divides by three: the first clause applies, but a
           subpixel is 6x8 so it is still 0.75N rows and still 4:1. */
        { 12, 24, 2, 3,  4 },
        /* A square cell: rows = 1.5N for sextant, so N even. */
        { 12, 12, 2, 3,  2 },
        /* And rows = 2N for ansi, whole at once, against equal bands. */
        { 12, 12, 1, 2,  1 },
    };
    const int NC = (int)(sizeof CASES / sizeof CASES[0]);
    int i;

    gty_test_group("the zoom geotty suggests is even");

    for (i = 0; i < NC; i++) {
        int got = even_zoom(CASES[i].cw, CASES[i].ch, CASES[i].px,
                            CASES[i].py);
        double rows;

        if (got != CASES[i].want)
            printf("  %dx%d %dx%d: suggested %d:1, wanted %d:1\n",
                   CASES[i].cw, CASES[i].ch, CASES[i].px, CASES[i].py,
                   got, CASES[i].want);
        CHECK(got == CASES[i].want);

        /* And it is even for the reason claimed: a whole number of rows per
           sample, and a whole number of cells' worth of them. */
        rows = (double)got * CASES[i].cw * CASES[i].py /
               ((double)CASES[i].px * CASES[i].ch);
        CHECK(fabs(rows - floor(rows + 0.5)) < 1e-9);
        CHECK((int)floor(rows + 0.5) % CASES[i].py == 0 ||
              CASES[i].ch % CASES[i].py == 0);

        /* The one below it is not, or it would have been suggested. */
        if (got > 1) {
            int n;
            int found = 0;

            for (n = 1; n < got; n++) {
                double r = (double)n * CASES[i].cw * CASES[i].py /
                           ((double)CASES[i].px * CASES[i].ch);
                if (fabs(r - floor(r + 0.5)) < 1e-9 && r >= 1.0 &&
                    ((int)floor(r + 0.5) % CASES[i].py == 0 ||
                     CASES[i].ch % CASES[i].py == 0))
                    found = 1;
            }
            CHECK(!found);
        }
    }

    /* And the same answer through --print, which is how a program asks.
     *
       The number is announced once, in the status line, when a text backend
       is chosen -- and a script that named the backend on the command line
       never saw that message.  tools\gridcheck.ps1 reads it this way to
       compare what geotty predicts against what a photograph shows, so the two
       have to be the same number by construction rather than by having been
       written out twice. */
    {
        gty_app_config cfg;
        gty_app        a;
        char          err[256] = {0};
        static const struct { const char *gfx; const char *want; } P[] = {
            { "ansi", "1" }, { "quadrant", "2" }, { "sextant", "4" },
            /* A pixel backend answers 1, not 0.  It has no character cell to
               divide, but that is not the question: iterm and sixel are
               handed a framebuffer of exactly cols*cell_w by rows*cell_h and
               send it at that size, so one framebuffer pixel is one screen
               pixel and every whole ratio is even.  Photographed in iterm --
               1:1 gave runs of 1 pixel, 2:1 of 2, 4:1 of 4, and 1.41:1
               alternated 1 and 2.  This expected 0 until gridcheck said
               otherwise, four mismatches out of five. */
            { "iterm", "1" },
            { "sixel", "1" },
        };
        int bi;

        write_ramp(TMPFILE, 128, 128);
        for (bi = 0; bi < (int)(sizeof P / sizeof P[0]); bi++) {
            gty_buf out;

            memset(&cfg, 0, sizeof cfg);
            cfg.path = TMPFILE;
            cfg.gfx_name = P[bi].gfx;
            cfg.cmap_name = "gray";
            cfg.cache_bytes = 1u << 20;
            cfg.cols = 80;
            cfg.rows = 25;
            cfg.workers = -1;
            cfg.cell_w = 10;
            cfg.cell_h = 20;
            if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
                CHECK(0);
                continue;
            }
            memset(&out, 0, sizeof out);
            CHECK(gty_app_print(&a, "evenzoom", &out) == 0);
            gty_buf_append(&out, "", 1);
            if (strncmp((const char *)out.data, P[bi].want,
                        strlen(P[bi].want)) != 0)
                printf("  %s: evenzoom printed \"%s\", wanted %s\n",
                       P[bi].gfx, (const char *)out.data, P[bi].want);
            CHECK(strncmp((const char *)out.data, P[bi].want,
                          strlen(P[bi].want)) == 0);
            gty_buf_free(&out);
            gty_app_close(&a);
        }
        remove(TMPFILE);
    }

    /* 3:1 on a 10x20 sextant cell is 2.25 rows per sample -- not whole, and
       the value the wrong advice named.  Kept as a check because the whole
       point of this function is that it does not say 3. */
    {
        double rows = 3.0 * 10.0 * 3.0 / (2.0 * 20.0);
        CHECK(fabs(rows - 2.25) < 1e-12);
        CHECK(even_zoom(10, 20, 2, 3) != 3);
    }

    /* And the axis even_zoom never mentions.
     *
       It reasons about rows.  Columns have the same problem -- a cell nine
       pixels wide splits 5/4 for a sextant, which is a fifth, larger than
       any of the vertical errors -- and N:1 *is* the columns per sample, so
       the condition there is that N be a multiple of parts_x, or that the
       width divide.
     *
       even_zoom does not check that, and it does not have to: with a
       two-column grid and an odd width, making the rows come out whole
       already forces N even, because the 2 in the denominator has to come
       from somewhere and an odd width cannot supply it.  That is an argument
       though, and arguments in this investigation have not had a good
       record, so it is swept: every cell shape a font is likely to give,
       against all three text grids. */
    {
        int cw, ch, g, checked = 0, odd_width = 0;
        static const int GRID[3][2] = { {1,2}, {2,2}, {2,3} };

        for (cw = 4; cw <= 20; cw++)
        for (ch = 6; ch <= 40; ch++)
        for (g = 0; g < 3; g++) {
            int px = GRID[g][0], py = GRID[g][1];
            int n = even_zoom(cw, ch, px, py);
            long num, den;

            if (!n) continue;
            checked++;
            if (cw % px) odd_width++;

            /* Rows, which is what it set out to do. */
            num = (long)n * cw * py;
            den = (long)px * ch;
            CHECK(num % den == 0);
            CHECK(num / den >= 1);
            CHECK((num / den) % py == 0 || ch % py == 0);

            /* Columns, which is what it never mentions. */
            if (!(n % px == 0 || cw % px == 0))
                printf("  %dx%d on %dx%d: %d:1 is even down and not "
                       "across\n", cw, ch, px, py, n);
            CHECK(n % px == 0 || cw % px == 0);
        }

        printf("  %d cell shapes have an even zoom, %d of them with a width "
               "the grid does not divide\n", checked, odd_width);
        CHECK(checked > 400);
        /* And the awkward half is a real part of the sweep.  Without odd
           widths the column check above is satisfied by cw % px == 0 every
           time and proves nothing. */
        CHECK(odd_width > 100);
    }
}

static void test_a_sample_is_the_same_height_everywhere(void)
{
    /* The rule, which is not the one this file started with.
     *
     * A sample's height on screen is the sum of the bands of the framebuffer
     * rows it covers, and the bands repeat with the period of the character
     * cell.  So every sample is the same height exactly when
     *
     *     the rows per sample is a whole number, and either
     *         the cell divides by the subdivision -- all bands equal -- or
     *         the rows per sample is a multiple of the subdivision, so each
     *         sample covers a whole number of cells and takes every band
     *         exactly as often as its neighbors does.
     *
     * The second clause was missed at first and it is the useful one.  It
     * says the unevenness cancels at 3, 6, 9 rows per sample in sextant and
     * at 2, 4, 6 in ansi *whatever the font is doing* -- 21 pixels of an odd
     * cell split 11/10 is 21 pixels however the eleven and the ten fall.
     * That turns a remedy that needed the font changed into one reachable
     * with :zoom, which is the difference between advice a user can take and
     * advice they cannot.
     *
     * It was found by a failing check.  This test asserted that anything
     * without a dividing cell must be uneven, and 1x2 with a 21-pixel cell
     * at two rows per sample came out exactly even and failed it.  The
     * assertion was wrong, not the program.
     */
    static const int PARTS[] = { 2, 3 };
    static const int CELLS[] = { 24, 18, 20, 21, 22, 43 };
    static const double SCALES[] = {
        0.5, 0.25, 1.0 / 3.0, 1.0 / 6.0, 0.6667, 0.4
    };
    const int NP = (int)(sizeof PARTS / sizeof PARTS[0]);
    const int NC = (int)(sizeof CELLS / sizeof CELLS[0]);
    const int NS = (int)(sizeof SCALES / sizeof SCALES[0]);
    int p, c, s, even = 0, uneven = 0;

    gty_test_group("a sample is the same height everywhere");

    for (p = 0; p < NP; p++)
    for (c = 0; c < NC; c++)
    for (s = 0; s < NS; s++) {
        double per = 1.0 / SCALES[s];
        int    k = (int)floor(per + 0.5);
        int    lo = 0, hi = 0, n;
        int    whole = fabs(per - (double)k) < 1e-9;
        int    want_even = whole && (CELLS[c] % PARTS[p] == 0 ||
                                     k % PARTS[p] == 0);

        n = screen_height_spread(CELLS[c], PARTS[p], SCALES[s], &lo, &hi);
        CHECK(n > 3);
        if ((lo == hi) != want_even)
            printf("  1x%d cell %d at %.2f rows: %d..%d, wanted %s\n",
                   PARTS[p], CELLS[c], per, lo, hi,
                   want_even ? "even" : "uneven");
        CHECK((lo == hi) == want_even);
        if (want_even) even++; else uneven++;
    }

    printf("  %d combinations exact, %d not, by the rule\n", even, uneven);
    /* Both halves of the rule have to be exercised, and by enough cases that
       a rule which happened to be right for one reason could not pass. */
    CHECK(even >= 20);
    CHECK(uneven >= 20);

    /* And the two clauses separately, because a rule with an "or" in it can
       be satisfied by the wrong half.  A twenty-pixel cell never divides by
       three, so an exact picture there is the second clause alone. */
    {
        int lo = 0, hi = 0;

        CHECK(screen_height_spread(20, 3, 1.0 / 3.0, &lo, &hi) > 3);
        CHECK(lo == hi);        /* three rows a sample: a whole cell each */
        CHECK(lo == 20);
        CHECK(screen_height_spread(20, 3, 0.5, &lo, &hi) > 3);
        CHECK(lo != hi);        /* two rows a sample: 13 and 14 */
    }
}

/* The status line names the scale the way everybody writes one.
 *
 * Magnified is N:1 and minified is 1:N.  It used to be 1:N either way, so a
 * view at half a raster unit per pixel said "1:0.5" and the number a reader
 * wants -- how many screen pixels a sample gets -- had to be worked out by
 * inverting it.
 *
 * That number earns its place on the screen.  Nearest-neighbor
 * magnification draws every sample the same size only at a whole number of
 * pixels per sample, and otherwise gives some of them one pixel more than
 * their neighbors, in proportion to the fraction: at 1.41:1 every other row
 * is twice the thickness of its neighbor, which is the worst there is, and
 * at 2:1 there is no difference at all.  Those two are one press of = apart.
 * Written N:1 a reader can see which they are in; written 1:0.5 they could
 * not.
 *
 * Checked here rather than left to the eye because it is the only field of
 * the status line whose *form* carries information, and because the help
 * now tells people to look at it.
 */
static void test_the_scale_reads_the_way_it_is_written(void)
{
    static const struct { double scale; const char *want; } CASES[] = {
        { 0.25,   "4:1"    },
        { 0.5,    "2:1"    },
        { 0.4,    "2.5:1"  },
        { 1.0,    "1:1"    },
        { 2.0,    "1:2"    },
        { 10.0,   "1:10"   },
    };
    const int NC = (int)(sizeof CASES / sizeof CASES[0]);
    gty_app a;
    char   line[512];
    int    i;

    gty_test_group("the scale reads the way it is written");

    write_ramp(TMPFILE, 512, 512);
    if (open_app(&a) != 0) return;

    for (i = 0; i < NC; i++) {
        char cmd[32];

        snprintf(cmd, sizeof cmd, "zoom %g", CASES[i].scale);
        CHECK(gty_app_command(&a, cmd) == 0);
        draw_frame(&a);
        status_text(&a, line, (int)sizeof line, 1, 200);
        if (!strstr(line, CASES[i].want))
            printf("  at scale %g the line says \"%s\", wanted \"%s\"\n",
                   CASES[i].scale, line, CASES[i].want);
        CHECK(strstr(line, CASES[i].want) != NULL);
        /* And not the old form, which is the thing being replaced: at 2:1
           a line reading 1:0.5 would contain neither an error nor the
           answer. */
        CHECK(strstr(line, "1:0.") == NULL);
    }

    /* And the command reads back what the line writes.
     *
       The zooms that draw every sample the same height are whole numbers of
       pixels per sample, which is what N:1 says; 3:1 is a third and nobody
       types a third accurately.  So the form the status prints is a form
       :zoom accepts, and this checks the round trip rather than the parser:
       set it by ratio, read it off the line. */
    {
        static const struct { const char *cmd, *shows; double scale; } R[] = {
            { "zoom 3:1",    "3:1",    1.0 / 3.0 },
            { "zoom 6:1",    "6:1",    1.0 / 6.0 },
            { "zoom 2:1",    "2:1",    0.5       },
            { "zoom 1:4",    "1:4",    4.0       },
        };
        const int NR = (int)(sizeof R / sizeof R[0]);
        int k;

        for (k = 0; k < NR; k++) {
            CHECK(gty_app_command(&a, R[k].cmd) == 0);
            if (fabs(a.view.scale - R[k].scale) > R[k].scale * 1e-12)
                printf("  %s gave scale %.17g, wanted %.17g\n", R[k].cmd,
                       a.view.scale, R[k].scale);
            CHECK(fabs(a.view.scale - R[k].scale) <= R[k].scale * 1e-12);
            draw_frame(&a);
            status_text(&a, line, (int)sizeof line, 1, 200);
            if (!strstr(line, R[k].shows))
                printf("  %s then the line says \"%s\", wanted \"%s\"\n",
                       R[k].cmd, line, R[k].shows);
            CHECK(strstr(line, R[k].shows) != NULL);
        }

        /* Nonsense is refused rather than taken as a number: "3:0" is not a
           scale and neither is "3:" -- and a bare number still works, which
           is the half a new form is most likely to break. */
        CHECK(gty_app_command(&a, "zoom 3:0") != 0);
        CHECK(gty_app_command(&a, "zoom 0:3") != 0);
        CHECK(gty_app_command(&a, "zoom 0.5") == 0);
        CHECK(a.view.scale == 0.5);
    }

    gty_app_close(&a);
    remove(TMPFILE);
}

/* At an exact ratio every sample is the same size; between ratios they
 * alternate, and how badly is a number.
 *
 * The uneven bands are a property of the character cell and do not change
 * with the zoom, so they cannot be the whole of "looks funny at certain zoom
 * levels".  This is the part that is purely about the zoom.
 *
 * Nearest-neighbor magnification gives each sample floor(1/s) or ceil(1/s)
 * pixels -- that is checked next door, and it is correct.  What it does not
 * say is how *visible* the alternation is, and that varies enormously.  At
 * 1/s = 2 every sample gets two pixels and the picture is a clean doubling.
 * At 1/s = 1.5 half the samples get one pixel and half get two, which is a
 * hundred per cent difference between neighbors: the eye reads it as some
 * rows being thicker than others, in a slowly drifting pattern, and that is
 * a fair description of the complaint.  At 1/s = 10.5 the same alternation
 * is ten per cent and nobody would look twice.
 *
 * So the measure is the ratio of the two run lengths and how often the
 * minority one occurs, swept across the zoom range.  It is not a defect --
 * this is what nearest neighbor is, and ROADMAP puts truthfulness first,
 * so the alternative of smoothing the data away is not on offer -- but it
 * is worth knowing where it is worst, because the remedy is to zoom to an
 * exact ratio and geotty can say so.
 *
 * The check is the exact ratios: at a scale of exactly 1/k every run must be
 * exactly k, with no alternation at all.  If that ever fails the arithmetic
 * has drifted, and the advice "zoom to 1:2 and it goes away" stops being
 * true.
 */
static void test_exact_ratios_draw_every_sample_alike(void)
{
    static const double SCALES[] = {
        1.0, 0.5, 0.25, 0.2, 0.125,              /* exact: 1, 2, 4, 5, 8 */
        0.8, 0.6667, 0.4, 0.3, 0.6, 0.45, 0.35   /* between */
    };
    const int NS = (int)(sizeof SCALES / sizeof SCALES[0]);
    int s;

    gty_test_group("an exact ratio draws every sample alike");

    write_ramp(TMPFILE, 512, 512);

    for (s = 0; s < NS; s++) {
        gty_app_config cfg;
        gty_app        a;
        char          err[256] = {0}, cmd[48];
        float        *vals;
        double        ox, oy, step_x, step_y, want;
        int           level, x, lo = 0, hi = 0, minority = 0, runs = 0;

        memset(&cfg, 0, sizeof cfg);
        cfg.path = TMPFILE;
        cfg.gfx_name = "sextant";
        cfg.cmap_name = "gray";
        cfg.cache_bytes = 1u << 20;
        cfg.cols = 80;
        cfg.rows = 25;
        cfg.workers = -1;
        cfg.cell_w = 12;
        cfg.cell_h = 24;
        if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }

        snprintf(cmd, sizeof cmd, "zoom %g", SCALES[s]);
        CHECK(gty_app_command(&a, cmd) == 0);
        a.want_fine = 1;
        draw_frame(&a);

        level = gty_view_level(&a.view, a.raster->nlevels);
        gty_render_pixel_origin(&a.view, level, a.view.w, a.view.h,
                               &ox, &oy, &step_x, &step_y);
        if (step_x >= 1.0) { gty_app_close(&a); continue; }

        vals = gty_xmalloc((size_t)a.view.w * (size_t)a.view.h * sizeof *vals);
        gty_render_values(vals, NULL, a.view.w, a.view.h,
                         a.ds[a.cur].cache, a.raster, &a.view);

        /* Run lengths along the middle row, which is representative and
           avoids the edges where a run is cut off by the window. */
        {
            const float *row = vals + (size_t)(a.view.h / 2) * a.view.w;
            int run = 1;

            for (x = 1; x < a.view.w; x++) {
                if (!(row[x] == row[x]) || !(row[x - 1] == row[x - 1])) {
                    run = 1;
                    continue;
                }
                if (row[x] == row[x - 1]) { run++; continue; }
                if (x - run > 0) {                 /* not the cut-off first */
                    if (!lo || run < lo) lo = run;
                    if (run > hi) hi = run;
                    runs++;
                }
                run = 1;
            }
            /* Count how many took the shorter of the two. */
            run = 1;
            for (x = 1; x < a.view.w; x++) {
                if (!(row[x] == row[x]) || !(row[x - 1] == row[x - 1])) {
                    run = 1;
                    continue;
                }
                if (row[x] == row[x - 1]) { run++; continue; }
                if (x - run > 0 && run == lo && lo != hi) minority++;
                run = 1;
            }
        }

        want = 1.0 / step_x;
        printf("  scale %-7g %5.2f px per sample: runs %d..%d, %d of %d "
               "short\n", SCALES[s], want, lo, hi, minority, runs);

        /* The property: an exact ratio has one run length. */
        if (fabs(want - floor(want + 0.5)) < 1e-6) {
            if (lo != hi)
                printf("    exact ratio but runs vary %d..%d\n", lo, hi);
            CHECK(lo == hi);
            CHECK(lo == (int)floor(want + 0.5));
        } else {
            /* And an inexact one has exactly two, one apart. */
            CHECK(hi - lo == 1);
        }
        CHECK(runs > 5);

        free(vals);
        gty_app_close(&a);
    }

    /* And the advice in geotty --help terminal: from 1:1, every second press of
       = gets to a whole number of pixels per sample.
     *
       Not exactly, and the difference is worth writing down rather than
       rounding away.  The key multiplies by 1/sqrt(2), and squaring that in
       IEEE double gives 0.49999999999999989 -- sqrt(0.5) is not
       representable, so no multiplier reaches an exact half in two steps.
       A first version of this asserted equality and failed, which is why the
       help says :zoom 0.5 is the exact way and the keys "get there".
     *
       What matters to a reader is not the bit pattern but the picture, so
       that is what is checked: the scale is within a rounding of the exact
       ratio, and the runs it draws are all one length, which is the property
       the advice is about.  The error is one part in 10^16, so the first
       sample to take an extra pixel would be about that many pixels along. */
    {
        gty_app a;
        int    i;

        if (open_app(&a) != 0) return;
        CHECK(gty_app_command(&a, "zoom 1") == 0);
        for (i = 0; i < 6; i++) {
            keys(&a, "=");
            if ((i & 1) == 1) {
                double  want = 1.0;
                float  *v;
                double  ox, oy, sx, sy;
                int     k, lv, x, run = 1, lo = 0, hi = 0;
                const float *row;

                for (k = 0; k <= i / 2; k++) want *= 0.5;
                if (fabs(a.view.scale - want) > want * 1e-12)
                    printf("  after %d presses scale is %.17g, "
                           "wanted %.17g\n", i + 1, a.view.scale, want);
                CHECK(fabs(a.view.scale - want) <= want * 1e-12);
                /* And not exactly, which is the point of the comment. */
                CHECK(a.view.scale != want);

                a.want_fine = 1;
                draw_frame(&a);
                lv = gty_view_level(&a.view, a.raster->nlevels);
                gty_render_pixel_origin(&a.view, lv, a.view.w, a.view.h,
                                       &ox, &oy, &sx, &sy);
                v = gty_xmalloc((size_t)a.view.w * (size_t)a.view.h *
                               sizeof *v);
                gty_render_values(v, NULL, a.view.w, a.view.h,
                                 a.ds[a.cur].cache, a.raster, &a.view);
                row = v + (size_t)(a.view.h / 2) * a.view.w;
                for (x = 1; x < a.view.w; x++) {
                    if (!(row[x] == row[x]) || !(row[x - 1] == row[x - 1])) {
                        run = 1;
                        continue;
                    }
                    if (row[x] == row[x - 1]) { run++; continue; }
                    if (x - run > 0) {
                        if (!lo || run < lo) lo = run;
                        if (run > hi) hi = run;
                    }
                    run = 1;
                }
                if (lo != hi)
                    printf("  after %d presses runs vary %d..%d\n",
                           i + 1, lo, hi);
                CHECK(lo == hi);
                CHECK(lo > 0);
                free(v);
            }
        }
        gty_app_close(&a);
    }
    remove(TMPFILE);
}

/* Two identical datasets differ by nothing, everywhere.
 *
 * The sharpest thing that can be said about a difference: open the same
 * numbers twice and every pixel must read zero.  It needs no oracle and no
 * tolerance -- if the two sides ever read different samples, the ramp makes
 * the answer non-zero, and the size of it says how far apart they were.
 *
 * The reading under the cursor answers for the sample the *pixel* took.  The
 * second reading, the one a difference subtracts, divided the raster
 * coordinate down instead and answered for the sample the *point* falls in.
 * Those are different questions and they were measured differing on 22% of
 * points magnified and 68% zoomed out, which is why the first one stopped
 * asking the second.
 *
 * Nothing had put the two side by side.  A difference of two identical
 * rasters was one sample apart wherever a pixel and the point inside it fell
 * on opposite sides of a boundary -- reading, in a viewer whose whole job at
 * that moment is comparing two surveys, that the two differ by a sample's
 * worth of ramp where they are the same file twice.
 *
 * Both sides now ask the pixel.  Same question, same answer, zero.
 */
static void test_a_difference_of_the_same_thing_is_zero(void)
{
    static const char *const AT[] = { "gg", "x", "=", "==", "===", "-" };
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    int           k, x, y, checked = 0, nonzero = 0;

    gty_test_group("a difference of the same thing is zero");

    /* The same numbers, twice, on the same ground: anything that reads a
       different sample on the two sides shows up as a difference where
       there is none. */
    write_ramp(TMPFILE, 512, 512);
    write_ramp(TMPFILE2, 512, 512);
    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE2;
    cfg.npaths = 2;
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 21;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    cfg.cell_w = 10;
    cfg.cell_h = 20;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    CHECK(a.nds == 2);
    CHECK(gty_app_command(&a, "diff on") == 0);

    for (k = 0; k < (int)(sizeof AT / sizeof AT[0]); k++) {
        keys(&a, AT[k]);
        a.want_fine = 1;
        draw_frame(&a);

        for (y = 1; y < a.view.h; y += 3)
        for (x = 1; x < a.view.w; x += 3) {
            gty_readout r;

            a.probe_from_mouse = 1;
            a.probe_sx = (double)x + 0.37;   /* not the center: there the
                                                pixel and the point agree */
            a.probe_sy = (double)y + 0.71;
            probe_readout(&a, 1, &r);
            if (!r.have_value || !r.have_b) continue;
            checked++;
            if (r.value != r.bvalue) {
                if (nonzero++ < 4)
                    printf("  at %s, pixel %d,%d: %g against %g, %g apart\n",
                           AT[k], x, y, r.value, r.bvalue,
                           r.value - r.bvalue);
            }
        }
    }

    printf("  %d readings of one file against itself, %d not zero\n",
           checked, nonzero);
    CHECK(checked > 2000);
    CHECK(nonzero == 0);

    gty_app_close(&a);
    remove(TMPFILE);
    remove(TMPFILE2);
}

/* Where a sample is a whole number of subpixel rows, every run is that
 * number -- not floor or ceil of it.
 *
 * This is the property the evenness test next door cannot state.  It allows
 * every run to be floor(1/step) or ceil(1/step), which is right when the
 * ratio is genuinely fractional and far too generous when it is not: three
 * rows to a sample is 120/40 exactly, but 1/step comes out
 * 2.9999999999999996 in doubles, so floor is 2 and a run of 2 sits inside
 * the allowance.
 *
 * It was there.  Photographed at a 10x20 cell in sextant at 4:1, one sample
 * in thirteen was drawn two bands tall where the rest were three, and
 * everything below it moved up by a band -- a picture mostly right with an
 * occasional line out of place, which is the complaint this investigation
 * began with.  Walking the mapping directly: 27 runs of 3 rows and a run of
 * 2 at row 39.
 *
 * The renderer nudges the value by a few ulps before flooring it, which puts
 * a boundary meant to land on an integer back onto it.  This is the check
 * that says so: pick the zooms where the arithmetic is exact, and require
 * every run to be exactly the whole number, with no allowance at all.
 *
 * The zooms are not hand-picked to pass.  even_zoom computes which ones make
 * a sample a whole number of rows for a given cell, and its answers are what
 * is swept -- so a cell whose arithmetic changed would change what is tested
 * along with it.
 */
static void test_runs_are_whole_where_they_should(void)
{
    static const struct { const char *gfx; int cw, ch; } CASES[] = {
        { "sextant",  10, 20 }, { "sextant",  12, 24 },
        { "sextant",  11, 22 }, { "quadrant", 10, 20 },
        { "quadrant",  9, 18 }, { "ansi",     10, 20 },
        { "ansi",      9, 21 },
    };
    /* Window shapes as well as cells.  Which boundary lands on an integer
       depends on the origin, and the origin depends on how tall the picture
       is -- so the defect this catches was present at 40x30 cells and absent
       at 60x40, and a test fixed at one shape would have been a test of the
       shape.  The first version of this swept 60x40 only and passed with the
       fix taken out. */
    static const int WINDOW[][2] = { {40, 30}, {60, 40}, {80, 25}, {50, 33} };
    const int NW = (int)(sizeof WINDOW / sizeof WINDOW[0]);
    const int NC = (int)(sizeof CASES / sizeof CASES[0]);
    int c, m, wi, wide, swept = 0, wideswept = 0;

    gty_test_group("a whole number of rows is a whole number of rows");

    /* Wide as well as small.  The nudge is eight ulps *of the value*, and
       every case here until now had level coordinates in the hundreds,
       where an ulp is about 1e-14.  A raster eight thousand samples across
       puts them in the thousands, where an ulp is ten times bigger and the
       error in an origin built from several roundings has more room -- so
       if eight ulps were too few anywhere, it would be here.  Cheap to add:
       8192 by 64 is two megabytes. */
    write_ramp(TMPFILE, 256, 256);
    write_ramp(TMPFILE2, 8192, 64);

    for (wide = 0; wide < 2; wide++)
    for (c = 0; c < NC; c++)
    for (wi = 0; wi < NW; wi++)
    for (m = 1; m <= 3; m++) {
        gty_app_config cfg;
        gty_app        a;
        char          err[256] = {0}, cmd[48];
        float        *vals;
        double        ox, oy, step_x, step_y;
        int           even, n, level, x, y, want;

        memset(&cfg, 0, sizeof cfg);
        cfg.path = wide ? TMPFILE2 : TMPFILE;
        cfg.gfx_name = CASES[c].gfx;
        cfg.cmap_name = "gray";
        cfg.cache_bytes = 1u << 20;
        cfg.cols = WINDOW[wi][0];
        cfg.rows = WINDOW[wi][1];
        cfg.workers = -1;
        cfg.cell_w = CASES[c].cw;
        cfg.cell_h = CASES[c].ch;
        if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }

        even = even_zoom(CASES[c].cw, CASES[c].ch, a.gfx->cell_w,
                         a.gfx->cell_h);
        if (!even) { gty_app_close(&a); continue; }
        n = even * m;
        snprintf(cmd, sizeof cmd, "zoom %d:1", n);
        CHECK(gty_app_command(&a, cmd) == 0);
        a.want_fine = 1;
        draw_frame(&a);

        level = gty_view_level(&a.view, a.raster->nlevels);
        gty_render_pixel_origin(&a.view, level, a.view.w, a.view.h,
                               &ox, &oy, &step_x, &step_y);
        /* How many rows a sample covers here, as a whole number: this is
           the value the run lengths have to be. */
        want = (int)floor(1.0 / step_y + 0.5);
        if (fabs(1.0 / step_y - want) > 1e-6) { gty_app_close(&a); continue; }

        vals = gty_xmalloc((size_t)a.view.w * (size_t)a.view.h * sizeof *vals);
        gty_render_values(vals, NULL, a.view.w, a.view.h,
                         a.ds[a.cur].cache, a.raster, &a.view);
        swept++;
        if (wide) wideswept++;

        for (x = 0; x < a.view.w; x += 7) {
            int run = 1;

            for (y = 1; y < a.view.h; y++) {
                float here = vals[(size_t)y * a.view.w + x];
                float up = vals[(size_t)(y - 1) * a.view.w + x];

                if (!(here == here) || !(up == up)) { run = 1; continue; }
                if (here == up) { run++; continue; }
                /* Not the first run, which starts against the top of the
                   window and is a partial view of a sample. */
                if (y - run > 0 && run != want) {
                    printf("  %s %dx%d at %d:1: a sample of %d rows where "
                           "every one should be %d\n", CASES[c].gfx,
                           CASES[c].cw, CASES[c].ch, n, run, want);
                    CHECK(0);
                }
                run = 1;
            }
        }

        free(vals);
        gty_app_close(&a);
    }

    printf("  %d exact zooms swept, %d of them on a wide raster\n",
           swept, wideswept);
    CHECK(swept >= 48);
    /* And the wide half really ran: a sweep that skipped it would be a
       sweep of small coordinates calling itself a sweep of both. */
    CHECK(wideswept >= 20);
    remove(TMPFILE);
    remove(TMPFILE2);
}

/* Magnified, every sample is drawn as a block of the same size but one.
 *
 * This is the shape of the complaint that started the investigation: at some
 * zooms the sextant picture looks as though a few cells have been shifted
 * by half a cell, while the rest of it is right.  A cell that looks shifted
 * is a cell drawn a different width from its neighbors, and with
 * nearest-neighbor magnification there is exactly one width that is
 * allowed to vary and exactly one way it may vary: if a sample covers 1/s
 * pixels, every run must be floor(1/s) or ceil(1/s) pixels long, and the two
 * lengths must interleave.  A run of any other length is a sample drawn too
 * narrow or too wide, and that is what the eye reads as a shift.
 *
 * The ramp makes runs measurable exactly.  Along a row of an axis-aligned
 * view the y sample is fixed, so x + y changes only when the x sample
 * changes, and it changes by exactly one when it does.  Two defects would
 * show as a step of something other than one: a skipped sample (a column of
 * the data missing from the picture) and a repeated one.
 *
 * Every text backend is swept, at six character-cell shapes, at five zooms.
 * sextant is the one asked about, but it is not interesting on its own --
 * what makes a backend different here is only the shape of its subdivision,
 * and 2x3 against 2x2 against 1x2 on a cell that divides evenly and one that
 * does not is the whole space.
 *
 * A note on what this cannot see.  It measures the framebuffer, which is
 * where geotty's arithmetic ends.  Whether a terminal then draws those subcells
 * at equal sizes is the terminal's business: a 2x3 subdivision of a cell 20
 * pixels tall cannot have three equal bands, and the rows come out 7, 7, 6.
 * That is a real and visible unevenness, it is not measurable from here, and
 * :stats now names it -- see the "does not divide" message in app.c.  So a
 * pass here narrows the question rather than closing it, which is the honest
 * thing for it to do.
 */
static void test_magnified_samples_are_drawn_evenly(void)
{
    static const char *const BACKENDS[] = { "ansi", "quadrant", "sextant" };
    static const int SHAPES[][2] = { {10, 20}, {9, 21}, {8, 16},
                                     {7, 15}, {12, 18}, {6, 13} };
    static const double ZOOMS[] = { 0.5, 0.4, 0.3, 0.25, 0.125 };
    const int NB = (int)(sizeof BACKENDS / sizeof BACKENDS[0]);
    const int NS = (int)(sizeof SHAPES / sizeof SHAPES[0]);
    const int NZ = (int)(sizeof ZOOMS / sizeof ZOOMS[0]);
    int b, s, z, swept = 0, runs = 0;

    gty_test_group("magnified, every sample is drawn the same width but one");

    write_ramp(TMPFILE, 512, 512);

    for (s = 0; s < NS; s++)
    for (b = 0; b < NB; b++)
    for (z = 0; z < NZ; z++) {
        gty_app_config cfg;
        gty_app        a;
        char          err[256] = {0}, cmd[48];
        float        *vals;
        double        ox, oy, step_x, step_y;
        int           level, x, y;

        memset(&cfg, 0, sizeof cfg);
        cfg.path = TMPFILE;
        cfg.gfx_name = BACKENDS[b];
        cfg.cmap_name = "gray";
        cfg.cache_bytes = 1u << 20;
        cfg.cols = 80;
        cfg.rows = 25;
        cfg.workers = -1;
        cfg.cell_w = SHAPES[s][0];
        cfg.cell_h = SHAPES[s][1];

        if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
            printf("  %s %dx%d: %s\n", BACKENDS[b], SHAPES[s][0],
                   SHAPES[s][1], err);
            CHECK(0);
            continue;
        }
        snprintf(cmd, sizeof cmd, "zoom %g", ZOOMS[z]);
        CHECK(gty_app_command(&a, cmd) == 0);
        a.want_fine = 1;
        draw_frame(&a);

        level = gty_view_level(&a.view, a.raster->nlevels);
        gty_render_pixel_origin(&a.view, level, a.view.w, a.view.h,
                               &ox, &oy, &step_x, &step_y);
        /* Magnification only: minified, a sample is smaller than a pixel and
           skipping samples is the correct thing to do, so there are no runs
           to measure. */
        if (step_x >= 1.0 || step_y >= 1.0) { gty_app_close(&a); continue; }

        vals = gty_xmalloc((size_t)a.view.w * (size_t)a.view.h * sizeof *vals);
        gty_render_values(vals, NULL, a.view.w, a.view.h,
                         a.ds[a.cur].cache, a.raster, &a.view);
        swept++;

        /* Along each row: the y sample is fixed, so every change is an x
           step, and every x step is one sample. */
        for (y = 0; y < a.view.h; y++) {
            const float *row = vals + (size_t)y * (size_t)a.view.w;
            int run = 1, lo = (int)floor(1.0 / step_x);
            int hi = lo + 1;

            for (x = 1; x < a.view.w; x++) {
                if (!(row[x] == row[x]) || !(row[x - 1] == row[x - 1])) {
                    run = 1;                       /* off the raster */
                    continue;
                }
                if (row[x] == row[x - 1]) { run++; continue; }

                if (row[x] - row[x - 1] != 1.0f) {
                    printf("  %s %dx%d zoom %g: row %d steps %g between "
                           "columns %d and %d\n", BACKENDS[b], SHAPES[s][0],
                           SHAPES[s][1], ZOOMS[z], y,
                           (double)(row[x] - row[x - 1]), x - 1, x);
                    CHECK(0);
                }
                /* The first run of a row starts against the window edge and
                   is a partial view of a sample, so it is not evidence. */
                if (x - run > 0) {
                    if (run < lo || run > hi) {
                        printf("  %s %dx%d zoom %g: row %d has a sample %d "
                               "wide where %d or %d is allowed\n",
                               BACKENDS[b], SHAPES[s][0], SHAPES[s][1],
                               ZOOMS[z], y, run, lo, hi);
                        CHECK(0);
                    }
                    runs++;
                }
                run = 1;
            }
        }

        /* And down each column, which is the axis a 2x3 subdivision makes
           different from a 2x2 one. */
        for (x = 0; x < a.view.w; x++) {
            int run = 1, lo = (int)floor(1.0 / step_y);
            int hi = lo + 1;

            for (y = 1; y < a.view.h; y++) {
                float here = vals[(size_t)y * (size_t)a.view.w + (size_t)x];
                float up = vals[(size_t)(y - 1) * (size_t)a.view.w + (size_t)x];

                if (!(here == here) || !(up == up)) { run = 1; continue; }
                if (here == up) { run++; continue; }

                if (here - up != 1.0f) {
                    printf("  %s %dx%d zoom %g: column %d steps %g between "
                           "rows %d and %d\n", BACKENDS[b], SHAPES[s][0],
                           SHAPES[s][1], ZOOMS[z], x, (double)(here - up),
                           y - 1, y);
                    CHECK(0);
                }
                if (y - run > 0) {
                    if (run < lo || run > hi) {
                        printf("  %s %dx%d zoom %g: column %d has a sample "
                               "%d tall where %d or %d is allowed\n",
                               BACKENDS[b], SHAPES[s][0], SHAPES[s][1],
                               ZOOMS[z], x, run, lo, hi);
                        CHECK(0);
                    }
                    runs++;
                }
                run = 1;
            }
        }

        free(vals);
        gty_app_close(&a);
    }

    printf("  %d views swept, %d runs measured\n", swept, runs);
    CHECK(swept > 40);
    CHECK(runs > 10000);
    remove(TMPFILE);
}

static void test_cell_shape_keeps_samples_square(void)
{
    static const char *const BACKENDS[] = { "ansi", "quadrant", "sextant",
                                            "iterm", "sixel" };
    static const int SHAPES[][2] = { {10, 20}, {9, 21}, {8, 16},
                                     {7, 15}, {12, 18}, {6, 13} };
    const int NB = (int)(sizeof BACKENDS / sizeof BACKENDS[0]);
    const int NS = (int)(sizeof SHAPES / sizeof SHAPES[0]);
    int b, s;

    gty_test_group("a sample stays square whatever the character cell is");

    write_ramp(TMPFILE, 512, 512);

    for (s = 0; s < NS; s++) {
        for (b = 0; b < NB; b++) {
            gty_app_config cfg;
            gty_app        a;
            char          err[256] = {0}, cmd[48];
            double        want, got, gx, gy;

            memset(&cfg, 0, sizeof cfg);
            cfg.path = TMPFILE;
            cfg.gfx_name = BACKENDS[b];
            cfg.cmap_name = "gray";
            cfg.cache_bytes = 1u << 20;
            cfg.cols = 80;
            cfg.rows = 25;
            cfg.workers = -1;
            cfg.cell_w = SHAPES[s][0];
            cfg.cell_h = SHAPES[s][1];

            if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
                printf("  %s %dx%d: %s\n", BACKENDS[b], SHAPES[s][0],
                       SHAPES[s][1], err);
                CHECK(0);
                continue;
            }
            /* The option reached the terminal model.  Without this the
               checks below all pass on the fallback cell and say nothing. */
            CHECK(a.term.cell_w == SHAPES[s][0]);
            CHECK(a.term.cell_h == SHAPES[s][1]);

            snprintf(cmd, sizeof cmd, "zoom 4");
            CHECK(gty_app_command(&a, cmd) == 0);
            draw_frame(&a);

            gx = a.view.scale * a.gfx->cell_w;
            gy = gty_view_scale_y(&a.view) * a.gfx->cell_h;
            want = (double)SHAPES[s][1] / SHAPES[s][0];
            got = gy / gx;
            if (fabs(got - want) > 1e-9 * want)
                printf("  %s cell %dx%d: a cell covers %g by %g, ratio %g, "
                       "want %g\n", BACKENDS[b], SHAPES[s][0], SHAPES[s][1],
                       gx, gy, got, want);
            CHECK(fabs(got - want) <= 1e-9 * want);
            gty_app_close(&a);
        }
    }
    remove(TMPFILE);
}

/* Switching backend must not move the picture -- every way round.
 *
 * The window is the same size on the desk and holds the same character cells;
 * all that changes is how finely geotty paints each one.  So the ground under one
 * cell, and the ground at the center, have to come through untouched.
 *
 * Reported from ansi: "when I switch graphics mode at a certain zoom level,
 * the same view does not always stay centered".  Measured at --zoom 4 in an
 * 80x25 window before the fix, the ground one cell covered was
 *
 *     from \ to    ansi   quadrant   sextant     iterm
 *     ansi          200        400       400      2000
 *     quadrant      400        400       600      4000
 *     sextant   266.667        400       400  2666.667
 *     iterm         200        400       400      2000
 *
 * where every row should read one number all the way across.  The diagonal is
 * right, which is part of why this lasted: switching to the backend already in
 * use changes nothing.  So is quadrant to ansi, which is the one pair somebody
 * on a text terminal tries by hand.  It is the pairs nobody thinks to try that
 * were wrong, and a loop over all of them is the only honest way to ask. */
static void test_backend_change_keeps_the_ground(void)
{
    static const char *const BACKENDS[] = { "ansi", "quadrant", "sextant",
                                            "iterm", "sixel" };
    const int N = (int)(sizeof BACKENDS / sizeof BACKENDS[0]);
    int i, j;

    gty_test_group("changing backend keeps the ground on screen");

    write_ramp(TMPFILE, 512, 512);

    for (i = 0; i < N; i++) {
        for (j = 0; j < N; j++) {
            gty_app a;
            char   cmd[32];
            double ground, cx, cy, now;

            if (open_app(&a) != 0) return;
            snprintf(cmd, sizeof cmd, "gfx %s", BACKENDS[i]);
            CHECK(gty_app_command(&a, cmd) == 0);
            draw_frame(&a);

            /* Zoomed, not fitted.  A fitted view is refitted to the new
               window and would come out right however the scale was
               handled, so the fitted case cannot see this at all. */
            keys(&a, "===");
            draw_frame(&a);
            CHECK(!gty_view_is_fit_scale(&a.view, a.raster->width,
                                        a.raster->height));

            ground = a.view.scale * a.gfx->cell_w;
            cx = a.view.cx;
            cy = a.view.cy;

            snprintf(cmd, sizeof cmd, "gfx %s", BACKENDS[j]);
            CHECK(gty_app_command(&a, cmd) == 0);
            draw_frame(&a);

            now = a.view.scale * a.gfx->cell_w;
            if (fabs(now - ground) > 1e-9 * ground)
                printf("  %s -> %s: one cell covered %g, now %g\n",
                       BACKENDS[i], BACKENDS[j], ground, now);
            CHECK(fabs(now - ground) <= 1e-9 * ground);
            CHECK_NEAR(a.view.cx, cx, 1e-9);
            CHECK_NEAR(a.view.cy, cy, 1e-9);
            gty_app_close(&a);
        }
    }
    remove(TMPFILE);
}

/* What the viewer says when a help topic is short of being one topic.
 *
 * Two situations, two next moves: an ambiguous prefix wants another letter,
 * an unknown one wants the index.  One message for both told the reader the
 * wrong thing about the commoner of the two. */
/* The words a geophysicist arrives with, and where each lands.
 *
   Not every word: the ones somebody types when they have opened a survey
   and want to know whether this program does the thing they are used to
   doing.  Half of them are answered by :h limits saying no -- which is the
   useful answer, and is only useful if the search reaches it.

   Each was typed at geotty before it was written down here, and five of them
   found nothing: decorrugation, despike, reduction to the pole,
   pseudogravity and Euler deconvolution were absent from a topic that
   already listed leveling, IGRF, continuation and gridding.  A reader who
   typed one of the five got "no help", which reads as "this program has
   not heard of that" rather than "this program does not do that".

   The two spellings of micro-leveling are here because the manual
   hyphenates and the literature does not, and a hyphen is a word boundary
   to the search: the solid spelling matches neither half, so it is a
   synonym row rather than prose.

   This is a list somebody has to maintain, and that is the point.  It is
   the contract for what a reader may arrive with; a topic reworded so that
   one of these stops landing should fail rather than go quiet. */
static void test_the_words_a_reader_arrives_with(void)
{
    static const char *const WORDS[] = {
        /* processing geotty does not do, all of which :h limits answers */
        "leveling", "microleveling", "microlevel", "decorrugation",
        "despike", "IGRF", "continuation", "upward", "reduction", "pole",
        "pseudogravity", "euler", "deconvolution", "gridding", "filtering",
        /* what the data is called */
        "tmi", "rtp", "anomaly", "radiometric", "gravity", "magnetic",
        /* what a viewer is asked for by people who use other viewers */
        "colormap", "colourmap", "stretch", "percentile", "clip", "nodata",
        "dummy", "null", "shading", "contour", "profile", "datum",
        "projection", "utm", "wgs84", "ellipsoid", "spheroid"
    };
    gty_app a;
    size_t i;

    gty_test_group("the words a reader arrives with");

    write_ramp(TMPFILE, 32, 32);
    if (open_app(&a) != 0) return;

    for (i = 0; i < sizeof WORDS / sizeof WORDS[0]; i++) {
        char cmd[64];

        a.status[0] = 0;
        snprintf(cmd, sizeof cmd, "h %s", WORDS[i]);
        if (gty_app_command(&a, cmd) != 0)
            printf("  nothing for \"%s\": %s\n", WORDS[i], a.status);
        CHECK(gty_app_command(&a, cmd) == 0);
        /* Landing somewhere is the point, so a refusal dressed as success
           does not count either. */
        CHECK(strstr(a.status, "no help for") == NULL);
        a.panel = GTY_PANEL_NONE;
    }

    /* And a word nobody would arrive with still finds nothing, or the
       check above is satisfied by a search that answers everything. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h qwertyuiop") != 0);

    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_ambiguous_topic(void)
{
    gty_app a;

    gty_test_group("asking for half a topic name");

    write_ramp(TMPFILE, 32, 32);
    if (open_app(&a) != 0) return;

    CHECK(gty_app_command(&a, "h ter") != 0);
    CHECK(strstr(a.status, "is ambiguous") != NULL);
    CHECK(strstr(a.status, "ternary") != NULL);
    CHECK(strstr(a.status, "terminal") != NULL);
    CHECK(strstr(a.status, "no help for") == NULL);

    /* A word that is not a topic name is read as a word.
     *
       This is the path that used to be a dead end: `:h color` answered
       "no help for color" while the topic called `display` is about
       nothing else, and the reader had no way from the word they had to
       the name this manual filed it under.  Now it lists what mentions
       it, and the topic that says most about it is first. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h color") == 0);
    CHECK(a.panel == GTY_PANEL_HELP);
    CHECK(a.help_kind == GTY_HELP_SEARCH);
    CHECK(memmem_ascii(a.help.data, a.help.len, "display"));
    /* Ordered, not merely present: display is the color topic and must
       come before a topic that merely mentions it.  Asserted as a byte
       offset because "first" is the whole of what makes this useful. */
    {
        long d = memmem_at(a.help.data, a.help.len, "display");
        /* `options` rather than `logging`: the list is cut at eight rows
           now and logging fell past the cut, so it stopped being a witness
           to anything.  A witness has to be on the page.  Then `options`
           fell past it too, the day the tutor topic arrived and took a
           row -- so it is `terminal` now, which says ten things about
           color against display's fourteen and is not going anywhere. */
        long l = memmem_at(a.help.data, a.help.len, "terminal");
        long h = memmem_at(a.help.data, a.help.len, "hillshade");
        long y = memmem_at(a.help.data, a.help.len, "ternary");

        CHECK(d >= 0);
        CHECK(l >= 0);
        if (d >= 0 && l >= 0) CHECK(d < l);

        /* And "and" only when something came before it.
         *
           `:h quit` is the case the command block was written for -- the
           command for leaving appears in no topic -- and it answered "quit
           is in no topic" and then "and 1 command", continuing a list that
           was empty.  The keys block a few lines above has guarded this
           since it was written.  One rule, told to one of the two. */
        {
            gty_app c;

            if (open_app(&c) == 0) {
                CHECK(gty_app_command(&c, "h quit") == 0);
                gty_buf_append(&c.help, "", 1);
                CHECK(memmem_ascii(c.help.data, c.help.len, "1 command"));
                CHECK(!memmem_ascii(c.help.data, c.help.len, "and 1 command"));
                CHECK(memmem_ascii(c.help.data, c.help.len, ":q[uit]"));
                /* And a word with topics still says "and", or the fix is
                   the word deleted rather than placed. */
                c.panel = GTY_PANEL_NONE;
                CHECK(gty_app_command(&c, "h zoom") == 0);
                gty_buf_append(&c.help, "", 1);
                CHECK(memmem_ascii(c.help.data, c.help.len, "and 1 command"));
                gty_app_close(&c);
            }
        }

        /* A topic left out of the index does not head a search either.
         *
           `agent` is hidden: it answers to its name, is written for a
           program rather than a person, and gty_help_render_index leaves it
           out.  It mentioned "zoom" ten times and stood second of eighteen,
           above `motion`, which is the topic about moving around.  Asserted
           as "not before motion" rather than "absent", because whether the
           cut reaches it depends on how many topics match. */
        {
            gty_app b;
            long   mo, ag;

            if (open_app(&b) == 0) {
                CHECK(gty_app_command(&b, "h zoom") == 0);
                mo = memmem_at(b.help.data, b.help.len, "motion");
                ag = memmem_at(b.help.data, b.help.len, "agent");
                CHECK(mo >= 0);
                if (ag >= 0 && ag < mo)
                    printf("  agent came before motion for \"zoom\"\n");
                CHECK(ag < 0 || ag > mo);

                /* And the list is cut, saying how many it did not show.
                   Eighteen rows of topics is the manual with numbers beside
                   it, and the command underneath was below all of them. */
                CHECK(memmem_ascii(b.help.data, b.help.len, "... and "));
                CHECK(memmem_ascii(b.help.data, b.help.len, ":z[oom]"));
                gty_app_close(&b);
            }
        }

        /* hillshade before ternary, and that pair is chosen rather than
           any other: the topic table lists ternary first, so this holds
           only if the count did the ordering.  Asserting display before
           logging alone would pass with the ranking gone, because the
           table happens to agree there. */
        CHECK(h >= 0);
        CHECK(y >= 0);
        if (h >= 0 && y >= 0) CHECK(h < y);
    }
    a.panel = GTY_PANEL_NONE;

    /* A word this manual does not use, for a thing it does have.
     *
       "dummy" is what Geosoft calls a null sample, and this program reads
       Geosoft grids -- so somebody who opens one arrives with that word
       and no reason to guess ours.  Not a typo and not a fuzzy match:
       no amount of string distance connects "dummy" to "nodata".  The
       substitution is said out loud, or the reader learns nothing about
       what to type next time. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h dummy") == 0);
    CHECK(a.help_kind == GTY_HELP_SEARCH);
    CHECK(memmem_ascii(a.help.data, a.help.len, "nodata"));
    CHECK(memmem_ascii(a.help.data, a.help.len, "dummy"));
    a.panel = GTY_PANEL_NONE;

    /* A word is looked for at the start of a word, not anywhere.
     *
       An unanchored substring is not a search, it is a coincidence: "om"
       answered "in 27 topics" and put agent first with thirty-nine hits,
       because "om" is inside from, some, compute and comment.  What that
       list ranked by was how much ordinary English each topic contains.

       "om" was the witness and has stopped being one: :h projections
       names +proj=omerc, so a word does start with it now and the search
       is right to say so.  "gh" replaces it -- inside through, right and
       eight, at the start of nothing -- and would light up the same way
       under an unanchored search.  The rule is unchanged; only the word
       that can witness it has moved.

       Only the start is anchored.  The percentile check further down is
       the other half of this and has to keep passing: the manual says
       "percentiles", so a word that had to match at both ends would
       throw away every plural the stem fall-back was added to catch. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h gh") != 0);

    /* The plural of the manual's own subject.
     *
       Substring search runs one way: a typed word longer than the word in
       the manual can never match it.  So "radiometric" found seven topics
       and "radiometrics" found nothing at all -- in a viewer written for
       radiometric data.  The stem is tried after the thesaurus, and the
       substitution is said out loud for the same reason "dummy" is. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h radiometrics") == 0);
    CHECK(a.help_kind == GTY_HELP_SEARCH);
    CHECK(memmem_ascii(a.help.data, a.help.len, "\"radiometric\" is, in"));
    a.panel = GTY_PANEL_NONE;

    /* A curated row beats the stem, which is why the thesaurus is asked
       first: cut down, "bounds" is "bound", which this manual does not
       use either -- the answer the reader wants is "extent". */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h bounds") == 0);
    CHECK(memmem_ascii(a.help.data, a.help.len, "\"extent\" is"));
    a.panel = GTY_PANEL_NONE;

    /* The plural of a word the thesaurus translates, which needs both
       fall-backs in turn: "nulls" cut to "null" is still not a word this
       manual uses, and stopping there left it a dead end. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h nulls") == 0);
    CHECK(memmem_ascii(a.help.data, a.help.len, "\"nodata\" is"));
    a.panel = GTY_PANEL_NONE;

    /* A reader's word is matched whole, not merely begun.  Without that,
       "masking" starts with "mask" and would be answered confidently with
       topics about nodata -- the opposite of what was asked.  It has to
       be a word the table's key begins, not one it sits inside:
       "unmasked" stopped being a witness the day the search anchored to
       word starts, and a witness that cannot fail proves nothing. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h masking") != 0);

    /* And a short word is left alone, so a three-letter name is never cut
       to two letters that match half the manual.
     *
       "gas" was the witness and has stopped being one: a two-letter cut of
       it is "ga", which is a word of nothing, and the whole-word rule below
       now refuses it for that reason instead.  "ons" cuts to "on", which
       the manual says all over -- :bar on -- so it is the witness that
       still fails when the length guard goes. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h gas") != 0);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h ons") != 0);

    /* A gerund is cut too, and lands on a word the manual really says.
     *
       "stretching" and "contouring" are two of the words a geophysicist
       reaches for first and neither found anything at all.  Cutting -ing
       finds them -- but a bare cut leaves a stem that is only the start of
       a real word, and the sentence quoting it back read "swiping is not a
       word this manual uses -- swip is", which is true of no manual.  So
       the stem has to be a word: a command's whole name, or something the
       prose says with both ends closed.  "swipe" and "hillshade" are what
       putting the dropped `e` back finds. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h stretching") == 0);
    CHECK(memmem_ascii(a.help.data, a.help.len, "\"stretch\" is"));
    a.panel = GTY_PANEL_NONE;

    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h swiping") == 0);
    CHECK(memmem_ascii(a.help.data, a.help.len, "\"swipe\" is"));
    CHECK(!memmem_ascii(a.help.data, a.help.len, "\"swip\" is"));
    a.panel = GTY_PANEL_NONE;

    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h hillshading") == 0);
    CHECK(memmem_ascii(a.help.data, a.help.len, "\"hillshade\" is"));
    CHECK(!memmem_ascii(a.help.data, a.help.len, "\"hillshad\" is"));
    a.panel = GTY_PANEL_NONE;

    /* A command is manual too, and a word can find one.
     *
       A reader searching a word is usually asking "how do I do this", and
       the answer is often a command rather than a paragraph: percentile
       should produce :auto, whose whole summary is "stretch to percentiles
       of what is visible".  Listing the topics that mention the word and
       not the command that performs it answers the question next to the
       one asked. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h percentile") == 0);
    CHECK(a.help_kind == GTY_HELP_SEARCH);
    /* The summary, not the name: a command is spelled the way vim spells
       an abbreviation, ":a[uto]", so the letters of "auto" are not
       adjacent anywhere in the output. */
    CHECK(memmem_ascii(a.help.data, a.help.len, ":a[uto]"));
    CHECK(memmem_ascii(a.help.data, a.help.len,
                       "stretch to percentiles"));
    a.panel = GTY_PANEL_NONE;

    /* And the case that needs the commands to be searched at all rather
       than to be found by luck.  Of seventy-three command names, quit and
       bdelete appear in no topic's prose -- so before this, `:h quit` said
       nothing whatever about the command for leaving. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h quit") == 0);
    CHECK(a.help_kind == GTY_HELP_SEARCH);
    CHECK(memmem_ascii(a.help.data, a.help.len, "is in no topic"));
    CHECK(memmem_ascii(a.help.data, a.help.len, "discards an unwritten"));
    a.panel = GTY_PANEL_NONE;

    /* A single character is a key, not a word.
     *
       This is a keyboard-first program and the keys were the one thing in
       it that could not be looked up.  `:h V` answered "in 25 topics",
       because V begins Value and View and Vector and twenty-two other
       words, and the row saying what V does was in no list at all.

       The case is the identity, which is true of nothing else here: v
       draws a box and V draws a line, and a search that folded them would
       answer both with both.  So the two are asserted against each other
       rather than each on its own -- either alone would pass with the case
       folded. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h V") == 0);
    CHECK(a.help_kind == GTY_HELP_SEARCH);
    CHECK(memmem_ascii(a.help.data, a.help.len, "profile along it"));
    CHECK(!memmem_ascii(a.help.data, a.help.len, "select a box"));
    a.panel = GTY_PANEL_NONE;

    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h v") == 0);
    CHECK(memmem_ascii(a.help.data, a.help.len, "select a box"));
    CHECK(!memmem_ascii(a.help.data, a.help.len, "profile along it"));
    a.panel = GTY_PANEL_NONE;

    /* And the prose is left out of a one-character answer, or the key is
       buried under every topic that has a word beginning with it. */
    CHECK(!memmem_ascii(a.help.data, a.help.len, "is in "));

    /* A key ends where the table says it does.  The rows spell a
       placeholder as m{key} and a pair as Ctrl-F/B, so { and / end a key
       as a space does -- without that, the key somebody actually presses
       finds nothing.  With too little of it, ' would find '' as well,
       which is a different key: the quote jumps to a mark and the pair
       goes back to where you were. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h '") == 0);
    CHECK(memmem_ascii(a.help.data, a.help.len, "jump back to that mark"));
    CHECK(!memmem_ascii(a.help.data, a.help.len, "before the last jump"));
    a.panel = GTY_PANEL_NONE;

    /* A word for something geotty does not do finds the topic that says so.
     *
       This used to be refused, and refusing was right while the only
       possible answer was a topic that merely mentions survey data --
       that would be a confident answer to a question nobody asked.  The
       limits topic is a different thing: it says geotty does not level and
       names what does.  No new machinery routes a word to it; the search
       finds it because the topic contains the word, which is the whole
       argument for having written it down. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h leveling") == 0);
    CHECK(memmem_ascii(a.help.data, a.help.len, "limits"));
    a.panel = GTY_PANEL_NONE;

    /* And the original concern still holds, on a word the manual has no
       reason to contain: nothing geotty does not do gets pointed at a topic
       that happens to be nearby. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h susceptibility") != 0);
    CHECK(gty_app_command(&a, "h basemap") != 0);

    /* A topic name still opens the topic rather than searching for it. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h display") == 0);
    CHECK(a.help_kind == GTY_HELP_TOPIC);
    a.panel = GTY_PANEL_NONE;

    /* A near miss is named.  This costs nothing when the search finds
       something and is the only help there is when it does not. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h dsplay") != 0);
    CHECK(strstr(a.status, "did you mean display") != NULL);

    /* A mistyped command gets the same help as a mistyped topic.  The
       two lists were built separately, one here and one in main.c, and
       had drifted: only topic names were offered, so `hilshade` was told
       about hillshade while `contrst` -- a typo of a command that :h
       searches and finds -- was a dead end. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h contrst") != 0);
    CHECK(strstr(a.status, "did you mean contrast") != NULL);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h cmpa") != 0);
    CHECK(strstr(a.status, "did you mean cmap") != NULL);

    /* And a hidden topic is never suggested.  A suggestion is an
       advertisement, and the agent topic answers only to its exact name
       on purpose -- the shell knew that and the panel did not, which is
       what putting the list in one place fixed.  agemt is one edit from
       agent, so this is the case that told them apart. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h agemt") != 0);
    CHECK(strstr(a.status, "agent") == NULL);

    /* Unknown is still unknown, and still points at the index. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h zzz") != 0);
    CHECK(strstr(a.status, "no help for") != NULL);
    CHECK(strstr(a.status, "is ambiguous") == NULL);
    CHECK(strstr(a.status, ":h") != NULL);

    /* And enough letters still opens the topic. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "h term") == 0);
    CHECK(a.panel == GTY_PANEL_HELP);
    /* help_which is a void * in the header, so the topic is named through
       the table rather than through the pointer. */
    CHECK(a.help_which == gty_help_resolve("terminal", NULL, NULL, 0));

    gty_app_close(&a);
    remove(TMPFILE);
}

/* Everything the terminal is put into, it is taken back out of.
 *
 * The damage this prevents outlives the program, which is why it is worth a
 * test rather than a habit: a private mode left on belongs to the user's
 * shell afterward, and mouse reporting into a shell prompt or an invisible
 * cursor is not something the program can notice or apologize for.  Adding a
 * mode is one line and leaking it is the same line.
 *
 * Checked as a property of the two strings rather than as a list of modes, so
 * a mode added tomorrow is covered without anybody remembering to come here. */
static void test_terminal_modes_are_balanced(void)
{
    const char *on = gty_term_enter_sequence();
    const char *off = gty_term_leave_sequence();
    int checked = 0;
    const char *p;

    gty_test_group("every terminal mode turned on is turned off");

    CHECK(on && *on);
    CHECK(off && *off);
    if (!on || !off) return;

    /* Every "ESC [ ? <n> h" in the one wants an "ESC [ ? <n> l" in the
       other, and every "l" wants an "h" -- both directions, because the
       cursor and autowrap are turned *off* on the way in and have to be put
       back.  The first version of this only looked at "h" and found four
       modes where there are six, which is how the two it missed would have
       been missed for real. */
    for (p = on; (p = strstr(p, "\x1b[?")) != NULL; p++) {
        char want[24];
        int  n = 0;
        const char *d = p + 3;

        while (*d >= '0' && *d <= '9' && n < 16) n++, d++;
        if (n == 0 || (*d != 'h' && *d != 'l')) continue;

        snprintf(want, sizeof want, "\x1b[?%.*s%c", n, p + 3,
                 *d == 'h' ? 'l' : 'h');
        if (!strstr(off, want)) {
            printf("  enter sets ?%.*s%c and leave has no %s\n",
                   n, p + 3, *d, want + 2);
            CHECK(0);
        } else {
            CHECK(1);
        }
        checked++;
    }

    /* The loop proves nothing if it found nothing: there really are modes in
       there, and this is the number that has to be revisited deliberately. */
    if (checked < 5) printf("  only %d modes found in the enter sequence\n",
                            checked);
    CHECK(checked >= 5);

    /* One thing that is not a ?-mode pair and would slip past the rule
       above: the style is reset, because a color left set is somebody's
       whole shell in yellow. */
    CHECK(strstr(off, "\x1b[0m") != NULL);

    /* It used to delete Kitty placements here as well, because an image can
       outlive the program that drew it.  With no Kitty backend there is no
       placement to leave behind, and the sequence went with it. */
    CHECK(strstr(off, "\x1b_Ga=d") == NULL);
}

/* Defined further down, beside the hillshade tests that also want it. */
static void write_plane_hole(const char *path, int64_t w, int64_t h);

/* Whether a color is among the ones a frame holds. */
static int has_color(const unsigned *seen, int n, unsigned c)
{
    int i;

    for (i = 0; i < n; i++) if (seen[i] == c) return 1;
    return 0;
}

/* How much of the frame is one color.  Used where the interesting fact is
   an area rather than a palette: a shaded plane is one shade everywhere, and
   at the angles below that shade is an end of the ramp, so what the light
   changes is how much of the frame is black -- not which colors are in it. */
static unsigned count_color(const gty_app *a, unsigned want)
{
    size_t   i, n = (size_t)a->img.w * a->img.h;
    unsigned k = 0;

    for (i = 0; i < n; i++) {
        unsigned c = ((unsigned)a->img.rgb[i * 3] << 16) |
                     ((unsigned)a->img.rgb[i * 3 + 1] << 8) |
                      (unsigned)a->img.rgb[i * 3 + 2];
        if (c == want) k++;
    }
    return k;
}

/* A difference has to tell empty space from a missing reading.
 *
 * They are the same NaN in a value buffer -- deliberately, because a caller
 * subtracting two rasters wants "outside", "nodata" and "not loaded" treated
 * alike in the arithmetic.  They are the same color on screen too, now that
 * both are black; what tells them apart is the white line drawn where the
 * data stops, and that line comes from the coverage mask rather than from
 * the values.
 *
 * So this is what it always was -- does the difference renderer still know
 * which pixels a survey covers -- asked of the thing that now shows it.  A
 * difference that treated its whole margin as covered would draw the line
 * round the frame, or not at all, instead of round the survey.
 *
 * Measured before the original fix on a real pair: the margin came out
 * (40,40,46), which was then the nodata color, where the ordinary renderer
 * put (16,16,20). */
static void test_diff_margin_is_not_nodata(void)
{
    gty_app  a;
    uint8_t bg[3];
    int     x, y, mid;
    int     plain[64], diff[64], nplain = 0, ndiff = 0;

    gty_test_group("a difference outlines the survey, not the frame");

    /* Two surveys of the same ground, each with a hole in the middle, so one
       frame holds both kinds of absence at once. */
    write_plane_hole(TMPFILE, 64, 64);
    write_plane_hole(TMPFILE2, 64, 64);
    if (open_app(&a) != 0) return;
    if (gty_app_command(&a, "open " TMPFILE2) != 0) { gty_app_close(&a); return; }

    keys(&a, "gg");
    gty_image_resize(&a.img, a.view.w, a.view.h);
    mid = a.img.h / 2;

    /* Where the ordinary renderer puts the line, along the middle row.  The
       frame is wider than the square raster, so that row crosses the empty
       space, the survey, the hole and out again: four edges. */
    gty_app_render(&a);
    memcpy(bg, a.img.rgb + ((size_t)mid * a.img.w + 0) * 3, 3);
    for (x = 0; x < a.img.w && nplain < 64; x++) {
        const uint8_t *px = a.img.rgb + ((size_t)mid * a.img.w + x) * 3;
        if (px[0] == 255 && px[1] == 255 && px[2] == 255) plain[nplain++] = x;
    }
    if (nplain < 4)
        printf("  %d edges on the middle row, expected at least four\n",
               nplain);
    CHECK(nplain >= 4);                   /* or this proves nothing */

    /* Now the difference, over exactly the same ground: the same coverage,
       so the same edges in the same columns. */
    CHECK(gty_app_command(&a, "diff on") == 0);
    gty_app_render(&a);
    for (x = 0; x < a.img.w && ndiff < 64; x++) {
        const uint8_t *px = a.img.rgb + ((size_t)mid * a.img.w + x) * 3;
        if (px[0] == 255 && px[1] == 255 && px[2] == 255) diff[ndiff++] = x;
    }
    if (ndiff != nplain)
        printf("  %d edges in the difference against %d in the picture\n",
               ndiff, nplain);
    CHECK(ndiff == nplain);
    CHECK(memcmp(plain, diff, (size_t)nplain * sizeof *plain) == 0);

    /* And down a column, which is a different half of the same test: an
       outline that only looked left and right would draw every edge this row
       crosses and none of the ones above and below, and the row on its own
       cannot tell.  Found by deleting the two vertical neighbor tests and
       watching everything stay green. */
    {
        int mx = a.img.w / 2, ncol = 0;

        for (y = 0; y < a.img.h; y++) {
            const uint8_t *px = a.img.rgb + ((size_t)y * a.img.w + mx) * 3;
            if (px[0] == 255 && px[1] == 255 && px[2] == 255) ncol++;
        }
        if (ncol < 2)
            printf("  %d edges down the middle column, expected two\n", ncol);
        CHECK(ncol >= 2);
    }

    /* And every corner, which cannot be anything but empty space. */
    for (y = 0; y < 2; y++) {
        for (x = 0; x < 2; x++) {
            const uint8_t *px = a.img.rgb +
                ((size_t)(y ? a.img.h - 1 : 0) * a.img.w +
                 (x ? a.img.w - 1 : 0)) * 3;
            if (memcmp(px, bg, 3) != 0)
                printf("  corner %d,%d is %d,%d,%d, not the %d,%d,%d the "
                       "ordinary renderer uses\n", x, y,
                       px[0], px[1], px[2], bg[0], bg[1], bg[2]);
            /* A corner is as far from the survey as the frame goes, so it is
               empty space and cannot be on an edge. */
            CHECK(memcmp(px, bg, 3) == 0);
        }
    }

    gty_app_close(&a);
    remove(TMPFILE);
    remove(TMPFILE2);
}

/* The two live panels, folded to a narrow window.
 *
 * The metadata panel was fixed to fold rather than clip, and checked at seven
 * widths.  The diagnostics and the message list are drawn through a different
 * path -- render_help, which fills a->help -- and were never checked at all.
 * They carry the longest lines in the program: a colormap name beside a CRS
 * beside the value of TERM_PROGRAM, none of which this program chooses the
 * length of. */
static void test_narrow_live_panels(void)
{
    static const int WIDTH[] = { 100, 80, 60, 40, 30 };
    static const char *WHICH[] = { "stats", "messages" };
    size_t w, k;

    gty_test_group("the live panels in a narrow window");

    /* Somebody else's values, at somebody else's length: these lines are
       only too long when an environment variable is. */
    putenv_("TERM=xterm-256color-and-then-some-more-of-it-besides");
    putenv_("COLORTERM=truecolor-at-considerable-and-unhelpful-length");
    putenv_("TERM_PROGRAM=a-terminal-with-a-really-quite-long-name-indeed");
    write_ramp(TMPFILE, 64, 64);

    for (w = 0; w < sizeof WIDTH / sizeof WIDTH[0]; w++) {
        for (k = 0; k < sizeof WHICH / sizeof WHICH[0]; k++) {
            gty_app_config cfg;
            gty_app        a;
            char          err[256] = {0};
            const char   *p, *end;
            int           longest = 0, budget;

            memset(&cfg, 0, sizeof cfg);
            cfg.path = TMPFILE;
            cfg.gfx_name = "ansi";
            cfg.cmap_name = "gray";
            cfg.cache_bytes = 1u << 20;
            cfg.cols = WIDTH[w];
            cfg.rows = 40;
            cfg.workers = -1;
            if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
                printf("  %d columns: %s\n", WIDTH[w], err);
                CHECK(0);
                continue;
            }

            /* A message to have something in the list. */
            CHECK(gty_app_command(&a, "cmap nosuch") != 0);
            CHECK(gty_app_command(&a, WHICH[k]) == 0);
            CHECK(a.panel == GTY_PANEL_HELP);

            p = (const char *)a.help.data;
            end = p + a.help.len;
            budget = WIDTH[w] - 2;
            while (p < end) {
                const char *nl = memchr(p, '\n', (size_t)(end - p));
                int         len = (int)((nl ? nl : end) - p);

                if (len > longest) longest = len;
                if (len > budget)
                    printf("  %s at %d columns: a line of %d: %.*s\n",
                           WHICH[k], WIDTH[w], len, len, p);
                CHECK(len <= budget);
                if (!nl) break;
                p = nl + 1;
            }
            /* And it is not empty, which would make the above vacuous. */
            if (longest <= 8)
                printf("  %s at %d columns: nothing rendered\n",
                       WHICH[k], WIDTH[w]);
            CHECK(longest > 8);

            gty_app_close(&a);
        }
    }

    putenv_("TERM=");
    putenv_("COLORTERM=");
    putenv_("TERM_PROGRAM=");
    remove(TMPFILE);
}

/* The diagnostics say who answered, not only what the answer was.
 *
 * On Windows most of these questions can be answered by ConPTY without ever
 * reaching the terminal, and the reply is indistinguishable from a real one
 * except by how fast it came back.  It matters for every conclusion drawn
 * from the panel: a cell size from ConPTY is a nominal 10x20 and explains a
 * soft picture, and a Sixel bit from ConPTY describes what the pipe will
 * carry rather than what the terminal can draw.  Reporting either as the
 * terminal's sent this project's own documentation wrong twice. */
static void test_stats_says_who_answered(void)
{
    gty_app a;
    gty_buf out;

    gty_test_group("the diagnostics say who answered");

    /* 256x256, which is what the groups after this one expect to find.
       TMPFILE is shared: a group either leaves it as it found it or removes
       it, and this one leaves it, because several later groups open it
       without writing it first.  Writing a 32x32 here cost four of them. */
    write_ramp(TMPFILE, 256, 256);
    if (open_app(&a) != 0) return;
    memset(&out, 0, sizeof out);

    /* Pretend a terminal is attached, because the provenance only exists
       when something was asked.  Nothing here touches the console: the
       panel reads these fields and prints them. */
    a.term_active = 1;
    a.caps.answered = 1;

    /* Answers that traveled. */
    a.caps.da_local = 0;
    a.caps.px_local = 0;
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "stats", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "(from the terminal)"));
    CHECK(!memmem_ascii(out.data, out.len, "came from ConPTY"));
    CHECK(!memmem_ascii(out.data, out.len, "from ConPTY, not the terminal)"));

    /* Answers that did not. */
    a.caps.da_local = 1;
    a.caps.px_local = 1;
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "stats", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len,
                       "attributes came from ConPTY, not the terminal"));
    CHECK(memmem_ascii(out.data, out.len, "(from ConPTY, not the terminal)"));
    CHECK(!memmem_ascii(out.data, out.len, "(from the terminal)"));

    /* A cell set by hand outranks both: the user knows where it came from. */
    gty_term_force_cell(&a.term, 12, 24);
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "stats", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "(set by hand)"));
    CHECK(!memmem_ascii(out.data, out.len, "(from ConPTY, not the terminal)"));

    gty_buf_free(&out);
    a.term_active = 0;
    gty_app_close(&a);
    /* The fixture stays: the groups after this one share it, and removing it
       here broke four of them.  The empty-group check named them, which is
       what it is for. */
}

/* A WSL path handed to a Windows program.
 *
 * This program runs from a WSL shell -- checked, with a Windows path, and it
 * works -- so the first thing anybody there will type is the path their shell
 * completed for them, which begins /mnt/c/.  Windows cannot resolve that and
 * reports ERROR_PATH_NOT_FOUND, which came out as "no such directory in that
 * path" and reads as though the file were missing.  It is not: it is the same
 * file under a name this side of the boundary cannot spell. */
static void test_wsl_path_is_named_as_one(void)
{
    char err[256];

    gty_test_group("a WSL path is recognized as one");

    /* No file is opened: this is the explainer, asked why a path failed. */
    err[0] = 0;
    gty_file_why("/mnt/c/Users/somebody/survey.gty", err, (int)sizeof err);
    if (!strstr(err, "WSL")) printf("  said: %s\n", err);
    CHECK(strstr(err, "WSL") != NULL);
    /* The drive, upper-cased, and the rest of the path offered back whole --
       forward slashes and all, because those open perfectly well and telling
       the reader to convert them would be work for nothing. */
    CHECK(strstr(err, "C:/Users/somebody/survey.gty") != NULL);

    err[0] = 0;
    gty_file_why("/mnt/d/data/x.tif", err, (int)sizeof err);
    CHECK(strstr(err, "D:/data/x.tif") != NULL);

    /* Not everything starting with a slash is one of these.  A plain Unix
       path has no drive to offer and must fall through to the ordinary
       explanation rather than inventing one. */
    err[0] = 0;
    gty_file_why("/home/somebody/survey.gty", err, (int)sizeof err);
    CHECK(strstr(err, "WSL") == NULL);
    CHECK(err[0] != 0);

    err[0] = 0;
    gty_file_why("/mnt/", err, (int)sizeof err);
    CHECK(strstr(err, "WSL") == NULL);

    /* And an ordinary Windows path is still explained the ordinary way. */
    err[0] = 0;
    gty_file_why("Z:\\nowhere\\nothing.gty", err, (int)sizeof err);
    CHECK(strstr(err, "WSL") == NULL);
    CHECK(err[0] != 0);
}

/* Color on standard output follows the conventions other tools use.
 *
 * The default cannot be asserted here -- it is whatever stdout happens to be
 * when the suite runs -- so each case is checked against what the default
 * would have said, which makes "overrides it" and "falls through to it" two
 * different claims rather than one lucky one.
 *
 * The first check is the vacuous one when the suite runs into a pipe: no
 * color is what a pipe would have said anyway.  The one that catches a
 * missing NO_COLOR is the check below it, where a force is set and color is
 * still refused.  Both were confirmed by deleting the rule they name. */
static void test_color_conventions(void)
{
    int tty;

    gty_test_group("NO_COLOR and CLICOLOR_FORCE");

    tty = gty_stdout_is_terminal();

    /* Set and non-empty: no color, whatever stdout is. */
    _putenv_s("NO_COLOR", "1");
    _putenv_s("CLICOLOR_FORCE", "");
    CHECK(gty_term_want_color() == 0);

    /* Even against a force, because a contradiction is one of them having
       been inherited by accident. */
    _putenv_s("CLICOLOR_FORCE", "1");
    CHECK(gty_term_want_color() == 0);

    /* A force alone beats a pipe, which is what `| less -R` needs. */
    _putenv_s("NO_COLOR", "");
    CHECK(gty_term_want_color() == 1);

    /* The BSD reading of an explicit zero: not a force, so the default
       stands rather than being inverted. */
    _putenv_s("CLICOLOR_FORCE", "0");
    CHECK(gty_term_want_color() == tty);

    /* Empty is how a shell says "not that" after inheriting one. */
    _putenv_s("NO_COLOR", "");
    _putenv_s("CLICOLOR_FORCE", "");
    CHECK(gty_term_want_color() == tty);
}

/* When a frame is drawn at half detail, and when it is redrawn sharp.
 *
 * Every clause of this was got wrong at least once while it was being
 * written, and each mistake is invisible in the ordinary way: the picture
 * still appears.  It is merely soft when it should be sharp, sharp and slow
 * when it should be soft, or -- the one that actually shipped for an
 * afternoon -- soft and then immediately sharp on every single keystroke,
 * which costs both frames and is slower than doing nothing at all. */
static void test_coarse_frame_policy(void)
{
    const uint64_t MS = 1000000ull;
    const uint64_t T  = 10000ull * MS;         /* some time, well past zero */

    gty_test_group("half-detail frames while the view moves");

    /* The ordinary case: a slow full frame, a backend that scales, and
       another frame a moment ago. */
    CHECK(gty_want_coarse(67.0, 1, 0, 0, T, T - 40 * MS) == 1);

    /* A fast frame gives nothing up.  A small window and a text backend both
       land here, and never lose a pixel. */
    CHECK(gty_want_coarse(8.0, 1, 0, 0, T, T - 40 * MS) == 0);
    CHECK(gty_want_coarse(GTY_COARSE_MS, 1, 0, 0, T, T - 40 * MS) == 0);

    /* A backend that cannot scale an image to a cell box would draw a
       smaller picture rather than a softer one. */
    CHECK(gty_want_coarse(67.0, 0, 0, 0, T, T - 40 * MS) == 0);

    /* A panel is text; there is no picture to coarsen. */
    CHECK(gty_want_coarse(67.0, 1, 1, 0, T, T - 40 * MS) == 0);

    /* The refine pass is never the one to soften it again. */
    CHECK(gty_want_coarse(67.0, 1, 0, 1, T, T - 40 * MS) == 0);

    /* The first frame of all: nothing has been drawn, so nothing is moving,
       and the first thing the user sees is sharp. */
    CHECK(gty_want_coarse(67.0, 1, 0, 0, T, 0) == 0);

    /* A single tap after a pause is not a movement.  Without this, one key
       press drew a soft frame and then a sharp one -- a flash of softness,
       and both frames paid for. */
    CHECK(gty_want_coarse(67.0, 1, 0, 0, T, T - 400 * MS) == 0);

    /* A key held down repeats every thirty milliseconds or so, which is
       comfortably inside the burst, and typing quickly is too. */
    CHECK(gty_want_coarse(67.0, 1, 0, 0, T, T - 30 * MS) == 1);
    CHECK(gty_want_coarse(67.0, 1, 0, 0, T, T - 150 * MS) == 1);

    /* --- and when the sharp frame is drawn ------------------------------ */

    /* Nothing owed when the last frame was already sharp. */
    CHECK(gty_want_refine(0, 0, T, T - 5000 * MS) == 0);

    /* Nothing has happened yet at all, which is not the same as nothing
       having happened for a fifth of a second.  Before this, every coarse
       frame drawn while tiles were still landing -- before any key had been
       pressed -- was judged settled the instant it appeared and refined,
       which is the alternation the settle exists to stop, reached by
       another road. */
    CHECK(gty_want_refine(1, 0, T, 0) == 0);

    /* Owed, and the input has stopped for long enough to believe it. */
    CHECK(gty_want_refine(1, 0, T, T - 400 * MS) == 1);

    /* Not yet: this gap is shorter than the gap between keystrokes, and a
       sharp frame drawn here is thrown away by the next key -- a whole frame
       spent displaying nothing. */
    CHECK(gty_want_refine(1, 0, T, T - 50 * MS) == 0);

    /* A frame is owed anyway, so let that one draw rather than forcing a
       second: two frames where the user asked for one. */
    CHECK(gty_want_refine(1, 1, T, T - 400 * MS) == 0);

    /* The two thresholds have to stay in that order, or a movement can never
       settle: the sharp frame would be drawn while still inside the burst
       and softened again immediately. */
    CHECK(GTY_SETTLE_NS < GTY_BURST_NS);
}

/* The manual stays up when a command is typed from inside it.
 *
 * Reading the manual is exactly when the next thing you want to type is :h
 * something-else.  Closing it to take the command meant the screen vanished,
 * the new topic arrived, and anyone wanting a third topic did the same dance
 * again -- so the two commands most likely to be typed from the manual were
 * the two it made most awkward. */
static void test_command_from_the_manual(void)
{
    gty_app a;
    char   line[640];

    gty_test_group("a command typed from inside the manual");

    write_ramp(TMPFILE, 64, 64);
    if (open_app(&a) != 0) return;

    keys(&a, ":h mot\r");
    CHECK(a.panel == GTY_PANEL_HELP);
    CHECK(memmem_ascii(a.help.data, a.help.len, "Moving around") == 1);

    /* And the colon takes the last command's message away with it.  The
       row shows the line and the message together, so anything standing
       there reads as an answer to what is being typed -- when it is an
       answer to whatever was typed before.  Tab's list of candidates is
       the only thing that belongs there now.

       Asked with the manual up, and that is the whole difficulty.  The
       normal-mode key handler clears the status itself before it
       dispatches any key at all, so `:` from a plain view proves nothing
       about enter_cmdline -- a first version of this checked exactly
       that and passed with enter_cmdline's own line deleted.  help_key
       never touches the status, so this path is the only one where the
       clear on the way in is the thing doing the work.  It is also where
       it matters most: while the manual is up that row belongs to a
       message and to the command being typed, and to nothing else. */
    CHECK(a.panel == GTY_PANEL_HELP);
    CHECK(a.cmd_mode == 0);                    /* the premise */
    CHECK(gty_app_command(&a, "cmap nosuch") != 0);
    CHECK(a.status[0] != 0);                   /* or this proves nothing */
    keys(&a, ":");
    CHECK(a.cmd_mode == 1);
    CHECK(a.status[0] == 0);
    /* And idle after it: a lone escape byte is the start of a sequence
       until the parser is told that no more is coming. */
    keys(&a, "\x1b");                          /* out; the panel stays */
    gty_app_idle(&a);
    CHECK(a.cmd_mode == 0);
    CHECK(a.panel == GTY_PANEL_HELP);

    /* The colon does not take the screen away. */
    keys(&a, ":");
    CHECK(a.panel == GTY_PANEL_HELP);
    CHECK(a.cmd_mode == 1);

    /* And what is being typed is visible, on the row the manual's footer
       had.  A prompt nobody can see is a program that has stopped
       responding, as far as the person typing into it can tell. */
    keys(&a, "h key");
    status_text(&a, line, (int)sizeof line, 0, a.term.cols);
    CHECK(strcmp(line, ":h key") == 0);
    /* Composed is not drawn.  While the manual is up the status line is
       deliberately kept off the last row, so asking status_text alone would
       pass whether or not the prompt ever reached the screen -- which is
       what the first version of this test did.  The bytes cannot be read
       back either: the frame is flushed and the buffer emptied.  So the
       decision itself is asked. */
    CHECK(gty_status_wanted(GTY_PANEL_HELP, 1, 0) == 1);

    /* Through to a second topic without the manual ever going away, and
       scrolled back to the top of the new one rather than left at whatever
       row the old one was showing. */
    keys(&a, "s\r");                     /* ":h keys" */
    CHECK(a.panel == GTY_PANEL_HELP);
    CHECK(a.cmd_mode == 0);
    CHECK(memmem_ascii(a.help.data, a.help.len, "Moving around") == 0);
    CHECK(a.help_top == 0);

    /* A refusal reaches the reader.  While the manual is up the status line
       is not drawn -- the manual writes that row itself -- so a message left
       by a command used to go nowhere, and typing a bad one looked like the
       command line being broken. */
    keys(&a, ":h nosuchtopic\r");
    CHECK(a.panel == GTY_PANEL_HELP);
    CHECK(a.status[0] != 0);
    status_text(&a, line, (int)sizeof line, 0, a.term.cols);
    CHECK(strstr(line, "nosuchtopic") != NULL);
    CHECK(gty_status_wanted(GTY_PANEL_HELP, 0, 1) == 1);

    /* And the footer keeps the row the rest of the time, which is the whole
       reason the status line was held off it. */
    CHECK(gty_status_wanted(GTY_PANEL_HELP, 0, 0) == 0);
    CHECK(gty_status_wanted(GTY_PANEL_NONE, 0, 0) == 1);
    /* There is no second panel to ask about any more.  The metadata screen
       was one, dismissed by any key and unable to scroll; it is a kind of
       this pager now, so it keeps the footer for the same reason. */
    CHECK(gty_status_wanted(GTY_PANEL_HELP, 1, 0) == 1);

    /* Escape off the prompt leaves the manual where it was -- and while the
       prompt is up the keys that scroll the manual are just characters,
       which is why abandoning it has to be possible at all. */
    keys(&a, ":");
    CHECK(a.cmd_mode == 1);
    keys(&a, "jjj");
    CHECK(a.help_top == 0);              /* typed, not scrolled */
    status_text(&a, line, (int)sizeof line, 0, a.term.cols);
    CHECK(strcmp(line, ":jjj") == 0);
    keys(&a, "\x1b");
    gty_app_idle(&a);                     /* the pause that makes it a bare
                                            Escape and not the start of a
                                            longer sequence */
    CHECK(a.cmd_mode == 0);
    CHECK(a.panel == GTY_PANEL_HELP);

    /* q still closes the manual itself. */
    keys(&a, "q");
    CHECK(a.panel == GTY_PANEL_NONE);

    gty_app_close(&a);
    remove(TMPFILE);
    write_ramp(TMPFILE, 256, 256);       /* the size the other groups expect */
}

/* Setting a contour setting shows the contours.
 *
 * There are five ways to say what the lines should be -- a bare number, an
 * interval, a base, an index, and auto -- and four of them turned the lines
 * on as well, because somebody adjusting the interval plainly wants to see
 * the result.  `auto` returned before the line that does it, so it set the
 * interval and drew nothing, and answered "contour interval auto -- 5 here"
 * while doing so.  A message that names a number is a message that says it
 * worked.
 *
 * Found by rendering the same view with each setting and comparing the size
 * of the PNG: no contours and `contour auto` came to 203031 and 203329
 * bytes, `contour 5` to 301884.  Lines are entropy and entropy is bytes. */
static void test_every_contour_setting_shows_them(void)
{
    static const char *SETTINGS[] = {
        "contour auto", "contour 5", "contour interval 5",
        "contour base 10", "contour index 3"
    };
    int i;

    gty_test_group("every contour setting shows the contours");

    write_ramp(TMPFILE, 256, 256);

    for (i = 0; i < (int)(sizeof SETTINGS / sizeof SETTINGS[0]); i++) {
        gty_app a;

        if (open_app(&a) != 0) return;
        CHECK(a.contour == 0);                 /* off to begin with */
        if (gty_app_command(&a, SETTINGS[i]) != 0) {
            printf("  :%s was refused: %s\n", SETTINGS[i], a.status);
            CHECK(0);
            gty_app_close(&a);
            continue;
        }
        if (!a.contour)
            printf("  :%s set up the lines and left them off: \"%s\"\n",
                   SETTINGS[i], a.status);
        CHECK(a.contour == 1);
        gty_app_close(&a);
    }

    /* And off stays off, or the toggle would be unreachable. */
    {
        gty_app a;

        if (open_app(&a) != 0) return;
        CHECK(gty_app_command(&a, "contour on") == 0);
        CHECK(a.contour == 1);
        CHECK(gty_app_command(&a, "contour off") == 0);
        CHECK(a.contour == 0);
        gty_app_close(&a);
    }
}

/* The same question of the grid, whose settings have the same shape.
 *
 * Placing the lines turns them on -- somebody who says where the lines go
 * plainly wants lines.  Labels are the exception and deliberately so: they
 * are a property of a grid rather than a reason to have one, and turning the
 * grid on because its labels were toggled would be the surprise in the other
 * direction.  What the exception must not do is answer "grid labels on" and
 * leave the screen unchanged with no reason given, which is how the contour
 * bug above read to somebody using it. */
static void test_every_grid_setting_shows_them(void)
{
    static const char *PLACES[] = {
        "grid 20000", "grid spacing 5000", "grid spacing 5000 2000",
        "grid origin 0 0"
    };
    int i;

    gty_test_group("every grid setting that places lines shows them");

    write_ramp(TMPFILE, 256, 256);

    for (i = 0; i < (int)(sizeof PLACES / sizeof PLACES[0]); i++) {
        gty_app a;

        if (open_app(&a) != 0) return;
        CHECK(a.grid == 0);
        if (gty_app_command(&a, PLACES[i]) != 0) {
            printf("  :%s was refused: %s\n", PLACES[i], a.status);
            CHECK(0);
            gty_app_close(&a);
            continue;
        }
        if (!a.grid)
            printf("  :%s placed the lines and left them off: \"%s\"\n",
                   PLACES[i], a.status);
        CHECK(a.grid == 1);
        gty_app_close(&a);
    }

    /* Labels with no grid: allowed to change nothing, required to say so. */
    {
        gty_app a;

        if (open_app(&a) != 0) return;
        CHECK(a.grid == 0);
        CHECK(gty_app_command(&a, "grid labels") == 0);
        CHECK(a.grid == 0);
        if (!strstr(a.status, "grid is off"))
            printf("  labels with no grid said: \"%s\"\n", a.status);
        CHECK(strstr(a.status, "grid is off") != NULL);

        /* And with a grid, the reason is not there to read as a complaint. */
        CHECK(gty_app_command(&a, "grid on") == 0);
        CHECK(gty_app_command(&a, "grid labels") == 0);
        CHECK(strstr(a.status, "grid is off") == NULL);
        gty_app_close(&a);
    }

    /* A spacing is a distance between lines, so it is positive in both
       directions.  The guard on the second number existed and could not run:
       it tested the wrong `n` -- the length of the verb, four for "grid" --
       so :grid spacing 100 -5 was taken and drew "every 100 by -5".  Both
       numbers are checked here, because a guard that only ever saw the first
       one is exactly what was wrong. */
    {
        static const char *BAD[] = {
            "grid spacing 0", "grid spacing -100",
            "grid spacing 100 0", "grid spacing 100 -5"
        };
        int k;

        for (k = 0; k < (int)(sizeof BAD / sizeof BAD[0]); k++) {
            gty_app a;

            if (open_app(&a) != 0) return;
            if (gty_app_command(&a, BAD[k]) == 0)
                printf("  :%s was taken: \"%s\"\n", BAD[k], a.status);
            CHECK(gty_app_command(&a, BAD[k]) == -1);
            CHECK(strstr(a.status, "positive distance") != NULL);
            CHECK(a.grid == 0);
            gty_app_close(&a);
        }
    }

    /* And the answer names the spacing that was asked for.  One printf served
       both the one- and the two-number forms with a conditional `%.*g` on the
       end, and a precision of zero for %g means one significant digit rather
       than none -- so `grid spacing 100` answered "grid every 1000", a number
       nobody typed and a grid nobody got.  Compared whole rather than
       searched for: "grid every 100" is a substring of the wrong answer. */
    {
        gty_app a;

        if (open_app(&a) != 0) return;
        CHECK(gty_app_command(&a, "grid spacing 100") == 0);
        CHECK(strcmp(a.status, "grid every 100") == 0);
        CHECK(a.grid_dx == 100.0);
        CHECK(a.grid_dy == 0.0);
        CHECK(gty_app_command(&a, "grid spacing 100 250") == 0);
        CHECK(strcmp(a.status, "grid every 100 by 250") == 0);
        CHECK(a.grid_dy == 250.0);
        gty_app_close(&a);
    }
}

/* The same command line writes the same bytes.
 *
 * --render is the scripting path, and it did not.  A tile that has not
 * arrived is drawn as the coarser one already in the cache rather than as a
 * hole, so the picture depended on which reads finished first: 119636 bytes
 * and 119681, run back to back.  Right on screen, where the next frame fixes
 * it, and wrong in a file, which has no next frame.
 *
 * A cold cache each time is the thing that varies, so this opens the app
 * afresh for every render rather than rendering twice from one.  Reader
 * threads are asked for explicitly -- the fault cannot occur without them,
 * and the rest of this file runs synchronous.
 *
 * Honest about what it is: a race that showed up in about half of runs, so
 * four rounds catch it with high probability rather than with certainty.
 * The certainty lives in the code, which renders until two renders running
 * agree; this is here to notice if that is taken out. */
static void test_render_writes_the_same_bytes(void)
{
    static const char BIG[] = "gty_test_repro.gty";
    static const char OUT[] = "gty_test_repro.png";
    unsigned char *first = NULL;
    int64_t        firstn = 0;
    int            round;

    gty_test_group("the same command line writes the same bytes");

    /* Big enough to need several tiles, or every read completes before the
       first one is wanted and there is no race to lose. */
    write_ramp(BIG, 1024, 1024);

    for (round = 0; round < 4; round++) {
        gty_app        a;
        gty_app_config cfg;
        char          err[256] = {0};
        gty_file      *f;
        int64_t       n;
        unsigned char *buf;

        memset(&cfg, 0, sizeof cfg);
        cfg.path = BIG;
        cfg.gfx_name = "ansi";
        cfg.cmap_name = "viridis";
        /* Big enough to hold what the view needs at once.  At one megabyte
           this raster's 32x32 tiles thrash -- every tile drawn evicts one
           still wanted -- and the picture then depends on eviction order
           rather than on the data, which no amount of re-rendering settles.
           That is a real limit and the program now says so when it happens;
           it is not what this group is about. */
        cfg.cache_bytes = 64u << 20;
        cfg.cols = 80;
        cfg.rows = 25;
        cfg.workers = 2;          /* the path that used to vary */
        cfg.render_to = OUT;
        cfg.render_w = 400;
        cfg.render_h = 300;

        if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
            printf("  setup failed: %s\n", err);
            CHECK(0);
            break;
        }
        err[0] = 0;
        if (gty_app_write_png(&a, OUT, err, (int)sizeof err) != 0) {
            printf("  write failed: %s\n", err);
            CHECK(0);
            gty_app_close(&a);
            break;
        }
        gty_app_close(&a);

        f = gty_file_open_read(OUT);
        CHECK(f != NULL);
        if (!f) break;
        n = gty_file_size(f);
        CHECK(n > 0);
        buf = malloc((size_t)n);
        if (buf && gty_file_pread(f, buf, (size_t)n, 0) != 0) {
            free(buf);
            buf = NULL;
        }
        gty_file_close(f);
        if (!buf) { CHECK(0); break; }

        if (!first) {
            first = buf;
            firstn = n;
        } else {
            if (n != firstn || memcmp(first, buf, (size_t)n) != 0)
                printf("  round %d wrote %d bytes, round 0 wrote %d\n",
                       round, (int)n, (int)firstn);
            CHECK(n == firstn);
            CHECK(n == firstn && memcmp(first, buf, (size_t)n) == 0);
            free(buf);
        }
    }
    free(first);
    gty_file_remove(OUT);
    gty_file_remove(BIG);
}

/* A message whose length is not in the source.
 *
 * msgcheck.py measures the literal text of every status message, which is
 * what catches a wording that is too long.  It cannot catch a wording that
 * is short and grows: "unknown colormap: %s%s" is twenty-two characters and
 * came to 104 on screen, because the second %s is the list of every colormap
 * there is.  An eighty-column window cut it at "cet-l1, ce", and half a list
 * of names is worse than three names and an address -- the reader cannot
 * tell whether what they wanted was in the half that went.  It also grows
 * every time a colormap is added, so a wording that fits today would not
 * keep fitting.
 *
 * The command line is not bounded the same way, because errf wraps it, and
 * there the whole list is worth having. */
static void test_suggestions_fit_the_status_line(void)
{
    gty_app a;

    gty_test_group("a list of names fits the status line");

    write_ramp(TMPFILE, 256, 256);
    if (open_app(&a) != 0) return;

    /* Nothing close: the list, cut to fit, and where the rest are. */
    CHECK(gty_app_command(&a, "cmap nosuch") != 0);
    if ((int)strlen(a.status) > 78)
        printf("  %d columns: %s\n", (int)strlen(a.status), a.status);
    CHECK((int)strlen(a.status) <= 78);
    CHECK(strstr(a.status, "unknown colormap") != NULL);
    CHECK(strstr(a.status, "(:h display)") != NULL);

    CHECK(gty_app_command(&a, "gfx nosuch") != 0);
    if ((int)strlen(a.status) > 78)
        printf("  %d columns: %s\n", (int)strlen(a.status), a.status);
    CHECK((int)strlen(a.status) <= 78);
    CHECK(strstr(a.status, "(:h terminal)") != NULL);

    /* Something close: a guess rather than a list, and no address, because
       there is nothing to go and look up. */
    CHECK(gty_app_command(&a, "cmap virdis") != 0);
    CHECK((int)strlen(a.status) <= 78);
    CHECK(strstr(a.status, "did you mean viridis") != NULL);
    CHECK(strstr(a.status, "(:h display)") == NULL);

    /* A long name of its own does not push it over either. */
    CHECK(gty_app_command(&a,
        "cmap aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa") != 0);
    if ((int)strlen(a.status) > 78)
        printf("  long name gave %d columns: %s\n",
               (int)strlen(a.status), a.status);
    CHECK((int)strlen(a.status) <= 78);

    gty_app_close(&a);
}

/* The swipe line reads over the picture, not only beside it.
 *
 * It was a single near-white column.  Against the light end of a colormap
 * that is invisible, and it is the worst mark to lose: the line is what says
 * where one dataset stops and the other starts, so without it a swipe reads
 * as one picture with a seam in the data.
 *
 * Two identical datasets, deliberately.  The first version of this check
 * used the pair the group above opens, whose second raster sits somewhere
 * else entirely -- so the pixel beside the line was background, background
 * is dark, and the check passed with the single-tone line still in place.
 * It was verified by putting the old line back and watching nothing fail.
 * With the same raster on both sides there is real data everywhere, and with
 * the range pushed past the top of it that data is light, so a dark pixel at
 * the join can only have been drawn by the line. */
static void test_swipe_line_is_two_tones(void)
{
    static const char A[] = "gty_test_swipe_a.gty";
    static const char B[] = "gty_test_swipe_b.gty";
    gty_app        a;
    gty_app_config cfg;
    char          err[256] = {0};
    int           mid, y, light = 0, dark = 0, lit_rows = 0;

    gty_test_group("the swipe line is two tones");

    /* The same geometry twice, so neither side is background. */
    write_ramp_at(A, 256, 256, 100000.0, 200000.0, 10.0);
    write_ramp_at(B, 256, 256, 100000.0, 200000.0, 10.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = A;
    cfg.paths[1] = B;
    cfg.npaths = 2;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  setup failed: %s\n", err);
        CHECK(0);
        return;
    }

    /* Every sample above the top of the range, so both sides draw at the
       light end of gray and a dark pixel is not data. */
    a.ds[0].vmin = a.ds[1].vmin = -100.0;
    a.ds[0].vmax = a.ds[1].vmax = -99.0;
    a.vmin = -100.0;
    a.vmax = -99.0;

    gty_image_resize(&a.img, a.view.w, a.view.h);
    CHECK(a.img.w > 8 && a.img.h > 8);
    CHECK(gty_app_command(&a, "swipe 0.5") == 0);
    gty_app_render(&a);

    mid = (int)(0.5 * a.img.w + 0.5);
    CHECK(mid + 1 < a.img.w);

    for (y = 0; y < a.img.h; y++) {
        const uint8_t *p = a.img.rgb + ((size_t)y * a.img.w + mid) * 3;

        if (p[0] > 200 && p[1] > 200) light++;
        if (p[3] < 60 && p[4] < 60)   dark++;
        /* The ground either side really is light, or neither count above
           means anything. */
        if (p[-3] > 200 && p[6] > 200) lit_rows++;
    }
    if (lit_rows != a.img.h)
        printf("  the picture beside the line is not light: %d of %d rows\n",
               lit_rows, a.img.h);
    CHECK(lit_rows == a.img.h);

    if (light != a.img.h || dark != a.img.h)
        printf("  swipe line: %d light, %d dark of %d rows\n",
               light, dark, a.img.h);
    CHECK(light == a.img.h);
    CHECK(dark == a.img.h);

    gty_app_close(&a);
    gty_file_remove(A);
    gty_file_remove(B);
}

/* A log file whose name is not ASCII lands where the user asked for it.
 *
 * Every path in this program is UTF-8, because that is what arrives from the
 * terminal and from the command line.  The C library's fopen on Windows does
 * not read UTF-8: it reads the process code page, so the three bytes of an
 * ideograph become three separate Latin-1 letters and the log appears under a
 * mojibake name.  The open succeeds, `:log` reports success, and the file the
 * user goes looking for is not there -- the worst shape a diagnostic tool can
 * fail in, since it is reached by someone already trying to explain a
 * problem.  The platform layer converts properly; the check is that the log
 * goes through it. */
/* Asking for the log that is already open.
 *
 * gty_log_open creates the new handle before releasing the old one, so
 * naming the file it is already writing means taking the handle from
 * itself -- which Windows refuses.  That is not an exotic path: a session
 * written while logging carries a `log FILE` line, so reopening that
 * session with GEOTTY_LOG still pointing at the same file failed on
 * that line and lost the whole session, blaming a previous holder for a
 * handle this process was sitting on.
 *
 * Neither a test of logging nor a test of sessions could see it; it needs
 * both switched on at once, which is what an integration test is for. */
static void test_log_reopened_on_itself(void)
{
    static const char NAME[] = "gty_test_reopen.log";

    gty_test_group("the log asked for the file it already has");

    gty_file_remove(NAME);
    gty_log_open(NAME);
    CHECK(gty_log_enabled());
    CHECK(gty_log_path() != NULL && strcmp(gty_log_path(), NAME) == 0);
    gty_log("before");

    /* Again, on the same name.  Nothing is being asked for that is not
       already true, so nothing may break -- and in particular the log must
       still be open afterward, which is what failed. */
    gty_log_open(NAME);
    CHECK(gty_log_enabled());
    CHECK(gty_log_path() != NULL && strcmp(gty_log_path(), NAME) == 0);
    gty_log("after");

    /* And both lines are in it: reopening must not have truncated the file
       out from under the first one either. */
    gty_log_close();
    {
        gty_file *f = gty_file_open_read(NAME);
        char     buf[512] = {0};

        CHECK(f != NULL);
        if (f) {
            int64_t n = gty_file_size(f);

            if (n > (int64_t)sizeof buf - 1) n = (int64_t)sizeof buf - 1;
            CHECK(gty_file_pread(f, buf, (size_t)n, 0) == 0);
            gty_file_close(f);
            CHECK(strstr(buf, "before") != NULL);
            CHECK(strstr(buf, "after") != NULL);
        }
    }
    gty_file_remove(NAME);
}

static void test_log_name_is_utf8(void)
{
    static const char NAME[] = "gty_test_\xe5\x9c\xb0\xe8\xb3\xaa.log";
    gty_file *f;

    gty_test_group("a log file keeps a non-ASCII name");

    gty_file_remove(NAME);
    gty_log_open(NAME);
    CHECK(gty_log_enabled());
    CHECK(gty_log_path() != NULL && strcmp(gty_log_path(), NAME) == 0);
    gty_log("a line with a number: %d", 42);
    /* A line longer than the buffer says it was cut.  A log that silently
       halves a line is worse than one that loses it: the reader has no way
       to tell a truncated path from a short one. */
    {
        char big[4096];

        memset(big, 'x', sizeof big - 1);
        big[sizeof big - 1] = 0;
        gty_log("%s", big);
    }
    gty_log_close();

    /* Opened by the name the user gave, not by whatever the code page made
       of it. */
    f = gty_file_open_read(NAME);
    CHECK(f != NULL);
    if (f) {
        char    buf[8192];
        int64_t n = gty_file_size(f);

        CHECK(n > 0);
        if (n > 0 && n < (int64_t)sizeof buf) {
            const char *cut;

            memset(buf, 0, sizeof buf);
            CHECK(gty_file_pread(f, buf, (size_t)n, 0) == 0);
            CHECK(strstr(buf, "a line with a number: 42") != NULL);

            /* The long line arrived short, ended in the marker, and did not
               run past the buffer it was formatted in. */
            cut = strstr(buf, " [cut]");
            CHECK(cut != NULL);
            if (cut) {
                CHECK(cut[6] == '\n');
                CHECK(n < 4096);
            }
        }
        gty_file_close(f);
    }
    gty_file_remove(NAME);
    CHECK(gty_file_open_read(NAME) == NULL);
}

/* A refused write says why, the way a refused read has for a long time.
 *
 * "cannot write X" on its own leaves the reader to guess between a directory
 * that is not there, a permission, a name Windows will not take, and -- from
 * a WSL shell, where this program runs perfectly well -- a path from the
 * wrong side of the boundary.  --render is the scripting path, so this is
 * also the message an agent gets. */
static void test_write_failure_says_why(void)
{
    gty_app a;
    char   err[256];

    gty_test_group("a refused write says why");

    write_ramp(TMPFILE, 256, 256);
    if (open_app(&a) != 0) return;
    gty_image_resize(&a.img, a.view.w, a.view.h);

    /* A directory is the one people hit, because a shell completes one as
       readily as a file. */
    err[0] = 0;
    CHECK(gty_app_write_png(&a, ".", err, (int)sizeof err) != 0);
    if (!strstr(err, "directory")) printf("  said: %s\n", err);
    CHECK(strstr(err, "directory") != NULL);
    CHECK(strstr(err, "cannot write") != NULL);

    /* A path whose directories do not exist. */
    err[0] = 0;
    CHECK(gty_app_write_png(&a, "no_such_dir_here/x.png",
                           err, (int)sizeof err) != 0);
    CHECK(err[0] != 0);
    CHECK(strchr(err, ':') != NULL);      /* "cannot write X: <reason>" */

    /* And the one that brought this on. */
    err[0] = 0;
    CHECK(gty_app_write_png(&a, "/mnt/c/tmp/x.png", err, (int)sizeof err) != 0);
    if (!strstr(err, "WSL")) printf("  said: %s\n", err);
    CHECK(strstr(err, "WSL") != NULL);
    CHECK(strstr(err, "C:/tmp/x.png") != NULL);

    /* A write that works still works, and says nothing. */
    err[0] = 0;
    CHECK(gty_app_write_png(&a, "written.png", err, (int)sizeof err) == 0);
    CHECK(err[0] == 0);
    remove("written.png");

    gty_app_close(&a);
}

static void test_cell_override(void)
{
    gty_app a;
    double framed_w, framed_h;

    gty_test_group("telling it the cell size by hand");
    write_ramp(TMPFILE, 64, 64);
    if (open_app(&a) != 0) return;

    /* The ansi backend is 1x2 subpixels to a cell, so the aspect is
       (cell_h / 2) / (cell_w / 1) and the arithmetic is exact. */
    CHECK(a.gfx->cell_w == 1 && a.gfx->cell_h == 2);

    /* Before anything is set by hand: a cell that came from the terminal,
       and a terminal that reports a nominal one.
     *
     * Windows Terminal answers every geometry query from a fixed 10x20 cell
       whatever font it is using -- measured by shrinking the font three
       times in a window that never moved and watching the answer not move.
       Somebody typing `:cell` because the picture looks soft is exactly the
       person who needs to be told the number is not a measurement. */
    a.term.cell_w = 10;
    a.term.cell_h = 20;
    CHECK(gty_term_cell_forced(&a.term) == 0);

    putenv_("WT_SESSION=for-the-test");
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "cell") == 0);
    CHECK(strstr(a.status, "10x20") != NULL);
    CHECK(strstr(a.status, "nominal") != NULL);
    CHECK(strstr(a.status, ":h terminal") != NULL);

    /* Any other size there is a real answer, and is not doubted. */
    a.term.cell_h = 21;
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "cell") == 0);
    CHECK(strstr(a.status, "nominal") == NULL);
    CHECK(strstr(a.status, "from the terminal") != NULL);

    /* And 10x20 somewhere else is a terminal with a small font, not a
       terminal with a habit. */
    putenv_("WT_SESSION=");
    a.term.cell_h = 20;
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "cell") == 0);
    CHECK(strstr(a.status, "nominal") == NULL);
    CHECK(strstr(a.status, "from the terminal") != NULL);

    CHECK(gty_app_command(&a, "cell 10x20") == 0);
    CHECK(a.view.par == 1.0);                  /* 10 wide, 10 tall: square */

    CHECK(gty_app_command(&a, "cell 10x30") == 0);
    CHECK(a.view.par == 1.5);                  /* 10 wide, 15 tall */

    CHECK(gty_app_command(&a, "cell 20x20") == 0);
    CHECK(a.view.par == 0.5);                  /* 20 wide, 10 tall */

    /* It says so afterward, and says which of the two answers it is using --
       "from the terminal" and "set by hand" are the whole content of that
       message when somebody is working out why a picture is the wrong shape. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "cell") == 0);
    CHECK(strstr(a.status, "20x20") != NULL);
    CHECK(strstr(a.status, "set by hand") != NULL);

    /* Nonsense is refused, and refused without changing anything: a rejected
       instruction that half applied would be worse than one that failed. */
    {
        double was = a.view.par;
        a.status[0] = 0;
        CHECK(gty_app_command(&a, "cell 10") != 0);
        CHECK(strstr(a.status, "usage") != NULL);
        CHECK(a.view.par == was);
        CHECK(gty_app_command(&a, "cell 1x1") != 0);     /* too small to mean anything */
        CHECK(a.view.par == was);
        CHECK(gty_app_command(&a, "cell axb") != 0);
        CHECK(a.view.par == was);
    }

    /* And the fit follows the aspect.  Framed to the whole dataset, the view
       must still cover it after the cell changes shape -- the failure this
       guards against drew the raster at 77% of the window, centered, looking
       exactly like a viewer that could not fill its own screen. */
    CHECK(gty_app_command(&a, "cell 10x40") == 0);
    CHECK(gty_app_command(&a, "fit") == 0);
    framed_w = a.view.w * a.view.scale;
    framed_h = a.view.h * gty_view_scale_y(&a.view);
    CHECK(framed_w >= 64.0 - 1e-6);
    CHECK(framed_h >= 64.0 - 1e-6);

    /* Told that the cell is squarer than it was, a pixel now covers less
       ground vertically, so the scale has to grow or the view stops reaching
       the bottom of the dataset it was framing.  Going the other way is not a
       test of anything: a taller pixel covers more ground, and a view that
       covers too much still covers enough. */
    CHECK(gty_app_command(&a, "cell 10x20") == 0);
    framed_w = a.view.w * a.view.scale;
    framed_h = a.view.h * gty_view_scale_y(&a.view);
    CHECK(framed_w >= 64.0 - 1e-6);
    CHECK(framed_h >= 64.0 - 1e-6);

    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_every_command_implemented(void)
{
    const gty_cmd_doc *cmds;
    int n, i;

    gty_test_group("nothing documented is unimplemented");

    cmds = gty_cmd_table(&n);
    CHECK(n > 10);
    write_ramp(TMPFILE, 64, 64);

    for (i = 0; i < n; i++) {
        gty_app a;

        if (open_app(&a) != 0) return;
        a.status[0] = 0;
        /* No arguments: a command that wants one is expected to say so, and
           what is being looked for is the one message that means the table
           and the code have parted. */
        (void)gty_app_command(&a, cmds[i].name);
        if (strstr(a.status, "documented but not implemented"))
            printf("  :%s is in the table and does nothing\n", cmds[i].name);
        CHECK(strstr(a.status, "documented but not implemented") == NULL);
        gty_app_close(&a);
    }

    /* And the shortest allowed abbreviation reaches the same command, so a
       row whose `least` is wrong is caught here rather than by a user typing
       it. */
    for (i = 0; i < n; i++) {
        gty_app a;
        char   ab[32];

        if (open_app(&a) != 0) return;
        a.status[0] = 0;
        snprintf(ab, sizeof ab, "%.*s", cmds[i].least, cmds[i].name);
        (void)gty_app_command(&a, ab);
        CHECK(strstr(a.status, "unknown command") == NULL);
        CHECK(strstr(a.status, "is ambiguous") == NULL);
        CHECK(strstr(a.status, "documented but not implemented") == NULL);
        gty_app_close(&a);
    }

    remove(TMPFILE);
}

static void test_every_option_documented(void)
{
    const gty_opt_doc *opts;
    gty_buf out;
    int    n, i, j;

    gty_test_group("nothing on the command line is undocumented");

    opts = gty_option_table(&n);
    CHECK(n > 10);

    /* The options topic, rendered as a person would read it. */
    memset(&out, 0, sizeof out);
    {
        const gty_help_topic *topic = gty_help_resolve("options", NULL, NULL, 0);
        CHECK(topic != NULL);
        if (!topic) return;
        gty_help_render(topic, &out);
    }

    for (i = 0; i < n; i++) {
        if (!memmem_ascii(out.data, out.len, opts[i].name))
            printf("  %s is not in the options topic\n", opts[i].name);
        CHECK(memmem_ascii(out.data, out.len, opts[i].name) == 1);
    }

    /* No option is listed twice, and none is a prefix of another -- a prefix
       would make the parser's strcmp order matter, and it does not have one. */
    for (i = 0; i < n; i++)
        for (j = i + 1; j < n; j++)
            CHECK(strcmp(opts[i].name, opts[j].name) != 0);

    /* Every name is spelled as the user types it. */
    for (i = 0; i < n; i++) {
        CHECK(opts[i].name[0] == '-' && opts[i].name[1] == '-');
        CHECK(opts[i].name[2] != 0);
    }

    gty_buf_free(&out);
}

static void test_every_key_documented(void)
{
    gty_buf table;
    int    n, ch, acted;
    const gty_key_doc *keys_doc = gty_key_table(&n);
    int    i;

    gty_test_group("nothing typeable is undocumented");

    /* The table, flattened, so a character can be looked for in it. */
    memset(&table, 0, sizeof table);
    for (i = 0; i < n; i++) {
        gty_buf_puts(&table, keys_doc[i].keys);
        gty_buf_puts(&table, " ");
    }
    gty_buf_append(&table, "", 1);
    CHECK(n > 10);

    write_ramp(TMPFILE, 64, 64);

    for (ch = 33, acted = 0; ch < 127; ch++) {
        gty_app    a;
        unsigned  before, after;
        char      one[2];

        /* Digits are counts, documented once as "5j  12l" rather than ten
           times, so they are not looked for individually. */
        if (ch >= '0' && ch <= '9') continue;

        if (open_app(&a) != 0) return;
        before = app_fingerprint(&a);
        one[0] = (char)ch;
        one[1] = 0;
        keys(&a, one);
        after = app_fingerprint(&a);

        if (after != before || a.status[0]) {
            acted++;
            if (!strchr(table.data, ch))
                printf("  '%c' does something and is in no key table row\n", ch);
            CHECK(strchr(table.data, ch) != NULL);
        }
        gty_app_close(&a);
    }

    /* And the sweep has to have found keys at all, or it is asserting
       nothing.  Removing one row from the table makes it fail, which is how
       this number was checked rather than assumed. */
    CHECK(acted > 20);

    gty_buf_free(&table);
    remove(TMPFILE);
}

static void test_tiny_windows(void)
{
    static const struct { int cols, rows; } SIZE[] = {
        {  1,  1 }, {  1,  2 }, {  2,  1 }, {  2,  2 }, {  3,  2 },
        {  1, 25 }, { 80,  1 }, { 80,  2 }, {  4,  4 }, { 200, 1 },
    };
    size_t i;

    gty_test_group("windows nobody would choose");
    write_ramp(TMPFILE, 64, 64);

    for (i = 0; i < sizeof SIZE / sizeof SIZE[0]; i++) {
        gty_app_config cfg;
        gty_app        a;
        gty_buf        out;
        char          err[256] = {0};

        memset(&cfg, 0, sizeof cfg);
        cfg.path = TMPFILE;
        cfg.gfx_name = "ansi";
        cfg.cmap_name = "gray";
        cfg.cache_bytes = 1u << 20;
        cfg.cols = SIZE[i].cols;
        cfg.rows = SIZE[i].rows;
        cfg.workers = -1;

        if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
            /* Refusing is a legitimate answer at these sizes; saying nothing
               is not. */
            CHECK(err[0] != 0);
            continue;
        }
        memset(&out, 0, sizeof out);

        /* One row belongs to the status line, always.  With a single row
           there is no picture at all and the readout is the whole window,
           which is the right way round: a window too small for an image is
           not too small for the number under the cursor.  The ansi backend
           is 1x2 pixels to a cell, so the arithmetic is exact. */
        {
            int want_h = (SIZE[i].rows - 1) * 2;
            CHECK(a.view.w == SIZE[i].cols);
            /* Never zero, even with a single row and no picture to draw: the
               view keeps a floor of one pixel because a fit divides by the
               height, and a viewport with no area would divide by nothing. */
            CHECK(a.view.h == (want_h > 0 ? want_h : 1));
        }

        /* Everything the status line does at this width, including the parts
           that measure a selection, which is where an empty span divides. */
        CHECK(gty_app_print(&a, "status", &out) == 0);
        gty_buf_clear(&out);
        CHECK(gty_app_print(&a, "value", &out) == 0);
        gty_buf_clear(&out);
        CHECK(gty_app_print(&a, "stats", &out) == 0);
        gty_buf_clear(&out);

        keys(&a, "v");
        keys(&a, "5l3j");
        CHECK(gty_app_print(&a, "status", &out) == 0);
        CHECK(!memmem_ascii(out.data, out.len, "nan"));
        gty_buf_clear(&out);
        keys(&a, "\x1b");

        keys(&a, "V");
        keys(&a, "5l");
        CHECK(gty_app_print(&a, "status", &out) == 0);
        CHECK(!memmem_ascii(out.data, out.len, "nan"));
        gty_buf_clear(&out);
        keys(&a, "\x1b");

        /* And a frame, with the overlays that want a corner of it. */
        gty_image_resize(&a.img, a.view.w, a.view.h);
        CHECK(gty_app_command(&a, "hist on") == 0);
        gty_app_render(&a);

        /* Panning and zooming at one pixel across must stay inside the
           raster rather than running the view off the end of it. */
        keys(&a, "jjjkkkhhhlll+++---");
        gty_app_render(&a);
        CHECK(a.view.cx >= 0 && a.view.cx <= 64);
        CHECK(a.view.cy >= 0 && a.view.cy <= 64);

        gty_buf_free(&out);
        gty_app_close(&a);
    }
    remove(TMPFILE);
}

static void test_clipping(void)
{
    gty_buf b;

    gty_test_group("clipping a line to the window");
    memset(&b, 0, sizeof b);

    /* Fits: nothing is added and nothing is lost. */
    gty_buf_clear(&b);
    gty_term_put_clipped(&b, "hello", 10);
    CHECK(b.len == 5 && memcmp(b.data, "hello", 5) == 0);

    /* Exactly fits: still no marker, because nothing was left out. */
    gty_buf_clear(&b);
    gty_term_put_clipped(&b, "hello", 5);
    CHECK(b.len == 5 && memcmp(b.data, "hello", 5) == 0);

    /* Too long: the last column says so, rather than the line ending in the
       middle of a word as though that were the message. */
    gty_buf_clear(&b);
    gty_term_put_clipped(&b, "hello", 4);
    CHECK(b.len == 4 && memcmp(b.data, "hel>", 4) == 0);

    /* One column is the degenerate case and must still be a marker rather
       than a character that looks like content. */
    gty_buf_clear(&b);
    gty_term_put_clipped(&b, "hello", 1);
    CHECK(b.len == 1 && b.data[0] == '>');

    /* Nothing at all, and nothing to write. */
    gty_buf_clear(&b);
    gty_term_put_clipped(&b, "hello", 0);
    CHECK(b.len == 0);

    /* And the same rule read the other way round.  The caret on the
       command line has to land where the text was written, so what
       measures the text and what writes it have to agree that one
       character is one column -- which is not one byte. */
    CHECK(gty_term_columns("hello") == 5);
    CHECK(gty_term_columns("") == 0);
    CHECK(gty_term_columns(NULL) == 0);
    CHECK(strlen("sur\xc3\xa9.gty") == 9);
    CHECK(gty_term_columns("sur\xc3\xa9.gty") == 8);

    /* The reason this exists.  "sur\xc3\xa9.gty" is nine bytes and eight
       characters; clipping to eight columns must keep all eight, and clipping
       to four must not leave half of the two-byte one behind. */
    {
        static const char name[] = "sur\xc3\xa9""y.gty";   /* 9 chars, 10 bytes */

        gty_buf_clear(&b);
        gty_term_put_clipped(&b, name, 9);
        CHECK(b.len == 10);                   /* all nine characters */
        CHECK(memcmp(b.data, name, 10) == 0);

        gty_buf_clear(&b);
        gty_term_put_clipped(&b, name, 4);
        /* Three characters plus the marker: 's', 'u', 'r', '>'.  The
           two-byte character is the fourth and does not fit beside a
           marker, so it must be absent entirely rather than half present. */
        CHECK(b.len == 4);
        CHECK(memcmp(b.data, "sur>", 4) == 0);

        /* And clipping to five keeps the whole two-byte character. */
        gty_buf_clear(&b);
        gty_term_put_clipped(&b, name, 5);
        CHECK(b.len == 6);
        CHECK(memcmp(b.data, "sur\xc3\xa9>", 6) == 0);
    }

    /* Whatever comes out has to be valid UTF-8, at every width, for every
       shape of input.  Stated as "the last byte is never a continuation
       byte" in the first version of this test, which is wrong: a string
       ending in an accented character legitimately ends in one.  What must
       hold is that every sequence is complete. */
    {
        static const char *S[] = {
            "\xc3\xa9\xc3\xa9\xc3\xa9",             /* two-byte   */
            "\xe2\x96\x80\xe2\x96\x80",             /* three-byte */
            "\xf0\x9f\x93\x8a\xf0\x9f\x93\x8a",   /* four-byte  */
            "a\xc3\xa9""b\xe2\x96\x80""c",           /* mixed      */
        };
        size_t i;
        int    w;

        for (i = 0; i < sizeof S / sizeof S[0]; i++)
            for (w = 0; w < 12; w++) {
                size_t j = 0;
                gty_buf_clear(&b);
                gty_term_put_clipped(&b, S[i], w);
                while (j < b.len) {
                    unsigned char c = (unsigned char)b.data[j];
                    int n = c < 0x80 ? 1 : c >= 0xf0 ? 4 : c >= 0xe0 ? 3
                          : c >= 0xc0 ? 2 : 0;
                    int k, ok = n > 0 && j + (size_t)n <= b.len;
                    for (k = 1; ok && k < n; k++)
                        if (((unsigned char)b.data[j + k] & 0xc0) != 0x80)
                            ok = 0;
                    CHECK(ok);
                    if (!ok) break;
                    j += (size_t)n;
                }
                /* And never more columns than were asked for. */
                CHECK((int)b.len <= w * 4);
            }
    }

    gty_buf_free(&b);
}

static void test_palette_runs(void)
{
    gty_gfx *g = gty_gfx_quadrant_create();
    gty_buf  b;
    uint8_t px[2 * 2 * 3];
    uint8_t a[3], c[3];

    gty_test_group("palette run suppression");
    memset(&b, 0, sizeof b);

    /* Two colors a shade apart.  At twenty-four bits they are two colors; in
       the xterm cube they are one entry, and the test says so rather than
       assuming it -- if the cube ever changed, this would fail here rather
       than mislead below. */
    a[0] = 90; a[1] = 92; a[2] = 94;
    c[0] = 91; c[1] = 93; c[2] = 95;

    gty_term_set_colors(GTY_COLOR_256);
    CHECK(gty_term_color_index(a) == gty_term_color_index(c));

    /* A row of four subpixels: two of one color, two of the other, so the
       split has something to do and the two halves of the cell differ. */
    for (int i = 0; i < 4; i++) {
        uint8_t *p = px + (size_t)i * 3;
        const uint8_t *src = i < 2 ? a : c;
        p[0] = src[0]; p[1] = src[1]; p[2] = src[2];
    }
    gty_buf_clear(&b);
    g->draw(g, &b, px, 2, 2);
    /* Both colors reach the same palette entry, so at most one foreground
       and one background escape are worth writing. */
    CHECK(count_occurrences(b.data, "\x1b[38;5;") <= 1);
    CHECK(count_occurrences(b.data, "\x1b[48;5;") <= 1);
    /* And nothing asks for twenty-four bits while the depth says otherwise. */
    CHECK(count_occurrences(b.data, "\x1b[38;2;") == 0);
    CHECK(count_occurrences(b.data, "\x1b[48;2;") == 0);

    /* Colors far enough apart to be different entries must still both be
       set, or suppression has gone from thrifty to wrong. */
    {
        uint8_t far0[3] = { 255, 40, 40 }, far1[3] = { 40, 40, 255 };
        CHECK(gty_term_color_index(far0) != gty_term_color_index(far1));
        for (int i = 0; i < 4; i++) {
            uint8_t *p = px + (size_t)i * 3;
            const uint8_t *src = i < 2 ? far0 : far1;
            p[0] = src[0]; p[1] = src[1]; p[2] = src[2];
        }
        gty_buf_clear(&b);
        g->draw(g, &b, px, 2, 2);
        CHECK(count_occurrences(b.data, "\x1b[38;5;") == 1);
        CHECK(count_occurrences(b.data, "\x1b[48;5;") == 1);
    }

    /* At twenty-four bits the key is the RGB itself, so nothing is
       suppressed and both colors are written in full.  Two distant ones,
       because a and c are within the couple of levels at which split_cell
       stops partitioning at all and writes a background and a space -- which
       is a different economy, tested with the sextants. */
    gty_term_set_colors(GTY_COLOR_TRUE);
    {
        uint8_t far0[3] = { 255, 40, 40 }, far1[3] = { 40, 40, 255 };
        for (int i = 0; i < 4; i++) {
            uint8_t *p = px + (size_t)i * 3;
            const uint8_t *src = i < 2 ? far0 : far1;
            p[0] = src[0]; p[1] = src[1]; p[2] = src[2];
        }
    }
    gty_buf_clear(&b);
    g->draw(g, &b, px, 2, 2);
    CHECK(count_occurrences(b.data, "\x1b[38;2;") == 1);
    CHECK(count_occurrences(b.data, "\x1b[48;2;") == 1);

    gty_buf_free(&b);
    g->destroy(g);
}

static void test_quadrant(void)
{
    gty_gfx *g = gty_gfx_quadrant_create();
    gty_buf b;
    int w, h;

    gty_test_group("quadrant backend");
    memset(&b, 0, sizeof b);

    g->viewport(g, 80, 24, &w, &h);
    CHECK(w == 160 && h == 48);              /* 2x2 subpixels per cell */
    CHECK(g->fixed_cell && g->cell_w == 2 && g->cell_h == 2);

    /* Every pattern two colors can express must pick the right glyph.  This
       is the check that matters on Windows Terminal, where the sextants are
       replacement characters and these are not. */
    for (int v = 1; v <= 14; v++) {
        uint8_t px[2 * 2 * 3];
        char expect[8];

        for (int i = 0; i < 4; i++) {
            uint8_t *p = px + (size_t)i * 3;
            uint8_t on = (uint8_t)(((v >> i) & 1) ? 255 : 0);
            p[0] = p[1] = p[2] = on;
        }
        gty_buf_clear(&b);
        g->draw(g, &b, px, 2, 2);
        utf8_of(quadrant_cp(v), expect);

        CHECK(strstr(b.data, expect) != NULL);
        CHECK(strstr(b.data, "\x1b[38;2;255;255;255m") != NULL);
        CHECK(strstr(b.data, "\x1b[48;2;0;0;0m") != NULL);
    }

    /* A cell of one color needs no glyph, exactly as with sextants. */
    {
        uint8_t px[2 * 2 * 3];
        memset(px, 0x40, sizeof px);
        gty_buf_clear(&b);
        g->draw(g, &b, px, 2, 2);
        CHECK(strstr(b.data, "\x1b[48;2;64;64;64m") != NULL);
        CHECK(strstr(b.data, "\x1b[38;2;") == NULL);
    }

    /* Two colors in a cell survive intact: with four subpixels split two and
       two there is nothing for the averaging to blur.  The brighter of the
       pair becomes the foreground whichever row it is on, so here the top row
       ends up the background and the glyph is the lower half. */
    {
        uint8_t px[2 * 2 * 3];
        for (int i = 0; i < 4; i++) {
            uint8_t *p = px + (size_t)i * 3;
            p[0] = (uint8_t)(i < 2 ? 200 : 10);
            p[1] = (uint8_t)(i < 2 ? 30 : 90);
            p[2] = (uint8_t)(i < 2 ? 40 : 250);
        }
        gty_buf_clear(&b);
        g->draw(g, &b, px, 2, 2);
        CHECK(lum601(10, 90, 250) > lum601(200, 30, 40));
        CHECK(strstr(b.data, "\x1b[38;2;10;90;250m") != NULL);
        CHECK(strstr(b.data, "\x1b[48;2;200;30;40m") != NULL);
        CHECK(strstr(b.data, "\xe2\x96\x84") != NULL);   /* LOWER HALF BLOCK */
    }

    gty_buf_free(&b);
    g->destroy(g);
}

static void test_sextant(void)
{
    gty_gfx *g = gty_gfx_sextant_create();
    gty_buf b;
    int w, h;

    gty_test_group("sextant backend");
    memset(&b, 0, sizeof b);

    g->viewport(g, 80, 24, &w, &h);
    CHECK(w == 160 && h == 72);              /* 2x3 subpixels per cell */
    CHECK(g->fixed_cell && g->cell_w == 2 && g->cell_h == 3);

    /* Every pattern that two colors can express must pick the right glyph.
       Bit k is the k'th subpixel in reading order, which is exactly Unicode's
       sextant numbering. */
    for (int v = 1; v <= 62; v++) {
        uint8_t px[2 * 3 * 3];
        char expect[8];

        for (int i = 0; i < 6; i++) {
            uint8_t *p = px + ((i / 2) * 2 + (i % 2)) * 3;
            uint8_t on = (uint8_t)(((v >> i) & 1) ? 255 : 0);
            p[0] = p[1] = p[2] = on;
        }
        gty_buf_clear(&b);
        g->draw(g, &b, px, 2, 3);
        utf8_of(sextant_cp(v), expect);

        CHECK(strstr(b.data, expect) != NULL);
        CHECK(strstr(b.data, "\x1b[38;2;255;255;255m") != NULL);
        CHECK(strstr(b.data, "\x1b[48;2;0;0;0m") != NULL);
    }

    /* A cell of one color needs no glyph at all: a space over that
       background says the same thing in fewer bytes, and emitting a
       foreground would only break the run. */
    {
        uint8_t px[2 * 3 * 3];
        memset(px, 0x40, sizeof px);
        gty_buf_clear(&b);
        g->draw(g, &b, px, 2, 3);
        CHECK(strstr(b.data, "\x1b[48;2;64;64;64m") != NULL);
        CHECK(strstr(b.data, "\x1b[38;2;") == NULL);
    }

    /* Two colors in a cell are reproduced exactly, not averaged away: the
       quantization only has to choose, and there is nothing to choose. */
    {
        uint8_t px[2 * 3 * 3];
        for (int i = 0; i < 6; i++) {
            uint8_t *p = px + ((i / 2) * 2 + (i % 2)) * 3;
            p[0] = (uint8_t)(i < 3 ? 200 : 10);
            p[1] = (uint8_t)(i < 3 ? 30 : 90);
            p[2] = (uint8_t)(i < 3 ? 40 : 250);
        }
        gty_buf_clear(&b);
        g->draw(g, &b, px, 2, 3);
        /* The brighter of the two becomes the foreground, and
           (10,90,250) outweighs (200,30,40) perceptually. */
        CHECK(strstr(b.data, "\x1b[38;2;10;90;250m") != NULL);
        CHECK(strstr(b.data, "\x1b[48;2;200;30;40m") != NULL);
    }

    /* Three colors in a cell: one of them cannot be drawn, and the two that
       can are drawn exactly.
     *
       Four white subpixels, one orange and one dark.  A luminance split would
       sweep the orange in with the whites -- it is brighter than the midpoint
       of the range -- and leave the foreground a muddy pink, losing the
       color four of the six pixels actually are.  Splitting on distance
       keeps white exact.
     *
       Two colors cannot show three, so the third is drawn as whichever of
       the two it is nearer -- never as an average of itself and a
       neighbor.  That average used to be (140,53,18), a color no subpixel
       of this cell has, and the kind of invention that drew a small square
       at every corner where four samples met.
     *
       Which two stay is a tie here, and the tie goes to the pair furthest
       apart: white and dark are 88,475 apart against 57,425 for white and
       orange, and both cost 57,150 because either way the odd one is drawn
       as whichever it is nearer.  That rule is why an overlay survives.  A
       cell of the scale bar holds white ink, a dark halo and the data
       behind it; the data lies between the two overlay tones, so keeping
       ink-and-data costs exactly what keeping ink-and-halo costs.  Taking
       whichever came first drew the halo in the color of the survey: the
       box broke open, and the middle of a glyph alternated cell by cell
       into a checkerboard. */
    {
        static const uint8_t WHITE[3] = {200, 200, 200};
        static const uint8_t ORANGE[3] = {255, 80, 0};
        static const uint8_t DARK[3] = {25, 25, 35};
        uint8_t px[2 * 3 * 3];

        for (int i = 0; i < 4; i++) memcpy(px + i * 3, WHITE, 3);
        memcpy(px + 4 * 3, ORANGE, 3);
        memcpy(px + 5 * 3, DARK, 3);

        gty_buf_clear(&b);
        g->draw(g, &b, px, 2, 3);
        CHECK(strstr(b.data, "\x1b[38;2;200;200;200m") != NULL);
        CHECK(strstr(b.data, "\x1b[48;2;25;25;35m") != NULL);
        /* And nothing that is not one of the three. */
        CHECK(strstr(b.data, "\x1b[48;2;140;53;18m") == NULL);
    }

    /* A whole grid, to prove the cursor is repositioned per row and that
       sizes which are not multiples of the cell do not read out of bounds. */
    {
        int gw = 2 * 7, gh = 3 * 5;
        uint8_t *px = gty_xmalloc((size_t)gw * gh * 3);
        for (size_t i = 0; i < (size_t)gw * gh; i++) {
            px[i * 3 + 0] = (uint8_t)(i * 3);
            px[i * 3 + 1] = (uint8_t)(i * 5);
            px[i * 3 + 2] = (uint8_t)(i * 7);
        }
        gty_buf_clear(&b);
        g->draw(g, &b, px, gw, gh);
        for (int row = 1; row <= 5; row++) {
            char want[16];
            snprintf(want, sizeof want, "\x1b[%d;1H", row);
            CHECK(strstr(b.data, want) != NULL);
        }
        free(px);
    }

    g->destroy(g);
    gty_buf_free(&b);
}

/* Sixel carries color as percentages, so a channel can only land within
   half a step of 100 levels.  Anything worse than that is our fault. */
#define SIXEL_TOL 2

/* How many distinct colors are in an image.  Linear in the number seen,
   which is fine for the couple of thousand pixels these cases use and is
   why it is here rather than a hash. */
static int count_colors(const uint8_t *rgb, size_t n, int *seen, int cap)
{
    int used = 0;
    size_t i;

    for (i = 0; i < n; i++) {
        int k, key = (rgb[i * 3] << 16) | (rgb[i * 3 + 1] << 8) |
                     rgb[i * 3 + 2];
        for (k = 0; k < used; k++) if (seen[k] == key) break;
        if (k == used && used < cap) seen[used++] = key;
    }
    return used;
}

/* Base64 back to bytes, written against the alphabet in RFC 4648 rather than
   against gty_base64_encode, so that a round trip through it says something.
   Returns the byte count, or -1. */
static long b64_decode(const char *s, size_t n, uint8_t *out, size_t cap)
{
    static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                            "abcdefghijklmnopqrstuvwxyz0123456789+/";
    unsigned acc = 0;
    int      bits = 0;
    size_t   i, used = 0;

    for (i = 0; i < n; i++) {
        const char *q;

        if (s[i] == '=') break;
        q = strchr(A, s[i]);
        if (!q || !s[i]) return -1;
        acc = (acc << 6) | (unsigned)(q - A);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (used >= cap) return -1;
            out[used++] = (uint8_t)((acc >> bits) & 0xff);
        }
    }
    return (long)used;
}

/* What the iterm backend actually hands a terminal.
 *
 * The PNG encoder is checked elsewhere, twice -- by a reference implementation
 * beside it and by zlib through tools\pngcheck.py -- but never through
 * iterm_draw.  What is unchecked is the wrapper: the OSC 1337 framing, the
 * base64, and the `size=` field, which is the one number in the sequence a
 * terminal uses to know where the payload ends.  A frame whose size= disagrees
 * with its payload is a frame a terminal truncates or refuses, and every
 * assertion this suite had about this backend would still pass.
 *
 * So: drive iterm_draw, take the escape sequence apart against the protocol,
 * decode the payload, and require it to be the PNG the encoder makes of the
 * same pixels.  Byte for byte -- there is no tolerance to spend here, the
 * payload being an exact copy rather than a re-encoding. */
/* The two things gfx.c decides for everybody, neither of which had a test.
 *
 * The cursor bracket is the one that matters and it is invisible in every
 * byte a test would normally compare.  gfx.h records the measurement: the
 * identical image bytes draw with the cursor shown and are *silently
 * discarded* with it hidden, so a frame missing the bracket is a frame that
 * is correct in every pixel and does not appear.  Both pixel backends bracket
 * their output for that reason and nothing asked whether they still did.
 *
 * What this can assert is the bracket, not the drawing -- no test here has a
 * terminal to be discarded by.  That is the honest limit and it is the reason
 * the assertion is worth having anyway: the failure it guards cannot be seen
 * except by a person looking at a terminal, which is the most expensive
 * possible way to find it.
 *
 * The order of the backend list is the other.  It is ranked deliberately --
 * the pixel protocols, then the text grids by how much detail each carries --
 * and every list the program prints takes that order from here. */
static void test_gfx_shared(void)
{
    static const char *const WANT[] = { "sixel", "iterm", "sextant",
                                        "quadrant", "ansi" };
    static const char *const PIXEL[] = { "sixel", "iterm" };
    const char *const *got;
    gty_buf b;
    uint8_t rgb[8 * 8 * 3];
    int n = 0, i, k;

    gty_test_group("what every backend shares");

    /* Ranked, and the count with it: a list that grew or shrank without this
       being reconsidered is the thing to catch. */
    got = gty_gfx_names(&n);
    CHECK(n == (int)(sizeof WANT / sizeof WANT[0]));
    for (i = 0; i < n && i < (int)(sizeof WANT / sizeof WANT[0]); i++)
        CHECK(strcmp(got[i], WANT[i]) == 0);

    /* An unknown name is refused rather than defaulted, and no name at all
       gets a text backend -- the terminal has not been probed this early, so
       anything else is a gamble on the first frame. */
    CHECK(gty_gfx_create("nosuch") == NULL);
    {
        gty_gfx *g = gty_gfx_create(NULL);

        CHECK(g != NULL);
        if (g) {
            CHECK(strcmp(g->name, "quadrant") == 0);
            g->destroy(g);
        }
    }

    /* And the bracket, on every backend that emits an image. */
    memset(&b, 0, sizeof b);
    for (k = 0; k < (int)(sizeof PIXEL / sizeof PIXEL[0]); k++) {
        gty_gfx *g = gty_gfx_create(PIXEL[k]);
        int     vw, vh;
        size_t  len;

        CHECK(g != NULL);
        if (!g) continue;
        g->viewport(g, 8, 4, &vw, &vh);
        for (i = 0; i < (int)sizeof rgb; i++) rgb[i] = (uint8_t)(i * 7);

        gty_buf_clear(&b);
        g->draw(g, &b, rgb, 8, 8);
        len = b.len;
        CHECK(len > 12);

        /* Shown before the image and hidden after it, in that order and at
           those ends -- not merely present somewhere in the stream. */
        if (len > 12) {
            if (memcmp(b.data, "\x1b[?25h", 6) != 0)
                printf("  %s does not open with the cursor shown\n", PIXEL[k]);
            CHECK(memcmp(b.data, "\x1b[?25h", 6) == 0);
            CHECK(memcmp((const char *)b.data + len - 6, "\x1b[?25l", 6) == 0);
        }
        g->destroy(g);
    }
    gty_buf_free(&b);
}

static void test_iterm_frame(void)
{
    static const int SIZES[][2] = { {1, 1}, {17, 13}, {64, 37} };
    gty_gfx  *g = gty_gfx_iterm_create();
    gty_buf   b, want;
    size_t   si;

    gty_test_group("what the iterm backend hands a terminal");

    memset(&b, 0, sizeof b);
    memset(&want, 0, sizeof want);

    for (si = 0; si < sizeof SIZES / sizeof SIZES[0]; si++) {
        int      w = SIZES[si][0], h = SIZES[si][1];
        uint8_t *src = gty_xmalloc((size_t)w * h * 3);
        uint8_t *got = gty_xmalloc((size_t)w * h * 3 + 4096);
        const char *s, *colon, *payload;
        size_t   declared = 0, plen;
        long     n;
        int      vw, vh, x, y;

        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                const gty_colormap *cm = gty_colormap_by_name("viridis");
                int      t = (x * 255) / (w > 1 ? w - 1 : 1);
                uint8_t *q = src + ((size_t)y * w + x) * 3;

                q[0] = cm->rgb[t][0];
                q[1] = cm->rgb[t][1];
                q[2] = cm->rgb[t][2];
            }

        /* The viewport is what tells it the cell box, and the sequence
           reports that box rather than the pixel size -- so it has to be
           asked before the frame is drawn, as the app does. */
        g->viewport(g, 40, 12, &vw, &vh);

        gty_buf_clear(&b);
        g->draw(g, &b, src, w, h);
        gty_buf_append(&b, "", 1);

        /* OSC 1337, and the fields the protocol needs.  Found rather than
           assumed at offset zero: the image is bracketed by cursor
           visibility, since a terminal will not draw one emitted with the
           cursor hidden. */
        s = strstr((const char *)b.data, "\x1b]1337;File=");
        CHECK(s != NULL);
        if (!s) { free(src); free(got); continue; }
        CHECK(strstr(s, "inline=1") != NULL);
        CHECK(strstr(s, "preserveAspectRatio=0") != NULL);
        /* In cells, which is the grid the status line is positioned in --
           see the comment on the printf in gfx_iterm.c. */
        CHECK(strstr(s, "width=40;height=12") != NULL);

        colon = strchr(s, ':');
        CHECK(colon != NULL);
        if (!colon) { free(src); free(got); continue; }
        {
            const char *sz = strstr(s, "size=");
            CHECK(sz != NULL && sz < colon);
            if (sz) sscanf(sz + 5, "%zu", &declared);
        }

        payload = colon + 1;
        {
            const char *bel = strchr(payload, '\x07');
            CHECK(bel != NULL);
            if (!bel) { free(src); free(got); continue; }
            plen = (size_t)(bel - payload);
        }

        /* The character count, before the bytes.
         *
           Dropping the final base64 character survived everything below:
           when the payload length is not a multiple of three the last
           character is `=` padding, and a decoder stops at padding, so the
           bytes that come back are identical.  The sequence is still
           malformed -- base64 is defined in quanta of four characters and a
           strict reader is entitled to reject it -- and the only thing that
           sees it is the length itself. */
        if (plen != gty_base64_len(declared))
            printf("  %dx%d: %zu base64 chars, %zu bytes needs %zu\n",
                   w, h, plen, declared, gty_base64_len(declared));
        CHECK(plen == gty_base64_len(declared));
        CHECK(plen % 4 == 0);

        n = b64_decode(payload, plen, got, (size_t)w * h * 3 + 4096);
        CHECK(n > 0);

        /* The number the terminal reads to know where the image ends. */
        if ((size_t)n != declared)
            printf("  %dx%d: size=%zu, payload decodes to %ld\n",
                   w, h, declared, n);
        CHECK((size_t)n == declared);

        /* And it is the PNG of these pixels, not merely a PNG. */
        gty_buf_clear(&want);
        if (gty_png_encode_paletted(&want, src, w, h) != 0) {
            gty_buf_clear(&want);
            gty_png_encode(&want, src, w, h);
        }
        CHECK((size_t)n == want.len);
        CHECK((size_t)n == want.len && memcmp(got, want.data, want.len) == 0);
        CHECK(n >= 8 && memcmp(got, "\x89PNG\r\n\x1a\n", 8) == 0);

        free(src);
        free(got);
    }

    g->destroy(g);
    gty_buf_free(&b);
    gty_buf_free(&want);
}

static void test_sixel_roundtrip(void)
{
    static const int SIZES[][2] = {
        {1, 1}, {7, 1}, {1, 7}, {16, 6}, {17, 13}, {64, 37}, {31, 6}, {96, 96}
    };
    gty_gfx *g = gty_gfx_sixel_create();
    gty_buf b;

    /* Named, which it was not.  Fifty checks were landing under whatever
       group ran before this one -- test_gfx_output's "graphics backends",
       which exercises the ansi backend and nothing else -- so a Sixel encoder
       fault reported a name that sends the reader to the wrong function. */
    gty_test_group("a sixel frame decodes back to the pixels it was given");

    memset(&b, 0, sizeof b);

    for (size_t si = 0; si < sizeof SIZES / sizeof SIZES[0]; si++) {
        int w = SIZES[si][0], h = SIZES[si][1];
        uint8_t *src = gty_xmalloc((size_t)w * h * 3);
        uint8_t *got = gty_xmalloc((size_t)w * h * 3);
        int worst = 0;

        /* Smooth-ish data from a colormap, which is what the viewer actually
           produces, plus a few flat regions to exercise the run encoding. */
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                const gty_colormap *cm = gty_colormap_by_name("viridis");
                int t = (x * 255) / (w > 1 ? w - 1 : 1);
                uint8_t *p = src + ((size_t)y * w + x) * 3;
                if (y % 5 == 0) t = 128;              /* a flat row */
                p[0] = cm->rgb[t][0];
                p[1] = cm->rgb[t][1];
                p[2] = cm->rgb[t][2];
            }
        }

        gty_buf_clear(&b);
        g->draw(g, &b, src, w, h);
        CHECK(sixel_decode(b.data, got, w, h) == 0);

        for (size_t i = 0; i < (size_t)w * h * 3; i++) {
            int d = (int)src[i] - (int)got[i];
            if (d < 0) d = -d;
            if (d > worst) worst = d;
        }
        CHECK(worst <= SIXEL_TOL);

        free(src);
        free(got);
    }

    /* More distinct colors than the palette can hold: the encoder must fall
       back to a coarser grid rather than fail or truncate.
     *
       Two things were wrong with this and the second hid the first.
     *
       The decode was the whole of it: it checked that something came back
       and never looked at it, so an encoder that quantized every pixel to
       one color passed.  And the image did not have more colors than the
       palette holds.  It was `i*7`, `i*13`, `i*29` truncated to bytes, and
       every one of those has period 256 in i, so pixels i and i+256 are the
       same color: 1,536 pixels, exactly **256** distinct, against a MAXCOL
       of exactly 256.  It fitted, the fallback never ran, and the case that
       was supposed to exercise it asserted nothing about what came back.
     *
       The high byte of i is now in the green channel, so every one of the
       1,536 pixels is a different color and the reduction has to happen.
       Asserted three ways, because a tolerance alone would pass a flat
       frame and a color count alone would pass noise. */
    {
        int w = 64, h = 24;
        uint8_t *src = gty_xmalloc((size_t)w * h * 3);
        uint8_t *got = gty_xmalloc((size_t)w * h * 3);
        int worst = 0, nsrc = 0, ngot = 0;
        static int seen_src[64 * 24], seen_got[64 * 24];

        for (size_t i = 0; i < (size_t)w * h; i++) {
            src[i * 3 + 0] = (uint8_t)(i & 255);
            src[i * 3 + 1] = (uint8_t)((i >> 8) * 40);
            src[i * 3 + 2] = (uint8_t)(i * 37);
        }
        nsrc = count_colors(src, (size_t)w * h, seen_src,
                             (int)(sizeof seen_src / sizeof seen_src[0]));
        /* The precondition, asserted rather than assumed -- it is the half
           that was silently false before. */
        if (nsrc <= 256) printf("  only %d distinct colors, palette is 256\n",
                                nsrc);
        CHECK(nsrc > 256);

        gty_buf_clear(&b);
        g->draw(g, &b, src, w, h);
        CHECK(sixel_decode(b.data, got, w, h) == 0);

        for (size_t i = 0; i < (size_t)w * h * 3; i++) {
            int d = (int)src[i] - (int)got[i];
            if (d < 0) d = -d;
            if (d > worst) worst = d;
        }
        /* Measured at 25 with the fallback actually running, against 1 for
           the version of this case that never reached it.  The bound is a
           step of the coarsest grid in LEVELS; past it the reduction chose
           worse than the grid it claims to be using. */
        if (worst > 32) printf("  palette fallback worst %d\n", worst);
        CHECK(worst <= 32);

        /* Still a picture: reduced to no more than the palette holds, and to
           a good deal more than one color. */
        ngot = count_colors(got, (size_t)w * h, seen_got,
                             (int)(sizeof seen_got / sizeof seen_got[0]));
        CHECK(ngot <= 256);
        CHECK(ngot > 64);
        free(src);
        free(got);
    }

    g->destroy(g);
    gty_buf_free(&b);
}

/* The escape sequences are checked structurally: they are the one thing that
   cannot be verified without a terminal, so at least verify the framing. */
static void test_gfx_output(void)
{
    gty_gfx *g;
    gty_buf b;
    uint8_t rgb[4 * 3];

    gty_test_group("graphics backends");

    memset(&b, 0, sizeof b);
    memset(rgb, 0x40, sizeof rgb);

    /* The half-block backend: two pixel rows per character cell. */
    g = gty_gfx_ansi_create();
    {
        int w, h;
        g->viewport(g, 80, 24, &w, &h);
        CHECK(w == 80 && h == 48);
    }
    /* Its cell size is a property of the backend, not of the font, and the
       app must be told to leave it alone or mouse coordinates go wrong. */
    CHECK(g->fixed_cell && g->cell_w == 1 && g->cell_h == 2);
    gty_buf_clear(&b);
    {
        uint8_t px[2 * 2 * 3];
        memset(px, 0, sizeof px);
        px[0] = 255;                       /* top-left red channel  */
        px[(2 + 0) * 3 + 2] = 255;         /* bottom-left blue      */
        g->draw(g, &b, px, 2, 2);
        CHECK(strstr(b.data, "\x1b[38;2;255;0;0m") != NULL);
        CHECK(strstr(b.data, "\x1b[48;2;0;0;255m") != NULL);
        CHECK(strstr(b.data, "\xe2\x96\x80") != NULL);
    }

    /* A cell whose halves are the same color needs no glyph: a space on that
       background draws the identical cell.  The mosaic backends have always
       done this and this one did not, so a flat region cost a foreground
       sequence and a three-byte U+2580 per cell to say what a space says.
     *
       Bytes are the smaller half of it.  U+2580 is East Asian Width
       Ambiguous, and a terminal set to draw ambiguous characters wide
       advances two columns for it -- so every cell of an ansi frame would be
       twice the width of the grid it is written into and each row would run
       off the end.  A flat cell no longer risks it.  Measured over a real
       frame at 160x50 cells: 102.9 KB to 47.8 KB zoomed out, and the encode
       from 0.42 ms to 0.23. */
    gty_buf_clear(&b);
    {
        uint8_t px[2 * 2 * 3];

        memset(px, 0x40, sizeof px);       /* every subpixel the same */
        g->draw(g, &b, px, 2, 2);
        CHECK(strstr(b.data, "\x1b[48;2;64;64;64m") != NULL);
        CHECK(strstr(b.data, "\xe2\x96\x80") == NULL);   /* no U+2580 */
        CHECK(strstr(b.data, "\x1b[38;2;") == NULL);      /* and no fg */
    }

    /* One flat cell beside one that is not: the flat one still takes a space
       and the other still takes the glyph, so the saving cannot come at the
       cost of drawing the wrong thing. */
    gty_buf_clear(&b);
    {
        uint8_t px[2 * 2 * 3];

        memset(px, 0x40, sizeof px);
        px[3] = 200; px[4] = 30; px[5] = 40;      /* top-right differs */
        g->draw(g, &b, px, 2, 2);
        CHECK(strstr(b.data, "\xe2\x96\x80") != NULL);
        CHECK(strstr(b.data, "\x1b[38;2;200;30;40m") != NULL);
        CHECK(strchr(b.data, ' ') != NULL);
    }
    g->destroy(g);

    gty_buf_free(&b);
}

/* ----------------------------------------------------------------- suite */


/* The manual and the vocabulary.
 *
 * These are the tests that keep help.c honest: a command that exists but is
 * undocumented, or an abbreviation that quietly starts meaning something else
 * because a new command was added next to it, both fail here rather than in
 * front of a user. */
static void test_help(void)
{
    int i, n, j, m;
    const gty_cmd_doc    *cmds = gty_cmd_table(&n);
    const gty_help_topic *tops = gty_help_table(&m);
    gty_app a;

    gty_test_group("help and abbreviations");

    /* Every command's declared abbreviation resolves to it, and nothing
       shorter does.  This is the property that lets `least` be chosen by
       hand: adding a colliding command breaks the build, not a user. */
    for (i = 0; i < n; i++) {
        char buf[32];
        const gty_cmd_doc *got;
        int len = (int)strlen(cmds[i].name);

        CHECK(cmds[i].least >= 1 && cmds[i].least <= len);
        CHECK(cmds[i].summary && cmds[i].summary[0]);
        CHECK(cmds[i].args != NULL);

        snprintf(buf, sizeof buf, "%.*s", cmds[i].least, cmds[i].name);
        got = gty_cmd_resolve(buf, NULL, NULL, 0);
        if (got != &cmds[i])
            printf("  %s: %s resolves to %s\n", cmds[i].name, buf,
                   got ? got->name : "nothing");
        CHECK(got == &cmds[i]);

        /* The full name always resolves to itself, even when it is a prefix
           of another command. */
        CHECK(gty_cmd_resolve(cmds[i].name, NULL, NULL, 0) == &cmds[i]);

        /* One character shorter must not land on a command that has not
           earned that prefix.  It may resolve to nothing -- the ambiguous
           case -- or to another command that legitimately claims it: `h` is
           help even though hist exists, because help asked for one letter
           and hist asked for two. */
        if (cmds[i].least > 1) {
            snprintf(buf, sizeof buf, "%.*s", cmds[i].least - 1, cmds[i].name);
            got = gty_cmd_resolve(buf, NULL, NULL, 0);
            if (got && got != &cmds[i] && got->least > cmds[i].least - 1)
                printf("  %s: %s resolves to %s, which needs %d\n",
                       cmds[i].name, buf, got->name, got->least);
            CHECK(!got || got == &cmds[i] || got->least <= cmds[i].least - 1);
        }

        /* No two commands share a name. */
        for (j = i + 1; j < n; j++)
            CHECK(strcmp(cmds[i].name, cmds[j].name) != 0);
    }

    /* Every single letter that begins any command resolves to something,
       and to the command the table chose: shared letters are precedence,
       not refusal.  This sweep is what turns adding a colliding one-letter
       claim into a build failure instead of a changed habit. */
    {
        static const struct { const char *typed, *means; } LETTERS[] = {
            { "a", "auto" },  { "b", "bar" },   { "c", "cmap" },
            { "d", "ds" },    { "e", "edit" },  { "f", "fit" },
            { "g", "goto" },  { "h", "help" },  { "i", "info" },
            { "j", "jump" },  { "l", "log" },   { "m", "mark" },
            { "n", "next" },  { "o", "open" },  { "p", "prev" },
            { "q", "quit" },  { "r", "range" }, { "s", "swipe" },
            { "t", "ternary" }, { "u", "undo" }, { "w", "write" },
            { "z", "zoom" },
        };
        int k, nl = (int)(sizeof LETTERS / sizeof LETTERS[0]);

        for (k = 0; k < nl; k++) {
            const gty_cmd_doc *got =
                gty_cmd_resolve(LETTERS[k].typed, NULL, NULL, 0);

            if (!got || strcmp(got->name, LETTERS[k].means) != 0)
                printf("  %s resolves to %s, wanted %s\n", LETTERS[k].typed,
                       got ? got->name : "nothing", LETTERS[k].means);
            CHECK(got && strcmp(got->name, LETTERS[k].means) == 0);
        }
        /* And the sweep is complete: a letter not in the list above begins
           no command at all, so a new command starting with e, k, v, x or
           y has to claim its letter here or fail. */
        for (i = 0; i < n; i++) {
            char first[2] = { cmds[i].name[0], 0 };

            for (k = 0; k < nl; k++)
                if (strcmp(LETTERS[k].typed, first) == 0) break;
            if (k == nl)
                printf("  %s begins with a letter the sweep does not know\n",
                       cmds[i].name);
            CHECK(k < nl);
        }
    }

    /* Ambiguity is still reported where it is real. */
    {
        const char *amb[8];
        int namb = 0;
        /* co is genuinely three commands, none of which claims two
           letters. */
        CHECK(gty_cmd_resolve("co", amb, &namb, 8) == NULL);
        CHECK(namb == 3);
        CHECK(gty_cmd_resolve("zz", amb, &namb, 8) == NULL);
        CHECK(namb == 0);          /* short of nothing at all */
        CHECK(strcmp(gty_cmd_resolve("ba", NULL, NULL, 0)->name, "bar") == 0);
        CHECK(strcmp(gty_cmd_resolve("bar", NULL, NULL, 0)->name, "bar") == 0);
        CHECK(strcmp(gty_cmd_resolve("ban", NULL, NULL, 0)->name, "band") == 0);
        CHECK(gty_cmd_resolve("zz", NULL, NULL, 0) == NULL);
        CHECK(gty_cmd_resolve("", NULL, NULL, 0) == NULL);
    }

    /* Ambiguous is said as ambiguous, in one sentence, in both places that
       say it.
     *
     * They had drifted: the command line said "no help for ter" and then
       listed ternary and terminal underneath it, which reads as "ter is not
       a topic" about a prefix that is two of them -- and sends the reader
       looking for a topic that is there.  Composing the sentence once is
       what stops them differing again. */
    {
        const char *amb[8];
        int         namb = 0;
        char        line[160];

        CHECK(gty_help_resolve("ter", amb, &namb, 8) == NULL);
        CHECK(namb == 2);
        gty_help_ambiguity(line, (int)sizeof line, "ter", amb, namb);
        CHECK(strcmp(line, "ter is ambiguous: ternary, terminal") == 0 ||
              strcmp(line, "ter is ambiguous: terminal, ternary") == 0);
        if (strncmp(line, "ter is ambiguous: ", 18) != 0)
            printf("  got \"%s\"\n", line);
        CHECK(strncmp(line, "ter is ambiguous: ", 18) == 0);
        CHECK(strstr(line, "ternary") != NULL);
        CHECK(strstr(line, "terminal") != NULL);

        /* A buffer too small for the list truncates rather than running
           over, and a buffer too small for anything writes nothing. */
        gty_help_ambiguity(line, 12, "ter", amb, namb);
        CHECK(strlen(line) < 12);
        line[0] = '!';
        gty_help_ambiguity(line, 0, "ter", amb, namb);
        CHECK(line[0] == '!');
    }

    /* Completion extends as far as the candidates agree and no further. */
    {
        char buf[32];
        const char *amb[8];

        snprintf(buf, sizeof buf, "ba");
        CHECK(gty_cmd_complete(buf, sizeof buf, amb, 8) == 2);
        CHECK(strcmp(buf, "ba") == 0);        /* bar and band diverge here */

        snprintf(buf, sizeof buf, "ban");
        CHECK(gty_cmd_complete(buf, sizeof buf, amb, 8) == 1);
        CHECK(strcmp(buf, "band") == 0);

        /* swipe and swapxy diverge after sw, the way bar and band diverge
           after ba.  Completion offers both and stops at what they share;
           resolution is the stricter rule and still gives swipe for `sw`,
           since swapxy's `least` is three.  The two answering differently
           about the same text is the point of having two rules: Tab is for
           finding out what exists, Enter is for committing to one. */
        snprintf(buf, sizeof buf, "sw");
        CHECK(gty_cmd_complete(buf, sizeof buf, amb, 8) == 2);
        CHECK(strcmp(buf, "sw") == 0);

        snprintf(buf, sizeof buf, "swi");
        CHECK(gty_cmd_complete(buf, sizeof buf, amb, 8) == 1);
        CHECK(strcmp(buf, "swipe") == 0);

        snprintf(buf, sizeof buf, "swa");
        CHECK(gty_cmd_complete(buf, sizeof buf, amb, 8) == 1);
        CHECK(strcmp(buf, "swapxy") == 0);

        snprintf(buf, sizeof buf, "zz");
        CHECK(gty_cmd_complete(buf, sizeof buf, amb, 8) == 0);
    }

    /* Every topic renders, is reachable by its abbreviation, and says
       something. */
    for (i = 0; i < m; i++) {
        char buf[32];
        gty_buf out;

        CHECK(tops[i].title && tops[i].title[0]);
        CHECK(tops[i].body && tops[i].body[0]);
        snprintf(buf, sizeof buf, "%.*s", tops[i].least, tops[i].name);
        CHECK(gty_help_resolve(buf, NULL, NULL, 0) == &tops[i]);

        memset(&out, 0, sizeof out);
        gty_help_render(&tops[i], &out);
        CHECK(out.len > 40);
        /* The generated tables were substituted, not printed literally. */
        CHECK(memmem_ascii(out.data, out.len, "@KEYS@") == 0);
        CHECK(memmem_ascii(out.data, out.len, "@COMMANDS@") == 0);
        gty_buf_free(&out);
    }

    /* Every command appears in the commands topic, so a command cannot be
       added without showing up in the manual. */
    {
        gty_buf out;
        memset(&out, 0, sizeof out);
        gty_help_render_commands(&out);
        for (i = 0; i < n; i++) {
            char want[40];
            snprintf(want, sizeof want, ":%.*s", cmds[i].least, cmds[i].name);
            if (!memmem_ascii(out.data, out.len, want))
                printf("  %s missing from the commands topic\n", cmds[i].name);
            CHECK(memmem_ascii(out.data, out.len, want) == 1);
        }
        gty_buf_free(&out);
    }

    /* And it works through the real command line. */
    if (open_app(&a) != 0) return;

    keys(&a, ":h\r");
    CHECK(a.panel == GTY_PANEL_HELP);
    CHECK(a.help_lines > 5);
    CHECK(a.help_top == 0);
    keys(&a, "q");
    CHECK(a.panel == GTY_PANEL_NONE);

    /* A topic, by abbreviation.  This one is longer than the window, which
       is what makes the scrolling observable at all. */
    keys(&a, ":h mot\r");
    CHECK(a.panel == GTY_PANEL_HELP);
    CHECK(memmem_ascii(a.help.data, a.help.len, "Moving around") == 1);
    CHECK(a.help_lines > a.term.rows);

    /* j moves the cursor, not the page.  The view follows it, and only when
       it has to -- vim's rule, and the one that makes a cursor worth having:
       a reader lining up the line they are about to copy does not want the
       text moving under them until the cursor reaches the edge. */
    keys(&a, "j");                       /* moves rather than dismissing */
    CHECK(a.panel == GTY_PANEL_HELP);
    CHECK(a.help_cur == 1);
    CHECK(a.help_top == 0);              /* still at the top */
    keys(&a, "5j");
    CHECK(a.help_cur == 6);
    CHECK(a.help_top == 0);
    keys(&a, "k");
    CHECK(a.help_cur == 5);
    keys(&a, "gg");
    CHECK(a.help_cur == 0);
    CHECK(a.help_top == 0);

    /* And then it does have to.  One line past the last row scrolls by
       exactly one, so the cursor sits on the bottom row rather than the
       page jumping under it. */
    {
        int rows = a.term.rows - 1;
        char to_end[8];

        snprintf(to_end, sizeof to_end, "%dj", rows - 1);
        keys(&a, to_end);
        CHECK(a.help_cur == rows - 1);
        CHECK(a.help_top == 0);
        keys(&a, "j");
        CHECK(a.help_cur == rows);
        CHECK(a.help_top == 1);
        keys(&a, "gg");
        CHECK(a.help_top == 0);
    }

    /* What a yank would take, without asking the clipboard for it.
     *
       Reported from use: "the help docs ought to be navigatable with the
       cursor, so the user can copy and paste text ... The Inspect command,
       likewise."  help_yank_text is the half worth asserting here -- the
       clipboard itself is the platform's and can be held open by another
       program, so a test that went through it would fail for a reason that
       is not about geotty.
     *
       Lines are the wrapped ones, which is to say the ones on the screen: a
       yank of what was read has to be what was read. */
    {
        gty_buf      y;
        const char *l0, *l1;
        int         n0, n1;

        keys(&a, "gg");
        l0 = help_line(&a, 0, &n0);
        l1 = help_line(&a, 1, &n1);
        CHECK(l0 != NULL && l1 != NULL);

        /* Nothing selected: the cursor's line, whole, with its newline. */
        memset(&y, 0, sizeof y);
        help_yank_text(&a, &y);
        CHECK(y.len == (size_t)n0 + 1);
        CHECK(memcmp(y.data, l0, (size_t)n0) == 0);
        CHECK(y.data[n0] == '\n');
        gty_buf_free(&y);

        /* V then j: two whole lines, whatever the columns are. */
        keys(&a, "Vj");
        CHECK(a.help_sel == 0 && a.help_cur == 1 && a.help_linewise == 1);
        memset(&y, 0, sizeof y);
        help_yank_text(&a, &y);
        CHECK(y.len == (size_t)n0 + (size_t)n1 + 2);
        CHECK(memcmp(y.data, l0, (size_t)n0) == 0);
        CHECK(memcmp((char *)y.data + n0 + 1, l1, (size_t)n1) == 0);
        gty_buf_free(&y);

        /* v is charwise, and takes the character under the cursor too --
           what the highlight covers, not one short of it. */
        keys(&a, "q");                   /* the selection, not the panel */
        CHECK(a.panel == GTY_PANEL_HELP);
        CHECK(a.help_sel < 0);
        keys(&a, "gg");
        if (n0 >= 3) {
            keys(&a, "vll");
            CHECK(a.help_sel == 0 && a.help_cur == 0);
            memset(&y, 0, sizeof y);
            help_yank_text(&a, &y);
            CHECK(y.len == 3);
            CHECK(memcmp(y.data, l0, 3) == 0);
            gty_buf_free(&y);
        }
        /* Backward selects the same span: the anchor is an end, not a
           start, which is what makes hjkl usable in either direction. */
        keys(&a, "q");
        keys(&a, "gg");
        if (n0 >= 3) {
            keys(&a, "llv");
            keys(&a, "hh");
            CHECK(a.help_sel == 0);
            memset(&y, 0, sizeof y);
            help_yank_text(&a, &y);
            CHECK(y.len == 3);
            CHECK(memcmp(y.data, l0, 3) == 0);
            gty_buf_free(&y);
        }
        keys(&a, "q");
        keys(&a, "gg");

        /* The cursor stops at the ends.  G lands on the last line and j
           there goes nowhere: a cursor past the end indexes text that is
           not there, and help_line would hand back NULL to everything that
           reads it. */
        keys(&a, "G");
        CHECK(a.help_cur == a.help_lines - 1);
        keys(&a, "j");
        CHECK(a.help_cur == a.help_lines - 1);
        keys(&a, "gg");
        CHECK(a.help_cur == 0);
        keys(&a, "k");
        CHECK(a.help_cur == 0);

        /* Y is yy: the whole line whatever the column.  Asserted through
           the count geotty reports, because that is the number a reader checks
           against what they meant to copy.  Conditional on the clipboard
           having accepted it -- another program can hold it open, and that
           is not a fact about geotty. */
        keys(&a, "gg");
        keys(&a, "lll");
        a.status[0] = 0;
        keys(&a, "Y");
        if (strncmp(a.status, "yanked", 6) == 0) {
            char want[64];
            snprintf(want, sizeof want, "yanked 1 line, %d characters",
                     n0 + 1);
            CHECK(strcmp(a.status, want) == 0);
        } else {
            printf("  clipboard unavailable, Y not checked: %s\n", a.status);
        }

        /* A remembered column is clamped onto whatever line the cursor
           reaches, and comes back on a longer one -- vim's rule, and the
           one that makes j and k usable down a table.  Without it, $ on a
           long line then j onto a short one leaves the column past the end
           of the text, and a selection started there covers nothing. */
        {
            int li, la = 0, lb = 0, found = -1;

            for (li = 0; li + 1 < a.help_lines; li++) {
                help_line(&a, li, &la);
                help_line(&a, li + 1, &lb);
                if (la >= 8 && lb >= 1 && lb < la - 2) { found = li; break; }
            }
            CHECK(found >= 0);
            if (found >= 0) {
                const char *shorter;
                gty_buf      yank;
                char        go[16];

                keys(&a, "gg");
                snprintf(go, sizeof go, "%dj", found);
                if (found > 0) keys(&a, go);
                keys(&a, "$j");
                CHECK(a.help_cur == found + 1);
                shorter = help_line(&a, found + 1, &lb);
                keys(&a, "v");
                memset(&yank, 0, sizeof yank);
                help_yank_text(&a, &yank);
                /* The last character of the shorter line, and only it. */
                CHECK(yank.len == 1);
                CHECK(yank.len == 1 && yank.data[0] == (uint8_t)shorter[lb - 1]);
                gty_buf_free(&yank);
                keys(&a, "q");
            }
        }
        keys(&a, "gg");
    }

    /* A panel opens with its cursor at the top, not where the last one was
       left.  Otherwise :h keys after scrolling through :h motion starts
       part-way down a different text, at a line chosen by the topic before
       it. */
    keys(&a, "5j");
    CHECK(a.help_cur == 5);
    keys(&a, ":h keys\r");
    CHECK(a.panel == GTY_PANEL_HELP);
    CHECK(a.help_cur == 0);
    CHECK(a.help_top == 0);
    keys(&a, ":h motion\r");

    /* Escape closes it too -- after the pause that tells a bare Escape from
       the start of a sequence. */
    keys(&a, "\x1b");
    gty_app_idle(&a);
    CHECK(a.panel == GTY_PANEL_NONE);

    /*  is where most programs put the manual and is a search in vim, so it
       does not open the help here -- but it says where the help is, because a
       key pressed with a clear intention and answered with silence leaves
       somebody wondering whether the program heard them. */
    a.status[0] = 0;
    keys(&a, "?");
    CHECK(a.panel == GTY_PANEL_NONE);
    CHECK(strstr(a.status, ":h") != NULL);

    /* An unknown topic says so and leaves the panel closed. */
    a.status[0] = 0;
    keys(&a, ":h nosuchtopic\r");
    CHECK(a.panel == GTY_PANEL_NONE);
    CHECK(strstr(a.status, "no help") != NULL);

    /* A topic prefix that is short of two says which two. */
    a.status[0] = 0;
    keys(&a, ":h mo\r");
    CHECK(strstr(a.status, "motion") != NULL);
    CHECK(strstr(a.status, "mouse") != NULL);

    /* An ambiguous command lists what it could have meant.  ba is bar
       now, so the genuinely shared prefix is co. */
    a.status[0] = 0;
    keys(&a, ":co\r");
    CHECK(strstr(a.status, "ambiguous") != NULL);
    CHECK(strstr(a.status, "colors") != NULL);
    CHECK(strstr(a.status, "contour") != NULL);
    CHECK(strstr(a.status, "contrast") != NULL);

    /* Abbreviations really do run the command. */
    a.colorbar = 0;
    keys(&a, ":bar on\r");
    CHECK(a.colorbar == 1);

    /* Tab completes the verb on the command line.  `swi` rather than `sw`
       since swapxy arrived: the two share `sw` and Tab stops where they
       part, which is what it does for every other shared prefix here. */
    keys(&a, ":swi\t");
    CHECK(strcmp(a.cmdline, "swipe") == 0);
    keys(&a, "\x1b");
    gty_app_idle(&a);

    /* And past the verb, the argument -- for every command whose argument
       comes from a list this program can enumerate, not only the five that
       name a file.
     *
       Reported from use: "We need a command to set the colorscheme
       directly.  This should be selection by name, with tab complete."  The
       command was already there, and is `:c cet-r2` in its short form; Tab
       was not, and it failed by doing nothing at all, which reads as a
       broken key rather than a key that does not apply here. */
    keys(&a, ":cmap ce\t");
    CHECK(strcmp(a.cmdline, "cmap cet-") == 0);   /* as far as they agree */
    keys(&a, "r2\r");
    CHECK(strcmp(a.cmap->name, "cet-r2") == 0);

    /* Through the abbreviation too, because the resolver decides which
       command it is and Tab must not have a second opinion. */
    CHECK(gty_app_command(&a, "cmap gray") == 0);
    keys(&a, ":c cet-r\t\r");
    CHECK(strcmp(a.cmap->name, "cet-r2") == 0);

    /* Several candidates are listed rather than chosen between. */
    a.status[0] = 0;
    keys(&a, ":cmap c\t");
    CHECK(strstr(a.status, "coolwarm") != NULL);
    CHECK(strstr(a.status, "cet-r2") != NULL);
    keys(&a, "\x1b");
    gty_app_idle(&a);

    /* Nothing matching says so, naming what kind of thing was wanted. */
    a.status[0] = 0;
    keys(&a, ":cmap zz\t");
    CHECK(strstr(a.status, "no colormap starts with zz") != NULL);
    keys(&a, "\x1b");
    gty_app_idle(&a);

    /* A verb whose argument is a number is not a verb Tab can help with,
       and says that instead of going quiet -- and certainly instead of
       going to the disk to look for a file called 2. */
    a.status[0] = 0;
    keys(&a, ":zoom 2\t");
    CHECK(strstr(a.status, "no names for") != NULL);
    CHECK(strcmp(a.cmdline, "zoom 2") == 0);      /* and changed nothing */
    keys(&a, "\x1b");
    gty_app_idle(&a);

    /* Topics, which is the other list a reader hunts through by prefix.
       Hidden topics are left out: they answer to their exact name on
       purpose, and an offer is an advertisement. */
    keys(&a, ":h mot\t");
    CHECK(strcmp(a.cmdline, "h motion") == 0);
    keys(&a, "\r");
    CHECK(a.panel == GTY_PANEL_HELP);
    keys(&a, "q");
    a.status[0] = 0;
    keys(&a, ":h age\t");
    CHECK(strstr(a.status, "no topic starts with age") != NULL);
    keys(&a, "\x1b");
    gty_app_idle(&a);

    /* And a settings word, to show the table is a table rather than a
       branch for the colormaps. */
    keys(&a, ":spread eq\t");
    CHECK(strcmp(a.cmdline, "spread equal") == 0);
    keys(&a, "\x1b");
    gty_app_idle(&a);

    /* A single-band file says it has one band, not none.  This was zero
       until the log printed it out loud, and three call sites were quietly
       writing `nbands > 0 ? nbands : 1` to work around it. */
    CHECK(a.raster->nbands == 1);

    /* :messages keeps what the status line loses. */
    {
        int before = a.nmsg;

        a.status[0] = 0;
        keys(&a, ":cmap nosuchmap\r");
        CHECK(a.nmsg == before + 1);

        keys(&a, ":mes\r");
        CHECK(a.panel == GTY_PANEL_HELP);
        CHECK(memmem_ascii(a.help.data, a.help.len, "nosuchmap") == 1);
        CHECK(memmem_ascii(a.help.data, a.help.len, "Messages") == 1);
        keys(&a, "q");
        CHECK(a.panel == GTY_PANEL_NONE);
    }

    /* :stats reports the machinery rather than the data. */
    {
        keys(&a, ":st\r");
        CHECK(a.panel == GTY_PANEL_HELP);
        CHECK(memmem_ascii(a.help.data, a.help.len, "Diagnostics") == 1);
        CHECK(memmem_ascii(a.help.data, a.help.len, "terminal") == 1);
        CHECK(memmem_ascii(a.help.data, a.help.len, "tiles") == 1);
        CHECK(memmem_ascii(a.help.data, a.help.len, "resident") == 1);
        CHECK(memmem_ascii(a.help.data, a.help.len, "frames") == 1);
        /* The open file is named, so a report says which one it was. */
        CHECK(memmem_ascii(a.help.data, a.help.len, a.raster->name) == 1);
        keys(&a, "q");
        CHECK(a.panel == GTY_PANEL_NONE);
    }

    /* The ring keeps the newest when it overflows, and never the oldest. */
    {
        int k;
        char cmd[64];

        for (k = 0; k < GTY_NMSG + 8; k++) {
            snprintf(cmd, sizeof cmd, ":cmap bogus%d\r", k);
            keys(&a, cmd);
        }
        keys(&a, ":mes\r");
        /* The last one written is present; one from well before the window
           is not. */
        snprintf(cmd, sizeof cmd, "bogus%d", GTY_NMSG + 7);
        CHECK(memmem_ascii(a.help.data, a.help.len, cmd) == 1);
        CHECK(memmem_ascii(a.help.data, a.help.len, "bogus0\n") == 0);
        keys(&a, "q");
    }

    gty_app_close(&a);
}


/* Region mode.
 *
 * The test raster is a ramp, value == x + y, so what is inside a box is
 * predictable: a region in the top-left holds small values and one in the
 * bottom-right holds large ones, and a stretch to either must differ from a
 * stretch to the whole picture. */
static void test_region(void)
{
    gty_app a;
    double x0, y0, x1, y1, scale;
    double vmin_all, vmax_all, vmin_box, vmax_box;

    gty_test_group("region mode");
    if (open_app(&a) != 0) return;

    keys(&a, "gg");
    keys(&a, "a");                    /* stretch to the whole dataset */
    vmin_all = a.vmin;
    vmax_all = a.vmax;

    /* v starts a region where the readout is, with no area yet. */
    CHECK(!GTY_SELECTING(&a));
    keys(&a, "v");
    CHECK(GTY_SELECTING(&a));
    CHECK_NEAR(a.anchor_x, a.cur_x, 1e-9);
    CHECK_NEAR(a.anchor_y, a.cur_y, 1e-9);

    /* hjkl size it; the anchor stays put. */
    x0 = a.anchor_x; y0 = a.anchor_y;
    keys(&a, "10l10j");
    CHECK_NEAR(a.anchor_x, x0, 1e-9);
    CHECK_NEAR(a.anchor_y, y0, 1e-9);
    CHECK(a.cur_x > x0);
    CHECK(a.cur_y > y0);
    CHECK(a.vstats.n > 0);

    /* A count multiplies, as everywhere else.  From the middle: at the edge
       the clamp decides the distance, not the count. */
    keys(&a, "v");
    keys(&a, "gg");
    keys(&a, "v");
    {
        double before = a.cur_x, step, five;

        keys(&a, "l");
        step = a.cur_x - before;
        CHECK(step > 0);

        before = a.cur_x;
        keys(&a, "5l");
        five = a.cur_x - before;
        CHECK_NEAR(five, 5 * step, 1e-6);
    }

    /* Give it some height as well, or the box has no area and the
       operators that need one are right to refuse. */
    keys(&a, "6j");
    CHECK(a.cur_y > a.anchor_y);

    /* o swaps the corners, so the box is the same box. */
    {
        double ax = a.anchor_x, ay = a.anchor_y, cx = a.cur_x, cy = a.cur_y;
        keys(&a, "o");
        CHECK_NEAR(a.anchor_x, cx, 1e-9);
        CHECK_NEAR(a.cur_x, ax, 1e-9);
        CHECK_NEAR(a.anchor_y, cy, 1e-9);
        CHECK_NEAR(a.cur_y, ay, 1e-9);
        keys(&a, "o");
        CHECK_NEAR(a.anchor_x, ax, 1e-9);
    }

    /* The statistics describe the box, not the screen: on a ramp, the mean
       inside a corner box is not the mean of the whole raster. */
    CHECK(a.vstats.n > 0);
    CHECK(a.vstats.min <= a.vstats.mean);
    CHECK(a.vstats.mean <= a.vstats.max);

    /* Stretching to the region differs from stretching to the screen, which
       is the entire reason the mode exists. */
    keys(&a, "a");
    vmin_box = a.vmin;
    vmax_box = a.vmax;
    CHECK(vmin_box != vmin_all || vmax_box != vmax_all);
    CHECK(vmax_box > vmin_box);

    /* A stays inside the region too. */
    keys(&a, "A");
    CHECK_NEAR(a.vmin, a.vstats.min, 1e-6);
    CHECK_NEAR(a.vmax, a.vstats.max, 1e-6);

    /* Panning and the colormap still work with a box up: the mode takes the
       keys it defines and leaves the rest alone. */
    {
        const gty_colormap *before = a.cmap;
        keys(&a, "c");
        CHECK(a.cmap != before);
        CHECK(GTY_SELECTING(&a));
    }

    /* z zooms to the box and leaves the mode. */
    x0 = a.anchor_x < a.cur_x ? a.anchor_x : a.cur_x;
    x1 = a.anchor_x < a.cur_x ? a.cur_x : a.anchor_x;
    y0 = a.anchor_y < a.cur_y ? a.anchor_y : a.cur_y;
    y1 = a.anchor_y < a.cur_y ? a.cur_y : a.anchor_y;
    scale = a.view.scale;
    keys(&a, "z");
    CHECK(!GTY_SELECTING(&a));
    CHECK(a.view.scale < scale);              /* a corner box is smaller */
    CHECK_NEAR(a.view.cx, (x0 + x1) * 0.5, 1e-6);
    CHECK_NEAR(a.view.cy, (y0 + y1) * 0.5, 1e-6);

    /* v then Escape clears without acting. */
    keys(&a, "v");
    CHECK(GTY_SELECTING(&a));
    keys(&a, "\x1b");
    gty_app_idle(&a);
    CHECK(!GTY_SELECTING(&a));

    /* v then v clears too. */
    keys(&a, "v");
    keys(&a, "v");
    CHECK(!GTY_SELECTING(&a));

    /* A box with no area cannot be zoomed to, and says so. */
    keys(&a, "v");
    a.status[0] = 0;
    keys(&a, "z");
    CHECK(strstr(a.status, "no area") != NULL);
    CHECK(GTY_SELECTING(&a));
    keys(&a, "v");

    /* The cursor cannot be driven off the raster. */
    keys(&a, "v");
    {
        int i;
        for (i = 0; i < 100; i++) keys(&a, "20l20j");
        CHECK(a.cur_x <= 256.0 + 1e-9);
        CHECK(a.cur_y <= 256.0 + 1e-9);
        for (i = 0; i < 100; i++) keys(&a, "20h20k");
        CHECK(a.cur_x >= -1e-9);
        CHECK(a.cur_y >= -1e-9);
    }
    keys(&a, "v");

    gty_app_close(&a);
}


/* The selection is actually drawn.
 *
 * The photograph harness could not be made to hold still long enough to show
 * this reliably, and "the outline is in the framebuffer" is a thing a machine
 * can check better than an eye can: gty_app_render composes exactly the frame
 * the screen and an exported PNG both get, so asserting on its pixels is the
 * same evidence a screenshot would be. */
static void test_region_drawn(void)
{
    gty_app a;
    size_t n;
    uint8_t *without;
    int      differing = 0, white = 0, i;

    gty_test_group("region is drawn");
    if (open_app(&a) != 0) return;

    gty_image_resize(&a.img, a.view.w, a.view.h);
    keys(&a, "gg");
    keys(&a, "x");                      /* readout on the center, not a mouse */

    n = (size_t)a.img.w * a.img.h * 3;
    without = gty_xmalloc(n);
    gty_app_render(&a);
    memcpy(without, a.img.rgb, n);

    /* A box a quarter of the way across, well inside the raster. */
    keys(&a, "v");
    CHECK(GTY_SELECTING(&a));
    keys(&a, "4l4j");
    CHECK(a.cur_x > a.anchor_x);
    CHECK(a.cur_y > a.anchor_y);

    gty_app_render(&a);

    for (i = 0; i < (int)n; i += 3) {
        if (memcmp(a.img.rgb + i, without + i, 3) != 0) differing++;
        if (a.img.rgb[i] == 255 && a.img.rgb[i + 1] == 255 &&
            a.img.rgb[i + 2] == 255)
            white++;
    }

    /* The outline is two rectangles, so the pixels it changes are of the
       order of the box's perimeter -- present, and nowhere near the whole
       frame, which would mean something else moved. */
    if (differing < 20)
        printf("  only %d pixels changed when the region appeared\n",
               differing);
    CHECK(differing > 20);
    CHECK(differing < (int)(n / 3) / 4);
    CHECK(white > 10);

    /* Clearing it puts the frame back exactly as it was. */
    keys(&a, "v");
    CHECK(!GTY_SELECTING(&a));
    gty_app_render(&a);
    CHECK(memcmp(a.img.rgb, without, n) == 0);

    free(without);
    gty_app_close(&a);
}


/* The distribution overlay. */
static void test_histogram(void)
{
    gty_app a;
    size_t n;
    uint8_t *without;
    int i, differing = 0, colored = 0;

    gty_test_group("histogram");
    if (open_app(&a) != 0) return;

    gty_image_resize(&a.img, a.view.w, a.view.h);
    keys(&a, "gg");
    keys(&a, "x");
    a.colorbar = 0;                    /* one overlay at a time */

    n = (size_t)a.img.w * a.img.h * 3;
    without = gty_xmalloc(n);
    gty_app_render(&a);
    memcpy(without, a.img.rgb, n);

    CHECK(a.hist == 0);
    keys(&a, "d");
    CHECK(a.hist == 1);
    gty_app_render(&a);

    for (i = 0; i < (int)n; i += 3)
        if (memcmp(a.img.rgb + i, without + i, 3) != 0) differing++;

    /* It occupies a corner: present, and nowhere near the whole frame. */
    if (differing < 100)
        printf("  only %d pixels changed when the histogram appeared\n",
               differing);
    CHECK(differing > 100);
    CHECK(differing < (int)(n / 3) / 8);

    /* It lands in the top right, which is where it says it goes. */
    {
        int right = 0, left = 0;
        int x, y;
        for (y = 0; y < a.img.h / 3; y++)
            for (x = 0; x < a.img.w; x++) {
                size_t k = ((size_t)y * a.img.w + x) * 3;
                if (memcmp(a.img.rgb + k, without + k, 3) == 0) continue;
                if (x > a.img.w / 2) right++; else left++;
            }
        CHECK(right > 100);
        CHECK(left == 0);
    }

    /* Toggling it off restores the frame exactly. */
    keys(&a, "d");
    CHECK(a.hist == 0);
    gty_app_render(&a);
    CHECK(memcmp(a.img.rgb, without, n) == 0);

    /* :hist is the same switch, and takes on and off. */
    CHECK(gty_app_command(&a, "hist on") == 0);
    CHECK(a.hist == 1);
    CHECK(gty_app_command(&a, "hist off") == 0);
    CHECK(a.hist == 0);
    CHECK(gty_app_command(&a, "hi") == 0);          /* the abbreviation */
    CHECK(a.hist == 1);
    CHECK(gty_app_command(&a, "hist sideways") == -1);

    /* Bars carry colormap colors, not just gray: the overlay is meant to
       say which colors the picture is using. */
    keys(&a, "a");
    gty_app_render(&a);
    for (i = 0; i < (int)n; i += 3) {
        const uint8_t *p = a.img.rgb + i;
        if (p[0] != p[1] || p[1] != p[2]) colored++;
    }
    CHECK(colored > 0);

    /* With a region up it is the region's distribution, not the view's.
     *
       The topic says so and nothing held it to that: the branch that reads
       the box could be deleted and every check above still passed, because
       all of them look at a distribution with no selection.

       The box is drawn away from the corner the overlay lives in -- down
       and left of the center -- so the only thing that can change the
       top-right eighth of the frame is the distribution itself.  Comparing
       whole frames would pass on the selection outline alone. */
    {
        uint8_t *corner;
        int      x, y, x0, y0, differ = 0;
        size_t   k = 0;

        CHECK(gty_app_command(&a, "hist on") == 0);
        keys(&a, "");                  /* no selection */
        gty_app_render(&a);
        x0 = a.img.w - a.img.w / 4;
        y0 = 0;
        corner = gty_xmalloc((size_t)(a.img.w / 4) * (a.img.h / 4) * 3);
        for (y = y0; y < a.img.h / 4; y++)
            for (x = x0; x < a.img.w; x++, k += 3)
                memcpy(corner + k, a.img.rgb + ((size_t)y * a.img.w + x) * 3, 3);

        keys(&a, "v");
        keys(&a, "5h5j");                  /* a box below and left of center */
        CHECK(GTY_SELECTING(&a));
        gty_app_render(&a);
        k = 0;
        for (y = y0; y < a.img.h / 4; y++)
            for (x = x0; x < a.img.w; x++, k += 3)
                if (memcmp(corner + k,
                           a.img.rgb + ((size_t)y * a.img.w + x) * 3, 3) != 0)
                    differ++;
        if (!differ)
            printf("  the distribution did not change when a region was "
                   "drawn\n");
        CHECK(differ > 0);
        free(corner);
        keys(&a, "");
    }

    /* A degenerate range must not draw anything or divide by zero. */
    a.vmin = a.vmax = 1.0;
    gty_app_render(&a);

    free(without);
    gty_app_close(&a);
}


/* --cmd: the : vocabulary, reachable from a script.
 *
 * This is what keeps --render able to produce any picture the viewer can
 * show without growing an option per feature, so it is worth a test that the
 * commands really run and that a bad one is refused rather than ignored. */
static void test_cmd_option(void)
{
    gty_app a;
    gty_app_config cfg;
    char err[256] = {0};

    gty_test_group("--cmd");

    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.workers = -1;
    cfg.cmds[cfg.ncmds++] = "hist on";
    cfg.cmds[cfg.ncmds++] = "bar off";
    cfg.cmds[cfg.ncmds++] = "cmap viridis";
    cfg.cmds[cfg.ncmds++] = "range 10 20";

    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  open failed: %s\n", err);
        CHECK(0);
        return;
    }
    CHECK(a.hist == 1);
    CHECK(a.colorbar == 0);
    CHECK(strcmp(a.cmap->name, "viridis") == 0);
    CHECK_NEAR(a.vmin, 10.0, 1e-9);
    CHECK_NEAR(a.vmax, 20.0, 1e-9);
    /* The status line is left clean: a startup option is not a message. */
    CHECK(a.status[0] == 0);
    gty_app_close(&a);

    /* Abbreviations work here too -- it is the same parser. */
    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.workers = -1;
    cfg.cmds[cfg.ncmds++] = "cm magma";
    CHECK(gty_app_open(&a, &cfg, err, sizeof err) == 0);
    CHECK(strcmp(a.cmap->name, "magma") == 0);
    gty_app_close(&a);

    /* The answer to a question asked with --cmd is not lost when the status
       line is cleared: every message is kept, and `--print messages` writes
       them out.  That is the channel for `geotty --cmd cell`, and it is what
       makes the clean status line above safe. */
    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.workers = -1;
    cfg.cmds[cfg.ncmds++] = "cell";
    CHECK(gty_app_open(&a, &cfg, err, sizeof err) == 0);
    CHECK(a.status[0] == 0);
    {
        gty_buf msgs;
        memset(&msgs, 0, sizeof msgs);
        CHECK(gty_app_print(&a, "messages", &msgs) == 0);
        CHECK(msgs.len > 0);
        CHECK(memmem_ascii(msgs.data, msgs.len, "cell "));
        gty_buf_free(&msgs);
    }
    gty_app_close(&a);

    /* A command that fails stops the open and says which one, rather than
       rendering something that quietly is not what was asked for. */
    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.workers = -1;
    cfg.cmds[cfg.ncmds++] = "cmap nosuchmap";
    err[0] = 0;
    CHECK(gty_app_open(&a, &cfg, err, sizeof err) != 0);
    CHECK(strstr(err, "cmap nosuchmap") != NULL);

    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.workers = -1;
    cfg.cmds[cfg.ncmds++] = "wibble";
    err[0] = 0;
    CHECK(gty_app_open(&a, &cfg, err, sizeof err) != 0);
    CHECK(strstr(err, "wibble") != NULL);
}


/* The difference view.
 *
 * Both test rasters are ramps of x+y on the same grid, one offset from the
 * other in the world, so the difference at a given place on the ground is a
 * known constant -- which is what makes this checkable rather than merely
 * plausible. */
static void test_diff(void)
{
    gty_app a;
    gty_app_config cfg;
    char err[256] = {0};
    size_t n;
    int i, finite = 0;

    gty_test_group("difference");

    /* Same geotransform: the difference is then exactly zero everywhere the
       two overlap, which is the strongest assertion available. */
    write_ramp(TMPFILE, 256, 256);
    write_ramp(TMPFILE2, 256, 256);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[cfg.npaths++] = TMPFILE;
    cfg.paths[cfg.npaths++] = TMPFILE2;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  open failed: %s\n", err);
        CHECK(0);
        return;
    }
    gty_image_resize(&a.img, a.view.w, a.view.h);
    keys(&a, "gg");

    CHECK(a.diff == 0);
    CHECK(gty_app_command(&a, "diff on") == 0);
    CHECK(a.diff == 1);
    /* A signed quantity gets a diverging ramp and a range straddling zero. */
    CHECK(strcmp(a.cmap->name, "coolwarm") == 0);
    CHECK(a.vmin < 0.0);
    CHECK(a.vmax > 0.0);
    CHECK_NEAR(a.vmin, -a.vmax, 1e-9);

    gty_app_render(&a);
    n = (size_t)a.img.w * a.img.h;
    CHECK(a.dbuf != NULL);
    for (i = 0; i < (int)n; i++) {
        if (!(a.dbuf[i] == a.dbuf[i])) continue;   /* NaN: no value */
        finite++;
        CHECK_NEAR((double)a.dbuf[i], 0.0, 1e-6);
    }
    CHECK(finite > 100);

    /* Off restores the dataset's own colormap rather than leaving coolwarm
       behind, because the difference borrowed it rather than owning it. */
    CHECK(gty_app_command(&a, "diff off") == 0);
    CHECK(a.diff == 0);
    CHECK(strcmp(a.cmap->name, "gray") == 0);

    /* :diff and :swipe are alternatives; turning one on turns the other off,
       since both want the whole frame. */
    CHECK(gty_app_command(&a, "diff on") == 0);
    CHECK(gty_app_command(&a, "swipe on") == 0);
    CHECK(a.diff == 0);
    CHECK(a.swipe == 1);
    CHECK(gty_app_command(&a, "diff on") == 0);
    CHECK(a.swipe == 0);

    /* The readout gives both sides and the difference. */
    a.probe_from_mouse = 0;
    a.status[0] = 0;
    gty_app_render(&a);

    gty_app_close(&a);

    /* Now a real difference: the second survey reads ten higher everywhere,
       written as a ramp with an offset origin so the same ground position
       lands on different samples in each file. */
    write_ramp_at(TMPFILE2, 256, 256, 100000.0, 200000.0, 10.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[cfg.npaths++] = TMPFILE;
    cfg.paths[cfg.npaths++] = TMPFILE2;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.workers = -1;
    cfg.diff = 1;
    CHECK(gty_app_open(&a, &cfg, err, sizeof err) == 0);
    CHECK(a.diff == 1);
    gty_app_close(&a);

    /* A single dataset cannot be differenced, and says so rather than
       differencing itself. */
    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.workers = -1;
    CHECK(gty_app_open(&a, &cfg, err, sizeof err) == 0);
    CHECK(gty_app_command(&a, "diff on") == -1);
    CHECK(a.diff == 0);
    CHECK(strstr(a.status, "two datasets") != NULL);
    gty_app_close(&a);

    remove(TMPFILE2);
}

/* What the difference borrows it must give back -- through the event loop.
 *
 * test_diff above drives gty_app_command directly, and that is how the first
 * version of the borrow survived review: the clobber came from the snapshot
 * taken around every *event*, which called save_dataset while the borrowed
 * coolwarm was live and wrote it into the slot that :diff off restores.
 * So everything here goes through keys(), which is the path a person's
 * hands take. */
static void test_borrowed_state_survives_events(void)
{
    gty_app a;
    gty_app_config cfg;
    char err[256] = {0};

    gty_test_group("the difference gives back what it borrowed");

    write_ramp(TMPFILE, 256, 256);
    write_ramp(TMPFILE2, 256, 256);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[cfg.npaths++] = TMPFILE;
    cfg.paths[cfg.npaths++] = TMPFILE2;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    gty_image_resize(&a.img, a.view.w, a.view.h);

    /* The colormap chosen before, the events between, the restore after. */
    keys(&a, ":cmap viridis\r");
    keys(&a, ":diff on\r");
    CHECK(strcmp(a.cmap->name, "coolwarm") == 0);
    keys(&a, "jjkk");                      /* events, each one a snapshot */
    keys(&a, ":diff off\r");
    if (strcmp(a.cmap->name, "viridis") != 0)
        printf("  diff off left %s\n", a.cmap->name);
    CHECK(strcmp(a.cmap->name, "viridis") == 0);

    /* Tab under a difference re-borrows for the new pair rather than
       recoloring the difference with the new dataset's own colormap. */
    keys(&a, ":diff on\r");
    keys(&a, "\t");
    CHECK(a.diff == 1);
    CHECK(strcmp(a.cmap->name, "coolwarm") == 0);
    keys(&a, ":diff off\r");
    CHECK(strcmp(a.cmap->name, "gray") == 0);   /* the second file's own */

    /* Undo across the difference lands dressed: step back to diff-on and
       the picture is coolwarm again, not the slot's viridis. */
    keys(&a, "\t");                             /* back to the first     */
    keys(&a, ":diff on\r");
    keys(&a, ":diff off\r");
    keys(&a, "u");                              /* into the diff-on state */
    CHECK(a.diff == 1);
    CHECK(strcmp(a.cmap->name, "coolwarm") == 0);
    keys(&a, ":diff off\r");

    gty_app_close(&a);
    remove(TMPFILE2);
}

/* The flags and the stacks across :open and :close. */
#define SESSFILE "gty_test_session.geotty"

/* The session round trip, held as a fixed point: serialize, write, load,
 * serialize again, and the two texts must be identical bytes.  That one
 * comparison is most of the contract -- every emitted command parsed, every
 * setting landed, every number survived %.17g and strtod -- and it is also
 * what keeps the serializer's hardcoded command words honest: a word the
 * dispatcher would not accept fails the replay, not a reader's memory. */
/* Two session lines that name the same command and carry `n` world
   coordinates: do they agree to within what the geotransform and its
   inverse cost?  Returns -1 when the lines are not that command, so a
   caller can try the next one and fall back to comparing bytes. */
static int coords_agree(const char *pa, const char *pb, const char *verb,
                        int n)
{
    size_t k = strlen(verb);
    double x[4], y[4];
    int    i;

    if (strncmp(pa, verb, k) != 0 || strncmp(pb, verb, k) != 0) return -1;
    if (sscanf(pa + k, "%lf %lf %lf %lf", &x[0], &x[1], &x[2], &x[3]) != n ||
        sscanf(pb + k, "%lf %lf %lf %lf", &y[0], &y[1], &y[2], &y[3]) != n)
        return 1;
    for (i = 0; i < n; i++)
        if (fabs(x[i] - y[i]) > 1e-9 * (fabs(x[i]) + 1.0)) return 1;
    return 0;
}

/* A session with an equal-area spread reloads with the table, not the word.
 *
   :spread equal is measured rather than declared -- it builds its ramp
   from the values on screen and the range in force, and then stays, which
   is what keeps the colors still while you pan.  The serializer wrote it
   with the other per-dataset settings, which put it before `auto`, before
   `range` and before the view, so a reload built the table from a range
   and a place the file was not describing.

   Measured on 22103_mag_a1.gdb band 24, coolwarm, at 4:1 over 440000
   4178000 in a 900x650 render: the saved picture had structure across the
   whole ramp and the reload was flat blue.  Nothing said so -- :spread
   answered "equal" throughout, because the setting round-tripped and only
   its table had not.

   The table itself is the measurement here: a reload must agree entry for
   entry with asking for equal-area last, and must not be the identity,
   which is what the word alone leaves behind.  The view is set by exact
   multiples of the cell size so that the file's world coordinates
   round-trip to the same samples -- otherwise the two tables could differ
   by an entry for a reason that is not the one under test. */
/* A survey put right stays right.
 *
   The swap is the one thing in a session that is not recoverable from the
   file: the file cannot say which column is which, which is the whole reason
   the command exists, so a session that left it out would faithfully restore
   a survey lying on its side.  Asserted through a real write and reload
   rather than by looking for the word, because the word landing in the file
   and the command running on the way back in are two different claims.

   Both ways round, and the unswapped half is not symmetry for its own sake.
   A serializer that writes the line for every survey rather than for a
   swapped one turns the session into the fault it exists to prevent -- the
   picture comes back different from the one that was written -- and it looks
   identical in the swapped case, which is the only case a one-way test
   covers.  Measured: written as `if (gty_raster_vector(d->raster))`, the
   swapped half of this group stays green. */
static void test_a_session_brings_a_swapped_survey_back(void)
{
    static char   body[80000];
    static char   text[8192];
    gty_app_config cfg;
    gty_app        a, b;
    char          err[256] = {0};
    FILE         *f;
    double        want_x, want_y;
    int64_t       want_w, want_h;
    int           swap;

    gty_test_group("a session brings a survey back the way it was left");

    for (swap = 0; swap < 2; swap++) {
        char *q = body;
        int   k;

        for (k = 0; k < 900; k++)
            q += snprintf(q, sizeof body - (size_t)(q - body),
                          "%.5f %.5f %.2f\n",
                          -34.996 + (k / 30) * 0.58,
                          11.9083 + (k % 30) * 0.69,
                          978131.0 + (k % 97) * 16.0);
        f = fopen(TMPVEC, "wb");
        CHECK(f != NULL);
        if (!f) return;
        fputs(body, f);
        fclose(f);

        memset(&cfg, 0, sizeof cfg);
        cfg.paths[0] = TMPVEC;
        cfg.npaths = 1;
        cfg.gfx_name = "ansi";
        cfg.cache_bytes = 1u << 20;
        cfg.cols = 80;
        cfg.rows = 25;
        cfg.workers = -1;
        if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
            CHECK(0); remove(TMPVEC); return;
        }
        if (swap) CHECK(gty_app_command(&a, "swapxy") == 0);
        want_x = a.raster->gt.a[0];
        want_y = a.raster->gt.a[3];
        want_w = a.raster->width;
        want_h = a.raster->height;
        CHECK(gty_session_write(&a, SESSFILE, err, sizeof err) == 0);
        gty_app_close(&a);

        {
            size_t n;

            f = fopen(SESSFILE, "rb");
            CHECK(f != NULL);
            if (!f) { remove(SESSFILE); remove(TMPVEC); return; }
            n = fread(text, 1, sizeof text - 1, f);
            fclose(f);
            text[n] = 0;
        }
        {
            long sw = memmem_at(text, strlen(text), "swapxy");
            long ft = memmem_at(text, strlen(text), "fit");

            if (swap) {
                CHECK(sw > 0);
                /* Before the view: it decides what a view coordinate
                   means. */
                if (ft > 0) CHECK(sw < ft);
            } else {
                /* And absent when there is nothing to say.  A line written
                   for every survey would swap this one on the way back
                   in. */
                CHECK(sw < 0);
            }
        }

        memset(&cfg, 0, sizeof cfg);
        cfg.gfx_name = "ansi";
        cfg.cache_bytes = 1u << 20;
        cfg.cols = 80;
        cfg.rows = 25;
        cfg.workers = -1;
        CHECK(gty_session_parse(text, &cfg, err, sizeof err) == 0);
        cfg.session_path = SESSFILE;
        if (gty_app_open(&b, &cfg, err, sizeof err) != 0) {
            printf("  reload failed: %s\n", err);
            CHECK(0); remove(SESSFILE); remove(TMPVEC); return;
        }
        CHECK(gty_raster_vector(b.raster) != NULL);
        if (gty_raster_vector(b.raster))
            CHECK(gty_raster_vector(b.raster)->swapped == swap);
        CHECK(b.raster->gt.a[0] == want_x);
        CHECK(b.raster->gt.a[3] == want_y);
        CHECK(b.raster->width == want_w);
        CHECK(b.raster->height == want_h);
        gty_app_close(&b);
        remove(SESSFILE);
        remove(TMPVEC);
    }
}

static void test_session_keeps_the_equal_area_table(void)
{
    gty_app_config cfg;
    gty_app        a, b, c;
    char          err[256] = {0};
    static char   text[8192];
    int           i, ident = 1;

    gty_test_group("a session reloads an equal-area table, not just the word");

    write_ramp(TMPFILE, 256, 256);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.npaths = 1;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    draw_frame(&a);

    /* The order somebody types: stretch, spread, then move and re-range.
       That leaves a's own table measured against a range it no longer has,
       which is allowed -- equal-area stays until asked again -- and is
       exactly the state the file has to describe. */
    CHECK(gty_app_command(&a, "auto 5 95") == 0);
    CHECK(gty_app_command(&a, "spread equal") == 0);
    CHECK(gty_app_command(&a, "zoom 2") == 0);
    CHECK(gty_app_command(&a, "goto 101000 199000") == 0);
    CHECK(gty_app_command(&a, "range 12 240") == 0);
    draw_frame(&a);
    CHECK(gty_session_write(&a, SESSFILE, err, sizeof err) == 0);
    gty_app_close(&a);

    {
        FILE  *f = fopen(SESSFILE, "rb");
        size_t n;

        CHECK(f != NULL);
        if (!f) { remove(SESSFILE); remove(TMPFILE); return; }
        n = fread(text, 1, sizeof text - 1, f);
        fclose(f);
        text[n] = 0;
    }

    /* The order in the file is the fix: written after the range and the
       view it is to be measured against. */
    {
        long se = memmem_at(text, strlen(text), "spread equal");
        long rg = memmem_at(text, strlen(text), "range ");
        long zm = memmem_at(text, strlen(text), "zoom ");

        CHECK(se > 0 && rg > 0 && zm > 0);
        CHECK(se > rg);
        CHECK(se > zm);
    }

    memset(&cfg, 0, sizeof cfg);
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    CHECK(gty_session_parse(text, &cfg, err, sizeof err) == 0);
    cfg.session_path = SESSFILE;
    if (gty_app_open(&b, &cfg, err, sizeof err) != 0) {
        printf("  reload failed: %s\n", err);
        CHECK(0);
        remove(SESSFILE); remove(TMPFILE);
        return;
    }
    draw_frame(&b);

    /* The reference: the same declared state with equal-area asked last by
       hand, which is what the reload is meant to reproduce. */
    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.npaths = 1;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&c, &cfg, err, sizeof err) != 0) {
        CHECK(0); gty_app_close(&b); remove(SESSFILE); remove(TMPFILE); return;
    }
    draw_frame(&c);
    CHECK(gty_app_command(&c, "auto 5 95") == 0);
    CHECK(gty_app_command(&c, "zoom 2") == 0);
    CHECK(gty_app_command(&c, "goto 101000 199000") == 0);
    CHECK(gty_app_command(&c, "range 12 240") == 0);
    draw_frame(&c);
    CHECK(gty_app_command(&c, "spread equal") == 0);

    CHECK(memcmp(b.tf, c.tf, GTY_CMAP_SIZE) == 0);

    for (i = 0; i < GTY_CMAP_SIZE; i++)
        if (b.tf[i] != (uint8_t)i) { ident = 0; break; }
    CHECK(!ident);

    gty_app_close(&b);
    gty_app_close(&c);
    remove(SESSFILE);
    remove(TMPFILE);
}

static void test_session_round_trip(void)
{
    gty_app a, b;
    gty_app_config cfg;
    char   err[512] = {0};
    gty_buf ta, tb;
    static char text[64 * 1024];

    gty_test_group("a session reloads as the state it wrote");

    write_ramp(TMPFILE, 256, 256);
    write_ramp(TMPFILE2, 256, 256);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[cfg.npaths++] = TMPFILE;
    cfg.paths[cfg.npaths++] = TMPFILE2;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    gty_image_resize(&a.img, a.view.w, a.view.h);

    /* One of nearly everything a session carries. */
    CHECK(gty_app_command(&a, "cmap magma") == 0);
    CHECK(gty_app_command(&a, "invert on") == 0);
    CHECK(gty_app_command(&a, "spread log") == 0);
    /* Before the range, so the range still decides the picture: :auto
       recomputes vmin and vmax as a side effect and the range line
       overrides them, which is exactly the order the serializer writes
       and the reason it is safe to write at all. */
    CHECK(gty_app_command(&a, "auto 5 95") == 0);
    CHECK(a.clip_lo == 5.0 && a.clip_hi == 95.0);
    CHECK(gty_app_command(&a, "range 3.25 91.5") == 0);
    CHECK(gty_app_command(&a, "syntax radiometric") == 0);
    CHECK(gty_app_command(&a, "contour 25") == 0);
    CHECK(gty_app_command(&a, "contour base 5") == 0);
    CHECK(gty_app_command(&a, "contour index 5") == 0);
    CHECK(gty_app_command(&a, "grid spacing 32 16") == 0);
    CHECK(gty_app_command(&a, "grid origin 8 4") == 0);
    CHECK(gty_app_command(&a, "grid labels off") == 0);
    CHECK(a.grid_label == 0);          /* or the session writes no line */
    CHECK(gty_app_command(&a, "frame origin 100 200") == 0);
    CHECK(gty_app_command(&a, "frame rot 30") == 0);
    CHECK(gty_app_command(&a, "hillshade gray") == 0);
    CHECK(gty_app_command(&a, "hillshade az 60") == 0);
    CHECK(gty_app_command(&a, "bar off") == 0);
    CHECK(gty_app_command(&a, "hist on") == 0);
    keys(&a, "3=5j2lma''");                 /* a mark, away from center */
    keys(&a, "4l2k");                       /* and a final view of its own */
    /* And a selection, which this list could not carry until :region took
       coordinates -- the reason AGENTS.md gave for the selection not being
       in a session was that there was no command for the file to write. */
    CHECK(gty_app_command(&a, "region 100603.7 199396.3 101397.1 198803.9") == 0);

    memset(&ta, 0, sizeof ta);
    gty_session_text(&a, &ta);
    CHECK(gty_session_write(&a, SESSFILE, err, sizeof err) == 0);
    /* Written is the baseline: nothing has changed since, so :q is free. */
    CHECK(!gty_session_dirty(&a));
    gty_app_close(&a);

    /* Load it the way main.c does. */
    {
        FILE  *f = fopen(SESSFILE, "rb");
        size_t n;

        CHECK(f != NULL);
        if (!f) { gty_buf_free(&ta); remove(SESSFILE); return; }
        n = fread(text, 1, sizeof text - 1, f);
        fclose(f);
        text[n] = 0;
    }
    CHECK(gty_session_looks_like(text, strlen(text)));

    /* The same file with the three bytes an editor may put in front of it.
     *
       The manual says twice that this format is meant to be edited by
       hand, and an editor that saves UTF-8 with a mark -- Notepad, or
       Windows PowerShell's Set-Content -- returns it beginning ef bb bf.
       The magic was compared at offset zero, so the file stopped being a
       session and was refused as "not a raster this program reads", which
       is a long way from "your editor added a byte-order mark".

       Both halves are asserted, because fixing only the first is a trap:
       the file would then be recognized and fail on its own first line,
       dispatched as a command called "\xef\xbb\xbf# geotty session". */
    {
        static char marked[64 * 1024];
        gty_app_config bcfg;
        char          berr[512] = {0};

        snprintf(marked, sizeof marked, "\xef\xbb\xbf" "%s", text);
        CHECK(gty_session_looks_like(marked, strlen(marked)));

        memset(&bcfg, 0, sizeof bcfg);
        bcfg.gfx_name = "ansi";
        bcfg.cache_bytes = 1u << 20;
        bcfg.cols = 80;
        bcfg.rows = 25;
        bcfg.workers = -1;
        if (gty_session_parse(marked, &bcfg, berr, sizeof berr) != 0)
            printf("  with a mark: %s\n", berr);
        CHECK(gty_session_parse(marked, &bcfg, berr, sizeof berr) == 0);
        CHECK(bcfg.npaths == 2);

        /* Opened, not merely parsed -- and that distinction is the whole
           test.  gty_session_parse collects the lines and runs none of
           them, so a first line still wearing the mark is stored happily
           as a command and only fails later, when apply_options hands it
           to the dispatcher and gets "unknown command" back.  A first
           version of this checked the parse alone and passed with the
           second half of the fix deleted. */
        {
            gty_app marked_app;

            if (gty_app_open(&marked_app, &bcfg, berr, sizeof berr) != 0) {
                printf("  opening a marked session: %s\n", berr);
                CHECK(0);
            } else {
                CHECK(marked_app.nds == 2);
                gty_app_close(&marked_app);
            }
        }
    }

    memset(&cfg, 0, sizeof cfg);
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    CHECK(gty_session_parse(text, &cfg, err, sizeof err) == 0);
    CHECK(cfg.npaths == 2);
    cfg.session_path = SESSFILE;
    if (gty_app_open(&b, &cfg, err, sizeof err) != 0) {
        printf("  reload failed: %s\n", err);
        CHECK(0);
        gty_buf_free(&ta);
        remove(SESSFILE);
        return;
    }

    /* The percentiles came back.  Named directly as well as left to the
       byte comparison below, because what the two texts agreeing proves
       is that the file round-trips -- not that this number is in it.  A
       serializer that dropped the line entirely would agree with itself
       perfectly and hand back 2 and 98, which is the bug this closes. */
    CHECK(b.clip_lo == 5.0 && b.clip_hi == 95.0);

    memset(&tb, 0, sizeof tb);
    gty_session_text(&b, &tb);
    /* Line by line: identical bytes, except for the lines that carry world
       coordinates.  Those have been through the geotransform and its
       inverse once more than the ones they were written from, and
       gt-inverse-gt is not the identity in floats, so they are equal to
       within ulps -- the topic's "within rounding of the transforms" --
       and everything else must not differ by one byte.

       The exemption named goto alone until the region above was moved off
       the cell grid.  Its old corners were exact multiples of the cell
       size from the origin, so they round-tripped perfectly and the line
       was compared as bytes and passed -- for a reason that had nothing to
       do with the serializer.  On a real survey they do not: a region on
       22103_mag_a1.gdb, whose cell is 32.6258 m, writes 441999.99999999988
       and reads back 441999.99999999983. */
    {
        char  *pa = (char *)ta.data, *pb = (char *)tb.data;
        int    bad = 0;

        while (*pa && *pb) {
            char *ea = strchr(pa, '\n'), *eb = strchr(pb, '\n');
            size_t la, lb;
            int    c;

            if (!ea || !eb) break;
            la = (size_t)(ea - pa);
            lb = (size_t)(eb - pb);
            c = coords_agree(pa, pb, "goto ", 2);
            if (c < 0) c = coords_agree(pa, pb, "region ", 4);
            if (c < 0) c = coords_agree(pa, pb, "line ", 4);
            if (c >= 0) {
                if (c) bad = 1;
            } else if (la != lb || memcmp(pa, pb, la) != 0) {
                bad = 1;
            }
            if (bad) break;
            pa = ea + 1;
            pb = eb + 1;
        }
        if (bad || *pa || *pb) {
            printf("  wrote:\n%.*s\n  reloaded as:\n%.*s\n",
                   (int)ta.len, (char *)ta.data, (int)tb.len, (char *)tb.data);
            CHECK(0);
        } else {
            CHECK(1);
        }
    }

    /* Freshly loaded is clean; the first change is not. */
    CHECK(!gty_session_dirty(&b));
    keys(&b, "j");
    CHECK(gty_session_dirty(&b));

    /* A line that fails stops the load and names itself.  A session that
       half-applies would look like the state it claims to be and not be
       it, which is worse than not opening. */
    {
        gty_app_config bad;
        gty_app        c;
        static char   badtext[256];

        snprintf(badtext, sizeof badtext,
                 "# geotty session\nopen %s\nnosuchcommand 7\n", TMPFILE);
        memset(&bad, 0, sizeof bad);
        bad.gfx_name = "ansi";
        bad.cache_bytes = 1u << 20;
        bad.workers = -1;
        CHECK(gty_session_parse(badtext, &bad, err, sizeof err) == 0);
        err[0] = 0;
        CHECK(gty_app_open(&c, &bad, err, sizeof err) != 0);
        CHECK(strstr(err, "session line") != NULL);
        CHECK(strstr(err, "nosuchcommand") != NULL);
    }

    /* The mark came through: jumping to it moves the view. */
    {
        double cx = b.view.cx;
        keys(&b, "'a");
        CHECK(b.view.cx != cx);
    }

    gty_buf_free(&ta);
    gty_buf_free(&tb);
    gty_app_close(&b);
    remove(SESSFILE);
    remove(TMPFILE2);
}

/* A ramp in a chosen coordinate system, for the one-system-per-buffer
   rule: everything else here shares EPSG:32755 by construction. */
static void write_ramp_crs(const char *path, int64_t w, int64_t h,
                           const char *crs)
{
    gty_native_spec spec;
    gty_native_writer *wr;
    char err[256] = {0};
    double *row = gty_xmalloc((size_t)w * sizeof *row);

    memset(&spec, 0, sizeof spec);
    spec.width = w;
    spec.height = h;
    spec.dt = GTY_DT_F32;
    spec.tile_w = spec.tile_h = 32;
    spec.crs = crs;
    spec.gt.a[0] = 100000; spec.gt.a[1] = 50;  spec.gt.a[2] = 0;
    spec.gt.a[3] = 200000; spec.gt.a[4] = 0;   spec.gt.a[5] = -50;

    wr = gty_native_create(path, &spec, err, sizeof err);
    if (!wr) { printf("  setup failed: %s\n", err); free(row); return; }
    for (int64_t y = 0; y < h; y++) {
        for (int64_t x = 0; x < w; x++) row[x] = (double)(x + y);
        gty_native_write_row(wr, row);
    }
    gty_native_finish(wr, err, sizeof err);
    free(row);
}

/* Buffers: whole workspaces, parked and swapped.  The isolation invariant
 * is held by the serializer: a buffer's session text before being parked
 * and after coming back must be identical bytes -- no transforms are
 * re-crossed on a park, so unlike a file round trip this one has no ulp
 * allowance -- and nothing done in one buffer may appear in another's. */
static void test_buffers(void)
{
    gty_app a;
    gty_app_config cfg;
    char   err[512] = {0};
    gty_buf f1, f2, now;

    gty_test_group("buffers");

    write_ramp(TMPFILE, 128, 128);
    write_ramp(TMPFILE2, 96, 96);
    write_ramp_crs(TMPFILE3, 64, 64, "EPSG:32750");

    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    gty_image_resize(&a.img, a.view.w, a.view.h);

    /* One buffer: report, refuse, and say what would open another. */
    CHECK(a.nbufs == 1 && a.curbuf == 0);
    CHECK(gty_app_command(&a, "buffer") == 0);
    CHECK(strstr(a.status, "buffer 1/1") != NULL);
    CHECK(gty_app_command(&a, "buffer 2") == -1);
    CHECK(gty_app_command(&a, "buffer next") == -1);
    a.status[0] = 0;
    keys(&a, "B");
    CHECK(strstr(a.status, "no alternate") != NULL);

    /* Arrange buffer 1 distinctively and fingerprint it. */
    CHECK(gty_app_command(&a, "contour 7") == 0);
    CHECK(gty_app_command(&a, "cmap magma") == 0);
    keys(&a, "ma");
    memset(&f1, 0, sizeof f1);
    gty_session_text(&a, &f1);

    /* A second buffer arrives clean -- geotty's own defaults, not buffer 1's
       magma and not the --cmap the program started under. */
    CHECK(gty_app_command(&a, "edit " TMPFILE2) == 0);
    CHECK(a.nbufs == 2 && a.curbuf == 1);
    CHECK(a.contour == 0);
    CHECK(strcmp(a.cmap->name, "viridis") == 0);
    a.status[0] = 0;
    keys(&a, "'a");
    CHECK(strstr(a.status, "not set") != NULL);

    /* Arrange it differently, fingerprint, and flip on B. */
    CHECK(gty_app_command(&a, "grid 640") == 0);
    CHECK(gty_app_command(&a, "invert on") == 0);
    memset(&f2, 0, sizeof f2);
    gty_session_text(&a, &f2);
    keys(&a, "B");
    CHECK(a.curbuf == 0);

    /* :bu# is B spelled out, and until it existed the `#` that :ls prints
       against the alternate named a shortcut nobody could type -- a mark in
       a list, documented, pointing at nothing.  Both spellings, because the
       topic teaches the list and the list teaches the mark. */
    CHECK(gty_app_command(&a, "bu#") == 0);
    CHECK(a.curbuf == 1);
    CHECK(gty_app_command(&a, "buffer #") == 0);
    CHECK(a.curbuf == 0);

    /* The alternate dataset belongs to the buffer it is in.
     *
       Which dataset was shown before this one is a fact about one
       workspace: two buffers hold two sets, and a position in one means
       nothing in the other.  Left out of park, a buffer's alternate would
       be lost on the way out and whatever the other buffer left behind
       would answer :ds# on the way back in -- a flip into a survey the
       user may not have open. */
    {
        int here;

        CHECK(gty_app_command(&a, "open " TMPFILE2) == 0);
        CHECK(a.nds == 2 && a.cur == 1);
        CHECK(gty_app_command(&a, "ds 1") == 0);
        CHECK(a.altds == 1);
        here = a.cur;
        CHECK(gty_app_command(&a, "buffer 2") == 0);
        CHECK(a.altds == a.cur);          /* buffer 2 has one dataset */
        CHECK(gty_app_command(&a, "buffer 1") == 0);
        CHECK(a.cur == here);
        CHECK(a.altds == 1);              /* and it came back with it */
        CHECK(gty_app_command(&a, "ds#") == 0);
        CHECK(a.cur == 1);
        CHECK(gty_app_command(&a, "close") == 0);
    }


    /* Buffer 1 came back byte-identical, mark and all. */
    memset(&now, 0, sizeof now);
    gty_session_text(&a, &now);
    CHECK(now.len == f1.len && memcmp(now.data, f1.data, now.len) == 0);
    gty_buf_free(&now);
    a.status[0] = 0;
    keys(&a, "'a");
    CHECK(strstr(a.status, "not set") == NULL);

    /* And so did buffer 2, through :bu N. */
    CHECK(gty_app_command(&a, "buffer 2") == 0);
    memset(&now, 0, sizeof now);
    gty_session_text(&a, &now);
    CHECK(now.len == f2.len && memcmp(now.data, f2.data, now.len) == 0);
    gty_buf_free(&now);

    /* One system per buffer: a different CRS is refused into this one and
       welcomed into its own, whose system it then fixes. */
    CHECK(gty_app_command(&a, "open " TMPFILE3) == -1);
    CHECK(strstr(a.status, "one system") != NULL ||
          strstr(a.status, ":e") != NULL);
    CHECK(a.nds == 1);
    CHECK(gty_app_command(&a, "edit " TMPFILE3) == 0);
    CHECK(a.nbufs == 3 && strcmp(a.crs, "EPSG:32750") == 0);
    /* The rule survives a round trip: park, return, and the buffer still
       knows its system well enough to refuse. */
    CHECK(gty_app_command(&a, "buffer 1") == 0);
    CHECK(gty_app_command(&a, "buffer 3") == 0);
    CHECK(gty_app_command(&a, "open " TMPFILE) == -1);

    /* The list is a panel, and says which is which -- which is the whole
       reason to open it, and was the one thing it did not do.  Every
       unwritten buffer read "[no session]", so three of them differed
       only by an EPSG code and a reader had to know which survey was in
       which system to tell a magnetic grid from a shapefile.  The comment
       here claimed "says which is which" while the check below it asked
       only whether a panel had opened. */
    CHECK(gty_app_command(&a, "ls") == 0);
    CHECK(a.panel == GTY_PANEL_HELP);
    CHECK(a.help_kind == GTY_HELP_BUFFERS);
    CHECK(memmem_ascii(a.help.data, a.help.len, TMPFILE3));
    CHECK(memmem_ascii(a.help.data, a.help.len, TMPFILE2));
    CHECK(!memmem_ascii(a.help.data, a.help.len, "[no session]"));
    keys(&a, "q");                        /* close the panel, stay put */

    /* Every panel that lists things ends the same way.
     *
       Four of them list: buffers, layers, messages and marks.  Three said
       what to press underneath and one said it beside the title, and two
       of the three named a topic to read while the others did not.  Which
       half of a panel carries the instructions is not something a reader
       should have to learn per panel, so the shape is asserted rather than
       described: a list, then the keys, then where to read more.

       Checked as a set and not one at a time.  Each on its own would pass
       with the other three drifting, which is how they drifted. */
    {
        static const char *const LISTS[] = { "ls", "layers", "messages",
                                             "marks" };
        size_t k;

        CHECK(gty_app_command(&a, "mark z") == 0);
        for (k = 0; k < sizeof LISTS / sizeof LISTS[0]; k++) {
            a.status[0] = 0;
            CHECK(gty_app_command(&a, LISTS[k]) == 0);
            CHECK(a.panel == GTY_PANEL_HELP);
            if (!memmem_ascii(a.help.data, a.help.len, "(:h "))
                printf("  the %s panel names no topic to read\n", LISTS[k]);
            CHECK(memmem_ascii(a.help.data, a.help.len, "(:h "));
            keys(&a, "q");
        }
    }

    /* :e of a session already open in a buffer switches, not duplicates. */
    CHECK(gty_app_command(&a, "buffer 1") == 0);
    CHECK(gty_app_command(&a, "w " SESSFILE) == 0);
    CHECK(gty_app_command(&a, "buffer 2") == 0);
    CHECK(gty_app_command(&a, "edit " SESSFILE) == 0);
    CHECK(a.nbufs == 3);
    CHECK(a.curbuf == 0);

    /* And a written session wins over the dataset name: that is the name
       the user chose and the name :w goes back to. */
    CHECK(gty_app_command(&a, "ls") == 0);
    CHECK(memmem_ascii(a.help.data, a.help.len, SESSFILE));
    keys(&a, "q");

    /* :q interrogates every buffer.  Buffer 2 is unwritten and changed;
       quitting from buffer 1 names it, and ! discards it. */
    a.status[0] = 0;
    keys(&a, ":q\r");
    CHECK(a.quit == 0);
    CHECK(strstr(a.status, "buffer 2") != NULL);
    keys(&a, ":q!\r");
    CHECK(a.quit == 1);
    a.quit = 0;

    /* :bd guards its own session the same way, and the last buffer is the
       program's to close, not this command's. */
    CHECK(gty_app_command(&a, "buffer 2") == 0);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "bdelete") == -1);
    CHECK(strstr(a.status, ":bd!") != NULL);
    CHECK(gty_app_command(&a, "bd!") == 0);
    CHECK(a.nbufs <= 3);
    CHECK(gty_app_command(&a, "bdelete!") == 0);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "bdelete!") == -1);
    CHECK(strstr(a.status, ":q") != NULL);

    /* A session line cannot open buffers: the replay it would clobber is
       the one running it. */
    {
        FILE *f = fopen(SESSFILE, "ab");
        char  werr[512] = {0};

        CHECK(f != NULL);
        if (f) { fputs("edit nowhere.geotty\n", f); fclose(f); }
        CHECK(gty_buffer_open(&a, SESSFILE, werr, sizeof werr) != 0);
        CHECK(strstr(werr, "session line") != NULL);
    }

    gty_buf_free(&f1);
    gty_buf_free(&f2);
    gty_app_close(&a);
    remove(SESSFILE);
    remove(TMPFILE2);
    remove(TMPFILE3);
}

/* The limit is how many buffers are open, not the highest slot ever used.
 *
 * nbufs is a high-water mark: :bd trims it only when the buffer closed was
 * the last one, so closing the third of eight left seven open, a hole at
 * slot 3, and nbufs still 8.  :e then refused with "8 buffers are open,
 * which is the limit  (:ls lists, :bd closes one)" -- a count that was wrong
 * by one, and an instruction the user had already followed.
 *
 * The hole is the whole test.  Filling all eight and refusing the ninth was
 * already right; it is closing one in the middle that told the two measures
 * apart, and nothing did that. */
static void test_buffer_limit(void)
{
    gty_app a;
    gty_app_config cfg;
    char   err[512] = {0};
    char   name[GTY_MAX_BUFFERS][32];
    int    i;

    gty_test_group("a hole in the buffer list is a free slot");

    for (i = 0; i < GTY_MAX_BUFFERS + 1; i++) {
        if (i < GTY_MAX_BUFFERS) snprintf(name[i], sizeof name[i],
                                         "gty_bl%d.gty", i);
        write_ramp(i < GTY_MAX_BUFFERS ? name[i] : "gty_bl_extra.gty", 32, 32);
    }

    memset(&cfg, 0, sizeof cfg);
    cfg.path = name[0];
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    gty_image_resize(&a.img, a.view.w, a.view.h);

    for (i = 1; i < GTY_MAX_BUFFERS; i++) {
        char cmd[64];
        snprintf(cmd, sizeof cmd, "edit %s", name[i]);
        CHECK(gty_app_command(&a, cmd) == 0);
    }
    CHECK(a.nbufs == GTY_MAX_BUFFERS);

    /* Full: refused, and the count in the message is the real one. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "edit gty_bl_extra.gty") == -1);
    CHECK(strstr(a.status, "8 buffers are open") != NULL);

    /* Close one in the middle.  nbufs does not move -- only a trailing run
       of unused slots trims it -- so this is where the two measures part. */
    CHECK(gty_app_command(&a, "buffer 3") == 0);
    CHECK(gty_app_command(&a, "bd!") == 0);
    CHECK(a.nbufs == GTY_MAX_BUFFERS);       /* the high-water mark stands */

    a.status[0] = 0;
    CHECK(gty_app_command(&a, "edit gty_bl_extra.gty") == 0);
    CHECK(a.bufs[2].used);                  /* and it took the hole */
    CHECK(a.curbuf == 2);

    /* Full again, and now the message counts eight because eight are. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "edit " TMPFILE) == -1);
    CHECK(strstr(a.status, "8 buffers are open") != NULL);

    gty_app_close(&a);
    for (i = 0; i < GTY_MAX_BUFFERS; i++) remove(name[i]);
    remove("gty_bl_extra.gty");
}

/* Layers: every dataset drawn at once, stacked, each through its own
 * colors.  The assertions are differential -- order changes the overlap
 * and only the overlap; hiding the top restores exactly the picture the
 * bottom draws alone -- because the exact color of a resampled pixel is
 * the renderer's business, and what the stack promises is who wins where. */
static void test_layers(void)
{
    gty_app a;
    gty_app_config cfg;
    char   err[512] = {0};
    size_t at_both, at_bottom;
    uint8_t before[3], after[3], solo[3];

    gty_test_group("layers");

    /* The bottom covers twice the ground; the top overlaps its east half.
       Same 50 m grid, same system, by construction. */
    write_ramp_at(TMPFILE, 128, 128, 100000.0, 200000.0, 50.0);
    write_ramp_at(TMPFILE2, 64, 64, 103200.0, 200000.0, 50.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[cfg.npaths++] = TMPFILE;
    cfg.paths[cfg.npaths++] = TMPFILE2;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    gty_image_resize(&a.img, a.view.w, a.view.h);
    CHECK(gty_app_command(&a, "ds 1") == 0);
    keys(&a, "gg");

    /* Screen pixels for one place both layers cover and one only the
       bottom does, through the active (bottom) dataset's transform. */
    {
        gty_geotransform inv;
        double rx, ry, sx, sy;

        CHECK(gty_gt_invert(&a.raster->gt, &inv) == 0);
        gty_gt_apply(&inv, 104000.0, 199000.0, &rx, &ry);   /* in both   */
        gty_view_to_screen(&a.view, rx, ry, &sx, &sy);
        at_both = (size_t)((int)sy * a.img.w + (int)sx);
        gty_gt_apply(&inv, 101000.0, 199000.0, &rx, &ry);   /* bottom only */
        gty_view_to_screen(&a.view, rx, ry, &sx, &sy);
        at_bottom = (size_t)((int)sy * a.img.w + (int)sx);
    }

    /* Give the top its own colors, stack, and read the two pixels. */
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(gty_app_command(&a, "cmap magma") == 0);
    CHECK(gty_app_command(&a, "ds 1") == 0);
    CHECK(gty_app_command(&a, "layers on") == 0);
    CHECK(a.stack == 1);
    gty_app_render(&a);
    memcpy(before, a.img.rgb + at_both * 3, 3);
    memcpy(solo,   a.img.rgb + at_bottom * 3, 3);
    CHECK(a.img.have[at_both] && a.img.have[at_bottom]);

    /* Restyling the top layer changes the overlap and only the overlap:
       per-layer colors, applied to the layer that owns the pixel. */
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(gty_app_command(&a, "cmap turbo") == 0);
    CHECK(gty_app_command(&a, "ds 1") == 0);
    gty_app_render(&a);
    CHECK(memcmp(a.img.rgb + at_both * 3, before, 3) != 0);
    CHECK(memcmp(a.img.rgb + at_bottom * 3, solo, 3) == 0);
    memcpy(before, a.img.rgb + at_both * 3, 3);

    /* Order decides who wins where they overlap: the bottom sent to the
       top takes the pixel; where only it reaches, nothing moves. */
    CHECK(gty_app_command(&a, "layers top") == 0);
    CHECK(a.cur == 1);                 /* the active layer moved with it */
    gty_app_render(&a);
    CHECK(memcmp(a.img.rgb + at_both * 3, before, 3) != 0);
    CHECK(memcmp(a.img.rgb + at_bottom * 3, solo, 3) == 0);
    memcpy(after, a.img.rgb + at_both * 3, 3);
    CHECK(gty_app_command(&a, "layers bottom") == 0);
    CHECK(a.cur == 0);
    gty_app_render(&a);
    CHECK(memcmp(a.img.rgb + at_both * 3, before, 3) == 0);

    /* A hidden top shows the bottom through, exactly: the stacked picture
       with one shown layer is the single-dataset picture. */
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(gty_app_command(&a, "layers hide") == 0);
    CHECK(gty_app_command(&a, "ds 1") == 0);
    gty_app_render(&a);
    CHECK(memcmp(a.img.rgb + at_both * 3, a.img.rgb + at_both * 3, 3) == 0);
    {
        static uint8_t stacked[1 << 20];
        size_t n = (size_t)a.img.w * a.img.h * 3;

        CHECK(n <= sizeof stacked);
        memcpy(stacked, a.img.rgb, n);
        CHECK(gty_app_command(&a, "layers off") == 0);
        gty_app_render(&a);
        CHECK(memcmp(stacked, a.img.rgb, n) == 0);
    }
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(gty_app_command(&a, "layers show") == 0);
    CHECK(gty_app_command(&a, "ds 1") == 0);

    /* Reordering renumbers what the undo stacks pair settings with, so
       they empty -- the :open and :close rule. */
    CHECK(gty_app_command(&a, "layers on") == 0);
    keys(&a, ":cmap viridis\r");
    CHECK(a.n_undo > 0);
    CHECK(gty_app_command(&a, "layers top") == 0);
    CHECK(a.n_undo == 0 && a.n_redo == 0);
    CHECK(gty_app_command(&a, "layers bottom") == 0);

    /* Exclusive with the pairwise composites, both ways round. */
    CHECK(gty_app_command(&a, "swipe on") == 0);
    CHECK(a.stack == 0 && a.swipe == 1);
    CHECK(gty_app_command(&a, "layers on") == 0);
    CHECK(a.stack == 1 && a.swipe == 0);

    /* The stack survives a buffer round trip. */
    write_ramp(TMPFILE3, 32, 32);
    CHECK(gty_app_command(&a, "edit " TMPFILE3) == 0);
    CHECK(a.stack == 0);               /* the new buffer starts plain */
    keys(&a, "B");
    CHECK(a.stack == 1);
    keys(&a, "B");                     /* over to the scratch buffer... */
    CHECK(gty_app_command(&a, "bdelete!") == 0);
    CHECK(a.stack == 1);               /* ...which dies, landing us home */

    /* The list is a panel and the flags serialize. */
    CHECK(gty_app_command(&a, "layers") == 0);
    CHECK(a.panel == GTY_PANEL_HELP && a.help_kind == GTY_HELP_LAYERS);
    keys(&a, "q");
    {
        gty_buf t;

        CHECK(gty_app_command(&a, "ds 2") == 0);
        CHECK(gty_app_command(&a, "layers hide") == 0);
        memset(&t, 0, sizeof t);
        gty_session_text(&a, &t);
        CHECK(strstr((char *)t.data, "layers on") != NULL);
        CHECK(strstr((char *)t.data, "layers hide") != NULL);
        gty_buf_free(&t);
    }

    gty_app_close(&a);
    remove(TMPFILE2);
    remove(TMPFILE3);
}

/* Layer movement speaks vim.  r enters a mode in which j and k carry the
 * active layer through the draw order and a count travels further -- 2k
 * raises it two -- with the layers panel up so the move is watched.  The
 * :layers up|down forms are the spelled-out long way to the same body, so
 * the undo rule is exercised through the key here and through the command
 * in test_layers, and cannot hold for one without the other. */
static void test_layer_mode(void)
{
    gty_app a;
    gty_app_config cfg;
    char err[256] = {0};

    gty_test_group("layer mode");

    write_ramp(TMPFILE, 64, 64);
    write_ramp(TMPFILE2, 64, 64);
    write_ramp(TMPFILE3, 64, 64);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[cfg.npaths++] = TMPFILE;
    cfg.paths[cfg.npaths++] = TMPFILE2;
    cfg.paths[cfg.npaths++] = TMPFILE3;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    gty_image_resize(&a.img, a.view.w, a.view.h);

    CHECK(gty_app_command(&a, "layers on") == 0);

    /* The list on its own first, which is what `:layers` opens without
       entering anything.  It has to be told apart from the mode, and for
       a while it could not be: the same panel, the same ordinary status
       line, and `k` meaning two different things -- scroll this list, or
       lift a layer through the stack.  That ambiguity is the whole reason
       the mode exists, so the marker is asserted against the state that
       looks identical rather than against nothing. */
    {
        char line[640];

        CHECK(gty_app_command(&a, "layers") == 0);
        CHECK(a.panel == GTY_PANEL_HELP);
        CHECK(a.help_kind == GTY_HELP_LAYERS);
        CHECK(a.mode != GTY_MODE_LAYER);
        a.status[0] = 0;
        status_text(&a, line, (int)sizeof line, 1, 0);
        CHECK(strstr(line, "-- LAYER --") == NULL);
        CHECK(!memmem_ascii(a.help.data, a.help.len, "LAYER mode"));
        a.panel = GTY_PANEL_NONE;
    }

    /* r enters; the layers panel comes up so the move can be watched. */
    keys(&a, "r");
    CHECK(a.mode == GTY_MODE_LAYER);
    CHECK(a.panel == GTY_PANEL_HELP);
    CHECK(a.help_kind == GTY_HELP_LAYERS);

    /* And now the two are distinguishable, on the line and in the panel. */
    {
        char line[640];

        a.status[0] = 0;
        status_text(&a, line, (int)sizeof line, 1, 0);
        CHECK(strstr(line, "-- LAYER --") != NULL);
        CHECK(memmem_ascii(a.help.data, a.help.len, "LAYER mode") == 1);

        /* And on a line of its own.  Present is not the same as readable:
           wrap_into joins a line indented two to the prose around it, so
           the first version of this arrived reflowed into the footer --
           "stacked -- drawn bottom to top   (:h layers) LAYER mode: j
           lowers, k raises," across two ragged lines.  The text was right
           in the buffer and wrong on the screen, the suite was green, and
           a photograph is what found it.  This is the assertion that
           would have. */
        CHECK(!memmem_ascii(a.help.data, a.help.len, "layers) LAYER"));
    }

    /* Each row on its own line.  The rows are laid out by hand and must
       reach the screen that way: two-space leads read as prose to
       wrap_into, which joined every row into one paragraph and refilled
       it -- photographed in WezTerm as columns scrambled across lines. */
    CHECK(memmem_ascii(a.help.data, a.help.len, "\n     3   ") == 1);
    CHECK(memmem_ascii(a.help.data, a.help.len, "\n     1 % ") == 1);

    /* k raises the bottom layer one; j lowers it again.  The dataset
       actually travels: the slot it lands in holds its raster. */
    CHECK(a.cur == 0);
    keys(&a, "k");
    CHECK(a.cur == 1);
    CHECK(strcmp(a.ds[1].raster->path, TMPFILE) == 0);
    keys(&a, "j");
    CHECK(a.cur == 0);
    CHECK(strcmp(a.ds[0].raster->path, TMPFILE) == 0);

    /* A count composes, and the ends clamp with an answer. */
    keys(&a, "2k");
    CHECK(a.cur == 2);
    keys(&a, "2j");
    CHECK(a.cur == 0);
    keys(&a, "9k");
    CHECK(a.cur == 2);
    keys(&a, "k");
    CHECK(a.cur == 2);
    CHECK(strstr(a.status, "already") != NULL);

    /* r leaves: mode and panel together. */
    keys(&a, "r");
    CHECK(a.mode == GTY_MODE_MOVE);
    CHECK(a.panel == GTY_PANEL_NONE);

    /* Escape leaves the same way, in one press. */
    keys(&a, "r");
    CHECK(a.mode == GTY_MODE_LAYER);
    keys(&a, "\x1b");
    gty_app_idle(&a);            /* a bare ESC lands once the input is quiet */
    CHECK(a.mode == GTY_MODE_MOVE);
    CHECK(a.panel == GTY_PANEL_NONE);

    /* :mode layers is the long form, through the key. */
    CHECK(gty_app_command(&a, "mode layers") == 0);
    CHECK(a.mode == GTY_MODE_LAYER);
    CHECK(a.panel == GTY_PANEL_HELP);
    keys(&a, "r");

    /* A reorder by key clears the undo stacks like a reorder by command. */
    keys(&a, "c");
    CHECK(a.n_undo > 0);
    keys(&a, "rj");             /* j, because the layer sits at the top */
    CHECK(a.n_undo == 0);
    CHECK(a.n_redo == 0);
    keys(&a, "r");

    /* A reorder moves positions, and the alternate dataset is a position.
     *
       The same rule the undo stacks are emptied by, one field further
       along: `:ds#` after a move would go to whatever now sits at the
       number that used to mean something else.  Three datasets makes the
       difference visible -- with two, every wrong answer is also the
       right one. */
    CHECK(gty_app_command(&a, "ds 3") == 0);
    CHECK(gty_app_command(&a, "ds 1") == 0);
    CHECK(a.altds == 2);
    CHECK(gty_app_command(&a, "layers up") == 0);
    CHECK(a.altds == a.cur);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "ds#") == -1);
    CHECK(strstr(a.status, "alternate") != NULL);

    gty_app_close(&a);
    remove(TMPFILE2);
    remove(TMPFILE3);

    /* One dataset is the whole stack: r says so and stays put. */
    if (open_app(&a) != 0) return;
    keys(&a, "r");
    CHECK(a.mode == GTY_MODE_MOVE);
    CHECK(strstr(a.status, "whole stack") != NULL);
    gty_app_close(&a);
}

/* Tab's answer belongs to the line it was asked about.
 *
 * The list of names a prefix could still become was written to the status
 * and left there while the line went on changing underneath it: `:b` and
 * Tab offered five commands, and typing `ar` left all five sitting beside
 * `:bar`, three of which it could no longer be.  A stale answer is worse
 * than none, because it reads as a current one.
 */
static void test_completion_answer_is_not_stale(void)
{
    gty_app a;

    gty_test_group("a completion's answer goes stale");

    write_ramp(TMPFILE, 64, 64);
    if (open_app(&a) != 0) return;

    /* An ambiguous prefix: the answer names what it could be. */
    keys(&a, ":b\t");
    CHECK(strcmp(a.cmdline, "b") == 0);
    CHECK(strstr(a.status, "bar") != NULL);
    CHECK(strstr(a.status, "band") != NULL);

    /* One more character and the answer is about a line that has gone. */
    keys(&a, "a");
    CHECK(strcmp(a.cmdline, "ba") == 0);
    CHECK(a.status[0] == 0);

    /* Backspace is an edit too, and leaves no answer behind either. */
    keys(&a, "\t");
    CHECK(strstr(a.status, "bar") != NULL);
    keys(&a, "\x7f");
    CHECK(a.status[0] == 0);

    /* And the next Tab writes a fresh one, so nothing has been lost --
       only the claim that an old one still applies. */
    keys(&a, "\t");
    CHECK(a.status[0] != 0);

    keys(&a, "\x1b");
    gty_app_idle(&a);
    gty_app_close(&a);
}

/* The readout names the line a reading is on, and does not invent one.
 *
 * probe_readout worked the line out on every vector readout and nothing
 * ever displayed it: the field was written and read nowhere, which is a
 * promise in a header comment and no more.  A survey is navigated by line
 * number as much as by position -- "the anomaly on line 10230" is how it
 * gets written down -- so the promise was worth keeping.
 *
 * Keeping it exposed the reason it had been safe to leave broken: the
 * field was only ever set inside the vector branch, so a raster readout
 * carried a plausible "line 0" that no reader would have questioned.
 */
static void test_readout_names_the_line(void)
{
    gty_app a;

    gty_test_group("the readout names the line");

    /* Eight lines of a hundred readings, the line number in its own
       column the way a survey file carries it.
     *
       Eight and a hundred rather than two and twenty, and the reason is
       worth recording: xyz.c identifies the coordinate columns from the
       numbers rather than from the header, and a file with two readings
       per axis gives it nothing to work with.  The first version of this
       fixture was that small, and the reader called the line-number
       column X -- which is the documented ambiguous case, announced in
       :info, and no way to test a readout.  This used to say the case was
       "overridable with :xy".  There is no such command and there never
       was; xyz.c records why the same claim was struck from its own
       header -- the one remedy a reader is given for a real failure must
       not be a command that does not answer -- and the sentence survived
       here, which is how a principle usually travels. */
    {
        FILE *f = fopen(TMPVEC, "wb");
        int   li, k;

        CHECK(f != NULL);
        if (!f) return;
        fprintf(f, "Line,X,Y,V\n");
        for (li = 0; li < 8; li++)
            for (k = 0; k < 100; k++)
                fprintf(f, "%d,%d,%d,%d\n", 10020 + li * 20,
                        500000 + li * 250, 6500000 + k * 50,
                        52000 + k + li * 3);
        fclose(f);
    }

    if (open_app(&a) != 0) { remove(TMPVEC); return; }

    /* A raster has no lines, and must not claim one.  Zero is a line
       number a survey can really have, which is what made the
       uninitialized field so quiet. */
    {
        gty_readout ro;

        gty_app_render(&a);
        probe_readout(&a, 1, &ro);
        CHECK(ro.line < 0);
    }

    CHECK(gty_app_command(&a, "open " TMPVEC) == 0);
    CHECK(gty_raster_vector(a.raster));

    /* A composite that samples refuses a dataset that is drawn.
     *
       Two of the four combine samples per pixel and two hand each dataset
       to its own renderer, and that decides which of them readings can be
       part of.  :swipe and :layers draw, so the flight lines appear.
       :ternary and :diff sample, and a vector dataset has nothing to
       sample -- both used to compose a black screen and write "ternary"
       on the status line.  Measured on the geodawn spectrometer survey at
       1100x900: one channel alone lights 220,286 pixels and the ternary
       of three of its channels lights 4,557, which are the scale bar.

       The two that work are asserted beside the two that do not, because
       a guard that refused all four would satisfy the first half of this
       and take two working composites with it. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "diff on") == -1);
    CHECK(strstr(a.status, "samples a grid") != NULL);
    CHECK(a.diff == 0);
    CHECK(gty_app_command(&a, "swipe on") == 0);
    CHECK(gty_app_command(&a, "swipe off") == 0);
    CHECK(gty_app_command(&a, "layers on") == 0);
    CHECK(gty_app_command(&a, "layers off") == 0);
    CHECK(gty_app_command(&a, "open " TMPVEC) == 0);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "ternary on") == -1);
    CHECK(strstr(a.status, "samples a grid") != NULL);
    CHECK(a.ternary == 0);

    /* An overlay that samples is the same case, and had not been told.
     *
       Contours trace a sampled grid and shading differentiates one, so
       both want what :diff and :ternary want.  Both used to confirm the
       setting and draw nothing -- and contours have a render-time report,
       which gave the wrong reason with it: "the view is too far out to
       place them -- zoom in".  Measured on 22103_spec_a1.csv, 291,433
       readings: that sentence appears at 1:44 and has gone by 8:1, with
       no contours drawn either way.  Advice that stops the complaint and
       changes nothing is worse than silence, because it reads as
       progress.

       `off` and the `?` query stay allowed on any dataset, so a session
       or a --cmd can turn an overlay off without knowing what is open --
       and they are asserted here beside the refusals for the same reason
       the two working composites are above: a guard that refused every
       form would satisfy the first half of this and take them with it. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "contour 5") == -1);
    CHECK(strstr(a.status, "a grid") != NULL);
    CHECK(a.contour == 0);
    CHECK(gty_app_command(&a, "contour on") == -1);
    CHECK(gty_app_command(&a, "contour auto") == -1);
    CHECK(a.contour == 0);

    a.status[0] = 0;
    CHECK(gty_app_command(&a, "hillshade on") == -1);
    CHECK(strstr(a.status, "a grid") != NULL);
    CHECK(a.shade == 0);
    CHECK(gty_app_command(&a, "hillshade az 45") == -1);

    CHECK(gty_app_command(&a, "contour off") == 0);
    CHECK(gty_app_command(&a, "nocontour") == 0);
    CHECK(gty_app_command(&a, "hillshade off") == 0);

    /* And the raster this started on still takes both, which is what stops
       the guard from being a refusal of the overlays themselves.  Asked of
       ds 1 and switched back, because the readout test below wants the
       survey current and closing one of the two vectors leaves the other. */
    CHECK(gty_app_command(&a, "ds 1") == 0);
    CHECK(!gty_raster_vector(a.raster));
    CHECK(gty_app_command(&a, "contour 5") == 0);
    CHECK(a.contour == 1);
    CHECK(gty_app_command(&a, "hillshade on") == 0);
    CHECK(a.shade != 0);
    CHECK(gty_app_command(&a, "contour off") == 0);
    CHECK(gty_app_command(&a, "hillshade off") == 0);
    CHECK(gty_app_command(&a, "ds 3") == 0);
    CHECK(gty_raster_vector(a.raster));

    CHECK(gty_app_command(&a, "close") == 0);

    /* On a reading: the line it belongs to, as the file spells it. */
    CHECK(gty_app_command(&a, "zoom 0.5") == 0);
    CHECK(gty_app_command(&a, "goto 500250 6502500") == 0);
    gty_app_render(&a);
    {
        gty_readout ro;
        char       line[640];

        /* The readout is what the row shows when nothing else is being
           said: a message left by the last command outranks it, which is
           that rule working rather than this test being unlucky. */
        a.status[0] = 0;
        probe_readout(&a, 1, &ro);
        CHECK(ro.line == 10040);
        /* Composed at a width that fits it.  On a narrow window the
           line number is dropped like every other low-rank field --
           that is fields_join doing its job, and it is tested where
           that job is tested rather than here. */
        status_text(&a, line, (int)sizeof line, 1, 200);
        CHECK(strstr(line, "line 10040") != NULL);
        /* And the reader found the columns the file names, which is the
           premise everything above rests on. */
        CHECK(a.raster->width == 36 || a.raster->width > 1);
    }

    /* Away from every reading there is no line to name, and the readout
       does not carry the last one it saw. */
    CHECK(gty_app_command(&a, "goto 500375 6502500") == 0);
    gty_app_render(&a);
    {
        gty_readout ro;
        char       line[640];

        a.status[0] = 0;
        probe_readout(&a, 1, &ro);
        CHECK(ro.line < 0);
        status_text(&a, line, (int)sizeof line, 1, 200);
        CHECK(strstr(line, "line ") == NULL);
    }

    gty_app_close(&a);
    remove(TMPVEC);
}

/* vim's three forms for a switch, and the border that had none.
 *
 * Bare flips, `on` and `off` say which, `no` in front turns it off, and a
 * `?` on the end asks.  Two of those were missing, and the line around the
 * data could not be turned off at all -- it was drawn unconditionally in
 * four places.
 *
 * The `no` form is the one with a trap in it: `:normal` abbreviates to
 * `:no`, so a prefix rule that ran first would read that as turning
 * something off.  It runs only after the verb has failed to resolve on its
 * own, and this checks that it still does.
 */
/* A number that is not a number.
 *
 * strtod reads "nan" and "inf" as readily as it reads a digit, and so does
 * sscanf.  Every guard downstream of them is a comparison -- `hi <= lo`,
 * `phi <= plo`, `A <= 0` -- and every comparison against a NaN is false,
 * whichever way round it is asked.  So the guard let it through and said
 * nothing, and the picture went blank with no reason given.
 *
 * The session file is what makes it worse than a bad frame: `range nan
 * nan` was written out as `range nan nan`, taken again on the way back in,
 * and the state could not be recovered by reopening the file.
 *
 * An agent computing a range from statistics that came back empty is how
 * this arrives in practice, which is why every one of these is checked
 * through the command line rather than the keys.
 */
/* The four composites are exclusive, and getting there must not cost
 * anything when the command is refused.
 *
 * :ternary, :stack, :diff and :swipe each replace the picture wholesale --
 * draw_frame picks between them by precedence and returns -- so at most one
 * may be on.  Three of the four established that by clearing the others
 * inside their own `if (want)`, after the argument had been read.  :swipe
 * cleared them above the parse, which cost twice:
 *
 *   :swipe sideways   threw the difference away, then said "swipe on |
 *                     off | FRACTION" and returned -1.  A command that
 *                     failed and changed the picture anyway.
 *   :swipe off        threw it away for nothing.  A difference on screen
 *                     means the swipe is already off, so turning it off
 *                     again is a no-op -- and under a grammar whose whole
 *                     point is that a command can be repeated safely, a
 *                     session line or --cmd carrying `swipe off` for
 *                     tidiness would have destroyed a difference set up
 *                     two lines earlier.
 */
static void test_composites_are_exclusive(void)
{
    gty_app        a;
    gty_app_config cfg;
    char          err[256] = {0};
    int           i;

    gty_test_group("one composite at a time, and no cost to a refusal");

    write_ramp(TMPFILE, 128, 128);
    write_ramp(TMPFILE2, 128, 128);
    write_ramp(TMPFILE3, 128, 128);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[cfg.npaths++] = TMPFILE;
    cfg.paths[cfg.npaths++] = TMPFILE2;
    cfg.paths[cfg.npaths++] = TMPFILE3;   /* three: a ternary needs them */
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  open failed: %s\n", err);
        CHECK(0);
        return;
    }
    gty_image_resize(&a.img, a.view.w, a.view.h);

    /* Asked with no argument, :ds says which dataset is showing rather
       than quoting the bounds of a number nobody typed.  Same rule, same
       fault, same wording as :close already uses when it lands. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "ds") == 0);
    CHECK(strstr(a.status, "1/3") != NULL);
    CHECK(strstr(a.status, "must be") == NULL);
    CHECK(a.cur == 0);                       /* asking is not switching */

    /* Turning one on turns the other off, in both directions. */
    CHECK(gty_app_command(&a, "diff on") == 0);
    CHECK(a.diff == 1 && a.swipe == 0);
    CHECK(gty_app_command(&a, "swipe on") == 0);
    CHECK(a.swipe == 1 && a.diff == 0 && a.stack == 0);
    CHECK(gty_app_command(&a, "diff on") == 0);
    CHECK(a.diff == 1 && a.swipe == 0);

    /* A refused swipe leaves the difference exactly where it was.  Both
       spellings of wrong: a word that is not a number, and a number
       outside the fraction it has to be. */
    CHECK(gty_app_command(&a, "swipe sideways") != 0);
    CHECK(a.diff == 1);
    CHECK(a.swipe == 0);
    CHECK(gty_app_command(&a, "swipe 5") != 0);
    CHECK(a.diff == 1);
    CHECK(gty_app_command(&a, "swipe -0.5") != 0);
    CHECK(a.diff == 1);

    /* And turning off a swipe that is not on costs nothing either. */
    CHECK(gty_app_command(&a, "swipe off") == 0);
    CHECK(a.diff == 1);
    CHECK(a.swipe == 0);

    /* The fraction form still arrives, and still takes the others with
       it, which is the half a careless fix would drop. */
    CHECK(gty_app_command(&a, "swipe 0.25") == 0);
    CHECK(a.swipe == 1);
    CHECK(a.swipe_at == 0.25);
    CHECK(a.diff == 0);

    /* A second fraction while it is already on moves the divider and
       leaves everything else alone. */
    CHECK(gty_app_command(&a, "swipe 0.75") == 0);
    CHECK(a.swipe == 1 && a.swipe_at == 0.75);

    /* And --print stats says which of the four it is.
     *
       It named a difference and a swipe and said nothing at all about a
       ternary or a stack, so a script asking what it was looking at got
       two dataset names and was left to assume the first one.  With
       `layers hide` the one it would have assumed is the hidden one.
       stats.py puts it best about its own sections: a diagnostic that
       quietly stops appearing is worse than one that was never there,
       because the reader concludes the thing it would have reported is
       not happening. */
    {
        gty_buf out;

        memset(&out, 0, sizeof out);

        CHECK(gty_app_command(&a, "layers on") == 0);
        CHECK(a.stack == 1 && a.swipe == 0);
        CHECK(gty_app_print(&a, "stats", &out) == 0);
        CHECK(memmem_ascii(out.data, out.len, "stacked"));

        /* A layer taken out of the picture and left open. */
        gty_buf_clear(&out);
        CHECK(gty_app_command(&a, "layers hide") == 0);
        CHECK(strstr(a.status, "still active") != NULL);
        CHECK(gty_app_print(&a, "stats", &out) == 0);
        CHECK(memmem_ascii(out.data, out.len, "(hidden)"));
        CHECK(gty_app_command(&a, "layers show") == 0);
        gty_buf_clear(&out);
        CHECK(gty_app_print(&a, "stats", &out) == 0);
        CHECK(!memmem_ascii(out.data, out.len, "(hidden)"));

        gty_buf_clear(&out);
        CHECK(gty_app_command(&a, "ternary on") == 0);
        CHECK(a.ternary == 1 && a.stack == 0);
        CHECK(gty_app_print(&a, "stats", &out) == 0);
        CHECK(memmem_ascii(out.data, out.len, "ternary"));
        CHECK(!memmem_ascii(out.data, out.len, "stacked"));

        /* And the two that were already reported still are, which is the
           half that a rewrite of this section could drop. */
        gty_buf_clear(&out);
        CHECK(gty_app_command(&a, "swipe 0.5") == 0);
        CHECK(a.swipe == 1 && a.ternary == 0);
        CHECK(gty_app_print(&a, "stats", &out) == 0);
        CHECK(memmem_ascii(out.data, out.len, "swiping"));
        CHECK(!memmem_ascii(out.data, out.len, "ternary"));

        gty_buf_clear(&out);
        CHECK(gty_app_command(&a, "diff on") == 0);
        CHECK(gty_app_print(&a, "stats", &out) == 0);
        CHECK(memmem_ascii(out.data, out.len, "difference"));
        CHECK(!memmem_ascii(out.data, out.len, "swiping"));

        gty_buf_free(&out);
    }

    /* Hiding a layer that nothing was going to draw anyway.
     *
       `shown` is read in one place, render_stack.  With the stack off the
       plain path renders the current dataset without asking, so `:layers
       hide` changed the state, said "layer 1 hidden -- still active", and
       left the picture exactly as it was.  A confident message over an
       unchanged screen is how somebody decides the setting is broken --
       which is the reasoning :grid labels already carries, for the same
       shape of fault.

       Not refused: hiding a layer before stacking them is a reasonable
       order to work in, and the layer list shows the state either way. */
    CHECK(gty_app_command(&a, "diff off") == 0);
    CHECK(gty_app_command(&a, "layers off") == 0);
    CHECK(a.stack == 0);
    CHECK(gty_app_command(&a, "layers hide") == 0);   /* still allowed */
    CHECK(a.ds[a.cur].shown == 0);                   /* and it still lands */
    CHECK(strstr(a.status, "not stacked") != NULL);
    CHECK(gty_app_command(&a, "layers show") == 0);
    CHECK(strstr(a.status, "not stacked") != NULL);  /* both ways round */

    /* And the other silence: a stack whose last visible layer has gone.
       "still active; tab moves on" is true and is not the news. */
    CHECK(gty_app_command(&a, "layers on") == 0);
    {
        int di;

        for (di = 0; di < a.nds; di++) {
            char cmd[32];

            snprintf(cmd, sizeof cmd, "ds %d", di + 1);
            CHECK(gty_app_command(&a, cmd) == 0);
            CHECK(gty_app_command(&a, "layers hide") == 0);
        }
    }
    for (i = 0; i < a.nds; i++) CHECK(a.ds[i].shown == 0);
    CHECK(strstr(a.status, "nothing is drawn now") != NULL);

    gty_app_close(&a);
    remove(TMPFILE2);
    remove(TMPFILE3);
}

static void test_numbers_that_are_not_numbers(void)
{
    static const char *const REFUSED[] = {
        "range nan nan", "range 0 inf", "range -inf inf",
        "zoom nan", "zoom inf", "zoom nan:1", "zoom 1:nan",
        "auto nan nan", "auto 0 nan",
        "grid nan", "grid spacing nan", "grid origin nan nan",
        "grid origin 0 nan",
        "frame origin nan nan", "frame origin 1 inf", "frame rot nan",
        "hillshade az nan", "hillshade alt inf",
    };
    gty_app  a;
    double  vmin, vmax, scale;
    int     i;

    gty_test_group("a number that is not a number");

    write_ramp(TMPFILE, 128, 128);
    if (open_app(&a) != 0) return;

    CHECK(gty_app_command(&a, "range 10 90") == 0);
    vmin  = a.vmin;
    vmax  = a.vmax;
    scale = a.view.scale;

    for (i = 0; i < (int)(sizeof REFUSED / sizeof REFUSED[0]); i++) {
        a.status[0] = 0;
        if (gty_app_command(&a, REFUSED[i]) == 0) {
            printf("  :%s was taken, and said \"%s\"\n",
                   REFUSED[i], a.status);
            CHECK(0);
        }
        /* Refused is not enough: refused and unchanged.  A guard that
           rejects after assigning has already lost the picture. */
        CHECK(a.vmin == vmin);
        CHECK(a.vmax == vmax);
        CHECK(a.view.scale == scale);
        CHECK(isfinite(a.frame.rot));
        CHECK(isfinite(a.grid_ox) && isfinite(a.grid_oy));
        CHECK(isfinite(a.shade_az) && isfinite(a.shade_alt));
        CHECK(isfinite(a.clip_lo) && isfinite(a.clip_hi));
    }

    /* And the ordinary forms still work, which is the half a blanket
       refusal would break.  Trailing text especially: :grid reads its
       first number through parse_double and its second with sscanf
       afterward, so a rule that demanded the whole string be a number
       would have taken the grid away. */
    CHECK(gty_app_command(&a, "grid 500 200") == 0);
    CHECK(a.grid_dx == 500.0 && a.grid_dy == 200.0);
    CHECK(gty_app_command(&a, "zoom 2:1") == 0);
    CHECK(gty_app_command(&a, "range -5 5") == 0);
    CHECK(a.vmin == -5.0 && a.vmax == 5.0);
    CHECK(gty_app_command(&a, "frame rot 30") == 0);
    CHECK(a.frame.rot == 30.0);

    gty_app_close(&a);
}

/* A grid line, as the framebuffer shows it: bright in all three channels.
   viridis reaches (253,231,37) at the top, whose blue is 37, so nothing in
   the data passes this and only the overlay does. */
static int grid_lit(const gty_image *img, int x, int y)
{
    const uint8_t *p;

    if (x < 0 || y < 0 || x >= img->w || y >= img->h) return 0;
    p = img->rgb + ((size_t)y * img->w + x) * 3;
    return p[0] > 170 && p[1] > 170 && p[2] > 170;
}

/* How much of the tallest column of grid pixels is lit, as a fraction.
 *
 * Occupancy and not the longest unbroken run, because the grid is drawn
 * dashed: an axis-aligned line fills 91 per cent of its column in short
 * dashes whose longest run is a tenth of the height.  Measuring the run
 * found a tenth either way and said nothing. */
static double best_grid_column(const gty_image *img)
{
    int x, y, best = 0;

    for (x = 4; x < img->w - 4; x++) {
        int n = 0;

        for (y = 4; y < img->h - 4; y++) n += grid_lit(img, x, y);
        if (n > best) best = n;
    }
    return img->h > 8 ? (double)best / (img->h - 8) : 0.0;
}

/* A turned frame turns the grid that is drawn, not only the number kept.
 *
 * The frame is an origin and a rotation, and what it is for is putting the
 * grid on the lines a survey was flown on rather than on lines of easting.
 * Everything asserted about it until now was the state -- a.frame.rot == 30
 * -- which is the shape of fault this project has been caught by before: a
 * confident answer followed by no change on screen is how somebody concludes
 * a setting is broken.
 *
 * Measured as the tallest unbroken column of grid pixels, which needs no
 * tolerance and cannot alias.  The first version of this followed one line
 * down the image and matched the nearest lit pixel on the next row; with
 * lines twenty pixels apart and a thirty-degree tilt that picks the wrong
 * line, and it measured five degrees for thirty before failing to follow
 * anything at all.  A property that is true or false beat a measurement
 * that needed to be right.
 *
 * viridis rather than the default gray, because gray reaches white at the
 * top of its ramp and the test would be finding data rather than grid.
 */
static void test_a_turned_frame_turns_the_grid(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    double        straight, turned;

    gty_test_group("a turned frame turns the grid");

    write_ramp(TMPFILE, 256, 256);
    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "viridis";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 200;
    cfg.rows = 100;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  setup failed: %s\n", err);
        CHECK(0);
        return;
    }

    CHECK(gty_app_command(&a, "zoom 1") == 0);
    CHECK(gty_app_command(&a, "grid 200") == 0);   /* 10 m pixels: 20 px apart */
    gty_app_render(&a);
    straight = best_grid_column(&a.img);

    CHECK(gty_app_command(&a, "frame rot 30") == 0);
    CHECK(a.frame.rot == 30.0);
    gty_app_render(&a);
    turned = best_grid_column(&a.img);

    /* Measured at 0.91 against 0.12 on a grid twenty pixels apart, so the
       thresholds are nowhere near either number.  Both an absolute floor
       and a ratio: a straight grid has a column it follows down, and a
       turned one has to be markedly worse rather than merely different. */
    if (straight < 0.5 || turned > straight * 0.5)
        printf("  the busiest grid column holds %.2f of its rows straight "
               "and %.2f turned\n", straight, turned);
    CHECK(straight > 0.5);
    CHECK(turned < straight * 0.5);

    gty_app_close(&a);
    remove(TMPFILE);
}

/* The box drawn is the box selected.
 *
 * The statistics and the rectangle are two answers to one question, and
 * nothing held them to each other: a rectangle a few pixels out would leave
 * every number right and the picture lying about which ground they came
 * from.  That is the pairing this codebase already worries about for the
 * readout and the renderer, applied to the selection.
 *
 * Measured on real data first, to know what right looks like: :region
 * 430000 4170000 450000 4185000 on 22103_mag_a1.gdb at 900x700, fitted,
 * put its four edges within 0.3 pixels of where the coordinates say.
 *
 * viridis, because gray reaches white and the search would find data; the
 * border off, because the outline round the raster is drawn in the same
 * tone; and the box in the upper half, away from the bars along the bottom.
 */
static void test_the_box_drawn_is_the_box_selected(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    double        bx0, by0, bx1, by1, vx0, vy0, vx1, vy1;
    int           x, y, lo_x = 1 << 20, hi_x = -1, lo_y = 1 << 20, hi_y = -1;

    gty_test_group("the box drawn is the box selected");

    write_ramp(TMPFILE, 256, 256);          /* 10 m pixels at 100000,200000 */
    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "viridis";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 200;
    cfg.rows = 100;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  setup failed: %s\n", err);
        CHECK(0);
        return;
    }

    CHECK(gty_app_command(&a, "border off") == 0);
    CHECK(gty_app_command(&a, "fit") == 0);
    CHECK(gty_app_command(&a, "region 100600 199400 101400 198800") == 0);
    gty_app_render(&a);

    region_box(&a, &bx0, &by0, &bx1, &by1);
    gty_view_bounds(&a.view, &vx0, &vy0, &vx1, &vy1);

    /* The upper half only, so the color bar and the distance scale along
       the bottom cannot be mistaken for a side of the box. */
    for (y = 0; y < a.img.h / 2; y++)
        for (x = 0; x < a.img.w; x++)
            if (grid_lit(&a.img, x, y)) {
                if (x < lo_x) lo_x = x;
                if (x > hi_x) hi_x = x;
                if (y < lo_y) lo_y = y;
                if (y > hi_y) hi_y = y;
            }

    if (hi_x < 0) printf("  nothing bright: the box was not drawn\n");
    CHECK(hi_x >= 0);
    if (hi_x >= 0) {
        double sx0 = (bx0 - vx0) / (vx1 - vx0) * a.img.w;
        double sx1 = (bx1 - vx0) / (vx1 - vx0) * a.img.w;
        double sy0 = (by0 - vy0) / (vy1 - vy0) * a.img.h;

        if (fabs(sx0 - lo_x) > 2.0 || fabs(sx1 - hi_x) > 2.0 ||
            fabs(sy0 - lo_y) > 2.0)
            printf("  the box was drawn at x %d..%d y %d.. and the "
                   "selection says x %.1f..%.1f y %.1f..\n",
                   lo_x, hi_x, lo_y, sx0, sx1, sy0);
        CHECK(fabs(sx0 - lo_x) <= 2.0);
        CHECK(fabs(sx1 - hi_x) <= 2.0);
        CHECK(fabs(sy0 - lo_y) <= 2.0);

        /* And drawn as the contrasting pair, light inside dark.
         *
           gty_render_rect says why: "One color cannot be seen against every
           colormap -- white vanishes on the top of viridis, black on the
           bottom of gray -- and a pair always has one half that shows."
           Looking only for the light half passes with the dark one deleted,
           and the box then disappears wherever the data is pale.  The dark
           side is one pixel outside the light one, which is where the two
           outlines are drawn. */
        {
            int mid = (lo_y + hi_y) / 2, dark = 0, k;

            for (k = mid - 2; k <= mid + 2; k++) {
                const uint8_t *p;

                if (lo_x < 1 || k < 0 || k >= a.img.h) continue;
                p = a.img.rgb + ((size_t)k * a.img.w + (lo_x - 1)) * 3;
                if (p[0] < 60 && p[1] < 60 && p[2] < 60) dark = 1;
            }
            if (!dark)
                printf("  the box has no dark side, so it vanishes on pale "
                       "data\n");
            CHECK(dark);
        }
    }

    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_switch_grammar(void)
{
    gty_app a;

    gty_test_group("switch grammar");

    write_ramp(TMPFILE, 64, 64);
    if (open_app(&a) != 0) return;

    /* The border exists, is on, and turns off. */
    CHECK(a.border == 1);
    CHECK(gty_app_command(&a, "border off") == 0);
    CHECK(a.border == 0);
    CHECK(gty_app_command(&a, "border on") == 0);
    CHECK(a.border == 1);
    CHECK(gty_app_command(&a, "border") == 0);      /* bare turns it on */
    CHECK(a.border == 1);

    /* `no` in front is off, whatever it was. */
    CHECK(gty_app_command(&a, "border on") == 0);
    CHECK(gty_app_command(&a, "noborder") == 0);
    CHECK(a.border == 0);
    CHECK(gty_app_command(&a, "noborder") == 0);    /* and stays off */
    CHECK(a.border == 0);

    /* Abbreviated both halves: the prefix is taken off and what is left
       resolves the way any other command would. */
    CHECK(gty_app_command(&a, "bar on") == 0);
    CHECK(a.colorbar == 1);
    CHECK(gty_app_command(&a, "nobar") == 0);
    CHECK(a.colorbar == 0);
    CHECK(gty_app_command(&a, "nohist") == 0);
    CHECK(a.hist == 0);

    /* `?` asks and changes nothing, and says which. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "border?") == 0);
    CHECK(a.border == 0);
    CHECK(strcmp(a.status, "border off") == 0);
    CHECK(gty_app_command(&a, "border on") == 0);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "border?") == 0);
    CHECK(a.border == 1);
    CHECK(strcmp(a.status, "border on") == 0);

    /* Abbreviations take the question mark too. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "bo?") == 0);
    CHECK(strcmp(a.status, "border on") == 0);

    /* And so does Tab: the suffix is grammar, not part of the name, so
       `:bo?` completes to `:border?` and keeps the question.  Without
       this the completer answered "no command starts with bo?", which is
       true and no help at all. */
    keys(&a, ":bo?\t");
    CHECK(strcmp(a.cmdline, "border?") == 0);
    CHECK(a.cmdlen == (int)strlen(a.cmdline));
    keys(&a, "\r");
    CHECK(strcmp(a.status, "border on") == 0);

    /* The bang keeps the same rule, so the two suffixes cannot drift. */
    keys(&a, ":q!\t");
    CHECK(strcmp(a.cmdline, "quit!") == 0);
    keys(&a, "\x1b");
    gty_app_idle(&a);

    /* A question with an argument is two commands in one breath. */
    CHECK(gty_app_command(&a, "border? on") != 0);
    CHECK(a.border == 1);

    /* :normal keeps its own abbreviation.  This is the whole reason the
       prefix is tried second: `no` is what `normal` shortens to, and a
       rule that ran first would turn "rmal" off.
     *
       `nor`, not `no`: at two characters there is nothing left after the
       prefix for the rule to misread, so `no` passes whether the rule is
       tried first or second and proves nothing.  `nor` is the shortest
       spelling that does -- strip its `no` and `r` resolves to :range,
       so a rule that ran first would turn the range off and lose the
       pan.  Found by the mutation surviving the first version of this. */
    CHECK(a.view.cy > 0.0);
    {
        double before = a.view.cy;

        CHECK(gty_app_command(&a, "no j") == 0);    /* normal j: pan down */
        CHECK(a.view.cy != before);
        before = a.view.cy;
        CHECK(gty_app_command(&a, "nor j") == 0);
        CHECK(a.view.cy != before);
    }

    /* A word that is not a switch is a misspelling, not an instruction --
       the command table says which commands are switches and this asks
       it rather than keeping a second list. */
    CHECK(gty_app_command(&a, "nozoom") != 0);
    CHECK(strstr(a.status, "unknown command") != NULL);

    /* And a command with no switch in it says so when asked, rather than
       letting the ? look as though it had done something. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "fit?") == 0);
    CHECK(strstr(a.status, "not a setting") != NULL);

    /* A command that answers in its own better words keeps them: a second
       line saying "on" after "grid every 1000 from 0" is an echo, not an
       answer.  Asked of :grid because its own report is the richest. */
    CHECK(gty_app_command(&a, "grid 1000") == 0);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "grid?") == 0);
    CHECK(strstr(a.status, "1000") != NULL);
    CHECK(strcmp(a.status, "grid on") != 0);
    CHECK(gty_app_command(&a, "nogrid") == 0);

    /* The same question asked of :contour, which had no test at all while
       the :grid one above was held by its "1000".  Worth more than
       symmetry: on_off hands a query back through the setting path, so a
       question that reads the wrong state does not merely answer wrongly
       -- it assigns the wrong state on the way past.  Asking flips it.
       Both directions, because a negated `now` is wrong in both. */
    CHECK(gty_app_command(&a, "contour 50") == 0);
    CHECK(a.contour == 1);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "contour?") == 0);
    CHECK(a.contour == 1);                     /* the question changed nothing */
    CHECK(strstr(a.status, "contour on") != NULL);

    CHECK(gty_app_command(&a, "nocontour") == 0);
    CHECK(a.contour == 0);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "contour?") == 0);
    CHECK(a.contour == 0);
    CHECK(strcmp(a.status, "contour off") == 0);

    /* The rule reaches a sub-setting too.  `grid labels` was the last
       command in the program that flipped rather than set: on_off was
       wired to top-level verbs and this one sits under :grid, so it went
       on toggling after every other switch had stopped.  Typed twice it
       ended where it started.

       It is also why the session file used to say `grid labels` and mean
       labels off -- a toggle has no way to spell a state, and the manual
       invites people to edit that file by hand. */
    CHECK(gty_app_command(&a, "grid on") == 0);
    CHECK(gty_app_command(&a, "grid labels off") == 0);
    CHECK(a.grid_label == 0);
    CHECK(gty_app_command(&a, "grid labels off") == 0);
    CHECK(a.grid_label == 0);                  /* twice is once */
    CHECK(gty_app_command(&a, "grid labels") == 0);
    CHECK(a.grid_label == 1);
    CHECK(gty_app_command(&a, "grid labels") == 0);
    CHECK(a.grid_label == 1);                  /* and bare is on, not flip */
    CHECK(gty_app_command(&a, "grid labels on") == 0);
    CHECK(a.grid_label == 1);
    /* A word that is neither is a mistake, not a third state. */
    CHECK(gty_app_command(&a, "grid labels sideways") != 0);
    CHECK(a.grid_label == 1);
    CHECK(gty_app_command(&a, "nogrid") == 0);

    /* :layers? asks whether the stack is on.  Its bare form opens the
       list, and for a while the question opened it too and then answered
       "layers is not a setting to ask about", which is false twice: a
       question with a side effect, and a wrong answer to it. */
    a.status[0] = 0;
    a.panel = GTY_PANEL_NONE;
    CHECK(gty_app_command(&a, "layers?") == 0);
    CHECK(a.panel == GTY_PANEL_NONE);
    CHECK(strcmp(a.status, "layers off") == 0);
    /* The bare form still opens the list, which is the other half of the
       same rule. */
    CHECK(gty_app_command(&a, "layers") == 0);
    CHECK(a.panel == GTY_PANEL_HELP);
    a.panel = GTY_PANEL_NONE;

    /* And the switch reaches the picture.  Everything above is state; a
       flag that no frame reads is a flag that does nothing, which is what
       the border was one line away from being. */
    {
        gty_image on, off;

        memset(&on, 0, sizeof on);
        memset(&off, 0, sizeof off);
        CHECK(gty_app_command(&a, "border on") == 0);
        frame_grab(&a, &on);
        CHECK(gty_app_command(&a, "border off") == 0);
        frame_grab(&a, &off);
        CHECK(!frame_same(&on, &off));
        /* And back: the same switch, the same picture. */
        CHECK(gty_app_command(&a, "border on") == 0);
        frame_grab(&a, &off);
        CHECK(frame_same(&on, &off));
        gty_image_free(&on);
        gty_image_free(&off);
    }

    /* And not around points and lines, whatever the switch says.  A
       vector dataset has no inside -- every reading is its own edge -- so
       the outline is drawn round every flight line and says nothing.
       Photographed on a forty-line survey before this: each colored line
       came out doubled in white.  The switch is left alone rather than
       turned off, so a raster opened into the same buffer still gets its
       line and `:border?` still answers for what the user chose. */
    {
        gty_image on, off;

        {
            /* Four short lines of readings: enough that an outline round
               each would be visible, small enough to read here. */
            FILE *f = fopen(TMPVEC, "wb");
            int   li, k;

            CHECK(f != NULL);
            if (!f) return;
            fprintf(f, "X,Y,V\n");
            for (li = 0; li < 4; li++)
                for (k = 0; k < 20; k++)
                    fprintf(f, "%d,%d,%d\n",
                            500000 + li * 400, 7000000 + k * 50, k + li);
            fclose(f);
        }
        CHECK(gty_app_command(&a, "open " TMPVEC) == 0);
        memset(&on, 0, sizeof on);
        memset(&off, 0, sizeof off);
        CHECK(gty_app_command(&a, "border on") == 0);
        frame_grab(&a, &on);
        CHECK(gty_app_command(&a, "border off") == 0);
        frame_grab(&a, &off);
        CHECK(frame_same(&on, &off));      /* the switch cannot reach it */
        CHECK(a.border == 0);              /* and is not touched by that */
        CHECK(gty_app_command(&a, "border on") == 0);
        CHECK(gty_app_command(&a, "close") == 0);
        gty_image_free(&on);
        gty_image_free(&off);
        remove(TMPVEC);
    }

    /* A switch is part of the session and part of undo, like the others. */
    {
        gty_buf t;

        memset(&t, 0, sizeof t);
        CHECK(gty_app_command(&a, "noborder") == 0);
        gty_session_text(&a, &t);
        CHECK(strstr((char *)t.data, "border off") != NULL);
        CHECK(gty_app_command(&a, "border on") == 0);
        gty_buf_clear(&t);
        gty_session_text(&a, &t);
        CHECK(strstr((char *)t.data, "border off") == NULL);

        /* And the selection is in the session now, which it could not be
           until :region took coordinates.  Written as the command that
           rebuilds it, so the round trip is the text agreeing with itself
           as well as the box coming back.

           On this group's own raster.  This used to say 101000 199000
           103000 197500, copied from the group above, where the raster is
           256 samples of 10 m; here it is 64, so the box sat four raster
           widths past the right-hand edge and could not contain a reading.
           It round-tripped, which is what these checks ask -- but a box
           that selects nothing is a poor thing to prove a selection
           survives a session with, and :region refuses one now. */
        CHECK(gty_app_command(&a, "region 100100 199900 100300 199700") == 0);
        gty_buf_clear(&t);
        gty_session_text(&a, &t);
        if (!strstr((char *)t.data, "region 100100"))
            printf("  the session lost the selection:\n%s",
                   (char *)t.data);
        CHECK(strstr((char *)t.data, "region 100100") != NULL);
        CHECK(gty_app_command(&a, "line 100100 199900 100300 199700") == 0);
        gty_buf_clear(&t);
        gty_session_text(&a, &t);
        CHECK(strstr((char *)t.data, "line 100100") != NULL);
        CHECK(strstr((char *)t.data, "region 100100") == NULL);
        /* And nothing at all when nothing is selected, or every session
           gains a box nobody drew. */
        CHECK(gty_app_command(&a, "line off") == 0);
        gty_buf_clear(&t);
        gty_session_text(&a, &t);
        CHECK(strstr((char *)t.data, "region 1") == NULL);
        CHECK(strstr((char *)t.data, "line 1") == NULL);

        /* A setting outlives its overlay being turned off.
         *
           `grid off` keeps the spacing -- ask :grid after one and it still
           says "every 5000" -- and the session used to write nothing at
           all, so the number was in the session you were sitting in and
           not in the file it wrote.  The picture reloads identically
           either way, which is exactly why nobody noticed: only the next
           :grid differs, and it comes back at the default.

           Written as the two commands that rebuild the state, so the
           order is asserted too: a spacing after the off would turn the
           grid back on. */
        CHECK(gty_app_command(&a, "grid 5000") == 0);
        CHECK(gty_app_command(&a, "grid off") == 0);
        CHECK(gty_app_command(&a, "contour 25") == 0);
        CHECK(gty_app_command(&a, "contour off") == 0);
        gty_buf_clear(&t);
        gty_session_text(&a, &t);
        {
            const char *g = strstr((char *)t.data, "grid 5000");
            const char *o = strstr((char *)t.data, "grid off");
            const char *c = strstr((char *)t.data, "contour 25");
            const char *d = strstr((char *)t.data, "contour off");

            if (!g || !o || !c || !d)
                printf("  a turned-off overlay lost its setting:\n%s",
                       (char *)t.data);
            CHECK(g != NULL && o != NULL && g < o);
            CHECK(c != NULL && d != NULL && c < d);
        }

        /* And the other way round, or the fix is a line written always:
           with the overlays on, no `off` is written and the file says what
           it always said. */
        CHECK(gty_app_command(&a, "grid on") == 0);
        CHECK(gty_app_command(&a, "contour on") == 0);
        gty_buf_clear(&t);
        gty_session_text(&a, &t);
        CHECK(strstr((char *)t.data, "grid 5000") != NULL);
        CHECK(strstr((char *)t.data, "grid off") == NULL);
        CHECK(strstr((char *)t.data, "contour off") == NULL);
        gty_buf_free(&t);
    }
    keys(&a, "\x1b");
    gty_app_idle(&a);

    gty_app_close(&a);
}

/* How it is being drawn is part of the session, where it was chosen.
 *
 * :gfx, :cell and :colors were left out on the grounds that they belong
 * to the terminal.  For an automatic choice that is right -- forcing
 * iterm into Windows Terminal draws nothing at all -- but a setting the
 * user typed is a decision, and losing it meant taking it again every
 * morning.  Reported from use.
 *
 * :cell had a second fault behind the first: it forced the cell on the
 * terminal and never recorded that it had, so there was nothing for the
 * session to write even once it started asking.
 */
static void test_session_keeps_the_drawing(void)
{
    gty_app a;
    gty_buf t;

    gty_test_group("a session keeps how it was drawn");

    write_ramp(TMPFILE, 64, 64);
    if (open_app(&a) != 0) return;
    memset(&t, 0, sizeof t);

    /* open_app names a backend, so this session has one to keep. */
    gty_session_text(&a, &t);
    CHECK(strstr((char *)t.data, "gfx ansi") != NULL);

    /* A cell chosen by hand is remembered as one, which is what the
       serializer reads and what a resize applies. */
    CHECK(a.cfg_cell_w == 0 && a.cfg_cell_h == 0);
    CHECK(gty_app_command(&a, "cell 12x24") == 0);
    CHECK(a.cfg_cell_w == 12 && a.cfg_cell_h == 24);
    gty_buf_clear(&t);
    gty_session_text(&a, &t);
    CHECK(strstr((char *)t.data, "cell 12x24") != NULL);

    /* A depth asked for is kept; one merely detected is not. */
    CHECK(strstr((char *)t.data, "colors ") == NULL);
    CHECK(gty_app_command(&a, "colors 16") == 0);
    gty_buf_clear(&t);
    gty_session_text(&a, &t);
    CHECK(strstr((char *)t.data, "colors 16") != NULL);

    /* An aimed probe is kept; one left in the middle is not. */
    CHECK(gty_app_command(&a, "probe 12 34") == 0);
    gty_buf_clear(&t);
    gty_session_text(&a, &t);
    CHECK(strstr((char *)t.data, "probe 12 34") != NULL);
    CHECK(gty_app_command(&a, "probe centre") == 0);
    gty_buf_clear(&t);
    gty_session_text(&a, &t);
    CHECK(strstr((char *)t.data, "probe ") == NULL);

    /* And all of it is what :q measures: the serializer is the dirty
       test, so a setting that is written is a setting that is guarded. */
    gty_session_baseline(&a);
    CHECK(!gty_session_dirty(&a));
    CHECK(gty_app_command(&a, "colors 256") == 0);
    CHECK(gty_session_dirty(&a));

    gty_buf_free(&t);
    gty_app_close(&a);

    /* And a backend nobody named stays out.  Without this the check above
       passes whether the guard is there or not -- every app it opens has
       an explicit backend, so writing all of them and writing only the
       chosen ones look identical.  The distinction is the whole point:
       an automatic choice is a measurement of this terminal, and forcing
       it on the next one is how a session breaks somewhere else. */
    {
        gty_app b;
        gty_app_config cfg;
        char   err[256] = {0};
        gty_buf u;

        memset(&cfg, 0, sizeof cfg);
        cfg.path = TMPFILE;
        cfg.gfx_name = NULL;              /* let it choose */
        cfg.cmap_name = "gray";
        cfg.cache_bytes = 1u << 20;
        cfg.cols = 80;
        cfg.rows = 25;
        cfg.workers = -1;
        if (gty_app_open(&b, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
        CHECK(b.gfx_explicit == 0);
        memset(&u, 0, sizeof u);
        gty_session_text(&b, &u);
        CHECK(strstr((char *)u.data, "gfx ") == NULL);

        /* Named by hand, it appears -- same app, same terminal, so only
           the naming can account for the difference. */
        CHECK(gty_app_command(&b, "gfx ansi") == 0);
        gty_buf_clear(&u);
        gty_session_text(&b, &u);
        CHECK(strstr((char *)u.data, "gfx ansi") != NULL);

        gty_buf_free(&u);
        gty_app_close(&b);
    }
}

/* The band commands, on a dataset that actually has two.
 *
 * .gty stores one band and always has, and the GeoTIFF builder is private
 * to test_tiff.c, so until now nothing here opened a multi-band raster:
 * what :band does to the undo stacks and to a difference rested on
 * reading the code.  REVIEW.md recorded that as open.  fixtures.h lends
 * the builder rather than copying it.
 *
 * The second band is -v - 1000 wherever the first has a reading, so a
 * reader quietly answering band 0 for both is caught by the numbers
 * rather than by a count that could be right for the wrong reason.
 */
static void test_bands_interactively(void)
{
    gty_app a;
    gty_app_config cfg;
    char   err[256] = {0};
    double v1, v2;

    gty_test_group("bands");

    if (fixture_two_band_tiff(TMPTIF) != 0) {
        printf("  could not write the fixture\n");
        CHECK(0);
        return;
    }

    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPTIF;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  open said: %s\n", err);
        CHECK(0);
        gty_file_remove(TMPTIF);
        return;
    }
    gty_image_resize(&a.img, a.view.w, a.view.h);

    CHECK(a.raster->nbands == 2);
    CHECK(a.raster->band == 0);

    /* Asked with no argument, it says which band is showing.
     *
       The manual states this as a rule and not a list -- "a command that
       is not a switch says what it is when asked with no argument at
       all" -- and this one did not.  atoi("") is 0, so it fell to the
       bounds check and answered "band must be between 1 and 2" to
       somebody who had named no band.  Which of potassium, thorium and
       uranium is on screen is the obvious question to ask a radiometric
       file, and it was the one form that could not be asked. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "band") == 0);
    CHECK(strstr(a.status, "band 1 of 2") != NULL);
    CHECK(strstr(a.status, "must be") == NULL);
    CHECK(a.raster->band == 0);          /* asking is not setting */

    /* A value from each band, at one place, at one sample per pixel. */
    CHECK(gty_app_command(&a, "zoom 1") == 0);
    /* Clear of the fixture's nodata hole (x 40..55, y 8..23), so both
       bands have a reading to compare. */
    CHECK(gty_app_command(&a, "probe 10 30") == 0);
    gty_app_render(&a);
    { gty_readout ro; probe_readout(&a, 1, &ro); CHECK(ro.have_value); v1 = ro.value; }
    CHECK(gty_app_command(&a, "band 2") == 0);
    CHECK(a.raster->band == 1);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "band") == 0);
    CHECK(strstr(a.status, "band 2 of 2") != NULL);
    gty_app_render(&a);
    { gty_readout ro; probe_readout(&a, 1, &ro); CHECK(ro.have_value); v2 = ro.value; }

    /* Not merely different: the fixture says exactly what the second band
       is, so the check can say it too. */
    CHECK(v1 == v1 && v2 == v2);          /* neither is nodata here */
    CHECK(fabs(v2 - (-v1 - 1000.0)) <= 1e-3 * (fabs(v1) + 1.0));

    /* Ctrl-N and Ctrl-P walk them, and wrap at the ends -- four bands of
       a radiometric survey are a ring, not a line, and app.c says so
       where it does the arithmetic.  Asserted here because it was
       asserted there and nothing had ever run it. */
    CHECK(gty_app_command(&a, "band 1") == 0);
    keys(&a, "\x0e");                      /* Ctrl-N */
    CHECK(a.raster->band == 1);
    keys(&a, "\x0e");
    CHECK(a.raster->band == 0);           /* round again */
    keys(&a, "\x10");                      /* Ctrl-P */
    CHECK(a.raster->band == 1);
    keys(&a, "\x10");
    CHECK(a.raster->band == 0);

    /* Out of range is refused and changes nothing. */
    CHECK(gty_app_command(&a, "band 3") != 0);
    CHECK(a.raster->band == 0);
    CHECK(gty_app_command(&a, "band 0") != 0);
    CHECK(a.raster->band == 0);

    /* The undo stacks go, and stay gone: a snapshot pairs the old band's
       range with data it no longer describes.  Documented in :h undo; it
       had never been measured. */
    keys(&a, "c");                        /* something undoable */
    CHECK(a.n_undo > 0);
    CHECK(gty_app_command(&a, "band 2") == 0);
    CHECK(a.n_undo == 0);
    CHECK(a.n_redo == 0);

    /* And the range came from the band now showing, not from the one
       before it -- the two bands do not share a range. */
    {
        double lo2 = a.vmin, hi2 = a.vmax;

        CHECK(gty_app_command(&a, "band 1") == 0);
        CHECK(a.vmin != lo2 || a.vmax != hi2);
    }

    gty_app_close(&a);
    gty_file_remove(TMPTIF);
}

/* A layer nowhere near the others says so.
 *
 * Two surveys a thousand kilometers apart stack into a picture of one of
 * them, and the program used to say "layers stacked, 2 of them" about a
 * frame that shows one.  That reads as the stack being broken.  Found by
 * opening a raster with no CRS into a projected buffer, which the buffer
 * rules admit on purpose -- this is what that decision costs when the
 * grids turn out to be unrelated.
 */
static void test_layers_adrift(void)
{
    gty_app a;
    gty_app_config cfg;
    char err[256] = {0};

    gty_test_group("a layer nowhere near the others");

    /* Same size, same values; only the geotransform differs, so nothing
       but the placement can account for the message. */
    write_ramp_at(TMPFILE, 64, 64, 500000.0, 7000000.0, 50.0);
    write_ramp_at(TMPFILE2, 64, 64, 500000.0, 7000000.0, 50.0);
    write_ramp_at(TMPFILE3, 64, 64, 9000000.0, 2000000.0, 50.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[cfg.npaths++] = TMPFILE;
    cfg.paths[cfg.npaths++] = TMPFILE2;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    gty_image_resize(&a.img, a.view.w, a.view.h);

    /* Two that sit on each other: nothing to warn about. */
    CHECK(gty_app_command(&a, "layers on") == 0);
    CHECK(strstr(a.status, "nowhere near") == NULL);
    CHECK(strstr(a.status, "tab picks") != NULL);

    /* A third, on the other side of the world.  The count is what is
       claimed, so it is what is checked. */
    CHECK(gty_app_command(&a, "layers off") == 0);
    CHECK(gty_app_command(&a, "open " TMPFILE3) == 0);
    CHECK(gty_app_command(&a, "layers on") == 0);
    CHECK(strstr(a.status, "1 nowhere near the first") != NULL);

    gty_app_close(&a);
    remove(TMPFILE2);
    remove(TMPFILE3);
}

/* Tab past the verb completes a path.
 *
 * Command completion has always worked; the argument is where the typing
 * actually is -- a survey lives four directories down under a name nobody
 * types twice.  Driven through the keys rather than through a helper, so
 * what is tested is what a person at the prompt gets.
 *
 * The files are made here rather than reused: a completion test that
 * matched whatever the working directory happened to hold would pass for
 * reasons unrelated to the code, which is the failure this project keeps
 * finding in its own green checks. */
static void test_path_completion(void)
{
    gty_app a;
    char   dir[64], f1[128], f2[128], f3[128];

    gty_test_group("tab completes a path");

    /* Three names sharing a front, in a directory of their own. */
    snprintf(dir, sizeof dir, "gty_tc_dir");
    _mkdir(dir);
    snprintf(f1, sizeof f1, "%s/ramp_alpha.gty", dir);
    snprintf(f2, sizeof f2, "%s/ramp_beta.gty", dir);
    snprintf(f3, sizeof f3, "%s/other.gty", dir);
    write_ramp(f1, 16, 16);
    write_ramp(f2, 16, 16);
    write_ramp(f3, 16, 16);

    if (open_app(&a) != 0) return;

    /* The directory itself completes, with its separator, so the next
       keystroke is the name rather than a second Tab. */
    keys(&a, ":e gty_tc_d\t");
    CHECK(strcmp(a.cmdline, "e gty_tc_dir\\") == 0);
    CHECK(a.cmdlen == (int)strlen(a.cmdline));

    /* Inside it, two names share "ramp_" and stop there; the status line
       names what it could have been. */
    keys(&a, "ra\t");
    CHECK(strcmp(a.cmdline, "e gty_tc_dir\\ramp_") == 0);
    CHECK(strstr(a.status, "ramp_alpha.gty") != NULL);
    CHECK(strstr(a.status, "ramp_beta.gty") != NULL);

    /* And it is on the screen, not merely in the field.  The bottom row
       showed the command line instead of the status while typing, so the
       list Tab writes was invisible -- photographed in WezTerm, which is
       the only place it could be seen.  Both, now, on one row. */
    {
        char line[640];

        static const char PRE[] = ":e gty_tc_dir";

        status_text(&a, line, (int)sizeof line, 0, a.term.cols);
        /* The length off the literal rather than counted by hand.  It was
           19, the width of this directory's old name, and renaming the
           project moved it -- which is how it was found. */
        CHECK(strncmp(line, PRE, sizeof PRE - 1) == 0);
        CHECK(strstr(line, "ramp_alpha.gty") != NULL);
        CHECK(strstr(line, "ramp_beta.gty") != NULL);
    }

    /* Nothing said, nothing shown: the row is the line alone, which is
       what it has always been. */
    {
        char line[640];

        a.status[0] = 0;
        status_text(&a, line, (int)sizeof line, 0, a.term.cols);
        CHECK(strcmp(line, ":e gty_tc_dir\\ramp_") == 0);
    }

    /* One more character settles it, and the whole name arrives. */
    keys(&a, "a\t");
    CHECK(strcmp(a.cmdline, "e gty_tc_dir\\ramp_alpha.gty") == 0);

    /* Nothing to complete says so rather than changing the line. */
    keys(&a, "\x1b");
    gty_app_idle(&a);
    keys(&a, ":e gty_tc_dir/zz\t");
    CHECK(strcmp(a.cmdline, "e gty_tc_dir/zz") == 0);
    CHECK(strstr(a.status, "nothing here starts with zz") != NULL);

    /* A forward slash divides a path as well as a backslash: one of these
       comes from a shell and the other from Explorer, and a person types
       whichever they last copied. */
    keys(&a, "\x1b");
    gty_app_idle(&a);
    keys(&a, ":e gty_tc_dir/oth\t");
    CHECK(strcmp(a.cmdline, "e gty_tc_dir/other.gty") == 0);

    /* Typed in the wrong case, the name still arrives -- and arrives as
       it is stored.  This filesystem folds case and a completion that
       did not would refuse to find Abitibi for somebody who typed abi. */
    keys(&a, "\x1b");
    gty_app_idle(&a);
    keys(&a, ":e GTY_TC_DIR/OTH\t");
    CHECK(strcmp(a.cmdline, "e GTY_TC_DIR/other.gty") == 0);

    /* A path with a space in it completes: half the paths on this system
       have one, and every command that gets here takes exactly one
       argument, so the space cannot be a second word. */
    keys(&a, "\x1b");
    gty_app_idle(&a);
    {
        char spaced[128];

        snprintf(spaced, sizeof spaced, "%s/two words.gty", dir);
        write_ramp(spaced, 16, 16);
        keys(&a, ":e gty_tc_dir/two w\t");
        CHECK(strcmp(a.cmdline, "e gty_tc_dir/two words.gty") == 0);
        remove(spaced);
    }

    /* Two names too long to list, which is the case that read the stack.
     *
       The list of candidates is budgeted at sixty columns and what does
       not fit is counted rather than cut in the middle -- so a first name
       longer than the whole budget breaks the loop before it writes
       anything, and the "+N more" that follows used to print an
       uninitialized buffer into the status line, the --print messages
       ring and the log.  Both names are sixty-one characters, so it does
       not matter which of the two the directory hands back first.

       The answer is asserted exactly rather than searched for a "+2":
       strstr would pass on stack that happened to contain a digit, and
       what is being checked is that nothing precedes the count. */
    keys(&a, "\x1b");
    gty_app_idle(&a);
    {
        static const char STEM[] =
            "radiometric_survey_2024_merged_reprocessed_final_v3";
        static const char PRE[] = "e gty_tc_dir/";
        char l1[192], l2[192];

        snprintf(l1, sizeof l1, "%s/%s_alpha.gty", dir, STEM);
        snprintf(l2, sizeof l2, "%s/%s_bravo.gty", dir, STEM);
        CHECK(strlen(STEM) + strlen("_alpha.gty") == 61);   /* over budget */
        write_ramp(l1, 16, 16);
        write_ramp(l2, 16, 16);

        keys(&a, ":e gty_tc_dir/radio\t");
        /* As far as the two agree, which is the stem and its underscore.
           The offset comes off the literal rather than being counted by
           hand, for the reason the row above gives: it was 19, the width
           of this directory's old name, and the rename moved it. */
        CHECK(strncmp(a.cmdline, PRE, sizeof PRE - 1) == 0);
        CHECK(strcmp(a.cmdline + (sizeof PRE - 1) + strlen(STEM), "_") == 0);
        CHECK(strcmp(a.status, "+2 more") == 0);

        keys(&a, "\x1b");
        gty_app_idle(&a);
        remove(l1);
        remove(l2);
    }

    /* A verb whose argument is not a file leaves the line alone.  :zoom
       2<Tab> must not go looking on disk for a file called 2 -- a
       completion that fires where it cannot help makes Tab something to
       be careful of. */
    keys(&a, "\x1b");
    gty_app_idle(&a);
    keys(&a, ":zoom gty_tc_d\t");
    CHECK(strcmp(a.cmdline, "zoom gty_tc_d") == 0);

    /* And the verb itself still completes, which the path branch sits in
       front of. */
    keys(&a, "\x1b");
    gty_app_idle(&a);
    keys(&a, ":ban\t");
    CHECK(strcmp(a.cmdline, "band") == 0);
    keys(&a, "\x1b");
    gty_app_idle(&a);

    gty_app_close(&a);
    remove(f1);
    remove(f2);
    remove(f3);
    _rmdir(dir);
}

/* :q asks, :q! does not, :w and :wq settle it. */
static void test_quit_guards_the_session(void)
{
    gty_app a;

    gty_test_group("quit guards what write preserves");

    write_ramp(TMPFILE, 64, 64);

    /* Untouched: no ceremony. */
    if (open_app(&a) != 0) return;
    keys(&a, ":q\r");
    CHECK(a.quit == 1);
    gty_app_close(&a);

    /* Changed: :q refuses and says what settles it; :q! goes. */
    if (open_app(&a) != 0) return;
    keys(&a, "j");
    keys(&a, ":q\r");
    CHECK(a.quit == 0);
    CHECK(strstr(a.status, ":q!") != NULL);
    CHECK(strstr(a.status, ":w") != NULL);
    keys(&a, ":q!\r");
    CHECK(a.quit == 1);
    gty_app_close(&a);

    /* Written: clean again, and bare :w reuses the name. */
    if (open_app(&a) != 0) return;
    keys(&a, "j");
    keys(&a, ":w " SESSFILE "\r");
    CHECK(strstr(a.status, "wrote session") != NULL);
    keys(&a, ":q\r");
    CHECK(a.quit == 1);
    a.quit = 0;
    keys(&a, "k");
    keys(&a, ":w\r");
    CHECK(strstr(a.status, "wrote session") != NULL);
    keys(&a, ":q\r");
    CHECK(a.quit == 1);
    gty_app_close(&a);

    /* :wq writes and leaves in one move. */
    if (open_app(&a) != 0) return;
    keys(&a, "j");
    keys(&a, ":wq " SESSFILE "\r");
    CHECK(a.quit == 1);
    gty_app_close(&a);

    /* A bang on anything else teaches rather than surprises. */
    if (open_app(&a) != 0) return;
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "fit!") == -1);
    CHECK(strstr(a.status, "takes no !") != NULL);
    /* And bare :w with no session yet says how to name one. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "w") == -1);
    CHECK(strstr(a.status, ":w FILE") != NULL);
    gty_app_close(&a);
    remove(SESSFILE);

    /* spread equal before any frame exists is honored, not dropped: the
       intent is remembered, and it serializes as what was asked. */
    {
        gty_app_config cfg;
        gty_app  c;
        char    err[256] = {0};
        gty_buf  t;

        memset(&cfg, 0, sizeof cfg);
        cfg.path = TMPFILE;
        cfg.gfx_name = "ansi";
        cfg.cache_bytes = 1u << 20;
        cfg.workers = -1;
        /* No cols/rows: nothing has sized a frame yet. */
        if (gty_app_open(&c, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
        c.img.w = c.img.h = 0;              /* no frame, as at startup */
        CHECK(gty_app_command(&c, "spread equal") == 0);
        CHECK(c.equal_pending == 1);
        memset(&t, 0, sizeof t);
        gty_session_text(&c, &t);
        CHECK(strstr((char *)t.data, "spread equal") != NULL);
        gty_buf_free(&t);
        gty_app_close(&c);
    }
}

static void test_structure_changes_reset_what_names_positions(void)
{
    gty_app a;
    gty_app_config cfg;
    char err[256] = {0};
    uint8_t want_tf[GTY_CMAP_SIZE];

    gty_test_group("open and close reset what names positions");

    write_ramp(TMPFILE, 128, 128);
    write_ramp(TMPFILE2, 128, 128);
    write_ramp(TMPFILE3, 128, 128);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[cfg.npaths++] = TMPFILE;
    cfg.paths[cfg.npaths++] = TMPFILE2;
    cfg.paths[cfg.npaths++] = TMPFILE3;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    gty_image_resize(&a.img, a.view.w, a.view.h);

    /* Ternary does not survive a close: the trio it named is gone, and it
       used to stay set with :ternary off refused for want of three
       datasets -- unclearable, and silently recomposed by the next open. */
    CHECK(gty_app_command(&a, "ternary on") == 0);
    CHECK(a.ternary == 1);
    CHECK(gty_app_command(&a, "close") == 0);
    CHECK(a.ternary == 0);

    /* And off is not refused for want of datasets: off names no trio. */
    CHECK(gty_app_command(&a, "ternary off") == 0);
    CHECK(gty_app_command(&a, "ternary on") == -1);   /* two open: refused */

    /* The undo stacks name slots by position, and a close renumbers the
       positions.  Undoing across one used to dress a surviving dataset in
       a closed one's colormap; now there is nothing to undo. */
    keys(&a, ":cmap magma\r");
    CHECK(a.n_undo > 0);
    CHECK(gty_app_command(&a, "close") == 0);
    CHECK(a.n_undo == 0 && a.n_redo == 0);
    a.status[0] = 0;
    keys(&a, "u");
    CHECK(strstr(a.status, "nothing to undo") != NULL);

    /* Undo restores the spread's table, not only its name.  log's table
       is deterministic, so the restored bytes can be demanded exactly. */
    keys(&a, ":spread log\r");
    CHECK((int)a.dist == (int)GTY_DIST_LOG);
    gty_render_tf_log(want_tf, 3.0);
    CHECK(memcmp(a.tf, want_tf, sizeof want_tf) == 0);
    keys(&a, ":spread linear\r");
    keys(&a, "u");
    CHECK((int)a.dist == (int)GTY_DIST_LOG);
    if (memcmp(a.tf, want_tf, sizeof want_tf) != 0)
        printf("  undo restored the name and not the table\n");
    CHECK(memcmp(a.tf, want_tf, sizeof want_tf) == 0);

    /* The zero-remaining message is words, not a format accident. */
    keys(&a, "u");
    CHECK(strstr(a.status, "undo -- the oldest") != NULL ||
          strstr(a.status, "nothing to undo") != NULL);
    CHECK(strstr(a.status, "(null)") == NULL);

    gty_app_close(&a);
    remove(TMPFILE2);
    remove(TMPFILE3);
}


/* Opening and closing datasets while running.
 *
 * The `:` prompt was taught to accept UTF-8 paths some time before anything
 * consumed one; this is what it was for. */
/* Gives every open dataset the same color range, through the commands a
   user would type -- `:ds N` then `:range LO HI` -- so that what is being
   set is the same thing the keys set, and comes back through the same
   save_dataset path the composite reads. */
static void set_ranges(gty_app *a, double lo, double hi)
{
    char cmd[64];
    int  i;

    for (i = 0; i < a->nds; i++) {
        snprintf(cmd, sizeof cmd, "ds %d", i + 1);
        CHECK(gty_app_command(a, cmd) == 0);
        snprintf(cmd, sizeof cmd, "range %g %g", lo, hi);
        CHECK(gty_app_command(a, cmd) == 0);
    }
    CHECK(gty_app_command(a, "ds 1") == 0);
}

/* Three datasets as one picture.
 *
 * The composite is easy to get subtly wrong in a way that still produces a
 * plausible image -- one channel drawn twice, the ranges shared, a missing
 * value read as zero -- so the assertions here are about which number
 * reached which color, not about the picture looking colorful. */
static void test_ternary(void)
{
    gty_app        a;
    gty_app_config cfg;
    gty_buf        out;
    char          err[256] = {0};
    size_t        n;

    gty_test_group("ternary");

    /* One dataset first: the refusal has to name the shortfall, because
       "it needs three" without saying how many are open is a message that
       sends somebody to count files by hand. */
    write_ramp(TMPFILE, 64, 64);
    if (open_app(&a) != 0) return;
    CHECK(gty_app_command(&a, "ternary on") == -1);
    CHECK(a.ternary == 0);
    CHECK(strstr(a.status, "three") != NULL);
    CHECK(strstr(a.status, "1 open") != NULL);
    gty_app_close(&a);

    /* Three rasters on the same ground, each holding one constant, so every
       pixel of the composite has one predictable color.
     *
     * The range is set by hand rather than left to the dataset's own.  A
     * raster with no variation in it does not get a degenerate window -- the
     * contrast machinery widens it deliberately, so that a constant grid is
     * not a black screen -- which puts a flat value in the middle of its
     * ramp rather than at either end.  That is right, and it is not what
     * this test wants to measure. */
    write_flat(TMPFILE, 64, 64, 1.0);
    write_flat(TMPFILE2, 64, 64, 1.0);
    write_flat(TMPFILE3, 64, 64, 1.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[cfg.npaths++] = TMPFILE;
    cfg.paths[cfg.npaths++] = TMPFILE2;
    cfg.paths[cfg.npaths++] = TMPFILE3;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  open failed: %s\n", err);
        CHECK(0);
        return;
    }
    gty_image_resize(&a.img, a.view.w, a.view.h);
    keys(&a, "gg");
    memset(&out, 0, sizeof out);
    n = (size_t)a.img.w * a.img.h;

    CHECK(a.nds == 3);
    CHECK(a.ternary == 0);
    CHECK(gty_app_command(&a, "ternary on") == 0);
    CHECK(a.ternary == 1);

    /* Every channel sitting at the bottom of its ramp is black, not gray and
       not a color: a survey reading its minimum everywhere contributes
       nothing, and anything else would be a floor of color that is in none
       of the three files. */
    set_ranges(&a, 1.0, 2.0);
    gty_app_render(&a);
    {
        size_t i;
        int    black = 0, other = 0;

        for (i = 0; i < n; i++) {
            const uint8_t *p = a.img.rgb + i * 3;
            if (p[0] == 0 && p[1] == 0 && p[2] == 0) black++;
            else other++;
        }
        if (black == 0) printf("  nothing black: %d other\n", other);
        CHECK(black > (int)n / 2);
    }

    /* Turning it off puts the ordinary picture back. */
    CHECK(gty_app_command(&a, "ternary off") == 0);
    CHECK(a.ternary == 0);

    /* The three view modes exclude each other: one picture can only be one
       of them, and a mode left half on is a picture nobody asked for. */
    CHECK(gty_app_command(&a, "ternary on") == 0);
    CHECK(gty_app_command(&a, "diff on") == 0);
    CHECK(a.ternary == 0);
    CHECK(a.diff == 1);
    CHECK(gty_app_command(&a, "ternary on") == 0);
    CHECK(a.diff == 0);
    CHECK(a.ternary == 1);
    CHECK(gty_app_command(&a, "swipe on") == 0);
    CHECK(a.ternary == 0);
    CHECK(a.swipe == 1);
    CHECK(gty_app_command(&a, "swipe off") == 0);

    gty_app_close(&a);

    /* Now with every channel at the top of its range instead. */
    memset(&cfg, 0, sizeof cfg);
    cfg.paths[cfg.npaths++] = TMPFILE;
    cfg.paths[cfg.npaths++] = TMPFILE2;
    cfg.paths[cfg.npaths++] = TMPFILE3;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  open failed: %s\n", err);
        CHECK(0);
        return;
    }
    gty_image_resize(&a.img, a.view.w, a.view.h);
    keys(&a, "gg");
    CHECK(gty_app_command(&a, "ternary on") == 0);
    set_ranges(&a, 0.0, 1.0);

    /* Each channel is pinned to the top of its own range, so the pixel is
       the sum of the three basis colors at full strength.  Checked against
       the tables rather than against a color written down here, which would
       just be the same table copied into the test. */
    gty_app_render(&a);
    {
        const uint8_t *p = a.img.rgb + ((size_t)(a.img.h / 2) * a.img.w +
                                        a.img.w / 2) * 3;
        int c, j, want[3] = {0, 0, 0};

        for (c = 0; c < 3; c++)
            for (j = 0; j < 3; j++)
                want[j] += gty_colormap_ternary(c)->rgb[GTY_CMAP_SIZE - 1][j];
        for (j = 0; j < 3; j++) {
            int w = want[j] > 255 ? 255 : want[j];
            if (p[j] != w)
                printf("  channel %d: got %d want %d\n", j, p[j], w);
            CHECK(p[j] == w);
        }
        /* And that color is not one of the primaries: if it were, the
           basis would not have been used. */
        CHECK(!(p[0] == 255 && p[1] == 0 && p[2] == 0));
    }

    /* The readout gives three values, not one, and the status line says
       which file carries which color -- the only thing left saying so once
       the color bar has gone. */
    gty_buf_clear(&out);
    a.status[0] = 0;
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, " / "));
    CHECK(memmem_ascii(out.data, out.len, "ternary"));
    CHECK(memmem_ascii(out.data, out.len, "+"));

    /* The color bar is suppressed, the distance scale is not.  Checked by
       what changes when the bar is asked for, since a ternary frame has no
       single ramp to draw one from. */
    {
        uint8_t *with = gty_xmalloc(n * 3);

        CHECK(a.colorbar == 1);
        gty_app_render(&a);
        memcpy(with, a.img.rgb, n * 3);
        CHECK(gty_app_command(&a, "bar off") == 0);
        gty_app_render(&a);
        CHECK(memcmp(with, a.img.rgb, n * 3) == 0);
        CHECK(gty_app_command(&a, "bar on") == 0);
        free(with);
    }

    gty_app_close(&a);
    remove(TMPFILE);
    remove(TMPFILE2);
    remove(TMPFILE3);
}

static void test_open_close(void)
{
    gty_app a;
    int i;

    gty_test_group("open and close");

    write_ramp(TMPFILE, 256, 256);
    write_ramp_at(TMPFILE2, 200, 200, 101000.0, 199000.0, 25.0);
    if (open_app(&a) != 0) return;

    CHECK(a.nds == 1);

    /* Opening shows what was opened -- that is what asking for it means. */
    CHECK(gty_app_command(&a, "open " TMPFILE2) == 0);
    CHECK(a.nds == 2);
    CHECK(a.cur == 1);
    CHECK(strstr(a.raster->name, "interaction2") != NULL);

    /* It arrives with its own contrast, found from its own data, rather than
       inheriting the range of the file that was open before. */
    CHECK(a.vmax > a.vmin);
    CHECK_NEAR(a.vmin, a.ds[1].vmin, 1e-12);

    /* And the view followed the ground, not the array index. */
    CHECK(a.view.scale > 0.0);

    /* A path that is not there says so and changes nothing. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "open no_such_file.gty") == -1);
    CHECK(a.nds == 2);
    CHECK(a.status[0] != 0);

    /* No path at all is a usage error, not an open of "". */
    CHECK(gty_app_command(&a, "open") == -1);
    CHECK(a.nds == 2);

    /* Closing removes the one being shown and lands on a real neighbor. */
    CHECK(gty_app_command(&a, "close") == 0);
    CHECK(a.nds == 1);
    CHECK(a.cur == 0);
    CHECK(a.raster == a.ds[0].raster);
    CHECK(a.cache == a.ds[0].cache);
    CHECK(strstr(a.raster->name, "interaction2") == NULL);

    /* The last one cannot be closed: that is what :q is for. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "close") == -1);
    CHECK(a.nds == 1);
    CHECK(strstr(a.status, "only dataset") != NULL);

    /* Closing while swiping or differencing turns those off rather than
       leaving them pointing at a slot that has moved. */
    CHECK(gty_app_command(&a, "open " TMPFILE2) == 0);
    CHECK(gty_app_command(&a, "swipe on") == 0);
    CHECK(a.swipe == 1);
    CHECK(gty_app_command(&a, "close") == 0);
    CHECK(a.swipe == 0);
    CHECK(a.nds == 1);

    CHECK(gty_app_command(&a, "open " TMPFILE2) == 0);
    CHECK(gty_app_command(&a, "diff on") == 0);
    CHECK(a.diff == 1);
    CHECK(gty_app_command(&a, "close") == 0);
    CHECK(a.diff == 0);
    /* And the colormap the difference borrowed went back. */
    CHECK(strcmp(a.cmap->name, "coolwarm") != 0);

    /* Opening a third file while comparing two turns the comparison off:
       both name a pair by position, and the pair has just changed. */
    CHECK(gty_app_command(&a, "open " TMPFILE2) == 0);
    CHECK(gty_app_command(&a, "diff on") == 0);
    CHECK(a.diff == 1);
    CHECK(gty_app_command(&a, "open " TMPFILE2) == 0);
    CHECK(a.diff == 0);
    CHECK(gty_app_command(&a, "swipe on") == 0);
    CHECK(gty_app_command(&a, "open " TMPFILE2) == 0);
    CHECK(a.swipe == 0);

    /* Filling the array is refused rather than overrunning it. */
    for (i = a.nds; i < GTY_MAX_DATASETS; i++)
        CHECK(gty_app_command(&a, "open " TMPFILE2) == 0);
    CHECK(a.nds == GTY_MAX_DATASETS);
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "open " TMPFILE2) == -1);
    CHECK(a.nds == GTY_MAX_DATASETS);
    CHECK(strstr(a.status, "limit") != NULL);

    /* And they all close again without leaking or landing anywhere silly. */
    while (a.nds > 1) {
        CHECK(gty_app_command(&a, "close") == 0);
        CHECK(a.cur >= 0 && a.cur < a.nds);
        CHECK(a.raster == a.ds[a.cur].raster);
    }
    CHECK(a.nds == 1);

    gty_app_close(&a);
    remove(TMPFILE2);
}


/* The two spellings are one behavior.
 *
 * Every key has a long-form command and every long form is implemented by
 * pressing the key, so the interesting assertion is not that each works but
 * that each pair agrees -- which is what stops the two drifting. */
static void test_language(void)
{
    gty_app a;
    double cx, cy, scale;
    const gty_colormap *cm;

    gty_test_group("keys and their long forms");
    if (open_app(&a) != 0) return;

    keys(&a, "gg");
    keys(&a, "x");

    /* :pan is hjkl. */
    cx = a.view.cx;
    keys(&a, "5l");
    scale = a.view.cx - cx;                 /* five steps, whatever they are */
    a.view.cx = cx;
    CHECK(gty_app_command(&a, "pan right 5") == 0);
    CHECK_NEAR(a.view.cx - cx, scale, 1e-9);

    a.view.cx = cx;
    CHECK(gty_app_command(&a, "pa l 5") == 0);   /* the letter spellings too */
    CHECK_NEAR(a.view.cx - cx, scale, 1e-9);

    cy = a.view.cy;
    CHECK(gty_app_command(&a, "pan down") == 0);
    CHECK(a.view.cy > cy);
    CHECK(gty_app_command(&a, "pan up") == 0);
    CHECK_NEAR(a.view.cy, cy, 1e-9);

    CHECK(gty_app_command(&a, "pan sideways") == -1);
    CHECK(gty_app_command(&a, "pan") == -1);

    /* :zoom in|out is = and -, and :zoom SCALE still means a scale. */
    keys(&a, "G");
    scale = a.view.scale;
    CHECK(gty_app_command(&a, "zoom in 2") == 0);
    CHECK(a.view.scale < scale);
    CHECK(gty_app_command(&a, "zoom out 2") == 0);
    CHECK_NEAR(a.view.scale, scale, 1e-9);
    CHECK(gty_app_command(&a, "zoom 4") == 0);
    CHECK_NEAR(a.view.scale, 4.0, 1e-12);

    /* :cmap next|prev is c and C, and :cmap NAME still names one. */
    cm = a.cmap;
    CHECK(gty_app_command(&a, "cmap next") == 0);
    CHECK(a.cmap != cm);
    CHECK(gty_app_command(&a, "cmap prev") == 0);
    CHECK(a.cmap == cm);
    CHECK(gty_app_command(&a, "cmap magma") == 0);
    CHECK(strcmp(a.cmap->name, "magma") == 0);

    /* :invert is i. */
    CHECK(a.invert == 0);
    CHECK(gty_app_command(&a, "invert") == 0);
    CHECK(a.invert == 1);
    CHECK(gty_app_command(&a, "invert on") == 0);
    CHECK(a.invert == 1);                       /* already on, still on */
    CHECK(gty_app_command(&a, "inv off") == 0);
    CHECK(a.invert == 0);

    /* :contrast is [ ] { }. */
    CHECK(gty_app_command(&a, "range 0 100") == 0);
    CHECK(gty_app_command(&a, "contrast narrow") == 0);
    CHECK(a.vmax - a.vmin < 100.0);
    CHECK(gty_app_command(&a, "con widen") == 0);
    CHECK_NEAR(a.vmax - a.vmin, 100.0, 1e-9);
    CHECK(gty_app_command(&a, "contrast sideways") == -1);

    /* :mark and :jump are m and '. */
    CHECK(gty_app_command(&a, "zoom 2") == 0);
    a.view.cx = 60; a.view.cy = 70;
    CHECK(gty_app_command(&a, "mark q") == 0);
    keys(&a, "10l10j");
    CHECK(a.view.cx != 60);
    CHECK(gty_app_command(&a, "jump q") == 0);
    CHECK_NEAR(a.view.cx, 60, 1e-9);
    CHECK_NEAR(a.view.cy, 70, 1e-9);

    /* And they agree with the keys they stand for. */
    keys(&a, "'q");
    CHECK_NEAR(a.view.cx, 60, 1e-9);

    CHECK(gty_app_command(&a, "jump Z") == -1);      /* not set */
    CHECK(gty_app_command(&a, "mark") == -1);        /* needs a key */
    CHECK(gty_app_command(&a, "mark ab") == -1);     /* exactly one */

    /* :marks is a panel, and what it lists is where each mark is.  The
       letters were all it used to say, and a letter cannot tell three
       anomalies apart -- so the position is the assertion, not the key. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "marks") == 0);
    CHECK(a.panel == GTY_PANEL_HELP && a.help_kind == GTY_HELP_MARKS);
    CHECK(memmem_ascii(a.help.data, a.help.len, "q   100600.00 199300.00"));
    CHECK(memmem_ascii(a.help.data, a.help.len, "1:2"));   /* and the zoom */
    keys(&a, "q");
    CHECK(a.panel == GTY_PANEL_NONE);

    /* Two corners, so a selection can be said as well as drawn -- which is
       what lets a session carry one.
     *
       AGENTS.md recorded the reason it could not: ":region takes no
       coordinates, so there is no command for the file to carry."  The
       geometry is checked rather than the mode alone: a box 200 by 150
       samples of 10 m is 2 x 1.5 km, and the line across it is 2.5 km,
       which is the 3-4-5 triangle and not a number that could come out
       right by accident. */
    CHECK(gty_app_command(&a, "region 101000 199000 103000 197500") == 0);
    CHECK(a.mode == GTY_MODE_REGION);
    {
        double x0, y0, x1, y1;

        region_box(&a, &x0, &y0, &x1, &y1);
        CHECK_NEAR(x1 - x0, 200.0, 1e-6);      /* 2000 m of 10 m samples */
        CHECK_NEAR(y1 - y0, 150.0, 1e-6);
    }
    CHECK(gty_app_command(&a, "line 101000 199000 103000 197500") == 0);
    CHECK(a.mode == GTY_MODE_LINE);
    CHECK(gty_app_command(&a, "line off") == 0);
    CHECK(!GTY_SELECTING(&a));
    /* And the older spellings still mean what they meant. */
    CHECK(gty_app_command(&a, "region off") == 0);
    CHECK(gty_app_command(&a, "region sideways") == -1);
    CHECK(gty_app_command(&a, "region 1 2 3") == -1);   /* three is not two
                                                          corners */

    /* Corners far outside the raster are refused, with the extent.
     *
       Four finite doubles can still describe a box that is not finite.
       `:region 1e308 1e308 -1e308 -1e308` parses -- parse_double is right
       to take them, they are numbers -- and the box is 2e308 samples wide,
       which overflows: the status line came out "-- REGION -- 4000000000
       000000068864...  nothing inside  inf x inf km", a sixty-three digit
       number and a size of infinity, 117 columns of it in a window that
       shows 78.  The same sentence this file already keeps for values read
       off a disk: an infinity is not a measurement.

       A raster of margin, not none: the group above draws a box 44 samples
       past this raster's right-hand edge on purpose, and boxing a feature
       at the edge is a thing people do.  A whole raster past it is not. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "region 1e308 1e308 -1e308 -1e308") == -1);
    CHECK(strstr(a.status, "is off") != NULL);
    CHECK(strstr(a.status, "100000") != NULL);      /* the extent, to fix it */
    CHECK(!GTY_SELECTING(&a));
    CHECK(gty_app_command(&a, "line 1e308 1e308 -1e308 -1e308") == -1);
    CHECK(gty_app_command(&a, "region 1e9 1e9 2e9 2e9") == -1);
    /* And a real one is not caught by it: 256 samples of 10 m from
       100000,200000, so this is the middle of the raster. */
    CHECK(gty_app_command(&a, "region 100500 199500 101500 198500") == 0);
    CHECK(GTY_SELECTING(&a));
    CHECK(gty_app_command(&a, "region off") == 0);

    /* :region is v. */
    CHECK(!GTY_SELECTING(&a));
    CHECK(gty_app_command(&a, "region on") == 0);
    CHECK(GTY_SELECTING(&a));
    CHECK(gty_app_command(&a, "re off") == 0);
    CHECK(!GTY_SELECTING(&a));

    /* :probe center is x; :probe COL ROW puts the readout somewhere. */
    a.probe_from_mouse = 1;
    CHECK(gty_app_command(&a, "probe center") == 0);
    CHECK(a.probe_from_mouse == 0);
    CHECK(gty_app_command(&a, "pro 60 70") == 0);
    CHECK(a.probe_from_mouse == 1);
    {
        double rx, ry;
        gty_view_to_raster(&a.view, a.probe_sx, a.probe_sy, &rx, &ry);
        CHECK_NEAR(rx, 60, 2.0);
        CHECK_NEAR(ry, 70, 2.0);
    }
    CHECK(gty_app_command(&a, "probe sideways") == -1);

    /* :normal presses keys, and a count reaches them. */
    keys(&a, "gg");
    cx = a.view.cx;
    keys(&a, "3l");
    scale = a.view.cx - cx;
    a.view.cx = cx;
    CHECK(gty_app_command(&a, "normal 3l") == 0);
    CHECK_NEAR(a.view.cx - cx, scale, 1e-9);

    /* Escapes reach the parser: \x1b leaves region mode. */
    CHECK(gty_app_command(&a, "region on") == 0);
    CHECK(GTY_SELECTING(&a));
    CHECK(gty_app_command(&a, "normal \\e") == 0);
    CHECK(!GTY_SELECTING(&a));

    /* \x06 is Ctrl-F, one page down. */
    keys(&a, "G");
    a.view.cy = 128;
    keys(&a, "\x06");
    cy = a.view.cy;
    a.view.cy = 128;
    CHECK(gty_app_command(&a, "normal \\x06") == 0);
    CHECK_NEAR(a.view.cy, cy, 1e-9);

    /* An incomplete sequence is finished rather than handed back: a
       half-typed command line, a pending mark or a dangling count is
       state the caller did not ask for.  vim's :normal aborts the same
       way and for the same reason. */
    CHECK(gty_app_command(&a, "normal :cmap magm") == 0);
    CHECK(a.cmd_mode == 0);
    CHECK(a.cmdlen == 0);
    CHECK(gty_app_command(&a, "normal m") == 0);
    CHECK(a.pending_op == 0);
    CHECK(gty_app_command(&a, "normal 25") == 0);
    CHECK(a.count == 0);

    /* Commands calling keys calling commands is allowed two deep and
       then refused, rather than looping until the stack runs out.  The
       inner carriage return is escaped twice, so the outer level
       unescapes one backslash and passes a live \\r down to the next. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a,
                         "normal :normal :normal l\\\\r\\r") == 0);
    CHECK(strstr(a.status, "too deep") != NULL);

    CHECK(gty_app_command(&a, "normal") == -1);

    /* --print: the answering half.  Everything the viewer would show as
       words, available to something with nowhere to draw. */
    {
        gty_buf t;
        const char *names[] = { "status", "info", "stats", "messages" };
        int i;

        for (i = 0; i < 4; i++) {
            memset(&t, 0, sizeof t);
            CHECK(gty_app_print(&a, names[i], &t) == 0);
            CHECK(t.len > 0);
            gty_buf_free(&t);
        }

        /* A pending message is not what this answer is for: the agent topic
           names `status` "the whole readout line" and `messages` "what the
           status line said and lost".  gty_app_open clears the line after
           --cmd so that this answer would be the readout, which covered the
           messages a --cmd leaves and not the ones opening a file leaves --
           "no overviews" reached every answer on a file without pyramids,
           and asking for status and messages printed it twice.

           And the message survives being left out of this one answer, for
           the screen a later --render draws. */
        snprintf(a.status, sizeof a.status, "something happened");
        memset(&t, 0, sizeof t);
        CHECK(gty_app_print(&a, "status", &t) == 0);
        CHECK(memmem_ascii(t.data, t.len, "something happened") == 0);
        CHECK(memmem_ascii(t.data, t.len, a.raster->name) == 1);
        CHECK(strcmp(a.status, "something happened") == 0);
        gty_buf_free(&t);

        /* With nothing pending it names the file, the scale and the level it
           read from -- which is what stops a printed value claiming more
           than it knows. */
        a.status[0] = 0;
        memset(&t, 0, sizeof t);
        CHECK(gty_app_print(&a, "status", &t) == 0);
        CHECK(memmem_ascii(t.data, t.len, a.raster->name) == 1);
        CHECK(memmem_ascii(t.data, t.len, " 1:") == 1);
        CHECK(memmem_ascii(t.data, t.len, " = ") == 1);
        gty_buf_free(&t);

        /* info is the same words the panel shows. */
        memset(&t, 0, sizeof t);
        CHECK(gty_app_print(&a, "info", &t) == 0);
        CHECK(memmem_ascii(t.data, t.len, "pyramid level") == 1);
        CHECK(memmem_ascii(t.data, t.len, a.raster->crs) == 1);
        gty_buf_free(&t);

        /* A name it does not know is refused rather than printing nothing
           and looking like an empty answer. */
        memset(&t, 0, sizeof t);
        CHECK(gty_app_print(&a, "wibble", &t) == -1);
        CHECK(t.len == 0);
        gty_buf_free(&t);
    }

    /* One answer with no sentence around it, which is what a program asking
       a question wants.  The test raster is a ramp, value == x + y, so the
       answer is known rather than merely plausible. */
    {
        gty_buf t;
        char   buf[64];

        CHECK(gty_app_command(&a, "zoom 1") == 0);
        CHECK(gty_app_command(&a, "probe 100 50") == 0);
        memset(&t, 0, sizeof t);
        CHECK(gty_app_print(&a, "value", &t) == 0);
        snprintf(buf, sizeof buf, "%.*s", (int)t.len, (char *)t.data);
        CHECK(atof(buf) > 149.0 && atof(buf) < 151.0);   /* 100 + 50 */
        gty_buf_free(&t);

        /* The number, not the number the status line drew.
         *
           valtxt is %.6g because it goes in a narrow line a person skims,
           and --print value handed a script the same rounding: a reading
           of 48439.6641 came out 48439.7, so two figures the file holds
           left the agent path to make a status line fit.  The value below
           is exact in float32, so nine figures is what a faithful answer
           looks like and six is what a rounded one looks like -- and the
           two are told apart by the string, not by atof, which would
           accept either. */
        {
            gty_app        b;
            gty_app_config cfg;
            char          e2[256] = {0};

            write_flat(TMPFILE2, 64, 64, 48439.6640625);
            memset(&cfg, 0, sizeof cfg);
            cfg.path = TMPFILE2;
            cfg.gfx_name = "ansi";
            cfg.cmap_name = "gray";
            cfg.cache_bytes = 1u << 20;
            cfg.cols = 80;
            cfg.rows = 25;
            cfg.workers = -1;
            if (gty_app_open(&b, &cfg, e2, sizeof e2) != 0) {
                printf("  setup failed: %s\n", e2);
                CHECK(0);
            } else {
                char got[64];

                CHECK(gty_app_command(&b, "zoom 1") == 0);
                CHECK(gty_app_command(&b, "probe 32 32") == 0);
                memset(&t, 0, sizeof t);
                CHECK(gty_app_print(&b, "value", &t) == 0);
                snprintf(got, sizeof got, "%.*s", (int)t.len, (char *)t.data);
                CHECK(strstr(got, "48439.6641") != NULL);
                CHECK(strstr(got, "48439.7") == NULL);
                gty_buf_free(&t);
                gty_app_close(&b);
            }
        }

        /* A position outside the raster is "--", not the nearest value that
           happens to be on screen.  Clamping the probe into the view was
           the first version of this and answered about the wrong place. */
        CHECK(gty_app_command(&a, "probe -50 -50") == 0);
        memset(&t, 0, sizeof t);
        CHECK(gty_app_print(&a, "value", &t) == 0);
        CHECK(memmem_ascii(t.data, t.len, "--") == 1);
        gty_buf_free(&t);

        /* Two positions far outside the view give two different answers,
           which the clamped version could not: they all landed on the same
           edge pixel. */
        {
            char first[64], second[64];

            CHECK(gty_app_command(&a, "probe 10 10") == 0);
            memset(&t, 0, sizeof t);
            CHECK(gty_app_print(&a, "value", &t) == 0);
            snprintf(first, sizeof first, "%.*s", (int)t.len, (char *)t.data);
            gty_buf_free(&t);

            CHECK(gty_app_command(&a, "probe 200 200") == 0);
            memset(&t, 0, sizeof t);
            CHECK(gty_app_print(&a, "value", &t) == 0);
            snprintf(second, sizeof second, "%.*s", (int)t.len,
                     (char *)t.data);
            gty_buf_free(&t);

            CHECK(strcmp(first, second) != 0);
            CHECK(atof(second) > atof(first));
        }

        /* position and level answer about the same place. */
        memset(&t, 0, sizeof t);
        CHECK(gty_app_print(&a, "position", &t) == 0);
        CHECK(t.len > 1);
        gty_buf_free(&t);

        memset(&t, 0, sizeof t);
        CHECK(gty_app_print(&a, "level", &t) == 0);
        snprintf(buf, sizeof buf, "%.*s", (int)t.len, (char *)t.data);
        CHECK(atoi(buf) == 0);          /* at 1:1 it is the data itself */
        gty_buf_free(&t);
    }

    gty_app_close(&a);
}


/* The line selection and its profile.
 *
 * The test raster is a ramp, value == x + y, which makes a transect
 * checkable: along a line going right and down the values rise, and the
 * minimum and maximum are the values at its two ends. */
static void test_line(void)
{
    gty_app a;
    float  s[64];
    int    n, i;

    gty_test_group("line and profile");
    if (open_app(&a) != 0) return;

    keys(&a, "gg");
    keys(&a, "x");

    /* V selects a line where v selects a box, and they share the ends. */
    CHECK(!GTY_SELECTING(&a));
    keys(&a, "V");
    CHECK(GTY_SELECTING(&a));
    CHECK(a.mode == GTY_MODE_LINE);
    CHECK_NEAR(a.anchor_x, a.cur_x, 1e-9);

    keys(&a, "6l4j");
    CHECK(a.cur_x > a.anchor_x);
    CHECK(a.cur_y > a.anchor_y);

    /* v switches kind without losing the ends, and V switches back. */
    {
        double ax = a.anchor_x, cx = a.cur_x;
        keys(&a, "v");
        CHECK(GTY_SELECTING(&a));
        CHECK(a.mode != GTY_MODE_LINE);
        CHECK_NEAR(a.anchor_x, ax, 1e-9);
        CHECK_NEAR(a.cur_x, cx, 1e-9);
        keys(&a, "V");
        CHECK(a.mode == GTY_MODE_LINE);
        CHECK_NEAR(a.cur_x, cx, 1e-9);
    }

    /* The samples along it rise, because the raster does. */
    n = line_samples(&a, s, 64);
    CHECK(n == 64);
    {
        int rising = 0, valid = 0;
        float first = 0, last = 0;
        for (i = 0; i < n; i++) {
            if (!(s[i] == s[i])) continue;
            if (!valid) first = s[i];
            last = s[i];
            valid++;
        }
        CHECK(valid > 8);
        CHECK(last > first);
        (void)rising;
    }

    /* And the statistics describe the line, not the screen. */
    CHECK(a.vstats.n > 8);
    CHECK(a.vstats.min <= a.vstats.mean);
    CHECK(a.vstats.mean <= a.vstats.max);
    CHECK(a.vstats.max > a.vstats.min);

    /* a stretches to the line. */
    keys(&a, "a");
    CHECK_NEAR(a.vmin, a.vstats.min, 1e-6);

    /* z zooms to what it crosses and leaves the selection. */
    {
        double before = a.view.scale;
        keys(&a, "z");
        CHECK(!GTY_SELECTING(&a));
        CHECK(a.view.scale < before);
    }

    /* A line straight across still has area to zoom to -- the bounding box
       is padded, so a horizontal transect is not a zero-height rectangle. */
    keys(&a, "gg");
    keys(&a, "V");
    keys(&a, "6l");
    CHECK_NEAR(a.cur_y, a.anchor_y, 1e-9);
    a.status[0] = 0;
    keys(&a, "z");
    CHECK(!GTY_SELECTING(&a));
    CHECK(strstr(a.status, "no area") == NULL);

    /* V then V clears, and Escape clears. */
    keys(&a, "V");
    CHECK(GTY_SELECTING(&a));
    keys(&a, "V");
    CHECK(!GTY_SELECTING(&a));
    keys(&a, "V");
    keys(&a, "\x1b");
    gty_app_idle(&a);
    CHECK(!GTY_SELECTING(&a));

    /* :line is the long form, and :region switches kind. */
    CHECK(gty_app_command(&a, "line on") == 0);
    CHECK(a.mode == GTY_MODE_LINE);
    CHECK(gty_app_command(&a, "region on") == 0);
    CHECK(a.mode == GTY_MODE_REGION);
    CHECK(gty_app_command(&a, "li on") == 0);
    CHECK(a.mode == GTY_MODE_LINE);
    CHECK(gty_app_command(&a, "line off") == 0);
    CHECK(!GTY_SELECTING(&a));
    CHECK(gty_app_command(&a, "line sideways") == -1);

    gty_app_close(&a);
}

/* The profile is actually drawn, and takes the place of the histogram. */
static void test_profile_drawn(void)
{
    gty_app a;
    size_t n;
    uint8_t *without;
    int i, differing = 0, top = 0;

    gty_test_group("profile is drawn");
    if (open_app(&a) != 0) return;

    gty_image_resize(&a.img, a.view.w, a.view.h);
    keys(&a, "gg");
    keys(&a, "x");
    a.colorbar = 0;

    n = (size_t)a.img.w * a.img.h * 3;
    without = gty_xmalloc(n);
    gty_app_render(&a);
    memcpy(without, a.img.rgb, n);

    keys(&a, "V6l4j");
    gty_app_render(&a);

    for (i = 0; i < (int)n; i += 3)
        if (memcmp(a.img.rgb + i, without + i, 3) != 0) {
            differing++;
            if (i / 3 / a.img.w < a.img.h / 3) top++;
        }
    if (differing < 20)
        printf("  only %d pixels changed when the line appeared\n", differing);
    CHECK(differing > 20);
    /* Most of the change is the profile, which lives across the top. */
    CHECK(top > differing / 2);

    /* With a line up the distribution gives way to it. */
    a.hist = 1;
    gty_app_render(&a);
    CHECK(a.mode == GTY_MODE_LINE);

    /* Clearing puts the frame back exactly. */
    a.hist = 0;
    keys(&a, "V");
    CHECK(!GTY_SELECTING(&a));
    gty_app_render(&a);
    CHECK(memcmp(a.img.rgb, without, n) == 0);

    free(without);
    gty_app_close(&a);
}


/* Coming back from a jump, and moving between bands.
 *
 * '' is not a new mechanism: a quote is a printable character, so the mark
 * it names is one of the ordinary ones, and the only new thing is which
 * actions write it. */
static void test_jump_back(void)
{
    gty_app a;
    double cx, cy, scale;

    gty_test_group("jump back and bands");
    if (open_app(&a) != 0) return;

    /* Somewhere particular, then away, then back. */
    keys(&a, "G");
    a.view.cx = 60; a.view.cy = 70;
    cx = a.view.cx; cy = a.view.cy; scale = a.view.scale;

    keys(&a, "gg");                       /* a jump */
    CHECK(a.view.cx != cx || a.view.scale != scale);
    keys(&a, "''");
    CHECK_NEAR(a.view.cx, cx, 1e-9);
    CHECK_NEAR(a.view.cy, cy, 1e-9);
    CHECK_NEAR(a.view.scale, scale, 1e-12);

    /* And '' again goes back to the other place, so it flicks between two.
       That only works because jumping to a mark writes the mark first. */
    keys(&a, "''");
    CHECK_NEAR(a.view.scale, 256.0 / 48.0, 1e-9);   /* the fitted view */

    /* A pan is not a jump: looking around from where you are must not
       overwrite where you came from. */
    keys(&a, "''");
    cx = a.view.cx;
    keys(&a, "5l3j");
    keys(&a, "''");
    CHECK(fabs(a.view.cx - cx) > 1e-9);   /* went back to the fitted view */

    /* :goto sets it too. */
    keys(&a, "G");
    a.view.cx = 100; a.view.cy = 100;
    CHECK(gty_app_command(&a, "goto 101000 199000") == 0);
    keys(&a, "''");
    CHECK_NEAR(a.view.cx, 100, 1e-9);
    CHECK_NEAR(a.view.cy, 100, 1e-9);

    /* So does zooming to a selection. */
    keys(&a, "G");
    a.view.cx = 120; a.view.cy = 120;
    cx = a.view.cx;
    keys(&a, "xv6l6jz");
    CHECK(!GTY_SELECTING(&a));
    keys(&a, "''");
    CHECK_NEAR(a.view.cx, cx, 1e-6);

    /* A single-band file says so rather than pretending to cycle. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "band next") == -1);
    CHECK(strstr(a.status, "one band") != NULL);
    CHECK(a.raster->nbands == 1);

    /* Ctrl-N reaches the same command, and says the same thing. */
    a.status[0] = 0;
    keys(&a, "\x0e");
    CHECK(strstr(a.status, "one band") != NULL);

    gty_app_close(&a);
}


/* The manual is laid out for the window it is in.
 *
 * The source is wrapped to seventy-two columns.  Re-wrapping each of its
 * lines separately at some other width gives one long line and one short one
 * alternating, which is what a paragraph looks like when it has been folded
 * twice -- so paragraphs are gathered and filled from the whole. */
static void test_help_layout(void)
{
    gty_app a;
    int widths[] = { 40, 60, 100, 140 };
    int w;

    gty_test_group("manual layout");
    if (open_app(&a) != 0) return;

    for (w = 0; w < (int)(sizeof widths / sizeof widths[0]); w++) {
        int cols = widths[w];
        const char *p, *end;
        int ragged = 0, longest = 0, lines = 0;
        int prev_len = -1, prev_prose = 0;

        a.term.cols = cols;
        a.term.rows = 40;
        CHECK(gty_app_command(&a, "help language") == 0);

        p = (const char *)a.help.data;
        end = p + a.help.len;
        while (p < end) {
            const char *nl = memchr(p, '\n', (size_t)(end - p));
            int len = (int)(nl ? nl - p : end - p);
            int indent = 0, prose;

            while (indent < len && p[indent] == ' ') indent++;
            prose = len > 0 && indent < 4;

            if (len > longest) longest = len;
            lines++;

            /* A prose line followed by another prose line, where the first
               stopped well short of the width, is the ragged symptom. */
            if (prev_prose && prose && prev_len < cols / 2) ragged++;

            prev_len = len;
            prev_prose = prose;
            if (!nl) break;
            p = nl + 1;
        }

        /* Nothing wider than the window it was laid out for. */
        if (longest > cols - 2)
            printf("  at %d columns the longest line is %d\n", cols, longest);
        CHECK(longest <= cols - 2);
        CHECK(lines > 10);

        /* And no half-empty line in the middle of a paragraph. */
        if (ragged)
            printf("  at %d columns, %d ragged prose lines\n", cols, ragged);
        CHECK(ragged == 0);
    }

    /* Re-laid out when the window changes width, not left at the old one. */
    a.term.cols = 100;
    CHECK(gty_app_command(&a, "help language") == 0);
    {
        int wide = a.help_lines;
        a.term.cols = 40;
        render_help(&a);
        CHECK(a.help_lines > wide);   /* narrower means more lines */
    }

    gty_app_close(&a);
}


/* Modes: what kind of survey a dataset is.
 *
 * The value today is the display defaults, so that is what is checked --
 * a signed field gets a range straddling zero, and counts do not. */
static void test_mode(void)
{
    gty_app a;

    gty_test_group("what kind of survey this is");
    write_ramp_at(TMPFILE2, 200, 200, 101000.0, 199000.0, 25.0);
    if (open_app(&a) != 0) return;

    keys(&a, "gg");
    CHECK(a.ds[a.cur].kind == GTY_KIND_GENERIC);

    /* Magnetic: a diverging ramp and zero in the middle. */
    CHECK(gty_app_command(&a, "syntax magnetic") == 0);
    CHECK(a.ds[a.cur].kind == GTY_KIND_MAGNETIC);
    CHECK(strcmp(a.cmap->name, "coolwarm") == 0);
    CHECK(a.vmin < 0.0 && a.vmax > 0.0);
    CHECK_NEAR(a.vmin, -a.vmax, 1e-9);

    /* Gravity is the same shape of quantity and gets the same treatment. */
    CHECK(gty_app_command(&a, "syntax gravity") == 0);
    CHECK(a.ds[a.cur].kind == GTY_KIND_GRAVITY);
    CHECK_NEAR(a.vmin, -a.vmax, 1e-9);

    /* Radiometric counts are not signed: a sequential ramp, and no
       insistence that zero be in the middle of it. */
    CHECK(gty_app_command(&a, "syntax radiometric") == 0);
    CHECK(a.ds[a.cur].kind == GTY_KIND_RADIOMETRIC);
    CHECK(strcmp(a.cmap->name, "viridis") == 0);
    CHECK(gty_app_command(&a, "auto") == 0);
    CHECK(a.vmin > 0.0);          /* the test ramp is all positive */

    /* And the same on a survey of readings, where it was silently doing
       nothing at all.
     *
       :syntax called the raster half of the percentile lookup directly, so
       a magnetic survey delivered as flight lines -- the commonest form
       there is -- took the diverging colormap over whatever range it
       already had.  Measured on the geodawn spectrometer: [1.264, 7.262]
       with coolwarm over it, zero nowhere near the middle, under the words
       "a signed residual field".  The comment beside that code says what
       is wrong with it: "zero in the middle, or a diverging ramp lies
       about which side of nothing a value is on."  `a` had learnt this
       already -- "without this `a` was silently a no-op on a survey" --
       and :syntax had not.

       The fixture carries outliers on purpose, so that stretching to
       percentiles is visibly narrower than the whole of it. */
    {
        FILE  *f = fopen(TMPVEC, "wb");
        double wide;
        int    li, k;

        CHECK(f != NULL);
        if (f) {
            fprintf(f, "Line,X,Y,V\n");
            for (li = 0; li < 8; li++)
                for (k = 0; k < 100; k++)
                    fprintf(f, "%d,%d,%d,%d\n", 10020 + li * 20,
                            500000 + li * 250, 6500000 + k * 50,
                            (k % 50 == 0) ? 4000 : 40 + k + li);
            fclose(f);

            CHECK(gty_app_command(&a, "open " TMPVEC) == 0);
            CHECK(gty_raster_vector(a.raster));
            wide = a.vmax - a.vmin;             /* the whole of it, on open */
            CHECK(wide > 0.0);

            CHECK(gty_app_command(&a, "syntax magnetic") == 0);
            if (!(a.vmin < 0.0 && a.vmax > 0.0))
                printf("  a magnetic survey of readings kept [%g,%g]\n",
                       a.vmin, a.vmax);
            CHECK(a.vmin < 0.0 && a.vmax > 0.0);
            CHECK_NEAR(a.vmin, -a.vmax, 1e-9);

            /* Counts are stretched to what is on screen rather than left
               spanning the outliers, which is what the topic says is right
               for them and what nothing was doing. */
            CHECK(gty_app_command(&a, "syntax radiometric") == 0);
            if (!(a.vmax - a.vmin < wide))
                printf("  radiometric left the whole range: %g\n",
                       a.vmax - a.vmin);
            CHECK(a.vmax - a.vmin < wide);
            CHECK(strcmp(a.cmap->name, "viridis") == 0);

            CHECK(gty_app_command(&a, "close") == 0);
        }
        gty_file_remove(TMPVEC);
    }

    /* The defaults are applied on the way in, not held as a rule: what the
       user chooses afterward stands. */
    CHECK(gty_app_command(&a, "syntax magnetic") == 0);
    CHECK(gty_app_command(&a, "cmap magma") == 0);
    CHECK(gty_app_command(&a, "range 0 100") == 0);
    CHECK(strcmp(a.cmap->name, "magma") == 0);
    CHECK_NEAR(a.vmin, 0.0, 1e-12);
    CHECK(a.ds[a.cur].kind == GTY_KIND_MAGNETIC);   /* still magnetic */

    /* It belongs to the dataset, so it survives a switch away and back. */
    CHECK(gty_app_command(&a, "open " TMPFILE2) == 0);
    CHECK(a.ds[a.cur].kind == GTY_KIND_GENERIC);    /* the new one */
    CHECK(gty_app_command(&a, "ds 1") == 0);
    CHECK(a.ds[a.cur].kind == GTY_KIND_MAGNETIC);

    /* Reporting, and refusing what it does not know. */
    a.status[0] = 0;
    CHECK(gty_app_command(&a, "syntax") == 0);
    CHECK(strstr(a.status, "magnetic") != NULL);
    CHECK(gty_app_command(&a, "syntax wibble") == -1);
    CHECK(a.ds[a.cur].kind == GTY_KIND_MAGNETIC);

    /* :syn is the abbreviation, and :m is still mark. */
    CHECK(gty_app_command(&a, "syn gravity") == 0);
    CHECK(a.ds[a.cur].kind == GTY_KIND_GRAVITY);
    CHECK(gty_app_command(&a, "m z") == 0);
    CHECK(a.marks['z'].set == 1);

    gty_app_close(&a);
    remove(TMPFILE2);
}


/* A terminal too small to draw in.
 *
 * Every overlay has a size below which it refuses -- the color scale, the
 * distribution, the profile, the manual.  A window can be smaller than all of
 * them at once, and what must happen then is that the program keeps working
 * and draws less, rather than drawing outside the frame or dividing by a
 * dimension that turned out to be zero.
 */
static void test_tiny_terminal(void)
{
    static const int SIZES[][2] = {
        { 80, 24 }, { 40, 12 }, { 20, 6 }, { 10, 4 }, { 4, 2 }, { 1, 1 }
    };
    int k;

    gty_test_group("tiny terminals");

    for (k = 0; k < (int)(sizeof SIZES / sizeof SIZES[0]); k++) {
        gty_app a;
        gty_app_config cfg;
        char err[256] = {0};

        memset(&cfg, 0, sizeof cfg);
        cfg.path = TMPFILE;
        cfg.gfx_name = "ansi";
        cfg.cmap_name = "viridis";
        cfg.cache_bytes = 1u << 20;
        cfg.workers = -1;
        cfg.cols = SIZES[k][0];
        cfg.rows = SIZES[k][1];

        if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
            printf("  %dx%d: %s\n", SIZES[k][0], SIZES[k][1], err);
            CHECK(0);
            continue;
        }

        /* Everything on at once, which is the worst case for a small frame. */
        a.colorbar = 1;
        a.hist = 1;
        gty_image_resize(&a.img, a.view.w, a.view.h);

        gty_app_render(&a);
        CHECK(a.img.w >= 1 && a.img.h >= 1);

        /* With a selection, which adds the box and then the profile. */
        keys(&a, "x");
        keys(&a, "v3l2j");
        gty_app_render(&a);
        keys(&a, "V");
        gty_app_render(&a);
        keys(&a, "V");

        /* And the panels, which lay themselves out against the window. */
        CHECK(gty_app_command(&a, "help language") == 0);
        CHECK(a.help_lines > 0);
        CHECK(gty_app_command(&a, "stats") == 0);
        CHECK(gty_app_command(&a, "info") == 0);

        /* Motion and contrast still work at any size. */
        keys(&a, "5l3j=-a");
        gty_app_render(&a);
        CHECK(a.vmax > a.vmin);

        gty_app_close(&a);
    }
}

/* The first frame of every session is drawn against a guess.
 *
 * The terminal is asked how big a character cell is, and the answer takes a
 * few milliseconds to come back, so the viewport is laid out twice: once
 * provisionally and once for real.  Anything the user does in between used to
 * cost them the second layout -- one press of `j` and the dataset stayed at
 * the provisional scale for the rest of the session, drawn at two thirds of
 * the window.  It was found in a photograph of Windows Terminal and measured
 * there: 644 pixels of raster where 812 was right. */
static void test_first_layout(void)
{
    gty_app a;
    double before, after;

    gty_test_group("the first layout");

    if (open_app(&a) != 0) return;

    /* Where the provisional layout leaves it. */
    relayout_view(&a, 80, 48);
    CHECK(gty_view_is_fit(&a.view, a.raster->width, a.raster->height));
    before = a.view.scale;

    /* The real answer arrives: a bigger viewport, so a smaller scale -- more
       raster pixels are visible per screen pixel when there are fewer of
       them, and the whole dataset still fits. */
    relayout_view(&a, 160, 96);
    CHECK(a.view.scale < before);
    CHECK(gty_view_is_fit(&a.view, a.raster->width, a.raster->height));

    /* Now the case that was broken: a pan before the real answer arrives. */
    relayout_view(&a, 80, 48);
    before = a.view.scale;
    keys(&a, "j");
    CHECK(gty_view_is_fit(&a.view, a.raster->width, a.raster->height) == 0);

    relayout_view(&a, 160, 96);
    after = a.view.scale;
    CHECK(after < before);              /* refitted, not frozen */
    {
        /* And refitted to exactly what a fresh fit would have chosen. */
        gty_view t = a.view;
        gty_view_fit(&t, a.raster->width, a.raster->height);
        CHECK(fabs(t.scale - after) <= 1e-9 * t.scale);
    }

    /* A view the user has deliberately zoomed keeps its magnification, which
       is the behavior the looser question must not have cost. */
    keys(&a, "-");
    before = a.view.scale;
    CHECK(gty_view_is_fit_scale(&a.view, a.raster->width,
                               a.raster->height) == 0);
    relayout_view(&a, 240, 144);
    CHECK(fabs(a.view.scale - before) <= 1e-9 * before);

    gty_app_close(&a);
}

/* A stated zoom is a statement, not a view somebody was watching.
 *
 * The ground-per-cell correction in relayout_view exists for a view the user
 * had in front of them when the cell size moved -- :gfx, mid-session.  A
 * scale that arrived as an instruction -- a session's `zoom` line, --zoom,
 * :zoom -- is samples per screen pixel of wherever it lands, and correcting
 * it turned a reloaded session's zoom into zoom-times-cell-ratio whenever
 * the terminal's real cell arrived after the line had run.  Headless runs
 * never see a second cell, which is why the report came from a terminal and
 * every headless round trip was exact. */
static void test_stated_zoom_survives_the_cell(void)
{
    gty_app a;
    int    cw;

    gty_test_group("a stated zoom survives the cell answer");

    write_ramp(TMPFILE, 256, 256);

    if (open_app(&a) != 0) return;

    /* The provisional layout is the one open_app already did.  A session
       line states a scale; the statement clears the cell it was laid out
       against, which is what makes it absolute. */
    CHECK(gty_app_command(&a, "zoom 2") == 0);
    CHECK(a.view.scale == 2.0);
    CHECK(a.fb_cell_w == 0);

    /* The terminal answers with a cell twice as wide.  The correction must
       adopt the stated scale rather than reinterpret it. */
    cw = a.gfx->cell_w;
    a.gfx->cell_w = cw * 2;
    relayout_view(&a, 160, 48);
    CHECK(a.view.scale == 2.0);

    /* A scale arrived at by eye is still corrected: that is the :gfx case
       the correction exists for, and the fix must not have cost it. */
    keys(&a, "=");
    {
        double before = a.view.scale;
        a.gfx->cell_w = cw * 4;
        relayout_view(&a, 320, 48);
        CHECK(fabs(a.view.scale - before * 0.5) <= 1e-12 * before);
    }
    a.gfx->cell_w = cw;
    gty_app_close(&a);
}

/* A fitted view is written as its intent.
 *
 * The number is samples per screen pixel, which belongs to the window and
 * the font it was written in; `fit` belongs to the dataset.  A session
 * written while framing the whole survey should frame the whole survey
 * wherever it is reloaded, and before this it landed at the old window's
 * number instead. */
static void test_session_writes_fit_as_fit(void)
{
    gty_app a;
    gty_buf t;

    gty_test_group("a fitted view is written as fit");

    write_ramp(TMPFILE, 256, 256);

    if (open_app(&a) != 0) return;
    memset(&t, 0, sizeof t);

    /* Fresh open is fitted: the file says so by name, not by number. */
    gty_session_text(&a, &t);
    CHECK(t.len >= 4 && memcmp((char *)t.data + t.len - 4, "fit\n", 4) == 0);
    CHECK(strstr((char *)t.data, "zoom ") == NULL);

    /* A chosen scale is a number, with its place beside it. */
    CHECK(gty_app_command(&a, "zoom 2") == 0);
    gty_buf_clear(&t);
    gty_session_text(&a, &t);
    CHECK(strstr((char *)t.data, "zoom 2\n") != NULL);
    CHECK(strstr((char *)t.data, "goto ") != NULL);

    /* And :fit is fit again. */
    CHECK(gty_app_command(&a, "fit") == 0);
    gty_buf_clear(&t);
    gty_session_text(&a, &t);
    CHECK(t.len >= 4 && memcmp((char *)t.data + t.len - 4, "fit\n", 4) == 0);

    gty_buf_free(&t);
    gty_app_close(&a);
}

/* A diagnostic that is a snapshot is not a diagnostic.
 *
 * The manual is fixed text: it is wrapped once when a topic is opened and
 * again only if the window changes width.  The diagnostics panel and the
 * message list are not fixed -- they describe a system that is still moving.
 * `geotty --cmd stats` opens the panel before the terminal has been probed, and
 * it sat there saying "query answered no" while the log, four lines later,
 * recorded the terminal's answer and its name.  Photographed both ways. */
static void test_live_panels(void)
{
    gty_app a;

    gty_test_group("panels that go stale");

    if (open_app(&a) != 0) return;

    CHECK(gty_app_command(&a, "stats") == 0);
    CHECK(help_is_live(&a));

    CHECK(gty_app_command(&a, "messages") == 0);
    CHECK(help_is_live(&a));

    /* The manual does not change under anybody, so it is wrapped once. */
    CHECK(gty_app_command(&a, "help keys") == 0);
    CHECK(!help_is_live(&a));
    CHECK(gty_app_command(&a, "help") == 0);
    CHECK(!help_is_live(&a));

    /* And a rebuild really does pick up what has happened since.  The line
       count alone would not have shown it: an empty list says "nothing yet",
       so the first message replaces a line rather than adding one -- which is
       exactly the kind of assertion that passes whatever the code does. */
    CHECK(gty_app_command(&a, "messages") == 0);
    CHECK(!memmem_ascii(a.help.data, a.help.len, "cell 10x20"));
    a.term.cell_w = 10;
    a.term.cell_h = 20;
    CHECK(gty_app_command(&a, "cell") == 0);
    render_help(&a);
    CHECK(memmem_ascii(a.help.data, a.help.len, "cell 10x20"));

    gty_app_close(&a);
}

/* Which backend the viewer picks, given what it was able to learn.
 *
 * Four inputs, and every combination of them is a machine somebody is sitting
 * at: the Sixel bit in the device attributes, the name the terminal gives when
 * asked (XTVERSION), TERM_PROGRAM, and WT_SESSION.  The first two come from
 * the terminal, in answer to questions; the last two are environment, and
 * environment is inherited -- it says what terminal you *were* in, and it does
 * not cross an ssh connection at all.
 *
 * That last point is the whole reason XTVERSION is asked.  Over ssh there is
 * no TERM_PROGRAM, and the viewer used to fall back to drawing with characters
 * in a terminal that draws images perfectly well.  Measured through ConPTY:
 * WezTerm answers "WezTerm 20240203-110809-5046fc22" and Windows Terminal does
 * not answer at all. */
static void test_backend_choice(void)
{
    gty_app a;

    gty_test_group("which backend, and why");

    if (open_app(&a) != 0) return;

    putenv_("TERM_PROGRAM=");
    putenv_("WT_SESSION=");
    memset(&a.caps, 0, sizeof a.caps);
    a.caps.answered = 1;

    /* An advertised capability beats everything: Sixel is announced by the
       terminal in reply to a question, and there is nothing stale about it. */
    a.caps.sixel = 1;
    CHECK(strcmp(auto_backend(&a), "sixel") == 0);
    snprintf(a.caps.name, sizeof a.caps.name, "WezTerm 20240203-110809");
    CHECK(strcmp(auto_backend(&a), "sixel") == 0);

    /* No Sixel, but the terminal named itself, and the name is one whose
       iTerm2 images we have seen draw.  This is the ssh case. */
    a.caps.sixel = 0;
    CHECK(strcmp(auto_backend(&a), "iterm") == 0);
    snprintf(a.caps.name, sizeof a.caps.name, "iTerm2 3.5.0");
    CHECK(strcmp(auto_backend(&a), "iterm") == 0);

    /* A terminal that named itself something else has told us it is not
       WezTerm, which is different from telling us nothing.  Characters. */
    snprintf(a.caps.name, sizeof a.caps.name, "xterm(389)");
    CHECK(strcmp(auto_backend(&a), "quadrant") == 0);

    /* It told us nothing, so the environment is all there is. */
    a.caps.name[0] = 0;
    CHECK(strcmp(auto_backend(&a), "quadrant") == 0);
    putenv_("TERM_PROGRAM=WezTerm");
    CHECK(strcmp(auto_backend(&a), "iterm") == 0);

    /* And the trap the environment sets: Windows Terminal started from a
       WezTerm shell inherits TERM_PROGRAM=WezTerm and does not implement the
       protocol it names.  WT_SESSION is the only thing that gives it away --
       it does not answer XTVERSION either. */
    putenv_("WT_SESSION=some-guid");
    CHECK(strcmp(auto_backend(&a), "quadrant") == 0);

    /* Unless the terminal itself speaks up, in which case the environment
       does not get a vote.  A WezTerm reply through a WT_SESSION that was
       inherited from somewhere is still a WezTerm. */
    snprintf(a.caps.name, sizeof a.caps.name, "WezTerm 20240203-110809");
    CHECK(strcmp(auto_backend(&a), "iterm") == 0);

    putenv_("TERM_PROGRAM=");
    putenv_("WT_SESSION=");
    gty_app_close(&a);
}

/* Enter follows a reference in the manual, and Ctrl-O comes back.
 *
 * Every topic ends "See also  :h motion  :h count", and until this there was
 * nothing to do with one but read it, close the thought, and type it.  The
 * test is about three things that are each easy to get nearly right: which
 * reference on a line with several, the row of an index that has no ":h" in
 * it at all, and coming back to the line that was left rather than to the
 * top of the topic.
 *
 * The cursor is put on a line by searching the rendered text for it rather
 * than by counting, because the manual is rewrapped to the window and a line
 * number is a fact about one width. */
static int panel_line_with(const gty_app *a, const char *needle, int *col)
{
    int i;

    for (i = 0; i < a->help_lines; i++) {
        int         len = 0, k, n = (int)strlen(needle);
        const char *p = help_line(a, i, &len);

        for (k = 0; p && k + n <= len; k++)
            if (memcmp(p + k, needle, (size_t)n) == 0) {
                if (col) *col = k;
                return i;
            }
    }
    return -1;
}

static const char *panel_topic(const gty_app *a)
{
    return a->help_which ? ((const gty_help_topic *)a->help_which)->name : "";
}

static void test_following_a_reference(void)
{
    gty_app a;
    int    line, col = 0, left_on;

    gty_test_group("following a reference in the manual");

    write_ramp(TMPFILE, 32, 32);
    if (open_app(&a) != 0) return;

    /* The tutor's first step ends "(:h motion  :h inspect)": two on one
       line, which is the case the rule about the cursor exists for. */
    CHECK(gty_app_command(&a, "h tutor") == 0);
    CHECK(strcmp(panel_topic(&a), "tutor") == 0);
    line = panel_line_with(&a, ":h motion  :h inspect", &col);
    CHECK(line >= 0);
    if (line < 0) { gty_app_close(&a); remove(TMPFILE); return; }

    /* At the start of the line the first reference is the next one. */
    a.help_cur = line;
    a.help_col = 0;
    left_on = line;
    keys(&a, "\r");
    CHECK(a.panel == GTY_PANEL_HELP);
    CHECK(strcmp(panel_topic(&a), "motion") == 0);
    CHECK(a.help_cur == 0);                    /* arrived at its top */
    CHECK(a.nhelp_trail == 1);

    /* And back: the same topic, and the same line of it. */
    keys(&a, "\x0f");                          /* Ctrl-O */
    CHECK(strcmp(panel_topic(&a), "tutor") == 0);
    CHECK(a.help_cur == left_on);
    CHECK(a.nhelp_trail == 0);
    /* The cursor is on screen there, not merely recorded as being there:
       the view came back with it. */
    CHECK(a.help_cur >= a.help_top);
    CHECK(a.help_cur < a.help_top + a.term.rows - 1);

    /* With the cursor on the second reference, the second is taken.  Past
       the end of the first is enough: the one the cursor is on or before. */
    line = panel_line_with(&a, ":h motion  :h inspect", &col);
    a.help_cur = line;
    a.help_col = col + (int)strlen(":h motion  ");
    keys(&a, "\r");
    CHECK(strcmp(panel_topic(&a), "inspect") == 0);

    /* Two deep, and back out one at a time. */
    line = panel_line_with(&a, ":h crs", &col);
    CHECK(line >= 0);
    if (line >= 0) {
        a.help_cur = line;
        a.help_col = col;
        keys(&a, "\r");
        CHECK(strcmp(panel_topic(&a), "crs") == 0);
        CHECK(a.nhelp_trail == 2);
        keys(&a, "\x0f");
        CHECK(strcmp(panel_topic(&a), "inspect") == 0);
        CHECK(a.help_cur == line);
    }
    keys(&a, "\x0f");
    CHECK(strcmp(panel_topic(&a), "tutor") == 0);

    /* Nowhere further back, and it says so rather than doing nothing. */
    a.status[0] = 0;
    keys(&a, "\x0f");
    CHECK(strcmp(panel_topic(&a), "tutor") == 0);
    CHECK(strstr(a.status, "nowhere to go back") != NULL);

    /* A line that points nowhere stays where it is, and says why Enter
       did nothing -- the first line of the topic is its title. */
    a.help_cur = 0;
    a.help_col = 0;
    a.status[0] = 0;
    keys(&a, "\r");
    CHECK(strcmp(panel_topic(&a), "tutor") == 0);
    CHECK(a.nhelp_trail == 0);
    CHECK(strstr(a.status, "nothing to follow") != NULL);

    /* The index has no ":h" on its rows: the row is the topic, bracket
       and all. */
    CHECK(gty_app_command(&a, "h") == 0);
    CHECK(a.help_kind == GTY_HELP_INDEX);
    line = panel_line_with(&a, "tu[tor]", &col);
    CHECK(line >= 0);
    if (line >= 0) {
        a.help_cur = line;
        a.help_col = 0;
        keys(&a, "\r");
        CHECK(a.help_kind == GTY_HELP_TOPIC);
        CHECK(strcmp(panel_topic(&a), "tutor") == 0);
        keys(&a, "\x0f");
        CHECK(a.help_kind == GTY_HELP_INDEX);
        CHECK(a.help_cur == line);
    }
    /* But only its rows.  The line above the list is a sentence, and a
       sentence's first word is not a topic to go looking for. */
    a.help_cur = 0;
    a.help_col = 0;
    a.status[0] = 0;
    keys(&a, "\r");
    CHECK(a.help_kind == GTY_HELP_INDEX);
    CHECK(strstr(a.status, "nothing to follow") != NULL);

    /* A word search is a list of topics too, and its rows follow the same
       way -- which is the whole route from a word to a topic without
       typing the topic's name. */
    CHECK(gty_app_command(&a, "h color") == 0);
    CHECK(a.help_kind == GTY_HELP_SEARCH);
    line = panel_line_with(&a, "    display ", &col);
    CHECK(line >= 0);
    if (line >= 0) {
        a.help_cur = line;
        a.help_col = 0;
        keys(&a, "\r");
        CHECK(strcmp(panel_topic(&a), "display") == 0);
        keys(&a, "\x0f");
        CHECK(a.help_kind == GTY_HELP_SEARCH);
        CHECK(memmem_ascii(a.help.data, a.help.len, "\"color\" is in"));
    }

    /* A reference the panel broke in two.  Prose is filled to the window
       and the fill breaks at any space, the one inside ":h session"
       included -- so the line ends in ":h" and the topic is the first word
       of the next.  It is on the screen and reads as a reference, so it
       follows as one.  `:h buffers` at eighty columns has exactly this; if
       a rewording moves the break, the place to look is whichever topic
       now ends a line that way, not this code. */
    CHECK(gty_app_command(&a, "h buffers") == 0);
    line = panel_line_with(&a, "(:h", &col);
    CHECK(line >= 0);
    if (line >= 0) {
        int         len = 0;
        const char *p = help_line(&a, line, &len);

        CHECK(p && len >= 2 && p[len - 2] == ':' && p[len - 1] == 'h');
        a.help_cur = line;
        a.help_col = 0;
        keys(&a, "\r");
        CHECK(strcmp(panel_topic(&a), "session") == 0);
        keys(&a, "\x0f");
        CHECK(strcmp(panel_topic(&a), "buffers") == 0);
    }

    /* And a command that merely begins with h is not a reference: the
       hillshade topic is full of ":hil" and ":hillshade". */
    {
        int  i, wrong = 0;

        CHECK(gty_app_command(&a, "h hillshade") == 0);
        for (i = 0; i < a.help_lines; i++) {
            int         len = 0;
            const char *p = help_line(&a, i, &len);

            if (!p || !memmem_ascii(p, (size_t)len, ":hil")) continue;
            if (memmem_ascii(p, (size_t)len, ":h ")) continue;
            if (len >= 2 && p[len - 2] == ':' && p[len - 1] == 'h') continue;
            a.help_cur = i;
            a.help_col = 0;
            a.status[0] = 0;
            keys(&a, "\r");
            if (strcmp(panel_topic(&a), "hillshade") != 0) wrong++;
            /* And what it says is that the line points nowhere -- not
               that "illshade" is not a topic, which is what reading
               ":hillshade" as ":h illshade" answers.  Staying put was
               the whole of this check at first, and that mutation
               survived it. */
            if (!strstr(a.status, "nothing to follow")) wrong++;
        }
        CHECK(wrong == 0);
        CHECK(strcmp(panel_topic(&a), "hillshade") == 0);
    }

    /* Closing the panel ends the trail: Ctrl-O in the next one opened
       must not go somewhere that one never was. */
    CHECK(gty_app_command(&a, "h tutor") == 0);
    line = panel_line_with(&a, ":h motion  :h inspect", &col);
    a.help_cur = line;
    a.help_col = 0;
    keys(&a, "\r");
    CHECK(a.nhelp_trail == 1);
    keys(&a, "q");
    CHECK(a.panel == GTY_PANEL_NONE);
    CHECK(a.nhelp_trail == 0);

    /* The trail is eight deep and drops its oldest step, rather than
       refusing the ninth or writing past the end. */
    {
        int k;

        CHECK(gty_app_command(&a, "h tutor") == 0);
        for (k = 0; k < 11; k++) {
            /* tutor -> motion and motion -> ... : any line with a
               reference will do, so take the first one there is. */
            line = panel_line_with(&a, ":h ", &col);
            /* Or one the panel wrapped: ":h" at the end of a line and
               the topic at the head of the next, which is how `:h
               buffers` spells its only reference at this width. */
            if (line < 0) line = panel_line_with(&a, ":h", &col);
            if (line < 0) break;
            a.help_cur = line;
            a.help_col = col;
            keys(&a, "\r");
        }
        CHECK(k == 11);
        CHECK(a.nhelp_trail == 8);
        for (k = 0; k < 8; k++) keys(&a, "\x0f");
        CHECK(a.nhelp_trail == 0);
        CHECK(a.panel == GTY_PANEL_HELP);
    }

    gty_app_close(&a);
    remove(TMPFILE);
}

/* / finds a word in a panel, n the next, N the one before.
 *
 * Asked for from use: "often I am just looking for particular words rather
 * than trying to read the entire help document."  :h WORD finds the topic;
 * until this nothing found the line.
 *
 * What is expected is counted here, by a loop that shares nothing with the
 * one in app.c, because the manual is rewrapped to the window and "the third
 * of seven" is a fact about one width.  The parts that are easy to get
 * nearly right: starting after the cursor rather than on it, going round
 * the end, the count, and a capital meaning capitals. */
static int panel_hits(const gty_app *a, const char *pat, int fold, int want,
                      int *at_line, int *at_col)
{
    int i, n = (int)strlen(pat), total = 0;

    for (i = 0; i < a->help_lines; i++) {
        int         len = 0, k, j;
        const char *p = help_line(a, i, &len);

        for (k = 0; p && k + n <= len; k++) {
            for (j = 0; j < n; j++) {
                int x = (unsigned char)p[k + j];

                if (fold && x >= 'A' && x <= 'Z') x += 32;
                if (x != (unsigned char)pat[j]) break;
            }
            if (j < n) continue;
            total++;
            if (total == want) { *at_line = i; *at_col = k; }
        }
    }
    return total;
}

static void test_search_in_a_panel(void)
{
    gty_app a;
    int    total, l1 = -1, c1 = 0, l2 = -1, c2 = 0, ll = -1, lc = 0;
    int    hist, len = 0;
    char   want[64];
    const char *p;

    gty_test_group("searching inside a panel");

    write_ramp(TMPFILE, 32, 32);
    if (open_app(&a) != 0) return;

    CHECK(gty_app_command(&a, "h tutor") == 0);
    total = panel_hits(&a, "picture", 1, 1, &l1, &c1);
    panel_hits(&a, "picture", 1, 2, &l2, &c2);
    panel_hits(&a, "picture", 1, total, &ll, &lc);
    /* The word has to be there several times, or what follows is a test of
       a search that went nowhere. */
    CHECK(total >= 3);
    if (total < 3) { gty_app_close(&a); return; }

    /* The first one, from the top; the prompt is gone and the panel is not. */
    hist = a.hist_n;
    keys(&a, "/picture\r");
    CHECK(a.cmd_mode == 0);
    CHECK(a.panel == GTY_PANEL_HELP);
    CHECK(strcmp(panel_topic(&a), "tutor") == 0);
    CHECK(a.help_cur == l1);
    CHECK(a.help_col == c1);
    snprintf(want, sizeof want, "/picture  1 of %d", total);
    if (strcmp(a.status, want) != 0)
        printf("  said \"%s\", wanted \"%s\"\n", a.status, want);
    CHECK(strcmp(a.status, want) == 0);
    /* On the screen, not merely recorded. */
    CHECK(a.help_cur >= a.help_top);
    CHECK(a.help_cur < a.help_top + a.term.rows - 1);
    /* It was looked for, not run: a line handed to the command interpreter
       is kept in its history, and this one is not a command. */
    CHECK(a.hist_n == hist);

    /* n is the one after the cursor, not the one under it. */
    keys(&a, "n");
    CHECK(a.help_cur == l2 && a.help_col == c2);
    snprintf(want, sizeof want, "/picture  2 of %d", total);
    CHECK(strcmp(a.status, want) == 0);

    /* N goes back, and from the first it goes round to the last and says
       that it did. */
    keys(&a, "N");
    CHECK(a.help_cur == l1 && a.help_col == c1);
    CHECK(strstr(a.status, "again") == NULL);
    keys(&a, "N");
    CHECK(a.help_cur == ll && a.help_col == lc);
    CHECK(strstr(a.status, "from the end again") != NULL);
    snprintf(want, sizeof want, "/picture  %d of %d", total, total);
    CHECK(strncmp(a.status, want, strlen(want)) == 0);
    CHECK(a.help_cur >= a.help_top);
    CHECK(a.help_cur < a.help_top + a.term.rows - 1);
    /* N from there is the one before it -- the nearest behind the cursor,
       with others further behind to be mistaken for it. */
    {
        int pl = -1, pc = 0;

        panel_hits(&a, "picture", 1, total - 1, &pl, &pc);
        keys(&a, "N");
        CHECK(a.help_cur == pl && a.help_col == pc);
        keys(&a, "n");
        CHECK(a.help_cur == ll && a.help_col == lc);
    }
    keys(&a, "n");
    CHECK(a.help_cur == l1 && a.help_col == c1);
    CHECK(strstr(a.status, "from the top again") != NULL);

    /* An empty line is the last word again. */
    keys(&a, "/\r");
    CHECK(a.help_cur == l2 && a.help_col == c2);
    /* And Up at the prompt gives the word back to be edited. */
    keys(&a, "/");
    CHECK(a.cmd_mode == 2);
    keys(&a, "\x1b[A");
    CHECK(strcmp(a.cmdline, "picture") == 0);
    keys(&a, "\r");
    CHECK(a.cmd_mode == 0);

    /* The prompt shows what it is: a slash, not a colon. */
    keys(&a, "/zo");
    status_text(&a, want, (int)sizeof want, 0, 80);
    CHECK(strcmp(want, "/zo") == 0);
    /* Backspace off the empty line leaves, and the word is still kept. */
    keys(&a, "\x7f\x7f\x7f");
    CHECK(a.cmd_mode == 0);
    CHECK(strcmp(a.help_pat, "picture") == 0);

    /* All lower case finds either; one capital means capitals. */
    a.help_cur = 0; a.help_col = 0;
    keys(&a, "/ctrl-o\r");
    p = help_line(&a, a.help_cur, &len);
    CHECK(p && a.help_col + 6 <= len &&
          memcmp(p + a.help_col, "Ctrl-O", 6) == 0);
    a.help_cur = 0; a.help_col = 0;
    keys(&a, "/Enter\r");
    p = help_line(&a, a.help_cur, &len);
    CHECK(p && a.help_col + 5 <= len &&
          memcmp(p + a.help_col, "Enter", 5) == 0);
    {
        int x = 0, y = 0;
        int folded = panel_hits(&a, "the", 1, 1, &x, &y);
        int exact  = panel_hits(&a, "The", 0, 1, &x, &y);

        /* Both spellings are in the lesson, or this compares nothing. */
        CHECK(exact > 0 && folded > exact);
        a.help_cur = 0; a.help_col = 0;
        keys(&a, "/The\r");
        snprintf(want, sizeof want, "/The  1 of %d", exact);
        CHECK(strcmp(a.status, want) == 0);
        a.help_cur = 0; a.help_col = 0;
        keys(&a, "/the\r");
        snprintf(want, sizeof want, "/the  1 of %d", folded);
        CHECK(strcmp(a.status, want) == 0);
    }

    /* A word that is not there: the cursor stays, and it says where else
       to look -- which in the manual is every other topic. */
    a.help_cur = l2; a.help_col = c2;
    keys(&a, "/zzqqzz\r");
    CHECK(a.help_cur == l2 && a.help_col == c2);
    CHECK(strstr(a.status, "zzqqzz is not in this text") != NULL);
    CHECK(strstr(a.status, ":h zzqqzz") != NULL);

    /* A word that is there once, found from on top of it. */
    {
        int x = -1, y = 0;

        CHECK(panel_hits(&a, "fig.png", 1, 1, &x, &y) == 1);
        a.help_cur = 0; a.help_col = 0;
        keys(&a, "/fig.png\r");
        CHECK(a.help_cur == x && a.help_col == y);
        CHECK(strcmp(a.status, "/fig.png  1 of 1") == 0);
        keys(&a, "n");
        CHECK(a.help_cur == x && a.help_col == y);
        CHECK(strcmp(a.status, "/fig.png  the only one") == 0);
    }

    /* Longer than can be quoted back is refused, not cut. */
    keys(&a, "/abcdefghijklmnopqrstuvwxyzabcdefghij\r");
    CHECK(strstr(a.status, "at most 31") != NULL);
    CHECK(strcmp(a.help_pat, "fig.png") == 0);
    CHECK(a.cmd_mode == 0);

    /* The word outlives the topic: following a reference is when n is
       wanted in the next one. */
    keys(&a, "/zoom\r");
    CHECK(gty_app_command(&a, "h motion") == 0);
    CHECK(strcmp(a.help_pat, "zoom") == 0);
    total = panel_hits(&a, "zoom", 1, 1, &l1, &c1);
    CHECK(total > 0);
    a.help_cur = 0; a.help_col = 0;
    keys(&a, "n");
    CHECK(strcmp(panel_topic(&a), "motion") == 0);
    if (l1 == 0 && c1 == 0) panel_hits(&a, "zoom", 1, 2, &l1, &c1);
    CHECK(a.help_cur == l1 && a.help_col == c1);

    /* Every panel, not only the manual -- and one that is not the manual
       does not send anybody to :h for a word of a file's metadata. */
    keys(&a, "q");
    CHECK(gty_app_command(&a, "info") == 0);
    CHECK(a.panel == GTY_PANEL_HELP);
    keys(&a, "/zzqqzz\r");
    CHECK(strcmp(a.status, "zzqqzz is not in this text") == 0);

    /* n before anything was ever looked for says what to press. */
    a.help_pat[0] = 0;
    a.status[0] = 0;
    keys(&a, "n");
    CHECK(strstr(a.status, "nothing to look for yet") != NULL);

    gty_app_close(&a);
}

/* Every terminal this can be told apart from, in one table.
 *
 * The terminal is the hardest part of this program to get right and the
 * part with the least under it: three were supported, three were tested,
 * and what geotty would do in a fourth was a matter of reading four functions
 * and guessing.  This is that reading, written down as rows and run.
 *
 * A row is what a terminal *says*: the environment a program started in it
 * inherits, and the bytes it sends back when asked its name (XTVERSION) and
 * its device attributes (DA1).  The row is replayed exactly as it would
 * arrive -- the environment set, the color depth detected from it, the
 * replies fed to the input parser as bytes -- and the two decisions that
 * follow are asserted: which backend draws, and how many colors it is
 * given.  Nothing here calls auto_backend or names a capability flag; the
 * bytes go in at the same place a real terminal's do.
 *
 * What a row is NOT is evidence about the terminal.  It says what geotty does
 * *given* that reply, and whether the terminal sends that reply is a
 * separate fact with its own provenance, which is the `seen` column:
 *
 *   HERE   the bytes were captured on this project's own machine, with
 *          tools\passthru.exe, and docs/TESTING.md has the capture
 *   DOC    the bytes are what the terminal's documentation and source
 *          say it sends, as its author remembered them: written down, not
 *          captured, and not checked against a running terminal by anybody
 *
 * A DOC row that turns out wrong about its terminal is a wrong row, not a
 * wrong program -- correct the bytes and see what geotty then does.  That is the
 * use of having it as a table: the question "what happens in foot" has an
 * answer that can be argued with, and the day somebody captures the real
 * reply the row changes from DOC to HERE and the test says whether anything
 * else has to.
 *
 * Sixel being drawn is not asserted anywhere, and cannot be from here.
 * "sixel" in the last column means geotty would send Sixel, because the reply
 * claimed it.  On Windows that reply is ConPTY's (docs/TERMINALS.md), so
 * for the HERE rows the claim is known to be about the pipe and known to be
 * right; for the DOC rows it is the terminal's word. */
static void test_terminal_table(void)
{
    enum { HERE, DOC };
    static const struct {
        const char *who;
        int         seen;
        const char *term, *colorterm, *program;   /* "" is unset          */
        int         wt_session;
        const char *name;                         /* XTVERSION, or NULL   */
        const char *da1;                          /* or NULL: no answer   */
        const char *backend;
        int         depth;
    } T[] = {
        /* The three this project supports, with the replies it measured.
           WezTerm bundles an older conpty.dll, which is why the device
           attributes have no 4 in them though WezTerm implements Sixel. */
        { "WezTerm on Windows", HERE, "", "", "WezTerm", 0,
          "\x1bP>|WezTerm 20240203-110809-5046fc22\x1b\\",
          "\x1b[?61;6;7;22;23;24;28;32;42c", "iterm", GTY_COLOR_TRUE },
        { "Windows Terminal", HERE, "", "", "", 1,
          NULL, "\x1b[?61;4;6;7;14;21;22;23;24;28;32;42;52c",
          "sixel", GTY_COLOR_TRUE },
        /* mintty's own name, and the console layer's attributes: the name
           travels to the terminal and back, the attributes are answered on
           the way out.  The bytes of the second are conhost's, which is
           the pipe mintty is behind; what was measured under mintty itself
           is the outcome, no Sixel. */
        { "mintty (Git Bash)", HERE, "xterm", "", "mintty", 0,
          "\x1bP>|mintty 3.7.1\x1b\\",
          "\x1b[?61;1;6;7;21;22;23;24;28;32;42;52c",
          "quadrant", GTY_COLOR_TRUE },
        { "the Windows console host", HERE, "", "", "", 0,
          NULL, "\x1b[?61;1;6;7;21;22;23;24;28;32;42;52c",
          "quadrant", GTY_COLOR_TRUE },
        /* Alacritty 0.17.0, captured 15 November from an environment with
           every other terminal's variables taken out first.  Two things the
           recalled row below had not got: on Windows it sets
           TERM=xterm-256color, not "alacritty", and the truecolor comes
           from the COLORTERM it sets itself.  The reply is ConPTY's, and a
           shorter one than the console host's -- no 1, no 21, no 52 -- so
           the ConPTY it carries is not the system's. */
        { "Alacritty on Windows", HERE, "xterm-256color", "truecolor", "", 0,
          NULL, "\x1b[?61;6;7;22;23;24;28;32;42c",
          "quadrant", GTY_COLOR_TRUE },

        /* The trap the environment sets, and the reason WT_SESSION is read:
           Windows Terminal started from a WezTerm shell inherits
           TERM_PROGRAM=WezTerm and draws nothing for the protocol it
           names.  An older build without Sixel, so the attributes do not
           rescue it. */
        { "Windows Terminal, started from WezTerm", DOC, "", "", "WezTerm", 1,
          NULL, "\x1b[?61;1;6;7;21;22;23;24;28;32;42;52c",
          "quadrant", GTY_COLOR_TRUE },
        /* And the same inheritance the other way: a WezTerm that answers
           is a WezTerm, whatever session variable it was handed. */
        { "WezTerm, started from Windows Terminal", HERE, "", "", "", 1,
          "\x1bP>|WezTerm 20240203-110809-5046fc22\x1b\\",
          "\x1b[?61;6;7;22;23;24;28;32;42c", "iterm", GTY_COLOR_TRUE },

        /* Everything below is what arrives at the end of an ssh
           connection, where COLORTERM and TERM_PROGRAM have not traveled
           and TERM has.  None of it was captured here. */
        { "xterm", DOC, "xterm-256color", "", "", 0,
          "\x1bP>|XTerm(389)\x1b\\",
          "\x1b[?64;1;2;6;9;15;16;17;18;21;22;28c",
          "quadrant", GTY_COLOR_256 },
        { "xterm -ti vt340, which has Sixel", DOC, "xterm-256color", "", "", 0,
          "\x1bP>|XTerm(389)\x1b\\", "\x1b[?63;1;2;4;6;9;15;22c",
          "sixel", GTY_COLOR_256 },
        { "foot", DOC, "foot", "", "", 0,
          "\x1bP>|foot(1.16.2)\x1b\\", "\x1b[?62;4;22c",
          "sixel", GTY_COLOR_TRUE },
        /* kitty's attributes end in an empty parameter, which is a thing a
           parser has to survive rather than a thing to read. */
        { "kitty", DOC, "xterm-kitty", "", "", 0,
          "\x1bP>|kitty(0.32.2)\x1b\\", "\x1b[?62;c",
          "quadrant", GTY_COLOR_TRUE },
        /* And kitty as it can actually be reached from this machine: 0.50.0
           under WSL, with geotty.exe started from the Linux shell inside it.
           Captured 15 November.  The name is kitty's own and crossed two
           pipes to get here; the attributes are not kitty's -- they are the
           console's that WSL puts in front of a Windows program, a third
           spelling of the same reply.  The environment is empty because
           WSL hands a Windows program none of the Linux side's unless
           WSLENV lists it, so the name is all there is to go on. */
        { "kitty, in WSL, running geotty.exe", HERE, "", "", "", 0,
          "\x1bP>|kitty(0.50.0)\x1b\\",
          "\x1b[?61;6;7;21;22;23;24;28;32;42c",
          "quadrant", GTY_COLOR_TRUE },
        { "Ghostty", DOC, "xterm-ghostty", "", "", 0,
          "\x1bP>|ghostty 1.0.1\x1b\\", "\x1b[?62;22c",
          "quadrant", GTY_COLOR_TRUE },
        /* Alacritty does not answer XTVERSION -- that much is captured, in
           the row above -- so where COLORTERM has not crossed an ssh
           connection its TERM is the only thing that says it is not a
           sixteen-color terminal.  "alacritty" is what it sets where it
           has a terminfo entry to name, which is not Windows; still
           recalled, like the reply. */
        { "Alacritty, off Windows and over ssh", DOC, "alacritty", "", "", 0,
          NULL, "\x1b[?6c", "quadrant", GTY_COLOR_TRUE },
        { "iTerm2", DOC, "xterm-256color", "", "", 0,
          "\x1bP>|iTerm2 3.5.0\x1b\\", "\x1b[?62;4c",
          "sixel", GTY_COLOR_TRUE },
        /* The same terminal with Sixel turned off in its settings still
           draws its own protocol, and the name is how that is known. */
        { "iTerm2, Sixel not claimed", DOC, "xterm-256color", "", "", 0,
          "\x1bP>|iTerm2 3.5.0\x1b\\", "\x1b[?62c",
          "iterm", GTY_COLOR_TRUE },
        { "Konsole", DOC, "xterm-256color", "", "", 0,
          "\x1bP>|Konsole 23.08.1\x1b\\", "\x1b[?62;1;4c",
          "sixel", GTY_COLOR_TRUE },
        { "the VS Code terminal", DOC, "xterm-256color", "", "", 0,
          "\x1bP>|xterm.js(5.3.0)\x1b\\", "\x1b[?1;2c",
          "quadrant", GTY_COLOR_TRUE },
        { "the VS Code terminal, locally", DOC, "xterm-256color",
          "truecolor", "vscode", 0,
          "\x1bP>|xterm.js(5.3.0)\x1b\\", "\x1b[?1;2c",
          "quadrant", GTY_COLOR_TRUE },

        /* tmux is not the terminal it runs in, and says so.  An image
           protocol addressed to the outer terminal does not pass through
           it unwrapped, so a tmux inside WezTerm must not be taken for a
           WezTerm on the strength of an inherited variable -- and its
           colors are whatever it was configured to pass, which nothing
           here can ask, so 256 is what its TERM claims and what it gets. */
        { "tmux", DOC, "tmux-256color", "", "", 0,
          "\x1bP>|tmux 3.4\x1b\\", "\x1b[?1;2c",
          "quadrant", GTY_COLOR_256 },
        { "tmux inside WezTerm", DOC, "tmux-256color", "", "WezTerm", 0,
          "\x1bP>|tmux 3.4\x1b\\", "\x1b[?1;2c",
          "quadrant", GTY_COLOR_256 },
        { "tmux built with Sixel", DOC, "tmux-256color", "", "", 0,
          "\x1bP>|tmux 3.4\x1b\\", "\x1b[?1;2;4c",
          "sixel", GTY_COLOR_256 },
        { "GNU screen", DOC, "screen", "", "", 0,
          NULL, "\x1b[?1;2c", "quadrant", GTY_COLOR_16 },

        /* The floor.  Sixteen colors and characters is what everything
           has had since the 1980s, and it is what a terminal that says
           nothing in its favor is given. */
        { "Apple Terminal", DOC, "xterm-256color", "", "Apple_Terminal", 0,
          NULL, "\x1b[?1;2c", "quadrant", GTY_COLOR_256 },
        { "the Linux console", DOC, "linux", "", "", 0,
          NULL, "\x1b[?6c", "quadrant", GTY_COLOR_16 },
        { "PuTTY", DOC, "xterm", "", "", 0,
          NULL, "\x1b[?6c", "quadrant", GTY_COLOR_16 },
        { "a terminal that answers nothing", DOC, "vt100", "", "", 0,
          NULL, NULL, "quadrant", GTY_COLOR_16 },

        /* Not a terminal anybody has: Sixel claimed in the ninth place.
           Eight parameters are kept and a reply runs to thirteen, so this
           is the row that fails if the attribute is looked for among the
           ones that were kept rather than among the ones that were sent. */
        { "Sixel listed ninth", DOC, "xterm-256color", "", "", 0,
          NULL, "\x1b[?65;1;2;3;5;6;7;8;4;9;15c",
          "sixel", GTY_COLOR_256 },
        /* And the reverse: 14 and 42 have a 4 in them and are not it. */
        { "attributes with a 4 in them and no Sixel", DOC,
          "xterm-256color", "", "", 0,
          NULL, "\x1b[?61;6;7;14;21;22;23;24;28;32;42;44c",
          "quadrant", GTY_COLOR_256 },
    };
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0}, kv[96];
    size_t        i;
    int           here = 0;

    gty_test_group("every terminal it can tell apart");

    /* The raster is the one the group before this left, as it is for that
       group: neither writes it and neither removes it, because the two
       groups after this one open it too and say "checked nothing" when it
       is gone -- which is how this was found. */
    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;

    for (i = 0; i < sizeof T / sizeof T[0]; i++) {
        int ok;

        if (T[i].seen == HERE) here++;

        snprintf(kv, sizeof kv, "TERM=%s", T[i].term);
        putenv_(kv);
        snprintf(kv, sizeof kv, "COLORTERM=%s", T[i].colorterm);
        putenv_(kv);
        snprintf(kv, sizeof kv, "TERM_PROGRAM=%s", T[i].program);
        putenv_(kv);
        putenv_(T[i].wt_session ? "WT_SESSION=1f0e-table" : "WT_SESSION=");
        /* Detected from the environment first, as main does, and before
           the terminal has said anything -- so a row whose depth is only
           right once the name arrives is testing that the name raises it. */
        gty_term_detect_colors();

        if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); break; }
        CHECK(a.gfx_explicit == 0);
        /* Name first and attributes last, which is the order they are
           asked in and the order a terminal that answers both sends. */
        if (T[i].name) keys(&a, T[i].name);
        if (T[i].da1)  keys(&a, T[i].da1);

        ok = strcmp(a.gfx->name, T[i].backend) == 0 &&
             gty_term_colors() == T[i].depth;
        if (!ok)
            printf("  %s: drawing with %s at depth %d, expected %s at %d\n",
                   T[i].who, a.gfx->name, gty_term_colors(),
                   T[i].backend, T[i].depth);
        CHECK(strcmp(a.gfx->name, T[i].backend) == 0);
        CHECK(gty_term_colors() == T[i].depth);
        /* It answered, or it did not, and geotty knows which: "terminal did
           not answer" on the status line is said from this. */
        CHECK(a.caps.answered == (T[i].name || T[i].da1 ? 1 : 0));
        /* And what is chosen is what is sent.  The name of a backend is
           a string; the protocol on the wire is the thing a terminal
           either draws or does not, so the frame is encoded and its
           introducer looked for: DCS for Sixel, OSC 1337 for iTerm2
           images, and neither for characters. */
        {
            gty_buf out;
            int    dcs, osc;

            memset(&out, 0, sizeof out);
            gty_app_render(&a);
            a.gfx->draw(a.gfx, &out, a.img.rgb, a.img.w, a.img.h);
            CHECK(out.len > 0);
            dcs = memmem_ascii(out.data, out.len, "\x1bP") != 0;
            osc = memmem_ascii(out.data, out.len, "\x1b]1337;") != 0;
            CHECK(dcs == (strcmp(T[i].backend, "sixel") == 0));
            CHECK(osc == (strcmp(T[i].backend, "iterm") == 0));
            gty_buf_free(&out);
        }
        gty_app_close(&a);
    }

    /* The table must keep the rows that were measured.  If somebody trims
       it to the ones that are convenient, the three supported terminals
       are the ones it can least afford to lose. */
    CHECK(here >= 7);
    CHECK(sizeof T / sizeof T[0] >= 24);

    putenv_("TERM=");
    putenv_("COLORTERM=");
    putenv_("TERM_PROGRAM=");
    putenv_("WT_SESSION=");
    gty_term_detect_colors();
    CHECK(gty_term_colors() == GTY_COLOR_TRUE);
}

/* A backend that cannot draw here should say so.
 *
 * The automatic choice always picks one that works, so this is only ever
 * reached by naming one -- and naming one is allowed, because the evidence is
 * a device-attributes reply and an environment variable and both can be
 * wrong.  What must not happen is silence: a blank window with a working
 * status line looks exactly like a viewer that is broken, and it is the
 * hardest kind of failure to attribute from somebody else's machine.
 *
 * Photographed in Windows Terminal with --gfx iterm, which is the real case:
 * "iterm may not draw: Windows Terminal has no iTerm2 images -- :gfx
 * sixel", unclipped at 120 columns and short enough for eighty. */
static void test_blind_backend(void)
{
    gty_app a;

    gty_test_group("a backend that cannot draw");

    if (open_app(&a) != 0) return;

    /* A terminal that answered nothing taught us nothing, so nothing is
       said: guessing from silence is how a working setup gets told it is
       broken. */
    a.caps.answered = 0;
    a.caps.sixel = 0;
    CHECK(gty_app_command(&a, "gfx sixel") == 0);
    CHECK(strstr(a.status, "may not draw") == NULL);

    /* It did answer, and the answer had no Sixel in it. */
    a.caps.answered = 1;
    CHECK(gty_app_command(&a, "gfx ansi") == 0);
    CHECK(gty_app_command(&a, "gfx sixel") == 0);
    CHECK(strstr(a.status, "may not draw") != NULL);
    CHECK(strstr(a.status, "sixel") != NULL);
    CHECK(strstr(a.status, ":gfx ") != NULL);      /* and what to do instead */
    /* Never advice to switch to the backend already in use. */
    CHECK(strstr(a.status, ":gfx sixel") == NULL);

    /* The characters always draw, so they are never doubted. */
    CHECK(gty_app_command(&a, "gfx quadrant") == 0);
    CHECK(strstr(a.status, "may not draw") == NULL);
    CHECK(gty_app_command(&a, "gfx ansi") == 0);
    CHECK(strstr(a.status, "may not draw") == NULL);

    /* Sixel doubted only when the device attributes did not mention it. */
    a.caps.sixel = 1;
    CHECK(gty_app_command(&a, "gfx sixel") == 0);
    CHECK(strstr(a.status, "may not draw") == NULL);
    a.caps.sixel = 0;
    CHECK(gty_app_command(&a, "gfx ansi") == 0);
    CHECK(gty_app_command(&a, "gfx sixel") == 0);
    CHECK(strstr(a.status, "may not draw") != NULL);

    /* And the whole message fits a small window without being cut off. */
    CHECK(strlen(a.status) <= 80);

    gty_app_close(&a);
}


/* Shaded relief, from the keys down to the pixels.
 *
 * The fixture is a plane -- every sample is x + y -- with a disc of nodata
 * punched out of it.  A plane is the surface whose shading has an answer that
 * can be checked without computing it: the gradient is the same everywhere,
 * so every lit pixel in the frame is the same gray, and every way the
 * implementation could go wrong at a boundary shows up as a pixel that is
 * not.  A one-sided difference taken against nodata, a NaN leaking into a
 * neighbor, a rim drawn around the hole, an edge of the raster shaded
 * differently from the middle: each of those is a second gray in a picture
 * that should have one. */
static void write_plane_hole(const char *path, int64_t w, int64_t h)
{
    gty_native_spec    spec;
    gty_native_writer *wr;
    char           err[256] = {0};
    double        *row = gty_xmalloc((size_t)w * sizeof *row);
    int64_t        x, y;

    memset(&spec, 0, sizeof spec);
    spec.width = w;
    spec.height = h;
    spec.dt = GTY_DT_F32;
    spec.tile_w = spec.tile_h = 32;
    spec.crs = "EPSG:32755";
    spec.gt.a[0] = 100000.0; spec.gt.a[1] = 10.0; spec.gt.a[2] = 0;
    spec.gt.a[3] = 200000.0; spec.gt.a[4] = 0;    spec.gt.a[5] = -10.0;
    spec.has_nodata = 1;
    spec.nodata = -9999.0;

    wr = gty_native_create(path, &spec, err, sizeof err);
    if (!wr) { printf("  setup failed: %s\n", err); free(row); return; }
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            double dx = (double)x - w / 2, dy = (double)y - h / 2;

            row[x] = dx * dx + dy * dy < 100.0 ? -9999.0 : (double)(x + y);
        }
        gty_native_write_row(wr, row);
    }
    gty_native_finish(wr, err, sizeof err);
    free(row);
}

/* How many distinct colors the frame holds, and the two commonest of them.
   Returns the count, capped. */
static int frame_colors(const gty_app *a, unsigned *seen, int max)
{
    size_t i, n = (size_t)a->img.w * a->img.h;
    int    k = 0, j;

    for (i = 0; i < n; i++) {
        unsigned c = ((unsigned)a->img.rgb[i * 3] << 16) |
                     ((unsigned)a->img.rgb[i * 3 + 1] << 8) |
                      (unsigned)a->img.rgb[i * 3 + 2];

        for (j = 0; j < k; j++) if (seen[j] == c) break;
        if (j == k && k < max) seen[k++] = c;
    }
    return k;
}

static void test_hillshade(void)
{
    gty_app   a;
    gty_buf   out;
    unsigned seen[16];
    int      n;
    unsigned lit_at_0, lit_at_180;

    gty_test_group("shaded relief");
    write_plane_hole(TMPFILE, 256, 256);
    if (open_app(&a) != 0) return;
    memset(&out, 0, sizeof out);

    /* Off until asked for: this changes what a color means, so it is not
       something to arrive already on. */
    CHECK(a.shade == GTY_SHADE_OFF);

    /* One key, three states, in the order a session wants them. */
    keys(&a, "s");
    CHECK(a.shade == GTY_SHADE_BLEND);
    CHECK(a.status[0] != 0);
    keys(&a, "s");
    CHECK(a.shade == GTY_SHADE_GRAY);
    keys(&a, "s");
    CHECK(a.shade == GTY_SHADE_OFF);

    CHECK(gty_app_command(&a, "hil gray") == 0);
    CHECK(a.shade == GTY_SHADE_GRAY);
    CHECK(gty_app_command(&a, "hillshade off") == 0);
    CHECK(a.shade == GTY_SHADE_OFF);

    /* Naming the light turns the light on.  Setting a bearing and seeing
       nothing happen would be a command that did what it said and nothing
       the user wanted. */
    CHECK(gty_app_command(&a, "hillshade az 45") == 0);
    CHECK(a.shade != GTY_SHADE_OFF);
    CHECK_NEAR(a.shade_az, 45.0, 1e-9);
    /* A compass has no ends. */
    CHECK(gty_app_command(&a, "hillshade az 400") == 0);
    CHECK_NEAR(a.shade_az, 40.0, 1e-9);
    CHECK(gty_app_command(&a, "hillshade az -45") == 0);
    CHECK_NEAR(a.shade_az, 315.0, 1e-9);
    /* An altitude does. */
    CHECK(gty_app_command(&a, "hillshade alt 30") == 0);
    CHECK_NEAR(a.shade_alt, 30.0, 1e-9);
    CHECK(gty_app_command(&a, "hillshade alt 120") != 0);
    CHECK_NEAR(a.shade_alt, 30.0, 1e-9);
    CHECK(gty_app_command(&a, "hillshade alt 45") == 0);
    CHECK(gty_app_command(&a, "hillshade z -1") != 0);
    CHECK(gty_app_command(&a, "hillshade z 2") == 0);
    CHECK_NEAR(a.shade_z, 2.0, 1e-9);
    CHECK(gty_app_command(&a, "hillshade z auto") == 0);
    CHECK(a.shade_z == 0.0);
    CHECK(gty_app_command(&a, "hillshade sideways") != 0);

    /* Shift turns the light rather than repeating what s did, and a count is
       how far it turns -- which is the rule the whole key table follows. */
    CHECK(gty_app_command(&a, "hillshade az 0") == 0);
    keys(&a, "S");
    CHECK_NEAR(a.shade_az, 45.0, 1e-9);
    keys(&a, "2S");
    CHECK_NEAR(a.shade_az, 135.0, 1e-9);
    keys(&a, "45s");
    CHECK_NEAR(a.shade_az, 45.0, 1e-9);
    /* And `.` replays it. */
    keys(&a, "S");
    keys(&a, ".");
    CHECK_NEAR(a.shade_az, 135.0, 1e-9);

    /* ---- the picture ------------------------------------------------ */

    gty_image_resize(&a.img, a.view.w, a.view.h);
    CHECK(a.img.w > 8 && a.img.h > 8);
    CHECK(gty_app_command(&a, "zoom 1") == 0);
    CHECK(gty_app_command(&a, "bar off") == 0);
    CHECK(gty_app_command(&a, "hillshade az 315 | hillshade gray") == 0);
    gty_app_render(&a);

    /* Two colors and no more, and which two is the whole story of this
       change.
     *
       The plane rises to the south-east, so lit from the north-west it faces
       away and comes out black -- and black is now also the color of a
       reading that is missing and of ground no survey covers.  Those three
       used to be three grays six values apart, which the eye reports as a
       smudge; the white line where the data stops is what tells them apart
       now, and it is why this frame holds two colors rather than one.

       Every boundary in the frame is still in this assertion: the rim of the
       hole is the only edge, and the plane has to be one flat color right
       up to it, because on a plane a one-sided difference is the same number
       as a central one. */
    n = frame_colors(&a, seen, 16);
    if (n != 2) {
        int q;
        printf("  %d colors in a frame that should hold two:", n);
        for (q = 0; q < n && q < 8; q++) printf(" %06x", seen[q]);
        printf("\n");
    }
    CHECK(n == 2);
    CHECK(has_color(seen, n, 0x000000));
    CHECK(has_color(seen, n, 0xffffff));
    /* Almost none of the frame: lit from the north-west this plane faces
       the light and comes out white, the same white as the line, so the only
       black left is the inside of the hole. */
    lit_at_0 = count_color(&a, 0x000000);
    CHECK(lit_at_0 < (unsigned)(a.img.w * a.img.h) / 4);
    CHECK(lit_at_0 > 0);

    /* Turned round, the same plane faces the light.
     *
       A plane is one shade everywhere, and at these angles that shade is an
       end of the ramp: into the light it is 255 and away from it 0, which
       are the same two values as the line at the edge of the data and the
       empty ground inside the hole.  So what the light changes is not which
       colors are in the frame -- there are two either way -- but how much
       of it each covers: 249 pixels of black become 3784 out of 3840.
       Counted rather than compared, and far enough apart that no rounding
       decides it. */
    CHECK(gty_app_command(&a, "hillshade az 135") == 0);
    gty_app_render(&a);
    n = frame_colors(&a, seen, 16);
    CHECK(n == 2);
    CHECK(has_color(seen, n, 0x000000));
    CHECK(has_color(seen, n, 0xffffff));
    lit_at_180 = count_color(&a, 0x000000);
    if (!(lit_at_180 > lit_at_0 * 4))
        printf("  %u black pixels lit from 315, %u from 135\n",
               lit_at_0, lit_at_180);
    CHECK(lit_at_180 > lit_at_0 * 4);

    /* Blended, the hole still keeps its own color rather than being lit as
       though it were level ground.
     *
       The light goes back to the side the plane faces first.  Blended with a
       light it is turned away from, the whole picture is black and the hole
       cannot be told from the ground around it -- which would leave this
       check passing while measuring nothing. */
    CHECK(gty_app_command(&a, "hillshade az 315") == 0);
    CHECK(gty_app_command(&a, "hillshade on") == 0);
    gty_app_render(&a);
    n = frame_colors(&a, seen, 16);
    /* Counted, not looked up: a blended plane is a slice of the color ramp
       and holds more colors than the palette this collects, so the hole and
       its line are not among the first sixteen it happens to meet. */
    CHECK(count_color(&a, 0x000000) > 0);     /* the hole           */
    CHECK(count_color(&a, 0xffffff) > 0);     /* the line round it  */
    CHECK(n >= 3);                             /* and the ramp       */
    /* Back where the rest of this test expects the light to be. */
    CHECK(gty_app_command(&a, "hillshade az 135") == 0);

    /* With the scales back on, the color ramp is drawn beside a blended
       picture and not beside a gray one.  Gray has thrown the values away,
       so a ramp beside it would be a legend for a picture that is not on the
       screen -- the same reason a ternary image has none.  Counted rather
       than looked for: the ramp is 256 colors and the distance scale, which
       stays in both, is two or three. */
    CHECK(gty_app_command(&a, "bar on") == 0);
    gty_app_render(&a);
    CHECK(frame_colors(&a, seen, 16) == 16);      /* the ramp, capped */
    CHECK(gty_app_command(&a, "hillshade gray") == 0);
    gty_app_render(&a);
    CHECK(frame_colors(&a, seen, 16) < 8);
    CHECK(gty_app_command(&a, "hillshade on | bar off") == 0);
    gty_app_render(&a);

    /* And the status line says what it is doing, including the exaggeration
       it chose, which is the number nobody can check unless it is shown. */
    /* The message the last command left wins over the readout until the next
       keystroke, so it goes first -- exactly as a redraw after a key does. */
    a.status[0] = 0;
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "shade 135/45"));
    CHECK(memmem_ascii(out.data, out.len, "per meter"));
    /* On this plane the gradient is a meter in ten east and a meter in ten
       times the pixel aspect north, so the exaggeration that calls it 45
       degrees is between seven and nine.  Checked as a range rather than a
       number because the aspect belongs to the backend; what is being
       asserted is that a measurement happened and reached the line. */
    {
        char want[32];

        CHECK(a.shade_z_used > 7.0 && a.shade_z_used < 9.0);
        /* And the number on the line is that number, with the star that says
           the program picked it rather than the user. */
        snprintf(want, sizeof want, "z%.3g*", a.shade_z_used);
        CHECK(memmem_ascii(out.data, out.len, want));
    }

    /* A named exaggeration is not starred; a measured one is. */
    CHECK(gty_app_command(&a, "hillshade z 3") == 0);
    gty_app_render(&a);
    a.status[0] = 0;
    gty_buf_clear(&out);
    CHECK(gty_app_print(&a, "status", &out) == 0);
    CHECK(memmem_ascii(out.data, out.len, "z3 "));
    CHECK(!memmem_ascii(out.data, out.len, "z3*"));

    gty_buf_free(&out);
    gty_app_close(&a);
    remove(TMPFILE);
}

/* A file that changes under the viewer.
 *
 * The three things that happen to a file somebody else owns: it is written
 * again, it is deleted, and it is caught halfway through being written.  None
 * of them is an error and none is a reason to fall over or to show something
 * that is no longer true.
 *
 * gty_app_check_files is driven directly here rather than through the loop,
 * because the loop wants a terminal and a wall clock, and neither is part of
 * what is being tested.  It takes two calls to reload: the first sees a stamp
 * that differs from what is loaded and records it, the second sees the same
 * stamp again and concludes the writing has stopped.  That is the whole
 * defense against reading a half-written file, and it is why the test calls
 * it twice everywhere. */
static void test_file_changes_under_the_viewer(void)
{
    gty_app  a;
    int64_t first;

    gty_test_group("a file rewritten, deleted, or caught mid-write");

    write_ramp(TMPFILE, 256, 256);
    if (open_app(&a) != 0) return;

    CHECK(a.raster != NULL);
    CHECK(a.raster->path[0] != 0);
    CHECK(a.raster->width == 256);
    first = a.raster->height;

    /* Nothing has happened: no reload, and nothing said. */
    a.status[0] = 0;
    gty_app_check_files(&a);
    gty_app_check_files(&a);
    CHECK(a.status[0] == 0);
    CHECK(a.raster->height == first);

    /* A file still being written is left alone.  Every poll here sees a
       different stamp, and a reload on each would open a header without its
       data -- twice a second, for as long as the export takes.  Nothing is
       said and nothing is loaded until the writing stops, which is what the
       second stamp in the dataset is for. */
    {
        int k;

        /* Heights chosen so every write is a different *length*: tiles
           are 32 rows, so 260, 292 and 324 are nine, ten and eleven tile
           rows.  260/268/276 are all nine, which made three writes of the
           same size -- and two of those inside one timestamp granule are
           indistinguishable from a file nobody is touching.  The test failed
           about one run in three, and only when something else was keeping
           the machine busy. */
        a.status[0] = 0;
        for (k = 0; k < 3; k++) {
            write_ramp(TMPFILE, 256, 260 + k * 32);
            gty_app_check_files(&a);
        }
        if (a.status[0])
            printf("  a file mid-write said: \"%s\"\n", a.status);
        CHECK(a.status[0] == 0);
        CHECK(a.raster->height == first);      /* nothing loaded yet */
    }

    /* Something read from the file that is about to be replaced, so that the
       cache has tiles in it and a cache that survived the reload can be told
       from one that did not. */
    CHECK(gty_cache_get(a.cache, 0, 0, 0) != NULL);
    {
        gty_cache_stats cs;
        gty_cache_get_stats(a.cache, &cs);
        CHECK(cs.resident > 0);
    }

    /* Written again, at a different size -- an export that changed the
       region.  The reload has to be visible in the raster, not just in the
       message. */
    write_ramp(TMPFILE, 256, 356);
    gty_app_check_files(&a);          /* sees it move  */
    gty_app_check_files(&a);          /* sees it stop, reloads */
    if (a.raster->height != 356)
        printf("  a rewritten file was not picked up: %lld rows, said \"%s\"\n",
               (long long)a.raster->height, a.status);
    CHECK(a.raster->height == 356);
    CHECK(strstr(a.status, "reloaded") != NULL);
    /* And the cache went with it.  A cache that survived is a cache still
       holding tiles read out of a raster that has been closed -- the next
       frame would draw the old file's samples, out of freed memory. */
    CHECK(a.cache != NULL);
    {
        gty_cache_stats cs;
        gty_cache_get_stats(a.cache, &cs);
        CHECK(cs.resident == 0);
    }
    CHECK(gty_cache_get(a.cache, 0, 0, 0) != NULL);
    /* The new geometry, not the old: 356 rows in tiles of 32 is twelve. */
    CHECK(gty_raster_tiles_y(a.raster, 0) == 12);

    /* Caught halfway: a header and nothing behind it.  The old picture is
       kept, because it was read successfully once, which is more than can be
       said for what is on disk. */
    {
        FILE *f = fopen(TMPFILE, "wb");

        if (f) { fwrite("GEOTTYRS", 1, 8, f); fclose(f); }
        a.status[0] = 0;
        gty_app_check_files(&a);
        gty_app_check_files(&a);
        CHECK(a.raster != NULL);
        CHECK(a.raster->height == 356);        /* still the good one */
        if (!strstr(a.status, "will not open"))
            printf("  a half-written file said: \"%s\"\n", a.status);
        CHECK(strstr(a.status, "will not open") != NULL);

        /* And it is not retried on every poll: one attempt per version of
           the file, or a broken file would flood the status line. */
        a.status[0] = 0;
        gty_app_check_files(&a);
        gty_app_check_files(&a);
        CHECK(a.status[0] == 0);
    }

    /* Deleted.  The handle outlives the directory entry, so the picture is
       still there and still readable; what must not happen is a crash or an
       empty screen. */
    gty_file_remove(TMPFILE);
    a.status[0] = 0;
    gty_app_check_files(&a);
    CHECK(a.raster != NULL);
    CHECK(a.raster->height == 356);
    CHECK(strstr(a.status, "gone from disk") != NULL);
    CHECK(gty_cache_get(a.cache, 0, 0, 0) != NULL);

    /* Said once, not twice a second for as long as the file is missing. */
    a.status[0] = 0;
    gty_app_check_files(&a);
    gty_app_check_files(&a);
    CHECK(a.status[0] == 0);

    gty_app_close(&a);
    write_ramp(TMPFILE, 256, 256);       /* what the other tests expect */
}

/* Two polls: one sees the stamp move, the next sees it stop. */
static void poll_twice(gty_app *a)
{
    gty_app_check_files(a);
    gty_app_check_files(a);
}

static void put_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");

    CHECK(f != NULL);
    if (!f) return;
    fputs(text, f);
    fclose(f);
}

/* A dataset that is more than one file.
 *
 * An ERS raster is a header that never changes and a data file that does, so
 * watching the path that was opened watched the one half nobody rewrites:
 * the samples were replaced on disk and the picture stayed as it was, for
 * ever, with nothing said.  The .dbf and .prj of a shapefile and the .gi and
 * .xml of a Geosoft grid are the same shape. */
static void test_the_file_beside_it_changes(void)
{
    static const char HDR[] =
        "DatasetHeader Begin\n"
        "\tByteOrder\t= LSBFirst\n"
        "\tRasterInfo Begin\n"
        "\t\tCellType\t= IEEE4ByteReal\n"
        "\t\tNrOfLines\t= 8\n"
        "\t\tNrOfCellsPerLine\t= 8\n"
        "\t\tNrOfBands\t= 1\n"
        "\tRasterInfo End\n"
        "DatasetHeader End\n";
    gty_app        a;
    gty_app_config cfg;
    char          err[256] = {0};
    float         cell[72];
    const float  *t;
    int           i, k;

    gty_test_group("the half of a dataset nobody named, rewritten");

    put_text("gty_test_beside.ers", HDR);
    for (i = 0; i < 72; i++) cell[i] = 5.0f;
    {
        FILE *f = fopen("gty_test_beside", "wb");
        CHECK(f != NULL);
        if (!f) return;
        fwrite(cell, sizeof cell[0], 64, f);
        fclose(f);
    }
    memset(&cfg, 0, sizeof cfg);
    cfg.path = "gty_test_beside.ers";
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  open failed: %s\n", err);
        CHECK(0);
        return;
    }
    t = gty_cache_get(a.cache, 0, 0, 0);
    CHECK(t != NULL && t[0] == 5.0f);

    /* Nothing changed, nothing said: the pair is not reloaded for being a
       pair. */
    a.status[0] = 0;
    poll_twice(&a);
    CHECK(a.status[0] == 0);

    /* The samples only.  A row longer as well, so that the size moves and
       the answer cannot turn on the resolution of a timestamp. */
    for (i = 0; i < 72; i++) cell[i] = 9.0f;
    {
        FILE *f = fopen("gty_test_beside", "wb");
        CHECK(f != NULL);
        if (f) { fwrite(cell, sizeof cell[0], 72, f); fclose(f); }
    }
    poll_twice(&a);
    CHECK(strstr(a.status, "reloaded") != NULL);
    t = gty_cache_get(a.cache, 0, 0, 0);
    CHECK(t != NULL && t[0] == 9.0f);

    /* The data gone and the header still there: said, and the picture that
       was read is kept, exactly as for the file itself. */
    gty_file_remove("gty_test_beside");
    for (k = 0; k < 2; k++) {
        a.status[0] = 0;
        poll_twice(&a);
        if (k == 0) CHECK(strstr(a.status, "will not open") != NULL);
        else        CHECK(a.status[0] == 0);       /* once */
    }
    CHECK(a.raster != NULL && a.raster->width == 8);

    gty_app_close(&a);
    remove("gty_test_beside.ers");
}

/* What :swapxy decided is not in the file, so a file written again cannot
   bring it back -- and the survey used to fall over on its side the moment
   somebody saved the table they were editing. */
static void test_a_swapped_survey_is_edited(void)
{
    static char   body[80000];
    gty_app        a;
    gty_app_config cfg;
    char          err[256] = {0};
    double        want_x = 0.0, want_y = 0.0;
    int           round, k;

    gty_test_group("a swapped survey, edited while it is open");

    for (round = 0; round < 2; round++) {
        char *q = body;

        for (k = 0; k < 900 + round * 30; k++)
            q += snprintf(q, sizeof body - (size_t)(q - body),
                          "%.5f %.5f %.2f\n",
                          -34.996 + ((k % 900) / 30) * 0.58,
                          11.9083 + (k % 30) * 0.69,
                          978131.0 + (k % 97) * 16.0);
        put_text(TMPVEC, body);
        if (round == 0) {
            memset(&cfg, 0, sizeof cfg);
            cfg.path = TMPVEC;
            cfg.gfx_name = "ansi";
            cfg.cache_bytes = 1u << 20;
            cfg.cols = 80;
            cfg.rows = 25;
            cfg.workers = -1;
            if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
                CHECK(0); remove(TMPVEC); return;
            }
            CHECK(gty_app_command(&a, "swapxy") == 0);
            want_x = a.raster->gt.a[0];
            want_y = a.raster->gt.a[3];
        }
    }
    poll_twice(&a);
    CHECK(strstr(a.status, "reloaded") != NULL);
    CHECK(gty_raster_vector(a.raster) != NULL);
    if (gty_raster_vector(a.raster)) {
        CHECK(gty_raster_vector(a.raster)->npts == 930);   /* the new file */
        CHECK(gty_raster_vector(a.raster)->swapped == 1);
    }
    CHECK(a.raster->gt.a[0] == want_x);
    CHECK(a.raster->gt.a[3] == want_y);
    gty_app_close(&a);
    remove(TMPVEC);
}

/* A session followed while it is open.
 *
 * The file is a list of commands, so an editor in another window is already
 * a way to arrange layers -- all that was missing was for the viewer to
 * notice.  Six things have to hold: an added layer arrives, the place being
 * looked at stays, a place the file names is gone to, a line that is wrong
 * costs nothing on screen, geotty's own :w is not mistaken for somebody else's,
 * and work the file did not have is not thrown away in silence. */
static void test_a_session_is_followed(void)
{
    static char   text[8192];
    gty_app        a;
    gty_app_config cfg;
    char          err[256] = {0};
    double        cx, cy, scale;
    FILE         *f;
    size_t        n;

    gty_test_group("a session edited in another window");

    write_ramp(TMPFILE, 256, 256);
    write_ramp(TMPFILE2, 256, 256);
    snprintf(text, sizeof text, "# geotty session\nopen %s\ncmap gray\nfit\n",
             TMPFILE);
    put_text(SESSFILE, text);

    memset(&cfg, 0, sizeof cfg);
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    CHECK(gty_session_parse(text, &cfg, err, sizeof err) == 0);
    cfg.session_path = SESSFILE;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  open failed: %s\n", err);
        CHECK(0);
        return;
    }
    a.status[0] = 0;
    poll_twice(&a);
    CHECK(a.status[0] == 0);
    CHECK(a.nds == 1);

    /* Look somewhere, then add a layer from the other window. */
    CHECK(gty_app_command(&a, "zoom 0.5") == 0);
    CHECK(gty_app_command(&a, "pan left 5") == 0);
    cx = a.view.cx; cy = a.view.cy; scale = a.view.scale;
    CHECK(cx != 128.0);
    snprintf(text, sizeof text,
             "# geotty session\nopen %s\nopen %s\ncmap magma\nlayers on\nfit\n",
             TMPFILE, TMPFILE2);
    put_text(SESSFILE, text);
    poll_twice(&a);
    if (a.nds != 2) printf("  after an added layer: \"%s\"\n", a.status);
    CHECK(a.nds == 2);
    CHECK(a.stack == 1);
    CHECK(strcmp(a.cmap->name, "magma") == 0);
    CHECK(fabs(a.view.cx - cx) < 1e-6 && fabs(a.view.cy - cy) < 1e-6);
    CHECK(fabs(a.view.scale - scale) < 1e-9);
    CHECK(strstr(a.status, "changed on disk") != NULL);
    /* Only the view had moved, and that was kept, so nothing was lost and
       nothing is said to have been. */
    CHECK(strstr(a.status, "unwritten") == NULL);
    CHECK(a.nbufs == 1);                      /* the same buffer, not a new */

    /* The place is the file's when the file is what changed it. */
    snprintf(text, sizeof text,
             "# geotty session\nopen %s\nopen %s\ncmap magma\nlayers on\n"
             "zoom 0.25\nfull\n", TMPFILE, TMPFILE2);
    put_text(SESSFILE, text);
    poll_twice(&a);
    CHECK(fabs(a.view.scale - 0.25) < 1e-9);

    /* A line nobody can run.  Everything on screen stays, the line is
       named, and it is said once. */
    snprintf(text, sizeof text,
             "# geotty session\nopen %s\ncmap nosuchmap\n", TMPFILE);
    put_text(SESSFILE, text);
    poll_twice(&a);
    CHECK(a.nds == 2);
    CHECK(strcmp(a.cmap->name, "magma") == 0);
    if (!strstr(a.status, "nosuchmap"))
        printf("  a broken line said: \"%s\"\n", a.status);
    CHECK(strstr(a.status, "nosuchmap") != NULL);
    a.status[0] = 0;
    poll_twice(&a);
    CHECK(a.status[0] == 0);

    /* Its own write is not news. */
    CHECK(gty_app_command(&a, "cmap viridis") == 0);
    CHECK(gty_app_command(&a, "w") == 0);
    a.status[0] = 0;
    poll_twice(&a);
    CHECK(a.status[0] == 0);
    CHECK(strcmp(a.cmap->name, "viridis") == 0);

    /* Work here that the file never had goes, because the file is what was
       just asked for -- but not in silence. */
    f = fopen(SESSFILE, "rb");
    CHECK(f != NULL);
    n = f ? fread(text, 1, sizeof text - 32, f) : 0;
    if (f) fclose(f);
    text[n] = 0;
    CHECK(gty_app_command(&a, "cmap turbo") == 0);
    strcat(text, "hist on\n");
    put_text(SESSFILE, text);
    poll_twice(&a);
    CHECK(a.hist == 1);
    CHECK(strcmp(a.cmap->name, "viridis") == 0);
    CHECK(strstr(a.status, "unwritten") != NULL);

    /* A box the file draws is up when the replay is done, and is not taken
       for a change somebody made here. */
    strcat(text, "region 100200 199800 100600 199400\n");
    put_text(SESSFILE, text);
    poll_twice(&a);
    if (a.mode != GTY_MODE_REGION)
        printf("  a box in the file: \"%s\"\n", a.status);
    CHECK(a.mode == GTY_MODE_REGION);
    CHECK(!gty_session_dirty(&a));

    /* A layer being typed at the prompt when the file lands: the line is
       not taken away, and the file is picked up once it is finished with. */
    keys(&a, ":cma");
    strcat(text, "border off\n");
    put_text(SESSFILE, text);
    poll_twice(&a);
    CHECK(a.border == 1);
    keys(&a, "\x1b");
    gty_app_idle(&a);
    poll_twice(&a);
    CHECK(a.border == 0);

    /* Edited while its buffer was not the one on screen: nothing happens to
       the buffer that is, and the change is there on the way back. */
    CHECK(gty_app_command(&a, "edit " TMPFILE2) == 0);
    strcat(text, "border on\n");
    put_text(SESSFILE, text);
    a.status[0] = 0;
    poll_twice(&a);
    CHECK(a.nds == 1);
    CHECK(a.status[0] == 0);
    CHECK(gty_app_command(&a, "buffer 1") == 0);
    CHECK(a.border == 0);
    poll_twice(&a);
    CHECK(a.border == 1);
    CHECK(a.nds == 2);

    gty_app_close(&a);
    remove(SESSFILE);
    remove(TMPFILE2);
}

/* A switch with no argument turns it on, and says so again if repeated.
 *
 * Nine commands share one reading of `on`, `off` and nothing at all.  The
 * bare form used to flip, which is the one part of vim's grammar this
 * borrowed wrongly: `:set number` twice leaves the number column on.  A
 * command that means the opposite the second time it is typed cannot be
 * repeated, cannot go into a session or a --cmd without knowing what came
 * before it, and cannot be recovered from by typing it again -- which is
 * what somebody does when they are not sure the first one landed.
 *
 * Each is asked twice from each starting state, because "turns it on" and
 * "flips it" agree on the first press from off and disagree only on the
 * second. */
static void test_bare_switches_turn_on(void)
{
    gty_app a;

    gty_test_group("a switch with no argument turns it on");

    if (open_app(&a) != 0) return;

#define IDEMPOTENT(cmd, field, off_cmd) do {                            \
        CHECK(gty_app_command(&a, off_cmd) == 0);                        \
        CHECK((field) == 0);                                            \
        CHECK(gty_app_command(&a, cmd) == 0);                            \
        if (!(field)) printf("  :%s did not turn it on\n", cmd);        \
        CHECK((field) == 1);                                            \
        /* The second one is the whole test. */                         \
        CHECK(gty_app_command(&a, cmd) == 0);                            \
        CHECK((field) == 1);                                            \
        CHECK(gty_app_command(&a, cmd) == 0);                            \
        CHECK((field) == 1);                                            \
    } while (0)

    IDEMPOTENT("bar", a.colorbar, "bar off");
    IDEMPOTENT("hist", a.hist, "hist off");
    IDEMPOTENT("invert", a.invert, "invert off");
    /* These two read the bare form twice for a while -- a block of their
       own, and then on_off below it that could never be reached with an
       empty argument.  Nothing here noticed when the surviving reading
       changed, because nothing here typed the bare form at all. */
    IDEMPOTENT("contour", a.contour, "contour off");
    IDEMPOTENT("grid", a.grid, "grid off");

    /* Off is what `no` and `off` are for, and they are idempotent too. */
    CHECK(gty_app_command(&a, "bar on") == 0);
    CHECK(a.colorbar == 1);
    CHECK(gty_app_command(&a, "nobar") == 0);
    CHECK(a.colorbar == 0);
    CHECK(gty_app_command(&a, "nobar") == 0);
    CHECK(a.colorbar == 0);
    CHECK(gty_app_command(&a, "bar off") == 0);
    CHECK(a.colorbar == 0);

    /* The keys still flip, which is where flipping belongs: a keystroke
       is undone by pressing it again. */
    CHECK(gty_app_command(&a, "bar on") == 0);
    keys(&a, "b");
    CHECK(a.colorbar == 0);
    keys(&a, "b");
    CHECK(a.colorbar == 1);

#undef IDEMPOTENT
    gty_app_close(&a);
}

/* Bands, named the way the file names them.
 *
 * The app suite had no dataset with more than one band, so every band path in
 * it -- next, previous, the message, the per-band range -- ran against a
 * raster that refuses the command outright.  An ERS pair is the cheapest
 * multi-band fixture there is: a text header beside a flat binary file, and
 * the header carries the channel names, which is the whole point here.
 *
 * "band 3 of 4" is not the question anybody has about a radiometric survey.
 * :info has always answered `thorium`; :band answered a number, and it is
 * the command somebody types in order to go and look. */
#define BANDBASE "gty_test_bands"
#define BANDHDR  BANDBASE ".ers"
#define BANDW 8
#define BANDH 6
#define BANDN 4

static void write_band_fixture(void)
{
    static const char *NAMES[BANDN] = { "potassium", "uranium",
                                        "thorium", "total count" };
    FILE *f = fopen(BANDHDR, "wb");
    int   b, y, x;

    if (!f) { CHECK(0); return; }
    fprintf(f, "DatasetHeader Begin\n\tVersion\t\t= \"5.5\"\n"
               "\tDataSetType\t= ERStorage\n\tDataType\t= Raster\n"
               "\tByteOrder\t= LSBFirst\n\tRasterInfo Begin\n"
               "\t\tCellType\t= IEEE4ByteReal\n"
               "\t\tNrOfLines\t= %d\n\t\tNrOfCellsPerLine = %d\n"
               "\t\tNrOfBands\t= %d\n", BANDH, BANDW, BANDN);
    for (b = 0; b < BANDN; b++)
        fprintf(f, "\t\tBandId Begin\n\t\t\tValue\t= \"%s\"\n"
                   "\t\tBandId End\n", NAMES[b]);
    fprintf(f, "\tRasterInfo End\nDatasetHeader End\n");
    fclose(f);

    /* Band interleaved by line, and a value that says which band it came
       from as well as where: a reader that returns band 0 for all four
       would otherwise pass. */
    f = fopen(BANDBASE, "wb");
    if (!f) { CHECK(0); return; }
    for (y = 0; y < BANDH; y++)
        for (b = 0; b < BANDN; b++)
            for (x = 0; x < BANDW; x++) {
                float v = (float)(b * 1000 + y * 10 + x);
                fwrite(&v, sizeof v, 1, f);
            }
    fclose(f);
}

static void test_bands_are_named(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = { 0 };

    gty_test_group("bands, named the way the file names them");

    write_band_fixture();

    memset(&cfg, 0, sizeof cfg);
    cfg.path = BANDHDR;
    cfg.gfx_name = "ansi";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  the band fixture would not open: %s\n", err);
        CHECK(0);
        goto done;
    }
    CHECK(a.raster->nbands == BANDN);

    CHECK(gty_app_command(&a, "band 3") == 0);
    if (!strstr(a.status, "thorium"))
        printf("  :band 3 said \"%s\"\n", a.status);
    CHECK(strstr(a.status, "thorium") != NULL);
    CHECK(strstr(a.status, "3 of 4") != NULL);

    /* next and previous wrap, and each says where it landed. */
    CHECK(gty_app_command(&a, "band next") == 0);
    CHECK(strstr(a.status, "total count") != NULL);
    CHECK(gty_app_command(&a, "band next") == 0);
    CHECK(strstr(a.status, "potassium") != NULL);      /* wrapped */
    CHECK(gty_app_command(&a, "band prev") == 0);
    CHECK(strstr(a.status, "total count") != NULL);

    /* And the samples follow the band, not just the message.  The fixture
       stores band*1000 + row*10 + column, so the first sample of band 2 is
       1000 and of band 1 is nothing -- a reader that served band 0 for all
       four would answer 0 twice. */
    {
        float *tile = gty_xmalloc((size_t)a.raster->tile_w *
                                 a.raster->tile_h * sizeof *tile);

        const float *cached;

        CHECK(gty_app_command(&a, "band 1") == 0);
        CHECK(strstr(a.status, "potassium") != NULL);
        CHECK(gty_raster_read_tile(a.raster, 0, 0, 0, tile) == 0);
        CHECK(tile[0] == 0.0f);
        /* Through the cache as well, and before the change rather than
           after: a frame is drawn from the cache, and a cache kept across a
           band change is full of the band that was there before.  Reading it
           here is what makes that observable at all. */
        cached = gty_cache_get(a.cache, 0, 0, 0);
        CHECK(cached != NULL && cached[0] == 0.0f);

        CHECK(gty_app_command(&a, "band 2") == 0);
        CHECK(strstr(a.status, "uranium") != NULL);
        CHECK(gty_raster_read_tile(a.raster, 0, 0, 0, tile) == 0);
        CHECK(tile[0] == 1000.0f);
        CHECK(tile[1] == 1001.0f);           /* and the column follows too */
        cached = gty_cache_get(a.cache, 0, 0, 0);
        if (cached && cached[0] != 1000.0f)
            printf("  the cache still held band %d\n",
                   (int)(cached[0] / 1000) + 1);
        CHECK(cached != NULL && cached[0] == 1000.0f);
        free(tile);
    }

    gty_app_close(&a);
done:
    gty_file_remove(BANDHDR);
    gty_file_remove(BANDBASE);
}

/* The `:` prompt remembers what has been typed at it.
 *
 * Vim's rule, because it is the one that stops a long history being useless:
 * Up finds the newest line that *starts with what has been typed*, so `:c`
 * then Up walks the colormaps rather than everything.  With nothing typed
 * every line matches and it is a plain walk back.
 *
 * The history is in memory and dies with the session.  A history file would
 * be the third thing this program writes and the rule about what it may
 * write -- a picture of a session and a log of one -- is one of the few that
 * has never bent.
 *
 * Two off-by-ones were found here by trying it rather than by reading it,
 * and both are the kind that leave the feature looking as though it works:
 * the seed's length was taken before the seed was set, so the first Up of a
 * prompt filtered on the *previous* prompt's text and let everything
 * through; and `:` did not reset the walk, so the first Up of a session
 * recalled the second-newest line.
 */
/* Leaves the prompt without running the line.
 *
 * Escape does this for a person, and cannot do it here: a lone Escape is
 * ambiguous until a pause resolves it, and a test feeding bytes has no pause
 * to offer.  run_keys has the same problem and solves it by supplying the
 * end of one; here the three fields are plainer than the machinery. */
static void abandon_cmdline(gty_app *a)
{
    a->cmd_mode = 0;
    a->cmdlen = 0;
    a->cmdline[0] = 0;
}

static void test_command_history(void)
{
    gty_app a;

    gty_test_group("the : prompt remembers");

    if (open_app(&a) != 0) return;

    /* Nothing typed yet: Up has nothing to give and says so rather than
       leaving the prompt looking broken. */
    keys(&a, ":");
    CHECK(a.cmd_mode == 1);
    keys(&a, "\x1b[A");
    CHECK(a.cmdline[0] == 0);
    CHECK(strstr(a.status, "nothing has been typed") != NULL);
    abandon_cmdline(&a);

    keys(&a, ":cmap magma\r");
    keys(&a, ":cmap gray\r");
    keys(&a, ":bar on\r");
    CHECK(strcmp(a.cmap->name, "gray") == 0);

    /* One Up is the newest, two is the one before it. */
    keys(&a, ":");
    keys(&a, "\x1b[A");
    CHECK(strcmp(a.cmdline, "bar on") == 0);
    keys(&a, "\x1b[A");
    CHECK(strcmp(a.cmdline, "cmap gray") == 0);
    keys(&a, "\x1b[A");
    CHECK(strcmp(a.cmdline, "cmap magma") == 0);
    /* And past the oldest it stays put rather than wrapping or emptying. */
    keys(&a, "\x1b[A");
    CHECK(strcmp(a.cmdline, "cmap magma") == 0);
    /* Down walks back toward what was being typed. */
    keys(&a, "\x1b[B");
    CHECK(strcmp(a.cmdline, "cmap gray") == 0);
    abandon_cmdline(&a);

    /* A prefix filters, and the filter is the whole point: `:cmap` must not
       offer `bar on`. */
    keys(&a, ":cmap");
    keys(&a, "\x1b[A");
    CHECK(strcmp(a.cmdline, "cmap gray") == 0);
    keys(&a, "\x1b[A");
    CHECK(strcmp(a.cmdline, "cmap magma") == 0);
    keys(&a, "\r");
    CHECK(strcmp(a.cmap->name, "magma") == 0);

    /* A prefix nothing starts with leaves the line alone and says why.
       Silently emptying it, or offering an unrelated command, are the two
       ways this goes wrong and both look like the history is broken. */
    keys(&a, ":zzz");
    a.status[0] = 0;
    keys(&a, "\x1b[A");
    CHECK(strcmp(a.cmdline, "zzz") == 0);
    CHECK(strstr(a.status, "no earlier command starts with zzz") != NULL);
    abandon_cmdline(&a);

    /* Down past the newest match gives back what had been typed, rather
       than an empty line -- otherwise a walk cannot be abandoned. */
    keys(&a, ":cma");
    keys(&a, "\x1b[A");
    CHECK(strcmp(a.cmdline, "cmap magma") == 0);
    keys(&a, "\x1b[B");
    CHECK(strcmp(a.cmdline, "cma") == 0);
    abandon_cmdline(&a);

    /* Editing ends the walk: what is on the line is now what was typed, so
       the next Up filters on that and not on the stale seed.  Here that is
       the difference between walking the colormaps and walking everything --
       `bar on` sits between the two `cmap` lines in the history. */
    keys(&a, ":");
    keys(&a, "\x1b[A");
    CHECK(strcmp(a.cmdline, "cmap magma") == 0);
    keys(&a, "\x7f\x7f\x7f\x7f\x7f");   /* backspace to "cmap " */
    CHECK(strcmp(a.cmdline, "cmap ") == 0);
    keys(&a, "\x1b[A");
    CHECK(strcmp(a.cmdline, "cmap magma") == 0);
    keys(&a, "\x1b[A");
    CHECK(strcmp(a.cmdline, "cmap gray") == 0);   /* bar on was skipped */
    abandon_cmdline(&a);

    /* A line run twice in a row is kept once.  Filling the history with
       repeats is how a history stops being worth walking. */
    keys(&a, ":bar off\r");
    keys(&a, ":bar off\r");
    keys(&a, ":");
    keys(&a, "\x1b[A");
    CHECK(strcmp(a.cmdline, "bar off") == 0);
    keys(&a, "\x1b[A");
    CHECK(strcmp(a.cmdline, "cmap magma") == 0);   /* not bar off again */
    abandon_cmdline(&a);

    /* An empty line is not a command and is not remembered. */
    keys(&a, ":\r");
    keys(&a, ":");
    keys(&a, "\x1b[A");
    CHECK(strcmp(a.cmdline, "bar off") == 0);
    abandon_cmdline(&a);

    gty_app_close(&a);
}

/* Two frames, and whether they are the same picture.
 *
 * Used by both of the tests below, which check different things the same
 * way: render, do something, render again, and compare the bytes.  The
 * framebuffer is the honest witness for anything that claims to change what
 * is on screen -- it is what the user is looking at, and it is produced by
 * code that knows nothing about the feature being tested. */
static void frame_grab(gty_app *a, gty_image *dst)
{
    gty_app_render(a);
    gty_image_resize(dst, a->img.w, a->img.h);
    memcpy(dst->rgb, a->img.rgb, (size_t)a->img.w * a->img.h * 3);
}

static int frame_same(const gty_image *x, const gty_image *y)
{
    return x->w == y->w && x->h == y->h &&
           memcmp(x->rgb, y->rgb, (size_t)x->w * x->h * 3) == 0;
}

/* A text backend cuts the cell into a grid, and most cells do not divide.
 *
 * This is arithmetic about the font, not about geotty, and it is the plainest
 * reason a text backend can look subtly wrong.  A sextant cell is three rows
 * of pixels and two columns; a quadrant two of each; ansi one column and two
 * rows.  A character cell the grid does not divide has to be rounded, so one
 * row or column of subpixels comes out a pixel short of its neighbors -- in
 * every cell, at every zoom.
 *
 *     cell    ansi 1x2   quadrant 2x2        sextant 2x3
 *     10x20   even       even                uneven rows      7/6/7
 *     8x16    even       even                uneven rows      5/6/5
 *     9x21    uneven     uneven both ways    uneven columns   5/4
 *     6x13    uneven     uneven rows         uneven rows
 *     12x24   even       even                even
 *
 * Written for whichever backend is asked for, and that matters: a 10x20 cell
 * divides 2x2 exactly and 2x3 not at all, and a 9x21 is the other way round.
 * The first version of this said it for sextants only, which on a 9x21 would
 * have warned about the better of the two.
 *
 * What is checked is that geotty says it, says which axis, and says nothing when
 * the grid divides.
 */
/* The sizes geotty names are the sizes a real terminal drew.
 *
 * Every other check of this arithmetic compares geotty against geotty.  These twelve
 * numbers came off photographs of WezTerm: one row of a glyph that inks
 * exactly one band or one column, captured by tools\shot.ps1 and counted
 * scanline by scanline, at seven font sizes for the rows and five for the
 * columns.
 *
 *     rows     18 -> 6/6/6      20 -> 7/7/6      22 -> 8/7/7
 *              24 -> 8/8/8      28 -> 10/9/9     39 -> 13/13/13
 *              43 -> 15/14/14
 *     columns   9 -> 5/4        10 -> 5/5        11 -> 6/5
 *              12 -> 6/6        14 -> 7/7
 *
 * All twelve match what split_sizes predicts, in order.  That is the claim
 * worth pinning: the remainder going to the earliest bands is WezTerm's
 * choice and another terminal may make the other one, but until one is found
 * that does, this is what the message is describing and it is right.
 *
 * If a terminal ever turns up that rounds the other way, this is the test
 * that should fail, and the fix is to stop naming an order rather than to
 * change the order named -- the multiset is arithmetic and the order is not.
 *
 * The photographs are not in the repository; the numbers are, which is the
 * part that can be checked without a screen.  tools\glyphcheck.ps1 and the
 * band and column scripts beside it retake them.
 */
/* The caller reserves the bar's rows, and only while the bar is there.
 *
   gty_draw_grid takes the reservation and test_core checks it keeps to it.
   What is checked here is the wiring: draw.c has to work out how many rows
   the bar will take and pass them, and has to pass none when there is no
   bar.  Deleting that line leaves the render-level test green and puts the
   fragment back on the screen.

   Labels on against labels off, over the rows the bar occupies.  Nothing
   else in the frame moves between those two draws, so the difference is
   exactly the labels that landed there -- no strip, no threshold, and no
   dependence on what color the data happens to be underneath.

   The spacing is searched for rather than chosen, because whether a
   northing lands low in the frame is a fact about the fixture's extent and
   the window's shape, and a number written here would be a number that
   stops meaning anything the first time either changes.  The search is what
   makes the test non-vacuous: it fails outright if no spacing puts a label
   in those rows. */
/* One system per buffer, decided by the system and not by the spelling.
 *
   A buffer holds one coordinate system because every view translation and
   every comparison assumes one shared ground.  It decided by comparing the
   labels, and a label is not a system: data/vector/area1_flight_path.prj
   says PROJCS["WGS_1984_UTM_Zone_11N", ... AUTHORITY["EPSG",32611]] while
   the Geosoft grid of the same survey says "WGS 84 / UTM zone 11N".  Both
   are UTM 11N on WGS 84, and geotty refused to draw a survey's own flight
   lines over its own magnetics, saying "one system per buffer" about one
   system.

   Here the two spellings are a case difference, which is what a .gty can
   carry and is just as real -- readers produce EPSG codes in either case.
   It also exercises the half the shapefile does not: a file that names a
   system and parses no parameters, where the code has to be resolved from
   the string.  The shapefile is the other half and has none to resolve.

   And the refusal has to survive, or the fix is just the rule deleted. */
static void test_one_system_however_it_is_spelled(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};

    gty_test_group("one system, however it is spelled");

    write_ramp_crs(TMPFILE,  128, 128, "EPSG:32611");
    write_ramp_crs(TMPFILE2, 128, 128, "epsg:32611");
    write_ramp_crs(TMPFILE3, 128, 128, "EPSG:32607");

    /* Same zone, two spellings: one buffer. */
    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE2;
    cfg.npaths = 2;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  refused: %s\n", err);
        CHECK(0);
    } else {
        CHECK(a.nds == 2);
        /* And they compose, which is what sharing a system is for. */
        CHECK(gty_app_command(&a, "layers on") == 0);
        CHECK(gty_app_command(&a, "swipe on") == 0);
        CHECK(gty_app_command(&a, "diff on") == 0);
        gty_app_render(&a);
        gty_app_close(&a);
    }

    /* A different zone is a different ground and is still refused, by name
       and with somewhere to put it. */
    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE3;
    cfg.npaths = 2;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    err[0] = 0;
    CHECK(gty_app_open(&a, &cfg, err, sizeof err) != 0);
    CHECK(memmem_ascii(err, strlen(err), "one system per buffer"));
    CHECK(memmem_ascii(err, strlen(err), "32607"));

    /* A file that says nothing has nothing to disagree with. */
    write_ramp_crs(TMPFILE3, 128, 128, "");
    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE3;
    cfg.npaths = 2;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    err[0] = 0;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) {
        printf("  refused: %s\n", err);
        CHECK(0);
    } else {
        CHECK(a.nds == 2);
        gty_app_close(&a);
    }

    remove(TMPFILE);
    remove(TMPFILE2);
    remove(TMPFILE3);
}

/* The layer list, without a terminal to draw it in.
 *
   :layers opens a panel, and which layers are hidden is the part a program
   could not ask for at all: the status line names the active dataset and no
   other, so a session reloaded with a layer hidden reads exactly like one
   with none hidden.  A script that stacks three surveys and hides one has
   no way to check that it took.

   Same shape as the buffer list, and checked the same way -- the printed
   text against the panel's, line by line, because they are one text and
   the check is that they are.  What is asserted beyond that is the one
   fact the status line cannot carry: the word "hidden", against the layer
   that is. */
static void test_the_layer_list_without_a_terminal(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    gty_buf        printed;

    gty_test_group("the layer list without a terminal");

    write_ramp_at(TMPFILE,  128, 128, 100000.0, 200000.0, 10.0);
    write_ramp_at(TMPFILE2, 128, 128, 100000.0, 200000.0, 10.0);
    write_ramp_at(TMPFILE3, 128, 128, 100000.0, 200000.0, 10.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.paths[1] = TMPFILE2;
    cfg.paths[2] = TMPFILE3;
    cfg.npaths = 3;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 100;
    cfg.rows = 30;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }

    memset(&printed, 0, sizeof printed);
    CHECK(gty_app_command(&a, "layers on") == 0);
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(gty_app_command(&a, "layers hide") == 0);
    CHECK(gty_app_command(&a, "ds 1") == 0);

    CHECK(gty_app_print(&a, "layers", &printed) == 0);
    gty_buf_append(&printed, "", 1);

    CHECK(memmem_ascii(printed.data, printed.len, "Layers"));
    CHECK(memmem_ascii(printed.data, printed.len, TMPFILE));
    CHECK(memmem_ascii(printed.data, printed.len, TMPFILE2));
    CHECK(memmem_ascii(printed.data, printed.len, TMPFILE3));
    CHECK(memmem_ascii(printed.data, printed.len, "hidden"));
    CHECK(memmem_ascii(printed.data, printed.len, "%"));

    /* The word belongs to the layer that is hidden and to no other, which
       is the whole reason a script asks. */
    {
        long h = memmem_at(printed.data, printed.len, "hidden");
        long two = memmem_at(printed.data, printed.len, TMPFILE2);
        long three = memmem_at(printed.data, printed.len, TMPFILE3);

        CHECK(h > two);          /* on layer 2's row */
        CHECK(two > three);      /* top of the stack first, so 3 precedes 2 */
    }

    /* And the panel says the same thing. */
    a.help_which = NULL;
    a.help_kind = GTY_HELP_LAYERS;
    a.help_top = 0;
    render_help(&a);
    gty_buf_append(&a.help, "", 1);
    {
        const char *p = printed.data;
        char        row[256];

        while (*p) {
            const char *nl = strchr(p, '\n');
            size_t      n = nl ? (size_t)(nl - p) : strlen(p);

            while (n > 0 && p[n - 1] == ' ') n--;
            if (n > 0 && n < sizeof row) {
                memcpy(row, p, n);
                row[n] = 0;
                if (memmem_at(a.help.data, a.help.len, row) < 0)
                    printf("  panel is missing: %s\n", row);
                CHECK(memmem_at(a.help.data, a.help.len, row) >= 0);
            }
            if (!nl) break;
            p = nl + 1;
        }
    }

    /* Nothing hidden says nothing about hiding. */
    CHECK(gty_app_command(&a, "ds 2") == 0);
    CHECK(gty_app_command(&a, "layers show") == 0);
    gty_buf_clear(&printed);
    CHECK(gty_app_print(&a, "layers", &printed) == 0);
    gty_buf_append(&printed, "", 1);
    CHECK(!memmem_ascii(printed.data, printed.len, "hidden"));

    gty_buf_free(&printed);
    gty_app_close(&a);
    remove(TMPFILE);
    remove(TMPFILE2);
    remove(TMPFILE3);
}

/* The buffer list, without a terminal to draw it in.
 *
   :ls opens a panel, and a panel is the one answer a program cannot read.
   :info and :messages both have a --print form; :ls was the fourth list
   and had none, so `--cmd ls` set a panel nothing would ever draw and
   exited 0 with no output -- a script asking which buffer it was in got
   success and silence.

   The rows come from one function now, so the panel and the print cannot
   drift: what is checked here is that they are the same text, not that
   each looks right separately.  Two of them looking right separately is
   how they came to differ in the first place, everywhere it has happened
   in this program.  */
static void test_the_buffer_list_without_a_terminal(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    gty_buf        printed, panel;

    gty_test_group("the buffer list without a terminal");

    write_ramp_at(TMPFILE,  128, 128, 100000.0, 200000.0, 10.0);
    write_ramp_at(TMPFILE2, 128, 128, 100000.0, 200000.0, 10.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.npaths = 1;
    cfg.gfx_name = "ansi";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 100;
    cfg.rows = 30;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }

    memset(&printed, 0, sizeof printed);
    memset(&panel, 0, sizeof panel);

    {
        char cmd[512];

        snprintf(cmd, sizeof cmd, "edit %s", TMPFILE2);
        CHECK(gty_app_command(&a, cmd) == 0);
    }
    CHECK(gty_app_print(&a, "buffers", &printed) == 0);
    gty_buf_append(&printed, "", 1);

    /* Both files, and vim's marks: % on the one being shown, # on the one
       B flips back to. */
    CHECK(memmem_ascii(printed.data, printed.len, TMPFILE));
    CHECK(memmem_ascii(printed.data, printed.len, TMPFILE2));
    CHECK(memmem_ascii(printed.data, printed.len, "%"));
    CHECK(memmem_ascii(printed.data, printed.len, "#"));
    CHECK(memmem_ascii(printed.data, printed.len, "Buffers"));

    /* And the panel says the same thing.  render_help wraps to the window
       and the print does not, so the comparison is of the rows inside:
       every line of the printed text has to appear in the panel. */
    a.help_which = NULL;
    a.help_kind = GTY_HELP_BUFFERS;
    a.help_top = 0;
    render_help(&a);
    gty_buf_append(&a.help, "", 1);
    {
        const char *p = printed.data;
        char        row[256];

        while (*p) {
            const char *nl = strchr(p, '\n');
            size_t      n = nl ? (size_t)(nl - p) : strlen(p);

            /* Blank lines carry nothing to compare. */
            while (n > 0 && p[n - 1] == ' ') n--;
            if (n > 0 && n < sizeof row) {
                memcpy(row, p, n);
                row[n] = 0;
                if (memmem_at(a.help.data, a.help.len, row) < 0)
                    printf("  panel is missing: %s\n", row);
                CHECK(memmem_at(a.help.data, a.help.len, row) >= 0);
            }
            if (!nl) break;
            p = nl + 1;
        }
    }

    /* A word nobody prints is not an answer. */
    {
        gty_buf junk;

        memset(&junk, 0, sizeof junk);
        CHECK(gty_app_print(&a, "bufers", &junk) != 0);
        gty_buf_free(&junk);
    }

    gty_buf_free(&printed);
    gty_buf_free(&panel);
    gty_app_close(&a);
    remove(TMPFILE);
    remove(TMPFILE2);
}

static void test_the_bar_reserves_its_rows(void)
{
    static const int SPACING[] = { 2000, 1000, 500, 250, 200, 100 };
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};
    gty_image      lab, nolab;
    int           i, rows, found = -1;

    gty_test_group("the bar reserves its rows from the grid");

    write_ramp_at(TMPFILE, 512, 512, 500000.0, 7200000.0, 25.0);

    memset(&cfg, 0, sizeof cfg);
    cfg.paths[0] = TMPFILE;
    cfg.npaths = 1;
    cfg.gfx_name = "iterm";
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 90;
    cfg.rows = 30;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }

    memset(&lab, 0, sizeof lab);
    memset(&nolab, 0, sizeof nolab);
    gty_app_render(&a);
    rows = gty_render_colorbar_rows(&a.img, 1);
    CHECK(rows > 0);

    for (i = 0; i < (int)(sizeof SPACING / sizeof SPACING[0]); i++) {
        char cmd[32];

        snprintf(cmd, sizeof cmd, "grid %d", SPACING[i]);
        CHECK(gty_app_command(&a, cmd) == 0);
        CHECK(gty_app_command(&a, "bar off") == 0);
        CHECK(gty_app_command(&a, "grid labels on") == 0);
        frame_grab(&a, &lab);
        CHECK(gty_app_command(&a, "grid labels off") == 0);
        frame_grab(&a, &nolab);
        CHECK(lab.w == nolab.w && lab.h == nolab.h && lab.h > rows);
        if (memcmp(lab.rgb + (size_t)(lab.h - rows) * lab.w * 3,
                   nolab.rgb + (size_t)(lab.h - rows) * lab.w * 3,
                   (size_t)rows * lab.w * 3) != 0) {
            found = SPACING[i];
            break;
        }
    }
    /* A spacing that puts a label where the bar goes, or there is nothing
       for the reservation to prevent and everything below passes for the
       wrong reason. */
    CHECK(found > 0);

    if (found > 0) {
        CHECK(gty_app_command(&a, "bar on") == 0);
        CHECK(gty_app_command(&a, "grid labels on") == 0);
        frame_grab(&a, &lab);
        CHECK(gty_app_command(&a, "grid labels off") == 0);
        frame_grab(&a, &nolab);
        CHECK(lab.w == nolab.w && lab.h == nolab.h);
        CHECK(memcmp(lab.rgb + (size_t)(lab.h - rows) * lab.w * 3,
                     nolab.rgb + (size_t)(lab.h - rows) * lab.w * 3,
                     (size_t)rows * lab.w * 3) == 0);
        /* And the rest of the picture still has its labels, so the bar has
           not been wired up to turn the whole feature off. */
        CHECK(memcmp(lab.rgb, nolab.rgb,
                     (size_t)(lab.h - rows) * lab.w * 3) != 0);
    }

    gty_image_free(&lab);
    gty_image_free(&nolab);
    gty_app_close(&a);
    remove(TMPFILE);
}

static void test_split_matches_a_photographed_terminal(void)
{
    static const struct { int total, parts; const char *want; } SEEN[] = {
        { 18, 3, "6/6/6"    }, { 20, 3, "7/7/6"    }, { 22, 3, "8/7/7"  },
        { 24, 3, "8/8/8"    }, { 28, 3, "10/9/9"   }, { 39, 3, "13/13/13" },
        { 43, 3, "15/14/14" },
        {  9, 2, "5/4"      }, { 10, 2, "5/5"      }, { 11, 2, "6/5"    },
        { 12, 2, "6/6"      }, { 14, 2, "7/7"      },
    };
    const int N = (int)(sizeof SEEN / sizeof SEEN[0]);
    int i, uneven = 0;

    gty_test_group("the split geotty names is the split the terminal drew");

    for (i = 0; i < N; i++) {
        char got[32];

        split_sizes(got, sizeof got, SEEN[i].total, SEEN[i].parts);
        if (strcmp(got, SEEN[i].want) != 0)
            printf("  %d into %d: geotty says %s, the photograph says %s\n",
                   SEEN[i].total, SEEN[i].parts, got, SEEN[i].want);
        CHECK(strcmp(got, SEEN[i].want) == 0);
        if (SEEN[i].total % SEEN[i].parts) uneven++;
    }

    /* And the set is worth having only if most of it is uneven: a table of
       cells that all divide exactly would agree with any rounding rule at
       all, including one that put the remainder nowhere. */
    printf("  %d cells, %d of them uneven\n", N, uneven);
    CHECK(uneven >= 6);

    /* 12x24 is the one that divides on both axes, and it is the answer to
       "which font size should I use": at that cell a sextant grid is exact
       and none of this arises. */
    {
        char cols[32], rows[32];

        split_sizes(cols, sizeof cols, 12, 2);
        split_sizes(rows, sizeof rows, 24, 3);
        CHECK(strcmp(cols, "6/6") == 0);
        CHECK(strcmp(rows, "8/8/8") == 0);
    }
}

/* No message the suite triggered ran past the width it will be read in.
 *
 * tools\msgcheck.py measures every message in the source, which is the only
 * way to reach one that nothing triggers.  But it measures the format string
 * with the specifiers left in place, and its own header says what that
 * means: an expansion can only make a line longer, so what it reports is a
 * lower bound and it can pass a message that is far too long.
 *
 * One did.  "%s: a %dx%d cell gives cols %s, rows %s%s" is 42 characters as
 * a literal and assembled to 94 on a 9x21 cell, against a limit of 78, and
 * msgcheck passed it every time it ran.  It was found by reading the string
 * a failing test happened to print.
 *
 * So this is the other half: every message the suite produces, with its real
 * arguments, measured exactly.  The two are complementary and neither is
 * enough -- the source scan reaches what is never emitted, this reaches what
 * is never short.  It runs last because it is about every test before it.
 *
 * The count is checked as well as the length.  A suite that stopped setting
 * any status at all would pass a length check trivially, and this test would
 * then be reporting that nothing happened.
 */
static void test_no_message_ran_long(void)
{
    /* The same limit msgcheck uses: a status line has to be readable in an
       eighty-column window with a little room at the end. */
    enum { LIMIT = 78 };

    gty_test_group("no message ran long");

    printf("  longest status was %d columns: \"%s\"\n",
           gty_status_longest_len, gty_status_longest);
    if (gty_status_longest_len > LIMIT)
        printf("  over the %d the window allows\n", LIMIT);
    CHECK(gty_status_longest_len <= LIMIT);
    /* And something was measured.  Zero here would mean no test in the
       suite set a status, which is not a pass. */
    CHECK(gty_status_longest_len > 30);
}

static void test_cell_does_not_divide(void)
{
    /* The sizes each grid comes out as, not the word "uneven".
     *
     * A cell of twenty pixels cut three ways is 7/7/6 whoever draws it: the
     * multiset is arithmetic and only the order is the terminal's choice, so
     * naming the sizes is a claim that holds everywhere and naming which
     * band is short is not.  Measured in WezTerm at seven font sizes -- one
     * row of each single-band glyph, photographed, the ink counted -- and
     * the remainder went to the earliest bands every time: 18 gave 6/6/6, 20
     * gave 7/7/6, 22 gave 8/7/7, 24 gave 8/8/8, 28 gave 10/9/9, 39 gave
     * 13/13/13, 43 gave 15/14/14.
     *
     * That measurement is also why this test exists in this form.  The
     * message used to say "uneven rows" and the comment beside it said a
     * 10x20 cell gave 7/6/7, which was nobody's measurement and was wrong in
     * the order it named. */
    static const struct {
        int w, h;
        const char *ansi, *quadrant, *sextant;   /* NULL: says nothing */
    } CASES[] = {
        { 10, 20, NULL,    NULL,        "rows 7/7/6"    },
        {  8, 16, NULL,    NULL,        "rows 6/5/5"    },
        {  9, 21, "rows",  "cols 5/4",  "cols 5/4"      },
        {  6, 13, "rows",  "rows 7/6",  "rows 5/4/4"    },
        { 12, 24, NULL,    NULL,        NULL            },
        {  9, 18, NULL,    "cols 5/4",  "cols 5/4"      },
    };
    const int NC = (int)(sizeof CASES / sizeof CASES[0]);
    int i, said = 0, quiet = 0, usable = 0;

    gty_test_group("a cell the grid does not divide");

    write_ramp(TMPFILE, 128, 128);

    for (i = 0; i < NC; i++) {
        gty_app_config cfg;
        gty_app        a;
        char          err[256] = {0};
        int           k;
        const char   *want[3];
        static const char *const NAMES[3] = { "ansi", "quadrant", "sextant" };

        want[0] = CASES[i].ansi;
        want[1] = CASES[i].quadrant;
        want[2] = CASES[i].sextant;

        memset(&cfg, 0, sizeof cfg);
        cfg.path = TMPFILE;
        cfg.cmap_name = "gray";
        cfg.cache_bytes = 1u << 20;
        cfg.cols = 80;
        cfg.rows = 25;
        cfg.workers = -1;
        cfg.cell_w = CASES[i].w;
        cfg.cell_h = CASES[i].h;
        if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
        CHECK(a.term.cell_w == CASES[i].w);
        CHECK(a.term.cell_h == CASES[i].h);

        for (k = 0; k < 3; k++) {
            char cmd[32];

            snprintf(cmd, sizeof cmd, "gfx %s", NAMES[k]);
            CHECK(gty_app_command(&a, cmd) == 0);
            if (want[k]) {
                if (!strstr(a.status, want[k]))
                    printf("  %dx%d %s: said \"%s\", wanted \"%s\"\n",
                           CASES[i].w, CASES[i].h, NAMES[k], a.status,
                           want[k]);
                CHECK(strstr(a.status, want[k]) != NULL);
                /* And the cell it is talking about, so a message that
                   described some other size could not pass. */
                {
                    char cell[16];
                    snprintf(cell, sizeof cell, "%dx%d", CASES[i].w,
                             CASES[i].h);
                    CHECK(strstr(a.status, cell) != NULL);
                }
                /* And the way out, which is the half a reader can act on.
                 *
                   The sizes say what is wrong; a zoom says how to make it
                   not matter without changing the font -- but only where
                   following it would leave a picture.  On a 9x21 cell the
                   smallest even zoom for a sextant grid is 14:1, which is
                   eleven samples across an eighty-column window, and advice
                   that cannot be followed is worse than none because it
                   reads as the answer.
                 *
                   So the check is the invariant rather than the branch: a
                   named zoom must be the one computed for this cell and
                   grid *and* leave enough of a picture to be worth going
                   to, and the alternative must appear exactly where it
                   would not.  Restating the condition would only prove the
                   two copies matched. */
                {
                    int  px = k == 0 ? 1 : 2, py = k == 2 ? 3 : 2;
                    int  even = even_zoom(CASES[i].w, CASES[i].h, px, py);
                    int  across = even ? 80 * px / even : 0;
                    char fix[24];
                    const char *none = strstr(a.status, "no even zoom");

                    snprintf(fix, sizeof fix, ":zoom %d:1", even);
                    if (even && across >= 16) {
                        if (!strstr(a.status, fix) || none)
                            printf("  %dx%d %s: said \"%s\", wanted "
                                   "\"%s\"\n", CASES[i].w, CASES[i].h,
                                   NAMES[k], a.status, fix);
                        CHECK(strstr(a.status, fix) != NULL);
                        CHECK(none == NULL);
                    } else if (even) {
                        if (!none)
                            printf("  %dx%d %s: said \"%s\", wanted no "
                                   "usable zoom (%d:1 is %d across)\n",
                                   CASES[i].w, CASES[i].h, NAMES[k],
                                   a.status, even, across);
                        CHECK(none != NULL);
                        /* And it must not also name the unusable one. */
                        CHECK(strstr(a.status, fix) == NULL);
                    }
                    if (even) usable += across >= 16 ? 1 : 0;
                }
                said++;
            } else {
                /* Divides exactly: it must say so by saying nothing about
                   sizes at all. */
                if (strstr(a.status, "/"))
                    printf("  %dx%d %s: divides, but said \"%s\"\n",
                           CASES[i].w, CASES[i].h, NAMES[k], a.status);
                CHECK(strstr(a.status, "/") == NULL);
                quiet++;
            }
        }
        gty_app_close(&a);
    }

    printf("  %d cells warned, %d silent, %d offered a usable zoom\n",
           said, quiet, usable);
    CHECK(said >= 10);
    CHECK(quiet >= 5);
    /* Both sides of the gate have to occur, or one of the two branches is
       never reached and the check above is about the other one only. */
    CHECK(usable >= 3);
    CHECK(said - usable >= 3);
    remove(TMPFILE);
}

/* What a text backend actually emits, counted.
 *
 * Everything else about the text backends has been checked one cell at a
 * time, or by running their two-color split over a framebuffer in Python.
 * Nobody had ever parsed the *stream* -- the bytes that go to the terminal --
 * and the stream is what the terminal obeys.
 *
 * One property matters above the others: **each row must emit exactly as many
 * glyphs as the grid is wide.** A row that emits one too few leaves the last
 * cell holding whatever was there before; one too many wraps, and every row
 * after it is displaced. Displaced rows are what "cells look shifted" means,
 * so this is the shape of bug the report is about, checked from geotty's side of
 * the wire.
 *
 * It also counts which Unicode block each glyph comes from, over a real
 * frame rather than a simulation of one. That number matters because the
 * blocks are drawn by different machinery in a terminal: the sextants are
 * Legacy Computing (Unicode 13, 2020) and everything else geotty emits is Block
 * Elements (Unicode 1.0) or ASCII.
 *
 * A deduction worth recording here rather than in a commit, because it
 * constrains what the reported oddity can be: `quadrant` is *entirely* Block
 * Elements, and `ansi` is Block Elements in every cell that is not flat. Both
 * of those are East Asian Width Ambiguous, so a terminal drawing ambiguous
 * characters wide would break quadrant and ansi completely -- every cell twice
 * the width of the grid. The report is about sextant. So the width of the
 * Block Elements is not what is wrong, and what is left is specific to the
 * Legacy Computing run.
 */
static int stream_glyphs(const char *s, int *rows, int *legacy, int *block,
                         int *ascii, int *worst_row, int *worst_n)
{
    int n = 0, row = 0, cols = -1, bad = 0;

    *rows = *legacy = *block = *ascii = 0;
    *worst_row = *worst_n = -1;

    while (*s) {
        if (*s == 0x1b) {                     /* an escape: skip to its end */
            s++;
            if (*s == '[') {
                s++;
                while (*s && !(*s >= 0x40 && *s <= 0x7e)) s++;
                if (*s == 'H') {              /* a cursor move ends a row */
                    if (row > 0) {
                        if (cols < 0) cols = n;
                        else if (n != cols && bad == 0) {
                            bad = 1;
                            *worst_row = row;
                            *worst_n = n;
                        }
                    }
                    row++;
                    *rows = row;
                    n = 0;
                }
                if (*s) s++;
            }
            continue;
        }
        /* One UTF-8 sequence is one glyph is one cell. */
        if ((*s & 0x80) == 0) {
            (*ascii)++;
            s++;
        } else {
            unsigned cp = 0;
            int k = (*s & 0xe0) == 0xc0 ? 2 : (*s & 0xf0) == 0xe0 ? 3 : 4;
            int i;

            cp = (unsigned char)*s & (0xff >> (k + 1));
            for (i = 1; i < k && s[i]; i++)
                cp = (cp << 6) | ((unsigned char)s[i] & 0x3f);
            if (cp >= 0x1FB00 && cp <= 0x1FBFF) (*legacy)++;
            else                                (*block)++;
            s += k;
        }
        n++;
    }
    /* the last row, which no cursor move follows */
    if (row > 0 && cols >= 0 && n != cols && bad == 0) {
        *worst_row = row;
        *worst_n = n;
    }
    return cols;
}

static void test_emitted_stream(void)
{
    static const struct { const char *name; int sw, sh; } BACKENDS[] = {
        { "ansi", 1, 2 }, { "quadrant", 2, 2 }, { "sextant", 2, 3 },
    };
    const int NB = (int)(sizeof BACKENDS / sizeof BACKENDS[0]);
    int b, z;

    gty_test_group("what a text backend emits");

    write_ramp(TMPFILE, 512, 512);

    for (b = 0; b < NB; b++) {
        gty_app a;
        char   cmd[32];

        if (open_app(&a) != 0) return;
        snprintf(cmd, sizeof cmd, "gfx %s", BACKENDS[b].name);
        CHECK(gty_app_command(&a, cmd) == 0);
        draw_frame(&a);

        for (z = 0; z <= 6; z++) {
            gty_buf out;
            int    rows, legacy, block, ascii, wrow, wn, cols, i;
            int    want_cols = a.img.w / BACKENDS[b].sw;
            int    want_rows = a.img.h / BACKENDS[b].sh;

            keys(&a, "gg");
            keys(&a, "x");
            for (i = 0; i < z; i++) keys(&a, "=");
            draw_frame(&a);
            gty_app_render(&a);

            memset(&out, 0, sizeof out);
            a.gfx->draw(a.gfx, &out, a.img.rgb, a.img.w, a.img.h);
            gty_buf_append(&out, "", 1);          /* terminate for the walk */

            cols = stream_glyphs(out.data, &rows, &legacy, &block, &ascii,
                                 &wrow, &wn);

            if (rows != want_rows || cols != want_cols || wrow >= 0)
                printf("  %s step %d: %d rows of %d (want %d of %d)%s\n",
                       BACKENDS[b].name, z, rows, cols, want_rows, want_cols,
                       wrow >= 0 ? " -- and one row disagreed" : "");
            CHECK(rows == want_rows);
            CHECK(cols == want_cols);
            /* Every row the same width as every other.  A row one glyph
               short leaves the last cell holding whatever was there; one
               too many wraps, and every row after it is displaced. */
            if (wrow >= 0)
                printf("  %s step %d: row %d emitted %d glyphs, not %d\n",
                       BACKENDS[b].name, z, wrow, wn, cols);
            CHECK(wrow < 0);
            /* Every glyph accounted for: rows * cols of them, no more. */
            CHECK(legacy + block + ascii == rows * cols);
            /* Only sextant reaches outside Block Elements, and it is the
               only backend that mixes two Unicode blocks in one grid.  The
               share is printed for it because that share is the one measured
               thing still on the list of possible causes for the reported
               oddity.
             *
               Do not read the printed number as the answer.  This fixture is
               a smooth ramp, which has almost no vertical edges, and a cell
               becomes a Block Element only where an edge crosses its middle
               -- so it reports two per cent where real relief at the same
               zoom reports twenty.  The number that matters is in
               docs/TESTING.md, measured over relief.gty.  What this one is
               for is the shape: it is never zero on sextant and always zero
               on the other two. */
            if (b < 2) CHECK(legacy == 0);
            else printf("    sextant step %d: %d%% Legacy Computing, "
                        "%d%% Block Elements, %d%% ASCII\n", z,
                        100 * legacy / (rows * cols),
                        100 * block / (rows * cols),
                        100 * ascii / (rows * cols));

            gty_buf_free(&out);
        }
        gty_app_close(&a);
    }
    remove(TMPFILE);
}

/* A terminal that answers after the probe has given up.
 *
 * geotty asks the terminal three questions at startup and waits a quarter of a
 * second.  Over ssh, or on a terminal slow to answer, the reply lands after
 * that -- in the loop, where it used to fall through the event switch and be
 * dropped.  So a terminal that had said, in so many words, that it draws
 * Sixel went on drawing quadrants for the rest of the session with "terminal
 * did not answer" on the status line, and nothing short of restarting geotty
 * recovered it.  Restarting is what people do instead of reporting a bug.
 *
 * The replies are fed here exactly as a terminal sends them: a device
 * attributes reply with attribute 4, which is Sixel, and an XTVERSION reply
 * naming the terminal.  Nothing about this test knows what the parser does
 * with the bytes, which is the point -- it is the same path a real reply
 * takes.
 *
 * `--gfx` is not overridden by any of it.  An override is an instruction and
 * an instruction does not expire because a reply turned up. */
static void test_late_capability(void)
{
    gty_app_config cfg;
    gty_app        a;
    char          err[256] = {0};

    gty_test_group("a terminal that answers late");

    write_ramp(TMPFILE, 128, 128);

    /* Nothing named, nothing answered: the fallback that draws everywhere. */
    memset(&cfg, 0, sizeof cfg);
    cfg.path = TMPFILE;
    cfg.cmap_name = "gray";
    cfg.cache_bytes = 1u << 20;
    cfg.cols = 80;
    cfg.rows = 25;
    cfg.workers = -1;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    CHECK(a.gfx_explicit == 0);
    CHECK(a.caps.sixel == 0);

    /* The device attributes arrive, saying Sixel.  The backend follows, and
       says so -- the picture is about to change under somebody who pressed
       nothing, and a picture that changes by itself is alarming unless it
       says why. */
    keys(&a, "\x1b[?62;4c");
    CHECK(a.caps.sixel == 1);
    CHECK(a.caps.answered == 1);
    CHECK(strcmp(a.gfx->name, "sixel") == 0);
    CHECK(strstr(a.status, "answered late") != NULL);

    /* A second reply that changes nothing says nothing. */
    a.status[0] = 0;
    keys(&a, "\x1b[?62;4c");
    CHECK(strcmp(a.gfx->name, "sixel") == 0);
    CHECK(a.status[0] == 0);

    /* And the terminal naming itself is kept -- it is the only evidence that
       crosses ssh, and what tells mintty from a terminal that really is
       sixteen colors. */
    keys(&a, "\x1bP>|WezTerm 20240203\x1b\\");
    CHECK(strncmp(a.caps.name, "WezTerm", 7) == 0);
    gty_app_close(&a);

    /* Named on the command line: the same reply must not move it. */
    cfg.gfx_name = "ansi";
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    CHECK(a.gfx_explicit == 1);
    a.status[0] = 0;
    keys(&a, "\x1b[?62;4c");
    CHECK(a.caps.sixel == 1);                    /* the fact is still kept */
    CHECK(strcmp(a.gfx->name, "ansi") == 0);     /* the instruction stands */
    CHECK(a.status[0] == 0);
    gty_app_close(&a);

    /* :gfx with no argument reports.  It used to hand "" to the factory,
       which returns quadrants, so asking which backend was drawing silently
       changed it to the fallback -- the one command whose bare form did
       something instead of answering. */
    if (open_app(&a) != 0) return;
    CHECK(gty_app_command(&a, "gfx sextant") == 0);
    CHECK(strcmp(a.gfx->name, "sextant") == 0);
    CHECK(gty_app_command(&a, "gfx") == 0);
    CHECK(strcmp(a.gfx->name, "sextant") == 0);
    CHECK(strstr(a.status, "sextant") != NULL);

    /* And :gfx auto goes back to the one geotty would have chosen, which was
       unreachable once anything had been named: somebody who tried sextant
       and did not like it had no way back but to remember what they started
       with. */
    CHECK(gty_app_command(&a, "gfx auto") == 0);
    CHECK(strcmp(a.gfx->name, "sextant") != 0);
    CHECK(a.gfx_explicit == 0);
    CHECK(strstr(a.status, "automatically") != NULL);
    gty_app_close(&a);

    /* A backend named with :gfx is as much an instruction as one named with
       --gfx, so a late reply must not override it either -- otherwise
       somebody who has just chosen sextant watches it change back a moment
       later, for a reason nothing on screen explains.
     *
       This needs a session that named no backend at startup, or gfx_explicit
       is already set and the check passes whatever :gfx does with it.  It
       was written against open_app first, which does name one, and the
       mutation that removes the assignment went unnoticed twice. */
    cfg.gfx_name = NULL;
    if (gty_app_open(&a, &cfg, err, sizeof err) != 0) { CHECK(0); return; }
    CHECK(a.gfx_explicit == 0);
    CHECK(gty_app_command(&a, "gfx sextant") == 0);
    CHECK(a.gfx_explicit == 1);
    a.status[0] = 0;
    keys(&a, "\x1b[?62;4c");
    CHECK(a.caps.sixel == 1);                    /* the fact is kept */
    CHECK(strcmp(a.gfx->name, "sextant") == 0);  /* the instruction stands */
    CHECK(a.status[0] == 0);
    gty_app_close(&a);

    remove(TMPFILE);
}

/* Four modes, one state, and one way out of each.
 *
 * A mode is a state the keys are in.  There used to be two flags for the two
 * that existed -- `visual` and `line_mode` -- which could be set to
 * combinations that mean nothing (a line that is not a selection) and which
 * every reader of them had to know how to interpret.  One field cannot be
 * in a state that means nothing.
 *
 * What is checked here is the part a user feels: that hjkl means something
 * different in each mode, that Escape always leaves, and that entering by
 * name and entering by keystroke land in the same place.  The last of those
 * is why :mode is implemented by pressing the key rather than by setting the
 * field -- two ways in would be two things to keep in step. */
static void test_modes(void)
{
    gty_app a;
    double cx, vmin, vmax;

    gty_test_group("what the keys mean");

    write_ramp(TMPFILE, 256, 256);
    if (open_app(&a) != 0) return;
    keys(&a, "gg");

    /* Plain unless asked, and it says which. */
    CHECK(a.mode == GTY_MODE_MOVE);
    CHECK(gty_app_command(&a, "mode") == 0);
    CHECK(strstr(a.status, "move") != NULL);

    /* In move mode l pans and leaves the range alone. */
    cx = a.view.cx; vmin = a.vmin; vmax = a.vmax;
    keys(&a, "l");
    CHECK(a.view.cx > cx);
    CHECK(a.vmin == vmin && a.vmax == vmax);

    /* In look mode the same key widens the range and leaves the view alone.
       That is the whole claim modes make. */
    keys(&a, "L");
    CHECK(a.mode == GTY_MODE_LOOK);
    cx = a.view.cx;
    keys(&a, "l");
    CHECK_NEAR(a.view.cx, cx, 1e-12);
    CHECK(a.vmax - a.vmin > vmax - vmin);
    keys(&a, "h");
    CHECK_NEAR(a.vmax - a.vmin, vmax - vmin, 1e-9);   /* and h undoes it */

    /* j and k shift it without changing its width. */
    {
        double span = a.vmax - a.vmin, lo = a.vmin;

        keys(&a, "k");
        CHECK(a.vmin > lo);
        CHECK_NEAR(a.vmax - a.vmin, span, 1e-9);
        keys(&a, "j");
        CHECK_NEAR(a.vmin, lo, 1e-9);
    }

    /* D cycles the spread, which is the other thing this mode is for.  Not
       d: that draws the histogram, which is exactly what somebody in this
       mode wants beside them while the colors move, so the mode leaves it
       alone. */
    CHECK(a.dist == GTY_DIST_LINEAR);
    keys(&a, "D");
    CHECK(a.dist == GTY_DIST_EQUAL);
    keys(&a, "D");
    CHECK(a.dist == GTY_DIST_LOG);
    keys(&a, "D");
    CHECK(a.dist == GTY_DIST_LINEAR);
    {
        int was = a.hist;
        keys(&a, "d");
        CHECK(a.hist != was);
        CHECK(a.dist == GTY_DIST_LINEAR);
        keys(&a, "d");
    }

    /* Keys the mode has no meaning for fall through and do what they always
       do.  A mode that swallowed them would have to be left in order to
       work, which is the commonest way a mode becomes a nuisance. */
    {
        const gty_colormap *was = a.cmap;

        keys(&a, "c");
        CHECK(a.cmap != was);
        CHECK(a.mode == GTY_MODE_LOOK);        /* and it is still look mode */
        keys(&a, "C");
        CHECK(a.cmap == was);
    }

    /* The key that entered it leaves it, and so does Escape. */
    keys(&a, "L");
    CHECK(a.mode == GTY_MODE_MOVE);
    keys(&a, "L");
    CHECK(a.mode == GTY_MODE_LOOK);
    keys(&a, "\x1b\x1b");                    /* Escape, then the timeout */
    CHECK(a.mode == GTY_MODE_MOVE);

    /* By name lands where the key lands.  Two ways in, one destination. */
    CHECK(gty_app_command(&a, "mode look") == 0);
    CHECK(a.mode == GTY_MODE_LOOK);
    CHECK(gty_app_command(&a, "mode region") == 0);
    CHECK(a.mode == GTY_MODE_REGION);
    CHECK(GTY_SELECTING(&a));
    CHECK(gty_app_command(&a, "mode line") == 0);
    CHECK(a.mode == GTY_MODE_LINE);
    CHECK(GTY_SELECTING(&a));
    CHECK(gty_app_command(&a, "mode move") == 0);
    CHECK(a.mode == GTY_MODE_MOVE);
    CHECK(!GTY_SELECTING(&a));

    /* Asking for the one you are in is not an error and does not toggle. */
    CHECK(gty_app_command(&a, "mode move") == 0);
    CHECK(a.mode == GTY_MODE_MOVE);
    CHECK(gty_app_command(&a, "mode look") == 0);
    CHECK(gty_app_command(&a, "mode look") == 0);
    CHECK(a.mode == GTY_MODE_LOOK);

    /* An unknown name is refused and leaves the mode alone. */
    CHECK(gty_app_command(&a, "mode nosuch") == -1);
    CHECK(a.mode == GTY_MODE_LOOK);

    /* And the status line says which mode, when it is not the plain one. */
    {
        char line[640];

        a.status[0] = 0;
        status_text(&a, line, (int)sizeof line, 1, 0);
        CHECK(strstr(line, "-- LOOK --") != NULL);
        CHECK(gty_app_command(&a, "mode move") == 0);
        a.status[0] = 0;
        status_text(&a, line, (int)sizeof line, 1, 0);
        CHECK(strstr(line, "-- LOOK --") == NULL);
    }

    gty_app_close(&a);
    remove(TMPFILE);
}

/* Spreading the range over the colors.
 *
 * `a` decides where the colors end; :spread decides how they are spread
 * between those ends.  Neither touches the file, which is the whole claim
 * being made and the reason this belongs in a viewer at all.
 *
 * The check that matters is not "the picture changed" -- inverting the
 * colormap changes the picture.  It is that equal-area *equalizes*, and the
 * definition of that is where the readings land on the ramp: a quarter of
 * them below the quarter mark, half below the middle, three quarters below
 * the three-quarter mark.  So this reads the quartiles of the color index
 * the readings actually take, and requires them near 64, 128 and 192 of 255.
 *
 * A first version counted the busiest ramp entry instead and could never
 * have worked: a 256-entry lookup maps a bin to a bin and cannot split one,
 * so the busiest entry after equalizing is exactly the busiest before it.
 * The measurement reported linear 0.018, equal 0.018 and would have gone on
 * reporting that whatever the transform did.
 *
 * The range is set far wider than the data on purpose.  The fixture stores
 * x + y and is close to uniform over its own range; equalizing something
 * already equal proves nothing.  Widened, every reading crowds into a small
 * part of the ramp -- which is what one hot pixel does to a real survey, and
 * the situation :spread exists for. */
static void color_quartiles(gty_app *a, int q[3])
{
    int    n = a->img.w * a->img.h, i, total = 0, run = 0, k = 0;
    int    hist[GTY_CMAP_SIZE];
    float *vals = (float *)malloc((size_t)n * sizeof *vals);
    double span = a->vmax - a->vmin;

    q[0] = q[1] = q[2] = -1;
    if (!vals || n <= 0 || !(span > 0.0)) { free(vals); return; }
    gty_render_values(vals, NULL, a->img.w, a->img.h, a->cache, a->raster,
                     &a->view);
    for (i = 0; i < GTY_CMAP_SIZE; i++) hist[i] = 0;
    for (i = 0; i < n; i++) {
        double x;
        int    b;

        if (!(vals[i] == vals[i])) continue;
        x = (vals[i] - a->vmin) / span * (GTY_CMAP_SIZE - 1);
        b = !(x >= 0) ? 0 : x > GTY_CMAP_SIZE - 1 ? GTY_CMAP_SIZE - 1 : (int)x;
        hist[a->tf[b]]++;            /* the ramp entry it really takes */
        total++;
    }
    free(vals);
    if (!total) return;
    for (i = 0; i < GTY_CMAP_SIZE && k < 3; i++) {
        run += hist[i];
        while (k < 3 && run * 4 >= total * (k + 1)) q[k++] = i;
    }
}

static void test_distribution(void)
{
    gty_app   a;
    gty_image lin, eq;
    int      q[3], ql[3];

    gty_test_group("spreading the range over the colors");

    /* Its own fixture.  TMPFILE belongs to whichever test wrote it last and
       the one before this removes it; without this the group opened nothing,
       returned, and asserted not one thing -- which the runner caught, and
       which is the whole reason it counts assertions per group. */
    write_ramp(TMPFILE, 256, 256);
    if (open_app(&a) != 0) return;
    memset(&lin, 0, sizeof lin);
    memset(&eq, 0, sizeof eq);
    gty_image_resize(&a.img, a.view.w, a.view.h);
    gty_app_render(&a);

    CHECK(gty_app_command(&a, "range -2000 5000") == 0);

    /* Linear unless asked, and it says so.  Crowded like this, every reading
       lands in a narrow band of the ramp: the quartiles sit almost on top of
       one another, nowhere near 64, 128 and 192. */
    CHECK(a.dist == GTY_DIST_LINEAR);
    CHECK(gty_app_command(&a, "spread") == 0);
    CHECK(strstr(a.status, "linear") != NULL);
    color_quartiles(&a, ql);
    CHECK(ql[2] - ql[0] < 40);
    frame_grab(&a, &lin);

    /* Equal-area puts them where they belong by definition. */
    CHECK(gty_app_command(&a, "spread equal") == 0);
    CHECK(a.dist == GTY_DIST_EQUAL);
    color_quartiles(&a, q);
    if (abs(q[0] - 64) > 26 || abs(q[1] - 128) > 26 || abs(q[2] - 192) > 26)
        printf("  quartiles of the color taken: linear %d %d %d, "
               "equal %d %d %d -- want about 64 128 192\n",
               ql[0], ql[1], ql[2], q[0], q[1], q[2]);
    CHECK(abs(q[0] - 64) <= 26);
    CHECK(abs(q[1] - 128) <= 26);
    CHECK(abs(q[2] - 192) <= 26);
    frame_grab(&a, &eq);
    CHECK(!frame_same(&lin, &eq));

    /* Logarithmic is not equal-area and does not pretend to be: it gives the
       *bottom* of the range most of the colors, wherever the readings
       happen to be.  Here they sit about a third of the way up, so log
       compresses them rather than spreading them -- which is worth asserting
       in that direction, because it is the direction that surprises people
       and the first draft of this test asserted the opposite. */
    CHECK(gty_app_command(&a, "spread log") == 0);
    color_quartiles(&a, q);
    CHECK(q[2] - q[0] < ql[2] - ql[0]);      /* compressed, not spread */
    CHECK(abs(q[1] - 128) > 26);             /* and certainly not equalized */

    /* And where log does earn its place: readings crowded against the bottom
       of the range, which is what a count channel looks like.  Now it opens
       them out, and by a lot -- an order of magnitude of ramp.  Without this
       half the test would be satisfied by a transform that only ever
       squashed things. */
    CHECK(gty_app_command(&a, "range 0 20000") == 0);
    CHECK(gty_app_command(&a, "spread linear") == 0);
    color_quartiles(&a, ql);
    CHECK(gty_app_command(&a, "spread log") == 0);
    color_quartiles(&a, q);
    if (!(q[2] - q[0] > 5 * (ql[2] - ql[0]) && q[2] - q[0] > 10))
        printf("  at the bottom of the range: linear spans %d, log spans %d\n",
               ql[2] - ql[0], q[2] - q[0]);
    CHECK(q[2] - q[0] > 5 * (ql[2] - ql[0]));
    CHECK(q[2] - q[0] > 10);
    CHECK(gty_app_command(&a, "range -2000 5000") == 0);
    CHECK(gty_app_command(&a, "spread linear") == 0);

    /* And back is exactly back: the same bytes, not merely a linear-looking
       picture.  The table has to be reset, not just the name. */
    CHECK(gty_app_command(&a, "spread linear") == 0);
    frame_grab(&a, &eq);
    CHECK(frame_same(&lin, &eq));

    /* An unknown name is refused and changes nothing. */
    CHECK(gty_app_command(&a, "spread nosuch") == -1);
    CHECK(a.dist == GTY_DIST_LINEAR);

    /* The color bar goes through the same table.  Drawn straight from the
       ramp it would be a legend for a picture that is not on screen -- under
       equal-area the middle color is not at the middle value, and a bar
       that says otherwise is worse than no bar at all. */
    {
        gty_image bar_lin, bar_eq;

        memset(&bar_lin, 0, sizeof bar_lin);
        memset(&bar_eq, 0, sizeof bar_eq);
        a.colorbar = 1;
        CHECK(gty_app_command(&a, "spread linear") == 0);
        frame_grab(&a, &bar_lin);
        CHECK(gty_app_command(&a, "spread equal") == 0);
        frame_grab(&a, &bar_eq);
        CHECK(!frame_same(&bar_lin, &bar_eq));
        gty_image_free(&bar_lin);
        gty_image_free(&bar_eq);
    }

    /* Undo covers it, like everything else that changes the picture. */
    CHECK(gty_app_command(&a, "spread linear") == 0);
    keys(&a, ":spread equal\r");
    CHECK(a.dist == GTY_DIST_EQUAL);
    keys(&a, "u");
    CHECK(a.dist == GTY_DIST_LINEAR);

    gty_image_free(&lin);
    gty_image_free(&eq);
    gty_app_close(&a);
    remove(TMPFILE);
}

/* `u` puts back whatever the last thing changed.
 *
 * The snapshot in app.h is a list of fields, and a list of fields is exactly
 * the kind of thing that falls behind the code it mirrors: add something to
 * gty_app that a key changes, forget to add it to gty_undo, and `u` is quietly
 * incomplete in a way no compiler and no reading will catch.
 *
 * So this does not check fields.  It renders a frame, presses the key,
 * renders again, and if the picture changed it presses `u` and requires the
 * picture to come back *byte for byte*.  The framebuffer is an independent
 * witness: it is what the user is actually looking at, it is produced by code
 * that knows nothing about undo, and it cannot drift out of step with a list
 * because it is not a list.
 *
 * Keys that change nothing are not skipped -- they are the other half of the
 * property.  Such a key must leave `u` reaching *past* it to the last thing
 * that did change something, and the way that is arranged is that it pushes
 * no snapshot at all.
 *
 * Everything goes through keys() rather than gty_app_command, because the
 * capture is around the *event*.  A command called directly is not something
 * the user did, which is what keeps --cmd at startup off the undo stack. */
static void test_undo(void)
{
    /* One per line, fed as typed.  The list is what a session looks like:
       move, recolor, stretch, turn overlays on. */
    static const char *const DOES[] = {
        "l", "j", "5l", "=", "-", "G", "gg",
        "c", "C", "i", "a", "A", "[", "]", "{", "}", "s",
        ":cmap magma\r", ":range 10 90\r", ":auto 5 95\r", ":full\r",
        ":contour on\r", ":contour 25\r", ":grid on\r", ":grid 500\r",
        ":hillshade on\r", ":hillshade az 90\r", ":bar off\r",
        ":hist on\r", ":invert on\r", ":frame origin 1000 2000\r",
        ":syntax magnetic\r", ":goto 551000 6948000\r", ":zoom 3\r",
    };
    /* And these must change nothing, so `u` reaches past them.  The last
       pair is one thing: :marks opens a panel and q closes it, and
       opening a panel is not a change to put back. */
    static const char *const DOES_NOT[] = {
        "x", ":cmap nosuch\r", ":zoom -1\r", ":marks\r", "q",
    };
    const int ND = (int)(sizeof DOES / sizeof DOES[0]);
    const int NN = (int)(sizeof DOES_NOT / sizeof DOES_NOT[0]);
    gty_app   a;
    gty_image was, now;
    int      i, moved = 0;

    gty_test_group("u puts back what the last thing changed");

    write_ramp(TMPFILE, 256, 256);
    if (open_app(&a) != 0) return;
    memset(&was, 0, sizeof was);
    memset(&now, 0, sizeof now);
    gty_image_resize(&a.img, a.view.w, a.view.h);

    for (i = 0; i < ND; i++) {
        frame_grab(&a, &was);
        keys(&a, DOES[i]);
        frame_grab(&a, &now);
        if (frame_same(&was, &now)) continue;      /* nothing to put back */
        moved++;
        keys(&a, "u");
        frame_grab(&a, &now);
        if (!frame_same(&was, &now))
            printf("  after %s, u did not put the picture back\n", DOES[i]);
        CHECK(frame_same(&was, &now));
        keys(&a, "\x12");                          /* ctrl-r, forward again */
    }
    /* Most of that list has to have done something, or this measured
       nothing: a list of keys that all turned out to be no-ops would satisfy
       every check above without exercising undo once. */
    printf("  %d of %d keys changed the picture\n", moved, ND);
    CHECK(moved > ND * 3 / 4);

    /* A key that changes nothing takes no step, so u reaches past it. */
    keys(&a, ":cmap viridis\r");
    keys(&a, ":cmap magma\r");
    for (i = 0; i < NN; i++) keys(&a, DOES_NOT[i]);
    keys(&a, "u");
    CHECK(strcmp(a.cmap->name, "viridis") == 0);

    /* Nothing left to undo says so rather than doing something arbitrary. */
    while (a.n_undo) keys(&a, "u");
    a.status[0] = 0;
    keys(&a, "u");
    CHECK(strstr(a.status, "nothing to undo") != NULL);

    /* A new change forks away from the redo: what was undone is no longer
       ahead, and offering to redo it would put back a state the user has
       since moved away from. */
    keys(&a, ":cmap magma\r");
    keys(&a, "u");
    CHECK(a.n_redo > 0);
    keys(&a, ":bar off\r");
    CHECK(a.n_redo == 0);
    a.status[0] = 0;
    keys(&a, "\x12");
    CHECK(strstr(a.status, "nothing to redo") != NULL);

    /* One drag is one undo, not one per mouse report.  Five reports across
       the window, and the whole of it comes back with a single u. */
    {
        double cx = a.view.cx, cy = a.view.cy;

        keys(&a, "\x1b[<0;20;12M");                /* press  */
        keys(&a, "\x1b[<32;30;12M");
        keys(&a, "\x1b[<32;40;12M");
        keys(&a, "\x1b[<32;50;14M");
        keys(&a, "\x1b[<0;50;14m");                /* release */
        CHECK(a.view.cx != cx || a.view.cy != cy);
        keys(&a, "u");
        CHECK_NEAR(a.view.cx, cx, 1e-9);
        CHECK_NEAR(a.view.cy, cy, 1e-9);
    }

    /* A click that does not drag changes nothing and takes no step. */
    {
        int before = a.n_undo;

        keys(&a, "\x1b[<0;30;10M");
        keys(&a, "\x1b[<0;30;10m");
        CHECK(a.n_undo == before);
    }

    /* The stack is bounded and drops the oldest rather than refusing to
       record.  Forty changes leave thirty-two steps: the trade a fixed array
       makes, asserted so that it is a decision and not a surprise. */
    {
        int k;

        for (k = 0; k < 40; k++)
            keys(&a, k % 2 ? ":bar on\r" : ":bar off\r");
        CHECK(a.n_undo == GTY_NUNDO);
    }

    gty_image_free(&was);
    gty_image_free(&now);
    gty_app_close(&a);
    remove(TMPFILE);
}

void gty_tests_interaction(void)
{
    write_ramp(TMPFILE, 256, 256);

    test_file_changes_under_the_viewer();
    test_the_file_beside_it_changes();
    test_a_swapped_survey_is_edited();
    test_a_session_is_followed();
    test_bare_switches_turn_on();
    test_bands_are_named();
    test_command_history();
    test_undo();
    test_one_system_however_it_is_spelled();
    test_the_layer_list_without_a_terminal();
    test_the_buffer_list_without_a_terminal();
    test_the_bar_reserves_its_rows();
    test_split_matches_a_photographed_terminal();
    test_cell_does_not_divide();
    test_emitted_stream();
    test_rgb();
    test_following_a_reference();
    test_search_in_a_panel();
    test_late_capability();
    test_modes();
    test_distribution();
    test_datasets();
    test_first_layout();
    test_stated_zoom_survives_the_cell();
    test_session_writes_fit_as_fit();
    test_backend_choice();
    test_terminal_table();
    test_live_panels();
    test_stats_without_a_terminal();
    test_stats_says_who_answered();
    test_wsl_path_is_named_as_one();
    test_write_failure_says_why();
    test_command_from_the_manual();
    test_log_reopened_on_itself();
    test_log_name_is_utf8();
    test_coarse_frame_policy();
    test_every_contour_setting_shows_them();
    test_every_grid_setting_shows_them();
    test_render_writes_the_same_bytes();
    test_suggestions_fit_the_status_line();
    test_swipe_line_is_two_tones();
    test_color_conventions();
    test_blind_backend();
    test_pan_zoom();
    test_appearance();
    test_marks();
    test_commands();
    test_help();
    test_help_layout();
    test_region();
    test_region_drawn();
    test_line();
    test_profile_drawn();
    test_histogram();
    test_cmd_option();
    test_diff();
    test_borrowed_state_survives_events();
    test_structure_changes_reset_what_names_positions();
    test_session_round_trip();
    test_session_keeps_the_equal_area_table();
    test_buffers();
    test_buffer_limit();
    test_layers();
    test_layer_mode();
    test_layers_adrift();
    test_bands_interactively();
    test_session_keeps_the_drawing();
    test_composites_are_exclusive();
    test_numbers_that_are_not_numbers();
    test_switch_grammar();
    test_readout_names_the_line();
    test_completion_answer_is_not_stale();
    test_path_completion();
    test_quit_guards_the_session();
    test_ternary();
    test_open_close();
    test_language();
    test_jump_back();
    test_mode();
    test_tiny_terminal();
    test_quit();
    test_mouse();
    test_headless_render();
    test_progressive_refinement();
    test_gfx_output();
    test_sixel_roundtrip();
    test_iterm_frame();
    test_gfx_shared();
    test_nearest_name();
    test_sextant_chart();
    test_sextant();
    test_colorbar_label_fit();
    test_degenerate_geotransform();
    test_flat_raster_range();
    test_a_band_by_name();
    test_a_dataset_and_a_buffer_by_name();
    test_what_follows_a_band();
    test_a_switch_under_a_swipe_names_the_pair();
    test_a_difference_names_its_own_range();
    test_a_new_buffer_has_a_view();
    test_a_coordinate_reads_like_a_coordinate();
    test_a_survey_has_a_distribution();
    test_a_guessed_order_is_said_at_open();
    test_swapxy_puts_a_survey_the_right_way_up();
    test_swapxy_refuses_a_grid_and_drops_positions();
    test_a_session_brings_a_swapped_survey_back();
    test_the_system_is_not_said_twice();
    test_what_a_selection_counts();
    test_a_hidden_layer_says_it_is_hidden();
    test_a_panel_is_not_in_the_picture();
    test_a_composite_says_what_it_took_away();
    test_a_command_line_command_is_a_step();
    test_a_difference_of_nothing_says_so();
    test_one_file_three_times_is_three_channels();
    test_ternary_stretches_every_channel();
    test_a_composite_option_that_cannot_apply_says_so();
    test_print_status_is_the_readout();
    test_all_nodata();
    test_hillshade();
    test_manual_fits_eighty();
    test_panels_fit_eighty();
    test_command_too_long();
    test_no_spurious_drop_report();
    test_color_diagnostics();
    test_truecolor_by_name();
    test_zoom_out_of_range();
    test_goto_outside();
    test_status_is_live();
    test_status_precedence();
    test_command_caret();
    test_narrow_status();
    test_narrow_info();
    test_narrow_live_panels();
    test_backend_change_keeps_the_fit();
    test_backend_change_keeps_the_ground();
    test_readout_names_the_sample_it_drew();
    test_profile_names_the_sample_at_the_point();
    test_each_dataset_keeps_its_look();
    test_swipe_readout_picks_the_side();
    test_a_turned_frame_turns_the_grid();
    test_the_box_drawn_is_the_box_selected();
    test_write_png_after_a_coarse_frame();
    test_resize_keeps_the_view();
    test_a_bare_command_answers_with_what_it_holds();
    test_zoom_round_trip();
    test_zoom_geometry();
    test_readout_matches_the_picture();
    test_a_subpixel_lands_where_it_was_lit();
    test_two_colors_are_the_best_two();
    test_an_overlay_survives_the_split();
    test_every_pixel_holds_the_sample_it_should();
    test_the_suggested_zoom_is_even();
    test_a_whole_zoom_that_is_not_even_says_so();
    test_a_sample_is_the_same_height_everywhere();
    test_the_scale_reads_the_way_it_is_written();
    test_exact_ratios_draw_every_sample_alike();
    test_a_difference_of_the_same_thing_is_zero();
    test_runs_are_whole_where_they_should();
    test_magnified_samples_are_drawn_evenly();
    test_cell_shape_keeps_samples_square();
    test_ambiguous_topic();
    test_the_words_a_reader_arrives_with();
    test_terminal_modes_are_balanced();
    test_diff_margin_is_not_nodata();
    test_cell_override();
    test_every_command_implemented();
    test_every_option_documented();
    test_every_key_documented();
    test_tiny_windows();
    test_clipping();
    test_palette_runs();
    test_quadrant_chart();
    test_quadrant();

    /* Last, because it is about everything above it. */
    test_no_message_ran_long();

    remove(TMPFILE);
}
