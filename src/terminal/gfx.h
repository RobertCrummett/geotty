/* gfx.h -- pixel output backends.
 *
 * The renderer always produces an RGB framebuffer; a backend decides how it
 * reaches the terminal.  Kitty graphics is the primary path; the half-block
 * backend is the fallback when pixel graphics are unavailable, and doubles as
 * a way to tell whether a display problem is ours or the protocol.
 */
#ifndef SC_GFX_H
#define SC_GFX_H

#include <stdint.h>

#include "util/util.h"

typedef struct sc_gfx sc_gfx;

struct sc_gfx {
    const char *name;

    /* Framebuffer size, in pixels, that fills cols x rows character cells. */
    void (*viewport)(sc_gfx *g, int cols, int rows, int *w, int *h);

    /* Appends the sequence that draws the image at the cursor position. */
    void (*draw)(sc_gfx *g, sc_buf *out, const uint8_t *rgb, int w, int h);

    /* Removes anything the backend is still showing. */
    void (*clear)(sc_gfx *g, sc_buf *out);

    void (*destroy)(sc_gfx *g);

    int cell_w, cell_h;   /* pixels per cell; the app keeps these current */

    /* Set when cell_w/cell_h are a property of the backend rather than of the
       terminal, so the app must not overwrite them with the real cell size.
       The half-block backend is 1x2 by construction whatever the font is. */
    int fixed_cell;
};

sc_gfx *sc_gfx_kitty_create(void);
sc_gfx *sc_gfx_sixel_create(void);
sc_gfx *sc_gfx_iterm_create(void);
sc_gfx *sc_gfx_ansi_create(void);
sc_gfx *sc_gfx_sextant_create(void);

/* Appends the Kitty graphics support query.  The reply arrives through the
   input parser as SC_EV_GRAPHICS; see sc_term_probe. */
void sc_gfx_kitty_query(sc_buf *out);

/* Stops suppressing the terminal's replies to ordinary draws, so that a
   rejected image reports why instead of silently not appearing.  For
   diagnosis only -- the viewer does not want a reply per frame.  Ignored by
   backends other than Kitty. */
void sc_gfx_kitty_set_verbose(sc_gfx *g, int on);

/* name may be "kitty", "ansi", or NULL for the default. */
sc_gfx *sc_gfx_create(const char *name);

#endif /* SC_GFX_H */
