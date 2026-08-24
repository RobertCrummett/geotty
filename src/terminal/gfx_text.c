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
 *   half     U+2580, one cell is 1x2 pixels, each its own colour, exact
 *   sextant  U+1FB00.., one cell is 2x3 pixels sharing two colours
 *
 * Sextants give three times as many pixels for the same grid of cells, at the
 * cost of quantising each group of six to two colours.  For smooth data -- a
 * colormapped raster is about as smooth as data gets -- that trade is well
 * worth taking.  Neither grid is square, so both report a pixel aspect that
 * the view corrects for.
 */

#include "terminal/gfx.h"

#include <string.h>

#define UPPER_HALF "\xe2\x96\x80"   /* U+2580 */

typedef struct {
    sc_gfx base;
    int    sub_w, sub_h;        /* pixels per cell */
    char   glyph[64][5];        /* sextant patterns, NUL-terminated UTF-8 */
} text_gfx;

/* ------------------------------------------------------------- sextants */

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

/* Emits an SGR only when the colour actually changed.  A frame is mostly
   runs of one colour, so this is the difference between 12 MB and 150 KB. */
typedef struct { int r, g, b; } rgbv;

static void set_fg(sc_buf *out, rgbv *last, const uint8_t *c)
{
    if (c[0] == last->r && c[1] == last->g && c[2] == last->b) return;
    sc_buf_printf(out, "\x1b[38;2;%d;%d;%dm", c[0], c[1], c[2]);
    last->r = c[0]; last->g = c[1]; last->b = c[2];
}

static void set_bg(sc_buf *out, rgbv *last, const uint8_t *c)
{
    if (c[0] == last->r && c[1] == last->g && c[2] == last->b) return;
    sc_buf_printf(out, "\x1b[48;2;%d;%d;%dm", c[0], c[1], c[2]);
    last->r = c[0]; last->g = c[1]; last->b = c[2];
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
        fg.r = fg.g = fg.b = -1;
        bg.r = bg.g = bg.b = -1;

        for (int x = 0; x < w; x++) {
            const uint8_t *t = top + x * 3;
            const uint8_t *b = (2 * y + 1 < h) ? bot + x * 3 : t;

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

static int split_cell(const uint8_t *px[6], int n,
                      uint8_t fg[3], uint8_t bg[3])
{
    int ia = 0, ib = 0, far = -1, mask = 0;
    int fsum[3] = {0, 0, 0}, bsum[3] = {0, 0, 0}, fn = 0, bn = 0;
    const uint8_t *fseed, *bseed;

    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++) {
            int d = dist2(px[i], px[j]);
            if (d > far) { far = d; ia = i; ib = j; }
        }

    /* Within a couple of levels per channel there is nothing to partition:
       one background colour and a space says it in fewer bytes. */
    if (far <= 12) {
        for (int k = 0; k < 3; k++) bg[k] = px[0][k];
        fg[0] = fg[1] = fg[2] = 0;
        return 0;
    }

    /* The brighter seed is the foreground, so that a given pair of colours
       always lands the same way round and the runs stay long. */
    if (lum_of(px[ia]) >= lum_of(px[ib])) { fseed = px[ia]; bseed = px[ib]; }
    else                                  { fseed = px[ib]; bseed = px[ia]; }

    for (int i = 0; i < n; i++) {
        if (dist2(px[i], fseed) <= dist2(px[i], bseed)) {
            mask |= 1 << i;
            for (int k = 0; k < 3; k++) fsum[k] += px[i][k];
            fn++;
        } else {
            for (int k = 0; k < 3; k++) bsum[k] += px[i][k];
            bn++;
        }
    }
    for (int k = 0; k < 3; k++) {
        fg[k] = (uint8_t)(fn ? (fsum[k] + fn / 2) / fn : 0);
        bg[k] = (uint8_t)(bn ? (bsum[k] + bn / 2) / bn : 0);
    }
    return mask;
}

static void sextant_draw(sc_gfx *g, sc_buf *out, const uint8_t *rgb,
                         int w, int h)
{
    text_gfx *t = (text_gfx *)g;
    int cols = w / 2, rows = h / 3;
    rgbv fg, bg;

    sc_buf_reserve(out, (size_t)cols * rows * 24 + 64);

    for (int cy = 0; cy < rows; cy++) {
        sc_buf_printf(out, "\x1b[%d;1H", cy + 1);
        fg.r = fg.g = fg.b = -1;
        bg.r = bg.g = bg.b = -1;

        for (int cx = 0; cx < cols; cx++) {
            const uint8_t *px[6];
            uint8_t fc[3], bc[3];
            int n = 0, mask;

            for (int sy = 0; sy < 3; sy++) {
                int y = cy * 3 + sy;
                for (int sx = 0; sx < 2; sx++) {
                    int x = cx * 2 + sx;
                    px[n++] = rgb + ((size_t)(y < h ? y : h - 1) * w +
                                     (x < w ? x : w - 1)) * 3;
                }
            }

            mask = split_cell(px, n, fc, bc);
            /* An all-background cell needs no foreground and an all-foreground
               cell needs no background; leaving the other one alone avoids an
               SGR that would only break the run. */
            if (mask != 0)  set_fg(out, &fg, fc);
            if (mask != 63) set_bg(out, &bg, bc);
            sc_buf_puts(out, t->glyph[mask]);
        }
        sc_buf_puts(out, "\x1b[0m");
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

sc_gfx *sc_gfx_sextant_create(void)
{
    text_gfx *t = text_create("sextant", 2, 3);
    t->base.draw = sextant_draw;
    build_sextants(t->glyph);
    return &t->base;
}

sc_gfx *sc_gfx_create(const char *name)
{
    if (name && strcmp(name, "ansi") == 0)    return sc_gfx_ansi_create();
    if (name && strcmp(name, "sextant") == 0) return sc_gfx_sextant_create();
    if (name && strcmp(name, "kitty") == 0)   return sc_gfx_kitty_create();
    if (name && strcmp(name, "sixel") == 0)   return sc_gfx_sixel_create();
    if (name && strcmp(name, "iterm") == 0)   return sc_gfx_iterm_create();
    if (name && *name) return NULL;
    return sc_gfx_kitty_create();
}
