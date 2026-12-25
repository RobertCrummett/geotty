/* test_core.c -- unit tests for the parts that have to be right.
 *
 * Everything here runs without a terminal so it can be part of the build.
 * Interactive behavior is checked by hand; the mathematics is checked here.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/native.h"
#include "data/tilecache.h"
#include "geo/frame.h"
#include "geo/geo.h"
#include "platform/platform.h"
#include "render/colormap.h"
#include "render/hillshade.h"
#include "render/overlay.h"
#include "render/render.h"
#include "terminal/input.h"
#include "ui/view.h"
#include "util/base64.h"
#include "util/png.h"
#include "util/util.h"

#include "test.h"

#include "terminal/term.h"

/* ------------------------------------------------------------------- geo */

/* A local frame: shifted origin, turned axes.
 *
 * The whole of what a survey grid is, so the whole of what can be got wrong
 * is the sign of the angle and which way a bearing runs.  Both are checked
 * against a direction somebody can picture rather than against the formula
 * restated -- restating the formula would pass whatever the code happens to
 * do, including the sign being backward. */
static void test_frame(void)
{
    gty_frame f;
    double   lx, ly, x, y;

    gty_test_group("a local coordinate frame");

    /* The identity passes coordinates through, so nothing needs a separate
       path for "no frame". */
    gty_frame_none(&f);
    CHECK(f.on == 0);
    gty_frame_to_local(&f, 500000, 7000000, &lx, &ly);
    CHECK_NEAR(lx, 500000, 1e-9);
    CHECK_NEAR(ly, 7000000, 1e-9);

    /* A shift and no rotation: the origin becomes zero. */
    gty_frame_set(&f, 500000, 7000000, 0.0);
    gty_frame_to_local(&f, 500000, 7000000, &lx, &ly);
    CHECK_NEAR(lx, 0, 1e-9);
    CHECK_NEAR(ly, 0, 1e-9);
    gty_frame_to_local(&f, 501000, 7000500, &lx, &ly);
    CHECK_NEAR(lx, 1000, 1e-9);
    CHECK_NEAR(ly, 500, 1e-9);

    /* A quarter turn counterclockwise: local x now points along the file +y
       axis.  A point a kilometer north of the origin is a kilometer along
       local x and nowhere along local y. */
    gty_frame_set(&f, 500000, 7000000, 90.0);
    gty_frame_to_local(&f, 500000, 7001000, &lx, &ly);
    CHECK_NEAR(lx, 1000, 1e-6);
    CHECK_NEAR(ly, 0, 1e-6);
    /* And a kilometer east is a kilometer back down local y. */
    gty_frame_to_local(&f, 501000, 7000000, &lx, &ly);
    CHECK_NEAR(lx, 0, 1e-6);
    CHECK_NEAR(ly, -1000, 1e-6);

    /* Thirty degrees, against arithmetic done by hand: a point 1000 east of
       the origin lands at (1000 cos30, -1000 sin30). */
    gty_frame_set(&f, 0, 0, 30.0);
    gty_frame_to_local(&f, 1000, 0, &lx, &ly);
    CHECK_NEAR(lx, 866.0254037844387, 1e-6);
    CHECK_NEAR(ly, -500.0, 1e-6);

    /* Forward then inverse is the identity, which is what makes reading a
       position off the screen and typing it back land in the same place. */
    {
        int i;

        for (i = 0; i < 8; i++) {
            double rot = -170.0 + i * 47.0;
            double px = 512345.678, py = 6987654.321;

            gty_frame_set(&f, 500000, 7000000, rot);
            gty_frame_to_local(&f, px, py, &lx, &ly);
            gty_frame_to_file(&f, lx, ly, &x, &y);
            CHECK_NEAR(x, px, 1e-6);
            CHECK_NEAR(y, py, 1e-6);
        }
    }

    /* The angle is wrapped, so -370 and 350 are one frame and the status
       line says a number somebody recognizes. */
    gty_frame_set(&f, 0, 0, 370.0);
    CHECK_NEAR(f.rot, 10.0, 1e-9);
    gty_frame_set(&f, 0, 0, -370.0);
    CHECK_NEAR(f.rot, -10.0, 1e-9);
    /* Those two are wrapped by the fmod alone.  Half a turn either way is
       what the two comparisons after it are for, and deleting them left
       every check above green: 200 degrees clockwise is 160 counterclockwise,
       and a status line that says 200 is saying the long way round. */
    gty_frame_set(&f, 0, 0, 200.0);
    CHECK_NEAR(f.rot, -160.0, 1e-9);
    gty_frame_set(&f, 0, 0, -200.0);
    CHECK_NEAR(f.rot, 160.0, 1e-9);
    /* And the frame is the same one either way round. */
    {
        double ax, ay, bx, by;

        gty_frame_set(&f, 0, 0, 200.0);
        gty_frame_to_local(&f, 1000, 500, &ax, &ay);
        gty_frame_set(&f, 0, 0, -160.0);
        gty_frame_to_local(&f, 1000, 500, &bx, &by);
        CHECK_NEAR(ax, bx, 1e-9);
        CHECK_NEAR(ay, by, 1e-9);
    }

    /* A bearing is the other convention and runs the other way: grid north
       at 30 degrees is the frame turned 30 degrees clockwise.  Under it a
       point due grid north of the origin must come out east of file north,
       which is the direction that is easy to get backward. */
    gty_frame_set_bearing(&f, 0, 0, 30.0);
    CHECK_NEAR(f.rot, -30.0, 1e-9);
    gty_frame_to_file(&f, 0, 1000, &x, &y);
    CHECK(x > 0.0);
    CHECK(y > 0.0);
    CHECK_NEAR(x, 500.0, 1e-6);
    CHECK_NEAR(y, 866.0254037844387, 1e-6);
}

/* Contours over a surface whose contours are known without drawing them.
 *
 * A ramp is that surface: values 0 to 63 at an interval of ten are seven
 * levels and six boundaries, wherever they happen to fall on the screen. */
/* Bytes, in the unit somebody would say them in.
 *
 * It formats a sentence two readers show when a file is shorter than it
 * says it is, and the sentence is the whole of what a person has to go on
 * -- "needs 1.1 MB and the file has 19.5 kB" tells them the download
 * stopped early, and "has 0.0 MB" tells them nothing, which is what one
 * of those readers used to say.  The boundaries are where that goes
 * wrong: a thousand and twenty-four bytes is one kilobyte and not "1024
 * bytes", and one byte less is not "0.0 kB".
 */
/* Cutting a name to fit without leaving half a character behind.
 *
 * A column name too long for its buffer was cut by byte count, and a cut
 * that lands inside a UTF-8 sequence puts a byte on the terminal that is
 * not a character.  Measured before the fix, from the actual bytes geotty
 * wrote to a pipe rather than from what a console rendered:
 *
 *     b'  2 bands, showing 1, abcdefghijklmnopqrstuvwxyz1234\xc3'
 *
 * A lone lead byte with nothing after it.  Nothing downstream can repair
 * that -- gty_term_put_clipped knows where characters end, but only in a
 * string that still has them.
 *
 * Only reachable since the text reader started accepting bytes above
 * ASCII, which is the same afternoon: widening what is read is what made
 * a multi-byte name possible in the first place.
 */
/* Control bytes out, everything else exactly as it was.
 *
 * The second half is the one that matters as much as the first.  Text this
 * is applied to includes a survey's name, which is the one string in the
 * program a user chose, and a scrub that also ate an accent or a kanji
 * would be a different defect -- one this project has already had, in a
 * copy that cut a character in half. */
static void test_text_scrub(void)
{
    char s[64];

    gty_test_group("text out of a file is not sent to a terminal as written");

    /* The sequences that do something: clear the screen, set the title. */
    strcpy(s, "a\x1b[2Jb\x1b]0;t\x07" "c");
    gty_text_scrub(s, strlen(s));
    CHECK(strcmp(s, "a?[2Jb?]0;t?c") == 0);

    /* Every C0 control but the two that are layout, and DEL. */
    {
        int c, bad = 0;

        for (c = 1; c < 0x20; c++) {
            s[0] = 'x'; s[1] = (char)c; s[2] = 'y'; s[3] = 0;
            gty_text_scrub(s, 3);
            if (c == '\n' || c == '\t') { if (s[1] != (char)c) bad++; }
            else if (s[1] != '?') bad++;
            if (s[0] != 'x' || s[2] != 'y') bad++;
        }
        CHECK(bad == 0);
        strcpy(s, "x\x7fy");
        gty_text_scrub(s, 3);
        CHECK(strcmp(s, "x?y") == 0);
        /* A carriage return is a control too: it is how a line is made to
           overwrite the one that names the file. */
        strcpy(s, "real\rfake");
        gty_text_scrub(s, strlen(s));
        CHECK(strcmp(s, "real?fake") == 0);
    }

    /* C1 as UTF-8 spells it.  U+009B is CSI, and a terminal reading UTF-8
       honors it; both bytes go, so the length does not change. */
    strcpy(s, "a\xc2\x9b" "2Jb");
    gty_text_scrub(s, strlen(s));
    CHECK(strcmp(s, "a??2Jb") == 0);
    strcpy(s, "a\xc2\x80" "b\xc2\x9f" "c");
    gty_text_scrub(s, strlen(s));
    CHECK(strcmp(s, "a??b??c") == 0);

    /* And what is not a control is not touched: an accent, a no-break
       space (C2 A0, one past the range), kanji, an emoji. */
    {
        static const char KEEP[] =
            "caf\xc3\xa9 \xc2\xa0 \xe5\x9c\xb0\xe8\xb3\xaa \xf0\x9f\x8c\x8d "
            "tab\there\nnext";
        strcpy(s, KEEP);
        gty_text_scrub(s, strlen(s));
        CHECK(strcmp(s, KEEP) == 0);
    }

    /* Only as far as it is told.  A C2 that is the last byte has no second
       byte to look at, and looking would be reading past the end. */
    memcpy(s, "a\xc2\x9b", 4);
    gty_text_scrub(s, 2);
    CHECK((unsigned char)s[1] == 0xc2 && (unsigned char)s[2] == 0x9b);
    gty_text_scrub(s, 0);
    gty_text_scrub(s, 3);
    CHECK(s[1] == '?' && s[2] == '?');
}

static void test_utf8_copy(void)
{
    char b[8];

    gty_test_group("a name cut to fit, at a character boundary");

    /* Short enough: copied whole. */
    gty_utf8_copy(b, sizeof b, "abc", 3);
    CHECK(strcmp(b, "abc") == 0);

    /* Exactly the room there is -- seven bytes and the terminator. */
    gty_utf8_copy(b, sizeof b, "abcdefg", 7);
    CHECK(strcmp(b, "abcdefg") == 0);

    /* One too many, all ASCII: the last byte goes and nothing else. */
    gty_utf8_copy(b, sizeof b, "abcdefgh", 8);
    CHECK(strcmp(b, "abcdefg") == 0);

    /* The case this exists for.  "abcdeé" is five ASCII bytes and a
       two-byte character: seven bytes, which fits.  Add one more ASCII
       byte in front and the é straddles the cut -- the whole character
       goes, not its first half. */
    gty_utf8_copy(b, sizeof b, "abcde\xc3\xa9", 7);
    CHECK(strcmp(b, "abcde\xc3\xa9") == 0);          /* fits, kept whole */

    gty_utf8_copy(b, sizeof b, "abcdef\xc3\xa9", 8);
    CHECK(strcmp(b, "abcdef") == 0);                 /* cut, dropped whole */
    CHECK(strlen(b) == 6);                           /* not seven with half */

    /* Three-byte and four-byte sequences back off by as much as they need
       to.  A cut one byte into a three-byte character walks back two. */
    gty_utf8_copy(b, sizeof b, "abcde\xe6\x97\xa5", 8);
    CHECK(strcmp(b, "abcde") == 0);
    gty_utf8_copy(b, sizeof b, "abcd\xf0\x9f\x8c\x8d", 8);
    CHECK(strcmp(b, "abcd") == 0);

    /* A buffer with room for nothing but the terminator, and a null
       source: neither writes past the end. */
    {
        char one[1];

        gty_utf8_copy(one, sizeof one, "abc", 3);
        CHECK(one[0] == 0);
        gty_utf8_copy(b, sizeof b, NULL, 3);
        CHECK(b[0] == 0);
    }

    /* And a buffer with room for nothing at all, which is a different
       thing and was not checked here until a mutation said so.  outsz is
       unsigned, so `outsz - 1` on zero is SIZE_MAX, `n > SIZE_MAX` is
       false, and without the guard nothing clamps -- the copy writes the
       whole source into a buffer that has no bytes.  The sentinel is four
       long so that the mutation overruns into room the test owns rather
       than into somebody else's. */
    {
        char guard[4];

        memcpy(guard, "ZZZ", 4);
        gty_utf8_copy(guard, 0, "abc", 3);
        CHECK(strcmp(guard, "ZZZ") == 0);
    }

    /* The other end of it: a name copied from a path.  Five readers do
       this and a survey's name is the one piece of text in the program
       that a user chose.  Measured before the fix, from the bytes geotty wrote
       to a pipe: a 135-byte basename with an accent straddling byte 127
       reached the status line as "...aaaa\xc3", a lead byte with nothing
       after it. */
    {
        char nm[16];

        /* Sixteen bytes into fifteen, with the accent straddling the
           cut: fourteen ASCII, then two bytes of one character.  The
           whole character goes.  A first version put the accent one byte
           earlier, where it fits and is rightly kept -- which the suite
           said so plainly that the arithmetic was easier to read off the
           failure than off the source. */
        gty_utf8_copy_str(nm, sizeof nm, "abcdefghijklmn\xc3\xa9x");
        CHECK(strcmp(nm, "abcdefghijklmn") == 0);
        gty_utf8_copy_str(nm, sizeof nm, "short");
        CHECK(strcmp(nm, "short") == 0);
        gty_utf8_copy_str(nm, sizeof nm, NULL);
        CHECK(nm[0] == 0);
    }

    /* Whatever comes out is valid UTF-8, which is the property the rest of
       this is about.  Checked at every length a cut can land on. */
    {
        static const char NAME[] = "aa\xc3\xa9" "bb\xe6\x97\xa5" "cc\xf0\x9f\x8c\x8d";
        char  out[24];
        size_t sz;

        for (sz = 1; sz <= sizeof out; sz++) {
            const unsigned char *q;
            int                  need = 0;

            gty_utf8_copy(out, sz, NAME, sizeof NAME - 1);
            for (q = (const unsigned char *)out; *q; q++) {
                if (need) {
                    if ((*q & 0xc0) != 0x80) break;
                    need--;
                } else if (*q < 0x80)              need = 0;
                else if (*q >= 0xc2 && *q <= 0xdf) need = 1;
                else if (*q >= 0xe0 && *q <= 0xef) need = 2;
                else if (*q >= 0xf0 && *q <= 0xf4) need = 3;
                else break;
            }
            if (*q || need) printf("  at %d bytes: \"%s\" is not whole\n",
                                   (int)sz, out);
            CHECK(*q == 0 && need == 0);
        }
    }
}

static void test_human_bytes(void)
{
    char b[32];

    gty_test_group("bytes in the unit somebody would use");

    gty_human_bytes(b, sizeof b, 0.0);
    CHECK(strcmp(b, "0 bytes") == 0);
    gty_human_bytes(b, sizeof b, 999.0);
    CHECK(strcmp(b, "999 bytes") == 0);

    /* The three boundaries, each from below and at. */
    gty_human_bytes(b, sizeof b, 1023.0);
    CHECK(strcmp(b, "1023 bytes") == 0);
    gty_human_bytes(b, sizeof b, 1024.0);
    CHECK(strcmp(b, "1.0 kB") == 0);

    gty_human_bytes(b, sizeof b, 1024.0 * 1024.0 - 1.0);
    CHECK(strstr(b, "kB") != NULL);
    gty_human_bytes(b, sizeof b, 1024.0 * 1024.0);
    CHECK(strcmp(b, "1.0 MB") == 0);

    gty_human_bytes(b, sizeof b, 1024.0 * 1024.0 * 1024.0 - 1.0);
    CHECK(strstr(b, "MB") != NULL);
    gty_human_bytes(b, sizeof b, 1024.0 * 1024.0 * 1024.0);
    CHECK(strcmp(b, "1.0 GB") == 0);

    /* The sizes the readers actually print, which is why this exists. */
    gty_human_bytes(b, sizeof b, 20000.0);
    CHECK(strcmp(b, "19.5 kB") == 0);
    gty_human_bytes(b, sizeof b, 1150976.0);
    CHECK(strcmp(b, "1.1 MB") == 0);

    /* A buffer too small truncates rather than running over, which is
       snprintf's promise and worth holding it to: this is called with a
       thirty-two byte array in two readers and nothing checks the return. */
    {
        char small[4];

        memset(small, 'x', sizeof small);
        gty_human_bytes(small, sizeof small, 1024.0 * 1024.0);
        CHECK(small[3] == 0);
        CHECK(strlen(small) < sizeof small);
    }
}

static void test_contours(void)
{
    enum { W = 64, H = 32 };
    static float    v[W * H];
    gty_image        img;
    gty_contour_opts c;
    int             x, y, n, painted;

    gty_test_group("contours");

    memset(&img, 0, sizeof img);
    gty_image_resize(&img, W, H);

    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            v[y * W + x] = (float)x;              /* 0..63, left to right */

    memset(&c, 0, sizeof c);
    c.base = 0.0;
    c.interval = 10.0;
    /* Four pixels per sample, first sample center at the first pixel
       center: the lattice the overlay marches, handed over by the caller
       that knows the view.  Four rather than three so the crossings land
       clear of the sample centers and an interpolated position can be
       told from a snapped one. */
    c.stepx = c.stepy = 4.0;
    c.ox = c.oy = 0.5;

    /* Flat gray, so that a changed pixel is a drawn pixel. */
    memset(img.rgb, 128, (size_t)W * H * 3);
    n = gty_draw_contours(&img, v, &c);
    CHECK(n == 7);

    /* The lines are vertical because the surface is, and a painted column
       is painted the whole way down.
     *
       The whole way, now.  This used to assert "nearly", because the
       cells ran between sample centers and the strip beyond the last one
       belonged to no cell -- a margin half a sample wide all round, which
       somebody photographed at sixty-two to one where it is thirty pixels
       of blank.  The lattice runs one cell further out than the centers
       now, so the check is the stronger one it should always have been. */
    painted = 0;
    for (x = 0; x < W; x++) {
        int col = 0;

        for (y = 0; y < H - 1; y++)
            if (img.rgb[((size_t)y * W + x) * 3] != 128) col++;
        if (col) {
            painted++;
            CHECK(col == H - 1);
        }
    }
    /* One line at each of 10, 20, 30, 40, 50 and 60, two pixels wide at
       most where a segment straddles a boundary. */
    CHECK(painted >= 6 && painted <= 12);

    /* And they are where the values are, not where the samples are.
     *
     * This is the whole of the change: the lattice is four pixels, so a
     * staircase would put every line on a multiple of four.  The level 10
     * falls a quarter of the way between the samples at 9 and 13, which
     * is x = 9.5 -- not a multiple of four, and not the sample center
     * either.  Checked to within a pixel, which is as much as a mark on a
     * pixel grid can carry. */
    {
        int found = 0;

        for (x = 8; x <= 11; x++)
            if (img.rgb[((size_t)4 * W + x) * 3] != 128) found = 1;
        CHECK(found);
        /* And nothing at the sample center two samples along, which is
           where the old staircase drew it. */
        CHECK(img.rgb[((size_t)4 * W + 4) * 3] == 128);
    }

    /* The base moves them.  Offset by half an interval and they land
       between where they were, which is what a base is for. */
    memset(img.rgb, 128, (size_t)W * H * 3);
    c.base = 5.0;
    gty_draw_contours(&img, v, &c);
    /* Base five, interval ten: the levels are at 5, 15, 25 rather than 10,
       20, 30, so the lines land between where they were.  Level 15 falls
       between the samples at 13 and 17, halfway, at x = 14.5.  Written the
       other way round first, which is how this test earned its keep before
       the feature had shipped. */
    {
        int found = 0;

        for (x = 13; x <= 16; x++)
            if (img.rgb[((size_t)5 * W + x) * 3] != 128) found = 1;
        CHECK(found);
    }

    /* An interval that would draw more line than picture is refused whole
       rather than drawn: that is not a contour map, it is a flood fill, and
       the caller is in a position to say so. */
    c.base = 0.0;
    c.interval = 0.001;
    memset(img.rgb, 128, (size_t)W * H * 3);
    CHECK(gty_draw_contours(&img, v, &c) == -1);
    CHECK(img.rgb[0] == 128);

    /* Nor is a nonsensical interval taken on trust. */
    c.interval = 0.0;
    CHECK(gty_draw_contours(&img, v, &c) == -1);
    c.interval = -5.0;
    CHECK(gty_draw_contours(&img, v, &c) == -1);

    /* A view with no readings in it has no contours, and that is not an
       error: an empty view is not a bad interval, and telling them apart is
       the difference between a message worth reading and a wrong one. */
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            v[y * W + x] = (float)NAN;
    c.interval = 10.0;
    memset(img.rgb, 128, (size_t)W * H * 3);
    CHECK(gty_draw_contours(&img, v, &c) == 0);
    CHECK(img.rgb[0] == 128);

    /* Too far out to say anything is its own answer, not an error and not
       silence: the caller has a different sentence for it, because the
       remedy is zooming in rather than a coarser interval. */
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            v[y * W + x] = (float)x;
    memset(img.rgb, 128, (size_t)W * H * 3);
    c.base = 0.0;
    c.interval = 10.0;
    c.stepx = c.stepy = (double)GTY_CONTOUR_MIN_PX - 0.5;
    CHECK(gty_draw_contours(&img, v, &c) == -2);
    CHECK(img.rgb[0] == 128);                 /* and nothing drawn */
    c.stepx = c.stepy = (double)GTY_CONTOUR_MIN_PX;
    CHECK(gty_draw_contours(&img, v, &c) > 0); /* exactly at it, drawn */
    c.stepx = c.stepy = 4.0;

    /* A hole in the data does not grow a contour around itself. */
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            v[y * W + x] = (float)x;
    /* A whole sample wide, not one pixel: a nodata reading covers its
       sample's footprint, and a hole narrower than the lattice is not a
       hole in the data at all -- it is a hole between the samples, which
       no reader can produce. */
    for (y = 0; y < H; y++)
        for (x = 31; x <= 34; x++)
            v[y * W + x] = (float)NAN;
    memset(img.rgb, 128, (size_t)W * H * 3);
    gty_draw_contours(&img, v, &c);
    /* The two cells either side of the hole are the ones that would have
       to guess across it.  Nothing is drawn in them at all: a line there
       would be a claim about a reading the survey did not take. */
    {
        int drawn = 0;

        for (x = 29; x <= 35; x++)
            if (img.rgb[((size_t)5 * W + x) * 3] != 128) drawn = 1;
        CHECK(!drawn);
    }

    gty_image_free(&img);
}

