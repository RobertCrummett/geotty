#include "terminal/input.h"

#include <string.h>

#include "util/util.h"

void gty_input_init(gty_input *in) { in->len = 0; }

void gty_input_feed(gty_input *in, const void *bytes, int n)
{
    const unsigned char *p = bytes;

    if (n >= GTY_INPUT_BUF) {          /* keep the tail; the head is garbage */
        p += n - GTY_INPUT_BUF;
        n = GTY_INPUT_BUF;
        in->len = 0;
    }
    if (in->len + n > GTY_INPUT_BUF) {
        int drop = in->len + n - GTY_INPUT_BUF;
        memmove(in->buf, in->buf + drop, (size_t)(in->len - drop));
        in->len -= drop;
    }
    memcpy(in->buf + in->len, p, (size_t)n);
    in->len += n;
}

static void consume(gty_input *in, int n)
{
    if (n >= in->len) {
        in->len = 0;
        return;
    }
    memmove(in->buf, in->buf + n, (size_t)(in->len - n));
    in->len -= n;
}

static void ev_special(gty_input_event *ev, int k, int mods)
{
    memset(ev, 0, sizeof *ev);
    ev->kind = GTY_EV_SPECIAL;
    ev->ch = k;
    ev->mods = mods;
}

static void ev_key(gty_input_event *ev, int cp, int mods)
{
    memset(ev, 0, sizeof *ev);
    ev->kind = GTY_EV_KEY;
    ev->ch = cp;
    ev->mods = mods;
}

/* xterm encodes modifiers as 1 + bitmask in the last CSI parameter. */
static int decode_mods(int param)
{
    int m = 0, bits = param - 1;
    if (bits <= 0) return 0;
    if (bits & 1) m |= GTY_MOD_SHIFT;
    if (bits & 2) m |= GTY_MOD_ALT;
    if (bits & 4) m |= GTY_MOD_CTRL;
    return m;
}

/* Decodes one UTF-8 character.  Returns bytes consumed, 0 if incomplete. */
static int utf8_decode(const unsigned char *p, int n, int *cp)
{
    int need, i;
    unsigned c = p[0];

    if (c < 0x80)        { *cp = (int)c; return 1; }
    else if ((c & 0xe0) == 0xc0) { need = 2; *cp = c & 0x1f; }
    else if ((c & 0xf0) == 0xe0) { need = 3; *cp = c & 0x0f; }
    else if ((c & 0xf8) == 0xf0) { need = 4; *cp = c & 0x07; }
    else                 { *cp = 0xfffd; return 1; }   /* stray continuation */

    if (n < need) return 0;
    for (i = 1; i < need; i++) {
        if ((p[i] & 0xc0) != 0x80) { *cp = 0xfffd; return i; }
        *cp = (*cp << 6) | (p[i] & 0x3f);
    }
    return need;
}

/* Parses a CSI sequence already known to start at buf[0..1] == ESC '['.
   Returns bytes consumed (0 if incomplete, and fills ev if an event results). */
