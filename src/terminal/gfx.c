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

sc_gfx *sc_gfx_create(const char *name)
{
    if (name && strcmp(name, "ansi") == 0)     return sc_gfx_ansi_create();
    if (name && strcmp(name, "quadrant") == 0) return sc_gfx_quadrant_create();
    if (name && strcmp(name, "sextant") == 0)  return sc_gfx_sextant_create();
    if (name && strcmp(name, "kitty") == 0)    return sc_gfx_kitty_create();
    if (name && strcmp(name, "sixel") == 0)    return sc_gfx_sixel_create();
    if (name && strcmp(name, "iterm") == 0)    return sc_gfx_iterm_create();
    if (name && *name) return NULL;
    return sc_gfx_kitty_create();
}
