/* gfx.h -- pixel output backends.
 *
 * The renderer always produces an RGB framebuffer; a backend decides how it
 * reaches the terminal.  Sixel and the iTerm2 protocol are the pixel paths,
 * one of which works on any given Windows terminal and neither on all; the
 * text backends are the fallback when pixel graphics are unavailable, and
 * double as a way to tell whether a display problem is ours or the protocol.
 */
#ifndef GTY_GFX_H
#define GTY_GFX_H

#include <stdint.h>

#include "util/util.h"

typedef struct gty_gfx gty_gfx;

struct gty_gfx {
    const char *name;

    /* Framebuffer size, in pixels, that fills cols x rows character cells. */
    void (*viewport)(gty_gfx *g, int cols, int rows, int *w, int *h);

    /* Appends the sequence that draws the image at the cursor position. */
    void (*draw)(gty_gfx *g, gty_buf *out, const uint8_t *rgb, int w, int h);

    /* Removes anything the backend is still showing. */
    void (*clear)(gty_gfx *g, gty_buf *out);

    void (*destroy)(gty_gfx *g);

    int cell_w, cell_h;   /* pixels per cell; the app keeps these current */

    /* Set when cell_w/cell_h are a property of the backend rather than of the
       terminal, so the app must not overwrite them with the real cell size.
       The half-block backend is 1x2 by construction whatever the font is. */
    int fixed_cell;

    /* Set when the image is placed in a box measured in character cells, so
       the terminal scales whatever resolution it is handed to fill it.  Then
       the frame's pixel size decides only its detail, and a smaller frame is
       a softer picture rather than a smaller one -- which is what lets the
       viewer trade detail for speed while the view is moving.
     *
       iTerm2 says width and height in cells and is the one backend here that
       does.  Sixel has no scaling at all, and the text backends are their
       own cell grid, where the framebuffer and the window are the same
       thing. */
    int scales_to_cells;
};

gty_gfx *gty_gfx_sixel_create(void);
gty_gfx *gty_gfx_iterm_create(void);
gty_gfx *gty_gfx_ansi_create(void);
gty_gfx *gty_gfx_quadrant_create(void);
gty_gfx *gty_gfx_sextant_create(void);

/* An image has to be emitted with the cursor visible.  Measured, not assumed:
   the identical byte sequence draws when the cursor is shown and is silently
   discarded when it is hidden, and re-showing the cursor immediately before
   the image restores it.  Hiding it again straight afterward is fine, so the
   two below bracket every image a backend emits.

   This matters because the alternate screen is entered with the cursor hidden
   -- so every frame the application ever drew was emitted into the one state
   in which no terminal here would draw it, which is why Kitty, Sixel and
   iTerm2 all appeared to be unsupported while each one worked perfectly when
   tested on its own. */
void gty_gfx_show_cursor(gty_buf *out);
void gty_gfx_hide_cursor(gty_buf *out);

/* name may be "iterm", "ansi", and so on, or NULL for the default. */
gty_gfx *gty_gfx_create(const char *name);

/* Every name gty_gfx_create accepts, most detailed first, so that an error
   message and a backend-cycling key cannot fall out of step with the factory
   the way three separate copies of the list were doing. */
const char *const *gty_gfx_names(int *n);

#endif /* GTY_GFX_H */