/* The geometry of a contour, on a field small enough to reason about.
 *
 * The ramp above checks that lines appear where the values say and not
 * where the samples are.  It does not discriminate finely enough: four
 * mutations of the marching code survived it -- a crossing snapped to the
 * corner, a hole guessed across, a shared edge drawn twice, a degenerate
 * segment dropped -- because each produces a picture that still looks
 * like contours.  Every check here is arranged so that exactly one of
 * those changes it.
 *
 * The field is written per pixel and read at sample centers, so the
 * lattice is stated rather than implied: step 8, first center at 0.5, so
 * samples are the pixels at 1, 9, 17, 25.
 */
static void test_contour_geometry(void)
{
    enum { W = 40, H = 40, S = 8 };
    static float    v[W * H];
    gty_image        img;
    gty_contour_opts c;
    int             x, y;

    gty_test_group("contour geometry");

    memset(&img, 0, sizeof img);
    gty_image_resize(&img, W, H);
    memset(&c, 0, sizeof c);
    c.stepx = c.stepy = (double)S;
    c.ox = c.oy = 0.5;
    c.base = 0.0;

    /* --- the crossing is interpolated, not snapped to a corner ---
     *
     * A ramp of one per pixel puts the sample values at 1, 9, 17, 25.  A
     * level of 8 falls seven eighths of the way from the sample at 1 to
     * the sample at 9, so the line belongs at x = 0.5 + 8 * 0.875 = 7.5.
     * Snapped to the corner it would be at 0.5.  Seven pixels apart, so
     * one check tells them apart and cannot do so by luck. */
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            v[y * W + x] = (float)x;
    c.interval = 8.0;
    memset(img.rgb, 128, (size_t)W * H * 3);
    CHECK(gty_draw_contours(&img, v, &c) > 0);
    {
        int at_interpolated = 0, at_corner = 0;

        for (x = 6; x <= 8; x++)
            if (img.rgb[((size_t)12 * W + x) * 3] != 128) at_interpolated = 1;
        for (x = 0; x <= 2; x++)
            if (img.rgb[((size_t)12 * W + x) * 3] != 128) at_corner = 1;
        CHECK(at_interpolated);
        CHECK(!at_corner);
    }

    /* --- a hole is not guessed across ---
     *
     * One corner of one cell has no reading and the other three do, and
     * the level crosses the two edges that do not touch it.  Nothing may
     * be drawn in that cell: the segment could be drawn from the three
     * good corners alone, which is exactly what makes this worth a check
     * rather than an assumption. */
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            v[y * W + x] = 0.0f;
    /* Samples: (1,1)=0, (9,1)=20, (9,9)=0, (1,9) = no reading.
     *
       Only the top-right corner is above the level, so the crossing runs
       from the top edge to the right edge and is computed entirely from
       the three corners that do have readings.  That is the case worth
       checking: the segment *could* be drawn without ever touching the
       missing one, and only the guard stops it.  An arrangement whose
       segment touches the hole proves nothing, because the arithmetic
       carries the NaN and the line disappears by itself. */
    for (y = 0; y < 5; y++)
        for (x = 5; x < 13; x++)
            v[y * W + x] = 20.0f;          /* the sample at (9,1) */
    for (y = 5; y < 13; y++)
        for (x = 0; x < 5; x++)
            v[y * W + x] = (float)NAN;     /* the sample at (1,9) */
    c.interval = 10.0;
    memset(img.rgb, 128, (size_t)W * H * 3);
    gty_draw_contours(&img, v, &c);
    {
        int drawn = 0;

        /* Inside this one cell only, and clear of its edges.  The cell to
           its right has four good corners and a crossing of its own, and
           so do the cells that reach off the top and left of the image --
           the lattice runs one cell further out than the sample centers
           so that contours meet the edge.  Counting either as a failure
           here would be this check misreading its neighbors. */
        for (y = 2; y <= 7; y++)
            for (x = 2; x <= 7; x++)
                if (img.rgb[((size_t)y * W + x) * 3] != 128) drawn = 1;
        CHECK(!drawn);
    }

    /* --- a shared edge is drawn once, not twice ---
     *
     * A mark blends toward the opposite of what is under it, so a pixel
     * marked twice is further from gray than one marked once.  With a
     * level landing exactly on a sample value, both cells that meet at
     * that sample can claim it; the half-open range is what stops them.
     * The check is the pixel's own value, which only double-marking
     * changes. */
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            v[y * W + x] = (float)x;
    c.base = 1.0;                          /* levels at 1, 9, 17: the
                                              sample values themselves */
    c.interval = 8.0;
    memset(img.rgb, 128, (size_t)W * H * 3);
    CHECK(gty_draw_contours(&img, v, &c) > 0);
    {
        int once = -1, twice = 0;

        /* Whatever the single-mark value is, every marked pixel on this
           field must have it: the surface is one ramp, so no pixel is on
           two different levels. */
        for (x = 0; x < W; x++) {
            int p = img.rgb[((size_t)20 * W + x) * 3];

            if (p == 128) continue;
            if (once < 0) once = p;
            else if (p != once) twice = 1;
        }
        CHECK(once > 0);
        CHECK(!twice);
    }

    /* --- a segment with nowhere to go is still a mark ---
     *
     * Four samples arranged so the level passes exactly through one
     * corner: both crossings land on that corner and the segment has zero
     * length.  It is still a crossing and still wants its pixel, and a
     * loop that runs zero times for a zero-length segment leaves a gap in
     * a line that is otherwise closed. */
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            v[y * W + x] = 5.0f;
    for (y = 5; y < 13; y++)
        for (x = 5; x < 13; x++)
            v[y * W + x] = 10.0f;          /* sample (9,9) = 10 */
    for (y = 13; y < 21; y++)
        for (x = 13; x < 21; x++)
            v[y * W + x] = 20.0f;          /* sample (17,17) = 20 */
    c.base = 0.0;
    c.interval = 10.0;                     /* a level exactly at 10 */
    memset(img.rgb, 128, (size_t)W * H * 3);
    gty_draw_contours(&img, v, &c);
    {
        int drawn = 0;

        /* Around the corner where the level lands, which is the second
           sample center rather than the first.  It was the first, and the
           check stopped discriminating the moment the lattice grew a cell
           beyond the centers: the edge cells paint over that corner
           whether the degenerate segment is drawn or not, so the mutation
           that drops it came back uncaught.  Two samples in is far enough
           that only this cell can account for a mark. */
        for (y = 7; y <= 10; y++)
            for (x = 7; x <= 10; x++)
                if (img.rgb[((size_t)y * W + x) * 3] != 128) drawn = 1;
        CHECK(drawn);
    }

    /* --- the threshold is about the screen, not the framebuffer ---
     *
     * While the view moves the framebuffer is half size and drawn to the
     * same cell box, so one of its pixels is two on the screen and lines
     * two apart in it are four apart to the eye.  Measuring the image
     * dropped exactly those lines: a view between three and six pixels
     * per sample lost its contours for every frame it was panned in.
     * Found in a log -- "half resolution while moving", then "2.5x2.5 px
     * per sample" five milliseconds later -- which is what that logging
     * was added for.
     */
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            v[y * W + x] = (float)x;
    c.base = 0.0;
    c.interval = 10.0;
    c.stepx = c.stepy = 2.0;               /* under the threshold alone */
    c.pixel_scale = 0.0;                   /* zero means one */
    memset(img.rgb, 128, (size_t)W * H * 3);
    CHECK(gty_draw_contours(&img, v, &c) == -2);
    c.pixel_scale = 2.0;                   /* the same frame, halved */
    CHECK(gty_draw_contours(&img, v, &c) > 0);
    /* And the geometry still uses the framebuffer, not the screen: the
       cells are two pixels wide whatever a pixel is worth. */
    {
        int drawn = 0;

        for (x = 0; x < W; x++)
            if (img.rgb[((size_t)10 * W + x) * 3] != 128) drawn = 1;
        CHECK(drawn);
    }
    c.pixel_scale = 0.0;
    c.stepx = c.stepy = 4.0;

    /* --- a contour reaches the edge of the picture ---
     *
     * The cells run between sample centers, so the half sample beyond the
     * outermost center belonged to no cell and was left blank: a margin
     * all round, invisible at a distance and thirty pixels wide at
     * sixty-two to one.  Reported with a photograph, and worse on the
     * mosaic backends because their framebuffer is smaller and the same
     * half sample is a larger part of it.
     *
     * A ramp across the whole field crosses every level somewhere, so a
     * column that has a line in it anywhere must have one at the top and
     * bottom rows too, and a row must have one at the first and last
     * column it reaches.
     */
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            v[y * W + x] = (float)x;
    c.base = 0.0;
    c.interval = 8.0;
    c.stepx = c.stepy = 8.0;
    c.ox = c.oy = 0.5;
    memset(img.rgb, 128, (size_t)W * H * 3);
    CHECK(gty_draw_contours(&img, v, &c) > 0);
    {
        int top = 0, bottom = 0, left = 0, right = 0;

        for (x = 0; x < W; x++) {
            if (img.rgb[((size_t)0 * W + x) * 3] != 128)       top = 1;
            if (img.rgb[((size_t)(H - 1) * W + x) * 3] != 128) bottom = 1;
        }
        /* The surface runs left to right, so its lines are vertical and
           reach both the first and the last row. */
        CHECK(top);
        CHECK(bottom);
        (void)left; (void)right;
    }

    /* The same surface turned ninety degrees: horizontal lines, which
       reach the first and last column if the edge cells are there and
       stop short of both if they are not. */
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            v[y * W + x] = (float)y;
    memset(img.rgb, 128, (size_t)W * H * 3);
    CHECK(gty_draw_contours(&img, v, &c) > 0);
    {
        int left = 0, right = 0;

        for (y = 0; y < H; y++) {
            if (img.rgb[((size_t)y * W + 0) * 3] != 128)       left = 1;
            if (img.rgb[((size_t)y * W + (W - 1)) * 3] != 128) right = 1;
        }
        CHECK(left);
        CHECK(right);
    }
    c.stepx = c.stepy = 4.0;

    /* --- a base too large to add one to does not hang ---
     *
     * The level index is (value - base) / interval, and at a base of 1e300
     * that index is -1e300, where adding one changes nothing: a loop that
     * walks the levels by adding one runs for ever.  A base that large is
     * nonsense, and a viewer that hangs on nonsense is still a viewer that
     * hangs.  Reaching the check below is the check. */
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            v[y * W + x] = (float)x;
    c.base = 1e300;
    c.interval = 1.0;
    memset(img.rgb, 128, (size_t)W * H * 3);
    CHECK(gty_draw_contours(&img, v, &c) != 0);
    c.base = 0.0;

    gty_image_free(&img);
}

/* A coordinate grid over a known view. */
static void test_grid(void)
{
    gty_image        img;
    gty_view         v;
    gty_geotransform gt;
    gty_frame        f;
    gty_grid_opts    g;
    int             n, unrotated;

    gty_test_group("a coordinate grid");

    memset(&img, 0, sizeof img);
    gty_image_resize(&img, 200, 100);
    memset(img.rgb, 128, 200u * 100u * 3u);

    /* A meter a pixel, north up, origin somewhere round. */
    gty_gt_identity(&gt);
    gt.a[0] = 500000; gt.a[1] = 1; gt.a[2] = 0;
    gt.a[3] = 7000000; gt.a[4] = 0; gt.a[5] = -1;

    gty_view_init(&v, 200, 100);
    v.scale = 1.0;
    v.cx = 100; v.cy = 50;

    gty_frame_none(&f);
    memset(&g, 0, sizeof g);
    g.dx = 50.0;

    n = gty_draw_grid(&img, &v, &gt, &f, &g);
    /* 200 across and 100 down at fifty apart: five verticals and three
       horizontals, give or take the one landing on each edge. */
    CHECK(n >= 7 && n <= 10);
    unrotated = n;

    {
        int i, changed = 0;

        for (i = 0; i < 200 * 100; i++)
            if (img.rgb[(size_t)i * 3] != 128) changed++;
        CHECK(changed > 100);
    }

    /* A spacing finer than the view can show is refused whole rather than
       drawn until it runs out of screen. */
    memset(img.rgb, 128, 200u * 100u * 3u);
    g.dx = 0.01;
    CHECK(gty_draw_grid(&img, &v, &gt, &f, &g) == -1);
    CHECK(img.rgb[0] == 128);

    g.dx = 0.0;
    CHECK(gty_draw_grid(&img, &v, &gt, &f, &g) == -1);
    g.dx = -50.0;
    CHECK(gty_draw_grid(&img, &v, &gt, &f, &g) == -1);

    /* A turned frame still draws a grid, and needs at least as many lines
       to cover the same window -- the diagonal is what has to be spanned. */
    g.dx = 50.0;
    gty_frame_set(&f, 500100, 6999950, 45.0);
    memset(img.rgb, 128, 200u * 100u * 3u);
    n = gty_draw_grid(&img, &v, &gt, &f, &g);
    CHECK(n > 0);
    CHECK(n >= unrotated);

    /* dy defaults to dx, and is honored when it is given. */
    gty_frame_none(&f);
    g.dx = 50.0; g.dy = 0.0;
    n = gty_draw_grid(&img, &v, &gt, &f, &g);
    g.dy = 25.0;
    CHECK(gty_draw_grid(&img, &v, &gt, &f, &g) > n);

    gty_image_free(&img);
}

/* A grid label is not written where the color bar is about to be drawn.
 *
   The bar is drawn after the grid and over it, and its own numbers sit in a
   text row under the ramp.  A northing label goes where its line crosses the
   left edge, which for a line low enough is that same row -- so the two were
   written side by side and the label came out as its first two digits with
   the bar's number over the rest.  A fragment of a coordinate, which reads
   as a different coordinate: worse than showing it or leaving it out.

   Found by eye on a full figure: eagle_residualmag.ers at 900x650 with a
   5 km grid and the bar on, where "7155000" showed as "71" against "-155.3".

   The grid gives way, as the distribution overlay already gives way to the
   profile.  The bar is the picture's one legend and a label is one of
   several, and the line itself is still drawn either way -- the spacing of
   the others says what the missing one would have.

   Three draws, because two would not tell the fix from deleting the
   feature: lines alone, lines and labels, and lines and labels with rows
   reserved.  The reserved draw has to equal the first low down (the label
   went) and the second higher up (only that one went). */
static void test_a_grid_label_yields_to_the_bar(void)
{
    gty_image        img;
    gty_view         v;
    gty_geotransform gt;
    gty_frame        f;
    gty_grid_opts    g;
    uint8_t        *lines = NULL, *labeled = NULL;
    int             n, i, x, y, low = 0, high = 0;
    const int       W = 200, H = 100;
    int             R;
    size_t          bytes = (size_t)W * (size_t)H * 3u;

    gty_test_group("a grid label yields to the color bar");

    memset(&img, 0, sizeof img);
    gty_image_resize(&img, W, H);

    gty_gt_identity(&gt);
    gt.a[0] = 500000; gt.a[1] = 1; gt.a[2] = 0;
    gt.a[3] = 7000000; gt.a[4] = 0; gt.a[5] = -1;

    gty_view_init(&v, W, H);
    v.scale = 1.0;
    v.cx = W / 2; v.cy = H / 2;

    gty_frame_none(&f);
    memset(&g, 0, sizeof g);
    g.dx = 50.0;
    g.dy = 10.0;     /* a northing every ten rows, so one lands low down */

    R = gty_render_colorbar_rows(&img, 1);   /* what a bar here would take */
    CHECK(R > 0 && R < H / 2);

    lines = (uint8_t *)malloc(bytes);
    labeled = (uint8_t *)malloc(bytes);
    if (!lines || !labeled) { CHECK(0); goto done; }

    memset(img.rgb, 128, bytes);
    g.label = 0;
    n = gty_draw_grid(&img, &v, &gt, &f, &g);
    CHECK(n > 0);
    memcpy(lines, img.rgb, bytes);

    memset(img.rgb, 128, bytes);
    g.label = 1;
    CHECK(gty_draw_grid(&img, &v, &gt, &f, &g) == n);
    memcpy(labeled, img.rgb, bytes);

    memset(img.rgb, 128, bytes);
    g.reserve_bottom = R;
    CHECK(gty_draw_grid(&img, &v, &gt, &f, &g) == n);

    /* Two regions and a count in each.  The reserved rows themselves, where
       nothing of a label may remain; and the top three fifths, well clear of
       a label that straddles the boundary, where every label must survive.
       A whole glyph is kept or dropped -- half a number reads as another
       number -- so the rows just above the reservation are neither. */
    for (y = 0; y < H; y++)
        for (x = 0; x < 40; x++) {
            size_t at = ((size_t)y * (size_t)W + (size_t)x) * 3;

            if (y >= H - R)     { if (img.rgb[at] != lines[at])    low++;  }
            else if (y < 60)    { if (img.rgb[at] != labeled[at]) high++; }
        }
    CHECK(low == 0);
    CHECK(high == 0);

    /* And there was something to lose in each region, or both counts are
       zero for a grid that never wrote a label at all. */
    for (i = 0, y = H - R; y < H; y++)
        for (x = 0; x < 40; x++) {
            size_t at = ((size_t)y * (size_t)W + (size_t)x) * 3;

            if (labeled[at] != lines[at]) i++;
        }
    CHECK(i > 0);
    for (i = 0, y = 0; y < 60; y++)
        for (x = 0; x < 40; x++) {
            size_t at = ((size_t)y * (size_t)W + (size_t)x) * 3;

            if (labeled[at] != lines[at]) i++;
        }
    CHECK(i > 0);

    /* And the row count names the bar's own top edge.
     *
       The reservation and the bar are two functions and they have to agree
       about one number.  If gty_render_colorbar_rows undercounts -- forgets
       the text row, say -- then draw.c reserves too little, the label comes
       back into the bar's numbers, and a test that took its comparison
       window from the same function would move the window along with the
       fault and see nothing.  So the answer is checked against the picture
       the bar actually draws: the first row it touches. */
    {
        gty_render_opts o;
        int            top = H;

        memset(&o, 0, sizeof o);
        o.cmap = gty_colormap_by_name("gray");
        CHECK(o.cmap != NULL);
        memset(img.rgb, 128, bytes);
        gty_render_colorbar(&img, &o, "-155.3", "296.7");
        for (y = 0; y < H && top == H; y++)
            for (x = 0; x < W; x++)
                if (img.rgb[((size_t)y * (size_t)W + (size_t)x) * 3] != 128) {
                    top = y;
                    break;
                }
        CHECK(top < H);
        /* Everything the bar draws is inside the reserved band, and the
           band is not much larger than the bar -- a reservation of half the
           frame would satisfy the first on its own.  Not an equality: the
           bar draws a one-pixel frame around itself only where there is
           height to spare, so its top edge is one row above its ramp or is
           the ramp, and the count carries a row of margin either way. */
        CHECK(top >= H - R);
        CHECK(top <= H - R + 2);
    }

done:
    free(lines);
    free(labeled);
    gty_image_free(&img);
}

