/* input.h -- terminal byte stream to input events.
 *
 * A small VT parser.  It knows about ordinary keys, the common CSI function
 * keys, SGR mouse reports and the window-size-in-pixels reply, and ignores
 * everything else rather than guessing.  No terminal-specific sequences.
 */
#ifndef SC_INPUT_H
#define SC_INPUT_H

typedef enum {
    SC_EV_NONE = 0,
    SC_EV_KEY,        /* ch holds a Unicode codepoint  */
    SC_EV_SPECIAL,    /* ch holds one of SC_K_*        */
    SC_EV_MOUSE,
    SC_EV_PIXELSIZE,  /* reply to the window size query        */
    SC_EV_GRAPHICS,   /* reply to the Kitty graphics query     */
    SC_EV_DA,         /* reply to Send Device Attributes (DA1) */
    SC_EV_NAME        /* reply to XTVERSION: the terminal names itself */
} sc_ev_kind;

enum {
    SC_K_ESC = 1, SC_K_ENTER, SC_K_TAB, SC_K_BACKSPACE,
    SC_K_UP, SC_K_DOWN, SC_K_LEFT, SC_K_RIGHT,
    SC_K_HOME, SC_K_END, SC_K_PGUP, SC_K_PGDN, SC_K_DELETE,
    SC_K_F1, SC_K_F2, SC_K_F3, SC_K_F4,
    /* Shift-Tab, which arrives as CSI Z.  Plain Tab does not appear here: it
       is the byte 0x09, indistinguishable from Ctrl-I, and is reported as
       that. */
    SC_K_BACKTAB
};

#define SC_MOD_SHIFT 1
#define SC_MOD_ALT   2
#define SC_MOD_CTRL  4

enum { SC_MOUSE_PRESS, SC_MOUSE_RELEASE, SC_MOUSE_MOVE, SC_MOUSE_WHEEL };

typedef struct {
    sc_ev_kind kind;
    int        ch;        /* codepoint, or SC_K_*          */
    int        mods;

    int        mouse_kind;
    int        button;    /* 0 left, 1 middle, 2 right     */
    int        col, row;  /* 1-based cell coordinates      */
    int        wheel;     /* +1 up, -1 down                */

    int        px_w, px_h;
    int        ok;        /* SC_EV_GRAPHICS: the terminal said OK
                             SC_EV_DA:       it listed Sixel support   */
    char       text[64];  /* SC_EV_GRAPHICS: its reply, e.g. "EINVAL"
                             SC_EV_NAME:     e.g. "WezTerm 20240203-..." */
} sc_input_event;

#define SC_INPUT_BUF 256

typedef struct {
    unsigned char buf[SC_INPUT_BUF];
    int           len;
} sc_input;

void sc_input_init(sc_input *in);

/* Adds raw bytes.  Overflow drops the oldest bytes, which only happens if the
   terminal sends a sequence longer than any real one. */
void sc_input_feed(sc_input *in, const void *bytes, int n);

/* Pops one event.  Returns 1 if ev was filled, 0 if more bytes are needed. */
int sc_input_next(sc_input *in, sc_input_event *ev);

/* Called after an idle period: resolves a lone ESC that is not the start of
   a longer sequence.  Returns 1 if ev was filled. */
int sc_input_timeout(sc_input *in, sc_input_event *ev);

#endif /* SC_INPUT_H */
