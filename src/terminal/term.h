/* term.h -- terminal state and the escape sequences the UI needs.
 *
 * Knows nothing about rasters; knows nothing about Windows.  Output is built
 * into an sc_buf and written in one syscall so a frame never tears.
 */
#ifndef SC_TERM_H
#define SC_TERM_H

#include "util/util.h"

typedef struct {
    int cols, rows;       /* character cells                              */
    int px_w, px_h;       /* text area in pixels, 0 until the reply lands */
    int cell_w, cell_h;   /* derived, with a fallback until then          */
} sc_term;

/* Raw mode, alternate screen, cursor hidden, mouse reporting on. */
int  sc_term_init(sc_term *t);
void sc_term_shutdown(sc_term *t);

/* Re-reads the cell grid.  Returns 1 if it changed. */
int  sc_term_poll_size(sc_term *t);

/* Asks the terminal for its text area in pixels; the reply arrives through
   the input parser as SC_EV_PIXELSIZE. */
void sc_term_query_pixel_size(void);

/* Records a reply and recomputes cell_w/cell_h.  Returns 1 if they changed. */
int  sc_term_set_pixel_size(sc_term *t, int px_w, int px_h);

void sc_term_flush(sc_buf *b);

/* Escape-sequence helpers, all appending to b. */
void sc_term_home(sc_buf *b);
void sc_term_move(sc_buf *b, int row, int col);
void sc_term_clear(sc_buf *b);
void sc_term_clear_line(sc_buf *b);
void sc_term_reset_style(sc_buf *b);
void sc_term_fg(sc_buf *b, int r, int g, int bl);
void sc_term_bg(sc_buf *b, int r, int g, int bl);

#endif /* SC_TERM_H */