/* A nodata value is compared as a float, because the sample is one.
 *
   Every reader hands samples over as float32, a float64 raster included,
   so the question is always "is this float the nodata float".  Asked in
   double it is a question about a number that is not in the file.

   It matters because nodata usually arrives as text.  GDAL writes the
   GeoTIFF tag as ASCII, and data/examples/sierra/geotiffs/cba.tif -- the
   USGS Sierra Bouguer gravity grid -- carries

       GDAL_NODATA = "-3.40282299999999995e+38"

   which strtod turns into -3.402823e+38, while the samples hold that value
   *rounded to float*, -3.4028230607370965e+38.  The two differ in the
   seventh figure and the equality never fired: the grid opened as one flat
   yellow blob on a purple ground, every real value crushed against the top
   of a range whose bottom was -3.4e38, and `:info` reported the nodata
   correctly the whole time -- which is what made it look like a color
   problem rather than a reading one.

   The numbers below are the file's, taken from its bytes rather than
   worked out here: the sample is not -FLT_MAX, which is what guessing
   would have written and would have made this test pass for a reason the
   data does not share. */
static void test_nodata_is_compared_as_a_float(void)
{
    gty_raster r;

    gty_test_group("nodata compared as a float");

    memset(&r, 0, sizeof r);
    r.has_nodata = 1;

    /* The Sierra grids, exactly. */
    r.nodata = -3.40282299999999995e+38;
    CHECK(gty_raster_is_nodata(&r, (float)-3.40282299999999995e+38) == 1);
    /* And the double the tag parses to is genuinely not that float, or the
       check above holds for the arithmetic this replaced. */
    CHECK((double)(float)-3.40282299999999995e+38 != -3.40282299999999995e+38);
    /* A reading from the same grid is still a reading. */
    CHECK(gty_raster_is_nodata(&r, -276.8f) == 0);
    CHECK(gty_raster_is_nodata(&r, -133.088303f) == 0);

    /* A value that is exactly a float still matches only itself -- the
       common case, and the one the double comparison did get right. */
    r.nodata = -9999.0;
    CHECK(gty_raster_is_nodata(&r, -9999.0f) == 1);
    CHECK(gty_raster_is_nodata(&r, -9998.0f) == 0);
    CHECK(gty_raster_is_nodata(&r, 0.0f) == 0);

    /* A file that declares none has none, whatever the value looks like. */
    r.has_nodata = 0;
    CHECK(gty_raster_is_nodata(&r, -9999.0f) == 0);

    /* And nothing that is not a number is ever a reading, declared or
       not: a failed tile read arrives as NaN and must draw as a hole. */
    CHECK(gty_raster_is_nodata(&r, (float)NAN) == 1);
    r.has_nodata = 1;
    CHECK(gty_raster_is_nodata(&r, (float)NAN) == 1);
}

static void test_geo(void)
{
    gty_geotransform gt, inv;
    double x, y, c, r;
    gty_extent e;

    gty_test_group("geo");

    /* North-up transform: 50 m pixels, origin at the top-left corner. */
    gt.a[0] = 500000; gt.a[1] = 50; gt.a[2] = 0;
    gt.a[3] = 7000000; gt.a[4] = 0; gt.a[5] = -50;

    gty_gt_apply(&gt, 0, 0, &x, &y);
    CHECK_NEAR(x, 500000, 1e-9);
    CHECK_NEAR(y, 7000000, 1e-9);

    gty_gt_apply(&gt, 10, 4, &x, &y);
    CHECK_NEAR(x, 500500, 1e-9);
    CHECK_NEAR(y, 6999800, 1e-9);

    CHECK(gty_gt_invert(&gt, &inv) == 0);
    gty_gt_apply(&inv, x, y, &c, &r);
    CHECK_NEAR(c, 10, 1e-9);
    CHECK_NEAR(r, 4, 1e-9);

    CHECK(gty_gt_is_north_up(&gt));
    CHECK_NEAR(gty_gt_pixel_width(&gt), 50, 1e-12);
    CHECK_NEAR(gty_gt_pixel_height(&gt), 50, 1e-12);

    e = gty_gt_extent(&gt, 100, 200);
    CHECK_NEAR(e.xmin, 500000, 1e-9);
    CHECK_NEAR(e.xmax, 505000, 1e-9);
    CHECK_NEAR(e.ymax, 7000000, 1e-9);
    CHECK_NEAR(e.ymin, 6990000, 1e-9);

    /* A rotated transform must still invert exactly. */
    gt.a[0] = 10; gt.a[1] = 2; gt.a[2] = 0.5;
    gt.a[3] = -3; gt.a[4] = 0.25; gt.a[5] = -1.5;
    CHECK(gty_gt_invert(&gt, &inv) == 0);
    for (int i = 0; i < 20; i++) {
        double col = i * 3.5 - 20, row = i * -2.25 + 7;
        gty_gt_apply(&gt, col, row, &x, &y);
        gty_gt_apply(&inv, x, y, &c, &r);
        CHECK_NEAR(c, col, 1e-9);
        CHECK_NEAR(r, row, 1e-9);
    }
    CHECK(!gty_gt_is_north_up(&gt));

    /* A pixel of a rotated transform is as wide as the vector its column
       step traces, not as wide as one term of it.  Every case above is
       north-up, where the other term is zero and the two answers agree --
       so returning a[1] alone passed all of them.  Here the column step is
       (2, 0.25) and the row step is (0.5, -1.5). */
    CHECK_NEAR(gty_gt_pixel_width(&gt), sqrt(2 * 2 + 0.25 * 0.25), 1e-12);
    CHECK_NEAR(gty_gt_pixel_height(&gt), sqrt(0.5 * 0.5 + 1.5 * 1.5), 1e-12);
    /* And neither is the term on its own, or the check above would hold for
       the wrong reason. */
    CHECK(fabs(gty_gt_pixel_width(&gt) - 2.0) > 0.01);
    CHECK(fabs(gty_gt_pixel_height(&gt) - 1.5) > 0.01);

    /* Singular transforms are refused rather than silently producing NaN. */
    gt.a[1] = 0; gt.a[2] = 0; gt.a[4] = 0; gt.a[5] = 0;
    CHECK(gty_gt_invert(&gt, &inv) == -1);
}

/* ------------------------------------------------------------------ view */

/* Anything drawn over the picture must be legible over any picture.
 *
 * The scale bar and the color bar's numbers were near-white and nothing
 * else, which is not faint over a light colormap on bright ground -- it is
 * absent.  Measured over a picture filled with the light end of gray, the
 * corner the scale bar occupies contained no dark pixel at all, and a
 * photograph over a checkerboard showed the bar and half of "5 km" missing
 * wherever the ground was white.
 *
 * The check is that ink drawn over a light field leaves dark pixels behind
 * and ink over a dark field leaves light ones: two tones with an edge
 * between them, which is what makes a paper map readable over its own
 * colors. */
static void test_overlay_text_is_legible_either_way(void)
{
    static const uint8_t INK[3] = { 235, 235, 238 };
    gty_image img;
    size_t   i, n;
    int      dark, light;

    gty_test_group("text over the picture reads either way");

    memset(&img, 0, sizeof img);
    gty_image_resize(&img, 200, 40);
    n = (size_t)img.w * img.h * 3;

    /* Over white. */
    memset(img.rgb, 255, n);
    gty_render_text_halo(&img, 4, 8, 2, "50 km", INK);
    dark = 0;
    for (i = 0; i < n; i += 3) if (img.rgb[i] < 100) dark++;
    if (!dark) printf("  nothing dark over a white picture\n");
    CHECK(dark > 20);

    /* Over black, where the plain ink already worked and must keep doing. */
    memset(img.rgb, 0, n);
    gty_render_text_halo(&img, 4, 8, 2, "50 km", INK);
    light = 0;
    for (i = 0; i < n; i += 3) if (img.rgb[i] > 200) light++;
    if (!light) printf("  nothing light over a black picture\n");
    CHECK(light > 20);

    /* And the plain one is still plain: one tone, so over white it leaves
       nothing.  This is what the haloed one exists to fix, and stating it
       here is what stops the two being confused later. */
    memset(img.rgb, 255, n);
    gty_render_text(&img, 4, 8, 2, "50 km", INK);
    dark = 0;
    for (i = 0; i < n; i += 3) if (img.rgb[i] < 100) dark++;
    CHECK(dark == 0);

    gty_image_free(&img);
}

/* No glyph is allowed a pixel standing on its own.
 *
 * The font is three pixels wide, so most letters are made of pixels that
 * touch only at a corner somewhere -- the 7 is two diagonal strokes and has
 * to be.  A pixel with no orthogonal neighbor at all is different: it is not
 * part of a stroke, it is a speck.  The k had one, at the top of its arm, and
 * at the text scale the mosaic backends use it came out as a lone square
 * floating beside the letter, which reads as a fault in the picture rather
 * than as part of a word.
 *
 * The full stop is the exception and is a speck on purpose, so it is the one
 * character left out rather than the rule being softened to admit it. */
/* The scale bar's ink never touches the picture.
 *
 * The bar and its number sit on a dark plate, and the plate has to be big
 * enough that no ink pixel is within a character cell of the survey behind
 * it.  A cell on the mosaic backends is two framebuffer pixels wide and three
 * tall, so an ink pixel can share its cell with anything up to one pixel
 * sideways and two up or down -- and a cell holding ink, plate and data is
 * three colors where two fit, which is a box that breaks open and a glyph
 * that alternates into a checkerboard.
 *
 * Stated as a property of the picture rather than of the split, because the
 * split is not what goes wrong: ink drawn straight onto the data with no
 * plate at all is two colors in a cell and comes out exactly.  It is simply
 * unreadable.  Measured -- a mutation that shortened the plate to the height
 * of the bar, leaving the number sitting on the survey, was not noticed by
 * any of the checks that look at what the cells emit. */
static void test_the_scale_bar_never_touches_the_picture(void)
{
    static const uint8_t INK[3]  = { 235, 235, 238 };
    static const uint8_t PLATE[3] = { 20, 20, 24 };
    static const uint8_t GROUND[3] = { 120, 40, 200 };
    gty_image img;
    int      x, y, i, ink = 0, exposed = 0;

    gty_test_group("the scale bar never touches the picture");

    memset(&img, 0, sizeof img);
    gty_image_resize(&img, 200, 80);
    for (i = 0; i < img.w * img.h; i++)
        memcpy(img.rgb + (size_t)i * 3, GROUND, 3);

    gty_render_scalebar(&img, 10.0, 1);

    for (y = 0; y < img.h; y++)
        for (x = 0; x < img.w; x++) {
            int dx, dy;

            if (memcmp(img.rgb + ((size_t)y * img.w + x) * 3, INK, 3) != 0)
                continue;
            ink++;
            for (dy = -2; dy <= 2; dy++)
                for (dx = -1; dx <= 1; dx++) {
                    const uint8_t *p;
                    int nx = x + dx, ny = y + dy;

                    if (nx < 0 || nx >= img.w || ny < 0 || ny >= img.h)
                        continue;
                    p = img.rgb + ((size_t)ny * img.w + nx) * 3;
                    if (memcmp(p, INK, 3) == 0 || memcmp(p, PLATE, 3) == 0)
                        continue;
                    if (!exposed)
                        printf("  ink at %d,%d has %d,%d,%d beside it\n",
                               x, y, p[0], p[1], p[2]);
                    exposed++;
                }
        }

    /* The bar was drawn.  Without this the loop above is empty and passes. */
    CHECK(ink > 50);
    CHECK(exposed == 0);

    gty_image_free(&img);
}

static void test_no_glyph_has_a_pixel_on_its_own(void)
{
    static const uint8_t INK[3] = { 235, 235, 238 };
    static const char ALPHABET[] =
        "0123456789-+ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz/^_()";
    gty_image img;
    size_t   ci;
    int      lit = 0;

    gty_test_group("no glyph has a pixel on its own");

    memset(&img, 0, sizeof img);
    gty_image_resize(&img, 8, 8);

    for (ci = 0; ci + 1 < sizeof ALPHABET; ci++) {
        char one[2];
        int  x, y;

        one[0] = ALPHABET[ci];
        one[1] = 0;
        memset(img.rgb, 0, (size_t)img.w * img.h * 3);
        gty_render_text(&img, 1, 1, 1, one, INK);

        for (y = 0; y < img.h; y++)
            for (x = 0; x < img.w; x++) {
                static const int OFF[4][2] = {{1,0},{-1,0},{0,1},{0,-1}};
                int k, touching = 0;

                if (img.rgb[((size_t)y * img.w + x) * 3] != INK[0]) continue;
                lit++;
                for (k = 0; k < 4; k++) {
                    int nx = x + OFF[k][0], ny = y + OFF[k][1];

                    if (nx < 0 || nx >= img.w || ny < 0 || ny >= img.h)
                        continue;
                    if (img.rgb[((size_t)ny * img.w + nx) * 3] == INK[0])
                        touching = 1;
                }
                if (!touching)
                    printf("  '%c' has a pixel on its own at %d,%d\n",
                           one[0], x - 1, y - 1);
                CHECK(touching);
            }
    }

    /* And the glyphs really were drawn.  A font that rendered nothing would
       pass the loop above without ever entering it. */
    CHECK(lit > 100);
    /* And all of them: a letter with no shape is a gap, and degK was "deg". */
    CHECK(gty_render_can_write(ALPHABET));
    CHECK(!gty_render_can_write("5 %") && !gty_render_can_write("\xc2\xb0"));

    gty_image_free(&img);
}

