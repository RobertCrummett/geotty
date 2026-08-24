/* gfx_kitty.c -- Kitty graphics protocol backend.
 *
 * Each frame is transmitted as RGB (f=24) in base64 chunks and displayed at
 * the cursor.  Two image ids are used alternately: the new frame is drawn
 * before the previous one is deleted, which avoids a blank flash between
 * frames.
 */

#include "terminal/gfx.h"

#include <string.h>

#include "util/base64.h"

#define CHUNK 4096          /* base64 characters per escape sequence */

typedef struct {
    sc_gfx base;
    char  *b64;
    size_t b64_cap;
    int    id;              /* id used by the frame on screen, 0 if none */
    int    verbose;         /* let the terminal report errors back       */
} kitty;

/* Ignored for any other backend, so a caller need not check which it holds. */
void sc_gfx_kitty_set_verbose(sc_gfx *g, int on)
{
    if (g && strcmp(g->name, "kitty") == 0) ((kitty *)g)->verbose = on;
}

static void kitty_viewport(sc_gfx *g, int cols, int rows, int *w, int *h)
{
    *w = cols * (g->cell_w > 0 ? g->cell_w : 1);
    *h = rows * (g->cell_h > 0 ? g->cell_h : 1);
}

static void kitty_draw(sc_gfx *g, sc_buf *out, const uint8_t *rgb, int w, int h)
{
    kitty *k = (kitty *)g;
    size_t n = (size_t)w * (size_t)h * 3;
    size_t enc, off = 0;
    int next_id = k->id == 1 ? 2 : 1;
    int first = 1;

    if (sc_base64_len(n) > k->b64_cap) {
        k->b64_cap = sc_base64_len(n);
        k->b64 = sc_xrealloc(k->b64, k->b64_cap);
    }
    enc = sc_base64_encode(rgb, n, k->b64);

    sc_buf_reserve(out, enc + enc / CHUNK * 32 + 128);
    sc_gfx_show_cursor(out);

    while (off < enc) {
        size_t take = enc - off < CHUNK ? enc - off : CHUNK;
        int more = (off + take < enc);

        if (first) {
            /* a=T transmit and display, f=24 RGB, q=2 suppress replies,
               C=1 leave the cursor where it is.  Dropping q=2 is how
               termcheck gets the terminal to say why nothing appeared. */
            sc_buf_printf(out, "\x1b_Ga=T,f=24,s=%d,v=%d,i=%d,%sC=1,m=%d;",
                          w, h, next_id, k->verbose ? "" : "q=2,", more);
            first = 0;
        } else {
            sc_buf_printf(out, "\x1b_Gm=%d;", more);
        }
        sc_buf_append(out, k->b64 + off, take);
        sc_buf_puts(out, "\x1b\\");
        off += take;
    }

    if (k->id)   /* retire the previous frame now the new one is up */
        sc_buf_printf(out, "\x1b_Ga=d,d=I,i=%d,q=2;\x1b\\", k->id);
    k->id = next_id;
    sc_gfx_hide_cursor(out);
}

void sc_gfx_kitty_query(sc_buf *out)
{
    /* Transmit a 1x1 image by direct payload and ask about it.  A terminal
       that implements the protocol answers ESC _ G i=31;OK ST; one that does
       not stays silent, as does anything in between that eats APC sequences.
       No q= here: this is the one place a reply is wanted.  a=q makes it a
       query only, so nothing is stored and nothing is drawn. */
    sc_buf_puts(out, "\x1b_Gi=31,s=1,v=1,a=q,t=d,f=24;AAAA\x1b\\");
}

static void kitty_clear(sc_gfx *g, sc_buf *out)
{
    kitty *k = (kitty *)g;
    /* d=A removes every placement this client made. */
    sc_buf_puts(out, "\x1b_Ga=d,d=A,q=2;\x1b\\");
    k->id = 0;
}

static void kitty_destroy(sc_gfx *g)
{
    kitty *k = (kitty *)g;
    free(k->b64);
    free(k);
}

sc_gfx *sc_gfx_kitty_create(void)
{
    kitty *k = sc_xcalloc(1, sizeof *k);
    k->base.name = "kitty";
    k->base.viewport = kitty_viewport;
    k->base.draw = kitty_draw;
    k->base.clear = kitty_clear;
    k->base.destroy = kitty_destroy;
    k->base.cell_w = 10;
    k->base.cell_h = 20;
    return &k->base;
}
