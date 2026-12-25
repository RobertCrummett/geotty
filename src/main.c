/* main.c -- command line entry point. */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app/app.h"
#include "app/help.h"
#include "terminal/term.h"
#include "geo/proj.h"
#include "platform/platform.h"
#include "util/log.h"
#include "util/util.h"

/* One message to standard error, wrapped to the window it will be read in.
 *
 * These are the only words this program says outside its own screen, and the
 * longest of them ran to a hundred and fifty-three columns: an unknown
 * colormap prints the ones that exist, and that list grows every time a map
 * is added.  Unwrapped, the terminal breaks such a line mid-word wherever
 * its edge happens to fall -- and what falls off the end is the remedy,
 * which is the half worth reading.
 *
 * Continuations are indented four past the line's own indent, so the tail of
 * an "geotty: ..." sits under the message rather than under the "geotty:", and a
 * hint line already indented four wraps to eight.  The same rule the
 * metadata panel uses, and the same wrapper.
 *
 * A trailing newline is optional.  Every one of these ended in one before it
 * was converted, and a message that gained a blank line for being made
 * readable would be a poor trade. */
static void errf(const char *fmt, ...)
{
    char        msg[2048];
    gty_buf      out;
    va_list     ap;
    const char *p, *end;
    int         width = gty_stderr_width();

    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    /* A refusal quotes the file it refuses, and the file is not to be
       trusted with the terminal.  See gty_text_scrub. */
    gty_text_scrub(msg, strlen(msg));

    /* Nobody is watching a redirected stream, so pick the width a file is
       read at rather than the width of a window that is not there. */
    if (width <= 0) width = 80;

    memset(&out, 0, sizeof out);
    p = msg;
    end = msg + strlen(msg);
    while (end > p && end[-1] == '\n') end--;
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        size_t      len = nl ? (size_t)(nl - p) : (size_t)(end - p);
        int         lead = 0;

        while (lead < (int)len && p[lead] == ' ') lead++;
        gty_wrap_line(&out, p, len, lead + 4, width);
        if (!nl) break;
        p = nl + 1;
    }
    fwrite(out.data, 1, out.len, stderr);
    gty_buf_free(&out);
}

/* The manual is the usage text.  Two copies of the same list is how a
   program ends up documenting options it no longer has. */
static void print_help(const char *topic)
{
    gty_buf out;
    int    i, n;

    memset(&out, 0, sizeof out);

    if (!topic || !*topic) {
        gty_help_render_index(&out, 0);
    } else if (strcmp(topic, "all") == 0) {
        const gty_help_topic *t = gty_help_table(&n);
        gty_help_render_index(&out, 0);
        for (i = 0; i < n; i++) {
            gty_buf_printf(&out, "\n\n");
            gty_help_render(&t[i], &out);
        }
        {
            const gty_help_word *w = gty_help_words(&n);

            for (i = 0; i < n; i++) {
                gty_buf_printf(&out, "\n\n");
                gty_help_render(&w[i].topic, &out);
            }
        }
    } else {
        const char          *amb[12];
        int                  namb = 0;
        const gty_help_topic *t = gty_help_resolve(topic, amb, &namb, 12);

        if (!t) {
            /* Two different answers, because they need two different next
               moves: an ambiguous prefix wants more letters, an unknown one
               wants the index.  Saying "no help for ter" about a prefix that
               matches both ternary and terminal sends the reader looking for
               a topic that is there. */
            if (namb > 0) {
                char line[160];
                gty_help_ambiguity(line, (int)sizeof line, topic, amb, namb);
                errf("geotty: %s\n", line);
            } else if (gty_help_search(&out, topic) > 0) {
                /* Not the name of a topic, so it is read as a word and the
                   topics that mention it are listed -- the same answer the
                   panel gives, because a shell and a panel disagreeing
                   about what the manual contains would be worse than
                   either answer alone. */
                gty_buf_append(&out, "", 1);
                fputs((const char *)out.data, stdout);
                gty_buf_free(&out);
                return;
            } else {
                /* The same guess a mistyped colormap gets, and composed
                   in help.c because the panel says this sentence too. */
                const char *near = gty_help_nearest(topic);
                if (near)
                    errf("geotty: no help for %s -- did you mean %s?\n",
                         topic, near);
                else
                    errf("geotty: no help for %s\n", topic);
                fprintf(stderr, "    geotty --help   lists every topic\n");
            }
            gty_buf_free(&out);
            return;
        }
        gty_help_render(t, &out);
    }

    /* Colored for a person, plain for a pipe.  The same characters either
       way -- the escapes are the only difference, and a script reading this
       should not have to strip them. */
    {
        const char *p = (const char *)out.data;
        const char *end = p + out.len;
        int color = gty_term_want_color();
        int line = 0;
        gty_buf styled;

        memset(&styled, 0, sizeof styled);
        while (p < end) {
            const char *nl = memchr(p, '\n', (size_t)(end - p));
            size_t      len = nl ? (size_t)(nl - p) : (size_t)(end - p);

            gty_help_write_line(&styled, p, len, line == 0, color);
            if (color) gty_term_reset_style(&styled);
            gty_buf_append(&styled, "\n", 1);
            line++;
            if (!nl) break;
            p = nl + 1;
        }
        fwrite(styled.data, 1, styled.len, stdout);
        gty_buf_free(&styled);
    }
    gty_buf_free(&out);
}

