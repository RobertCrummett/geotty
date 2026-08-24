#include "terminal/term.h"

#include <string.h>

#include "platform/platform.h"
#include "terminal/gfx.h"
#include "terminal/input.h"

/* Used until the terminal answers the pixel-size query.  A wrong guess only
   affects the aspect ratio of the first frame. */
#define FALLBACK_CELL_W 10
#define FALLBACK_CELL_H 20

/* Autowrap has to be off.  A status line longer than the window would
   otherwise wrap at the bottom row, and wrapping on the bottom row scrolls the
   alternate screen -- once per frame, so the display marches upwards and fills
   with old status lines.  It only shows up in a window narrow enough for a
   line to overflow, which is why a maximised terminal looks fine. */
static const char ENTER_SEQ[] =
    "\x1b[?1049h"   /* alternate screen        */
    "\x1b[?25l"     /* hide cursor             */
    "\x1b[?7l"      /* no autowrap             */
    "\x1b[?1000h"   /* mouse: button events    */
    "\x1b[?1002h"   /* mouse: drag reporting   */
    "\x1b[?1006h"   /* mouse: SGR coordinates  */
    "\x1b[2J";

static const char LEAVE_SEQ[] =
    "\x1b[?1006l\x1b[?1002l\x1b[?1000l"
    "\x1b[?7h"
    "\x1b[?25h"
    "\x1b[0m"
    "\x1b[?1049l";

static void raw_write(const char *s, size_t n) { sc_console_write(s, n); }

static void cleanup_hook(void) { raw_write(LEAVE_SEQ, sizeof LEAVE_SEQ - 1); sc_console_restore(); }

int sc_term_init(sc_term *t)
{
    if (sc_console_init() != 0) return -1;
    t->px_w = t->px_h = 0;
    t->cell_w = FALLBACK_CELL_W;
    t->cell_h = FALLBACK_CELL_H;
    sc_console_size(&t->cols, &t->rows);
    raw_write(ENTER_SEQ, sizeof ENTER_SEQ - 1);
    sc_fatal_set_cleanup(cleanup_hook);
    return 0;
}

void sc_term_shutdown(sc_term *t)
{
    SC_UNUSED(t);
    sc_fatal_set_cleanup(NULL);
    raw_write(LEAVE_SEQ, sizeof LEAVE_SEQ - 1);
    sc_console_restore();
}

int sc_term_poll_size(sc_term *t)
{
    int cols, rows;

    sc_console_size(&cols, &rows);
    if (cols == t->cols && rows == t->rows) return 0;
    t->cols = cols;
    t->rows = rows;
    /* The pixel size is stale now; ask again and keep the old cell size in
       the meantime so the next frame is still roughly right. */
    sc_term_query_pixel_size();
    return 1;
}

void sc_term_query_pixel_size(void)
{
    static const char q[] = "\x1b[14t";
    raw_write(q, sizeof q - 1);
}

int sc_term_set_pixel_size(sc_term *t, int px_w, int px_h)
{
    int cw, ch;

    if (px_w <= 0 || px_h <= 0 || t->cols <= 0 || t->rows <= 0) return 0;
    cw = px_w / t->cols;
    ch = px_h / t->rows;
    if (cw < 2 || ch < 2) return 0;
    t->px_w = px_w;
    t->px_h = px_h;
    if (cw == t->cell_w && ch == t->cell_h) return 0;
    t->cell_w = cw;
    t->cell_h = ch;
    return 1;
}

void sc_term_probe(sc_term *t, sc_term_caps *caps, int timeout_ms)
{
    sc_buf    q;
    sc_input  in;
    uint64_t  deadline;
    int       done = 0;

    memset(caps, 0, sizeof *caps);
    memset(&q, 0, sizeof q);
    sc_input_init(&in);

    sc_gfx_kitty_query(&q);
    sc_buf_puts(&q, "\x1b[14t");        /* text area in pixels */
    sc_buf_puts(&q, "\x1b[c");          /* DA1: the backstop   */
    sc_term_flush(&q);
    sc_buf_free(&q);

    deadline = sc_time_ns() + (uint64_t)timeout_ms * 1000000ull;
    while (!done) {
        char bytes[256];
        sc_input_event ev;
        uint64_t now = sc_time_ns();
        int n;

        if (now >= deadline) break;
        n = sc_console_read(bytes, sizeof bytes,
                            (int)((deadline - now) / 1000000ull) + 1);
        if (n <= 0) continue;
        sc_input_feed(&in, bytes, n);
        while (sc_input_next(&in, &ev)) {
            if (ev.kind == SC_EV_GRAPHICS) {
                caps->graphics = ev.ok;
            } else if (ev.kind == SC_EV_PIXELSIZE) {
                caps->px_w = ev.px_w;
                caps->px_h = ev.px_h;
                sc_term_set_pixel_size(t, ev.px_w, ev.px_h);
            } else if (ev.kind == SC_EV_DA) {
                caps->answered = 1;
                caps->sixel = ev.ok;
                done = 1;
                break;
            }
        }
    }
}

void sc_term_flush(sc_buf *b)
{
    if (b->len) raw_write(b->data, b->len);
    sc_buf_clear(b);
}

void sc_term_home(sc_buf *b)       { sc_buf_puts(b, "\x1b[H"); }
void sc_term_clear(sc_buf *b)      { sc_buf_puts(b, "\x1b[2J"); }
void sc_term_clear_line(sc_buf *b) { sc_buf_puts(b, "\x1b[K"); }
void sc_term_reset_style(sc_buf *b){ sc_buf_puts(b, "\x1b[0m"); }

void sc_term_move(sc_buf *b, int row, int col)
{
    sc_buf_printf(b, "\x1b[%d;%dH", row, col);
}

void sc_term_fg(sc_buf *b, int r, int g, int bl)
{
    sc_buf_printf(b, "\x1b[38;2;%d;%d;%dm", r, g, bl);
}

void sc_term_bg(sc_buf *b, int r, int g, int bl)
{
    sc_buf_printf(b, "\x1b[48;2;%d;%d;%dm", r, g, bl);
}