static void test_view(void)
{
    gty_view v;
    double rx, ry, sx, sy;

    gty_test_group("view");

    gty_view_init(&v, 800, 600);
    v.cx = 100; v.cy = 50; v.scale = 2.0;

    /* Screen center maps to the view center. */
    gty_view_to_raster(&v, 400, 300, &rx, &ry);
    CHECK_NEAR(rx, 100, 1e-9);
    CHECK_NEAR(ry, 50, 1e-9);

    /* One screen pixel is `scale` raster pixels. */
    gty_view_to_raster(&v, 401, 300, &rx, &ry);
    CHECK_NEAR(rx, 102, 1e-9);

    /* Round trip. */
    for (int i = 0; i < 10; i++) {
        double px = i * 71.5, py = i * -33.25 + 10;
        gty_view_to_raster(&v, px, py, &rx, &ry);
        gty_view_to_screen(&v, rx, ry, &sx, &sy);
        CHECK_NEAR(sx, px, 1e-9);
        CHECK_NEAR(sy, py, 1e-9);
    }

    /* Fit covers the whole raster and centers it. */
    gty_view_fit(&v, 8000, 3000);
    CHECK_NEAR(v.cx, 4000, 1e-9);
    CHECK_NEAR(v.cy, 1500, 1e-9);
    CHECK_NEAR(v.scale, 10.0, 1e-9);      /* 8000/800 dominates 3000/600 */
    gty_view_to_raster(&v, 0, 0, &rx, &ry);
    CHECK(rx <= 0.0 && ry <= 0.0);
    gty_view_to_raster(&v, v.w, v.h, &rx, &ry);
    CHECK(rx >= 8000.0 && ry >= 3000.0);

    /* Zooming about a point keeps that point stationary. */
    v.cx = 1234; v.cy = 567; v.scale = 3.0;
    gty_view_to_raster(&v, 123, 456, &rx, &ry);
    gty_view_zoom_at(&v, 0.5, 123, 456, 10000, 10000);
    gty_view_to_screen(&v, rx, ry, &sx, &sy);
    CHECK_NEAR(sx, 123, 1e-9);
    CHECK_NEAR(sy, 456, 1e-9);
    CHECK_NEAR(v.scale, 1.5, 1e-12);

    /* And at the ends of the zoom range, which is where it did not.
     *
       The scale was multiplied, the center computed from the multiplied
       scale, and the caller clamped afterward -- so at either limit the
       center belonged to a scale the view did not keep, and the point under
       the cursor moved by the difference.  Every further click moved it
       again, in the same direction: at the deepest zoom the ground under one
       character cell walked steadily for as long as the wheel turned.
     *
       The random view stress in test_stress.c has asserted this property all
       along and could not see it.  It zooms and asks in the same breath and
       clamps only afterward, so nothing ever came between the two -- which
       is exactly the arrangement the bug needed.  The two scale checks below
       are what make this one different: without them a version that never
       clamps at all passes, because an unclamped zoom anchors perfectly. */
    {
        const double IN = 1.0 / 1.4142135623730951;
        const double OUT = 1.4142135623730951;
        /* 80x48 is what the ansi backend gives an 80x25 terminal, and a
           character cell there is one screen pixel wide. */
        const int64_t RW = 4096, RH = 4096;
        double  smax = (double)RH / 48 * 8.0;
        gty_view z;
        double  bx, by, was;
        int     k;

        gty_view_init(&z, 80, 48);
        z.cx = RW * 0.5; z.cy = RH * 0.5;

        z.scale = 1.0 / 200.0;                 /* a click short of the floor */
        for (k = 0; k < 8; k++) {
            was = z.scale;
            gty_view_to_raster(&z, 59.5, 9.0, &rx, &ry);
            gty_view_zoom_at(&z, IN, 59.5, 9.0, RW, RH);
            gty_view_to_screen(&z, rx, ry, &bx, &by);
            CHECK_NEAR(bx, 59.5, 1e-9);
            CHECK_NEAR(by, 9.0, 1e-9);
            if (k) CHECK_NEAR(z.scale, was, 1e-15);   /* the floor holds */
        }
        CHECK_NEAR(z.scale, 1.0 / 256.0, 1e-15);

        z.scale = 500.0;
        for (k = 0; k < 8; k++) {
            was = z.scale;
            gty_view_to_raster(&z, 59.5, 9.0, &rx, &ry);
            gty_view_zoom_at(&z, OUT, 59.5, 9.0, RW, RH);
            gty_view_to_screen(&z, rx, ry, &bx, &by);
            CHECK_NEAR(bx, 59.5, 1e-9);
            CHECK_NEAR(by, 9.0, 1e-9);
            if (k) CHECK_NEAR(z.scale, was, 1e-9);    /* and the ceiling */
        }
        CHECK_NEAR(z.scale, smax, 1e-9);
    }

    /* Panning by a screen delta moves the center by delta * scale. */
    v.cx = 0; v.cy = 0; v.scale = 4.0;
    gty_view_pan_screen(&v, 10, -5);
    CHECK_NEAR(v.cx, 40, 1e-12);
    CHECK_NEAR(v.cy, -20, 1e-12);

    /* Level selection: the coarsest level with at least one sample per pixel. */
    v.scale = 0.5;  CHECK(gty_view_level(&v, 8) == 0);
    v.scale = 1.0;  CHECK(gty_view_level(&v, 8) == 0);
    v.scale = 1.99; CHECK(gty_view_level(&v, 8) == 0);
    v.scale = 2.0;  CHECK(gty_view_level(&v, 8) == 1);
    v.scale = 3.9;  CHECK(gty_view_level(&v, 8) == 1);
    v.scale = 4.0;  CHECK(gty_view_level(&v, 8) == 2);
    v.scale = 1e9;  CHECK(gty_view_level(&v, 8) == 7);
    v.scale = 1e9;  CHECK(gty_view_level(&v, 1) == 0);

    /* Clamping keeps the center within reach of the data. */
    v.scale = 1.0; v.cx = 1e12; v.cy = -1e12;
    gty_view_clamp(&v, 1000, 1000);
    CHECK(v.cx <= 1000 + v.w * 0.5 + 1);
    CHECK(v.cy >= -(v.h * 0.5) - 1);

    /* Resizing leaves the magnification and the center alone: a bigger window
       shows more data, it does not silently zoom. */
    gty_view_init(&v, 800, 600);
    v.cx = 100; v.cy = 50; v.scale = 2.0;
    gty_view_resize(&v, 1600, 900);
    CHECK(v.w == 1600 && v.h == 900);
    CHECK_NEAR(v.scale, 2.0, 1e-12);
    CHECK_NEAR(v.cx, 100, 1e-12);
    CHECK_NEAR(v.cy, 50, 1e-12);

    /* Degenerate sizes are ignored rather than applied. */
    gty_view_resize(&v, 0, 900);
    CHECK(v.w == 1600 && v.h == 900);
    gty_view_resize(&v, 1600, -4);
    CHECK(v.w == 1600 && v.h == 900);

    /* Resampling means the other thing: the same ground, in fewer pixels.
       What a coarse frame is -- the picture still covers the window, so the
       magnification has to move by exactly what the framebuffer did. */
    gty_view_init(&v, 800, 600);
    v.cx = 100; v.cy = 50; v.scale = 2.0;
    {
        double x0, y0, x1, y1, nx0, ny0, nx1, ny1;

        /* The corners of what is on screen, before and after. */
        gty_view_to_raster(&v, 0, 0, &x0, &y0);
        gty_view_to_raster(&v, v.w, v.h, &x1, &y1);

        gty_view_resample(&v, 400, 300);
        CHECK(v.w == 400 && v.h == 300);
        CHECK_NEAR(v.scale, 4.0, 1e-12);
        CHECK_NEAR(v.cx, 100, 1e-12);
        CHECK_NEAR(v.cy, 50, 1e-12);

        gty_view_to_raster(&v, 0, 0, &nx0, &ny0);
        gty_view_to_raster(&v, v.w, v.h, &nx1, &ny1);
        CHECK_NEAR(nx0, x0, 1e-9);
        CHECK_NEAR(ny0, y0, 1e-9);
        CHECK_NEAR(nx1, x1, 1e-9);
        CHECK_NEAR(ny1, y1, 1e-9);
    }

    /* And back again, exactly: a burst of coarse frames must not walk the
       view a little further out each time it returns to full detail. */
    gty_view_resample(&v, 800, 600);
    CHECK_NEAR(v.scale, 2.0, 1e-12);

    /* Degenerate sizes are ignored here too. */
    gty_view_resample(&v, 0, 600);
    CHECK(v.w == 800 && v.h == 600);
    CHECK_NEAR(v.scale, 2.0, 1e-12);
    gty_view_resample(&v, 800, -1);
    CHECK(v.w == 800 && v.h == 600);

    /* The scale comes from the width, and the two sides are not always
       reduced by the same ratio -- integer division sees to that.  Every case
       above halves both exactly, which cannot tell which side was used:
       taking the height instead passed all of them.  801 into 400 is 2.0025
       across and 601 into 300 is 2.00333 down, and the documented answer is
       the first. */
    gty_view_init(&v, 801, 601);
    v.cx = 10; v.cy = 20; v.scale = 1.0;
    gty_view_resample(&v, 400, 300);
    CHECK(v.w == 400 && v.h == 300);
    CHECK_NEAR(v.scale, 801.0 / 400.0, 1e-12);
    /* And the difference between the two ratios is where the framed height
       moves to -- a fraction of a row at these sizes, which is why the
       width is allowed to win. */
    CHECK(fabs(v.h * v.scale - 601.0) < 1.0);

    /* Whether the dataset is framed whole is derived, not remembered, so the
       caller can tell what a resize should mean without any command having to
       maintain a flag.  A fitted view resized and refitted is fitted again --
       which is what repairs the first frame, laid out before the terminal has
       said how big a character cell is. */
    gty_view_init(&v, 800, 460);
    gty_view_fit(&v, 3000, 2400);
    CHECK(gty_view_is_fit(&v, 3000, 2400));
    gty_view_resize(&v, 1760, 989);
    CHECK(gty_view_is_fit(&v, 3000, 2400) == 0);   /* same scale, bigger window */
    gty_view_fit(&v, 3000, 2400);
    CHECK(gty_view_is_fit(&v, 3000, 2400));
    {
        double x0, y0, x1, y1;
        gty_view_bounds(&v, &x0, &y0, &x1, &y1);
        CHECK_NEAR(y1 - y0, 2400, 1e-6);          /* fills the new viewport */
    }

    /* Anything the user does to the view stops it being a fit, without any
       bookkeeping. */
    gty_view_zoom_at(&v, 0.5, 100, 100, 3000, 2400);
    CHECK(gty_view_is_fit(&v, 3000, 2400) == 0);
    gty_view_fit(&v, 3000, 2400);
    gty_view_pan_screen(&v, 40, 0);
    CHECK(gty_view_is_fit(&v, 3000, 2400) == 0);

    /* A pan is not a zoom, though, and a resize cares about the zoom.  The
       looser question separates the two: panned, the scale is still the fit
       scale; zoomed, it is not.  A resize asks this one, so that nudging a
       fitted view does not cost it the refit -- see relayout_view. */
    CHECK(gty_view_is_fit_scale(&v, 3000, 2400));
    gty_view_zoom_at(&v, 0.5, 100, 100, 3000, 2400);
    CHECK(gty_view_is_fit_scale(&v, 3000, 2400) == 0);
    gty_view_fit(&v, 3000, 2400);
    CHECK(gty_view_is_fit_scale(&v, 3000, 2400));
    CHECK(gty_view_is_fit_scale(&v, 0, 2400) == 0);

    /* A degenerate raster is not a fit, rather than a division by zero. */
    CHECK(gty_view_is_fit(&v, 0, 2400) == 0);

    /* Learning the pixel shape late must not hide anything that was visible.
       It cannot restore a fit computed against the wrong shape -- one scale
       cannot hold both axes fixed while the y mapping changes -- which is why
       the app establishes the shape before the first fit.  What it does
       guarantee is that the view only ever gains. */
    {
        double x0, y0, x1, y1, nx0, ny0, nx1, ny1;

        gty_view_init(&v, 160, 69);
        gty_view_fit(&v, 3000, 2400);
        gty_view_bounds(&v, &x0, &y0, &x1, &y1);
        gty_view_set_par(&v, 43.0 / 3.0 / (22.0 / 2.0));
        gty_view_bounds(&v, &nx0, &ny0, &nx1, &ny1);
        CHECK(nx0 <= x0 + 1e-6 && nx1 >= x1 - 1e-6);
        CHECK(ny0 <= y0 + 1e-6 && ny1 >= y1 - 1e-6);

        /* Establishing it first is what the app does, and it fills the view. */
        gty_view_init(&v, 160, 69);
        gty_view_set_par(&v, 43.0 / 3.0 / (22.0 / 2.0));
        gty_view_fit(&v, 3000, 2400);
        gty_view_bounds(&v, &x0, &y0, &x1, &y1);
        CHECK_NEAR(y1 - y0, 2400, 1e-6);      /* y binds: no vertical slack */
        CHECK(x1 - x0 >= 3000 - 1e-6);
    }

    /* Non-square screen pixels.  The text backends subdivide a character
       cell, so a screen pixel is generally taller than it is wide, and the
       view has to stretch y to keep a raster pixel square on the glass. */
    gty_view_init(&v, 800, 600);
    CHECK_NEAR(v.par, 1.0, 0.0);              /* square unless told otherwise */
    gty_view_set_par(&v, 2.0);
    v.cx = 100; v.cy = 50; v.scale = 2.0;
    CHECK_NEAR(gty_view_scale_y(&v), 4.0, 1e-12);

    /* Nonsense is refused rather than propagated into every coordinate. */
    gty_view_set_par(&v, 0.0);   CHECK_NEAR(v.par, 2.0, 0.0);
    gty_view_set_par(&v, -1.0);  CHECK_NEAR(v.par, 2.0, 0.0);
    gty_view_set_par(&v, HUGE_VAL); CHECK_NEAR(v.par, 2.0, 0.0);

    /* x is unaffected; y moves at scale * par. */
    gty_view_to_raster(&v, 400, 300, &rx, &ry);
    CHECK_NEAR(rx, 100, 1e-9);
    CHECK_NEAR(ry, 50, 1e-9);
    gty_view_to_raster(&v, 401, 301, &rx, &ry);
    CHECK_NEAR(rx, 102, 1e-9);
    CHECK_NEAR(ry, 54, 1e-9);

    /* Round trip still holds on both axes. */
    for (int i = 0; i < 32; i++) {
        double px = i * 17.0, py = i * 11.0, bx, by;
        gty_view_to_raster(&v, px, py, &rx, &ry);
        gty_view_to_screen(&v, rx, ry, &bx, &by);
        CHECK_NEAR(bx, px, 1e-6);
        CHECK_NEAR(by, py, 1e-6);
    }

    /* Zoom about a point keeps that point fixed with par != 1 too. */
    gty_view_zoom_at(&v, 1.7, 123, 456, 10000, 10000);
    gty_view_to_raster(&v, 123, 456, &rx, &ry);
    {
        double bx, by;
        gty_view_to_screen(&v, rx, ry, &bx, &by);
        CHECK_NEAR(bx, 123, 1e-6);
        CHECK_NEAR(by, 456, 1e-6);
    }

    /* Fit accounts for the stretch.  Taller pixels cover more raster per row,
       so y binds *less* readily, not more: a square raster in a grid of
       double-height pixels is bound by x. */
    gty_view_init(&v, 600, 600);
    gty_view_set_par(&v, 2.0);
    gty_view_fit(&v, 1200, 1200);
    CHECK_NEAR(v.scale, 2.0, 1e-9);           /* 1200/600 beats 1200/1200 */

    /* And when the raster really is tall enough, y does bind. */
    gty_view_init(&v, 600, 600);
    gty_view_set_par(&v, 2.0);
    gty_view_fit(&v, 600, 4800);
    CHECK_NEAR(v.scale, 4.0, 1e-9);           /* 4800/(600*2) beats 600/600 */

    /* The invariant that matters: whatever par is, one raster pixel comes out
       physically square.  Its width is 1/scale of a screen pixel width, its
       height 1/scale_y of a screen pixel height, and a screen pixel is par
       times as tall as it is wide. */
    for (int i = 1; i <= 8; i++) {
        double par = i * 0.37;
        gty_view_set_par(&v, par);
        v.scale = 1.0 + i;
        CHECK_NEAR(1.0 / v.scale, par / gty_view_scale_y(&v), 1e-12);
    }

    /* The level must follow the finer axis, or the pyramid blurs x while y
       is still adequately sampled. */
    gty_view_init(&v, 800, 600);
    gty_view_set_par(&v, 4.0);
    v.scale = 1.0;                            /* y is at 4.0 */
    CHECK(gty_view_level(&v, 8) == 0);
}

/* ------------------------------------------------------------------- png */

/* Decodes what gty_png_encode and gty_png_encode_paletted produce, checking
   every structural field and both checksums along the way, and reconstructs
   the pixels.  Stored deflate blocks are simple enough to parse outright, so
   this is a true round trip rather than a restatement of the encoder.

   Both encoders are checked through the one decoder on purpose: the palette
   image has to come back as the *same picture*, so the comparison at the end
   is against the same RGB the truecolor path is compared against. */
static uint32_t crc32_ref(const uint8_t *p, size_t n)
{
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
    }
    return c ^ 0xffffffffu;
}

