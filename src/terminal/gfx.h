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
};

sc_gfx *sc_gfx_kitty_create(void);
sc_gfx *sc_gfx_ansi_create(void);

/* name may be "kitty", "ansi", or NULL for the default. */
sc_gfx *sc_gfx_create(const char *name);

#endif /* SC_GFX_H */
