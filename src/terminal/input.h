/* input.h -- terminal byte stream to input events.
 *
 * A small VT parser.  It knows about ordinary keys, the common CSI function
 * keys, SGR mouse reports and the window-size-in-pixels reply, and ignores
 * everything else rather than guessing.  No terminal-specific sequences.
 */
#ifndef RV_INPUT_H
#define RV_INPUT_H

typedef enum {
    RV_EV_NONE = 0,
    RV_EV_KEY,        /* ch holds a Unicode codepoint  */
    RV_EV_SPECIAL,    /* ch holds one of RV_K_*        */
    RV_EV_MOUSE,
    RV_EV_PIXELSIZE,  /* reply to the window size query        */
    RV_EV_DA,         /* reply to Send Device Attributes (DA1) */
    RV_EV_NAME        /* reply to XTVERSION: the terminal names itself */
} rv_ev_kind;

enum {
    RV_K_ESC = 1, RV_K_ENTER, RV_K_TAB, RV_K_BACKSPACE,
    RV_K_UP, RV_K_DOWN, RV_K_LEFT, RV_K_RIGHT,
    RV_K_HOME, RV_K_END, RV_K_PGUP, RV_K_PGDN, RV_K_DELETE,
    RV_K_F1, RV_K_F2, RV_K_F3, RV_K_F4,
    /* Shift-Tab, which arrives as CSI Z.  Plain Tab does not appear here: it
       is the byte 0x09, indistinguishable from Ctrl-I, and is reported as
       that. */
    RV_K_BACKTAB
};

#define RV_MOD_SHIFT 1
#define RV_MOD_ALT   2
#define RV_MOD_CTRL  4

enum { RV_MOUSE_PRESS, RV_MOUSE_RELEASE, RV_MOUSE_MOVE, RV_MOUSE_WHEEL };

typedef struct {
    rv_ev_kind kind;
    int        ch;        /* codepoint, or RV_K_*          */
    int        mods;

    int        mouse_kind;
    int        button;    /* 0 left, 1 middle, 2 right     */
    int        col, row;  /* 1-based cell coordinates      */
    int        wheel;     /* +1 up, -1 down                */

    int        px_w, px_h;
    int        ok;        /* RV_EV_DA: it listed Sixel support         */
    char       text[64];  /* RV_EV_NAME: e.g. "WezTerm 20240203-..."   */
} rv_input_event;

#define RV_INPUT_BUF 256

typedef struct {
    unsigned char buf[RV_INPUT_BUF];
    int           len;
} rv_input;

void rv_input_init(rv_input *in);

/* Adds raw bytes.  Overflow drops the oldest bytes, which only happens if the
   terminal sends a sequence longer than any real one. */
void rv_input_feed(rv_input *in, const void *bytes, int n);

/* Pops one event.  Returns 1 if ev was filled, 0 if more bytes are needed. */
int rv_input_next(rv_input *in, rv_input_event *ev);

/* Called after an idle period: resolves a lone ESC that is not the start of
   a longer sequence.  Returns 1 if ev was filled. */
int rv_input_timeout(rv_input *in, rv_input_event *ev);

#endif /* RV_INPUT_H */
