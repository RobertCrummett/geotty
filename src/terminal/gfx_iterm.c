/* gfx_iterm.c -- iTerm2 inline image protocol.
 *
 * This exists because of one asymmetry in ConPTY, which every Windows console
 * program's output passes through on its way to the terminal.  ConPTY parses
 * the stream and re-emits it, and it forwards unrecognised *OSC* sequences to
 * the terminal while dropping unrecognised DCS -- and APC with it.  Kitty
 * graphics is APC and Sixel is DCS, so both are lost; the iTerm2 protocol is
 * OSC 1337, which is the one image protocol with a route through.
 *
 * The payload is an image file rather than raw pixels, so a frame is encoded
 * as a PNG with a stored (uncompressed) deflate stream -- see util/png.c.
 * There is no chunking in this protocol: the whole image is one OSC string,
 * and a terminal or a pass-through layer with a maximum string length will
 * simply discard an image that exceeds it.  That is the known risk here.
 *
 * doNotMoveCursor=1 is a wezterm extension.  Terminals that do not know it
 * ignore it and advance the cursor instead, which costs a redraw of the status
 * line and nothing worse.
 */

#include "terminal/gfx.h"

#include "util/base64.h"
#include "util/png.h"

typedef struct {
    sc_gfx base;
    sc_buf png;         /* the encoded frame, reused between frames */
    char  *b64;
    size_t b64_cap;
} iterm;

static void iterm_viewport(sc_gfx *g, int cols, int rows, int *w, int *h)
{
    *w = cols * (g->cell_w > 0 ? g->cell_w : 1);
    *h = rows * (g->cell_h > 0 ? g->cell_h : 1);
}

static void iterm_draw(sc_gfx *g, sc_buf *out, const uint8_t *rgb, int w, int h)
{
    iterm *t = (iterm *)g;
    size_t enc;

    sc_buf_clear(&t->png);
    sc_buf_reserve(&t->png, sc_png_size(w, h));
    sc_png_encode(&t->png, rgb, w, h);

    if (sc_base64_len(t->png.len) > t->b64_cap) {
        t->b64_cap = sc_base64_len(t->png.len);
        t->b64 = sc_xrealloc(t->b64, t->b64_cap);
    }
    enc = sc_base64_encode((const uint8_t *)t->png.data, t->png.len, t->b64);

    sc_buf_reserve(out, enc + 128);
    sc_gfx_show_cursor(out);
    /* Sizes in pixels rather than cells, so the image lands exactly where the
       renderer drew it and does not depend on the terminal's idea of a cell. */
    sc_buf_printf(out, "\x1b]1337;File=inline=1;width=%dpx;height=%dpx;"
                       "preserveAspectRatio=0;doNotMoveCursor=1;size=%zu:",
                  w, h, t->png.len);
    sc_buf_append(out, t->b64, enc);
    sc_buf_append(out, "\x07", 1);      /* BEL: the form iTerm2 documents */
    sc_gfx_hide_cursor(out);
}

static void iterm_clear(sc_gfx *g, sc_buf *out)
{
    SC_UNUSED(g);
    sc_buf_puts(out, "\x1b[0m\x1b[2J");
}

static void iterm_destroy(sc_gfx *g)
{
    iterm *t = (iterm *)g;
    sc_buf_free(&t->png);
    free(t->b64);
    free(t);
}

sc_gfx *sc_gfx_iterm_create(void)
{
    iterm *t = sc_xcalloc(1, sizeof *t);

    t->base.name = "iterm";
    t->base.viewport = iterm_viewport;
    t->base.draw = iterm_draw;
    t->base.clear = iterm_clear;
    t->base.destroy = iterm_destroy;
    t->base.cell_w = 10;
    t->base.cell_h = 20;
    return &t->base;
}
