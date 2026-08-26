/* gfx_text.c -- drawing with coloured character cells.
 *
 * On Windows this is not the fallback it looks like.  A console program's
 * output reaches the terminal through ConPTY, which forwards neither the APC
 * that Kitty graphics needs nor, on older builds, the DCS that Sixel needs, so
 * text output is frequently the only thing that arrives.  It is worth doing
 * properly.
 *
 * A cell can show two colours: the glyph's foreground and its background.  The
 * trick is to pick a glyph that partitions the cell into the shape the data
 * wants, and there are two useful grids:
 *
 *   half      U+2580, one cell is 1x2 pixels, each its own colour, exact
 *   quadrant  U+2596.., one cell is 2x2 pixels sharing two colours
 *   sextant   U+1FB00.., one cell is 2x3 pixels sharing two colours
 *
 * The finer grids give two and three times as many pixels for the same grid of
 * cells, at the cost of quantising each group to two colours.  For smooth data
 * -- a colormapped raster is about as smooth as data gets -- that trade is
 * well worth taking.  No grid is square, so each reports a pixel aspect that
 * the view corrects for.
 *
 * Which of the three a terminal can actually draw is not something a terminal
 * can be asked, and the answer differs across the two this project targets.
 * Photographed rather than assumed: WezTerm draws all three; Windows Terminal
 * draws the halves and the quadrants and shows a replacement character for
 * every sextant, so a sextant frame there is a grid of tofu with the right
 * colours behind it.  That is why quadrants exist -- they are twice the detail
 * of half-blocks at, as far as any evidence here goes, none of the risk, both
 * being Block Elements from Unicode 1.0 that predate the idea of asking.
 */

#include "terminal/gfx.h"

#include <string.h>

#include "terminal/term.h"

#define UPPER_HALF "\xe2\x96\x80"   /* U+2580 */

typedef struct {
    sc_gfx base;
    int    sub_w, sub_h;        /* pixels per cell */
    char   glyph[64][5];        /* one per bit pattern, NUL-terminated UTF-8 */
} text_gfx;

/* --------------------------------------------------------------- glyphs */

