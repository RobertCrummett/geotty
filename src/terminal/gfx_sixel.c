/* gfx_sixel.c -- Sixel graphics backend.
 *
 * Sixel is carried in a DCS sequence rather than the APC that Kitty graphics
 * uses, which is why it exists here: on Windows a console program's output
 * passes through ConPTY, and ConPTY forwards DCS where it does not forward
 * APC.  So this is often the only way to put real pixels in a Windows
 * terminal, even one that implements Kitty graphics perfectly.
 *
 * The format is palette-based and organised in bands of six pixel rows -- one
 * character carries six vertical pixels of one colour, whence the name.  Two
 * consequences shape the code below:
 *
 *   - a frame must be reduced to at most 256 colours, and
 *   - each band is emitted once per colour that appears in it.
 *
 * Neither is a problem for this application.  A frame comes from a 256-entry
 * colormap plus a few fixed colours, so an exact palette almost always fits,
 * and a colour occupies a narrow span of any given band, so tracking that span
 * keeps the per-colour passes cheap.
 */

#include "terminal/gfx.h"

#include <string.h>

#define MAXCOL   256        /* palette entries the format allows us      */
#define HASHSIZE 1024       /* power of two, comfortably over MAXCOL     */

/* Channel levels tried in turn until the frame fits the palette.  The last
   entry cannot fail: 6*6*6 = 216 distinct colours, under the limit. */
static const int LEVELS[] = { 101, 64, 48, 32, 24, 16, 12, 8, 6 };
#define NLEVELS ((int)(sizeof LEVELS / sizeof LEVELS[0]))

/* One column of one band, for a single colour: which of the six rows that
   colour occupies there. */
typedef struct {
    int     x;
    uint8_t c, bits;
} sxent;

typedef struct {
    rv_gfx  base;

    uint8_t pal[MAXCOL][3];     /* palette, already in sixel's 0..100 units */
    int     npal;

    uint8_t *idx;               /* palette index per pixel */
    size_t   idx_cap;

    uint32_t hash[HASHSIZE];    /* key + 1, so 0 means empty */
    uint8_t  hval[HASHSIZE];

    sxent   *ent;               /* this band's (column, colour) entries */
    sxent   *sorted;            /* the same, grouped by colour */
    size_t   ent_cap;
    int      count[MAXCOL];     /* entries per colour, for the counting sort */
    int      start[MAXCOL];

    char    *line;              /* one colour's row, before it is appended */
    size_t   line_cap;
} sixel;

/* 0..255 to sixel's 0..100, via one of the coarser grids when the frame has
   more colours than the format can carry. */
static unsigned quantise(unsigned v, int levels)
{
    unsigned step = (unsigned)levels - 1;
    unsigned q = (v * step + 127) / 255;      /* nearest level */
    return (q * 100 + step / 2) / step;       /* back to 0..100 */
}

/* Fills s->pal and s->idx.  Returns 0 on success; it only fails if the image
   is empty, since the coarsest grid always fits. */