/* Options that take a value, so that one given without its value can be
   told from one that does not exist. */
/* Does this option take a value?  Read from the manual's own table rather
   than from a second list kept here, which is how --colors and --mode came to
   be accepted by the parser and missing from the topic that calls itself
   "every option". */
static int is_known_option(const char *a)
{
    int n, i;
    const gty_opt_doc *opts = gty_option_table(&n);

    for (i = 0; i < n; i++)
        if (opts[i].takes_value && strcmp(a, opts[i].name) == 0) return 1;
    return 0;
}

/* Does this argument look like it was meant to be the dataset?  Only the
   suffix, deliberately: no filesystem call, because the mistake is worth
   catching whether or not the file happens to exist. */
static int looks_like_dataset(const char *a)
{
    static const char *EXT[] = { ".gty", ".tif", ".tiff" };
    size_t la = strlen(a), i, j;

    for (i = 0; i < sizeof EXT / sizeof EXT[0]; i++) {
        size_t le = strlen(EXT[i]);
        if (la < le) continue;
        for (j = 0; j < le; j++) {
            int c = a[la - le + j];
            if (c >= 'A' && c <= 'Z') c = c - 'A' + 'a';
            if (c != EXT[i][j]) break;
        }
        if (j == le) return 1;
    }
    return 0;
}

/* An option that takes a value will happily take the filename, and then the
   run fails with "usage:" as though nothing had been typed -- which sends
   somebody looking for the missing argument they can see on the line in front
   of them.  Names the option that ate it instead. */
static const char *option_that_ate_the_file(int argc, char **argv, int *at)
{
    int i;

    for (i = 1; i < argc; i++) {
        if (!is_known_option(argv[i])) continue;
        if (i + 1 < argc && looks_like_dataset(argv[i + 1])) {
            *at = i + 1;
            return argv[i];
        }
        i++;                    /* skip the value; it is not an option */
    }
    return NULL;
}

static int parse_pair(const char *s, double *x, double *y)
{
    char *end;
    *x = strtod(s, &end);
    /* "1200x800", "1200,800" and "1200 800" all mean the same thing, because
       which one a person types depends on what they last typed it into. */
    if (end == s || (*end != ',' && *end != ' ' && *end != 'x' && *end != 'X'))
        return -1;
    s = end + 1;
    *y = strtod(s, &end);
    return end == s ? -1 : 0;
}