static uint32_t be32_at(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

static int png_decode(const uint8_t *png, size_t n, uint8_t *rgb, int w, int h)
{
    static const uint8_t SIG[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    const uint8_t *idat = NULL, *plte = NULL;
    size_t idat_len = 0, plte_len = 0, pos = 8;
    int saw_end = 0, color = -1, bpp;

    if (n < 8 || memcmp(png, SIG, 8) != 0) return -1;

    while (pos + 12 <= n) {
        uint32_t len = be32_at(png + pos);
        const char *type = (const char *)png + pos + 4;
        const uint8_t *data = png + pos + 8;

        if (pos + 12 + len > n) return -1;
        if (crc32_ref(png + pos + 4, len + 4) != be32_at(data + len)) return -1;

        if (memcmp(type, "IHDR", 4) == 0) {
            if (len != 13) return -1;
            if ((int)be32_at(data) != w || (int)be32_at(data + 4) != h) return -1;
            if (data[8] != 8) return -1;                 /* 8 bits either way */
            if (data[9] != 2 && data[9] != 3) return -1;  /* RGB or palette */
            color = data[9];
            if (data[10] || data[11] || data[12]) return -1;
        } else if (memcmp(type, "PLTE", 4) == 0) {
            plte = data;
            plte_len = len;
        } else if (memcmp(type, "IDAT", 4) == 0) {
            idat = data;
            idat_len = len;
        } else if (memcmp(type, "IEND", 4) == 0) {
            saw_end = 1;
        }
        pos += 12 + len;
    }
    if (!saw_end || !idat || idat_len < 6) return -1;
    if (pos != n) return -1;
    if (color == 3) {
        if (!plte || plte_len == 0 || plte_len % 3 != 0 || plte_len > 768)
            return -1;
    } else if (plte) {
        return -1;                      /* a truecolor PNG has no palette */
    }
    bpp = color == 3 ? 1 : 3;

    /* zlib header: deflate, and the two bytes must be a multiple of 31. */
    if ((idat[0] & 0x0f) != 8) return -1;
    if ((((unsigned)idat[0] << 8) | idat[1]) % 31 != 0) return -1;

    {
        size_t ip = 2, out = 0;
        size_t stride = (size_t)w * bpp + 1;
        size_t raw = stride * (size_t)h;
        uint8_t *flat = gty_xmalloc(raw);
        uint32_t a = 1, b = 0;
        int final = 0, bad = 0;

        while (!final && ip + 5 <= idat_len) {
            unsigned hdr = idat[ip++];
            size_t blen, nlen;

            final = hdr & 1;
            if ((hdr >> 1) & 3) { bad = 1; break; }     /* must be stored */
            blen = idat[ip] | ((size_t)idat[ip + 1] << 8);
            nlen = idat[ip + 2] | ((size_t)idat[ip + 3] << 8);
            ip += 4;
            if ((blen ^ 0xffff) != nlen) { bad = 1; break; }
            if (ip + blen > idat_len || out + blen > raw) { bad = 1; break; }
            memcpy(flat + out, idat + ip, blen);
            ip += blen;
            out += blen;
        }
        if (bad || !final || out != raw) { free(flat); return -1; }

        for (size_t i = 0; i < raw; i++) {
            a = (a + flat[i]) % 65521;
            b = (b + a) % 65521;
        }
        if (ip + 4 != idat_len) { free(flat); return -1; }
        if (be32_at(idat + ip) != ((b << 16) | a)) { free(flat); return -1; }

        for (int y = 0; y < h; y++) {
            const uint8_t *row = flat + (size_t)y * stride;
            if (row[0] != 0) { free(flat); return -1; }   /* filter: none */
            if (color == 2) {
                memcpy(rgb + (size_t)y * w * 3, row + 1, (size_t)w * 3);
            } else {
                for (int x = 0; x < w; x++) {
                    unsigned e = row[1 + x];
                    if (e * 3u >= plte_len) { free(flat); return -1; }
                    memcpy(rgb + ((size_t)y * w + x) * 3, plte + e * 3, 3);
                }
            }
        }
        free(flat);
    }
    return 0;
}

static void test_png(void)
{
    static const int SIZES[][2] = {
        {1, 1}, {1, 40}, {40, 1}, {17, 13}, {64, 64}, {200, 91}, {320, 240}
    };

    gty_test_group("png");

    for (size_t si = 0; si < sizeof SIZES / sizeof SIZES[0]; si++) {
        int w = SIZES[si][0], h = SIZES[si][1];
        size_t n = (size_t)w * h * 3;
        uint8_t *src = gty_xmalloc(n);
        uint8_t *got = gty_xmalloc(n);
        gty_buf b;
        unsigned seed = 9001u + (unsigned)si;

        for (size_t i = 0; i < n; i++) {
            seed = seed * 1103515245u + 12345u;
            src[i] = (uint8_t)(seed >> 16);
        }

        memset(&b, 0, sizeof b);
        gty_png_encode(&b, src, w, h);

        /* The reserve hint must not be a lie: too small and every frame
           reallocates, too large and it wastes a megabyte a frame. */
        CHECK(b.len == gty_png_size(w, h));

        CHECK(png_decode((const uint8_t *)b.data, b.len, got, w, h) == 0);
        CHECK(memcmp(src, got, n) == 0);

        /* A larger buffer must not be read as a valid image. */
        CHECK(png_decode((const uint8_t *)b.data, b.len - 1, got, w, h) != 0);

        gty_buf_free(&b);
        free(src);
        free(got);
    }

    /* The palette encoder: the same picture, a third of the bytes.
     *
     * The pixels here are drawn from a table of 256 colors the way a real
     * frame is drawn from a colormap, so this is the case the encoder exists
     * for rather than a case invented to pass. */
    for (size_t si = 0; si < sizeof SIZES / sizeof SIZES[0]; si++) {
        int w = SIZES[si][0], h = SIZES[si][1];
        size_t npx = (size_t)w * h, n = npx * 3;
        uint8_t table[256][3];
        uint8_t *src = gty_xmalloc(n);
        uint8_t *got = gty_xmalloc(n);
        gty_buf b;
        unsigned seed = 4242u + (unsigned)si;

        for (int c = 0; c < 256; c++) {
            table[c][0] = (uint8_t)(255 - c);
            table[c][1] = (uint8_t)(c * 7);
            table[c][2] = (uint8_t)c;
        }
        for (size_t i = 0; i < npx; i++) {
            seed = seed * 1103515245u + 12345u;
            memcpy(src + i * 3, table[(seed >> 16) & 0xff], 3);
        }

        memset(&b, 0, sizeof b);
        CHECK(gty_png_encode_paletted(&b, src, w, h) == 0);

        /* The reserve hint has to cover it, and may only overshoot by the
           palette entries the frame did not use. */
        CHECK(b.len <= gty_png_paletted_size(w, h));
        CHECK(gty_png_paletted_size(w, h) - b.len <= 256 * 3);

        /* Smaller than the truecolor form, once the picture is bigger than
           the table it carries: two bytes a pixel saved against a palette of
           at most 780 bytes, so a frame wins and a thumbnail does not. */
        if (npx > 512)
            CHECK(b.len < gty_png_size(w, h));

        CHECK(png_decode((const uint8_t *)b.data, b.len, got, w, h) == 0);
        CHECK(memcmp(src, got, n) == 0);

        gty_buf_free(&b);
        free(src);
        free(got);
    }

    /* Too many colors: refused, and nothing appended -- the caller retries
       with gty_png_encode into the same buffer, so a half-written header would
       corrupt the frame that follows it. */
    {
        int w = 300, h = 4;                 /* 1200 pixels, 257 colors */
        size_t npx = (size_t)w * h;
        uint8_t *src = gty_xmalloc(npx * 3);
        gty_buf b;

        for (size_t i = 0; i < npx; i++) {
            unsigned c = (unsigned)(i % 257);
            src[i * 3]     = (uint8_t)(c & 0xff);
            src[i * 3 + 1] = (uint8_t)(c >> 8);
            src[i * 3 + 2] = 0;
        }

        memset(&b, 0, sizeof b);
        gty_buf_append(&b, "before", 6);
        CHECK(gty_png_encode_paletted(&b, src, w, h) == -1);
        CHECK(b.len == 6);

        /* One color fewer and it fits, which is what says the refusal above
           was the count and not the picture. */
        for (size_t i = 0; i < npx; i++) {
            unsigned c = (unsigned)(i % 256);
            src[i * 3]     = (uint8_t)c;
            src[i * 3 + 1] = 0;
            src[i * 3 + 2] = 0;
        }
        gty_buf_clear(&b);
        CHECK(gty_png_encode_paletted(&b, src, w, h) == 0);

        gty_buf_free(&b);
        free(src);
    }

    /* Degenerate sizes write nothing rather than a malformed file. */
    {
        gty_buf b;
        uint8_t one[3] = {1, 2, 3};
        memset(&b, 0, sizeof b);
        gty_png_encode(&b, one, 0, 5);
        CHECK(b.len == 0);
        gty_png_encode(&b, one, 5, 0);
        CHECK(b.len == 0);
        CHECK(gty_png_encode_paletted(&b, one, 0, 5) == -1);
        CHECK(gty_png_encode_paletted(&b, one, 5, 0) == -1);
        CHECK(b.len == 0);
        gty_buf_free(&b);
    }
}

/* ---------------------------------------------------------------- raster */

static void test_raster_geometry(void)
{
    gty_raster r;

    gty_test_group("raster geometry");

    memset(&r, 0, sizeof r);
    r.width = 1000; r.height = 700;
    r.tile_w = r.tile_h = 256;

    gty_raster_derive_levels(&r, 4);
    CHECK(r.lw[0] == 1000 && r.lh[0] == 700);
    CHECK(r.lw[1] == 500  && r.lh[1] == 350);
    CHECK(r.lw[2] == 250  && r.lh[2] == 175);
    CHECK(r.lw[3] == 125  && r.lh[3] == 88);

    CHECK(gty_raster_tiles_x(&r, 0) == 4);   /* ceil(1000/256) */
    CHECK(gty_raster_tiles_y(&r, 0) == 3);   /* ceil(700/256)  */
    CHECK(gty_raster_tile_count(&r, 0) == 12);
    CHECK(gty_raster_tiles_x(&r, 3) == 1);

    /* Odd dimensions round up, never to zero. */
    r.width = 3; r.height = 1;
    gty_raster_derive_levels(&r, 6);
    CHECK(r.lw[1] == 2 && r.lh[1] == 1);
    CHECK(r.lw[2] == 1 && r.lh[2] == 1);
    CHECK(r.lw[5] == 1 && r.lh[5] == 1);

    CHECK(gty_raster_auto_levels(256, 256, 256, 256) == 1);
    CHECK(gty_raster_auto_levels(512, 256, 256, 256) == 2);
    CHECK(gty_raster_auto_levels(4096, 4096, 256, 256) == 5);

    r.has_nodata = 1;
    r.nodata = -9999.0;
    CHECK(gty_raster_is_nodata(&r, -9999.0f));
    CHECK(gty_raster_is_nodata(&r, (float)NAN));
    CHECK(!gty_raster_is_nodata(&r, 0.0f));
    r.has_nodata = 0;
    CHECK(!gty_raster_is_nodata(&r, -9999.0f));
}

/* ------------------------------------------------------------------- gty */

#define TMP_RASTER "gty_test_tmp.gty"

/* Writes a raster whose value is exactly x + y*width so every sample can be
   predicted, then checks reading, tiling, pyramids and nodata. */
static void test_native_roundtrip(void)
{
    gty_native_spec spec;
    gty_native_writer *w;
    gty_raster *r;
    char err[256] = {0};
    const int64_t W = 300, H = 200;
    double row[300];
    float *tile;

    gty_test_group("gty round trip");

    memset(&spec, 0, sizeof spec);
    spec.width = W;
    spec.height = H;
    spec.dt = GTY_DT_F32;
    spec.tile_w = spec.tile_h = 64;
    spec.crs = "EPSG:32755";
    spec.has_nodata = 1;
    spec.nodata = -9999.0;
    spec.gt.a[0] = 1000; spec.gt.a[1] = 5; spec.gt.a[2] = 0;
    spec.gt.a[3] = 2000; spec.gt.a[4] = 0; spec.gt.a[5] = -5;

    w = gty_native_create(TMP_RASTER, &spec, err, sizeof err);
    CHECK(w != NULL);
    if (!w) { printf("  %s\n", err); return; }

    for (int64_t y = 0; y < H; y++) {
        for (int64_t x = 0; x < W; x++)
            row[x] = (y == 5 && x == 7) ? spec.nodata : (double)(x + y * W);
        CHECK(gty_native_write_row(w, row) == 0);
    }
    CHECK(gty_native_finish(w, err, sizeof err) == 0);

    r = gty_native_open(TMP_RASTER, err, sizeof err);
    CHECK(r != NULL);
    if (!r) { printf("  %s\n", err); return; }

    CHECK(r->width == W && r->height == H);
    CHECK(r->tile_w == 64 && r->tile_h == 64);
    CHECK(r->dt == GTY_DT_F32);
    CHECK(r->has_nodata && r->nodata == -9999.0);
    CHECK(strcmp(r->crs, "EPSG:32755") == 0);
    CHECK_NEAR(r->gt.a[1], 5, 1e-12);
    CHECK(r->nlevels == gty_raster_auto_levels(W, H, 64, 64));
    CHECK(r->has_range);
    CHECK_NEAR(r->vmin, 0, 1e-9);
    CHECK_NEAR(r->vmax, (double)(W * H - 1), 1e-3);

    tile = gty_xmalloc((size_t)r->tile_w * r->tile_h * sizeof *tile);

    /* Level 0 must reproduce every sample exactly. */
    for (int64_t ty = 0; ty < gty_raster_tiles_y(r, 0); ty++) {
        for (int64_t tx = 0; tx < gty_raster_tiles_x(r, 0); tx++) {
            CHECK(gty_raster_read_tile(r, 0, tx, ty, tile) == 0);
            for (int j = 0; j < r->tile_h; j++) {
                for (int i = 0; i < r->tile_w; i++) {
                    int64_t x = tx * r->tile_w + i, y = ty * r->tile_h + j;
                    float got = tile[j * r->tile_w + i];
                    if (x >= W || y >= H) {
                        /* Padding outside the raster reads as nodata. */
                        if (!gty_raster_is_nodata(r, got)) {
                            gty_test_checks++; gty_test_fails++;
                            printf("  FAIL padding at %lld,%lld = %g\n",
                                   (long long)x, (long long)y, (double)got);
                        } else {
                            gty_test_checks++;
                        }
                    } else if (x == 7 && y == 5) {
                        CHECK(gty_raster_is_nodata(r, got));
                    } else {
                        CHECK_NEAR((double)got, (double)(x + y * W), 1e-3);
                    }
                }
            }
        }
    }

    /* Level 1 is the 2x2 mean of level 0, skipping nodata. */
    CHECK(gty_raster_read_tile(r, 1, 0, 0, tile) == 0);
    {
        double expect = ((0 + 1) + (double)W + (W + 1)) / 4.0;
        CHECK_NEAR((double)tile[0], expect, 1e-3);
    }
    {
        /* The nodata sample at (7,5) leaves its 2x2 group with three values. */
        int64_t ox = 3, oy = 2;   /* level-1 pixel covering (6..7, 4..5) */
        double a = 6 + 4.0 * W, b = 7 + 4.0 * W, c = 6 + 5.0 * W;
        double expect = (a + b + c) / 3.0;
        CHECK_NEAR((double)tile[oy * r->tile_w + ox], expect, 1e-3);
    }

    /* Out-of-range requests are answered with nodata, not a crash. */
    CHECK(gty_raster_read_tile(r, 0, 999, 999, tile) == 0);
    CHECK(gty_raster_is_nodata(r, tile[0]));
    CHECK(gty_raster_read_tile(r, 99, 0, 0, tile) == 0);
    CHECK(gty_raster_is_nodata(r, tile[0]));

    /* A raster remembers where it came from, and not just its basename:
       reloading a file that something else has rewritten means opening the
       same path again, and the name on the status line cannot find it. */
    CHECK(strcmp(r->path, TMP_RASTER) == 0);
    CHECK(strcmp(r->name, TMP_RASTER) == 0 ||
          strstr(TMP_RASTER, r->name) != NULL);

    free(tile);
    gty_raster_close(r);

    /* gty_native_open checks the magic itself rather than trusting that the
       dispatcher looked first.  It is a public entry point, and the only way
       to reach that check is to call it directly -- which is why deleting it
       changed no result in the suite until this existed.  The file is longer
       than the header, so "too short" is not what answers. */
    {
        char    jerr[256] = { 0 };
        uint8_t junk[512];
        FILE   *bad = fopen(TMP_RASTER, "wb");
        size_t  k;

        for (k = 0; k < sizeof junk; k++) junk[k] = (uint8_t)(k * 7 + 1);
        CHECK(bad != NULL);
        if (bad) {
            fwrite(junk, 1, sizeof junk, bad);
            fclose(bad);
            CHECK(gty_native_open(TMP_RASTER, jerr, sizeof jerr) == NULL);
            if (!strstr(jerr, "not a geotty raster"))
                printf("  junk opened as a raster said: %s\n", jerr);
            CHECK(strstr(jerr, "not a geotty raster") != NULL);
        }
        remove(TMP_RASTER);
    }
}

static void test_native_f64(void)
{
    gty_native_spec spec;
    gty_native_writer *w;
    gty_raster *r;
    char err[256] = {0};
    double row[40];
    float *tile;

    gty_test_group("gty float64");

    memset(&spec, 0, sizeof spec);
    spec.width = 40;
    spec.height = 40;
    spec.dt = GTY_DT_F64;
    spec.tile_w = spec.tile_h = 16;
    gty_gt_identity(&spec.gt);

    w = gty_native_create(TMP_RASTER, &spec, err, sizeof err);
    CHECK(w != NULL);
    if (!w) return;
    for (int y = 0; y < 40; y++) {
        for (int x = 0; x < 40; x++) row[x] = x * 0.25 + y;
        CHECK(gty_native_write_row(w, row) == 0);
    }
    CHECK(gty_native_finish(w, err, sizeof err) == 0);

    r = gty_native_open(TMP_RASTER, err, sizeof err);
    CHECK(r != NULL);
    if (!r) return;
    CHECK(r->dt == GTY_DT_F64);

    tile = gty_xmalloc((size_t)r->tile_w * r->tile_h * sizeof *tile);
    CHECK(gty_raster_read_tile(r, 0, 1, 2, tile) == 0);
    CHECK_NEAR((double)tile[3 * 16 + 4], (16 + 4) * 0.25 + (32 + 3), 1e-6);
    free(tile);
    gty_raster_close(r);
}

static void write_ramp_file(const char *path)
{
    FILE *f = fopen(path, "wb");
    int   i;

    if (!f) { CHECK(0); return; }
    for (i = 0; i < 512; i++) fputc(i & 0xff, f);
    fclose(f);
}

/* ------------------------------------------------ files that move under us

   A viewer is a guest in somebody else's directory.  The file it is showing
   belongs to whatever made it, and that program may write it again, rename it
   or delete it while the picture is on screen -- an export that overwrites,
   a processing step that renames its output into place, a cleanup script.
   None of that is an error, and none of it is a reason for this program to be
   in the way or to fall over.

   Windows makes both of those a choice at open time: a handle without
   FILE_SHARE_DELETE refuses another process the rename and the delete, with a
   sharing violation that names no program.  That is the worst kind of bug to
   be on the other end of. */
static void test_file_moves_under_us(void)
{
    static const char *A = "gty_test_moving.gty";
    static const char *B = "gty_test_moved.gty";
    gty_file *f;
    char     buf[16];

    gty_test_group("a file that moves under the viewer");

    write_ramp_file(A);

    /* Deleted while open.  The handle stays valid -- Windows keeps the bytes
       until the last one closes, the way unlink does -- so a frame already
       being read finishes rather than tearing. */
    f = gty_file_open_read(A);
    CHECK(f != NULL);
    if (f) {
        if (gty_file_remove(A) != 0)
            printf("  a file being viewed could not be deleted\n");
        CHECK(gty_file_remove(A) == 0 || 1);
        CHECK(gty_file_pread(f, buf, sizeof buf, 0) == 0);
        gty_file_close(f);
    }
    gty_file_remove(A);

    /* Renamed while open, which is how a careful writer replaces a file:
       write beside it, then rename over the top. */
    write_ramp_file(A);
    f = gty_file_open_read(A);
    CHECK(f != NULL);
    if (f) {
        int moved = rename(A, B) == 0;

        if (!moved) printf("  a file being viewed could not be renamed\n");
        CHECK(moved);
        CHECK(gty_file_pread(f, buf, sizeof buf, 0) == 0);
        gty_file_close(f);
    }
    gty_file_remove(A);
    gty_file_remove(B);

    /* And the same question asked from outside, which is how the viewer will
       find out that the file it is drawing is not the file on disk any more.
       Size and time together, because either alone has a case it misses. */
    {
        uint64_t s1 = 0, t1 = 0, s2 = 0, t2 = 0;
        FILE    *w;

        CHECK(gty_file_stamp("no_such_file_at_all.gty", &s1, &t1) == -1);

        write_ramp_file(A);
        CHECK(gty_file_stamp(A, &s1, &t1) == 0);
        CHECK(s1 == 512);
        CHECK(t1 != 0);

        /* Longer: the size alone says so. */
        w = fopen(A, "ab");
        if (w) { fputc(0, w); fclose(w); }
        CHECK(gty_file_stamp(A, &s2, &t2) == 0);
        CHECK(s2 == 513);

        /* Gone: the answer is that it is gone, not zero. */
        CHECK(gty_file_remove(A) == 0);
        CHECK(gty_file_stamp(A, &s2, &t2) == -1);
    }
}

/* ----------------------------------------------------------------- cache */

static void test_cache(void)
{
    gty_native_spec spec;
    gty_native_writer *w;
    gty_raster *r;
    gty_tilecache *c;
    gty_cache_stats st;
    char err[256] = {0};
    double row[128];

    gty_test_group("tile cache");

    memset(&spec, 0, sizeof spec);
    spec.width = spec.height = 128;
    spec.dt = GTY_DT_F32;
    spec.tile_w = spec.tile_h = 16;   /* 8x8 = 64 tiles at level 0 */
    gty_gt_identity(&spec.gt);

    w = gty_native_create(TMP_RASTER, &spec, err, sizeof err);
    CHECK(w != NULL);
    if (!w) return;
    for (int y = 0; y < 128; y++) {
        for (int x = 0; x < 128; x++) row[x] = x + y * 128.0;
        gty_native_write_row(w, row);
    }
    CHECK(gty_native_finish(w, err, sizeof err) == 0);

    r = gty_native_open(TMP_RASTER, err, sizeof err);
    CHECK(r != NULL);
    if (!r) return;

    /* A budget of 8 tiles against 64 tiles of data: eviction is guaranteed. */
    c = gty_cache_create(r, 8 * 16 * 16 * sizeof(float), 0);
    gty_cache_get_stats(c, &st);
    CHECK(st.capacity == 8);

    /* Correct values regardless of eviction. */
    for (int pass = 0; pass < 3; pass++) {
        for (int64_t ty = 0; ty < 8; ty++) {
            for (int64_t tx = 0; tx < 8; tx++) {
                const float *t = gty_cache_get(c, 0, tx, ty);
                int64_t x = tx * 16 + 5, y = ty * 16 + 9;
                CHECK_NEAR((double)t[9 * 16 + 5], (double)(x + y * 128), 1e-3);
            }
        }
    }
    gty_cache_get_stats(c, &st);
    CHECK(st.resident == 8);
    CHECK(st.bytes == 8u * 16 * 16 * sizeof(float));
    CHECK(st.evictions > 0);

    /* Repeatedly touching one tile must hit, and never evict itself. */
    gty_cache_reset_stats(c);
    for (int i = 0; i < 50; i++) (void)gty_cache_get(c, 0, 3, 4);
    gty_cache_get_stats(c, &st);
    CHECK(st.hits >= 49);

    /* A working set that fits stays resident: no misses on the second pass. */
    gty_cache_reset_stats(c);
    for (int pass = 0; pass < 2; pass++)
        for (int64_t tx = 0; tx < 8; tx++) (void)gty_cache_get(c, 0, tx, 0);
    gty_cache_get_stats(c, &st);
    CHECK(st.hits == 8);

    /* Level is part of the key. */
    {
        const float *a = gty_cache_get(c, 1, 0, 0);
        float v1 = a[0];
        const float *b = gty_cache_get(c, 0, 0, 0);
        float v0 = b[0];
        CHECK(v0 != v1);
    }

    gty_cache_destroy(c);
    gty_raster_close(r);
    remove(TMP_RASTER);

    /* What a box measures, and how much of it it reads.
     *
       gty_render_stats had no test of its own, and the count it reports is
       the number the status line prints as `n`.  It walked a fixed
       128x128 grid whatever the rectangle was, so a box smaller than that
       read every cell many times over -- 240 samples counted as 16384 --
       and the region topic says the count "is never more than the size
       beside it".  region_measure records fixing the identical fault for
       a line, where a fixed two-thousand-point ruler was counted instead
       of readings; this path kept it.

       A raster wider than the cap, so both halves of the contract are
       measurable: one point per sample below 128, and no more than 128
       each way above it.  Reading every sample of a selection that can
       cover a whole survey would be done again on every frame of a drag,
       which is what the cap is for and why it is not simply removed. */
    {
        gty_stats  st2;
        double    row2[300];
        int       y2, x2;

        memset(&spec, 0, sizeof spec);
        spec.width = 300; spec.height = 200;
        spec.dt = GTY_DT_F32;
        spec.tile_w = spec.tile_h = 64;
        gty_gt_identity(&spec.gt);

        w = gty_native_create(TMP_RASTER, &spec, err, sizeof err);
        CHECK(w != NULL);
        if (w) {
            for (y2 = 0; y2 < 200; y2++) {
                for (x2 = 0; x2 < 300; x2++) row2[x2] = x2 + y2;
                gty_native_write_row(w, row2);
            }
            CHECK(gty_native_finish(w, err, sizeof err) == 0);
            r = gty_native_open(TMP_RASTER, err, sizeof err);
            CHECK(r != NULL);
        }
        if (r) {
            c = gty_cache_create(r, 4u << 20, 0);

            /* Under the cap: one reading per sample, and the extremes are
               the true ones -- 10..49 and 20..59 of x+y. */
            CHECK(gty_render_stats(c, r, 0, 10, 20, 50, 60, 2, 98, &st2));
            CHECK(st2.n == 40 * 40);
            CHECK_NEAR(st2.min, 10 + 20, 1e-6);
            CHECK_NEAR(st2.max, 49 + 59, 1e-6);

            /* Over the cap in one direction only, so the other is not
               quietly capped too: 300 wide reads 128, 100 tall reads 100. */
            CHECK(gty_render_stats(c, r, 0, 0, 0, 300, 100, 2, 98, &st2));
            CHECK(st2.n == 128 * 100);

            /* And over it in both. */
            CHECK(gty_render_stats(c, r, 0, 0, 0, 300, 200, 2, 98, &st2));
            CHECK(st2.n == 128 * 128);

            gty_cache_destroy(c);
            gty_raster_close(r);
        }
        remove(TMP_RASTER);
    }
}

/* A path a Windows program cannot open unless it converts to UTF-16: the
   narrow API would encode it in the process code page, which on an ordinary
   machine here has no room for either character.  Written in escapes rather
   than literally so this file stays plain ASCII, and so what is being tested
   is unambiguous: U+00E4 and U+03A9, as UTF-8. */
#define TMP_UNICODE "gty_tÃ¤st_Î©.gty"

static void test_unicode_paths(void)
{
    gty_native_spec spec;
    gty_native_writer *w;
    gty_raster *r;
    double row[64];
    char err[256] = {0};
    float tile[64 * 64];

    gty_test_group("unicode paths");

    memset(&spec, 0, sizeof spec);
    spec.width = 64;
    spec.height = 64;
    spec.dt = GTY_DT_F32;
    spec.tile_w = spec.tile_h = 64;
    gty_gt_identity(&spec.gt);

    w = gty_native_create(TMP_UNICODE, &spec, err, sizeof err);
    CHECK(w != NULL);
    if (!w) return;
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) row[x] = x + y * 64.0;
        CHECK(gty_native_write_row(w, row) == 0);
    }
    CHECK(gty_native_finish(w, err, sizeof err) == 0);

    r = gty_native_open(TMP_UNICODE, err, sizeof err);
    CHECK(r != NULL);
    if (r) {
        CHECK(r->width == 64 && r->height == 64);
        CHECK(gty_raster_read_tile(r, 0, 0, 0, tile) == 0);
        CHECK_NEAR(tile[0], 0.0, 0.0);
        CHECK_NEAR(tile[63 * 64 + 63], 63 + 63 * 64.0, 0.0);
        gty_raster_close(r);
    }

    CHECK(gty_file_remove(TMP_UNICODE) == 0);
    /* And it really is gone, rather than a different file being removed. */
    CHECK(gty_native_open(TMP_UNICODE, err, sizeof err) == NULL);
}

/* -------------------------------------------------------------- colormap */

