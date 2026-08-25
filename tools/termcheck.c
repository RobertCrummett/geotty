/* termcheck.c -- interactive check of the terminal layer.
 *
 * The one part of scintilla that cannot be tested without a terminal is the
 * terminal.  This tool exercises raw mode, the pixel-size query, both
 * graphics backends and the input decoder, and reports what it sees, so a
 * problem can be pinned on the protocol rather than guessed at.
 *
 * Run it inside the terminal you care about:
 *
 *     build\termcheck.exe
 *     build\termcheck.exe --gfx ansi
 */

#include <stdio.h>
#include <string.h>

#include "platform/platform.h"
#include "terminal/gfx.h"
#include "terminal/input.h"
#include "terminal/term.h"
#include "util/util.h"

/* A pattern that says something useful at any resolution.
 *
 * Colour bars across the top, then a wedge of checkerboards whose squares
 * halve from left to right, then a one-pixel border.  A fixed fine check was
 * the wrong test for the text backends: at 2x3 pixels per character cell a
 * four-pixel square cannot survive, so the pattern looked broken when the
 * backend was working exactly as well as it can.  The wedge instead shows
 * where each backend stops resolving, which is the thing worth knowing. */
static const int CHECK_SIZES[] = { 16, 8, 4, 2, 1 };
#define NCHECKS ((int)(sizeof CHECK_SIZES / sizeof CHECK_SIZES[0]))

static void test_pattern(uint8_t *rgb, int w, int h)
{
    static const uint8_t BAR[8][3] = {
        {255, 255, 255}, {255, 255, 0}, {0, 255, 255}, {0, 255, 0},
        {255, 0, 255},   {255, 0, 0},   {0, 0, 255},   {30, 30, 30},
    };
    int bar_h = h / 4 > 0 ? h / 4 : 1;

    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint8_t *p = rgb + ((size_t)y * w + x) * 3;

            if (y < bar_h) {
                const uint8_t *c = BAR[(x * 8) / (w > 0 ? w : 1) % 8];
                p[0] = c[0]; p[1] = c[1]; p[2] = c[2];
            } else {
                int band = (x * NCHECKS) / (w > 0 ? w : 1);
                int size = CHECK_SIZES[band < NCHECKS ? band : NCHECKS - 1];
                int on = ((x / size) + ((y - bar_h) / size)) & 1;
                if (on) { p[0] = 200; p[1] = 200; p[2] = 200; }
                else    { p[0] = 25;  p[1] = 25;  p[2] = 35;  }
            }
            /* Border: if any edge is missing, the image is being clipped. */
            if (x == 0 || y == 0 || x == w - 1 || y == h - 1) {
                p[0] = 255; p[1] = 80; p[2] = 0;
            }
        }
    }
}

static const char *special_name(int k)
{
    switch (k) {
    case SC_K_ESC: return "ESC";      case SC_K_ENTER: return "ENTER";
    case SC_K_TAB: return "TAB";      case SC_K_BACKSPACE: return "BACKSPACE";
    case SC_K_UP: return "UP";        case SC_K_DOWN: return "DOWN";
    case SC_K_LEFT: return "LEFT";    case SC_K_RIGHT: return "RIGHT";
    case SC_K_HOME: return "HOME";    case SC_K_END: return "END";
    case SC_K_PGUP: return "PGUP";    case SC_K_PGDN: return "PGDN";
    case SC_K_DELETE: return "DELETE";
    case SC_K_F1: return "F1";        case SC_K_F2: return "F2";
    case SC_K_F3: return "F3";        case SC_K_F4: return "F4";
    default: return "?";
    }
}

static void describe(char *out, int outsz, const sc_input_event *ev)
{
    char mods[16];

    mods[0] = 0;
    if (ev->mods & SC_MOD_CTRL)  strcat(mods, "C-");
    if (ev->mods & SC_MOD_ALT)   strcat(mods, "M-");
    if (ev->mods & SC_MOD_SHIFT) strcat(mods, "S-");

    switch (ev->kind) {
    case SC_EV_KEY:
        if (ev->ch < 0x80 && ev->ch > 0x20)
            snprintf(out, (size_t)outsz, "key %s%c", mods, ev->ch);
        else
            snprintf(out, (size_t)outsz, "key %sU+%04X", mods, ev->ch);
        break;
    case SC_EV_SPECIAL:
        snprintf(out, (size_t)outsz, "key %s%s", mods, special_name(ev->ch));
        break;
    case SC_EV_MOUSE: {
        static const char *k[] = { "press", "release", "move", "wheel" };
        snprintf(out, (size_t)outsz, "mouse %s%s btn%d at %d,%d wheel %d",
                 mods, k[ev->mouse_kind & 3], ev->button, ev->col, ev->row,
                 ev->wheel);
        break;
    }
    case SC_EV_PIXELSIZE:
        snprintf(out, (size_t)outsz, "reply: text area %dx%d px",
                 ev->px_w, ev->px_h);
        break;
    case SC_EV_GRAPHICS:
        snprintf(out, (size_t)outsz, "graphics reply: %s", ev->text);
        break;
    case SC_EV_DA:
        snprintf(out, (size_t)outsz, "reply: device attributes");
        break;
    default:
        snprintf(out, (size_t)outsz, "?");
        break;
    }
}

