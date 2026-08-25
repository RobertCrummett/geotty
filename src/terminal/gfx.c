/* gfx.c -- what the graphics backends share: the factory, and the cursor.
 *
 * The factory used to live in gfx_text.c, which meant the text backends owned
 * the constructor for Kitty and Sixel as well.  It belongs here.
 */

#include "terminal/gfx.h"

#include <string.h>

/* An image must be emitted with the cursor visible.  See gfx.h for how that
   was established; the short version is that the identical bytes draw with the
   cursor shown and are silently discarded with it hidden.  Backends that emit
   an image bracket it with these two. */
void sc_gfx_show_cursor(sc_buf *out) { sc_buf_puts(out, "\x1b[?25h"); }
void sc_gfx_hide_cursor(sc_buf *out) { sc_buf_puts(out, "\x1b[?25l"); }

/* Ordered as a person would rank them: the pixel protocols, then the text
   grids by how much detail each carries.  Anything that prints the list gets
   that order for free. */
static const struct {
    const char *name;
    sc_gfx *(*create)(void);
} BACKENDS[] = {
    { "kitty",    sc_gfx_kitty_create    },
    { "sixel",    sc_gfx_sixel_create    },
    { "iterm",    sc_gfx_iterm_create    },
    { "sextant",  sc_gfx_sextant_create  },
    { "quadrant", sc_gfx_quadrant_create },
    { "ansi",     sc_gfx_ansi_create     },
};
#define NBACKENDS ((int)(sizeof BACKENDS / sizeof BACKENDS[0]))

const char *const *sc_gfx_names(int *n)
{
    static const char *names[NBACKENDS];
    int i;

    for (i = 0; i < NBACKENDS; i++) names[i] = BACKENDS[i].name;
    if (n) *n = NBACKENDS;
    return names;
}

sc_gfx *sc_gfx_create(const char *name)
{
    int i;

    if (!name || !*name) return sc_gfx_kitty_create();
    for (i = 0; i < NBACKENDS; i++)
        if (strcmp(name, BACKENDS[i].name) == 0) return BACKENDS[i].create();
    return NULL;
}