static int build_palette(sixel *s, const uint8_t *rgb, int w, int h)
{
    size_t n = (size_t)w * (size_t)h;

    if (n == 0) return -1;
    if (n > s->idx_cap) {
        s->idx = rv_xrealloc(s->idx, n);
        s->idx_cap = n;
    }

    for (int li = 0; li < NLEVELS; li++) {
        int levels = LEVELS[li];
        uint8_t  qlut[256];
        int ok = 1;

        /* Three divisions per pixel is three too many at a million pixels a
           frame, and there are only 256 possible inputs. */
        for (int v = 0; v < 256; v++) qlut[v] = (uint8_t)quantise((unsigned)v, levels);

        memset(s->hash, 0, sizeof s->hash);
        s->npal = 0;

        /* Every pixel goes through the hash, with no fast path for a repeat
           of the previous colour.  There used to be one, and removing it made
           this 15% faster: 6.2 ms a frame to 5.3 at 1200x580, with byte
           identical output.  Remembering the last colour is a loop-carried
           dependency, and the chain it sits in -- three table lookups, a
           multiply, then a dependent load from the hash -- is long enough
           that serialising the iterations costs more than the branch saves.
           Without it the iterations are independent and overlap.

           It is not free everywhere: on a view magnified far enough that one
           sample covers twenty pixels, the run cache was worth 1.2 ms against
           1.5.  But that case is already four times cheaper than this one, so
           the trade improves the frame that was near the budget and slightly
           worsens one that was never near it.  Both figures measured; neither
           was what I expected before measuring, which is the reason for the
           comment.  */
        for (size_t i = 0; i < n && ok; i++) {
            const uint8_t *p = rgb + i * 3;
            uint32_t key = ((uint32_t)qlut[p[0]] << 16) |
                           ((uint32_t)qlut[p[1]] << 8) |
                            (uint32_t)qlut[p[2]];
            uint32_t probe;

            probe = (key * 2654435761u) & (HASHSIZE - 1);
            for (;;) {
                if (s->hash[probe] == 0) {
                    if (s->npal >= MAXCOL) { ok = 0; break; }
                    s->hash[probe] = key + 1;
                    s->hval[probe] = (uint8_t)s->npal;
                    s->pal[s->npal][0] = (uint8_t)(key >> 16);
                    s->pal[s->npal][1] = (uint8_t)((key >> 8) & 0xff);
                    s->pal[s->npal][2] = (uint8_t)(key & 0xff);
                    s->npal++;
                    break;
                }
                if (s->hash[probe] == key + 1) break;
                probe = (probe + 1) & (HASHSIZE - 1);
            }
            if (!ok) break;

            s->idx[i] = s->hval[probe];
        }

        if (ok) return 0;
    }
    return -1;      /* unreachable: the last grid holds 216 colours */
}

/* A colour's row is built into a scratch line and appended in one go.  Going
   through rv_buf per character, and through printf per run, dominated the
   encode time when this was measured. */
static char *put_uint(char *p, unsigned v)
{
    char tmp[12];
    int n = 0;

    do { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n > 0) *p++ = tmp[--n];
    return p;
}

static char *put_run(char *p, int count, unsigned char ch)
{
    if (count <= 0) return p;
    if (count < 4) {                  /* "!4x" is no shorter than "xxxx" */
        while (count-- > 0) *p++ = (char)ch;
        return p;
    }
    *p++ = '!';
    p = put_uint(p, (unsigned)count);
    *p++ = (char)ch;
    return p;
}

static void grow_scratch(sixel *s, int w)
{
    /* A column contributes at most six entries, one per row of the band. */
    size_t need = (size_t)w * 6;

    if (need > s->ent_cap) {
        s->ent    = rv_xrealloc(s->ent, need * sizeof *s->ent);
        s->sorted = rv_xrealloc(s->sorted, need * sizeof *s->sorted);
        s->ent_cap = need;
    }
    /* Worst case for a row: every column emitted singly, plus the run
       markers, plus the leading '$' and '#nnn'. */
    if ((size_t)(2 * w + 64) > s->line_cap) {
        s->line_cap = (size_t)(2 * w + 64);
        s->line = rv_xrealloc(s->line, s->line_cap);
    }
}

static void sixel_viewport(rv_gfx *g, int cols, int rows, int *w, int *h)
{
    *w = cols * (g->cell_w > 0 ? g->cell_w : 1);
    *h = rows * (g->cell_h > 0 ? g->cell_h : 1);
}

