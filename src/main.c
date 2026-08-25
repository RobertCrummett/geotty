/* main.c -- command line entry point. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app/app.h"
#include "geo/proj.h"
#include "platform/platform.h"
#include "util/log.h"
#include "util/util.h"

static const char USAGE[] =
    "usage: rv [options] FILE...   (.rvr or .tif)\n"
    "                              several files open together;\n"
    "                              tab moves between them\n"
    "\n"
    "  --gfx BACKEND     kitty, sixel, iterm, sextant or ansi\n"
    "  --band N          band of a multi-band dataset (from 1)\n"
    "  --cell WxH        pixels per cell, if the terminal reports it wrongly\n"
    "  --zoom SCALE      raster pixels per screen pixel (default: fit)\n"
    "  --swipe           start with two datasets split by a line\n"
    "  --render FILE.png write one frame and exit, no terminal needed\n"
    "  --size WxH        pixels for --render (default 1200x800)\n"
    "  --cmap NAME       gray, viridis, magma, turbo, coolwarm\n"
    "  --cache MB        tile cache budget (default 256)\n"
    "  --workers N       tile reader threads (default 2, 0 = synchronous)\n"
    "  --goto X,Y        centre there; 27.3S,147.3E works too\n"
    "  --help, --version\n"
    "\n"
    "keys: hjkl pan  HJKL fast pan  +/- zoom  gg fit  G 1:1\n"
    "      p degrees  I metadata\n"
    "      c/C colormap  i invert  a auto contrast  A full range\n"
    "      [ ] contrast  { } shift  m{k} mark  '{k} jump  : command  q quit\n";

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
    sc_app_config cfg;
    sc_app app;
    char err[512] = {0};
    int i;

    memset(&cfg, 0, sizeof cfg);

    /* Before anything reads a path out of them. */
    argv = sc_argv_utf8(argc, argv, &argc);

    /* Nothing can be printed while the alternate screen is up, so anything we
       would want to know about a run goes here instead.  Unset means off. */
    sc_log_open(getenv("SCINTILLA_LOG"));

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];

        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            fputs(USAGE, stdout);
            return 0;
        }
        if (strcmp(arg, "--version") == 0) {
            puts("scintilla rv 0.1");
            return 0;
        }
        if (strcmp(arg, "--gfx") == 0 && i + 1 < argc) {
            cfg.gfx_name = argv[++i];
        } else if (strcmp(arg, "--cmap") == 0 && i + 1 < argc) {
            cfg.cmap_name = argv[++i];
        } else if (strcmp(arg, "--swipe") == 0) {
            cfg.swipe = 1;
        } else if (strcmp(arg, "--cell") == 0 && i + 1 < argc) {
            double cw, ch;
            if (parse_pair(argv[++i], &cw, &ch) != 0 || cw < 2 || ch < 2) {
                fprintf(stderr, "rv: --cell wants WxH in pixels\n");
                return 2;
            }
            cfg.cell_w = (int)cw;
            cfg.cell_h = (int)ch;
        } else if (strcmp(arg, "--zoom") == 0 && i + 1 < argc) {
            cfg.zoom = atof(argv[++i]);
            if (!(cfg.zoom > 0.0)) {
                fprintf(stderr, "rv: --zoom wants raster pixels per screen "
                                "pixel, above zero\n");
                return 2;
            }
        } else if (strcmp(arg, "--render") == 0 && i + 1 < argc) {
            cfg.render_to = argv[++i];
        } else if (strcmp(arg, "--size") == 0 && i + 1 < argc) {
            double sw, sh;
            if (parse_pair(argv[++i], &sw, &sh) != 0 || sw < 8 || sh < 8) {
                fprintf(stderr, "rv: --size wants WxH in pixels\n");
                return 2;
            }
            cfg.render_w = (int)sw;
            cfg.render_h = (int)sh;
        } else if (strcmp(arg, "--band") == 0 && i + 1 < argc) {
            cfg.band = atoi(argv[++i]) - 1;   /* bands are 1-based outside */
            if (cfg.band < 0) {
                fprintf(stderr, "rv: --band counts from 1\n");
                return 2;
            }
        } else if (strcmp(arg, "--cache") == 0 && i + 1 < argc) {
            cfg.cache_bytes = (size_t)atof(argv[++i]) * 1024u * 1024u;
        } else if (strcmp(arg, "--workers") == 0 && i + 1 < argc) {
            int n = atoi(argv[++i]);
            cfg.workers = n > 0 ? n : -1;   /* negative means synchronous */
        } else if (strcmp(arg, "--goto") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            /* Degrees if it carries hemisphere letters, the file's own
               coordinates otherwise -- the same rule the :goto command uses,
               so a position copied from the status line works either way. */
            if (sc_proj_parse_lonlat(v, &cfg.goto_lon, &cfg.goto_lat) == 0) {
                cfg.have_goto_ll = 1;
            } else if (parse_pair(v, &cfg.goto_x, &cfg.goto_y) == 0) {
                cfg.have_goto = 1;
            } else {
                fprintf(stderr, "rv: --goto wants X,Y or 27.3S,147.3E\n");
                return 2;
            }
        } else if (arg[0] == '-' && arg[1]) {
            fprintf(stderr, "rv: unknown option %s\n", arg);
            return 2;
        } else if (cfg.npaths < SC_MAX_DATASETS) {
            cfg.paths[cfg.npaths++] = arg;
        } else {
            fprintf(stderr, "rv: at most %d datasets at once\n",
                    SC_MAX_DATASETS);
            return 2;
        }
    }

    if (cfg.npaths == 0) {
        fputs(USAGE, stderr);
        return 2;
    }

    if (sc_app_open(&app, &cfg, err, sizeof err) != 0) {
        fprintf(stderr, "rv: %s\n", err[0] ? err : "cannot open dataset");
        return 1;
    }
    if (cfg.render_to) {
        if (sc_app_write_png(&app, cfg.render_to, err, sizeof err) != 0) {
            fprintf(stderr, "rv: %s\n", err);
            sc_app_close(&app);
            return 1;
        }
        printf("%s\n", cfg.render_to);
        sc_app_close(&app);
        sc_log_close();
        return 0;
    }

    if (sc_app_attach_terminal(&app, err, sizeof err) != 0) {
        fprintf(stderr, "rv: %s\n", err);
        sc_app_close(&app);
        return 1;
    }
    sc_app_run(&app);
    sc_app_close(&app);
    sc_log_close();
    return 0;
}
