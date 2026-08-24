/* gfx_ansi.c -- half-block fallback.
 *
 * Each cell shows two vertically stacked pixels: the upper half block with a
 * foreground colour for the top pixel and a background colour for the bottom.
 * Resolution is poor but it works in any truecolor terminal.
 */

#include "terminal/gfx.h"

#define UPPER_HALF "\xe2\x96\x80"   /* U+2580 */

static void ansi_viewport(sc_gfx *g, int cols, int rows, int *w, int *h)
{
    SC_UNUSED(g);
    *w = cols;
    *h = rows * 2;
}

static void ansi_draw(sc_gfx *g, sc_buf *out, const uint8_t *rgb, int w, int h)
{
    int rows = h / 2;
    int lr = -1, lg = -1, lb = -1, br = -1, bg = -1, bb = -1;

    SC_UNUSED(g);
    /* Reserve roughly what the worst case needs so the buffer does not grow
       repeatedly mid-frame. */
    sc_buf_reserve(out, (size_t)w * rows * 40 + 64);

    for (int y = 0; y < rows; y++) {
        const uint8_t *top = rgb + (size_t)(2 * y) * w * 3;
        const uint8_t *bot = rgb + (size_t)(2 * y + 1) * w * 3;

        sc_buf_printf(out, "\x1b[%d;1H", y + 1);
        lr = lg = lb = br = bg = bb = -1;

        for (int x = 0; x < w; x++) {
            const uint8_t *t = top + x * 3;
            const uint8_t *b = (2 * y + 1 < h) ? bot + x * 3 : t;

            if (t[0] != lr || t[1] != lg || t[2] != lb) {
                sc_buf_printf(out, "\x1b[38;2;%d;%d;%dm", t[0], t[1], t[2]);
                lr = t[0]; lg = t[1]; lb = t[2];
            }
            if (b[0] != br || b[1] != bg || b[2] != bb) {
                sc_buf_printf(out, "\x1b[48;2;%d;%d;%dm", b[0], b[1], b[2]);
                br = b[0]; bg = b[1]; bb = b[2];
            }
            sc_buf_puts(out, UPPER_HALF);
        }
        sc_buf_puts(out, "\x1b[0m");
    }
}

static void ansi_clear(sc_gfx *g, sc_buf *out)
{
    SC_UNUSED(g);
    sc_buf_puts(out, "\x1b[0m\x1b[2J");
}

static void ansi_destroy(sc_gfx *g) { free(g); }

sc_gfx *sc_gfx_ansi_create(void)
{
    sc_gfx *g = sc_xcalloc(1, sizeof *g);
    g->name = "ansi";
    g->viewport = ansi_viewport;
    g->draw = ansi_draw;
    g->clear = ansi_clear;
    g->destroy = ansi_destroy;
    g->cell_w = 1;
    g->cell_h = 2;
    g->fixed_cell = 1;
    return g;
}

sc_gfx *sc_gfx_create(const char *name)
{
    if (name && strcmp(name, "ansi") == 0) return sc_gfx_ansi_create();
    if (name && strcmp(name, "kitty") == 0) return sc_gfx_kitty_create();
    if (name && strcmp(name, "sixel") == 0) return sc_gfx_sixel_create();
    if (name && *name) return NULL;
    return sc_gfx_kitty_create();
}
