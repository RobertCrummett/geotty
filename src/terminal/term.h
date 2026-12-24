/* term.h -- terminal state and the escape sequences the UI needs.
 *
 * Knows nothing about rasters; knows nothing about Windows.  Output is built
 * into an gty_buf and written in one syscall so a frame never tears.
 */
#ifndef GTY_TERM_H
#define GTY_TERM_H

#include "util/util.h"

typedef struct {
    int cols, rows;       /* character cells                              */
    int px_w, px_h;       /* text area in pixels, 0 until the reply lands */
    int cell_w, cell_h;   /* derived, with a fallback until then          */
    int cell_forced;      /* set by hand; ignore whatever the terminal says */
} gty_term;

/* The sizes assumed before a terminal has been asked: an 80x24 grid of 10x20
   cells.  The application needs them before it attaches to a terminal, because
   the shape of a screen pixel has to be known before the first view is fitted
   -- fitting first and learning the shape afterward leaves the view wrong by
   exactly the aspect it did not know about. */
void gty_term_defaults(gty_term *t);

/* Raw mode, alternate screen, cursor hidden, mouse reporting on. */
int  gty_term_init(gty_term *t);
void gty_term_shutdown(gty_term *t);

/* What init writes to the terminal, and what shutdown writes to undo it.
 *
 * Exposed so a test can check they pair up.  Every private mode init turns on
 * has to be turned off again on the way out, and forgetting one leaves the
 * user's shell with the mouse reporting into it or the cursor invisible --
 * damage that outlives the program and that nothing inside the program can
 * notice.  It is one line of code to add a mode and one line to leak it. */
const char *gty_term_enter_sequence(void);
const char *gty_term_leave_sequence(void);

/* Re-reads the cell grid.  Returns 1 if it changed. */
int  gty_term_poll_size(gty_term *t);

/* Asks the terminal for its text area in pixels; the reply arrives through
   the input parser as GTY_EV_PIXELSIZE. */
void gty_term_query_pixel_size(void);

/* Records a reply and recomputes cell_w/cell_h.  Returns 1 if they changed. */
int  gty_term_set_pixel_size(gty_term *t, int px_w, int px_h);

/* Fixes the cell size and makes the terminal's own answer stop mattering.
   For a terminal that reports the wrong size and draws what it is given --
   not for one that reports a nominal size and scales to match, where the
   reported size is the right thing to draw for and forcing the true one makes
   the picture worse.  Windows Terminal is the second kind; see
   docs/TESTING.md, which has the measurements. */
void gty_term_force_cell(gty_term *t, int cell_w, int cell_h);

/* Whether the cell size was forced rather than measured. */
int  gty_term_cell_forced(const gty_term *t);

/* What the terminal admitted to when asked. */
typedef struct {
    int answered;    /* replied to anything at all                    */
    int sixel;       /* listed Sixel among its device attributes      */
    /* The device attributes came back faster than anything could travel to a
       terminal and return -- so they are ConPTY's own answer, and describe
       ConPTY rather than the terminal.  Measured: 0.0 ms against 15-32 ms
       for a reply that travels.  It matters for what to *say*: "no Sixel in
       the device attributes" is true of the attributes and false about
       WezTerm, which implements Sixel and never saw the question. */
    int da_local;
    /* The same for the pixel-size answer, which is the one that decides how
       big the frame is drawn.  Under Windows Terminal it comes back in
       0.1 ms carrying a nominal 10x20 cell; under WezTerm and mintty it
       takes 15-25 ms and is real.  "Why is the picture soft" has this as its
       answer more often than anything else. */
    int px_local;
    int px_w, px_h;  /* text area in pixels, 0 if that went unanswered */
    /* What the terminal called itself in answer to XTVERSION, empty if it
       did not answer.  Worth having because the alternative is TERM_PROGRAM,
       and an environment variable is not a property of the terminal: it is
       inherited by every child process, so it names the terminal you were
       in, and it does not cross an ssh connection at all.  Measured through
       ConPTY: WezTerm answers "WezTerm 20240203-110809-5046fc22", Windows
       Terminal does not answer (and does not need to -- it advertises Sixel
       in its device attributes, which settles the choice anyway). */
    char name[64];
} gty_term_caps;

/* Asks what the terminal supports and waits briefly for the answers.
 *
 * DA1 goes last as a backstop: a terminal answers queries in order, so a DA1
 * reply is proof that the queries before it were seen and declined rather
 * than merely slow.  Without it, a terminal that has nothing to say is
 * indistinguishable from one that never received the question.
 *
 * On Windows that ordering does not hold, and it is worth knowing why.  ConPTY
 * answers DA1 itself, from its own screen model, in a fraction of a
 * millisecond -- so the "backstop" can arrive long before the queries it was
 * supposed to bound, and the Sixel bit in it describes ConPTY rather than the
 * terminal.  The probe therefore waits for the pixel size as well, with a
 * short grace period once DA1 is in.
 *
 * Keystrokes arriving during the probe are discarded.  It runs before the
 * first frame and normally finishes in a few milliseconds. */