static void utf8_put(char *dst, unsigned cp)
{
    if (cp < 0x80) {
        dst[0] = (char)cp;
        dst[1] = 0;
    } else if (cp < 0x800) {
        dst[0] = (char)(0xc0 | (cp >> 6));
        dst[1] = (char)(0x80 | (cp & 0x3f));
        dst[2] = 0;
    } else if (cp < 0x10000) {
        dst[0] = (char)(0xe0 | (cp >> 12));
        dst[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
        dst[2] = (char)(0x80 | (cp & 0x3f));
        dst[3] = 0;
    } else {
        dst[0] = (char)(0xf0 | (cp >> 18));
        dst[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
        dst[2] = (char)(0x80 | ((cp >> 6) & 0x3f));
        dst[3] = (char)(0x80 | (cp & 0x3f));
        dst[4] = 0;
    }
}

/* Bit k of the pattern is the k'th subpixel in reading order:
 *
 *      bit0 bit1
 *      bit2 bit3
 *      bit4 bit5
 *
 * which is exactly Unicode's sextant numbering.  U+1FB00..U+1FB3B is a run of
 * sixty characters, and there are sixty-four patterns, so four are missing:
 * the four that already had characters before this block existed.  They are
 * empty, full, and the two *vertical* halves -- left column and right column.
 * Not the horizontal halves: U+2580 covers the top half of a cell and three
 * rows of subpixels cannot express a half, only thirds.  Skipping the top and
 * bottom thirds instead, as though they were U+2580 and U+2584, is the obvious
 * mistake and it shifts every codepoint above it, so nearly every cell draws
 * the wrong shape. */
#define SX_LEFT_HALF  21        /* 0b010101: bits 0,2,4 -- the left column  */
#define SX_RIGHT_HALF 42        /* 0b101010: bits 1,3,5 -- the right column */

/* The quadrants use the same reading-order bitmask, two subpixels to a row:
 *
 *      bit0 bit1
 *      bit2 bit3
 *
 * Unicode did not lay these out as a run.  They arrived in Block Elements in
 * 1.0, twenty years before anyone thought of a mosaic block, and the four
 * shapes that already had characters -- the two horizontal halves, the two
 * vertical ones -- were not repeated, nor were the empty and full cells.  So
 * this is a table and not arithmetic, and the six irregular entries are
 * exactly the six that were already spoken for. */
static void build_quadrants(char glyph[64][5])
{
    static const unsigned cp[16] = {
        0x0020,   /* ....  space              */
        0x2598,   /* #...  upper left         */
        0x259d,   /* .#..  upper right        */
        0x2580,   /* ##..  upper half         */
        0x2596,   /* ..#.  lower left         */
        0x258c,   /* #.#.  left half          */
        0x259e,   /* .##.  the rising pair    */
        0x259b,   /* ###.                     */
        0x2597,   /* ...#  lower right        */
        0x259a,   /* #..#  the falling pair   */
        0x2590,   /* .#.#  right half         */
        0x259c,   /* ##.#                     */
        0x2584,   /* ..##  lower half         */
        0x2599,   /* #.##                     */
        0x259f,   /* .###                     */
        0x2588,   /* ####  full block         */
    };

    for (int v = 0; v < 16; v++) utf8_put(glyph[v], cp[v]);
}

static void build_sextants(char glyph[64][5])
{
    unsigned cp = 0x1FB00;

    for (int v = 0; v < 64; v++) {
        unsigned c;
        if      (v == 0)             c = 0x20;      /* space            */
        else if (v == SX_LEFT_HALF)  c = 0x258c;    /* left half block  */
        else if (v == SX_RIGHT_HALF) c = 0x2590;    /* right half block */
        else if (v == 63)            c = 0x2588;    /* full block       */
        else                         c = cp++;
        utf8_put(glyph[v], c);
    }
}

/* ------------------------------------------------------------- geometry */

static void text_viewport(sc_gfx *g, int cols, int rows, int *w, int *h)
{
    text_gfx *t = (text_gfx *)g;
    *w = cols * t->sub_w;
    *h = rows * t->sub_h;
}

/* ------------------------------------------------------------- painting */

/* Emits an SGR only when the colour actually changed.  A frame is mostly runs
   of one colour, so this is the difference between 12 MB and 150 KB.
 *
 * "Changed" has to mean changed *in the escape that will be written*, not in
 * the RGB it came from.  Below twenty-four bits the colour is quantised to a
 * palette index, and neighbouring cells that differ slightly in RGB collapse
 * onto the same index -- so comparing RGB emits an SGR that sets the colour it
 * already is.  Measured on a 158x43 grid: at sixteen colours a frame was
 * 43.2 KB, barely under the 46.9 it took at 256, when sixteen colours cannot
 * express more than a fraction of the changes.  Comparing the index instead is
 * what makes a low-colour terminal cheap, which is the terminal at the far end
 * of an ssh session or inside a tmux without RGB. */
typedef struct { int key; } rgbv;

/* What the stream will actually carry for this colour: the packed RGB when
   the terminal takes twenty-four bits, the palette index otherwise. */
static int colour_key(const uint8_t *c)
{
    if (sc_term_colors() == SC_COLOR_TRUE)
        return ((int)c[0] << 16) | ((int)c[1] << 8) | (int)c[2];
    return 0x1000000 | sc_term_color_index(c);
}

static void set_fg(sc_buf *out, rgbv *last, const uint8_t *c)
{
    int k = colour_key(c);
    if (k == last->key) return;
    sc_term_put_fg(out, c);
    last->key = k;
}

static void set_bg(sc_buf *out, rgbv *last, const uint8_t *c)
{
    int k = colour_key(c);
    if (k == last->key) return;
    sc_term_put_bg(out, c);
    last->key = k;
}

static void half_draw(sc_gfx *g, sc_buf *out, const uint8_t *rgb, int w, int h)
{
    int rows = h / 2;
    rgbv fg, bg;

    SC_UNUSED(g);
    sc_buf_reserve(out, (size_t)w * rows * 40 + 64);

    for (int y = 0; y < rows; y++) {
        const uint8_t *top = rgb + (size_t)(2 * y) * w * 3;
        const uint8_t *bot = rgb + (size_t)(2 * y + 1) * w * 3;

        sc_buf_printf(out, "\x1b[%d;1H", y + 1);
        fg.key = bg.key = -1;    /* no colour has been emitted on this row */

        for (int x = 0; x < w; x++) {
            const uint8_t *t = top + x * 3;
            const uint8_t *b = (2 * y + 1 < h) ? bot + x * 3 : t;

            /* Both halves the same colour: a space on that background draws
               the identical cell, and does it without a glyph.
             *
               The mosaic backends have always done this -- split_cell returns
               a mask of zero and mosaic_draw emits a space -- and this one
               never did, so a flat region cost a foreground sequence and a
               three-byte U+2580 per cell to say what a space says.
             *
               Bytes are the smaller half of it.  U+2580 is East Asian Width
               Ambiguous, and a terminal set to draw ambiguous characters wide
               advances two columns for it: every cell of an ansi frame would
               then be twice as wide as the grid it is being written into, and
               each row would run off the end.  That configuration is common
               among CJK users and is not something rv can detect.  It cannot
               be avoided for a cell that really is two colours, but a flat
               one is most of a survey's margin and all of its background. */
            if (t[0] == b[0] && t[1] == b[1] && t[2] == b[2]) {
                set_bg(out, &bg, b);
                sc_buf_puts(out, " ");
                continue;
            }
            set_fg(out, &fg, t);
            set_bg(out, &bg, b);
            sc_buf_puts(out, UPPER_HALF);
        }
        sc_buf_puts(out, "\x1b[0m");
    }
}

/* Splits the subpixels of a cell into two groups and averages each.
 *
 * The partition is seeded with the two most distant colours in RGB and each
 * subpixel then joins the nearer of them.  Splitting on luminance alone was
 * simpler and wrong: two colours can differ sharply in hue and barely at all
 * in brightness -- orange against a mid grey, say -- and a luminance split
 * merges them into one muddy average.  Fifteen distance computations for six
 * subpixels is nothing next to the escape sequences that follow.
 *
 * Averaging within a group is the best two colours can do once the partition
 * is fixed, so only the partition was ever worth improving.  A cell holding
 * three genuinely different colours still loses one of them; that is the
 * format, not the algorithm. */
static int lum_of(const uint8_t *c)
{
    return 299 * c[0] + 587 * c[1] + 114 * c[2];   /* integer Rec. 601 */
}

static int dist2(const uint8_t *a, const uint8_t *b)
{
    int dr = (int)a[0] - b[0], dg = (int)a[1] - b[1], db = (int)a[2] - b[2];
    return dr * dr + dg * dg + db * db;
}

/* The best two colours a cell can be drawn in, and which subpixels take
 * which.
 *
 * A terminal draws a character cell in one foreground and one background, so
 * six subpixels have to become two colours and a shape.  Which two, and
 * which shape, is a partition problem, and it used to be answered by a
 * heuristic: take the two most distant colours as seeds, put every subpixel
 * with the nearer of them, average each group.  One pass of k-means.
 *
 * That is optimal almost always and badly wrong occasionally, which is the
 * worst way for it to be wrong -- a handful of cells scattered through a
 * correct picture, each drawing its boundary a subpixel from where the data
 * puts it, which at 2x3 is a third of a cell and reads as a shift.  Measured
 * over 7,218 split cells of a ramp in quadrant and sextant at seven zooms:
 * 51 were worse than the best available split, by up to 17,641 in summed
 * squared error, where a cell's whole error is usually a few hundred.
 *
 * Iterating the assignment to a fixed point does not help: 2 of the 51.  The
 * seeding is what traps it, not the number of passes.
 *
 * What does help is the observation that the colours in a cell come from a
 * colormap, so they lie close to a curve rather than filling the cube, and
 * the best partition of points strung along a curve is a cut across it.  So:
 * project onto the axis through the two most distant colours, sort, and try
 * the n-1 cuts.  That is five candidates for a sextant cell instead of the
 * 2^6 an exhaustive search would need, and it found the optimum on every one
 * of the 7,218 -- the 51 included.  It is not optimal by construction for
 * colours that do not lie near a line, so the test checks it against an
 * exhaustive search rather than trusting the argument.
 */
/* The two colours a character cell is drawn in, and which subpixels take
 * which.
 *
 * A terminal draws a cell in one foreground and one background, so six
 * subpixels have to become two colours and a shape.  Both colours are
 * colours the cell actually holds, and they are the best such pair.
 *
 * Two colours the cell holds, because the alternative invents readings.  An
 * average of a group is not a colour of any subpixel once the group holds
 * more than one, and the place that always happens is a cell straddling the
 * corner where four samples meet -- three or four colours in six subpixels,
 * however they are divided.  Magnified, that drew a small square at every
 * corner in a colour matching none of its four neighbours, which is what a
 * survey looked like at 12:1.  Measured over a sweep before this: 35,959
 * cells held three colours or more and 16,304 emitted one the cell did not
 * contain.  ROADMAP puts truthfulness first and an invented colour is the
 * plainest way to break it -- it says a reading was taken that was not.
 *
 * The best such pair, because with at most six subpixels there are at most
 * six distinct colours and so at most fifteen pairs, and trying all of them
 * is smaller than being clever about it.  This replaced a projection onto
 * the axis through the two most distant colours, an insertion sort, a sweep
 * of the n-1 cuts across that order, and a rule for picking a representative
 * from each group -- about a hundred lines that computed an answer this
 * finds exactly.  The earlier version is in the history with the measurement
 * that justified it; it was optimal among partitions represented by their
 * means, which is the wrong family.
 *
 * The cost of a pair is what the mask makes it: each subpixel takes whichever
 * of the two is nearer, so the cell's error is the sum of those distances.
 *
 * Ties go to the pair furthest apart, and that is not a detail.  A cell of an
 * overlay -- the scale bar, the colour ramp, a label -- holds white ink, a
 * dark halo and whatever data is behind it, and the data sits between the
 * two overlay tones.  Keeping ink and halo costs exactly what keeping ink and
 * data costs, because either way the odd tone is drawn as the one it is
 * nearer.  Taking whichever pair came first then drew the halo in the colour
 * of the data: the box around "5 km" broke open, the survey showed through
 * it, and inside a glyph the two tones alternated cell by cell into a
 * checkerboard.  Choosing the wider pair keeps both tones an overlay is made
 * of, for no cost at all in the error it was tied on.
 */
static int split_cell(const uint8_t *px[6], int n,
                      uint8_t fg[3], uint8_t bg[3])
{
    int uniq[6], nu = 0;
    int i, j, k, ia = 0, ib = 0, far = -1;
    int best = -1, wide = -1;

    /* The distinct colours, and the widest gap between any two of them. */
    for (i = 0; i < n; i++) {
        int seen = 0;
        for (j = 0; j < nu; j++)
            if (dist2(px[uniq[j]], px[i]) == 0) { seen = 1; break; }
        if (!seen) uniq[nu++] = i;
    }
    for (i = 0; i < nu; i++)
        for (j = i + 1; j < nu; j++) {
            int d = dist2(px[uniq[i]], px[uniq[j]]);
            if (d > far) far = d;
        }

    /* Within a couple of levels per channel there is nothing to partition:
       one background colour and a space says it in fewer bytes.  Measured:
       19,662 cells of one sweep take this path, and the most any of them
       gives up against its own best single colour is 44. */
    if (nu < 2 || far <= 12) {
        for (k = 0; k < 3; k++) bg[k] = px[0][k];
        fg[0] = fg[1] = fg[2] = 0;
        return 0;
    }

    for (i = 0; i < nu; i++)
        for (j = i + 1; j < nu; j++) {
            int cost = 0, apart = dist2(px[uniq[i]], px[uniq[j]]);

            for (k = 0; k < n; k++) {
                int da = dist2(px[k], px[uniq[i]]);
                int db = dist2(px[k], px[uniq[j]]);
                cost += da < db ? da : db;
            }
            if (best < 0 || cost < best ||
                (cost == best && apart > wide)) {
                best = cost;
                wide = apart;
                ia = uniq[i];
                ib = uniq[j];
            }
        }

    /* The brighter of the two is the foreground, so that a given pair always
       lands the same way round and the SGR runs stay long. */
    if (lum_of(px[ia]) < lum_of(px[ib])) { int s = ia; ia = ib; ib = s; }
    for (k = 0; k < 3; k++) { fg[k] = px[ia][k]; bg[k] = px[ib][k]; }

    {
        int mask = 0;
        for (k = 0; k < n; k++)
            if (dist2(px[k], px[ia]) <= dist2(px[k], px[ib]))
                mask |= 1 << k;
        return mask;
    }
}

/* One path for both mosaic grids: all that differs is how many subpixels a
   cell holds and which glyph table names the shapes. */
static void mosaic_draw(sc_gfx *g, sc_buf *out, const uint8_t *rgb,
                        int w, int h)
{
    text_gfx *t = (text_gfx *)g;
    int sw = t->sub_w, sh = t->sub_h;
    int per = sw * sh, full = (1 << per) - 1;
    int cols = w / sw, rows = h / sh;
    rgbv fg, bg;

    sc_buf_reserve(out, (size_t)cols * rows * 24 + 64);

    for (int cy = 0; cy < rows; cy++) {
        sc_buf_printf(out, "[%d;1H", cy + 1);
        fg.key = bg.key = -1;    /* no colour has been emitted on this row */

        for (int cx = 0; cx < cols; cx++) {
            const uint8_t *px[6];
            uint8_t fc[3], bc[3];
            int n = 0, mask;

            for (int sy = 0; sy < sh; sy++) {
                int y = cy * sh + sy;
                for (int sx = 0; sx < sw; sx++) {
                    int x = cx * sw + sx;
                    px[n++] = rgb + ((size_t)(y < h ? y : h - 1) * w +
                                     (x < w ? x : w - 1)) * 3;
                }
            }

            mask = split_cell(px, n, fc, bc);
            /* An all-background cell needs no foreground and an all-foreground
               cell needs no background; leaving the other one alone avoids an
               SGR that would only break the run.
             *
               The second of those never fires, and it is worth knowing why
               rather than deleting it.  split_cell cuts between 1 and n-1, so
               both groups always hold something and a mask of all ones would
               need an empty background group; a uniform cell takes the other
               path and comes out as a space on its own colour, white
               included.  So no full block is ever emitted -- checked, over
               every cell of the sweep in test_two_colours_are_the_best_two --
               and this line is a guard that keeps the invariant local to
               split_cell rather than a case that happens. */
            if (mask != 0)    set_fg(out, &fg, fc);
            if (mask != full) set_bg(out, &bg, bc);
            sc_buf_puts(out, t->glyph[mask]);
        }
        sc_buf_puts(out, "[0m");
    }
}

/* ---------------------------------------------------------------- common */

static void text_clear(sc_gfx *g, sc_buf *out)
{
    SC_UNUSED(g);
    sc_buf_puts(out, "\x1b[0m\x1b[2J");
}

static void text_destroy(sc_gfx *g) { free(g); }

static text_gfx *text_create(const char *name, int sub_w, int sub_h)
{
    text_gfx *t = sc_xcalloc(1, sizeof *t);

    t->base.name = name;
    t->base.viewport = text_viewport;
    t->base.clear = text_clear;
    t->base.destroy = text_destroy;
    t->base.cell_w = sub_w;
    t->base.cell_h = sub_h;
    t->base.fixed_cell = 1;
    t->sub_w = sub_w;
    t->sub_h = sub_h;
    return t;
}

sc_gfx *sc_gfx_ansi_create(void)
{
    text_gfx *t = text_create("ansi", 1, 2);
    t->base.draw = half_draw;
    return &t->base;
}

sc_gfx *sc_gfx_quadrant_create(void)
{
    text_gfx *t = text_create("quadrant", 2, 2);
    t->base.draw = mosaic_draw;
    build_quadrants(t->glyph);
    return &t->base;
}

sc_gfx *sc_gfx_sextant_create(void)
{
    text_gfx *t = text_create("sextant", 2, 3);
    t->base.draw = mosaic_draw;
    build_sextants(t->glyph);
    return &t->base;
}