int main(int argc, char **argv)
{
    sc_term term;
    sc_term_caps caps;
    sc_gfx *gfx;
    sc_input in;
    sc_buf out;
    uint8_t *rgb = NULL;
    int rgb_w = 0, rgb_h = 0;
    const char *gfx_name = NULL;
    /* Every input decoded, kept so that a script can read what the terminal
       actually sent rather than a photograph of it.  Sixteen is more than any
       check needs and less than a scroll of noise. */
    const char *report_path = NULL;
    char        seen[16][128];
    int         nseen = 0;
    char last[128] = "(press keys; q quits)";
    char draw_reply[64] = "(none yet)";
    int quit = 0, replied = 0, frames = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--gfx") == 0 && i + 1 < argc) gfx_name = argv[++i];
        else if (strcmp(argv[i], "--report") == 0 && i + 1 < argc)
            report_path = argv[++i];
        else if (strcmp(argv[i], "--help") == 0) {
            puts("usage: termcheck "
                 "[--gfx kitty|sixel|iterm|sextant|quadrant|ansi] "
                 "[--report FILE]");
            puts("");
            puts("  --report FILE  writes the cell size, the terminal's name");
            puts("                 and every input it decoded, so a script");
            puts("                 can check the mouse and the keyboard");
            puts("                 without a photograph.");
            return 0;
        }
    }

    /* Also from the environment, because that is the one channel that
       survives being passed through `cmd /c` inside a terminal launcher: a
       quoted path as an argument comes out the far side with its quotes
       nested and the program never starts.  matrix.ps1 already hands
       SCINTILLA_LOG down the same way. */
    if (!report_path) {
        const char *e = getenv("SCINTILLA_TERMCHECK_REPORT");
        if (e && *e) report_path = e;
    }

    gfx = sc_gfx_create(gfx_name);
    if (!gfx) {
        fprintf(stderr, "termcheck: unknown backend %s\n", gfx_name);
        return 2;
    }

    if (sc_term_init(&term) != 0) {
        fprintf(stderr, "termcheck: stdin/stdout is not a terminal.\n"
                        "Run this directly in the terminal you want to test.\n");
        return 1;
    }
    memset(&out, 0, sizeof out);
    sc_input_init(&in);

    /* Ask first, then draw.  termcheck deliberately does not switch backend on
       the answer the way rv does: the point here is to show what the terminal
       said, not to paper over it. */
    sc_term_probe(&term, &caps, 500);
    replied = caps.px_w > 0;

    /* Let the terminal complain about the real draws too.  If the query said
       yes but nothing appears, the reason arrives here instead of being
       swallowed. */
    sc_gfx_kitty_set_verbose(gfx, 1);

    while (!quit) {
        char bytes[1024];
        sc_input_event ev;
        int n, w, h, img_rows = term.rows - 5;

        if (img_rows < 1) img_rows = 1;
        if (!gfx->fixed_cell) {
            gfx->cell_w = term.cell_w;
            gfx->cell_h = term.cell_h;
        }
        gfx->viewport(gfx, term.cols, img_rows, &w, &h);
        if (w != rgb_w || h != rgb_h) {
            rgb = sc_xrealloc(rgb, (size_t)w * h * 3);
            rgb_w = w;
            rgb_h = h;
            test_pattern(rgb, w, h);
        }

        sc_buf_clear(&out);
        sc_term_home(&out);
        gfx->draw(gfx, &out, rgb, rgb_w, rgb_h);

        sc_term_move(&out, term.rows - 4, 1);
        sc_term_reset_style(&out);
        sc_term_clear_line(&out);
        sc_buf_printf(&out, "%-7s  %dx%d cells  cell %dx%d  image %dx%d  f%d",
                      gfx->name, term.cols, term.rows, term.cell_w, term.cell_h,
                      rgb_w, rgb_h, frames);
        /* A payload that never fully left the process would look exactly like
           a terminal that ignored it, so say which one happened. */
        if (sc_console_write_dropped())
            sc_buf_printf(&out, "  DROPPED %llu bytes",
                          (unsigned long long)sc_console_write_dropped());
        sc_term_move(&out, term.rows - 3, 1);
        sc_term_clear_line(&out);
        sc_buf_printf(&out, "kitty %-9s sixel %-3s  px-size %-24s %.16s",
                      caps.graphics ? "yes"
                                    : (caps.answered ? "no" : "no reply"),
                      caps.sixel ? "yes" : "no",
                      replied ? "yes" : "no (guessing cell size)",
                      caps.name[0] ? caps.name : "unnamed");
        sc_term_move(&out, term.rows - 2, 1);
        sc_term_clear_line(&out);
        sc_buf_printf(&out, "last image reply: %s", draw_reply);
        sc_term_move(&out, term.rows - 1, 1);
        sc_term_clear_line(&out);
        sc_buf_printf(&out, "last input: %s", last);
        sc_term_move(&out, term.rows, 1);
        sc_term_clear_line(&out);
        sc_buf_puts(&out, "expect: orange border, 8 bars, checks halving "
                          "16-8-4-2-1 left to right.  g backend, q quit.");
        sc_term_flush(&out);
        frames++;

        n = sc_console_read(bytes, sizeof bytes, 50);
        if (n > 0) {
            sc_input_feed(&in, bytes, n);
            while (sc_input_next(&in, &ev)) {
                /* A per-frame graphics reply has its own line; it must not
                   push the user's own keystrokes off the input line. */
                if (ev.kind != SC_EV_GRAPHICS) {
                    describe(last, sizeof last, &ev);
                    if (nseen < (int)(sizeof seen / sizeof seen[0]))
                        snprintf(seen[nseen++], sizeof seen[0], "%s", last);
                }
                if (ev.kind == SC_EV_PIXELSIZE) {
                    replied = 1;
                    sc_term_set_pixel_size(&term, ev.px_w, ev.px_h);
                }
                if (ev.kind == SC_EV_GRAPHICS)
                    snprintf(draw_reply, sizeof draw_reply, "%s", ev.text);
                /* Cycling in one run is the quickest way to find out which
                   protocol actually reaches this terminal. */
                if (ev.kind == SC_EV_KEY && ev.ch == 'g') {
                    /* From the factory rather than a copy of its list, so a
                       new backend joins the cycle by existing. */
                    int NN;
                    const char *const *NAMES = sc_gfx_names(&NN);
                    sc_gfx *ng;
                    int cur = 0;
                    for (int j = 0; j < NN; j++)
                        if (strcmp(gfx->name, NAMES[j]) == 0) cur = j;
                    ng = sc_gfx_create(NAMES[(cur + 1) % NN]);
                    sc_buf_clear(&out);
                    gfx->clear(gfx, &out);
                    sc_term_flush(&out);
                    gfx->destroy(gfx);
                    gfx = ng;
                    sc_gfx_kitty_set_verbose(gfx, 1);
                    snprintf(draw_reply, sizeof draw_reply, "(none yet)");
                    rgb_w = rgb_h = 0;      /* force the pattern to be rebuilt */
                }
                if (ev.kind == SC_EV_KEY && (ev.ch == 'q' || ev.ch == 'Q'))
                    quit = 1;
                if (ev.kind == SC_EV_KEY && ev.ch == 'c' &&
                    (ev.mods & SC_MOD_CTRL))
                    quit = 1;
            }
        } else if (sc_input_timeout(&in, &ev)) {
            describe(last, sizeof last, &ev);
        }
        sc_term_poll_size(&term);
    }

    sc_buf_clear(&out);
    gfx->clear(gfx, &out);
    sc_term_flush(&out);
    gfx->destroy(gfx);
    sc_term_shutdown(&term);
    sc_buf_free(&out);
    free(rgb);

    printf("termcheck: %d frames, cell size %dx%d px, pixel query %s\n",
           frames, term.cell_w, term.cell_h,
           replied ? "answered" : "unanswered");
    printf("kitty graphics: %s\n",
           caps.graphics
               ? "supported"
               : (caps.answered
                      ? "not supported here, or stripped before reaching the "
                        "terminal -- run with --gfx ansi"
                      : "no reply to any query"));
    /* The terminal's own name, which is the one fact here that survives being
       pasted into a bug report: an environment variable describes the machine
       it was copied from, and this describes the terminal that answered. */
    printf("names itself: %s\n",
           caps.name[0] ? caps.name
                        : "no reply to XTVERSION (CSI > 0 q)");

    /* The same facts in a shape a script can read.  A photograph is the right
       evidence for "did it draw"; it is the wrong evidence for "what did the
       terminal send", which is text and should arrive as text. */
    if (report_path) {
        FILE *f = fopen(report_path, "wb");

        if (!f) {
            fprintf(stderr, "termcheck: cannot write %s\n", report_path);
            return 1;
        }
        fprintf(f, "cells %dx%d\n", term.cols, term.rows);
        fprintf(f, "cell %dx%d\n", term.cell_w, term.cell_h);
        fprintf(f, "cell-from %s\n", replied ? "terminal" : "guess");
        fprintf(f, "name %s\n", caps.name[0] ? caps.name : "(no reply)");
        fprintf(f, "sixel %d\n", caps.sixel);
        fprintf(f, "kitty %d\n", caps.graphics);
        fprintf(f, "inputs %d\n", nseen);
        for (int i = 0; i < nseen; i++) fprintf(f, "input %s\n", seen[i]);
        fclose(f);
    }
    return 0;
}
