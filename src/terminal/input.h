/* input.h -- terminal byte stream to input events.
 *
 * A small VT parser.  It knows about ordinary keys, the common CSI function
 * keys, SGR mouse reports and the window-size-in-pixels reply, and ignores
 * everything else rather than guessing.  No terminal-specific sequences.
 */
#ifndef GTY_INPUT_H
#define GTY_INPUT_H

typedef enum {
    GTY_EV_NONE = 0,
    GTY_EV_KEY,        /* ch holds a Unicode codepoint  */
    GTY_EV_SPECIAL,    /* ch holds one of GTY_K_*        */
    GTY_EV_MOUSE,
    GTY_EV_PIXELSIZE,  /* reply to the window size query        */
    GTY_EV_DA,         /* reply to Send Device Attributes (DA1) */
    GTY_EV_NAME        /* reply to XTVERSION: the terminal names itself */
} gty_ev_kind;

enum {
    GTY_K_ESC = 1, GTY_K_ENTER, GTY_K_TAB, GTY_K_BACKSPACE,
    GTY_K_UP, GTY_K_DOWN, GTY_K_LEFT, GTY_K_RIGHT,
    GTY_K_HOME, GTY_K_END, GTY_K_PGUP, GTY_K_PGDN, GTY_K_DELETE,
    GTY_K_F1, GTY_K_F2, GTY_K_F3, GTY_K_F4,
    /* Shift-Tab, which arrives as CSI Z.  Plain Tab does not appear here: it
       is the byte 0x09, indistinguishable from Ctrl-I, and is reported as
       that. */
    GTY_K_BACKTAB
};

#define GTY_MOD_SHIFT 1
#define GTY_MOD_ALT   2
#define GTY_MOD_CTRL  4

enum { GTY_MOUSE_PRESS, GTY_MOUSE_RELEASE, GTY_MOUSE_MOVE, GTY_MOUSE_WHEEL };

typedef struct {
    gty_ev_kind kind;
    int        ch;        /* codepoint, or GTY_K_*          */
    int        mods;

    int        mouse_kind;
    int        button;    /* 0 left, 1 middle, 2 right     */
    int        col, row;  /* 1-based cell coordinates      */
    int        wheel;     /* +1 up, -1 down                */

    int        px_w, px_h;
    int        ok;        /* GTY_EV_DA: it listed Sixel support         */
    char       text[64];  /* GTY_EV_NAME: e.g. "WezTerm 20240203-..."   */
} gty_input_event;

#define GTY_INPUT_BUF 256

typedef struct {
    unsigned char buf[GTY_INPUT_BUF];
    int           len;
} gty_input;

void gty_input_init(gty_input *in);

/* Adds raw bytes.  Overflow drops the oldest bytes, which only happens if the
   terminal sends a sequence longer than any real one. */
void gty_input_feed(gty_input *in, const void *bytes, int n);

/* Pops one event.  Returns 1 if ev was filled, 0 if more bytes are needed. */
int gty_input_next(gty_input *in, gty_input_event *ev);

/* Called after an idle period: resolves a lone ESC that is not the start of
   a longer sequence.  Returns 1 if ev was filled. */
int gty_input_timeout(gty_input *in, gty_input_event *ev);

#endif /* GTY_INPUT_H */