static int parse_csi(gty_input *in, gty_input_event *ev, int *produced)
{
    int i = 2, np = 0, priv = 0;
    int params[8];
    /* Whether any parameter was 4, wherever it stood.
     *
       Eight are kept and a device-attributes reply runs to thirteen --
       Windows Terminal's is 61;4;6;7;14;21;22;23;24;28;32;42;52 -- with
       everything past the seventh separator overwriting the last slot.  Sixel
       is attribute 4 and was looked for among the eight, so it was found
       only when it stood in the first seven places or the very last.  Every
       reply measured so far lists it second, which is why nothing had gone
       wrong; a terminal that lists its attributes in another order would
       have been drawn in quadrants for claiming Sixel in the ninth place. */
    int four = 0;
    unsigned char final;

    *produced = 0;
    memset(params, 0, sizeof params);

    if (i < in->len && (in->buf[i] == '<' || in->buf[i] == '?' ||
                        in->buf[i] == '>')) {
        priv = in->buf[i];
        i++;
    }

    params[0] = -1;
    for (;;) {
        unsigned char c;
        if (i >= in->len) return 0;              /* need more bytes */
        c = in->buf[i];
        if (c >= '0' && c <= '9') {
            if (params[np] < 0) params[np] = 0;
            /* Saturated, not accumulated: ten digits of parameter is a
               corrupt or hostile sequence, and multiplying on regardless
               is the parser's one piece of unchecked arithmetic on bytes
               the terminal fed it.  No real parameter -- a row, a column,
               a modifier -- comes within three orders of the cap. */
            if (params[np] < 1000000)
                params[np] = params[np] * 10 + (c - '0');
            i++;
        } else if (c == ';' || c == ':') {
            if (params[np] == 4) four = 1;
            if (np < 7) np++;
            params[np] = -1;
            i++;
        } else if (c >= 0x40 && c <= 0x7e) {
            if (params[np] == 4) four = 1;
            final = c;
            i++;
            break;
        } else {
            i++;                                  /* intermediate byte */
        }
    }
    np++;
    for (int k = 0; k < np; k++)
        if (params[k] < 0) params[k] = 0;

    if (priv == '<') {                            /* SGR mouse report */
        int b = params[0], col = params[1], row = params[2];
        memset(ev, 0, sizeof *ev);
        ev->kind = GTY_EV_MOUSE;
        ev->col = col;
        ev->row = row;
        if (b & 4)  ev->mods |= GTY_MOD_SHIFT;
        if (b & 8)  ev->mods |= GTY_MOD_ALT;
        if (b & 16) ev->mods |= GTY_MOD_CTRL;
        if (b & 64) {
            ev->mouse_kind = GTY_MOUSE_WHEEL;
            ev->wheel = (b & 1) ? -1 : 1;
        } else if (b & 32) {
            ev->mouse_kind = GTY_MOUSE_MOVE;
            ev->button = b & 3;
        } else {
            ev->mouse_kind = final == 'm' ? GTY_MOUSE_RELEASE : GTY_MOUSE_PRESS;
            ev->button = b & 3;
        }
        *produced = 1;
        return i;
    }

    if (priv == '?' && final == 'c') {            /* DA1 reply */
        memset(ev, 0, sizeof *ev);
        ev->kind = GTY_EV_DA;
        /* Attribute 4 is Sixel.  Worth having: this travels as CSI, which
           survives the paths that eat APC and DCS. */
        ev->ok = four;
        *produced = 1;
        return i;
    }

    if (priv) return i;                           /* ignore other private */

    switch (final) {
    case 'A': ev_special(ev, GTY_K_UP,    decode_mods(np > 1 ? params[1] : 0)); *produced = 1; break;
    case 'B': ev_special(ev, GTY_K_DOWN,  decode_mods(np > 1 ? params[1] : 0)); *produced = 1; break;
    case 'C': ev_special(ev, GTY_K_RIGHT, decode_mods(np > 1 ? params[1] : 0)); *produced = 1; break;
    case 'D': ev_special(ev, GTY_K_LEFT,  decode_mods(np > 1 ? params[1] : 0)); *produced = 1; break;
    case 'Z': ev_special(ev, GTY_K_BACKTAB, GTY_MOD_SHIFT); *produced = 1; break;
    case 'H': ev_special(ev, GTY_K_HOME,  0); *produced = 1; break;
    case 'F': ev_special(ev, GTY_K_END,   0); *produced = 1; break;
    case 't':
        /* CSI 4 ; height ; width t -- reply to the text-area pixel query. */
        if (np >= 3 && params[0] == 4) {
            memset(ev, 0, sizeof *ev);
            ev->kind = GTY_EV_PIXELSIZE;
            ev->px_h = params[1];
            ev->px_w = params[2];
            *produced = 1;
        }
        break;
    case '~': {
        int mods = decode_mods(np > 1 ? params[1] : 0);
        int k = 0;
        switch (params[0]) {
        case 1: case 7: k = GTY_K_HOME;  break;
        case 2:         k = 0;          break;   /* Insert: unused */
        case 3:         k = GTY_K_DELETE; break;
        case 4: case 8: k = GTY_K_END;   break;
        case 5:         k = GTY_K_PGUP;  break;
        case 6:         k = GTY_K_PGDN;  break;
        default:        k = 0;          break;
        }
        if (k) { ev_special(ev, k, mods); *produced = 1; }
        break;
    }
    default: break;
    }
    return i;
}

