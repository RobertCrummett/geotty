/* app.h -- application state and the interactive loop.
 *
 * Everything the user can change lives in one struct; keys and commands are
 * just functions that mutate it and set dirty.  There is no widget tree and
 * no event framework, and for a single-pane viewer there does not need to be.
 */
#ifndef SC_APP_H
#define SC_APP_H

#include "data/rvr.h"
#include "geo/proj.h"
#include "data/tilecache.h"
#include "render/render.h"
#include "terminal/gfx.h"
#include "terminal/input.h"
#include "terminal/term.h"
#include "ui/view.h"

#define SC_NMARKS 128

typedef struct {
    double cx, cy, scale;
    int    set;
} sc_mark;

typedef struct {
    const char *path;
    const char *gfx_name;
    const char *cmap_name;
    size_t      cache_bytes;
    int         band;            /* which band of a multi-band file  */
    int         have_goto;
    double      goto_x, goto_y;   /* the file's own coordinates */
    const char *render_to;        /* write one frame here and exit    */
    int         render_w, render_h;  /* its size in pixels, not cells */
    int         cell_w, cell_h;   /* override the terminal's answer      */
    double      zoom;             /* raster pixels per screen pixel; 0 = fit */
    int         have_goto_ll;
    double      goto_lon, goto_lat;   /* degrees, if that is how it was given */
    int         cols, rows;       /* headless viewport size; 0 = 80x24 */
    int         workers;          /* 0 = default, negative = synchronous */
} sc_app_config;

typedef struct {
    sc_raster    *raster;
    /* The dataset's coordinate system, if it is one we know.  Used only to
       translate a position for the readout; the raster itself is never
       reprojected. */
    sc_proj       proj;
    int           readout_latlon;
    /* A full-screen panel, drawn instead of the image.  Any key dismisses
       it, which is why one field says which rather than one flag each. */
    enum { SC_PANEL_NONE = 0, SC_PANEL_INFO, SC_PANEL_HELP } panel;
    int           colorbar;       /* the colour scale is drawn      */
    double        clip_lo, clip_hi;  /* percentiles `a` stretches to */
    int           cfg_cell_w, cfg_cell_h;  /* from --cell, 0 if not given */

    sc_tilecache *cache;
    size_t        cache_bytes;   /* remembered, so a band change can remake it */
    int           workers;
    sc_view       view;
    sc_term       term;
    sc_gfx       *gfx;
    sc_image      img;
    sc_buf        out;
    sc_input      input;

    const sc_colormap *cmap;
    double vmin, vmax;
    int    invert;

    int quit;
    int dirty;

    /* Vim-style pending input. */
    int  count;          /* numeric prefix, 0 when absent */
    int  pending_op;     /* 'g', 'm' or '\'' awaiting a second key */
    int  cmd_mode;       /* typing a : command                    */
    char cmdline[128];
    int  cmdlen;

    sc_mark marks[SC_NMARKS];

    char status[256];    /* transient message, cleared on the next key */

    /* Inspection: the viewport centre unless the mouse is over the image. */
    double probe_sx, probe_sy;
    int    probe_from_mouse;

    /* Mouse drag. */
    int drag_active, drag_col, drag_row;

    double frame_ms;
    int    term_active;
    int    gfx_explicit;  /* the backend was named, so do not override it */
    sc_term_caps caps;    /* what the terminal answered at startup       */
    int    pending;      /* tiles still loading, as of the last frame */
} sc_app;

/* Opens the dataset and builds the view.  Touches no terminal, so tests can
   drive the whole interaction layer headlessly. */
int  sc_app_open(sc_app *a, const sc_app_config *cfg, char *err, int errsz);

/* Renders the current view and writes it as a PNG.  Needs no terminal, which
   is what makes scintilla usable from a script.  Returns 0 on success. */
int  sc_app_write_png(sc_app *a, const char *path, char *err, int errsz);

/* Puts the terminal into raw mode and sizes the view to the window. */
int  sc_app_attach_terminal(sc_app *a, char *err, int errsz);

/* The interactive loop.  Requires an attached terminal. */
void sc_app_run(sc_app *a);

void sc_app_close(sc_app *a);

/* Feeds raw terminal bytes through the input parser and acts on them.  The
   run loop uses this, and so do the tests. */
void sc_app_handle_input(sc_app *a, const void *bytes, int n);

/* Called when no input has arrived for a moment; resolves a bare ESC. */
void sc_app_idle(sc_app *a);

/* Applies a : command, returns 0 if it was understood. */
int  sc_app_command(sc_app *a, const char *line);

#endif /* SC_APP_H */