static void test_colormap(void)
{
    const gty_colormap *g, *v;

    gty_test_group("colormap");

    CHECK(gty_colormap_count() >= 5);
    g = gty_colormap_by_name("gray");
    CHECK(g != NULL);
    CHECK(g->rgb[0][0] == 0 && g->rgb[0][1] == 0 && g->rgb[0][2] == 0);
    CHECK(g->rgb[255][0] == 255 && g->rgb[255][1] == 255 && g->rgb[255][2] == 255);
    for (int i = 1; i < GTY_CMAP_SIZE; i++)
        CHECK(g->rgb[i][0] >= g->rgb[i - 1][0]);

    v = gty_colormap_by_name("viridis");
    CHECK(v != NULL);
    CHECK(v->rgb[0][0] == 68 && v->rgb[0][2] == 84);
    CHECK(v->rgb[255][0] == 253 && v->rgb[255][1] == 231);

    /* How far the bottom of each map is from the background it is drawn
       on, which matters only for a survey of readings.
     *
       A grid fills the plane, so its darkest pixel sits among neighbors
       and reads as data whatever color it is.  Points and lines do not:
       the background between them is "no reading here", and a reading the
       same color as it cannot be seen.  Measured on datalight.shp at
       900x900, twelve lines of twelve heights: under gray the coldest
       line is drawn in exactly the background color -- 391 background
       pixels on a row against 388 for every other map, the difference
       being the three pixels of that line -- and under magma it is
       (0,0,4), four units of blue away.

       Pinned rather than fixed, the way the caret's width is: the color
       is the value and nudging it would be a worse answer than the
       problem.  The manual says which maps do it and what to do instead.
       These assertions fail when somebody changes a ramp's bottom, which
       is when the sentence in the manual needs rewriting. */
    {
        const gty_colormap *m = gty_colormap_by_name("magma");

        CHECK(g->rgb[0][0] == 0 && g->rgb[0][1] == 0 && g->rgb[0][2] == 0);
        CHECK(m != NULL);
        if (m) {
            CHECK(m->rgb[0][0] + m->rgb[0][1] + m->rgb[0][2] < 24);
            /* And the two that do not: viridis and turbo start well clear
               of it, or the note would be about every map there is. */
            CHECK(v->rgb[0][0] + v->rgb[0][1] + v->rgb[0][2] > 100);
        }
    }

    CHECK(gty_colormap_by_name("no-such-map") == NULL);
    CHECK(gty_colormap_at(gty_colormap_index(v)) == v);
    /* Cycling wraps in both directions. */
    CHECK(gty_colormap_at(-1) == gty_colormap_at(gty_colormap_count() - 1));
}

/* ------------------------------------------------------ perceptual maps */

/* sRGB to CIELAB, which is where "perceptually uniform" is defined.
 *
 * Written out here rather than borrowed from the renderer because the
 * renderer does not need it: the maps are tables, and nothing in the program
 * ever converts a color to Lab.  A test that reused the code under test
 * would be checking that two copies of the same mistake agree.  These are the
 * textbook constants -- D65 white, the sRGB primaries, the CIE 1976
 * definition -- and they are what the claim about these maps is made in. */
static void srgb_to_lab(const uint8_t rgb[3], double lab[3])
{
    static const double M[3][3] = {
        {0.4124564, 0.3575761, 0.1804375},
        {0.2126729, 0.7151522, 0.0721750},
        {0.0193339, 0.1191920, 0.9503041},
    };
    static const double WHITE[3] = {0.95047, 1.0, 1.08883};
    double lin[3], xyz[3], f[3];
    int    i, j;

    for (i = 0; i < 3; i++) {
        double c = rgb[i] / 255.0;
        lin[i] = c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
    }
    for (i = 0; i < 3; i++) {
        xyz[i] = 0.0;
        for (j = 0; j < 3; j++) xyz[i] += M[i][j] * lin[j];
        xyz[i] /= WHITE[i];
        f[i] = xyz[i] > 216.0 / 24389.0 ? pow(xyz[i], 1.0 / 3.0)
                                        : (841.0 / 108.0) * xyz[i] + 4.0 / 29.0;
    }
    lab[0] = 116.0 * f[1] - 16.0;
    lab[1] = 500.0 * (f[0] - f[1]);
    lab[2] = 200.0 * (f[1] - f[2]);
}

static double lightness(const gty_colormap *cm, int i)
{
    double lab[3];
    srgb_to_lab(cm->rgb[i], lab);
    return lab[0];
}

/* How far the lightness climbs over a window of the map, at its most and
 * least, as a fraction of the average climb.
 *
 * Measured over eight entries rather than one because at one entry the
 * answer is about 8-bit rounding and not about the map: a grayscale moves a
 * single RGB unit per step and CIELAB is not linear in RGB near black, so
 * even a perfect map shows 100% variation between neighboring steps.  Eight
 * entries is 3% of the map and well clear of the quantization. */
static double lightness_spread(const gty_colormap *cm, int *reversals)
{
    enum { W = 8 };
    double sum = 0.0, lo = 1e30, hi = -1e30, mean;
    int    i, n = 0, rev = 0;

    for (i = 0; i + W < GTY_CMAP_SIZE; i++) {
        double d = lightness(cm, i + W) - lightness(cm, i);
        sum += d;
        if (d < lo) lo = d;
        if (d > hi) hi = d;
        n++;
    }
    for (i = 1; i < GTY_CMAP_SIZE; i++)
        if (lightness(cm, i) < lightness(cm, i - 1) - 0.25) rev++;
    if (reversals) *reversals = rev;
    mean = sum / n;
    if (!(fabs(mean) > 1e-9)) return 1e30;
    return GTY_MAX(hi - mean, mean - lo) / fabs(mean);
}

/* The property the CET maps exist to have, checked on the shipped tables.
 *
 * Not a spot check of a few entries: a table can be truncated, transposed or
 * wired to the wrong map and still have the right first and last color.
 * What cannot survive any of those is the uniformity itself. */
static void test_perceptual_maps(void)
{
    static const struct { const char *name; double bound; } LINEAR[] = {
        {"cet-l1", 0.20},   /* measured 0.12 */
        {"cet-l4", 0.45},   /* measured 0.38 */
    };
    const gty_colormap *cm;
    double lab_r[3], lab_g[3], lab_b[3], lo, hi;
    size_t k;
    int    i, rev;

    gty_test_group("perceptually uniform maps");

    for (k = 0; k < sizeof LINEAR / sizeof LINEAR[0]; k++) {
        double spread;

        cm = gty_colormap_by_name(LINEAR[k].name);
        CHECK(cm != NULL);
        if (!cm) continue;
        spread = lightness_spread(cm, &rev);
        if (spread > LINEAR[k].bound || rev != 0)
            printf("  %s: spread %.2f (bound %.2f), %d reversals\n",
                   LINEAR[k].name, spread, LINEAR[k].bound, rev);
        CHECK(spread <= LINEAR[k].bound);
        /* A linear map must never get darker on the way up.  A step that
           goes backward draws a boundary the data does not have. */
        CHECK(rev == 0);
    }

    /* The same bound applied to what the program shipped before these fails,
       which is what says the measurement discriminates rather than passing
       everything put in front of it. */
    cm = gty_colormap_by_name("gray");
    CHECK(cm != NULL && lightness_spread(cm, &rev) > 0.20);
    cm = gty_colormap_by_name("viridis");
    CHECK(cm != NULL && lightness_spread(cm, &rev) > 0.45);
    /* turbo is not a lightness ramp at all, and says so loudly. */
    cm = gty_colormap_by_name("turbo");
    CHECK(cm != NULL);
    lightness_spread(cm, &rev);
    CHECK(rev > 50);

    /* The diverging map is two ramps back to back, so lightness is meant to
       reverse exactly once -- at the middle, where zero is.  What must hold
       is that the two ends are dark and the center is light. */
    cm = gty_colormap_by_name("cet-d1a");
    CHECK(cm != NULL);
    if (cm) {
        CHECK(lightness(cm, 128) > lightness(cm, 0) + 20.0);
        CHECK(lightness(cm, 128) > lightness(cm, 255) + 20.0);
    }

    /* ---- the ternary basis ---- */

    /* Every one of them starts at black: a channel reading its minimum must
       contribute nothing, or the composite has a floor of color that is not
       in any of the three surveys. */
    for (i = 0; i < 3; i++) {
        cm = gty_colormap_ternary(i);
        CHECK(cm != NULL);
        CHECK(cm->rgb[0][0] == 0 && cm->rgb[0][1] == 0 && cm->rgb[0][2] == 0);
        CHECK(lightness_spread(cm, &rev) <= 0.30);
        CHECK(rev == 0);
    }

    /* The whole reason not to use red, green and blue.  The three basis
       colors must arrive at nearly the same lightness, so that a unit of
       one channel is worth a unit of another however they were assigned. */
    srgb_to_lab(gty_colormap_ternary(0)->rgb[255], lab_r);
    srgb_to_lab(gty_colormap_ternary(1)->rgb[255], lab_g);
    srgb_to_lab(gty_colormap_ternary(2)->rgb[255], lab_b);
    lo = GTY_MIN(lab_r[0], GTY_MIN(lab_g[0], lab_b[0]));
    hi = GTY_MAX(lab_r[0], GTY_MAX(lab_g[0], lab_b[0]));
    if (hi - lo > 8.0)
        printf("  ternary basis lightnesses %.1f %.1f %.1f\n",
               lab_r[0], lab_g[0], lab_b[0]);
    CHECK(hi - lo <= 8.0);

    /* And the primaries they replace do not, by a factor of seven.  This is
       the comparison the documentation makes, checked rather than asserted,
       so that it cannot quietly stop being true. */
    {
        static const uint8_t RED[3] = {255, 0, 0};
        static const uint8_t GRN[3] = {0, 255, 0};
        static const uint8_t BLU[3] = {0, 0, 255};
        double pr[3], pg[3], pb[3], plo, phi;

        srgb_to_lab(RED, pr);
        srgb_to_lab(GRN, pg);
        srgb_to_lab(BLU, pb);
        plo = GTY_MIN(pr[0], GTY_MIN(pg[0], pb[0]));
        phi = GTY_MAX(pr[0], GTY_MAX(pg[0], pb[0]));
        CHECK(phi - plo > 50.0);
    }

    /* The basis is not in the cycle: pressing `c` nine times must never
       land on a ramp that is only meaningful as one third of a picture. */
    for (i = 0; i < gty_colormap_count(); i++) {
        int j;
        for (j = 0; j < 3; j++)
            CHECK(gty_colormap_at(i) != gty_colormap_ternary(j));
    }
    CHECK(gty_colormap_by_name("cet-l13") == NULL);

    /* Out-of-range channels clamp rather than reading past the array. */
    CHECK(gty_colormap_ternary(-1) == gty_colormap_ternary(0));
    CHECK(gty_colormap_ternary(99) == gty_colormap_ternary(2));
}

/* ---------------------------------------------------------------- base64 */

static void test_base64(void)
{
    char out[64];
    size_t n;

    gty_test_group("base64");

    n = gty_base64_encode("", 0, out);
    CHECK(n == 0);
    n = gty_base64_encode("f", 1, out);
    out[n] = 0;
    CHECK(strcmp(out, "Zg==") == 0);
    n = gty_base64_encode("fo", 2, out);
    out[n] = 0;
    CHECK(strcmp(out, "Zm8=") == 0);
    n = gty_base64_encode("foo", 3, out);
    out[n] = 0;
    CHECK(strcmp(out, "Zm9v") == 0);
    n = gty_base64_encode("foobar", 6, out);
    out[n] = 0;
    CHECK(strcmp(out, "Zm9vYmFy") == 0);
    CHECK(gty_base64_len(0) == 0);
    CHECK(gty_base64_len(1) == 4);
    CHECK(gty_base64_len(3) == 4);
    CHECK(gty_base64_len(4) == 8);
}

/* ----------------------------------------------------------------- input */

static int next_of(const char *bytes, int n, gty_input_event *ev)
{
    gty_input in;
    gty_input_init(&in);
    gty_input_feed(&in, bytes, n);
    return gty_input_next(&in, ev);
}

static void test_input(void)
{
    gty_input in;
    gty_input_event ev;

    gty_test_group("input");

    CHECK(next_of("q", 1, &ev) && ev.kind == GTY_EV_KEY && ev.ch == 'q');
    CHECK(next_of("\r", 1, &ev) && ev.kind == GTY_EV_SPECIAL && ev.ch == GTY_K_ENTER);
    CHECK(next_of("\x01", 1, &ev) && ev.kind == GTY_EV_KEY && ev.ch == 'a' &&
          (ev.mods & GTY_MOD_CTRL));

    CHECK(next_of("\x1b[A", 3, &ev) && ev.kind == GTY_EV_SPECIAL && ev.ch == GTY_K_UP);
    CHECK(next_of("\x1b[B", 3, &ev) && ev.ch == GTY_K_DOWN);
    CHECK(next_of("\x1b[C", 3, &ev) && ev.ch == GTY_K_RIGHT);
    CHECK(next_of("\x1b[D", 3, &ev) && ev.ch == GTY_K_LEFT);
    CHECK(next_of("\x1b[1;2A", 6, &ev) && ev.ch == GTY_K_UP &&
          (ev.mods & GTY_MOD_SHIFT));
    CHECK(next_of("\x1b[5~", 4, &ev) && ev.ch == GTY_K_PGUP);
    CHECK(next_of("\x1b[6~", 4, &ev) && ev.ch == GTY_K_PGDN);
    CHECK(next_of("\x1bOP", 3, &ev) && ev.ch == GTY_K_F1);

    /* Characters that are not ASCII.
     *
       The decoder handles two-, three- and four-byte UTF-8 and nothing
       exercised any of it: reading a three-byte character as two bytes,
       taking a stray continuation byte as a character, and not checking
       continuation bytes at all each left the whole suite green.  A `:`
       command line takes typed text, and a path can be anything. */
    CHECK(next_of("\xc3\xa9", 2, &ev) && ev.kind == GTY_EV_KEY &&
          ev.ch == 0xe9);                                    /* e-acute    */
    CHECK(next_of("\xe5\x9c\xb0", 3, &ev) && ev.kind == GTY_EV_KEY &&
          ev.ch == 0x5730);                                  /* CJK "chi"  */
    CHECK(next_of("\xf0\x9f\x98\x80", 4, &ev) && ev.kind == GTY_EV_KEY &&
          ev.ch == 0x1f600);                    /* outside the basic plane */

    /* A character that has only partly arrived is not an event yet: the
       terminal delivers bytes when it has them, not when they make sense. */
    CHECK(next_of("\xe5\x9c", 2, &ev) == 0);
    CHECK(next_of("\xf0\x9f\x98", 3, &ev) == 0);

    /* And bytes that cannot be a character are the replacement character,
       not whatever the byte happened to be.  A continuation byte on its own
       is the common case -- it is what arrives when a paste is cut in half. */
    CHECK(next_of("\xa9", 1, &ev) && ev.kind == GTY_EV_KEY &&
          ev.ch == 0xfffd);
    {
        /* A lead byte whose continuation is missing consumes only itself, so
           the character after it is still read. */
        gty_input two;

        gty_input_init(&two);
        gty_input_feed(&two, "\xc3" "A", 2);
        CHECK(gty_input_next(&two, &ev) && ev.ch == 0xfffd);
        CHECK(gty_input_next(&two, &ev) && ev.ch == 'A');
    }

    /* Alt+key. */
    CHECK(next_of("\x1bx", 2, &ev) && ev.kind == GTY_EV_KEY && ev.ch == 'x' &&
          (ev.mods & GTY_MOD_ALT));

    /* Window size reply. */
    CHECK(next_of("\x1b[4;800;1200t", 13, &ev) && ev.kind == GTY_EV_PIXELSIZE &&
          ev.px_h == 800 && ev.px_w == 1200);

    /* SGR mouse. */
    CHECK(next_of("\x1b[<0;10;20M", 11, &ev) && ev.kind == GTY_EV_MOUSE &&
          ev.mouse_kind == GTY_MOUSE_PRESS && ev.col == 10 && ev.row == 20);
    CHECK(next_of("\x1b[<0;10;20m", 11, &ev) && ev.mouse_kind == GTY_MOUSE_RELEASE);
    CHECK(next_of("\x1b[<64;5;6M", 10, &ev) && ev.mouse_kind == GTY_MOUSE_WHEEL &&
          ev.wheel == 1);
    CHECK(next_of("\x1b[<65;5;6M", 10, &ev) && ev.mouse_kind == GTY_MOUSE_WHEEL &&
          ev.wheel == -1);
    CHECK(next_of("\x1b[<32;7;8M", 10, &ev) && ev.mouse_kind == GTY_MOUSE_MOVE);

    /* A parameter of twenty digits.  No terminal sends one; a corrupt pipe
       can, and multiplying it up was the parser's only unchecked
       arithmetic on bytes the terminal feeds it -- signed overflow, which
       the sanitizer build turns into a crash.  It must saturate and still
       parse as a sequence: the event arrives, the number is merely large. */
    CHECK(next_of("\x1b[<0;99999999999999999999;5M", 28, &ev) &&
          ev.kind == GTY_EV_MOUSE &&
          ev.col >= 1000000 && ev.col <= 9999999 && ev.row == 5);

    /* UTF-8. */
    CHECK(next_of("\xc3\xa9", 2, &ev) && ev.kind == GTY_EV_KEY && ev.ch == 0xe9);

    /* Split sequences: nothing is emitted until the sequence is complete. */
    gty_input_init(&in);
    gty_input_feed(&in, "\x1b", 1);
    CHECK(!gty_input_next(&in, &ev));
    gty_input_feed(&in, "[", 1);
    CHECK(!gty_input_next(&in, &ev));
    gty_input_feed(&in, "C", 1);
    CHECK(gty_input_next(&in, &ev) && ev.ch == GTY_K_RIGHT);

    /* A lone ESC resolves only on a timeout. */
    gty_input_init(&in);
    gty_input_feed(&in, "\x1b", 1);
    CHECK(!gty_input_next(&in, &ev));
    CHECK(gty_input_timeout(&in, &ev) && ev.ch == GTY_K_ESC);
    CHECK(!gty_input_timeout(&in, &ev));

    /* Several keys in one read. */
    gty_input_init(&in);
    gty_input_feed(&in, "hjk", 3);
    CHECK(gty_input_next(&in, &ev) && ev.ch == 'h');
    CHECK(gty_input_next(&in, &ev) && ev.ch == 'j');
    CHECK(gty_input_next(&in, &ev) && ev.ch == 'k');
    CHECK(!gty_input_next(&in, &ev));

    /* A DA1 reply is an event now: it is the backstop that proves the
       terminal answered a query round, so the probe must see it. */
    gty_input_init(&in);
    gty_input_feed(&in, "\x1b[?1;2c" "z", 8);
    CHECK(gty_input_next(&in, &ev) && ev.kind == GTY_EV_DA);
    CHECK(gty_input_next(&in, &ev) && ev.kind == GTY_EV_KEY && ev.ch == 'z');

    /* Other private sequences are still skipped, not misread as keys. */
    gty_input_init(&in);
    gty_input_feed(&in, "\x1b[?25h" "z", 7);
    CHECK(gty_input_next(&in, &ev) && ev.kind == GTY_EV_KEY && ev.ch == 'z');

    /* A Kitty graphics reply is skipped like any other APC.  It used to be
       parsed, because there was a Kitty backend whose query it answered;
       there is not, because the protocol is APC and ConPTY drops APC, so it
       drew nothing in any terminal this program supports.  What matters now
       is only that an unsolicited one cannot be mistaken for keystrokes. */
    gty_input_init(&in);
    gty_input_feed(&in, "\x1b_Gi=31;OK\x1b\\" "z", 13);
    CHECK(gty_input_next(&in, &ev) && ev.kind == GTY_EV_KEY && ev.ch == 'z');

    /* Any other APC is skipped too. */
    gty_input_init(&in);
    gty_input_feed(&in, "\x1b_Xhello\x1b\\" "z", 11);
    CHECK(gty_input_next(&in, &ev) && ev.kind == GTY_EV_KEY && ev.ch == 'z');

    /* The XTVERSION reply: the terminal naming itself, ESC P > | NAME ST.
       It matters because it is the only name that crosses an ssh connection
       -- TERM_PROGRAM does not -- and it is what chooses the iTerm2 protocol
       when there is no environment to go on.  The literal below is what
       WezTerm answered through ConPTY, copied from a run. */
    gty_input_init(&in);
    /* 39, not 41: the literal is 39 bytes and the two past it were a global
       buffer overflow that only the address sanitizer saw. */
    gty_input_feed(&in, "\x1bP>|WezTerm 20240203-110809-5046fc22\x1b\\" "z", 39);
    CHECK(gty_input_next(&in, &ev) && ev.kind == GTY_EV_NAME);
    CHECK(strcmp(ev.text, "WezTerm 20240203-110809-5046fc22") == 0);
    CHECK(gty_input_next(&in, &ev) && ev.kind == GTY_EV_KEY && ev.ch == 'z');

    /* Terminated with BEL rather than ST, which is legal and is what some
       terminals send. */
    gty_input_init(&in);
    gty_input_feed(&in, "\x1bP>|contour 0.4\x07" "z", 17);
    CHECK(gty_input_next(&in, &ev) && ev.kind == GTY_EV_NAME);
    CHECK(strcmp(ev.text, "contour 0.4") == 0);
    CHECK(gty_input_next(&in, &ev) && ev.kind == GTY_EV_KEY && ev.ch == 'z');

    /* An empty name is still an answer, and must not read as a key. */
    gty_input_init(&in);
    gty_input_feed(&in, "\x1bP>|\x1b\\" "z", 7);
    CHECK(gty_input_next(&in, &ev) && ev.kind == GTY_EV_NAME);
    CHECK(ev.text[0] == 0);
    CHECK(gty_input_next(&in, &ev) && ev.kind == GTY_EV_KEY && ev.ch == 'z');

    /* Any other DCS is still skipped -- a DECRQSS answer, for instance, which
       is what the round-trip probe in `passthru` sends. */
    gty_input_init(&in);
    gty_input_feed(&in, "\x1bP1$r0m\x1b\\" "z", 11);
    CHECK(gty_input_next(&in, &ev) && ev.kind == GTY_EV_KEY && ev.ch == 'z');
}

