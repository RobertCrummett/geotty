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

/* A pattern where sizing and colour mistakes are obvious: colour bars across
   the top, a fine checkerboard below, and a one-pixel border. */
static void test_pattern(uint8_t *rgb, int w, int h)
{
    static const uint8_t BAR[8][3] = {
        {255, 255, 255}, {255, 255, 0}, {0, 255, 255}, {0, 255, 0},
        {255, 0, 255},   {255, 0, 0},   {0, 0, 255},   {30, 30, 30},
    };
    int bar_h = h / 3 > 0 ? h / 3 : 1;

    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint8_t *p = rgb + ((size_t)y * w + x) * 3;

            if (y < bar_h) {
                const uint8_t *c = BAR[(x * 8) / (w > 0 ? w : 1) % 8];
                p[0] = c[0]; p[1] = c[1]; p[2] = c[2];
            } else if (((x / 4) + (y / 4)) & 1) {
                p[0] = 200; p[1] = 200; p[2] = 200;
            } else {
                p[0] = 25; p[1] = 25; p[2] = 35;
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
    default:
        snprintf(out, (size_t)outsz, "?");
        break;
    }
}

int main(int argc, char **argv)
{
    sc_term term;
    sc_gfx *gfx;
    sc_input in;
    sc_buf out;
    uint8_t *rgb = NULL;
    int rgb_w = 0, rgb_h = 0;
    const char *gfx_name = NULL;
    char last[128] = "(press keys; q quits)";
    int quit = 0, replied = 0, frames = 0;
    uint64_t started;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--gfx") == 0 && i + 1 < argc) gfx_name = argv[++i];
        else if (strcmp(argv[i], "--help") == 0) {
            puts("usage: termcheck [--gfx kitty|ansi]");
            return 0;
        }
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
    sc_term_query_pixel_size();
    started = sc_time_ns();

    while (!quit) {
        char bytes[1024];
        sc_input_event ev;
        int n, w, h, img_rows = term.rows - 5;

        if (img_rows < 1) img_rows = 1;
        gfx->cell_w = term.cell_w;
        gfx->cell_h = term.cell_h;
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

        sc_term_move(&out, term.rows - 3, 1);
        sc_term_reset_style(&out);
        sc_term_clear_line(&out);
        sc_buf_printf(&out, "backend %-6s  grid %dx%d cells  cell %dx%d px  "
                            "image %dx%d px  frame %d",
                      gfx->name, term.cols, term.rows, term.cell_w, term.cell_h,
                      rgb_w, rgb_h, frames);
        sc_term_move(&out, term.rows - 2, 1);
        sc_term_clear_line(&out);
        sc_buf_printf(&out, "pixel-size query: %s",
                      replied ? "answered"
                              : (sc_time_ns() - started > 1000000000ull
                                     ? "no reply (using fallback cell size)"
                                     : "waiting..."));
        sc_term_move(&out, term.rows - 1, 1);
        sc_term_clear_line(&out);
        sc_buf_printf(&out, "last input: %s", last);
        sc_term_move(&out, term.rows, 1);
        sc_term_clear_line(&out);
        sc_buf_puts(&out, "expect: orange border on all four sides, "
                          "8 colour bars, sharp checkerboard.  q quits.");
        sc_term_flush(&out);
        frames++;

        n = sc_console_read(bytes, sizeof bytes, 50);
        if (n > 0) {
            sc_input_feed(&in, bytes, n);
            while (sc_input_next(&in, &ev)) {
                describe(last, sizeof last, &ev);
                if (ev.kind == SC_EV_PIXELSIZE) {
                    replied = 1;
                    sc_term_set_pixel_size(&term, ev.px_w, ev.px_h);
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
    return 0;
}