void gty_term_probe(gty_term *t, gty_term_caps *caps, int timeout_ms);

void gty_term_flush(gty_buf *b);

/* Escape-sequence helpers, all appending to b. */
void gty_term_home(gty_buf *b);
void gty_term_move(gty_buf *b, int row, int col);
void gty_term_clear(gty_buf *b);
void gty_term_clear_line(gty_buf *b);
void gty_term_reset_style(gty_buf *b);
/* Swaps foreground and background, and back: the panel's cursor and its
   selection.  See the definition for why it is not a color. */
void gty_term_reverse(gty_buf *b, int on);
void gty_term_fg(gty_buf *b, int r, int g, int bl);

/* How many colors the stream may ask for.
 *
 * Truecolor is nearly universal and not quite.  tmux without RGB in its
 * terminal-overrides mangles the escape, an older console does not know it,
 * and a 256-color terminal at the end of an ssh session shows the wrong
 * color rather than none -- all of which look like a broken program rather
 * than a missing capability. */
enum { GTY_COLOR_TRUE = 0, GTY_COLOR_256, GTY_COLOR_16 };

/* Reads COLORTERM and TERM.  There is no query for this, so the environment
   is the only evidence there is; --colors overrides it. */
void gty_term_detect_colors(void);

/* Raises the depth to truecolor if `name` -- an XTVERSION reply -- is a
   terminal known to do 24-bit color without saying so in the
   environment.  Never lowers it and never overrides --colors.  Returns 1
   if it changed the depth. */
int  gty_term_colors_from_name(const char *name);

/* Whether text written to standard output should carry color.
 *
 * The honest default is a terminal test: color for a person, plain for a
 * pipe, since a script reading --help should not have to strip escapes.  Two
 * environment variables override it, and both are worth honoring because
 * both describe something no terminal test can see.
 *
 * NO_COLOR (no-color.org) is set by people for whom color is worse than
 * none -- a palette that renders one of these grays illegibly, a screen
 * reader, a terminal claiming support it does not have.  CLICOLOR_FORCE is
 * for when the pipe is not the end of the line: `geotty --help all | less -R`
 * has a terminal at the far end of it and isatty cannot know.
 *
 * NO_COLOR wins when both are set.  A contradiction between them means one
 * was inherited by accident, and of the two readings of an accident the
 * legible one is the safe one.
 *
 * This is about text.  It does not touch the picture: the raster is drawn in
 * color because there the color is the data, and --colors or --gfx is how
 * to ask for less of that. */
int  gty_term_want_color(void);
void gty_term_set_colors(int depth);
/* Non-zero when the depth came from gty_term_set_colors rather than from
   the environment -- that is, from --colors or :colors. */
int  gty_term_colors_forced(void);
int  gty_term_colors(void);

/* The nearest palette entry, and color escapes that respect the depth. */
int  gty_term_color_index(const uint8_t rgb[3]);

/* Appends at most `cols` columns of `s`, and a '>' in the last column if
   anything was left out.
 *
 * Not the same as printf's "%.*s", which counts bytes.  A file name is UTF-8
 * -- paths are UTF-8 throughout this program -- so counting bytes both
 * under-fills a line containing any accented character and, worse, can cut a
 * multi-byte sequence in half and put an incomplete one on the wire.
 *
 * One character is counted as one column.  That is wrong for the wide ones,
 * and the alternative is a wcwidth table this program does not otherwise
 * need; the failure mode is a line that stops a column or two early, which is
 * what the marker is for. */
void gty_term_put_clipped(gty_buf *b, const char *s, int cols);

/* How many columns that would take, by the same rule: one character, one
   column.  Here rather than counted again at the caller, because a caller
   that measures a string differently from the way it is written puts the
   cursor somewhere the text is not. */
int gty_term_columns(const char *s);

/* The cursor, which is hidden for the whole session except where somebody
   is typing.  A caret is not decoration there: the command line can have a
   completion's answer written after it, and without a cursor there is
   nothing to say where what you typed ends and what geotty suggested begins. */
void gty_term_cursor(gty_buf *b, int show);

/* What that entry actually looks like.  The inverse of the map above, so a
   test can ask the question that matters -- how far from what was asked for
   is what will be shown -- rather than which entry happened to be chosen. */
void gty_term_color_rgb(int index, uint8_t out[3]);
void gty_term_put_fg(gty_buf *b, const uint8_t rgb[3]);
void gty_term_put_bg(gty_buf *b, const uint8_t rgb[3]);

#endif /* GTY_TERM_H */