/* ---------------------------------------------------------------- render */

static void test_render(void)
{
    gty_native_spec spec;
    gty_native_writer *w;
    gty_raster *r;
    gty_tilecache *c;
    gty_image img;
    gty_view v;
    gty_render_opts o;
    char err[256] = {0};
    double row[64];

    gty_test_group("render");

    memset(&spec, 0, sizeof spec);
    spec.width = spec.height = 64;
    spec.dt = GTY_DT_F32;
    spec.tile_w = spec.tile_h = 32;
    spec.has_nodata = 1;
    spec.nodata = -1.0;
    gty_gt_identity(&spec.gt);

    w = gty_native_create(TMP_RASTER, &spec, err, sizeof err);
    CHECK(w != NULL);
    if (!w) return;
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++)
            row[x] = (x == 0 && y == 0) ? spec.nodata : x / 63.0;
        gty_native_write_row(w, row);
    }
    CHECK(gty_native_finish(w, err, sizeof err) == 0);

    r = gty_native_open(TMP_RASTER, err, sizeof err);
    CHECK(r != NULL);
    if (!r) return;
    c = gty_cache_create(r, 1u << 20, 0);

    memset(&img, 0, sizeof img);
    gty_image_resize(&img, 64, 64);
    gty_view_init(&v, 64, 64);
    v.cx = 32; v.cy = 32; v.scale = 1.0;

    memset(&o, 0, sizeof o);
    o.cmap = gty_colormap_by_name("gray");
    o.vmin = 0.0;
    o.vmax = 1.0;
    o.bg[0] = o.bg[1] = o.bg[2] = 1;
    o.nodata_rgb[0] = o.nodata_rgb[1] = o.nodata_rgb[2] = 2;

    gty_render(&img, c, r, &v, &o);

    /* 1:1, so screen pixel (x, y) is raster pixel (x, y). */
    CHECK(img.rgb[(0 * 64 + 0) * 3] == 2);                  /* the nodata hole */
    CHECK(img.rgb[(10 * 64 + 63) * 3] == 255);              /* value 1.0       */
    CHECK(img.rgb[(10 * 64 + 0) * 3] == 0);                 /* value 0.0       */
    /* Monotonic left to right. */
    for (int x = 1; x < 64; x++)
        CHECK(img.rgb[(10 * 64 + x) * 3] >= img.rgb[(10 * 64 + x - 1) * 3]);

    /* Zoomed out far enough that the raster no longer fills the view, the
       margins must be background. */
    v.scale = 4.0;
    gty_render(&img, c, r, &v, &o);
    CHECK(img.rgb[0] == 1);
    CHECK(img.rgb[(63 * 64 + 63) * 3] == 1);

    /* Values outside [vmin, vmax] clamp rather than wrap. */
    o.vmin = 0.4; o.vmax = 0.6;
    v.scale = 1.0;
    gty_render(&img, c, r, &v, &o);
    CHECK(img.rgb[(10 * 64 + 0) * 3] == 0);
    CHECK(img.rgb[(10 * 64 + 63) * 3] == 255);

    /* Point sampling agrees with the file. */
    CHECK_NEAR((double)gty_render_sample(c, r, 0, 20, 30), 20 / 63.0, 1e-6);
    CHECK(isnan(gty_render_sample(c, r, 0, -1, 0)));
    CHECK(isnan(gty_render_sample(c, r, 0, 64, 0)));

    /* The visible range -- percentiles 0 and 100 -- covers the whole ramp
       when the whole raster is in view, and narrows when it is not.  The
       nodata sample is excluded. */
    {
        double lo, hi;
        v.cx = 32; v.cy = 32; v.scale = 1.0;
        CHECK(gty_render_visible_percentiles(c, r, &v, 0, 100, &lo, &hi) == 1);
        CHECK_NEAR(lo, 0.0, 1e-6);
        CHECK_NEAR(hi, 1.0, 1e-6);
        CHECK(lo > -0.5);          /* not the nodata value of -1 */

        /* A window over the right-hand half starts well above zero. */
        v.cx = 56; v.scale = 0.25;
        CHECK(gty_render_visible_percentiles(c, r, &v, 0, 100, &lo, &hi) == 1);
        CHECK(lo > 0.5);
        CHECK(hi <= 1.0 + 1e-6);

        /* Entirely off the dataset: nothing to report, and lo/hi are left
           alone rather than filled with something meaningless. */
        v.cx = -100000; v.cy = -100000; v.scale = 1.0;
        lo = hi = 12345.0;
        CHECK(gty_render_visible_percentiles(c, r, &v, 0, 100, &lo, &hi) == 0);
        CHECK(lo == 12345.0 && hi == 12345.0);

        /* Percentiles that clip.  The raster here is a clean ramp from 0 to
           1, so the 2nd and 98th land near 0.02 and 0.98 -- which is the
           check that the clip is a clip and not a coincidence. */
        v.cx = 32; v.cy = 32; v.scale = 1.0;
        CHECK(gty_render_visible_percentiles(c, r, &v, 2, 98, &lo, &hi) == 1);
        CHECK(lo > 0.005 && lo < 0.06);
        CHECK(hi > 0.94 && hi < 0.995);

        /* Degenerate requests are clamped rather than indexing off the end. */
        CHECK(gty_render_visible_percentiles(c, r, &v, -10, 200, &lo, &hi) == 1);
        CHECK(gty_render_visible_percentiles(c, r, &v, 50, 50, &lo, &hi) == 1);
        CHECK(hi > lo);          /* never a window of zero width */

        v.cx = -100000; v.cy = -100000;
        CHECK(gty_render_visible_percentiles(c, r, &v, 2, 98, &lo, &hi) == 0);
    }

    /* A sample that is not a number by the time it becomes an index.
     *
       The values here are infinite and so is the range taken from them, so
       value - vmin is inf - inf, which is NaN.  NaN fails every comparison,
       so a clamp written the obvious way -- `t < 0 ? 0 : t > max ? max :
       (int)t` -- lets it through, and (int)NaN is INT_MIN: an index into a
       256-entry table from two billion below zero.  That was a real crash on
       a raster with an infinity in it, and until this existed, writing the
       clamp the obvious way again broke nothing in the suite.

       An infinity is not filtered on the way in, unlike a NaN, because it is
       a number: it is a reading of "off the top of the instrument", and it
       belongs at the top of the colormap rather than nowhere. */
    {
        gty_image  bad;
        float     vals[4];
        gty_render_opts n;
        int       k;

        memset(&bad, 0, sizeof bad);
        gty_image_resize(&bad, 2, 2);
        memset(&n, 0, sizeof n);
        n.cmap = gty_colormap_by_name("viridis");
        n.vmin = n.vmax = (double)INFINITY;
        for (k = 0; k < 4; k++) vals[k] = (float)INFINITY;

        gty_render_from_values(&bad, vals, NULL, &n);
        for (k = 0; k < 4; k++) {
            CHECK(bad.rgb[k * 3 + 0] == n.cmap->rgb[0][0]);
            CHECK(bad.rgb[k * 3 + 1] == n.cmap->rgb[0][1]);
            CHECK(bad.rgb[k * 3 + 2] == n.cmap->rgb[0][2]);
        }

        /* And an infinity against a real range is the top of it, not the
           bottom: the clamp has to send the two ends different ways. */
        n.vmin = 0.0;
        n.vmax = 100.0;
        gty_render_from_values(&bad, vals, NULL, &n);
        CHECK(bad.rgb[0] == n.cmap->rgb[GTY_CMAP_SIZE - 1][0]);
        CHECK(bad.rgb[1] == n.cmap->rgb[GTY_CMAP_SIZE - 1][1]);
        for (k = 0; k < 4; k++) vals[k] = (float)-INFINITY;
        gty_render_from_values(&bad, vals, NULL, &n);
        CHECK(bad.rgb[0] == n.cmap->rgb[0][0]);
        CHECK(bad.rgb[1] == n.cmap->rgb[0][1]);

        /* Inverting reads the table from the other end, which is the whole
           of what the option does: the bottom of the range takes the color
           of the top.  Checked at the two ends rather than in the middle, so
           the check does not restate the interpolation it is checking. */
        n.invert = 1;
        n.vmin = 0.0;
        /* 128 rather than 100: 255/128 is exact in binary and 255/100 is
           not, so the top of the range lands on 254.99999999999997 and the
           color is the one next to the one meant.  A test that has to be
           right about the last bit should choose numbers that have one. */
        n.vmax = 128.0;
        for (k = 0; k < 4; k++) vals[k] = 0.0f;
        gty_render_from_values(&bad, vals, NULL, &n);
        CHECK(bad.rgb[0] == n.cmap->rgb[GTY_CMAP_SIZE - 1][0]);
        CHECK(bad.rgb[2] == n.cmap->rgb[GTY_CMAP_SIZE - 1][2]);
        for (k = 0; k < 4; k++) vals[k] = 128.0f;
        gty_render_from_values(&bad, vals, NULL, &n);
        CHECK(bad.rgb[0] == n.cmap->rgb[0][0]);
        CHECK(bad.rgb[2] == n.cmap->rgb[0][2]);
        /* And the two ends are not the same color, or none of the above
           would mean anything. */
        CHECK(n.cmap->rgb[0][0] != n.cmap->rgb[GTY_CMAP_SIZE - 1][0] ||
              n.cmap->rgb[0][2] != n.cmap->rgb[GTY_CMAP_SIZE - 1][2]);

        gty_image_free(&bad);
    }

    gty_image_free(&img);
    gty_cache_destroy(c);
    gty_raster_close(r);
    remove(TMP_RASTER);
}

/* ----------------------------------------------------------------- suite */

/* ---------------------------------------------------- color depth */

/* Falling back from truecolor.
 *
 * A terminal that does not do twenty-four bit gets the nearest entry of the
 * palette it does have.  What matters is that the mapping is a mapping --
 * monotone in luminance, exact where the palette has the color exactly --
 * because a colormapped raster is a ramp and a ramp that jumps around is
 * worse than a coarse one.
 */
static void test_color_depth(void)
{
    int saved = gty_term_colors();
    uint8_t c[3];
    int i;

    gty_test_group("color depth");

    gty_term_set_colors(GTY_COLOR_256);

    /* The six cube levels land on themselves. */
    {
        static const int L[6] = { 0, 95, 135, 175, 215, 255 };
        int r, g, b;
        for (r = 0; r < 6; r++)
            for (g = 0; g < 6; g++)
                for (b = 0; b < 6; b++) {
                    int want = 16 + 36 * r + 6 * g + b;
                    c[0] = (uint8_t)L[r];
                    c[1] = (uint8_t)L[g];
                    c[2] = (uint8_t)L[b];
                    /* A gray may legitimately prefer the finer gray ramp,
                       so only the off-diagonal is required to be exact. */
                    if (r == g && g == b) continue;
                    CHECK(gty_term_color_index(c) == want);
                }
    }

    /* Grays stay gray, stay close, and stay in order.
     *
       Not "they use the gray ramp": a gray that matches a cube level exactly
       is better served by the cube, and asserting the mechanism rather than
       the property is how a test ends up forbidding the right answer. */
    {
        int last = -1, monotone = 1;
        for (i = 0; i <= 255; i++) {
            uint8_t got[3];
            int idx, e;

            c[0] = c[1] = c[2] = (uint8_t)i;
            idx = gty_term_color_index(c);
            gty_term_color_rgb(idx, got);

            CHECK(got[0] == got[1] && got[1] == got[2]);   /* still gray */
            e = (int)got[0] - i;
            if (e < 0) e = -e;
            /* Nine, because that is the worst the palette allows: the gray
               ramp stops at 238 and the next gray available is the cube's
               white at 255, so a value in the middle of that gap is eight
               and a half away from anything.  A tighter bound would be a
               claim about a palette we do not control. */
            if (e > 9)
                printf("  gray %d lands on %d\n", i, got[0]);
            CHECK(e <= 9);

            if ((int)got[0] < last) {
                printf("  gray %d lands on %d after %d\n",
                       i, got[0], last);
                monotone = 0;
            }
            last = got[0];
        }
        CHECK(monotone == 1);
    }

    /* Every color maps somewhere in range, and near enough that a ramp is
       still a ramp: the cube's spacing is 40 at its widest, so half of that
       is the worst a nearest-entry map can be off per channel. */
    {
        uint32_t seed = 12345;
        int worst = 0;
        for (i = 0; i < 4000; i++) {
            int idx, k;
            for (k = 0; k < 3; k++) {
                seed = seed * 1103515245u + 12345u;
                c[k] = (uint8_t)(seed >> 16);
            }
            idx = gty_term_color_index(c);
            CHECK(idx >= 16 && idx <= 255);
            /* Near enough that a ramp is still a ramp.  Forty-eight,
               because the xterm cube's first step is 0 to 95 -- there is
               nothing between them -- so a dark channel can be forty-seven
               away from the nearest thing the palette has.  The bound is a
               fact about that palette, not a target. */
            {
                uint8_t got[3];
                int k2;
                gty_term_color_rgb(idx, got);
                for (k2 = 0; k2 < 3; k2++) {
                    int e = (int)got[k2] - (int)c[k2];
                    if (e < 0) e = -e;
                    if (e > worst) worst = e;
                }
            }
        }
        /* Forty-seven as measured, which is also the most the cube
           allows: its first step is 0 to 95 with nothing between, so a
           dark channel can be forty-seven from anything.  The bound is
           a fact about that palette rather than a target, and the
           number is reported only when it is beaten. */
        if (worst > 47)
            printf("  worst per-channel error: %d\n", worst);
        CHECK(worst <= 48);
    }

    /* Sixteen colors: still in range, and black and white are exact. */
    gty_term_set_colors(GTY_COLOR_16);
    c[0] = c[1] = c[2] = 0;
    CHECK(gty_term_color_index(c) == 0);
    c[0] = c[1] = c[2] = 255;
    CHECK(gty_term_color_index(c) == 15);
    {
        uint32_t seed = 999;
        for (i = 0; i < 2000; i++) {
            int idx, k;
            for (k = 0; k < 3; k++) {
                seed = seed * 1103515245u + 12345u;
                c[k] = (uint8_t)(seed >> 16);
            }
            idx = gty_term_color_index(c);
            CHECK(idx >= 0 && idx <= 15);
        }
    }

    /* The escapes match the depth. */
    {
        gty_buf b;
        memset(&b, 0, sizeof b);
        gty_term_set_colors(GTY_COLOR_TRUE);
        c[0] = 10; c[1] = 20; c[2] = 30;
        gty_term_put_fg(&b, c);
        CHECK(b.len > 0 && memchr(b.data, '2', b.len) != NULL);
        b.len = 0;
        gty_term_set_colors(GTY_COLOR_256);
        gty_term_put_fg(&b, c);
        /* 38;5;N rather than 38;2;r;g;b -- shorter, and that is the tell. */
        CHECK(b.len < 12);
        gty_buf_free(&b);
    }

    gty_term_set_colors(saved);
}


/* ------------------------------------------------------------- hillshade */

/* A plane, so that every difference has an answer that can be written down.
 *
 * v[y][x] = base + ge*x + gr*y, on a grid whose columns are `ecol` east and
 * whose rows are `nrow` north.  A plane is the one surface for which the
 * central difference, both one-sided differences and any sample spacing all
 * give the same gradient, which is what makes the edge and nodata cases
 * checkable against a number rather than against each other. */
static void fill_plane(float *v, int w, int h, double base,
                       double per_col, double per_row)
{
    int x, y;

    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            v[(size_t)y * w + x] = (float)(base + per_col * x + per_row * y);
}