int gty_input_next(gty_input *in, gty_input_event *ev)
{
    unsigned char c;

    while (in->len > 0) {
        c = in->buf[0];

        if (c == 0x1b) {
            if (in->len == 1) return 0;           /* ESC or a prefix */
            if (in->buf[1] == '[') {
                int produced, used = parse_csi(in, ev, &produced);
                if (used == 0) return 0;
                consume(in, used);
                if (produced) return 1;
                continue;
            }
            if (in->buf[1] == 'O') {              /* SS3: F1..F4 */
                if (in->len < 3) return 0;
                switch (in->buf[2]) {
                case 'P': ev_special(ev, GTY_K_F1, 0); break;
                case 'Q': ev_special(ev, GTY_K_F2, 0); break;
                case 'R': ev_special(ev, GTY_K_F3, 0); break;
                case 'S': ev_special(ev, GTY_K_F4, 0); break;
                default:  consume(in, 3); continue;
                }
                consume(in, 3);
                return 1;
            }
            if (in->buf[1] == 0x1b) {             /* ESC ESC: a real ESC */
                consume(in, 1);
                ev_special(ev, GTY_K_ESC, 0);
                return 1;
            }
            if (in->buf[1] == 'P' || in->buf[1] == ']' || in->buf[1] == '_') {
                /* DCS/OSC/APC: skip to ST or BEL, or wait for more. */
                for (int i = 2; i < in->len; i++) {
                    int end = 0;
                    if (in->buf[i] == 0x07) end = i + 1;
                    else if (in->buf[i] == 0x1b && i + 1 < in->len &&
                             in->buf[i + 1] == '\\') end = i + 2;
                    if (!end) continue;

                    /* The one DCS worth understanding: the XTVERSION reply,
                       ESC P > | <name> ST.  It is the terminal naming
                       itself, in answer to a question -- which is a
                       different thing from TERM_PROGRAM naming the terminal
                       somebody started this one from, and unlike an
                       environment variable it crosses an ssh connection. */
                    if (in->buf[1] == 'P' && i >= 4 && in->buf[2] == '>' &&
                        in->buf[3] == '|') {
                        int n = i - 4;

                        if (n < 0) n = 0;
                        if (n > (int)sizeof ev->text - 1)
                            n = (int)sizeof ev->text - 1;
                        memset(ev, 0, sizeof *ev);
                        ev->kind = GTY_EV_NAME;
                        memcpy(ev->text, in->buf + 4, (size_t)n);
                        ev->text[n] = 0;
                        consume(in, end);
                        return 1;
                    }
                    consume(in, end);
                    goto again;
                }
                return 0;
            }
            {   /* ESC <key> is Alt+key. */
                int cp, used = utf8_decode(in->buf + 1, in->len - 1, &cp);
                if (used == 0) return 0;
                consume(in, 1 + used);
                ev_key(ev, cp, GTY_MOD_ALT);
                return 1;
            }
        }

        if (c == '\r' || c == '\n') { consume(in, 1); ev_special(ev, GTY_K_ENTER, 0); return 1; }
        if (c == '\t')              { consume(in, 1); ev_special(ev, GTY_K_TAB, 0); return 1; }
        if (c == 0x7f || c == 0x08) { consume(in, 1); ev_special(ev, GTY_K_BACKSPACE, 0); return 1; }
        if (c < 0x20) {
            consume(in, 1);
            ev_key(ev, 'a' + (c - 1), GTY_MOD_CTRL);
            return 1;
        }

        {
            int cp, used = utf8_decode(in->buf, in->len, &cp);
            if (used == 0) return 0;
            consume(in, used);
            ev_key(ev, cp, 0);
            return 1;
        }

    again:
        continue;
    }
    return 0;
}

int gty_input_timeout(gty_input *in, gty_input_event *ev)
{
    if (in->len == 1 && in->buf[0] == 0x1b) {
        consume(in, 1);
        ev_special(ev, GTY_K_ESC, 0);
        return 1;
    }
    return 0;
}