int main(int argc, char **argv)
{
    gty_app_config cfg;
    gty_app app;
    char err[512] = {0};
    int i;
    int render_failed = 0;
    /* Session files beyond the first on the command line; each becomes a
       buffer once the first is up. */
    const char *more_sessions[GTY_MAX_BUFFERS];
    int nmore = 0;

    memset(&cfg, 0, sizeof cfg);

    /* Before anything reads a path out of them. */
    argv = gty_argv_utf8(argc, argv, &argc);

    /* Nothing can be printed while the alternate screen is up, so anything we
       would want to know about a run goes here instead.  Unset means off. */
    {
        /* Not getenv: the value is a path, and on Windows getenv hands back
           the process code page rather than the UTF-8 the rest of this
           program speaks. */
        char *lp = gty_getenv_utf8("GEOTTY_LOG");

        gty_log_open(lp);
        free(lp);
    }

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];

        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            /* `--help TOPIC` prints one topic; the topic is optional, and a
               following filename is not mistaken for one.  An extension on
               its own is a topic: `--help .nc`. */
            const char *topic = (i + 1 < argc && argv[i + 1][0] != '-' &&
                                 (!strchr(argv[i + 1], '.') ||
                                  gty_help_word_for(argv[i + 1])))
                                    ? argv[++i] : "";
            print_help(topic);
            return 0;
        }
        if (strcmp(arg, "--version") == 0) {
            puts("geotty 0.1");
            return 0;
        }
        if (strcmp(arg, "--gfx") == 0 && i + 1 < argc) {
            cfg.gfx_name = argv[++i];
        } else if (strcmp(arg, "--colors") == 0 && i + 1 < argc) {
            cfg.colors_name = argv[++i];
        } else if (strcmp(arg, "--syntax") == 0 && i + 1 < argc) {
            cfg.syntax_name = argv[++i];
        } else if (strcmp(arg, "--cmap") == 0 && i + 1 < argc) {
            cfg.cmap_name = argv[++i];
        } else if (strcmp(arg, "--swipe") == 0) {
            cfg.swipe = 1;
        } else if (strcmp(arg, "--diff") == 0) {
            cfg.diff = 1;
        } else if (strcmp(arg, "--ternary") == 0) {
            cfg.ternary = 1;
        } else if (strcmp(arg, "--rgb") == 0) {
            cfg.rgb = 1;
        } else if (strcmp(arg, "--hillshade") == 0) {
            cfg.hillshade = 1;
        } else if (strcmp(arg, "--print") == 0 && i + 1 < argc) {
            if (cfg.nprints >= GTY_MAX_CMDS) {
                errf("geotty: at most %d --print options\n",
             GTY_MAX_CMDS);
                return 2;
            }
            cfg.prints[cfg.nprints++] = argv[++i];
        } else if (strcmp(arg, "--keys") == 0 && i + 1 < argc) {
            /* Sugar for --cmd "normal ...", because driving a viewer from a
               script is mostly keys and spelling that out every time reads
               badly. */
            if (cfg.ncmds >= GTY_MAX_CMDS) {
                errf("geotty: at most %d --cmd/--keys options\n",
             GTY_MAX_CMDS);
                return 2;
            }
            {
                static char buf[GTY_MAX_CMDS][512];
                int slot = cfg.ncmds;
                const char *keys = argv[++i];

                /* snprintf would cut this and say nothing, and the cut is
                   invisible: six hundred keystrokes ending in `gg` ran the
                   six hundred and lost the `gg`, leaving the view somewhere
                   nobody asked for.  Half a key sequence is not a shorter
                   one, it is a different one. */
                if (strlen(keys) + sizeof "normal " > sizeof buf[slot]) {
                    errf("geotty: --keys is %d characters; the most is %d\n",
                         (int)strlen(keys),
                         (int)(sizeof buf[slot] - sizeof "normal "));
                    return 2;
                }
                snprintf(buf[slot], sizeof buf[slot], "normal %s", keys);
                cfg.cmds[cfg.ncmds++] = buf[slot];
            }
        } else if (strcmp(arg, "--cmd") == 0 && i + 1 < argc) {
            if (cfg.ncmds >= GTY_MAX_CMDS) {
                errf("geotty: at most %d --cmd options\n", GTY_MAX_CMDS);
                return 2;
            }
            cfg.cmds[cfg.ncmds++] = argv[++i];
        } else if (strcmp(arg, "--cell") == 0 && i + 1 < argc) {
            double cw, ch;
            if (parse_pair(argv[++i], &cw, &ch) != 0 || cw < 2 || ch < 2) {
                errf("geotty: --cell wants WxH in pixels, at least 2x2 "
                     "-- got %s\n", argv[i]);
                return 2;
            }
            cfg.cell_w = (int)cw;
            cfg.cell_h = (int)ch;
        } else if (strcmp(arg, "--zoom") == 0 && i + 1 < argc) {
            /* The same two forms :zoom takes, because an option and a
               command that mean the same thing should read the same thing.
               atof alone took "3:1" as three -- the wrong answer to the
               request, silently, and three is a plausible enough scale that
               nothing downstream would have complained. */
            const char *v = argv[++i];

            if (strchr(v, ':')) {
                double A, B;

                if (sscanf(v, "%lf : %lf", &A, &B) != 2 || A <= 0 || B <= 0) {
                    errf("geotty: --zoom wants N:1 or 1:N, both above zero\n");
                    return 2;
                }
                cfg.zoom = B / A;
            } else {
                cfg.zoom = atof(v);
            }
            if (!(cfg.zoom > 0.0)) {
                errf("geotty: --zoom wants raster pixels per screen "
                     "pixel, or N:1, above zero\n");
                return 2;
            }
        } else if (strcmp(arg, "--render") == 0 && i + 1 < argc) {
            cfg.render_to = argv[++i];
        } else if (strcmp(arg, "--size") == 0 && i + 1 < argc) {
            /* 256 megapixels, which is 16384 square and holds an A0 sheet at
               300 dpi with room over.  There has to be a ceiling: --size
               100000x100000 asks for ten gigapixels and thirty gigabytes of
               framebuffer, and the program sat there trying rather than
               saying so, which is the worst of the three things it could
               do. */
            const double MAXPX = 268435456.0;
            double sw, sh;

            if (parse_pair(argv[++i], &sw, &sh) != 0 || sw < 8 || sh < 8) {
                errf("geotty: --size wants WxH in pixels, at least 8x8 "
                     "-- got %s\n", argv[i]);
                return 2;
            }
            if (sw * sh > MAXPX) {
                errf("geotty: --size %s is %.0f megapixels; the most is %.0f "
                     "(16384x16384), which is A0 at 300 dpi with room "
                     "over\n", argv[i], sw * sh / 1e6, MAXPX / 1e6);
                return 2;
            }
            cfg.render_w = (int)sw;
            cfg.render_h = (int)sh;
        } else if (strcmp(arg, "--band") == 0 && i + 1 < argc) {
            cfg.band = atoi(argv[++i]) - 1;   /* bands are 1-based outside */
            cfg.band_asked = 1;
            if (cfg.band < 0) {
                errf("geotty: --band counts from 1, so 1 is the "
                     "first -- got %s\n", argv[i]);
                return 2;
            }
        } else if (strcmp(arg, "--cache") == 0 && i + 1 < argc) {
            double mb = atof(argv[++i]);
            /* Zero reads as "not given" further in, so it would silently
               become the default rather than the nothing it asks for -- and
               there is no such thing as no cache: a tile has to be somewhere
               while it is drawn. */
            if (!(mb >= 1.0)) {
                errf("geotty: --cache wants megabytes, at least 1 "
                     "-- got %s\n", argv[i]);
                return 2;
            }
            cfg.cache_bytes = (size_t)mb * 1024u * 1024u;
        } else if (strcmp(arg, "--workers") == 0 && i + 1 < argc) {
            int n = atoi(argv[++i]);
            /* Clamped rather than refused, because a big number is a wish for
               "as many as help" rather than a mistake -- but said, because
               asking for 999 and getting 32 is worth knowing when the next
               thing measured is how long a read took. */
            if (n > GTY_MAX_WORKERS) {
                errf("geotty: --workers %d is more than helps; "
                     "using %d\n", n, GTY_MAX_WORKERS);
                n = GTY_MAX_WORKERS;
            }
            cfg.workers = n > 0 ? n : -1;   /* negative means synchronous */
        } else if (strcmp(arg, "--goto") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            /* Degrees if it carries hemisphere letters, the file's own
               coordinates otherwise -- the same rule the :goto command uses,
               so a position copied from the status line works either way. */
            if (gty_proj_parse_lonlat(v, &cfg.goto_lon, &cfg.goto_lat) == 0) {
                cfg.have_goto_ll = 1;
            } else if (parse_pair(v, &cfg.goto_x, &cfg.goto_y) == 0) {
                cfg.have_goto = 1;
            } else {
                errf("geotty: --goto wants X,Y in the file's own "
                     "units, or 27.3S,147.3E in degrees "
                     "-- got %s\n", argv[i]);
                return 2;
            }
        } else if (arg[0] == '-' && arg[1] && i + 1 >= argc &&
                   is_known_option(arg)) {
            /* The last argument being an option that takes a value is a
               typo, not an unknown option, and saying "unknown" sends
               somebody to check the spelling of something spelled right. */
            errf("geotty: %s needs a value after it\n", arg);
            return 2;
        } else if (arg[0] == '-' && arg[1]) {
            errf("geotty: unknown option %s   "
                 "(geotty --help options lists them)\n", arg);
            return 2;
        } else if (!*arg) {
            /* An empty argument is how an unset shell variable arrives --
               `geotty "$FILE"` with nothing in FILE -- and it used to be carried
               all the way down to "cannot open : no such directory in that
               path", which describes the filesystem rather than the mistake. */
            errf("geotty: empty file name (an unset variable in the "
                 "command line looks like this)\n");
            return 2;
        } else if (cfg.npaths < GTY_MAX_DATASETS) {
            cfg.paths[cfg.npaths++] = arg;
        } else {
            errf("geotty: at most %d datasets at once\n",
         GTY_MAX_DATASETS);
            return 2;
        }
    }

    if (cfg.npaths == 0) {
        int at = 0;
        const char *ate = option_that_ate_the_file(argc, argv, &at);

        if (ate)
            errf("geotty: no dataset given -- %s took %s as its value\n"
                 "    %s wants a value of its own, so put one after it, "
                 "or drop %s\n",
                 ate, argv[at], ate, ate);
        /* No list of extensions here.  It said "(.gty or .tif)" while
           the program had grown ERS and Geosoft readers, which is the
           first line a new user sees and the last one anybody thinks
           to update.  It was also wrong in principle: every format is
           told apart by what is inside the file rather than by what it
           is called, so naming extensions teaches the wrong rule.  The
           topic that lists them is generated from the readers and
           cannot go stale. */
        fprintf(stderr, "usage: geotty [options] FILE...\n"
                        "       geotty --help formats     what it opens\n"
                        "       geotty --help options     every option\n"
                        "       geotty --help             the manual\n");
        return 2;
    }

    /* Session files among the paths?  Told by content like everything
       else this opens: the first line is its magic.  Each session names
       its own datasets, so sessions and loose datasets do not mix on one
       command line -- but several sessions do, one buffer each, the way
       several files open in vim.  The first one is the buffer shown; its
       commands run before any --cmd, which is the documented way to
       override what a session says. */
    {
        static char session_text[64 * 1024];
        int pi, nsess = 0;

        for (pi = 0; pi < cfg.npaths; pi++) {
            gty_file *f = gty_file_open_read(cfg.paths[pi]);
            char     probe[24] = {0};

            if (!f) continue;
            (void)gty_file_pread(f, probe, sizeof probe, 0);
            gty_file_close(f);
            if (gty_session_looks_like(probe, sizeof probe)) nsess++;
        }
        if (nsess > 0) {
            gty_file *f;
            int64_t  size;

            if (nsess != cfg.npaths) {
                errf("geotty: a session names its own files -- open sessions "
                     "and loose datasets separately\n");
                return 2;
            }
            if (cfg.npaths > GTY_MAX_BUFFERS) {
                errf("geotty: at most %d sessions at once\n", GTY_MAX_BUFFERS);
                return 2;
            }
            /* The rest become buffers once the first is up. */
            for (pi = 1; pi < cfg.npaths; pi++)
                more_sessions[nmore++] = cfg.paths[pi];

            f = gty_file_open_read(cfg.paths[0]);
            size = f ? gty_file_size(f) : -1;
            if (!f || size <= 0 ||
                size >= (int64_t)sizeof session_text ||
                gty_file_pread(f, session_text, (size_t)size, 0) != 0) {
                if (f) gty_file_close(f);
                errf("geotty: cannot read the session %s\n", cfg.paths[0]);
                return 1;
            }
            gty_file_close(f);
            session_text[size] = 0;
            cfg.session_path = cfg.paths[0];
            cfg.npaths = 0;
            if (gty_session_parse(session_text, &cfg, err, sizeof err) != 0) {
                errf("geotty: %s: %s\n", cfg.session_path, err);
                return 1;
            }
        }
    }

    {
        /* -2 is "the command line named something that does not exist",
           which the manual calls 2; anything else that failed to open is
           work that did not come off, which is 1. */
        int rc = gty_app_open(&app, &cfg, err, sizeof err);

        if (rc != 0) {
            errf("geotty: %s\n", err[0] ? err : "cannot open dataset");
            return rc == -2 ? 2 : 1;
        }
    }
    /* The other sessions from the command line, one buffer each, then back
       to the first -- the buffer shown is the first thing named, the way
       vim shows its first file. */
    for (i = 0; i < nmore; i++) {
        if (gty_buffer_open(&app, more_sessions[i], err, sizeof err) != 0) {
            errf("geotty: %s: %s\n", more_sessions[i], err);
            gty_app_close(&app);
            return 1;
        }
    }
    if (nmore > 0) gty_buffer_switch(&app, 0);
    /* A dataset that will be slow to look at says so here too.
     *
     * It is said in gty_app_attach_terminal, which a --render or --print run
     * never reaches, so a program got the slowness and none of the sentence.
     * Before the picture rather than after it: the advice is about the read
     * that is coming. */
    if (cfg.render_to || cfg.nprints > 0) warn_about_the_dataset(&app);
    /* Drawn before the questions are answered, so that a run doing both
       reports what it drew rather than what it had not yet drawn.  The
       comment here used to claim that and the order used to defeat it:
       --print stats asks about the cache and the frames, and both are empty
       until something has been drawn.  A failure is held back rather than
       reported here, so that asking a question and drawing a picture in one
       run still answers the question when the picture cannot be written. */
    if (cfg.render_to &&
        gty_app_write_png(&app, cfg.render_to, err, sizeof err) != 0)
        render_failed = 1;

    /* The picture was written and is not the picture a second run would
       write.  Not a failure -- the file is there and is a fair drawing of
       the data -- but a script that diffs its output against yesterday's
       would otherwise chase a change that is only the cache. */
    if (cfg.render_to && !render_failed && app.render_unsettled)
        errf("geotty: %s was written before the picture stopped changing, so "
             "another run may differ -- the tile cache cannot hold this view "
             "at once; --cache MB with a larger number settles it\n",
             cfg.render_to);

    /* An overlay that was asked for and is not in the file.
     *
     * The status line says "contours need a closer view" the moment it
     * happens, and a person acts on it.  A program driving --render was
     * told nothing at all: it asked for contours, got a picture without
     * any, and had no way to tell that from a viewer whose contours do
     * not work.  draw.c already argues the point about the status line --
     * "a refusal that says nothing is indistinguishable from a feature
     * that does not work" -- and the argument is the same out here.
     *
     * Said only for a picture that was written, and only for what was
     * actually asked for: contour_said and grid_said are set during the
     * render and are zero unless the overlay is on. */
    if (cfg.render_to && !render_failed) {
        if (app.contour_said == -1)
            errf("geotty: %s has no contours: the interval is too fine for the "
                 "range on screen -- :contour N with a larger number\n",
                 cfg.render_to);
        else if (app.contour_said == -2)
            errf("geotty: %s has no contours: the view is too far out to place "
                 "them -- zoom in, or --zoom with a closer ratio\n",
                 cfg.render_to);
        if (app.grid_said)
            errf("geotty: %s has no grid: the spacing is too fine for the "
                 "extent on screen -- :grid N with a larger number\n",
                 cfg.render_to);
    }

    for (i = 0; i < cfg.nprints; i++) {
        gty_buf text;

        memset(&text, 0, sizeof text);
        if (gty_app_print(&app, cfg.prints[i], &text) != 0) {
            errf("geotty: --print %s: try value, position, level, evenzoom, "
                 "curve, feature, status, info, meta, crs, extent, region, stats, buffers, "
                 "layers or messages\n", cfg.prints[i]);
            gty_buf_free(&text);
            gty_app_close(&app);
            return 2;
        }
        /* An answer carries names out of the file -- channels, a system --
           and standard output is as often a terminal as a pipe. */
        gty_text_scrub((char *)text.data, text.len);
        fwrite(text.data, 1, text.len, stdout);
        gty_buf_free(&text);
    }

    if (cfg.render_to) {
        if (render_failed) {
            errf("geotty: %s\n", err);
            gty_app_close(&app);
            return 1;
        }
        printf("%s\n", cfg.render_to);
    }
    /* Asking for words is asking for an answer, not for a session: a run that
       printed something and then tried to take over the terminal would fail
       in a pipeline, which is the one place --print is for. */
    if (cfg.render_to || cfg.nprints) {
        gty_app_close(&app);
        gty_log_close();
        return 0;
    }

    if (gty_app_attach_terminal(&app, err, sizeof err) != 0) {
        errf("geotty: %s\n", err);
        gty_app_close(&app);
        return 1;
    }
    gty_app_run(&app);
    gty_app_close(&app);
    gty_log_close();
    return 0;
}