static void sixel_draw(rv_gfx *g, rv_buf *out, const uint8_t *rgb, int w, int h)
{
    sixel *s = (sixel *)g;
    int bands;

    if (build_palette(s, rgb, w, h) != 0) return;
    grow_scratch(s, w);
    bands = (h + 5) / 6;

    /* P2=1 leaves unwritten pixels alone rather than painting a background;
       every pixel here is written, so nothing shows through.  The raster
       attributes give square pixels and the exact size, which saves the
       terminal from guessing. */
    rv_buf_reserve(out, (size_t)w * (size_t)bands + (size_t)s->npal * 24 + 128);
    rv_gfx_show_cursor(out);
    rv_buf_printf(out, "\x1bP0;1;0q\"1;1;%d;%d", w, h);

    for (int i = 0; i < s->npal; i++)
        rv_buf_printf(out, "#%d;2;%d;%d;%d", i,
                      s->pal[i][0], s->pal[i][1], s->pal[i][2]);

    for (int b = 0; b < bands; b++) {
        int y0 = b * 6;
        int rows = (y0 + 6 < h ? y0 + 6 : h) - y0;
        int nent = 0, first_colour = 1;

        memset(s->count, 0, sizeof s->count);

        /* One entry per (column, colour), rather than a mask covering every
           column.  A colour's span can stretch across most of a band while
           the colour itself appears in only a few columns, and scanning the
           whole span once per colour was where the time went. */
        for (int x = 0; x < w; x++) {
            const uint8_t *cp = s->idx + (size_t)y0 * w + x;
            int c0 = cp[0], uniform = 1;

            for (int k = 1; k < rows; k++)
                if (cp[(size_t)k * w] != c0) { uniform = 0; break; }

            if (uniform) {
                s->ent[nent].x = x;
                s->ent[nent].c = (uint8_t)c0;
                s->ent[nent].bits = (uint8_t)((1u << rows) - 1);
                nent++;
                s->count[c0]++;
            } else {
                /* At most six colours in a column, so a linear merge is the
                   cheapest way to collect each one's bits. */
                int lc[6], lb[6], nl = 0;
                for (int k = 0; k < rows; k++) {
                    int c = cp[(size_t)k * w], j;
                    for (j = 0; j < nl; j++) if (lc[j] == c) break;
                    if (j == nl) { lc[nl] = c; lb[nl] = 0; nl++; }
                    lb[j] |= 1 << k;
                }
                for (int j = 0; j < nl; j++) {
                    s->ent[nent].x = x;
                    s->ent[nent].c = (uint8_t)lc[j];
                    s->ent[nent].bits = (uint8_t)lb[j];
                    nent++;
                    s->count[lc[j]]++;
                }
            }
        }

        /* Counting sort by colour.  It is stable and entries were appended
           with x increasing, so each colour comes out already in x order. */
        {
            int acc = 0;
            for (int c = 0; c < s->npal; c++) {
                s->start[c] = acc;
                acc += s->count[c];
            }
        }
        for (int i = 0; i < nent; i++)
            s->sorted[s->start[s->ent[i].c]++] = s->ent[i];

        for (int c = 0, base = 0; c < s->npal; base += s->count[c], c++) {
            const sxent *e = s->sorted + base;
            int n = s->count[c];
            int run = 0, prev = -1;
            unsigned char cur = 0;
            char *p = s->line;

            if (!n) continue;
            if (!first_colour) *p++ = '$';   /* back to the left margin */
            first_colour = 0;
            *p++ = '#';
            p = put_uint(p, (unsigned)c);

            for (int i = 0; i < n; i++) {
                unsigned char ch = (unsigned char)(0x3f + e[i].bits);
                int gap = e[i].x - prev - 1;

                if (gap > 0) {                 /* columns this colour skips */
                    p = put_run(p, run, cur);
                    run = 0;
                    p = put_run(p, gap, '?');
                }
                if (run && ch == cur) {
                    run++;
                } else {
                    p = put_run(p, run, cur);
                    cur = ch;
                    run = 1;
                }
                prev = e[i].x;
            }
            p = put_run(p, run, cur);
            rv_buf_append(out, s->line, (size_t)(p - s->line));
        }

        if (b + 1 < bands) rv_buf_puts(out, "-");
    }

    rv_buf_puts(out, "\x1b\\");
    rv_gfx_hide_cursor(out);
}

static void sixel_clear(rv_gfx *g, rv_buf *out)
{
    RV_UNUSED(g);
    rv_buf_puts(out, "\x1b[0m\x1b[2J");
}

static void sixel_destroy(rv_gfx *g)
{
    sixel *s = (sixel *)g;
    free(s->idx);
    free(s->ent);
    free(s->sorted);
    free(s->line);
    free(s);
}

rv_gfx *rv_gfx_sixel_create(void)
{
    sixel *s = rv_xcalloc(1, sizeof *s);
    s->base.name = "sixel";
    s->base.viewport = sixel_viewport;
    s->base.draw = sixel_draw;
    s->base.clear = sixel_clear;
    s->base.destroy = sixel_destroy;
    s->base.cell_w = 10;
    s->base.cell_h = 20;
    return &s->base;
}
