/* gfx_iterm.c -- iTerm2 inline image protocol.
 *
 * This exists because of one asymmetry in ConPTY, which every Windows console
 * program's output passes through on its way to the terminal.  ConPTY parses
 * the stream and re-emits it, and it forward unrecognized *OSC* sequences to
 * the terminal while dropping unrecognized DCS -- and APC with it.  Kitty
 * graphics is APC and Sixel is DCS, so both are lost; the iTerm2 protocol is
 * OSC 1337, which is the one image protocol with a route through.
 *
 * The payload is an image file rather than raw pixels, so a frame is encoded
 * as a PNG with a stored (uncompressed) deflate stream -- see util/png.c.
 *
 * A frame is written as a *palette* PNG when it fits 256 colors, which it
 * nearly always does, because the picture is a 256-entry colormap plus a
 * handful of overlay colors.  That is a byte a pixel rather than three, and
 * the write is what a frame costs.
 *
 * Stored on purpose, and measured: deflating the frame makes it nine times
 * smaller and fifteen times dearer, 99 ms against 6.7 for a 1760x989 frame,
 * to save about sixty milliseconds of writing.  A net loss of forty.  The
 * palette gets most of those bytes for a millisecond and a half instead, and
 * compressing what is left is still the losing side of the same trade, so
 * this is worth revisiting if the compressor ever grows a level that stops
 * looking for matches sooner, and not before.
 *
 * That "and not before" now has a number on it.  A frame in WezTerm at
 * 120x34 cells of 22x43 px is 2640x1419, and splitting the frame time says
 * where it goes: render 10 ms, encode 17, write 39 of 4881 KB.  The write is
 * three fifths of the frame and runs at 122 MB/s.  Compressing nine times
 * over would leave about 560 KB and save some 35 ms of it -- so the
 * compressor has to manage 3.75 MB in under 35 ms, which is 107 MB/s, to
 * break even, and more than that to be worth anything.  Ours does about 17.
 * Six times faster is the bar, and it is a real bar rather than an
 * impossible one: a greedy matcher with a short hash chain lives up there.
 * Until then this stays stored.
 *
 * What the write actually is, measured against a control rather than
 * inferred -- passthru's "write throughput" table.  The same payload sent
 * as an inline image and as an OSC the terminal discards costs the same to
 * within noise, at every size from 625 KB to 7.6 MB.  So the price is the
 * bytes going through the pipe, linear, around 100 MB/s -- not the
 * terminal's work with the picture, which was the other candidate and the
 * one I would have bet on.
 *
 * The same table settles a second question, since the viewer asks the
 * terminal to scale every frame into a box measured in cells.  An image
 * sent at its natural size and the same image asked to fill the window
 * cost the same.  The scaling is free.
 *
 * Which is what makes a half-resolution frame worth drawing: a quarter of
 * the bytes really is a quarter of the write, and none of it is handed
 * back at the far end.  65 ms against 17.5 in WezTerm over thirty frames
 * of each.  An earlier reading of 33 ms for the coarse frame was one
 * sample, and it was the first frame after a size change -- the only one
 * the log showed, because the rest fell under its threshold.  A diagnostic
 * that reports only what is slow cannot be used to find out whether
 * something got fast, which is why that threshold is now settable.
 *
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
#include "util/log.h"
#include "util/png.h"

typedef struct {
    gty_gfx base;
    gty_buf png;         /* the encoded frame, reused between frames */
    char  *b64;
    size_t b64_cap;
    int    cols, rows;  /* the cell box the last viewport asked for */
    int    paletted;    /* what the last frame used: -1 nothing yet */
} iterm;

static void iterm_viewport(gty_gfx *g, int cols, int rows, int *w, int *h)
{
    iterm *t = (iterm *)g;

    t->cols = cols;
    t->rows = rows;
    *w = cols * (g->cell_w > 0 ? g->cell_w : 1);
    *h = rows * (g->cell_h > 0 ? g->cell_h : 1);
}

static void iterm_draw(gty_gfx *g, gty_buf *out, const uint8_t *rgb, int w, int h)
{
    iterm *t = (iterm *)g;
    size_t enc;

    /* Palette first: the picture is a 256-entry colormap plus a few overlay
       colors, so it nearly always fits one, and then it is a byte a pixel
       instead of three.  Falls back to truecolor when it does not fit --
       which costs one pass over the frame and no correctness. */
    gty_buf_clear(&t->png);
    gty_buf_reserve(&t->png, gty_png_paletted_size(w, h));
    if (gty_png_encode_paletted(&t->png, rgb, w, h) == 0) {
        if (t->paletted != 1) gty_log("iterm: palette png, %dx%d", w, h);
        t->paletted = 1;
    } else {
        /* Worth saying once, and only when it changes: a frame that stops
           fitting a palette costs three times the bytes and about twice the
           milliseconds, and that is otherwise an unexplained slowdown. */
        if (t->paletted != 0)
            gty_log("iterm: over 256 colors, truecolor png, %dx%d", w, h);
        t->paletted = 0;
        gty_buf_clear(&t->png);
        gty_buf_reserve(&t->png, gty_png_size(w, h));
        gty_png_encode(&t->png, rgb, w, h);
    }

    if (gty_base64_len(t->png.len) > t->b64_cap) {
        t->b64_cap = gty_base64_len(t->png.len);
        t->b64 = gty_xrealloc(t->b64, t->b64_cap);
    }
    enc = gty_base64_encode((const uint8_t *)t->png.data, t->png.len, t->b64);

    gty_buf_reserve(out, enc + 128);
    gty_gfx_show_cursor(out);
    /* The size is given in cells.  A bare number is cells in this protocol and
       Npx is pixels; both were measured against a ruler of known length in the
       same frame, and they land identically, so this is a choice between two
       correct answers rather than a fix.  Cells win on one point: it is the
       grid the status line is positioned in, so the image can never disagree
       with the row the status line occupies -- while our pixel figure comes
       from an integer division of the text-area size and can be a few pixels
       short of the cells it is meant to cover.  The frame's own dimensions
       still decide the detail, and preserveAspectRatio=0 makes the two meet
       exactly. */
    gty_buf_printf(out, "\x1b]1337;File=inline=1;width=%d;height=%d;"
                       "preserveAspectRatio=0;doNotMoveCursor=1;size=%zu:",
                  t->cols > 0 ? t->cols : 1, t->rows > 0 ? t->rows : 1,
                  t->png.len);
    gty_buf_append(out, t->b64, enc);
    gty_buf_append(out, "\x07", 1);      /* BEL: the form iTerm2 documents */
    gty_gfx_hide_cursor(out);
}

static void iterm_clear(gty_gfx *g, gty_buf *out)
{
    GTY_UNUSED(g);
    gty_buf_puts(out, "\x1b[0m\x1b[2J");
}

static void iterm_destroy(gty_gfx *g)
{
    iterm *t = (iterm *)g;
    gty_buf_free(&t->png);
    free(t->b64);
    free(t);
}

gty_gfx *gty_gfx_iterm_create(void)
{
    iterm *t = gty_xcalloc(1, sizeof *t);

    t->base.name = "iterm";
    /* width and height are given in cells below, so the terminal fits
       whatever it is sent to that box. */
    t->base.scales_to_cells = 1;
    t->base.viewport = iterm_viewport;
    t->base.draw = iterm_draw;
    t->base.clear = iterm_clear;
    t->base.destroy = iterm_destroy;
    t->paletted = -1;
    t->base.cell_w = 10;
    t->base.cell_h = 20;
    return &t->base;
}