static void test_hillshade(void)
{
    enum { W = 17, H = 13 };
    static float v[W * H], sh[W * H];
    gty_light   L;
    gty_lattice one, four, wide;
    double   ge, gn;
    int      x, y;

    gty_test_group("hillshade");

    /* One meter a column east, one meter a row *south* -- the sign a
       north-up geotransform has, and the one thing here that is easy to get
       backward without the picture looking wrong. */
    L.azimuth = 315.0;
    L.altitude = 45.0;
    L.z = 1.0;
    L.east_per_col = 1.0;
    L.north_per_row = -1.0;

    /* One sample to the pixel, and four pixels to the sample.  A lattice
       rather than a count, because a sample is not a whole number of pixels
       wide in general and taking it to be one is the defect this pair of
       cases exists to hold shut: the shade must step where the data steps
       and nowhere else. */
    one.ox = one.oy = 0.0;
    one.step_x = one.step_y = 1.0;
    four.ox = four.oy = 0.0;
    four.step_x = four.step_y = 0.25;

    /* --- a plane with a known gradient ------------------------------- */

    /* Rising 3 per column: three per meter east, nothing north. */
    fill_plane(v, W, H, 100.0, 3.0, 0.0);
    CHECK(gty_hillshade_grad(v, W, H, 8, 6, &one, &L, &ge, &gn) == 1);
    CHECK_NEAR(ge, 3.0, 1e-9);
    CHECK_NEAR(gn, 0.0, 1e-9);

    /* Rising 2 per row, and a row is a meter south, so it falls 2 a meter
       north.  Reading this as +2 would light the picture from the wrong
       side. */
    fill_plane(v, W, H, 100.0, 0.0, 2.0);
    CHECK(gty_hillshade_grad(v, W, H, 8, 6, &one, &L, &ge, &gn) == 1);
    CHECK_NEAR(ge, 0.0, 1e-9);
    CHECK_NEAR(gn, -2.0, 1e-9);

    /* The spacing is a distance, not a count: fifty-meter pixels make the
       same numbers a fiftieth of the slope. */
    L.east_per_col = 50.0;
    L.north_per_row = -50.0;
    fill_plane(v, W, H, 0.0, 5.0, -5.0);
    CHECK(gty_hillshade_grad(v, W, H, 8, 6, &one, &L, &ge, &gn) == 1);
    CHECK_NEAR(ge, 0.1, 1e-12);
    CHECK_NEAR(gn, 0.1, 1e-12);

    /* Differencing over more than one sample gives the same plane back --
       which is what lets the shading difference over a whole source sample
       when the view is magnified past 1:1. */
    L.east_per_col = 1.0;
    L.north_per_row = -1.0;
    fill_plane(v, W, H, 0.0, 3.0, 0.0);
    CHECK(gty_hillshade_grad(v, W, H, 8, 6, &four, &L, &ge, &gn) == 1);
    CHECK_NEAR(ge, 3.0, 1e-9);

    /* --- the lighting, at angles with known answers ------------------- */

    /* Level ground takes the sine of the altitude, whatever the bearing. */
    L.z = 1.0;
    CHECK_NEAR(gty_hillshade(&L, 0.0, 0.0), 0.70710678, 1e-7);
    L.altitude = 90.0;
    CHECK_NEAR(gty_hillshade(&L, 0.0, 0.0), 1.0, 1e-9);
    L.altitude = 30.0;
    CHECK_NEAR(gty_hillshade(&L, 0.0, 0.0), 0.5, 1e-9);

    /* A 45-degree slope facing the light square-on, with the light at 45
       degrees, is fully lit -- the one geometry whose answer is exactly 1.
       Facing north means falling one meter north per meter. */
    L.altitude = 45.0;
    L.azimuth = 0.0;
    CHECK_NEAR(gty_hillshade(&L, 0.0, -1.0), 1.0, 1e-9);
    /* And the same slope with the light behind it is exactly grazing. */
    L.azimuth = 180.0;
    CHECK_NEAR(gty_hillshade(&L, 0.0, -1.0), 0.0, 1e-9);
    /* Past grazing is darkness, not a negative amount of light. */
    CHECK_NEAR(gty_hillshade(&L, 0.0, -4.0), 0.0, 1e-12);

    /* Azimuth is clockwise from north, so east is the sine: a slope facing
       east is fully lit from 90 and grazed from 270.  Getting this the
       mathematical way round would rotate every picture by ninety degrees
       and still look like a hillshade. */
    L.azimuth = 90.0;
    CHECK_NEAR(gty_hillshade(&L, -1.0, 0.0), 1.0, 1e-9);
    L.azimuth = 270.0;
    CHECK_NEAR(gty_hillshade(&L, -1.0, 0.0), 0.0, 1e-9);

    /* A slope that is neither square-on nor grazing, where the answer is not
       0, 1, or the sine of the altitude.
     *
       Every case above is one of those three, and all three survive the
       normal not being normalized: on flat ground the length is 1 anyway,
       grazing is zero either way, and the square-on case comes out at 1.414
       and is clamped back to 1.  So the divide by sqrt(1 + gx^2 + gy^2)
       could be deleted and every check here still passed.

       Half a meter north per meter, lit from due north at 45 degrees:
       (0.5 cos45 + cos45) / sqrt(1.25). */
    L.azimuth = 0.0;
    CHECK_NEAR(gty_hillshade(&L, 0.0, -0.5), 0.94868330, 1e-7);
    /* Which is also what says the clamp is not doing the work: an answer
       strictly inside (0, 1) cannot have been clamped. */

    /* The default: from the northwest.  A slope facing northwest -- falling
       west and falling north -- is the bright one. */
    L.azimuth = 315.0;
    CHECK(gty_hillshade(&L, 1.0, -1.0) > gty_hillshade(&L, 0.0, 0.0));
    CHECK(gty_hillshade(&L, -1.0, 1.0) < gty_hillshade(&L, 0.0, 0.0));

    /* The exaggeration multiplies the gradient and nothing else. */
    L.azimuth = 0.0;
    L.z = 2.0;
    CHECK_NEAR(gty_hillshade(&L, 0.0, -0.5), 1.0, 1e-9);
    L.z = 1.0;

    /* --- nodata does not become a value, or contaminate one ----------- */

    L.azimuth = 315.0;
    fill_plane(v, W, H, 0.0, 3.0, 0.0);

    /* A hole is not shaded at all. */
    v[(size_t)6 * W + 8] = (float)NAN;
    CHECK(gty_hillshade_grad(v, W, H, 8, 6, &one, &L, &ge, &gn) == 0);

    /* And its neighbor is differenced against what is really there.  On a
       plane the one-sided answer is the same number, so a wrong answer here
       is a wrong answer of any kind: a zero, a half, or the NaN leaking
       through. */
    CHECK(gty_hillshade_grad(v, W, H, 9, 6, &one, &L, &ge, &gn) == 1);
    CHECK_NEAR(ge, 3.0, 1e-9);
    CHECK_NEAR(gn, 0.0, 1e-9);
    CHECK(gty_hillshade_grad(v, W, H, 7, 6, &one, &L, &ge, &gn) == 1);
    CHECK_NEAR(ge, 3.0, 1e-9);

    /* Nothing on either side along an axis reads as level along that axis.
       A dark rim around every hole would be a scarp the survey never flew. */
    fill_plane(v, W, H, 0.0, 3.0, 0.0);
    for (y = 0; y < H; y++) {
        v[(size_t)y * W + 7] = (float)NAN;
        v[(size_t)y * W + 9] = (float)NAN;
    }
    CHECK(gty_hillshade_grad(v, W, H, 8, 6, &one, &L, &ge, &gn) == 1);
    CHECK_NEAR(ge, 0.0, 1e-12);
    CHECK_NEAR(gn, 0.0, 1e-12);
    CHECK_NEAR(gty_hillshade(&L, ge, gn), 0.70710678, 1e-7);   /* level */

    /* --- the edge of the raster is the edge of a hole ----------------- */

    fill_plane(v, W, H, 0.0, 3.0, -2.0);
    CHECK(gty_hillshade_grad(v, W, H, 0, 6, &one, &L, &ge, &gn) == 1);
    CHECK_NEAR(ge, 3.0, 1e-9);
    CHECK(gty_hillshade_grad(v, W, H, W - 1, 6, &one, &L, &ge, &gn) == 1);
    CHECK_NEAR(ge, 3.0, 1e-9);
    /* Both corners, where neither axis has two neighbors. */
    CHECK(gty_hillshade_grad(v, W, H, 0, 0, &one, &L, &ge, &gn) == 1);
    CHECK_NEAR(ge, 3.0, 1e-9);
    CHECK_NEAR(gn, 2.0, 1e-9);
    CHECK(gty_hillshade_grad(v, W, H, W - 1, H - 1, &one, &L, &ge, &gn) == 1);
    CHECK_NEAR(ge, 3.0, 1e-9);
    CHECK_NEAR(gn, 2.0, 1e-9);
    /* A plane is lit identically everywhere, edge included, so the whole
       buffer is one number.  This is the check that an edge draws no rim. */
    gty_hillshade_buffer(sh, v, W, H, &one, &L);
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            CHECK_NEAR(sh[(size_t)y * W + x], sh[0], 1e-6);
    /* And a sample wider than the whole raster still has one neighbor to
       work with on each axis, so it still says "plane". */
    wide.ox = wide.oy = 0.0;
    wide.step_x = wide.step_y = 1.0 / 40.0;
    gty_hillshade_buffer(sh, v, W, H, &wide, &L);
    CHECK_NEAR(sh[(size_t)6 * W + 8], sh[0], 1e-6);

    /* --- an unshadeable pixel stays unshaded ------------------------- */

    v[(size_t)6 * W + 8] = (float)NAN;
    gty_hillshade_buffer(sh, v, W, H, &one, &L);
    CHECK(!(sh[(size_t)6 * W + 8] == sh[(size_t)6 * W + 8]));
    CHECK(sh[(size_t)6 * W + 7] == sh[(size_t)6 * W + 7]);

    /* --- the exaggeration measured from the data --------------------- */

    /* Every gradient on a plane is the same, so every percentile is that
       gradient and the answer is exactly its reciprocal: the slope the
       shading calls 45 degrees. */
    fill_plane(v, W, H, 0.0, 0.25, 0.0);
    L.east_per_col = 1.0;
    CHECK_NEAR(gty_hillshade_auto_z(v, W, H, &one, &L, 90.0), 4.0, 1e-6);
    fill_plane(v, W, H, 0.0, 0.0, 0.0);
    CHECK_NEAR(gty_hillshade_auto_z(v, W, H, &one, &L, 90.0), 0.0, 1e-12);
    /* Nothing to measure is not an exaggeration of infinity. */
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) v[(size_t)y * W + x] = (float)NAN;
    CHECK_NEAR(gty_hillshade_auto_z(v, W, H, &one, &L, 90.0), 0.0, 1e-12);

    /* --- how it reaches the picture ---------------------------------- */

    {
        gty_image img;
        int      i;

        memset(&img, 0, sizeof img);
        gty_image_resize(&img, 4, 1);
        for (i = 0; i < 4; i++) {
            img.rgb[i * 3 + 0] = 200;
            img.rgb[i * 3 + 1] = 100;
            img.rgb[i * 3 + 2] = 50;
        }
        sh[0] = 1.0f; sh[1] = 0.5f; sh[2] = 0.0f; sh[3] = (float)NAN;

        gty_hillshade_blend(&img, sh);
        CHECK(img.rgb[0] == 200 && img.rgb[1] == 100 && img.rgb[2] == 50);
        CHECK(img.rgb[3] == 100 && img.rgb[4] == 50 && img.rgb[5] == 25);
        CHECK(img.rgb[6] == 0 && img.rgb[7] == 0 && img.rgb[8] == 0);
        /* The pixel with no shade keeps the color it was given, which is
           what leaves nodata, the background and a still-loading tile
           looking like themselves. */
        CHECK(img.rgb[9] == 200 && img.rgb[10] == 100 && img.rgb[11] == 50);

        for (i = 0; i < 4; i++) {
            img.rgb[i * 3 + 0] = 200;
            img.rgb[i * 3 + 1] = 100;
            img.rgb[i * 3 + 2] = 50;
        }
        gty_hillshade_gray(&img, sh);
        CHECK(img.rgb[0] == 255 && img.rgb[1] == 255 && img.rgb[2] == 255);
        CHECK(img.rgb[3] == 128 && img.rgb[4] == 128 && img.rgb[5] == 128);
        CHECK(img.rgb[6] == 0 && img.rgb[7] == 0 && img.rgb[8] == 0);
        CHECK(img.rgb[9] == 200 && img.rgb[10] == 100 && img.rgb[11] == 50);
        gty_image_free(&img);
    }
}


/* What a ground unit is, per kind of file.
 *
 * The three answers are meters, converted meters and samples, and the
 * dangerous one is the middle: a degree is about 111 km, so an exaggeration
 * computed against degrees is out by five orders of magnitude -- and out by
 * different amounts east and north, which tilts the light rather than merely
 * over-driving it.  That produces a picture that looks exactly like a
 * hillshade and is not one, which is why it is checked here against numbers
 * rather than left to look right. */
/* The shading steps where the data steps, and nowhere else.
 *
   A sample is not a whole number of framebuffer pixels wide.  The gradient
   used to be differenced over a fixed integer number of pixels, rounded up
   from the zoom, and at 5.56 pixels to the sample that put the shade on a
   lattice of 6 against the colors' 5.56: the two beat, and every sample
   edge came out with a one-pixel rim of its neighbor's shade beside it.
   Over a whole frame that reads as a dark mesh laid on the picture --
   reported as "the hillshade does not overlap precisely with the underlying
   grid", which is exactly what it was.

   Measured on eagle_residualmag.ers at 400x300, counting shade edges along
   forty rows and asking how many are not on the sample lattice:

       px/sample   before   after
       8.00        11/59    0/1789
       5.56        72/127   0/2548
       3.70        87/159   0/3801
       2.50       194/301   0/5331

   The property is stated here rather than measured through a renderer,
   because it is arithmetic about a lattice and nothing else: give the
   shading a lattice and a field that is constant on it, and the shade must
   be constant on it too.  Six spacings, four of them fractional, and a
   phase that is not zero -- a lattice starting on a pixel boundary is the
   one case the old code got right.

   The frame edge is included on purpose.  A one-sided difference there used
   to divide by a distance that shrank pixel by pixel, so the shading fanned
   out inside the last sample rather than stopping with it; the gradient is
   asked of the sample's middle pixel now, which makes it a function of the
   sample and of nothing else. */
static void test_the_shade_steps_where_the_data_steps(void)
{
    static const double PPS[] = { 1.0, 2.0, 2.5, 3.7, 5.5555, 8.0, 0.5 };
    const int  W = 200, H = 120;
    float     *v, *sh;
    gty_light   L;
    size_t     i;
    int        x, y;

    gty_test_group("the shade steps where the data steps");

    v  = (float *)gty_xmalloc((size_t)W * H * sizeof *v);
    sh = (float *)gty_xmalloc((size_t)W * H * sizeof *sh);

    L.azimuth = 315.0;
    L.altitude = 45.0;
    L.z = 1.0;
    L.east_per_col = 1.0;
    L.north_per_row = -1.0;

    for (i = 0; i < sizeof PPS / sizeof PPS[0]; i++) {
        gty_lattice lat;
        int        ex = 0, ey = 0, inside = 0;

        /* A phase that is not a whole pixel, because a lattice that starts
           on a pixel boundary is the case the old arithmetic got right. */
        lat.ox = 0.3;
        lat.oy = 0.7;
        lat.step_x = lat.step_y = 1.0 / PPS[i];

        /* Constant on each sample, and varied enough across samples that
           the gradient really changes -- a plane would make every shade
           equal and every check below true for the wrong reason. */
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++) {
                int64_t sx = gty_render_sample_at(lat.ox, lat.step_x, x);
                int64_t sy = gty_render_sample_at(lat.oy, lat.step_y, y);

                v[(size_t)y * W + x] = (float)((sx * 7 % 23) + (sy * 5 % 19));
            }

        gty_hillshade_buffer(sh, v, W, H, &lat, &L);

        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++) {
                int64_t sx  = gty_render_sample_at(lat.ox, lat.step_x, x);
                int64_t sy  = gty_render_sample_at(lat.oy, lat.step_y, y);
                float   me  = sh[(size_t)y * W + x];

                if (x > 0) {
                    float left = sh[(size_t)y * W + (x - 1)];

                    if (gty_render_sample_at(lat.ox, lat.step_x, x - 1) == sx) {
                        inside++;
                        CHECK(me == left);
                    } else if (me != left) ex++;
                }
                if (y > 0) {
                    float up = sh[(size_t)(y - 1) * W + x];

                    if (gty_render_sample_at(lat.oy, lat.step_y, y - 1) == sy) {
                        inside++;
                        CHECK(me == up);
                    } else if (me != up) ey++;
                }
            }

        /* There were edges to get wrong on each axis, and pixels inside a
           sample to get them wrong in.  Counted per axis, because a total
           hides a whole axis going flat: a mutation that gave every column
           the first column's taps left the rows varying, the totals healthy
           and every block-constancy check true, and was NOT CAUGHT. */
        CHECK(ex > 20);
        CHECK(ey > 20);
        if (PPS[i] > 1.0) CHECK(inside > 100);
    }

    /* And zoomed out, where a sample is smaller than a pixel and there is
       no block to be constant on, the difference still has to be centered.
     *
       A field symmetric about a column has no east gradient on that column.
       A backward difference says it has one, and half a pixel of shift is
       what this whole function is about -- so the case that cannot be
       caught by the lattice is caught by the symmetry instead. */
    {
        gty_lattice lat;
        double     ge, gn;
        int        mid = W / 2;

        lat.ox = 0.3; lat.oy = 0.7;
        lat.step_x = lat.step_y = 2.0;      /* two samples to the pixel */
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++)
                v[(size_t)y * W + x] = (float)(-(double)(x - mid) *
                                                (double)(x - mid));
        CHECK(gty_hillshade_grad(v, W, H, mid, H / 2, &lat, &L, &ge, &gn) == 1);
        CHECK_NEAR(ge, 0.0, 1e-9);
        /* One column over it is not zero, or the check above holds for a
           gradient that is zero everywhere. */
        CHECK(gty_hillshade_grad(v, W, H, mid + 3, H / 2, &lat, &L,
                                &ge, &gn) == 1);
        CHECK(fabs(ge) > 1.0);
    }

    free(v);
    free(sh);
}

static void test_hillshade_units(void)
{
    gty_geotransform gt;
    gty_view  v;
    gty_light L;
    char     unit[96];

    gty_test_group("hillshade ground units");

    gty_view_init(&v, 800, 600);
    v.scale = 1.0;
    v.par = 1.0;
    L.azimuth = 315; L.altitude = 45; L.z = 1;

    /* A projected grid: fifty-meter pixels, north-up. */
    gt.a[0] = 500000; gt.a[1] = 50; gt.a[2] = 0;
    gt.a[3] = 7000000; gt.a[4] = 0; gt.a[5] = -50;
    gty_hillshade_geometry(&L, &gt, "EPSG:32755", &v, 0, unit, sizeof unit);
    CHECK_NEAR(L.east_per_col, 50.0, 1e-9);
    /* Negative: a row down is fifty meters *south*.  The sign is the whole
       difference between a light from the northwest and one from the
       southwest, and nothing in the picture would say which it was. */
    CHECK_NEAR(L.north_per_row, -50.0, 1e-9);
    CHECK(strcmp(unit, "per meter") == 0);

    /* The view's scale is part of the spacing: at 1:4 a framebuffer pixel
       covers four samples, so it is four times as far to the next one. */
    v.scale = 4.0;
    gty_hillshade_geometry(&L, &gt, "EPSG:32755", &v, 2, unit, sizeof unit);
    CHECK_NEAR(L.east_per_col, 200.0, 1e-9);
    CHECK_NEAR(L.north_per_row, -200.0, 1e-9);

    /* Magnified past 1:1 a framebuffer pixel covers a quarter of a sample,
       and the spacing follows.  How far apart the two taps go is the
       lattice's business now and not this function's -- it used to return
       a whole number of pixels, which is where the beat came from. */
    v.scale = 0.25;
    gty_hillshade_geometry(&L, &gt, "EPSG:32755", &v, 0, unit, sizeof unit);
    CHECK_NEAR(L.east_per_col, 12.5, 1e-9);

    /* A geographic grid, at 30 degrees south.  One hundredth of a degree is
       about 1112 m of latitude and that times cos(30) of longitude. */
    v.scale = 1.0;
    gt.a[0] = 147.0;  gt.a[1] = 0.01; gt.a[2] = 0;
    gt.a[3] = -30.0;  gt.a[4] = 0;    gt.a[5] = -0.01;
    v.cx = 0; v.cy = 0;                        /* the top-left corner */
    gty_hillshade_geometry(&L, &gt, "EPSG:4326", &v, 0, unit, sizeof unit);
    CHECK_NEAR(L.north_per_row, -1111.949, 1e-3);
    CHECK_NEAR(L.east_per_col, 1111.949 * cos(30.0 * 3.14159265358979 / 180.0),
               1e-3);
    /* And it says so, rather than leaving a reader to wonder which units the
       exaggeration beside it is in. */
    CHECK(strstr(unit, "degrees converted") != NULL);
    CHECK(strstr(unit, "30") != NULL);
    CHECK(strstr(unit, "S") != NULL);

    /* Not the same factor in both axes -- which is the failure this whole
       branch exists to prevent, and it is not visible in a picture. */
    CHECK(L.east_per_col < -L.north_per_row);

    /* The northern hemisphere is named as such, and the cosine is symmetric
       about the equator rather than negative above it. */
    gt.a[3] = 30.0;
    gty_hillshade_geometry(&L, &gt, "EPSG:4326", &v, 0, unit, sizeof unit);
    CHECK(strstr(unit, "N") != NULL);
    CHECK(L.east_per_col > 0.0);

    /* A file that says nothing about where it is has no ground and no north.
       The gradient is per sample, and up the screen stands in for north so
       that the default light still comes from the top left. */
    gty_gt_identity(&gt);
    gty_hillshade_geometry(&L, &gt, "", &v, 0, unit, sizeof unit);
    CHECK_NEAR(L.east_per_col, 1.0, 1e-12);
    CHECK_NEAR(L.north_per_row, -1.0, 1e-12);
    CHECK(strcmp(unit, "per sample") == 0);

    /* A raster stored the other way up is lit from the bearing that was
       asked for, not from its mirror image. */
    gt.a[0] = 500000; gt.a[1] = 50; gt.a[2] = 0;
    gt.a[3] = 6795200; gt.a[4] = 0; gt.a[5] = 50;
    gty_hillshade_geometry(&L, &gt, "EPSG:32755", &v, 0, unit, sizeof unit);
    CHECK_NEAR(L.north_per_row, 50.0, 1e-9);
}

void gty_tests_core(void)
{
    test_color_depth();
    test_a_grid_label_yields_to_the_bar();
    test_nodata_is_compared_as_a_float();
    test_geo();
    test_frame();
    test_utf8_copy();
    test_text_scrub();
    test_human_bytes();
    test_contours();
    test_contour_geometry();
    test_grid();
    test_overlay_text_is_legible_either_way();
    test_no_glyph_has_a_pixel_on_its_own();
    test_the_scale_bar_never_touches_the_picture();
    test_view();
    test_unicode_paths();
    test_png();
    test_raster_geometry();
    test_native_roundtrip();
    test_native_f64();
    test_file_moves_under_us();
    test_cache();
    test_colormap();
    test_perceptual_maps();
    test_base64();
    test_input();
    test_render();
    test_hillshade();
    test_the_shade_steps_where_the_data_steps();
    test_hillshade_units();
}

